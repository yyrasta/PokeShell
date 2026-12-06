# PokeShell: Phase 1, Architecture proposal

**Status: PROPOSAL. Nothing below is locked until you say "go".** Phase 2 (design system) does not start before that.

Numbers come from the bench rig in `bench/` (reproducible, results in `bench/results/`), run in a sandbox with **no GPU**
(2 vCPU Xeon @ 2.1 GHz, 8 GB, headless sway 1.9 + pixman). They show orders of magnitude and ordering, not what your laptop will print.
Section 12 tells you how to get the real numbers on your machine in five minutes.

Evidence tags: **[M]** measured by the rig · **[V]** verified in a spec, source file or the Hyprland wiki · **[W]** from a web page (Sources) ·
**[calc]** arithmetic · **[E]** my estimate · **[I]** inference · **[N]** not measured / not found.

---

## 1. Recommendation (read this, skip the rest if you trust me)

1. **One C++20 daemon, one thread, one `epoll` loop.** No UI toolkit. A small retained widget tree (about 10 widget types) painted with **Cairo + Pango into `wl_shm` buffers**, with per-buffer damage tracking and per-widget culling.
2. **Why not GTK4 or Qt Quick:** at idle with a single bar surface, the custom client is **14.6 MB RSS / 8.7 MB PSS**, GTK4 is **27.1 / 20.7**, Qt Quick is **45.5 / 39.9** [M]. Against your 60 MB budget that is 24%, 45% and 76% before any feature exists. Qt also ships a JavaScript engine inside every QML process, which breaks your own "no JS runtime" rule [V: libQt6Qml, which qt_runner loads, exports 1113 QV4 (JS engine) symbols].
3. **Smooth 60 fps is cheap on the CPU path:** a full 420×520 panel slide+fade sustains 60 fps at **3.3% of one core** (6.1% at scale 1.5) [M]; p95 frame cost stays under **1.5 ms** against a 4 ms limit [M].
4. **Idle is genuinely zero:** all three stacks hit 0.00% CPU and 0 wakeups/s on a static bar [M], so idle CPU is not what separates them. RAM, animation cost and rule violations are.
5. **Blur is the compositor's job.** A CPU blur of one panel costs 12 to 31 ms per frame [M], which is 73% to 185% of a core at 60 fps. Never do it in the shell.
6. **Lock screen is a separate on-demand process** (same binary, re-exec), everything else is modules inside the daemon that are constructed on first use and destroyed on close.
7. **Hyprland: two sockets, no polling, never parse its config.** Hyprland 0.57.0 removed the legacy `.conf` entirely [W].
8. **D-Bus through `sd-bus`** (+0.86 MB with a live bus connection [M]). **Audio through `libpipewire`** (+2.3 MB PSS [M]); PipeWire has no D-Bus volume API, so that line in the brief cannot be done literally.
9. **Biggest risk is mine, not the machine's:** writing our own toolkit is the schedule risk (section 11). I give you tripwires for when to fall back to GTK4.

---

## 2. Defaults assumed for the five questions

| Question | Default used | Cost if wrong |
|---|---|---|
| Distro | **Fedora**; RPM spec is first-class, PKGBUILD and flake still ship in step 9 | none for code, packaging order only |
| Hardware | **Laptop, Intel iGPU, 1366×768 panel** (ThinkPad T470 class, 8 GB); also tested at scale 1.25 and 1.5 | if you meant a desktop with a discrete GPU, the GPU path (section 3, column d) becomes more attractive |
| Language | **C++20**, GCC or Clang, CMake + Ninja. No Rust | none |
| UI toolkit | **None**, own retained tree over Cairo + Pango | see section 3 and tripwires |
| Pixel-art level | **Medium**: pixel creatures, party slots, type badges as sprites; chrome is crisp rounded rectangles | "full pixel UI" would need integer-only layout and a pixel font everywhere; say so and I will redo Phase 2 |

**Why no Rust:** Cairo, Pango, libwayland, sd-bus and libpipewire are all C APIs, so Rust would mean FFI glue around the parts that matter and a second toolchain in three distro packages. It would not shrink RAM: of the 8.7 MB PSS of the bench client, the shared libraries are the bulk and our own code is a rounding error [M].

---

## 3. Rendering: the comparison

Same scene in every stack: workspace pills, a 12×12 pixel creature drawn at 2× with nearest-neighbour, clock, status text; a 420×520 control-center card with 12 rows; a full-output transparent surface. Per-stack source is in `bench/`.

