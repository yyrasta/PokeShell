# PokeShell: Phase 0 research

Phase 0 deliverable, written 2026-10-22. Scope: study Noctalia v5, Caelestia and JaKooLit's Hyprland dotfiles, then list what to borrow and what to avoid. No code or assets were copied.

**Evidence tags.** `[V]` verified in source or docs I read (path given) · `[W]` web article or news, not checked in source · `[I]` inferred from file names or structure · `[calc]` arithmetic on verified numbers · `[N]` not found, or not measured.

**Limits.** Shallow clones of: noctalia-dev/noctalia `dc3e881` (2026-10-20, v5.3.0), noctalia-docs `c035231` (2026-10-19), official-plugins `470013c` (2026-10-18), caelestia-dots/shell `f7447a8` (2026-10-18), JaKooLit/Hyprland-Dots `c093e83` (2026-02-23, archived), hyprwm/hyprland-wiki. Dates are `git log` author dates. Read-only: nothing from those trees was built or run. The research sandbox has no compositor and no GPU, so **there are no runtime numbers for any reference shell in this report**. Cost statements are source-derived or arithmetic and say so. Measured numbers start in Phase 1.

**Name check.** "Celestia shell" is read as **Caelestia** (`caelestia-dots/shell`), the only Hyprland shell with that name (Celestia is an astronomy program). Tell me if you meant something else.

---

## 1. Licences: what we may do

| Project | Licence | Consequence for PokeShell |
|---|---|---|
| Noctalia 5.3.0 | MIT `[V LICENSE]` | Free to learn from. We reimplement, no code copied. It vendors fzy (MIT), Luau (MIT), Material Color Utilities (Apache-2.0), Wuffs (Apache-2.0) `[V CREDITS.md]`. Its owl/moon logo and mascot are credited to named artists `[V CREDITS.md]`: never reuse. It links libqalculate, which CREDITS.md lists as GPL-2.0-or-later, so the combined binary is probably subject to GPL terms `[I]` (not legal advice). Do not copy that choice. |
| Noctalia docs, official plugins | no LICENSE or COPYING at repo root `[V]` | Read for API shape only. Copy nothing. |
| Caelestia shell | GPL-3.0 `[V LICENSE]` | Ideas only. One copied file would force GPL-3.0 on PokeShell. |
| JaKooLit Hyprland-Dots | GPL-3.0 `[V LICENSE.md]`. Archived, last commit 2026-02-23 `[V git log]`. Continued as LinuxBeginnings/Hyprland-Dots, GPL-3.0 `[W]` | Ideas only. Presets are named after other projects (ML4W, HYDE, END-4) `[V file names]`, so their terms apply on top. |
| Hyprland wiki | not checked `[N]` | Protocol facts only, paraphrased. |

Proposed PokeShell licence: MIT. LGPL libraries (cairo, pango, sdbus-c++) stay dynamically linked, and no GPL library goes into core. (Library licences are common knowledge, not re-checked here.)

---

## 2. Noctalia v5 teardown

### 2.1 Shape
- One native process, C++23, meson. Needs GCC 13+ or Clang 16+ `[V BUILDING.md:148, meson.build:1-10]`.
- About 332k lines in `src/` (`wc -l`, comments included): shell 135k, ui 30k, render 20k, dbus 18k, config 16k, system 15k, compositors 13k, scripting 13k, theme 13k, wayland 12k, capture 10k `[V]`.
- 40 distinct `dependency()` names in `meson.build`, of which 37 are required for a normal build (jemalloc is optional, epoxy is only an EGL/GLES fallback, wayland-server is tests only, wayland-protocols is build-time only; nlohmann_json and toml++ are normally header-only), plus 4 vendored libraries in `third_party/`: fzy, luau, material_color_utilities, wuffs `[V meson.build:66-208, 1164, third_party/]`. `assets/` alone is 13 MB: a 5.2 MB wallpaper PNG, 4.1 MB translations, 2.8 MB fonts, plus templates and an emoji list `[V du]`.
- v5 is a ground-up C++ rewrite. The previous generation ("noctalia-shell-legacy" in the docs) was Quickshell/QML `[V noctalia-docs noctalia-shell-legacy/*, getting-started/faq.mdx]`. Stable v5.0.1 was announced 2026-09-03 and v5.3.0 released 2026-10-15 `[W linuxiac and linuxcompatible, article dates]`. One press article carries the claim "approximately six times less memory usage per monitor than its predecessor", with no hardware, workload or method given `[W linuxcompatible 5.0.1 article, 2026-09-03]`. Treat it as an unmeasured claim.

