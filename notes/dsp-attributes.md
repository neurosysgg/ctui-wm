# c-µdsp and ctui-daw: attributes and C23

The user's ask (session 311): notes from a web chat ("c-udsp: Attribute &
Annotation Review Pass", plus a C11 -> C23 migration sweep), written for an
agent that hadn't seen the code. As with dsp-cache.md, taken as outside advice
and checked against what's there. The main claims were tried on scratch copies;
nothing in any repo changed but this note and dsp-cache.md's one correction.

The short version: **neither pass is worth doing as a pass.** C23 builds clean
and changes nothing, so it's cheap, but it buys almost nothing either, and the
note's advice to prefer `-std=gnu23` switches FMA on behind our back. Adding
`restrict` across c-µdsp (22 -> 563) gained nothing measurable: a geomean of
1.000 over 70 kernels. The attributes aim at what a compiler can't see, and
here it mostly can: kernels are explicit vectors, state is in locals, helpers
are inline. The time is in latency chains, the convolver and Serum (daw-perf.md,
dsp-cache.md), which no attribute reaches. Four small things survive (x1-x4
below); none of it is for before v0.1 (the feature freeze).

## What the note didn't know

- **Same bits.** A render is the same bits on gcc and clang, SSE2, AVX2 and
  the scalar build (dsp-cache.md, DESIGN.md "Bits"), hashed on four distros.
  The note's measure is speed; here a change must first keep the bits.
- **Explicit vectors.** Hot loops are `UDSP_VF` over GCC's vector extension
  (src/base/simd.h), not auto-vectorised, on purpose. So `-fopt-info-vec`
  reports say little about them, and the mechanism that makes `restrict` "the
  biggest single win" (a loop the compiler otherwise can't vectorise) isn't
  in play.
- **The tooling exists.** `bench/matrix.py --compare`, `bench/ulp.py`,
  `bench/sweep.py`, dawbench, `make PROFILE=1`. The note's global on/off macro
  header isn't needed for A/B runs. A macro joins simd.h beside `UDSP_UNROLL`
  and `UDSP_NO_SLP` when a use has earned it, with the measurement in its
  comment, not as a block of unused ones.
- **More than one consumer.** c-µdsp's headers are compiled by ctui-daw, ctui-wm's
  viz plugin and ctui-mus, all `-std=c11`; its Makefile says nothing in src/ may
  lean on more. ctui's the same. A language bump is every repo's, not c-µdsp's.
- **The profile is known.** daw-perf.md and dsp-cache.md: 0.2-20 % of a core;
  serial recurrences (SVF, EQ, FM feedback, smoothers) bound by latency; a
  third-party plugin the largest single cost, outside our process.

## Measured (session 311)

gcc 16.2 / clang 23.1 / glibc 2.44, the 5800X, the live desktop. Kernels with
matrix.py's `gcc-O2-v3`, two runs of each build, the better of the two.
**Noise:** the same build against itself differs by 0.5 % at the median, 5.4 %
at p90 and 25 % at worst, so a single kernel's few percent means nothing here;
only the geomean carries weight. Kernels only, no project renders.

**C23.**

| | result |
|---|---|
| c-µdsp, `-std=c23` and `gnu23`, `-ffp-contract=off` explicit | no warnings; all 45 objects' disassembly identical to c11's |
| its suites at c23 | 42, 27367 passed |
| `-Wpedantic` | gnu23: none. c11: 8, one kind (pointers to arrays with different qualifiers, "ISO C before C23") |
| ctui-daw, every `-std=c11` in its Makefile -> c23 (ctui and vst3_c_api included) | no warnings; 51 suites, 6613 passed |
| collisions | none in c-µdsp or ctui-daw: no `bool` / `static_assert` / `alignas` / `unreachable` of our own |

No breakage to fix, so the note's Step 1 is done by these runs. ctui-wm itself
wasn't tried (ctui was, through ctui-daw's build).

**The trap: `gnu23` means FMA.** A strict `-std=c11` is what makes gcc's default
`-ffp-contract=off`; a `gnu*` mode makes it `fast`. Without the flag, gnu23
against c11 at `-O2 -march=x86-64-v3`: **41 of 45 objects differ** (svf.o: 4
`vfm*` instructions, none at c11). ctui-daw passes the flag itself, so its
renders are safe, but c-µdsp's Makefile and matrix.py lean on `-std=c11`
(bench/README.md "FMA"), and ctui-wm and ctui-mus don't pass it either. So
`gnu23` would quietly turn matrix.py's plain builds into FMA builds, against
which the FMA table was written. FMA helps the SVF 14 % and costs the mix 40 %,
and it changes the bits. The strict `c23` doesn't do this. If a level ever
changes: `-std=c23` (or the flag stated) first. Also seen: clang contracts by
default whatever the `-std` (svf.o: 8 `vfm*`, 0 with the flag), so c-µdsp's own
clang variants aren't the build DESIGN.md's "Bits" describes; it's allowed for
(the tests have tolerances), just unstated.

**restrict.**

| | functions whose code changed (of 269) | geomean speed | worst / best kernel |
|---|---|---|---|
| the 22 there now removed (fft.c, conv.c) | 1 (`butterflies`, 669 -> 520 instructions) | 0.998 | 0.95 / 1.06 |
| 563: every `float *` io / buf / in / out and every state pointer | 48, 14095 -> 14311 instructions in all | 1.000 | 0.96 / 1.09 |

