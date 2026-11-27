#!/usr/bin/env python3
"""A fake NetworkManager for testing ctui-wm's network widget.

Owns org.freedesktop.NetworkManager on $DBUS_SESSION_BUS_ADDRESS (use a
`dbus-run-session` bus and CTUI_WM_SYSTEM_BUS=session -- see HISTORY.md) and
serves the part of NM's API ctui-wm uses: the ObjectManager at
/org/freedesktop, the manager's properties, a Wi-Fi device (wlan0) with a
few access points, an ethernet device (eth0, cable in) and saved
connections. Prints every call it gets and acts on it the way NM does,
signalling with PropertiesChanged/InterfacesAdded/InterfacesRemoved:

  ActivateConnection / AddAndActivateConnection
      the device goes through "connecting" for 1 s, then connected; a new
      network gets a saved connection first. A secured one asks the secret
      agent registered with the AgentManager (GetSecrets, like NM) and
      connects once it answers -- "wrongpass" as the password gets asked
      for again with REQUEST_NEW; without an agent it's just printed
  AgentManager.RegisterWithCapabilities / Register / Unregister
      the (one) secret agent, by its sender
  DeactivateConnection        the device disconnects
  Settings.Connection.Delete  the saved connection goes away
  Settings.AddConnection2 / Settings.Connection.Update2
      a WireGuard connection (what ctui-wm's vpn widget imports) saved or
      replaced: checked the way NM would (keys, peers), its settings
      printed on one line with the secrets left out, which GetSettings
      leaves out too; one with the id "refuse-me" is refused. Activating
      it needs no device: connecting for 0.5 s, then connected
  (wg0-mullvad, a saved WireGuard connection flagged external the way NM
  wraps Mullvad's device, is there from the start)
  Set WirelessEnabled         Wi-Fi off drops its connection and APs
  RequestScan                 0.5 s later strengths change and an AP
                              comes or goes

  SIGUSR1  connectivity full <-> limited
  SIGUSR2  CancelGetSecrets for the request the agent is working on

  tools/nm_fake.py [--offline]   # start with nothing connected

Needs dbus-python and PyGObject.
"""
import argparse
import base64
import itertools
import random
import signal
import sys

import dbus
import dbus.service
from dbus.mainloop.glib import DBusGMainLoop
from gi.repository import GLib

try:
    from gi.repository import GLibUnix
    signal_add = GLibUnix.signal_add
except ImportError:
    signal_add = GLib.unix_signal_add

NM = "org.freedesktop.NetworkManager"
ROOT = "/org/freedesktop"
BASE = "/org/freedesktop/NetworkManager"
PROPS = "org.freedesktop.DBus.Properties"
OM = "org.freedesktop.DBus.ObjectManager"
AGENT = NM + ".SecretAgent"
AGENT_PATH = BASE + "/SecretAgent"


def log(*args):
    print(*args, flush=True)


def ssid_bytes(ssid):
    return dbus.Array([dbus.Byte(b) for b in ssid.encode()], signature="y")


class Obj(dbus.service.Object):
    """An exported object with properties per interface; changes signal."""

    def __init__(self, fake, path, props):
        self.fake = fake
        self.path = path
        self.props = props  # {iface: {name: dbus value}}
        super().__init__(fake.bus, path)

    def set(self, iface, **changes):
        self.props[iface].update(changes)
        self.PropertiesChanged(iface, dbus.Dictionary(changes, signature="sv"),
                               dbus.Array([], signature="s"))

    @dbus.service.method(PROPS, in_signature="ss", out_signature="v")
    def Get(self, iface, name):
        return self.props[iface][name]

    @dbus.service.method(PROPS, in_signature="s", out_signature="a{sv}")
    def GetAll(self, iface):
        return dbus.Dictionary(self.props.get(iface, {}), signature="sv")

    @dbus.service.method(PROPS, in_signature="ssv")
    def Set(self, iface, name, value):
        log(f"Set {iface} {name} = {value!r}")
        self.fake.set_property(self, iface, name, value)

    @dbus.service.signal(PROPS, signature="sa{sv}as")
    def PropertiesChanged(self, iface, changed, invalidated):
        pass

    def managed(self):
        return dbus.Dictionary(
            {i: dbus.Dictionary(p, signature="sv")
             for i, p in self.props.items()}, signature="sa{sv}")


