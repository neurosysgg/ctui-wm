#!/usr/bin/env python3
"""A fake systemd manager for testing what ctui-wm starts and stops
through org.freedesktop.systemd1 (src/services/vpn.c), without starting
or stopping a real unit.

Owns org.freedesktop.systemd1 on $DBUS_SESSION_BUS_ADDRESS (a private
bus: tools/private-bus or tests/bus_fake.h) with one unit: LoadUnit and
Subscribe on the Manager; StartUnit / StopUnit, which take the unit
through "activating" / "deactivating" to "active" / "inactive" (each step
a PropertiesChanged; --up-file FILE exists while it's active, for
tools/mullvad_fake.py); the unit's LoadState, ActiveState and Id (Get,
GetAll). Prints every call it gets.

  tools/systemd_fake.py [--unit NAME] [--active] [--missing] [--deny]
                        [--up-file FILE]
    --missing  the unit isn't installed: LoadState "not-found"
    --deny     StartUnit / StopUnit refused, as polkit refuses them
  SIGUSR1  the unit fails on its own: "active" -> "failed"

Needs dbus-python and PyGObject.
"""
import argparse
import os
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
PROPS = "org.freedesktop.DBus.Properties"
STEP_MS = 100


def log(*args):
    print(*args, flush=True)


def unit_path(name):
    """systemd's escaping of a unit name into an object path"""
    out = ""
    for i, c in enumerate(name):
        if c.isalnum() and c.isascii() and not (i == 0 and c.isdigit()):
            out += c
        else:
            out += "_%02x" % ord(c)
    return "/org/freedesktop/systemd1/unit/" + out


class Unit(dbus.service.Object):
    def __init__(self, bus, args):
        self.name = args.unit
        super().__init__(bus, unit_path(self.name))
        self.load = "not-found" if args.missing else "loaded"
        self.state = "active" if args.active else "inactive"
        self.up_file = args.up_file
        self.sync_file()

    def props(self):
        return dbus.Dictionary({"Id": self.name, "LoadState": self.load,
                                "ActiveState": self.state,
                                "SubState": "running"}, signature="sv")

    @dbus.service.method(PROPS, in_signature="ss", out_signature="v")
    def Get(self, iface, name):
        log(f"Get {name}")
        return self.props()[name]

    @dbus.service.method(PROPS, in_signature="s", out_signature="a{sv}")
    def GetAll(self, iface):
        log(f"GetAll {iface}")
        return self.props() if iface == UNIT else {}

    @dbus.service.signal(PROPS, signature="sa{sv}as")
    def PropertiesChanged(self, iface, changed, invalidated):
        pass

    def sync_file(self):
        if not self.up_file:
            return
        if self.state == "active":
            open(self.up_file, "w").close()
        elif os.path.exists(self.up_file):
            os.remove(self.up_file)

    def go(self, state):
        self.state = state
        log(f"unit {state}")
        self.sync_file()
        self.PropertiesChanged(UNIT, self.props(), dbus.Array([], signature="s"))
        return False

    def fail(self):
        if self.state == "active":
            self.go("failed")
        return True


class Manager(dbus.service.Object):
    def __init__(self, bus, unit, deny):
        super().__init__(bus, "/org/freedesktop/systemd1")
        self.unit = unit
        self.deny = deny
        self.jobs = 0

    @dbus.service.method(MANAGER, in_signature="s", out_signature="o")
    def LoadUnit(self, name):
        log(f"LoadUnit {name}")
        if name != self.unit.name:
            raise dbus.exceptions.DBusException(
                "no such unit", name=SYSTEMD + ".NoSuchUnit")
        return dbus.ObjectPath(unit_path(name))

    @dbus.service.method(MANAGER)
    def Subscribe(self):
        log("Subscribe")

    def job(self, verb, name, mode, via, done):
        log(f"{verb} {name} {mode}")
        if self.deny:
            raise dbus.exceptions.DBusException(
                "Access denied", name="org.freedesktop.DBus.Error.AccessDenied")
        if name != self.unit.name or self.unit.load != "loaded":
            raise dbus.exceptions.DBusException(
                "Unit not found", name=SYSTEMD + ".NoSuchUnit")
        self.unit.go(via)
        GLib.timeout_add(STEP_MS, self.unit.go, done)
        self.jobs += 1
        return dbus.ObjectPath(f"/org/freedesktop/systemd1/job/{self.jobs}")

    @dbus.service.method(MANAGER, in_signature="ss", out_signature="o")
    def StartUnit(self, name, mode):
        return self.job("StartUnit", name, mode, "activating", "active")

    @dbus.service.method(MANAGER, in_signature="ss", out_signature="o")
    def StopUnit(self, name, mode):
        return self.job("StopUnit", name, mode, "deactivating", "inactive")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--unit", default="mullvad-daemon.service")
    ap.add_argument("--active", action="store_true")
    ap.add_argument("--missing", action="store_true")
    ap.add_argument("--deny", action="store_true")
    ap.add_argument("--up-file")
    args = ap.parse_args()
    DBusGMainLoop(set_as_default=True)
    bus = dbus.SessionBus()
    unit = Unit(bus, args)
    manager = Manager(bus, unit, args.deny)
    # the last: up once it's owned
    name = dbus.service.BusName(SYSTEMD, bus)
    log(f"up on {bus.get_unique_name()} ({manager}, {name})")
    loop = GLib.MainLoop()
    signal_add(GLib.PRIORITY_DEFAULT, signal.SIGUSR1, unit.fail)
    signal_add(GLib.PRIORITY_DEFAULT, signal.SIGTERM, loop.quit)
    signal_add(GLib.PRIORITY_DEFAULT, signal.SIGINT, loop.quit)
    loop.run()
    return 0


if __name__ == "__main__":
    sys.exit(main())
