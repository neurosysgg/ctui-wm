#!/usr/bin/env python3
"""A fake polkitd and polkit agent helper for testing ctui-wm's polkit agent.

Owns org.freedesktop.PolicyKit1 on $DBUS_SESSION_BUS_ADDRESS (use a
`dbus-run-session` bus and CTUI_WM_SYSTEM_BUS=session -- see HISTORY.md) with
an Authority at /org/freedesktop/PolicyKit1/Authority taking
(Un)RegisterAuthenticationAgent, and serves the helper's socket at the
path given as the first argument (point CTUI_WM_POLKIT_HELPER at it).

The helper speaks polkit's protocol (see src/agents/pkagent.h): it reads the user
and the cookie, asks "Password: " (PAM_PROMPT_ECHO_OFF) and says SUCCESS
for "hunter2" (marking the cookie authenticated, as the real helper tells
polkitd), PAM_ERROR_MSG + FAILURE for "locked", FAILURE for anything else.
An unknown cookie gets FAILURE at once. Prints what it gets (never the
password itself).

  SIGUSR1  BeginAuthentication on the agent (as uid 1000's own user, asked
           by this process); prints "authorized" / "not authorized" /
           "dismissed" when it returns
  SIGUSR2  CancelAuthentication for the one in flight
  SIGHUP   BeginAuthentication with a UTF-8 message offering only root; its
           helper sends a PAM_TEXT_INFO before asking

Needs dbus-python and PyGObject.
"""
import os
import signal
import socket
import sys
import threading

import dbus
import dbus.service
from dbus.mainloop.glib import DBusGMainLoop
from gi.repository import GLib

try:
    from gi.repository import GLibUnix
    signal_add = GLibUnix.signal_add
except ImportError:
    signal_add = GLib.unix_signal_add

PK = "org.freedesktop.PolicyKit1"
AUTHORITY = PK + ".Authority"
AGENT = PK + ".AuthenticationAgent"


def log(*args):
    print(*args, flush=True)


def escape(s):
    """g_strescape(): C escapes, bytes >= 0x7f as octal"""
    out = []
    for b in s.encode():
        c = chr(b)
        if c in '\\"':
            out.append("\\" + c)
        elif c == "\n":
            out.append("\\n")
        elif c == "\t":
            out.append("\\t")
        elif b < 0x20 or b >= 0x7f:
            out.append("\\%03o" % b)
        else:
            out.append(c)
    return "".join(out)


class Authority(dbus.service.Object):
    def __init__(self, fake):
        self.fake = fake
        super().__init__(fake.bus, "/org/freedesktop/PolicyKit1/Authority")

    @dbus.service.method(AUTHORITY, in_signature="(sa{sv})ss",
                         sender_keyword="sender")
    def RegisterAuthenticationAgent(self, subject, locale, path, sender=None):
        kind, details = subject
        session = str(details.get("session-id", ""))
        log(f"RegisterAuthenticationAgent {kind} {session} {locale} {path} "
            f"from {sender}")
        if self.fake.agent and self.fake.agent[0] != sender:
            raise dbus.exceptions.DBusException(
                "An authentication agent already exists for the given "
                "subject", name=PK + ".Error.Failed")
        self.fake.agent = (sender, path)

    @dbus.service.method(AUTHORITY, in_signature="(sa{sv})s",
                         sender_keyword="sender")
    def UnregisterAuthenticationAgent(self, subject, path, sender=None):
        log(f"UnregisterAuthenticationAgent {path} from {sender}")
        if self.fake.agent == (sender, path):
            self.fake.agent = None


