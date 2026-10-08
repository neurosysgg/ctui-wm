# Rust crates behind the plugin ABI: the Craft apps (study, session 160)

The user (session 160): look at storytold/printcraft "and surrounding
repos and see if we couldn't maybe integrate contained subsets of these
reimplementations into our own tools via a rust<->c bridge for plugins".
A bridge prototype was built and measured first (below); then, on the
user's calls, **r0 and r1 were built** ("Built" below; uncommitted, for
the user's look). Steps r2-r4 at the end.

## What the repos are

Seven Rust workspaces from github.com/storytold, each a "clean-room
reimplementation" of an Adobe app, MIT OR Apache-2.0: printcraft
(Acrobat), photocraft (Photoshop), lightcraft (Lightroom), filmcraft
(Premiere), effectcraft (After Effects), vectorcraft (Illustrator),
designcraft (InDesign). ~120 crates between them. Facts that shape
everything else:

- **Young and agent-written.** printcraft is about a week old
  (2026-09-30); all seven HEADs were 2026-10-06/07; CLAUDE.md/AGENTS.md
  run them as autonomous agent projects ("Don't stop to ask"), ROADMAPs
  dated daily. No Rust API is promised stable (only the CLI/MCP command
  ids, `docs/agents.md`). Pin a git rev, re-check on each bump.
- **Clean-room rules** (effectcraft AGENTS.md §2): public specs and
  observed behaviour only, no GPL/LGPL/AGPL, codecs from spec text
  (libvpx/libopus/dav1d sources never read), ffmpeg only as a test
  oracle, permissive deps only. deny.toml where present allows MIT,
  Apache, BSD, ISC, Zlib, Unicode, BSL, CC0.
- **Same name, different code.** `geom`, `color`, `psd`, `pdf` exist in
  several repos as independent implementations (psd: effectcraft 3.2k
  lines vs photocraft 8.2k+fuzzing). The only cross-repo link is
  effectcraft's 16 `filmcraft-*` git deps pinned by rev. Nothing is on
  crates.io: a subset is taken as a git dependency on a workspace member
  (what effectcraft does), or copied.
- **Conventions in our favour:** edition 2024, MSRV 1.90-1.95 (we have
  rustc 1.98), `unsafe_code = "forbid"` (deny in lightcraft and
  vectorcraft; the only `unsafe` is macOS/sysmem FFI), unwrap / expect /
  panic denied in library code, sizes checked against limits before
  allocating. Workspaces unwind (only lightcraft's `dist` profile
  aborts).
- **No C ABI anywhere.** No `extern "C"`, cbindgen, staticlib; cdylib
  only for wasm web apps. Their plug-in systems (effectcraft,
  photocraft, vectorcraft) are WASM modules in wasmi: they host
  plug-ins, they can't be hosted by us. The bridge is ours to write.
- **Every repo has a CLI and most an MCP server** (`apps/*-cli`,
  `crates/automation` / `crates/mcp`, JSON over stdio). They link the
  whole engine (printcraft-cli: ~360 packages, boa, rten, an aws-lc C
  build), so they're heavy binaries, but usable as subprocesses today
  the way thumb.c uses `pdftoppm` / `magick` / `ffmpeg`.

## The bridge (prototype, measured)

Shape: **a Rust staticlib with a narrow C ABI, the vtable in C.** The
plugin's `plugin.c` is an ordinary plugin built against `plugin.h`
(CTUI_WM_PLUGIN_HEADER gets `config_size` and the slot layout right for
free); it calls a handful of `extern "C"` functions in the Rust half,
which knows no ctui-wm type. No bindgen, no struct mirroring on the Rust
side; anything structured comes back as JSON (we parse it already).
Linked `-shared -Wl,-Bsymbolic -Wl,--gc-sections
-Wl,--exclude-libs,ALL`: the .so exports only `ctui_wm_plugin`, so two
Rust plugins in one process (each with its own copy of std) don't see
each other.

Prototype (scratchpad, an `image` slot answering a gradient): `ldd`
shows libc + libgcc_s only; loaded through dlopen like img.so, abi 1,
size 136, config_size 704.

| | stripped .so |
|---|---|
| Rust std + the shim, `panic = "abort"` | 268 KB |
| the same, `panic = "unwind"` | 272 KB |
| plugins/img.so (C; libpng etc. shared) | 89 KB |
| plugins/svg.so (C; librsvg shared) | 41 KB |

`opt-level = "s"`, `lto = true`, `codegen-units = 1`. The real crates
add their own weight on top (not measured; that's r0's first number).

Rules the prototype settled:

- **`panic = "unwind"` and `catch_unwind` in every exported function.**
  With abort, a panic in the decoder killed the host (exit 134, i.e.
  ctui-web or ctui-files gone); with unwind it came back as `-1`,
  "decoder panicked" in `err`. +4 KB. Their crates already catch per
  page / per slice internally (printcraft raster.rs, h264/hevc
  decoder.rs), which only works with unwind too.
- **A silent panic hook** (`std::panic::set_hook`, set in `init`):
  the default one printed "hostile input / note: run with
  RUST_BACKTRACE=1" on stderr, which is a TUI's screen. Ours logs
  through the host's log instead.
