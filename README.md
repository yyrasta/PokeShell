<div align="center">

<img src="https://raw.githubusercontent.com/yyrasta/PokeShell/main/docs/banner.jpg" alt="PokeShell" width="100%">

<br>

[![Hyprland](https://img.shields.io/badge/Hyprland-0.55%2B-89b4fa?style=for-the-badge&labelColor=1e1e2e)](https://hyprland.org)
[![C++20](https://img.shields.io/badge/C%2B%2B-20-b4befe?style=for-the-badge&labelColor=1e1e2e)](#architecture-short)
[![Wayland](https://img.shields.io/badge/Wayland-layer--shell-cba6f7?style=for-the-badge&labelColor=1e1e2e)](#architecture-short)
[![License](https://img.shields.io/badge/license-MIT-a6e3a1?style=for-the-badge&labelColor=1e1e2e)](LICENSE)
[![Idle](https://img.shields.io/badge/idle_wakeups-0-f9e2af?style=for-the-badge&labelColor=1e1e2e)](#-performance-and-honest-status)
[![RAM](https://img.shields.io/badge/RAM-~29_MB-f38ba8?style=for-the-badge&labelColor=1e1e2e)](#-performance-and-honest-status)

**Bar · Launcher · Control Center · Notifications · OSD · Lock Screen · Wallpapers · Settings app**

*One small native binary. No Electron, no web view, no Python/JS at runtime.*

<br>

<img src="https://raw.githubusercontent.com/yyrasta/PokeShell/main/docs/screenshots/layout-island.jpg" alt="Floating Island layout" width="88%">

</div>

<br>

## ⚡ Jump to your distro

<div align="center">

| 🎩 Fedora | 🦎 openSUSE | 🏹 Arch | 🌀 Debian / Ubuntu | ❄️ Nix |
|:---:|:---:|:---:|:---:|:---:|
| [**Go →**](#fedora) | [**Go →**](#opensuse-tumbleweed--slowroll) | [**Go →**](#arch--manjaro--endeavouros) | [**Go →**](#debian--ubuntu) | [**Go →**](#nix) |

**Don't care, just want it working?** &nbsp;→&nbsp; [**Quick start: 3 commands**](#-quick-start-3-commands)

</div>

---

## ✨ What is this

Most Hyprland shells are a web runtime or a heavy toolkit wearing a bar costume. PokeShell is **one native binary** with its own widget tree, drawn with Cairo/Pango. It sleeps in `epoll_wait(-1)` when nothing happens, and animation timers exist only while something is animating.

| You get | Details |
|---|---|
| **Top bar** | Roman-numeral workspace pills (I, II, IV…), centred clock, window title, network, volume, battery, notification bell, control button, companion creature. 4 layouts: **Floating Island**, **Classic Dock**, **Sidebar**, **Minimal**. |
| **Launcher** | Glass card: category sidebar, icon grid, **Favorites** and **Recent**, fuzzy search, `>cmd` to run commands. Fully keyboard-driven. Real icons from your icon theme, including SVG. |
| **Control Center** | **Wi-Fi** and **Bluetooth** cards, battery, volume and brightness sliders, Do Not Disturb, power profile, notification history, lock/suspend/logout/reboot/power-off. |
| **Settings app** | Change theme, accent colour, icon theme, corner radius, transparency, blur, shadows, animation speed, bar layout and size, workspace style, clock format, which bar modules show, text and panel size. Live, no restart, no file editing. |
| **Notifications + OSD** | Built-in `org.freedesktop.Notifications` daemon (actions, urgency, DND). Volume/brightness popups. |
| **Lock screen** | `ext-session-lock-v1` + PAM, in a separate short-lived process: if the shell crashes your session stays locked. |
| **Themes** | 10 included: *Catppuccin Mocha* (default), *Catppuccin Latte*, *Nord*, *Tokyo Night*, *Rosé Pine*, *Gruvbox*, *Dracula*, *Ember Night*, *Tidepool*, *Meadow Day*. Two original wallpapers (midnight lake with torii, sakura dawn). |

All art is original. No Nintendo/Pokémon assets.

## 🖼️ Screenshots

<div align="center">

| Launcher | Control Center |
|:---:|:---:|
| <img src="https://raw.githubusercontent.com/yyrasta/PokeShell/main/docs/screenshots/launcher.jpg" width="440"> | <img src="https://raw.githubusercontent.com/yyrasta/PokeShell/main/docs/screenshots/panel.jpg" width="440"> |
| **Settings app** | **Classic Dock** |
| <img src="https://raw.githubusercontent.com/yyrasta/PokeShell/main/docs/screenshots/settings.jpg" width="440"> | <img src="https://raw.githubusercontent.com/yyrasta/PokeShell/main/docs/screenshots/layout-dock.jpg" width="440"> |

<details>
<summary><b>More layouts</b> (Sidebar, Minimal)</summary>
<br>

| Sidebar | Minimal |
|:---:|:---:|
| <img src="https://raw.githubusercontent.com/yyrasta/PokeShell/main/docs/screenshots/layout-sidebar.jpg" width="440"> | <img src="https://raw.githubusercontent.com/yyrasta/PokeShell/main/docs/screenshots/layout-minimal.jpg" width="440"> |

</details>

<sub>Rendered in a headless test compositor, so Wi-Fi/Bluetooth/battery cards say "unavailable" here. On a real laptop they show live state.</sub>

</div>

### Four bar profiles

| Floating Capsule (default) | Segmented Editorial |
|---|---|
| <img src="https://raw.githubusercontent.com/yyrasta/PokeShell/main/docs/screenshots/profile-capsule.jpg" width="100%"> | <img src="https://raw.githubusercontent.com/yyrasta/PokeShell/main/docs/screenshots/profile-editorial.jpg" width="100%"> |
| **Vertical Rail** | **Bottom Dock Bar** |
| <img src="https://raw.githubusercontent.com/yyrasta/PokeShell/main/docs/screenshots/profile-rail.jpg" width="100%"> | <img src="https://raw.githubusercontent.com/yyrasta/PokeShell/main/docs/screenshots/profile-dockbar.jpg" width="100%"> |

Switch with `pokeshell ctl layout set name=capsule|editorial|rail|dockbar`. New modules: `clock_big`, `media` (any MPRIS player, event driven; bind media keys to `pokeshell ctl media playpause|next|previous`), `sysmon` (CPU/RAM; the only module with a 2 s timer, and only in layouts that include it) and `bluetooth`.

## 🚀 Quick start (3 commands)

You need **Hyprland**, **git**, and a normal user account with `sudo`. Then:

```bash
git clone https://github.com/yyrasta/PokeShell.git
cd PokeShell
./install.sh
```

`install.sh` detects Fedora, openSUSE, Arch and Debian/Ubuntu families, installs the build dependencies, builds, installs to `/usr/local`, and drops a **separate** Hyprland config at `~/.config/hypr/hyprland-pokeshell.lua`. It never edits your existing Hyprland files.

Then start it (see [Run it](#️-run-it)):

```bash
Hyprland -c ~/.config/hypr/hyprland-pokeshell.lua
```

Installer options: `--prefix DIR` · `--no-deps` (you installed dependencies yourself) · `--no-config` · `--debug` · `--uninstall`.

> [!NOTE]
> **Which Hyprland version?** The bundled test config is the new **Lua** format (Hyprland 0.55+). On an older Hyprland that still reads `hyprland.conf`, use [`packaging/hyprland/hyprland-legacy-snippet.conf`](packaging/hyprland/hyprland-legacy-snippet.conf) instead. PokeShell itself works with both: it only needs layer-shell and the Hyprland IPC socket.

## 📦 Install per distro

Pick your distro. Each block installs **build dependencies**, then builds. If you used `./install.sh` you can skip these, it does the same thing. Use the manual route if you want to see every step, or if the script does not know your distro.

### Fedora

```bash
sudo dnf install hyprland git cmake gcc-c++ ninja-build pkgconf-pkg-config \
  wayland-devel wayland-protocols-devel libxkbcommon-devel pango-devel cairo-devel \
  fontconfig-devel systemd-devel pulseaudio-libs-devel pam-devel \
  tomlplusplus-devel stb_image-devel librsvg2-devel
```

Tested on **Fedora 44** with the author's own setup. An RPM spec is in `packaging/fedora/`.

### openSUSE (Tumbleweed / Slowroll)

```bash
sudo zypper install hyprland git cmake gcc-c++ ninja pkgconf-pkg-config \
  wayland-devel wayland-protocols-devel libxkbcommon-devel pango-devel cairo-devel \
  fontconfig-devel systemd-devel libpulse-devel pam-devel \
  tomlplusplus-devel stb-devel librsvg-devel
```

Package names follow openSUSE conventions, but the author has **not** run this on openSUSE yet. If a package name is off, `zypper search <name>` and open an issue so it gets fixed.

### Arch / Manjaro / EndeavourOS

```bash
sudo pacman -S --needed hyprland base-devel git cmake ninja wayland wayland-protocols \
  libxkbcommon pango cairo fontconfig systemd-libs libpulse pam tomlplusplus stb librsvg
```

A `PKGBUILD` is in `packaging/arch/` (`cd packaging/arch && makepkg -si`). Not yet tested by the author on Arch.

### Debian / Ubuntu

```bash
sudo apt install build-essential git cmake ninja-build pkg-config libwayland-dev \
  wayland-protocols libxkbcommon-dev libpango1.0-dev libcairo2-dev libfontconfig-dev \
  libsystemd-dev libpulse-dev libpam0g-dev libtomlplusplus-dev libstb-dev librsvg2-dev
```

Hyprland is not in Debian/Ubuntu stable repos. Install it from your preferred source first. Not yet tested by the author on Debian/Ubuntu.

### Nix

`nix build ./packaging/nix` (flake included, untested by the author).

### Build manually (any distro)

After installing the dependencies above:

```bash
git clone https://github.com/yyrasta/PokeShell.git && cd PokeShell
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build -j"$(nproc)"
sudo cmake --install build          # installs /usr/local/bin/pokeshell, data, PAM file
mkdir -p ~/.config/hypr
cp packaging/hyprland/hyprland-pokeshell.lua ~/.config/hypr/
```

Unit tests need `doctest` (optional: if the header is missing, tests are skipped and the shell still builds). Run them with `ctest --test-dir build`.

### Optional runtime pieces

PokeShell turns a module off (and logs why) instead of crashing when something is missing. Install what you want to use:

| For | Install (package names vary slightly) |
|---|---|
| Volume widget and OSD | PipeWire with `pipewire-pulse`, or PulseAudio |
| Wi-Fi card | NetworkManager |
| Bluetooth card | `bluez` with `bluetooth.service` running |
| Power mode toggle | `power-profiles-daemon` |
| Brightness | a backlight device and `systemd-logind` (standard) |
| Nicer app icons | an icon theme such as Papirus or Adwaita (PokeShell reads your GTK setting, or pick one in Settings) |
| Lock screen | nothing extra, `/etc/pam.d/pokeshell` is installed for you |

## ▶️ Run it

### A) Safe test: does not touch your current setup

Use PokeShell's own Hyprland config. Your normal desktop keeps working exactly as before.

```bash
Hyprland -c ~/.config/hypr/hyprland-pokeshell.lua
```

- **From a TTY** (Ctrl+Alt+F3, log in, run it): a clean PokeShell-only session.
- **Inside another Wayland session**: Hyprland opens as a nested window. Good for a first look. If another notification daemon already owns the bus name (Noctalia, mako, dunst, GNOME/KDE), PokeShell logs a warning and runs without its own daemon.

### B) Use it as your daily shell

Do **one** of these in your own `hyprland.lua`:

1. Copy the `exec_once`/autostart line, the layer rules and the keybinds from `packaging/hyprland/hyprland-pokeshell.lua` into your config, **and remove any other bar/notification daemon** (waybar, mako, dunst, Noctalia, etc.). Two daemons fighting for the same job is the number one cause of "it doesn't work".
2. Or start from the bundled file and edit it.

Minimum you need in your config (names may differ slightly by Hyprland version, the bundled file is the reference):

```lua
hl.exec_cmd("pokeshell")                         -- start the shell
hl.bind("SUPER + SPACE", hl.dsp.exec_cmd("pokeshell ctl launcher toggle"))
hl.bind("SUPER + N",     hl.dsp.exec_cmd("pokeshell ctl panel toggle"))
hl.bind("SUPER + I",     hl.dsp.exec_cmd("pokeshell ctl settings toggle"))
```

Also set `allow_session_lock_restore = true` in the `misc` section (already in the bundled file). It lets you recover if the lock process ever dies.

### Use it on niri

PokeShell talks niri's IPC directly (`$NIRI_SOCKET`, auto-detected; force with `compositor = "niri"` under `[general]`).

```bash
./install.sh                          # build + install (Fedora/Arch/openSUSE/Debian)
packaging/niri/install-niri.sh        # copies pokeshell-binds.kdl, checks it with `niri validate`, edits nothing
```

Then add ONE line as the **last** line of `~/.config/niri/config.kdl` (niri 25.11+, includes act where written, binds merge by key):

```kdl
include "pokeshell-binds.kdl"
```

That gives autostart plus `Mod+Space` launcher, `Mod+A` control center, `Mod+I` settings, `Mod+N` DND, `Super+Alt+L` lock and the volume/brightness/media keys.

Settings written by the app (Layout / Input / Windows / Displays pages) go to `~/.config/niri/pokeshell.kdl`: only what you changed, validated with `niri validate`, backed up, rolled back if niri rejects the reload. Settings -> Backups has "Enable" (adds `include "pokeshell.kdl"` to config.kdl after backing it up) and "Reset all".
Workspaces on niri are per monitor, so each bar shows its own monitor's workspaces. Developed against a fake niri IPC server and fake validator, so report anything odd on a real session.

## 🎛️ Using PokeShell

### Default keys (bundled config)

| Keys | Action |
|---|---|
| `SUPER + SPACE` | Launcher |
| `SUPER + N` | Control Center |
| `SUPER + I` | Settings |
| `SUPER + SHIFT + L` | Lock screen |
| `SUPER + D` | Do Not Disturb |
| `SUPER + SHIFT + W` | Next wallpaper |
| `SUPER + SHIFT / CTRL / ALT + T` | Theme: Catppuccin Mocha / Tokyo Night / Catppuccin Latte |
| `SUPER + ALT + 1…4` | Layout: Island / Dock / Sidebar / Minimal |
| `SUPER + ALT + R` | Reload PokeShell |
| `SUPER + RETURN / E / B` | Terminal / files / browser (edit the variables at the top of the file) |
| Volume / brightness keys | Handled by PokeShell, with an OSD |

### Launcher

| Key | Does |
|---|---|
| type | search all apps |
| `←` `→` `↑` `↓` | move through the icon grid |
| `Enter` | launch the highlighted app |
| `Tab` / `Shift+Tab` | next / previous category (Home, All, Internet, Development, Office, Media, Games, System) |
| `>` then a command | run a shell command, e.g. `>firefox --private-window` |
| `Esc` or click outside | close |

*Home* shows your **Favorites** (set with `dock_pinned` in `config.toml`) and your most-used **Recent** apps.

### Settings app

Open with `SUPER + I`, or the sliders button in the Control Center. Pages: **Appearance** (theme, accent, icon theme) · **Surfaces** (radius, transparency, blur, shadows, animation speed) · **Bar** (layout, workspace style, bar size, clock and date) · **Modules** (show/hide each bar item) · **Sizing** (panel and text size) · **Behavior** (terminal, notification time, wallpaper) · **System** (lock, reload, reset appearance).

Everything applies instantly and is saved to `~/.local/state/pokeshell/state.toml`. To undo a choice, use **System → Reset appearance**, or delete the line from that file.

## 🎨 Customising

### Config file

`~/.config/pokeshell/config.toml` (copy [`config.example.toml`](config.example.toml)). Values changed in the Settings app live in `state.toml` and **win over** `config.toml`.

Handy keys: `theme`, `layout`, `terminal`, `dock_pinned` (favorite apps), `[ui] accent / radius / opacity / icon_theme / workspace_style / font_scale / bar_scale / panel_scale / anim_speed / shadows / hidden_modules`.

### Themes, layouts, sprites

Plain TOML files. Drop yours into `~/.config/pokeshell/themes/` or `~/.config/pokeshell/layouts/` and they appear in the Settings app. Start by copying `themes/catppuccin-mocha.toml`: colours, radii, font and wallpaper path are all there. Sprite packs go in `~/.local/share/pokeshell/assets/sprites/`.

Search order: user config → user data → `$POKESHELL_DATA` → `/usr/local/share/pokeshell` → `/usr/share/pokeshell`.

### Control CLI

Everything the UI does is scriptable: `pokeshell ctl <group> <action> [key=value ...]`

```bash
pokeshell ctl launcher toggle
pokeshell ctl settings open page=2        # 0 Appearance … 6 System
pokeshell ctl layout set name=dock
pokeshell ctl theme set name=nord
pokeshell ctl wallpaper next
pokeshell ctl volume up
pokeshell ctl notify app=Test summary="Hello" body="from the CLI"
pokeshell ctl status                      # memory, wakeups, timers, outputs
pokeshell ctl commands                    # everything else
```

## 🔧 UI repair notes (overlays, backdrop, selectors)

- **One overlay at a time.** Launcher, Control Center, Notification Center and Settings go through one manager: opening one closes the others, the same trigger toggles, Esc / click outside closes. `pokeshell ctl overlay.status` / `overlay.close`.
- **Backdrop.** Behind any open overlay you get the current wallpaper, blurred and dimmed (Settings → Appearance: blur / dim / tint, 0-100). The processed image is cached at 1/4 resolution and only rebuilt when the wallpaper, theme or those settings change; the surface exists only while an overlay is open.
- **Scale controls** are 0-100 % with 50 % = default (never zero size; panels are clamped to the smallest output). `pokeshell ctl ui.scale key=bar_scale pct=0..100`.
- **Wi-Fi / Bluetooth** tiles open real selectors (NetworkManager and BlueZ over D-Bus, BlueZ pairing agent included). The D-Bus connection exists only while a selector is open. Enterprise (802.1X) Wi-Fi needs a profile created elsewhere.
- **Notification Center** is its own overlay (bell icon): grouped by app, dismiss, Clear all.
- **Rings:** modules `ring_cpu` and `ring_ram` (capsule and sidebar layouts use them; add them to any layout's module lists).
- **Night light** runs `wlsunset` (or `gammastep`) as a child process if installed.

Tests: `ctest --test-dir build`, plus `tools/integration.py` against `tools/dev-session.sh` (set `FAKE=niri`). For the selectors, run `tools/fake_nmbluez.py` on a private bus (`pip install dbus-next`) and point `DBUS_SYSTEM_BUS_ADDRESS` at it before starting the session.

## 🩺 Troubleshooting

Click a problem to see the fix.

<details>
<summary>❓ Build fails: `Package 'xyz' not found`</summary>

A dev package is missing. Install the matching line from [Install per distro](#-install-per-distro), then `rm -rf build` and retry.

</details>

<details>
<summary>❓ Build fails on `doctest`</summary>

Not needed. Update to the latest `git pull`; tests are optional now.

</details>

<details>
<summary>❓ Icons are letters, not pictures</summary>

No icon theme found. Install Papirus or Adwaita, or choose one in **Settings → Appearance**. Needs `librsvg` for SVG icons.

</details>

<details>
<summary>❓ Keyboard or mouse do nothing inside PokeShell windows</summary>

Update to the latest version (seat-binding bug fixed). If still broken, run `pokeshell` from a terminal and send the log.

</details>

<details>
<summary>❓ Windows tile *under* the bar</summary>

Update to the latest version (the bar now reserves space on every layout).

</details>

<details>
<summary>❓ No notifications</summary>

Another daemon (Noctalia, mako, dunst, swaync) owns the bus name. Run only one.

</details>

<details>
<summary>❓ Lock screen rejects the right password</summary>

Check `/etc/pam.d/pokeshell` exists (the installer creates it).

</details>

<details>
<summary>❓ Red screen after a lock crash</summary>

Set `allow_session_lock_restore = true` in Hyprland's `misc`, then run `pokeshell lock` again.

</details>

<details>
<summary>❓ Wi-Fi or Bluetooth card says "unavailable"</summary>

NetworkManager / `bluetooth.service` is not running. Start it, then reopen the panel.

</details>

<details>
<summary>❓ No volume widget</summary>

No PulseAudio / `pipewire-pulse` socket found. The module disables itself.

</details>

<details>
<summary>❓ Wrong fonts</summary>

Inter is bundled; fallbacks come from fontconfig (`fc-match`).

</details>

<details>
<summary>❓ Anything else</summary>

Run `pokeshell ctl status`, copy the terminal output, open an issue.

</details>

## 📊 Performance and honest status

Measured in a headless sway session (software rendering, 1366×768, one output), bar only:

| Metric | Result | Goal |
|---|---|---|
| Cold start to ready | **33 ms** | < 300 ms |
| Idle wakeups | **0 per 30 s** | ~0 |
| Idle CPU | **~0 %** | ~0 % |
| Memory (PSS) | **~29 MB** (launcher open: ~39 MB) | < 60 MB |
| Stripped binary | **1.1 MB** | < 15 MB |

Checks that pass: 21 unit tests, integration run (launcher keyboard navigation, settings persistence, toasts, DND, lock/unlock, wrong password), ASan/UBSan clean (apart from third-party fontconfig leaks).

> [!WARNING]
> **Not verified yet:** real Hyprland on a real GPU, multi-monitor, real Wi-Fi/Bluetooth/battery/brightness/audio hardware, real-user PAM, Devanagari and emoji text. Numbers above are a baseline, not a promise.
**Known gaps:** toasts and OSD do not fade yet · no idle auto-lock (use `hypridle` with `pokeshell lock`) · no system tray · no MPRIS media widget · only Hyprland workspaces are supported.

Found something broken on your machine? That is exactly the feedback this project needs: open an issue with your distro, Hyprland version and the terminal output.

## 🧹 Uninstall

```bash
./install.sh --uninstall
```

Removes the binary, data files, PAM file and the test config. Your own `~/.config/pokeshell` and other Hyprland files are left alone.

## Architecture (short)

```mermaid
flowchart LR
    subgraph inputs[" "]
      HY[Hyprland IPC] ~~~ DB[D-Bus: notifications, NetworkManager, BlueZ, logind]
      PA[PulseAudio / PipeWire-pulse] ~~~ WL[Wayland: layer-shell, seat, outputs]
    end
    inputs --> LOOP{{"core: single epoll loop<br/>(sleeps in epoll_wait -1)"}}
    LOOP --> SV[services<br/>apps · battery · audio · notifd · sysinfo · icons]
    LOOP --> UI[ui<br/>Cairo + Pango widgets · damage tracking · animator]
    SV --> MOD
    UI --> MOD[modules<br/>bar · launcher · panel · settings · OSD · toasts · lock]
    MOD --> OUT[(wl_shm buffers<br/>→ compositor)]
    CTL[pokeshell ctl ...] -. JSON socket .-> LOOP
```

```
core/      event loop (epoll + coalescing timerfd), JSON, config, util
ipc/       shell control socket (JSON lines) used by `pokeshell ctl`
services/  hyprland IPC, apps, icons, battery, audio, notifd (sd-bus), BlueZ/NM sysinfo
ui/        Wayland display/surfaces (fractional scale, damage), painter, widgets, design tokens, animator
modules/   bar, launcher, panel, settings, overlays (OSD/toasts), wallpaper, lock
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