### 2.2 Event loop and threads
- One `poll()` loop. Every source (Wayland, D-Bus, inotify, timers) implements `PollSource`: it adds fds and votes a timeout `[V ARCHITECTURE.md:7-12]`.
- Timeout starts at -1 (sleep forever), becomes the earliest vote, and is forced to 0 only while a surface has pending frame work or a pending render `[V app/main_loop.cpp:402-458]`. No timers and no events means zero wakeups.
- Env-gated idle profiler (`NOCTALIA_IDLE_PROFILE=1`): every 10 s it logs wakeups by cause, per-source dispatch time, and main-thread versus background CPU `[V main_loop.cpp:35-252]`. Debug builds also warn when a source votes 0 for over 100 ms (spin canary) `[V :476-503]`.
- D-Bus dispatch is capped at 16 events or 4 ms per dispatch `[V dbus/session_bus.cpp:9-10, dbus/system_bus.cpp:14-15]`.
- Not single-threaded. Worker threads exist for system-monitor sampling, texture and thumbnail pools sized from `hardware_concurrency()`, theme and template apply, wallpaper scan, calendar, brightness (own epoll), secrets, Luau worker and IO pools, plus short-lived threads for PAM, hooks and screenshots `[V system/system_monitor_service.cpp:1202, render/core/async_texture_cache.cpp:72, render/core/thumbnail_service.cpp:187, theme/theme_service.cpp:515, system/brightness_service.cpp:752, scripting/script_worker_pool.h, scripting/script_io_pool.h]`.
- Daemon mode forks before IPC, GLib, D-Bus and render init, then execs `[V ARCHITECTURE.md:176, main.cpp:171-209]`.

### 2.3 Rendering
- EGL plus GLES, one GL surface per layer surface, hand-written shaders: rounded rect (per-corner convex or concave), glyph, image, blur, wallpaper transitions, spinner, graph, audio spectrum `[V meson.build:566-580, ARCHITECTURE.md:85-87]`. Optional shared GL context across surfaces `[V example.toml:41]`.
- `eglSwapInterval(0)`: pacing comes from Wayland frame callbacks, not a blocking swap `[V render/backend/gles_render_backend.cpp:359-362]`.
- Text is rasterized with Pango and Cairo, uploaded as a texture and drawn as a quad. Text caches are keyed on render scale and font generation `[V ARCHITECTURE.md:80-81, 96]`. Even the GPU shell leans on Cairo and Pango for text.
- Fractional scale: `wp_fractional_scale_v1` plus `wp_viewporter`. Buffer scale stays 1, content renders at the preferred scale, viewport destination is the logical size `[V ARCHITECTURE.md:91-92]`.
- No partial-damage tracking in the render path: the word "damage" appears only in output probing, the click-shield surface, capture code and the iCal parser, and the only swap call is plain `eglSwapBuffers`, never a `WithDamage` variant `[V grep, gles_render_backend.cpp:383]`. Whole-surface redraws are cheap on a GPU. A software renderer cannot copy that.
- Per-frame phases: PrepareFrame, Update, Layout, Render. Setters call `requestUpdate/Layout/Redraw/FrameTick`. Wayland callbacks queue renders and never render synchronously `[V ARCHITECTURE.md:14-34]`.
- Animation: `AnimationManager`. Easings: Linear, Ease{In,Out,InOut}Quad, EaseOutCubic, EaseInOutCubic, EaseOutBack. Default EaseOutQuad. Global `[shell.animation] enabled/speed` `[V render/animation/animation.cpp:5-37, animation.h:25, example.toml:55-57]`. By the project's own rules, desktop clock widgets use `wantsSecondTicks()` and only continuous animation uses `needsFrameTick()`/`onFrameTick()` `[V ARCHITECTURE.md:148-149]`.

### 2.4 Surfaces, and how layouts are described
- Every panel (launcher, control centre, wallpaper picker, session menu) is its own `noctalia-panel` layer surface. "Attached" is only a placement mode: anchored to the bar edge with a clipped reveal, not drawn inside the bar `[V ARCHITECTURE.md:117-125]`. Bars (one per output), dock, OSD, toasts, backdrop and lock are separate surfaces `[V ARCHITECTURE.md:126-149]`.
- Layer namespaces are regex-friendly (`noctalia-bar-*`, `-notification`, `-dock`, `-panel`, `-attached-panel`, `-osd`, `-window-switcher`), so Hyprland layer rules can enable blur and disable compositor animations for them `[V noctalia-docs hyprland.mdx:105-115]`.
- Widgets are C++ classes (`create/layout/update`) registered in `WidgetFactory`, each with a `*_widget_definition.cpp` that describes its settings for the GUI `[V ARCHITECTURE.md:128-130, meson.build:776-841]`.
- Bars are data: `[bar.main]` with `start`, `center`, `end` arrays of widget names, `[widget.<name>]` tables, and `[bar.main.monitor.<id>]` overrides with `match =` `[V example.toml:389-432]`.
- Layout knobs, not code: bar `position`, `thickness`, `margin_ends`, `margin_edge`, `capsule`, `radius`, `auto_hide`, `reserve_space`; panel `placement` (attached or floating), `position`, `open_near_click_*` `[V example.toml:63-80, 389-411]`. That already covers most of Floating Island, Classic Dock, Sidebar and Minimal.
- Plugins: vendored Luau VM. `plugin.toml` entry types are widget, shortcut, service, desktop_widget, launcher_provider, panel. Plugins are trusted code with no capability sandbox `[V ARCHITECTURE.md:195-214]`.

