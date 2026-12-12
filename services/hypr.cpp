// SPDX-License-Identifier: MIT
#include "services/hypr.hpp"

#include <fcntl.h>
#include <poll.h>
#include <sys/socket.h>
#include <sys/un.h>

#include <algorithm>
#include <cerrno>
#include <cstring>

namespace ps {

Hypr::~Hypr() {
  if (events_fd_) loop_.remove_fd(events_fd_.get());
}

std::string Hypr::sock_path(const char* which) const {
  const char* sig = std::getenv("HYPRLAND_INSTANCE_SIGNATURE");
  if (!sig || !*sig) return "";
  std::string dir = runtime_dir() + "/hypr/" + sig + "/";
  return dir + which;
}

static Fd unix_connect(const std::string& path) {
  if (path.empty() || path.size() >= sizeof(sockaddr_un::sun_path)) return Fd();
  Fd fd(socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0));
  if (!fd) return Fd();
  sockaddr_un a{};
  a.sun_family = AF_UNIX;
  std::strncpy(a.sun_path, path.c_str(), sizeof(a.sun_path) - 1);
  if (::connect(fd.get(), reinterpret_cast<sockaddr*>(&a), sizeof a) < 0) return Fd();
  return fd;
}

bool Hypr::connect() {
  Fd ev = unix_connect(sock_path(".socket2.sock"));
  if (!ev) return false;
  int fl = fcntl(ev.get(), F_GETFL);
  fcntl(ev.get(), F_SETFL, fl | O_NONBLOCK);
  events_fd_ = std::move(ev);
  loop_.add_fd(events_fd_.get(), EPOLLIN, [this](uint32_t e) {
    if (e & (EPOLLHUP | EPOLLERR)) {
      LOGW("hypr", "event socket closed");
      loop_.remove_fd(events_fd_.get());
      events_fd_.reset();
      return;
    }
    on_events_readable();
  });
  refresh_all();
  return true;
}

bool Hypr::request(const std::string& cmd, std::string& out) {
  Fd fd = unix_connect(sock_path(".socket.sock"));
  if (!fd) return false;
  size_t off = 0;
  while (off < cmd.size()) {
    ssize_t n = ::write(fd.get(), cmd.data() + off, cmd.size() - off);
    if (n < 0) {
      if (errno == EINTR) continue;
      return false;
    }
    off += size_t(n);
  }
  shutdown(fd.get(), SHUT_WR);
  out.clear();
  char b[4096];
  for (;;) {
    pollfd p{fd.get(), POLLIN, 0};
    int pr = poll(&p, 1, 500);  // never block the shell for long on a wedged compositor
    if (pr <= 0) return false;
    ssize_t n = ::read(fd.get(), b, sizeof b);
    if (n < 0) {
      if (errno == EINTR) continue;
      return false;
    }
    if (n == 0) break;
    out.append(b, size_t(n));
  }
  return true;  // Fd closes the socket, which is what unfreezes Hyprland
}

bool Hypr::dispatch(const std::string& cmd) {
  std::string out;
  if (!request("dispatch " + cmd, out)) return false;
  return out == "ok";
}

// ---- parsing (pure) -----------------------------------------------------------------------------------------------
bool Hypr::parse_event(const std::string& line, std::string& name, std::string& data) {
  size_t p = line.find(">>");
  if (p == std::string::npos || p == 0) return false;
  name = line.substr(0, p);
  data = line.substr(p + 2);
  return true;
}

