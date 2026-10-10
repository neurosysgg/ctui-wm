#!/usr/bin/env python3
"""A fake logind for testing ctui-wm's idle handling (src/services/idle.c) without
suspending or locking the real machine.

Owns org.freedesktop.login1 on $DBUS_SESSION_BUS_ADDRESS (use a
`dbus-run-session` bus and CTUI_WM_SYSTEM_BUS=session -- see HISTORY.md):
the Manager's Inhibit (the fd handed out is a pipe; it notices when the
caller closes it), ListInhibitors (Steam blocking sleep:idle, and the
delays held), Suspend (only printed), GetSession (any id answers
with one session object), GetSessionByPID (that session, Id "fake": what
a `make BUS=basu` build asks instead of sd-login), BlockInhibited
(Properties.Get), and the
PrepareForSleep and Session.Lock signals, and Session.SetBrightness (also
at session/auto, the caller's own). Prints every call.

  SIGUSR1  go to "sleep": PrepareForSleep(true), wait up to 5 s for every
           delay inhibitor to be closed (printed with the time it took),
           then PrepareForSleep(false)
  SIGUSR2  toggle "idle" in BlockInhibited (someone blocking idleness)
  SIGHUP   the session's Lock signal (`loginctl lock-session`)

Needs dbus-python and PyGObject.
"""
import os
import signal
import sys
import time

import dbus
import dbus.service
from dbus.mainloop.glib import DBusGMainLoop
from gi.repository import GLib

try:
    from gi.repository import GLibUnix
    signal_add = GLibUnix.signal_add
except ImportError:
    signal_add = GLib.unix_signal_add

NAME = "org.freedesktop.login1"
PATH = "/org/freedesktop/login1"
MANAGER = NAME + ".Manager"
SESSION = NAME + ".Session"
SESSION_PATH = PATH + "/session/fake"
PROPS = "org.freedesktop.DBus.Properties"


def log(*args):
    print("logind_fake:", *args, flush=True)


class Session(dbus.service.Object):
    @dbus.service.signal(SESSION)
    def Lock(self):
        log("signal Lock")

    @dbus.service.method(SESSION, in_signature="ssu")
    def SetBrightness(self, subsystem, name, value):
        log("SetBrightness", subsystem, name, int(value))

    @dbus.service.method(PROPS, in_signature="ss", out_signature="v")
    def Get(self, iface, name):
        log("Session Get", name)
        if name == "Id":
            return dbus.String("fake", variant_level=1)
        raise dbus.exceptions.DBusException("no such property " + name)


class Manager(dbus.service.Object):
    def __init__(self, bus):
        super().__init__(bus, PATH)
        self.blocks = ""
        self.delays = {}  # write fd -> who

    @dbus.service.method(MANAGER, in_signature="ssss", out_signature="h")
    def Inhibit(self, what, who, why, mode):
        r, w = os.pipe()
        log("Inhibit", what, who, repr(why), mode)
        if mode == "delay":
            self.delays[w] = who
        else:
            os.close(w)
        fd = dbus.types.UnixFd(r)
        os.close(r)
        return fd

    def open_delays(self):
        gone = []
        for w in self.delays:
            try:
                os.write(w, b"x")
            except BrokenPipeError:
                gone.append(w)
        for w in gone:
            log("delay inhibitor of", self.delays.pop(w), "closed")
            os.close(w)
        return len(self.delays)

    @dbus.service.method(MANAGER, out_signature="a(ssssuu)")
    def ListInhibitors(self):
        log("ListInhibitors")
        rows = [("sleep:idle", "Steam", "Downloading", "block", 1000, 4242)]
        rows += [("sleep", who, "", "delay", 1000, 1)
                 for who in self.delays.values()]
        return dbus.Array([dbus.Struct(r, signature="ssssuu") for r in rows],
                          signature="(ssssuu)")

    @dbus.service.method(MANAGER, in_signature="b")
    def Suspend(self, interactive):
        log("Suspend", bool(interactive))

    @dbus.service.method(MANAGER, in_signature="s", out_signature="o")
    def GetSession(self, sid):
        log("GetSession", sid)
        return dbus.ObjectPath(SESSION_PATH)

    @dbus.service.method(MANAGER, in_signature="u", out_signature="o")
    def GetSessionByPID(self, pid):
        log("GetSessionByPID", pid)
        return dbus.ObjectPath(SESSION_PATH)

    @dbus.service.method(PROPS, in_signature="ss", out_signature="v")
    def Get(self, iface, name):
        log("Get", name, repr(self.blocks))
        if name == "BlockInhibited":
            return dbus.String(self.blocks, variant_level=1)
        raise dbus.exceptions.DBusException("no such property " + name)

    @dbus.service.signal(MANAGER, signature="b")
    def PrepareForSleep(self, going):
        log("signal PrepareForSleep", bool(going))


def main():
    signal.signal(signal.SIGPIPE, signal.SIG_IGN)
    DBusGMainLoop(set_as_default=True)
    bus = dbus.SessionBus()
    manager = Manager(bus)
    session = Session(bus, SESSION_PATH)
    caller = Session(bus, PATH + "/session/auto")  # noqa: F841 (the caller's)
    name = dbus.service.BusName(NAME, bus)  # last: up once it's owned

    def sleep():
        manager.PrepareForSleep(True)
        start = time.monotonic()

        def check():
            left = manager.open_delays()
            if left and time.monotonic() - start < 5:
                return True
            log("sleep went on after %.2f s, %d delay(s) still held"
                % (time.monotonic() - start, left))
            manager.PrepareForSleep(False)
            return False

        GLib.timeout_add(50, check)
        return True

    def toggle_idle():
        manager.blocks = "" if manager.blocks else "sleep:idle"
        log("BlockInhibited now", repr(manager.blocks))
        return True

    def lock():
        session.Lock()
        return True

    signal_add(GLib.PRIORITY_DEFAULT, signal.SIGUSR1, sleep)
    signal_add(GLib.PRIORITY_DEFAULT, signal.SIGUSR2, toggle_idle)
    signal_add(GLib.PRIORITY_DEFAULT, signal.SIGHUP, lock)
    log("up as", NAME, "(" + name.get_name() + ")")
    GLib.MainLoop().run()


if __name__ == "__main__":
    sys.exit(main())