| | (a) **Cairo + Pango, own widget tree** | (b) GTK4 + gtk4-layer-shell | (c) Qt Quick | (d) GLES / wgpu / Skia |
|---|---|---|---|---|
| Run as | `wl_shm`, layer-shell, fractional-scale | `GSK_RENDERER=cairo` | `software` scene-graph, plain `xdg_toplevel`¹ | **not measurable here (no GPU)** |
| **Idle RSS / PSS / private**, static bar | **14.6 / 8.7 / 4.3 MB** | 27.1 / 20.7 / 15.9 MB | 45.5 / 39.9 / 35.9 MB | [N] |
| Share of the 60 MB budget (RSS) | 24% | 45% | 76% | [N] |
| Idle CPU / wakeups per s (static) | 0.00% / 0 | 0.00% / 0 | 0.00% / 0 | [N] |
| Startup to first frame (warm cache) | 23 ms | 32 ms | 38 ms | [N] |
| Threads / transitive shared libs | 2 / 44 | 5 / 70 | 5 / 87 | [N] |
| 8 fps sprite loop on the bar: CPU / wakeups per s | **0.23%** / 16 | 0.40% / 16 | 0.45% / 70 | [N] |
| 60 fps card slide+fade, scale 1.0 / 1.5: CPU | **3.3% / 6.1%** | 16.3% / 33.3%² | 8.0% / not run³ | [N] |
| Memory while animating | flat (11.1 MB PSS) | **grows about 13 MB/s**² | flat (41 MB PSS) | [N] |
| Wakeups per s while animating at 60 fps | 122 | 122 | **2,321** | [N] |
| Full-output transparent surface, RSS | 18.6 MB (22.5 MB once both buffers are touched) | 30.9 MB | 53.3 MB | [N] |
| Fractional scale | `fractional-scale-v1` + `viewporter`, ran at 1.5 [M] | ran at 1.5 [M] | not run³ | n/a |
| JS engine in process | no | no | **yes** | no |
| Our code to write | **most** (about 8 to 12k lines [E]) | least that still has a theme | least | most, plus shaders |
| Text input, IME, accessibility | ours to build | free | free | ours to build |
| Verdict | **Recommended** | Fallback | Rejected | Not now |

¹ `layer-shell-qt` is Qt5-only in the sandbox distro. The layer role does not change the toolkit's own RAM or CPU. ² The GTK number is unreliable: GTK 4.14.5 with the cairo renderer created **99 `wl_shm` pools in about 3 s and destroyed 2** while animating (`WAYLAND_DEBUG` trace), so its animated PSS reached 178 MB after 12 s at 1.0 and 377 MB at 1.5 and its CPU includes that churn. The custom client creates 1 pool and 0 extra. I did not verify the GL renderer or a newer GTK, so I do not use this as an argument, only as a warning. ³ Not run: only scale 1.0 was run for Qt, and whether Qt 6.4.2 supports `fractional-scale-v1` is [N].

**What (d) is, without numbers I cannot measure:** it needs a GL or Vulkan context per output (driver and shader caches resident), you still need Pango/HarfBuzz for text because a glyph atlas does not shape Devanagari or emoji by itself, and rounded rectangles, pixel-art sampling and shadows become shaders we write. Noctalia v5 is exactly this design: EGL/GLES per surface, about 332k lines, 37 required dependencies [V research.md]. It wins only when something large animates at high refresh, e.g. a 4K wallpaper transition. That is not your 1366×768 laptop.

### 3.1 Is 60 fps actually smooth on the CPU path?

Frame cost of the animated 420×520 card, cached and composited with opacity, median / p95 [M, 3 runs, host noise ±40%]:

| Scale | Card px | Median | p95 | Share of a 16.7 ms frame |
|---|---|---|---|---|
| 1.0 | 420×520 | 0.39 ms | 0.43 ms | 2.3% |
| 1.25 | 525×650 | 0.58 ms | 0.66 ms | 3.5% |
| 1.5 | 630×780 | 0.87 ms | 0.95 ms | 5.2% |

Worst median-of-p95 of every non-blur benchmark in the rig is **1.46 ms** (card repaint from scratch at 1.25; worst single run 2.0 ms). Your criterion was "p95 under 4 ms": it passes with a factor of 2.7, and 11× against the 16.7 ms frame. End to end, including Wayland traffic: 3.3% of a core at 1.0, 6.1% at 1.5 [M], 61 fps delivered.

### 3.2 Why a retained tree with culling, not "clip and redraw"

Redrawing a 26×26 sprite on the 1366×34 bar, same scene [M]:

| Strategy | Median |
|---|---|
| Redraw the whole bar | 80 to 260 µs |
| Clip to the sprite, still issue every draw call | 15 to 130 µs |
| **Clip + skip widgets that do not intersect the damage** | **5 to 36 µs** |

Culling is 3 to 4× better than clipping alone, about 10× better than a full redraw. On a full-output surface at 8 fps the same idea is **0.26% CPU with damage vs 1.28% without** [M], a factor of 4.9. So damage tracking is mandatory, and it has to live in the widget tree (each widget knows its bounds), not in a clip rectangle.

