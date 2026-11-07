# Control nodes: a synthetic filesystem for µOS, studied on Linux

Session 321 (2026-11-07). Design only, nothing built. It came out of a
web chat's 9P plan for ctui-wm. This session's look at it: ctui-wm's
hub already carries what that plan wanted (state pushed to clients,
commands back, a queue per client), and a 9P mount needs root. The
user's reframing: the point isn't 9P. It's a **study for µOS**: a VFS
of functions and parameters like the one µOS has, run on Linux under
real daily workloads (the WM, later the DAW), so the design gets
tested before µOS's kernel commits to it. The user's calls are under
"Decisions".

## Short answer

**About 5-7 sessions to a tree you use every day, plus the write-up.**
The API goes into ctui as one call that mirrors µOS's
`uos_procfs_publish`, but typed. A small FUSE daemon of our own plays the
part µOS's kernel plays. Apps talk to it over a unix socket, so none of
them links libfuse. ctui-wm publishes its first tree. ctui-daw gets
whatever comes through ctui for free, and explicit support only after
v0.1. The output that matters is the last step: what µOS's kernel needs
for typed nodes, measured instead of guessed.

## What µOS has (read from ~/Projects/µOS, 2026-11-07)

- **Self-published untyped nodes**, `docs/history/procfs-v1.md` (built):
  a process publishes `rel_path` + content under `/proc/<pid>/`
  (`SYS_PROC_PUBLISH`, `kernel/proc.h`'s `PROC_NODE`: a 64-byte name,
  1024 bytes of content, a tree). Writes need its opt-in
  (`SYS_PROC_SET_WRITABLE`). The owner learns of a write through a
  one-bit "dirty" mailbox (`SYS_PROC_CHANGED`, read to acknowledge),
  which `uos_procfs_poll()` (user/libc/uos_procfs.h) checks from its loop
  and turns into the `on_write` callback given at publish time. Nodes are
  never removed or renamed.
- **`/dev/uwm`**, `dev-uwm-v1.md` (built): uwm's tree under a stable
  path, Plan 9 `wctl` style (`window/<i>/x` r+w, `window/new` a "magic"
  write, `taskbar/placement` an enum as text). It's an alias that
  resolves "the process named uwm", which is safe only because there's
  one.
- **µmus's controls**, `umus-procfs-controls-v1.md` (design only):
  deliberately per-process, no `/dev/umus`, because an alias by name
  answers for the wrong instance as soon as there are two. It accepts
  that you have to find the pid first.
- **The typed control node**, `uOS64-filesystem.md` "Plan 9-Inspired
  Synthetic FS / Control Nodes" (vision, "not yet designed in
  detail"): a value + type/range + subscribe semantics. A UI knob and a
  file are the same node, and automation, MIDI learn, scripts and the
  mouse all "write to the node". Typed attributes double as the node's
  schema (`ls`/`stat` = discovery, so no MCP-shaped wrapper per app).
  Resolving a path and committing a value are different latency classes:
  the value's last hop stays on the realtime path. The example is the
  DAW's `/proc/(daw)/channel/2/insert/4/params/low_pass`.
- **ush's typed scripts** (`ush-script-v1.md`) exist because a wrong
  type written into a control file today doesn't fail: it parses as
  zero.

This study designs that missing typed node.

## The shape

### 1. The API: ctui's, mirroring µOS's

A module in ctui (`src/node/`, ctui work under its rules). Roughly:

```c
CTUI_NODE *ctui_node_publish(CTUI_NODES *ns, const char *path,
                             const CTUI_NODE_TYPE *type,
                             CTUI_NODE_FN on_write, void *user);
void ctui_node_set(CTUI_NODE *n, ...);   /* the owner moves the value */
void ctui_node_remove(CTUI_NODE *n);     /* µOS has no removal yet: a finding */
int  ctui_nodes_fd(CTUI_NODES *ns);      /* for the app's poll loop */
void ctui_nodes_dispatch(CTUI_NODES *ns);/* writes -> on_write, on the app's thread */
```

- **Types**: int, float, bool, enum (labels), string, trigger (a write
  is the event, `window/new`'s "magic"), plus units, min/max/default and
  a scale (linear, log, list: what `DAW_PARAM_INFO` already carries).
- **Text in, text out**, one value per file, newline-terminated. A write
  is parsed and range-checked *before* `on_write`. A bad one fails the
  `write(2)` with `EINVAL` and the value doesn't move, which is what
  µOS's "parses as zero" lacks. Whether out of range means clamp or
  refuse is a type flag; which one is the default is decided at n0.
- **Callbacks run on the owner's thread**, from its own poll loop (like
  `uos_procfs_poll`, but woken by an fd, not polled). The node code never
  touches app state on another thread.
- The same calls on µOS later: `sys_proc_publish` plus whatever typed
  form its kernel grows at n6. ctui-wm runs on µOS unmodified, so apps
  only ever see this API.

### 2. The Linux side: a FUSE daemon of our own

`ctui-nodefs` (name open) mounts `$XDG_RUNTIME_DIR/nodes/` through
libfuse3 (installed: fuse3 3.18.3, `fusermount3` setuid, so no root):

```
$XDG_RUNTIME_DIR/nodes/
  <pid>/                 every publishing process, like µOS's /proc/<pid>
    name                 "ctui-wm", "ctui-daw", ...
    osd/text  ...
  by-name/ctui-wm -> ../<pid>   only for single-instance apps (see "Open")
```

