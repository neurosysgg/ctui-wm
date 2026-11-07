# Control nodes: a synthetic filesystem for µOS, studied on Linux

Session 321 (2026-11-07). Design only, nothing built; n0 (the design
on paper) done in the same session, below. It came out of a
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
- **n0's three calls**: out of range refused by default, the daemon
  started by the supervisor, `by-name/` only for single-instance apps.

## Settled at n0

- The daemon: `ctui-nodefs`, mounting `$XDG_RUNTIME_DIR/nodes/`,
  started by the supervisor (`"nodes": {}`).
- Aliases: `by-name/` only for single-instance apps.
- Out of range: refused (`ERANGE`) unless a node's type says clamp.
- Same user only, as `hub.sock` (no `allow_other`, the peer's uid
  checked).
- Binary values (an OLED frame, a waveform): not nodes. Text only; a
  frame keeps its own path.
- The 9P doc's "widget protocol" (widgets drawn on the client side over
  SSH): unrelated to nodes. Parked. If it comes back, measure ANSI over
  SSH first.

## n0: the design (session 321)

What n1-n3 build. Decided here unless marked as the user's call; facts
checked against libfuse 3.18's `fuse_lowlevel.h`, ctui's `core/io.h` and
the supervisor's hub dispatch (src/super/super.c's `COMMANDS[]`).

### Two directions, kept apart

µOS's nodes only have one: outsiders write, the owner learns through
its dirty bit. Nobody can *watch* an owner's value change. The study
needs both, and they want different shapes:

- **writes to the owner** are commands: each one delivered, in order,
  never merged (a trigger pressed twice is two presses). `write(2)`
  waits for the owner's answer, so a writer can't get ahead of it and the
  queue is bounded by the writers.
