# A TypeScript engine: strict TS run directly, bound to our DOM and CSS

Study (2026-10-01), nothing built. The first half is the user's design
notes as written (the engine on its own: the subset, the checker, the
dev server, prior art); the second half, from "What exists to bind to",
is what it would take *here*: what `src/markup`'s DOM and CSS are today,
what a script needs from them, what has to change on the C side, the
host API as one `.d.ts`, and a plan in steps. Size figures are
estimates, not measurements, unless they say "measured".

Short version: the CSS half is closer than it looks (selectors, sheets
and computed styles are already a pure C API with integer node handles);
the gaps are that **the DOM is read-only and the pipeline is one-shot**
(source -> tree -> styles -> model -> lines, the styles freed after the
walk), the cascade **drops every property it doesn't honour**, and the
view has **no events beyond links**. Those three are C work that pays off
with or without a script engine; the engine itself stays a separate
experiment, as the build order below already says.

## Concept

The engine executes a strict, erasable subset of TypeScript directly: raw `.ts` source, no `any`, no type mangling, and every expression resolving to a static scalar or fixed-layout type before it runs. The developer sees no compile step.

The subset stays a true subset. Anything the engine accepts is also valid TypeScript, so `tsc` and Node's type stripping read the same program the same way. The engine adds rules on top of TS, never syntax beside it.

## Why a closed world works

A browser must run arbitrary JavaScript from the web, which forces a full dynamic engine. This engine only runs programs written for it, so the language and every program can be controlled together. The checker resolves each expression's type ahead of execution, and that pays off in four places:

- **Unboxed values:** numbers and booleans need no tagging or boxing.
- **Slot-indexed fields:** fixed object layouts replace dynamic property lookup.
- **Typed bindings:** one `.d.ts` file describes the host API for both the C side and the script side, so IDL-driven codegen comes almost for free.
- **Numeric aliases:** `i32`, `u8` and `f32` as checked brands over `number`. This is a small deviation from raw TS, and it matters for DSP-shaped code such as c-udsp and x64track effects.

The evaluator gets simpler, and the checker becomes the large component (see Type checker scope).

## Language subset rules

The baseline is erasable syntax only: strip the types and plain JavaScript remains. This is the same line Node's type stripping draws, so enums, parameter properties, experimental decorators and `private` modifiers are out. The engine layers stricter rules on top of that baseline.

| Area | In | Out |
| --- | --- | --- |
| Escape hatches | Explicit types everywhere they cannot be inferred | `any`, `unknown`, casts, `eval` |
| Unions | Discriminated unions | Ad-hoc `string \| number` |
| Generics | Monomorphized, or a few built-in containers | Open-ended generic type-level programming |
| Objects | Classes and interfaces with fixed layouts | Index signatures, structural-typing tricks |
| Numbers | Checked numeric aliases (`i32`, `u8`, `f32`) | Untyped arithmetic that mixes widths silently |
| Runtime syntax | Everything erasable | Enums, namespaces, parameter properties, decorators |

The exact grammar and type rules are left open on purpose; they get decided when implementation starts.

## Type checker scope

The checker is the largest component. Inference, null narrowing and discriminated unions are the core of it. Rough sizes in C, all approximate estimates rather than measurements:

| Component | Estimate (lines of C) |
| --- | --- |
| Parser + checker | 6,000 to 10,000 |
| Evaluator | 3,000 to 5,000 |

For comparison, a conformant general JavaScript VM (closures, prototypes, async, regex, GC) is 10,000 lines or more, with a long tail of edge cases. Static types remove most of that tail from the evaluator.

"No compiling" holds for the developer. Internally, checked code is lowered at load time to a typed closure tree or bytecode, which is invisible to the user.

To bootstrap cheaply, the dev server can call `tsc --noEmit` at first and swap in the native checker later.

## Dev server and client

The dev server owns the full type check, and the client receives a verified, lowered program, so it needs only a fast verifier and evaluator. WebAssembly makes the same split.

