// SPDX-License-Identifier: MIT
#include <signal.h>
#include <sys/signalfd.h>

#include <cstdio>
#include <cstring>
#include <string>

#include "ipc/ipc.hpp"
#include "modules/lock.hpp"
#include "modules/shell.hpp"

using namespace ps;

static const char* kHelp =
    "pokeshell - a small native desktop shell for niri and Hyprland\n\n"
    "  pokeshell                 run the shell (bar, launcher, notifications, control centre, OSD, wallpaper)\n"
    "  pokeshell lock            lock the session now (ext-session-lock-v1 + PAM)\n"
    "  pokeshell ctl <cmd...> [key=value ...]\n"
    "                            talk to the running shell, e.g.\n"
    "                              pokeshell ctl launcher toggle\n"
    "                              pokeshell ctl theme set name=tidepool\n"
    "                              pokeshell ctl volume up step=5\n"
    "                              pokeshell ctl notify summary=Hello body=World\n"
    "                              pokeshell ctl status\n"
    "  pokeshell --version | --help\n"
    "Environment: POKESHELL_DATA (extra data dir), POKESHELL_LOG=debug\n";

static int cmd_ctl(int argc, char** argv) {
  std::string cmd;
  Json args;
  args.obj_mut();
  for (int i = 2; i < argc; ++i) {
    std::string a = argv[i];
    size_t eq = a.find('=');
    if (eq == std::string::npos) {
      cmd += (cmd.empty() ? "" : ".") + a;
      continue;
    }
    std::string k = a.substr(0, eq), v = a.substr(eq + 1);
    char* end = nullptr;
    double d = std::strtod(v.c_str(), &end);
    if (v == "true" || v == "false") args.set(k, v == "true");
    else if (!v.empty() && end && *end == 0) args.set(k, d);
    else args.set(k, v);
  }
  if (cmd.empty()) {
    std::fputs(kHelp, stderr);
    return 2;
  }
  Json req, reply;
  req.set("cmd", cmd);
  req.set("args", args);
  if (!ipc_request(ipc_socket_path(), req, reply)) {
    std::fprintf(stderr, "pokeshell: no shell running on %s\n", ipc_socket_path().c_str());
    return 1;
  }
  if (!reply["ok"].as_bool()) {
    std::fprintf(stderr, "pokeshell: %s\n", reply["error"].as_str().c_str());
    return 1;
  }
  const Json& d = reply["data"];
  if (d.is_str()) std::printf("%s\n", d.as_str().c_str());
  else if (!d.is_null() && !(d.is_bool() && d.as_bool())) std::printf("%s\n", d.dump().c_str());
  return 0;
}

int main(int argc, char** argv) {
  if (argc >= 2) {
    std::string a = argv[1];
    if (a == "--help" || a == "-h") return std::fputs(kHelp, stdout), 0;
    if (a == "--version") return std::puts("pokeshell 0.1.0"), 0;
    if (a == "ctl") return cmd_ctl(argc, argv);
    if (a == "lock") {
      if (env_or("POKESHELL_LOG", "") == "debug") log_set_level(LogLevel::Debug);
      return lock_main(default_paths());
    }
    std::fprintf(stderr, "unknown argument '%s'\n%s", a.c_str(), kHelp);
    return 2;
  }
  if (env_or("POKESHELL_LOG", "") == "debug") log_set_level(LogLevel::Debug);
  signal(SIGPIPE, SIG_IGN);
  sigset_t set;
  sigemptyset(&set);
  sigaddset(&set, SIGTERM);
  sigaddset(&set, SIGINT);
  sigaddset(&set, SIGHUP);
  sigprocmask(SIG_BLOCK, &set, nullptr);  // before any thread (libpulse) is created
  EventLoop loop;
  int sfd = signalfd(-1, &set, SFD_CLOEXEC | SFD_NONBLOCK);
  Display dpy(loop);
  if (!dpy.connect()) {
    std::fprintf(stderr, "pokeshell: cannot connect to a Wayland compositor with wlr-layer-shell (WAYLAND_DISPLAY=%s)\n",
                 env_or("WAYLAND_DISPLAY", "unset").c_str());
    return 2;
  }
  Shell shell(loop, dpy, default_paths());
  if (!shell.init()) return 1;
  loop.add_fd(sfd, EPOLLIN, [&](uint32_t) {
    signalfd_siginfo si;
    while (read(sfd, &si, sizeof si) == ssize_t(sizeof si)) {
      if (si.ssi_signo == SIGHUP) loop.defer([&] { shell.reload(); });
      else loop.quit(0);
    }
  });
  LOGI("shell", "started: %zu output(s), compositor=%s connected=%d", dpy.outputs.size(), shell.comp().name(), int(shell.comp().available()));
  std::fputs("READY\n", stdout);
  std::fflush(stdout);
  loop.run();
  return 0;
}
