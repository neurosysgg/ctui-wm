# Control nodes (ctui-nodefs)

`ctui-nodefs` shows the apps' functions and parameters as files. An app
publishes typed values under paths (`volume/sink/level`) through ctui's
`node/node.h`, and you read and write them with `cat`, `echo` and
anything else that opens files:

```sh
N=$XDG_RUNTIME_DIR/nodes/by-name/ctui-wm
cat $N/volume/sink/level        # 40
echo 55 > $N/volume/sink/level
echo +=5 > $N/volume/sink/level  # relative
echo loud > $N/volume/sink/level # write error: invalid argument
echo 900 > $N/volume/sink/level  # 150: this one clamps (its type says so)
echo 5000 > $N/zones/DP-1/main/x # write error: numerical result out of range
getfattr -d -m - $N/volume/sink/level   # its type, range, unit
cat $N/events                    # every change, one line each, as it happens
```

It is a study for µOS's typed `/proc` nodes, built on Linux to run under
real use: the design and why are in
[notes/nodes.md](../notes/nodes.md). ctui-wm publishes its services
with `"nodes": {}` in its config, which also starts this daemon
([services](services.md#nodes) lists the files).

## The files

```
$XDG_RUNTIME_DIR/nodes/
  by-name/NAME -> ../PID     an app that runs once (ctui-wm): a stable path
  events                     every app's changes, paths with their PID
  PID/                       one directory per connected app
    name                     what it's called
    events                   its changes
    batch                    several writes at once
    ...                      its nodes; directories come from their paths
```

An app that can run more than once (two ctui-daws) has no `by-name/`
alias: find it by its `name` file (`grep -l ctui-daw */name`). An alias
that guessed would answer for the wrong one.

## Values

One value per file, read with a trailing newline. A write is one value,
and its trailing newline is dropped, so `echo` works. What isn't the
node's type or is out of its range fails the write and changes nothing:

| kind | reads | writes | refused |
|---|---|---|---|
| int | `-12` | `7`, `+=3`, `-=3` | `1.5`, `+5`, out of range: `EINVAL` / `ERANGE` |
| float | `0.1`, `40` | `2.5`, `1e3`, `+=0.5` | `inf`, `nan`, `0x10`, `1,5` |
| bool | `0` / `1` | `0`, `1`, `toggle` | `true`, `2` |
| enum | its label | a label, `+=1` / `-=1` (steps) | another word |
| string | the text | the text (UTF-8, newlines inside kept) | too long, not UTF-8 |
| trigger | its last reply | anything: the write is the event | |

- A relative write (`+=3`, `toggle`) is applied by the app against its
  own value, so a key or a dial never races something else moving it.
- A node can clamp instead of refusing (`user.node.clamp` says so).
- Read-only nodes are mode 0444; writing one gives `EACCES`.
- The app can refuse a write of its own (`EBUSY`, ...). A write waits
  for its answer, up to 2 seconds (`ETIMEDOUT`). When `echo` returns,
  `cat` reads what was written, or what the app made of it.
- `ls -l` shows each value's size and when it last changed (`ls -lt`:
  what moved last).

### Triggers and their replies

A trigger may answer a write. The reply is read back on the same open
file, so two writers never see each other's:

```sh
exec 3<>$N/notify/new
echo 'Hello' >&3
read id <&3       # what the app answered
exec 3>&-
```

### Batches

`PID/batch` takes several `PATH VALUE` lines in one write (paths
relative to the app's directory). Every line is checked first, and the
app checks them all before applying any, so a batch applies whole or not
at all. A refused batch fails the write; reading the same open file then
says which line:

```sh
exec 4<>$N/batch
printf 'zones/DP-1/main/layout quad\nvolume/sink/level 30\n' >&4
cat <&4           # "line 1: Device or resource busy", if refused
```

A batch holds up to 64 KiB.

## Watching

- **One value**: `poll(2)` on its open file reports `POLLPRI | POLLIN`
  when it changed since you last read it, as sysfs attributes do. Seek to
  0 and read it again. When the node goes, poll reports `POLLERR`.
- **A whole app**: `PID/events` (or the root's `events` for every app).
  Each open file has its lines of its own, so readers don't take lines
  from each other:

  ```
  new PATH            published
  set PATH VALUE      changed (newlines in VALUE as \n, \ as \\)
  del PATH            removed
  lost                you fell 64 KiB behind: read the tree again
  ```

  The root's file also says `new PID` / `del PID` as apps come and go.
  An app's `events` ends (EOF) when it exits.

## Types as xattrs

`getfattr -d -m - FILE` shows a node's type: `user.node.kind`, and where
they apply `user.node.unit`, `user.node.range` (`0 150`),
`user.node.default`, `user.node.labels` (an enum's, one per line),
`user.node.scale` (`linear` / `log`), `user.node.len` (a string's limit)
and `user.node.clamp`.

## Running it

```sh
ctui-nodefs [-v] [--mount DIR] [--socket PATH]
```

It mounts on `$XDG_RUNTIME_DIR/nodes` and listens for apps on
`$XDG_RUNTIME_DIR/ctui-nodes.sock` (`$CTUI_NODES_SOCK` overrides it, for
the apps too). It stays in the foreground, and SIGTERM unmounts. A mount
left by one that crashed is taken down at the next start. Apps keep their
nodes while no daemon runs and publish them once one is there.

It needs libfuse3 and its `fusermount3` (Arch: `fuse3`); without them it
isn't built. Only your user sees the mount. Any of your processes can
read and write it, as with ctui-wm's `hub.sock`.