```
  Dev server                         Client (ctui-wm)
  - full type check on save   --->   - fast verifier + evaluator
  - tsc --noEmit first,       verified,  - no type checker
    native checker later      lowered    - hot reload swaps the module
         ^                    module           ^
         |                    (pushed on save)|
         +----------------+------------------+
                          |
        Shared typed declarations (.d.ts)
        Host bindings and the wire protocol, one source
        for the C side and the script side
```

Hot reload becomes pushing a new verified module. The same shared declarations can define the wire protocol, so server and client messages are typed end to end.

## Bindings

The DOM and CSS surface is the real cost of a browser, more than the script engine. The upside is that it is documented in detail, so the work is implementing a specification rather than discovering behavior.

- **WebIDL** is machine-readable, so the DOM binding layer can be generated.
- **HTML parsing** (tokenizer and tree construction) is specified as explicit state machines, including error recovery.
- **CSS syntax, selectors, cascade and values** are precise algorithms; flexbox and grid are written step by step.
- **web-platform-tests** is the conformance suite for the same specs, so each feature has a measurable "done".

Spec prose is weakest around CSS2.1 inline formatting, margin collapsing, floats and real-world site quirks. Since only the engine's own subset is targeted, those can mostly be skipped.

Build the DOM and bindings layer behind an engine-agnostic interface first, ideally IDL-driven. It is done once, and it keeps the engine swappable (QuickJS for web JS, or this engine). The unit model, cells versus sub-cell pixels for the bitmap controls, should be settled before layout is written.

## Prior art and 2026 state

No browser runs TypeScript natively, and nobody mainstream runs fully strict, unstripped TS with types as a hard contract. As of 1 October 2026:

