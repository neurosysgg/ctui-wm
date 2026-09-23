#!/usr/bin/env python3
"""A fake StatusNotifierItem for testing ctui-wm's tray host.

Registers with org.kde.StatusNotifierWatcher on $DBUS_SESSION_BUS_ADDRESS
(use a `dbus-run-session` bus -- see PLAN.md), prints every method call it
gets (Activate, ContextMenu, Scroll, ...) on stdout, and changes itself on
signals so the host's signal handling can be checked:

  SIGUSR1  retitle to "<title> #n" (NewTitle)
  SIGUSR2  toggle Status Active <-> NeedsAttention (NewStatus)

  tools/sni_item.py [--title T] [--id ID] [--path /StatusNotifierItem]
                    [--no-activate]   # like libayatana items (Steam)
                    [--register-by-name]  # register the bus name, not the path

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

IFACE = "org.kde.StatusNotifierItem"


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--title", default="Fake")
    ap.add_argument("--id", default="fake-item")
    ap.add_argument("--path", default="/StatusNotifierItem")
    ap.add_argument("--no-activate", action="store_true")
    ap.add_argument("--register-by-name", action="store_true")
    args = ap.parse_args()

    DBusGMainLoop(set_as_default=True)
    bus = dbus.SessionBus()
    name = f"org.kde.StatusNotifierItem-{os.getpid()}-1"
    bus_name = dbus.service.BusName(name, bus)

    def log(*what):
        print(*what, flush=True)

    class Item(dbus.service.Object):
        def __init__(self):
            super().__init__(bus_name, args.path)
            self.props = {
                "Category": "ApplicationStatus",
                "Id": args.id,
                "Title": args.title,
                "Status": "Active",
                "IconName": "dialog-information",
                "Menu": dbus.ObjectPath("/NO_DBUSMENU"),
                "ItemIsMenu": False,
                "ToolTip": dbus.Struct(("", dbus.Array([], signature="(iiay)"),
                                        args.title + " tip", ""),
                                       signature="sa(iiay)ss"),
            }
            self.n = 0

        @dbus.service.method("org.freedesktop.DBus.Properties",
                             in_signature="ss", out_signature="v")
        def Get(self, iface, prop):
            return self.props[prop]

        @dbus.service.method("org.freedesktop.DBus.Properties",
                             in_signature="s", out_signature="a{sv}")
        def GetAll(self, iface):
            return self.props

        if not args.no_activate:
            @dbus.service.method(IFACE, in_signature="ii")
            def Activate(self, x, y):
                log(f"Activate {x} {y}")

            @dbus.service.method(IFACE, in_signature="ii")
            def ContextMenu(self, x, y):
                log(f"ContextMenu {x} {y}")

        @dbus.service.method(IFACE, in_signature="ii")
        def SecondaryActivate(self, x, y):
            log(f"SecondaryActivate {x} {y}")

        @dbus.service.method(IFACE, in_signature="is")
        def Scroll(self, delta, orientation):
            log(f"Scroll {delta} {orientation}")

        @dbus.service.signal(IFACE)
        def NewTitle(self):
            pass

        @dbus.service.signal(IFACE, signature="s")
        def NewStatus(self, status):
            pass

    item = Item()

    def register():
        try:
            watcher = bus.get_object("org.kde.StatusNotifierWatcher",
                                     "/StatusNotifierWatcher")
            watcher.RegisterStatusNotifierItem(
                name if args.register_by_name else args.path,
                dbus_interface="org.kde.StatusNotifierWatcher")
            log(f"registered {bus.get_unique_name()}{args.path}")
        except dbus.DBusException as e:
            log(f"no watcher yet ({e.get_dbus_name()})")

    # a new watcher starts empty: register again whenever one appears
    bus.watch_name_owner("org.kde.StatusNotifierWatcher",
                         lambda owner: owner and register())

    def retitle():
        item.n += 1
        item.props["Title"] = f"{args.title} #{item.n}"
        item.NewTitle()
        log(f"title -> {item.props['Title']}")
        return GLib.SOURCE_CONTINUE

    def toggle():
        s = "NeedsAttention" if item.props["Status"] == "Active" else "Active"
        item.props["Status"] = s
        item.NewStatus(s)
        log(f"status -> {s}")
        return GLib.SOURCE_CONTINUE

    loop = GLib.MainLoop()
    signal_add(GLib.PRIORITY_DEFAULT, signal.SIGUSR1, retitle)
    signal_add(GLib.PRIORITY_DEFAULT, signal.SIGUSR2, toggle)
    signal_add(GLib.PRIORITY_DEFAULT, signal.SIGTERM, loop.quit)
    signal_add(GLib.PRIORITY_DEFAULT, signal.SIGINT, loop.quit)
    loop.run()


if __name__ == "__main__":
    sys.exit(main())