class Fake:
    def __init__(self, bus, sock_path):
        self.bus = bus
        self.agent = None
        self.pending = {}  # cookie -> {"ok": bool, "info": str or None}
        self.serial = 0
        self.current = None
        bus.add_signal_receiver(self.owner_changed, "NameOwnerChanged",
                                "org.freedesktop.DBus")
        self.authority = Authority(self)
        if os.path.exists(sock_path):
            os.unlink(sock_path)
        self.sock = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
        self.sock.bind(sock_path)
        self.sock.listen(4)
        threading.Thread(target=self.serve, daemon=True).start()
        log(f"helper on {sock_path}")

    def owner_changed(self, name, old, new):
        if self.agent and name == self.agent[0] and not new:
            log("the agent went away")
            self.agent = None

    # --- the helper ---

    def serve(self):
        while True:
            conn, _ = self.sock.accept()
            threading.Thread(target=self.helper, args=(conn,),
                             daemon=True).start()

    def helper(self, conn):
        f = conn.makefile("rw", encoding="utf-8", newline="\n")

        def say(kind, text=None):
            f.write(kind if text is None else f"{kind} {escape(text)}")
            f.write("\n")
            f.flush()

        try:
            user = f.readline().rstrip("\n")
            cookie = f.readline().rstrip("\n")
            state = self.pending.get(cookie)
            log(f"helper: user {user}, cookie "
                f"{'known' if state else 'UNKNOWN'}")
            if not state:
                say("FAILURE")
                return
            if state["info"]:
                say("PAM_TEXT_INFO", state["info"])
            say("PAM_PROMPT_ECHO_OFF", "Password: ")
            answer = f.readline()
            if not answer:
                log("helper: hung up on")
                return
            answer = answer.rstrip("\n")
            if answer == "hunter2":
                state["ok"] = True
                log("helper: right password")
                say("SUCCESS")
            elif answer == "locked":
                log("helper: 'locked'")
                say("PAM_ERROR_MSG", "The account is locked — wait "
                    "10 minutes.")
                say("FAILURE")
            else:
                log(f"helper: wrong password ({len(answer)} chars)")
                say("FAILURE")
        except (OSError, ValueError) as e:
            log(f"helper: {e}")
        finally:
            conn.close()

    # --- asking the agent ---

    def begin(self, message, uids, info=None):
        if not self.agent:
            log("no agent registered")
            return True
        self.serial += 1
        cookie = f"cookie-{self.serial}-{os.getpid()}"
        self.pending[cookie] = {"ok": False, "info": info}
        self.current = cookie
        agent = self.bus.get_object(self.agent[0], self.agent[1])
        identities = [("unix-user", {"uid": dbus.UInt32(u, variant_level=1)})
                      for u in uids]
        details = {"polkit.subject-pid": str(os.getpid()),
                   "polkit.caller-pid": str(os.getpid())}

        def done(*_):
            ok = self.pending.pop(cookie)["ok"]
            log("authorized" if ok else "not authorized")

        def failed(e):
            self.pending.pop(cookie, None)
            dismissed = e.get_dbus_name() == PK + ".Error.Cancelled"
            log(("dismissed: " if dismissed else "error: ") +
                e.get_dbus_message())

        log(f"BeginAuthentication {cookie}")
        agent.BeginAuthentication(
            "org.ctui_wm.test", message, "", details, cookie,
            dbus.Array(identities, signature="(sa{sv})"),
            dbus_interface=AGENT, reply_handler=done, error_handler=failed,
            timeout=3600)
        return True

    def ask(self):
        return self.begin("Authentication is required to test ctui-wm.",
                          [1000])

    def ask_root(self):
        return self.begin("Für diesen Test ist eine Legitimierung nötig.",
                          [0], info="Swipe your finger (or type).")

    def cancel(self):
        if self.agent and self.current in self.pending:
            log(f"CancelAuthentication {self.current}")
            agent = self.bus.get_object(self.agent[0], self.agent[1])
            agent.CancelAuthentication(self.current, dbus_interface=AGENT,
                                       reply_handler=lambda: None,
                                       error_handler=lambda e: log(e))
        return True


def main():
    if len(sys.argv) != 2:
        print("usage: polkit_fake.py HELPER_SOCKET", file=sys.stderr)
        return 2
    DBusGMainLoop(set_as_default=True)
    bus = dbus.SessionBus()
    fake = Fake(bus, sys.argv[1])
    name = dbus.service.BusName(PK, bus)  # noqa: F841 (keeps the name)
    log(f"{PK} on {bus.get_unique_name()}")
    loop = GLib.MainLoop()
    signal_add(GLib.PRIORITY_DEFAULT, signal.SIGUSR1, fake.ask)
    signal_add(GLib.PRIORITY_DEFAULT, signal.SIGUSR2, fake.cancel)
    signal_add(GLib.PRIORITY_DEFAULT, signal.SIGHUP, fake.ask_root)
    signal_add(GLib.PRIORITY_DEFAULT, signal.SIGTERM, loop.quit)
    signal_add(GLib.PRIORITY_DEFAULT, signal.SIGINT, loop.quit)
    loop.run()
    return 0


if __name__ == "__main__":
    sys.exit(main())
