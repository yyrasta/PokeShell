// SPDX-License-Identifier: MIT
#include "services/niri.hpp"

#include <fcntl.h>
#include <poll.h>
#include <sys/socket.h>
#include <sys/un.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cerrno>
#include <cstring>

#include "core/util.hpp"

namespace ps {

namespace {
Fd unix_connect(const std::string& path) {
  if (path.empty() || path.size() >= sizeof(sockaddr_un::sun_path)) return Fd();
  Fd fd(socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0));
  if (!fd) return Fd();
  sockaddr_un a{};
  a.sun_family = AF_UNIX;
  std::strncpy(a.sun_path, path.c_str(), sizeof(a.sun_path) - 1);
  if (::connect(fd.get(), reinterpret_cast<sockaddr*>(&a), sizeof a) < 0) return Fd();
  return fd;
}
bool write_all(int fd, const std::string& s) {
  size_t off = 0;
  while (off < s.size()) {
    ssize_t n = ::write(fd, s.data() + off, s.size() - off);
    if (n < 0) {
      if (errno == EINTR) continue;
      return false;
    }
    off += size_t(n);
  }
  return true;
}
std::string socket_path() {
  const char* s = std::getenv("NIRI_SOCKET");
  return s ? s : "";
}
}  // namespace

Niri::~Niri() {
  if (events_fd_) loop_.remove_fd(events_fd_.get());
  if (debounce_) loop_.cancel_timer(debounce_);
}

bool Niri::connect() {
  Fd fd = unix_connect(socket_path());
  if (!fd) return false;
  if (!write_all(fd.get(), "\"EventStream\"\n")) return false;
  int fl = fcntl(fd.get(), F_GETFL);
  fcntl(fd.get(), F_SETFL, fl | O_NONBLOCK);
  events_fd_ = std::move(fd);
  loop_.add_fd(events_fd_.get(), EPOLLIN, [this](uint32_t e) {
    if (e & (EPOLLHUP | EPOLLERR)) {
      LOGW("niri", "event stream closed");
      loop_.remove_fd(events_fd_.get());
      events_fd_.reset();
      return;
    }
    on_readable();
  });
  return true;
}

std::optional<Json> Niri::request(const Json& req) {
  Fd fd = unix_connect(socket_path());
  if (!fd) return std::nullopt;
  if (!write_all(fd.get(), req.dump() + "\n")) return std::nullopt;
  std::string out;
  char b[4096];
  for (;;) {
    if (out.find('\n') != std::string::npos) break;
    pollfd p{fd.get(), POLLIN, 0};
    if (poll(&p, 1, 500) <= 0) return std::nullopt;  // never wedge the shell on a stuck compositor
    ssize_t n = ::read(fd.get(), b, sizeof b);
    if (n < 0) {
      if (errno == EINTR) continue;
      return std::nullopt;
    }
    if (n == 0) break;
    out.append(b, size_t(n));
  }
  return Json::parse(out);
}

namespace {
Json action(const char* name, Json body) {
  Json a;
  a.set(name, std::move(body));
  Json r;
  r.set("Action", std::move(a));
  return r;
}
bool ok(const std::optional<Json>& r) { return r && !(*r)["Ok"].is_null(); }
}  // namespace

bool Niri::focus_workspace(const CompWorkspace& w) {
  Json id;
  id.set("Id", double(w.native));
  Json b;
  b.set("reference", std::move(id));
  return ok(request(action("FocusWorkspace", std::move(b))));
}
bool Niri::focus_workspace_number(int n, const std::string&) {
  Json idx;
  idx.set("Index", n);
  Json b;
  b.set("reference", std::move(idx));
  return ok(request(action("FocusWorkspace", std::move(b))));
}
bool Niri::focus_client(const std::string& address) {
  Json b;
  b.set("id", double(std::strtoull(address.c_str(), nullptr, 10)));
  return ok(request(action("FocusWindow", std::move(b))));
}
bool Niri::quit() {
  Json b;
  b.set("skip_confirmation", true);
  return ok(request(action("Quit", std::move(b))));
}

int Niri::active_workspace(const std::string& monitor) const {
  for (auto& w : raw_ws_)
    if (w.active && (monitor.empty() ? w.focused : w.output == monitor)) return w.idx;
  for (auto& w : raw_ws_)
    if (w.focused) return w.idx;
  return 1;
}

