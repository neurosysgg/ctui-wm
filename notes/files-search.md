# Rich search in ctui-files: study

Session 197 (2026-10-11), the user's ask: "rich search in ctui-files
(filters, search by mime-type, by tags for audio, maybe even content,
etc) => based off of existing ctui-mus work?". Surveyed and planned;
the items and their order agreed, the user's calls under "Decisions".
f0 and f1 built in session 198, f2 in 201, f3 and f4 in 202 (below,
"Steps").

## Where it stands (surveyed, session 197)

**ctui-files** (apps/files, ~7400 lines; tests/files*_test.c ~1070):
- **The only search** is `/`, a case-insensitive substring of the name
  over the folder already loaded: `filter[256]` in `CTUI_WM_FILES_DIR`
  (apps/files/dir.h:38), applied in `ctui_wm_files_view()` (dir.c:249,
  `strcasestr`) on every key (ui/input.c `filter_key()`), cleared on
  navigation, kept over a same-folder reload. Nothing recursive and no
  results view. The chooser's footer says "/ search", but it is the
  same filter. The chooser's `f` cycles portal filters (MIME patterns
  become globs from globs2, chooser.c, fnmatch).
- **Entries** (`CTUI_WM_FILE`, dir.h:15) hold name, size, mtime, mode,
  is_dir/link/broken/exec. No type. The listing is `readdir` +
  `fstatat`, synchronous.
- **Types** come from src/xdg/mime.c (593 lines, no libmagic): globs2
  weights, then a text sniff of the first 1 KB. It **re-reads globs2 on
  every call** (`slurp()` in `glob_type()`), which is fine for one
  preview and too slow for 100k files. The icons cache types per kind
  (suffix).
- **Metadata**: only a photo's camera line, through pix's `meta_json`
  (src/base/plugin.h:474, JSON with make/model/lens/capture_time/iso/
  gps/...), read on the UI thread. **No audio tags** anywhere in
  ctui-files. The preview shows text heads, md/html formatted and
  thumbnails (image/svg/pdf/video).
- **Background work** is done in **forked children, not threads**:
  copy/move/trash (ops.c, a line protocol on a pipe: `T P C E A D`,
  SIGTERM cancels, one job at a time, the box after 300 ms) and
  thumbnails (`ctui-files --thumb`, `ctui_io_watch`). One
  non-recursive inotify watch on the current folder.
- No index or xattrs anywhere, and no locate/fd/rg use. Baloo was left
  out on purpose (docs/resources.md:312; HISTORY: baloo_file 442 MB).

**ctui-mus** (~/Projects/ctui-mus, m6 of mus_overhaul.md, built):
- **Tag readers, all our own** apart from container/codec libraries.
  They run inside each decoder's `open()` (no standalone tag API):
  `mus_playlist_info_load(path, MUS_TRACK_INFO*)` with a
  tags-only open.
  - ID3v2.3/2.4: `decoders/id3.c` (354 lines, `mus_id3v2_parse` on a
    buffer: a clean lift). Also used for WAV/AIFF id3 chunks.
  - FLAC through libFLAC's metadata blocks, our Vorbis-comment and
    PICTURE handling (flac.c:76-130).
  - Ogg/Opus comments: our own parse, but the plugin opens with
    libopusfile/libvorbisfile.
  - MP4 ilst: our own (`plugins/m4a/mp4.c`).
  - APEv2: our own (`plugins/ape/apefile.c`).
  - WAV LIST/INFO, AIFF NAME/AUTH, CUE.
  - `tagtext.h`: UTF-8, else cp1252.
  - Fields: title, artist, album, album_artist, genre, date,
    track/disc, bitrate, duration, codec, sample format, replaygain,
    cover. **Not** sample rate or channels (in `MUS_AUDIO_FORMAT`), and
    not composer, comment or MusicBrainz IDs.
  - Fuzzed through the decoder targets.
- **Library index** (`src/library/`, headless, no ctui):
  - A recursive walk with mtime(+ns)+size reuse and a readers-version
    stamp that forces a re-read.
  - An immutable, refcounted index published by a scanner thread.
  - inotify on every folder (up to 8192), a rescan after 1 s of quiet.
  - The cache is JSON in `$XDG_CACHE_HOME/ctui-mus/library.json`
    (7152 tracks = 3 MB).
- **Query language** (`src/library/query.c`, 607 lines): a foobar2000
  subset.
  - `FIELD HAS/IS/GREATER/LESS/MISSING/PRESENT x`, bare words over the
    text fields, `AND OR NOT ()`, `SORT BY`. Keywords only in capitals.
  - Fields come from the formatting fields (`src/fmt/fields.c`).
  - Recursive descent over a node array; evaluation is a linear scan
    (no inverted index).
  - Case folding is ASCII only. The sort uses a static `g_sorting`
    (qsort without a context), and the scratch lives in the query, so
    one query per thread.
  - Fuzzed (3.8M runs), 28 test cases.

**This machine** (warm cache, session 197):
- Files: 483k under ~ (`find -xdev`: 140 ms); 108k not under a
  dot-folder (205 ms); 56 node_modules and 85 .git trees.
- `fd` walks ~ in 26 ms (hidden and .gitignored left out).
- `rg -l` over ~/Projects: 72 ms.
- `plocate`: 7 ms for a name query. Its DB is the system's (daily
  timer, root-owned, the binary setgid `locate`; it only returns paths
  the caller may see).
- `file`/libmagic 5.48 is installed. Baloo and tinysparql are installed
  but not running.
- ~/Music: 6 GB, 115 flac, 54 wav, 9 mp3.


## Decisions (user, session 197)

1. **The query engine moves to ctui**: ctui-mus's `query.c` made
   generic, used by ctui-mus and ctui-files.
2. **Tags-only readers in ctui-wm's `plugins/meta`**, without codec
   libraries. The same pattern covers **every kind of file that has
   fields of its own** to query or show: images, videos, markdown, and
   so on ("Field providers" below).
3. **Content search is deferred** until it's actually needed (the
   former f2 is out of the steps; its notes stay under "Deferred").
