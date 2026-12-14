#!/usr/bin/env python3
"""Fake NetworkManager + BlueZ on whatever bus DBUS_SYSTEM_BUS_ADDRESS points to (tests only).
Speaks the real interfaces PokeShell uses, so the selector code runs unmodified. State is driven by the calls it gets:
Wi-Fi password for the secured networks is 'correct123'; the unpaired Bluetooth device pairs via the registered agent."""
import asyncio, os, sys
from dbus_next.aio import MessageBus
from dbus_next.service import ServiceInterface, method, signal, dbus_property
from dbus_next import Variant, BusType, Message, MessageType, PropertyAccess

NM = "org.freedesktop.NetworkManager"
state = {"wifi_on": True, "active_ap": "/", "dev_state": 30, "ap_paths": [], "profiles": {}, "n_profile": 0}
LOG = open(os.environ.get("FAKE_LOG", "/tmp/fake_nmbluez.log"), "a", buffering=1)
def log(*a): print(*a, file=LOG)

class Root(ServiceInterface):
    def __init__(s, bus): super().__init__(NM); s.bus = bus
    @method()
    def GetDevices(self) -> 'ao': return ["/org/freedesktop/NetworkManager/Devices/1"]
    @dbus_property(access=PropertyAccess.READWRITE)
    def WirelessEnabled(self) -> 'b': return state["wifi_on"]
    @WirelessEnabled.setter
    def WirelessEnabled(self, v: 'b'):
        state["wifi_on"] = v; log("WirelessEnabled", v)
        self.emit_properties_changed({"WirelessEnabled": v})
    @dbus_property(access=PropertyAccess.READ)
    def State(self) -> 'u': return 70
    @method()
    async def ActivateConnection(self, conn: 'o', dev: 'o', spec: 'o') -> 'o':
        ssid = next((k for k, v in state["profiles"].items() if v == conn), None)
        log("ActivateConnection", ssid)
        asyncio.get_event_loop().create_task(connect_flow(ssid, True))
        return "/org/freedesktop/NetworkManager/ActiveConnection/1"
    @method()
    async def AddAndActivateConnection(self, settings: 'a{sa{sv}}', dev: 'o', spec: 'o') -> 'oo':
        ssid = bytes(settings["802-11-wireless"]["ssid"].value).decode()
        pw = settings.get("802-11-wireless-security", {}).get("psk", Variant("s", "")).value
        state["n_profile"] += 1
        path = f"/org/freedesktop/NetworkManager/Settings/{state['n_profile']}"
        state["profiles"][ssid] = path
        await export_profile(path, ssid)
        log("AddAndActivate", ssid, "pw=" + pw)
        asyncio.get_event_loop().create_task(connect_flow(ssid, pw == "correct123" or pw == ""))
        return [path, "/org/freedesktop/NetworkManager/ActiveConnection/1"]

AP = {  # ssid: (strength, flags, wpa, rsn)
    "HomeNet-5G": (82, 1, 0, 0x188), "Cafe Guest": (55, 0, 0, 0), "Neighbour": (31, 1, 0, 0x188), "OldRouter": (20, 1, 0x188, 0),
    "Campus-Secure": (64, 1, 0, 0x200), "SAE-Net": (47, 1, 0, 0x400)}

class Dev(ServiceInterface):
    def __init__(s): super().__init__("org.freedesktop.NetworkManager.Device")
    @dbus_property(access=PropertyAccess.READ)
    def DeviceType(self) -> 'u': return 2
    @dbus_property(access=PropertyAccess.READ)
    def State(self) -> 'u': return state["dev_state"]
    @method()
    def Disconnect(self):
        log("Disconnect"); state["active_ap"] = "/"; set_dev_state(30, 0)
    @signal()
    def StateChanged(self, n: 'u', o: 'u', r: 'u') -> 'uuu': return [n, o, r]

class Wifi(ServiceInterface):
    def __init__(s): super().__init__("org.freedesktop.NetworkManager.Device.Wireless")
    @method()
    def GetAllAccessPoints(self) -> 'ao': return state["ap_paths"] if state["wifi_on"] else []
    @method()
    def RequestScan(self, opts: 'a{sv}'): log("RequestScan")
    @dbus_property(access=PropertyAccess.READ)
    def ActiveAccessPoint(self) -> 'o': return state["active_ap"]
    @signal()
    def AccessPointAdded(self, p: 'o') -> 'o': return p

