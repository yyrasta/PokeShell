<div align="center">

# PokeShell

**A lightweight, native desktop shell for Hyprland, with a creature-collector soul.**

Bar · Launcher · Notifications · Control Center · OSD · Lock Screen · Wallpapers · Themes · 4 Layouts

C++20 · Cairo + Pango · Wayland (layer-shell) · single binary · no Electron, no web view, no Python/JS at runtime

<img src="docs/screenshots/layout-island.png" width="780" alt="Floating Island layout">

</div>

---

## Why

Most shells for Hyprland are a web runtime or a heavy toolkit wearing a bar costume.
PokeShell is one small native binary with its own retained widget tree, drawn with Cairo/Pango onto `wl_shm`.
It sleeps in `epoll_wait(-1)` when nothing is happening. Timers exist only while something animates.

| Target | Measured* | Goal |
|---|---|---|
| Cold start to ready | **30 ms** | < 300 ms |
| Idle wakeups | **0 / 30 s** | ~0 |
| Idle CPU | **~0 %** | ~0 % |
| Memory (PSS / RSS) | **15.9 MB / 25 MB** | < 60 MB |
| Stripped binary | **0.9 MB** | < 15 MB |

\*Headless sway, software rendering, 1366×768, one output, no audio server. Real Hyprland on real hardware is **not yet measured**. Treat these as a baseline, not a promise.

## Features

- **Bar**: Roman-numeral workspace pills, clock, window title, network, volume, battery, notification bell, control-center button and a little companion creature. Four presets: **Floating Island**, **Classic Dock**, **Sidebar**, **Minimal**. Switch live.
- **Launcher**: glass card with category sidebar, icon grid, favorites (`dock_pinned`) and recents, fuzzy search, `>` to run a command. Arrow keys, Tab (category), Enter, Esc. Real icons: freedesktop icon themes incl. SVG (librsvg).
- **Notification daemon**: implements `org.freedesktop.Notifications` natively (actions, urgency, Do Not Disturb, history in the control center).
- **Control Center**: Wi-Fi and Bluetooth (BlueZ) cards, battery, volume/brightness sliders, DND and power-mode toggles, notification list, power row.
- **Settings app** (`SUPER+I` / `pokeshell ctl settings toggle`): theme, accent colour, icon theme, corner radius, transparency, blur, shadows, animation speed, bar layout/size, workspace style, clock/date format, per-module visibility, panel and text size, terminal, timeouts. Applies live and persists to `state.toml`; no config editing, no C++.
- **OSD**: volume and brightness popups.
- **Lock screen**: `ext-session-lock-v1` + PAM. A separate short-lived process, so a shell crash never unlocks your session.
- **Wallpapers + themes**: data-driven TOML themes (design tokens) and layouts. Nine themes included: *Catppuccin Mocha* (default, with an original midnight-Japan wallpaper), *Catppuccin Latte*, *Nord*, *Tokyo Night*, *Rosé Pine*, *Gruvbox*, *Dracula*, *Ember Night*, *Tidepool*, *Meadow Day*.
- **Sprite packs**: pluggable pixel-art packs for the companion creature. All art is original.
- **Graceful failure**: no PulseAudio? No battery? Another notification daemon running? That module just turns itself off and logs why.

<div align="center">
<img src="docs/screenshots/layout-dock.png" width="380"> <img src="docs/screenshots/layout-sidebar.png" width="380">
<img src="docs/screenshots/panel.png" width="380"> <img src="docs/screenshots/launcher.png" width="380">
<img src="docs/screenshots/lock.png" width="380"> <img src="docs/screenshots/layout-minimal.png" width="380">
</div>

## Requirements

- Hyprland (any version with `wlr-layer-shell`; the bundled test config targets **0.55+ Lua config**)
- A compositor that supports `ext-session-lock-v1` for the lock screen
- Optional: PulseAudio/PipeWire-pulse (volume), NetworkManager, power-profiles-daemon, logind (brightness)

## Install

```bash
git clone https://github.com/yyrasta/PokeShell.git
cd PokeShell
./install.sh
```

The script detects Fedora / Arch / Debian-family, installs build dependencies, builds, runs the unit tests,
installs to `/usr/local` (uses `sudo` only for that), and drops a **separate** Hyprland config at
`~/.config/hypr/hyprland-pokeshell.lua`. It never edits your existing Hyprland or Noctalia files.

Unit tests need `doctest` (optional; the build skips them if it is missing).
Options: `--prefix DIR`, `--no-deps`, `--no-config`, `--debug`, `--uninstall`.

<details><summary>Manual build</summary>

```bash
# Fedora
sudo dnf install cmake gcc-c++ ninja-build pkgconf-pkg-config wayland-devel wayland-protocols-devel \
  libxkbcommon-devel pango-devel cairo-devel fontconfig-devel systemd-devel pulseaudio-libs-devel \
  pam-devel tomlplusplus-devel stb_image-devel
cmake -S . -B build -G Ninja && cmake --build build && ctest --test-dir build
sudo cmake --install build
```
Arch / Fedora / Nix packaging files live in `packaging/`.
</details>

## Try it without touching Noctalia

You already run Noctalia? Good. Don't replace it. Start PokeShell with its **own** Hyprland config:

```bash
Hyprland -c ~/.config/hypr/hyprland-pokeshell.lua
```