std::vector<HyprWorkspace> Hypr::parse_workspaces(const Json& j) {
  std::vector<HyprWorkspace> v;
  for (auto& e : j.arr()) {
    HyprWorkspace w;
    w.id = e["id"].as_int();
    w.name = e["name"].as_str();
    w.monitor = e["monitor"].as_str();
    w.windows = e["windows"].as_int();
    w.native = uint64_t(w.id);
    v.push_back(std::move(w));
  }
  std::sort(v.begin(), v.end(), [](auto& a, auto& b) { return a.id < b.id; });
  return v;
}
std::vector<HyprClient> Hypr::parse_clients(const Json& j) {
  std::vector<HyprClient> v;
  for (auto& e : j.arr()) {
    HyprClient c;
    c.address = e["address"].as_str();
    c.cls = e["class"].as_str();
    c.title = e["title"].as_str();
    c.workspace = e["workspace"]["id"].as_int();
    if (c.cls.empty() && c.title.empty()) continue;
    v.push_back(std::move(c));
  }
  return v;
}
std::map<std::string, int> Hypr::parse_monitors_active(const Json& j, std::string& focused) {
  std::map<std::string, int> m;
  for (auto& e : j.arr()) {
    m[e["name"].as_str()] = e["activeWorkspace"]["id"].as_int();
    if (e["focused"].as_bool()) focused = e["name"].as_str();
  }
  return m;
}

int Hypr::active_workspace(const std::string& monitor) const {
  if (!monitor.empty()) {
    auto it = monitor_ws_.find(monitor);
    if (it != monitor_ws_.end()) return it->second;
  }
  auto it = monitor_ws_.find(focused_monitor_);
  return it == monitor_ws_.end() ? 1 : it->second;
}

// ---- refresh ------------------------------------------------------------------------------------------------------
void Hypr::refresh_workspaces() {
  std::string out;
  if (request("j/workspaces", out))
    if (auto j = Json::parse(out)) workspaces_ = parse_workspaces(*j);
  if (request("j/monitors", out))
    if (auto j = Json::parse(out)) monitor_ws_ = parse_monitors_active(*j, focused_monitor_);
}
void Hypr::refresh_clients() {
  std::string out;
  if (request("j/clients", out))
    if (auto j = Json::parse(out)) clients_ = parse_clients(*j);
}
void Hypr::refresh_active() {
  std::string out;
  if (request("j/activewindow", out)) {
    if (auto j = Json::parse(out)) {
      title_ = (*j)["title"].as_str();
      class_ = (*j)["class"].as_str();
    } else {
      title_.clear();
      class_.clear();
    }
  }
}
void Hypr::refresh_all() {
  refresh_workspaces();
  refresh_clients();
  refresh_active();
  changed.emit();
  title_changed.emit();
  clients_changed.emit();
}

void Hypr::on_events_readable() {
  char b[4096];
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
  if (buf_.size() > 1 << 20) buf_.clear();  // garbage guard
}

void Hypr::handle_event_line(const std::string& line) {
  std::string name, data;
  if (!parse_event(line, name, data)) return;
  // Refreshes are debounced: a workspace switch typically produces 3-4 events within a millisecond.
  auto soon = [this](bool ws, bool clients, bool active) {
    static bool w, c, a;
    w |= ws, c |= clients, a |= active;
    if (debounce_) return;
    debounce_ = loop_.add_timer(8, 0, [this] {
      debounce_ = 0;
      bool dw = w, dc = c, da = a;
      w = c = a = false;
      if (dw) {
        refresh_workspaces();
        changed.emit();
      }
      if (dc) {
        refresh_clients();
        clients_changed.emit();
      }
      if (da || dw) {
        std::string ot = title_;
        refresh_active();
        if (ot != title_) title_changed.emit();
      }
    }, 4);
  };
  if (name == "workspacev2" || name == "createworkspacev2" || name == "destroyworkspacev2" || name == "moveworkspacev2" ||
      name == "renameworkspace" || name == "focusedmonv2" || name == "monitoraddedv2" || name == "monitorremovedv2")
    soon(true, false, true);
  else if (name == "activewindowv2" || name == "windowtitlev2") soon(false, false, true);
  else if (name == "openwindow" || name == "closewindow" || name == "movewindowv2") soon(true, true, true);
  else if (name == "configreloaded") reloaded.emit();
}

}  // namespace ps