class Manager(Obj):
    @dbus.service.method(NM, in_signature="ooo", out_signature="o")
    def ActivateConnection(self, settings, device, ap):
        log(f"ActivateConnection {settings} {device} {ap}")
        return self.fake.activate(str(settings), str(device), str(ap))

    @dbus.service.method(NM, in_signature="a{sa{sv}}oo", out_signature="oo")
    def AddAndActivateConnection(self, conn, device, ap):
        log(f"AddAndActivateConnection {dict(conn)} {device} {ap}")
        settings = self.fake.add_saved_for(str(ap))
        if not self.fake.wants_secret(str(ap)):
            return settings, self.fake.activate(settings, str(device),
                                                str(ap))
        path, done = self.fake.activate(settings, str(device), str(ap),
                                        wait=True)
        self.fake.get_secrets(settings, path, done, 1)
        return settings, path

    @dbus.service.method(NM, in_signature="o")
    def DeactivateConnection(self, active):
        log(f"DeactivateConnection {active}")
        self.fake.deactivate(str(active))


class AgentManager(dbus.service.Object):
    def __init__(self, fake):
        super().__init__(fake.bus, f"{BASE}/AgentManager")
        self.fake = fake

    @dbus.service.method(NM + ".AgentManager", in_signature="su",
                         sender_keyword="sender")
    def RegisterWithCapabilities(self, ident, caps, sender=None):
        log(f"agent registered: {ident} caps {caps} from {sender}")
        self.fake.agent = str(sender)

    @dbus.service.method(NM + ".AgentManager", in_signature="s",
                         sender_keyword="sender")
    def Register(self, ident, sender=None):
        self.RegisterWithCapabilities(ident, 0, sender=sender)

    @dbus.service.method(NM + ".AgentManager", sender_keyword="sender")
    def Unregister(self, sender=None):
        log(f"agent unregistered: {sender}")
        if self.fake.agent == sender:
            self.fake.agent = None


class Device(Obj):
    @dbus.service.method(NM + ".Device.Wireless", in_signature="a{sv}")
    def RequestScan(self, options):
        log(f"RequestScan {self.path}")
        GLib.timeout_add(500, self.fake.scan_done)


SECRETS = ("private-key", "preshared-key")


def without_secrets(settings):
    out = dbus.Dictionary({}, signature="sa{sv}")
    for group, values in settings.items():
        kept = dbus.Dictionary({k: v for k, v in values.items()
                                if k not in SECRETS}, signature="sv")
        if group == "wireguard" and "peers" in kept:
            kept["peers"] = dbus.Array(
                [dbus.Dictionary({k: v for k, v in p.items()
                                  if k not in SECRETS}, signature="sv")
                 for p in kept["peers"]], signature="a{sv}")
        out[group] = kept
    return out


def is_key(k):
    try:
        return len(k) == 44 and len(base64.b64decode(k, validate=True)) == 32
    except ValueError:
        return False


def check_wireguard(settings):
    """what NM would refuse, and a line saying what it got"""
    c, wg = settings.get("connection", {}), settings.get("wireguard", {})
    if c.get("type") != "wireguard" or not c.get("id"):
        raise dbus.exceptions.DBusException(
            "not a wireguard connection", name=NM + ".Settings.InvalidSetting")
    if c["id"] == "refuse-me":
        raise dbus.exceptions.DBusException(
            "refused for the test", name=NM + ".Settings.PermissionDenied")
    if not is_key(str(wg.get("private-key", ""))) or not wg.get("peers"):
        raise dbus.exceptions.DBusException(
            "wireguard.private-key / peers", name=NM + ".Settings.InvalidSetting")
    peers = []
    for p in wg["peers"]:
        if not is_key(str(p.get("public-key", ""))):
            raise dbus.exceptions.DBusException(
                "peer public-key", name=NM + ".Settings.InvalidSetting")
        peers.append(f"{p.get('endpoint', '-')} "
                     f"[{','.join(map(str, p.get('allowed-ips', [])))}]"
                     f"{' psk' if 'preshared-key' in p else ''}"
                     f"{' ka=' + str(int(p['persistent-keepalive'])) if 'persistent-keepalive' in p else ''}")
    ips = []
    for fam in ("ipv4", "ipv6"):
        g = settings.get(fam, {})
        addrs = ",".join(f"{a['address']}/{int(a['prefix'])}"
                         for a in g.get("address-data", []))
        dns = len(g.get("dns", []))
        ips.append(f"{fam}={g.get('method')}:{addrs} dns={dns} "
                   f"search={','.join(map(str, g.get('dns-search', [])))}"
                   f"{' prio=' + str(int(g['dns-priority'])) if 'dns-priority' in g else ''}")
    return (f"wireguard {c['id']} if={c.get('interface-name')} "
            f"auto={int(c.get('autoconnect', 1))} "
            f"perm={','.join(map(str, c.get('permissions', [])))} "
            f"peers={'; '.join(peers)} " + " ".join(ips))


