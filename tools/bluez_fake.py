#!/usr/bin/env python3
"""A fake bluez (bluetoothd) for testing ctui-wm's bluetooth widget.

Owns org.bluez on $DBUS_SESSION_BUS_ADDRESS (use a `dbus-run-session` bus
and CTUI_WM_SYSTEM_BUS=session -- see PLAN.md) with an ObjectManager at
"/", one adapter (hci0) and three paired devices: headphones (connected,
battery 80 %), a phone and a mouse. Prints every call it gets and acts
like bluez, signalling with PropertiesChanged/InterfacesAdded/Removed:

  Set Powered            off drops every connection
  StartDiscovery         two new devices show up (0.5 s later)
  StopDiscovery          they go away again
  Connect / Disconnect   1 s "connecting", then Connected
  Pair                   0.5 s ("asks the agent"), then Paired
  Set Trusted            just stored

  SIGUSR1  the headphones' battery drops 10 %

Needs dbus-python and PyGObject.
"""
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

BZ = "org.bluez"
ADAPTER = BZ + ".Adapter1"
DEVICE = BZ + ".Device1"
BATTERY = BZ + ".Battery1"
PROPS = "org.freedesktop.DBus.Properties"
OM = "org.freedesktop.DBus.ObjectManager"
HCI = "/org/bluez/hci0"


def log(*args):
    print(*args, flush=True)


class Obj(dbus.service.Object):
    def __init__(self, fake, path, props):
        self.fake, self.path, self.props = fake, path, props
        super().__init__(fake.bus, path)

    def set(self, iface, **changes):
        self.props[iface].update(changes)
        self.PropertiesChanged(iface, dbus.Dictionary(changes, signature="sv"),
                               dbus.Array([], signature="s"))

    def managed(self):
        return dbus.Dictionary({i: dbus.Dictionary(p, signature="sv")
                                for i, p in self.props.items()},
                               signature="sa{sv}")

    @dbus.service.method(PROPS, in_signature="ss", out_signature="v")
    def Get(self, iface, name):
        return self.props[iface][name]

    @dbus.service.method(PROPS, in_signature="s", out_signature="a{sv}")
    def GetAll(self, iface):
        return dbus.Dictionary(self.props.get(iface, {}), signature="sv")

    @dbus.service.method(PROPS, in_signature="ssv")
    def Set(self, iface, name, value):
        log(f"Set {self.path} {name} = {bool(value)}")
        self.fake.set_property(self, iface, name, value)

    @dbus.service.signal(PROPS, signature="sa{sv}as")
    def PropertiesChanged(self, iface, changed, invalidated):
        pass


class Adapter(Obj):
    @dbus.service.method(ADAPTER)
    def StartDiscovery(self):
        log("StartDiscovery")
        self.fake.start_discovery()

    @dbus.service.method(ADAPTER)
    def StopDiscovery(self):
        log("StopDiscovery")
        self.fake.stop_discovery()


class Device(Obj):
    @dbus.service.method(DEVICE)
    def Connect(self):
        log(f"Connect {self.path}")
        self.fake.later(1000, lambda: self.set(
            DEVICE, Connected=dbus.Boolean(True),
            ServicesResolved=dbus.Boolean(True)))

    @dbus.service.method(DEVICE)
    def Disconnect(self):
        log(f"Disconnect {self.path}")
        self.set(DEVICE, Connected=dbus.Boolean(False),
                 ServicesResolved=dbus.Boolean(False))

    @dbus.service.method(DEVICE)
    def Pair(self):
        log(f"Pair {self.path} (asks the agent)")
        self.fake.later(500, lambda: self.set(
            DEVICE, Paired=dbus.Boolean(True), Bonded=dbus.Boolean(True)))


class Root(dbus.service.Object):
    def __init__(self, fake):
        self.fake = fake
        super().__init__(fake.bus, "/")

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


def device_props(address, name, icon, paired, connected):
    return {"Address": address, "Name": name, "Alias": name, "Icon": icon,
            "Paired": dbus.Boolean(paired), "Bonded": dbus.Boolean(paired),
            "Trusted": dbus.Boolean(paired),
            "Connected": dbus.Boolean(connected),
            "Adapter": dbus.ObjectPath(HCI)}


