#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""bench.py: PokeShell Phase-1 benchmark harness. Dev tooling only; the shell itself ships no Python.

  bench.py measure [--pid PID | -- CMD ...]   one process: RAM / CPU / wakeups / startup
  bench.py matrix  [--live]                   client x mode x scale matrix (private headless sway unless --live)
  bench.py micro                              compositor-free frame-cost microbenchmarks
  bench.py libcost                            incremental resident cost of cairo/pango/librsvg/libsystemd/libpulse
  bench.py report FILE...                     markdown tables from the JSONL files written above

What is measured, and how (the numbers are only as good as these definitions):
  * RAM       /proc/PID/smaps_rollup summed over the process tree. PSS is primary (shared pages split between the
              processes that map them); RSS is shown too. "VmHWM" is peak RSS (startup spike).
  * CPU       delta of /proc/PID/task/*/schedstat field 1 (exact on-CPU ns, all threads) / wall time.
  * Wakeups   delta of voluntary+nonvoluntary context switches summed over all threads / wall time. A thread that
              is blocked in poll() and woken N times shows up as ~N switches. This is the "is it really idle" metric.
  * Startup   process launch (CLOCK_REALTIME just before fork/exec from this script, ~1-3 ms of Python overhead
              included) -> the client's own "READY" line (first frame delivered). Warm page cache: libraries are
              already in RAM. A cold start (after drop_caches) needs root on the target machine.
  * Frames    clients print COMMITS <n> on SIGUSR1; (n1-n0)/window = frames actually presented per second.
Client side only: compositor CPU/GPU cost is not included (sway+pixman here, Hyprland+GPU on a real box).
"""
from __future__ import annotations

import argparse
import json
import os
import platform
import re
import shutil
import signal
import statistics
import subprocess
import sys
import tempfile
import threading
import time
from pathlib import Path

HERE = Path(__file__).resolve().parent
REPO = HERE.parent
DEFAULT_BUILD = REPO / "build" / "bench"
RESULTS = HERE / "results"


# --------------------------------------------------------------------------------------------- /proc sampling
def _read(path: str) -> str:
    try:
        with open(path) as f:
            return f.read()
    except OSError:
        return ""


def process_tree(pid: int) -> list[int]:
    out, todo = [], [pid]
    while todo:
        p = todo.pop()
        if not os.path.isdir(f"/proc/{p}"):
            continue
        out.append(p)
        try:
            for tid in os.listdir(f"/proc/{p}/task"):
                todo += [int(x) for x in _read(f"/proc/{p}/task/{tid}/children").split()]
        except OSError:
            pass
    return out


SMAPS_KEYS = ("Rss", "Pss", "Pss_Anon", "Pss_File", "Pss_Shmem", "Private_Clean", "Private_Dirty")


def sample_mem(pids: list[int]) -> dict:
    t = dict.fromkeys(SMAPS_KEYS, 0)
    hwm = 0
    for p in pids:
        for line in _read(f"/proc/{p}/smaps_rollup").splitlines():
            k, _, v = line.partition(":")
            if k in t:
                t[k] += int(v.split()[0])
        m = re.search(r"VmHWM:\s+(\d+)", _read(f"/proc/{p}/status"))
        if m:
            hwm += int(m.group(1))
    t["VmHWM"] = hwm
    return t


def sample_sched(pids: list[int]) -> tuple[int, int, int]:
    ctx = cpu_ns = threads = 0
    for p in pids:
        try:
            tids = os.listdir(f"/proc/{p}/task")
        except OSError:
            continue
        for tid in tids:
            threads += 1
            st = _read(f"/proc/{p}/task/{tid}/status")
            for m in re.finditer(r"voluntary_ctxt_switches:\s+(\d+)", st):  # also matches nonvoluntary_*
                ctx += int(m.group(1))
            ss = _read(f"/proc/{p}/task/{tid}/schedstat").split()
            if ss:
                cpu_ns += int(ss[0])
    return ctx, cpu_ns, threads


# --------------------------------------------------------------------------------------------- client process
class Client:
    """Launches a client, parses its stdout protocol lines (COMMIT/READY/COMMITS/BUF/SCALE/...)."""

    def __init__(self, cmd: list[str], env: dict, logpath: Path):
        self.log = open(logpath, "wb")
        self.t_launch = time.time_ns()
        self.p = subprocess.Popen([str(c) for c in cmd], env=env, stdout=subprocess.PIPE, stderr=self.log,
                                  text=True, bufsize=1, start_new_session=True)
        self.ev: dict[str, list[list[str]]] = {}
        self.cv = threading.Condition()
        threading.Thread(target=self._pump, daemon=True).start()

    def _pump(self):
        for line in self.p.stdout:  # type: ignore[union-attr]
            f = line.split()
            if f:
                with self.cv:
                    self.ev.setdefault(f[0], []).append(f[1:])
                    self.cv.notify_all()
        with self.cv:
            self.cv.notify_all()

    def count(self, name: str) -> int:
        with self.cv:
            return len(self.ev.get(name, []))

    def wait(self, name: str, n: int = 1, timeout: float = 20.0):
        end = time.monotonic() + timeout
        with self.cv:
            while len(self.ev.get(name, [])) < n:
                left = end - time.monotonic()
                if left <= 0 or (self.p.poll() is not None and len(self.ev.get(name, [])) < n):
                    return None
                self.cv.wait(min(left, 0.1))
            return self.ev[name][n - 1]

    def commits(self, timeout: float = 1.0):
        n0 = self.count("COMMITS")
        try:
            self.p.send_signal(signal.SIGUSR1)
        except ProcessLookupError:
            return None
        r = self.wait("COMMITS", n0 + 1, timeout)
        return int(r[0]) if r else None

    def stop(self):
        if self.p.poll() is None:
            self.p.send_signal(signal.SIGTERM)
            try:
                self.p.wait(3)
            except subprocess.TimeoutExpired:
                self.p.kill()
                self.p.wait()
        self.log.close()


def measure_one(cmd: list[str] | None, env: dict, duration: float, settle: float, logpath: Path,
                attach: int | None = None) -> dict:
    res: dict = {}
    client = None
    if attach is None:
        client = Client(cmd, env, logpath)  # type: ignore[arg-type]
        pid = client.p.pid
        commit = client.wait("COMMIT", 1, 30)
        if commit is None:
            tail = _read(str(logpath))[-600:]
            client.stop()
            raise RuntimeError(f"no COMMIT within 30 s (exit={client.p.returncode}); stderr tail: {tail!r}")
        res["startup_commit_ms"] = round((int(commit[0]) - client.t_launch) / 1e6, 1)
        ready = client.wait("READY", 1, 5)
        res["startup_ready_ms"] = round((int(ready[0]) - client.t_launch) / 1e6, 1) if ready else None
    else:
        pid = attach
    try:
        time.sleep(settle)
        n0 = client.commits() if client else None
        pids = process_tree(pid)
        ctx0, cpu0, _ = sample_sched(pids)
        w0 = time.monotonic_ns()
        time.sleep(duration)
        pids = process_tree(pid)
        ctx1, cpu1, threads = sample_sched(pids)
        w1 = time.monotonic_ns()
        mem = sample_mem(pids)
        n1 = client.commits() if client else None
        if client and client.p.poll() is not None:
            raise RuntimeError("client died during the measurement window")
        wall = (w1 - w0) / 1e9
        res.update(
            window_s=round(wall, 2),
            rss_mb=round(mem["Rss"] / 1024, 1),
            pss_mb=round(mem["Pss"] / 1024, 1),
            private_mb=round((mem["Private_Clean"] + mem["Private_Dirty"]) / 1024, 1),
            pss_anon_mb=round(mem["Pss_Anon"] / 1024, 1),
            pss_file_mb=round(mem["Pss_File"] / 1024, 1),
            hwm_mb=round(mem["VmHWM"] / 1024, 1),
            threads=threads,
            cpu_pct=round((cpu1 - cpu0) / 1e9 / wall * 100, 3),
            wakeups_per_s=round((ctx1 - ctx0) / wall, 2),
            fps=round((n1 - n0) / wall, 1) if (n0 is not None and n1 is not None) else None,
        )
        if client:
            for k in ("GLOBALS", "SCALE", "BUF", "RENDERER", "BACKEND"):
                if client.ev.get(k):
                    res[k.lower()] = " ".join(client.ev[k][-1])
    finally:
        if client:
            client.stop()
    return res


# --------------------------------------------------------------------------------------------- headless sway
class Sway:
    def __init__(self, scale: float, w: int, h: int, outdir: Path):
        self.rt = tempfile.mkdtemp(prefix="pokebench-rt-")
        os.chmod(self.rt, 0o700)
        conf = (HERE / "sway-headless.conf").read_text()
        conf = conf.replace("__SCALE__", f"{scale:g}").replace("__W__", str(w)).replace("__H__", str(h))
        conf_path = Path(self.rt) / "sway.conf"
        conf_path.write_text(conf)
        env = {k: v for k, v in os.environ.items() if k not in ("WAYLAND_DISPLAY", "DISPLAY", "SWAYSOCK", "I3SOCK")}
        env.update(XDG_RUNTIME_DIR=self.rt, WLR_BACKENDS="headless", WLR_RENDERER="pixman", WLR_LIBINPUT_NO_DEVICES="1")
        self.log = open(outdir / f"sway-{scale:g}.log", "wb")
        self.p = subprocess.Popen(["sway", "-c", str(conf_path)], env=env, stdout=self.log, stderr=self.log)
        self.display = None
        deadline = time.time() + 20
        while time.time() < deadline and self.display is None:
            if self.p.poll() is not None:
                raise RuntimeError("sway exited early; see " + self.log.name)
            socks = [x for x in os.listdir(self.rt) if x.startswith("wayland-") and not x.endswith(".lock")]
            if socks:
                self.display = socks[0]
            time.sleep(0.1)
        if self.display is None:
            raise RuntimeError("sway did not create a wayland socket")
        time.sleep(0.7)
        self.logical = (round(w / scale), round(h / scale))
        try:
            swaysock = next(str(p) for p in Path(self.rt).glob("sway-ipc.*.sock"))
            out = subprocess.run(["swaymsg", "-s", swaysock, "-t", "get_outputs", "-r"], capture_output=True, text=True, timeout=5)
            rect = json.loads(out.stdout)[0]["rect"]
            self.logical = (int(rect["width"]), int(rect["height"]))
        except Exception:  # noqa: BLE001 - best effort, fall back to the computed size
            pass

    def env(self) -> dict:
        return {"XDG_RUNTIME_DIR": self.rt, "WAYLAND_DISPLAY": self.display}

    def stop(self):
        if self.p.poll() is None:
            self.p.send_signal(signal.SIGTERM)
            try:
                self.p.wait(5)
            except subprocess.TimeoutExpired:
                self.p.kill()
        self.log.close()
        shutil.rmtree(self.rt, ignore_errors=True)


# --------------------------------------------------------------------------------------------- scenarios
def scenarios(quick: bool = False) -> list[dict]:
    S: list[dict] = []

    def add(client, mode, scale=1.0, anim=0, extra=(), tag=""):
        name = f"{client}/{mode}" + (f"+{anim}fps" if anim else "") + (f"[{tag}]" if tag else "") + f"@{scale:g}"
        S.append(dict(id=name, client=client, mode=mode, scale=scale, anim=anim, extra=list(extra)))

    scales = (1.0,) if quick else (1.0, 1.5)
    for sc in scales:
        for m in ("bar", "island", "panel", "full"):
            add("cairo", m, sc)
        add("cairo", "bar", sc, anim=8)
        add("cairo", "panel", sc, anim=60)
    add("cairo", "full", 1.0, anim=8)
    add("cairo", "full", 1.0, anim=8, extra=["--no-damage"], tag="no-damage")
    add("cairo", "bar", 1.0, extra=["--text", "cairo"], tag="toytext")
    for sc in scales:
        for m in ("bar", "panel", "full"):
            add("gtk4", m, sc)
        add("gtk4", "bar", sc, anim=8)
        add("gtk4", "panel", sc, anim=60)
    add("gtk4", "island", 1.0)
    for m in ("bar", "island", "panel", "full"):
        add("qt", m, 1.0)
    add("qt", "bar", 1.0, anim=8)
    add("qt", "panel", 1.0, anim=60)
    return S


def client_cmd(s: dict, build: Path, logical: tuple[int, int]) -> tuple[list, dict]:
    anim = ["--anim-fps", str(s["anim"])] if s["anim"] else []
    env: dict = {}
    if s["client"] == "cairo":
        cmd = [build / "wl_cairo_bar", "--mode", s["mode"], *anim, *s["extra"]]
    elif s["client"] == "gtk4":
        cmd = [build / "gtk4_bar", "--mode", s["mode"], "--out-w", str(logical[0]), *anim]
        env.update(GSK_RENDERER="cairo", GDK_BACKEND="wayland", GTK_A11Y="none", NO_AT_BRIDGE="1", GSETTINGS_BACKEND="memory")
    elif s["client"] == "qt":
        cmd = [build / "qt_runner", "--mode", s["mode"], "--qml-dir", HERE, "--out-w", str(logical[0]), "--out-h", str(logical[1]), *anim]
        env.update(QT_QPA_PLATFORM="wayland", QT_QUICK_BACKEND="software", QT_LOGGING_RULES="qt.qpa.*=false",
                   QT_WAYLAND_DISABLE_WINDOWDECORATION="1")
    else:
        raise ValueError(s["client"])
    return cmd, env


def meta() -> dict:
    cpu = next((l.split(":", 1)[1].strip() for l in _read("/proc/cpuinfo").splitlines() if l.startswith("model name")), "?")
    ver = subprocess.run(["sway", "--version"], capture_output=True, text=True).stdout.strip() if shutil.which("sway") else None
    return dict(kind="meta", date=time.strftime("%Y-%m-%d %H:%M:%S"), kernel=platform.release(), cpu=cpu, ncpu=os.cpu_count(),
                mem_mb=int(re.search(r"MemTotal:\s+(\d+)", _read("/proc/meminfo")).group(1)) // 1024, sway=ver)


def append(out: Path, row: dict):
    out.parent.mkdir(parents=True, exist_ok=True)
    with open(out, "a") as f:
        f.write(json.dumps(row) + "\n")


# --------------------------------------------------------------------------------------------- subcommands
def cmd_measure(a):
    env = dict(os.environ)
    if a.pid:
        r = measure_one(None, env, a.duration, a.settle, Path(os.devnull), attach=a.pid)
    else:
        if not a.cmd:
            sys.exit("measure: give --pid PID or -- CMD ...")
        r = measure_one(a.cmd, env, a.duration, a.settle, Path(tempfile.gettempdir()) / "bench-measure.log")
    print(json.dumps(r, indent=2))


def cmd_matrix(a):
    build = Path(a.build).resolve()
    out = Path(a.out) if a.out else RESULTS / f"matrix-{time.strftime('%Y%m%d-%H%M%S')}.jsonl"
    logdir = out.parent / (out.stem + ".logs")
    logdir.mkdir(parents=True, exist_ok=True)
    avail = {c: (build / b).exists() for c, b in (("cairo", "wl_cairo_bar"), ("gtk4", "gtk4_bar"), ("qt", "qt_runner"))}
    todo = [s for s in scenarios(a.quick) if avail[s["client"]] and (not a.only or re.search(a.only, s["id"]))]
    if a.live:
        todo = [s for s in todo if s["scale"] == 1.0]
    done: set[tuple[str, int]] = set()  # (scenario id, run) already measured; --resume skips them
    if a.resume and out.exists():
        for line in _read(str(out)).splitlines():
            try:
                r = json.loads(line)
            except ValueError:
                continue
            if r.get("kind") == "run" and "error" not in r:
                done.add((r["id"], r["run"]))
    print(f"[matrix] {len(todo)} scenarios x {a.runs} runs -> {out} ({len(done)} runs already done)", flush=True)
    if not out.exists() or not _read(str(out)).strip():
        append(out, dict(meta(), live=a.live, runs=a.runs, duration=a.duration, settle=a.settle, clients=avail))
    deadline = time.monotonic() + a.budget_s if a.budget_s else None
    warmed: set[str] = set()

    def rid(s: dict, sc: float) -> str:
        return s["id"].replace(f"@{sc:g}", "@live") if a.live else s["id"]

    groups = sorted({s["scale"] for s in todo if any((rid(s, s["scale"]), i) not in done for i in range(a.runs))})
    for sc in groups:
        sway = None
        if a.live:
            base_env = dict(os.environ)
            logical = (0, 0)
            suffix = "live"
        else:
            sway = Sway(sc, a.width, a.height, logdir)
            base_env = {**os.environ, **sway.env()}
            logical = sway.logical
            suffix = f"{sc:g}"
            print(f"[matrix] sway up: scale={sc:g} logical={logical[0]}x{logical[1]} display={sway.display}", flush=True)
        try:
            for s in [x for x in todo if x["scale"] == sc]:
                if all((rid(s, sc), i) in done for i in range(a.runs)):
                    continue
                cmd, cenv = client_cmd(s, build, logical)
                env = {**base_env, **cenv}
                if s["client"] not in warmed:  # first start builds font caches / QML caches: not representative
                    try:
                        measure_one(cmd, env, 0.5, 0.5, logdir / "warmup.log")
                    except Exception as e:  # noqa: BLE001
                        print(f"[matrix] warmup {s['client']} failed: {e}", flush=True)
                    warmed.add(s["client"])
                for i in range(a.runs):
                    if (rid(s, sc), i) in done:
                        continue
                    if deadline and time.monotonic() > deadline:
                        print("[matrix] time budget reached; re-run with --resume to continue", flush=True)
                        return
                    row = dict(kind="run", id=rid(s, sc), run=i,
                               client=s["client"], mode=s["mode"], scale=sc, anim=s["anim"], extra=s["extra"])
                    try:
                        row.update(measure_one(cmd, env, a.duration, a.settle, logdir / f"{re.sub(r'[^A-Za-z0-9_.+-]', '_', s['id'])}.{i}.log"))
                        print(f"[matrix] {row['id']:<34} run {i}: pss={row['pss_mb']:>6} MB rss={row['rss_mb']:>6} MB "
                              f"ready={row.get('startup_ready_ms')} ms cpu={row['cpu_pct']}% wake={row['wakeups_per_s']}/s fps={row['fps']}", flush=True)
                    except Exception as e:  # noqa: BLE001
                        row["error"] = str(e)
                        print(f"[matrix] {s['id']} run {i} FAILED: {e}", flush=True)
                    append(out, row)
                    time.sleep(0.5)
        finally:
            if sway:
                sway.stop()
    print(f"[matrix] done -> {out}", flush=True)


def cmd_micro(a):
    build = Path(a.build).resolve()
    out = Path(a.out) if a.out else RESULTS / f"micro-{time.strftime('%Y%m%d-%H%M%S')}.jsonl"
    append(out, dict(meta(), what="micro"))
    for text in ("pango", "cairo"):
        r = subprocess.run([str(build / "wl_cairo_bar"), "--bench", "--text", text, "--iters", str(a.iters)], capture_output=True, text=True)
        for line in r.stdout.splitlines():
            if line.startswith("{"):
                append(out, dict(json.loads(line), kind="micro"))
    print(f"[micro] -> {out}")


def cmd_libcost(a):
    build = Path(a.build).resolve()
    out = Path(a.out) if a.out else RESULTS / f"libcost-{time.strftime('%Y%m%d-%H%M%S')}.jsonl"
    append(out, dict(meta(), what="libcost"))
    for probe in ("null", "cairo", "pango", "rsvg", "systemd", "pulse", "pipewire"):
        exe = build / f"libcost_{probe}"
        if not exe.exists():
            continue
        cmd = [str(exe)]
        env = dict(os.environ)
        daemon = None
        rt = None
        if probe == "systemd" and shutil.which("dbus-run-session"):
            cmd = ["dbus-run-session", "--", str(exe)]
        if probe == "pipewire" and shutil.which("pipewire"):
            # private PipeWire daemon (no session manager) so the client really connects
            rt = tempfile.mkdtemp(prefix="pokebench-pw-")
            os.chmod(rt, 0o700)
            env["XDG_RUNTIME_DIR"] = rt
            daemon = subprocess.Popen(["pipewire"], env=env, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
            for _ in range(50):
                if os.path.exists(os.path.join(rt, "pipewire-0")):
                    break
                time.sleep(0.1)
        rows = []
        try:
            for _ in range(a.runs):
                r = subprocess.run(cmd, capture_output=True, text=True, timeout=30, env=env)
                for line in r.stdout.splitlines():
                    if line.startswith("{"):
                        rows.append(json.loads(line))
        finally:
            if daemon:
                daemon.terminate()
                daemon.wait(5)
            if rt:
                shutil.rmtree(rt, ignore_errors=True)
        if rows:
            m = dict(rows[0])
            for k in ("rss_kb", "pss_kb", "private_kb", "pss_anon_kb", "pss_file_kb"):
                m[k] = int(statistics.median(r[k] for r in rows))
            append(out, dict(m, kind="libcost", runs=len(rows)))
    print(f"[libcost] -> {out}")


# --------------------------------------------------------------------------------------------- report
def med(v):
    v = [x for x in v if x is not None]
    return statistics.median(v) if v else None


def fmt(x, nd=1):
    return "n/a" if x is None else f"{x:.{nd}f}"


def rng(v, nd=1):
    v = [x for x in v if x is not None]
    if not v:
        return "n/a"
    return f"{statistics.median(v):.{nd}f} [{min(v):.{nd}f}–{max(v):.{nd}f}]"


def cmd_report(a):
    runs: dict[str, list[dict]] = {}
    micro, lib, metas = [], [], []
    for f in a.files:
        for line in _read(f).splitlines():
            if not line.strip():
                continue
            r = json.loads(line)
            k = r.get("kind")
            if k == "run" and "error" not in r:
                runs.setdefault(r["id"], []).append(r)
            elif k == "micro":
                micro.append(r)
            elif k == "libcost":
                lib.append(r)
            elif k == "meta":
                metas.append(r)
    for m in metas[:1]:
        print(f"*Host: {m.get('cpu')} · {m.get('ncpu')} vCPU · {m.get('mem_mb')} MB · kernel {m.get('kernel')} · {m.get('sway')}*\n")
    if runs:
        print("| scenario | n | PSS MB | RSS MB | private MB | startup ms | threads | idle CPU % | wakeups/s | fps |")
        print("|---|--:|---|--:|--:|--:|--:|---|--:|--:|")
        for sid, rs in runs.items():
            print(f"| `{sid}` | {len(rs)} | {rng([r['pss_mb'] for r in rs])} | {fmt(med([r['rss_mb'] for r in rs]))} | "
                  f"{fmt(med([r['private_mb'] for r in rs]))} | "
                  f"{fmt(med([r.get('startup_ready_ms') for r in rs]), 0)} | {fmt(med([r['threads'] for r in rs]), 0)} | "
                  f"{rng([r['cpu_pct'] for r in rs], 2)} | {fmt(med([r['wakeups_per_s'] for r in rs]), 1)} | {fmt(med([r.get('fps') for r in rs]), 1)} |")
        print()
    if micro:
        # Several micro runs may be present (the host is noisy): aggregate per benchmark as median of medians.
        groups: dict[tuple, list[dict]] = {}
        for r in micro:
            groups.setdefault((r["bench"], r["text"], r["scale"], r["px"]), []).append(r)
        print("| microbench | text | scale | px | runs | median µs (min–max over runs) | p95 µs | CPU @60 fps |")
        print("|---|---|--:|---|--:|---|--:|--:|")
        for (bench, text, scale, px), rs in groups.items():
            meds = [r["median_us"] for r in rs]
            print(f"| {bench} | {text} | {scale:g} | {px} | {len(rs)} | {statistics.median(meds):.0f} ({min(meds):.0f}–{max(meds):.0f}) | "
                  f"{statistics.median(r['p95_us'] for r in rs):.0f} | {statistics.median(meds) * 60 / 1e4:.2f}% |")
        print()
    if lib:
        base = next((r for r in lib if r["probe"] == "null"), None)
        print("| dependency probe | PSS KB | Δ vs null KB | RSS KB | Δ RSS KB | note |")
        print("|---|--:|--:|--:|--:|---|")
        for r in lib:
            d = (r["pss_kb"] - base["pss_kb"]) if base else None
            dr = (r["rss_kb"] - base["rss_kb"]) if base else None
            print(f"| {r['probe']} | {r['pss_kb']} | {d if d is not None else 'n/a'} | {r['rss_kb']} | {dr if dr is not None else 'n/a'} | {r.get('note','')} |")


def _on_sigterm(signum, frame):  # let `finally:` blocks stop sway and the client when `timeout` or a pause kills us
    raise KeyboardInterrupt


def main():
    signal.signal(signal.SIGTERM, _on_sigterm)
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = ap.add_subparsers(dest="cmd", required=True)

    m = sub.add_parser("measure")
    m.add_argument("--pid", type=int)
    m.add_argument("--duration", type=float, default=10)
    m.add_argument("--settle", type=float, default=2)
    m.add_argument("cmd", nargs="*")
    m.set_defaults(fn=cmd_measure)

    x = sub.add_parser("matrix")
    x.add_argument("--build", default=str(DEFAULT_BUILD))
    x.add_argument("--out")
    x.add_argument("--runs", type=int, default=3)
    x.add_argument("--duration", type=float, default=10)
    x.add_argument("--settle", type=float, default=2)
    x.add_argument("--width", type=int, default=1366)
    x.add_argument("--height", type=int, default=768)
    x.add_argument("--only", help="regex on scenario id")
    x.add_argument("--quick", action="store_true", help="scale 1.0 only")
    x.add_argument("--live", action="store_true", help="use the current compositor (WAYLAND_DISPLAY) instead of headless sway")
    x.add_argument("--resume", action="store_true", help="append to --out, skipping (scenario, run) pairs already measured")
    x.add_argument("--budget-s", type=float, default=0, help="stop cleanly at a run boundary after this many seconds (0 = no limit)")
    x.set_defaults(fn=cmd_matrix)

    u = sub.add_parser("micro")
    u.add_argument("--build", default=str(DEFAULT_BUILD))
    u.add_argument("--out")
    u.add_argument("--iters", type=int, default=500)
    u.set_defaults(fn=cmd_micro)

    l = sub.add_parser("libcost")
    l.add_argument("--build", default=str(DEFAULT_BUILD))
    l.add_argument("--out")
    l.add_argument("--runs", type=int, default=7)
    l.set_defaults(fn=cmd_libcost)

    r = sub.add_parser("report")
    r.add_argument("files", nargs="+")
    r.set_defaults(fn=cmd_report)

    a = ap.parse_args()
    a.fn(a)


if __name__ == "__main__":
    main()
