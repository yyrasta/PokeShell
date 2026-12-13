#!/usr/bin/env python3
"""Fake niri IPC server for CI/dev. Speaks niri's JSON-lines protocol on $NIRI_SOCKET (EventStream + a few requests/actions).
Test tool only; shapes follow niri-ipc 26.4 (externally tagged serde enums). Requests are logged to $XDG_RUNTIME_DIR/niri-fake.log.
Usage: NIRI_SOCKET=/path XDG_RUNTIME_DIR=... fake_niri.py [output-name]"""
import json, os, selectors, socket, sys

path = os.environ["NIRI_SOCKET"]; rt = os.environ["XDG_RUNTIME_DIR"]
out = sys.argv[1] if len(sys.argv) > 1 else "HEADLESS-1"
log = open(f"{rt}/niri-fake.log", "a")
ws = [dict(id=11, idx=1, name=None, output=out, is_urgent=False, is_active=True, is_focused=True, active_window_id=1),
      dict(id=12, idx=2, name=None, output=out, is_urgent=False, is_active=False, is_focused=False, active_window_id=3),
      dict(id=13, idx=3, name=None, output=out, is_urgent=False, is_active=False, is_focused=False, active_window_id=None)]
def win(i, app, title, w, focused=False):
    return dict(id=i, title=title, app_id=app, pid=1000 + i, workspace_id=w, is_focused=focused, is_floating=False, is_urgent=False,
                layout={}, focus_timestamp=None)
wins = {1: win(1, "foot", "~/dev/pokeshell", 11, True), 2: win(2, "firefox", "Rust docs - Mozilla Firefox", 11),
        3: win(3, "org.gnome.Nautilus", "Files", 12)}
subs = []
try: os.unlink(path)
except FileNotFoundError: pass
srv = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM); srv.bind(path); srv.listen(8); srv.setblocking(False)
sel = selectors.DefaultSelector(); sel.register(srv, selectors.EVENT_READ, "srv")

def emit(ev):
    line = (json.dumps(ev) + "\n").encode()
    for c in subs[:]:
        try: c.sendall(line)
        except OSError: subs.remove(c)
def full_state():
    return [{"WorkspacesChanged": {"workspaces": ws}}, {"WindowsChanged": {"windows": list(wins.values())}}]
def activate(wid):
    target = next(w for w in ws if w["id"] == wid)
    for w in ws:
        if w["output"] == target["output"]: w["is_active"] = w["id"] == wid
        w["is_focused"] = w["id"] == wid
    emit({"WorkspaceActivated": {"id": wid, "focused": True}})
def handle(req):
    log.write(json.dumps(req) + "\n"); log.flush()
    if req == "Version": return {"Ok": {"Version": "26.04-fake"}}
    if isinstance(req, dict) and "Action" in req:
        (name, body), = req["Action"].items()
        if name == "FocusWorkspace":
            ref = body["reference"]
            if "Id" in ref: activate(ref["Id"])
            elif "Index" in ref: activate(next(w["id"] for w in ws if w["idx"] == ref["Index"]))
        elif name == "FocusWindow":
            for w in wins.values(): w["is_focused"] = w["id"] == body["id"]
            emit({"WindowFocusChanged": {"id": body["id"]}})
        elif name == "Quit": pass
        return {"Ok": "Handled"}
    return {"Err": "unsupported request in fake niri"}

cfgdir = os.path.dirname(os.environ.get("NIRI_CONFIG", "")) or None
managed = os.path.join(cfgdir, "pokeshell.kdl") if cfgdir else None
last_mtime = None
def check_config():
    """Mimic niri's live reload: emit ConfigLoaded when pokeshell.kdl changes; 'failed' if it contains `gaps 33`
    (a stand-in for an error niri finds but `niri validate` on the candidate cannot)."""
    global last_mtime
    if not managed: return
    try: m = os.stat(managed).st_mtime_ns
    except FileNotFoundError: m = None
    if m != last_mtime:
        first = last_mtime is None
        last_mtime = m
        if first or m is None: return
        failed = "gaps 33" in open(managed).read()
        log.write(json.dumps({"ConfigReload": {"failed": failed}}) + "\n"); log.flush()
        emit({"ConfigLoaded": {"failed": failed}})

print("fake niri ready", flush=True)
bufs = {}
while True:
    check_config()
    for key, _ in sel.select(timeout=0.25):
        if key.data == "srv":
            c, _ = srv.accept(); c.setblocking(False); sel.register(c, selectors.EVENT_READ, "cli"); bufs[c] = b""
            continue
        c = key.fileobj
        try: d = c.recv(65536)
        except BlockingIOError: continue
        if not d:
            sel.unregister(c); bufs.pop(c, None)
            if c in subs: subs.remove(c)
            c.close(); continue
        bufs[c] += d
        while b"\n" in bufs[c]:
            line, bufs[c] = bufs[c].split(b"\n", 1)
            req = json.loads(line)
            if req == "EventStream":
                c.sendall(b'{"Ok":"Handled"}\n'); subs.append(c)
                for ev in full_state(): c.sendall((json.dumps(ev) + "\n").encode())
            else:
                c.sendall((json.dumps(handle(req)) + "\n").encode())