class Fake:
    def __init__(self, bus):
        self.bus = bus
        self.objects = []
        self.root = Root(self)
        self.adapter = self.add(Adapter, HCI, {ADAPTER: {
            "Address": "00:11:22:33:44:55", "Name": "fakehost",
            "Alias": "fakehost", "Powered": dbus.Boolean(True),
            "PowerState": "on", "Discovering": dbus.Boolean(False)}})
        self.phones = self.add(Device, HCI + "/dev_AA_00_00_00_00_01", {
            DEVICE: device_props("AA:00:00:00:00:01", "Headphones",
                                 "audio-headphones", True, True),
            BATTERY: {"Percentage": dbus.Byte(80)}})
        self.add(Device, HCI + "/dev_AA_00_00_00_00_02", {
            DEVICE: device_props("AA:00:00:00:00:02", "Phone", "phone", True,
                                 False)})
        self.add(Device, HCI + "/dev_AA_00_00_00_00_03", {
            DEVICE: device_props("AA:00:00:00:00:03", "Mouse", "input-mouse",
                                 True, False)})
        self.found = []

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
    def later(ms, fn):
        GLib.timeout_add(ms, lambda: fn() and False)

    def set_property(self, obj, iface, name, value):
        if obj is self.adapter and name == "Powered":
            on = bool(value)
            if not on:
                for o in self.objects:
                    if DEVICE in o.props and o.props[DEVICE]["Connected"]:
                        o.set(DEVICE, Connected=dbus.Boolean(False))
                self.stop_discovery()
            obj.set(ADAPTER, Powered=dbus.Boolean(on),
                    PowerState="on" if on else "off")
        elif DEVICE in obj.props and name == "Trusted":
            obj.set(DEVICE, Trusted=dbus.Boolean(bool(value)))
        else:
            raise dbus.exceptions.DBusException(
                "read-only", name="org.freedesktop.DBus.Error.PropertyReadOnly")

    def start_discovery(self):
        if not self.adapter.props[ADAPTER]["Powered"]:
            raise dbus.exceptions.DBusException("Resource Not Ready",
                                                name=BZ + ".Error.NotReady")
        self.adapter.set(ADAPTER, Discovering=dbus.Boolean(True))

        def found():
            for i, (name, rssi) in enumerate([("Speaker", -50),
                                               ("LED strip", -75)]):
                addr = f"BB:00:00:00:00:0{i + 1}"
                props = device_props(addr, name, "audio-card" if i == 0 else "",
                                     False, False)
                props["RSSI"] = dbus.Int16(rssi)
                self.found.append(self.add(
                    Device, HCI + "/dev_" + addr.replace(":", "_"),
                    {DEVICE: props}, signal_it=True))
            log("found Speaker, LED strip")
        self.later(500, found)

    def stop_discovery(self):
        if not self.adapter.props[ADAPTER]["Discovering"]:
            return
        self.adapter.set(ADAPTER, Discovering=dbus.Boolean(False))
        for o in list(self.found):
            if not o.props[DEVICE]["Paired"]:
                self.remove(o)
        self.found = []

    def battery_drop(self):
        pct = max(0, int(self.phones.props[BATTERY]["Percentage"]) - 10)
        self.phones.set(BATTERY, Percentage=dbus.Byte(pct))
        log(f"headphones at {pct} %")
        return True


def main():
    DBusGMainLoop(set_as_default=True)
    bus = dbus.SessionBus()
    fake = Fake(bus)
    name = dbus.service.BusName(BZ, bus)  # noqa: F841 (keeps the name)
    log(f"{BZ} on {bus.get_unique_name()}")
    loop = GLib.MainLoop()
    signal_add(GLib.PRIORITY_DEFAULT, signal.SIGUSR1, fake.battery_drop)
    signal_add(GLib.PRIORITY_DEFAULT, signal.SIGTERM, loop.quit)
    signal_add(GLib.PRIORITY_DEFAULT, signal.SIGINT, loop.quit)
    loop.run()
    return 0


if __name__ == "__main__":
    sys.exit(main())