### 2.5 Hyprland integration
- Socket dir is `$XDG_RUNTIME_DIR/hypr/$HYPRLAND_INSTANCE_SIGNATURE/`, with fallback `/tmp/hypr/<sig>`. `.socket2.sock` carries events (non-blocking, one `EVENT>>DATA` per line). `.socket.sock` carries requests `[V compositors/hyprland/hyprland_runtime.cpp:247-274, 291-298, Hyprland wiki IPC page]`.
- Each request opens a fresh non-blocking connection with a 500 ms deadline, calls `shutdown(SHUT_WR)`, reads to EOF, closes `[V hyprland_runtime.cpp:135-219]`. Reason, on Hyprland's side: it serves `.socket.sock` synchronously, and an unclosed connection freezes it until a 5 s timeout `[V Hyprland wiki IPC page]`.
- Events actually consumed: `workspacev2, focusedmonv2, activewindowv2, activespecial, activespecialv2, createworkspacev2, destroyworkspacev2, moveworkspacev2, renameworkspace, openwindow, closewindow, movewindowv2, urgent, configreloaded`, plus `activelayout` in the keyboard backend `[V grep of src/compositors/hyprland, hyprland_keyboard_backend.cpp:72]`. It also handles `changeworkspaceid`, which is not in the wiki's event table, and I could not confirm that Hyprland still emits it `[N]`. A search for `windowtitle`, `fullscreen`, `submap`, `openlayer` and monitor add/remove found no use under `src/compositors` `[V grep]`.
- It asks `j/status` and checks `configProvider == "lua"` to detect Hyprland's Lua config `[V hyprland_runtime.cpp:276-285]`.
- Hyprland-only Wayland protocols are vendored: `hyprland-focus-grab-v1` (close popups on outside click) and `hyprland-toplevel-mapping-v1` (foreign-toplevel handle to window address) `[V meson.build:372-375]`. Other compositors go through backends for niri, sway, mango (dwl), KDE, labwc, Umbriel and generic ext-workspace `[V meson.build:948-983]`.
- Keybinds are plain `exec` of the CLI, for example `hl.bind("SUPER+Space", hl.dsp.exec_cmd("noctalia msg panel-toggle launcher"))`. Autostart is `hl.on("hyprland.start", ...)` `[V noctalia-docs hyprland.mdx:15-96]`.

### 2.6 Config, state, theming, IPC
- TOML via toml++. `config.toml` (user), `settings.toml` (settings-GUI overrides), `state.toml` (internal state in owner tables). Defaults are compiled in, and `example.toml` documents every key. inotify hot reload, startup-only keys flagged inline `[V example.toml:1-3, ARCHITECTURE.md:161-170, meson.build:98]`.
- Theme: `mode` dark, light or auto; `source` builtin, wallpaper or community. Ten built-in palettes: Ayu, Catppuccin, Dracula, Eldritch, Gruvbox, Kanagawa, Noctalia, Nord, Rosé Pine, Tokyo-Night `[V example.toml:156-166]`.
- Wallpaper to palette: image downsampled to 112x112 RGB, then Material Color Utilities (quantize, score; schemes m3-tonal-spot, m3-content, m3-fruit-salad, m3-rainbow, m3-monochrome, plus vibrant, faithful, dysfunctional and muted `[V example.toml:162-164]`), on a worker thread `[V theme/palette_generator.cpp:26-31, theme/theme_service.cpp:515, meson.build:151-179]`.
- Templates rewrite other apps' configs with optional post hooks. Community templates are fetched from the project's API and cached, and template application runs on a background worker `[V ARCHITECTURE.md:224-226, example.toml:168-178]`.
- IPC: `noctalia msg <cmd>` sends JSON over `$XDG_RUNTIME_DIR/noctalia-<display>.sock`. The compositor only needs `exec` `[V ipc/ipc_service.cpp:317-325, ipc/ipc_client.cpp:20-28, ipc/cli.cpp:36]`.
- Services are built only when enabled and available: notification daemon (`enable_daemon`), clipboard (`clipboard_enabled`), polkit agent (opt-in), UPower, logind, power-profiles, Bluetooth, tray, MPRIS. Network tries NetworkManager, then wpa_supplicant, then iwd `[V app/application_services.cpp:170-206, 477-494, 1096-1607]`. PipeWire reconnects with 250 ms to 5 s backoff when the daemon is absent `[V pipewire/pipewire_service.cpp:59-60]`.

### 2.7 Verdict
- **Does well:** zero-wakeup idle design with a built-in profiler; strict surface and phase rules; layouts as config data; careful compositor IPC; per-service graceful failure.
- **Costs:** GPU driver and GL contexts inside the process `[I]`; 37 required system dependencies; WirePlumber and GLib pulled in for volume `[V meson.build, pipewire/wireplumber_mixer.cpp]`; a system-monitor sampling thread enabled by default `[V example.toml:266]`; thread pools sized by core count; a 60 s history-cleanup timer `[V notification/notification_manager.cpp:761]`; 200 ms lock-key polling when a widget uses it `[V system/lock_keys_service.cpp:15]`.