- **From a TTY** (Ctrl+Alt+F3, log in, run the line above): a clean PokeShell-only session. Noctalia is not started because it is not in this config.
- **Inside your current session** (niri etc.): Hyprland opens as a nested window. Handy for a first look. Noctalia still owns notifications in that case, so PokeShell logs a warning and runs without its notification daemon.

Your normal login keeps working exactly as before.

To use PokeShell as your daily shell later: copy the `exec`, layer-rule and keybind parts of
`packaging/hyprland/hyprland-pokeshell.lua` into your own config and remove the Noctalia lines.

## Keybinds (test config)

| Keys | Action |
|---|---|
| `SUPER + SPACE` | Launcher |
| `SUPER + N` | Control Center |
| `SUPER + I` | Settings |
| `SUPER + SHIFT + L` | Lock screen |
| `SUPER + D` | Do Not Disturb |
| `SUPER + SHIFT + W` | Next wallpaper |
| `SUPER + SHIFT/CTRL/ALT + T` | Theme: Catppuccin Mocha / Tokyo Night / Catppuccin Latte |
| `SUPER + ALT + 1…4` | Layout: Island / Dock / Sidebar / Minimal |
| `SUPER + ALT + R` | Reload PokeShell config |
| `SUPER + RETURN / E / B` | Terminal / files / browser (edit at top of the file) |
| Volume / brightness keys | Handled by PokeShell with an OSD |

## Control CLI

`pokeshell ctl <group> <action> [key=value ...]`: everything the UI does is scriptable.

```bash
pokeshell ctl launcher toggle
pokeshell ctl layout set name=dock
pokeshell ctl theme set name=tidepool
pokeshell ctl wallpaper next
pokeshell ctl volume up
pokeshell ctl notify app=Test summary="Hello" body="from the CLI"
pokeshell ctl status        # memory, wakeups, timers, outputs
pokeshell ctl commands      # full list
```

## Configuration

User config lives in `~/.config/pokeshell/config.toml` (see [`config.example.toml`](config.example.toml)).
Themes, layouts and sprite packs are plain data: drop your own into `~/.config/pokeshell/{themes,layouts}` or
`~/.local/share/pokeshell/assets/sprites`. Everything the settings app changes (theme, accent, radius, opacity, layout, sizes, hidden modules, …) persists in `~/.local/state/pokeshell/state.toml` and wins over `config.toml`; delete a line there to fall back.

Search order: user config → user data → `$POKESHELL_DATA` → `/usr/local/share/pokeshell` → `/usr/share/pokeshell`.

## Troubleshooting

| Problem | Fix |
|---|---|
| No notifications | Another daemon (Noctalia, mako, dunst) owns the bus name. Run only one. |
| Lock screen: wrong password always | Check `/etc/pam.d/pokeshell` exists (installer creates it). |
| Stuck on a red screen after a lock crash | Set `allow_session_lock_restore = true` in Hyprland `misc` (already in the test config), then run `pokeshell lock` again. |
| No volume widget | No PulseAudio/pipewire-pulse socket; the module disables itself. |
| Text looks wrong | Inter is bundled. Other fonts come from fontconfig; check `fc-match`. |
| Something broke | `pokeshell ctl status` and the terminal output, then open an issue. |

## Status: honest version

Verified in a headless sway session with a fake Hyprland IPC: 21 unit tests, integration checks (launcher keyboard navigation, settings persistence, toasts, DND, lock/unlock), ASan/UBSan clean, visual checks of the bar layouts, launcher, control center and settings. Measured idle (bar only): 0 wakeups / 30 s, ~29 MB PSS, ~33 ms to ready, 1.1 MB stripped binary. Toasts and OSD are restyled with the new tokens but do not fade yet.

**Not yet verified on real hardware**: real Hyprland + GPU, multi-monitor, audio, battery, brightness, NetworkManager, power profiles, real-user PAM, Devanagari/emoji text.
**Not implemented yet**: idle auto-lock (use hypridle + `pokeshell lock`), system tray, MPRIS, non-Hyprland workspace backends.

## Architecture (short)

```
core/      event loop (epoll + coalescing timerfd), JSON, config, util
ipc/       shell control socket (JSON lines) used by `pokeshell ctl`
services/  hyprland IPC, apps, battery, audio, notifd (sd-bus), sysinfo
ui/        Wayland display/surfaces (fractional scale, damage tracking), painter, widgets
modules/   bar, launcher, panel, overlays (OSD/toasts), wallpaper, lock
themes/ layouts/ assets/   data, not code
```

One thread, one `epoll_wait(-1)`; the only extra thread is libpulse's mainloop (wakes the loop via an eventfd) and the PAM check in the lock process.
Design notes: [`docs/phase1-architecture.md`](docs/phase1-architecture.md), [`docs/research.md`](docs/research.md).

## Development

```bash
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Debug && cmake --build build
tools/dev-session.sh          # private headless sway + fake Hyprland + the shell
python3 tools/integration.py  # integration checks
tools/shots.sh /tmp/shots     # screenshots of every UI state
```

## Legal

PokeShell is an independent project. It is **not** affiliated with, endorsed by, or derived from Nintendo, Game Freak, The Pokémon Company or any of their works. All sprites, names, wallpapers and sounds are original. Bundled font: [Inter](https://rsms.me/inter/) (SIL OFL 1.1). Code: MIT, see [LICENSE](LICENSE).
