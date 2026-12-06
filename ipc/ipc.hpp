// SPDX-License-Identifier: MIT
// Shell control socket: newline-delimited JSON, one request and one response per connection.
//   -> {"cmd":"theme.set","args":{"name":"tidepool"}}
//   <- {"ok":true,"data":{...}}   |   {"ok":false,"error":"..."}
// Socket path: $XDG_RUNTIME_DIR/pokeshell/<WAYLAND_DISPLAY>.sock (mode 0600 inside a 0700 directory).
#pragma once
#include <functional>
#include <map>
#include <string>

#include "core/json.hpp"
#include "core/loop.hpp"

namespace ps {

class IpcServer {
 public:
  using Handler = std::function<Json(const Json& args)>;
  explicit IpcServer(EventLoop& loop) : loop_(loop) {}
  ~IpcServer();
  bool start(const std::string& path);
  void on(const std::string& cmd, Handler h) { handlers_[cmd] = std::move(h); }
  // Pure: used by the socket path and by unit tests.
  std::string handle_line(const std::string& line);
  std::vector<std::string> commands() const;

 private:
  void accept_one();
  EventLoop& loop_;
  Fd listen_;
  std::string path_;
  std::map<std::string, Handler> handlers_;
};

std::string ipc_socket_path();
// Blocking client used by `pokeshell ctl`. Returns false if the daemon is not reachable.
bool ipc_request(const std::string& path, const Json& req, Json& reply, int timeout_ms = 2000);

}  // namespace ps
