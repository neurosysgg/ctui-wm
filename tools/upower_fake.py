#!/usr/bin/env python3
"""A fake UPower and power-profiles-daemon for testing ctui-wm's battery
widget.

Owns org.freedesktop.UPower and org.freedesktop.UPower.PowerProfiles on
$DBUS_SESSION_BUS_ADDRESS (use a `dbus-run-session` bus and
CTUI_WM_SYSTEM_BUS=session -- see PLAN.md) with a laptop battery (BAT0,
on battery, 64 %, 2 h left), the AC adapter, a mouse (55 %) and a keyboard
that only reports a level. Prints every call it gets; setting
ActiveProfile switches it (PropertiesChanged).

  SIGUSR1  plug/unplug the AC adapter (BAT0 charging/discharging)
  SIGUSR2  the mouse goes away / comes back (DeviceRemoved/DeviceAdded)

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

UP = "org.freedesktop.UPower"
UP_PATH = "/org/freedesktop/UPower"
DEV = UP + ".Device"
PP = UP + ".PowerProfiles"
PP_PATH = UP_PATH + "/PowerProfiles"
PROPS = "org.freedesktop.DBus.Properties"


def log(*args):
    print(*args, flush=True)


class Obj(dbus.service.Object):
    def __init__(self, bus, path, iface, props, on_set=None):
        self.path, self.iface, self.props = path, iface, props
        self.on_set = on_set
        super().__init__(bus, path)

    def set(self, **changes):
        self.props.update(changes)
        self.PropertiesChanged(self.iface,
                               dbus.Dictionary(changes, signature="sv"),
                               dbus.Array([], signature="s"))

    @dbus.service.method(PROPS, in_signature="ss", out_signature="v")
    def Get(self, iface, name):
        return self.props[name]

    @dbus.service.method(PROPS, in_signature="s", out_signature="a{sv}")
    def GetAll(self, iface):
        return dbus.Dictionary(self.props if iface == self.iface else {},
                               signature="sv")

    @dbus.service.method(PROPS, in_signature="ssv")
    def Set(self, iface, name, value):
        log(f"Set {iface} {name} = {value}")
        if not self.on_set or not self.on_set(name, value):
            raise dbus.exceptions.DBusException(
                "read-only", name="org.freedesktop.DBus.Error.PropertyReadOnly")

    @dbus.service.signal(PROPS, signature="sa{sv}as")
    def PropertiesChanged(self, iface, changed, invalidated):
        pass


class Manager(Obj):
    def __init__(self, fake, bus):
        self.fake = fake
        super().__init__(bus, UP_PATH, UP, {
            "DaemonVersion": "1.91-fake", "OnBattery": dbus.Boolean(True),
            "LidIsClosed": False, "LidIsPresent": True})

    @dbus.service.method(UP, out_signature="ao")
    def EnumerateDevices(self):
        log("EnumerateDevices")
        return dbus.Array([d.path for d in self.fake.devices.values()],
                          signature="o")

    @dbus.service.signal(UP, signature="o")
    def DeviceAdded(self, path):
        pass

    @dbus.service.signal(UP, signature="o")
    def DeviceRemoved(self, path):
        pass


def device_props(model, native, kind, state, percent, supply, level=1,
                 to_empty=0, to_full=0):
    return {"NativePath": native, "Model": model, "Vendor": "",
            "Type": dbus.UInt32(kind), "State": dbus.UInt32(state),
            "Percentage": dbus.Double(percent),
            "BatteryLevel": dbus.UInt32(level),
            "WarningLevel": dbus.UInt32(1),
            "TimeToEmpty": dbus.Int64(to_empty),
            "TimeToFull": dbus.Int64(to_full),
            "PowerSupply": dbus.Boolean(supply),
            "IsPresent": dbus.Boolean(True), "IsRechargeable": True}


class Fake:
    def __init__(self, bus):
        self.bus = bus
        self.manager = Manager(self, bus)
        base = UP_PATH + "/devices/"
        self.devices = {}
        for name, props in [
            ("battery_BAT0", device_props("BAT0", "BAT0", 2, 2, 64, True,
                                          to_empty=7200)),
            ("line_power_AC", device_props("", "AC", 1, 0, 0, True)),
            ("mouse_hidpp", device_props("Fake Mouse", "hidpp_battery_0", 5,
                                         2, 55, False)),
            ("keyboard_hid", device_props("", "hid-00:11:22", 6, 2, 0, False,
                                          level=7)),
        ]:
            self.devices[name] = Obj(bus, base + name, DEV, props)
        self.mouse_away = None
        self.profiles = Obj(bus, PP_PATH, PP, {
            "ActiveProfile": "balanced",
            "PerformanceDegraded": "",
            "Profiles": dbus.Array([
                dbus.Dictionary({"Profile": p, "Driver": "fake"},
                                signature="sv")
                for p in ("power-saver", "balanced", "performance")],
                signature="a{sv}"),
            "Actions": dbus.Array([], signature="s")}, self.set_profile)

    def set_profile(self, name, value):
        if name != "ActiveProfile" or value not in (
                "power-saver", "balanced", "performance"):
            return False
        self.profiles.set(ActiveProfile=value)
        log(f"profile {value}")
        return True

    def toggle_ac(self):
        bat = self.devices["battery_BAT0"]
        on_battery = not self.manager.props["OnBattery"]
        self.manager.set(OnBattery=dbus.Boolean(on_battery))
        if on_battery:
            bat.set(State=dbus.UInt32(2), TimeToEmpty=dbus.Int64(7200),
                    TimeToFull=dbus.Int64(0))
        else:
            bat.set(State=dbus.UInt32(1), TimeToEmpty=dbus.Int64(0),
                    TimeToFull=dbus.Int64(2700))
        log("on battery" if on_battery else "on AC")
        return True

    def toggle_mouse(self):
        if self.mouse_away:
            self.devices["mouse_hidpp"] = self.mouse_away
            self.mouse_away = None
            self.manager.DeviceAdded(self.devices["mouse_hidpp"].path)
            log("mouse back")
        else:
            self.mouse_away = self.devices.pop("mouse_hidpp")
            self.manager.DeviceRemoved(self.mouse_away.path)
            log("mouse gone")
        return True


def main():
    DBusGMainLoop(set_as_default=True)
    bus = dbus.SessionBus()
    fake = Fake(bus)
    names = [dbus.service.BusName(UP, bus), dbus.service.BusName(PP, bus)]
    log(f"{UP} and {PP} on {bus.get_unique_name()} ({len(names)} names)")
    loop = GLib.MainLoop()
    signal_add(GLib.PRIORITY_DEFAULT, signal.SIGUSR1, fake.toggle_ac)
    signal_add(GLib.PRIORITY_DEFAULT, signal.SIGUSR2, fake.toggle_mouse)
    signal_add(GLib.PRIORITY_DEFAULT, signal.SIGTERM, loop.quit)
    signal_add(GLib.PRIORITY_DEFAULT, signal.SIGINT, loop.quit)
    loop.run()
    return 0


if __name__ == "__main__":
    sys.exit(main())
