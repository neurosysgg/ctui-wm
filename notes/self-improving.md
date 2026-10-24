# Self-improving code: search-based optimization for ctui

Search-based optimization (parameter sweeps, LLM/evolutionary variants,
superoptimization) applied to ctui and its satellites. Moved here from
the untracked `../ctui/ctui-self-improving-code.md` (its `.gitignore`'s
`ctui-*`, meant for the binaries, hid it), corrected against the code in
session 217. Steps s0-s5; s0's first measurement (the formatter) taken,
s1-s3 built in session 218 (ctui 5c14611, f475e2e, 46bd156; the tools
a98c5d9): flush on real frames 20.8 -> 8.4 ms and 1.47 -> 0.60 MB.
Session 219: the whole apps under callgrind (s0), then the UTF-8 path
(25 -> 3.1 ns per byte of screen text; ctui-git -51 % instructions) and
the compositor's clear; then the CA bundle read without mbedtls's
constant-time base64 (2.6 -> 0.4 ms per process); masked log calls
evaluating nothing and puts writing ASCII runs straight in (a text frame
186 -> 45 us; ctui-git's screens -64 % instructions over the session).

## Core idea

"Self-improving" here means a **search loop around a verifier**, not code
rewriting itself at runtime:

1. Keep a trusted, simple **reference implementation**.
2. Generate **candidate variants** (sweeps, evolutionary mutation, LLM
   proposals).
3. **Verify** each against the reference (byte-exact where possible).
4. **Measure** on a fixed workload and keep winners.
5. Commit the winner as ordinary, reviewable C behind a stable signature,
   with a comment saying what was searched and what the reference is.

The shipped binary never mutates itself; the loop runs offline, per
target CPU. A good candidate is hot, small, pure and verifiable -- and
**measured hot first**: nothing below has a profile behind it yet except
where it says so.

## What ctui actually has (checked in session 217)

- **Flush** (`ctui/src/core/screen.c`, `ctui_screen_flush()`): a per-mode
  field compare against the shadow buffer, then per changed cell a
  `CSI r;c H` (when not contiguous), an SGR escape (when colour/attr
  changed vs the last emitted cell), the encoded codepoint. Every escape
  went through `snprintf` -- see "The formatter" below.
- **Cell equality is per mode, not bytewise**: `CTUI_CELL`'s unused
  fields (`fg_r..` in BASIC, `bg` in RGB, padding) may differ between
  equal cells. A `memcmp`/SIMD compare needs cells canonicalised on write
  first; a verifier that doesn't feed such cells is gameable.
- **The terminal is kitty, always**: no RGB -> 256 quantization for
  terminals exists. The per-pixel quantizer is `quantize()` in
  `ctui/src/look/filter.c` (the look's palettes, dithering).
- **Width** is a table lookup in the generated `utf8_props.h`;
  `ctui/tools/check_widths.py` already verifies it against kitty.
- **Compositing** is ctui's `src/core/compositor.c` (ctui-wm itself
  composites through kitty and river).
- **c-µdsp** already has the measuring half: `src/simd.h`, `make bench`
  (`bench/matrix.py`, per compiler/flags, `bench/README.md`).
- **Instrumentation**: `ctui/src/core/profile.h` (`ctui_profile_begin/
  end/dump`, cheap enough to stay compiled in); `tools/memprobe.py bench`
  for whole-process CPU.

## The formatter (measured, session 217)

The escapes were `snprintf` calls: `"\x1b[%d;%dH"`, `"\x1b["`, `"0;"`,
`"%s"` per attribute, then one of `"%d;%dm"`, `"38;5;%d;48;5;%dm"`,
`"38;2;%d;%d;%d;%dm"`, `"38;2;%d;%d;%d;48;2;%d;%d;%dm"`; `"\x1b[0m"` at
the end. glibc's `snprintf` is the whole vfprintf machinery per call
(format parsing, a string FILE, locale) for 1-3 digit numbers.

Hand-rolled: constant parts `memcpy`'d from literals (`sizeof s - 1`,
the length known at compile time), every 0..255 value from a 256-entry
table of `{char s[4]; n}` (always copy 4 bytes, advance n -- the flush
buffer's per-cell slack covers the overrun, the next write overwrites
it), a short loop only for rows/cols above 255. No bounds checks per
write: flush already guarantees `128 + CTUI_CLUSTER_MAX * 4` bytes
before each cell, which `ctui_cell_encode()` relies on too.

Scratch benchmark (worst case: 240x60 cells, every cell a cursor move
plus an SGR, modes mixed, a quarter with attributes; output checked
byte-identical, 441 603 bytes both ways):

| | per cell | full frame |
|---|---|---|
| snprintf (gcc -O2) | ~167 ns | ~2.4 ms |
| hand (gcc -O2) | ~9 ns | ~0.13 ms |
| hand (clang -O2) | ~7 ns | ~0.09 ms |

~18-25x. A 60 fps full-redraw visualiser spends ~14 % of a core on
formatting alone with snprintf, <1 % without. Real frames emit fewer
escapes (runs of one colour, contiguous cells), so the absolute gain is
smaller -- s0 measures it on real apps -- but the per-escape cost is
the clear one. Not a search result: plain engineering, step s1.

## s1 as built (session 218)

`ctui/src/core/screen.c`: `PUT_LIT` (a literal `memcpy`'d, its length
from `sizeof`), `put_uint` (0..255 from a constant 256-entry table of
digits padded to 4 bytes, built by macros; a loop past 255: rows,
columns, a BASIC colour's code out of the 8), `put_rgb`, `emit_color`
returning the write pointer. No snprintf left in flush.

The verifier is the reference the core idea asks for: screen_test's
`ref_flush()` is the old snprintf loop, kept slow and simple, and flush
must match it byte for byte on 24 random frames (every colour mode,
attributes, out-of-range BASIC colours, wide glyphs, clusters, kitty
placeholders with rows, 12x300 and 270x4 screens past the table). It
passes against HEAD's snprintf flush, and fails on two planted bugs (a
wrong digit past 255, a wrong digit in the table). The cell-equality
pitfall doesn't reach it: the reference compares per mode the same way.

Measured whole flush (compare + format + memcpy + `write` to /dev/null;
scratch bench, 240x60, best of 400):

| | worst (every other cell, modes mixed) | text (runs of one colour) |
|---|---|---|
| snprintf, gcc -O2 | 1.22 ms (85 ns/cell) | 0.20 ms |
| branchy put_uint, gcc | 0.21 ms | 0.11 ms |
| table put_uint, gcc | 0.12 ms (8 ns/cell) | 0.11 ms |
| snprintf, clang -O2 | 1.21 ms | 0.19 ms |
| table put_uint, clang | 0.10 ms | 0.10 ms |

The table was the one variant swept (the doc's sketch, against plain
branches): worth ~40 % on the worst case, nothing on text, where the
rest of flush (the compare, `ctui_cell_encode`) dominates now -- the
next costs are s2's bytes and s3's compare. ctui suites pass (screen_test
under ASan+UBSan too); `tools/compat_mus.sh`: ctui-mus warning-free,
60 suites, screens identical.

## s2 as built (session 218)

**The verifier.** Fewer bytes means "the same screen", not "the same
bytes", so first the means to check that on real frames (ctui a98c5d9):
the pty harness records an app's output under `CTUI_PTY_RECORD=DIR`
(sizes as APC marks), `make flushbench` (ctui `tools/flushbench.c`)
replays a recording into a VT, takes the grid at each frame's closing
`\e[0m`, flushes it again with the build's flush (bytes, best-of-N time
against the frame before) and replays those bytes into a second VT,
whose cells must match exactly; `tools/check_flush_kitty.py` compares
the two streams in kitty's own Screen after every frame. The corpus:
`CTUI_PTY_RECORD=DIR tools/screens.py --just --no-kitty` here, 90 runs
of the C screens, 1933 frames, 1.5 MB. Planted bugs fail both (a colour
digit off; kitty: 4 frames differ). In ctui's suites, harness_test keeps
the s1 reference (the old snprintf loop) and checks flush against it on
random frames of runs and gaps: the same VT screen, never more bytes.

**What flush does now** (ctui f475e2e), each measured on the corpus:

| | bytes | |
|---|---|---|
| s1 (every move a CUP, whole SGRs) | 1 465 374 | |
| A: shortest move: nothing after the last column (the pending wrap), CR LF, the unchanged cells between written again in the current colours, CUF, CUP | 1 339 584 | -8.6 % |
| B: SGR deltas: only the fg / bg that changed, attributes off one by one (22/23/24/29), a reset only when both colours change anyway | 1 251 358 | -6.6 % |
| C: REP for a run of one glyph in one style, up to its last changed cell (one-column codepoints only) | 604 968 | -52 % |

What's left: text 40 %, SGR 32 % (7.1 bytes each), CUP 13 %, REP 11 %.

**Time.** Flush on the corpus 20.8 -> 18.6 ms (fewer bytes to write
out); the synthetic worst case (every other cell, random colours)
0.12 -> 0.17 ms (gcc; clang 0.10 -> 0.14): the choices cost a few ns a
changed cell where nothing can be saved. **kitty's parser** (its own
Screen, `test_parse_written_data`, best of 7) takes the same time on
both: 17.0 ms for s1's 1.47 MB, 17.5 for s2's 0.60. Its cost is per cell
drawn, not per byte, so the guess above ("kitty parsing the bytes likely
costs more than ctui making them") doesn't hold for its parser: about
equal to flush, and REP doesn't make it cheaper. What s2 buys is bytes
through the pty (a 4 KiB pty buffer: fewer wakeups for a big frame) and
flush itself; not kitty's CPU.

Left out: ECH (erased cells lose underline/strike: a space with them
looks different, and the cursor stays), a space's invisible fg (would
change the cells kitty holds; the checks compare them exactly).

## s3 as built (session 218)

