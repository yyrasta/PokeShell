#!/usr/bin/env python3
"""End-to-end checks against a running dev session (tools/dev-session.sh must have been run; env in /tmp/ps-env.sh).
Drives the real shell through its IPC test hooks, the fake Hyprland, and the session D-Bus. Exit code != 0 on failure."""
import json, os, socket, subprocess, sys, time

env = {}
for line in open("/tmp/ps-env.sh"):
    if line.startswith("export "):
        for part in line[7:].split("; export "):
            k, _, v = part.strip().rstrip(";").partition("=")
            env[k] = v.strip("'")
os.environ.update(env)
sock = f"{env['XDG_RUNTIME_DIR']}/pokeshell/{env['WAYLAND_DISPLAY']}.sock"
NIRI = "NIRI_SOCKET=" in open("/tmp/ps-env.sh").read()
hypr_log = f"{env['XDG_RUNTIME_DIR']}/hypr/fake/requests.log"
niri_log = f"{env['XDG_RUNTIME_DIR']}/niri-fake.log"
fails = 0

def ipc(cmd, **args):
    s = socket.socket(socket.AF_UNIX); s.connect(sock)
    s.sendall((json.dumps({"cmd": cmd, "args": args}) + "\n").encode()); data = b""
    while not data.endswith(b"\n"):
        c = s.recv(65536)
        if not c: break
        data += c
    return json.loads(data)
def check(name, cond, extra=""):
    global fails
    print(("PASS " if cond else "FAIL ") + name + (f"  [{extra}]" if extra and not cond else ""))
    if not cond: fails += 1
def settle(t=0.35): time.sleep(t)

ipc("layout.set", name="island"); settle(0.8)
st = ipc("status")["data"]
check("status: 3 island bars, compositor connected", st["bars"] == 3 and st["compositor_connected"] is True and st["compositor"] == ("niri" if NIRI else "hyprland"), st)
check("status: output 1366x768", st["outputs"][0]["width"] == 1366)

# --- workspace click -> Hyprland dispatch ------------------------------------------------------------------------------
tree = ipc("test.tree", surface="bar:island-left")["data"]
buttons = [n for n in tree if n.get("button")]
check("workspaces: 5 buttons on the left pill", len(buttons) == 5, len(buttons))
if len(buttons) >= 3:
    b = buttons[2]
    ipc("test.click", surface="bar:island-left", x=b["x"] + b["w"] / 2, y=b["y"] + b["h"] / 2)
    settle()
    if NIRI:
        check("niri: click ws3 sends FocusWorkspace Id 13", '"FocusWorkspace"' in open(niri_log).read() and '"Id": 13' in open(niri_log).read(), open(niri_log).read()[-200:])
    else:
        check("click ws3 sends 'dispatch workspace 3'", "dispatch workspace 3" in open(hypr_log).read())
    tree2 = ipc("test.tree", surface="bar:island-left")["data"]
    check("bar re-laid out after workspace event (still 5 buttons)", len([n for n in tree2 if n.get("button")]) >= 5)

# --- launcher ---------------------------------------------------------------------------------------------------------
n = ipc("launcher.query", text="libre")["data"]
settle()
check("launcher: query 'libre' finds apps", n > 0, n)
check("launcher surface exists", "launcher" in ipc("test.surfaces")["data"])
ipc("test.key", surface="launcher", sym=0xff54)   # Down
ipc("test.key", surface="launcher", sym=0xff1b)   # Escape (closes on defer)
settle()
check("launcher: Escape closes it", "launcher" not in ipc("test.surfaces")["data"])
n = ipc("launcher.query", text="zzzzqqq")["data"]
check("launcher: nonsense query -> 0 results, no crash", n == 0)
ipc("launcher.close")

# --- launcher keyboard navigation (arrows / Tab / Page) must not crash and keep the surface alive ---------------------------
ipc("launcher.open"); settle(0.5)
for sym in (0xff53, 0xff54, 0xff51, 0xff52, 0xff09, 0xfe20, 0xff56, 0xff55):   # Right Down Left Up Tab ISO_Left_Tab PgDn PgUp
    ipc("test.key", surface="launcher", sym=sym)
