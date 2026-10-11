#!/usr/bin/env python3
"""A fake `mullvad` CLI for testing ctui-wm's VPN service
(src/services/vpn.c) without touching the real tunnel.

Run it as `mullvad`: a symlink named mullvad to this file, in a directory
first on PATH (tests/vpn_test.c makes one). Its state is a JSON file,
$MULLVAD_FAKE_STATE (made disconnected, the relay constraint "country
ch", when missing). The daemon counts as up while STATE.up exists
(tools/systemd_fake.py --up-file makes and removes it as the unit starts
and stops); while it's down every command fails the way the real CLI does
without its socket. Every run is written down in STATE.log; every state
change appends its status line to STATE.events, which `status -j listen`
prints and follows.

  mullvad status [-j] [listen]
  mullvad connect | disconnect | reconnect
  mullvad relay list | get
  mullvad relay set location CC [CITY [HOST]]

Needs nothing but Python.
"""
import json
import os
import sys
import time

STATE = os.environ.get("MULLVAD_FAKE_STATE", "")

RELAYS = {
    "ch": ("Switzerland", {"zrh": "Zurich"}),
    "ci": ("Côte d'Ivoire", {"abj": "Abidjan"}),
    "se": ("Sweden", {"got": "Gothenburg", "sto": "Stockholm"}),
}
HOME = {"latitude": 52.6, "longitude": 11.8, "ipv4": "192.0.2.7",
        "ipv6": None, "mullvad_exit_ip": False, "hostname": None,
        "city": "Stendal", "country": "Germany", "entry_hostname": None,
        "entry_city": None, "entry_country": None}


def die(msg):
    print(f"Error: {msg}", file=sys.stderr)
    sys.exit(1)


def load():
    try:
        with open(STATE) as f:
            return json.load(f)
    except FileNotFoundError:
        return {"state": "disconnected", "relay": ["ch"]}


def line(state):
    s = state["state"]
    if s == "disconnected":
        details = {"location": HOME, "locked_down": False}
    elif s == "disconnecting":
        details = "nothing"
    else:
        cc = state["relay"][0] if state["relay"][0] != "any" else "se"
        country, cities = RELAYS[cc]
        code = state["relay"][1] if len(state["relay"]) > 1 else \
            next(iter(cities))
        details = {"location": dict(HOME, mullvad_exit_ip=True,
                                    hostname=state["relay"][2]
                                    if len(state["relay"]) > 2
                                    else f"{cc}-{code}-wg-001",
                                    city=cities[code], country=country),
                   "locked_down": False}
    return json.dumps({"state": s, "details": details})


def save(state):
    tmp = STATE + ".tmp"
    with open(tmp, "w") as f:
        json.dump(state, f)
    os.replace(tmp, STATE)
    with open(STATE + ".events", "a") as f:
        f.write(line(state) + "\n")


def up():
    return os.path.exists(STATE + ".up")


def listen():
    seen = 0
    print(line(load()), flush=True)
    if os.path.exists(STATE + ".events"):
        with open(STATE + ".events") as f:
            seen = len(f.readlines())
    while up():
        try:
            with open(STATE + ".events") as f:
                lines = f.readlines()
        except FileNotFoundError:
            lines = []
        for ln in lines[seen:]:
            print(ln, end="", flush=True)
        seen = len(lines)
        time.sleep(0.05)
    die("Management RPC server or client error")


def main():
    if not STATE:
        sys.exit("mullvad_fake: no MULLVAD_FAKE_STATE")
    args = [a for a in sys.argv[1:] if a not in ("-j", "--json")]
    with open(STATE + ".log", "a") as f:
        f.write(" ".join(sys.argv[1:]) + "\n")
    if not up():
        die("Management RPC server or client error")
    state = load()
    verb = args[0] if args else ""
    if args == ["status"]:
        print(line(state))
    elif args == ["status", "listen"]:
        listen()
    elif verb in ("connect", "reconnect"):
        state["state"] = "connecting"
        save(state)
        time.sleep(0.05)
        state["state"] = "connected"
        save(state)
    elif verb == "disconnect":
        if state["state"] != "disconnected":
            state["state"] = "disconnecting"
            save(state)
            time.sleep(0.05)
            state["state"] = "disconnected"
            save(state)
    elif args == ["relay", "list"]:
        for cc, (country, cities) in sorted(RELAYS.items()):
            print(f"{country} ({cc})")
            for code, city in cities.items():
                print(f"\t{city} ({code}) @ 47.00000°N, 8.00000°W")
                print(f"\t\t{cc}-{code}-wg-001 (198.51.100.1, 2001:db8::1)"
                      " - hosted by Example (rented)")
            print()
    elif args == ["relay", "get"]:
        r = state["relay"]
        where = "any" if r[0] == "any" else \
            ("country ", "city ", "hostname ")[len(r) - 1] + " ".join(r)
        print("Generic constraints")
        print(f"    Location:               {where}")
        print("    Provider(s):            any")
        print("WireGuard constraints")
        print("    Multihop entry:         country se")
    elif args[:3] == ["relay", "set", "location"] and len(args) in (4, 5, 6):
        cc = args[3]
        if cc != "any" and (cc not in RELAYS or
                            (len(args) >= 5 and args[4] not in RELAYS[cc][1])
                            or (len(args) == 6 and
                                args[5] != f"{cc}-{args[4]}-wg-001")):
            die("Invalid location argument")
        state["relay"] = args[3:]
        save(state)
        if state["state"] == "connected":
            state["state"] = "connecting"
            save(state)
            state["state"] = "connected"
            save(state)
    else:
        sys.exit(f"mullvad_fake: can't {' '.join(args)}")


if __name__ == "__main__":
    main()