s0's question for the compare, answered with flushbench's "unchanged"
column (each recorded frame flushed again against itself: the compare
alone, nothing written): **13.6 of flush's 18.6 ms** on the corpus.
No canonical cells were needed: equal bytes are certainly the same cell,
and the shadow buffer is a memcpy of the last frame's cells, so unchanged
cells mostly are bytewise equal; a byte mismatch falls back to the
per-mode compare (exact, so nothing to verify beyond the old tests plus
one: unused fields and the padding changed write nothing -- it fails on
a bytes-only compare). The sweep (gcc -O2, best of 40, two rounds):

| variant | flush | the compare alone | synthetic worst / text |
|---|---|---|---|
| v0 per-mode compare | 18.6 ms | 13.6 ms | 0.168 / 0.127 ms |
| v1 16 bytes first, per cell | 10.6 | 4.8 | 0.153 / 0.128 |
| v2 rows by memcmp, then v1 | **8.4** | **1.45** | 0.156 / 0.129 |
| v3 rows by memcmp only | 9.7 | 1.5 | 0.172 / 0.128 |

v2 taken (ctui 46bd156), the sink path's compare too (one memcmp of the
frame). glibc's memcmp is vectorised already: a hand SIMD compare isn't
worth a sweep of its own now. The corpus's cells come from the VT, whose
unused fields are consistent; an app leaving stale channels in BASIC
cells only loses the fast path for those cells, not correctness.

Where flush's 8.4 ms goes now: ~1.5 the compare, the rest the ~711k
changed cells (12 ns each: choosing the encoding, the glyph, the bytes).

## s0: whole apps under callgrind (session 219)