settle(0.3)
check("launcher: arrow/tab/page keys handled, still open", "launcher" in ipc("test.surfaces")["data"])
ipc("test.key", surface="launcher", sym=0xff1b); settle(0.5)
check("launcher: closed after Escape (animated)", "launcher" not in ipc("test.surfaces")["data"])

# --- settings app: toggling a module persists to state.toml and hides it ---------------------------------------------------
ipc("settings.open", page=3); settle(0.6)
check("settings window opens", "settings" in ipc("test.surfaces")["data"])
tree = ipc("test.tree", surface="settings")["data"]
idx = next((i for i, n in enumerate(tree) if n.get("text") == "Clock"), -1)
check("settings: Modules page lists 'Clock'", idx >= 0)
if idx >= 0:
    d = tree[idx]["d"]
    row = next(n for n in reversed(tree[:idx]) if n["d"] == d - 2)
    ipc("test.click", surface="settings", x=row["x"] + row["w"] - 30, y=row["y"] + row["h"] / 2); settle(1.0)
    import re
    home = re.search(r"HOME=(\S+)", open("/tmp/ps-env.sh").read()).group(1)
    sp = os.path.join(home, ".local/state/pokeshell/state.toml")
    state = open(sp).read() if os.path.exists(sp) else ""
    check("settings: toggle writes hidden_modules to state.toml", "hidden_modules" in state and "clock" in state, state[-200:])
    check("settings: window survives the UI rebuild", "settings" in ipc("test.surfaces")["data"])
    tree = ipc("test.tree", surface="settings")["data"]
    idx = next((i for i, n in enumerate(tree) if n.get("text") == "Clock"), -1)
    d = tree[idx]["d"]; row = next(n for n in reversed(tree[:idx]) if n["d"] == d - 2)
    ipc("test.click", surface="settings", x=row["x"] + row["w"] - 30, y=row["y"] + row["h"] / 2); settle(0.8)   # un-hide again
ipc("settings.close"); settle(0.5)
check("settings: closes", "settings" not in ipc("test.surfaces")["data"])

# --- notifications over real D-Bus -------------------------------------------------------------------------------------
subprocess.run(["notify-send", "-a", "itest", "Hello from D-Bus", "<b>bold</b> body"], check=False)
settle(0.5)
surf = ipc("test.surfaces")["data"]
check("D-Bus notify-send creates a toast", "toast" in surf, surf)
tree = ipc("test.tree", surface="toast")["data"]
texts = [n.get("text") for n in tree if n.get("text")]
check("toast shows summary and stripped markup", "Hello from D-Bus" in texts and "bold body" in texts, texts)
ipc("notify.close", id=1); settle(0.4)
check("closing notification removes the toast surface", "toast" not in ipc("test.surfaces")["data"])
ipc("dnd.set", on=True)
subprocess.run(["notify-send", "-a", "itest", "silent one"], check=False); settle(0.4)
check("DND suppresses non-critical toast", "toast" not in ipc("test.surfaces")["data"])
subprocess.run(["notify-send", "-u", "critical", "-a", "itest", "urgent one"], check=False); settle(0.4)
check("DND still shows critical", "toast" in ipc("test.surfaces")["data"])
ipc("notify.close", id=3); ipc("notify.close", id=2); ipc("dnd.set", on=False); settle()
check("status unread counter tracks history", ipc("status")["data"]["unread"] >= 3)

# --- panel ---------------------------------------------------------------------------------------------------------------
ipc("panel.toggle"); settle(0.5)
check("control centre opens", "panel" in ipc("test.surfaces")["data"])
tree = ipc("test.tree", surface="panel")["data"]
chips = [n for n in tree if n.get("button")]
check("control centre has interactive buttons", len(chips) >= 10, len(chips))
ipc("panel.close")

