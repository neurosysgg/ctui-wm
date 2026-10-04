# A partition manager of our own (`ctui-parts`): study

Session 145 (2026-10-04), prompted by gparted 1.8.1 failing to start
with GTK errors. Nothing built; the question was how much effort and
how much danger a TUI partition manager is.

## Short answer

Small-to-medium effort and a manageable danger, **if** it is a UDisks2
client and not a partition editor of its own. The dangerous parts
(writing a GPT, resizing a filesystem, mkfs) are already done by
udisksd + libblockdev, the same code GNOME Disks drives, behind polkit.
What stays ours is the UI's half of the danger: picking the right
target, the order of a resize, and not acting on stale state. Moving a
partition's start (gparted's block copy) is the one operation that
would need our own write code; it stays out.

## What this machine has (checked, read-only)

- udisks2 2.11.2, libblockdev 3.5.0 with its `fs` and `part` plugins,
  polkit 127; parted 3.8, util-linux-libs 2.42.4 (libfdisk/libblkid
  headers there), e2fsprogs, btrfs-progs, xfsprogs, dosfstools, ntfs-3g.
- ctui-wm already speaks UDisks2 (`src/services/devices.c`: the
  ObjectManager, Block/Filesystem, mount/unmount/power off) and has its
  own polkit agent (`src/agents/pkagent.c`, session 25), so the
  authentication prompts come up in our popup.
