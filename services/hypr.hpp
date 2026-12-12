// SPDX-License-Identifier: MIT
// Hyprland IPC client. Requests: connect, write, shutdown(WR), read to EOF, close (an unclosed request socket freezes
// Hyprland for up to 5 s). Events: line stream on .socket2.sock, "name>>data".
#pragma once
#include <map>
#include <string>
#include <vector>

#include "core/json.hpp"
#include "core/loop.hpp"
#include "core/signal.hpp"
#include "services/compositor.hpp"

namespace ps {

using HyprWorkspace = CompWorkspace;
using HyprClient = CompClient;

class Hypr : public Compositor {
 public:
  explicit Hypr(EventLoop& loop) : loop_(loop) {}
  ~Hypr() override;
  const char* name() const override { return "hyprland"; }
  bool connect() override;  // false when HYPRLAND_INSTANCE_SIGNATURE is unset or sockets are missing
  bool available() const override { return events_fd_.get() >= 0; }

  const std::vector<HyprWorkspace>& workspaces() const override { return workspaces_; }
  int active_workspace(const std::string& monitor = "") const override;
  const std::string& active_title() const override { return title_; }
  const std::string& active_class() const override { return class_; }
  const std::vector<HyprClient>& clients() const override { return clients_; }

  bool focus_workspace(const CompWorkspace& w) override { return dispatch("workspace " + std::to_string(w.id)); }
  bool focus_workspace_number(int n, const std::string&) override { return dispatch("workspace " + std::to_string(n)); }
  bool focus_client(const std::string& address) override { return dispatch("focuswindow address:" + address); }
  bool quit() override { return dispatch("exit"); }

  bool dispatch(const std::string& cmd);                // e.g. "workspace 3"
  bool request(const std::string& cmd, std::string& out);  // blocking, short; used for refreshes
  void refresh_all();

  // Pure parsing helpers (unit-tested)
  static bool parse_event(const std::string& line, std::string& name, std::string& data);
  static std::vector<HyprWorkspace> parse_workspaces(const Json& j);
  static std::vector<HyprClient> parse_clients(const Json& j);
  static std::map<std::string, int> parse_monitors_active(const Json& j, std::string& focused);

  // test seam: process one event line as if it arrived on the socket
  void handle_event_line(const std::string& line);

 private:
  void on_events_readable();
  void refresh_workspaces();
  void refresh_clients();
  void refresh_active();
  std::string sock_path(const char* which) const;

  EventLoop& loop_;
  Fd events_fd_;
  std::string buf_;
  std::vector<HyprWorkspace> workspaces_;
  std::vector<HyprClient> clients_;
  std::map<std::string, int> monitor_ws_;
  std::string focused_monitor_, title_, class_;
  EventLoop::TimerId debounce_ = 0;
};

}  // namespace ps
