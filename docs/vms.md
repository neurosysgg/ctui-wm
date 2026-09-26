# ctui-vms: virtual machines

`ctui-vms` manages libvirt's virtual machines in the terminal: every
machine as a row with its state and live load, the selected one's
details on the right, and a status line with the keys. It manages only:
a machine's screen opens in a viewer of its own (below). Open it from
the launcher (Meta, type `vms`), or run it in any terminal.

It connects to `qemu:///system` (you need to be in the `libvirt` group),
or the URI given with `-c` or in the config. A connection that goes away
(the daemon restarts) comes back by itself within a few seconds.

The details pane folds away below 96 columns.

## The list

| Column | Shows |
|---|---|
| Name | the machine's name |
| State | running, paused, stopping, shut off, crashed; `starting…` and the like while an action runs |
| CPU | how busy its vCPUs are, all of them together: 100 % = every vCPU flat out |
| Memory | what it has now (the balloon's size), or what it gets when it starts |
| Disk, Net | reads + writes, received + sent, per second; `·` = idle |

The load is read once a second while something runs.

## Keys

| Key | Does |
|---|---|
| ↑ ↓, PgUp PgDn, Home End | move in the list |
| `s` | start (a paused machine: resume) |
| `S` | shut down: asks the guest to stop (ACPI, like its power button) |
| `r` | reboot (the guest's own) |
| `p` | pause, or resume |
| `F` | force off: like pulling the plug; asks first (Enter = Cancel) |
| `a` | autostart on or off (starts with the host) |
| `v`, Enter | view: open its screen in its viewer (Enter on a machine that's off just says how to start it) |
| `m`, right click | a menu of what fits its state |
| click | select; a click on the selected one views it (or, when it's off, opens the menu) |
| `q`, Ctrl+C | quit |

Every action runs in a helper process with a connection of its own, so a
slow start (a passed-through GPU, say) never freezes the list. A failed
action shows libvirt's message in the status line. Quitting doesn't
stop an action that's still running.

## The details

The selected machine: its title, its state and why (`forced off`,
`crashed`, ...), vCPUs, memory and autostart, the OS (libosinfo's id),
machine type and firmware. While it runs: a CPU graph of the last minute,
memory (and what its process takes on the host), disk and network rates.
Then its disks (target, kind, source), network interfaces (network or
bridge, model, MAC, and the address the guest got from libvirt's DHCP),
display (spice, vnc with its port once running, looking-glass), the
devices passed through to it, its snapshots, and the viewer `v` runs.

## Viewing a machine

`v` runs a viewer, detached (it outlives ctui-vms). Which one:

1. the config's `"vms": {"viewers": {...}}` entry for the machine's
   name, else its `"*"` entry;
2. `looking-glass-client`, for a machine with a looking-glass region
   (a `<shmem name='looking-glass'>` device, or an ivshmem device named
   so on QEMU's command line) when it's installed;
3. `virt-viewer --connect URI --uuid UUID`;
4. `virt-manager --connect URI --show-domain-console NAME`;

the first that applies and is installed. The details pane shows the
command.

## Config

```jsonc
"vms": {
  "uri": "qemu:///system",
  "viewers": {
    "win10": "looking-glass-client -F",
    "*": "virt-viewer --connect {uri} --attach {name}"
  }
}
```

`{name}`, `{uuid}` and `{uri}` become the machine's, quoted for the
shell; the command runs through `sh -c`. See [the config](config.md#vms).

## Options

- `-c URI`, `--connect=URI`: another libvirt URI (`qemu:///session`,
  `qemu+ssh://host/system`, ...); over the config's.
- `--config=PATH`: another ctui-wm config (its `"vms"` and `"apps"`).

The log goes to `~/.local/state/ctui-wm/apps/vms.log`.

## Not yet

Snapshots (list, take, revert, delete), editing a machine's XML in
`$EDITOR`, a form for a new machine (handed to virt-install), networks
and storage pools, a `vms` bar widget. Anything deeper: `virsh` or
virt-manager.
