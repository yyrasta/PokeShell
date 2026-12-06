#!/usr/bin/env python3
"""Fake Hyprland IPC server for CI/dev (speaks the .socket.sock request protocol and .socket2.sock event stream).
Test tool only. Usage: HYPRLAND_INSTANCE_SIGNATURE=fake XDG_RUNTIME_DIR=... fake_hyprland.py [monitor-name]
Control: write lines like `emit openwindow>>...` or `set-active 3` to <dir>/ctl (a FIFO)."""
import json, os, selectors, socket, sys, stat

rt = os.environ["XDG_RUNTIME_DIR"]; sig = os.environ.get("HYPRLAND_INSTANCE_SIGNATURE", "fake")
d = f"{rt}/hypr/{sig}"; os.makedirs(d, exist_ok=True)
mon = sys.argv[1] if len(sys.argv) > 1 else "HEADLESS-1"
state = {"active": 1,
         "ws": {1: 2, 2: 1, 4: 1},
         "clients": [
           {"address": "0xa1", "class": "foot", "title": "~/dev/pokeshell", "workspace": {"id": 1}},
           {"address": "0xa2", "class": "firefox", "title": "Rust docs - Mozilla Firefox", "workspace": {"id": 1}},
           {"address": "0xa3", "class": "org.gnome.Nautilus", "title": "Files", "workspace": {"id": 2}},
           {"address": "0xa4", "class": "code", "title": "main.cpp - Visual Studio Code", "workspace": {"id": 4}}],
         "focus": "0xa1"}
log = open(f"{d}/requests.log", "a")

def listen(path):
    try: os.unlink(path)
    except FileNotFoundError: pass
    s = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM); s.bind(path); s.listen(8); s.setblocking(False); return s
req, ev = listen(f"{d}/.socket.sock"), listen(f"{d}/.socket2.sock")
ctl = f"{d}/ctl"
if os.path.exists(ctl): os.unlink(ctl)
os.mkfifo(ctl); ctl_fd = os.open(ctl, os.O_RDONLY | os.O_NONBLOCK)
subs = []; sel = selectors.DefaultSelector()
def emit(line):
    for c in subs[:]:
        try: c.sendall((line + "\n").encode())
        except OSError: subs.remove(c)
def workspaces():
    return [{"id": i, "name": str(i), "monitor": mon, "monitorID": 0, "windows": n} for i, n in sorted(state["ws"].items())]
def answer(cmd):
    log.write(cmd + "\n"); log.flush()
    if cmd == "j/workspaces": return json.dumps(workspaces())
    if cmd == "j/monitors": return json.dumps([{"id": 0, "name": mon, "focused": True, "activeWorkspace": {"id": state["active"], "name": str(state["active"])}}])
    if cmd == "j/clients": return json.dumps(state["clients"])
    if cmd == "j/activewindow":
        for c in state["clients"]:
            if c["address"] == state["focus"]: return json.dumps(c)
        return "{}"
    if cmd.startswith("dispatch workspace "):
        n = int(cmd.split()[-1]); state["active"] = n; state["ws"].setdefault(n, 0)
        emit(f"workspacev2>>{n},{n}"); emit(f"activewindowv2>>{state['focus']}"); return "ok"
    if cmd.startswith("dispatch focuswindow address:"):
        state["focus"] = cmd.split("address:")[1]; emit(f"activewindowv2>>{state['focus']}"); return "ok"
    if cmd.startswith("dispatch exit"): return "ok"
    return "unknown request"
sel.register(req, selectors.EVENT_READ, "req"); sel.register(ev, selectors.EVENT_READ, "ev"); sel.register(ctl_fd, selectors.EVENT_READ, "ctl")
print("fake hyprland ready", flush=True)
while True:
    for key, _ in sel.select():
        if key.data == "req":
            c, _ = req.accept(); data = b""
            c.settimeout(2)
            while True:
                chunk = c.recv(4096)
                if not chunk: break
                data += chunk
            c.sendall(answer(data.decode().strip()).encode()); c.close()
        elif key.data == "ev":
            c, _ = ev.accept(); subs.append(c)
        else:
            for line in os.read(ctl_fd, 4096).decode().splitlines():
                if line.startswith("emit "): emit(line[5:])
                elif line.startswith("set-active "):
                    state["active"] = int(line.split()[1]); emit(f"workspacev2>>{state['active']},{state['active']}")
