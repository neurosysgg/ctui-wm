# QuickJS taken apart (`qjs` split): study

Session 199 (2026-10-11), the user's question: how is QuickJS built
inside, and could we split it along sensible boundaries ourselves, then
rebuild an engine of our own on top of it piece by piece -- the way
river stands on wlroots? Personal R&D: the aim is a low-level
understanding of a JS engine, not a faster ctui-web. A second question:
could modern hardware (AVX2 in the array built-ins, ...) make it
faster, against QuickJS and against the big engines? Nothing built.

## Short answer

**Yes, legally and technically.** QuickJS-ng is MIT; a split fork only
has to keep the copyright notice in every file (below). Technically
everything in `quickjs.c` is `static`, so each cut makes the compiler
list exactly what crosses it, and test262 (vendored upstream) says
whether a cut changed anything. The real work isn't the cutting, it's
shrinking the shared private header afterwards: at first it holds half
the engine.

**SIMD:** against QuickJS, large factors on bulk built-ins are
realistic -- it has no SIMD at all and searches a plain array one
16-byte value at a time through a generic equality call. Against V8,
SpiderMonkey or JSC, no: their hot code is JIT output generated for
the CPU at hand, and their bulk built-ins already have hand-written
SIMD paths. Without a JIT the overall gap stays an order of magnitude;
a narrow built-in might match them. The learning is the point.

## Legal