class APi(ServiceInterface):
    def __init__(s, ssid, st, fl, wpa, rsn):
        super().__init__("org.freedesktop.NetworkManager.AccessPoint"); s.v = (ssid, st, fl, wpa, rsn)
    @dbus_property(access=PropertyAccess.READ)
    def Ssid(self) -> 'ay': return self.v[0].encode()
    @dbus_property(access=PropertyAccess.READ)
    def Strength(self) -> 'y': return self.v[1]
    @dbus_property(access=PropertyAccess.READ)
    def Flags(self) -> 'u': return self.v[2]
    @dbus_property(access=PropertyAccess.READ)
    def WpaFlags(self) -> 'u': return self.v[3]
    @dbus_property(access=PropertyAccess.READ)
    def RsnFlags(self) -> 'u': return self.v[4]

class SettingsRoot(ServiceInterface):
    def __init__(s): super().__init__("org.freedesktop.NetworkManager.Settings")
    @method()
    def ListConnections(self) -> 'ao': return list(state["profiles"].values())

class Profile(ServiceInterface):
    def __init__(s, path, ssid):
        super().__init__("org.freedesktop.NetworkManager.Settings.Connection"); s.path, s.ssid = path, ssid
    @method()
    def GetSettings(self) -> 'a{sa{sv}}':
        return {"connection": {"type": Variant("s", "802-11-wireless"), "id": Variant("s", self.ssid)},
                "802-11-wireless": {"ssid": Variant("ay", self.ssid.encode())}}
    @method()
    def Delete(self):
        log("Delete profile", self.ssid)
        state["profiles"].pop(self.ssid, None); bus.unexport(self.path)

def set_dev_state(n, reason):
    old = state["dev_state"]; state["dev_state"] = n
    dev.StateChanged(n, old, reason)

async def export_profile(path, ssid): bus.export(path, Profile(path, ssid))

async def connect_flow(ssid, ok):
    set_dev_state(40, 0); await asyncio.sleep(0.4); set_dev_state(70, 0); await asyncio.sleep(0.4)
    if ok:
        idx = list(AP).index(ssid) if ssid in AP else 0
        state["active_ap"] = state["ap_paths"][idx]; set_dev_state(100, 0); log("connected", ssid)
    else:
        set_dev_state(120, 7); log("failed", ssid)

# ------------------------------------------------------------------------------------------------ BlueZ
DEVS = {  # path suffix: dict
    "dev_AA": dict(Alias="Sony WH-1000XM5", Address="AA:00:00:00:00:01", Icon="audio-headphones", Paired=True, Connected=True, Trusted=True, RSSI=-48, bat=76),
    "dev_BB": dict(Alias="Keychron K2", Address="BB:00:00:00:00:02", Icon="input-keyboard", Paired=True, Connected=False, Trusted=True, RSSI=-60, bat=None),
    "dev_CC": dict(Alias="JBL Flip 6", Address="CC:00:00:00:00:03", Icon="audio-speakers", Paired=False, Connected=False, Trusted=False, RSSI=-55, bat=None),
    "dev_DD": dict(Alias="Out of range cache", Address="DD:00:00:00:00:04", Icon="phone", Paired=False, Connected=False, Trusted=False, RSSI=0, bat=None)}
BZ = "/org/bluez/hci0"
agent_sender = {"v": None}
adapter = None

class OM(ServiceInterface):
    def __init__(s): super().__init__("org.freedesktop.DBus.ObjectManager")
    @method()
    def GetManagedObjects(self) -> 'a{oa{sa{sv}}}':
        out = {BZ: {"org.bluez.Adapter1": {"Powered": Variant("b", adapter.on), "Discovering": Variant("b", adapter.disc)}}}
        for k, d in DEVS.items():
            ifs = {"org.bluez.Device1": {
                "Alias": Variant("s", d["Alias"]), "Address": Variant("s", d["Address"]), "Icon": Variant("s", d["Icon"]),
                "Paired": Variant("b", d["Paired"]), "Connected": Variant("b", d["Connected"]), "Trusted": Variant("b", d["Trusted"])}}
            if d["RSSI"]: ifs["org.bluez.Device1"]["RSSI"] = Variant("n", d["RSSI"])
            if d["bat"] is not None: ifs["org.bluez.Battery1"] = {"Percentage": Variant("y", d["bat"])}
            out[f"{BZ}/{k}"] = ifs
        return out

class Adapter(ServiceInterface):
    def __init__(s): super().__init__("org.bluez.Adapter1"); s.on = True; s.disc = False
    @dbus_property(access=PropertyAccess.READWRITE)
    def Powered(self) -> 'b': return self.on
    @Powered.setter
    def Powered(self, v: 'b'): self.on = v; log("Powered", v); self.emit_properties_changed({"Powered": v})
    @dbus_property(access=PropertyAccess.READ)
    def Discovering(self) -> 'b': return self.disc
    @method()
    def StartDiscovery(self): self.disc = True; log("StartDiscovery"); self.emit_properties_changed({"Discovering": True})
    @method()
    def StopDiscovery(self): self.disc = False; log("StopDiscovery"); self.emit_properties_changed({"Discovering": False})
    @method()
    def RemoveDevice(self, p: 'o'):
        k = p.rsplit("/", 1)[1]; log("RemoveDevice", k)
        DEVS[k].update(Paired=False, Connected=False, Trusted=False)
        self.emit_properties_changed({})

