// SPDX-License-Identifier: MIT
// niri IPC client. One long-lived connection runs `"EventStream"` (niri pushes the full state first, then updates), and
// short request connections send actions. Protocol: one JSON value per line, replies {"Ok":..} / {"Err":".."}.
#pragma once
#include <map>
#include <optional>
#include <string>
#include <vector>

#include "core/json.hpp"
#include "core/loop.hpp"
#include "services/compositor.hpp"

namespace ps {

class Niri : public Compositor {
 public:
  explicit Niri(EventLoop& loop) : loop_(loop) {}
  ~Niri() override;
  const char* name() const override { return "niri"; }
  bool connect() override;  // false when NIRI_SOCKET is unset or unreachable
  bool available() const override { return events_fd_.get() >= 0 || test_mode_; }
  bool per_output_workspaces() const override { return true; }

  Signal config_loaded;  // niri reloaded config.kdl (check config_failed())
  bool config_failed() const { return config_failed_; }

  const std::vector<CompWorkspace>& workspaces() const override { return workspaces_; }
  int active_workspace(const std::string& monitor = "") const override;
  const std::string& active_title() const override { return title_; }
  const std::string& active_class() const override { return class_; }
  const std::vector<CompClient>& clients() const override { return clients_; }

  bool focus_workspace(const CompWorkspace& w) override;
  bool focus_workspace_number(int n, const std::string& monitor) override;
  bool focus_client(const std::string& address) override;
  bool quit() override;

  // Blocking, short: sends one request, returns the parsed reply. Also used by the settings engine (outputs, version).
  std::optional<Json> request(const Json& req);
  std::vector<CompOutput> outputs() override;
  bool set_output(const std::string& name, const std::string& field, const std::string& value, std::string& err) override;

  // Pure state machine, unit-tested: feed one line of the event stream.
  void handle_event_line(const std::string& line);
  void enable_test_mode() { test_mode_ = true; }

 private:
  struct Ws {
    uint64_t id = 0;
    int idx = 0;
    std::string name, output;
    bool active = false, focused = false;
  };
  struct Win {
    uint64_t id = 0;
    std::string title, app_id;
    uint64_t ws = 0;
    bool focused = false;
  };
  void on_readable();
  void apply(const std::string& kind, const Json& body);
  void derive();
  void schedule(bool ws, bool title, bool clients);
  static Ws parse_ws(const Json& j);
  static Win parse_win(const Json& j);

  EventLoop& loop_;
  Fd events_fd_;
  bool test_mode_ = false, config_failed_ = false;
  std::string buf_;
  std::vector<Ws> raw_ws_;
  std::map<uint64_t, Win> wins_;
  std::vector<CompWorkspace> workspaces_;
  std::vector<CompClient> clients_;
  std::string title_, class_;
  bool pend_ws_ = false, pend_title_ = false, pend_clients_ = false;
  EventLoop::TimerId debounce_ = 0;
};

}  // namespace ps