A mechanical sed, for measuring only, its suites passing (27367) but not
audited: some of those promises may be false (fft.h: "in and out may be the
same"). The extremes are the noise above. Even the 22 restricts that exist
earn nothing visible, and with them the FFT's core is larger. dsp-cache.md
said the kernels take restrict pointers: only fft.c and conv.c do (corrected
there). Why it doesn't pay: the kernels copy state to locals before their
loops, so a store can't invalidate what they use, and they were never waiting
on the vectoriser. `restrict` remains a tool for one kernel a bench points at.

## The note's list, against the code

| the note | here | verdict |
|---|---|---|
| `restrict`, Tier 1 | above | no sweep |
| `const` / `pure` on helpers | 82 `static inline` (45 in headers, 37 in .c): the compiler has their bodies, the attributes add nothing. Across files, ~9 scalar helpers (`udsp_log2f`, `udsp_exp2f`, `udsp_sin_pi`, `udsp_exp2`, ...); the hot paths have their own lane forms (`vlog2f`, `vexp2f`). Not tried | leave; a wrong promise is UB, a right one saves a repeated call we don't make |
| `aligned` / `assume_aligned` | loads are unaligned by design (`UDSP_VFU`, `aligned(4), may_alias`); measured long ago: nothing on Zen 3 unless a load crosses a line (bench/README.md "Cache, alignment, copies"); buffers are the caller's, states at calloc's 16 | no |
| `target_clones`, Tier 1 | can't work: `UDSP_W` comes from `__AVX__` at compile time, so a clone's vectors stay the build's width (dsp-cache.md k5). Also ifunc, which musl lacks (ctui-wm builds there; from memory, not tried), and bits | no; k5 stands |
| `nonnull` | CLAUDE.md there: trust internal callers, no checks. Nothing to remove; lets gcc delete a caller's check | no |
| `cold` / `hot` / `likely` | c-µdsp has no error paths to speak of (no allocation, no I/O). In ctui-daw they're PGO by hand; PGO itself is the ceiling | x3 first |
| `always_inline` | used a dozen times already, each measured | as is |
| `optimize(...)`, Tier 3 "avoid" | `UDSP_NO_SLP` is exactly that and worth 1.6-1.8x on the EQ and crossover, the asm checked: gcc's SLP packs a stereo pair badly (bench/README.md). The note's warning is right as a default | keep |
| `warn_unused_result` | a correctness aid rather than speed, and ctui-daw's data safety is the beta's first list | x2 |
| `<stdbit.h>`, `#embed`, `constexpr`, `nullptr` | c-µdsp: no bit helpers (one `n & (n - 1)`), tables computed at init, no blobs; ctui-daw's presets are files. deps.py's SYSTEM table would have to admit stdbit.h | nothing to replace |
| `<stdckdint.h>` | c-µdsp allocates nothing. ctui-daw's import parsers take sizes from files, but `__builtin_*_overflow` works at c11 today | x4, no C23 needed |
| `sinpi`, `exp2m1`, ... | against DESIGN.md: libm's last places differ between glibc and musl, which is why `udsp_exp2` exists. In the audio path, no | no |
| `[[unsequenced]]`, ... | follows `const` / `pure` | no |

The compilers matter too: ctui-daw is built on Ubuntu 24.04 (gcc 13), Debian 13
(gcc 14), Fedora 44 and Arch. As far as remembered, not tried: gcc 13 knows
`-std=c2x` but not `c23`, no `stdckdint.h` / `stdbit.h` of its own, `#embed`
needs gcc 15. So "C23" on the supported list is a subset.

**The note's hazards list.** Denormals: done (FTZ / DAZ on the driver's, the
pool's, the ahead thread's and the helpers' threads). `-ffast-math`: no, and
can't be (bits). Allocation and locks on the audio path: the suites trap
them (tests/rt_guard.c wraps malloc); not reviewed here. `realloc(p, 0)` (72 `realloc`s in
ctui-daw): not audited. **`mlock`: none anywhere, the one open item:** a
page-out under memory pressure is a glitch on the audio path. daw-perf.md found
page faults aren't block 0's cost, but that's a different event from a page
gone to swap. Up to 79 MB of convolver state and `RLIMIT_MEMLOCK` make it a
question, not a one-liner; left to whoever sees it happen.

## The steps

All after v0.1, each on its own; none blocks anything.

- **x1. State the contraction.** `-ffp-contract=off` in c-µdsp's CFLAGS and
  matrix.py's plain builds (its `-fma` builds keep theirs), so the bits don't
  hang on `-std`; DESIGN.md's "Bits" then describes its own build, clang's
  included. ctui-wm and ctui-mus as they like: their analysis half has
  tolerances. And a `gcc:-O2,-std=c23` in c-µdsp's VARIANTS, so the headers stay
  good for a consumer on either level. Whether any repo moves past c11
  then needs no study: nothing asks for it yet.
- **x2. `warn_unused_result`** on ctui-daw's save and file paths (fsync, rename,
  the writers), through a macro: it works at c11, the first thing to see what
  it flags.
- **x3. PGO as the ceiling.** dawbench's render built with `-fprofile-generate`
  / `-fprofile-use` on the genproj songs, the hashes compared, the wall against
  the plain build. That's what `hot`, `cold` and `likely` could win at most,
  with less work: if it's under a few percent, they're closed for good. If it
  wins, the question is shipping PGO, not hand hints.
- **x4. Sizes from files.** An audit of `flp/`, `khs/`, `sfz/`, `zip.c`'s size
  arithmetic with `__builtin_mul_overflow` where a read length comes from the
  file. Those are the parts PLAN.md says weren't read line by line. They are
  fuzzed, so this is a review, not a known bug.

## Not taken

- **A migration of c-µdsp, ctui or ctui-daw to C23 as a project.** It's free
  and buys nothing: no feature on the list has a use here yet.
- **The attribute pass**: `restrict`, `const`, `pure`, `nonnull`, `aligned`,
  `target_clones`, for the reasons above. A kernel a profile names gets what
  its own bench shows, as every kernel so far has.
- **The macro header** with a global off-switch.