// ---- parsing / state machine ---------------------------------------------------------------------------------------
Niri::Ws Niri::parse_ws(const Json& j) {
  Ws w;
  w.id = uint64_t(j["id"].as_num());
  w.idx = j["idx"].as_int();
  w.name = j["name"].as_str();
  w.output = j["output"].as_str();
  w.active = j["is_active"].as_bool();
  w.focused = j["is_focused"].as_bool();
  return w;
}
Niri::Win Niri::parse_win(const Json& j) {
  Win w;
  w.id = uint64_t(j["id"].as_num());
  w.title = j["title"].as_str();
  w.app_id = j["app_id"].as_str();
  w.ws = uint64_t(j["workspace_id"].as_num());
  w.focused = j["is_focused"].as_bool();
  return w;
}

void Niri::on_readable() {
  char b[8192];
  for (;;) {
    ssize_t n = ::read(events_fd_.get(), b, sizeof b);
    if (n <= 0) break;
    buf_.append(b, size_t(n));
  }
  size_t p;
  while ((p = buf_.find('\n')) != std::string::npos) {
    std::string line = buf_.substr(0, p);
    buf_.erase(0, p + 1);
    handle_event_line(line);
  }
  if (buf_.size() > 4 << 20) buf_.clear();
}

void Niri::handle_event_line(const std::string& line) {
  auto j = Json::parse(line);
  if (!j || !j->is_obj()) return;
  for (auto& [kind, body] : j->obj()) apply(kind, body);  // {"Ok":"Handled"} falls through apply() as unknown
}

void Niri::apply(const std::string& kind, const Json& b) {
  if (kind == "WorkspacesChanged") {
    raw_ws_.clear();
    for (auto& w : b["workspaces"].arr()) raw_ws_.push_back(parse_ws(w));
    schedule(true, true, true);
  } else if (kind == "WorkspaceActivated") {
    uint64_t id = uint64_t(b["id"].as_num());
    bool focused = b["focused"].as_bool();
    std::string out;
    for (auto& w : raw_ws_)
      if (w.id == id) out = w.output;
    for (auto& w : raw_ws_) {
      if (w.output == out) w.active = w.id == id;
      if (focused) w.focused = w.id == id;
    }
    schedule(true, true, false);
  } else if (kind == "WindowsChanged") {
    wins_.clear();
    for (auto& w : b["windows"].arr()) {
      Win x = parse_win(w);
      wins_[x.id] = x;
    }
    schedule(true, true, true);
  } else if (kind == "WindowOpenedOrChanged") {
    Win x = parse_win(b["window"]);
    if (x.focused)
      for (auto& [id, w] : wins_) w.focused = false;
    wins_[x.id] = x;
    schedule(true, true, true);
  } else if (kind == "WindowClosed") {
    wins_.erase(uint64_t(b["id"].as_num()));
    schedule(true, true, true);
  } else if (kind == "WindowFocusChanged") {
    const bool none = b["id"].is_null();
    uint64_t id = none ? 0 : uint64_t(b["id"].as_num());
    for (auto& [wid, w] : wins_) w.focused = !none && wid == id;
    schedule(false, true, false);
  } else if (kind == "ConfigLoaded") {
    config_failed_ = b["failed"].as_bool();
    config_loaded.emit();
  }
}

void Niri::derive() {
  workspaces_.clear();
  for (auto& w : raw_ws_) {
    CompWorkspace c;
    c.id = w.idx;
    c.native = w.id;
    c.name = w.name;
    c.monitor = w.output;
    c.active = w.active;
    for (auto& [id, win] : wins_)
      if (win.ws == w.id) ++c.windows;
    workspaces_.push_back(std::move(c));
  }
  std::sort(workspaces_.begin(), workspaces_.end(), [](auto& a, auto& b) { return a.monitor == b.monitor ? a.id < b.id : a.monitor < b.monitor; });
  clients_.clear();
  title_.clear();
  class_.clear();
  for (auto& [id, w] : wins_) {
    CompClient c;
    c.address = std::to_string(id);
    c.cls = w.app_id;
    c.title = w.title;
    c.focused = w.focused;
    for (auto& r : raw_ws_)
      if (r.id == w.ws) c.workspace = r.idx;
    if (w.focused) {
      title_ = w.title;
      class_ = w.app_id;
    }
    clients_.push_back(std::move(c));
  }
}

