# ctui-wm manual

ctui-wm replaces plasmashell with **zones**: rectangles on each monitor,
each one a kitty layer-shell surface running a small ctui program. Zones
hold widgets (clock, window list, notifications, volume, ...), a terminal
multiplexer made of real kitty windows, or art. A supervisor process starts
the zones, restarts them when they crash, and provides the desktop services
plasmashell used to: notifications, the system tray, the OSD, the clipboard
history, the launcher.

You're reading this with `ctui-wm docs`. Open it from the launcher (Meta,
type `manual`, Enter). It opens in a new tab of the terminal zone, and you
can keep your config open in the tab next to it.

## Pages

- [Getting started](getting-started.md): install, first config, reload,
  where the logs are.
- [Switching from plasmashell](cutover.md): turning plasmashell off and
  ctui-wm on, the keys that carry over, and going back.
- [The login screen](login.md): greetd + tuigreet instead of
  plasmalogin, and going back.
- [The config file](config.md): screens, zones, rects, layers, and every
  top-level section.
- [Widgets](widgets.md): every widget and its options.
- [Services](services.md): notifications, tray, OSD, clipboard, devices,
  windows, media, and what each needs.
- [The terminal zone](terminal.md): the multiplexer, its tab strips and
  keys, `ctui-wm ctl`.
- [The launcher](launcher.md): the Meta popup, completion, pinned apps.
- [ctui-files](files.md): the file manager: keys, the preview, places,
  how files open.
- [ctui-vms](vms.md): virtual machines: their state and load, actions,
  snapshots, editing their XML, new machines, networks and storage,
  viewers.
- [ctui-top](top.md): a resource monitor: CPU, memory, disks and the
  network as Task Manager's graphs, the processes as a table to sort and
  filter.
- [ctui-term](term.md): a terminal of our own on libghostty-vt, in a
  window drawn by the desktop's host: selection, the clipboard, find.
- [ctui-dial](dial.md): what a blank terminal tab opens onto: pinned
  folders, apps and commands, recent folders, then your shell.
- [ctui-git](git.md): git repos: their state, a repo's log as a graph,
  a commit's files and patch; GitHub's repos searched.
- [ctui-audio](audio.md): a small audio recorder/editor: record from a
  mic or what's playing, or open a sound file; a waveform coloured by its
  sound, zoom, select, play, save as WAV or FLAC.
- [ctui-photo](photo.md): a photo editor in Photoshop 5's window:
  filters and adjustments with previews, selections, painting, Camera
  Raw for RAW files and as a filter (with ctui-rs).
- [ctui-mail](mail.md): mail with Thunderbird's accounts: folders and
  messages read (HTML as text, nothing remote loaded), attachments saved
  or opened, and a tray watcher announcing new mail.
- [ctui-feeds](feeds.md): RSS, Atom and JSON Feed subscriptions: folders,
  unread and starred items, the linked page fetched, OPML in and out.
- [ctui-qobuz](qobuz.md): your Qobuz purchases fetched into a music
  folder (purchases only, your own keys; a command line, no screen).
- [ctui-remote](remote.md): the phone as a remote: an HTTPS server
  only your devices get into (a client certificate each), pages run as
  PHP under you.
- [Control nodes](nodes.md): ctui-nodefs, the apps' functions and
  parameters as files under `$XDG_RUNTIME_DIR/nodes` (typed values,
  `echo` and `cat`, batches, events; a study for µOS).
- [ctui-web](web.md): web pages in reader mode (`ctui-web URL`), the launcher's site searches (`gh ctui`, `? query`)
  added from a site's page, imported from Zen/Firefox, checked.
- [ctui-settings](settings.md): settings: keyboard, pointer and
  touchpad, idle and lock, written into the config in place.
- [Command line](cli.md): every `ctui-wm` subcommand.
- [Other compositors](compositors.md): sway, labwc and other wlroots
  compositors: what works, starting ctui-wm, binding its keys; without
  systemd (Alpine) and without a GPU.
- [Troubleshooting](troubleshooting.md): when something doesn't show up.
- [Resource usage](resources.md): memory and CPU next to Plasma, and
  where ctui-wm's own go; as a lean VM host.

## Quick reference

| Do this | How |
|---|---|
| Edit the config | `~/.config/ctui-wm/config.json` |
| Check it before applying | `ctui-wm check` |
| Apply it | `systemctl --user reload ctui-wm` |
| Read a page directly | `ctui-wm docs widgets` |
| Open the launcher | Meta (or Alt+F1) |
| Clipboard history | Meta+V |
| New terminal tab | ctrl+shift+t in the terminal zone |
| Back to plasmashell | `ctui-wm-session plasma` |
| Logs | `journalctl --user -u ctui-wm`, `~/.local/state/ctui-wm/*/ctui.log` |

A fully commented example config is next to this manual:
`config.example.json` (`ctui-wm docs --path` prints the directory).