- What udisksd says it can do here (`Manager.CanFormat/CanResize/
  CanCheck/CanRepair`; the resize mask is libblockdev's: 2 offline
  shrink, 4 offline grow, 8 online shrink, 16 online grow):

  | fs    | format | resize                              | check/repair |
  |-------|--------|-------------------------------------|--------------|
  | ext4  | yes    | 22: shrink offline, grow on/offline | yes          |
  | vfat  | yes    | 6: offline only                     | yes          |
  | ntfs  | yes    | 6: offline only                     | yes          |
  | btrfs | yes    | 24: online only, both ways          | yes          |
  | xfs   | yes    | 20: grow only (xfs can't shrink)    | yes          |
  | exfat | yes    | no                                  | yes          |

- Partition objects have `Format`, `Delete`, `Resize`, `SetName`,
  `SetType`; the table has `CreatePartition(AndFormat)`; a drive's
  Block has `Format` with `"gpt"`/`"dos"` for a new table. Long
  operations show up as `Job` objects with `Progress` (a bar for free).

## The disks (why "danger" is concrete here)

`nvme1n1` holds `/` and `/boot/efi`; `nvme0n1` is a Windows disk (dos
table, NTFS); `sda` a 3.6 TB NTFS data disk; `sdb2` 465 GB with no
filesystem udisks recognises (encrypted? Windows Storage Spaces?
unknown: an app must show "unknown" and keep its hands off). `sdX`
names are not stable across boots: the app names disks by model +
serial (Drive `Id`), never by `/dev/sdX` alone.

## Where the danger sits, ordered

1. **The wrong target.** A Format/Delete on the wrong object is
   instant data loss and no library can save us. Rules: **every write
   operation asks an explicit yes/no first** (the user, session 145:
   "to save us from ourselves"; partitions are edited rarely, so the
   extra step costs nothing) -- the dialog names disk model + serial +
   partition + label + size + filesystem and the exact change, No is
   the default, and nothing is written without that Yes; a disk holding `/`, `/boot`, swap or any mounted filesystem is
   read-only in the app unless an action explicitly works mounted
   (online grow); `HintSystem` respected.
2. **Resize order.** Shrink = filesystem first, then the partition;
   grow = partition first, then the filesystem. Getting it backwards
   cuts a filesystem's tail off. udisks has no combined call, so this
   sequencing is ours: one function, tested hard, and a check
   (`Filesystem.Check`) before any shrink.
3. **Stale state.** The view is built from properties that can change
   (a stick replugged, automount, another tool). Before applying, re-read
   the target's object and compare (path, offset, size, UUID); abort on
   any difference. Applying a queue of operations (gparted's "pending
   operations") multiplies this: one operation at a time, applied at
   once, is safer and simpler.
4. **Alignment and sizes.** udisksd aligns new partitions (1 MiB);
   our size entry must round the way it does and show the result before
   applying, and a shrink must stay above the filesystem's minimum
   (`resize2fs -P`-like numbers are not exposed by udisks: show used
   space and keep a margin, or ask libblockdev's `min_size` through a
   helper -- open).
5. **Power loss mid-operation.** Mostly a property of the operation:
   a table write is atomic enough, an ext4/NTFS resize can be fatal if
   cut. The app says so before a resize; nothing more to do.

What we deliberately do *not* own: GPT/MBR encoding (CRCs, backup
header, protective MBR), mkfs, fsck, resize tools. That is where a
from-scratch partition editor is truly dangerous, and none of it would
be ours.

## Out of scope

- **Moving/copying partitions** (shifting a start sector): gparted
  copies the data block by block itself; udisks can't. An own block
  mover is the high-danger, low-need part. If ever: a separate,
  root-only tool with a resumable journal. Not planned.
- LUKS (unlock/format encrypted), LVM, RAID: udisks supports some of
  it; later, if wanted.
- Running as root, or shelling out to parted/sfdisk: not needed with
  udisks, and worse for safety (no polkit, no daemon-side checks).

## Use case and order (the user, session 145)

The trigger was editing a **USB stick** (gparted wouldn't start), so
removable drives come first: the default view shows only removable
drives (as `devices.c` already decides), fixed disks behind a toggle.
A stick needs p0 + p2 (new table, create, format); that is the first
milestone, resize after.

## Shape

`apps/parts/` -> `ctui-parts` (phase 12 conventions): a disk list
(model, size, table type) and per disk a bar of partitions and gaps in
order -- a natural first customer for `gui_overhaul.md`'s drawn bars --
plus a table (device, label, fs, size, used, mounted, flags). Actions:
new table, create, delete, format, resize, label/name, type/flags,
check/repair, mount/unmount. The UDisks store either grows from
`devices.c` (its parsing; today it only keeps filesystems) or a sibling
`apps/parts/udisks.c` on the same bus code. The gap computation and the
resize planner are plain data and get unit tests.

## Testing without risking a real disk

- Unit: a fake UDisks on a private bus (`tools/udisks_fake.py`, like
  `tools/polkit_fake.py`), recording calls: asserts the resize order,
  the re-read-before-apply, the refusals on mounted/system disks.
- End-to-end: image files on loop devices (`Manager.LoopSetup`, polkit
  `loop-setup` is allowed for the active session), then `sfdisk -d` and
  `fsck -n` to check the result. A dev guard: in development builds
  (or under `CTUI_PARTS_LOOP_ONLY=1`), destructive actions refuse
  anything that isn't a loop device.
- The user's real disks: only by the user, after the loop runs pass.

## Effort

| step | what                                                       | size |
|------|------------------------------------------------------------|------|
| p0   | read-only view: disks, partitions, gaps, usage, Jobs       | S    |
| p1   | harmless writes: label, name, type, flags, check, mount    | S    |
| p2   | create/delete/format, new table; typed confirmations       | M    |
| p3   | resize (planner, order, pre-check, progress)               | M    |

Roughly 2000-3000 lines and 3-5 sessions for p0-p3, most of it UI; the
bus plumbing and the polkit side exist. p0 alone is useful (and harmless).

## Meanwhile

`cfdisk` (util-linux) is already a TUI partition editor; with `mkfs.*`,
`resize2fs`/`ntfsresize` and `sudo` it covers anything urgent. gparted's
own failure is likely a root-under-Wayland display problem (it runs
through pkexec as root; `xhost +si:localuser:root` or XWayland) --
unconfirmed until the error text is in.