- **changes to watchers** are state: latest wins, intermediate values
  may be skipped (a volume drag doesn't need every step). Each watcher
  gets its own view, so nobody consumes anybody else's events.

µOS's dirty bit is the second shape used for the first direction. That
is a finding for n6 as it stands: two quick writes to a µOS node show
up as one.

### The node type

```c
typedef enum {
  CTUI_NODE_INT,     /* int64 */
  CTUI_NODE_FLOAT,   /* double */
  CTUI_NODE_BOOL,
  CTUI_NODE_ENUM,    /* one of labels[] */
  CTUI_NODE_STRING,  /* UTF-8, up to max_len bytes, no NUL */
  CTUI_NODE_TRIGGER, /* a write is the event; its argument a string */
} CTUI_NODE_KIND;

typedef struct {
  CTUI_NODE_KIND kind;
  const char *unit;               /* "dB", "Hz", "%", "px", "" */
  double min, max, def;           /* INT / FLOAT; min > max: no range */
  CTUI_NODE_SCALE scale;          /* LINEAR, LOG: what a knob or dial
                                     maps travel onto (DAW_SCALE's) */
  const char *const *labels;      /* ENUM, NULL-terminated */
  size_t max_len;                 /* STRING / TRIGGER argument; <= 4096 */
  unsigned flags;                 /* CTUI_NODE_WRITABLE, CTUI_NODE_CLAMP */
} CTUI_NODE_TYPE;
```

`DAW_PARAM_INFO` fits as it is (`unit`, `min`/`max`/`def`, `scale`,
`labels`); its `id` becomes part of the path, its `name` the last
component.

### Values as text

One value per file, read with a trailing newline, written with one
newline stripped (so `echo` and `cat` work). The grammar is strict:
anything else fails the `write(2)`.

| kind | reads | writes |
|---|---|---|
| int | `-12` | decimal; `+=N` / `-=N` relative |
| float | shortest text that reads back the same (`0.1`, not `0.10000000000000001`) | decimal, exponent ok, no inf/nan/hex; `+=X` / `-=X` |
| bool | `0` / `1` | `0`, `1`, `toggle` |
| enum | the label | a label; `+=N` / `-=N` steps through them |
| string | the text | the text (newlines inside allowed) |
| trigger | the reply to this open file's last write, else empty | the argument (may be empty) |

- **Relative writes** (`+=3`, `toggle`) are applied by the owner against
  its own value, so a dial or a mute key never reads, adds and writes
  back over a value something else is moving. A plain `-3` stays an
  absolute negative number.
- **Errors**: `EINVAL` bad text or wrong kind, `ERANGE` out of range
  (unless the type has `CTUI_NODE_CLAMP`: then clamped), `EACCES` a
  read-only node (also its mode, 0444), `ENOENT` a node removed while
  open, `EBUSY` / any errno the owner's `on_write` returns, `ETIMEDOUT`
  an owner that didn't answer within 2 s. Out of range is refused by
  default (the user's call, session 321): a script finds out about its
  mistake. DAW knobs will opt into clamping.
- **A trigger's reply** is how a clone file works without Plan 9's open
  semantics: `exec 3<>notify/new; echo 'hi' >&3; read id <&3`. The reply
  belongs to that open file, so two writers never see each other's ids.
- **`stat`**: mode 0644 (writable, triggers) or 0444, `st_size` the
  current text's length, `st_mtime` the last change, so `ls -lt` lists
  what moved last.
- A **read** takes its snapshot at offset 0 and serves later offsets from
  it, so a long string read in pieces is never torn. A read at 0 again
  takes a fresh snapshot.
- `echo 5 > f` opens with `O_TRUNC`, which FUSE sends as a `setattr` of
  size 0: accepted and ignored.

### Watching

- **One node: poll(2)**. A node keeps a generation counter. An open file
  remembers the generation it last read, and poll(2) reports `POLLPRI |
  POLLIN` once the node has moved past it (FUSE's `poll` op +
  `fuse_lowlevel_notify_poll`). That's sysfs's convention
  (`sysfs_notify`), so tools that watch sysfs attributes work unchanged.
  Then `lseek(0)` + read.
- **A tree: `events`**. Every process directory has one, and so does the
  mount's root. Each open file gets its own queue of lines:

  ```
  new PATH            published
  set PATH VALUE      changed (VALUE escaped: \n, \\)
  del PATH            removed (a directory: once, for all under it)
  lost                the queue overflowed: read the tree again
  ```

  A reader that falls 64 KiB behind gets `lost` once and its queue starts
  over (the hub's drop-and-resnapshot, applied to one reader). The root's
  paths start with the pid directory. `cat events` is the 9P doc's event
  stream, with no per-app code.
- n4 measures the three shapes on real traffic: µOS's bit (one per node),
  the generation counter (one per open file), the queue (one per
  reader). n0 builds the counter and the queue. The bit falls out of the
  counter.

### Several writes as one

- **`batch`**, in every process directory: one `write(2)` of lines `PATH
  VALUE` (relative to the directory). The daemon checks every line's
  text against its type. If one fails, nothing is sent, and the error is
  the first bad line's. Otherwise all go to the owner as one message.
- **The owner applies it in two passes**: a node may give an optional
  `on_check` (the app's own refusal: a layout that doesn't fit, a window
  that just closed). The library runs every line's check first and only
  then every `on_write`, in order, without returning to the loop, so a
  batch either applies whole or not at all.
- **The owner's own changes**: `ctui_nodes_begin()` / `_commit()` around
  several sets send them as one message. The daemon is single-threaded
  and applies a message whole, so no reader ever sees half of it. A batch
  written from outside gets the same: the sets its writes cause go out
  together.

### Paths and identity

- **A directory per process**, keyed by pid, like µOS's `/proc/<pid>`.
  The pid comes from the socket's `SO_PEERCRED`, never from what the app
  says, so no process can publish into another's directory. One
  connection per pid: a second is refused.
- **Reserved at a process directory's top**: `name` (what it said in
  its hello), `events`, `batch`. An app can't publish those.
- **`by-name/NAME`**, a symlink to the pid directory, only for an app
  that says it's single-instance (the supervisor). Otherwise there's no
  alias, since an alias that guesses answers for the wrong instance
  (µmus's argument). A second single-instance app of the same name gets
  no alias, and that's logged. (The user's call, session 321.)
- **Components**: 1-63 bytes of `[A-Za-z0-9_.:+@-]`, not starting with
  `.`, depth up to 16, a path up to 255 bytes. µOS's `PROC_NODE` allows
  64-byte names, so the same paths fit there.
- **Collections by the owner's ids, never by position**: `notify/42/`,
  `windows/<the WM's id>/`, `zones/DP-1/main/`, a DAW device by its
  `id`. Where order matters, it's a node of its own (`index`, `z`).
  µOS's `window/<i>/` shifts when a window closes: a finding for n6.
- **Removal**: the node goes from listings at once. An open file's next
  read or write gets `ENOENT`, its poll reports `POLLERR | POLLHUP`. The
  process exiting (its socket closing) removes its whole directory.
- **Values up to 4096 bytes** (a page). µOS's `PROC_NODE` holds 1024: a
  finding for n6 if a real node needs more (a notification's body may).

### The library (ctui `src/node/`)

```c
CTUI_NODES *ctui_nodes_open(const char *name, unsigned flags); /* CTUI_NODES_SINGLE */
int  ctui_nodes_fd(CTUI_NODES *ns);        /* -1 while no daemon */
void ctui_nodes_dispatch(CTUI_NODES *ns);  /* reads, runs callbacks */
void ctui_nodes_close(CTUI_NODES *ns);

CTUI_NODE *ctui_node_publish(CTUI_NODES *ns, const char *path,
                             const CTUI_NODE_TYPE *type,
                             const CTUI_NODE_OPS *ops, void *user);
CTUI_NODE *ctui_node_publishf(CTUI_NODES *ns, const CTUI_NODE_TYPE *type,
                              const CTUI_NODE_OPS *ops, void *user,
                              const char *fmt, ...); /* "notify/%u/body" */
void ctui_node_set_int(CTUI_NODE *n, int64_t v);  /* _float _bool _enum _str */
void ctui_node_remove(CTUI_NODE *n);
int  ctui_nodes_remove_under(CTUI_NODES *ns, const char *prefix); /* "notify/42" */
void ctui_nodes_begin(CTUI_NODES *ns);
void ctui_nodes_commit(CTUI_NODES *ns);

typedef struct {
  /* 0 = taken, else an errno for the writer; a trigger's reply into
   * reply (up to 4096 bytes) */
  int (*on_write)(CTUI_NODE *n, const CTUI_NODE_VALUE *v, CTUI_BUF *reply,
                  void *user);
  int (*on_check)(CTUI_NODE *n, const CTUI_NODE_VALUE *v, void *user);
} CTUI_NODE_OPS; /* NULL ops: read-only */
```

- **No thread, no ctui core dependency.** One fd and a dispatch call: the
  supervisor puts it in its poll loop, a ctui app in `ctui_io_watch()`.
  Callbacks run on the owner's thread, in its loop.
- **The library keeps the whole table** (paths, types, values), so it
  publishes before the daemon is up and replays everything when the
  daemon (re)appears: no daemon means no files, never an app that
  fails. Reconnecting is the hub clients' way (retry on a timer).
- `ctui_node_set_*` with the value it already has sends nothing.
- On µOS later the same calls sit on `sys_proc_publish` & co. plus
  whatever n6 asks its kernel for.

### The wire (library <-> daemon)

ASCII JSON lines like the hub (ctui's json, already fuzzed), on
`$XDG_RUNTIME_DIR/ctui-nodes.sock`:

```
app -> daemon
  {"hello":"ctui-wm","single":true}
  {"pub":7,"path":"volume/sink/level","type":{"kind":"float","unit":"%","min":0,"max":150,"w":1},"v":"40"}
  {"set":7,"v":"42"}
  {"rm":7}
  {"begin":1} ... {"commit":1}
  {"ack":91,"err":0,"reply":"42"}          answer to a write / a batch
daemon -> app
  {"write":91,"node":7,"v":"+=3"}           the writer's text as written
  {"batch":92,"w":[[7,"42"],[9,"toggle"]]}
```

Node numbers are the library's (a path never travels twice). The daemon
checks the text, and the library parses it again into a
`CTUI_NODE_VALUE`, trusting nothing from the socket (its fuzz case:
both directions' parsers).

### The daemon (ctui-wm `apps/nodefs/` -> `ctui-nodefs`)

- **libfuse3's low-level API, its own poll loop**: `fuse_session_fd()`
  next to the app sockets, `fuse_session_receive_buf()` /
  `_process_buf()`. Single-threaded: the tree has no locks.
- **Writes answered later**: the `fuse_req_t` is kept until the owner's
  `ack` (or the 2 s timeout), then `fuse_reply_write` / `_err`. A writer
  that's interrupted (ctrl+C on an `echo`) gets `EINTR`
  (`fuse_req_interrupted`), and the owner may still have applied it.
  Said in the docs.
- `direct_io` + `nonseekable` on `events`, `direct_io` on values, entry
  and attribute timeouts 0: the kernel never caches a value or an
  attribute. Changes to listings invalidate entries
  (`fuse_lowlevel_notify_inval_entry`) so `ls` is right at once.
- **The schema as xattrs**: `user.node.kind`, `user.node.unit`,
  `user.node.range` (`0 150`), `user.node.default`, `user.node.labels`
  (newline-separated), `user.node.scale`. `getfattr -d -m - f` shows a
  node's whole type.
- **Same user only**: no `allow_other`, and the socket checks the peer's
  uid. Any process of the user may drive the desktop, as with `hub.sock`
  today. Not a security boundary beyond that.
- **Logic apart from the glue**: the tree, the value grammar, queues and
  batches in `apps/nodefs/*.c` (unit-tested, no FUSE). The FUSE ops in a
  file only the binary links, tested by a suite that mounts in a scratch
  dir (skipped without `/dev/fuse`, e.g. in `make musl-check`'s root).
  Two fuzz cases: the wire, and the value grammar.
- **Started by the supervisor** (the user's call, session 321): a
  config section `"nodes": {}` like every other service, started and
  stopped with reloads. An app outside the shell keeps its nodes and
  publishes once a daemon is there.

### ctui-wm's first tree (n3's starting point)

Node writes become the hub's own commands (`COMMANDS[]` in
src/super/super.c), so the files and the widgets share one path into
each service. Values are set where the services already broadcast their
state:

```
by-name/ctui-wm/
  reload                       trigger                    "reload"
  notify/new                   trigger "SUMMARY\nBODY" -> its id
  notify/clear                 trigger                    "clear"
  notify/<id>/{app,summary,body}   strings
  notify/<id>/{dismiss,invoke}     triggers (invoke's argument: the action)
  volume/{sink,source}/{level,mute}  float %, bool       "volume"
  media/<player>/{status,title,artist}  enum / strings
  media/<player>/{play,pause,next,previous}  triggers   "media"
  windows/<id>/{app,title,focused}       strings / bool
  windows/<id>/{focus,close}             triggers       "window"
  zones/<screen>/<zone>/layout           enum           "layout"
  vpn/{state,connect,disconnect}         enum / triggers "vpn"
```

The DAW, until v0.1: only what ctui gives every app for free. That turns
out to be the hello's `name` and nothing more, since the library
publishes nothing unasked. So it's the empty set until n5. (A ctui-level
"every app's title and focus" was weighed and left out: no workload
asks for it.)

### What µOS gets out of n0 already (for n6)

- writes and watches are two directions with two shapes; the dirty bit
  merges quick writes;
- `window/<i>` by position shifts under a closing window;
- no types: ush's static checks are the workaround for what the file
  should refuse;
- no removal: windows, notifications and devices need it;
- no batch: a move-and-resize is two writes a reader can see between.

## n1: built (session 321)

ctui's `src/node/` (ctui's PROGRESS.md has the entry): `node.h`,
`value.c` (the grammar, paths, the type as JSON), `nodes.c` (the table and
the client), `tests/node_test.c` (66 checks, a fake daemon on a real unix
socket; also clean under ASan + UBSan, gcc -O2 and clang `-Wconversion`).
What building it changed against n0's design:

- **Directories are implicit.** There's no `CTUI_NODE_DIR`: a directory
  exists while a node is under it, so a path can't be a file and a
  directory at once (`volume/sink` vs `volume/sink/level` is refused),
  and an empty directory never lingers. `ctui_nodes_remove_under(ns,
  "notify/42")` removes a whole item. (µOS publishes directories
  explicitly, `content` NULL: worth comparing at n6.)
- **The wire carries the writer's text as written** (`"v":"+=3"`), no
  separate `op`. The daemon checks it against its copy, and the library
  parses it again against its own value, which is authoritative.
- **Ids are never reused** (a counter): a write in flight for a removed
  node gets `ENOENT`, never a newer node published at the same path.
- **A write's sets go out before its ack**, so a writer's `write(2)`
  returns after the new value is in the daemon. A `cat` right after an
  `echo` reads what was written (or what the owner made of it).
- **The owner's own strings** are checked with `ctui_node_string_ok()`
  (max_len, UTF-8, no NUL) without the write grammar's newline dropping,
  so a title ending in a newline keeps it.
- **Owner sets out of range are refused and logged** (ctui's
  reject-and-log), not clamped. An owner whose real value can leave the
  range (pactl's volume past 150 %) has to give the node a range that
  covers it.
- **Floats are written plainly** (`40`, `0.1`, `1e+20` only far out):
  the shortest `%g` is `4e+01`.
- The API grew `ctui_nodes_connect()` (call it on a timer while
  `ctui_nodes_fd()` is -1), `ctui_nodes_pending()` (poll for writing),
  accessors, `ctui_nodes_find()`, `ctui_nodes_count()`.
- No LC_NUMERIC with a comma is installed here (`locale -a`: C and en_*),
  so the test's comma-locale case is skipped on this machine. The code
  takes json.c's C-locale route, which `make musl-check` covers for
  json.c.

The library's parsers (the daemon's lines, `ctui_node_parse()`,
`ctui_node_type_from_json()`) get their fuzz case with n2, when ctui-wm
builds `src/node/` (its Makefile lists ctui's directories).

## n2: built (session 321)

`apps/nodefs/` -> `ctui-nodefs` (docs/nodes.md is the user's page):
`nodefs_tree.c` (entries, directories, stat, xattrs), `nodefs_owner.c`
(the apps' sockets: hello, pub, set, rm, begin / commit held until the
commit, acks; writes waiting with a deadline), `nodefs_files.c` (open,
read, write, batches, poll, the events files, interrupts), `ui/main.c`
(libfuse3's low-level ops and one poll loop over the kernel's fd, the
listening socket, the apps and a signal pipe). The logic never sees
libfuse: requests it can't answer at once are opaque pointers, answered
through a table of callbacks (`NF_GLUE`), so `tests/nodefs_test.c` (50
checks) drives it with fakes and socketpairs.
`tests/nodefs_mount_test.c` (16) runs the binary on a scratch mount with
a real ctui-library app in a child process, checked with plain syscalls.
`tools/fuzz/nodes.c` covers an app's lines into the daemon plus a batch
written from outside, the daemon's lines into the library, and the value
grammar round-tripped. Its first run found two bugs in ctui's library
(labels that weren't UTF-8; a trigger in a batch given no reply buffer),
fixed in ctui with regression tests.

What building it settled or changed:

- **No cache to invalidate.** Entry and attribute timeouts are 0, and
  every file is `direct_io`, so the kernel asks each time. The
  `notify_inval_*` calls (which can deadlock when sent from the thread
  that serves requests) aren't needed. `default_permissions` makes the
  kernel check the modes, so a read-only node is refused before it
  reaches the daemon.
- **Inode numbers are the entries' pointers** (root = 1), with a
  generation counter for an address reused after a free. An entry taken
  out of the tree stays allocated while the kernel holds a lookup on it
  or a file is open on it (`nlookup`, `forget`); its owner pointer is
  cleared, since the app may be gone before the kernel lets go.
- **Writes wait in the daemon, not the kernel's queue**: the request is
  kept until the owner's ack (2 s, then `ETIMEDOUT`), the owner's own
  sets arrive before its ack, so `echo x > f; cat f` reads the result.
  An interrupted writer gets `EINTR`; the owner may still apply it
  (a late ack is ignored).
- **A reply is read from where its write left the file's offset.**
  `exec 3<>f; echo x >&3; read r <&3` reads at offset 2, past the reply's
  start, so each open file remembers that offset. A failed write leaves
  the offset where it was, which the first live run of a refused batch
  showed (half its error message read).
- **Events, as built**: `new PATH` carries no value (read it), `del PATH`
  is one line per node (no directory lines: the library removes a
  directory's nodes one by one), an app leaving is `del PID` on the root's
  file and EOF on its own. A reader 64 KiB behind gets `lost` and its
  queue starts over. A non-blocking reader gets `EAGAIN`. A second read
  waiting on the same open file gets `EBUSY`.
- **Begin / commit**: everything between them is held as lines and
  applied at the commit, before the daemon answers any other request, so
  no reader sees half of it. A begin holding more than 65536 lines or
  16 MiB drops the app.
- **Batches**: up to 64 KiB and 1024 lines per write (the kernel splits
  writes larger than its `max_write`, which would break a batch in two).
  Every line is checked against its type in the daemon first; the
  owner's `on_check`s run before any `on_write`.
- **A directory appears at the hello**, not at the connection, so a
  `PID/` always has its `name`.
- **Refused at the door**: another uid (`SO_PEERCRED`), a pid already
  connected, a line past 1 MiB, output the app doesn't read past 8 MiB.
- **Fuzzing**: `tools/fuzz.py nodes` (libFuzzer's `-fork`) records an
  empty-input "crash" on each run here: the fork driver's parent
  segfaulting in itself (`FuzzWithFork` -> `secondsSinceProcessStartUp`),
  the clang 23 bug the ctui-daw session noted. The target runs clean
  without `-fork` (1M inputs) and its corpus replays clean; triage shows
  "no longer reproduces". Delete those, or give fuzz.py a no-fork mode.
- **inotify**: not checked yet; see n4.
- No `make musl-check` run yet for it (Alpine has fuse3; its root has no
  `/dev/fuse`, so the mount suite skips there).

## n3: built (session 322)

`src/super/super_nodes.c` (the table, `ctui-nodefs` as a child, every
surface's sync and writes), the config's `"nodes"` (`mount`, `daemon`),
docs/services.md "nodes" (the tree as the user sees it), docs/config.md.
Tests: `tests/superbus_test.c` plays the daemon on `CTUI_NODES_SOCK`
(13 checks: the hello, the table, a volume write through the pactl fake,
a refusal, media's next on the MPRIS fake, notify/new's id, a dismiss
removing its nodes, ENOENT after, the table let go on a reload without
the section). Live, in a headless sway with the real daemon: notes
through the clone-file idiom, `events`, xattrs, reload, two zones moved
by one batch (one `set`, one reload, the zone moved in place), refusals,
the edge cut, revert, a window's nodes and its close. What building it
changed against "ctui-wm's first tree":

- **Writes call the services' own entry points**, the functions
  `COMMANDS[]`'s handlers call (`ctui_wm_volume_command()`,
  `ctui_wm_media_action()`, ...), not the hub commands themselves: those
  return nothing, so a writer would never hear `ENOENT` or `EINVAL`. The
  shared path is the service's function. The layout goes through its
  hub command (`ctui_wm_super_layout_command()`, as the editor sends it),
  reload through the same SIGHUP. notify/new calls `ctui_wm_notify_add()`
  (no hub command makes a note; the id is its reply), as app "nodes".
- **Zones are `x/y/w/h` in px**, not an enum: a zone has no "layout"
  value, its rect is what the editor moves. Every write a dispatch
  brings is collected and applied once after it, one layout edit per
  screen, so a batch moving and resizing a zone reloads once. `on_check`
  can only judge a field on its own (a batch's checks run before any of
  its writes, so a check can't see the batch's other lines): a value
  outside the screen is refused; a rect past the edge as a whole is cut
  there when applied, logged. An `on_check` that sees the batch whole
  would need the library to hand it the batch: a finding for n6 (µOS's
  batch, if it has one, should give the owner the whole set).
- **The volume is an int %, 0-150 with CTUI_NODE_CLAMP**: `echo 900` sets
  150, the service's cap anyway. A real level past 150 (pavucontrol goes
  to 153) reads 150, since n1 refuses an owner's value outside the type's
  range. The default sink and source only; streams and other devices
  weren't asked for.
- **Ids made into components**: characters outside `[A-Za-z0-9_.:+@-]`
  become `_`, KWin's braces dropped, a player's `org.mpris.MediaPlayer2.`
  prefix too. Two ids that come out alike: the first one wins (logged
  nowhere yet: not seen).
- **The zones sync where they're planned, adopted and stopped**
  (start_all, adopt_all after a re-exec's handoff, stop_all) besides the
  layout's broadcast: at startup the services are applied before the
  zones exist. The first live re-exec showed the handoff case: every
  service's files but no `zones/`.
- **Live since session 322**: `"nodes": {}` in the user's config, put in by
  `make install` + `systemctl --user reload ctui-wm` (the re-exec, zones
  kept). Read back right: the Scarlett's level, the VPN off, Firefox's
  player, the windows, both screens' zones; a note sent and dismissed
  through its files.
- **A trigger's 0 is "asked", not "done"**: `windows/ID/close` on a kitty
  with a program running returned 0 and the window stayed (kitty's own
  confirm dialog). The nodes said the truth (the window's directory
  stayed). Writers that need the outcome watch the node, which is what
  n0's two directions are for; µOS's actions will have the same split.
- **`"daemon": false`** publishes to a daemon that's already there (the
  suite's, one started by hand). Without the section nothing is opened:
  the supervisor keeps no table nobody can read.
- Socket paths: a scratch `XDG_RUNTIME_DIR` under the scratchpad is too
  long for a unix socket (ctui-nodefs says so and exits; the supervisor's
  backoff gave up after five, as for a zone). Use a short `/tmp/...`.

## n4: measured (session 322)

`tools/nodebench` (`make tools/nodebench`): ctui-nodefs on a scratch mount
in a fresh `/tmp` directory, an owner process publishing through ctui's
library, the measurements taken with plain syscalls as any tool would.
This machine (Zen 5, the desktop running, load ~6 from other work), -O2,
CLOCK_MONOTONIC, medians with p99 in brackets.

**Round trips** (`nodebench rtt 5000`), to the owner's `on_write` and back:

| what | median | p99 |
|---|---|---|
| `write(2)`, file kept open | 21.9 us | 36.4 us |
| `read(2)`, file kept open | 7.5 us | 13.5 us |
| `echo x > f` (open, truncate, write, close) | 180 us | 262 us |
| `cat f` (open, read, close) | 165 us | 223 us |
| a batch of 4 lines, file kept open | 20.2 us | 40.9 us |

A batch costs what one write costs: the round trip is the price, not
the lines. Opening is most of `echo`'s time: the path's lookups, one
round trip per component (below).

**Scale** (`nodebench scale 0 1000 10000 50000`), a made-up DAW
(`tracks/T/devices/D/pN`, 5 deep):

| nodes | published | daemon RSS | per node | `ls -R` walk (nftw) | `find -name` | getxattr |
|---|---|---|---|---|---|---|
| 0 | 0.7 ms | 2.9 MB | - | 0.3 ms (5) | 2.1 ms | 46 us |
| 1000 | 4.4 ms | +0.4 MB | 422 B | 31 ms (1077) | 9.9 ms | 108 us |
| 10000 | 38 ms | +3.9 MB | 410 B | 309 ms (10711) | 76 ms | 107 us |
| 50000 | 253 ms | +19.5 MB | 409 B | 1.56 s (53523) | 354 ms | 115 us |

- Publishing is linear, ~5 us a node (the owner connecting to the last
  node visible).
- ~410 bytes a node in the daemon (the entry, its name, the value text,
  a copy of the type).
- A walk that stats everything costs ~29 us an entry. `find` without
  stats ~7 us. A getxattr on a node 5 deep is 108 us, against 46 us one
  deep: entry and attribute timeouts are 0 (n2), so every component is a
  round trip to the daemon on every path.

**Change notification** (`nodebench notify HZ MS [SLOW]`): the owner sets
a node to the time it set it, so a reader knows how late each value is.
One reader polls the node's open file (POLLPRI: a generation per open
file), one reads the root's `events` (a queue per reader).

| owner | reader | poll: values seen | poll: late by | events: lines | events: late by |
|---|---|---|---|---|---|
| 60 Hz, 2 s | keeps up | 119 / 120 | 48 us (65) | 120 | 48 us (69) |
| 1 kHz, 2 s | keeps up | 1999 / 2000 | 29 us (49) | 2000 | 29 us (49) |
| 10 kHz, 1 s | keeps up | 9980 / 10000 | 21 us (44) | 10000 | 21 us (45) |
| 1 kHz, 2 s | 10 ms a wakeup | 164 (8 %) | 91 us (993) | 2000 | 6.1 ms (19.3 ms) |
| 10 kHz, 2 s | 16 ms a wakeup | 76 (0.4 %) | 56 us | 20000 | 13.1 ms (31.8 ms) |

(The one missing at the top is the value read before the run.) A reader
that keeps up sees everything either way, 20-50 us after the set. A
reader slower than the owner, a screen redrawing behind a 1 kHz knob, is
where the shapes part: the generation gives it the newest value at its
own pace, fresh by tens of microseconds. The queue gives it every step,
each one older by up to a reader's period, and at 64 KiB behind it gets
`lost`. State wants the generation. Logs and audits want the queue.

µOS's one bit a node is the generation for one reader. With two readers
on one node, the first read clears it for both, so the second misses the
change; a counter per open file is one integer and fixes that.

**inotify** (`nodebench inotify`): a watch on a node is taken, and a
writer's `echo` reports OPEN, MODIFY, CLOSE_WRITE (the kernel's VFS
makes those itself). The owner's own sets report nothing: FUSE only knows
what passes through it. Watching values takes poll(2) or `events`.

**Live traffic**: 60 s of the live supervisor's `events` on an idle
desktop: 2 lines (a window's title, a player's status). The hub's
widgets get the same traffic, so the files add nothing measurable at
rest. A volume drag on the real desktop, by the user with `cat
$XDG_RUNTIME_DIR/nodes/events` in a terminal on DP-1 (120 Hz): the lines
kept up with the slider, "basically real-time" to the eye -- the 60 Hz row
above, pactl's round trip in front of it.

**Found on the way**: a second single-instance app of the same name
never got `by-name/` after the first one left (an overlapping restart:
the new supervisor connecting before the old one goes). The alias now
passes to the next of that name (`nodefs_owner.c`, nodefs_test checks
it). The test fake plugins' rule missed `config.h`, whose size their ABI
stamp carries: n3's new config field left them stale in `make
musl-check`'s incremental tree (fixed in the Makefile). `make
musl-check` now has fuse3-dev, so the daemon and nodefs_test build
there; the mount suite skips (no `/dev/fuse` in the root).

**For n6** (µOS's kernel):
- the generation counter per open file for values, a queue only for a
  log; the bit merges quick writes and misses a second reader;
- batches cost one write: worth having from the start;
- path lookups dominate a FUSE daemon without caches. µOS resolves in
  its kernel, so it doesn't pay that, but a node's resolution should be
  cached per open file, not per access;
- ~410 bytes a node here against `PROC_NODE`'s fixed 1024-byte value: a
  DAW's 50 000 parameters are 20 MB here, 50 MB there. Size the value
  by the node's type;
- fs-watch semantics (inotify) can't see an owner's change: µOS needs
  poll on a node, not a watch on a file.