---

## 3. Caelestia shell (GPL-3.0, ideas only)

- Quickshell (Qt6, QML) hosts 284 QML files (about 40k lines) plus a C++ plugin of 149 files (about 20k lines: config nodes, models, blob shaders, image handling, services) `[V counts, plugin/src/Caelestia/*]`. Glue comes from a separate Python `caelestia-cli`. Runtime deps include quickshell-git, Qt6 base, declarative and imageformats, qt6-m3shapes, libcava, aubio, libpipewire, libqalculate, ddcutil, brightnessctl, lm_sensors, NetworkManager, power-profiles-daemon, swappy, fish, bash and three font packages `[V README.md:71-95]`.
- Pragma env lines set `QSG_RENDER_LOOP=threaded` and `QS_DROP_EXPENSIVE_FONTS=1` `[V shell.qml:3-4]`. `ShellRoot` loads Background, Drawers, AreaPicker, Lock, Shortcuts, BatteryMonitor, IdleMonitors and two loaders `[V shell.qml:16-41]`. QML hot reload via `settings.watchFiles` `[V shell.qml:19]`.
- **Drawer model.** One layer-shell window per screen, anchored to all four edges, with an input-region mask so clicks pass through. It draws the frame border with an SDF shader and slides the bar popouts, dashboard, launcher, sidebar and notifications in as "drawers". Exclusion mode Ignore, layer Top (raised to Overlay over fullscreen windows), keyboard focus only on demand `[V modules/drawers/ContentWindow.qml:69-78, 167-174]`. Lovely UX, but a full-screen translucent surface per output is the opposite of lightweight: a 1080p ARGB buffer is about 8.3 MB, so double or triple buffering is 17 to 25 MB per output before any scene-graph memory `[calc]`.
- Hyprland: Quickshell's Hyprland module for workspaces and dispatch `[V services/Hypr.qml:5,44]`; `GlobalShortcut` for keybinds `[V components/misc/CustomShortcut.qml:1-4]`; `hyprctl` subprocesses for cursor position and device lists `[V modules/areapicker/Picker.qml:205, modules/bar/popouts/kblayout/KbLayoutModel.qml:163-201]`.
- Periodic or always-on work found in QML: one `nmcli monitor` process that always runs (`running: true`, respawned after 2 s) `[V services/Nmcli.qml:1702-1721]`, and a second that runs only while a VPN provider is selected `[V services/VPN.qml:606-611]`. Timers: 15 s (`utils/SysInfo.qml:116`), 5 s (BatteryMonitor, NotifData), 1 s (Notifs, Recorder), 500 ms (Brightness, VPN), 4 s, 2 s and 500 ms (Nmcli), 1 h (Weather) `[V grep for interval:]`. Whether each timer is gated by a `running:` condition was not checked `[N]`.
- Theming: an external CLI generates a Material-3 scheme, and the shell watches `$state/scheme.json` `[V services/Colours.qml:117, modules/launcher/services/Schemes.qml:43,67, services/Wallpapers.qml:117]`. Config is JSON at `~/.config/caelestia/shell.json`, with per-monitor overrides in `~/.config/caelestia/monitors/<name>/shell.json` `[V README.md:194-200]`.
- UX worth studying: edge-revealed drawers; dashboard tabs (dash, media, performance, weather); launcher item types (apps, calculator, actions, schemes, variants, wallpapers) with a `>wallpaper` prefix mode; sidebar notification dock; window-info panel; area picker; game-mode service `[V module and file names, README.md:168]`.

---

## 4. JaKooLit Hyprland-Dots (GPL-3.0, archived, ideas only)

- Not a shell: a bundle of separate programs glued by bash. Config dirs for Waybar, rofi, swaync, wlogout, wallust, Kvantum, qt5ct/qt6ct, kitty, ghostty, wezterm, btop, cava, fastfetch, swappy, plus an AGS overview and a Quickshell overview `[V config/ tree]`.
- At login it starts about eleven resident processes: swww-daemon, polkit agent, nm-applet, swaync, waybar, `qs -c overview`, hypridle, a hyprsunset script, a dropdown terminal, and two `wl-paste --watch cliphist store` watchers `[V config/hypr/configs/Startup_Apps.conf:11-34]`.
- **Layouts.** 45 Waybar layout files named by placement ([TOP], [BOT], [LEFT], [RIGHT], [TOP & BOT], [TOP & Left] and so on) and 55 style CSS files `[V ls]`. Switching means: pick in rofi, `ln -sf` the layout over `~/.config/waybar/config`, run `Refresh.sh` (restart) `[V scripts/WaybarLayout.sh:15-18, 26-47]`. The script itself warns that some layouts do not fit some styles `[V WaybarLayout.sh:12]`: a 45x55 matrix with no guarantee.
- 17 Hyprland animation presets as swappable files: two defaults, "disable", END-4, HYDE x5, ML4W x6 and two personal ones `[V config/hypr/animations]`.
- 53 helper scripts (Brightness, ChangeBlur, ChangeLayout, ClipManager, DarkLight, GameMode, KeyHints, LockScreen, OverviewToggle, Refresh, RofiEmoji, RofiSearch, ScreenShot, WaybarLayout, WaybarStyles, Wlogout and more) and user scripts (RofiCalc, RofiBeats, wallpaper select/random/effects, a Python weather script) `[V ls]`. Every action forks bash or Python. The changelog records a keybind-parser latency fix by moving bash to Python `[V CHANGELOG.md, 2026-01-09]`.
- Theme pipeline: wallust renders templates (cava, ghostty, hyprland, kitty, rofi, swaync, waybar, QML colours) on wallpaper change `[V config/wallust/templates, scripts/WallustSwww.sh by name]`. The reload mechanics were not read `[N]`.
- 21 rofi theme files, mostly `KooL_style-*` `[V ls config/rofi/themes]`.
- UX worth reimplementing as data: quick-settings menu, keybind cheat sheet, game-mode toggle, wallpaper picker with effects, emoji, calculator and search launchers, a "no panel" option, and layout, style and animation presets chosen from one menu `[V names]`.