- `LICENSE` (MIT): Bellard 2017-2026, Gordon 2017-2024 (2017-2025 in
  `quickjs.c`'s header), Noordhuis
  2023-2026, Corretgé 2023-2026. Copy, modify, split, rename,
  redistribute, sublicense; the one condition is the notice "in all
  copies or substantial portions".
- In practice: **every file split out of `quickjs.c` carries the
  original header** with all four names (`quickjs.c` has it at the
  top). A line of our own for our changes may be added, theirs never
  removed. The fork's repo keeps `LICENSE` as it is.
- `libunicode-table.h` is under the **Unicode License V3**: its notice
  stays with it (as `make install` already extracts it into
  `third-party/`).
- No copyleft: publishing the fork is optional. If published, a name
  of its own (not "quickjs-ng") avoids confusion with upstream.

## Where it sits today

- `quickjs/`: submodule of quickjs-ng (github.com/quickjs-ng/quickjs),
  **v0.19.0** (1be9d97, 2026-12-23). Only `plugins/qjs.so` links it
  (ctui-web's page scripts, `plugins/qjs/jsdom.c` the DOM on it).
- Built by our Makefile from four files (`quickjs.c libregexp.c
  libunicode.c dtoa.c`), `-std=gnu11 -w`, our `-O2`; `-march` only
  when `ARCH=` is given.
- `quickjs/test262/` is a nested submodule, not checked out here.
- Comparison engine on this machine: node v26.11.1 (V8). CPU: Ryzen 7
  5800X (Zen 3: AVX2, no AVX-512).

## The build (session 365)

`quickjs.c` was most of a clean build's time, on one thread. Parsing it
takes 0.2 s, optimising it 16. Instead of cutting the source, gcc cuts the
work: `-flto` on this one file, then a second step (`-r
-flinker-output=nolto-rel`, 32 partitions) that inlines across the whole
file and compiles the parts at once into an ordinary object. The
submodule stays upstream's, and nothing is lost to calls across files.

| | 5800X, 16 threads | Xeon, 56 threads |
|---|---|---|
| `quickjs.c` alone | 20.6 -> 5.3 s | 39.2 -> 9.0 s |
| a clean `make all` | 30.9 -> 18.5 s | 44.0 -> 14.5 s |

Checked against the plain object (v0.19.0, gcc 16.2.1): test262 the same
(64 of 82,550 fail in both, the same output), upstream's `tests/` and
`api-test` pass in both, nine small programs within +-1.2 % (+0.2 % over
all: noise), `qjs.so`'s code 0.1 % bigger. gdb has the lines; binutils'
`addr2line` misses some of them (`??:?`), use gdb. gcc only: clang and
`-O0` compile it whole, `make QJS_LTO=` does too.

So q1's split is not needed for the build's sake.

## The engine as it is

Sizes (lines): `quickjs.c` 64,943; `libregexp.c` 3,522 (regex
compiler + its own bytecode VM); `libunicode.c` 2,074 (+ 5,160 of
tables); `dtoa.c` 1,619; `quickjs.h` 1,472 (the public API);
`quickjs-opcode.h` 377 (252 opcodes). `quickjs-libc.c` (5,057, the
`std`/`os` modules) is not the engine; we don't build it.

Map of `quickjs.c` (v0.17.0 line numbers):

| Region | Where | What |
|---|---|---|
| Runtime core | 1 - ~7000 | values, atoms, strings (ropes), shapes, objects, the class table |
| GC | ~7300 (`gc_decref` 7373) | refcounting + a cycle collector over `JSGCObjectHeader` |
| Interpreter | `JS_CallInternal` 18039 | one dispatch loop, computed goto (`DIRECT_DISPATCH`, line 52) |
| Async / generators | ~21600 | suspendable frames |
| Lexer | `next_token` 23087 | hand-written, ~1000 lines |
| Parser = codegen | ~24000 - 38000 | **no AST**: single pass, `emit_op` 24047 as it parses |
| Resolve passes | `resolve_variables` 35125, `resolve_labels` 35765 | scope pseudo-ops -> real local / closure / global ops, peephole |
| Function creation | `js_create_function` 36969 | `JSFunctionDef` -> `JSFunctionBytecode` |
| Eval / program | `js_parse_program` 38004, `__JS_EvalInternal` 38163 | |
| Bytecode I/O | `JS_WriteObjectRec` 39077 | serialisation (`qjsc`) |
| Built-ins | ~39000 - end | Object, Array (`js_array_includes` 43811), String, RegExp (~49000), Promise (~56000), Date (~57600), typed arrays (~59000) |
| Intrinsics | `JS_AddIntrinsicBaseObjects` 58789 | realm setup |

Facts worth knowing before cutting:

- **Two levels of state.** `JSRuntime` = heap, GC, atoms, class
  table (shared); `JSContext` = a realm: globals, the built-in
  prototypes (`ctx->class_proto[]`, `ctx->promise_ctor`, ...).
- **Values.** On 64-bit a `JSValue` is a 16-byte struct (union + tag);
  NaN-boxing (8 bytes) only on 32-bit builds (`JS_NAN_BOXING`,
  `quickjs.h:173`). A "fast array" is a C array of those.
- **Classes.** Built-in classes are a fixed enum ending at
  `JS_CLASS_INIT_COUNT`; `JSObject` has a union of private fields for
  them. Embedder classes (`JS_NewClass`) get an opaque pointer.
- **Intrinsics à la carte.** `JS_NewContextRaw` + chosen
  `JS_AddIntrinsic*` (`quickjs.h:546`); `JS_NewContext` (2892) is just
  the default set. Leaf ones (Date, JSON, Map/Set, typed arrays,
  WeakRef, Proxy, eval) can be left out and replaced. Promise only
  partly: `await` builds promises through `ctx->class_proto[
  JS_CLASS_PROMISE]` (22 uses). The base objects (Object, Function,
  Array, Error, Symbol, String, Number, Iterator, ...) are one block,
  and the interpreter has fast paths baked into opcodes.
- **Built-ins in JS.** Some already are: `builtin-iterator-zip.js`,
  `builtin-array-fromasync.js`, compiled to bytecode headers. A
  ready pattern for built-ins of our own in JS.
- **Upstream's own tooling:** `amalgam.js` (builds the one-file form:
  the opposite direction), `run-test262.c` + `test262.conf` +
  `test262_errors.txt` (the known failures), `api-test.c`, `tests/`,
  `fuzz.c`, `gc-stress-skip.txt`.

## Boundaries

In dependency order (each depends only on those above it -- the goal,
not today's state):

1. **values + memory**: `JSValue`, the allocator hooks, refcounting.
2. **atoms + strings**: the atom table, ropes, string building,
   UTF-8 / UTF-16 conversion.
3. **objects**: shapes, properties, the class table, fast arrays.
4. **GC**: the cycle collector; each class's mark / finalizer hooks
   stay with the class.
5. **lexer**: `next_token` and helpers (needs atoms + error reporting).
6. **parser / codegen**: stays fused (it emits bytecode as it parses).
7. **resolve + optimise passes**.
8. **interpreter**: `JS_CallInternal`, frames, async / generators.
9. **bytecode I/O**.
10. **built-ins**: a file per family (object, function, array, string,
    regexp glue, number / bigint, math, json, date, promise, map/set,
    typed arrays, proxy / reflect, iterators, errors).
11. **realm + modules**: `JSContext` setup, intrinsics, the loader.

What will fight back:

- **The private header.** Hundreds of `static inline` helpers and the
  big structs (`JSRuntime`, `JSContext`, `JSObject`, `JSFunctionDef`)
  go into one internal header first (the way `src/super/` has
  `super_internal.h`). Splitting it per boundary is the research: it
  shows what really depends on what.
- **The lexer isn't standalone.** It interns atoms through the
  context and reports errors through it; the parser writes finished
  bytecode. "Keep the parser" = keep the bytecode format, the resolve
  passes and the opcode semantics. The clean seam is the bytecode.
- **Inlining.** Cross-file calls lose inlining. A unity build (one
  `.c` `#include`-ing the parts) keeps the codegen identical while the
  files are separate; `-flto` is the other route. Measure both.
- **Upstream drift.** Once split, upstream fixes don't merge. Either
  freeze at v0.17.0, or make the split a re-runnable script (a list
  of line ranges / function names -> files) applied to each upstream
  release. The script is also the documentation of the boundaries.

## Modern hardware: where it could pay

**QuickJS today:** no SIMD anywhere (no intrinsics, no
`__builtin_cpu_supports` in its sources). `Array.prototype.includes`
on a fast array is a loop calling `js_strict_eq2` per element over
16-byte values (`quickjs.c:43811`). Built generic: our `-O2`, no
`-march` unless `ARCH=`.

**Where SIMD helps** -- bulk work over homogeneous data:

- **Typed arrays** (already flat native arrays: the easiest first
  win): `indexOf` / `includes` / `fill` / `set` / `reverse` /
  `subarray` copies / `sort` (vectorised sorting networks).
- **Strings**: `indexOf` / `includes`, "is this all Latin-1 / ASCII",
  UTF-8 <-> UTF-16 conversion (simdutf-style), case mapping on ASCII.
- **JSON**: the escape scan in `stringify` (V8 does this with SIMD +
  SWAR), the structural scan in `parse` (simdjson-style).
- **RegExp**: scanning for a literal prefix before running the VM.
- **memchr / memcpy**: glibc picks AVX2 variants at load time
  (ifunc); musl's are plain C. On musl (supported here) our own SIMD
  helpers would matter more -- and musl has no ifunc, so dispatch has
  to be ours (below).

**Where it doesn't:** interpreter dispatch, property lookup, calls,
closures, the GC -- where typical code spends its time. Those are
helped by representation (inline caches, hidden-class tricks, smaller
values), not by wider registers.

**Representation before instructions.** A plain `Array` holds tagged
16-byte values, so vectorising `[1,2,3].includes(x)` compares 4 values
per 64-byte AVX2 pass at best, after checking tags. V8 stores arrays by
*elements kind* (packed small ints, packed doubles, generic), so its
SIMD path runs over raw int / double lanes. Doing the same here
(packed int32 / float64 storage for arrays that only hold those,
falling back on the first other value) is an object-model change -- a
real research step, after the split.

**How the big engines are built** (sources below):

- **Tiers of JIT.** V8: Ignition (interpreter) -> Sparkplug -> Maglev
  -> TurboFan; SpiderMonkey: interpreter -> baseline -> Warp; JSC:
  LLInt -> Baseline -> DFG -> FTL. Hot code becomes machine code at
  run time, for the CPU it runs on.
- **CPU features at run time.** V8 probes the CPU when it starts
  (`CpuFeatures`): SSE2 + CMOV are the floor, AVX / AVX2 / FMA are
  used when both the CPU and the OS (XCR0's YMM state) allow it. Code
  is meant to check `IsSupported` and emit an alternative otherwise.
- **Built-ins in the snapshot** (V8's precompiled ones, generated by
  `mksnapshot` at build time) only use statically known features: the
  snapshot doesn't depend on the build machine's CPU.
- **Hand-written SIMD already exists** for the obvious targets: V8's
  `src/objects/simd.h` (`ArrayIndexOfIncludesSmiOrObject`,
  `ArrayIndexOfIncludesDouble`, 2022); SpiderMonkey's SIMD `includes`
  (bug 1779807: the 64-bit compares only pay with AVX2, SSE2 lacks
  them) and number `indexOf` / `lastIndexOf` / `includes` (bug
  2039524, 2.1x on a stress test); V8's JSON.stringify fast path (V8
  13.8 / Chrome 138: more than 2x; SIMD + SWAR for the escape scan
  per a secondary write-up).

So `-march=x86-64-v3` on the whole engine won't close the gap to them
(compilers rarely vectorise an interpreter loop; expect a few percent,
to be measured -- q0). What's open to us: bulk built-ins many times
faster than QuickJS's, and matching V8 on a narrow one (a typed-array
`indexOf`), where it's a C loop against a C loop.

**Dispatch.** `-march=native` is fine for a personal build, but this
tree builds for Alpine/musl and other machines too. Each SIMD helper
gets a scalar version and an AVX2 one (`__attribute__((target(
"avx2")))`), chosen once at startup into a function pointer
(`__builtin_cpu_supports`; no ifunc, for musl). NEON on aarch64 later,
the same way. The scalar version stays the reference the tests
compare against.

## The user's direction: typed arrays by observation (session 199)

The idea: track what an array's entries are, and when they're all
numbers, run the built-ins as SIMD over packed lanes without the
script asking for it. Research with a homebrew flair. What it meets:

- **Numbers are float64 by spec, ints in practice.** QuickJS already
  tags small integers apart (`JS_TAG_INT` 0, `JS_TAG_FLOAT64` 8,
  `quickjs.h:190`), as V8 does with Smis: indices, counters and
  lengths stay int32. So the kinds are at least packed int32 ->
  packed float64 -> generic (and V8 adds "holey" variants of each).
  Transitions only go one way (int -> double on the first 0.5,
  anything -> generic on the first string), which keeps the checks
  cheap.
- **Equality semantics map onto vector compares, almost.** `indexOf`
  is strict equality: a float `cmpeq` gives exactly that (NaN never
  equal, -0 == +0). `includes` is SameValueZero: the same, except NaN
  finds NaN -- one extra `x != x` test when the needle is NaN. Over an
  int32 kind a search for 1.5 is answered without looking.
- **Holes and getters.** A hole reads through the prototype chain
  (`Array.prototype[3]` can be defined); V8 guards that with a
  "no elements on the prototypes" protector. Packed kinds without
  holes avoid it; holey ones need the same guard.
- **Where it pays beyond search:** `fill`, `reduce` with a known
  callback shape is out (calls), but `Math.max(...a)`, `sort()` with
  no comparator (numbers sort as strings by spec! -- a numeric fast
  path only applies with `(a, b) => a - b`, recognised), `slice` /
  `concat` copies, `join` of ints, `JSON.stringify` of number arrays.
- **Memory:** a packed float64 element is 8 bytes instead of 16, int32
  4 -- halving or quartering big numeric arrays is a result of its own
  to measure.

This is q4 below; it needs q1-q2's split first (the object model and
the interpreter's array fast paths are the parts it touches).

## Shape

- **A repo of its own** beside the others (`../c-µdsp`, `../ctui-rs`):
  the fork + the split script + benchmarks. Not in ctui-wm: ctui-web
  keeps the pinned upstream submodule until the fork has earned its
  place (q6), if ever.
- **Gates for every step:** test262's pass list identical (same
  `test262_errors.txt`), `api-test` + `tests/` pass, the fuzzer clean
  for a few minutes, a benchmark not slower (unity build) -- until a
  step means to change behaviour, and then only that.