- **It plays the kernel's part.** Apps connect to its socket, introduce
  themselves, and send publish/set/remove. It sends writes back. The
  tree, `ls`, `stat` and reads are served from its copy, so a reader
  never waits on the app. Writes go to the owner, and the `write(2)`
  returns once the owner accepted or refused it, so `EINVAL` reaches
  the writer.
- **The schema as xattrs**: `user.type`, `user.range`, `user.unit`,
  `user.labels`, `user.default`. That is µOS's "typed attributes"
  idea on Linux's own mechanism (`getfattr -d`).
- **Changes**: `inotify` won't fire for FUSE contents on its own, so
  change notification is a design question here (below). FUSE offers
  `notify_inval_inode` (caches) and poll(2) on an open file (blocking
  reads). Mounted with `direct_io`, no attribute caching: values are
  never cached.
- **Crash isolation**: the daemon's death drops the mount, not the
  shell. An app whose daemon is gone keeps running and republishes when
  it comes back, as hub clients do.
- **Its protocol is outside input**: a fuzz case in tools/fuzz/, like the
  hub's parsers.

### 3. Questions to measure (the point of the study)

Each answer goes back to µOS:

- **Change notification**: µOS's one-bit mailbox (lossy, cheap) vs a
  queue per reader vs a generation counter per node (readers
  compare). Measure on real traffic: volume drags, the OSD, a DAW knob
  under MIDI.
- **Several writes as one**: a batch file (`ctl` taking several lines,
  applied together) vs a transaction directory. Needed for "move and
  resize" or a preset's 40 parameters.
- **Identity**: stable names vs indices. µOS's `window/<i>` shifts when
  a window closes. µmus's doc found that aliases by name give answers
  for the wrong instance. Which paths survive a restart, a reorder, two
  instances?
- **Scale**: a DAW project has thousands of parameters. Measure publish
  cost, `ls -R` and `find` times, the daemon's memory per node, read and
  write round trips (the write's latency to `on_write`).
- **Latency classes**: the front door (lookup, list, xattrs) stays
  apart from committing values. In the DAW a write lands in
  `daw_control_move` on the UI thread and from there on the existing
  realtime path, so the filesystem never touches the audio thread (the
  µOS doc's split).
- **Removal and lifetime**: µOS nodes are forward-only. Windows,
  notifications and devices come and go. What a removal does to an open
  file (`ENOENT` on the next read? `ESTALE`?).

### 4. Workloads

- **ctui-wm** (the pilot): the supervisor publishes from the state its
  services already hold:
  - `osd/` (show text, volume): triggers
  - `notify/new` (a trigger taking the summary), `notify/<id>/`
  - `volume/<sink>/level`, `mute`
  - `zones/<screen>/<zone>/` (geometry, focused, layout): stable names
    from the config, not indices
  - `launcher/` (open, close, run)

  The hub stays what the widgets talk to. Nodes are a second door onto
  the same state, written through the same command handlers.
- **ctui-daw**: until v0.1, only what comes through ctui for free (the
  user's call): e.g. an app's own name and whatever ctui's appshell
  publishes for any app, if that turns out to be something. After v0.1:
  devices' parameters from `DAW_PARAM_INFO` (`id`, `name`, `unit`,
  min/max/def, `scale`, `labels` map 1:1 onto a node type), written
  through `daw_control_move`, so macros and their mappings follow;
  paths by track and device ids, not indices. Macros, MIDI learn,
  automation and a script are then all "writes to a node".
- Later: the Apex OLED (PLAN.md's step 4, parked) and the macro pad as
  nodes, as their own processes.

## Phases

- **n0, paper** (~1 session): the node type struct, the wire protocol,
  the path rules (names, ids, aliases), the notification candidates,
  batch writes. Settle the open questions below with the user.
- **n1, ctui's module** (~1-2 sessions): `src/node/`, the client side, a
  fake daemon in its tests; PROGRESS.md, docs/core-api.md;
  `tools/compat_mus.sh`.
- **n2, the daemon** (~1-2 sessions): libfuse3 low-level API, the tree,
  xattrs, write round trips, the fuzz case. Tests mount in a scratch dir.
- **n3, ctui-wm's tree** (~1 session): the surfaces above, docs, the
  supervisor starting the daemon (or a user unit).
- **n4, measurements** (~1 session): the questions in 3, numbers in this
  file.
- **n5, ctui-daw** (after v0.1, ~1-2 sessions): parameters as nodes.
- **n6, back to µOS** (~1 session): what its kernel needs (typed
  `PROC_NODE`, removal, the notification shape chosen at n4, batch
  writes), as a design doc in µOS's `docs/history/`.

## Decisions (the user's, session 321)

- **FUSE**, not 9P, for the study. A hand-rolled 9P server would only
  pay off if the trees should be reached over a network, which is a
  non-goal.
- **ctui-daw**: what comes for free goes in, no explicit support until
  after v0.1 (its feature freeze).
- **The general design and shape** (the API in ctui mirroring µOS's,
  the daemon as the kernel's stand-in, the measurements going back to
  µOS): agreed.

## Open (n0)

- The daemon's name and who starts it: the supervisor (one more service)
  or a systemd user unit (apps outside ctui-wm's session too).
- Aliases: a `by-name/` only for apps that declare themselves single
  instance? µmus's argument says never guess.
- Clamp or refuse out of range by default (the DAW clamps today).
- Is the mount a security boundary? Same user only (FUSE's default
  without `allow_other`), so every process of the user can drive the
  desktop, as with hub.sock today.
- Binary values (an OLED frame, a waveform): a node type of their own,
  or never through nodes.
- What's left of the 9P doc's "widget protocol" (widgets drawn on the
  client side over SSH): unrelated to nodes. Parked. If it comes back,
  measure ANSI over SSH first.