# --- theme / layout switching rebuilds the UI --------------------------------------------------------------------------
for lay, nbars in (("dock", 2), ("sidebar", 1), ("minimal", 1), ("island", 3), ("capsule", 3), ("editorial", 3), ("rail", 1), ("dockbar", 1)):
    ipc("layout.set", name=lay); settle(0.5)
    st = ipc("status")["data"]
    check(f"layout {lay}: {nbars} bar surface(s)", st["layout"] == lay and st["bars"] == nbars, st["bars"])
for th in ("tidepool", "meadow-day", "ember-night"):
    ipc("theme.set", name=th); settle(0.4)
    check(f"theme {th} applied", ipc("status")["data"]["theme"] == th)
check("unknown theme rejected", ipc("theme.set", name="nope")["ok"] is False)
check("unknown command rejected", ipc("does.not.exist")["ok"] is False)
check("OSD shows", ipc("osd.show", kind="volume", value=0.4)["ok"]); settle(0.3)
check("OSD surface exists", "osd" in ipc("test.surfaces")["data"])
time.sleep(1.8)
check("OSD auto-hides", "osd" not in ipc("test.surfaces")["data"])

if NIRI:
    import re as _re
    home = _re.search(r"HOME=(\S+)", open("/tmp/ps-env.sh").read()).group(1)
    cfgd = f"{home}/.config/niri"
    os.makedirs(cfgd, exist_ok=True)
    mine = "// my config\ninput { }\n"
    open(f"{cfgd}/config.kdl", "w").write(mine)
    r = ipc("niri.set", gaps="21", ring_active="#ff8800")
    check("niri.set applies and validates", r.get("data", {}).get("validated") is True, r)
    check("pokeshell.kdl written with value", "gaps 21" in open(f"{cfgd}/pokeshell.kdl").read())
    check("config.kdl untouched by apply", open(f"{cfgd}/config.kdl").read() == mine)
    check("invalid value rejected", "error" in ipc("niri.set", gaps="999") or ipc("niri.set", gaps="999").get("ok") is False)
    check("file unchanged after rejection", "gaps 21" in open(f"{cfgd}/pokeshell.kdl").read())
    ipc("niri.set", gaps="22"); settle(1.0)
    ipc("niri.set", gaps="33"); settle(1.5)          # fake niri 'rejects' this one on reload
    check("rollback after niri rejects reload", "gaps 22" in open(f"{cfgd}/pokeshell.kdl").read())
    check("include added only on request, with backup", ipc("niri.include").get("data") is True and 'include "pokeshell.kdl"' in open(f"{cfgd}/config.kdl").read())
    check("config.kdl keeps user content", open(f"{cfgd}/config.kdl").read().startswith(mine))

    # real clicks/typing through the settings UI
    ipc("settings.open", page=7); settle(0.8)
    def tree(): return ipc("test.tree", surface="settings")["data"]
    def find_plus(label):
        t = tree()
        ly = next(n["y"] for n in t if n.get("text") == label)
        for i, n in enumerate(t):
            if n.get("button") and abs(n["y"] + n["h"] / 2 - (ly + 10)) < 24 and i + 1 < len(t) and t[i + 1].get("text") == "+":
                return n
        return None
    pl = find_plus("Window gaps")
    check("settings shows Window gaps stepper", pl is not None)
    if pl:
        ipc("test.click", surface="settings", x=pl["x"] + pl["w"] / 2, y=pl["y"] + pl["h"] / 2); settle(0.8)
        check("clicking + on Window gaps writes pokeshell.kdl", "gaps 23" in open(f"{cfgd}/pokeshell.kdl").read(), open(f"{cfgd}/pokeshell.kdl").read()[:300])
    ipc("settings.search", q="gaps"); settle(0.6)
    texts = [n.get("text") for n in tree()]
    check("search 'gaps' lists Window gaps", "Window gaps" in texts and "Window border" not in texts, texts)
    ipc("settings.search", q="nonexistent-xyz"); settle(0.6)
    check("search with no match says so", any(t and "Nothing matches" in t for t in [n.get("text") for n in tree()]))
    ipc("settings.search", q=""); settle(0.4)
    ipc("settings.open", page=10); settle(0.6)
    check("backups page lists backups", any(t and t.startswith("pokeshell-") for t in [n.get("text") for n in tree()]))

    # displays: live change -> keep (persist) and live change -> auto revert
    def mode_requests():
        out = []
        for l in open(niri_log):
            try: j = json.loads(l)
            except ValueError: continue
            if isinstance(j, dict) and "Output" in j and "Mode" in j["Output"]["action"]: out.append(j["Output"]["action"]["Mode"]["mode"])
        return out
    def click_label(text):
        t = tree()
        for i, n in enumerate(t):
            if n.get("button") and i + 1 < len(t) and t[i + 1].get("text") == text:
                ipc("test.click", surface="settings", x=n["x"] + n["w"] / 2, y=n["y"] + n["h"] / 2); return True
        return False
    ipc("settings.open", page=11); settle(1.0)
    check("displays page offers 1280x720 @60", click_label("1280x720 @60"))
    settle(0.8)
    check("niri got a Specific mode request", any("Specific" in m and m["Specific"]["width"] == 1280 for m in mode_requests()), mode_requests())
    check("countdown banner shows", any(t and "Reverting in" in t for t in [n.get("text") for n in tree()]))
    check("Keep button persists the output to pokeshell.kdl", click_label("Keep"))
    settle(1.2)
    kdl = open(f"{cfgd}/pokeshell.kdl").read()
    check("pokeshell.kdl has output block", 'output "HEADLESS-1"' in kdl and 'mode "1280x720@' in kdl, kdl[-200:])
    n0 = len(mode_requests())
    check("second change (back to 1366x768)", click_label("1366x768 @60")); settle(0.8)
    time.sleep(16.5)
    reqs = mode_requests()
    check("auto revert sent the old mode back", len(reqs) >= n0 + 2 and reqs[-1].get("Specific", {}).get("width") == 1280, reqs[-3:])
    check("reverted change was NOT persisted", 'mode "1366x768' not in open(f"{cfgd}/pokeshell.kdl").read())
    ipc("settings.close")