class Device(ServiceInterface):
    def __init__(s, k): super().__init__("org.bluez.Device1"); s.k = k
    def d(s): return DEVS[s.k]
    @dbus_property(access=PropertyAccess.READ)
    def Alias(self) -> 's': return self.d()["Alias"]
    @dbus_property(access=PropertyAccess.READ)
    def Address(self) -> 's': return self.d()["Address"]
    @dbus_property(access=PropertyAccess.READ)
    def Icon(self) -> 's': return self.d()["Icon"]
    @dbus_property(access=PropertyAccess.READ)
    def RSSI(self) -> 'n': return self.d()["RSSI"]
    @dbus_property(access=PropertyAccess.READ)
    def Paired(self) -> 'b': return self.d()["Paired"]
    @dbus_property(access=PropertyAccess.READ)
    def Connected(self) -> 'b': return self.d()["Connected"]
    @dbus_property(access=PropertyAccess.READWRITE)
    def Trusted(self) -> 'b': return self.d()["Trusted"]
    @Trusted.setter
    def Trusted(self, v: 'b'): self.d()["Trusted"] = v; log("Trusted", self.k, v)
    @method()
    async def Pair(self):
        log("Pair", self.k)
        if agent_sender["v"]:
            r = await bus.call(Message(destination=agent_sender["v"], path="/org/pokeshell/agent", interface="org.bluez.Agent1",
                                       member="RequestConfirmation", signature="ou", body=[f"{BZ}/{self.k}", 123456]))
            log("agent confirmation reply", r.message_type.name)
            if r.message_type == MessageType.ERROR: raise Exception("agent rejected")
        self.d()["Paired"] = True; self.emit_properties_changed({"Paired": True})
    @method()
    async def Connect(self):
        log("Connect", self.k); await asyncio.sleep(0.3)
        self.d()["Connected"] = True; self.d()["bat"] = self.d()["bat"] if self.d()["bat"] is not None else 55
        self.emit_properties_changed({"Connected": True})
    @method()
    def Disconnect(self):
        log("BtDisconnect", self.k); self.d()["Connected"] = False; self.emit_properties_changed({"Connected": False})

class Battery(ServiceInterface):
    def __init__(s, k): super().__init__("org.bluez.Battery1"); s.k = k
    @dbus_property(access=PropertyAccess.READ)
    def Percentage(self) -> 'y': return DEVS[self.k]["bat"] or 0

class AgentMgr(ServiceInterface):
    def __init__(s): super().__init__("org.bluez.AgentManager1")
    @method()
    def RegisterAgent(self, p: 'o', cap: 's'): log("RegisterAgent", cap)
    @method()
    def RequestDefaultAgent(self, p: 'o'): log("RequestDefaultAgent")
    @method()
    def UnregisterAgent(self, p: 'o'): log("UnregisterAgent")

dev = Dev()
async def main():
    global bus, adapter
    bus = await MessageBus(bus_type=BusType.SESSION).connect()  # DBUS_SESSION_BUS_ADDRESS is set by the test driver
    def h(msg):
        if msg.member == "RegisterAgent": agent_sender["v"] = msg.sender
    bus.add_message_handler(h)
    base = "/org/freedesktop/NetworkManager"
    bus.export(base, Root(bus)); bus.export(base + "/Devices/1", dev); bus.export(base + "/Devices/1", Wifi())
    bus.export(base + "/Settings", SettingsRoot())
    for i, (ssid, (st, fl, wpa, rsn)) in enumerate(AP.items()):
        p = f"{base}/AccessPoint/{i+1}"; bus.export(p, APi(ssid, st, fl, wpa, rsn)); state["ap_paths"].append(p)
    # a saved profile for HomeNet-5G
    state["n_profile"] = 1; state["profiles"]["HomeNet-5G"] = base + "/Settings/1"; await export_profile(base + "/Settings/1", "HomeNet-5G")
    adapter = Adapter()
    bus.export(BZ, adapter)  # ObjectManager at "/" is provided by dbus-next itself; bus.export("/org/bluez", AgentMgr())
    for k in DEVS:
        bus.export(f"{BZ}/{k}", Device(k))
        if DEVS[k]["bat"] is not None: bus.export(f"{BZ}/{k}", Battery(k))
    await bus.request_name(NM); await bus.request_name("org.bluez")
    log("ready"); print("ready", flush=True)
    await asyncio.get_event_loop().create_future()
asyncio.run(main())