---

## 5. Component diagrams

```
Noctalia v5: one process, one poll() loop, worker threads on the side

 compositor <--wayland--> WaylandConnection -- layer surfaces: bar x outputs, dock, panels, OSD, toasts, backdrop, lock
 Hyprland .socket/.socket2 -> CompositorPlatform (hyprland / niri / sway / mango / kde / labwc / umbriel)
 system bus  <--sdbus-c++--> UPower, logind, NetworkManager or wpa or iwd, BlueZ, power-profiles, Accounts, fprintd, ModemManager
 session bus <------------> Notifications server, StatusNotifier watcher + host, DBusMenu, MPRIS, Secret Service
 PipeWire <-----------------> registry + WirePlumber mixer + spectrum and sound streams
 inotify ------------------> config.toml, settings.toml, state.toml, wallpaper dirs, plugin dirs
 unix socket <-------------> `noctalia msg ...` (JSON)           Luau VM <- plugin.toml (widgets, panels, services)
 renderer: EGL/GLES shaders; text = Pango + Cairo -> textures
 workers: sysmon, texture + thumbnail pools, theme + templates, calendar, brightness, secrets, script pools
```

```
Caelestia: Quickshell (Qt6 + QML/JS engine + scene graph) + C++ plugin + external CLI

 Hyprland <- Quickshell.Hyprland, global shortcuts, hyprctl subprocesses
 ONE full-screen layer window per output ("Drawers": SDF frame + bar + popouts + dashboard + launcher + sidebar + notifications)
 services (QML singletons): Hypr, Audio, Players, Notifs, Nmcli (nmcli monitor), Brightness, Colours, Wallpapers, Weather ...
 caelestia-cli (Python): scheme + wallpaper -> scheme.json -> watched by the shell
```

```
JaKooLit dots: many processes glued by bash

 Hyprland --exec-once--> waybar . swaync . swww-daemon . hypridle . hyprsunset . polkit . nm-applet . qs overview . wl-paste x2 -> cliphist
 keybind -> bash script -> rofi (dmenu) -> symlink swap / wallust -> Refresh.sh (kill + restart) -> apps reload
```

---

## 6. Protocol inventory: what a Hyprland shell talks to

| Interface | Transport | What it is used for (Noctalia) | Event-driven? | PokeShell plan |
|---|---|---|---|---|
| Hyprland events, `.socket2.sock` | unix stream, `EVENT>>DATA` lines | workspaces, active window, keyboard layout `[V]` | yes | adopt, same small event subset |
| Hyprland requests, `.socket.sock` | unix stream, `j/<cmd>` for JSON, one connection per request | initial state, `j/status` `[V]` | on demand | adopt with timeouts |
| Wayland core, wlr-layer-shell-unstable-v1 | wayland | every surface `[V protocols/]` | yes | required |
| ext-session-lock-v1 | wayland | lock screen `[V meson.build:340]` | yes | required for lock |
| ext-idle-notify-v1, idle-inhibit | wayland | idle actions, caffeine `[V]` | yes | adopt |
| fractional-scale-v1, viewporter, cursor-shape-v1 | wayland | scaling, pointer shape `[V]` | yes | required |
| ext-workspace-v1, ext-foreign-toplevel-list-v1, wlr-foreign-toplevel-management | wayland | workspaces and taskbar on non-Hyprland compositors `[V]` | yes | optional fallback |
| ext-data-control-v1, wlr-data-control | wayland | clipboard history `[V]` | yes | adopt in a lazy clipboard module |
| xdg-activation-v1, hyprland-focus-grab-v1 | wayland | focus on launch, outside-click dismiss `[V]` | yes | adopt |
| ext-background-effect-v1 | wayland | blur regions where the compositor supports it `[V meson.build:344, ARCHITECTURE.md:138-139]` | yes | optional. Hyprland support not verified `[N]`. Use layer rules otherwise |
| wlr-screencopy, ext-image-copy-capture, wlr-gamma-control | wayland | screenshots, thumbnails, night light `[V]` | yes | not in v1 |
| org.freedesktop.Notifications (we serve it) | session bus | toasts and history `[V]` | yes | adopt |
| org.kde.StatusNotifierWatcher, StatusNotifierItem, com.canonical.dbusmenu | session bus | tray `[V tray_service.cpp:23-31]` | yes | adopt, lazy |
| org.mpris.MediaPlayer2.* | session bus | media widget `[V]` | yes | adopt |
| org.freedesktop.UPower, org.freedesktop.login1 | system bus | battery, suspend, inhibit `[V]` | yes | adopt |
| org.freedesktop.NetworkManager (plus secret agent), net.connman.iwd, fi.w1.wpa_supplicant1 | system bus | network `[V]` | yes | NetworkManager only in v1 |
| BlueZ (org.bluez, pairing agent), power-profiles-daemon, Accounts, fprintd, ModemManager | system bus | Bluetooth, profiles, avatar, fingerprint, modem `[I from file names]` | yes | Bluetooth and profiles later, lazy |
| PipeWire native protocol, WirePlumber API | PipeWire socket | volume, devices, spectrum `[V]` | yes | decide in Phase 1 |
| sysfs backlight (`brightness`, not `actual_brightness`) | files | brightness `[V ARCHITECTURE.md:192-193]` | watched | adopt |
| inotify | kernel | config, wallpapers `[V]` | yes | adopt |
| shell's own socket | unix stream, JSON | `noctalia msg ...` `[V]` | yes | adopt as `pokeshell msg ...` |

