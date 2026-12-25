# ctui-wm

A desktop shell for Wayland, drawn in text cells. ctui-wm puts
**zones** on your monitors: rectangles holding widgets (clocks, the window
list, notifications, volume, network, media, a resource graph, ...), a
terminal multiplexer, or art. It runs the services a desktop shell
provides: notifications, the system tray, the OSD, the clipboard history,
the launcher, the lock screen, and the NetworkManager / bluez / polkit
prompts. Under [river](https://codeberg.org/river/river) it is the window
manager too. Around it is a set of terminal apps (files, mail, feeds, git,
VMs, a resource monitor, a photo editor, a terminal, ...) that share
its look and its config.

It is built on [ctui](https://github.com/neurosysgg/ctui), a C TUI
library, and is written in C11 with no toolkit underneath. The zones are
layer-shell surfaces, drawn either by `ctui-host` (one process, Vulkan)
or by kitty.

![ctui-wm under river: the bar, a widget column with notifications, ctui-files and ctui-git in two zones](docs/img/desktop.png)

*Made headless from made-up data by [`tools/readme_shot.sh`](tools/readme_shot.sh).*

## Status

This is a personal project, used every day by its author as their whole
desktop: river with ctui-wm as the window manager, on Arch. It works on
KWin, sway and labwc too ([docs/compositors.md](docs/compositors.md)).
It builds and runs on musl (Alpine) as well as glibc. There are no
releases yet: `main` is what runs. Expect sharp edges, a config that is
still growing, and docs written for someone who already lives in it.

## What it needs

To run:

- Linux and a Wayland compositor with `wlr-layer-shell`: river 0.4 or
  later, sway, labwc, KWin and the other wlroots ones. GNOME's mutter has
  no layer-shell.
- A Vulkan device for `ctui-host`, which draws the zones by default.
  Without one, set `"renderer": "kitty"` and kitty draws them.
- [kitty](https://sw.kovidgoyal.net/kitty/) for terminal zones and kitty
  zones.
- systemd's sd-bus, or [basu](https://sr.ht/~emersion/basu/) without
  systemd (`make BUS=basu`). PipeWire, NetworkManager, bluez, UPower and
  UDisks2 are each optional: the widget that follows one needs it.

To build on Arch (the list [`tools/cleanroom/Dockerfile`](tools/cleanroom/Dockerfile)
checks; other distributions need the same libraries' `-dev` packages):

```sh
sudo pacman -S --needed base-devel git wayland wayland-protocols freetype2 \
  fontconfig harfbuzz libxkbcommon pam pipewire libsndfile libvirt libxml2 \
  libarchive mbedtls zlib nss sqlite libpng libjpeg-turbo libwebp giflib \
  librsvg fuse3 vulkan-icd-loader vulkan-headers shaderc tinyxxd
# for `make test`: dbus python python-dbus python-gobject zsh ttf-dejavu
```

Optional, each leaving one piece out when missing:

- libghostty-vt for `ctui-term`, built with Zig ([docs/term.md](docs/term.md)).
- `ctui-rs`, Rust crates behind a C ABI (not published yet), for Camera
  Raw in ctui-photo.
- At run time: `pactl`, `rsvg-convert` (SVG icons), `magick`, `zsh`
  (launcher completion), `ddcutil` (monitor brightness)
  ([docs/getting-started.md](docs/getting-started.md)).

## Build and try

```sh
git clone --recursive https://github.com/neurosysgg/ctui-wm
cd ctui-wm
make -j"$(nproc)"
make test
./ctui-wm check -c config.example.json   # validate, print each zone's command
./ctui-wm zone -c config.example.json DP-1/widgets   # one zone, in this terminal
make install                             # ~/.local; your config is never touched
```

`tools/cleanroom/run` does all of this in a fresh Arch container, cloning
HEAD and fetching the submodules from GitHub. `make install` puts
`ctui-wm`, the apps (`ctui-*`) and `ctui-wm-session` in `~/.local/bin`,
the plugins in `~/.local/lib/ctui-wm`, the manual in
`~/.local/share/doc/ctui-wm`, and a systemd user unit in
`~/.config/systemd/user/`. `sudo make install-pam` adds the lock screen's
PAM service, and `make install-autostart` starts the mail and feeds
watchers with every session.

Run only one supervisor per session: a second one takes over the first
one's sockets. To try it beside your current desktop, nest a compositor
first ([docs/compositors.md](docs/compositors.md)). Then go on with
[Getting started](docs/getting-started.md), which covers a first config,
reloading and the logs.

## The apps

| App | What |
|---|---|
| [ctui-files](docs/files.md) | a file manager: preview, places, rich search, archives |
| [ctui-term](docs/term.md) | a terminal on libghostty-vt, in a window ctui-host draws |
| [ctui-dial](docs/dial.md) | what a blank terminal tab opens onto: pinned and recent folders, apps |
| [ctui-top](docs/top.md) | a resource monitor: CPU, memory, disks, network, processes |
| [ctui-vms](docs/vms.md) | libvirt machines: state, actions, snapshots, XML, networks |
| [ctui-git](docs/git.md) | git repos: state, the log as a graph, a commit's patch |
| [ctui-mail](docs/mail.md) | mail with Thunderbird's accounts, and a tray watcher |
| [ctui-feeds](docs/feeds.md) | RSS, Atom and JSON Feed, OPML in and out |
| [ctui-web](docs/web.md) | web pages in reader mode, the launcher's site searches |
| [ctui-audio](docs/audio.md) | a small recorder and editor: waveform, select, save |
| [ctui-photo](docs/photo.md) | a photo editor in the late-90s style: filters, selections, RAW with ctui-rs |
| [ctui-settings](docs/settings.md) | keyboard, pointer, idle and lock, written into the config |
| [ctui-remote](docs/remote.md) | the phone as a remote: HTTPS with a client certificate per device |
| [ctui-nodefs](docs/nodes.md) | the apps' functions and parameters as files (FUSE) |
| [ctui-qobuz](docs/qobuz.md) | your Qobuz purchases into a music folder (purchases only) |
| `ctui-host` | draws the zones, popups and app windows as layer surfaces (Vulkan) |

## Documentation

The manual is in [`docs/`](docs/index.md): getting started, the config
file, every widget and service, the terminal zone, the launcher, the apps
and the command line. Read it in a terminal with `ctui-wm docs [PAGE]`,
or from the launcher as "ctui-wm manual".
[`config.example.json`](config.example.json) is a fully commented
example config.

## How it's made

ctui-wm is written with [Claude Code](https://claude.com/claude-code):
the commits are co-authored, and the repo keeps its working record.
[`CLAUDE.md`](CLAUDE.md) holds the rules every change follows.
[`NAMES.md`](NAMES.md) says in plain words what the code's short names are.
[`PLAN.md`](PLAN.md) is what's open, and [`HISTORY.md`](HISTORY.md) is
every phase and session, with the facts and measurements gathered on the
way. [`notes/`](notes/) holds the studies behind larger pieces. The
studies are the author's working notes: some describe things never built,
or built differently since.

Every change goes through the same gate:

```sh
make check                               # ASan+UBSan and TSan suites, the -O2 build and tests, lint
make test T=zone                         # only the suites named like that
make lint                                # clang warnings + analyzer, clang-tidy, cppcheck, include layering, format
make musl-check                          # the tree on musl (Alpine) in a rootless root
tools/fuzz.py --time 60                  # libFuzzer on the parsers
tools/screens.py [--rev REV] [APP...]    # the apps' screens, REV's against the checkout's
make COV=1 coverage                      # what the suites run, per module
```

Related projects: [ctui](https://github.com/neurosysgg/ctui) (the TUI
library), [c-µdsp](https://github.com/neurosysgg/c-udsp) (the
visualizer's DSP), [c-serve](https://github.com/neurosysgg/c-serve)
(HTTP and TLS), [c-markup](https://github.com/neurosysgg/c-markup) (HTML,
CSS and markdown laid out), [phpanta](https://github.com/neurosysgg/phpanta)
(ctui-remote's pages), and [ctui-daw](https://github.com/neurosysgg/ctui-daw),
a DAW on the same stack that runs in ctui-host's windows.

## Layout

`src/` holds `main.c` (the CLI) and a few top-level pieces (`mux.c`,
`layout.c`, `shot.c`, `docs.c`) at its top, the rest grouped by what it
is:

- `src/base/`: what everything stands on: JSON (+ the in-place editor),
  the config model, the hub socket and its client, kitty remote
  control, sd-bus glue, the plugin loader, starting processes
  (`spawn.c`), `libc.h` (glibc/musl)
- `src/zone/`: the zone process (`zone.c`), building its widget tree
  (`build.c`: the registry, popup openers, plugin widgets;
  `builders.c`: the built-in widgets), the overlays (`overlay.c`)
- `src/super/`: the supervisor (`super.c` + one `super_*.c` per service)
- `src/services/`: what the supervisor follows or serves (UPower,
  NetworkManager, bluez, UDisks2, MPRIS, audio, notifications, tray,
  clipboard, OSD, idle, the plasmashell stand-in)
- `src/agents/`: the NM / bluez / polkit agents and their prompt queue
- `src/compositor/`: the compositor seam (outputs, window list with its
  KWin / wlroots / sway backends, the Wayland clipboard)
- `src/launcher/`: the launcher's completion, zsh capture, `ctui-wm run`
- `src/sys/`: the machine's numbers from `/proc` and `/sys` (CPU, memory,
  disks, network, processes, GPUs; histories): ctui-top's and the
  `sysmon` widget's
- `src/xdg/`: freedesktop specs (desktop entries, icon themes, MIME)
- `src/widgets/`: ctui widgets only ctui-wm needs; `runtime.h` is what
  any widget (a plugin's too) may use from the process it runs in
- `src/app/`: the built-in apps' shell (only they link it)
- `src/webview/`: the web view every app showing HTML draws pages
  through (`webview.h`; on the shell, markup and web; only the apps link
  it)
- `src/markup/`: the scrolling view (`view.c`) that draws c-markup's
  lines into cells, and the hook that puts c-markup's log lines into
  ctui's. The library itself -- markdown and HTML for the terminal: one
  document model, a front end for each, the element tree, CSS and its
  cascade, reader mode, the layout -- is the `c-markup/` submodule
  (`"markup/X.h"` from its root; the apps link it, the zones don't)
- `apps/NAME/` -> `ctui-NAME`: `apps/NAME/*.c` is the logic (the tests
  link it), `apps/NAME/ui/` the screen (only the app links it; private
  state behind `ui/NAME_internal.h`)
- `plugins/NAME/` -> `plugins/NAME.so` (`plugin.c`: its vtable)

`tools/deps.py` (part of `make lint`) checks the include graph against
this layering: which directory may include which, no cycles, no header
shadowing one of ctui's.

Sources include each other by path under `src/` (`"services/notify.h"`).

- `src/main.c`: CLI (`ctui-wm` / `check` / `zone` / `popup` / `ctl` /
  `clipboard` / `launcher` / `docs`, ...)
- `src/services/plasma.c`: standing in for plasmashell while it's stopped (its bus
  name, `/PlasmaShell`, its Meta / Alt+F1 / Meta+V shortcuts)
- `src/docs.c`: `ctui-wm docs`; `docs/`: the manual
- `src/super/super.c`: the supervisor's main loop and hub dispatch; the rest
  of it is split by service behind the private `src/super/super_internal.h`:
  `super_zones.c` (planning the zones, `kitten panel` argv, the shared
  kitty and its os-panel zones), `super_spawn.c` (spawn/restart with
  backoff, stop/start all), `super_reload.c` (zone signatures, reload,
  re-exec handoff),
  `super_overlay.c` (popups in a zone's kitty), `super_notify.c`
  (notifications, OSD), `super_tray.c` (tray, its menus, icon cache),
  `super_services.c` (KWin, MPRIS, volume, network, battery,
  bluetooth), `super_devices.c`, `super_clip.c`, `super_launcher.c`,
  `super_agents.c` (the agents, their prompt popup)
- `src/base/kittyctl.c`: kitty remote-control client (the wire protocol, in C)
- `src/mux.c`: the terminal multiplexer's model (from kitty's `ls`) and
  actions; `src/widgets/tabstrip.c` is its tab strip
- `src/base/bus.c`: sd-bus glue for the supervisor's poll loop; `src/base/bus.h`
  is where sd-bus comes from (libsystemd, or basu with `make BUS=basu`)
- `src/services/notify.c`: the notification store and its DBus server;
  `src/widgets/notelist.c` shows it (history widget and popup)
- `src/compositor/windows.c`: the window list's store and its backend seam;
  `src/compositor/kwin.c` is the KWin backend (the script, its DBus object),
  `src/compositor/wltop.c` the wlroots one (`wlr-foreign-toplevel-management`,
  vendored in `protocols/`), `src/compositor/sway.c` places windows over sway's IPC;
  `src/widgets/winlist.c` shows it
- `src/services/media.c`: the MPRIS client (players, their properties and
  signals); `src/widgets/mediaview.c` shows it
- `src/services/network.c`: the NetworkManager client (devices, access points,
  connections, commands); `src/widgets/netview.c` shows it
- `src/agents/prompt.c`: the agents' questions (queue, answers);
  `src/widgets/promptview.c`: the prompt popup; `src/agents/nmagent.c`:
  NetworkManager's secret agent; `src/agents/btagent.c`: bluez's pairing agent;
  `src/agents/pkagent.c`: polkit's authentication agent
- `src/services/battery.c`: the UPower and power-profiles-daemon client, the
  sleep block (kept across restarts in `block.json`);
  `src/widgets/batview.c` shows it
- `src/services/idle.c`: idle handling off KDE (ext-idle-notify, monitors off via
  wlr-output-power-management, logind: suspend, lock before sleep,
  lock-session); `contrib/ctui-wm-start` + `ctui-wm-session.target`
  start a session on a wlroots compositor
- `src/base/plugin.c`: loads plugins (`plugins/NAME.so`, installed in
  `~/.local/lib/ctui-wm/`) with dlopen: a vtable per plugin, a NULL slot
  = not implemented, so their libraries stay out of every other process.
  A plugin may use others (its `uses` slot: names, required or optional):
  they're loaded first and handed over through `bind` before its `init`
- `plugins/lock/`: the lock screen plugin (`ctui-wm lock`): `lock.c`
  (ext-session-lock, a surface per output, xkbcommon keys), `lockview.c`
  draws it, `raster.c` turns its cells into pixels (freetype + fontconfig,
  the widget kitty's colours), `lockauth.c` checks the password with PAM
  in a child, `plugin.c` its vtable; `contrib/pam.d/ctui-wm-lock`
- `plugins/viz/`: the visualizer plugin (`"widget": "viz"`, the widget
  slot): `pwcap.c` (PipeWire on the zone's own loop: the default sink
  from the metadata, a passive capture only while the node runs),
  `vizview.c` (the frames with c-µdsp: FFT bands, the triggered scope,
  RMS/peak, attack/release and peak hold; kitty pixels or text), `viz.c`
  its settings, `plugin.c` its vtable. A widget name no built-in has is
  looked up as a plugin (`src/zone/build.c`), and such a zone negotiates kitty
  graphics
- `plugins/pix/`: pictures through Rust (built only with ctui-rs, the
  `../ctui-rs` checkout, `make CTUI_RS_DIR=...`; notes/rust-bridge.md):
  `plugin.c` is the vtable over `libctuirs_pix.a` (lightcraft's codecs,
  RAW previews, EXIF). ctui-web decodes what plugins/img doesn't know with
  it (TIFF, PSD, JPEG XL, RAW); ctui-files makes its picture thumbnails
  with it (`ctui-files --thumb`, in a child) and shows a photo's camera
  line
- `plugins/meta/`: what a file says about itself, for ctui-files' search,
  columns and preview (the `meta` slot; notes/files-search.md f2, f3): our
  own readers, no codec libraries (zlib only) -- `id3.c` (ID3v2.2-2.4,
  ID3v1, MPEG frames and Xing/VBRI), `vorbis.c` (Vorbis comments, FLAC's
  blocks, Ogg's header packets), `mp4.c` (the sound and video tracks,
  ilst, covr, fragments), `mkv.c` (Matroska / WebM), `riff.c` (WAV,
  AIFF, AVI), `asf.c` (WMA, WMV), `ape.c` (APEv2, Monkey's Audio,
  WavPack), `image.c` (a picture's size; its EXIF through pix, which it
  `uses`), `markdown.c` (front matter), `pdf.c`, `font.c` (sfnt, WOFF),
  `office.c` (OOXML, OpenDocument, EPUB), `torrent.c`, `meta.c` the
  fields and the record.
  Fuzzed (tools/fuzz/meta.c); `tools/meta_sweep.py` checks it against
  ffprobe on real libraries. ctui-files keeps what it read in a cache
  (`apps/files/metacache.c`, over ctui's `json/record.h`; fuzzed by
  tools/fuzz/jsonrec.c)
- `plugins/photo/`: ctui-photo's engine through Rust (with ctui-rs, like
  pix): `plugin.c` is the vtable over `libctuirs_photo.a` (lightcraft's
  develop and codecs, photocraft's filters, adjustments, selections and
  painting); `apps/photo/` the editor (docs/photo.md): `photo*.c` its
  logic (the document and its history, the view and its pyramid,
  selections, the catalog, the menus, the tool icons), `ui/` the screen
  (two kitty images under the text: the chrome painted in the look, the
  picture)
- `apps/top/`: ctui-top ("ctop", notes/ctop.md), a resource monitor:
  `collect.h` the collectors over /proc and /sys (`cpu.c` cores, clocks,
  the CPU's hwmon chip, load and pressure; `collect.c` memory, zram, the
  network; `disk.c` mounts, space, diskstats; `procs.c` the processes,
  status and cmdline once per pid + start time), all under a root the
  tests point at a scratch tree; `hist.c` the histories and the
  network's scale, `arrange.c` the boxes' places, `plist.c` the process
  rows (filter, sort, the tree and its folds, the cursor on its pid),
  `act.c` signals and priorities (pid + start time through a pidfd),
  `procinfo.c` the Properties' details, `gpu.c` the GPUs (NVML
  dlopen'd through a table of its calls, amdgpu's sysfs); `ui/` the
  screen (docs/top.md)
- `apps/term/`: ctui-term (notes/terminal.md), a terminal on
  libghostty-vt (optional, `GHOSTTY_VT_DIR`): `vt.c` libghostty's screen
  as ctui cells, the keys, mouse, selection, paste and search through
  its encoders, `pty.c` the program on a pty, `ui/` the screen and its
  own keys (docs/term.md)
- `src/services/bluetooth.c`: the bluez client; `src/widgets/btview.c` shows it
- `src/services/devices.c`: the UDisks2 client (drives, filesystems, mount,
  unmount, safely remove, the plug-in note's text); `src/widgets/devview.c`
  shows it
- `src/services/clipboard.c`: the clipboard history (store, save file, klipper's
  DBus interface); `src/compositor/wlclip.c` follows and sets the clipboard
  (ext-data-control-v1, glue generated into `gen/` by `wayland-scanner`);
  `src/widgets/clipview.c` shows it (widget and popup)
- `src/widgets/art.c`: the `art` widget (text art parser, image
  conversion)
- `src/xdg/apps.c`: the desktop-entry index and Exec parsing; `src/xdg/mime.c`:
  `ctui-wm open` (a file's type and default app, xdg-open's job);
  `src/launcher/launcher.c`: completion, Tab/Enter and the launch history;
  `src/launcher/zcomp.c`: zsh's completion captured on a pty (Tier 2);
  `src/launcher/run.c`: `ctui-wm run`, the wrapper that gives a launch its own
  systemd scope and tells about failed launches;
  `src/widgets/launchview.c`: the launcher popup
- `src/xdg/icons.c`: icon lookup and the PNG cache (supervisor);
  ctui's `look/icon.c` puts them in cells (zones), `src/widgets/lookicons.c`
  sets the look there (ctui's `look/`: the drawn controls, moved to ctui
  in session 154)
- `src/base/hub.c`, `src/base/hubconn.c`: the supervisor's state socket (one JSON
  object per line) and the zone-side client that feeds widgets from it
- `apps/remote/` -> `ctui-remote`: the phone's way in (docs/remote.md,
  server_remote_control.md): mutual TLS on c-serve's server side
  (`c-serve/src/`: `listen.c`, `httpd.c`, `tls.c`), a pinned device or no HTTP at all,
  then a static file (c-serve's `static.c`: phpanta's `.htaccess` as code) or
  the front controller as CGI under the user (c-serve's `cgi.c`), its reply
  streamed; `remote_serve.c` is the pinning and what PHP is told of the device; `src/super/super_remote.c` runs it for the config's
  `"remote"`; `tools/certs` makes the CA, the server's certificate and a
  device's `.p12`
- `apps/nodefs/` -> `ctui-nodefs`: the control nodes' files over FUSE
  (docs/nodes.md, notes/nodes.md): `nodefs_tree.c` the tree and its
  attributes, `nodefs_owner.c` the apps' sockets (ctui's `node/` on the
  other end) and the writes waiting for them, `nodefs_files.c` reads,
  writes, batches, poll and the events files, `ui/main.c` libfuse3's
  low-level glue and the poll loop; libfuse3 optional (without it the app
  and its suites are left out)
- `remote/`: the pages ctui-remote runs (PHP: phpanta as a submodule,
  `remote/README.md`): the hub spoken from PHP, `Desktop.php` the
  allowlist, PHPUnit against a fake hub (`cd remote && vendor/bin/phpunit`)
- `tests/`: `make test`
- `tools/memprobe.py`: memory/CPU snapshot of a running ctui-wm, and a
  scaling benchmark (zones, tabs, scrollback, widgets) that starts its own
  supervisor on DP-1
- `src/base/config.c`: config model; the JSONC parser is ctui's
  `json/json.c`
- `src/compositor/outputs.c`: output sizes from the compositor
- `contrib/ctui-wm.service`: systemd user unit; `contrib/ctui-wm-session`:
  the plasmashell/ctui-wm switch; `contrib/ctui-wm-docs.desktop`: the
  manual's launcher entry

## License

MIT, see [`LICENSE`](LICENSE). Vendored and third-party code, and its
licences, is listed in [docs/third-party.md](docs/third-party.md).
