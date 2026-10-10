#!/usr/bin/env python3
"""A fake of the KDE pieces ctui-wm's plasmashell stand-in talks to
(src/services/plasma.c), for testing it without stopping the real
plasmashell.

Owns, on $DBUS_SESSION_BUS_ADDRESS (a private bus: tools/private-bus or
tests/bus_fake.h):
  org.freedesktop.systemd1   LoadUnit and Subscribe on the Manager, and
                             plasma-plasmashell.service's unit with its
                             ActiveState (Get, PropertiesChanged); it starts
                             "inactive" (plasmashell stopped)
  org.kde.kglobalaccel       doRegister, setShortcut (answers Meta for the
                             launcher, Meta+V for the clipboard, as a
                             user's config would) and setInactive, all
                             printed; globalShortcutPressed signals from
                             /component/plasmashell
  org.kde.KSplash            setStage, printed
Prints every call it gets.

  SIGUSR1  plasmashell's unit "inactive" <-> "activating" (it's starting)
  SIGUSR2  the launcher's shortcut pressed (Alt+F1 / Meta)
  SIGHUP   the clipboard popup's shortcut pressed (Meta+V)

  tools/kde_fake.py [--no-systemd]   # without systemd1 on the bus

Needs dbus-python and PyGObject.
"""
import argparse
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

SYSTEMD = "org.freedesktop.systemd1"
MANAGER = SYSTEMD + ".Manager"
UNIT = SYSTEMD + ".Unit"
UNIT_NAME = "plasma-plasmashell.service"
UNIT_PATH = "/org/freedesktop/systemd1/unit/plasma_2dplasmashell_2eservice"
ACCEL = "org.kde.kglobalaccel"
COMPONENT = "org.kde.kglobalaccel.Component"
PROPS = "org.freedesktop.DBus.Properties"
# Qt key codes: Meta, Meta+V
KEYS = {"activate application launcher": 0x01000022,
        "show-on-mouse-pos": 0x10000000 | 0x56}


def log(*args):
    print(*args, flush=True)


class Manager(dbus.service.Object):
    @dbus.service.method(MANAGER, in_signature="s", out_signature="o")
    def LoadUnit(self, name):
        log(f"LoadUnit {name}")
        if name != UNIT_NAME:
            raise dbus.exceptions.DBusException(
                "no such unit", name=SYSTEMD + ".NoSuchUnit")
        return dbus.ObjectPath(UNIT_PATH)

    @dbus.service.method(MANAGER)
    def Subscribe(self):
        log("Subscribe")


class Unit(dbus.service.Object):
    def __init__(self, bus):
        super().__init__(bus, UNIT_PATH)
        self.state = "inactive"

    @dbus.service.method(PROPS, in_signature="ss", out_signature="v")
    def Get(self, iface, name):
        log(f"Get {name}")
        if iface != UNIT or name != "ActiveState":
            raise dbus.exceptions.DBusException(
                "unknown property",
                name="org.freedesktop.DBus.Error.UnknownProperty")
        return dbus.String(self.state, variant_level=1)

    @dbus.service.signal(PROPS, signature="sa{sv}as")
    def PropertiesChanged(self, iface, changed, invalidated):
        pass

    def toggle(self):
        self.state = "activating" if self.state == "inactive" else "inactive"
        log(f"unit {self.state}")
        self.PropertiesChanged(UNIT, dbus.Dictionary(
            {"ActiveState": self.state, "SubState": "dead"}, signature="sv"),
            dbus.Array([], signature="s"))
        return True


class Accel(dbus.service.Object):
    @dbus.service.method("org.kde.KGlobalAccel", in_signature="as")
    def doRegister(self, ids):
        log(f"doRegister {ids[0]}/{ids[1]}")

    @dbus.service.method("org.kde.KGlobalAccel", in_signature="asaiu",
                         out_signature="ai")
    def setShortcut(self, ids, keys, flags):
        log(f"setShortcut {ids[0]}/{ids[1]} flags {int(flags)}")
        return dbus.Array([KEYS.get(str(ids[1]), 0)], signature="i")

    @dbus.service.method("org.kde.KGlobalAccel", in_signature="as")
    def setInactive(self, ids):
        log(f"setInactive {ids[0]}/{ids[1]}")


class Component(dbus.service.Object):
    @dbus.service.signal(COMPONENT, signature="ssx")
    def globalShortcutPressed(self, component, action, timestamp):
        pass

    def press(self, action):
        log(f"pressed {action}")
        self.globalShortcutPressed("plasmashell", action,
                                   dbus.Int64(GLib.get_monotonic_time()))
        return True


class Splash(dbus.service.Object):
    @dbus.service.method("org.kde.KSplash", in_signature="s")
    def setStage(self, stage):
        log(f"setStage {stage}")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--no-systemd", action="store_true")
    args = ap.parse_args()
    DBusGMainLoop(set_as_default=True)
    bus = dbus.SessionBus()
    unit = Unit(bus)
    objects = [Accel(bus, "/kglobalaccel"), Splash(bus, "/KSplash")]
    component = Component(bus, "/component/plasmashell")
    names = []
    if not args.no_systemd:
        objects.append(Manager(bus, "/org/freedesktop/systemd1"))
        names.append(dbus.service.BusName(SYSTEMD, bus))
    names.append(dbus.service.BusName(ACCEL, bus))
    # the last: up once it's owned
    names.append(dbus.service.BusName("org.kde.KSplash", bus))
    log(f"up on {bus.get_unique_name()} ({len(names)} names)")
    loop = GLib.MainLoop()
    signal_add(GLib.PRIORITY_DEFAULT, signal.SIGUSR1, unit.toggle)
    signal_add(GLib.PRIORITY_DEFAULT, signal.SIGUSR2,
               lambda: component.press("activate application launcher"))
    signal_add(GLib.PRIORITY_DEFAULT, signal.SIGHUP,
               lambda: component.press("show-on-mouse-pos"))
    signal_add(GLib.PRIORITY_DEFAULT, signal.SIGTERM, loop.quit)
    signal_add(GLib.PRIORITY_DEFAULT, signal.SIGINT, loop.quit)
    loop.run()
    return 0


if __name__ == "__main__":
    sys.exit(main())
