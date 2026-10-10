#!/usr/bin/env python3
"""A fake MPRIS media player for testing ctui-wm's media widget.

Owns org.mpris.MediaPlayer2.<name> on $DBUS_SESSION_BUS_ADDRESS (use a
`dbus-run-session` bus -- see HISTORY.md), plays a playlist of fake tracks
(time runs only while Playing), prints every method call it gets
(PlayPause, Next, Raise, ...) on stdout, and signals its changes the way
real players do (PropertiesChanged with the new values, Seeked).

  SIGUSR1  seek 30 s forward (Seeked)
  SIGUSR2  toggle CanGoPrevious (PropertiesChanged of a flag)

  tools/mpris_player.py [--name fake] [--identity "Fake Player"]
                        [--paused]      # start paused instead of playing

Needs dbus-python and PyGObject.
"""
import argparse
import signal

import dbus
import dbus.service
from dbus.mainloop.glib import DBusGMainLoop
from gi.repository import GLib

try:
    from gi.repository import GLibUnix
    signal_add = GLibUnix.signal_add
except ImportError:
    signal_add = GLib.unix_signal_add

ROOT = "org.mpris.MediaPlayer2"
PLAYER = "org.mpris.MediaPlayer2.Player"
PROPS = "org.freedesktop.DBus.Properties"
PATH = "/org/mpris/MediaPlayer2"

TRACKS = [
    ("Time", ["Hans Zimmer"], "Inception", 275),
    ("Cornfield Chase", ["Hans Zimmer"], "Interstellar", 126),
    ("Duel of the Fates", ["John Williams", "London Symphony Orchestra"],
     "", 254),
]


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--name", default="fake")
    ap.add_argument("--identity", default="Fake Player")
    ap.add_argument("--paused", action="store_true")
    args = ap.parse_args()

    DBusGMainLoop(set_as_default=True)
    bus = dbus.SessionBus()

    def log(*what):
        print(*what, flush=True)

    now = lambda: GLib.get_monotonic_time()  # us

    class Player(dbus.service.Object):
        def __init__(self):
            super().__init__(bus, PATH)
            self.track = 0
            self.status = "Paused" if args.paused else "Playing"
            self.pos = 0          # us, as of self.at
            self.at = now()
            self.can_prev = True

        def position(self):
            p = self.pos
            if self.status == "Playing":
                p += now() - self.at
            return min(p, TRACKS[self.track][3] * 1000000)

        def pin(self):
            self.pos, self.at = self.position(), now()

        def metadata(self):
            title, artists, album, secs = TRACKS[self.track]
            md = {"mpris:trackid": dbus.ObjectPath(f"/track/{self.track}"),
                  "mpris:length": dbus.Int64(secs * 1000000),
                  "xesam:title": title,
                  "xesam:artist": dbus.Array(artists, signature="s")}
            if album:
                md["xesam:album"] = album
            return dbus.Dictionary(md, signature="sv")

        def player_props(self):
            return {"PlaybackStatus": self.status,
                    "Metadata": self.metadata(),
                    "Position": dbus.Int64(self.position()),
                    "Rate": 1.0, "Volume": 1.0,
                    "CanGoNext": True, "CanGoPrevious": self.can_prev,
                    "CanPlay": True, "CanPause": True, "CanSeek": True,
                    "CanControl": True}

        def root_props(self):
            return {"Identity": args.identity, "CanRaise": True,
                    "CanQuit": False, "HasTrackList": False}

        def changed(self, props):
            # like most players: the new values, and Position left out
            self.PropertiesChanged(PLAYER, props, [])

        # --- org.freedesktop.DBus.Properties ---
        @dbus.service.method(PROPS, in_signature="s",
                             out_signature="a{sv}")
        def GetAll(self, iface):
            return self.root_props() if iface == ROOT else \
                self.player_props()

        @dbus.service.method(PROPS, in_signature="ss", out_signature="v")
        def Get(self, iface, prop):
            return self.GetAll(iface)[prop]

        @dbus.service.signal(PROPS, signature="sa{sv}as")
        def PropertiesChanged(self, iface, changed, invalidated):
            pass

        # --- org.mpris.MediaPlayer2 ---
        @dbus.service.method(ROOT)
        def Raise(self):
            log("Raise")

        # --- org.mpris.MediaPlayer2.Player ---
        def set_status(self, status):
            self.pin()
            self.status = status
            self.changed({"PlaybackStatus": status})

        @dbus.service.method(PLAYER)
        def PlayPause(self):
            log("PlayPause")
            self.set_status("Paused" if self.status == "Playing"
                            else "Playing")

        @dbus.service.method(PLAYER)
        def Play(self):
            log("Play")
            self.set_status("Playing")

        @dbus.service.method(PLAYER)
        def Pause(self):
            log("Pause")
            self.set_status("Paused")

        @dbus.service.method(PLAYER)
        def Stop(self):
            log("Stop")
            self.pos, self.at = 0, now()
            self.set_status("Stopped")

        def skip(self, delta):
            self.track = (self.track + delta) % len(TRACKS)
            self.pos, self.at = 0, now()
            self.changed({"Metadata": self.metadata()})

        @dbus.service.method(PLAYER)
        def Next(self):
            log("Next")
            self.skip(1)

        @dbus.service.method(PLAYER)
        def Previous(self):
            log("Previous")
            self.skip(-1)

        @dbus.service.signal(PLAYER, signature="x")
        def Seeked(self, pos):
            pass

    p = Player()
    # the name last: whoever sees it can call the object right away
    bus_name = dbus.service.BusName(f"{ROOT}.{args.name}", bus)  # noqa: F841

    def seek():
        p.pin()
        p.pos = min(p.pos + 30000000, TRACKS[p.track][3] * 1000000)
        log("seek", p.pos // 1000000)
        p.Seeked(dbus.Int64(p.pos))
        return True

    def toggle_prev():
        p.can_prev = not p.can_prev
        log("CanGoPrevious", p.can_prev)
        p.changed({"CanGoPrevious": p.can_prev})
        return True

    signal_add(GLib.PRIORITY_DEFAULT, signal.SIGUSR1, seek)
    signal_add(GLib.PRIORITY_DEFAULT, signal.SIGUSR2, toggle_prev)
    log("playing as", f"{ROOT}.{args.name}")
    GLib.MainLoop().run()


if __name__ == "__main__":
    main()
