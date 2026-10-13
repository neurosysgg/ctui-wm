# Pictures and scrolling: where the time goes (session 142)

The user: "pages with multiple (large) images are a bit slow when
scrolling". A profile, nothing changed by it (the steps below are
proposals, not started). Measured the same session as the big-picture
fix (a picture past ~362x362 px drew as the broken icon: PNG writer).

## Setup

- A headless sway (1600x1000), kitty (font 11: 9x20 px cells), ctui-web
  in win95's look, scratch XDG_RUNTIME_DIR / XDG_STATE_HOME; a local
  `python3 -m http.server`. Keys through `kitten @ send-text`, CPU from
  /proc/PID/stat (ctui-web and kitty apart), callgrind on ctui-web for
  the split, a scratch bench linking `plugins/img/imgdec.o`,
  `src/look/filter.o` and `src/xdg/icons.o` for native times (-O2, this
  machine).
- Pages: 12 JPEGs 1200x800 shown 600x400; "heavy": 10 JPEGs 3000x2000
  (900x600), 10 PNGs 800x600, 10 WebPs 1200x800; gamersnexus.net's
  news list (12 pictures, WebP 600x400).

## What scrolling costs

Once a picture's file is made, scrolling is cheap: a line's step costs
~0.6 ms in ctui-web and ~1 ms in kitty (300 steps on the heavy page:
0.18 s / 0.25 s CPU). Each drawn frame asks for each visible picture
(FNV of its URL, an `access()` on its file, the icon slots' lookup) and
writes its placeholder cells -- all small.

The time goes at two moments, both **on the UI thread**, so input waits
for them:

1. **A picture arrives** (its fetch done: `page_take()` ->
   `pic_decode()`): decoded and scaled down to fit
   `CTUI_WM_PAGE_PIC_MAX` (1600 px), then the whole page is laid out
   again (its natural size is new to the markup; `pics_ask()` walks every
   picture's URL again). On the heavy page **91 % of all instructions**
   were here; `ctui_wm_imgdec_shrink()` alone 46 %.

   | picture | decode (incl. shrink) |
   |---|---|
   | JPEG 3000x2000 | 50 ms (turbojpeg at 5/8: 15 ms, shrink 1875 -> 1600: ~35 ms) |
   | PNG 800x600 | 15 ms |
   | WebP 1200x800 | 4 ms |
   | JPEG 1200x800 | 1.5 ms |

   turbojpeg's own times for the 3000x2000 one: 1/1 9.0 ms, **5/8 14.9
   ms** (the odd factors' scaled IDCT is slower than none), 1/2 5.8 ms,
   1/4 4.5 ms.

2. **A picture is first drawn at a size** (scrolled into view, a resize,
   another cell size): `picture_file()` fits it to the box's pixels
   (`fitted()` -> `ctui_wm_filter_web()`: an area-average downscale in
   float, then Floyd-Steinberg onto the halftone palette) and writes the
   PNG; kitty then reads and decodes it.

   | step (603x400 px box) | time |
   |---|---|
   | filter_web from 1600x1066 | 25-46 ms |
   | filter_web from 1200x800 / 800x600 | 13-15 ms |
   | the palette's 32K table, first picture only | ~20 ms of the above |
   | PNG written (stored, past ctui's deflate cap) | 2 ms |
   | a 200x150 one: filter + ctui's deflate | 7-15 ms |

   callgrind's split of filter_web: `downscale` 57 %, the table's
   `nearest()` 27 % (once), `quantize` 16 %.

So a screenful bringing three new pictures in hitches ~50-100 ms, and
while a page's pictures stream in, each one blocks input 2-50 ms plus a
layout. That is the "slow when scrolling" -- not the scrolling itself.

Memory: kept pictures are RGBA at up to 1600 px (1600x1066 = 6.8 MB
each); the heavy page's ctui-web peaked at 159 MB. The files kitty reads
are in the runtime dir's tmpfs; big ones are now stored uncompressed
(~4 bytes a pixel, 0.7-2.3 MB on gamersnexus), so pagectl keeps 64 MB of
them at most (session 142, with the fix).

## Proposed steps (biggest win for the effort first)

- **p1. JPEG at a fast factor** (`jpeg_rgba()`, ~10 lines): take the
  smallest of 1/1, 1/2, 1/4, 1/8 that is still >= ~3/4 of the wanted
  size and skip shrink when it's within the cap (1500 px for a 1600 cap
  is fine: the boxes are smaller). 3000x2000: 50 ms -> ~6 ms.
- **p2. A separable fixed-point area resampler** for both
  `ctui_wm_imgdec_shrink()` and filter.c's `downscale()` (each column's
  span and edge weights once, a horizontal pass then a vertical one, in
  integers): the same result, ~5-10x less (shrink ~35 ms, downscale
  10-30 ms per picture). The plugin and src/look each have a copy today;
  one shared helper needs a deps.py line.
- **p3. The palette table** made at build time (or a faster nearest):
  ~20 ms off the first picture of each run.
- **p4. Coalesce the layouts**: several pictures arriving between two
  draws lay out once (`view_relayout()` only marks; check that a render
  doesn't come between each); skip it when the box's size is already
  fixed by width / height (or CSS) and the aspect doesn't matter.
  Scheduled with web v2's set 2 (PLAN.md, session 143): the same
  batching as the restyle after a change. **Built** (session 144):
  ctui-web drew on every fetch wakeup (a layout each, ~9 ms on the Van
  Gogh article); now once a tick (125 ms) while results stream in. The
  "already sized" skip not built.
- **p5. Off the UI thread**: decode (and fit + write) in a worker; the
  page takes the result through a pipe in the poll loop, the picture
  shows its sunken box meanwhile. Ends the hitches whatever the size;
  the biggest change (the decoders are per-handle, reentrant).
- **p6. kitty's raw pixels** (ctui: `f=32` from the file, or shared
  memory `t=s`) instead of a PNG: no PNG written here and none decoded
  in kitty. ctui work.

p1-p3 are small and local; with them the arrival of a big JPEG drops to
~10 ms and a first draw to a few ms, which may be enough without p5.

**p1-p3 built** (session 147): p1 as above (1/2, 1/4, 1/8 only, the
smallest still 3/4 of the size wanted, no shrink after one under the
cap); p2 as `src/base/resample.c` (exact integer overlaps as weights,
each output row's source rows summed along the columns then added in;
within 1 of the float average; plugins/img and src/look both use it);
p3 as a table filled as pictures meet their colours rather than at
build time. Measured (a scratch bench, -O2, HEAD's imgdec.c / filter.c
beside the new; ImageMagick plasma pictures, many colours):

| picture | decode | first fit to 603 px | later fits |
|---|---|---|---|
| JPEG 3000x2000 | 52 -> 9 ms (now 1500x1000) | 43 -> 17 ms | 26 -> 10 ms |
| JPEG 1200x800 | 2.2 -> 2.1 ms | 19 -> 10 ms | 19 -> 9 ms |
| PNG 800x600 | 13 -> 13 ms | 16 -> 12 ms | 16 -> 9 ms |

What's left of a fit: the Floyd-Steinberg pass (`quantize`, in floats)
about a third, the resampler about a quarter; the palette search 4 %.
A dither in integers would be the next cheap step if it's still felt.

**p5 built** (session 208), on the fetcher rather than a pool of its own:
`ctui_wm_fetch_work(f, run, drop, arg, ctx)` runs a job on one work thread
per fetcher (started with the first job), its result back through the
same fd and `take()` (status 200, `work` = arg) -- no app's loop changed.
A fetched picture past 32 KB (a mail's own one too) is decoded as a job
(`PIC_WORK`: the decoder chosen on the UI thread, the SVG / pix plugins
loaded there), smaller ones and data: URIs at once; the picture keeps
its `job` (loading) until the decoding's result comes. A picture whose
file at a box's size is missing and past 128x128 px (the picture's plus
the box's) has its fit + PNG made as a job (`MAKING`: its frames copied,
the page may drop them meanwhile); the box shows without it until
`ctui_wm_pagectl_take()` (in `ctui_wm_webview_take()`) notes the files
and the app draws again. Cleared or cancelled, a job's files go with it;
one that can't be written is said by the draw after. ctui: the web
filter's palette table and the PNG writer made safe from two threads
(relaxed atomics, a CRC table per file, a temporary name per call).

Measured (headless sway 1600x1000, kitty, win95's look, the "heavy"
page of 10 JPEG 3000x2000 + 10 PNG 800x600 + 10 WebP 1200x800 from a
local server; the UI thread's CPU from /proc/PID/task/PID/stat, three
runs each, the installed HEAD build beside):

| | UI thread, 8 s of loading | UI thread, 40 pages scrolled | the process |
|---|---|---|---|
| HEAD | 470-480 ms | 500-520 ms | 560 + 510 ms |
| p5 | 120 ms | 40-50 ms | 590 + 550 ms |

The work moved, it didn't shrink: decoding and fitting now never hold
up input, whatever a picture's size.

## Also seen

- A killed ctui-web (its kitty killed) leaves its `pic-*.png` in the
  runtime dir (cleared only at a normal exit); a later run with the same
  URLs and sizes reuses them.
- gamersnexus's 600x400 cards are drawn 459x400 (the page's CSS box),
  stretched: what the page asks for (object-fit fill), not a bug here.