- **Benchmarks:** a few whole-program ones (an Octane-derived set, a
  JSON round-trip, regexp-heavy text) and micro-benchmarks per built-in
  touched; QuickJS v0.17.0 as baseline, node as the reference ceiling.

## Steps

- **q0. Fork, baseline** (~1 session): the repo, upstream at v0.17.0
  as its first commit, test262 checked out, a build (Makefile of our
  own, warnings on), the benchmark harness, baseline numbers. The
  cheap experiment: the whole engine at `-march=x86-64-v3` vs
  baseline, and gcc vs clang -- how much the compiler alone gives.
- **q1. The mechanical split** (~1-2 sessions): a script cutting
  `quickjs.c` into the eleven boundaries' files + one internal header,
  each file with the original notice; built as a unity build and as
  separate objects. Gate: identical test262, unity build's benchmark
  identical, the separate-objects build measured (the inlining cost).
- **q2. Shrinking the header** (several sessions, open-ended): an
  internal header per boundary, a layering checker (like
  `tools/deps.py`) enforcing the order above, each violation either
  fixed or listed with its reason. Notes per boundary: what it owns,
  what crosses it. This is where the understanding comes from.
- **q3. SIMD, first helpers** (~1-2 sessions): the dispatch layer;
  typed-array `indexOf` / `includes` / `fill`, string search, the
  Latin-1 / ASCII scan. Tests against the scalar versions (random
  inputs, all alignments and tails); micro-benchmarks vs QuickJS and
  node.
