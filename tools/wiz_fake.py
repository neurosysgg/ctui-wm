#!/usr/bin/env python3
"""Fake WiZ bulbs for the wiz plugin (plugins/wiz): each bulb answers the
local UDP API (getPilot / setPilot / getSystemConfig) on its own loopback
address, 127.0.0.<2+i>:<port>, and prints every setPilot it gets.

    tools/wiz_fake.py [--count N] [--port 38899]

Config for a test supervisor:
    "lights": {"hosts": ["127.0.0.2", "127.0.0.3"], "discover": []}
(add "port" when not 38899). SIGUSR1 flips the first bulb's power behind
the supervisor's back (as the WiZ app would); SIGUSR2 takes the last one
offline (it stops answering) or back.
"""
import argparse
import json
import selectors
import signal
import socket
import sys

SCENES = {5: "Fireplace", 6: "Cozy"}


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--count", type=int, default=2)
    ap.add_argument("--port", type=int, default=38899)
    a = ap.parse_args()

    sel = selectors.DefaultSelector()
    bulbs = []
    for i in range(a.count):
        host = f"127.0.0.{2 + i}"
        s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        s.bind((host, a.port))
        state = {"mac": f"a8bb50fa{i:04x}", "rssi": -55, "state": i == 0,
                 "sceneId": 0, "temp": 2700, "dimming": 60 + 10 * i}
        bulb = {"host": host, "sock": s, "state": state, "online": True}
        bulbs.append(bulb)
        sel.register(s, selectors.EVENT_READ, bulb)
        print(f"bulb {state['mac']} at {host}:{a.port}", flush=True)

    def flip(*_):
        st = bulbs[0]["state"]
        st["state"] = not st["state"]
        print(f"{bulbs[0]['host']}: switched {'on' if st['state'] else 'off'}"
              " behind our back", flush=True)

    def offline(*_):
        b = bulbs[-1]
        b["online"] = not b["online"]
        print(f"{b['host']}: {'online' if b['online'] else 'offline'}",
              flush=True)

    signal.signal(signal.SIGUSR1, flip)
    signal.signal(signal.SIGUSR2, offline)

    while True:
        for key, _ in sel.select():
            bulb = key.data
            data, peer = bulb["sock"].recvfrom(4096)
            if not bulb["online"]:
                continue
            try:
                msg = json.loads(data)
            except ValueError:
                continue
            st = bulb["state"]
            method = msg.get("method")
            if method == "getPilot":
                reply = {"method": "getPilot", "env": "pro", "result": st}
            elif method == "setPilot":
                p = msg.get("params", {})
                print(f"{bulb['host']}: setPilot {json.dumps(p)}", flush=True)
                for k in ("state", "dimming", "sceneId"):
                    if k in p:
                        st[k] = p[k]
                if "temp" in p:
                    for k in ("r", "g", "b"):
                        st.pop(k, None)
                    st["temp"], st["sceneId"] = p["temp"], 0
                if "r" in p:
                    st.pop("temp", None)
                    st.update(r=p["r"], g=p["g"], b=p["b"], sceneId=0)
                if "sceneId" in p:
                    st.pop("temp", None)
                reply = {"method": "setPilot", "env": "pro",
                         "result": {"success": True}}
            elif method == "getSystemConfig":
                reply = {"method": "getSystemConfig", "env": "pro",
                         "result": {"mac": st["mac"],
                                    "moduleName": "ESP01_SHRGB1C_31"}}
            else:
                continue
            bulb["sock"].sendto(json.dumps(reply).encode(), peer)


if __name__ == "__main__":
    try:
        main()
    except KeyboardInterrupt:
        sys.exit(0)
