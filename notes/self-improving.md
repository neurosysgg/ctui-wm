# Self-improving code: search-based optimization for ctui

Search-based optimization (parameter sweeps, LLM/evolutionary variants,
superoptimization) applied to ctui and its satellites. Moved here from
the untracked `../ctui/ctui-self-improving-code.md` (its `.gitignore`'s
`ctui-*`, meant for the binaries, hid it), corrected against the code in
session 217. Steps s0-s5; s0's first measurement (the formatter) taken,
s1-s3 built in session 218 (ctui 5c14611, f475e2e, 46bd156; the tools
a98c5d9): flush on real frames 20.8 -> 8.4 ms and 1.47 -> 0.60 MB.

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
  bytes, time, the compare alone; the compositor, utf8 and a ctui-mus
  visualiser not yet): `ctui_profile_*` spans around flush (compare / format /
  write), `ctui_utf8_cluster`, the compositor; `memprobe.py bench
  widgets` plus a ctui-mus visualiser; record ns and bytes per frame.
  The formatter's worst case is measured (above).
- **s1** the hand formatter in ctui's flush (ctui work: `../ctui`, its
  tests, PROGRESS.md; screens unchanged byte for byte, `compat_mus.sh`).
  **Built** (session 218, see "s1 as built").
- **s2** fewer bytes: gap fill, SGR deltas, REP/ECH; verified through
  the harness's VT parser; bytes per frame before/after. **Built**
  (session 218, see "s2 as built"; ECH left out).
- **s3** canonical cells + a swept wide compare, if s0 shows the compare.
  **Built** without canonical cells (session 218, see "s3 as built").
- **s4** c-µdsp: a ULP checker next to `make bench`, sweeps per kernel.
- **s5** per kernel: is LLM/evolutionary or STOKE-style search worth it
  over what the sweeps found.
