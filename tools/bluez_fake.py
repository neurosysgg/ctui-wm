#!/usr/bin/env python3
"""A fake bluez (bluetoothd) for testing ctui-wm's bluetooth widget.

Owns org.bluez on $DBUS_SESSION_BUS_ADDRESS (use a `dbus-run-session` bus
and CTUI_WM_SYSTEM_BUS=session -- see HISTORY.md) with an ObjectManager at
"/", one adapter (hci0) and three paired devices: headphones (connected,
battery 80 %), a phone and a mouse. Prints every call it gets and acts
like bluez, signalling with PropertiesChanged/InterfacesAdded/Removed:

  Set Powered            off drops every connection
  StartDiscovery         two new devices show up (0.5 s later)
  StopDiscovery          they go away again
  Connect / Disconnect   1 s "connecting", then Connected
  Pair                   asks the default agent (AgentManager1 at
                         /org/bluez): Speaker RequestConfirmation(123456),
                         LED strip RequestPasskey (the passkey 000000 is
                         "wrong": Pair fails), anything else
                         RequestAuthorization; paired once it agrees, the
                         agent's error otherwise. No agent: 0.5 s, paired
  Set Trusted            just stored
  RemoveDevice           the device goes away (InterfacesRemoved)

  SIGUSR1  the headphones' battery drops 10 %
  SIGUSR2  Cancel() to the agent (a request in flight gives up)
  SIGHUP   AuthorizeService(Phone, audio sink), then DisplayPasskey on the
           Mouse, 0..6 digits typed 0.4 s apart, then the Mouse connects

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
AGENT = BZ + ".Agent1"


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

    @dbus.service.method(ADAPTER, in_signature="o")
    def RemoveDevice(self, path):
        log(f"RemoveDevice {path}")
        o = next((o for o in self.fake.objects if o.path == path), None)
        if not o or DEVICE not in o.props:
            raise dbus.exceptions.DBusException(
                "no such device", name=BZ + ".Error.DoesNotExist")
        self.fake.remove(o)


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

    @dbus.service.method(DEVICE, async_callbacks=("ok", "fail"))
    def Pair(self, ok, fail):
        name = str(self.props[DEVICE]["Name"])
        agent = self.fake.agent_object()

        def paired(*_):
            self.set(DEVICE, Paired=dbus.Boolean(True),
                     Bonded=dbus.Boolean(True))
            log(f"paired {name}")
            ok()

        if not agent:
            log(f"Pair {self.path} (no agent)")
            self.fake.later(500, paired)
            return

        def refused(e):
            log(f"Pair {name} failed: {e.get_dbus_name()}")
            fail(dbus.exceptions.DBusException(
                "refused", name=BZ + ".Error.AuthenticationRejected"))

        def passkey(key):
            log(f"passkey {int(key):06d}")
            if int(key) == 0:
                refused(dbus.exceptions.DBusException(
                    "wrong passkey", name=BZ + ".Error.AuthenticationFailed"))
            else:
                paired()

        kw = dict(dbus_interface=AGENT, error_handler=refused, timeout=60)
        path = dbus.ObjectPath(self.path)
        if name == "Speaker":
            log(f"RequestConfirmation {name} 123456")
            agent.RequestConfirmation(path, dbus.UInt32(123456),
                                      reply_handler=paired, **kw)
        elif name == "LED strip":
            log(f"RequestPasskey {name}")
            agent.RequestPasskey(path, reply_handler=passkey, **kw)
        else:
            log(f"RequestAuthorization {name}")
            agent.RequestAuthorization(path, reply_handler=paired, **kw)


class AgentManager(dbus.service.Object):
    def __init__(self, fake):
        super().__init__(fake.bus, "/org/bluez")
        self.fake = fake

    @dbus.service.method(BZ + ".AgentManager1", in_signature="os",
                         sender_keyword="sender")
    def RegisterAgent(self, path, capability, sender=None):
        log(f"agent registered: {path} {capability} from {sender}")
        self.fake.agents[str(sender)] = str(path)

    @dbus.service.method(BZ + ".AgentManager1", in_signature="o",
                         sender_keyword="sender")
    def RequestDefaultAgent(self, path, sender=None):
        if self.fake.agents.get(str(sender)) != str(path):
            raise dbus.exceptions.DBusException(
                "not registered", name=BZ + ".Error.DoesNotExist")
        log(f"default agent: {sender}")
        self.fake.default = str(sender)

    @dbus.service.method(BZ + ".AgentManager1", in_signature="o",
                         sender_keyword="sender")
    def UnregisterAgent(self, path, sender=None):
        log(f"agent unregistered: {sender}")
        self.fake.agents.pop(str(sender), None)
        if self.fake.default == str(sender):
            self.fake.default = None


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
        self.agents = {}  # sender -> agent path
        self.default = None
        self.agent_manager = AgentManager(self)

    def agent_object(self):
        if self.default not in self.agents:
            return None
        return self.bus.get_object(self.default, self.agents[self.default])

    def device_named(self, name):
        return next(o for o in self.objects
                    if DEVICE in o.props and o.props[DEVICE]["Name"] == name)

    def cancel(self):
        agent = self.agent_object()
        if agent:
            log("Cancel")
            agent.Cancel(dbus_interface=AGENT)
        return True

    def display_run(self):
        agent = self.agent_object()
        if not agent:
            return True
        phone = self.device_named("Phone")
        mouse = self.device_named("Mouse")

        def result(what):
            return (lambda *_: log(f"{what}: allowed"),
                    lambda e: log(f"{what}: {e.get_dbus_name()}"))
        ok, err = result("AuthorizeService Phone")
        log("AuthorizeService Phone audio sink")
        agent.AuthorizeService(dbus.ObjectPath(phone.path),
                               "0000110b-0000-1000-8000-00805f9b34fb",
                               dbus_interface=AGENT, reply_handler=ok,
                               error_handler=err, timeout=60)
        typed = iter(range(7))

        def step():
            n = next(typed, None)
            if n is None:
                mouse.set(DEVICE, Connected=dbus.Boolean(True))
                log("Mouse connected")
                return False
            log(f"DisplayPasskey Mouse 654321 entered {n}")
            agent.DisplayPasskey(dbus.ObjectPath(mouse.path),
                                 dbus.UInt32(654321), dbus.UInt16(n),
                                 dbus_interface=AGENT)
            return True
        GLib.timeout_add(400, step)
        return True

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
    signal_add(GLib.PRIORITY_DEFAULT, signal.SIGUSR2, fake.cancel)
    signal_add(GLib.PRIORITY_DEFAULT, signal.SIGHUP, fake.display_run)
    signal_add(GLib.PRIORITY_DEFAULT, signal.SIGTERM, loop.quit)
    signal_add(GLib.PRIORITY_DEFAULT, signal.SIGINT, loop.quit)
    loop.run()
    return 0


if __name__ == "__main__":
    sys.exit(main())