### 3.3 Never blur on the CPU

3-pass box blur, radius 8, on the 420×520 card [M]: **12.1 ms at 1.0, 20.0 ms at 1.25, 29 to 31 ms at 1.5**. At 60 fps that is 73 to 75%, 118 to 120% and 174 to 185% of a core. Blur goes to the compositor:

- Preferred: **`ext-background-effect-v1`** (blur capability only). The wayland.app support table lists Hyprland 0.57.2, KWin 6.7, Mutter 51, niri 26.04 and does not list sway 1.11 [W]. The protocol XML is in wayland-protocols 1.45 [V]. (I infer "1 = supported" from the table's own sway/Hyprland rows; it does not define the markers.)
- Fallback: documented compositor layer rules keyed on our stable namespaces (`pokeshell-bar`, `pokeshell-panel`, …). Syntax differs between Hyprland config languages, so the docs ship it Lua-first.

### 3.4 Cost of each dependency (standalone probe, [M])

| Dependency | Incremental PSS | Incremental RSS | Decision |
|---|---|---|---|
| cairo | +2.7 MB | +3.1 MB | yes |
| text stack: fontconfig + FreeType + HarfBuzz + one font + Pango | +10.9 MB | +11.7 MB | yes, **this is the floor of any text renderer**: the toy-text variant (no Pango layout) is only 1.1 MB PSS cheaper in the matrix |
| librsvg (one 24×24 icon) | +14.1 MB | +14.6 MB | **no** in the daemon (24% of the budget) |
| libsystemd, `sd_bus_open_user()` connected | +0.86 MB | +1.8 MB | yes |
| libpulse (mainloop + context, not connected) | +3.2 MB | +3.8 MB | fallback only |
| libpipewire (connected, registry bound) | +2.3 MB | +4.3 MB | yes |

Two consequences. **Icons are PNG in the daemon**; SVG icon themes are rasterised once by a short-lived helper (`pokeshell raster`, same binary, exits when done) into a cache directory. And the Pango stack's 10.9 MB is a fixed cost we only attack later: ship two font files and load them through an app-font-only fontconfig setup so the system font database is not touched [I, measure in build step 1].

---

## 4. Process and module architecture

```
                      Hyprland                                 session bus
         .socket.sock ▲   │ .socket2.sock                        │ (sd-bus)
       (per-request)  │   ▼ (events)                             ▼
┌─────────────────────────────── pokeshell (one process, one thread) ──────────────────────────────┐
│ core    epoll loop · scheduler (wake votes) · config + inotify · log · module manager            │
│ ipc     hyprland client + event stream │ shell socket (JSON lines) ◄── `pokeshell msg ...`       │
│ services notifications · tray · upower · networkmanager · bluez · mpris · audio   (lazy)         │
│ ui      wayland connection · surfaces · shm pools · painter (cairo/pango) · widgets · anim       │
│ modules bar (resident) │ launcher · control-center · osd · toasts · wallpaper   (on open)        │
└───────────────────────────────────────────────────────────────────────────────────────────────────┘
        │ wl_shm + wlr-layer-shell + fractional-scale/viewporter
        ▼
   compositor ◄── ext-session-lock-v1 ── `pokeshell lock`  (separate short-lived process, PAM)
```

### 4.1 Module tiers ("unused ones cost nothing")

| Tier | What | Lifetime | Idle cost |
|---|---|---|---|
| **T0 core** | event loop, config, logger, Wayland connection, Hyprland client, shell socket, module manager | always | the 14.6 MB baseline |
| **T1 services** | notifications, tray, upower, networkmanager, bluez, mpris, audio | started if enabled in config; each watches its bus name and goes **dormant** if the service is absent | one fd each, 0 wakeups until a signal arrives |
| **T2 UI** | bar/dock/sidebar (resident), launcher, control center, OSD, toasts, wallpaper surface, picker | constructed on first use, **destroyed on close**; buffers and pools freed, `malloc_trim` after | 0 |

Modules are compiled in and registered in a static table (`id`, dependencies, factory); they are **constructed lazily**, not `dlopen`-ed. A runtime plugin system is not worth it: it adds attack surface and a loader, and Noctalia's Luau plugins likely cost a VM heap per plugin [I, research.md]. `-DPOKESHELL_MODULES=bar;notifs;...` compiles modules out for a smaller binary.

### 4.2 Lock screen is a second process (deliberate deviation from "single daemon")

- `ext-session-lock-v1` needs one surface per output while locked, so it allocates output-sized buffers that should go back to the OS on unlock.
- If the lock client dies, the compositor keeps the screen locked and shows nothing useful. Hyprland has `misc:allow_session_lock_restore` ("allow you to restart a lock screen app in case it crashes", default `false`) [V wiki]. A separate process means a shell crash cannot take the lock UI with it, and a supervisor restarts `pokeshell lock` if it dies.
- Cost: a second process base while locked only (about 9 MB PSS [M, baseline client]).
- PAM conversation blocks, so it lives in the lock process, never in the main loop.

---

## 5. Event loop and wakeup budget

One thread. `epoll` over: the Wayland display fd, the Hyprland event socket, the shell IPC server, `signalfd`, `inotify`, the `sd-bus` fd (`get_fd` / `get_events` / `get_timeout`), the audio fd, and **one `timerfd`** owned by the scheduler.

| Rule | Enforced by |
|---|---|
| No timer under 1 s unless something is animating | `Scheduler::request(interval, reason)` asserts in debug builds; animation timers are tagged and counted |
| Animation pacing comes from `wl_surface.frame` callbacks, never from sleeping | the only animation clock; it stops when no animation is active |
| Sprite loops 4 to 8 fps, **paused** when the bar is hidden, the screen is idle or battery saver is on | `ext-idle-notify-v1`, UPower `OnBattery`, a config flag |
| Clock wakes once per minute (once per second only if seconds are shown) | timer aligned to the next boundary |
| Blocking work (wallpaper decode, PAM) runs in a **worker that exists only while the job runs** | no standing thread pool in v1 |
| Every wakeup has a reason string | `POKESHELL_PROFILE=1` prints a per-source wakeups/s table every 10 s (Noctalia has the same idea [V research.md]) |

Measured wakeup cost of the design in the rig: **0/s idle, 16/s for an 8 fps sprite (timer + frame callback), 122/s at 60 fps animation** [M]. Known cheap win for later: at 15 fps or less, skip the frame callback and rely on the timer, which halves sprite wakeups [I].

---

## 6. Wayland layer

### 6.1 Protocols

| Protocol | Use | Status |
|---|---|---|
| `wl_compositor`, `wl_shm`, `wl_output` (v4: names), `wl_seat` | basics | core |
| **`wlr-layer-shell-unstable-v1` v4** | every surface; `on_demand` keyboard mode for the launcher (since v4) [V XML] | vendored XML, not in wayland-protocols |
| **`fractional-scale-v1` + `viewporter`** | crisp at 1.25 / 1.5; buffer scale stays 1 | [V] in wayland-protocols 1.45; exercised at 1.0 and 1.5 [M] |
| **`ext-session-lock-v1`** | lock screen | [V] staging, 1.45 |
| `ext-idle-notify-v1` | pause animations, drive lock timeout | [V] |
| `cursor-shape-v1`, `xdg-activation-v1` | cursor names, focusing launched apps | [V] |
| `ext-background-effect-v1` | compositor-side blur | [V] XML, support see 3.3 |
| `wp-single-pixel-buffer-v1` | click-away catcher with **no output-sized buffer** (1×1 buffer + viewport); wayland.app lists Hyprland 0.57.2 and sway 1.11 [W] | [V] XML |
| `hyprland-focus-grab-v1` | alternative click-away on Hyprland | optional [I] |
| `ext-workspace-v1`, `ext-foreign-toplevel-list-v1` | fallback if the Hyprland socket is absent | [V] XML, optional |

**Stable layer namespaces (compositor rules key on these):** `pokeshell-bar`, `-dock`, `-panel`, `-osd`, `-toast`, `-wallpaper`.

### 6.2 Surfaces and buffers

- Two `ARGB8888` buffers per surface from **one memfd pool**; buffer-age damage tracking (each buffer remembers what it missed); `wl_buffer.release` drives reuse; only the new frame's damage goes to `damage_buffer`. This is exactly the client in `bench/wl_cairo_bar.cpp` and it delivered 60.0 to 61.1 fps with a flat memory line [M].
- **Allocate on map, free on unmap.** Closed panels cost nothing.
- Memory per surface, double-buffered [calc, matches the rig's `BUF` lines]:

| Surface | Pixels | 2 buffers |
|---|---|---|
| Bar 1366×34 | 1366×34 | 0.35 MB |
| Control center 420×520 at 1.0 / 1.5 | 420×520 / 630×780 | 1.67 / 3.75 MB |
| **Full-output** 1366×768 | 1366×768 | **8.0 MB** |
| **Full-output** 1920×1080 | 1920×1080 | **15.8 MB** |

A "Caelestia-style" full-screen drawer window therefore costs **8 to 16 MB per output, always** [calc]. We use small per-panel surfaces and a single-pixel-buffer catcher instead. In the rig the full-output client measured 18.6 MB RSS static and 22.5 MB once animated vs 14.6 MB for the bar [M].
- **PSS caveat:** `wl_shm` buffers the compositor has mapped are shared, so PSS splits them roughly in half (the 8.0 MB of full-output buffers added only 2.0 to 5.9 MB of PSS). That is why every table here also gives RSS and private memory.
- **Fractional scale:** buffer pixels = `round(logical × scale120 / 120)`, viewport destination = logical size, buffer scale 1. At 1.5 the rig's 910×512 logical output produced a 1365 px wide bar buffer [M]. Text and icon caches are keyed by scale. Sprites are drawn at an **integer number of device pixels per art pixel** (`k = round(2 × scale)`) with nearest-neighbour so pixel art stays crisp at 1.25 and 1.5.
- **Multi-monitor:** one surface set per `wl_output`, created on `global` and destroyed on `global_remove`, per-output scale. **Not exercised in the rig [N]**; it is a named test in build step 2 (sway headless can create a second output).
- Wallpaper: render once into one buffer; if the compositor copies and releases (Hyprland is a GPU compositor) free the pool right after `release`; keep it only if it does not [I, verify in build step 3].
- Wallpaper transitions: a CPU alpha blend costs about 0.9 ms at 0.49 Mpx [M], so about 2 ms at 1366×768 and about 15 ms at 4K [E, linear in pixels]. Fine for your panel; at 4K use a cut, or `alpha-modifier-v1` (in wayland-protocols 1.45 [V], Hyprland support [N]).

---

## 7. Hyprland IPC

- **Sockets:** `$XDG_RUNTIME_DIR/hypr/$HYPRLAND_INSTANCE_SIGNATURE/.socket.sock` for commands, `.socket2.sock` for events [V wiki].
- **Commands:** connect, write, `shutdown(SHUT_WR)`, read to EOF, close, **per request**, non-blocking, 500 ms deadline. The wiki is explicit: Hyprland evaluates this socket synchronously and "any unclosed connections will cause Hyprland to freeze until the five-second timeout is reached" [V wiki].
- **Events:** `EVENT>>DATA\n` on `.socket2.sock`. Always-on subset: `workspacev2`, `createworkspacev2`, `destroyworkspacev2`, `moveworkspacev2`, `renameworkspace`, `focusedmonv2`, `activewindowv2`, `monitoraddedv2`, `monitorremovedv2`, `submap`, `configreloaded`. Subscribed only if the matching widget is enabled: `windowtitlev2`, `openwindow`, `closewindow`, `movewindowv2`, `fullscreen`, `activelayout`, `urgent`, `bell` [V wiki, names checked against wiki master 2026-12-04].
- **No polling:** one snapshot on connect (`j/monitors`, `j/workspaces`, `j/activewindow`), then events only; re-snapshot on `configreloaded` and on reconnect.
- **Config languages:** Lua since 0.55; **0.57.0 (2026-10-28) dropped legacy `.conf`** [W]. PokeShell never reads Hyprland config. It calls `j/status` and uses `configProvider` only to pick which docs snippet to print (Noctalia does the same [V research.md]). Keybinds are plain `exec pokeshell msg ...`.
- **Unverified:** whether 0.57 changed IPC events or layer-rule syntax [N]; CI runs against the latest tagged Hyprland so we find out early.
- The compositor sits behind a small `Compositor` interface (workspaces, monitors, active window). Only Hyprland is implemented. The interface costs about 50 lines and keeps a niri backend possible later; I am not promising one.

---

## 8. D-Bus and audio

**Library: `sd-bus` through libsystemd, wrapped in a thin RAII layer (about 300 to 400 lines [E]).** Measured +0.86 MB PSS with a live session-bus connection [M]. It exposes `get_fd` / `get_events` / `get_timeout`, so it plugs straight into our `epoll` loop. GDBus would need a GLib main loop beside ours. `sdbus-c++` is a C++ binding over the same libsystemd and adds API surface we would have to track [I]; it stays an acceptable fallback if the wrapper turns into a time sink.

| Service | Bus name / interface | We use | Signal-driven | If missing |
|---|---|---|---|---|
| **Notifications** (we *are* the server) | own `org.freedesktop.Notifications`: `Notify`, `CloseNotification`, `GetCapabilities`, `GetServerInformation`, signals `NotificationClosed`, `ActionInvoked`, `ActivationToken` [W spec 1.2] | toast "encounter" cards, history | yes | if another daemon owns the name: log, show a hint in settings, stay out of the way |
| **Tray** | `org.kde.StatusNotifierWatcher` (we host it) + `StatusNotifierItem` + `com.canonical.dbusmenu` for menus [I] | icons first, menus later | yes | no icons |
| **UPower** | `org.freedesktop.UPower`, `DisplayDevice` `PropertiesChanged` | battery %, state, time, on-battery for the animation pause | yes | hide battery |
| **NetworkManager** | `org.freedesktop.NetworkManager` | state, active connection, Wi-Fi strength; **scan only while the Wi-Fi page is open** | yes | hide network |
| **BlueZ** | `org.bluez` + ObjectManager | adapters, devices; **discovery only while the page is open** | yes | hide bluetooth |
| **MPRIS** | `org.mpris.MediaPlayer2.*` via `NameOwnerChanged` | metadata, status, controls | yes, **except position** | hide media |
| **Power profiles** | `net.hadess.PowerProfiles` [I] | profile switch | yes | hide |

- **MPRIS position is not signalled:** `Position` does not emit `PropertiesChanged`; the spec says clients advance it with `Rate` while playing and listen for `Seeked` [W spec 2.2]. So no timer: interpolate from the last timestamp, and run a 1 s redraw timer **only while the progress bar is visible**.
- **Audio: the brief's "PipeWire/WirePlumber volume over D-Bus" does not exist.** Options, measured: `libpipewire` +2.3 MB PSS / +4.3 MB RSS; `libpulse` +3.2 MB PSS / +3.8 MB RSS, and it needs `pipewire-pulse` running [M]. Default: **libpipewire** (cheaper in PSS, no compat daemon, event-driven); it means parsing SPA pods for `Props`, which is more code than libpulse. Gate in build step 6: if SPA parsing costs more than a day, switch to libpulse.
- **Brightness:** write through logind `SetBrightness` (unprivileged), read sysfs after our own writes, and listen to udev backlight uevents for external changes [I].
- **Graceful failure:** every service has `Absent / Present`, tracked with `NameOwnerChanged`. Absent means the widget is hidden and the module does nothing. Never a crash, never a retry loop.

---

## 9. Config, themes, IPC

| File | Written by | Purpose |
|---|---|---|
| compiled-in defaults | build | **zero-config works** |
| `~/.config/pokeshell/config.toml` | you | layout, modules on/off, behaviour; `config_version = 1` |
| `~/.config/pokeshell/themes/*.toml` | you / packs | tokens: type-colour palettes, radii, spacing, fonts |
| `~/.config/pokeshell/sprites/<pack>/pack.toml` + PNG sheets | you / packs | pluggable creature art (original only) |
| `~/.local/state/pokeshell/state.toml` | the shell | current layout/theme/wallpaper, so GUI changes never rewrite your hand-edited file |

- **Hot reload:** `inotify` on the **directories** (editors save by rename), 150 ms debounce, parse, validate, apply atomically. On error the old config stays live and a toast says why. Unknown keys warn, never crash. `pokeshell config validate` runs the same checks offline.
- **Parser:** toml++ (header-only, vendored) [I: licence and size to confirm before locking].
- **Shell IPC:** JSON lines over `$XDG_RUNTIME_DIR/pokeshell/<WAYLAND_DISPLAY>.sock`. The CLI is the same binary: `pokeshell msg launcher toggle | theme set <name> | layout set <name> | reload | status`.
- **Layouts are data over one token set** (Phase 3). Switching is in-process, no restart: the widgets are reused, only the placement table and surface set change.

---

## 10. Repository, build, dependencies, tests

```
pokeshell/
  core/ ipc/ services/ ui/ modules/ themes/ assets/      # as in the brief
  tests/  bench/  docs/  packaging/  third_party/        # doctest, rig, these docs, spec/PKGBUILD/flake, vendored headers
  CMakeLists.txt  CMakePresets.json  .clang-format  .clang-tidy
```

| Dependency | Why | Measured / note |
|---|---|---|
| wayland-client | the protocol | tiny |
| cairo, pangocairo (+ glib via Pango) | paint + shape text | 2.7 MB + 10.9 MB PSS, section 3.4 |
| libsystemd (sd-bus) | D-Bus | +0.86 MB |
| libpipewire (or libpulse) | volume | +2.3 MB (or +3.2) |
| libxkbcommon | keyboard | [N] measure in step 1 |
| libpam | lock screen, **lock process only** | |
| toml++, a small JSON parser (candidates yyjson / simdjson), stb_image for JPEG wallpapers | config, Hyprland `j/` replies, wallpaper decode | vendored, licences to confirm before locking [I] |
| doctest | tests only | |

PNG decoding goes through Cairo, so no libpng dependency of our own. No GTK, Qt, glib main loop, JS engine, web view or Python at runtime.

- **Tests:** unit tests for config (parse, defaults, validation, reload), Hyprland socket framing and event parsing, theme token resolution, scheduler vote logic, damage-tracking maths. ASan + UBSan preset, clang-tidy and clang-format in CI, GCC and Clang matrix.
- **Public headers documented with Doxygen-style comments;** each module header states ownership, lifetime and thread rules. RAII for every fd, Wayland proxy, `sd_bus*`, `cairo_t*`.
- **Benchmark gate per phase:** `bench/bench.py` runs against the real binary from build step 1 on, and every build step reports RSS / PSS / startup / idle wakeups / frame cost next to the previous step.

---

## 11. Budget, risks, and where "lightweight" conflicts with the brief

### 11.1 RAM ledger (what idle should look like) [E, assembled from [M] parts]

| Item | RSS | Basis |
|---|---|---|
| Baseline: cairo + Pango + resident bar surface | 14.6 MB | [M] |
| + sd-bus connection | +1.8 MB | [M] |
| + libpipewire connected | +4.3 MB | [M] |
| + config, theme, state, tray/notif/mpris bookkeeping | +1.5 MB | [E] |
| **Idle total, nothing open, wallpaper freed** | **≈ 22 MB** (PSS ≈ 13 MB) | [E] |
| + one resident 1366×768 wallpaper buffer | +4.0 MB | [calc] |
| + control center and launcher open at scale 1.5 | +about 6 MB, returned on close | [calc/E] |

Headroom against 60 MB is about 30 MB. Do not spend it on a toolkit.

### 11.2 Conflicts with "lightweight", each with the cheaper option

| Brief item | Problem | Cheaper option I propose |
|---|---|---|
| Animated creature everywhere | each 8 fps loop is a standing wakeup source (0.23% CPU, 16 wakeups/s) | animate only what is visible; 4 fps on battery; pause on idle or hidden |
| Blur and glass look | CPU blur 12 to 31 ms per frame | compositor blur only (3.3) |
| SVG icon themes | librsvg +14 MB | bake to PNG in a helper (3.4) |
| Floating Island with click-away | a full-screen catcher costs 8 to 16 MB per output | single-pixel-buffer + viewport catcher |
| Lock screen inside the daemon | crash and memory coupling | separate on-demand process (4.2) |
| PipeWire volume "over D-Bus" | no such API | libpipewire, libpulse as fallback (8) |
| Wallpaper transitions at 4K | CPU blend about 15 ms | cut, or compositor alpha (6.2) |

### 11.3 Risks (blunt)

1. **Own toolkit is the schedule risk.** Estimate 8 to 12k lines [E] versus about 50k for Noctalia's ui + render [V research.md]. Limits: at most 10 widget types, no CSS engine, layout is row / column / stack / grid only. **Tripwires to fall back to GTK4 (+12 MB PSS [M]):** (1) bar + launcher are not usable by build step 5; (2) text input or IME turns out to be a must-have that costs more than two weeks; (3) any animation's p95 frame cost exceeds 4 ms on the T470 at 1.5; (4) idle RSS with bar + services exceeds 45 MB.
2. **No accessibility.** A custom toolkit means no AT-SPI. For a personal shell that is a conscious omission, not an accident.
3. **Text entry is ours.** The launcher needs a text field: xkbcommon, compose, selection, clipboard, and `text-input-v3` for IME. Hindi input is the case that will hurt; Devanagari and emoji shaping are **untested** because the sandbox has no such fonts [N].
4. **GPU path unmeasured.** Run `bench.py matrix --live` on the T470 and a baseline of Noctalia with `measure --pid` (section 12) before locking if you doubt me.
5. **Hyprland moves fast.** 0.55 Lua, 0.56, 0.57.0 dropped `.conf`, 0.57.2 already exists [W]. Never parse config, test against the latest tag.
6. **Host noise.** The sandbox is a shared 2 vCPU VM; microbench medians varied up to ±40% between runs, so I give ranges. Idle RAM, wakeups and the ordering of stacks were stable (3 runs, RAM spreads under 3% except Qt full-output at 45.7 to 49.4 MB).
7. **Multi-monitor is untested in the rig [N]** and hot-plug is a classic source of crashes; it gets its own test in build step 2.

---

## 12. Reproduce it, and what to run on your machine

```sh
# Fedora, from the repo root
sudo dnf install gcc-c++ cmake ninja-build pkgconf-pkg-config wayland-devel wayland-protocols-devel cairo-devel pango-devel \
     gtk4-devel librsvg2-devel systemd-devel pulseaudio-libs-devel pipewire-devel qt6-qtbase-devel qt6-qtdeclarative-devel qt6-qtwayland sway
# gtk4-layer-shell: dnf install gtk4-layer-shell-devel if your release has it, else build v1.3.0 (MIT) and set PKG_CONFIG_PATH
cmake -S bench -B build/bench -G Ninja -DCMAKE_BUILD_TYPE=Release && cmake --build build/bench

python3 bench/bench.py matrix  --build build/bench --resume    # headless sway, about 25 min, resumable
python3 bench/bench.py micro   --build build/bench             # frame costs, no compositor
python3 bench/bench.py libcost --build build/bench             # what each dependency costs
python3 bench/bench.py report  bench/results/*.jsonl           # tables like the ones above

# on your real Hyprland, real GPU, real scale (about 10 minutes, puts surfaces on your screen):
python3 bench/bench.py matrix --build build/bench --live --out bench/results/matrix-t470.jsonl
# a baseline for Noctalia or anything else already running:
python3 bench/bench.py measure --pid "$(pgrep -x noctalia | head -1)" --duration 30
```

Send me `matrix-t470.jsonl` and I will put real-hardware columns next to the sandbox ones before you lock anything.

Definitions (PSS vs RSS vs private, how CPU and wakeups are counted, what "startup" means) are in `bench/README.md`. Known limits there too: no GPU, client side only, Qt as `xdg_toplevel`, headless output is 60 Hz.

---

## 13. Handoff

**What changed in Phase 1:** `docs/phase1-architecture.md` (this file), `bench/` (rig: Cairo, GTK4 and Qt Quick clients, harness, dependency probes, results), `docs/research.md` corrected for Hyprland 0.57 and ext-background-effect support.

**Proposed locks. Say "go" to lock all of them, or name the ones you want changed:**

| # | Lock |
|---|---|
| L1 | Rendering: own retained widget tree, Cairo + Pango, `wl_shm`, buffer-age damage + culling |
| L2 | One daemon, `epoll` loop, wakeup-vote scheduler, no timer under 1 s unless animating |
| L3 | Module tiers T0/T1/T2, lazy construction, compiled-in registry; lock screen as a separate process |
| L4 | Hyprland IPC per-request command socket + event socket, no polling, never parse its config |
| L5 | `sd-bus` wrapper; audio via libpipewire with libpulse as fallback |
| L6 | TOML config + themes + state file, inotify hot reload, compiled-in defaults |
| L7 | Shell IPC as JSON lines, CLI is the same binary |
| L8 | PNG icons in the daemon, SVG baked by a helper; blur compositor-side only |
| L9 | Stable namespaces, fractional-scale + viewporter from day one, per-output surfaces, single-pixel-buffer click-away |
| L10 | Repo layout, CMake + Ninja, doctest, ASan/UBSan, clang-tidy/format, per-phase benchmark gate |

**Open decisions (my default in bold):** D1 audio library (**libpipewire** / libpulse). D2 JSON parser (**yyjson** / simdjson / hand-rolled), decided in build step 1. D3 click-away on Hyprland (**single-pixel-buffer catcher** / `hyprland-focus-grab-v1`). D4 font pair, open-licensed, in Phase 2.

**Known issues:**
- GTK4 shm-pool growth under animation (section 3, note 2): reported, not diagnosed, GL renderer untested.
- No GPU numbers; no multi-monitor test; no Devanagari / emoji test; Qt only at scale 1.0 and as `xdg_toplevel`.
- Host noise in microbenchmarks (ranges given).
- The 2-thread count of the Cairo client: the second thread appears only with Pango (the toy-text variant has one) and is parked with 0 wakeups; not investigated further [M].
- Nothing here has run on Hyprland yet; that is what `--live` is for.

**Waiting for your go-ahead.** I will not start Phase 2 until you lock Phase 1 or change it.

---

## Sources

- Phase 0: `docs/research.md` (Noctalia, Caelestia, JaKooLit; licences and source line references).
- [Hyprland wiki, IPC and config options](https://github.com/hyprwm/hyprland-wiki) (cloned 2026-12-04: `content/ipc/_index.md`, `content/configuring/core/config-options.md`).
- [Hyprland 0.57 on Linuxiac](https://linuxiac.com/hyprland-0-57-released-with-new-blur-effects-workspace-sharing/), [Hyprland 0.57.0 on Linux Compatible](https://www.linuxcompatible.org/story/hyprland-0570-released-legacy-conf-dropped-window-wobble-arrives/).
- [ext-background-effect-v1 on wayland.app](https://wayland.app/protocols/ext-background-effect-v1), [single-pixel-buffer-v1 on wayland.app](https://wayland.app/protocols/single-pixel-buffer-v1).
- [MPRIS 2.2 Player interface](https://specifications.freedesktop.org/mpris-spec/2.2/Player_Interface.html), [Desktop Notifications spec 1.2, protocol](https://specifications.freedesktop.org/notification/1.2/protocol.html).
- [gtk4-layer-shell v1.3.0](https://github.com/wmww/gtk4-layer-shell) (MIT; `wlr-layer-shell-unstable-v1.xml` vendored with its header), wayland-protocols 1.45 (system package).
- Measurements: `bench/results/matrix-sandbox.jsonl`, `micro-sandbox.jsonl`, `libcost-sandbox.jsonl`, rendered in `bench/results/report-sandbox.md`.