4. **`/` is the search** (recursive). Its results **take the main
   pane** in place of the folder's listing. **`ctrl+f` is the folder
   filter** (today's `/`, taking the same queries).
5. **`ctui-files --search` is a standalone CLI**: it can be called on
   its own and streams its results, so other places can use it (the
   user: "I see potential in integrating this deeper/elsewhere"). The
   UI runs the same command as its child.
6. **f6, an index of our own** (asked after the measurements): the
   files and their fields in one sectioned JSON file, parsed only where
   a query looks, with arbitrary tags (xattrs). It replaces plocate for
   the roots chosen. Its three open risks are **the user's to think
   through first**: they will bring their own suggestions when the work
   starts ("f6", "Risks").
7. **`age` and `modified` are one field** (session 198, on the
   review's catch that `modified<7d` meant "newer" while
   `modified<2026-01-01` meant "older"): `age<7d` reads as an age,
   `modified>2026-01-01` as a date, and both become one comparison on
   the mtime underneath (`age<7d` = `modified>now-7d`). `modified:7d`
   is a parse error that names `age:`. Likewise `taken` /
   `taken-age` for a photo's capture time.
8. **f4 shrunk** (session 198): the record reader and meta.ndjson only.
   The plocate "everywhere" scope is dropped: plocate doesn't see the
   nvme drive, and f6 covers the chosen roots. `/` beyond the roots can
   come back with f6 if it's ever wanted.
9. **Plugins may use plugins** (session 198, for meta's image provider
   over pix): declared, never loaded by hand. A plugin lists the
   plugins it uses (a new `uses` slot: names, each required or
   optional); `ctui_wm_plugin_load()` loads them first (depth first, a
   cycle or a missing required one fails the load with the chain in
   the message), and hands them over through a `bind` slot before
   `init`. Not supported before: no plugin loaded another, and an app
   isn't linked -rdynamic, so a plugin can't call the host's loader
   itself. Tested in plugin_test with fake plugins (a chain, a missing
   optional one, a missing required one, a cycle). Built in f2.

The items and their order (f0 onwards) are agreed.

## What it would look like

**One query, two reaches.**
- **`/` searches** below the current folder, recursively. The query
  field opens in the status line, and on Enter **the results replace
  the listing in the main pane**. The tab's path line reads "search:
  ~/Music · artist:boards" and the side panel stays as it is.
- The results stream in as they are found. The status line shows
  "searching · 2 140 folders · 37 found", and Esc stops the walk.
  Backspace/`-` (or Esc once it's done) goes back to the folder, with
  the selection where it was. `/` again edits the query and re-runs it.
- **`ctrl+f` filters** the folder already listed, at once on every key
  as today's `/` does, with the same query syntax. Plain text still
  means a name substring.
- The chooser gets both. Its footer's "/ search" then means what it
  says.

**Query syntax**: short `field:value` forms for typing, with ctui's
engine underneath (`artist HAS x` and `artist:x` are the same).

| form | means |
|---|---|
| `word other` | name contains both (as today, any case) |
| `"two words"` | a phrase |
| `-word`, `NOT`, `OR`, `( )` | logic (as ctui-mus) |
| `type:audio` / `image video text doc archive code dir` | a category from the MIME type (a table over globs2's major types + a few) |
| `mime:image/png`, `mime:image/*` | the MIME type itself (glob) |
| `ext:flac,mp3` | the suffix |
| `size>10M`, `size:1M..50M` | size with units |
| `age<7d`, `modified>2026-01-01` | age or date: both compare the mtime |
| `in:Music`, `depth<3` | where the file sits |
| `is:link is:exec is:broken is:empty is:hidden` | flags |
| `artist:boards album:… year>1999 length>5m codec:flac bitrate>900` | audio fields |
| `camera:nikon lens:… taken>2025 iso>3200 width>4000` | image fields |
| `length>10m height>=1080 vcodec:av1` | video fields (a later provider) |
| `tag:recipe title:…` | markdown front matter (a later provider) |
| `SORT BY size DESCENDING` | as in ctui-mus (the CLI's `--sort` too) |

**The results pane.**
- Columns: Name, Folder (relative to where the search started), Size,
  Modified. Then the fields the query names: `artist:` brings Artist,
  Album and Length; `camera:` brings Camera and Taken.
- Sort by any column.
- Every operation works on the results (they are real paths): copy,
  move, trash, drag out, open, and "open the folder", which jumps there
  with the file selected.
- The preview grows a **fields card** from the same providers: an
  audio file's tags, length, codec and cover; a photo's camera line and
  size; later, a video's length and resolution, a markdown file's front
  matter.

**Scopes** (chips over the results, a key cycles them):
- **this folder ↓** (the default)
- **home**
- (**everywhere**, plocate's database: dropped, decision 8; f6's
  roots instead.)

**The form** (f5): `F` over the results opens a ctui form with Type,
Size, Modified and the kind's fields. It writes the query text, so what
it builds can be seen and edited. Saved searches go in the side panel
as places.

## The CLI: `ctui-files --search`

The search is a command first and a pane second: the UI's child is
this same command, so whatever it can do, scripts and other apps can.

```sh
ctui-files --search [OPTIONS] QUERY [DIR...]
  DIR...              where to start (default: .); --scope=home|everywhere instead
  --format=paths      one path per line (default; relative to DIR, as fd does)
  --format=paths0     NUL-separated (xargs -0)
  --format=json       NDJSON, a line per result as it's found:
                      {"path":..,"size":..,"mtime":..,"type":"audio/flac", + --fields}
  --fields=a,b        the fields to add to each json line (default: those the query names)
  --hidden            dot-files and dot-folders too (default: as the listing's toggle, off)
  --limit=N           stop after N results
  --sort=FIELD[,-F]   sorted output (waits for the whole walk; not streamed)
  --progress          also print {"progress":{"folders":..,"found":..}} lines (json only)
ctui-files --meta FILE...     every field the providers read, json (debugging, scripts)
ctui-files --fields [KIND]    the queryable fields: name, kind, type, a line of help
```

- **Streamed**: each result is written and flushed as it's found. `|
  head` stops the walk (SIGPIPE ends it quietly). The exit status is
  grep's: 0 found, 1 nothing, 2 a bad query or folder; the parse error
  goes to stderr with its column.
- **No terminal needed**: it runs before `ctui_wm_appshell_init`, the
  way `--thumb` does (ui/main.c:113). It links no screen code; the
  search itself lives in `apps/files/search*.c` (logic, linked into the
  tests).
- **The UI over it**: the pane spawns `ctui-files --search
  --format=json --progress ...` and reads the lines through
  `ctui_io_watch` (the pattern of ops.c and `--thumb`). One code path,
  so the CLI is exercised with every search in the pane. SIGTERM
  cancels.
- **Elsewhere, later** (not planned, the user's "potential"): the
  launcher (a `f QUERY` prefix), ctui-remote (find a file from the
  phone), ctui-mus (pick folders or files by tags), a portal-chooser
  query, ctui-web's file input, shell scripts.

## Pieces

- **The query engine in ctui** (decision 1): ctui-mus's `query.c` made
  generic. The app supplies a field table (name, kind:
  text/number/size/duration/date/flag, and a getter `(record, field) ->
  value`); the engine parses, evaluates and sorts. Fixes on the way:
  - `qsort_r` instead of `g_sorting`.
  - The scratch per evaluation, so it is thread-safe.
  - UTF-8 case folding.
  - Typed comparisons (size units, durations, dates).
  - The `field:value` / `>` / `<` / `-` shorthand next to the foobar
    keywords.

  It also says which fields a query uses, so the search knows what to
  read and what columns to show, and it orders the AND terms by a cost
  the app gives per field. ctui-mus moves onto it (its query box in m7
  and its autoplaylists get the shorthand).
- **The walker** (`apps/files/search.c`): `openat`/`fdopendir`, no
  threads. Its defaults ("Open"):
  - One device (`-xdev`).
  - Symlinked folders not followed.
  - Dot-folders skipped unless `--hidden`.
  - `node_modules` and `.git` skipped unless the query's `in:` or the
    start folder is inside one.
  - Unreadable folders counted, not fatal.
- **Cheapest first**: the AND terms in cost order: name and flags, then
  stat fields, then type by glob, then provider fields (these open the
  file). `ext:flac artist:x` therefore stats every file but opens only
  the flacs.
- **Types at speed**: mime.c reads globs2 once into a table (hashed
  exact globs and suffixes, a list for the rest), shared by the icons,
  the chooser and the search. The text sniff runs only when a query asks
  for `type:text`/`code` and the name says nothing. libmagic stays out.
- **Field providers** (decision 2; `plugins/meta`, a new `meta` slot
  appended to the plugin vtable): one provider per kind. Each one
  declares:
  - the MIME types and suffixes it takes;
  - its fields (name, kind, help line; what `--fields` lists);
  - `read(fd, path, record)`, which fills typed key/values (not a fixed
    struct: kinds differ) and an optional cover/thumbnail.

  Shared names where they mean the same thing: `title`, `artist` /
  `author`, `date`, `length`, `width` / `height`, so `title:` matches a
  song, a markdown file or (later) a PDF alike. Every provider reads
  only the header bytes it needs, with a cap on any block (a 100 MB
  APIC), and gets a fuzz target with seeds from day one. Loaded only by
  the search child and by the preview when it shows a card; the UI's
  listing never loads it. The providers:
  - **audio** (f2): ported from ctui-mus: ID3v2 (+ ID3v1 at the tail),
    APEv2, WAV/AIFF chunks, MP4 ilst, `tagtext.h`. Written plainly:
    FLAC's Vorbis-comment and PICTURE blocks, the Ogg comment header
    (Vorbis/Opus), so no libFLAC or libopusfile. Fields as ctui-mus's
    plus sample rate and channels. Seeds from ctui-mus's
    `tools/fuzz/seeds/`.
  - **image** (f2): pix's `meta_json` (EXIF summary, dimensions), with
    the PNG/JPEG/WebP size read plainly when pix is missing (built
    without ctui-rs). pix comes through decision 9: meta declares it
    optional in `uses`, so the loader brings it in and meta is told.
  - **video** (f3): MP4's moov (mvhd/tkhd/stsd; mp4.c already walks
    it) and Matroska's EBML header (duration, tracks, codecs,
    resolution). No ffprobe.
  - **markdown** (f3): YAML front matter (`title`, `tags`, `date`, any
    key as `fm.KEY`), the first heading as `title` without one.
  - **later, each when wanted**: PDF's Info dict and page count, fonts
    (name/family), office documents (docx/odt metadata through the
    archive plugin), torrents.
- **A field cache** (f4): what the providers read, kept in
  `$XDG_CACHE_HOME/ctui-files/meta.ndjson`, keyed by path + mtime(ns) +
  size + a readers version (ctui-mus's library.json scheme). Its lines
  are **the same records `--format=json` prints**, so `jq` reads it. A
  second `artist:` search over ~/Music is then a walk plus lookups.
  Fields only: names come from the walk, which is faster than any name
  index read back (see "How big an index gets"). No indexer daemon and
  no inotify crawl: the cost Baloo was dropped for.
- **A record reader** (f4, ctui work: `ctui/src/json/`): reads NDJSON
  lines straight into the caller's fixed records plus one string arena.
  No tree and no allocation per value. A text term of the query is first
  looked for in the raw line with `memmem`, so only lines that could
  match are parsed. This is notes/json-cache-engine.md's scalar first
  version and its "NDJSON prefilter" mode, with a user at last.

## How big an index gets (measured, session 197)

What's on the second drive (`/mnt/data`, ext4, 937 GB
used):

| | files | folders | avg path | audio | images | md | video |
|---|---|---|---|---|---|---|---|
| `Downloads/` | 77 692 | 4 286 | 110 B | 7 651 | 5 787 | 163 | 108 |
| the whole drive | 640 312 (396k under dot-folders) | 45 951 | 101 B | 34 859 | 16 657 | 1 999 | 158 |

Walking it: a warm `find -xdev` takes 72 ms for Downloads and 0.58 s
for the drive. The first walk after a while (Python's scandir, a mostly
cold cache) took 17.5 s for the drive.

JSON made at those counts (realistic paths, ctui-mus's fields for
audio) and read with ctui's parser (`ctui_json_parse`: a DOM, about 80
B per node, an allocation per string). A throwaway bench in the
session's scratch, -O2, warm:

| JSON | size | parse | tree in RAM | free |
|---|---|---|---|---|
| fields cache, Downloads (7.6k audio) | 3.6 MB | 55 ms | +31 MB | 10 ms |
| fields cache, drive (35k audio) | 16.4 MB | 218 ms | +143 MB | 46 ms |
| every file (path, mtime, ns, size, type), Downloads | 13.5 MB | 129 ms | +78 MB | 22 ms |
| every file, drive | 112 MB | 1 048 ms | +645 MB | 198 ms |

On the same files:
- A scalar structural pass (in-string/escape state only, no SIMD):
  830-880 MB/s, i.e. 16 ms and 127 ms.
- `memmem` for a name: 2 ms and 15 ms.

What that says:
- **A name index doesn't pay while the cache is warm.** Reading back
  every file's entry through the DOM (1 s, 645 MB) is slower than
  walking the drive again (0.58 s). It would pay only on cold walks
  (17 s), and only with a reader that doesn't build a tree.
- **The fields cache is the index worth keeping**: 3.6-16 MB, a few
  hundred bytes per tagged file (ctui-mus measured 420 B per track).
  Through the DOM it already costs 55-220 ms and 30-140 MB, in the
  child that exits afterwards. Fine for Downloads, heavy for the drive.
- **A smarter parser, yes, the scalar kind**: the cost is the tree (an
  allocation per value, 6-9x the file in RAM), not the scanning. A
  record reader into fixed structs and an arena should land near the
  scalar pass's ~850 MB/s (the drive's fields cache in about 20 ms,
  its memory about its size), and the `memmem` prefilter skips most
  lines unparsed. SIMD (json-cache-engine.md's stage 1, 3-4x more) is
  not needed: that would win milliseconds behind a walk of hundreds.
- **plocate doesn't see that drive** (so its scope was dropped,
  decision 8): `plocate -c` finds nothing under
  `/run/media` (the system's updatedb leaves `/media`, `/mnt` and
  tmpfs-mounted trees out). The "everywhere" scope covers only `/`
  unless the drive is added to `/etc/updatedb.conf` (system config,
  the user's call) or we keep a name index of chosen roots ourselves
  (above: only worth it for cold walks, with the record reader).

## Pitfalls

- **Walking where it shouldn't**:
  - /proc, /sys, FUSE (gvfs, sshfs), network mounts and removable media
    under /run/media: one device by default; "everywhere" is plocate's
    DB, which already leaves them out.
  - Symlink loops: folders are not followed.
- **Huge folders**: 483k files under ~ against 108k outside
  dot-folders, so the hidden rule alone cuts the walk 4x.
- **Untrusted bytes**: every provider parses arbitrary files.
  Fuzzers and caps, as above (CLAUDE.md's rule for a new parser of
  outside input).
- **Results that change under us**: the inotify watch covers a folder,
  not the results. A result that's gone shows broken on the next
  action, and `ctrl+r` re-runs the search.
- **The keys changing**: `/` was the filter since session 59, and
  ctui-files' own hints, docs/ and the chooser footer change with it.
  Typing into the old filter by habit now starts a search, which is
  harmless (Esc goes back).
- **ctrl+f's plain text**: a word with `:`, `<`, `>` or a leading `-`
  is the only thing read as syntax, and a parse error falls back to
  plain text, so a name with a colon still filters.
- **The CLI as an interface**: once scripts or other apps use it, its
  formats are a contract. The json lines get a `"v":1` in `--fields`'
  output, and new keys are only added, never renamed.
- **ctui-mus compat**: the engine's move to ctui is ctui work (its
  checkout, tests, PROGRESS.md, push), then ctui-mus moves onto it in
  its own repo, with `tools/compat_mus.sh` after the ctui change as
  usual.

## Steps (agreed order; f6 added after)

- **f0, the groundwork** (built, session 198):
  - globs2 parsed once (mime.c): a lookup by name 134 us -> 0.98 us
    (the same answers over 60k real names); suffix and plain-name
    tables, the rest by fnmatch; read again when $XDG_DATA_* or a
    file's mtime changes (checked every 2 s). The chooser's MIME
    filters use the same table (`ctui_wm_mime_globs_of()`).
  - The query engine in ctui (`ctui/src/query/`, ctui 059dc29): the
    shorthand, typed values (sizes, lengths, dates as periods, ages as
    their date's range: decision 7), UTF-8 simple folding (generated
    table), AND terms by cost, the fields-used list, sorting without a
    global; libc only (`make query-alone`). Its fuzzer here
    (tools/fuzz/query.c) found folding twice changed an overlong NUL:
    fixed in ctui before the commit. ctui-mus onto it
    (`src/library/libquery.c`, a schema over the formatting fields;
    the narrow boundary exception, the user's call).
  - `ctrl+f` in ctui-files: the folder filter takes queries
    (apps/files/fields.c: name, ext, type, mime, size, modified/age,
    is:dir/link/exec/broken/empty/hidden); what doesn't parse is the
    name's text. `/` opens it too until f1.
- **f1, the search and its CLI** (built, session 198):
  - `ctui-files --search` (apps/files/search.c): `--format=paths|
    paths0|json` (the JSON key for the MIME type is `mime`; `type` is the
    categories field), `--fields`, `--hidden`, `--limit`, `--sort`
    (appended to the query as SORT BY), `--progress`, `--scope=home`,
    grep's exit codes, the error's column on stderr; `ctui-files
    --fields` lists the fields with a help line. Streams (`| head` ends
    it at once); all of ~ (112k entries) in 0.3 s, `ext:flac` over ~ in
    0.2 s.
  - The walker: breadth first over a queue of relative paths opened from
    the start's descriptor (no fds held per level), the start's device
    only, symlinked folders not followed, dot entries out unless
    `--hidden`, node_modules/.git out unless the start is inside one,
    unreadable folders counted.
  - The fields gained `path`, `in`, `depth`: a search's entries are
    `CTUI_WM_FILE`s named by their path from the start, so one schema
    serves the filter and the search (name/ext/type/hidden from the last
    part).
  - The pane (apps/files/ui/results.c): `/` opens the query (Tab: this
    folder / home), the child's JSON lines become a results listing
    (dir.h's `results`: entries named by relative path, a Folder column,
    by name = by the last part, by folder) shown in batches every
    120 ms, the counts in the header; everything that joins dir.path +
    name works on them (open, copy, trash, drag, preview). Esc stops,
    then goes back; ⌫/`-` back; `o` the result's folder with it
    selected; ctrl+r and the jobs' reloads run it again (results don't
    follow inotify); `.` again with hidden; paste / new folder / rename
    refused in results; navigating anywhere forgets them. The first
    20 000 shown. ctrl+f filters the results too.
  - Tests: tests/files_search_test.c (the walk's defaults, every option,
    exit codes, JSON, the child's argv and lines, the results' sorting);
    tools/screens/files.sh's `search` case (the `nav` case's filter is
    ctrl+f now). Not done: the chooser's footer still says "f filter"
    for its portal filters (right as it is).
- **f2, field providers: audio and image** (built, session 201):
  - Plugins using plugins (decision 9): `uses` (names, required or
    optional) and `bind` appended to the vtable; the loader loads them
    depth first, binds, then inits; a missing required one or a cycle
    fails with the chain ("deep_fail -> needs_gone -> gone: no
    gone.so"), an optional one missing is NULL. plugin_test over fakes
    built from one source (tests/plugins/fake.c, `-DFAKE_NAME`, linked
    `-Bsymbolic` like the real ones: without it their counters bound to
    the first one's). glibc keeps such .so files mapped after the last
    dlclose, so the tests assert the loader's state, not mappings.
  - The `meta` slot: ctui's query fields and values (one table for every
    kind: an AGE's `of` counts in it, the host offsets it), `kind(name,
    mime)` without I/O, `read(fd, ...)` by pread, a record of values and
    an optional cover. plugins/meta: one tag sink (Vorbis / APE names ->
    fields, DATE over YEAR, the first value of a list, cp1252 when not
    UTF-8) fed by our own readers: ID3v2.2-2.4 frame by frame (a cover
    not asked for is never read; unsynchronisation, extended headers,
    data-length indicators; stacked tags), ID3v1.1, MPEG frames
    (Xing/VBRI, else CBR), FLAC's blocks, Ogg's first packets (Vorbis,
    Opus, FLAC, Speex; a comment over pages; the last granule),
    MP4 (moov after mdat, esds' object type, ALAC's config, ilst, covr,
    mehd or the fragments' trun durations), WAV (INFO, an id3 chunk,
    Vorbis-in-WAV), AIFF/AIFC (80-bit rate), APEv2, Monkey's Audio
    (MAC/MACF, old and new headers), WavPack's block header; pictures'
    sizes plainly, EXIF through pix (`uses` it, optional). Only the audio
    types a reader takes are opened (FL Studio's .fst presets are
    audio/x-mod by name).
  - ctui-files: `CTUI_WM_FILES_FIELDS` (fields.h's fields + meta's; a
    record's file read once for all its fields), meta loaded the first
    time a query doesn't parse without it (the CLI, the filter, `/`) or
    a song / picture is previewed. `--meta FILE...`, `--fields` lists
    meta's; the results' columns (a song's field brings Artist, Album,
    Length, a photo's Camera, Taken, then those named; sortable), the
    child told `--fields`; the preview's card and a song's cover as its
    freedesktop thumbnail (made by `--thumb`: meta reads it, pix scales).
  - Tests: meta_test (22 fixtures from ctui-mus's seeds in
    tests/data/meta, cases built byte by byte, every fixture cut at
    every length), files_search_test (the real plugin over a scratch
    library), plugin_test; tools/fuzz/meta.c; tools/meta_sweep.py
    against ffprobe on real libraries.
  - Measured with it over ~ and the nvme drive (129k songs and
    pictures, ctui-mus's two library folders among them): read in 40 s
    (ASan build, warm), covers too in 10 s; ffprobe agreed on 67.6k
    before the fixes it led to (HISTORY.md session 201 lists them),
    and the rest that still differ are ffprobe's or out of reach. A
    search's cost is the walk plus the songs it opens: `artist:x` over
    ~/Music (185 files) in 0.05 s.
- **f3, more providers** (built, session 202, the user away: video,
  markdown and every "later" one but WOFF2):
  - Videos: MP4 / MOV / 3GP (mp4.c's trak reader shared with the
    audio: the first video track's sample entry -- coded size, codec,
    an encrypted track's codec from sinf/frma --, frames a second from
    its sample count, the length from mvhd, which counts edit lists;
    fragmented files' samples from their truns), Matroska / WebM
    (mkv.c: EBML elements a header at a time, Info, Tracks, global Tags
    -- an album-level TITLE is the album --, a cover among the
    Attachments, the SeekHead followed past the clusters; `.mka` as
    audio), AVI (riff.c: hdrl's strl streams). New fields `vcodec`,
    `fps`; `width` / `height` / `length` / `codec` (its sound's) shared.
  - Markdown (markdown.c): YAML or TOML front matter the plain way
    (top-level keys, flow and block lists, block scalars and nested
    maps left out), `title` / `author` / `date` / `tag` (tags,
    categories, keywords), every key's line in `fm` (`fm:"draft:
    true"`: the engine has no `fm.KEY` fields, so one text field holds
    them), the first heading without a title.
  - PDF (pdf.c, zlib): startxref, classic tables and 1.5's xref streams
    (PNG predictors), object streams, `/Prev` chains (a loop ended),
    indirect lengths and Info strings (Quartz's), PDFDocEncoding,
    UTF-16; `pages` from the page tree, else the linearization dict.
  - Fonts (font.c): sfnt's name (the typographic family over the legacy
    one, US English first), OS/2's weight, maxp's glyphs, fvar; TTC's
    first face, WOFF (zlib per table); `.otf` taken as a font although
    globs2 ties it with ODF's formula templates. WOFF2 (brotli) not read.
  - Office documents and EPUB (office.c: our own zip central directory
    + raw inflate, not the archive plugin -- one member wanted, no
    libarchive in the search child): docProps core.xml / app.xml,
    meta.xml, the OPF's Dublin Core. Torrents (torrent.c): name, files,
    `total`, the tracker's host.
  - ctui-files: the cards (a video's, note's, PDF's / document's,
    font's, torrent's) and the companion columns by a table of kinds: a
    field only one kind has brings its kind's (`fps` -> Length, Vcodec,
    Height), a shared one (`width`, `title`) only itself -- `height>=1080`
    no longer brings a photo's Camera.
  - Checked: tools/meta_sweep.py `--query 'type:video'` against ffprobe
    (187 videos: 175 agree; the rest WMV, MPEG-TS named .mp4, Bink, an
    Indeo fourcc), fonts against fontconfig's fc-scan (3567 of 3600: the
    33 are WOFF2), PDFs against pdfinfo (254 of 263: 5 where pdfinfo
    shows a UTF-8 author as mojibake, 3 encrypted with their page tree
    in encrypted object streams, a test file that isn't a PDF); the
    full sweep after the MP4 change: no song read differently.
  - ASF (asf.c, later in the session): WMV and WMA -- File Properties'
    length less the preroll, the streams' WAVEFORMATEX and
    BITMAPINFOHEADER, the Header Extension's frame times per stream,
    Content Description and WM/ tags, WM/Picture. The drive's WMVs agree
    with ffprobe.
  - Not done: WOFF2, MPEG-TS / PS, Bink.
- **f4, cache and reader** (built, session 202):
  - The record reader in ctui (`json/record.h`, ctui 51ba60b and four
    fixes the fuzzer found: raw control characters and bad escapes in
    strings stepped over, `\u0000`, a number longer than 64 bytes):
    1.1 GB/s on the 129k-line sweep output, where json.c's DOM is 4x
    slower. tools/fuzz/jsonrec.c checks it against json.c and reads the
    input as a cache file.
  - `apps/files/metacache.c`: `$XDG_CACHE_HOME/ctui-files/meta.ndjson`,
    a header (`{"ctui-files-meta":1,"version":V,"fields":N}`: the meta
    ops' new `version` slot), then a line per file keyed by its
    absolute path, size and mtime in ns; the fields as `--format=json`
    writes them; a file meta couldn't read kept without fields. Loaded
    whole and indexed by path (a hash over the key fields only), a hit
    parsed on demand; misses appended (O_APPEND, one write a line);
    compacted on close once superseded lines pass 1024 and a quarter of
    the entries (flock'd, a temporary file renamed, gone files dropped).
    Used by `--search` (so the `/` pane), not the preview (covers) nor
    ctrl+f; `--no-cache`; meta_sweep.py passes it.
  - Timings (warm page cache): `artist:a` over the drive's Downloads 0.73
    s -> 0.31 s (a walk alone is 0.15 s, typing 77k names by globs2
    another 0.15: the next cost to look at), ~/Music 13 -> 4 ms; every
    meta file on the drive (65k) 23.3 s to build, 1.17 s warm; the 17.7
    MB cache loads in ~56 ms. The `memmem` prefilter wasn't needed.
- **f5, the form and saved searches** (built, session 203):
  - The form (`F`; apps/files/formquery.c builds the text, ui/form.c
    the box over ctui's form widget): Name (its words, syntax in them
    quoted), Type (the categories, `is:dir`, a font's suffixes) and the
    type's own fields from meta (up to six: audio artist album title
    genre year length; image camera lens taken width height; video,
    text, document, font), Size, Modified (ages), Where (here / home),
    Also (more query, grouped when it holds an `OR`). The query shows
    under the rows; Enter on any row searches. `F` over the query it
    made keeps its rows, over a typed one puts it in Also -- nothing is
    parsed back from text (a typed query can say what no row can).
    Values: bare, else `"..."`, `'...'` when it holds a `"`; both
    quotes: the `"`s dropped (the engine has no escapes).
  - Saved searches (apps/files/saved.c): `~/.config/ctui-files/
    searches.json`, `[{"name","query","in"}]`, `in` as `~/...` under
    home, written whole through ctui's `ctui_json_edit_save` (temp +
    rename, `.bak`); 32 at most; the same name replaces. In the side
    panel as "Searches" (places.c: `search` = 1 + index, the group
    rebuilt on every change); Enter / a click runs one (its folder
    gone: said), the panel marks the one shown, Delete / `d` removes it
    after a confirm (Cancel the default). Save... in the form or
    ctrl+s over results asks the name (the query as a start).
  - The chooser: `/` already ran there; the footer drew over the query
    (fixed). In results a folder chooser's ctrl+s picks the selected
    folder, a save's Enter goes to the result's folder with the name
    kept (into a folder result), open works as before; its footer
    says so.
  - `--fields`, `--search` and the pane's error say when plugins/meta
    is missing (an install without it fell back to the plain fields
    quietly: session 203's report).
  - Tests: tests/files_form_test.c (every row, quoting, every choice
    parses, saved file round trip, hand-edited files, the side panel's
    group); tools/screens/files.sh's `form` case.
  - After the user tried it (same session): "More fields" in the form
    (formquery.c's second list per type; a flag as any / yes / no ->
    `is:x` / `-is:x`; the rows show the field's help line); field names
    completed while typing a query (apps/files/complete.c: the word at
    the cursor, prefix matches then substring ones, `is:` lists the
    flags; ui/complete.c draws the list for `/`, ctrl+f and Also; Tab
    writes `name:` for text, the bare name for the rest, `is:name ` for
    a flag); and ctui's form choices drop a list (ctui 690ab68: every
    app's forms -- ctui-settings, ctui-vms --; the files form's box is
    as tall as its longest list). Tests: files_form_test (57), the
    screens' `complete` case, settings' `dropdown` case.

- **f6, an index of our own** (~4-5 sessions; decision 6): below.

## f6: an index of our own (planned, session 197)

The aim: queries over the chosen roots (home, the nvme drive) answered
from one file in tens of milliseconds, with no plocate and no daemon,
and **arbitrarily tagged**: provider fields and the user's own tags as
queryable keys alike. It builds on f4's record reader and fields cache
(the cache becomes the index's field columns).

**The layout**: still JSON (`jq` reads it; a broken one is rebuilt),
cut into sections that a reader can jump to:

```
{"v":1,"at":{"dirs":[OFF,LEN],"names":[..],"col.size":[..],"col.artist":[..],"tag.recipe":[..],...},
 "dirs":   [[parent,"name",mtime], ...],            the folder tree: no path stored whole
 "files":  [[dir,"name"], ...],                     a file's id = its position
 "col.size":   [...],                               dense: one value per file
 "col.artist": {"ids":[...],"vals":[...]},          sparse: only the files that have it
 "tag.recipe": [ids...]}                            a posting list per tag
```

- The header `at` sits first (padded to a fixed size) with the byte
  offsets of every section. The reader mmaps the file and parses only
  the sections a query names, with f4's scalar reader.
- **The planner**: the engine's fields-used list (f0) picks the
  sections, and its cost order picks the sequence. Posting lists and
  sparse columns come first and give a candidate set (a bitset: 640k
  files = 80 KB). The dense columns are then read only at those ids.
- Names: `memmem` over the names section (the drive's ~15 MB, a few
  ms), and the folder table gives the paths back.
- Size, estimated from the counts above: ~45-50 MB for the whole drive
  (names ~15, size/mtime ~14, fields ~16, folders ~2).

**Freshness without a daemon** (updatedb's trick): a folder's mtime
changes when an entry in it is added, removed or renamed.
- Every folder is stat'ed, and only the changed ones are read again.
  The drive's 45 952 folders took 87 ms from Python, warm (session 197;
  C is likely 30-40 ms).
- The pane shows the index's answer at once, the child checks the
  folders afterwards and streams the corrections (`+`/`-` lines in the
  protocol).
- A folder's mtime says nothing about a file's contents or size. So
  every hit is re-stat'ed before it is shown (cheap: only the hits),
  and fields are keyed by the file's mtime + size, so a stale field is
  caught where it's used.

**Arbitrary tags**:
- Their home is the file's xattrs: `user.xdg.tags` (the freedesktop
  convention, comma-separated; Dolphin/Baloo use it too), so they
  follow a move or `cp -a`.
- Free key=values as `user.ctui.KEY` (`rating=4`, `project=x`), each a
  column like a provider's field.
- The index only caches them. `listxattr` on 20k entries took 31 ms
  (session 197).
- In ctui-files: set and remove tags (a key and a dialog, on a
  selection too), a Tags column, `tag:x`, `KEY:value`.

Caveats:
- vfat/exfat and some FUSE mounts have no xattrs: tags there are
  refused, with a message.
- ops.c must keep xattrs over a copy and a cross-device move (to be
  checked; not done in session 197).
- Tags kept only in the index would be lost the moment a file moves.

**plocate**: no longer needed for the chosen roots. The roots are a
setting (`"index": ["~", "/mnt/data"]`); plocate stays
an optional "everywhere else" scope for `/`.

**Targets** (measured on the drive, as the f4 bench did):
- A name query, its freshness check included: < 50 ms warm.
- A tag query: < 10 ms.
- A refresh after a few changed folders: < 100 ms.
- The first build of the drive: about a walk (0.6 s warm; the cold
  17 s once).

**The risks, settled** (session 203: the user's notes, then three
questions answered):

1. **Updating a ~50 MB file**: never rewritten in place.
   - Changes go to a **change file** beside the index (`index.json` +
     `index.changes`, NDJSON of `+` / `-` / field lines), appended as
     they're found; the index file itself isn't touched.
   - **Searches read both**: the index, then the change file over it,
     so a change shows at once.
   - **Rebuilds** (the index and its changes made one new index):
     - when the ctui-files window opens and the change file has grown
       past a set size (a share of the index; the number measured
       when built);
     - on a manual switch (a key in ctui-files, and
       `ctui-files --index-rebuild`);
     - never from `--search`: every call is its own process, and
       rebuilding there would rewrite 50 MB after any change.
   - A rebuild writes the new index **next to the old one** (same
     folder, so the same file system), checks it (reads it back whole,
     its counts against what went in), then renames it over the old
     one and removes the change file. No /tmp: it's another file
     system here (tmpfs), where a rename can't swap the file in at
     once, and a copy could be caught half written.
2. **Two writers at once**: `flock` on the index's folder lock while
   anything writes (an append to the change file, a rebuild); the same
   write-next-to-it, check, rename as above for the index. A reader
   keeps the copy it opened (its mmap) until it's done.
3. **JSON in name only**: accepted for now (the user: "okay for now");
   JSON for `jq` and debugging, rebuilt on any mismatch.

**Steps inside f6** (rough):
- The format, its writer and the mmap reader (~1.5 sessions).
- The planner over sections and posting lists (~1).
- The freshness pass with streamed corrections (~1).
- Tags in xattrs and their UI (~1): built (below).
- Robustness throughout: a fuzz target on the reader, a broken index
  rebuilt.

**Step 1 built** (session 204): apps/files/fileindex.c, the writer and
the mmap reader; `ctui-files --index-rebuild [DIR...]` and
`--index-info`; searches don't read it yet (step 2).
- The layout as planned, with what building it settled:
  - The header's first line: `{"ctui-files-index":1,"built":T,"meta":
    {"version":V,"fields":N},"count":{"dirs":D,"files":F},"at":{...}`,
    padded to its longest (every offset as 19 digits) so it's written
    last, over the room left for it.
  - `dirs` rows are `[parent,"name",mtime_ns,file]`: `file` the
    folder's own entry in `files` (-1 for a root, whose name is its
    path). `files` rows `[dir,"name"]`, every entry, folders too.
  - Dense: `col.size`, `col.mtime` (ns: the fields cache's key),
    `col.mode`, `col.flags` (dir 1, link 2, broken 4, exec 8: a link's
    mode is its target's). Sparse: `col.kind` and a `col.<field>` per
    meta field. `meta.none`: the files meta took and couldn't read.
  - Strings: UTF-8 as it is (a name search can scan the bytes), a byte
    that isn't UTF-8 as `\udcXX` (Python's surrogateescape: names are
    bytes); jq shows those as U+FFFD.
  - Everything's in, hidden entries too; node_modules and .git aren't
    (the walk's rule). Meta's fields only outside dot-folders (~/.cache's
    thumbnails would be most of the reads): a `--hidden` query on a
    meta field reads those files itself (step 2).
- The walk is the search's own (a `folder` hook added: each folder's id,
  parent and fstat, in queue order); a folder's entry is matched to its
  row by the order the walk queues them.
- Written to `index.json.PID.tmp` beside it, fsync'd, read back whole
  (every section, every name and folder against what went in), renamed
  over; `index.lock` flock'd for the whole build (a second build: exit
  1, "another rebuild is under way"). The change file waits for step 3.
- The reader refuses rather than guesses: a section's ids ascending and
  in range, a folder after its parent, a folder's name its entry's, the
  closing brace after the last section (a file cut short can hold every
  section yet), counts as the header says. tests/files_index_test.c
  (35: odd names byte for byte, links, a root of `/`, the lock, a failed
  build keeping the old index, the file cut at every 7th byte and a
  byte changed at every 3rd), tools/fuzz/fileindex.c (its seeds laid out
  as an index; 5 min, 0 crashes after the workers got a file each).
- **Measured** (home + the drive: 88 896 folders, 1 238 220 entries,
  65 466 meta files; warm):
  | | |
  |---|---|
  | file | 88.9 MB (83.8 without meta): files 42.5, col.mtime 24.6, col.mode 7.5, col.size 6.3, dirs 4.3, flags 2.5, meta ~6 |
  | rebuild | walk 2.3 s (3.2 with meta through the fields cache), write 0.4 s, check 0.1 s; the first, cold: walk 15 s |
  | reading | dirs + files 44 ms; a dense column 7-15 ms; a meta column 0-1 ms |
- Left for later steps: `col.mtime` as 19-digit ns is a quarter of the
  file (seconds + a nanoseconds column would halve it); the walk stats
  every entry (2.3 s for 1.24M, where `find` walked the drive alone in
  0.6 s); a name with an escape in it (`"`, `\`, a control byte, a
  stray byte) doesn't match a byte scan of the section as typed.

**Step 2 built** (session 204): `--search` answered from the index
(apps/files/ixsearch.c), so the `/` pane, the form and saved searches
too; the index split by concern on the way (ixbuild.c builds,
fileindex.c reads).
- No planner over posting lists after all: the engine has no view of a
  query's structure, and a scan of the index is already ~20x a walk. The
  query runs over records made from the index: the start found among
  the folders, a path per folder below it built once, each entry's path
  its folder's + its name (memcpy: snprintf was 14 % of a search), the
  query matched. Meta's fields come from the columns (a file's slot in a
  column made the first time it's asked for) while the file is as
  indexed and outside dot-folders; otherwise ff's getter reads it.
- What a query loads: `col.flags` always, `col.size` / `col.mtime` only
  when its fields read them (or meta's: their values hold while size and
  mtime are as indexed), `col.mode` never -- every match is stat'ed
  anyway, and its line takes mtime and mode from that stat.
- Every match stat'ed again: gone, dropped; changed (flags, or a loaded
  size / mtime), matched again as it is now with meta read from the
  file. A file added since the rebuild isn't found (step 3).
- The answer is the walk's, byte for byte: 80 query / option shapes
  (formats, `--fields`, `--sort`, `--limit`, `--hidden`, a subfolder,
  `--scope=home`) over home + the drive compared with `--no-index`; the
  only differences were files written between the two runs.
- **When**: the decision needs the folders only (4 MB: the index's
  `dirs` rows now carry each folder's entries below it, and are read on
  their own, ~5 ms); the names (42 MB) only once the index is used.
  The index pays above ~1/32 of its size (a walk ~1.8 us an entry,
  reading the names ~50 ns one of the index's), and 2048 entries at
  least. `--index` / `--no-index` force it either way.
- Names point into the map unless escaped (the 42 MB copy gone: tables
  45 -> 37 ms); numbers and strings parsed by tighter loops.
- **Measured** (home + the drive, 1.24M entries, warm; the walk first):
  | | walk | index |
  |---|---|---|
  | `report` | 0.72 s | 92 ms |
  | `report --hidden` | 2.4 s | 176 ms |
  | `size>1G` | 0.69 s | 77 ms |
  | `genre:rock` | 1.4 s | 97 ms |
  | `genre:rock --hidden` | 4.2 s | 1.25 s (141k media files in dot-folders read through the fields cache) |
  | a folder of 41k entries | 74 ms | 55 ms |
  | a folder of 18k entries | 32 ms | walked: 39 ms |
  | /tmp (not indexed) | 6 ms | 12 ms (the decision) |
- Left: the < 50 ms target isn't met yet (~37 ms is reading the names
  table, the rest the scan and the stats); a binary names section would
  be the next step if it matters. The media fields of dot-folders
  (141k files, mostly ~/.local) are the user's call: indexing them
  would make a rebuild read 3x the files once.

**Step 3 built** (session 204): freshness.
- After the index's answer, every folder below the start is stat'ed (4
  threads: 89k folders 115 ms on one, ~30 on four); one whose mtime
  isn't the index's is read again (its index entries by folder, built
  the first time: a counting sort over 1.24M ids) and what's new in it
  matched and passed on -- a new folder walked whole with the walk's
  rules. Gone entries need nothing: a match is stat'ed before it's
  shown. The corrections come after the index's answer (the pane shows
  that at once); `--sort` takes them in with the rest.
- No `+` / `-` lines in the protocol after all: an addition is a result
  line like any other, a removal never reaches the output.
- **The change file**, `index.changes` (apps/files/ixchanges.c): a line
  per folder and mtime found changed, each once, appended under a
  non-blocking flock on index.lock (a rebuild holding it sees it all
  anyway); a rebuild removes it. First only counts; then, the user's
  call, the entries too: `{"dir","mtime_ns","whole","add":[[name,size,
  mtime_ns,mode,flags]],"gone":[names]}` -- a changed folder's new
  entries and gone names, a new folder's all of it (`whole`). Read back
  by the next search: a folder still at a noted mtime is answered from
  its note (each entry stat'ed when it matches, as the index's are), not
  read again; new folders are gone into the same way, so a new tree is
  noted folder by folder (no inner walk any more). Names in the index's
  own escaping: its scanner and writer moved into a private
  apps/files/ixjson.h (inline: the hot loops) shared by fileindex.c,
  ixbuild.c and ixchanges.c.
- **Dot-folders' media fields** (the user: look what they are, ignore
  if just random media): of ~/.local's 132 517 media files, 95 % are icon
  themes (WhiteSur, MacTahoe, BigSur: 125k SVGs), the rest Steam's and
  Plasma's UI graphics -- left out. The < 50 ms target deferred (the
  user: the gain as it stands is enough).