**Hyprland config has moved.** Lua configuration arrived in Hyprland 0.55.0 (Debian NEWS entry dated 2026-05-20), with `hyprland.conf` (hyprlang) deprecated and a `hyprland.lua` taking priority when present `[W Debian NEWS]`. 0.56.x followed `[W phoronix]`. **Hyprland 0.57.0 (released 2026-10-28) dropped the legacy `.conf` format entirely**: "traditional .conf configuration files are no longer supported", with no automated converter mentioned `[W Linuxiac, Linux Compatible]`. Both articles are silent on IPC, layer rules and protocol changes, so "the IPC is unchanged in 0.57" is not verified `[N]`. Consequence: PokeShell must never parse Hyprland config files. It integrates through IPC and `exec` only, the docs lead with Lua snippets, and `j/status` → `configProvider` is only used to pick which snippet to show.

---

## 7. Config formats compared

| Project | Format | Layers and reload |
|---|---|---|
| Noctalia v5 | TOML | compiled defaults, `config.toml`, GUI `settings.toml`, `state.toml`. inotify hot reload `[V]` |
| Caelestia | JSON | `~/.config/caelestia/shell.json` plus a scheme file in the state dir. QML hot reload `[V]` |
| JaKooLit | many: Waybar JSONC and CSS, hyprlang, rasi, wallust TOML | files swapped by symlink, apps restarted `[V]` |
| PokeShell (proposed) | TOML | compiled defaults, `config.toml`, `settings.toml`, `state.toml`, inotify reload with validation, `pokeshell config validate` |

---

## 8. Per-feature cost estimates

"Idle wakeups" are timer or poll wakeups with nobody interacting. `[calc]` is arithmetic on verified numbers. RAM columns are drivers, not megabytes: nothing was measured.