- **q4. Packed arrays** (several sessions): elements kinds for plain
  arrays (int32 / float64 / generic), transitions on the first other
  value, the interpreter's fast paths taught them; then the SIMD
  helpers over plain arrays. Memory and speed measured both ways.
- **q5. The front end** (the deep decision, after q2): cut at the
  bytecode (keep lexer -> resolve -> `JSFunctionBytecode`, write our
  own interpreter / object model against the opcodes), or keep only
  the lexer and build a parser with an AST (the route
  `notes/ts-engine.md` s3 needs: a checker needs an AST, and QuickJS's
  parser doesn't read TypeScript at all).
- **q6. Back into ctui-web?** (a decision, not a step): the fork
  replaces the `quickjs/` submodule only if it passes the same gates
  and the user wants it there.

## Open (the user's calls)

- [ ] The repo's name and place (`~/Projects/...`), local-only or
      published.
- [ ] Frozen at v0.17.0, or the split as a script re-run per upstream
      release.
- [ ] q5's direction, once q2 has shown the boundaries (no hurry).

## Sources

- V8 `src/codegen/cpu-features.h` and the x64/ia32 assemblers'
  `ProbeImpl` (chromium.googlesource.com/v8/v8.git): the feature
  probe, the snapshot using static features only.
- V8 `src/objects/simd.h` (chromium.googlesource.com/v8/v8.git, refs/
  heads/main): the indexOf / includes SIMD helpers.
- Mozilla bugs 1779807 (SIMD `includes`) and 2039524 (number
  indexOf / includes, 2.1x).
- v8.dev/blog/json-stringify ("How we made JSON.stringify more than
  twice as fast"); the SIMD / SWAR detail from secondary write-ups,
  not checked against the post itself.
