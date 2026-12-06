# PokeShell benchmark rig (Phase 1)

Dev tooling that puts numbers on the rendering decision. None of it ships in the shell, and the harness is Python only
because it is a harness: the shell's own hot path has no Python, JS or web view.

## What is in here

| file | what it is |
|---|---|
| `wl_cairo_bar.cpp` | Real Wayland client: wlr-layer-shell + `wl_shm` + `fractional-scale-v1` + `viewporter`, Cairo + Pango, buffer-age damage tracking, `poll(-1)` idle loop. Modes `bar`, `island`, `panel`, `full`. `--bench` runs compositor-free frame-cost microbenchmarks. |
| `gtk4_bar.c` | The same scene as GTK4 widgets + CSS + gtk4-layer-shell (what a GTK shell would build). |
| `qt_runner.cpp`, `qt_bar.qml`, `qt_panel.qml` | The same scene in Qt Quick (software scene-graph backend). |
| `libcost.c` | One probe per dependency (cairo, pango, librsvg, libsystemd, libpulse, libpipewire): initialise it, do one operation, print own PSS. |
| `bench.py` | The harness: `matrix`, `micro`, `libcost`, `measure`, `report`. |
| `sway-headless.conf` | Config for the private headless sway the harness starts. |
| `protocols/wlr-layer-shell-unstable-v1.xml` | Vendored protocol XML (MIT, header kept). The other protocols come from the system `wayland-protocols` package. |
| `results/` | JSONL from the sandbox run that backs `docs/phase1-architecture.md`. |

## Build

Fedora:

```sh
sudo dnf install gcc-c++ cmake ninja-build pkgconf-pkg-config wayland-devel wayland-protocols-devel \
     cairo-devel pango-devel gtk4-devel librsvg2-devel systemd-devel pulseaudio-libs-devel pipewire-devel \
     qt6-qtbase-devel qt6-qtdeclarative-devel qt6-qtwayland sway
# gtk4-layer-shell: dnf install gtk4-layer-shell-devel if your release ships it, otherwise build v1.3.0 from source
cmake -S bench -B build/bench -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build/bench
```

Arch: `pacman -S base-devel cmake ninja wayland wayland-protocols cairo pango gtk4 gtk4-layer-shell librsvg libpulse pipewire qt6-base qt6-declarative qt6-wayland sway`.

Optional targets (`gtk4_bar`, `qt_runner`, `libcost_*`) are skipped when their dependencies are missing. If you built
gtk4-layer-shell locally, point `PKG_CONFIG_PATH` at its install prefix before running cmake.

## Run

```sh
python3 bench/bench.py matrix  --build build/bench            # headless sway, private runtime dir, 3 runs per scenario
python3 bench/bench.py matrix  --build build/bench --live     # your real compositor (Hyprland): scale-1.0 scenarios only
python3 bench/bench.py micro   --build build/bench            # frame-cost microbenchmarks, no compositor needed
python3 bench/bench.py libcost --build build/bench            # what each dependency costs resident
python3 bench/bench.py report  bench/results/*.jsonl          # markdown tables

# any running process, e.g. a baseline for Noctalia or Caelestia on your own machine:
python3 bench/bench.py measure --pid "$(pgrep -x noctalia | head -1)" --duration 30
```

`--live` puts real surfaces on your real screen for about half a minute per scenario. That is expected.

## Definitions (what the numbers mean)

- **PSS** (primary) and **RSS**: `/proc/PID/smaps_rollup`, summed over the process tree. PSS splits shared pages between the
  processes that map them, so a library only this client uses counts fully; `RSS` counts every mapped page fully.
- **Idle CPU**: delta of `/proc/PID/task/*/schedstat` field 1 (exact on-CPU nanoseconds, all threads) over the window.
- **Wakeups/s**: delta of voluntary + nonvoluntary context switches summed over all threads. A thread parked in `poll()`
  and woken N times shows up as about N switches. This is the "is it really idle" number.
- **Startup**: script-side `CLOCK_REALTIME` just before `exec` to the client's own `READY` line (first frame delivered).
  Warm page cache, so libraries are already in RAM; a cold start needs `drop_caches` (root) on the target machine.
  GTK4 and Qt print READY at their first frame-clock/`frameSwapped` signal, which is within about one frame of the real commit.
- **fps**: clients print `COMMITS <n>` on `SIGUSR1`; the harness uses `(n1 - n0) / window`.
- **Window**: 2 s settle, then 10 s. 3 runs per scenario, median reported with min-max.

## Known limits (read before quoting any number)

1. **No GPU.** The sandbox has none, so GL/Vulkan paths are not represented: GTK4 runs with `GSK_RENDERER=cairo`, Qt Quick
   with the `software` scene-graph backend. Real Qt/GTK shells use the GPU renderers, which have different RAM
   (driver, shader caches, dmabuf pools) and CPU profiles. Measure those on your machine with `--live` and `measure --pid`.
2. **Client side only.** Compositor cost (sway + pixman here, Hyprland + GPU on your box) is not in the numbers.
3. **Qt runs as a plain `xdg_toplevel`.** `layer-shell-qt` is Qt5-only in the sandbox distro. The layer role does not change
   the toolkit's own resident cost or CPU. Qt 6.4 also has no fractional-scale support, so Qt is only run at scale 1.0.
4. **GTK4 anomaly.** With `GSK_RENDERER=cairo` and a continuously animating surface, GTK 4.14.5 created a new `wl_shm` pool per
   frame and destroyed almost none (99 pools created, 2 destroyed in about 3 s), so PSS grows by about 13 MB/s. The custom client
   stays flat. Not verified with the GL renderer or a newer GTK, so animated-GTK memory is reported but not used as an argument.
5. **Headless output is 60 Hz.** `fps` saturates at 60 by construction.
6. **Fonts and caches.** The Pango probe includes fontconfig + one font load. On a machine with many fonts or CJK fonts the file-backed
   share is larger. Each client gets one discarded warm-up run so first-run cache builds do not pollute startup numbers.
7. **Demo art is a placeholder** (a green blob drawn from 12x12 pixels). No third-party sprites, names or audio are used anywhere.