| Feature | Reference mechanism | Idle wakeups | RAM or CPU driver | PokeShell approach |
|---|---|---|---|---|
| Event loop | `poll()`, timeout -1 when idle `[V]` | 0 | none | epoll plus timerfd, same vote model, built-in idle profiler |
| Rendering | EGL/GLES per surface `[V]` | 0 (frame-callback paced) | GPU driver and GL contexts in the process `[I]` | shm buffers and a software renderer, if Phase 1 numbers hold. A 1920x34 bar buffer is about 0.26 MB, a 1080p full-screen buffer about 8.3 MB `[calc]` |
| Text | Pango and Cairo to textures `[V]` | 0 | glyph and texture caches, fontconfig `[I]` | cached Pango layouts keyed by text, font and scale |
| Workspaces, active window | Hyprland events `[V]` | 0 | tiny | same event subset |
| Clock | desktop clock widgets ask for second ticks only when needed `[V ARCHITECTURE.md:148]` | 1 per minute `[I]` | tiny | one timerfd on the minute boundary, per-second only while a seconds clock is visible |
| Battery | UPower signals, tooltip refresh gated at 15 s `[V battery_widget.cpp:411]` | 0 | tiny | UPower PropertiesChanged only |
| Network | NetworkManager, else wpa_supplicant, else iwd `[V application_services.cpp:1305-1323]`. External-IP probe is off by default and cached 5 min `[V config_types.h:1310, dbus/network/external_ip_service.cpp:84]` | 0 | NetworkManager object cache `[I]` | NetworkManager only in v1, no IP probe |
| Bluetooth | BlueZ plus pairing agent `[I]` | 0 | small `[I]` | lazy module, loaded on first open |
| Audio | libpipewire registry plus WirePlumber mixer on GLib. Spectrum stream only for the visualizer `[V]` | 0, backoff 250 ms to 5 s if the daemon is absent `[V]` | WirePlumber core in the process `[I]` | no WirePlumber. Phase 1 chooses libpulse or libpipewire |
| Media | MPRIS `[V]` | position-tick interval not found `[N]` | album-art decode `[I]` | poll position only while the media panel is visible |
| Tray | in-process watcher and host, async menus `[V]` | 0 | per-item icon pixmaps `[I]` | same, lazy |
| Notifications | in-process server. Capabilities: actions, activation-token, body, persistence, inline-reply `[V notification_service.cpp:455-456]` | 1 per minute (history cleanup timer) `[V]` | history in memory and disk `[I]` | prune on write, so zero timers |
| Launcher | fzy, desktop-entry scan, libqalculate, emoji list `[V]` | 0 | desktop-entry and icon caches `[I]` | lazy, cached index, small own calculator parser (no GPL dependency) |
| Clipboard history | data-control plus encrypted store, 100 entries default `[V example.toml:30]` | 0 | image entries dominate `[I]` | lazy module, plain 0600 file |
| System stats | own sampling thread, polls 2 s, 2 s, 3 s, 5 s, 10 s, enabled by default `[V example.toml:265-273]` | up to about 1.6 per second, the sum of 1/interval `[calc]` | thread stack | sample only while a stats widget or the dex page is visible, at 1 s or slower |
| Lock keys | 200 ms poll `[V lock_keys_service.cpp:15]` | 5 per second while used | none | skip, or poll only while the widget is visible |
| Lock screen | ext-session-lock, PAM in a re-exec'd helper process, shader transitions `[V]` | 0 | GL transition programs `[V]` | shm lock surface, PAM helper, no GL |
| Wallpaper | 11 transition effects in a GLES wallpaper program, Wuffs, libwebp and libjxl decoders `[V example.toml:137, meson.build:579]` | 0 | one decoded image per output: 1080p ARGB about 8.3 MB, 1366x768 about 4.2 MB `[calc]` | background layer surface, decode on demand, release the buffer when the compositor releases it |
| Weather, location, calendar | libcurl. Weather and calendar are off by default, location refresh is 6 h `[V example.toml:278, 302, system/location_service.cpp:24]` | 0 when off | libcurl and TLS `[I]` | out of scope for v1, `offline = true` by default |
| Plugins | Luau VM plus worker pools, widget updates clamp to 16 ms or more `[V plugin_widget.cpp:510]` | plugin-dependent | VM heap per plugin `[I]` | none in v1. Sprite packs and layouts are data |

---

## 9. Ideas to borrow (reimplement, do not copy)

1. **One loop, vote-based timeouts.** Every source adds fds and a timeout vote. Sleep forever when idle, poll with 0 only while frame work is pending. (Noctalia)
2. **Built-in idle profiler** (env-gated report every 10 s: wakeups by cause, per-source time) plus a debug spin canary. It doubles as the data source for our benchmark script. (Noctalia)
3. **Frame phases** (Prepare, Update, Layout, Render) and `request*()` setters. Never render inside Wayland dispatch. (Noctalia)
4. **Small per-panel layer surfaces** with stable, regex-friendly namespaces (`pokeshell-bar-*`, `-panel`, `-osd`, `-toast`) so compositor layer rules can blur them and skip compositor animations. (Noctalia)
5. **Fractional scale** through `wp_fractional_scale_v1` and `wp_viewporter` with buffer scale 1. Cache text by scale. (Noctalia)
6. **Hyprland IPC hygiene.** One connection per request, short deadline, close at once. Subscribe to the small event subset, prefer v2 events, call `j/status` for `configProvider`. (Noctalia plus Hyprland wiki)
7. **Never parse Hyprland config.** Lua since 0.55, legacy `.conf` dropped in 0.57.0. IPC and `exec` only.
8. **CLI as IPC.** One binary is both daemon and client, JSON over `$XDG_RUNTIME_DIR/pokeshell-<display>.sock`, and keybinds are plain `exec`. (Noctalia)
9. **Config in layers.** Compiled defaults, `config.toml`, GUI-written `settings.toml`, `state.toml`. inotify reload and a `config validate` command. (Noctalia)
10. **Layout presets as data on one token set**, so any layout works with any theme. This fixes JaKooLit's 45x55 compatibility matrix. Knobs: bar position, thickness, margins, capsule, radius; panel placement attached or floating; open near click. (Noctalia plus JaKooLit)
11. **Theme roles and generators.** `Palette`, `ColorRole`, built-in palettes (type colours for us), wallpaper palettes from a 112x112 downsample using Material Color Utilities (Apache-2.0, use upstream with attribution). (Noctalia)
12. **Graceful per-service failure.** Build a service only if enabled and present, use fallback chains and reconnect backoff, and log "name owned by another service" instead of crashing. (Noctalia)
13. **In-process StatusNotifier watcher and host** with async DBusMenu and non-fatal property failures. (Noctalia)
14. **PAM in a helper process** (re-exec self) so authentication never blocks the UI, with ext-session-lock for the lock. (Noctalia)
15. **D-Bus time budget per loop iteration** (16 events or 4 ms) to protect frame pacing. (Noctalia)
16. **UX ideas.** Edge-revealed panels, dashboard tabs, launcher prefix modes such as `>wallpaper`, sidebar notification dock, area picker (Caelestia). Quick-settings menu, keybind cheat sheet, game-mode toggle, preset menus for layout, style and animation, emoji, calculator and search modes (JaKooLit).
17. **A global `offline` switch.** Noctalia has one (`offline_mode`, default false, blocks all HTTP `[V example.toml:16]`), yet it still fetches exchange rates and community templates by default `[V example.toml:98, 171]`. PokeShell: offline by default, every network feature opt-in. The config has a `telemetryEnabled` flag that defaults to false `[V config/config_types.h:1311]`; I did not audit what it would send `[N]`.

