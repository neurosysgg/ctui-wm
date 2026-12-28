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
| ←, h, Backspace, `-` | up one directory (the one you came from stays selected); in search results: back to the folder |
| `/` | [search](#searching) below the folder: type a query, Tab for the folder shown or home, Enter; the results take the table's place |
| `F` | the [search form](#the-search-form): the query built from rows (name, type and its own fields, size, date, where), run or saved |
| `I` | rebuild [the index](#the-index) in the background (none yet: index your home) |
| `t` | [tags](#tags), rating and comment of the selection (or the marked files) |
| ctrl+s | in search results: save the search, under "Searches" in the side panel |
| ctrl+f | filter the folder (or the results): type a [query](#filtering) (or a part of a name), Enter keeps it, Esc clears it |
| `:` | go to a folder: type its path (it starts as the one shown), Tab completes it as zsh would (`~user`, named folders, ...), ↑↓ pick from the folders offered, Enter goes; a file's path goes to its folder with it selected |
| `.` | hidden files on/off |
| `s` | sort by name → size → time |
| `S` | reverse the sort |
| `~` | home |
| `e` | edit the selection with `$VISUAL` / `$EDITOR` (else `vi`) |
| `g` | the selected folder's git repo in [ctui-git](git.md) (else the shown folder's), in a new tab of the terminal zone |
| Space, Insert | mark the selection (and move down); ctrl+a marks all, again none |
| `y`, ctrl+c | copy the marked files (or the selection) |
| `x`, ctrl+x | cut them |
| `p`, ctrl+v | paste here |
| `r`, F2 | rename the selection |
| `n`, F7 | new folder |
| `d`, Delete | move to the trash |
| `D`, shift+Delete | delete for good (asks first) |
| ctrl+r | read the directory again |
| Tab, shift+Tab | table → preview → places (scroll the preview, pick a place with Enter); the pane with the focus has the one bright bar (the preview: its title) and the rules beside it lit, and the status line shows its keys |
| ctrl+t | a new tab, on the folder shown |
| ctrl+w | close the tab |
| `[`, `]`, alt+1..9 | the tab before / after, tab N |
| Esc | clear the filter, then the marks, back to the table; in a popup, close |
| `q` | quit (ctrl+c too, when there's nothing to copy) |

Mouse: click a row to select it, click it again to open, click a column
heading to sort by it (again to reverse), the wheel scrolls whichever
pane it's over, a click on a place goes there (a saved search: runs it).

Directories always come first, whatever the sort; names sort naturally
(`a2` before `a10`), and ties in size or time go by name. The table
follows the directory: a file created, removed or renamed shows up
within a moment (inotify). If the directory itself goes away, ctui-files
moves up to the nearest one still there.

## Searching

`/` opens a query in the status line (the same queries as the
[filter](#filtering)); Enter walks every folder below the one shown (Tab
first: below home) and the results replace the listing as they're found,
the header saying how far it got (`searching · 2140 folders · 37
found`). Esc stops the walk; ⌫ (or Esc once it's done) goes back to the
folder, its selection as it was.

The results have a Folder column (where each one is, from the start);
sort by any column. They are real files: open, mark, copy, cut, trash,
drag them out, preview them. `o` opens the selected one's folder with it
selected; `/` edits the query, ctrl+r runs it again (the results don't
follow changes on disk), `.` runs it again with hidden files. Pasting,
new folders and renaming wait for a folder (`o`). The pane shows the
first 20 000.

The walk stays on the start's drive, doesn't follow links to folders,
and leaves out hidden files, `node_modules` and `.git` (unless the search
starts inside one); `.` puts hidden files back. A folder it can't read
is counted, not an error.

Where the search starts: `in:music` (the folder part of the path from
there), `depth<3` (1 = right in it), `path:*/2024/*`.

### Files' own fields

Songs, pictures, videos, notes, PDFs and fonts can be searched by what
they say about themselves: a song's tags, length and format, a picture's
size and camera, a video's codec and frame rate, a note's front matter, a
PDF's title and pages, a font's family. These come from the files (the
`meta` plugin, read only for files whose name says they're one of
those), so they cost a file's opening each; put a cheap term first and
only those files are read (`ext:flac artist:boards` opens only the
FLACs). The results then show the fields as columns: a field only one
kind has brings that kind's along -- a song's Artist, Album and Length, a
photo's Camera and Taken, a video's Length, Vcodec and Height, a note's
Title and Tag, a PDF's Title, Author and Pages, a font's Family, Style
and Weight -- then those the query names; a field kinds share (`title`,
`length`, `width`, ...) brings only itself. Click one to sort by it.

| Query | Finds |
|---|---|
| `artist:boards`, `album:geogaddi`, `title:…`, `albumartist:…`, `composer:…`, `genre:ambient` | tags |
| `year>1999`, `date:1998`, `track:3`, `disc:2` | the date (as tagged; `year` its first four digits) and numbers |
| `length>5m`, `length:3:00..4:00` | how long it plays (`90`, `5m`, `1h30m`, `3:30`) |
| `codec:flac,opus`, `bits:24`, `samplerate>48000`, `channels>2`, `bitrate>900` | the format (bitrate in kbit/s; a lossless file's is its average) |
| `is:cover` | a song with a picture inside |
| `width>4000`, `height>=1080` | a picture's or video's size in pixels |
| `camera:nikon`, `lens:50mm`, `taken:2025-06`, `taken-age<30d`, `iso>3200` | a photo's EXIF (with ctui-rs built: the `pix` plugin) |
| `vcodec:av1,hevc`, `fps>=50`, `length>10m`, `codec:opus` | a video's codec (`h264 hevc av1 vp9 vp8 mpeg4 mjpeg prores ...`) and frames a second; `codec` its sound's |
| `title:…`, `author:ada`, `tag:recipe`, `date:2024`, `fm:"draft: true"` | a note's front matter (`tag` its tags and categories, `fm` any of its `key: value` lines); without a title, its first heading |
| `pages>100`, `author:…`, `title:…`, `tag:…`, `year>2020` | a PDF's Info (`tag` its keywords, the date its creation's) and page count |
| `family:"noto sans"`, `style:italic`, `weight>=600`, `glyphs>10000`, `is:variable` | a font's names (the typographic family when it has one), OS/2's weight class (400 regular, 700 bold) |

Formats read: MP3 (ID3v2.2-2.4 and ID3v1, its length from a Xing/VBRI
header or the bitrate), FLAC, Ogg Vorbis / Opus / FLAC / Speex, MP4 /
M4A (AAC, ALAC, fragmented files too), WAV, AIFF / AIFC, Monkey's Audio,
WavPack, Matroska audio (`.mka`), and APEv2 tags wherever they are; PNG,
JPEG, GIF, WebP and BMP sizes, and with pix a photo's camera details
(RAW files included); videos in MP4 / MOV / 3GP (fragmented too, an
encrypted track's codec), Matroska / WebM (its tags and a cover among
its attachments), AVI and ASF (WMV, WMA too); markdown's YAML (`---`) or TOML (`+++`) front
matter; PDFs (cross-reference tables and streams, object streams,
incremental updates; an encrypted one's pages only when it's
linearized); TrueType, OpenType, collections (the first face) and WOFF
(not WOFF2). `ctui-files --fields` lists every field. Without the
`meta` plugin (`~/.local/lib/ctui-wm/meta.so`, from `make install`) these
fields are missing: `--fields` says so on stderr, and a query naming one
fails with the same note, in the pane and on the command line.

### Tags

Any file or folder can carry tags, a rating and a comment of its own:
`t` edits them for the selection, or for the marked files at once.
They're kept in the file's extended attributes under the names Dolphin
uses (`user.xdg.tags`, `user.baloo.rating`, `user.xdg.comment`), so
Dolphin shows ctui-files' and the other way round, and they go along
with a rename, a move and ctui-files' copies.

The box: Tags (a comma list; Tab completes a tag already in use -- the
index's, the folder's), Rating (none to five stars), Comment (a line);
Enter saves. Over several files it shows the tags all of them share and
edits those: a tag added goes onto each, one taken out comes off each,
their other tags stay; a rating or comment they don't agree on shows as
mixed and is left alone unless changed. The preview shows a file's
stars, tags and comment.

| Query | Finds |
|---|---|
| `tag:recipe` | a file tagged so -- and a note whose front matter lists it (a tag is a tag) |
| `is:tagged`, `-is:tagged` | files with tags of their own, or without |
| `rating>=4`, `rating:5` | by stars (Dolphin's half stars rounded up) |
| `comment:todo` | by comment |

A file system without user attributes (FAT, exFAT, some network or FUSE
ones) keeps none: the box says so. An index answers these too; tags set
in ctui-files reach it at once (through its change file), ones set by
another program (Dolphin, `setfattr`) after its next rebuild.

What was read is kept for the next search in
`~/.cache/ctui-files/meta.ndjson` (`$XDG_CACHE_HOME`): a line per file
with its path, size and modification time to the nanosecond, then its
fields as `--format=json` writes them (`jq` reads it). A file whose size
or time changed is read again; one that couldn't be read is kept too, so
it isn't opened every time; covers aren't kept. The second search over
the nvme drive's 65 000 songs, pictures, videos and documents took 1.2 s
instead of 23 s (the cache, 18 MB, loads in about 60 ms). It tidies
itself when most of it is old lines, and is started afresh when the
`meta` plugin reads differently (a newer version); deleting it is always
safe. `--no-cache` reads every file instead.

### The search form

`F` opens a form that writes the query for you:

| Row | Adds |
|---|---|
| Name | its words: parts of the name (typed as they are: `re:` is a word here, not a field) |
| Type | `type:audio`, `type:image`, ..., `is:dir`, a font's suffixes |
| (the type's own) | a song's Artist, Album, Title, Genre, Year, Length; a picture's Camera, Lens, Taken, Width, Height; a video's, a note's, a document's, a font's: `artist:"…"` for text, and a number or date as typed (`>1999`, `1990..1999`, `<5m`) |
| More fields | the type's other fields (a song's album artist, composer, track, disc, codec, bitrate, sample rate, channels, bits, cover; a photo's ISO, ...), each with its line of help; an on/off one (a cover, a variable font) as any / yes / no |
| Size | `is:empty`, `size<100K` ... `size>1G` |
| Modified | `age<1d` (today) ... `age>1y` |
| Where | here (the folder shown, or where the results searched) or home |
| Also | any more query, as `/` takes it (grouped when it has an `OR`) |

A choice (Type, Size, ...) steps with ← →; Space or a click drops its
list of every option (↑ ↓ or a letter pick, Enter takes, Esc closes).
The query it builds shows under the rows as you go (Also completes field
names, as below); Enter (on any row
but a button) or Search runs it, the same as typing it after `/`, so `/`
then shows it to edit. `F` over results it made brings its rows back; over
a query typed by hand, that query starts in "Also". The type's own rows
need the `meta` plugin (without it there are none).

### Completing field names

While typing a query -- after `/`, in the filter (ctrl+f) or the form's
Also -- a list under the word at the cursor shows the field names that
start with it (then those holding it), each with its line of help: `bi`
lists `bitrate` and `bits`, `is:` the on/off ones. ↑↓ pick, Tab writes it
(`artist:` for a text field, `bitrate` for a number -- its `>900` or
`:24` is yours to add -- `is:cover` for an on/off one, a `-` before it
kept); Esc does what it does in the entry, the list going with it. With
the list away, Tab in `/` still switches between the folder and home.

### Saved searches

Save... in the form, or ctrl+s over any search's results, asks a name and
keeps the search -- its query and where it starts -- under **Searches** in
the side panel. Enter (or a click) there runs it again; the side panel
marks it while its results are shown. Saving under a name that's there
changes that one. Delete (or `d`) on one removes it, after asking (no file
is touched).

They live in `~/.config/ctui-files/searches.json` (`$XDG_CONFIG_HOME`), a
list you can edit by hand (comments allowed); a folder under home is
written `~/...`. Each save writes the whole file anew and keeps the one
before as `searches.json.bak`.

### From the command line

The same search, without the screen, streams its results as it finds
them (`| head` stops it):

```sh
ctui-files --search 'ext:flac artist' ~/Music          # paths, a line each
ctui-files --search --format=paths0 'size>1G' | xargs -0 du -h
ctui-files --search --format=json 'age<7d' .           # a JSON object per line
ctui-files --search --sort=-size --limit=10 'is:empty OR size>100M'
ctui-files --search --format=json 'artist:boards' ~/Music  # with artist
ctui-files --search --sort=-bitrate 'codec:flac' ~/Music
ctui-files --meta song.flac photo.jpg                  # every field it has
ctui-files --fields                                    # the fields
```

Options: `--format=paths|paths0|json`, `--fields=a,b` (added to the JSON
lines; default: those the query names), `--hidden`, `--limit=N`,
`--sort=F[,-F]` (waits for the whole walk), `--progress` (JSON
`{"progress":{...}}` lines), `--scope=home`, `--no-cache` (above),
`--no-index` / `--index` (below). A
JSON line has `path`, `size`, `mtime`, `mode`, `mime`, and `dir` /
`link` / `broken` / `exec` when true (`--fields` doesn't add them twice);
new keys may be added, none renamed. The exit status is
grep's: 0 found, 1 nothing, 2 an error (a query's mistake says its
column on stderr).

### The index

`ctui-files --index-rebuild [DIR...]` writes every entry below the
folders given (default: the ones indexed last time, else `$HOME`) into
`~/.cache/ctui-files/index.json` (`$XDG_CACHE_HOME`): names, folders,
sizes, dates, modes, and meta's fields for the files outside
dot-folders (through the fields cache above). Hidden entries are in;
`node_modules` and `.git` aren't; [tags](#tags) are read for every
entry. `--no-meta` leaves the fields out,
`--no-cache` reads every file's. `ctui-files --index-info` says what's
in it and how long reading each part takes.

```sh
ctui-files --index-rebuild ~ /run/media/me/drive
ctui-files --index-info
jq '.dirs[] | select(.[0] == -1) | .[1]' ~/.cache/ctui-files/index.json  # the roots
```

A search below an indexed folder (`/`, the form, saved searches,
`--search`) is answered from it when the folder is big -- about a 32nd
of the index, and at least 2048 entries; smaller ones are walked,
which is quicker there. The answer is the walk's: the same entries in
the same order, then what's new since the rebuild. Every match is
checked against the file first: a file gone since isn't shown, a
changed one is matched as it is now. Then every folder below the start
is checked: one whose date changed (an entry added, removed or renamed
in it) is read again, and what's new in it -- a new folder with all
that's in it -- is matched and shown after the rest. What a search
finds changed is noted in `index.changes` beside the index -- each
changed folder's new entries and the ones gone, a new folder's
everything -- and the next search takes a folder still as noted from
there instead of reading it again. Once it names more than a 20th of
the indexed folders, the next ctui-files window rebuilds the index in
the background (`I` does it any time).
What the dates don't show: a file that grew or changed without being
replaced still matches as the index has it (`size>1G` misses a file
that's grown past 1 GB since). Media fields of files in
dot-folders aren't in the index: a `--hidden` search on them reads
those files (through the fields cache). `--search --no-index` always
walks, `--search --index` uses the index wherever it holds the folder.

It's JSON in sections (the first line says where each starts, and
which folders it holds), rewritten whole by a rebuild: a new file beside
the old one, read back and checked, then renamed over it; two rebuilds
at once: the second says so and stops. An index that can't be read
(broken, or from an older ctui-files) is walked around meanwhile and
rebuilt, of the same folders, when a ctui-files window next opens.

## Filtering

The filter (ctrl+f) takes a query over the folder's entries; plain words
are parts of the name, any case, and the table narrows as you type.

| Query | Shows |
|---|---|
| `report 2026` | names with both words in them |
| `"two words"` | names with the phrase |
| `ext:flac,mp3` | those suffixes |
| `name:IMG_*.jpg` | names matching a glob (`*` any run, `?` one character) |
| `type:audio` | a kind, by the name's type: `audio image video text code doc archive dir` |
| `mime:image/*` | the MIME type itself (a glob too) |
| `size>10M`, `size:1M..50M` | sizes (`K M G T`, in 1024s; a range includes both ends) |
| `age<7d`, `age>1y` | changed in the last 7 days, over a year ago (`s m h d w mo y`) |
| `modified>2026-01`, `modified:2025` | changed after January 2026, in 2025 (a date stands for its whole year, month, day or minute) |
| `is:dir`, `is:link`, `is:exec`, `is:broken`, `is:empty`, `is:hidden` | flags |
| `-word`, `NOT`, `OR`, `( )` | the opposite, either, grouping (`a b` is both) |
| `size GREATER 1M`, `name HAS x`, `ext IS png` | the same in words (ctui-mus's) |

Something that isn't a query (`re: notes`: there's no field `re`) is
taken as text in the name.

Colours: directories blue, links cyan, broken links red, executables
green; the rest come from the config's `"apps"` colours (see
[The config file](config.md)).

## The preview

A few lines about the selection (its MIME type and size, permissions,
modified time; where a link points), then:

- a directory: the names in it;
- a text file (by its type, or any file without a NUL byte in its first
  64 KB): its head, wrapped, cut at the last whole line;
- a markdown file (`.md`, `.markdown`) or a web page (`.html`, `.htm`):
  formatted, as a browser or GitHub shows it: headings, **bold**,
  *italics*, lists and task lists, quotes, code on a grey panel, tables
  drawn with lines, links underlined, images as their `[alt text]`;
- in kitty, a picture of an image, an SVG, a PDF's first page, a
  video's frame at 3 s or a song's cover (below);
- anything else: just the lines about it.

Pictures come from the thumbnail cache nautilus and dolphin share
(`~/.cache/thumbnails`), so what they've seen shows at once. A missing
one is made in the background (a moment's "making a preview…") with
ImageMagick (`magick`), `rsvg-convert`, `pdftoppm` or `ffmpeg`, whichever
the file needs, and kept there for them too. A small PNG shows as it is.
Outside kitty the preview stays text.

With ctui-rs built (the `pix` plugin, `../ctui-rs`), pictures are made by
ctui-files itself instead, three to four times faster than `magick`:
camera RAW files (their own preview, CR3 included), JPEG XL, PSD, TIFF,
BMP, JPEG / PNG / WebP / GIF, using a photo's embedded preview when it
has a big enough one. What it can't read (AVIF, HEIC, a fax TIFF, ...)
still goes to `magick`. A photo's camera details show as a third line
under the file's: model, lens, exposure, aperture, ISO, focal length and
when it was taken.

A song's lines say what its tags and format do: artist and title,
album, year, track and disc, genre and composer, then its length, codec,
bit depth, sample rate, channels and bitrate. Its cover (the picture
inside it) is its preview picture, kept in the same cache, as nautilus
keeps album art. A picture's lines add its size; a video's its title,
length, size, codec and frame rate, then its sound's; a note's and a
PDF's their title, author, date (a PDF's pages) and tags or keywords; a
font's its family and style, weight and glyphs.

In a formatted preview (Tab to it), `n` and `p` select the next and
previous link, and Enter opens it: a web address in your browser, a
file it names (`other.md`, `docs/`) from the previewed file's folder with
its usual app. A click on a link opens it too.

## Places

- **Places**: home, the XDG user directories that exist
  (`~/.config/user-dirs.dirs`, without templates and public), the root,
  the trash.
- **Bookmarks**: GTK's bookmarks file (`~/.config/gtk-3.0/bookmarks`),
  the one nautilus and the file choosers share: add bookmarks there and
  they show up here. Only local (`file://`) ones.
- **Devices**: whatever is mounted under `/run/media`, `/media` or
  `/mnt` (a USB stick mounted from the devices widget, for one).
- **Searches**: the [saved searches](#saved-searches); Enter runs one,
  Delete removes it.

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

## Tabs

ctrl+t opens another tab on the folder shown, like the panels of Norton
Commander but any number of them (up to 9). With two or more, a row of
them sits under the path: `1 docs │ 2 ~ │ +`, the one shown as a bar.
Each keeps its own folder (an archive it's in too) and its selection;
marks stay with the tab they're made in only while it's shown. A click
on a tab shows it, a middle click closes it, `+` opens another; ctrl+w
closes the one shown, `[` `]` and alt+1..9 switch. Copying between two
tabs: `y` in one, `p` in the other.

## Drag and drop

In kitty 0.47 or newer (the terminal zones are kitty), files drag in and
out like in a graphical file manager, through kitty's drag and drop
protocol:

- **Out:** drag a file's row to another program (a browser's upload
  field, dolphin, an email) to hand it over as a copy. Dragging a marked
  row takes every marked file along.
- **In:** drop files from another program onto the list to copy them
  into the folder shown, onto a folder's row to copy them into that
  folder, or onto a place in the sidebar. Files dropped back into the
  folder they're in stay put. Nothing is taken in a trash, in the file
  chooser, or into a folder you can't write to.

Drops always copy (the job is the same as a paste's, with its progress
and conflict questions); moving is cut and paste. In other terminals
there is no drag and drop. A click on the selected row opens it when the
button comes up, so pressing on it and dragging starts a drag instead.
`CTUI_FILES_DEBUG=1 ctui-files` logs what goes back and forth with kitty
(to `~/.local/state/ctui-wm/apps/files.log`), for when a drag doesn't
start.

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

## Archives

An archive opens like a folder: Enter on a `.zip`, `.tar` (plain or
`.gz`, `.bz2`, `.xz`, `.zst`, ...), `.7z`, `.rar`, `.iso`, `.jar`,
`.cpio` shows what's inside, and folders inside open the same way. The
path in the header runs on through the archive (`~/x/photos.zip/2024`);
←, h or Backspace at its top leaves it, the archive selected.

Inside, it's read-only:

| Key | Does |
|---|---|
| Enter | a folder: go in; a file: open it (a copy taken out first) |
| `X` | extract the marked entries (or the selection) into the folder the archive is in, with the progress box and the usual questions about names already there |
| `y` | copy them out, to paste anywhere else |
| ctrl+r | read the archive again |

The preview shows small files (up to 1 MB, from archives up to 100 MB)
as usual, and dragging a row out hands over a copy. Files taken out for
opening, copying or dragging wait in `~/.cache/ctui-files/` until
ctui-files quits. Reading archives needs libarchive, loaded (as the
`archive` plugin) only once one is opened; a file that isn't readable
as one simply opens with its app.

## The trash

"Trash" in the sidebar shows what's been moved to the trash (the home
trash, the one nautilus shows too), with when each item was deleted and,
in the preview, where it came from.

| Key | Does |
|---|---|
| `u` | restore the marked items (or the selection) where they came from; a taken name gets a free one (`a (2).txt`), a folder that's gone is made again |
| `D`, `d`, Delete | delete for good (asks first) |
| `E` | empty the trash (asks first) |
| `y` | copy out (paste somewhere else) |

Pasting, new folders and renaming don't work in there.

Files trashed on another drive stay on it, in that drive's own trash
(`.Trash-UID` or `.Trash/UID` at its top, as nautilus and dolphin do
it). Each such trash with something in it gets its own "Trash on NAME"
entry under Places (NAME: where the drive is mounted), and works like
the home one: restore puts files back on that drive, empty empties just
that trash.

## As your file manager

Two switches make ctui-files the desktop's file manager; nautilus stays
installed, and each is one line to undo.

- **Folders** (the devices widget's "Open", `ctui-wm open DIR`, other
  apps opening a folder): make it the default for `inode/directory`:
  `xdg-mime default ctui-files.desktop inode/directory` (back:
  `xdg-mime default org.gnome.Nautilus.desktop inode/directory`).
- **"Show in folder"** (browsers' downloads, other apps): `"files":
  {"manager": true}` in the config ([config](config.md#files)). The
  supervisor then owns `org.freedesktop.FileManager1` and opens ctui-files
  in a new tab of the terminal zone, in the folder, with the file
  selected. Run by hand, `ctui-files FILE` does the same.

## As the file chooser

With `"files": {"chooser": true}` the supervisor serves the file chooser
portal: when an app asks "Open" or "Save as" through xdg-desktop-portal
(Firefox and Chromium uploads and downloads, GTK and Qt apps), ctui-files
opens as a popup in the middle of the screen. To have the portal use it,
`make install` puts `ctui-wm.portal` in
`~/.local/share/xdg-desktop-portal/portals/`, and one line in your
portals config picks it (`~/.config/xdg-desktop-portal/portals.conf`,
and `river-portals.conf` if you have one: that one wins under river):

    [preferred]
    org.freedesktop.impl.portal.FileChooser=ctui-wm

then `systemctl --user restart xdg-desktop-portal`. Back to KDE's dialog:
`=kde` on that line.

The popup is framed like the other popups (the config's `"popups"`:
`border`, `color`, `rounded`). In it the header shows what the app asked
("Save the report")
and the folder; the footer the accept and cancel buttons (click them, or
the keys):

| Key | Does |
|---|---|
| Enter | open: a file picks it, a folder goes in; save: saves (on a file under its name, asking before replacing it; on a folder into the one shown) |
| →, `l` | a folder: go in (the way in while saving) |
| ctrl+s, F10 | accept: the selection (open), the marked files (open several), this folder (choosing a folder), the name typed (save) |
| Space | mark (when the app takes several files) |
| `f` | the next of the app's filters ("Images", ..., "All files"); the header shows which |
| `n`, F7 | new folder |
| Tab | between the list and the name (save) |
| `/`, `F` | search below the folder (or home), the form, saved searches in the side panel |
| Esc | cancel (in search results: back to the folder first) |

Saving asks before replacing a file. Browsing works as usual (places,
the filter with ctrl+f, hidden files with `.`); copying, moving and
deleting don't, in a chooser. Searching does: in its results Enter picks a
file (open), ctrl+s picks the selected folder (choosing a folder), and
while saving Enter goes to the selected result's folder (a folder's: into
it), the name typed kept, to save there. Without ctui-wm running, `ctui-files
--chooser=open|open-multiple|dir|save|save-files [DIR]` prints the
picked paths, one per line (exit 1: cancelled), for scripts;
`--chooser-out=FILE` writes them into FILE instead (how the other
built-in apps, ctui-audio's open and save, run it in their own terminal).

## Options

- `--popup`: overlay mode (Esc on the table closes it).
- `--link=FD`: drawn by ctui-host over the link on FD instead of in a
  terminal (the supervisor's, for the portal's popup).
- `--config=PATH`: another ctui-wm config (for its `"apps"` colours).

The log goes to `~/.local/state/ctui-wm/apps/files.log`.

