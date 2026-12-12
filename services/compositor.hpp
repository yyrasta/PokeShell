// SPDX-License-Identifier: MIT
// What the shell needs from the compositor: workspaces, windows, the focused window, and three actions.
// Backends: Hypr (Hyprland IPC), Niri (niri IPC). Everything else in PokeShell talks to this interface only.
#pragma once
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "core/signal.hpp"

namespace ps {

class EventLoop;

struct CompWorkspace {
  int id = 0;             // number shown in the bar. Hyprland: workspace id. niri: index on its output (1-based)
  uint64_t native = 0;    // id used to switch to it (Hyprland: same as id, niri: global workspace id)
  std::string name, monitor;
  int windows = 0;
  bool active = false;    // visible on its output
};
struct CompClient {
  std::string address;    // Hyprland: 0x... address. niri: decimal window id
  std::string cls, title;
  int workspace = 0;
  bool focused = false;
};

class Compositor {
 public:
  virtual ~Compositor() = default;
  virtual const char* name() const = 0;
  virtual bool connect() = 0;  // false when the compositor's IPC is not reachable
  virtual bool available() const = 0;

  Signal changed;         // workspaces / active workspace / focus
  Signal title_changed;   // active window title
  Signal clients_changed;
  Signal reloaded;        // compositor config reloaded (Hyprland) -> PokeShell re-reads its own config too

  virtual const std::vector<CompWorkspace>& workspaces() const = 0;
  virtual int active_workspace(const std::string& monitor = "") const = 0;
  virtual const std::string& active_title() const = 0;
  virtual const std::string& active_class() const = 0;
  virtual const std::vector<CompClient>& clients() const = 0;

  virtual bool focus_workspace(const CompWorkspace& w) = 0;
  virtual bool focus_workspace_number(int n, const std::string& monitor) = 0;  // for workspaces that do not exist yet
  virtual bool focus_client(const std::string& address) = 0;
  virtual bool quit() = 0;  // end the session (logout)
  // niri: every output has its own workspace stack (idx 1..N). Hyprland: workspace ids are global.
  virtual bool per_output_workspaces() const { return false; }
};

// Picks a backend: cfg value "auto" | "niri" | "hyprland". Auto prefers whichever IPC environment variable is set.
std::unique_ptr<Compositor> make_compositor(EventLoop& loop, const std::string& pref);

}  // namespace ps
