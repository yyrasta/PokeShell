// SPDX-License-Identifier: MIT
#include "ipc/ipc.hpp"

#include <fcntl.h>
#include <poll.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>

#include <cerrno>
#include <cstring>

namespace ps {

std::string ipc_socket_path() {
  return runtime_dir() + "/pokeshell/" + env_or("WAYLAND_DISPLAY", "wayland-0") + ".sock";
}

IpcServer::~IpcServer() {
  if (listen_) {
    loop_.remove_fd(listen_.get());
    ::unlink(path_.c_str());
  }
}

std::vector<std::string> IpcServer::commands() const {
  std::vector<std::string> v;
  for (auto& [k, h] : handlers_) v.push_back(k);
  return v;
}

std::string IpcServer::handle_line(const std::string& line) {
  Json reply;
  auto req = Json::parse(line);
  if (!req || !req->is_obj()) {
    reply.set("ok", false);
    reply.set("error", "malformed request: expected a JSON object");
    return reply.dump();
  }
  const std::string& cmd = (*req)["cmd"].as_str();
  auto it = handlers_.find(cmd);
  if (it == handlers_.end()) {
    reply.set("ok", false);
    reply.set("error", "unknown command '" + cmd + "'");
    return reply.dump();
  }
  try {
    Json data = it->second((*req)["args"]);
    reply.set("ok", true);
    reply.set("data", std::move(data));
  } catch (const std::exception& e) {
    reply.set("ok", false);
    reply.set("error", e.what());
  }
  return reply.dump();
}

bool IpcServer::start(const std::string& path) {
  path_ = path;
  size_t slash = path.rfind('/');
  std::string dir = path.substr(0, slash);
  ::mkdir(dir.c_str(), 0700);
  if (path.size() >= sizeof(sockaddr_un::sun_path)) return false;
  // A stale socket from a crashed instance is removed only if nobody answers on it.
  {
    Fd probe(socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0));
    sockaddr_un a{};
    a.sun_family = AF_UNIX;
    std::strncpy(a.sun_path, path.c_str(), sizeof(a.sun_path) - 1);
    if (::connect(probe.get(), reinterpret_cast<sockaddr*>(&a), sizeof a) == 0) {
      LOGE("ipc", "another pokeshell is already running on %s", path.c_str());
      return false;
    }
    ::unlink(path.c_str());
  }
  Fd s(socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0));
  sockaddr_un a{};
  a.sun_family = AF_UNIX;
  std::strncpy(a.sun_path, path.c_str(), sizeof(a.sun_path) - 1);
  mode_t old = umask(0177);
  int r = ::bind(s.get(), reinterpret_cast<sockaddr*>(&a), sizeof a);
  umask(old);
  if (r < 0 || ::listen(s.get(), 8) < 0) {
    LOGE("ipc", "bind %s: %s", path.c_str(), strerror(errno));
    return false;
  }
  listen_ = std::move(s);
  loop_.add_fd(listen_.get(), EPOLLIN, [this](uint32_t) { accept_one(); });
  return true;
}

void IpcServer::accept_one() {
  for (;;) {
    int c = accept4(listen_.get(), nullptr, nullptr, SOCK_CLOEXEC | SOCK_NONBLOCK);
    if (c < 0) return;
    auto buf = std::make_shared<std::string>();
    loop_.add_fd(c, EPOLLIN, [this, c, buf](uint32_t ev) {
      char b[4096];
      bool eof = false;
      for (;;) {
        ssize_t n = ::read(c, b, sizeof b);
        if (n > 0) buf->append(b, size_t(n));
        else if (n == 0) { eof = true; break; }
        else break;
      }
      size_t nl = buf->find('\n');
      if (nl != std::string::npos || eof || buf->size() > (1u << 20) || (ev & (EPOLLHUP | EPOLLERR))) {
        std::string line = buf->substr(0, nl == std::string::npos ? buf->size() : nl);
        std::string out = line.empty() ? "" : handle_line(line) + "\n";
        loop_.remove_fd(c);
        size_t off = 0;
        while (off < out.size()) {
          ssize_t w = ::write(c, out.data() + off, out.size() - off);
          if (w <= 0) break;
          off += size_t(w);
        }
        ::close(c);
      }
    });
  }
}

bool ipc_request(const std::string& path, const Json& req, Json& reply, int timeout_ms) {
  Fd fd(socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0));
  sockaddr_un a{};
  a.sun_family = AF_UNIX;
  if (path.size() >= sizeof a.sun_path) return false;
  std::strncpy(a.sun_path, path.c_str(), sizeof(a.sun_path) - 1);
  if (::connect(fd.get(), reinterpret_cast<sockaddr*>(&a), sizeof a) < 0) return false;
  std::string out = req.dump() + "\n";
  if (::write(fd.get(), out.data(), out.size()) != ssize_t(out.size())) return false;
  std::string in;
  for (;;) {
    pollfd p{fd.get(), POLLIN, 0};
    if (poll(&p, 1, timeout_ms) <= 0) return false;
    char b[4096];
    ssize_t n = ::read(fd.get(), b, sizeof b);
    if (n <= 0) break;
    in.append(b, size_t(n));
    if (in.find('\n') != std::string::npos) break;
  }
  auto j = Json::parse(in);
  if (!j) return false;
  reply = std::move(*j);
  return true;
}

}  // namespace ps