- **Rebuilds**: a ctui-files window that opens with the change file
  naming more than a 20th of the folders (256 at least) starts
  `ctui-files --index-rebuild --background` (nice 10, a detached
  grandchild); `I` does it any time (no index yet: one of $HOME).
  Never from `--search`.
- **Measured** (home + the drive, warm): `report` 92 -> 108 ms, `size>1G`
  77 -> 96, `genre:rock` 97 -> 116, `report --hidden` 176 -> 241 (89k
  folders; 12 found changed after a day's use, mostly the browser's
  cache).
- The limit, as planned: a file changed in place (grown, rewritten)
  doesn't touch its folder's mtime: the index's size and date for it
  stand until a rebuild (a `size>1G` misses what has grown past since).
  A file replaced by a folder of the same name: its new contents aren't
  walked.
- tests/files_index_test.c (51: a new file, a new folder two deep, a
  rename, a dot-folder's only with --hidden, each changed folder noted
  once, a rebuild removing the change file); the fuzz target reads its
  input as a change file too; `I` and the stale rebuild tried headless.

**Step 4 built** (session 204): tags, a rating and a comment.
- The user's calls: one `tag` field (a file's own tags and a note's
  front matter's, joined: `tag:x` finds either); tags plus two fixed keys
  -- `rating` and `comment` -- in Dolphin's attributes, no free
  `KEY:value` (later if wanted); `t` opens a box over the selection or
  the marked files, Tab completing tags in use.
