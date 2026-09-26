# ctui-files: the file manager

`ctui-files [DIRECTORY]` browses files in the terminal: places on the
left, the directory as a table in the middle, a preview of the
selection on the right, and a status line with the keys. It starts in
DIRECTORY (default: the current one). Open it from the launcher (Meta,
type `files`), or run it in any terminal: it works without ctui-wm
running too, it just opens things differently (below).

The panes fold away on narrow terminals: the preview below 70 columns,
the places below 50.

## Keys

| Key | Does |
|---|---|
| ↑ ↓, j k, PgUp PgDn, Home End | move in the table |
| Enter, →, l | open the selection (a directory: go in) |
| ←, h, Backspace | up one directory (the one you came from stays selected) |
| `/` | filter: type, Enter keeps it, Esc clears it |
| `.` | hidden files on/off |
| `s` | sort by name → size → time |
| `S` | reverse the sort |
| `~` | home |
| `e` | edit the selection with `$VISUAL` / `$EDITOR` (else `vi`) |
| Space, Insert | mark the selection (and move down); ctrl+a marks all, again none |
| `y`, ctrl+c | copy the marked files (or the selection) |
| `x`, ctrl+x | cut them |
| `p`, ctrl+v | paste here |
| `r`, F2 | rename the selection |
| `n`, F7 | new folder |
| `d`, Delete | move to the trash |
| `D`, shift+Delete | delete for good (asks first) |
| ctrl+r | read the directory again |
| Tab, shift+Tab | table → preview → places (scroll the preview, pick a place with Enter) |
| Esc | clear the filter, then the marks, back to the table; in a popup, close |
| `q` | quit (ctrl+c too, when there's nothing to copy) |

Mouse: click a row to select it, click it again to open, click a column
heading to sort by it (again to reverse), the wheel scrolls whichever
pane it's over, a click on a place goes there.

Directories always come first, whatever the sort; names sort naturally
(`a2` before `a10`), and ties in size or time go by name. The table
follows the directory: a file created, removed or renamed shows up
within a moment (inotify). If the directory itself goes away, ctui-files
moves up to the nearest one still there.

Colours: directories blue, links cyan, broken links red, executables
green; the rest come from the config's `"apps"` colours (see
[The config file](config.md)).

## The preview

A few lines about the selection (its MIME type and size, permissions,
modified time; where a link points), then:

- a directory: the names in it;
- a text file (by its type, or any file without a NUL byte in its first
  64 KB): its head, wrapped, cut at the last whole line;
- anything else: just the lines about it.

## Places

- **Places**: home, the XDG user directories that exist
  (`~/.config/user-dirs.dirs`, without templates and public), the root.
- **Bookmarks**: GTK's bookmarks file (`~/.config/gtk-3.0/bookmarks`),
  the one nautilus and the file choosers share: add bookmarks there and
  they show up here. Only local (`file://`) ones.
- **Devices**: whatever is mounted under `/run/media`, `/media` or
  `/mnt` (a USB stick mounted from the devices widget, for one).

## Working with files

Operations work on the **marked** files when there are any (the header
counts them), else on the selection. Marks survive the directory
changing under them; moving to another directory drops them.

- **Copy / cut / paste** go through the Wayland clipboard in the formats
  nautilus and dolphin use, so files copied here paste in nautilus, and
  files copied (or cut) in nautilus or dolphin paste here. A copy stays
  pasteable after ctui-files quits (a small helper process holds it until
  something else is copied, like `wl-copy`). Without Wayland (a TTY,
  ssh) the clipboard is this window's own. Pasting a cut moves the
  files and empties the clipboard.
- **Pasting** into the folder the files came from makes copies:
  `a (copy).txt`, `a (copy 2).txt`. When a name is taken, a box asks:
  **Replace**, **Replace all**, **Skip**, **Skip all**, **Keep both**
  (the new one as `a (2).txt`), **Cancel**. A folder pasted onto a
  folder of the same name is merged, asking about each file inside. A
  file never replaces a folder or the other way round.
- **The trash** is the freedesktop one, the same nautilus and dolphin
  show (`~/.local/share/Trash`). Files on another drive go to that
  drive's own trash (`.Trash-UID` at its top), where one can be made;
  where it can't, the status line says so and `D` deletes instead.
- **Copying, moving, trashing and deleting** run in the background: the
  list stays usable, and a progress box (with **Cancel**) shows up when
  it takes longer than a moment. Cancelling keeps what's done and
  removes the file that was half copied. A move within one drive is a
  rename; across drives it's a copy, then the originals are removed.
  One at a time: while one runs, starting another is refused (the
  status line says so). `q` while one runs asks first (`q` again stops
  it).
- **Rename** and **new folder** ask for the name in a box; a rename
  never replaces an existing file.

## Opening files

Enter opens a file with its default application, the same lookup as
the launcher (`mimeapps.list`, then the desktop entries for its type):

- **inside ctui-wm**, through the supervisor: a terminal program (nvim,
  less, ...) opens in a new tab of the terminal zone, in the file's
  directory; anything else starts as a window.
- **without ctui-wm** (another desktop, a TTY, ssh): a terminal program
  runs right here, ctui-files steps aside until it exits; anything else
  starts detached.

`e` works the same way with your editor: a tab when ctui-wm answers,
here otherwise.

## Options

- `--popup`: overlay mode (Esc on the table closes it).
- `--config=PATH`: another ctui-wm config (for its `"apps"` colours).

The log goes to `~/.local/state/ctui-wm/apps/files.log`.

## Not yet

Coming in the next steps: image previews through kitty, restoring from
the trash, ctui-files as the default for folders (`inode/directory`,
"show in folder" from browsers) and as the file chooser.
