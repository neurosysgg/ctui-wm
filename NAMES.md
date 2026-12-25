# The short names, in plain words

Most names here say what they hold (`stream`, `text_len`, `is_changed`).
Some stay short: the words of the protocols, file formats and libraries, so
that the code can be held against them; the letters inside a formula; and
the fields of the structs. This page says what those are.

- [All over](#all-over)
- [The shell and its parts](#the-shell-and-its-parts)
- [Panels, look and mouse](#panels-look-and-mouse)
- [Windows and Wayland](#windows-and-wayland)
- [Services and devices](#services-and-devices)
- [Terminal, tabs and panes](#terminal-tabs-and-panes)
- [Files, search and tags](#files-search-and-tags)
- [Pictures, photo and emoji](#pictures-photo-and-emoji)
- [Audio](#audio)
- [Mail](#mail)
- [Web and feeds](#web-and-feeds)
- [Git, machines, music](#git-machines-music)
- [Formulas](#formulas)
- [Tests and tools](#tests-and-tools)
- [Fields with one or two letters](#fields-with-one-or-two-letters)

## All over

| Name | What it is |
|---|---|
| `CTUI_WM_`, `ctui_wm_` | this repo's prefix; `CTUI_` is ctui's, `CMARKUP_` c-markup's, `CSERVE_` c-serve's |
| `g_...` | one for the whole file, not a function's own |
| `n...` (`nadd`, `ngone`), `..._count` | how many of them |
| `cap`, `cap...`, `..._cap` | how much there's room for |
| `len`, `..._len` | how much there is |
| `at`, `off`, `pos`, `slot` | how far into something we are, or which one of a list |
| `[a, b)`, `text[0..n)` in a comment | from the first up to the second, that one itself not in it |
| `err`, `err_cap` | where a function writes why it failed, and the room there |
| `rc`, `ok`, `bad` | a function's result: 0 went well, -1 didn't; it went well; it didn't |
| `why` | the reason, as text |
| `i` `j` `k`, `r` `c` | loop counters; a row and a column |
| `a`, `b` (`pa`, `pb`) | the two things a function compares, or the two ends of a range |
| `x`, `y`, `w`, `h` | a place and a size, on screen or in a picture |
| `x0`, `y0`, `x1`, `y1` | a box's first corner and its last |
| `dx`, `dy` | how far something moved |
| `buf`, `out`, `cur`, `tmp` | a buffer; where the result goes; the place being read; something short-lived |
| `src`, `dst` | where a copy comes from, where it goes |
| `ch` | a character; in audio code, a channel |
| `lo`, `hi`, `mid` | the lowest and highest, or the ends of a range being searched and its middle |
| `got`, `sent`, `written` | how much a call really read or wrote |
| `want`, `have`, `had`, `was` | what's asked for, what's there, what was there before |
| `ctx`, `ud`, `arg` | the caller's own pointer: a callback gets it back untouched |
| `fn` | a function to call |
| `ops` | a table of functions: what a plugin or a caller can do |
| `fd`, `pfds` | an open file or socket, as the kernel numbers it; the ones waited on |
| `pid`, `uid` | a process's number; a user's (in mail: a message's) |
| `ms`, `ns`, `us`, `sec` | milliseconds, nanoseconds, microseconds, seconds |
| `now`, `when`, `mtime` | the time now; some time; when a file was last changed |
| `gen` | goes up with every change, so that a reader notices one |
| `seq` | a number that goes up with each request or event |
| `slash`, `dot`, `colon`, `eq`, `sep`, `nul`, `eol` | where that character, or the line's end, is in a text |
| `rel`, `abs` | a path from somewhere, a path from `/` (an address, for the web) |
| `val`, `tok`, `rest` | the text after a key; a piece of a split text; what follows it |
| `lit` | text to be taken as it is |
| `idx`, `nth` | which one of a list |
| `dup` | a copy, or one that's there already |
| `oom` | out of memory |
| `ptr`, `res`, `ret` | a pointer from a library; a result or a resource; what a call gave back |

## The shell and its parts

| Name | What it is |
|---|---|
| `super` | the supervisor: starts the zones, restarts what fell over |
| `zone` | a panel of the desktop with its own process |
| `shell` | what the apps have in common: menus, tabs, dialogs (`src/app/`) |
| `ui` | an app's whole screen state (`MAIL_UI`, `PHOTO_UI`, ...) |
| `ops` | with `plugin`: what a plugin offers |
| `cfg`, `conf` | the settings read; a file of them |
| `args`, `argv`, `env` | a program's arguments, its environment |
| `spec` | how something is to be started, or be shown |
| `live` | what is shown right now, kept up to date |
| `msg`, `reply`, `req` | a message, its answer, a request |
| `bus`, `sd_bus...` | DBus: how desktop programs talk to each other |
| `ifs` | in a filter list: how deep in `!#if` lines we are |
| `zsh`, `zcomp` | the zsh the launcher asks for its completions |
| `hist` | the history of what was typed or measured |

## Panels, look and mouse

| Name | What it is |
|---|---|
| `comp` | the compositor: ctui's grid of characters |
| `self` | the widget a function is called for |
| `fg`, `bg`, `dim` | the text's colour, the background's, a paler text's |
| `pen` | the colours and style to draw with |
| `ink`, `paper` | the same for what is drawn in pixels |
| `rgb`, `rgba` | a colour, or a picture's pixels: red, green, blue (and how solid) |
| `look`, `role`, `pal` | the theme; what a colour is for in it; its colours |
| `cell_w`, `cell_h` (`cw`, `ch` as fields) | one character's size in pixels |
| `px`, `px_w`, `px_h` | pixels; a picture's size in them |
| `view_w`, `view_h` | the size of the part on screen |
| `inner_w`, `inner_h` | the size inside a frame |
| `sel` | what's selected |
| `top` | the first row on screen |
| `dnd` | drag and drop |
| `dlg` | a dialog |
| `osd` | the bubble that shows the volume, the brightness, ... |
| `kid`, `kids` | an entry inside another |
| `hit` | what the mouse is on, or what a search found |

## Windows and Wayland

| Name | What it is |
|---|---|
| `rwm` | river's window manager, ours (`plugins/river/`) |
| `win`, `seat`, `out`, `head` | a window; a mouse and keyboard; a screen; a screen in its settings |
| `surf` | what a program draws on |
| `wl_...`, `xdg_...`, `zwlr_...` | the Wayland protocols' own names |
| `wl`, `dpy` | the connection to the compositor |
| `scale120` | a screen's scale in 120ths: 120 is 1, 180 is 1.5 |
| `ssd` | whether we draw the window's frame, not the program |
| `cap` in `plugins/river/` | the caption: the title bar's text |
| `xkb`, `kbd`, `mods` | the keyboard's layout, the keyboard, which of shift, ctrl, ... are held |
| `vrr` | a screen that waits for the picture (variable refresh rate) |
| `kde`, `kwin` | KDE; its window manager |

## Services and devices

| Name | What it is |
|---|---|
| `ap`, `ssid` | a Wi-Fi station; its name |
| `vpn`, `wg`, `peer` | a VPN; WireGuard; the other end |
| `nic`, `iface` | a network card; its name |
| `rx`, `tx` | received, sent |
| `agent` | the one who asks for a password when Bluetooth, the network or polkit wants one |
| `hub`, `wiz`, `apex`, `moz` | the server the phone talks to; WiZ lamps; the SteelSeries keyboard; Firefox's data |
| `hidpp`, `dpi`, `lod` | Logitech's language for mice; how fast the pointer goes; how high the mouse is lifted before it stops |
| `gpu`, `cpu`, `mem`, `rss`, `ncores` | the graphics card, the processor, memory, a process's own share of it, how many cores |
| `lat`, `lon` | a place on Earth |

## Terminal, tabs and panes

| Name | What it is |
|---|---|
| `vt` | the terminal: what a program writes, turned into a screen |
| `pty`, `tty` | the pair of files a terminal program talks through |
| `esc`, `osc`, `sgr` | an escape code; the ones that set a title, a link, ...; the ones for colour |
| `mux` | the tabs, their groups and how the panes are split |
| `pane`, `node`, `leaf` | one terminal in a split; a split; a pane as its end |
| `strip` | the row of tabs |
| `glide` | smooth scrolling |
| `img`, `pic`, `ims` | kitty's pictures in the terminal |

## Files, search and tags

| Name | What it is |
|---|---|
| `index`, `ix`, `x` in `ixsearch.c` | the list of every file, for a quick search |
| `note`, `built`, `gone` | what changed in a folder since the index was made |
| `job` | a copy, a move or a delete that runs beside the screen |
| `trash` | the bin |
| `st`, `dst`, `ast`, `sst` of type `struct stat` | what the kernel knows of a file |
| `ino` | a file's number on its disk |
| `mime`, `ext` | what kind of file (`image/png`); its name's ending |
| `meta`, `rec` | a file's tags; the record they're put in |
| `arc`, `zip` | an archive |
| `mkv`, `mp4`, `riff`, `asf`, `ape`, `id3`, `pdf`, `ogg` | the reader of that format, or its open file |
| `elem`, `vint()` | a piece of a Matroska file; reads a number written with as many bytes as it needs |
| `trak`, `mvhd`, `ilst`, `fourcc`, ... | MP4's boxes and codes, by their names in the file |
| `ref`, `dict`, `xref` | PDF: a pointer to an object, a list of names and values, the table of objects |
| `cp`, `cps`, `utf`, `bom` | a character's number in Unicode; several; UTF-8; the mark some files begin with |

## Pictures, photo and emoji

| Name | What it is |
|---|---|
| `doc`, `photo` | the open picture with its steps |
| `image_x`, `image_y`; `sx`, `sy` | a place in the picture; the same on screen |
| `ax`, `ay`, `bx`, `by`, `cx`, `cy` | the corners of a crop or a curve's points; `cx`, `cy` also a middle |
| `mask`, `cov` | how much of each pixel is selected, or covered by a letter |
| `ants` | the moving dashes round a selection |
| `rot` | how a picture is turned; in the photo menus, the Rotate submenu |
| `bpp`, `stride` | bytes a pixel; bytes from one row to the next |
| `svg`, `png`, `gif`, `webp`, `jpg` | a picture's format |
| `glyph`, `face`, `ft`, `Fc...` | a letter's drawing; a font; FreeType's and fontconfig's own |
| `lut` | a table of answers worked out before |

## Audio

| Name | What it is |
|---|---|
| frame | one sample for every channel |
| `rate`, `fps` | frames a second; pictures a second |
| `fpp`, `fpc` | how many frames one pixel is wide; one character |
| `piece`, `take`, `rec` | a stretch of a sound; a recording being made; the recorder |
| `lane` | one channel's drawing |
| `sum`, `sums`, `block` | a stretch's loudest, quietest and average, kept so that drawing is quick |
| `rms`, `peak`, `db`, `gain` | how loud on average; the loudest; decibels; what the samples are multiplied by |
| `acc` in `lane.c` | what is added up for one column |
| `band`, `b250`, `b4k` | a range of pitches; where 250 Hz and 4000 Hz begin |
| `nyq` | the highest pitch a rate can hold: half of it |
| `pw`, `pw_...`, `spa_...` | PipeWire's own |
| `pxv`, `PXV` | several pixels worked on at once |

## Mail

| Name | What it is |
|---|---|
| `imap`, `smtp` | the languages for reading mail and for sending it |
| `box`, `mb` | a mailbox |
| `uid`, `uids` | a message's number in its box |
| `acc` | which account |
| `val`, `resp` | a value the server sent; its whole answer |
| `untagged`, `tag` | what the server says by itself; which command an answer is for |
| `cc`, `bcc` | who else gets it; who gets it without the others knowing |
| `part` | a piece of a message: its text, a file |
| `cid` | how a message's text names a picture in it |
| `b64` | bytes written as text (base64) |
| `oauth`, `scope` | signing in through the browser; what we may do |
| `wid` in `session.c` | the worker: the thread that talks to the server |
| `mjs` | Thunderbird's list of sign-in providers |

## Web and feeds

| Name | What it is |
|---|---|
| `view`, `wv` | a page as it's shown |
| `page`, `html`, `dom`, `css` | the page; its text; its tree; its style |
| `js`, `argc`, `argv`, `this` | QuickJS, and what it hands a function |
| `ear` | what a script listens for |
| `did` | what a click did in the page |
| `fetch`, `fx`, `hop` | a download; the one who does them; one step of a redirect |
| `host`, `site`, `psite`, `phn` | a server's name; the part one owner has (`example.org`); the page's; the page's host's length |
| `jar` | the cookies |
| `tld`, `sld` | the last part of a name (`org`), the one before it |
| `sri` | a checksum a page gives for a script |
| `rule`, `seg` | an ad blocker's rule; one piece of it, between two `*` |
| `enc` | an episode's sound file; elsewhere a text's encoding |
| `opml`, `svc`, `memo` | a list of feeds as a file; a site we follow without a feed; what is still to be told to the server |

## Git, machines, music

| Name | What it is |
|---|---|
| `sha`, `ref`, `hunk` | a commit's name; a branch or a tag; one changed place in a file |
| `repo`, `gh` | a repository; GitHub, or its `gh` program |
| `ahead`, `behind` | how many commits we have that the server hasn't, and the other way round |
| `vm`, `dom` in `virt.c` | a virtual machine; libvirt's word for one |
| `pool`, `vol`, `snap` | where disks are kept; one of them; a saved state |
| `nat`, `iso`, `pv` | a network behind the host's own; an installer's picture; the preview |
| `qobuz`, `track`, `album` | the music service and what it lists |
| `mpv`, `zen`, `spk`, `mic` in tests | players; a loudspeaker; a microphone |

## Formulas

Their letters are those of the papers, so they stay.

| Name | What it is |
|---|---|
| `a` ... `h`, `s0`, `s1`, `t1`, `t2`, `K` | in `sha2.c` and `md5.c`: the state, and the steps that mix it |
| `crc` | a checksum |
| `r`, `g`, `b` | red, green, blue |
| `re`, `im` | the two halves of a complex number, in a Fourier transform |
| `t`, `u`, `v` | how far along a curve or an animation, 0 to 1; a place in a pattern |
| `z` | zoom; for a panel, which one is in front |
| `era`, `yoe`, `doy`, `doe` | a day's number from its date: 400 years, the year in them, the day of the year, the day in the 400 years |
| `dt`, `dt_s`, `hz` | the time between two steps; times a second |
| `phase1`, `phase2`, `phase3` | where three test tones are in their swing |

## Tests and tools

| Name | What it is |
|---|---|
| `SAN`, `TSAN` | builds that watch for memory and threading mistakes |
| `fake`, `..._fake` | a stand-in for a server, a bus or kitty |
| `cfd`, `lfd`, `sfd`, `efd` | the socket a client has, the one that listens, the server's, a counter's |
| `dir`, `tmp` | the test's own folder |
| `ODT`, `ID3`, `PIC`, ... | a tiny file of that kind, as bytes |
| `data`, `size` in `tools/fuzz/` | the random input and its length |

## Fields with one or two letters

In the structs; they keep the names they have.

| Name | What it is |
|---|---|
| `n` | how many are in it |
| `v` | the list itself; `v[i]` is one of them |
| `s` | a text, the piece a struct works with (`page->s`: its session), or a list |
| `p`, `end` | the place being read, and where it stops |
| `f`, `fd` | the file, or the parent object |
| `t` | what it's about: a target, a track, a kind |
| `a`, `b` | the first and second part, or both ends |
| `d`, `m`, `q`, `w`, `l` | the document or list, the map or members, the query or the service, the widget or walk, the launcher |
| `x`, `y`, `w`, `h` | a place and a size |
| `ui`, `sh`, `wl`, `vt` | the screen's state, the apps' shell, Wayland, the terminal |
| `st` | a status or a state |
| `fx`, `wv`, `pv`, `ev`, `cb` | the downloader, a web page's view, the preview, events, the function to call |
| `th`, `mu`, `cv` | a thread, a lock, what a thread waits on |
| `on`, `ok`, `rc` | switched on, went well, the result |