class Saved(Obj):
    def __init__(self, fake, path, settings, flags=0):
        self.settings = settings
        super().__init__(fake, path, {NM + ".Settings.Connection": {
            "Unsaved": dbus.Boolean(bool(flags & 1)),
            "Flags": dbus.UInt32(flags)}})

    @dbus.service.method(NM + ".Settings.Connection", out_signature="a{sa{sv}}")
    def GetSettings(self):
        return without_secrets(self.settings)

    @dbus.service.method(NM + ".Settings.Connection", in_signature="a{sa{sv}}ua{sv}",
                         out_signature="a{sv}")
    def Update2(self, settings, flags, args):
        log(f"Update2 {check_wireguard(settings)} flags={int(flags)}")
        self.settings = settings
        self.Updated()
        return dbus.Dictionary({}, signature="sv")

    @dbus.service.method(NM + ".Settings.Connection")
    def Delete(self):
        log(f"Delete {self.settings['connection']['id']}")
        self.fake.saved.pop(self.path, None)
        self.fake.remove(self)

    @dbus.service.signal(NM + ".Settings.Connection")
    def Updated(self):
        pass


class Settings(dbus.service.Object):
    def __init__(self, fake):
        self.fake = fake
        super().__init__(fake.bus, f"{BASE}/Settings")

    @dbus.service.method(NM + ".Settings", in_signature="a{sa{sv}}ua{sv}",
                         out_signature="oa{sv}")
    def AddConnection2(self, settings, flags, args):
        log(f"AddConnection2 {check_wireguard(settings)} flags={int(flags)}")
        path = self.fake.add_settings(settings)
        return dbus.ObjectPath(path), dbus.Dictionary({}, signature="sv")


class Root(dbus.service.Object):
    def __init__(self, fake):
        self.fake = fake
        super().__init__(fake.bus, ROOT)

    @dbus.service.method(OM, out_signature="a{oa{sa{sv}}}")
    def GetManagedObjects(self):
        log("GetManagedObjects")
        return dbus.Dictionary({o.path: o.managed() for o in self.fake.objects},
                               signature="oa{sa{sv}}")

    @dbus.service.signal(OM, signature="oa{sa{sv}}")
    def InterfacesAdded(self, path, ifaces):
        pass

    @dbus.service.signal(OM, signature="oas")
    def InterfacesRemoved(self, path, ifaces):
        pass