- Before: no `user.xdg.tags` anywhere on the drive or in ~ (374k
  entries looked at; only Wine's DOS attributes), and ctui-files' copy
  dropped every xattr.
- apps/files/xtags.c: `user.xdg.tags` (commas; tidied: trimmed, repeats
  in any case dropped), `user.baloo.rating` (0-10, Dolphin's half stars;
  shown and asked as 0-5, half up), `user.xdg.comment` (its first line).
  One `listxattr` first: most files have none. Several files: what they
  share (the tags all have; rating / comment unless mixed), an edit
  applied as tags added and taken off each (their others kept), a
  rating or comment only where changed (a Dolphin half star survives
  an edit that doesn't touch it). ops.c copies every `user.*` attribute
  of a file and a folder (best effort: a target without them).
- Fields: `tagged` (flag), `rating`, `comment` appended to fields.h's
  (read through a CTUI_WM_FILES_FIELDS: they need the path; the bare
  folder filter has no path to read them by), meta's `tag` joined with
  the file's tags; `is:tagged` brings a Tag column, `tag` no longer
  brings a note's Title (it isn't a note's alone).
- The index: `col.xtags`, `col.rating`, `col.comment`, every entry's
  (dot-folders' too); a rebuild 3.2 -> 4.8 s warm for 1.24M entries.
  An attribute change touches no folder's mtime, so freshness can't see
  it: the box writes a `{"file":...,"tags","rating","comment"}` line to
  the change file, which a search resolves to ids (the folder found,
  the name among its files) and takes over the columns; set by another
  program: seen after a rebuild (documented).
- `is:tagged` over home + the drive: walk 1.2 s, index 82 ms; `tag:music`
  135 ms.
- tests/files_tags_test.c (16: lists, Dolphin's names, two files edited
  at once, walk = index for each field, an edit reaching the index
  through the change file, a tag set elsewhere only after a rebuild),
  files_ops_test's copy keeps them, tools/screens/files.sh `tags`.

**Robustness** (session 204, f6's last line): the reader refuses what
isn't whole (steps 1-3: every section checked, the closing brace, a
fuzz target over sections, raw files and change files); a search over
an index that won't open walks; the header's first line now lists the
roots (read by our scanner, even when the rest is broken), so a
window opening over a broken (or older-format) index rebuilds it of the
same folders, and a bare `--index-rebuild` does too. Tested: an index
cut in half. **f6 is done**; left, the user's calls: the < 50 ms target
(deferred), free `KEY:value` attributes (not wanted yet).

## Deferred (decision 3)

**Content search**, until something needs it:
- `content:"text"` (or `has:`) in the same query, evaluated last.
- Our own grep in the walker: `read()` in 1 MB chunks (no mmap: a
  file truncated under us is a SIGBUS), text files only, a size cap,
  `memmem` for a literal plus an ASCII any-case path.
- The line number and line in the results and in `--format=json`, and
  the preview opened at the match.
- Later still: text out of PDFs and docx.

It slots in after f2 without changing anything before it: the engine's
cost order already puts it last.

## Open (defaults taken; say if otherwise)

- The walk's skips: dot-folders follow `--hidden`; `node_modules` and
  `.git` are skipped unless asked for; `.gitignore` is not honoured.
- libmagic stays out (glob + text sniff).
- The results pane vs a tab: the results take the current tab's main
  pane (decision 4). A search opened in a new tab (`ctrl+/`?) could
  come in f5 if two at once are ever wanted.