# ---- overlay manager: every transition, repeated, no stale surfaces ----
def overlay(): return ipc("overlay.status")["data"]
def surfs(): return set(k for k in ipc("test.surfaces")["data"] if not k.startswith("bar:") and not k.startswith("catcher:") and k != "backdrop")
def backdrop(): return ipc("test.surfaces")["data"].get("backdrop")
def catchers(): return set(k for k in ipc("test.surfaces")["data"] if k.startswith("catcher:"))
for a_cmd, a_name, b_cmd, b_name in (("launcher.open", "launcher", "panel.toggle", "panel"), ("panel.toggle", "panel", "settings.open", "settings"),
                                      ("settings.open", "settings", "launcher.open", "launcher"), ("launcher.open", "launcher", "settings.open", "settings"),
                                      ("panel.toggle", "panel", "launcher.open", "launcher"), ("settings.open", "settings", "panel.toggle", "panel"),
                                      ("panel.toggle", "panel", "notifications.toggle", "notifications"), ("notifications.toggle", "notifications", "launcher.open", "launcher"),
                                      ("settings.open", "settings", "notifications.toggle", "notifications"), ("notifications.toggle", "notifications", "panel.toggle", "panel")):
    ipc("overlay.close"); settle(0.5)
    ipc(a_cmd); settle(0.5)
    check(f"{a_name} opens", overlay() == a_name, overlay())
    ipc(b_cmd); settle(0.6)
    check(f"{a_name} -> {b_name}: backdrop stays up, exactly one", backdrop() == "visible", backdrop())
    check(f"{a_name} -> {b_name}: previous overlay is gone", overlay() == b_name and surfs() == {b_name} and catchers() <= {"catcher:" + b_name}, (overlay(), surfs(), catchers()))
ipc("overlay.close"); settle(0.6)
check("closing removes the backdrop", backdrop() is None, backdrop())
check("closing leaves no overlay surface or input catcher", overlay() == "none" and surfs() == set() and catchers() == set(), (overlay(), surfs(), catchers()))
for i in range(12):
    ipc(["launcher.toggle", "panel.toggle", "settings.toggle", "notifications.toggle"][i % 4]); settle(0.12)