## 10. What we will not copy

- A full-screen layer window per output (Caelestia), or full-surface GPU redraws with no damage tracking (Noctalia). Both assume a GPU.
- A QML or JS engine, or any scripting VM, in the resident path. It conflicts with the brief's "no JS runtime in the hot path". No plugin VM in v1.
- WirePlumber and GLib in-process for a volume slider. libqalculate (GPL) for the calculator. An encrypted clipboard stack (libsecret plus libsodium). Firefox native-messaging theming. libcurl, libjxl and libwebp at startup.
- Thread pools sized by core count that exist while idle, an always-on sampling thread, 200 ms polls, 60 s housekeeping timers.
- Process-restart layout switching, and bash or Python helpers on interactive paths.
- Any Noctalia brand asset or mascot, and any JaKooLit preset that carries another project's licence.

## 11. Implications for Phase 1

1. Zero-wakeup idle is a loop-design property, not a toolkit property. We can get it with epoll and a vote model, and prove it with the profiler.
2. Every reference shell pays for GPU or Qt in memory. Our rendering choice has to be justified by measurement on a small machine, not by taste.
3. Small per-panel surfaces beat one full-screen surface for a software renderer.
4. Damage tracking is mandatory on a CPU path, and Noctalia gives no pattern for it.
5. Layout presets must be data over one token set.

## 12. Open items

- No runtime numbers for Noctalia or Caelestia. Phase 1 will ship a script that records PSS, RSS and idle wakeups for any PID, so you can measure them and PokeShell the same way on your own machine.
- Hyprland support for ext-background-effect-v1 `[N]`. Whether Hyprland 0.57 changed IPC events or layer-rule syntax `[N]` (resolved since the first draft: current stable is 0.57.0 and it removed the legacy `.conf` `[W]`).
- Licences of fonts bundled with Noctalia `[N]`. Noctalia's media position interval `[N]`. Caelestia timer gating `[N]`. JaKooLit reload mechanics `[N]`.

---

## Sources

- [noctalia-dev on GitHub](https://github.com/noctalia-dev) (repos cloned: noctalia, noctalia-docs, official-plugins)
- [Noctalia changelog](https://noctalia.dev/changelogs), [Noctalia 5 stable, Linuxiac](https://linuxiac.com/noctalia-5-wayland-desktop-shell-is-now-officially-stable/), [Noctalia v5.3.0, Linux Compatible](https://www.linuxcompatible.org/story/noctalia-v530-release-redesigned-launcher-and-security-hardening-for-wayland-desktops), [Noctalia 5.0.1 stable, Linux Compatible](https://www.linuxcompatible.org/story/noctalia-501-stable-release-groundup-rewrite-and-6x-memory-reduction-for-linux/), [Upgrade to Noctalia v5](https://nicolaslouge.com/blog/upgrade-noctalia-v5/)
- [caelestia-dots/shell](https://github.com/caelestia-dots/shell) (cloned), [Caelestia setup tutorial](https://medium.com/@mwfarrukh/how-to-set-up-caelestia-arch-linux-for-a-stunning-hyprland-desktop-199961e72130)
- [JaKooLit on GitHub](https://github.com/JaKooLit), [LinuxBeginnings](https://github.com/LinuxBeginnings), JaKooLit/Hyprland-Dots (cloned)
- [Hyprland wiki: IPC](https://wiki.hypr.land/IPC/) (read from the wiki repo clone), [Hyprland 0.55 on Linuxiac](https://linuxiac.com/hyprland-0-55-brings-lua-configs-and-user-defined-layouts/), [Hyprland 0.56 on Phoronix](https://www.phoronix.com/news/Hyprland-0.56), [Debian hyprland NEWS](https://metadata.ftp-master.debian.org/changelogs/main/h/hyprland/testing_NEWS), [Hyprland 0.57 on Linuxiac](https://linuxiac.com/hyprland-0-57-released-with-new-blur-effects-workspace-sharing/), [Hyprland 0.57.0 on Linux Compatible](https://www.linuxcompatible.org/story/hyprland-0570-released-legacy-conf-dropped-window-wobble-arrives/)