- **TC39 Type Annotations ("Types as Comments")** reached Stage 1 in March 2022 and has stalled since. Open GitHub issues from February and March 2026 ask why it is blocked. It was always erase-only: no runtime type checking and no standardized type semantics ([DEV Community write-up](https://dev.to/jsmanifest/tc39-type-annotations-proposal-in-2026-what-javascript-developers-need-to-know-before-it-hits-5fie), [proposal issues](https://github.com/tc39/proposal-type-annotations/issues)).
- **Node.js** unflagged native type stripping in 23.6 and 22.18. It only strips types, so enums, parameter properties, experimental decorators and `private` modifiers do not work ([Effective TypeScript](https://effectivetypescript.com/2025/12/19/ts-2025/)).
- **The TypeScript compiler** has been ported to Go, and a project change from August 2026 shows TypeScript 7 replacing the native-preview package ([example PR](https://github.com/simstudioai/sim/pull/6235)).

Related projects, listed from general knowledge and not re-verified:

| Project | Approach | Gap compared with this engine |
| --- | --- | --- |
| Static TypeScript (MakeCode) | Restricted TS with static types and no `any`, for microcontrollers | Compiles to bytecode or native code |
| AssemblyScript | TS-like, ahead-of-time to WASM, real numeric types | Not a true TS subset; semantics deviate |
| Static Hermes | Uses type annotations for a typed fast path | Still a full JS engine underneath |
| Porffor | JS/TS ahead-of-time to WASM or native | Types are only optimization hints |

The open slot is a true subset (valid TS, agreed on by `tsc` and Node) paired with an engine that trusts the checker and runs the source directly.

## What exists to bind to

Facts from `src/markup` as of session 119 (+ the uncommitted colour
work in the tree, `color.c`):

- **The pipeline is one-shot.** `ctui_wm_markup_html_linked()`:
  source -> `ctui_wm_dom_parse()` (the element tree) ->
  `ctui_wm_css_page_sheets()` (`<style>`s, linked and `@import`ed
  sheets) -> `ctui_wm_css_cascade()` (a `CTUI_WM_CSS_STYLE` per node) ->
  html.c's walk (the model's blocks and spans, `dom_span` per node) ->
  `ctui_wm_markup_layout()` at a width -> lines -> the view. The sheets
  and the styles are **freed right after the walk** (`html.c`
  `html_dom()`); the document keeps only the tree and node -> span.
- **The tree is read-only.** One array, nodes linked by index (-1 =
  none); a text node is an offset into the source copy, entities not
  decoded; attributes in a pool; `nth`/`nelems` (for `:nth-child`)
  counted once at parse (`dom.c:435`). Nothing inserts, removes or
  edits. Integer node handles are already the API's currency
  (`ctui_wm_dom_attr(d, node, ...)`, `ctui_wm_css_select()` -> `int *`).
- **Selectors are done and user-facing**: level 4 with `:has()`,
  `:is/:where/:not`, `of S`; parse once, match one node, select a
  subtree (ctui-web's `s`, `t`, `ctui-web query`). That is
  `querySelector(All)`, `matches` and (a parent loop) `closest` already.
- **Sheets keep only what the terminal honours**: ~30 properties
  (`css_internal.h` `P_*`, `css.c` `props[]`), the rest dropped at
  parse. Media is one global (`ctui_wm_markup_set_viewport()`:
  cols x 8 px, rows x 16 px, dark); `ctui_wm_css_media_match()` is
  internal.
- **A computed style is a fixed record** (`CTUI_WM_CSS_STYLE`): small
  enums, flags, a float size, `0xRRGGBB` colours, a hue, offsets to
  generated text. That is exactly the shape the subset wants (fixed
  layout, scalars, closed sets) -- the binding for it is nearly
  mechanical.
- **Cost, measured** (session 117): Wikipedia's Wayland article, 1.1 MB,
  7.5k elements: tree + cascade + layout 52 ms, the cascade ~7 % of it.
  Our own documents are KBs: the whole pipeline is well under a
  millisecond there (estimate).
- **The view only knows links**: Tab / Shift+Tab / click select one,
  following it is the app's. Form controls are drawn as text (w0:
  `[ Search… ]`, `☑`), not focusable. Node -> lines exists
  (`ctui_wm_markup_node_lines()`), lines -> node doesn't (a click
  can't say which element it hit).
- **Layering**: `src/markup` depends only on `src/base` and is pure (no
  drawing, no terminal): tests and fuzzers take it as is. A binding
  layer can keep that.

## What a script needs from the DOM and CSS

| A script wants | Today | Missing |
| --- | --- | --- |
| `select`, `matches`, `closest` | `ctui_wm_css_sel_parse/_match/_select` | handles, a compiled-selector cache |
| tag, attributes, text, parent / children | `dom_name`, `dom_attr`, `dom_text`, `dom_parent_elem`, `dom_next_elem` | a first-element-child helper (trivial) |
| the computed style | `CTUI_WM_CSS_STYLES`, freed after the walk | kept with the document |
| `matchMedia`, a change event | `css_media_match` (internal) | exposed; an event on resize / theme |
| class / attribute / style edits | nothing | a mutable tree + restyle |
| create, append, remove, set text | nothing | a mutable tree + restyle |
| a sheet of its own | `css_sheet_parse` | appended to the page's sheets |
| click, key, focus, input | links only | hit testing, focus, dispatch |
| where it is on screen | `markup_node_lines` (lines) | x positions: only once w2 has boxes |
| scroll to / mark it | `markup_view_node` | exposed |

So the read half (query, read styles) is a thin wrapper; the write half
(mutate, restyle) and events are the real work, and none of it is
engine work.

## The C side: what has to change

Each of these is useful to C apps on its own (ctui-web's inspector
editing a class live, a devtools-style toggle, is the obvious first
payoff); a script engine only adds a caller.

1. **A mutable tree.** Two ways:
   - *re-serialise and reparse*: log the edits, write the tree back as
     HTML, run the whole pipeline. Correct, dumb, and every batch costs
     a full parse. A spike at most.
   - *real mutation* (recommended): text nodes may own their text (in
     the pool, decoded; a "still in src" flag keeps parsing as cheap as
     today), removed nodes go on a free list, `nth`/`nelems` recounted
     for the parents touched, and **a generation per slot**: a handle is
     `{index, gen}`, so a script holding a removed node gets an error,
     not whatever reused the slot (and SAN never sees a dangling one).
     `ctui_wm_dom_path()` and the inspector keep working on indexes.
2. **Keep sheets and styles with the document** -- only when it has a
   script (or an inspector open), so pages and mails pay nothing: a
   style is ~40 bytes a node, ~300 KB for Wikipedia's 7.5k (estimate;
   memprobe it).
3. **Restyle in batches**: edits mark the document dirty; once per
   tick, one cascade + walk + layout (a browser's "style recalc"
   frame), the view put back where it was (`ctui_wm_markup_view_place()`
   already does that for history). Whole-document first: under a ms for
   our own documents, 52 ms on the worst page measured. Incremental
   restyle (dirty subtrees, invalidation by id/class/attribute the way
   Servo and Blink do) only once that's measured too slow -- `:has()`
   makes it hard, and we'd be paying for pages that don't script.
4. **Which properties are scriptable**: the honoured `P_*` set only.
   It's what the terminal shows, it's a closed list (the subset forbids
   index signatures anyway: no `style[anyString]`), and adding one is
   one `P_*` entry plus one `.d.ts` line, checked against each other
   (below). Style writes go through the element's `style` attribute
   (rewritten as text): the cascade already parses it, specificity and
   `!important` come for free.
5. **Events in the view**: lines -> node (a run carries its span; the
   deepest node whose `dom_span` range holds it), a focus order over
   focusable elements (`a`, `button`, `input`, `select`, `textarea`,
   `[tabindex]`) generalising today's Tab-over-links, w0's drawn form
   controls made live (typing into `[ … ]`, toggling `☑`), dispatch
   bubbling up the parent chain (no capture phase at first), default
   actions (follow a link, toggle `<details>`) a handler can cancel.
   Who wins a key -- the app (ctui-web's own keys), the view (Tab), the
   script -- needs a rule: the focused control first, then the script,
   then the app, is the browser's answer.
6. **Time and I/O**: timers and a per-frame callback off ctui's main
   loop ticks; fetch through `src/web/fetch.c` (already asynchronous
   for the linked sheets), same-origin for a page.

## The host API as one `.d.ts`

The design notes want one declarations file for both sides. A sketch of
how the subset's rules shape it (no enums -> string-literal unions; no
index signatures -> a closed property list; nullable results narrowed;
fallible calls as discriminated unions):

```ts
// ctui.d.ts -- the binding surface; tools/bindgen.py checks it against css.h / dom.h
type i32 = number; // checked brands in the engine; plain number to tsc
type u32 = number;
type f32 = number;

type Display = "inline" | "block" | "list-item" | "table-part" | "contents" | "none";
type WhiteSpace = "normal" | "nowrap" | "pre" | "pre-line";
type Hue = "none" | "dim" | "red" | "yellow" | "green" | "cyan" | "blue" | "magenta";

interface ComputedStyle { // CTUI_WM_CSS_STYLE, field for field
  readonly display: Display;
  readonly gone: boolean;
  readonly hidden: boolean;
  readonly whiteSpace: WhiteSpace;
  readonly bold: boolean; // from attr
  readonly italic: boolean;
  readonly mono: boolean;
  readonly align: "start" | "center" | "end";
  readonly size: f32;
  readonly color: u32;
  readonly bg: u32;
  readonly hue: Hue;
}

type StyleProp = "display" | "visibility" | "white-space" | "color" /* ... css.c props[] */;

type Parsed<T> = { ok: true; value: T } | { ok: false; error: string };

declare class Selector {
  static parse(s: string): Parsed<Selector>; // compiled once, reused
}

interface Lines { readonly first: i32; readonly last: i32 }

interface UiEvent {
  readonly type: "click" | "key" | "focus" | "blur" | "input";
  readonly target: Element;
  readonly key: string; // "" unless a key event
  preventDefault(): void;
}

declare class Element { // a {index, gen} handle underneath
  readonly tag: string;
  attr(name: string): string | null;
  setAttr(name: string, value: string | null): void;
  hasClass(c: string): boolean;
  toggleClass(c: string, on: boolean): void;
  text(): string;
  setText(s: string): void;
  parent(): Element | null;
  firstChild(): Element | null;
  next(): Element | null;
  append(child: Element): void;
  remove(): void;
  matches(sel: Selector): boolean;
  closest(sel: Selector): Element | null;
  select(sel: Selector): Element[]; // a snapshot, not a live list
  style(): ComputedStyle;          // as of the last restyle
  setStyle(p: StyleProp, v: string | null): void;
  lines(): Lines | null;           // null: shows nothing
  scrollTo(): void;
  on(type: UiEvent["type"], f: (e: UiEvent) => void): void;
}

interface Media { readonly width: i32; readonly height: i32; readonly dark: boolean }

declare const doc: {
  readonly root: Element;
  create(tag: string): Element;
  addSheet(css: string): void;
  media(): Media;
  onMedia(f: (m: Media) => void): void;
};
```

Deliberately **not** the web's DOM: no `CSSStyleDeclaration` (an index
signature over any string), no live `NodeList`s, no `HTMLElement`
class tree. If web JavaScript ever runs (QuickJS, below), it gets the
WebIDL names as a second façade over **the same C layer** -- that's the
design notes' "engine-agnostic bindings" made concrete: one C API
(`src/script/`), two thin surfaces.

**Which side is the source**: the C enums stay authoritative in
`css.h`/`dom.h` (they're what the code switches on); `tools/bindgen.py`
reads `ctui.d.ts` and **checks** that every union matches its enum and
every `ComputedStyle` field its struct member, and emits the
string <-> enum tables and the glue stubs. Checking rather than
generating headers is how `tools/check_kitty_rc.py` already keeps us
honest against kitty's spec; it runs in `make lint`.

## Where scripts would run

Three hosts, three different answers:

- **Web pages in ctui-web** -- arbitrary, dynamic JavaScript: QuickJS
  behind the C layer, not this engine (the subset can't run the web's
  code). Still "not planned" (notes/web-subset.md); this study doesn't
  change that, it only means the layer would be ready. A page's script
  is outside input: no `ctl`, no files, fetch same-origin through the
  cache, a CPU budget (QuickJS's interrupt handler).
- **Our own documents and small apps** -- the closed world the engine
  is for: HTML + CSS for the screen (drawn by the markup view we have),
  a `.ts` beside it for behaviour. A settings page, a dashboard zone,
  docs with live parts, the phpanta console (`notes/web-console.md`)
  in the terminal. **The recommended first host.**
- **ctui-wm itself** -- a widget as a document + script fed by the
  hub's snapshots; `ctl` commands and the hub's JSON messages typed in
  the same `.d.ts` (the design notes' "wire protocol typed end to
  end"); the looks (gui_overhaul.md) styled by CSS one day
  (web-subset.md "Open" already notes the parser wouldn't care). Later
  than the second host: a zone process has to stay lean.
- (**DSP**: c-µdsp effects are where the numeric aliases come from, but
  that host is an audio thread with no DOM and no allocation -- a
  separate question, out of scope here.)

## Fitting the house rules

- **Layering**: a new `src/script/` (handles, the event queue, restyle
  batching; pure, on `src/markup` + `src/base`) as an `ALLOWED` entry in
  `tools/deps.py`. The engines as plugins (`plugins/ts/`,
  `plugins/qjs/`), a `script` slot appended to `CTUI_WM_PLUGIN`
  (load a module, call, interrupt, free): dlopen'd only by a document
  that has a script, so no zone links an engine.
- **Fuzzing**: the TS parser gets a `tools/fuzz/` case even though it
  reads our own code. And with the dev-server split, **the client's
  verifier is the security boundary** (it takes a lowered module from a
  socket and must not be fooled by a bad one -- WebAssembly's lesson):
  that's the thing to fuzz hardest.
- **musl**, **no JIT** (W^X, and a closed world doesn't need one),
  `make SAN=1 test` on the handle code (generations make
  use-after-remove a script error, not UB), memprobe a scripted zone
  against a plain one.

## Steps (each stands on its own)

- **s0. A live tree, no engine** (~2 sessions, estimate): mutable DOM
  with generations, styles kept per document, batched restyle, lines ->
  node, focus and events in the view, form controls made live. Payoff
  without any script: ctui-web's inspector edits classes / attributes /
  style on the page live, forms can be typed into (and w0's open "submit
  a GET form" gets its input). Scheduled in parts (PLAN.md "Web v2",
  session 143): the batched restyle and element state with v2b's
  widgets (set 2, built session 144: `ctui_wm_page_restyle()` /
  `_settle()`, a whole-document re-parse per draw), the rest as set 3.
  **Set 3, first half built** (session 145): the mutable tree in dom.c
  (slots with generations and a free list -- the `{index, gen}` handles
  recommended below, `CTUI_WM_DOM_REF`; owned texts in the pool, kept as
  written; create / insert / detach / remove / set_text, recounting
  `nth`; the parse's depth limit kept; `ctui_wm_dom_html()` writes the
  tree back), the cascade and the sheet gathering walking the tree
  rather than the slots (a changed tree's aren't in document order;
  detached nodes are gone), the page's state as an ordered edit log
  (attribute / text / remove, each with its generation and a sequence
  number) that a restyle applies to the kept tree -- `ctui_wm_markup_
  restyle()`: cascade + walk + layout, no parse -- and a fresh parse
  replays whole; ctui-web's inspector edits a tag, a text, removes a
  node, live. **Second half built** (session 145): events
  (src/markup/events.c: listeners per node by ref, dispatch bubbling
  with stop / cancel, the path taken first, safe when a listener changes
  the tree), lines -> node and link -> node (hit.c: a span -> element
  index made per document), the page's events (page_events.c: click
  before a link or control is followed, submit, input / change, focus /
  blur as the selection moves, keydown before the app's keys; a
  listener changing the tree restyles), `tabindex` in the view's Tab
  order, ctui-web's fields typed into in place. **s0 done.** What's
  simplified against the DOM: every event bubbles (focus / blur too),
  no capture phase, no `[tabindex]` stops on elements that aren't
  links or controls.
- **s1 / s2, a first version built** (session 145, for the SCP frames):
  the host table in `src/base/plugin.h` (`CTUI_WM_SCRIPT_HOST`: nodes as
  64-bit `{slot, gen}` handles, strings malloc'd, events, timers,
  dialogs, storage), implemented over a page in `src/webview/scripts.c`;
  QuickJS-ng behind it in `plugins/qjs` with the web's DOM names written
  in JavaScript on a few natives (`prelude.js`) -- the "second façade"
  below, done first since web JavaScript is what runs. No `ctui.d.ts`
  or bindgen yet: that's the own-documents host's.
- **s1. The binding layer** (~1 session): `src/script/`'s C API,
  `ctui.d.ts` by hand, `tools/bindgen.py` checking it in `make lint`.
- **s2. QuickJS behind it** (~1-2 sessions): `plugins/qjs.so`, our
  `.ts` run after type stripping (`tsc`'s output on the dev side, or an
  erase-only pass of our own). Proves the layer with a real engine and
  is the only road to web JavaScript, without deciding it.
- **s3. The subset engine** (the design notes' steps 3-4, many
  sessions: 9-15k lines by their estimate): parser + evaluator against
  the same layer, `tsc --noEmit` checking at first; then the native
  checker and the verified-module client path.

## Open

The design notes' own:

- [ ] Exact grammar and type rules of the subset
- [ ] Numeric alias semantics (overflow, conversions between widths)
- [ ] Generics: monomorphization versus a fixed set of built-in containers
- [ ] Unit model for layout: cells versus sub-cell pixels
- [ ] Lowered format: typed closure tree versus bytecode

Added by this study:

- [x] Handles: `{index, gen}` ints (recommended: the C side owns every
      node, engines need no finalizers) vs an object per node: `{index,
      gen}` (session 145, `CTUI_WM_DOM_REF`)
- [x] Restyle: whole document per batch until measured slow
      (recommended): whole document, from the kept tree (session 145)
- [ ] Scriptable properties: the honoured `P_*` set (recommended) vs every
      declared one (keeps a framework sheet's 200 KB of declarations)
- [x] Events: bubbling only? which default actions; the key order
      (control, script, app): bubbling only (focus too, for now); the
      default actions of a link, a control and a form's sending; control,
      then the page's keydown, then the app (session 145)
- [ ] Async in the subset: callbacks only, or promises / `async` (a
      scheduler in the evaluator -- one of the costs the notes list for a
      full VM)
- [ ] The first host: which document or app goes first
- [ ] Geometry: `lines()` in rows until w2's boxes; columns after
