#!/usr/bin/env python3
"""A fake StatusNotifierItem for testing ctui-wm's tray host.

Registers with org.kde.StatusNotifierWatcher on $DBUS_SESSION_BUS_ADDRESS
(use a `dbus-run-session` bus -- see HISTORY.md), prints every method call it
gets (Activate, ContextMenu, Scroll, ...) on stdout, and changes itself on
signals so the host's signal handling can be checked:

  SIGUSR1  retitle to "<title> #n" (NewTitle)
  SIGUSR2  toggle Status Active <-> NeedsAttention (NewStatus)
  SIGHUP   (--menu) add an item to the menu (LayoutUpdated)

  tools/sni_item.py [--title T] [--id ID] [--path /StatusNotifierItem]
                    [--no-activate]   # like libayatana items (Steam)
                    [--register-by-name]  # register the bus name, not the path
                    [--menu]          # export a com.canonical.dbusmenu at
                                      # /MenuBar: plain, checkbox, radio,
                                      # disabled, separator and submenu items;
                                      # "Open window" has an icon-name, "Quit"
                                      # icon-data (a tiny red PNG)

Needs dbus-python and PyGObject.
"""
import argparse
import os
import signal
import struct
import sys
import zlib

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


def red_png(size=16):
    """a size x size opaque red PNG, for icon-data"""
    def chunk(kind, data):
        body = kind + data
        return (struct.pack(">I", len(data)) + body +
                struct.pack(">I", zlib.crc32(body)))
    rows = b"".join(b"\0" + b"\xe0\x30\x30\xff" * size for _ in range(size))
    return (b"\x89PNG\r\n\x1a\n" +
            chunk(b"IHDR", struct.pack(">IIBBBBB", size, size, 8, 6, 0, 0, 0)) +
            chunk(b"IDAT", zlib.compress(rows)) + chunk(b"IEND", b""))


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--title", default="Fake")
    ap.add_argument("--id", default="fake-item")
    ap.add_argument("--path", default="/StatusNotifierItem")
    ap.add_argument("--no-activate", action="store_true")
    ap.add_argument("--register-by-name", action="store_true")
    ap.add_argument("--menu", action="store_true")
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
                "Menu": dbus.ObjectPath("/MenuBar" if args.menu
                                        else "/NO_DBUSMENU"),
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

    # the menu: {id: (props, [child ids])}, id 0 is the root
    menu = {
        0: ({"children-display": "submenu"}, [1, 2, 3, 4, 5, 6, 7, 8, 9]),
        1: ({"label": "_Open window", "icon-name": "document-open"}, []),
        2: ({"type": "separator"}, []),
        3: ({"label": "Show _hidden", "toggle-type": "checkmark",
             "toggle-state": 0}, []),
        4: ({"label": "Mode _A", "toggle-type": "radio", "toggle-state": 1}, []),
        5: ({"label": "Mode _B", "toggle-type": "radio", "toggle-state": 0}, []),
        6: ({"label": "Can't touch this", "enabled": False}, []),
        7: ({"label": "_More", "children-display": "submenu"}, [10, 11, 12]),
        8: ({"label": "Hidden", "visible": False}, []),
        9: ({"label": "_Quit",
             "icon-data": dbus.ByteArray(red_png())}, []),
        10: ({"label": "Sub one"}, []),
        11: ({"label": "Sub __two__"}, []),
        12: ({"label": "Deeper", "children-display": "submenu"}, [13]),
        13: ({"label": "Bottom"}, []),
    }
    revision = [1]
    DBUSMENU = "com.canonical.dbusmenu"

    def layout(node_id, depth):
        props, kids = menu[node_id]
        children = []
        if depth != 0:
            children = [dbus.Struct(layout(k, depth - 1), variant_level=1)
                        for k in kids]
        return (dbus.Int32(node_id), dbus.Dictionary(props, signature="sv"),
                dbus.Array(children, signature="v"))

    class Menu(dbus.service.Object):
        @dbus.service.method(DBUSMENU, in_signature="iias",
                             out_signature="u(ia{sv}av)")
        def GetLayout(self, parent, depth, props):
            log(f"GetLayout {parent} {depth}")
            return revision[0], layout(parent, depth)

        @dbus.service.method(DBUSMENU, in_signature="isvu")
        def Event(self, node_id, what, data, ts):
            label = menu.get(node_id, ({}, []))[0].get("label", "")
            log(f"Event {node_id} {what} {label!r}")
            if what != "clicked" or node_id not in menu:
                return
            props = menu[node_id][0]
            if props.get("toggle-type") == "checkmark":
                props["toggle-state"] = 1 - props["toggle-state"]
            elif props.get("toggle-type") == "radio":
                for k in (4, 5):
                    menu[k][0]["toggle-state"] = int(k == node_id)
            else:
                return
            revision[0] += 1
            self.LayoutUpdated(revision[0], 0)

        @dbus.service.method(DBUSMENU, in_signature="i", out_signature="b")
        def AboutToShow(self, node_id):
            log(f"AboutToShow {node_id}")
            return False

        @dbus.service.signal(DBUSMENU, signature="ui")
        def LayoutUpdated(self, rev, parent):
            pass

    menu_obj = Menu(bus_name, "/MenuBar") if args.menu else None

    def grow():
        n = max(menu) + 1
        menu[n] = ({"label": f"Added {n}"}, [])
        menu[0][1].insert(-1, n)
        revision[0] += 1
        menu_obj.LayoutUpdated(revision[0], 0)
        log(f"menu += {n}")
        return GLib.SOURCE_CONTINUE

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
    if menu_obj:
        signal_add(GLib.PRIORITY_DEFAULT, signal.SIGHUP, grow)
    signal_add(GLib.PRIORITY_DEFAULT, signal.SIGTERM, loop.quit)
    signal_add(GLib.PRIORITY_DEFAULT, signal.SIGINT, loop.quit)
    loop.run()


if __name__ == "__main__":
    sys.exit(main())