Past flush, where a whole app's instructions go: every app's C screens
(tools/screens/*.c, `build/bin/screens APP OUT BIN`) run with BIN a
wrapper script (`exec valgrind -q --tool=callgrind --dump-instr=no
--callgrind-out-file=DIR/APP.%p.cg /path/ctui-APP "$@"`, next to a
`plugins` symlink: the cases take `CTUI_WM_PLUGIN_PATH` from BIN's
directory), fixtures from `SCRATCH=DIR zsh tools/screens/fixtures.sh`
(`chmod -R u+w` before removing them: the read-only folder), then
`callgrind_annotate DIR/APP.*.cg`. Deterministic counts, so a change is
compared run for run; the cases' waits held under valgrind's slowdown
(web's `page` once). Instructions, not time: memcpy is cheap per
instruction, so a copy reads bigger than it is (the compositor below).

| app | instructions | the UTF-8 path | what else leads |
|---|---|---|---|
| git | 28.8 M | **56 %** | the compositor's clear + blit 34 % |
| mail | 37.9 M | 37 % | ld.so (startup) 15 % |
| feeds | 5.3 M | 32 % | ld.so 31 % |
| files | 2.0 M | 36 % | |
| top | 7.2 M | 33 % | `widget_put` 15 %, `ctui_logf` 4 % |
| settings | 3.9 M | 17 % | JSON `skip_ws` 9 % |
| audio | 23.7 M | 9 % | the waveform (`wave_seg` 21 %, summary 15 %), c-µdsp's FFT 21 % |
| web | 76.0 M | 3 % | **mbedtls decoding the CA bundle: 72 %** (base64 + the parse, at startup) |
| vms | 52.1 M | 2 % | **ld.so: 65 %** (libvirt's libraries, at startup) |

(the UTF-8 path: `cp_props`, `ctui_utf8_cluster`, `seg_step`,
`sendable`, `ctui_cell_set_ch`, `ctui_utf8_decode`.) The text apps spend
a third to a half of everything measuring text. Not on the list: a
ctui-mus visualiser recorded for flushbench (still open).

## The UTF-8 path as built (session 219)

Every codepoint, ASCII too, went through a binary search over the 980
property ranges (~10 branchy steps) and the whole UAX #29 state machine.
Benchmark: `ctui_utf8_width` per line over 0.9 MB of the screens' own
text (box drawing and half blocks are most of its non-ASCII: `▀` 64k,
`─` 22k, `│` 11k) and a CJK/emoji/Indic mix, best of 30, gcc -O2.

| variant | screen text | mix | all codepoints |
|---|---|---|---|
| v0 binary search + segmentation | 25.0 ns/B | 12.3 | 9.5 ms |
| two-stage table, byte index -> 3-byte struct | 15.4 | 7.8 | 1.4 |
| two-stage table, packed 16-bit per codepoint | 12.8 | 6.4 | 1.2 |
| two-stage table, byte index -> packed 16-bit | 19.0 | 9.4 | 1.4 |
| packed + printable ASCII then ASCII: alone | 4.4 | 6.0 | |
| packed + any Other not followed by a joiner: alone | **3.1** | **3.5** | 1.2 |

Block shift swept 6-9: the same speed (everything stays in cache); 7 is
the packed table's smallest (~55 KB, the ranges were ~12 KB). Taken: the
packed table and `cluster_lone()` (a codepoint of class Other is a
cluster of one unless the next is Extend, ZWJ, SpacingMark or zero
width; nothing else joins after Other). clang -O2: 3.6 / 4.5.

**The verifier** (ctui's tests/utf8_test.c): the old code is the
reference (`tests/utf8_ref.h`, the ranges now generated into
`tests/utf8_ref_props.h` beside the table). The table against the ranges
for every codepoint; the cluster for every codepoint alone and cut
short; a first and a last codepoint of each class (properties, encoded
length, replaced or not, each control and variation selector alone)
next to each class, both ways and cut; runs of three of 40 probes;
random strings cut at every byte with broken bytes. 0.5 s at -O0.
Planted bugs fail it (SpacingMark or zero width not checked, one table
value off); a fourth "bug" passed and turned out equivalent (a C1 control
after the codepoint is U+FFFD by then, which joins nothing), so its check
went. `check_widths.py`: every codepoint and 20 716 clusters agree with
kitty 0.49.2. ASan+UBSan clean, compat_mus clean, screens the same.

End to end (the same screens runs, instructions with startup):

| app | before | after | |
|---|---|---|---|
| git | 28.8 M | 14.1 M | -51 % |
| mail | 37.9 M | 26.0 M | -31 % |
| feeds | 5.33 M | 3.75 M | -30 % |
| files | 2.02 M | 1.45 M | -28 % |
| top | 7.22 M | 5.72 M | -21 % |
| settings | 3.88 M | 3.35 M | -14 % |
| web, audio, vms | | | -2 % |

**The compositor** (`ctui_compositor_clear`, then `ctui_compositor_blit`
copying the frame into the screen): 34 % of git's instructions, but in
time small -- 240x60 clear 6.0 us, blit 3.2 us; 400x100 16.7 / 10.1 us.
The clear now writes one blank row whole and memcpys it down (2.2 / 6.6
us); whole blanks also zero the fields a mode doesn't use, so an
unchanged cell stays bytewise equal for s3's row memcmp. Writing a whole
cell per cell measured the same as field by field (6.0): the copy is
what's faster. The blit is left: avoiding it means the widgets drawing
into the screen's own cells (their slices point into the compositor),
for ~3 us a frame.

What leads now: git -- the blit's memcpy 22 %, the clear 12 % (before
the row copy), `widget_put` 11 %, `ctui_utf8_cluster` 10 %; top --
`widget_put` 19 %, `ctui_cell_set_ch` 8 %, `ctui_logf` 5 % (masked
calls, nothing formatted: per putc an E_DBG call that pays the varargs
prologue before its level check returns -- a check inline at the call,
a macro, would make them free). Outside
the frame: ctui-web's startup decoding the whole system CA bundle and
ctui-vms's dynamic linking.

## The CA bundle (session 219)

ctui-web's screens spent 72 % of their instructions in mbedtls reading
the system CA bundle -- once per process, at the first https request
(plugins/net/tls.c), so a first page load's latency in ctui-web,
ctui-mail, ctui-feeds. In time: 121 certificates, 2.6-8 ms (the CPU's
clock decides). Nearly all of it is mbedtls's base64, which is constant
time (each character scanned against every range: right for secret keys,
pointless for public certificates). Now tls.c decodes the PEM itself
(`ctui_wm_tls_pem_next()`) and hands mbedtls DER
(`mbedtls_x509_crt_parse_der`); a file with no PEM blocks (one DER
certificate) still goes to `mbedtls_x509_crt_parse_file`.

| variant (same run, -O2) | 121 certificates |
|---|---|
| `mbedtls_x509_crt_parse_file` | 2.58 ms |
| prototype: table decoder, whitespace skipped anywhere | 0.33 |
| mbedtls's whitespace rules, a branchy decoder | 0.91 |
| mbedtls's rules, one table classing every byte | **0.40** |

The rules are mbedtls's own (line breaks `\n` / `\r\n`, spaces only
before one or at the end, `=` only at the end): the first fuzz run found
the prototype more lenient than mbedtls (a space inside a line, a lone
CR), which changed nothing in the DER but made the reference check noisy,
so it follows mbedtls exactly. **The verifier**: net_test reads the test
PKI and the system bundle both ways and compares the certificate chains
byte for byte (121 the same), plus edge cases (padding, stray characters,
a broken block skipped and the next one read); `tools/fuzz/http.c` case
6 checks every block it takes against `mbedtls_base64_decode`
(10 minutes, clean after the fix; a harness bug on the way: it looked for
the body after a stray END line). Planted bugs (a symbol after '=', a
decoding slip) fail the tests. ctui-web's screens run 74.1 -> 24.2 M
instructions.

## Masked logs and the puts run (session 219)

After the UTF-8 path, `widget_put` led the frames (top 19 %, git 11 %)
and `ctui_logf` 4-5 %. Benchmark: a 240x60 widget, 60 lines through
`ctui_widget_puts` plus 4800 single `ctui_widget_putc`, best of 300,
logging at WRN|ERR as the apps do.

| | frame | |
|---|---|---|
| before | 186 us | |
| `ctui_logf` a macro checking the level first | 143 us | -23 % (-19 % instructions) |
| + the puts family's ASCII run path | **45 us** | |

**The log macro**: each putc made an E_DBG `ctui_logf` call, and its
arguments -- `ctui_tick_advance()`, a `strlen()` for puts -- were
evaluated before the function's level check returned. Now `ctui_logf`
is a macro over `ctui_g_log_verbosity`; masked, nothing is evaluated.
`level` is evaluated twice: every call site's (~1000 in ctui, here and
ctui-mus) is a constant or a plain conditional. The tick counter numbers
logged lines only (it was only ever printed).

**The run path**: `widget_put` costs ~70 instructions a cell (the bounds
checks, the spills, a `ctui_cell_set_ch` call, the copy). The puts
variants now share `widget_put_str()`: a run of lone printable ASCII
(each followed by ASCII or the end) inside the widget is written straight
into the row with one bounds check, and the wide glyphs it cuts are
mended only at its two edges -- `ctui_cell_set_ch` per cell comes to
that, each write having already blanked the CONT to its right. Addressed
from the widget's slice like `widget_put` (a group's members share the
first member's). **Verifier**: widget_test puts random strings (wide,
combining, emoji, controls, VS16, ZWSP, cut by n) over rows of wide
glyphs, at the edges and outside the widget and the compositor, for a
group member too, through the run path and cluster by cluster through
`widget_put()`, and compares every cell and the returned width (30000
runs). Planted: either edge's mending dropped, the slice's addressing
replaced by `comp->cells`, a run joined by a following combining mark --
each fails.

A trap on the way: `make CTUI_DIR=../ctui` after a plain build reuses
the plain build's ctui objects (same paths, newer than the checkout's
edits) and the dependency files name the submodule's headers -- so a
header change in ../ctui doesn't recompile anything here. `rm -rf
build/systemd-O2` before building against ../ctui (the first comparison
this round ran mostly on the old ctui and showed nothing; redone).

ctui-wm's screens runs (instructions, startup included) since the UTF-8
step: git 14.1 -> 10.2 M (-27 %), top 5.72 -> 5.13 (-10 %), mail
26.0 -> 23.9, feeds 3.75 -> 3.46, files 1.45 -> 1.34 (-8 %); from the
session's start git 28.8 -> 10.2 M (-64 %).

## Next: single putcs, ctui-vms's startup (noted in session 219)

1. **Single putcs.** (**Built** in session 220, see "Single putcs as
   built" below.) ctui-top draws its boxes and graphs a cell at a time
   (`ctui_widget_putc`), so the puts run doesn't reach it: `widget_put` is
   19 % of its screens instructions, `ctui_cell_set_ch` 8 %. Per cell ~70
   instructions: the bounds checks against widget and compositor, spills,
   the `ctui_cell_set_ch` call (its `ctui_cell_width` lookup, the CONT
   checks on both sides), the style copy. Candidates: a fast path inside
   `widget_put` for a narrow codepoint (width 1 known without the call,
   the neighbours' CONT checks inline); or a call writing a run of cells
   (a graph row) at once. Verifier as for the puts run: widget_test's
   random rows of wide glyphs, the old per-cell `widget_put` kept as the
   reference, every cell compared. Measure on ctui-top's screens
   (callgrind) and a putc-only frame.
2. **ctui-vms's startup.** 65 % of its screens instructions are ld.so,
   but `LD_DEBUG=statistics ./ctui-vms --help`: ~2.8 M cycles (~1 ms), 58
   libraries (libvirt's graph), 21k relocations. Small in time; worth it
   only if a start matters (ctui-vms opened from the shell). Idea to
   measure first: libvirt behind a plugin dlopen'd at first use (the
   screen up before libvirt loads), or prelinking flags
   (`-z now` vs lazy binding, `--as-needed`). Decide on numbers.

## Single putcs as built (session 220)

Benchmark: a 240x60 widget filled by single `ctui_widget_putc`s, best of
20000 pinned to one core (300 runs moved with the clock), ASCII only and
a ctui-top mix (spaces, box drawing, braille, `█░`, letters), logging at
WRN|ERR. Instructions from callgrind.

Instructions a put: callgrind's total less the benchmark's own loop,
over the frame's 14400 puts x 5. Frames pinned, gcc -O2, ASCII / mix;
"-" = not timed pinned.

| step | instructions a put | frame |
|---|---|---|
| before: `widget_put` 80, `ctui_cell_set_ch` 32, `ctui_cell_width` 17, the wrapper 16 | 147 | 108 / 110 us |
| a fast path in `widget_put` (narrow glyph inside both: write + the two CONT mends) | 103 | - |
| the rest moved to `widget_put_any()`, `noinline` (its calls' register saves were on every put) | 96 | - |
| unsigned bounds; ASCII, box drawing, blocks, braille known narrow inline | 67 | - |
| `widget_put` inline into the wrappers | 60 | 108 / 109 us |
| **the style by value**, to `widget_put_any()` too | 70 | **58 / 62 us** |

The instructions went first and bought nothing: the wrappers build their
style on the stack in pieces (a 4-byte, an 8-byte and a 1-byte store)
and the copy into the cell read it back as one 16-byte load -- a failed
store-to-load forward, ~30 cycles a put whatever else it did.
`putc_cell` with a style built long before ran the same fast path in
46 us, which showed it. Passed by value with no address taken, gcc keeps
the style in registers (a few more instructions packing its bytes, half
the time). Clang still stages it (ASCII 93 -> 91 us); it only
builds the sanitizer flavours here. A field-by-field copy was ruled out:
it leaves the cell's padding byte stale, and flush compares rows with
memcmp.

**Verifier**: widget_test's `ref_putc()` is the old general path from
public pieces (widget_cell_at's bounds, `ctui_cell_set_ch`, the style
over what it wrote); the puts check now uses it too. 40000 random puts
through putc, putc_cell, _256, _rgb and _rgb_fg -- narrow, wide, zero
width, controls, a CONT, clusters of both widths, U+25FD and U+2614 (wide
neighbours of the inline ranges) -- onto rows of wide glyphs, at the
edges and outside the widget and the compositor, a group member too, the
last 2000 with E_DBG on (the general way); every cell bytewise and
putc_cell's width compared. Every codepoint of the inline ranges is
checked narrow against the table. Planted: either mend dropped, the box
range widened to U+26FF, the compositor's addressing instead of the
slice's, the widget's right bound off by one -- each fails.

ctui-top's screens run: 5.06 -> 4.15 M instructions (-18 %), its screens
identical to the old build's run back to back (the `/` usage line is
live statfs and drifts between runs).

## ctui-vms's startup measured (session 220)

| | time |
|---|---|
| `ctui-vms --help` (whole process) | 7.8 ms (ctui-git 0.95, ctui-top 0.63, `/bin/true` 0.36) |
| first byte in a pty, `-c test:///default` | 8.2 ms; the list at 9.8 ms |
| first byte, qemu:///system, virtqemud warm | 8.8 ms; the list at 16.0 ms |
| a cold virtqemud (socket activation): systemd alone | 17 ms, before the daemon's own setup |

(medians of 20-200 runs; first byte and list from fork, in a pty.)

Where `--help`'s time goes: callgrind 39.1 M instructions, 37.3 M of them
in ld.so -- symbol lookups. `LD_DEBUG=statistics` reports only ~2.6 M
cycles and undercounts; the wall time agrees with callgrind. 58 libraries
(libvirt's graph: gnutls, curl, ssh, krb5, ICU, glib/gio, systemd,
libstdc++ ...), 21k relocations, and every one of them is linked
`BIND_NOW` (Arch's default), so all of them are bound at start, each
lookup walking up to 58 objects' hash tables. Bindings by object:
libvirt 4437, libstdc++ 2653, gnutls 1204, gio 1006, leancrypto 958,
libxml2 923 ... Nothing in our link line changes that: `--as-needed`
leaves libvirt's own NEEDED, lazy binding is off in the libraries
themselves, prelink is gone.

The one lever: libvirt dlopen'd after the first frame. `apps/vms/virt.c`
is already the boundary (132 of the app's libvirt calls, 88 functions;
virtev.c one, plus libxml2 for the XML), so a `plugins/virt.so` behind
virt.h's API is a contained refactor. What it would buy: the frame (the
header, "connecting") ~6 ms sooner; the list no sooner, since loading
and connecting are still in series before it. 16 ms to the list is
already about one 60 Hz frame, under opening a kitty window and well
under a cold virtqemud.

## A ctui-mus visualiser for flushbench (session 220)

`tools/mus_viz_record.py OUT.vt` (ctui-wm): a generated track (chords
with harmonics, bass, kicks, hats, a wobbling lead, noise) played by
ctui-mus with a layout of mostly its four visualisers, 60x200 in a pty,
recorded in the pty harness's format. Sound goes through ctui-mus's
`tools/pw-private.sh` (its own PipeWire, a null sink; the output forced
to "pipewire", so a failed open falls to null, never ALSA), and the
kitty variables are dropped -- inside kitty, the visualisers otherwise
negotiate graphics and the recording is pixel payloads, which flushbench
can't replay. Traps on the way: flush writes only what changed, so a
marker like "1 track" never shows whole in the stream (the keys go at a
fixed 3 s, after the library scan); and a stale sandbox state (saved
playlists) changes the first screen.

15 s of playback, flushbench at today's ctui:

| | |
|---|---|
| frames | 752 (~50/s) |
| cells changed | 343k (~456 a frame: the spectrogram scrolling ~100x50 cells, the spectrum's background bars) |
| bytes, ctui-mus's pinned ctui (4c00ad0) | 3.61 MB |
| bytes, today's flush | 2.60 MB (7.6 a changed cell: short runs of basic background colours) |
| flush | 20.9 ms (28 us a frame, 61 ns a changed cell); the compare alone 2.1 ms |

The same cells in flushbench's VT and in kitty's own parser
(check_flush_kitty.py, 753 frames). Against the text screens corpus
(1933 frames, 0.60 MB) this one is colour-bound: twice the bytes per
changed cell.

**ctui-mus end to end** (its CPU over the 15 s, three runs each): its
pinned ctui 3.9-4.1 % of a core, built against today's ctui 2.9 %
(-27 %), 3.6 -> 2.6 MB written. Callgrind of the latter (valgrind's
single core, 629 frames): c-µdsp's FFT 31 %, `cosf` 11 % (6.8 M calls),
loudness 8 %, scope 6 %, Hann 2 %, R128 2 % -- the DSP about half;
`ctui_widget_putc` 11 %, flush and its compare ~5.5 %, PCM decode 4 %,
the spectrogram's render 2 %. The `cosf`s are the legacy spectrum
(`udsp_spectrum_magnitude`: the Hann window computed per sample on
every FFT, a complex 8192-point FFT); c-µdsp's planned path (window
table with the 2/n folded in, real FFT, power) is already in ctui-mus's
pinned c-µdsp (3ff0120 < faf4da0), only unused. c-µdsp's bench:
`bars128_old8k` 176 us, `bars128_planned8k` 10.4 us (17x); at ~55
spectra a second, ~1 % of a core -> ~0.06 %.

**Done in ctui-mus (session 220)**: its ctui bumped to 0f401b9, and
`audiovis.c` on the plan -- planned per sample rate (made again when
the rate changes), one power pass for the bars
(`udsp_spectrum_bin_planned`) and the spectrogram (`push_mag` on
sqrt(power) x n/2: |X| back from the plan's (2/n)^2-scaled power, so no
new c-µdsp API). Checked against the legacy path on 2800 windows (sines,
noise, a chirp, silence, DC, clipping, harmonics; 44.1 and 48 kHz): bars
within 0.006 dB, spectrogram bytes the same but 19 of 537 600 off by
one at a quantization step. audiovis_test: a tone whose band differs
between the 44.1 and 48 kHz plans at both rates peaks in the right bar
before and after a rate change (a plan made once fails it). ctui-mus
while visualising, mus_viz_record.py, three runs each:

| ctui-mus | CPU, 15 s of visualisers | bytes |
|---|---|---|
| HEAD (ctui 4c00ad0, legacy spectrum) | 3.9-4.1 % of a core | 3.6 MB |
| ctui bumped | 2.9 % | 2.6 MB |
| + the planned spectrum | **1.9 %** | 2.6 MB |

Its make check clean (2003 x3, lint 0 new), its screens the same as
HEAD's.

## s4 as built (session 221, c-µdsp)

A ULP checker and knob sweeps beside c-µdsp's `make bench`
(../c-µdsp's bench/README.md "ULPs" and "Sweeps" have the tables):

- `bench/ulp.c`: every kernel over a corpus (the bench's music, silence,
  DC, an impulse, Nyquist, a full-scale square, noise, -120 dB, +60 dB, a
  chirp) against a double reference (an n^2 DFT from an exact twiddle
  table, the K-weighting as textbook DF-I biquads, ...), the error in ULPs
  of a scale per kernel (the value; the input sample for windows; the
  largest output for transforms; sum |x| for a sum; exact for peak,
  min/max and the stereo average) and a tolerance written down per
  kernel; the synthesis half's recurrences and the scope by a hash of
  their bits only. One line per kernel, exit 1 over a tolerance.
- `bench/ulp.py` (`make ulp`): every build in one table, `!` over the
  tolerance, `*` bits unlike the plain-C build's; ~8 s for 11 builds.
  `make test-variants` runs ulp.c in each variant too (+2-6 s each).
- `bench/sweep.py KNOB`: every value of a knob per build, the candidates
  ulp.c passes timed like matrix.py (pinned, medians); knobs `acc`
  (`UDSP_ACC`), `unroll` (`UDSP_NO_UNROLL`), `chunk` (`RMS_CHUNK`),
  `contract` (`-ffp-contract`). The source only made the first three
  overridable (`#ifndef`); matrix.py's `build()` takes extra flags.

What it found:

- The table FFTs are within 1.3-2.7 ULPs of the largest bin up to 8192
  points; the old `udsp_fft_forward()` 40 (its twiddle recurrence).
  Power, magnitude 1.1, softclip 2.9, rms 0.6, the exact ones exact.
- **clang contracts by default** (`-ffp-contract=on`, `-std=c11` or
  not): its AVX2 builds' bits differ from every other build's, the
  synthesis half's too; within the tolerances. ctui-daw passes
  `-ffp-contract=off` already; ctui-mus and ctui-wm build with cc (gcc
  here; clang only in their sanitizer flavours, no -O2 -march there).
- rms's error is the combine, not the lanes: the accumulators are added
  in float (`acc[0] += acc[a]`, `udsp_vsum`). `UDSP_ACC=16` on SSE2 goes
  over the 1-ULP tolerance (1.19 on noise), 1 too (2.26: 512-term lanes)
  -- the verifier turning faster-but-worse candidates away, as meant.
  Combining in double would be under 0.5; left (every pinned test value
  would move for a rounding's worth).
- The sweeps confirm the hand-picked values: ACC=8 best or within noise
  in every build; the unroll pragma 1.3-2.7x on gcc, nothing on clang;
  RMS_CHUNK 16384 saves 6 us per million samples on SSE2 only. FMA with
  AVX2: svf -14 %, osc_sine -12 %, the 8k bars -10 %, but gcc's lufs +13
  % and mix_add +40 %, and the synthesis half's bits change (µOS's
  renders): stays off.
- Noise: a kernel moves up to ~4 % run to run (clang's block_fused
  1289-1424 ns); sweep.py's winner threshold is 5 % and a winner should
  repeat.

So s4's sweeps have no win to take; the checker stays as the gate any
c-µdsp speed change passes (its CLAUDE.md "Speed"). For s5: the kernels
left are serial recurrences (SVF, delay, the LUFS biquads), where search
over C variants has little room; voices in lanes (ctui-daw d2) is
layout, not search.

## s5 recon (session 221)

Is LLM/evolutionary or STOKE-style search worth it on c-µdsp? Cycles
per sample (gcc -O2 -march=x86-64-v3, 4.7 GHz, bench.c's sizes):

| kind | kernels | cyc/sample | headroom |
|---|---|---:|---|
| reductions, elementwise | rms, peak, sum, minmax, mix_add, gain, softclip, power | 0.08-0.5 | at the two-loads-a-cycle roof; none |
| transforms | fft_real 2048, block_fused, bars128_planned8k | 2.6-4.8 | ~1.4x in theory (2048 real: ~0.4 us at AVX2 peak, ~0.8 achievable; 1.14 now) |
| serial recurrences | svf 20, lufs/r128 12, osc_noise 6, delay 3.3 | 3-20 | latency-bound per chain; see below |
| oscillators | sine, saw, square, triangle | 0.6-3.2 | divps-bound (bench/README.md); bits fixed by µOS |
| analysis per frame | scope 35 (15 us), dbfs28 | - | algorithmic (an FFT correlation) or nothing |

What it costs the consumers: ctui-mus's spectrum ~8 us x 55/s = 0.05 % of
a core, the scope 15 us x 60/s = 0.09 %, an SVF 0.02 % per instance.

- **The win is layout, not search.** `udsp_svf_stereo()` runs channel 0's
  1024 frames, then channel 1's: one serial chain at a time (sub, mul,
  add, clamp, mul, add, clamp: ~20 cycles, exactly what it measures).
  Both channels in one loop -- the same operations per channel, so the
  same bits -- measured in a scratch prototype (all three modes,
  memcmp'd after 50 blocks): gcc -O2 9.6 -> 5.4 us, gcc -v3 8.7 -> 4.8,
  clang -v3 8.8 -> 5.8 (1.5-1.8x). `r128.c`'s `channel_sumsq()` is the
  same shape (one channel's K-weighting at a time): the same change
  should near-halve a ReplayGain scan. ctui-daw's polyphony (voices in
  lanes, d2) is this idea at width 8.
- **The FFT's ~1.4x** is what FFTW's planner searches for (radices, stage
  fusion, codelets); worth ~0.02 % of a core to ctui-mus. Not worth it.
- **osc_noise** (xorshift32, 6 dependent ops = 6 cycles) is a STOKE-sized
  kernel with a bit-exact spec, but a jump-ahead is a GF(2) matrix (no
  cheaper than the steps) and it costs 0.01 %. Not worth it.
- Bit-exactness to µOS fixes the synthesis half's arithmetic: a search
  could only reorder, never re-associate; the analysis half is near its
  roof or tiny in absolute terms.

Verdict: s5 not taken up. Out of it, two plain changes worth making in
c-µdsp when wanted: the SVF's channels interleaved and r128's, each
checked bit for bit (ulp.c's hash, ctui-daw's goldens).

**Built** the same session (c-µdsp): `udsp_svf_stereo()` both channels
in one loop through an inline `svf_step()`; r128's `channel_sumsq()`
two weighted channels at a time (an inline `kweight_step()`, their sums
added to the block in channel order as before). ulp.c got an `r128`
bits case (stereo, and 5.1 with its LFE skipped); hashes before and
after identical in gcc/clang, SSE2/AVX2, scalar; ctui-daw's µOS goldens
pass against the checkout. SVF 1.75-1.82x (9687 -> 5532 ns gcc -O2,
4166 clang -v3); r128 1.5-1.8x (gcc -O2 2.76 -> 1.85 ms, clang -O2 5.39
-> 2.99), except clang -v3 with its default contraction (3.28 -> 3.45:
fused chains, latency either way; no consumer builds so).

## s6: c-µdsp's second pass (session 255)

The user's ask: c-µdsp had doubled since s4/s5 (effects, the FM
operator, bands, convolution, the sincs), so another search. A matrix
over every kernel (c-µdsp's bench/results/s255-before.tsv), ctui-daw's
offline render of a project under callgrind (the FM synth 57 % of the
DSP), then the kernels by cost, each change holding the bits (ulp.c's
hashes vs the commit before, five builds; ctui-daw's suites with µOS's
goldens; the project's render the same bytes). c-µdsp's bench/README.md
"The second pass" has the table and the reasoning. gcc -O2:

- `fmop_table` 5.0x: a table operator without feedback ran the
  feedback's chain anyway (0 times the last outputs).
- `comp` 3.3x, `udcomp` 2.7x, the gate 2.0x: the dynamics in passes
  over the gain buffer -- the level, log2 / the curve / exp2 in lanes
  (their scalar operations in order), the smoother alone serial.
- `openv` 2.5x: a segment's frames in one loop over locals.
- `eq` / `eq48` 1.8x, `xover3` 1.6x: **gcc's SLP vectoriser packs a
  stereo pair's two chains into 2-lane vectors and clears the upper
  lanes after every op (a movq on the chain)** -- the chain doubles.
  `UDSP_NO_SLP` (simd.h) on those functions; clang was unaffected.
- `vsinc` 1.6x (bounds tests off a window inside the input), the
  disperser 1.3x (four stages a frame: eight chains in flight), the FM
  feedback 1.04x (the sine inline: it's ~70 cycles of latency).

Not taken: the convolver's accumulator in registers (1.3x slower: the
spectra are L3 bandwidth, strided slices defeat the prefetcher), the
FDN on locals (no change). Of what was left, the user's calls (same
session): **built** -- the disperser as a wavefront in vector lanes
(stage k in lane k, a frame behind: 2.5x gcc -O2 on top, 6.5x AVX2,
8.9x clang -v3 over the start; the same bits, a test of blocks 1 ..
250 frames), the fixed sinc's four accumulators with its branches out
of the loop (1.9x; new bits, the same on every build), ctui-daw's
convolver in three stages 64 / 512 / 4096 (a 4 s response 1.4 -> 0.46
% of a core, true stereo 2.7 -> 0.71 %, its worst block lower too:
811 -> 404 us; 8192 or four stages measured worse). **Later**: FM
feedback across voices in lanes -- several `UDSP_FMOP` in one call
(the same bits per operator), ctui-daw's FM rendering an operator of
all its voices (or both sides) at once instead of voice by voice; its
feedback chain (~70 cycles a sample) is the FM synth's cost now. In absolute terms the project rendered 7.9 s in ~34 ms
before and ~33 after: its FM is mostly the feedback chain; the gains
land on EQ Eight, the compressors, multiband, warped clips and table
operators.

Found on the way: c-µdsp's test-variants directories kept `=` from
`-march=...`, so their `.d` rules read as assignments and those variants
ignored header changes (fixed); `ctui-daw render` spends ~77 % of its
instructions in the VST3 scan cache before rendering (ctui-daw's, ~10
ms of a 45 ms run here).

## s7: ctui-daw's engine on real-sized projects (session 256)

The user's ask: the engine (+ what's around it) the way c-µdsp was
done -- but a real-sized project first. s6's callgrind project was
three tracks; an FL project of the user's runs ~50 lanes, automation
clips included. So, before any change, baselines.

**The projects** (ctui-daw `tools/genproj.c`, `make genproj`): three
made-up songs built through the model and saved as project folders --
dubstep (140 BPM, 5 bars), house (124, 4), drum & bass (174, 6), ~9 s
with the tail. Each: 48 tracks (groups Drums / Bass / Synths / FX / Vox,
returns A Reverb / B Delay / C Hall (a convolver) / D Room), 26
automation lanes (wobbles drawn on an FM cutoff, 16th-step drawn lanes,
ramps on a riser, the snare roll, the drum bus's low cut; volume, pan,
send lanes), 120-176 clips, 636-804 notes. FM basses with feedback, an
instrument rack (FM + saw) with an LFO and a random modulator and two
macros, a three-saw supersaw rack, pads, plucks, bells, arpeggiators, a
chord effect, a percussion drum rack with a reverb return; OTT
(Multiband Dynamics) on the basses, a three-band split rack on the bass
bus, six sidechains keyed by the kick, EQ Eight on almost every track
(52 in all), a mastering chain. Audio: a drum loop warped from 128 BPM,
a warped vocal phrase, riser, downlifter, impacts, a 20 s atmosphere;
the one shots and loops synthesised into each project's samples/. It
needn't sound good -- every stem was checked to make sound -- only cost
what a real one does. Drawn from a fixed seed: the same project bytes
and the same render bytes every run. The three share one layout (only
tempo, patterns and names differ), so they cost alike.

**The bench** (`tools/dawbench.c`, `make bench`; `BLOCK=N`): the
project loaded whole (no streaming, no plugins), rendered a quantum at
a time as the realtime thread plays it (`daw_render_next(r, buf,
quantum)`: the same plan and score cuts as live), each block timed;
best of 3. Baseline, gcc -O2, blocks of 256 (5.33 ms deadline):

| project | % of a core | block median | p99 | worst |
|---|---|---|---|---|
| dubstep | 22.3 % | 1.19 ms | 1.61 ms | 1.74 ms |
| house | 22.2 % | 1.18 ms | 1.59 ms | 1.73 ms |
| dnb | 23.2 % | 1.23 ms | 1.64 ms | 1.88 ms |

128-frame blocks 22.9 %, 1024 21.7 %: the plan's cost a block is small,
the DSP is what counts. Load ~30 ms, the plan's build ~47 ms. (`ctui-daw
render` of an empty project: 0.27 s, the VST3 scan cache and the WAV.)

**The plan's clock** (`make PROFILE=1`, objects in build-prof/;
ctui-daw `src/engine/profile.h`): `-DDAW_PROFILE` compiles in
CLOCK_MONOTONIC reads around every instance's process() (an effect's,
an instrument's, a MIDI effect's) and each of the plan's own steps
(automation, MIDI delivery, modulators, glides) and buffer-op kinds
(clear, copy, mix, scale, meter, stem, delay compensation, audio clips,
a rack's split), summed into the plan; `daw_plan_profile` /
`daw_plan_profile_inst` read them (zeros in a plain build). dawbench
prints them by device type / plan step, by track and by instance. Wall
time, caches and all -- where callgrind counts instructions. It costs
1.7-3 % (the clock lives in profile.c, which has its own POSIX feature
macro: musl, and glibc without pkg-config's `-D_REENTRANT`). Dubstep,
2178 ms over 9.57 s of audio:

| | instances | % of the render | % of a core |
|---|---|---|---|
| EQ Eight | 52 | 28.9 % | 6.57 % |
| Reverb (FDN) | 6 | 10.8 % | 2.46 % |
| Synth | 14 | 8.9 % | 2.02 % |
| Multiband Dynamics | 7 | 7.3 % | 1.67 % |
| audio clips (op) | -- | 6.2 % | 1.40 % |
| Chorus | 7 | 5.7 % | 1.30 % |
| Sampler | 19 | 4.3 % | 0.97 % |
| FM | 5 | 4.2 % | 0.96 % |
| Convolver | 2 | 4.1 % | 0.93 % |
| Compressor | 23 | 3.7 % | 0.84 % |
| Delay | 7 | 3.4 % | 0.77 % |
| Saturator | 10 | 2.4 % | 0.56 % |
| mix (op) | -- | 2.3 % | 0.53 % |
| Disperser | 2 | 2.1 % | 0.47 % |
| outside the plan | -- | 1.4 % | 0.31 % |
| stems, meters, delay comp., glides | -- | 3.1 % | 0.71 % |
| everything else | -- | < 1 % | |

House and drum & bass alike (EQ Eight 29.0 / 27.7 %; their audio clips
7.0 / 8.9 %: more loop, faster). The plan's own work -- automation 0.1
%, modulators 0.1 %, MIDI 0.0 %, the buffer ops but the clips ~5 % -- is
small; the
render outside the plan (the score, the transport) 1.4 %. By instance
the costliest are the reverbs and convolvers (~40 ms each, ~0.4-0.5 %
of a core), the pad's synth (8 voices, long chords), the Keys' FM; by
track the Perc Kit (four pads' EQs and a reverb), the pad, the growl
rack.

callgrind (instructions) agrees on the order: EQ Eight 33 % (all of it
in `udsp_eq_stereo`), the warped clips' `udsp_vsinc_run` 6 %, the FDN 9
%, plan.c's own 3.6 % plus its delay compensation 2 %, the crossover
3.6 %, the disperser 2.3 %. s6's "the FM synth 57 %" was a
three-track project's: in a real-sized one FM is 4 %.

**Leads** (not yet looked into; the next steps' order):
1. **EQ Eight, 29 %**: 52 instances x 6 bands on. A guess, unchecked:
   bands on but flat (a 0 dB bell or shelf: the default's bands 2, 4,
   7 in genproj's EQ) still filter. Skipping identity bands would
   change no bits. Then the band cascade itself (c-µdsp's eq.c).
2. **The reverbs, 11 %** (six FDNs, the most per instance with the
   convolvers).
3. **Audio clips, 6-9 %**: the warped clips' varispeed sinc.
4. **Multiband 7 %, chorus 6 %, synth 9 %** (voices).
5. The plan's buffer ops (~5 %: mix 2.3, stems 0.9, meters 0.9, delay
   compensation 0.7) -- to check: a stem op with no stem wanted still
   costs 0.9 % (its fader's ramp is worked out before the op looks).

### s7, the leads taken (session 257)

Every change the same bits: dawbench now prints an FNV-1a hash of the
render (and `--dump F` its floats), the three projects' hashes at blocks
of 256 unchanged on gcc -O2 and -march=x86-64-v3 (264649dc... /
1dbb8c8a... / fb10ba72...); c-µdsp's ulp hashes vs before on gcc -O2,
x86-64-v3, AVX, the scalar build; its suites in all ten variants;
ctui-daw's 1973 assertions on gcc, -v3, clang and SAN=1.

| | before | after |
|---|---|---|
| render, gcc -O2 (% of a core, dubstep / house / dnb) | 22.3 / 22.2 / 23.2 | 16.5 / 16.4 / 17.0 |
| render, -march=x86-64-v3 | -- | 14.9 / 15.0 / 15.5 |
| block median (dubstep, 256) | 1.19 ms | 0.87 ms |
| EQ Eight (dubstep, PROFILE=1) | 630 ms | 220 ms |
| daw.reverb | 236 ms | 136 ms |
| the warped clips (op audio) | 134 ms | 81 ms |

1. **EQ Eight**: the guess was wrong -- eq8.c already skipped flat
   bands. Its cost was the recurrence's latency, ~17 cycles a section
   a frame, seven sections (a 48 dB cut and three bells) one after
   another. c-µdsp's new `udsp_eq_chain(bands, n, io, frames)`: the
   bands' sections as one wavefront in vector lanes (disperse.c's:
   section k in lane k, a frame behind; a ramping band on its own), the
   same bits as udsp_eq_stereo band by band (tests: 1-8 bands, ramps,
   calls of 1500 .. 1). Kernel (seven sections, 1024 frames): 26.2 ->
   8.1 us gcc -O2, 26.1 -> 6.7 -v3, 24.4 -> 8.8 clang (gcc needed the
   channel loop unrolled: 11.0 before). And eq8.c renders a whole block
   when nothing glides (no smoother moving, no ramp: the periods'
   updates would be no-ops) instead of 32 frames at a time.
2. **The reverbs**: the FDN's eight lines in lanes (`fdn.c`'s
   fdn_lanes: the read's Hermite, the damping, the Hadamard's butterflies
   as lane swaps, the push; AVX2 gathers for the taps; the outputs' sums
   still in line order). 78.9 -> 42.3 us gcc -O2 (1.9x; gcc needed every
   small loop unrolled -- rolled, the state spilled and it was *slower*,
   90.6), 74.2 -> 35.1 -v3, 2.2-2.5x clang. `-fno-strict-aliasing`
   (pipewire's pkg-config flags, so all of ctui-daw's) measured: no
   difference to any kernel. The device: whole blocks when settled, its
   two wet cuts through udsp_eq_chain.
3. **The warped clips**: vsinc's weights four taps a step in double
   lanes (SSE2 / AVX intrinsics, AVX2 gathers for the table), a stereo
   input's two dot products in four-float lanes. 186 -> 111 us gcc
   -O2, 167 -> 110 -v3 (1.5-1.7x): now the conversions (double -> int ->
   double -> float a tap) and table reads. A new test holds it to the old
   tap-at-a-time code (kept in sinc_test.c) at speeds 0.37 .. 6, 1-3
   channels, both window edges: exact, or within 1e-5 under clang with
   FMA (it fuses the reference's taps by default; DESIGN.md "Bits").
4. Not done: Multiband (10 % now; its crossover is a DAG, not a chain --
   a wavefront needs a per-lane input shuffle), the chorus (7.6 %: its
   voices x channels are four lanes, the FDN's recipe), the synth (12 %).
5. The stem op's delay runs whether a stem is wanted or not on purpose
   (plan.c: stems stay in step): left.

**The two calls below, built later in session 257** (ctui-daw's notes/daw.md "The
engine's speed: two calls"): automation every control period (renders
the same bits at any block size; the projects' hashes now 64f24f4c... /
bc78a894... / eed33266...), effects asleep under -90 dBFS live only
(16.5 -> 15.8 % of a core, within -85 dB of the render).

**Found: automation is sampled once a block.** The renders differ by
block size (from frame 234 at 128 vs 256, up to 0.07): `automate()`
(plan.c) evaluates every lane at the block's first frame. With it off
the three projects give the same bits at blocks of 100, 128 and 256 --
it's the one thing that does. A choice to make (the user's): lanes at
the effects' control period (DAW_FX_STEP, 32 frames, counted from the
song's start) would make renders block-size independent again, at a
cost of moving every automated render's bits once.

**Measured: silence.** Effects get all-zero input in ~17 % of their
process() time (~11 % of the render; scratch instrumentation, not kept):
71 ms of dubstep's 1392 also give zeros out (a filter at rest -- skippable
without a bit changing, if a device can tell its state is all zeros),
101 ms ring out tails. A tail-based skip (Ableton's sleep) would save
more but changes bits (the user's call). These made-up projects play
almost throughout; a real one has more gaps.

### s7, the next leads (session 258)

Lead 4 -- the synth, Multiband, the chorus -- and FM and the reverb on
the way. The same bits throughout: the render hashes at 256 unchanged
on gcc -O2 and -v3 (64f24f4c... / bc78a894... / eed33266...) and under
clang (a4e43941... / db021117... / 9031d885..., which HEAD gives too:
clang's renders differ from gcc's, before this session as well -- to
look into, ctui-daw's CLAUDE.md says they shouldn't); c-µdsp's ulp
hashes vs HEAD in gcc -O2, -v3 and scalar; its suites in every variant;
ctui-daw's 38 suites on gcc, SAN=1, TSAN=1, -v3, clang.

| | before | after |
|---|---|---|
| render, gcc -O2 (% of a core, dubstep / house / dnb) | 16.8 / 16.6 / 17.3 | 14.5 / 14.5 / 14.9 |
| render, -march=x86-64-v3 | -- | 12.8 / 12.9 / 13.3 |
| render, clang -O2 | 16.1 / 16.1 / 16.6 | 13.7 / 13.8 / 14.4 |
| block median (dubstep, 256) | 886 us | 769 us |
| the synth (dubstep, PROFILE=1) | 192 ms | 141 ms |
| Multiband | 164 ms | 113 ms |
| the chorus | 123 ms | 85 ms |
| FM | 91 ms | 57 ms |
| the reverb | 140 ms | 114 ms |

1. **The synth**: callgrind put 45 % of it in control(), every 32
   frames: a loop over all 282 knobs' smoothers to find the gliding
   ones, the matrix's 16 rows (most off) twice per voice, and per voice
   two `udsp_note_inc`s and a cutoff `udsp_exp2` -- a chain of eleven
   double divisions each, ~230 cycles. Now a bitset of the gliding knobs
   (val() one load: every knob's value in its smoother), the matrix over
   the rows with a source, and the increments and the filter's
   coefficients only when their inputs move (ctui-daw cr.h `DAW_MEMO`,
   the last argument and value; NaN at first). The audio half (two
   oscillators, the ZDF, two envelopes a voice) left: the ZDFs of the
   voices side by side in lanes measured no faster here (a voice or two
   sound at a time; the transposes and idle lanes cost the overlap) and
   were dropped.
2. **FM**: the same control code (427 knobs); memos on its operators'
   increments, levels, key gains, cutoff and filter. 91 -> 57 ms.
3. **Multiband**: three bands are seven sections a channel in a graph
   -- each split's first section, its low and high second, band 0's
   allpass at split 1. c-µdsp's xover.c runs them as one wavefront: four
   4-lane vectors (both splits' firsts, their lows, their highs, the
   allpass + two idle lanes), each a frame behind the one feeding it, one
   shuffle a step; the edges masked. 3.8-4.3x on the kernel; a test holds
   it to the old section-at-a-time code (kept in xover_test.c) at calls
   of 1 .. 256, retuned, in place. The device: whole blocks when the
   splits settle. The three compressors (their detector and ballistics
   recurrences one band after another) are what's left: ~40 % of it.
4. **The chorus**: its four reads a frame (two voices x two channels;
   three in ensemble) now a run of 64 at a time -- the delays first, the
   sweep through c-µdsp's new `udsp_osc_sines`, then `udsp_line_reads`
   (out[j] what `udsp_line_read` gives after j more pushes) where every
   delay reaches back before the run, else a frame at a time; the pushes
   after (`udsp_line_write`). The reads were no faster as gathers on
   SSE2 (2.19 vs 2.20 ns a frame): a read's four taps lie side by side,
   so `udsp_vtaps` loads each lane's four at once and transposes (1.21;
   x86-64-v3 1.71 -> 0.85), gathering only where a lane wraps the ring.
5. **The reverb**: the FDN's reads through the same `udsp_vtaps` --
   1.3x on SSE2, 1.1x on v3 (its AVX2 gathers were most of the way).

What's left, by PROFILE=1 (dubstep, 1430 ms): EQ Eight 15 % (a
wavefront already: 52 instances), the synth 10 %, the reverb and
Multiband 8 % each, the sampler 7 %, the convolver, the chorus, the
audio clips, the compressor (23 instances) 6 % each.

### s7, items 1-3 (session 259)

1. **clang vs gcc**: not the engine. Projects made by the same genproj
   render the same bits under both (64f24f4c / bc78a894 / eed33266);
   the difference was genproj's: the hats' `note(..., 36 + (int)(rnd()
   * 4), (float)rnd_in(0.4, 1))` drew its two randoms in the compiler's
   argument order (gcc right to left, clang left to right), so each
   compiler made its own projects from track 13 on. The velocity is now
   drawn first, as gcc did: the projects, and every hash written down,
   stay as they were; clang's genproj writes the same files.
2. **The compressors side by side**: c-µdsp `udsp_udcomp_gains` (n <= 4
   up / down compressors, Multiband's bands), their RMS and smoother
   recurrences (both `s = x + a (s - x)`, RMS's with a = its pole) frame
   by frame together in scalar code -- `follow()`, no lanes or
   transposes: the CPU overlaps the chains. gcc -O2 needed `UDSP_UNROLL`
   on the rows (else the states stay in memory). Three bands 23.6 ->
   16.1 us per 1024 frames (gcc -O2), then instruction-bound: ~82
   instructions a band-frame at IPC ~4 -- runs of 16-128 frames, to
   overlap a run's smoother with the next run's vector passes, were
   slower at every length and dropped. So fewer instructions: exp2's and
   log2's Horner loops unrolled (`UDSP_UNROLL`: the counter and table
   loads were as many as the arithmetic at -O2), the key's peak and
   squares in lanes (`udsp_vlr`: W stereo frames into two vectors; vabs
   loses only -0's sign and a NaN's, which the floor and log2 never
   see), the floors folded into the log pass. comp 6.2 -> 5.4 us, udcomp3
   16.1 -> 15.2 (gcc -O2; v3 8.9). Multiband 113.8 -> 96 ms, the
   Compressor 79 -> 72 (dubstep, PROFILE=1). The Compressor's one chain
   a device (peak, by default and in genproj) leaves nothing to overlap.
3. **The synth's audio half**: the ADSR as a loop per stage (the
   switch's operations a frame, in order; a held sustain or idle a
   fill) and `udsp_adsr_skip` (env 2 is only read at the periods'
   starts); the ZDF's mode out of the loop, and `udsp_zdf_monos`: the
   sounding voices' filters side by side, as the compressors (four 3.1x
   on gcc, 3.3x clang). Both under `UDSP_NO_SLP`: hoisting the mode let
   gcc's SLP pack ic1 / ic2 into one vector (shuffles on the chain, 6.9
   -> 11.0 us); clang packs them too when the one filter is zdf_rows()'s
   first row, so a single filter keeps a function and loop of its own.
   The synth 141 -> 132 ms: its voices rarely overlap (a voice or two
   at a time, session 258), so the filters gain least where most of
   the synths are.

The three projects (`make bench`, 256): gcc -O2 14.0 / 14.2 / 14.5 %
of a core (14.5 average after 258), -v3 12.6 / 12.5 / 12.8, clang
13.4 / 13.5 / 14.2 -- the same hashes on all three.

Each of them is held to the code before it by a test (dyn_test:
three side by side vs one at a time; adsr_test and zdf_test: the old
loops kept as references, random gates / settings / block lengths,
1-6 filters of mixed modes), c-µdsp's ulp `dyn` hash (udcomp added to
it) the same as HEAD's in every build but gcc-O2-v3-fma (contraction
moves with the code: allowed), and ctui-daw's render hashes.

### s7, the sampler, the reverb, the convolver's head (session 260)

Item 1 and most of item 2 of the list below as it stood, every change
the same bits (the render hashes 64f24f4c / bc78a894 / eed33266 on gcc
-O2, -v3 and clang; c-µdsp's whole ulp table identical to HEAD's in
every build, `make check`'s ten variants; ctui-daw's suites on gcc,
SAN, TSAN, -v3, clang).

1. **The sampler** (94 -> 20 ms, dubstep PROFILE=1). Its 19 instances
   are mostly silent (273 k control periods, 203 k voice-periods), so
   first the idle cost, in ctui-daw: a bitmask of the sounding voices
   (no 64-voice scans), a silent period written as zeros (what the
   empty mix times the volume is: +0), the volume's exp2 memoised
   (`DAW_MEMO`) and each voice's step only when its semitones change
   (`step_of`), the window filled a run at a time (a libc memcpy a
   frame was 6.4 M calls). 94 -> 30 ms. Then c-µdsp's
   `udsp_resample_cubic`: 95 % of the calls were drums at their root
   (step exactly one frame, fraction 0), now a copy -- what the
   Hermite at x = 0 gives up to a zero's sign, which the mix's adds
   lose; the rest UDSP_W outputs at a time, each lane's four points
   one load and a transpose (`udsp_vcols4`, out of `udsp_vtaps`),
   `udsp_vhermite`. 30 -> 20 ms. The ADSR's held fill was already
   session 259's stage loops: nothing left there.
2. **The reverb** (113 -> 101 ms). The FDN's lines' pushes wait for
   the end of a 16-frame block -- a read never reaches nearer than the
   shortest line (285 frames at 48 kHz, size 0.2), so the block reads
   none of its own -- then go in as runs (transposed, vector stores),
   and the two outputs' sums are taken across frames: no lane picked
   out a frame at a time (149 M + 88 M instructions before). Below ~3.4
   kHz a block wouldn't fit: a frame at a time, as before. ulp's fdn
   case now runs 120 uneven calls (the rings wrap) at 48 and 3 kHz; a
   block made too long on purpose showed up there as different bits.
   What's left is each frame's own work (the reads' transposes, the
   Hermite, the Hadamard, the input diffusers); reading a line across
   frames (four a load while its whole delay holds) would mean
   transposing back for the Hadamard -- not worth it for ~0.2 %.
3. **The convolver's head**: `udsp_conv_direct`'s sum over 64 taps was
   one chain of adds (latency-bound); four outputs' vectors side by
   side, each its own chain in the taps' order, 2.2-2.4x. On the way:
   gcc 16 -O2 kept those four sums on the stack (a store and a load a
   tap, 1.24x slower than before) because `udsp_vload` was a memcpy --
   it splits one into two 8-byte loads and leaves the vector in memory.
   `udsp_vload` / `udsp_vstore` are now a `may_alias`, `aligned(4)`
   vector dereference: no kernel slower (a full matrix vs before, the
   outliers re-run back to back), clang's disperse64 1.10x. The
   convolver as a device only moved ~5 %: its FFTs and spectra MACs
   are the rest, already vector code.

The three projects (`make bench`, 256, pinned to a core, 5 runs, A/B
against HEAD's binary back to back): gcc -O2 14.4 / 14.4 / 14.9 ->
13.3 / 13.4 / 13.8 % of a core, -v3 11.8 / 11.7 / 12.1 (12.6 after
259), clang 12.8 / 12.9 / 13.2 (13.7). c-µdsp's bench/README.md
"session 260" has the kernels' numbers.

### s7, the audio clips' weights (session 261)

The note's plan (one mu a side at speed <= 1, where the scale is a
power of two) didn't fit the projects: their loops play faster than
1 -- dubstep 140 BPM over 128 / 120 BPM loops is 1.09 / 1.17, dnb
1.36 / 1.45, house 0.97 / 1.03 -- and above 1 each tap's distance is
its own rounding. So instead, for any speed (c-µdsp `udsp_vsinc_run`,
callgrind: the weights ~66 % of its instructions, the stereo dot ~23 %):
- the table as pairs, each point followed by its step to the next (the
  read's t1 - t0, the same float subtraction made once at init): a lane
  one 8-byte load and no subtraction. Twice the floats (128 KB at 32
  zeros; `udsp_vsinc_floats` says so, ctui-daw sizes by it).
- the distances d0 - p + t stepped by 4 instead of made per group:
  exact in double (a few hundred frames and 32 bits of fraction), so
  the same values.
- AVX2's gather of the pairs: slower than the four loads on Zen 3 (85
  vs 75 us the bench's call at -v3), left out with the old gather.
- the stereo dot taken as the weights come (no store and reload of
  them): ~3 %, not kept.

The kernel 112 -> 82 us (gcc -O2), 110 -> 76 (-v3), 115 -> 83 (clang)
(c-µdsp bench/README.md "session 261"). What's left is the conversions
per four taps (to int, back, to float). The three projects (pinned, A/B
back to back, three runs each): 13.1 / 13.2 / 13.6 -> 12.9 / 13.1 / 13.2
% of a core, the render hashes unchanged. Gates: c-µdsp `make check`,
ulp.py's whole table = HEAD's (ulp hashes the table's points only, so
its hash is before's), sinc_test's tap-at-a-time reference reading the
pairs' points; ctui-daw's suites plain and SAN against the checkout.

### s7, EQ Eight's wavefront (session 262)

callgrind: 91 % of EQ Eight's instructions are `udsp_eq_chain`'s
wavefront, ~143 a frame for the usual seven sections (a 48 dB cut, three
bells). It was latency-bound: each step's input is the last step's
output, a section's output six operations after its input (~19 cycles
with the shift), against ~15 for one section's own recurrence and ~20
of work per frame on SSE. c-µdsp's new wavefront (bench/README.md
"session 262"), the same bits:
- lanes 2j and 2j + 1 are section j's left and right: the hand-off one
  shuffle a vector, the frame in and out one 8-byte load and store
  (before: a channel's sections in their own vectors, the hand-off an
  extract, a splat and a shuffle).
- section j at frame n - 2j where the registers allow (L = 2: the
  hand-off gets two steps). It keeps two steps' outputs, 4 G vectors
  live, so SSE spills past three vectors and keeps L = 1 there --
  which is the seven sections (G = 4) on the default build. AVX keeps
  L = 2 and at G = 4 the outputs in memory on purpose (an empty asm
  hides their address; store forwarding fits in two steps).
- the head, middle and tail as their own loops (no per-step input or
  output checks in the middle), each step's output buffer a constant
  index.
- the lanes set up as floats and loaded a vector at a time: clang kept
  the per-lane-built vectors in memory and stalled on each load (no
  store forwarding from four stores to one load), ~0.3 us a call from
  two vectors up -- the old kernel too (its calls of 32 at 2x gcc's).
  gcc's `-Wmaybe-uninitialized` in eq.c went with it.

The kernel (seven sections, 1024 frames): 8.19 -> 6.53 us gcc -O2,
6.66 -> 4.05 -v3, 8.71 -> 7.84 clang; at the device's calls of 256
clang 9.78 -> 8.14 (before the setup fix it was slower than the old,
10.5). Slower only at 13-16 sections in calls of 32 (L = 2's longer
head and tail; +19-21 % on -v3, a rare mix). Tried and dropped: `2.0f
* v` as a multiply by an opaque 2 to move adds to the idle multiply
pipes (no change: not port-bound), lag 3 and 4 (no better than 2), the
memory ring on SSE (no faster for gcc). Found on the way: the earlier
old/new tables of this session ran both binaries at once on one core
(`paste <(old) <(new)`); every number above is from runs one at a time.

EQ Eight 224 -> 199 ms (dubstep, PROFILE=1). The three projects
(pinned, A/B back to back, three runs): gcc -O2 13.1 / 13.3 / 13.4 ->
12.9 / 13.2 / 13.2 % of a core, -v3 11.5 / 11.7 / 11.7 -> 10.8 / 11.1 /
11.0, clang 12.6 / 12.9 / 12.9 -> 12.3 / 12.7 / 12.6; the hashes the
same on all three. Gates: c-µdsp `make check` (ten variants), ulp.py's
raw hashes = HEAD's in all eleven builds with a new `eq_chain` case (1-26
sections, uneven calls); ctui-daw's 38 suites on gcc, SAN, TSAN, -v3,
clang.

### s7, next session

In this order (dubstep's PROFILE=1 after session 262: EQ Eight 15.7 %,
the synth 10.7 %, the reverb 7.8 %, Multiband 7.4 %, the chorus 6.8 %,
the convolver 6.2 %, the delay 5.9 %, the compressor 5.7 %):
1. ~~**EQ Eight on SSE**~~ -- session 263, the user's call: ctui-daw
   builds for x86-64-v3 by default (`make ARCH=` the SSE2 one, in
   build*-sse2/; linked `-z x86-64-v3`, so glibc refuses it on an older
   CPU; musl doesn't check). 12.3-12.5 -> 10.3-10.6 % of a core, the
   same bits. SSE2's register-bound wavefront (two-operand SSE's 41
   register copies in 133) stays as is; run-time dispatch in c-µdsp
   (target_clones / ifuncs) only if a second CPU ever matters.
2. ~~c-µdsp disperse.c~~ -- session 263. No clang stall to speak of
   (the float setup alone: +-5 %); what cost was the remainder past the
   last whole wavefront running a stage at a time (41 stages dearer
   than 64 at -v3) -- now a padded wavefront (1.1-3x where there's
   one; disperse64 1.37x gcc SSE2, 1.17x / 1.23x clang) -- and ctui-daw
   calling it 32 frames at a time even settled (29 -> 19 ms in
   dubstep). Found on the way: `udsp_vsplat` lost a -0 (+0 + -0), every
   vector path's broadcast against the scalar build's; now a broadcast,
   held by disperse_test's stage-at-a-time reference.
3. Smaller, if still worth it: `follow()` across rows as one 4-lane
   vector with transposes (~15 % of udcomp3); the synth's oscillators
   (polyBLEP saw/square, ~15 instructions a frame); the convolver's
   spectra MACs two partitions a pass over the accumulator (the same
   order: ((acc + t0) + t1)); ~~the delay~~ (session 263: a chunk at
   a time -- reads, band, pushes each at once -- 69.5 -> 39.7 ms, the
   same bits). Not on the list but next in size: ~~the Saturator~~
   (session 263: settled blocks through c-µdsp's new udsp_shape_mix,
   the curves in lanes: 56.5 -> 22.4 ms, the same bits).
4. ctui-daw: tests/driver_test.c's `-Wstringop-overread` from
   PipeWire's spa/pod/builder.h (gcc 16), seen when it recompiles.

### s7, for later (parked after session 263)

The user's call at the end of 263: what's left goes here, for later --
the next session is a different, bigger idea of theirs. Dubstep's
PROFILE=1 after 263 (gcc -v3, 10.0 % of a core): EQ Eight 12.4 %, the
synth 11.8 %, the reverb 8.7 %, the chorus 6.9 %, Multiband 6.8 %, the
convolver 6.1 %, op audio 5.5 %, the compressor 5.4 %, op mix 5.3 %,
FM 5.0 %, the delay 4.0 %, the Saturator ~2.2 %. Biggest first:
- **The chorus** (69 ms, 7 instances): session 258 made its reads runs;
  not looked at since -- whether the delay's chunking (reads, band,
  pushes each at once) or settled blocks apply.
- **op mix** (53 ms): the plan's own summing of tracks into buses --
  not looked at; likely plain adds in lanes (the order of the sums is
  the bits: keep it).
- **The Saturator's DC blocker** (most of its 22 ms left): one
  udsp_eq_stereo section over the block.
- **The delay's rest** (40 ms): two smoothers stepped a frame at a time
  in its mix loop; a settled block could take constants.
- Item 3's leftovers: `follow()` across rows (~15 % of udcomp3), the
  synth's oscillators (polyBLEP), the convolver's MACs two partitions a
  pass.
- Item 4: driver_test's `-Wstringop-overread` (PipeWire's header, gcc
  16).
- EQ Eight (still the largest): on -v3 its wavefront is what's left;
  SSE2 register-bound (item 1).

## Candidate areas

1. **Flush output (first)**. Metric: ns per frame *and* bytes per frame
   (kitty parsing the bytes likely costs more than ctui making them).
   Verifier: identical bytes where the encoding doesn't change; where it
   does, the same terminal state through `tools/harness/`'s VT parser
   (and kitty's, `check_kitty_protocol.py`-style). The wins are design,
   not search:
   - the formatter above (s1);
   - a gap of 1-2 unchanged cells written out instead of a `CSI H`
     (shorter: `CSI H` is 6-9 bytes);
   - SGR deltas (only the fields that changed) instead of `0;` resets;
   - `REP`/`ECH` for runs of one character / blanks.
   Only then the compare: canonicalised cells, then a wide compare
   (SIMD width, run skipping) is a sweep.
2. **UTF-8 decode / width**: verifier exhaustive over all codepoints plus
   an invalid-sequence corpus; ASCII fast paths, table layout. Only if it
   shows in a profile.
3. **Picture quantization** (`look/filter.c`'s `quantize()`): exhaustive
   over 2^24 against the reference nearest colour, or a written-down
   tolerance (a looser "nearest" buys cheaper code). Ties into
   `image-perf.md` (where ctui-web's picture time goes).
4. **Compositor** (`ctui/src/core/compositor.c`): integer arithmetic,
   exactly checkable.
5. **Damage tracking**: branchy, lowest priority.

Satellites:
- **c-µdsp**: the most natural fit (cycles, ULP vs reference, small
  spaces): biquads, FFT butterflies, resampling, mixing, windows. Add a
  ULP checker beside `make bench`; the rest exists.
- **ctui-mus**: a visualiser frame end to end (audio block in, bytes out)
  as the realistic benchmark for 1.
- **ctui-wm**: a busy zone's frame emission as the whole-pipeline one.

## Harness sketch (for s3+)

- `ref/` trusted references (never auto-modified); `cand/` candidates, a
  drop-in per signature; `verify/` differential tests (random, edge,
  corpus; exact or a written ULP/tolerance; candidates under ASan/UBSan);
  `bench/` pinned core, warmup, many reps, median and spread; `results/`
  per-CPU winners with numbers and the commit measured at.
- Search, by effort: parameter sweeps (unroll, block size, layout, flags:
  cheap, usually most of the win); LLM/evolutionary C variants in the
  loop; STOKE-style superoptimization only for the tiniest kernels
  (exhaustive tops out around 10-15 instructions).

## Pitfalls

- **Gameable verifier**: a search exploits weak tests (cell equality
  above). Exhaustive where the input space allows, adversarial corpora.
- **Microbenchmark vs pipeline**: re-measure end to end, inlined.
- **Floats**: an explicit ULP tolerance per kernel, written down.
- **One CPU**: keep a portable fallback; dispatch at compile or run time
  (musl too).
- **Maintainability**: winners readable, searched space recorded.

## Steps

- **s0** measure (flush's part done in session 218 with flushbench:
  bytes, time, the compare alone; the whole apps under callgrind in
  session 219, see "s0: whole apps"; a ctui-mus visualiser recorded as
  flushbench's corpus not yet). Out of it in 219: the UTF-8 path and the
  compositor's clear, **built** (see "The UTF-8 path as built");
  ctui-web's CA bundle, masked log calls and the puts run **built** (see
  "The CA bundle", "Masked logs and the puts run"; ctui 5a0f580,
  000662d). Single putcs **built** in 220 (see "Single putcs as built").
  ctui-vms's startup measured in 220 (see "ctui-vms's startup measured");
  a ctui-mus visualiser recorded in 220 (see "A ctui-mus visualiser for
  flushbench"). s0 done. From it, in ctui-mus: its ctui bumped and its
  spectrum on c-µdsp's plan (4.0 -> 1.9 % of a core while visualising).
- **s1** the hand formatter in ctui's flush (ctui work: `../ctui`, its
  tests, PROGRESS.md; screens unchanged byte for byte, `compat_mus.sh`).
  **Built** (session 218, see "s1 as built").
- **s2** fewer bytes: gap fill, SGR deltas, REP/ECH; verified through
  the harness's VT parser; bytes per frame before/after. **Built**
  (session 218, see "s2 as built"; ECH left out).
- **s3** canonical cells + a swept wide compare, if s0 shows the compare.
  **Built** without canonical cells (session 218, see "s3 as built").
- **s4** c-µdsp: a ULP checker next to `make bench`, sweeps per kernel.
  **Built** (session 221, see "s4 as built"; no knob worth changing).
- **s5** per kernel: is LLM/evolutionary or STOKE-style search worth it
  over what the sweeps found.
  **Judged** (session 221, see "s5 recon"): no; the SVF's and r128's
  channels interleaved instead (1.5-1.8x, same bits), built.
- **s6** c-µdsp's second pass over what it grew since: **built**
  (session 255, see "s6"; 1.3-9x, the same bits but the import's sinc;
  FM feedback across voices left for later).
- **s7** ctui-daw's engine on real-sized projects: the projects
  (`genproj`), the bench (`dawbench`, `make bench`) and the plan's
  clock (`make PROFILE=1`) **built** (session 256, see "s7"); the
  baseline taken. Its leads 1-3 **built** (session 257: 22.3 -> 16.5 %
  of a core, the same bits), then the user's two calls: automation every
  control period, effects asleep in silence live (15.8 %). Lead 4
  **built** (session 258: the synth's control code, Multiband, the
  chorus; 14.5 %); clang = gcc found genproj's, the compressors side by
  side, the ADSR and the synth's filters (session 259: 14.2 %, see "s7,
  items 1-3"); the sampler, the reverb's pushes, the convolver's head
  (session 260: 13.5 %, see "s7, the sampler, the reverb, the
  convolver's head"); the audio clips' sinc weights (session 261:
  12.9-13.2 %, see "s7, the audio clips' weights"); EQ Eight's
  wavefront (session 262: 12.9-13.2 % gcc, 10.8-11.0 -v3, see "s7, EQ
  Eight's wavefront"). Open: "s7, next session".