settle(0.8)
ipc("overlay.close"); settle(0.8)
check("12 rapid toggles: no stale backdrop", backdrop() is None, backdrop())
check("12 rapid toggles: no stale surfaces or catchers", overlay() == "none" and surfs() == set() and catchers() == set(), (overlay(), surfs(), catchers()))
ipc("launcher.toggle"); settle(0.4); ipc("launcher.toggle"); settle(0.6)
check("same overlay twice toggles closed", overlay() == "none")
check("shell still alive", ipc("ping")["data"] == "pong")
# ---- Wi-Fi / Bluetooth selectors against the fake NetworkManager + BlueZ (tools/fake_nmbluez.py) ----
def nstate(): return ipc("net.state")["data"]
if os.environ.get("DBUS_SYSTEM_BUS_ADDRESS"):
    ipc("overlay.close"); settle(0.6)
    check("selector backend idle when no selector is open", not nstate()["wifi_available"] and not nstate()["bt_available"])
    ipc("panel.page", page="wifi"); settle(1.2)
    st = nstate()
    check("wifi page opens the Control Center", overlay() == "panel")
    check("real AP list, strongest first", [a["ssid"] for a in st["aps"]][:2] == ["HomeNet-5G", "Campus-Secure"] and len(st["aps"]) == 6, st["aps"])
    check("saved profile is flagged known", [a for a in st["aps"] if a["ssid"] == "HomeNet-5G"][0]["known"])
    check("security classes", {a["ssid"]: a["security"] for a in st["aps"]} == {"HomeNet-5G": "WPA2", "Campus-Secure": "802.1X", "Cafe Guest": "Open", "SAE-Net": "WPA3", "Neighbour": "WPA2", "OldRouter": "WPA"})
    ipc("net.wifi", op="connect", ssid="Neighbour", password="wrongpass1"); settle(1.8)
    st = nstate()
    check("wrong password reports failure", st["wifi_status"].startswith("Failed"), st["wifi_status"])
    check("failed attempt leaves no saved profile", not [a for a in st["aps"] if a["ssid"] == "Neighbour"][0]["known"])
    ipc("net.wifi", op="connect", ssid="Neighbour", password="correct123"); settle(1.8)
    st = nstate()
    check("correct password connects", st["wifi_status"] == "Connected" and [a for a in st["aps"] if a["ssid"] == "Neighbour"][0]["active"], st["wifi_status"])
    ipc("net.wifi", op="disconnect"); settle(0.8)
    check("disconnect", not any(a["active"] for a in nstate()["aps"]))
    ipc("panel.page", page="bluetooth"); settle(1.2)
    st = nstate()
    names = {d["name"]: d for d in st["bt_devices"]}
    check("real BT devices incl. battery + type", names["Sony WH-1000XM5"]["battery"] == 76 and names["Sony WH-1000XM5"]["kind"] == "audio" and names["Keychron K2"]["kind"] == "input", names)
    check("out-of-range cached device hidden", "Out of range cache" not in names)
    ipc("net.bt", op="pair", path=names["JBL Flip 6"]["path"]); settle(2.0)
    d = {d["name"]: d for d in nstate()["bt_devices"]}["JBL Flip 6"]
    check("pair (agent confirms) -> trusted -> connected", d["paired"] and d["connected"], d)
    ipc("net.bt", op="disconnect", path=names["Sony WH-1000XM5"]["path"]); settle(0.8)
    check("bt disconnect", not {d["name"]: d for d in nstate()["bt_devices"]}["Sony WH-1000XM5"]["connected"])
    ipc("net.bt", op="remove", path=names["Keychron K2"]["path"]); settle(0.8)
    check("bt remove unpairs", not {d["name"]: d for d in nstate()["bt_devices"]}.get("Keychron K2", {"paired": False})["paired"])
    ipc("overlay.close"); settle(0.8)
    check("closing the selector releases D-Bus again", not nstate()["wifi_available"])

print(f"\n{fails} failure(s)")
sys.exit(1 if fails else 0)
