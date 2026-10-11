# Bespoke JSON index / cache engine: design notes

## Goal
Query gigabytes of JSON with speed limited mostly by disk IO, by separating
*finding structure* (vectorized, done once) from *reading values* (lazy, on demand).

## Why naive splitting isn't enough
Splitting on `[ ] { }` breaks on structural characters inside strings (`"a{b"`)
and escaped quotes (`"say \"hi\" {"`). Every byte must be classified as in-string
or not before any structural character can be trusted.

## Stage 1: structural index (vector pass)
- Process 32/64 bytes per step (AVX2, or SSSE3 as the practical floor).
- Classify `{ } [ ] : ,` and whitespace with nibble lookups (`pshufb`/`vpshufb`, two shuffles + AND).
- `movemask` gives one 64-bit mask per class.
- Escapes: an odd-length backslash run escapes the next quote; mask those out.
- In-string mask: prefix-XOR over the unescaped-quote bits (`pclmulqdq` with all-ones).
- Drop structural bits that fall inside strings.
- Carry in-string and escape state across 64-byte blocks and across chunks.
- Extract set bits with `tzcnt` + `blsr` into an array of positions.
- Speed: several GB/s per core, roughly NVMe speed. A scalar state machine
  (`in_string`, `escaped`, `depth`) is a ~1 GB/s fallback and a good first version.

## Stage 2: tape / tree
- Walk the index with a small stack. On open, push; on close, pop and write the
  closing index back into the opening entry.
- The back-link gives O(1) subtree skipping and no byte re-scanning.
- Scalars: store only an offset (first byte after `:` or `,` tells the type:
  `"`, digit, `t`, `f`, `n`). Parse only when a value is requested.
- Assume valid input to skip UTF-8 validation (the "limited" trade-off).

## Query modes
- **On Demand (simdjson-style):** forward-only iteration, values parsed only when
  asked for, everything else skipped via depth counting. Stage 1 still touches every byte.
- **Persisted index:** save the structural index as a sidecar file. Queries mmap the
  JSON, jump via the index, and fault in only the pages they need. This is what gets
  below a full scan and gives random access.
- **Coarse index:** only top-level element offsets or depth <= N. Much smaller,
  still skips most of the file.
- **NDJSON prefilter:** memchr-style vector search per line, full parse only on hits.
  Crude but fast for selective queries. NDJSON also parallelizes trivially at newlines.

## Gigabyte-scale notes
- mmap the file, work in 1-16 MB chunks, carry string state across chunk boundaries.
- A single huge array can't be split blindly (a boundary may land inside a string),
  so do the cheap sequential structural pass first, then parallelize value parsing.
- A full-file tape can be several times larger than the input; chunk or go coarse.

## The cache engine idea
Persisted index + automatic rebuild on write = a bespoke cache engine.
- **Rebuild on write:** re-index only the affected chunk(s) instead of the whole file.
- **Open question:** edits shift byte offsets, so downstream offsets need adjusting.
  Options: chunk-relative offsets with a chunk table, or append-only / log-structured
  writes with periodic compaction.
- **Open question:** an edit that changes quote parity flips in-string state for
  everything after it. Per-chunk entry-state in the chunk table lets you detect
  this and re-index forward only when the carried state actually changed.
- **Modes:**
  - RAM-only: index and data live in memory, no persistence.
  - Flush-to-disk: write-through or periodic, with the sidecar index kept in sync.
- **Consistency:** store a version/checksum of the JSON in the sidecar so a stale
  index is detected and rebuilt rather than trusted.

## Build order
1. Scalar state-machine indexer (in_string, escaped, depth), correctness first.
2. Tape with back-links and lazy scalar access.
3. SIMD stage 1 (AVX2), validated against the scalar version on fuzzed input.
4. Sidecar index persistence + staleness check.
5. Chunked incremental rebuild on write.
6. RAM-only and flush modes.

## Fit for ctui-wm (session 115)

Measured on the user's machine, 2026-09-30: the biggest JSON we keep is
a feed's items file, 87 KB (`~/.local/state/ctui-feeds/items/`, 78
files, 1.3 MB in all); feeds.json/lists.json ~10 KB; mail's header
cache is a line format (192 KB for 5 accounts), the web cache a file
per URL holding the raw body. `src/base/json.c` reads any of these
whole in well under a millisecond, and every write is a whole small
file (flock + rename), so the engine's two wins -- disk-speed scans
of gigabytes and incremental re-indexing -- have nothing to act on
here. For feeds / mail / the HTTP cache it would add a sidecar format,
staleness rules and a SIMD path (with a scalar one: musl, other CPUs)
for no measurable gain.

Where it would earn its place, if one of these comes up:

- **Big outside JSON read once**: Google Takeout (YouTube's
  watch-history.json runs to tens of MB), Twitter/Discord/GitHub
  archives, a music import's library dump (notes/music-streaming.md
  m0-m3). Here a *coarse* index (top-level array element offsets,
  build order 1 + "Coarse index") lets an importer stream elements
  through json.c one at a time instead of holding a whole tree.
- **ctui-files' JSON preview of a large file**: a lazy, folding view
  (the tape's back-links = collapse a subtree in O(1)), with a
  persisted index only if reopening a GB file shows up as slow.
- **NDJSON logs** (journal exports, `--json` tool output): the
  prefilter mode.

So: parked, no step scheduled; build order 1-2 (scalar indexer + tape)
as `src/base/jsonidx.c` the day one of the above needs it, SIMD only
if a measurement asks for it.

**Update, session 197**: ctui-files' field cache (notes/files-search.md
"How big an index gets") is the first real user. An NDJSON cache of
3.6-16 MB costs 55-220 ms and 30-140 MB through json.c's DOM, while a
scalar structural pass runs at ~850 MB/s and `memmem` over 112 MB takes
15 ms. Planned there: build order 1 as a record reader in ctui's
`src/json/` plus the NDJSON prefilter (f4). SIMD is still not asked
for.
