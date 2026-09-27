#!/usr/bin/env python3
"""A fake UDisks2 (udisksd) for testing ctui-wm's devices widget.

Owns org.freedesktop.UDisks2 on $DBUS_SESSION_BUS_ADDRESS (use a
`dbus-run-session` bus and CTUI_WM_SYSTEM_BUS=session -- see HISTORY.md) with
an ObjectManager at /org/freedesktop/UDisks2 and two drives: a USB stick
(STICK, mounted, and an unlabeled second partition) and a DVD drive with a
disc (HOLIDAY), plus a fixed disk with / on it. Prints every call it gets
and acts like udisks, signalling with PropertiesChanged and
InterfacesAdded/Removed:

  Filesystem.Mount     0.3 s later mounted under /run/media/fake/<label>
  Filesystem.Unmount   0.3 s later unmounted; refused (DeviceBusy) while
                       STICK is "in use" (SIGUSR1 toggles that)
  Drive.PowerOff       the stick and its partitions go away
  Drive.Eject          the disc goes away (the drive stays)

  SIGUSR1  STICK in use / not in use
  SIGUSR2  plug the stick back in (after a PowerOff)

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

UD = "org.freedesktop.UDisks2"
ROOT = "/org/freedesktop/UDisks2"
DRIVE = UD + ".Drive"
BLOCK = UD + ".Block"
FS = UD + ".Filesystem"
PROPS = "org.freedesktop.DBus.Properties"
OM = "org.freedesktop.DBus.ObjectManager"


def log(*args):
    print(*args, flush=True)


def bytestring(s):
    return dbus.Array([dbus.Byte(b) for b in s.encode() + b"\0"],
                      signature="y")


def mounts(path):
    return dbus.Array([bytestring(path)] if path else [], signature="ay")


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

    @dbus.service.signal(PROPS, signature="sa{sv}as")
    def PropertiesChanged(self, iface, changed, invalidated):
        pass


class Drive(Obj):
    @dbus.service.method(DRIVE, in_signature="a{sv}")
    def PowerOff(self, options):
        log(f"PowerOff {self.path}")
        self.fake.unplug(self)

    @dbus.service.method(DRIVE, in_signature="a{sv}")
    def Eject(self, options):
        log(f"Eject {self.path}")
        self.fake.eject(self)


class Block(Obj):
    @dbus.service.method(FS, in_signature="a{sv}", out_signature="s",
                         async_callbacks=("ok", "fail"))
    def Mount(self, options, ok, fail):
        log(f"Mount {self.path}")
        if self.props[FS]["MountPoints"]:
            fail(dbus.exceptions.DBusException(
                "already mounted", name=UD + ".Error.AlreadyMounted"))
            return
        label = str(self.props[BLOCK]["IdLabel"]) or self.path.split("/")[-1]
        where = "/run/media/fake/" + label

        def done():
            self.set(FS, MountPoints=mounts(where))
            ok(where)
        self.fake.later(300, done)

    @dbus.service.method(FS, in_signature="a{sv}",
                         async_callbacks=("ok", "fail"))
    def Unmount(self, options, ok, fail):
        log(f"Unmount {self.path}")
        if self is self.fake.stick1 and self.fake.in_use:
            fail(dbus.exceptions.DBusException(
                "Error unmounting /dev/sdc1: target is busy",
                name=UD + ".Error.DeviceBusy"))
            return
        if not self.props[FS]["MountPoints"]:
            fail(dbus.exceptions.DBusException(
                "not mounted", name=UD + ".Error.NotMounted"))
            return

        def done():
            self.set(FS, MountPoints=mounts(None))
            ok()
        self.fake.later(300, done)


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


def drive_props(bus, removable, ejectable, power_off, optical):
    return {DRIVE: {"ConnectionBus": bus, "Removable": dbus.Boolean(removable),
                    "MediaRemovable": dbus.Boolean(removable),
                    "Ejectable": dbus.Boolean(ejectable),
                    "CanPowerOff": dbus.Boolean(power_off),
                    "Optical": dbus.Boolean(optical)}}


def block_props(drive, device, label, size, mount=None, usage="filesystem"):
    props = {BLOCK: {"Drive": dbus.ObjectPath(drive),
                     "PreferredDevice": bytestring(device),
                     "IdLabel": label, "IdUsage": usage, "HintName": "",
                     "HintIgnore": dbus.Boolean(False),
                     "Size": dbus.UInt64(size)}}
    if usage == "filesystem":
        props[FS] = {"MountPoints": mounts(mount)}
    return props


STICK = ROOT + "/drives/Fake_Stick"
DVD = ROOT + "/drives/Fake_DVD"
SSD = ROOT + "/drives/Fake_SSD"


class Fake:
    def __init__(self, bus):
        self.bus = bus
        self.objects = []
        self.in_use = False
        self.root = Root(self)
        self.add(Drive, SSD, drive_props("", False, False, False, False))
        self.add(Block, ROOT + "/block_devices/nvme0n1p2",
                 block_props(SSD, "/dev/nvme0n1p2", "root", 400 * 10**9, "/"))
        self.add(Drive, DVD, drive_props("", True, True, False, True))
        self.disc = self.add(Block, ROOT + "/block_devices/sr0",
                             block_props(DVD, "/dev/sr0", "HOLIDAY",
                                         4700000000))
        self.plug(False)

    def plug(self, signal_it=True):
        self.stick = self.add(Drive, STICK,
                              drive_props("usb", True, False, True, False),
                              signal_it)
        self.stick1 = self.add(Block, ROOT + "/block_devices/sdc1",
                               block_props(STICK, "/dev/sdc1", "STICK",
                                           31914983424,
                                           "/run/media/fake/STICK"),
                               signal_it)
        self.stick2 = self.add(Block, ROOT + "/block_devices/sdc2",
                               block_props(STICK, "/dev/sdc2", "", 1500000000),
                               signal_it)

    def add(self, cls, path, props, signal_it=False):
        o = cls(self, path, props)
        self.objects.append(o)
        if signal_it:
            self.root.InterfacesAdded(path, o.managed())
        return o

    def remove(self, o):
        if o not in self.objects:
            return
        self.objects.remove(o)
        self.root.InterfacesRemoved(o.path, dbus.Array(list(o.props),
                                                       signature="s"))
        o.remove_from_connection()

    @staticmethod
    def later(ms, fn):
        GLib.timeout_add(ms, lambda: fn() and False)

    def unplug(self, drive):
        for o in [o for o in self.objects
                  if isinstance(o, Block) and o.props[BLOCK]["Drive"] ==
                  drive.path]:
            if o.props.get(FS, {}).get("MountPoints"):
                raise dbus.exceptions.DBusException(
                    "a filesystem is still mounted",
                    name=UD + ".Error.DeviceBusy")
        for o in [o for o in self.objects
                  if isinstance(o, Block) and o.props[BLOCK]["Drive"] ==
                  drive.path]:
            self.remove(o)
        self.remove(drive)
        log("unplugged")

    def eject(self, drive):
        if drive.path != DVD:
            raise dbus.exceptions.DBusException(
                "not ejectable", name=UD + ".Error.Failed")
        if self.disc.props[FS]["MountPoints"]:
            raise dbus.exceptions.DBusException(
                "still mounted", name=UD + ".Error.DeviceBusy")
        self.remove(self.disc)
        log("disc ejected")

    def toggle_in_use(self):
        self.in_use = not self.in_use
        log("STICK " + ("in use" if self.in_use else "not in use"))
        return True

    def replug(self):
        if any(o.path == STICK for o in self.objects):
            log("the stick is already in")
        else:
            self.plug()
            log("plugged the stick in")
        return True


def main():
    DBusGMainLoop(set_as_default=True)
    bus = dbus.SessionBus()
    fake = Fake(bus)
    name = dbus.service.BusName(UD, bus)  # noqa: F841 (keeps the name)
    log(f"{UD} on {bus.get_unique_name()}")
    loop = GLib.MainLoop()
    signal_add(GLib.PRIORITY_DEFAULT, signal.SIGUSR1, fake.toggle_in_use)
    signal_add(GLib.PRIORITY_DEFAULT, signal.SIGUSR2, fake.replug)
    signal_add(GLib.PRIORITY_DEFAULT, signal.SIGTERM, loop.quit)
    signal_add(GLib.PRIORITY_DEFAULT, signal.SIGINT, loop.quit)
    loop.run()
    return 0


if __name__ == "__main__":
    sys.exit(main())
