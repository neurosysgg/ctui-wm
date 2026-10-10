#!/usr/bin/env python3
"""A fake `pactl` for testing ctui-wm's volume service
(src/services/volume.c) without touching the real PipeWire.

Run it as `pactl`: a symlink named pactl to this file, in a directory
first on PATH (tests/volume_test.c makes one). Its state is a JSON file,
$PACTL_FAKE_STATE (made with two sinks, a source and its monitor, two
streams when missing); every set-* run changes it, appends the event
`pactl subscribe` would print to STATE.events, and is written down in
STATE.log. `subscribe` prints what's in STATE.events and follows it.

  pactl -f json info | list sinks|sources|sink-inputs
  pactl set-sink-volume|set-source-volume|set-sink-input-volume ID V...
        (V: N% or pulse units, one, or one per channel)
  pactl set-sink-mute|set-source-mute|set-sink-input-mute ID 0|1|toggle
  pactl set-default-sink|set-default-source ID-or-NAME
  pactl subscribe

Needs nothing but Python.
"""
import json
import os
import sys
import time

NORM = 65536
STATE = os.environ.get("PACTL_FAKE_STATE", "")


def device(index, name, desc, vol, mute=False, cls="sound"):
    return {"index": index, "name": name, "description": desc, "mute": mute,
            "volume": {"front-left": {"value": vol},
                       "front-right": {"value": vol}},
            "properties": {"device.class": cls}}


def initial():
    return {
        "default_sink_name": "alsa_output.speakers",
        "default_source_name": "alsa_input.mic",
        "sinks": [device(40, "alsa_output.speakers", "Speakers", 32768),
                  device(41, "alsa_output.headset", "Headset", NORM)],
        "sources": [device(42, "alsa_output.speakers.monitor",
                           "Monitor of Speakers", NORM, cls="monitor"),
                    device(43, "alsa_input.mic", "Microphone", 19661)],
        "sink-inputs": [
            {"index": 50, "client": "7", "sink": 40, "mute": False,
             "volume": {"front-left": {"value": NORM},
                        "front-right": {"value": NORM}},
             "properties": {"application.name": "Player",
                            "media.name": "song.flac"}}],
    }


def load():
    try:
        with open(STATE) as f:
            return json.load(f)
    except FileNotFoundError:
        return initial()


def save(state, event):
    tmp = STATE + ".tmp"
    with open(tmp, "w") as f:
        json.dump(state, f)
    os.replace(tmp, STATE)
    with open(STATE + ".events", "a") as f:
        f.write(event + "\n")


def find(state, kind, ident):
    for d in state[kind]:
        if str(d["index"]) == ident or d.get("name") == ident:
            return d
    sys.exit(f"Failed to get {kind} information: No such entity")


def units(value, old):
    if value.endswith("%"):
        return round(float(value[:-1]) * NORM / 100)
    return int(value) if value.isdigit() else old


def main():
    if not STATE:
        sys.exit("pactl_fake: no PACTL_FAKE_STATE")
    args = sys.argv[1:]
    if args[:2] == ["-f", "json"]:
        args = args[2:]
    with open(STATE + ".log", "a") as f:
        f.write(" ".join(sys.argv[1:]) + "\n")
    state = load()
    if not os.path.exists(STATE):
        save(state, "Event 'new' on server")
    verb = args[0] if args else ""
    # like pactl's: no newline after the JSON
    if verb == "info":
        sys.stdout.write(json.dumps({"server_name": "PulseAudio (on PipeWire, fake)",
                          "default_sink_name": state["default_sink_name"],
                          "default_source_name":
                              state["default_source_name"]}))
    elif verb == "list":
        sys.stdout.write(json.dumps(state[args[1]]))
    elif verb == "subscribe":
        seen = 0
        while True:
            with open(STATE + ".events") as f:
                lines = f.readlines()
            for line in lines[seen:]:
                print(line, end="", flush=True)
            seen = len(lines)
            time.sleep(0.05)
    elif verb.startswith("set-default-"):
        kind = verb[len("set-default-"):]
        d = find(state, kind + "s", args[1])
        state[f"default_{kind}_name"] = d["name"]
        save(state, "Event 'change' on server")
    elif verb.startswith("set-") and verb.endswith(("-volume", "-mute")):
        kind = verb[4:verb.rindex("-")]
        d = find(state, kind + "s", args[1])
        if verb.endswith("-mute"):
            d["mute"] = (not d["mute"]) if args[2] == "toggle" else \
                args[2] in ("1", "yes", "true")
        else:
            values = args[2:]
            for i, ch in enumerate(d["volume"].values()):
                ch["value"] = units(values[min(i, len(values) - 1)],
                                    ch["value"])
        save(state, f"Event 'change' on {kind} #{d['index']}")
    else:
        sys.exit(f"pactl_fake: can't {' '.join(args)}")


if __name__ == "__main__":
    main()
