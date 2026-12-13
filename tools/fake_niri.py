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
output = dict(name=out, make="Fake", model="Virtual 1366", serial=None, physical_size=[300, 190], is_custom_mode=False, vrr_supported=False, vrr_enabled=False,
              modes=[dict(width=1366, height=768, refresh_rate=60000, is_preferred=True), dict(width=1280, height=720, refresh_rate=60000, is_preferred=False),
                     dict(width=1280, height=720, refresh_rate=30000, is_preferred=False), dict(width=1024, height=768, refresh_rate=60000, is_preferred=False)],
              current_mode=0, logical=dict(x=0, y=0, width=1366, height=768, scale=1.0, transform="Normal"))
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
    if req == "Outputs": return {"Ok": {"Outputs": {out: output}}}
    if isinstance(req, dict) and "Output" in req:
        body = req["Output"]; act = body["action"]
        if body["output"] != out: return {"Err": "no such output"}
        (kind, arg), = act.items()
        if kind == "Mode":
            m = arg["mode"]
            if m == "Automatic": output["current_mode"] = 0
            else:
                spec = m["Specific"]
                idx = next((i for i, x in enumerate(output["modes"]) if x["width"] == spec["width"] and x["height"] == spec["height"] and (spec["refresh"] is None or abs(x["refresh_rate"] / 1000 - spec["refresh"]) < 0.5)), None)
                if idx is None: return {"Err": "no such mode"}
                output["current_mode"] = idx
            md = output["modes"][output["current_mode"]]; output["logical"]["width"] = md["width"]; output["logical"]["height"] = md["height"]
        elif kind == "Scale": output["logical"]["scale"] = 1.0 if arg["scale"] == "Automatic" else arg["scale"]["Specific"]
        elif kind == "Transform": output["logical"]["transform"] = arg["transform"]
        return {"Ok": "Handled"}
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