class Fake:
    def __init__(self, bus, offline):
        self.bus = bus
        self.ids = itertools.count(1)
        self.objects = []
        self.root = Root(self)
        self.manager = self.add(Manager, BASE, {NM: {
            "State": dbus.UInt32(20), "Connectivity": dbus.UInt32(1),
            "WirelessEnabled": dbus.Boolean(True),
            "WirelessHardwareEnabled": dbus.Boolean(True),
            "NetworkingEnabled": dbus.Boolean(True),
            "PrimaryConnection": dbus.ObjectPath("/")}})
        self.aps = {}  # ssid -> Obj (one AP per SSID here)
        for ssid, strength, secure in [("HomeNet", 82, True),
                                       ("Neighbour", 64, True),
                                       ("CoffeeShop", 41, False),
                                       ("FarAway", 12, True)]:
            self.add_ap(ssid, strength, secure)
        self.wifi = self.add(Device, f"{BASE}/Devices/1", {
            NM + ".Device": self.device_props("wlan0", 2, 30),
            NM + ".Device.Wireless": {
                "ActiveAccessPoint": dbus.ObjectPath("/"),
                "AccessPoints": self.ap_paths()}})
        self.eth = self.add(Device, f"{BASE}/Devices/2", {
            NM + ".Device": self.device_props("eth0", 1, 30)})
        self.saved = {}  # path -> Saved
        self.settings_obj = Settings(self)
        self.home = self.add_saved("HomeNet", "802-11-wireless", "HomeNet")
        self.wired = self.add_saved("Wired connection 1", "802-3-ethernet")
        # NM's in-memory wrapper of a WireGuard device another program set
        # up (Mullvad's): unsaved | volatile | external, not a tunnel of ours
        self.add_saved("wg0-mullvad", "wireguard", flags=0x1 | 0x4 | 0x8)
        self.actives = {}  # path -> (Obj, device)
        self.agent_manager = AgentManager(self)
        self.agent = None  # the secret agent's unique name
        self.asking = None  # (settings path, setting) it's asked for
        if not offline:
            self.activate(self.home, self.wifi.path, "/", at_once=True)

    # --- objects ---

    def add(self, cls, path, props, signal_it=False):
        o = cls(self, path, props)
        self.objects.append(o)
        if signal_it:
            self.root.InterfacesAdded(path, o.managed())
        return o

    def remove(self, o):
        self.objects.remove(o)
        self.root.InterfacesRemoved(o.path, dbus.Array(list(o.props),
                                                       signature="s"))
        o.remove_from_connection()

    @staticmethod
    def device_props(iface, dtype, state):
        return {"Interface": iface, "DeviceType": dbus.UInt32(dtype),
                "State": dbus.UInt32(state), "Managed": dbus.Boolean(True),
                "ActiveConnection": dbus.ObjectPath("/")}

    def add_ap(self, ssid, strength, secure, signal_it=False):
        path = f"{BASE}/AccessPoint/{next(self.ids)}"
        self.aps[ssid] = self.add(Obj, path, {NM + ".AccessPoint": {
            "Ssid": ssid_bytes(ssid), "Strength": dbus.Byte(strength),
            "Flags": dbus.UInt32(1 if secure else 0),
            "WpaFlags": dbus.UInt32(0),
            "RsnFlags": dbus.UInt32(0x188 if secure else 0)}},
            signal_it=signal_it)

    def ap_paths(self):
        return dbus.Array([dbus.ObjectPath(a.path) for a in self.aps.values()],
                          signature="o")

    def add_saved(self, cid, ctype, ssid=None, signal_it=False, flags=0):
        path = f"{BASE}/Settings/{next(self.ids)}"
        settings = {"connection": dbus.Dictionary(
            {"id": cid, "type": ctype, "uuid": f"fake-{path[-3:]}"},
            signature="sv")}
        if ssid:
            settings["802-11-wireless"] = dbus.Dictionary(
                {"ssid": ssid_bytes(ssid), "mode": "infrastructure"},
                signature="sv")
        s = Saved(self, path, dbus.Dictionary(settings, signature="sa{sv}"),
                  flags)
        self.objects.append(s)
        self.saved[path] = s
        if signal_it:
            self.root.InterfacesAdded(path, s.managed())
        return path

    def add_settings(self, settings):
        path = f"{BASE}/Settings/{next(self.ids)}"
        s = Saved(self, path, settings)
        self.objects.append(s)
        self.saved[path] = s
        self.root.InterfacesAdded(path, s.managed())
        return path

    def activate_tunnel(self, settings):
        path = f"{BASE}/ActiveConnection/{next(self.ids)}"
        cid = str(self.saved[settings].settings["connection"]["id"])
        active = self.add(Obj, path, {NM + ".Connection.Active": {
            "Id": cid, "Type": "wireguard", "State": dbus.UInt32(1),
            "Connection": dbus.ObjectPath(settings), "Vpn": False}},
            signal_it=True)
        self.actives[path] = (active, None)

        def done():
            if path in self.actives:
                active.set(NM + ".Connection.Active", State=dbus.UInt32(2))
                log(f"connected {cid}")
            return False
        GLib.timeout_add(500, done)
        return dbus.ObjectPath(path)

    def add_saved_for(self, ap_path):
        ssid = next(s for s, a in self.aps.items() if a.path == ap_path)
        if self.aps[ssid].props[NM + ".AccessPoint"]["Flags"] and \
                not self.agent:
            log(f"(no secret agent to ask for {ssid}'s password)")
        return self.add_saved(ssid, "802-11-wireless", ssid, signal_it=True)

    def wants_secret(self, ap_path):
        ap = next(a for a in self.aps.values() if a.path == ap_path)
        return bool(ap.props[NM + ".AccessPoint"]["Flags"]) and self.agent

    # --- the secret agent ---

    def get_secrets(self, settings, active, done, flags):
        conn = dict(self.saved[settings].settings)
        conn["802-11-wireless-security"] = dbus.Dictionary(
            {"key-mgmt": "wpa-psk"}, signature="sv")
        conn = dbus.Dictionary(conn, signature="sa{sv}")
        agent = self.bus.get_object(self.agent, AGENT_PATH)
        self.asking = (settings, "802-11-wireless-security")
        log(f"GetSecrets {settings} flags {flags} -> {self.agent}")

        def reply(secrets):
            self.asking = None
            psk = str(secrets["802-11-wireless-security"]["psk"])
            log(f"secrets: psk {psk!r}")
            if psk == "wrongpass":
                self.get_secrets(settings, active, done, 1 | 2)
            else:
                GLib.timeout_add(1000, done)

        def error(e):
            self.asking = None
            log(f"GetSecrets failed: {e.get_dbus_name()}")
            if active in self.actives:
                self.deactivate(active)
        agent.GetSecrets(conn, dbus.ObjectPath(settings),
                         "802-11-wireless-security", dbus.Array([], "s"),
                         dbus.UInt32(flags), dbus_interface=AGENT,
                         reply_handler=reply, error_handler=error,
                         timeout=120)

    def cancel_secrets(self):
        if self.asking and self.agent:
            log(f"CancelGetSecrets {self.asking}")
            self.bus.get_object(self.agent, AGENT_PATH).CancelGetSecrets(
                dbus.ObjectPath(self.asking[0]), self.asking[1],
                dbus_interface=AGENT)
        return True

    # --- connections ---

    def ssid_of(self, settings):
        w = self.saved[settings].settings.get("802-11-wireless")
        return bytes(w["ssid"]).decode() if w else None

    def activate(self, settings, device, ap, at_once=False, wait=False):
        if settings in self.saved and \
                self.saved[settings].settings["connection"]["type"] == "wireguard":
            return self.activate_tunnel(settings)
        dev = self.wifi if device == self.wifi.path else self.eth
        if settings == "/":
            settings = self.wired
        old = dev.props[NM + ".Device"]["ActiveConnection"]
        if old != "/":
            self.deactivate(str(old))
        path = f"{BASE}/ActiveConnection/{next(self.ids)}"
        cid = self.saved[settings].settings["connection"]["id"]
        ctype = self.saved[settings].settings["connection"]["type"]
        active = self.add(Obj, path, {NM + ".Connection.Active": {
            "Id": cid, "Type": ctype, "State": dbus.UInt32(1),
            "Connection": dbus.ObjectPath(settings), "Vpn": False}},
            signal_it=not at_once)
        self.actives[path] = (active, dev)
        dev.set(NM + ".Device", State=dbus.UInt32(40),
                ActiveConnection=dbus.ObjectPath(path))
        if dev is self.wifi:
            ssid = self.ssid_of(settings)
            ap = self.aps.get(ssid)
            dev.set(NM + ".Device.Wireless", ActiveAccessPoint=dbus.ObjectPath(
                ap.path if ap else "/"))
        self.manager.set(NM, State=dbus.UInt32(40))

        def done():
            if path not in self.actives:
                return False
            active.set(NM + ".Connection.Active", State=dbus.UInt32(2))
            dev.set(NM + ".Device", State=dbus.UInt32(100))
            self.manager.set(NM, State=dbus.UInt32(70),
                             Connectivity=dbus.UInt32(4),
                             PrimaryConnection=dbus.ObjectPath(path))
            log(f"connected {cid}")
            return False
        if wait:  # the caller runs done when it's time
            return dbus.ObjectPath(path), done
        if at_once:
            done()
        else:
            GLib.timeout_add(1000, done)
        return dbus.ObjectPath(path)

    def deactivate(self, path):
        if path not in self.actives:
            raise dbus.exceptions.DBusException(
                "not active", name=NM + ".ConnectionNotActive")
        active, dev = self.actives.pop(path)
        if dev is None:  # a tunnel
            self.remove(active)
            log(f"disconnected {active.props[NM + '.Connection.Active']['Id']}")
            return
        dev.set(NM + ".Device", State=dbus.UInt32(30),
                ActiveConnection=dbus.ObjectPath("/"))
        if dev is self.wifi:
            dev.set(NM + ".Device.Wireless",
                    ActiveAccessPoint=dbus.ObjectPath("/"))
        self.remove(active)
        primary = next(iter(self.actives), "/")
        self.manager.set(NM, PrimaryConnection=dbus.ObjectPath(primary),
                         State=dbus.UInt32(70 if self.actives else 20),
                         Connectivity=dbus.UInt32(4 if self.actives else 1))
        log(f"disconnected {active.props[NM + '.Connection.Active']['Id']}")

    # --- Wi-Fi switch and scans ---

    def set_property(self, obj, iface, name, value):
        if obj is not self.manager or name != "WirelessEnabled":
            raise dbus.exceptions.DBusException(
                "read-only", name="org.freedesktop.DBus.Error.PropertyReadOnly")
        on = bool(value)
        self.manager.set(NM, WirelessEnabled=dbus.Boolean(on))
        if not on:
            old = self.wifi.props[NM + ".Device"]["ActiveConnection"]
            if old != "/":
                self.deactivate(str(old))
            self.wifi.set(NM + ".Device", State=dbus.UInt32(20))
            self.wifi.set(NM + ".Device.Wireless",
                          AccessPoints=dbus.Array([], signature="o"))
        else:
            self.wifi.set(NM + ".Device", State=dbus.UInt32(30))
            self.wifi.set(NM + ".Device.Wireless", AccessPoints=self.ap_paths())

    def scan_done(self):
        for ap in self.aps.values():
            s = int(ap.props[NM + ".AccessPoint"]["Strength"])
            ap.set(NM + ".AccessPoint", Strength=dbus.Byte(
                max(1, min(100, s + random.randint(-8, 8)))))
        if "Pop-up" in self.aps:
            self.remove(self.aps.pop("Pop-up"))
        else:
            self.add_ap("Pop-up", 55, False, signal_it=True)
        if self.manager.props[NM]["WirelessEnabled"]:
            self.wifi.set(NM + ".Device.Wireless", AccessPoints=self.ap_paths())
        log(f"scan done: {', '.join(self.aps)}")
        return False

    def toggle_connectivity(self):
        c = 3 if self.manager.props[NM]["Connectivity"] == 4 else 4
        self.manager.set(NM, Connectivity=dbus.UInt32(c))
        log(f"connectivity {'limited' if c == 3 else 'full'}")
        return True


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--offline", action="store_true")
    args = ap.parse_args()
    DBusGMainLoop(set_as_default=True)
    bus = dbus.SessionBus()
    fake = Fake(bus, args.offline)
    name = dbus.service.BusName(NM, bus)  # noqa: F841 (keeps the name)
    log(f"{NM} on {bus.get_unique_name()}")
    loop = GLib.MainLoop()
    signal_add(GLib.PRIORITY_DEFAULT, signal.SIGUSR1, fake.toggle_connectivity)
    signal_add(GLib.PRIORITY_DEFAULT, signal.SIGUSR2, fake.cancel_secrets)
    signal_add(GLib.PRIORITY_DEFAULT, signal.SIGTERM, loop.quit)
    signal_add(GLib.PRIORITY_DEFAULT, signal.SIGINT, loop.quit)
    loop.run()
    return 0


if __name__ == "__main__":
    sys.exit(main())