// niri sends the whole state as a burst, and a workspace switch is several events: coalesce into one UI refresh.
void Niri::schedule(bool ws, bool title, bool clients) {
  pend_ws_ |= ws;
  pend_title_ |= title;
  pend_clients_ |= clients;
  if (test_mode_) {
    derive();
    if (pend_ws_) changed.emit();
    if (pend_title_) title_changed.emit();
    if (pend_clients_) clients_changed.emit();
    pend_ws_ = pend_title_ = pend_clients_ = false;
    return;
  }
  if (debounce_) return;
  debounce_ = loop_.add_timer(8, 0, [this] {
    debounce_ = 0;
    std::string ot = title_;
    derive();
    bool w = pend_ws_, t = pend_title_ || ot != title_, c = pend_clients_;
    pend_ws_ = pend_title_ = pend_clients_ = false;
    if (w) changed.emit();
    if (t) title_changed.emit();
    if (c) clients_changed.emit();
  }, 4);
}


std::vector<CompOutput> Niri::outputs() {
  std::vector<CompOutput> out;
  auto r = request(Json("Outputs"));
  if (!r) return out;
  const Json& ok = (*r)["Ok"]["Outputs"];
  if (!ok.is_obj()) return out;
  for (auto& [name, o] : ok.obj()) {
    CompOutput co;
    co.name = name;
    co.make = o["make"].as_str();
    co.model = o["model"].as_str();
    for (auto& m : o["modes"].arr()) {
      CompMode cm;
      cm.w = int(m["width"].as_int());
      cm.h = int(m["height"].as_int());
      cm.hz = m["refresh_rate"].as_num() / 1000.0;
      cm.preferred = m["is_preferred"].as_bool();
      co.modes.push_back(cm);
    }
    co.current = o["current_mode"].is_num() ? int(o["current_mode"].as_int()) : -1;
    const Json& lg = o["logical"];
    if (lg.is_obj()) {
      co.scale = lg["scale"].as_num(1);
      if (lg["transform"].is_str()) co.transform = lg["transform"].as_str();
    }
    out.push_back(std::move(co));
  }
  std::sort(out.begin(), out.end(), [](auto& a, auto& b) { return a.name < b.name; });
  return out;
}

bool Niri::set_output(const std::string& name, const std::string& field, const std::string& value, std::string& err) {
  Json action;
  if (field == "mode") {
    Json m;
    if (value == "auto") {
      m = Json("Automatic");
    } else {
      int w = 0, h = 0;
      double hz = 0;
      const int n = std::sscanf(value.c_str(), "%dx%d@%lf", &w, &h, &hz);
      if (n < 2 || w <= 0 || h <= 0) {
        err = "bad mode '" + value + "'";
        return false;
      }
      Json spec;
      spec.set("width", w);
      spec.set("height", h);
      if (n == 3) spec.set("refresh", hz);
      else spec.set("refresh", Json());
      m.set("Specific", spec);
    }
    Json inner;
    inner.set("mode", m);
    action.set("Mode", inner);
  } else if (field == "scale") {
    Json s;
    if (value == "auto") s = Json("Automatic");
    else {
      char* end = nullptr;
      double d = std::strtod(value.c_str(), &end);
      if (*end || d < 0.25 || d > 4) {
        err = "scale must be between 0.25 and 4";
        return false;
      }
      s.set("Specific", d);
    }
    Json inner;
    inner.set("scale", s);
    action.set("Scale", inner);
  } else if (field == "transform") {
    if (value != "Normal" && value != "90" && value != "180" && value != "270") {
      err = "transform must be Normal, 90, 180 or 270";
      return false;
    }
    Json inner;
    inner.set("transform", value);
    action.set("Transform", inner);
  } else {
    err = "unknown output field '" + field + "'";
    return false;
  }
  Json body;
  body.set("output", name);
  body.set("action", action);
  Json req;
  req.set("Output", body);
  auto r = request(req);
  if (!r) {
    err = "niri did not answer";
    return false;
  }
  if ((*r)["Err"].is_str()) {
    err = (*r)["Err"].as_str();
    return false;
  }
  return true;
}

}  // namespace ps