- **Buffers handed to C are libc `malloc`'d** (copied out of the Vec),
  so the host `free()`s them as with every other slot.
- **What catch_unwind doesn't cover:** hangs (printcraft's own
  assessment: 15-minute fuzz runs kept finding OOMs and hangs until
  10-05, 7 of 11 hangs in their own parser) and Rust's OOM abort.
  Untrusted input that may be slow goes through a child with a time
  limit: ctui-files' thumbnails already run in one (thumb.c's argv in a
  child), so a `ctui-wm thumb FILE OUT` helper (or the child loading the
  plugin) keeps that; in-process use (ctui-web, a viewer) gets the
  crates' own caps (printcraft: MAX_SIDE 8192, 64 Mpx, a 20 s
  watchdog per render in its RenderPool) plus ours.
- **rayon:** lightcraft, photocraft, filmcraft's video decoders use
  rayon's global pool, which starts threads in whatever process loads
  the plugin. Fine in a thumbnail child; in ctui-web cap it
  (`RAYON_NUM_THREADS` or a local `ThreadPool` in the shim).

Open mechanics (r0 decides):

- **Builds offline and reproducibly.** cargo needs the crates once;
  either `cargo vendor` into the tree (a closure of ~80 packages is tens
  of MB of source: the user's call) or `Cargo.lock` committed and the
  registry cache relied on (`--offline` after one fetch). The Makefile
  calls `cargo build --release --locked` for `plugins/NAME/rs/` and
  links the `.a`; `HAVE_RUST` (cargo present) gates them like
  `HAVE_VMS`, so a machine without Rust builds everything else.
- **musl:** Arch's rust ships only the gnu std; a musl build needs
  `rustup target add x86_64-unknown-linux-musl` or skips the Rust
  plugins (they're optional, nothing else breaks).
- **lint / fuzz / sanitizers:** `cargo clippy` beside `make lint`;
  `tools/fuzz.py` cases can link the staticlib if it's built with
  sanitizer coverage (`RUSTFLAGS=-Cpasses=sancov-module
  -Cllvm-args=-sanitizer-coverage-level=3
  -Cllvm-args=-sanitizer-coverage-inline-8bit-counters
  -Cllvm-args=-sanitizer-coverage-pc-table`), or cargo-fuzz runs on the
  Rust side alone. ASan sees the C side only.
- **Where it lives:** `plugins/NAME/plugin.c` (the vtable) +
  `plugins/NAME/rs/` (Cargo.toml naming the Craft crates by git rev,
  `src/lib.rs` the extern "C" functions) -- the plugin rule stays "one
  directory, one .so".

## What's worth taking, by our use

### Pictures: lightcraft codecs + raw + meta (the strongest fit)

All `&[u8]` in, no I/O. ~85-90 packages, pure Rust, no C library.

- `codecs::decode(bytes, DecodeOptions{max_size, max_pixels})`: JPEG
  (DCT-domain 1/2, 1/4, 1/8 scaling before resampling), PNG, TIFF
  (16-bit, float), WebP, GIF, BMP, the PSD composite, JPEG XL
  (jxl-oxide); ICC -> sRGB via moxcms; `to_srgb8()` straight RGBA8.
  First frame only for GIF/WebP. AVIF and HEIC refused on purpose ("no
  pure-Rust, permissively licensed AV1/HEVC decoder").
- `codecs::decode_thumbnail(bytes, max_edge)`: the EXIF IFD1 / MPF
  preview when there is one.
- `raw::embedded_preview(&[u8])`: the largest JPEG inside DNG, CR2,
  CR3, NEF/NRW, ARW, RAF, RW2, PEF, ORF. (Their own full develop is
  ~50% by their ROADMAP and comes out muted on non-DNG; the preview is
  what a file manager wants anyway.)
- `meta::extract(&[u8]) -> Metadata` (make/model/lens, capture time,
  exposure, f-number, ISO, focal length, flash, orientation, GPS,
  dimensions, rights) and `file_tag_rows()` (every tag): 14 packages
  alone. Nothing in our stack does this.
- Orientation is reported, never applied: the shim (or the host)
  rotates.
- Robustness: proptests only, no cargo-fuzz (photocraft's codecs, raw
  and psd do have cargo-fuzz targets: decode_any, exr, jpeg, png, tiff,
  psd parse, raw develop, ljpeg).

Uses: (a) the `image` slot as a **fallback** after plugins/img (which
stays first: fast, animated GIF/WebP), for TIFF, JXL, BMP, PSD, RAW;
(b) ctui-files thumbnails without `magick` for all of those plus JPEG /
PNG / WebP (faster: embedded previews, DCT scaling); `magick` stays for
AVIF, HEIC, EXR; (c) an info panel in ctui-files (EXIF), which is new.
photocraft-psd (layer listing, 307/309 psd-tools files round-trip) and
photocraft-cms (ICC without moxcms) are optional extras.

### PDF: printcraft render (and organize)

printcraft doesn't draw pages yet: `crates/render` runs **hayro** (an
upstream crates.io crate, vendored with 18 patches, many of them fuzz
fixes) and lopdf for inspection; its own renderer is ~15% done and is
meant to replace hayro behind the same API.

- Render + text: `render` alone, ~146 packages.
  `PageRenderer::new(Arc<Vec<u8>>, RenderConfig{password, ..})`,
  `page_count()`, `render(RenderRequest{page, kind: Pixels|Text, tile,
  scale /*px per pt*/})` -> premultiplied RGBA8 + `error` + `text`
  (`PageText`: glyphs with rects, `plain_text()`, `find_opts(needle,
  case, whole_words)`, `line_rects`, `nearest(x,y)`); "never panics",
  `catch_unwind` per page, caps MAX_SIDE 8192 / 64 Mpx. `inspect()` ->
  pages (size, label, crop, rotation), outline, links, fields,
  attachments, metadata. `OpenError{Invalid, NeedsPassword,
  WrongPassword, Unsupported}`.
- Rotate / delete / move / combine / split / extract, page labels,
  bookmarks, encrypt / decrypt, incremental + full save:
  `organize` + `cos` (+ crypt, filters), ~43 packages, no hayro.
- 963 of pdf.js's 983 files render cleanly, 0 crashes (README); text
  word-F1 0.98 vs pdftotext; saves pass `qpdf --check`. 0 `unsafe` in
  their crates; the vendored hayro/lopdf not audited.
- Embedded: Foxit's standard-14 fonts (BSD-3), Adobe CMaps (BSD-3).

The choice for r2 (the user's): **hayro straight from crates.io**
(stable releases, our own text layer) or **printcraft-render on top of
it** (text/search, inspect, the watchdog, their fuzz patches, a renderer
swap coming under the same API). The latter saves the most work; its
churn is contained in our shim.

Uses: ctui-files PDF thumbnails without `pdftoppm`; a **ctui-pdf**
viewer (pages through kitty graphics as ctui-web shows pictures, find
as you type, outline, page labels; tiles for deep zoom are in their
API); later page organizing (rotate / split / merge from ctui-files).

### Video and audio: filmcraft's own codecs

Clean-room, spec-built, `unsafe` forbidden, tiny closures:

| crate | what | runtime deps |
|---|---|---|
| isobmff | MP4/MOV demux + mux | bitstream, thiserror |
| matroska | MKV/WebM demux + mux | std |
| ogg | Ogg demux | std |
| h264 | 8-bit 4:2:0 Baseline/Main/High; no interlaced, no High 10 | rayon |
| hevc | Main, Main 10 | rayon |
| vp9 | profiles 0-3, 8/10/12-bit, bit-exact | rayon |
| av1 | Main 8/10-bit, film grain; slow (no row threading) | rayon |
| aac | AAC-LC (HE-AAC: core only, half rate) | (rayon optional) |
| opus | SILK/CELT/hybrid, RFC 8251 vectors range-exact | none |

MP3, FLAC, ALAC, Vorbis go through symphonia (MPL-2.0) in their
`codecs` crate: left out. YUV -> RGBA is `frame::VideoFrame::to_rgba8()`
(copy it or take `frame` + `color` + serde).

- **ctui-files video thumbnails** without `ffmpeg`: isobmff + matroska
  + the four decoders, ~9 external packages. `sync_sample_before`
  (MP4) / `keyframe_before` (MKV) at 10%, decode forward, convert,
  downscale; duration / codec / size for the info panel. ffmpeg stays
  the fallback (interlaced or High 10 H.264, 4:2:2, `Unsupported`).
  matroska, ogg and av1 have no robustness tests: the child + time
  limit matters here most.
- **ctui-mus** (its own repo; it decodes WAV, FLAC via libFLAC, MP3 via
  minimp3): AAC/M4A and Opus (Ogg, WebM) are the gaps these fill, ~4
  external packages. The tags are ours to write: isobmff keeps only
  text atoms (no `covr`, `trkn`/`disk` as garbage), ogg keeps the
  comment header raw (no parser, no METADATA_BLOCK_PICTURE). ALAC and
  Vorbis not covered. ctui-mus has no plugin loader of its own; this
  would be a ctui-mus decision (its decoders/ dir, dlopen'd or linked).
- The repo says nothing about H.264/HEVC/AAC patents.

### SVG, text, drawn controls: take upstream, not Craft

vectorcraft and designcraft do their heavy lifting with upstream crates
(usvg/resvg, vello_cpu, skrifa, harfrust, kurbo, krilla, hayro); their
own code is document models, importers/exporters and layout.

- **SVG:** vectorcraft-svg is an editing importer, lossy (only blur /
  shadow / glow filters, nested masks dropped, ~100 packages with wasmi
  via effects). designcraft-images' `render_svg(bytes, max_side)` is
  ten lines over resvg. So: **resvg directly** (~72 packages, full
  filters/masks/text, CPU) behind the same `image` slot plugins/svg has,
  dropping librsvg's glib/cairo/pango from ctui-web's process.
- **A rasteriser for gui_overhaul's drawn controls:** tiny-skia or
  vello_cpu (34 packages) directly; neither repo exposes one without its
  document model.
- **Text shaping:** designcraft-fonts (1.4k lines, 27 packages: a font
  DB, `shape()`, outlines over harfrust + skrifa, no fontconfig) is the
  one subset worth lifting, without its 4.3 MB of bundled fonts -- or
  harfrust + skrifa directly. Font-file previews in ctui-files with the
  same plus tiny-skia.
- **EPS preview:** the TIFF preview inside an EPS is ~50 lines of logic
  (designcraft images/src/eps.rs): write it in C. vectorcraft's
  PostScript interpreter is unfuzzed and needs its whole render stack.
- **WMF/EMF:** vectorcraft-metafile is the only candidate with no good
  upstream crate, but it pulls doc / effects / brush / text / wasmi.
  Later, fuzz first.
- **EPUB:** designcraft's crate is export-only (no OPF/spine reading).
  An e-book reader would be zip + a small OPF parser + our own HTML
  engine.

### effectcraft

- **Encoders** (vp9enc, hevcenc, av1enc, opusenc): their own, **zero
  runtime dependencies**, small synchronous APIs
  (`Encoder::new(EncoderConfig::new(w,h,fps_n,fps_d))?.encode(&Frame)`,
  `OpusEncoder::new(ch,bps).encode_float(&pcm)`). The cleanest pieces of
  all seven repos to bridge, for a screen recorder beside plugins/shot;
  simple motion search (big files, modest speed, no figures), and a
  muxer is still needed (filmcraft's isobmff / matroska mux).
- **Lottie** is an import/export converter, not a player: frames come
  from importing into their Project and `render_frame` (the whole
  compositor, ~140 packages). For animated icons: `effectcraft-cli
  render` as a subprocess, frames cached per size.
- psd (3.2k, miniz_oxide only), svg, pdf: photocraft's psd is the
  stronger one.

## Not worth it

Their CLIs linked as libraries (engine closures of 300+ packages), any
`engine` / `automation` / `ui-egui` / `gpu` crate, vectorcraft-svg,
designcraft-epub, symphonia via filmcraft-codecs, lottie in-process.

## The user's calls (session 160)

1. All the Rust interop in **a separate repo, `~/Projects/ctui-rs`**,
   holding nothing but the pinned crates (as git submodules) and the
   interop code; ctui-wm's support for it optional.
2. **Cargo.lock** for reproducibility (no `cargo vendor`).
3. hayro vs printcraft-render: **deferred until the PDF viewer**.
4. Order: **r0, then r1, then a deep-dive** into exactly what we could
   gain (TUI photo / video editors with a subset of their effects, ...).

## Built (session 160): r0 the bridge, r1 plugins/pix

**ctui-rs** (local repo, nothing committed yet): `craft/lightcraft` a
shallow submodule pinned at 265248c (the commit surveyed); a workspace of
our crates only (`exclude = ["craft"]`; path dependencies into
lightcraft's own workspace work as they are); `Cargo.lock` seeded from
lightcraft's, so its tested versions (3 patch-level differences from a
fresh resolve); `crates/common` (`guard()`: catch_unwind + the quiet hook
keeping the panic message for `err`; `set_err` cut on a character
boundary; `malloc_copy` / `malloc_str`; `bytes()`); `crates/pix`
(staticlib + rlib) and `include/ctuirs/pix.h`: `kind`, `decode` (fit
max x max, EXIF orientation applied, a RAW's embedded preview), `thumb`
(EXIF / MPF / RAW previews first), `png` (tEXt pairs; zlib level 3 + Up:
measured 10-15 ms for a 512 px photo against the default's 40-75 ms,
within 6% of its size; fdeflate 2 ms but twice the bytes), `meta_json`
(lightcraft's Metadata as serde JSON + every tag row), `threads`,
`version`. lightcraft-codecs with `default-features = false, features =
["parallel", "jxl"]` (its default `avif` pulls rav1e). 83 packages.
Tests: 4 common + 1 orientation (all 8) + 6 ABI tests with real encoded
JPEGs (EXIF orientation 6, scaling, cut and noisy files as errors) + a C
test against the `.a` (BMP decode, scale, PNG round trip with tEXt, junk,
NULL out-pointers); clippy -D warnings (unwrap / expect / panic denied
outside tests), rustfmt.

**ctui-wm**: plugin.h's new `pix` slot (`CTUI_WM_PIX_OPS`: thumb, png,
meta_json) beside the `image` slot (kind letters: img's, plus 't' TIFF,
'b' BMP, 'd' PSD, 'x' JPEG XL, 'r' RAW); `plugins/pix/plugin.c` the
vtable; the Makefile's `CTUI_RS_DIR` (default `../ctui-rs`): with it and
cargo, `cargo build --release --locked -p ctuirs-pix` asked every time
(a no-op in 0.2 s, no relink), linked `-Wl,--gc-sections
-Wl,--exclude-libs,ALL -Wl,-z,nodelete`; without, pix and its test left
out (`NO_TESTS`), `make -n` checked. tools/deps.py: `ctuirs/` headers
are another repo's (`ELSEWHERE`). Installed with the rest when built.

- **plugins/pix.so: 4.4 MB stripped** (text 4.5 MB), exports only
  `ctui_wm_plugin`, needs libc / libm / libgcc_s. Loaded with dlopen 0.2 ms.
- **-z nodelete** was a finding of r0: the loader dlclose()s plugins,
  and rayon's worker threads outlive that inside the Rust code.
- **ctui-web**: `CTUI_WM_PAGE.more`, asked (lazily, webview.c's
  `more_ops()` loading pix) when img's kind() is 0 and pix's isn't:
  TIFF, PSD, JPEG XL, RAW on pages; frames get it too. page_test's
  `test_more` (img first, the other only for what img doesn't know, none
  without it).
- **ctui-files thumbnails**: a picture's ('i') child is now ctui-files
  itself, `ctui-files --thumb PATH TARGET MTIME` (before any terminal
  setup): mmap, pix's thumb at 512, PNG tagged Thumb::URI / Thumb::MTime
  / Software, 0600 temp file renamed in; anything failing execs the old
  `sh -c` command (magick). The parent never loads Rust for this.
  End to end (process, dlopen, decode, PNG, rename): **28-42 ms against
  magick's 115-188 ms** on a 1600 px JPEG / PNG / PSD; JPEG XL, 16-bit
  and tiled TIFF, BMP fine; a 1-bit fax TIFF (CCITT) isn't lightcraft's:
  magick made it (the fallback seen working).
- **ctui-files camera line**: `ctui_wm_files_photo_line()` (pix's JSON
  -> "NIKON Z 6  NIKKOR Z 24-70mm f/4 S  1/250 s  f/4  ISO 200  50 mm
  2024-05-01 14:32": the maker once, short numbers) and `photo_info()`
  under the info lines; the preview's info rows follow the lines (two,
  or three with a camera line). pix is loaded into ctui-files for this
  (the metadata reader only: no threads started). Checked headless under
  pty_harness on a JPEG with hand-made EXIF.
- Checked: ctui-rs `make test lint`; ctui-wm `make test` (all suites),
  `make SAN=1 test` for files_thumb / pix_plugin / page_test, `make lint`
  0 new. Not yet seen: thumbnails and pages in a real kitty (the user's
  look), a real camera RAW (none on disk; lightcraft's own tests cover
  their corpus).

## Built (session 162): the photo editor, ctui-photo

The user's calls (session 162, before bed; all as recommended): v1 is
**one picture with its History** (Photoshop 5's window: menus, the tool
palette, the canvas, docked Navigator / Info / Color / History;
adjustments and photocraft's filters in dialogs with live previews,
Camera Raw from lightcraft for RAW files and as a filter; marquee,
lassos, wand, crop, brush / pencil / eraser, bucket, gradient,
eyedropper; **no layers**, no new crates); **kitty's pixel mouse added to
ctui** (mode 1016); **commits local, nothing pushed** (ctui-rs and
../ctui committed, ctui-wm left for the user's look, the ctui pointer
bump waiting on the push); the palettes **docked** in PS5's arrangement.

**ctui-rs** (09d9455, ccc4ea6; local): photocraft pinned as a second
shallow submodule at 909efc0 (the rev the deep-dive read); one staticlib
`crates/photo` (two Rust staticlibs can't share one .so: each brings its
std) + `include/ctuirs/photo.h`:
- `load.rs`: file -> develop's linear source, copied from lightcraft's
  engine (`files.rs`; less its engine-private Sony `fit_preview`), and the
  picture being edited -> linear (Camera Raw as a filter).
- `dev.rs`: a session (an `Arc` source + `StageCache`): get / set by
  control id, partial JSON merged, reset or Auto (lightcraft's
  `auto_tone`), renders fitting a box (draft or full) with the
  histogram; `controls_json()` the 114 controls with their sections and
  slider tracks.
- `catalog.rs`: the Filter / Adjustments menus as JSON -- every item's
  menu, label, the JSON it sends with hidden fields filled, its dialog's
  params (ranges from photocraft's engine tables, serde names), "global"
  from `FilterParams::is_global()`; Filter Gallery's 47 looks as Photoshop
  5's menus (Artistic, Brush Strokes, Sketch, Texture); adjustments in
  Photoshop's dialog units.
- `fx.rs`: apply an item on 8-bit RGBA inside a mask, cancellable
  (`apply_in_with` over the mask's box; adjustments through compose's
  `apply_depth`, blended by coverage; Equalize and Auto Levels our own
  LUTs; flat Iris Blur / Lighting Effects params made into a pin / a
  light).
- `tools.rs`: wand, lasso polygon, Select > Modify, subject / sky,
  brush strokes converting only the box they touch, bucket, gradient,
  content-aware fill over three times the hole's box.
- `codec.rs`: decode at full size (orientation applied), encode JPEG /
  PNG / TIFF with an sRGB profile.
- Tests: 11 in Rust (every catalog item runs; masks keep the rest;
  cancelling leaves the picture; levels in dialog units; develop of a
  JPEG and of the picture; selections; painting; content-aware;
  round trips) + the C ABI from C; clippy -D warnings, rustfmt.
  `examples/bench.rs` measures.
- **Measured** here (16 threads), a 6016 x 6016 (36 MP) JPEG: decode
  0.47 s; develop source at 2048 0.39 s; renders at 1600 x 1000 18 ms,
  an exposure change 8 ms (draft or full), clarity 9-16 ms, luminance NR
  9 ms; the full-size source 0.42 s and its render 0.75 s (the OK). Full
  36 MP filters: Gaussian 4 px 0.78 s, 40 px 2.2 s, Unsharp 0.53 s,
  Median 3 px 2.8 s, Twirl 0.85 s, Emboss 0.41 s, Oil Paint 3.6 s, a
  gallery look (Watercolor) 0.79 s, Reduce Noise 1.1 s; adjustments
  0.87-1.5 s (f32 round trip: why previews run on the view's pixels);
  a 512 x 512 preview: Gaussian 9 ms, Oil Paint 64 ms; a 60 px brush
  segment 0.6 ms; magic wand 60 ms; select subject 0.79 s; JPEG encode
  66 ms, PNG 0.28 s.

**ctui** (2e3f3f7; local): `ctui_mouse_pixels_enable()` (SGR-Pixels,
1016): `CTUI_MOUSE_EVENT_DATA.px/py`, row/col still the cell under them;
kitty's leave report ignored; `ctui_cell_px()` / `_set()` in core (the
look's `ctui_drawn_cell_px()` asks it). input_test +5. ctui-mus
compatibility: a scratch copy builds against it warning-free, 32 suites
947/0, `tools/screens.sh` dumps identical.

**ctui-wm**: plugin.h's `photo` slot (`CTUI_WM_PHOTO_OPS`, appended: ABI
unchanged), `plugins/photo/plugin.c` (photo.so 10.6 MB), the app
`apps/photo` (docs/photo.md; `NO_APPS` without ctui-rs):
- the logic (`photo*.c`, tested in photo_test): the document and its
  history (a step keeps the box it changed, before and after; the whole
  picture for a crop; selections; a 1 GB cap dropping the oldest), the
  view (Photoshop's zoom steps, a halving pyramid updated by box,
  rendering, marching ants), selection masks (rect, ellipse, add /
  subtract / intersect, inverse), the catalog parsed (items, params, the
  JSON sent back), the menu bar model, the tool icons (16 x 16 role
  masks: they take the look).
- the screen (`ui/`): one text widget + one gfx widget; two shm kitty
  images under the text -- the chrome (the whole window painted with
  ctui's look primitives and drawn controls, clear over the picture) and
  the picture (the view, ants, a tool's outline); everything hit-tested
  in pixels. A worker thread (jobs.c) runs opening, filters, previews,
  selections and Camera Raw; Esc cancels. Camera Raw's session lives on
  the worker (each render carries the sliders; a drag renders in draft).
  The pointer takes the tool's shape (kitty's OSC 22). Curves (ctui-rs
  989a782: every channel's points at once) has Photoshop's graph; a
  filter's progress shows in the status bar (50b4ea6: apply's per-mille
  counter, photocraft's own reports); Cut / Copy / Paste go through
  ctui-files' wlsel (a PNG; a paste opens as a new picture); the menus
  grey what can't apply and Undo names its step. Dodge / Burn / Sponge
  (327256f: `retouch`, photocraft's kernels by brush coverage); a Clone
  Stamp in C.
- Checked: photo_test 41, photo_plugin_test 10, SAN clean, lint 0 new;
  the app driven headless (sway + kitty + grim): every tool, menus and
  submenus, a filter with its preview square, Levels previewed on the
  picture, a gallery look, Camera Raw over the picture (Auto, OK) and
  over a real Nikon D5100 NEF (raw.pixls.us, CC0) to a 4984 x 3280
  picture, crop, undo, saving JPEG -- once more under ASan / UBSan /
  LSan: no reports.

## The deep-dive (session 160, part 3): what exactly the repos give

Three agents, read-only (their scripts and a CPU bench, not run, in the
session's scratch dir). Package counts are lockfile closures (upper
bounds). Everything is the projects' own claim unless said; their timings
are an Apple M4 Pro's. Both editors below are CPU-complete: no wgpu
needed anywhere in the parts we'd link.

### A TUI photo editor / RAW developer (lightcraft, photocraft)

- **lightcraft develop + pipeline: 0 crates beyond what ctui-rs pins.**
  `DevelopSettings` (serde, `#[serde(default)]`: partial JSON merges via
  `DevelopSettings::merged`) and `develop::controls::CONTROLS`: **~130
  numeric controls** with id / label / section / min / max / default /
  step -- a ready-made slider table (`controls::set(&mut s,
  "light.exposure", v)`). Basics (profile, WB in Kelvin for raw,
  exposure, contrast, highlights / shadows / whites / blacks, parametric
  + point curves, vibrance / saturation, 8-band HSL, B&W, colour
  grading wheels, calibration), texture / clarity / dehaze, vignette,
  grain, sharpening, luminance + colour NR, lens corrections (distortion,
  vignetting, CA, defringe, DNG opcodes), Upright / perspective, crop +
  angle, local masks (brush, linear, radial, luminance / colour range,
  heuristic sky / subject; 15 local adjustments each), heal / clone
  spots, red eye. Lens Blur and AI Enhance are schema only (no models).
- `lightcraft_pipeline::render(src: &Rgb32f, info, &settings, &req) ->
  Rendered{image: Rgba8, histogram, ..}`; `render_cached(.., &StageCache)`
  redoes only the stages a slider touches (an exposure drag: the
  per-pixel pass); `RenderRequest::fit(w, h)` renders at preview size
  (geometry resamples first), `quality: Draft|Full`. Spatial parameters
  are relative to the long edge: a preview looks like the export. Tone
  and colour drags at a 1600-2400 px pane: likely tens of ms on CPU (not
  measured here); blurs (clarity, dehaze, NR) want Draft while dragging.
- The catch: **file -> linear source lives in their engine**
  (`engine::files::load_bytes`, ~150 lines: raw decode, binned demosaic
  at preview size, camera matrix, highlight reconstruction) -- to copy
  into our crate. Edits: XMP `lc:settings` merged into a sidecar
  (`meta::merge_xmp`, other tools' `crs:` kept byte for byte); Lightroom
  `crs:` is read-only in their engine (~900 lines, deferred). HDR merge
  and panorama exist (`crates/merge`) but pull codecs' default features
  (rav1e, +56).
- **photocraft algo + compose: 0 new crates.** `FilterParams`, a serde
  enum of **58 filters** (`{"filter":"gaussianBlur","radius":4}`): blurs
  (gaussian, motion, radial, surface, smart, lens, tilt-shift, iris,
  spin, ...), sharpen (unsharp, smart, high pass), noise (add, median,
  dust & scratches, reduce), pixelate (mosaic, crystallize, halftone,
  ...), stylize (emboss, find edges, oil paint, wind, ...), distort
  (twirl, pinch, spherize, wave, ripple, polar, displace, ...), render
  (fibers, lens flare, lighting), Filter Gallery's 47 looks;
  `algo::apply(surface, &params, area, bounds, selection)` tiled on
  rayon, selection-aware, cancellable. Adjustments (levels, curves,
  exposure, hue/sat, colour balance, B&W, channel mixer, gradient map,
  selective colour, ...) via `compose::adjust::apply`. Flat-slice
  extras: content-aware fill (10 MP ~218 ms), inpaint, shadows /
  highlights, magic wand, colour range, select subject / sky / grabcut
  (classical, no ML). Their headless engine (id + JSON commands, undo)
  costs +114 crates: only worth it for layers / PSD / text.
- Shape: `ctuirs_photo_*` (open from bytes at a preview edge,
  controls_json, set / set_json, render to RGBA + histogram, export
  JPEG / TIFF16 / PNG at full size, XMP merge) and `ctuirs_fx_*` (list,
  apply a filter or adjustment to RGBA with an optional mask, fill,
  select -> mask); undo stays ours (the previous buffer).

### A TUI video editor (filmcraft, effectcraft)

- **filmcraft's engine runs headless: 36 workspace crates + ~111
  external, no wgpu / egui / tokio, no `unsafe`.** Everything goes
  through `Session::execute(id, json) -> Result<Value>` (several hundred
  command ids, each in catch_unwind): `timeline.place / razor / trim
  (ripple | roll) / roll / slip / slide / move / rateStretch`,
  `clip.speedDuration`, `sequence.applyVideoTransition`, `effects.apply /
  setParam / setKeyframe`, `captions.*`, `graphics.newText`,
  `file.import / save / open / exportMedia`, `jobs.list / cancel`,
  `edit.undo / redo` (snapshot stack, 200 deep). Projects are JSON
  `.fcproj`; time in exact ticks.
- Frames: `render::render_sequence(project, seq, t, opts{scale}, sources)
  -> Image` (f32 linear premultiplied; `to_rgba8()`), from an
  `Arc<Project>` snapshot on another thread. Audio:
  `render::audio::mix_sequence(project, seq, start, frames, sources)` ->
  planar f32 through the mixer, block-size independent (fits a PipeWire
  callback); waveform peaks. Scopes (waveform, parade, histogram,
  vectorscope) as data or painted RGBA, ~1 ms. Captions: SRT, WebVTT,
  SCC, TTML, EBU-STL, ...; titles (harfrust shaping).
- Export: their own **H.264 (8-bit, High/Main, CABAC, B-frames, CRF /
  2-pass) + AAC**, ProRes, DNxHR, MJPEG, image sequences, GIF, WAV;
  MP4 / MOV / MXF; ~0.4x realtime at 1080p. No VP9 / AV1 / HEVC / Opus
  encoders in filmcraft (effectcraft has those, separately).
- Their effects: 93 Premiere-style + ~84 transitions + Lumetri, in
  filmcraft itself. **effectcraft's ~300 effects** (colour ~40, distort
  ~37, generate ~26, stylize ~25, blur ~17, keying ~14, transitions
  ~17, ...; f32 premultiplied, `apply(spec, ctx, buf)`) are a separate
  crate (`effectcraft-effects`, ~51 externals, no filmcraft) -- but
  effectcraft pins filmcraft at another rev, so the two can't share one
  crate graph: a second library, applied as a post-pass.
- Costs: decode is always full resolution (no reduced-resolution
  decode); within a cached GOP at 480x270 with light effects ~5-15 ms a
  frame (scrubbing live), a cold seek 0.3-0.9 s at 1080p, heavy effects
  ~3 ms each at 1/4 scale. **Memory is the risk**: ~290 MB per live
  H.264 decoder (up to 4), a 1 GiB frame budget; their playback RSS
  3-5 GB. Lowering `FRAME_BUDGET` / `MAX_LIVE_DECODERS` (constants in
  codecs/src/gop.rs) means a patch on our pinned copy.
- Honest state: ~a week old, "~50-60% ready for real work" by their
  ROADMAP, developed on macOS (Linux "barely exercised at runtime"),
  21 PRs on 10-06 alone.
- Shape: in-process, `ctuirs_film_*` (open / free, exec(id, json),
  inspect (the timeline as JSON to draw), undo / redo, frame(tick, w, h)
  -> RGBA, thumb, audio(sample, frames) -> interleaved f32, peaks,
  scope, export with a progress callback + cancel, tick for jobs) over a
  Mutex<Session>; filmcraft-cli / MCP only for batch (their MCP hands
  frames back as base64 PNG: too slow to scrub).

### The rest, per app (ranked by value for effort)

| # | gain | app | crates | packages | effort |
|---|---|---|---|---|---|
| 1 | 46 audio effects (EQs, compressor, multiband, limiter, gate, de-esser, de-hum, denoise, de-reverb, reverbs incl. convolution, delays, chorus, phaser, pitch, click removal, mastering) with self-describing params; EBU R128 loudness (checked against ffmpeg) | ctui-audio, ctui-mus | filmcraft-audio-dsp (0 deps, 12k lines, 118 tests, no unsafe) | 1 | M |
| 2 | Opus and AAC-LC (.m4a) playback (no HE-AAC SBR, no Vorbis / ALAC) | ctui-mus, ctui-audio | filmcraft-opus, -ogg, -aac, -isobmff, -matroska | 13 | S-M |
| 3 | OCR: copy text out of screenshots, search images (Latin without accents only; models CC-BY-SA, a separate download) | plugins/shot, ctui-files | printcraft-ocr (ocrs + rten) | 80 | M |
| 4 | EPS, DXF, EMF / WMF thumbnails, SVG without rsvg-convert | ctui-files | vectorcraft eps / cad / metafile / svg / render | 120 | S-M |
| 5 | docx / RTF / xlsx as text (no zip-bomb limits: ours to add) | ctui-files, ctui-mail | designcraft-textimport | 59 | S |
| 6 | the PDF viewer / organizer (r2), forms, redaction, signatures | new ctui-pdf, ctui-files | printcraft render / organize / forms / redact / sign | 139 | L |
| 7 | screen recording: H.264 + AAC in MP4, or VP9 + Opus in WebM (0-dep encoders; no speed figures) | plugins/shot | filmcraft-h264enc + isobmff, or effectcraft vp9enc + opusenc + filmcraft-matroska | 8-13 | M-L |
| 8 | speech to text for voice notes, as SRT / VTT (Whisper on candle, CPU; MIT weights 151-967 MB, fetched ourselves) | ctui-audio, ctui-mail | filmcraft-speech + captions | 109 | M |
| 9 | ICC transforms (0 deps; check what lightcraft's moxcms already does) | ctui-files, ctui-web | photocraft-cms | 1 | S |
| 10 | Knuth-Plass + English hyphenation (modest in cells: porting ~300 lines is cheaper) | ctui-web | designcraft-compose | 58 | M |
| 11 | word diff (a Myers diff: trivial in C) | ctui-git | printcraft-compare | 1 | S |

Skipped: vector editing (trace, pathops, brush), IDML / EPUB export,
Lottie / expressions / ExtendScript (boa; we have quickjs), filmcraft's
scopes outside an editor.

## Steps

- **r0 the bridge** -- built (above; in ctui-rs, not `plugins/NAME/rs/`
  as first sketched).
- **r1 plugins/pix** -- built (above).
- **The deep-dive** -- done (above).
- **The photo editor** -- built (session 162, above); next: the user's
  look, then what they pick (layers via photocraft's doc model, the XMP
  sidecar, the Blur Gallery's pins on the picture).
- (as planned in session 160:) the photo editor (the user's pick):
  `ctui-photo`, "more or less a late 90s Photoshop UI-wise, but with
  whatever modern effects / formats etc we get. And all in TUI": the
  look's 90s drawn controls (menus, tool palette, dialogs with sliders
  and a live preview, the canvas in kitty graphics) over `ctuirs_photo`
  + `ctuirs_fx` (above). Plan first; measure the CPU render costs here
  before promising interactivity.
- **Candidates from it** (the rest, for later; each a library in ctui-rs):
  `ctuirs_audiofx` (filmcraft-audio-dsp: ctui-audio's effects, ctui-mus
  levelling; 1 crate), `ctuirs_photo` + `ctuirs_fx` (a RAW developer /
  quick-edit app; 0 new crates), Opus / AAC for ctui-mus, the vector
  previews, `ctuirs_film` (a video editor; the biggest, memory to tame).
- **r2 plugins/pdf** (hayro or printcraft-render: decided with the viewer):
  thumbnails without pdftoppm, then ctui-pdf.
- **r3 plugins/av** (filmcraft): video poster frame + probe for
  ctui-files (ffmpeg as fallback); AAC/Opus for ctui-mus as a separate,
  ctui-mus-side decision.
- **r4 upstream crates through the same bridge:** resvg for
  plugins/svg (librsvg out), harfrust + skrifa + tiny-skia for
  gui_overhaul's text and controls, effectcraft's encoders for a
  recorder.
