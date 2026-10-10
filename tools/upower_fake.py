#!/usr/bin/env python3
"""A fake UPower, power-profiles-daemon and powerdevil PolicyAgent for
testing ctui-wm's battery widget.

Owns org.freedesktop.UPower and org.freedesktop.UPower.PowerProfiles on
$DBUS_SESSION_BUS_ADDRESS (use a `dbus-run-session` bus and
CTUI_WM_SYSTEM_BUS=session -- see HISTORY.md) with a laptop battery (BAT0,
on battery, 64 %, 2 h left), the AC adapter, a mouse (55 %) and a keyboard
that only reports a level. Prints every call it gets; setting
ActiveProfile switches it (PropertiesChanged). The PolicyAgent
(org.kde.Solid.PowerManagement.PolicyAgent, a session-bus service really;
a private bus is both) starts with "zen" blocking for a video, and
AddInhibition/ReleaseInhibition change ActiveInhibitions; a caller's
blocks end when it leaves the bus. powerdevil's ScreenBrightness
(org.kde.ScreenBrightness, a session-bus service too) has a laptop panel
(display0, internal, 120/400) and a monitor (display1, "DELL U2720Q",
40/100); SetBrightness sets and signals the new level.

  SIGUSR1  plug/unplug the AC adapter (BAT0 charging/discharging)
  SIGUSR2  the mouse goes away / comes back (DeviceRemoved/DeviceAdded)
  SIGHUP   the monitor (display1) unplugged / plugged back in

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
PA = "org.kde.Solid.PowerManagement.PolicyAgent"
PA_PATH = "/org/kde/Solid/PowerManagement/PolicyAgent"
SB = "org.kde.ScreenBrightness"
SB_PATH = "/org/kde/ScreenBrightness"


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


class PolicyAgent(Obj):
    def __init__(self, bus):
        self.bus = bus
        self.next_cookie = 1
        self.holds = {}  # cookie -> (types, app, reason, caller)
        super().__init__(bus, PA_PATH, PA, {})
        self.update()

    def update(self):
        rows = [("sleep", "zen", "Playing video"),
                ("idle", "zen", "Playing video")]
        for types, app, reason, _ in self.holds.values():
            if types & 1:
                rows.append(("sleep", app, reason))
            if types & 4:
                rows.append(("idle", app, reason))
        arr = dbus.Array([dbus.Struct((w, a, r, "block", dbus.UInt32(3)),
                                      signature="ssssu") for w, a, r in rows],
                         signature="(ssssu)")
        self.set(ActiveInhibitions=arr, RequestedInhibitions=arr)

    @dbus.service.method(PA, in_signature="uss", out_signature="u",
                         sender_keyword="sender")
    def AddInhibition(self, types, app, reason, sender=None):
        cookie = self.next_cookie
        self.next_cookie += 1
        self.holds[cookie] = (int(types), str(app), str(reason), sender)
        log(f"AddInhibition {int(types)} {app} -> {cookie}")

        def gone(owner, cookie=cookie):
            if not owner and cookie in self.holds:
                del self.holds[cookie]
                log(f"caller left: released {cookie}")
                self.update()
        self.bus.watch_name_owner(sender, gone)
        self.update()
        return dbus.UInt32(cookie)

    @dbus.service.method(PA, in_signature="u")
    def ReleaseInhibition(self, cookie):
        log(f"ReleaseInhibition {int(cookie)}")
        self.holds.pop(int(cookie), None)
        self.update()


class Display(Obj):
    def __init__(self, bus, name, label, value, maximum, internal):
        super().__init__(bus, f"{SB_PATH}/{name}", SB + ".Display", {
            "Label": label, "Brightness": dbus.Int32(value),
            "MaxBrightness": dbus.Int32(maximum),
            "IsInternal": dbus.Boolean(internal)})

    @dbus.service.method(SB + ".Display", in_signature="iu")
    def SetBrightness(self, value, flags):
        log(f"SetBrightness {self.path.split('/')[-1]} {int(value)} "
            f"flags {int(flags)}")
        self.set(Brightness=dbus.Int32(value))


class ScreenBrightness(Obj):
    def __init__(self, bus):
        self.bus = bus
        self.displays = {
            "display0": Display(bus, "display0", "Built-in Screen", 120, 400,
                                True),
            "display1": Display(bus, "display1", "DELL U2720Q", 40, 100,
                                False)}
        self.away = None
        super().__init__(bus, SB_PATH, SB, {})
        self.props["DisplaysDBusNames"] = self.names()

    def names(self):
        return dbus.Array(list(self.displays), signature="s")

    @dbus.service.signal(SB, signature="s")
    def DisplayAdded(self, name):
        pass

    @dbus.service.signal(SB, signature="s")
    def DisplayRemoved(self, name):
        pass

    def toggle_monitor(self):
        if self.away:
            self.displays["display1"] = self.away
            self.away = None
            self.set(DisplaysDBusNames=self.names())
            self.DisplayAdded("display1")
            log("monitor back")
        else:
            self.away = self.displays.pop("display1")
            self.DisplayRemoved("display1")
            self.set(DisplaysDBusNames=self.names())
            log("monitor gone")
        return True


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
    agent = PolicyAgent(bus)  # noqa: F841 (keeps it exported)
    screens = ScreenBrightness(bus)
    names = [dbus.service.BusName(UP, bus), dbus.service.BusName(PP, bus),
             dbus.service.BusName(SB, bus), dbus.service.BusName(PA, bus)]
    log(f"{UP} and {PP} on {bus.get_unique_name()} ({len(names)} names)")
    loop = GLib.MainLoop()
    signal_add(GLib.PRIORITY_DEFAULT, signal.SIGUSR1, fake.toggle_ac)
    signal_add(GLib.PRIORITY_DEFAULT, signal.SIGUSR2, fake.toggle_mouse)
    signal_add(GLib.PRIORITY_DEFAULT, signal.SIGHUP, screens.toggle_monitor)
    signal_add(GLib.PRIORITY_DEFAULT, signal.SIGTERM, loop.quit)
    signal_add(GLib.PRIORITY_DEFAULT, signal.SIGINT, loop.quit)
    loop.run()
    return 0


if __name__ == "__main__":
    sys.exit(main())
