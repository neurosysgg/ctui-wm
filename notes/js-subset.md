# The web's JavaScript: what gets used, and how much of it is sugar

Study, session 137 (2026-10-03), nothing built. The companion of
notes/web-subset.md (which ends "Not planned: JS") and
notes/ts-engine.md (which has the C side a script needs: a live tree,
restyle, events, and QuickJS as the road to web JS, s0-s2). The
question: which parts of JavaScript -- the language and the browser
APIs -- pages actually use, and how much of that is "just sugar" over a
smaller core (array functions, `fetch()` over XHR, classes over
prototypes, ...).

Short version: **the user's guess holds for documents and fails for
apps.** A document's own scripts are small (5-50 KB: a menu, a copy
button, a theme toggle, a search box's suggestions, HN's votes) and use
~60 DOM calls, events, timers, XHR/fetch, plus language features that
are almost all sugar. An app (YouTube, Discord, Spotify, Maps) ships
5-16 MB and uses *everything*, Proxy, WeakRef, workers, WebAssembly and
media included; there is no subset that opens it. The sugar is real
but saves less than it seems: 79% of shipped bytes use ES2015+ syntax
(4 of 46 pages are ES5 only), so an ES5 engine needs a full modern
parser in front of it anyway -- and the host APIs (DOM, events,
layout reads, observers), not the language, are where the work is.

## The numbers

**Chrome's use counters** (chromestatus.com `/data/featurepopularity`,
2026-10-01: share of page loads that *ran* a feature; 4,804 counters).
They count what Chrome wants to track or deprecate, not the everyday
DOM (no counter for `createElement` or `appendChild`), so they're best
for the platform's edges:

| ran on, % of page loads | |
|---|---|
| `location` read | 96 |
| sloppy-mode code / strict-mode code | 93 / 81 |
| `navigator.userAgent` | 91 |
| localStorage read / write | 80 / 75 |
| `document.cookie` read / write | 78 / 68 |
| `<script async>` | 78 |
| **XMLHttpRequest (async) / fetch** | **74 / 72** |
| `getBoundingClientRect` | 71 |
| `innerWidth`, `screen.width` | 69-72 |
| `matchMedia` | 65 |
| `requestAnimationFrame` | 64 |
| MessageChannel | 58 |
| IntersectionObserver | 55 |
| `requestIdleCallback` | 55 |
| AbortController | 54 |
| `postMessage` / `sendBeacon` | 52 |
| `crypto.getRandomValues` | 50 |
| canvas `getContext` | 44 |
| ResizeObserver | 45 |
| `innerText` | 41 |
| `history.replaceState` / `pushState` | 40 / 13 |
| module scripts / dynamic `import()` | 40 / 24 |
| `Intl.DateTimeFormat` | 36 |
| WebGL `getParameter` / debug renderer info | 29 / 28 |
| IndexedDB read | 25 |
| `attachShadow` / `customElements.define` | 22 / 20 |
| workers (dedicated) | 19 |
| WebSocket | 12 |
| `document.evaluate` (XPath) | 4 |
| sync XHR | 3.6 |
| WebAssembly compile | 6 |

So XHR and fetch are dead even, and both are on three pages in four.
The WebGL and canvas readbacks are fingerprinting (third-party
scripts reading the GPU's name), not drawing.

**HTTP Archive Web Almanac 2024, JavaScript chapter**: median page
558 KB of JS on mobile (613 desktop; +14% in a year), 22-23 requests;
**44% of the bytes delivered are unused** during load. Libraries:
jQuery 74% of pages (WordPress mostly), core-js 41% (Babel's
polyfills), jQuery Migrate 33%, jQuery UI 22%, Swiper 15%, Lodash 11%,
Modernizr 11%, React 10%. `async` on 87% of pages, `<script
type=module>` 4%, dynamic import 3.7%, web workers 30% (mobile), custom
elements 7.8%, shadow DOM 2.5%, `document.write` still 12%, sync XHR
2.2%. **67% of pages ship legacy-transformed JavaScript** (Babel's
ES5 output, polyfills for what every browser has).

**Measured here** (scratchpad, this session): 46 pages' scripts as the
HTML lists them -- 32 documents (Wikipedia, ArchWiki, MDN, GitHub repo
+ issue, LWN, BBC, HN, Python docs, go.dev, web.dev, Guardian, CNN,
Ars, Verge, Phoronix, WordPress news, dev.to, docs.rs, rust-lang,
PyPI, GitLab, OSM, archlinux.org, Spiegel, heise, old Reddit, NPR,
Wired, Le Monde, Zeit, Allrecipes) and 14 apps (YouTube, X, Twitch,
SoundCloud, Bandcamp, Google Maps, Outlook, Instagram, LinkedIn,
Netflix, Spotify, Figma, Discord, Slack); 1,157 scripts, 117 MB, all
but 3 parsed with acorn; per page: does any of its scripts contain a
construct. Static presence, not execution (a library carries a branch
it never takes); property names are by name (`.then`, `.remove` may be
a page's own). Bot walls kept out StackOverflow, NYT, npm, Reuters,
AP, eBay, Etsy, Medium and Amazon; lazily loaded chunks aren't in it
(Wikipedia's 75 KB is only its loader's startup).

*Bytes*: documents 42 MB (53% first party, 38% third, 10% inline),
apps 75 MB (57 / 39 / 5). Per page from 3 KB (archlinux.org) and 5 KB
(HN) to 10 MB (Wired) and 16 MB (Discord).

*Without JS*: 29 of 32 documents have their text in the HTML (GitLab's
project page, OSM's map and old Reddit's -- a block page on the second
fetch -- don't); 10 of 14 apps are empty shells (under ~100 words:
YouTube 40, Twitch 1, Instagram 1, Discord 1, Spotify 4, Maps 2).

*Syntax*, % of pages (documents / apps): `function` 100, `var` 95,
`this` 95, `typeof` 95, regex literals 95, `try` 93, comma 89, `for
in` 89, **arrow 86**, `let` 86, template literals 84, `switch` 84,
`for of` 84, destructuring 82 (81/85), `const` 80, spread 80,
`instanceof` 80, **async/await 78** (71/92), default params 73,
getters/setters 73, rest 73, method shorthand 71, **class 71** (68/78),
`?.` 69, computed keys 67, `extends`/`super` 63, `??` 60, labels 56,
**generators 41**, class fields 39, `**` 34, tagged templates 32,
logical assignment 32, `import`/`export` 19, regex `/u` 19, `import()`
15, regex named groups / `\p{}` 15, async generators / `for await` 10,
regex lookbehind 10, static blocks 8, BigInt literals 6, `import.meta`
4. **Never, in 117 MB**: `with`, `debugger`, regex `/d` and `/v`.
`eval(...)` called directly on 19% of pages, `new Function` on 47%
(mostly core-js's `Function('return this')()` to find the global).

*APIs*, % of pages (the full tables are reproducible, below):

- DOM read: `parentNode` 97, `getAttribute` 93, `querySelector` 89,
  `getElementById` 89, `querySelectorAll` 86, `textContent` 84,
  `getElementsByTagName` 84, `children` 82, `nodeType` 80, `contains`
  80, `firstChild` 78, `dataset` 73, `closest` 73, `matches` 73,
  `getElementsByClassName` 56, XPath `evaluate` 28.
- DOM write: `createElement` 95, `style` 91, `appendChild` 91,
  `setAttribute` 89, `insertBefore` 86, `innerHTML` 86, `className` 84,
  `classList` 82, `removeChild` 82, `createTextNode` 82,
  `removeAttribute` 76, `append` 71, `cloneNode` 67, `document.write`
  65 (static; 12% run it), `createElementNS` 50, `outerHTML` 43,
  `insertAdjacentHTML` 28, `attachShadow` 21.
- Events: `addEventListener` 93, `preventDefault` 84,
  `removeEventListener` 84, `dispatchEvent` 76, `stopPropagation` 71,
  `CustomEvent` 67, `keyCode` 60, pointer / touch 39-41.
- Layout reads: `focus` 78, `getBoundingClientRect` 78,
  `requestAnimationFrame` 78, `getComputedStyle` 73, `offsetWidth` 71,
  `matchMedia` 69, `scrollTo` 67, `scrollTop` 65, `scrollIntoView` 60.
- Network: `URL` 89, **`fetch` 84, `XMLHttpRequest` 76**,
  `URLSearchParams` 69, `FormData` 58, `AbortController` 50,
  `sendBeacon` 43, WebSocket 17, EventSource 13.
- State: `location` 95, `cookie` 80, `localStorage` 78,
  `sessionStorage` 63, `history.replaceState` 65 / `pushState` 58,
  `postMessage` 67, IndexedDB 28, service workers 26.
- Timers: `setTimeout` 91, `setInterval` 76, `requestIdleCallback` 52,
  `queueMicrotask` 41.
- Observers: IntersectionObserver 65, MutationObserver 65,
  ResizeObserver 54, `customElements` 28.
- Language library: `Promise` 82, Map 82 / Set 84, WeakMap 69,
  `Symbol` 80, `Object.defineProperty` 73, `Reflect` 56, **`Proxy` 47
  (34 / 78)**, WeakRef 26 (12 / 57), FinalizationRegistry 21,
  `structuredClone` 21; arrays: `push` 93, `map` 89, `filter` 89,
  `forEach` 86, `includes` 89, `reduce` 80, `find` 78, `flat` 52;
  `JSON` 91, `Intl` 58 (40 / 100), `TextEncoder` 60, typed arrays 69,
  WebAssembly 23 (12 / 50), Workers 32 (18 / 64).

The same caveat as the CSS numbers, stronger: "present" is not "needed
for the page". Every bundle carries core-js, a framework and two
analytics libraries, so nearly everything is on 70-90% of pages.

**The light documents** say more. The 12 documents shipping under
200 KB of script (Wikipedia, ArchWiki, MDN, LWN, HN, Python docs,
go.dev, web.dev, WordPress news, docs.rs, rust-lang, archlinux.org),
their own and inline scripts only: 61 files, 588 KB, of which jQuery
(go.dev) and MediaWiki's loader are most. What they are: Python docs'
`copybutton.js`, `themetoggle.js`, `menu.js`, `sidebar.js`,
`search-focus.js`, `switchers.js` (version/language pickers); HN's
`hn.js` (5 KB of ES3: votes by `new XMLHttpRequest` and `innerHTML`,
comment folding by `className`); archlinux.org's package search
suggestions (4 KB: `fetch().then(r => r.json())`,
`createElement`/`appendChild`, a `keydown` handler); docs.rs's theme
and menus; WordPress's navigation block and emoji check; web.dev and
LWN only an analytics / ad loader. Their syntax by files using it:
function 46, arrow 34, const 31, let 24, var 22, template literals 20,
`for of` 18, `?.` 12, spread / destructuring 9, async/await 7, class 5;
no generators, Proxy, WeakRef, BigInt, workers. APIs, most used first:
`addEventListener`, `forEach`, `querySelector(All)`, `createElement`,
`push`, `split`, `location.href`, `parentNode`, `style`,
`setAttribute`, `remove`, `appendChild`, `setTimeout`, `classList`,
`preventDefault`, `getElementById`, `getAttribute`, `className`,
`innerHTML`, `contains`, `dataset`, `textContent`, `fetch`, JSON,
`localStorage` (6 files), `getBoundingClientRect` (7). **That's the
user's guess, word for word: DOM manipulation and XHR/fetch on top.**

## How much is sugar

Three layers, the way Babel and core-js already split them (Babel
lowers syntax, core-js polyfills library, neither touches the host):

1. **The core an engine has to implement natively.** Values (double,
   UTF-16 string, boolean, null/undefined, object, function, symbol,
   bigint); objects with prototypes and property attributes
   (`defineProperty`, getters/setters: 73% of pages -- no way around
   them); closures and lexical scope; `this` binding; exceptions;
   sloppy *and* strict mode (93 / 81% of page loads run each); a regex
   engine (95% of pages; lookbehind on 10%, `\p{}` 15%: not lowerable);
   the job queue (promise reactions run as microtasks: the one piece
   of async that is semantics, not syntax); GC. Plus what only an
   engine can do: **Proxy** (47%; Vue 3, MobX, Immer -- unpolyfillable),
   WeakMap / WeakRef / FinalizationRegistry (a polyfilled WeakMap
   leaks or hides a property on the key), BigInt (6% literals, 34% the
   name; JSBI exists but needs the code written for it), typed arrays
   (69%, real memory).
2. **Syntax sugar -- a front end lowers it to the core** (what Babel's
   preset-env does to 67% of pages already): arrow functions (a
   function plus a captured `this`), `let`/`const` (`var` plus renaming
   and an IIFE per loop iteration; the TDZ lost), classes (constructor
   + prototype; fields into the constructor; `#private` into WeakMaps),
   template literals (concatenation), destructuring / spread / rest /
   default params, shorthand and computed keys, `?.` / `??` / logical
   assignment / `**`, `for of` (the iterator protocol, or an index loop
   in loose mode), tagged templates (a call with a frozen array),
   modules (bundlers already remove them: 19% of pages have any
   `import`/`export`, 4% `<script type=module>`). **Generators and
   async/await** too, but expensively: regenerator turns each into a
   state machine over a runtime (~25 KB), async = generator + promise.
   Regex flags `s`, `u`, named groups lower (regexpu); lookbehind and
   `/y` don't.
3. **Library sugar -- written in JS over the core** (core-js, on 41% of
   pages *as code*): every Array/String/Object method (`map`, `filter`,
   `reduce`, `find`, `includes`, `flat`, `padStart`, `replaceAll`,
   `Object.assign/entries/fromEntries`, `Array.from`), Map and Set
   (over arrays, O(n), or with hidden ids), **Promise** (in JS given a
   microtask hook: old polyfills used `setTimeout` or a
   MutationObserver), JSON (json2.js), URL / URLSearchParams,
   TextEncoder (UTF-8 in JS), `structuredClone` (most of it),
   Intl (FormatJS: possible, but the locale data is megabytes).
   **`fetch()` over XHR**: GitHub's whatwg-fetch polyfill is ~600 lines
   over `XMLHttpRequest` (no streaming bodies -- Chrome counts those on
   29% of loads, mostly the framework's own). jQuery's `$.ajax`,
   `$(sel)`, `.on()` are the same kind of sugar over XHR,
   `querySelectorAll` and `addEventListener`.

And the host APIs aren't JavaScript at all: the DOM, events, timers,
layout reads, storage, network, observers are C (WebIDL) in every
engine. That layer is the cost, as notes/ts-engine.md found from the
other side.

**What sugar buys an implementation, then**: little on the engine side.
Lowering needs a parser for the *whole* modern grammar (79% of bytes
use ES2015+ syntax; only 4 of 46 pages are ES5 throughout) and a
transform pass; Babel is JavaScript, so it can't bootstrap a small
engine, and a C lowering pass is a big piece of a compiler. The
engines that exist already carry all of it: **QuickJS** (and
quickjs-ng) is full ES2023+ in one C file plus libregexp/libunicode,
no JIT, an interrupt hook (sizes from memory: a few hundred KB of
code, a runtime in ~1 MB) -- the engine Chawan uses and ts-engine's s2
picks; **Duktape** and **MuJS** are ES5(.1) and would need that
missing front end. What sugar *does* buy is on the host side: a
handful of real primitives carry many APIs (below).

## The host subset, sorted the way web-subset sorted CSS

What a terminal can do with each API family:

- **Has to exist** (the enhancement scripts above die on the first
  missing one, since a `TypeError` aborts the whole script): the
  tree (`document`, `getElementById`, `querySelector(All)`,
  `parentNode`/`children`/siblings, `createElement`/`createTextNode`,
  `appendChild`/`insertBefore`/`removeChild`/`remove`/`append`,
  `cloneNode`, `get/set/removeAttribute`, `dataset`, `textContent`,
  `innerHTML` read and write (needs our HTML parser for fragments),
  `className`/`classList`, `style` (+ `setProperty`, `cssText`)),
  events (`addEventListener` & co., `preventDefault`,
  `stopPropagation`, `CustomEvent`, `DOMContentLoaded`/`load`,
  click/key/input/change/submit), timers (`setTimeout`, `setInterval`,
  `requestAnimationFrame` as a timer, `queueMicrotask`), `location`,
  `history.push/replaceState`, `JSON`, `console`.
- **Cheap, answered from what we have**: `localStorage` /
  `sessionStorage` (a per-origin file / memory), `document.cookie` (the
  cookie jar 90s-browser step 3 plans anyway), `matchMedia` (our
  `@media` evaluator, notes/ts-engine.md says it's internal today),
  `getComputedStyle` (the kept styles of ts-engine's s0; only honoured
  properties), `navigator.userAgent`/`language`, `innerWidth`
  (cols x 8 px, the same lie `@media` gets), `crypto.getRandomValues`,
  `TextEncoder`, `URL`/`URLSearchParams` (could even be JS).
- **The network, one primitive**: XHR and fetch both onto
  `src/web/fetch.c` (async already; same-origin, the cache, plugins/net
  keep-alive). Implement one in C, the other as a polyfill over it --
  fetch over XHR as whatwg-fetch does, or the reverse. `FormData`,
  `sendBeacon` (= a dropped POST: analytics).
- **Layout reads, approximated in cells**: `getBoundingClientRect`,
  `offset*`/`client*`/`scroll*`, `scrollIntoView`, `focus` -- answerable
  once the view maps a node to its cells (ts-engine: node -> lines
  exists, columns after w2's boxes), in px = cells x 8/16. Scripts use
  them for menus and sticky headers; a wrong answer misplaces a
  dropdown, it doesn't break the page.
- **Observers, cheap lies**: IntersectionObserver (65%; lazy images and
  "load more"): report everything as visible right away -- lazy
  content loads at once, which is what a text browser wants.
  ResizeObserver: one callback at start and on terminal resize.
  MutationObserver (65%): real records from the mutable tree's edit
  log -- the one observer that's genuine work.
- **Not offered, so feature tests fail soft**: canvas, WebGL (mostly
  fingerprinting), WebAudio, MediaSource, WebRTC, workers, service
  workers, WebAssembly, IndexedDB (or an in-memory one), WebSocket
  (later, if a feed wants it), shadow DOM / custom elements (7.8%:
  needs `attachShadow` + `customElements.define` + a slot model;
  later), `document.write` after load. Scripts check `if
  ('IntersectionObserver' in window)` or `try` -- that's how the web
  survives old browsers, and it works for us too.

**Which scripts to run** matters more than how much JS: third-party
code is 38% of a document's bytes and almost all of it is analytics,
ads, consent banners and fingerprinting -- the things a terminal
browser is better off without (and the consent banners web-subset
couldn't remove are JavaScript's). A policy that fits: first-party and
inline scripts only, a byte cap per page (the light documents' scripts
are 3-200 KB; apps are 1-16 MB), known trackers never, per-site
override in ctui-web's settings. Under that policy the measured light
documents run with the host subset above and QuickJS; the apps stay
closed, as now.

## Prior art

- **Chawan** (Nim): QuickJS (its own fork) + its own DOM, the
  closest thing to this; scripting off by default, per-site opt-in.
  Its DOM is written to the subset above, not to WebIDL in full.
- **w3m / lynx**: no JS. **links2 / elinks**: elinks had SpiderMonkey
  (later QuickJS / MuJS builds) for `document.write` and simple
  forms; never really useful, removed and re-added over the years.
- **NetSurf**: Duktape + a generated DOM binding (nsgenbind from
  WebIDL); off by default, partial -- the IDL-driven layer ts-engine's
  notes want.
- **Ladybird** (LibJS): a full engine and DOM written from the specs;
  shows the size of "everything" (years, a team).
- **jsdom / happy-dom / linkedom** (Node): the DOM in JS over a JS
  engine, for tests. linkedom especially is small and fast and shows
  the DOM-without-layout subset is a few thousand lines.
- **Babel + core-js**: the proof of the sugar split, and how 67% of
  the web is shipped.

## A plan, if wanted (each step stands on its own; after ts-engine's s0-s1)

- **j0. Run nothing, show better** (no engine): `<noscript>` shown
  (done, w0); a page's "needs JS" state said in the status line
  (empty body + big scripts = an app); hydrated pages' data islands
  (`__NEXT_DATA__`, `application/ld+json`) read for title/author when
  the HTML is thin. Scheduled beside web v2's set 2 (PLAN.md, session
  143). **Built** (session 144, reader.c): an app is fewer than 20
  letters of its own, no frames or pictures, and a script; it's shown as
  its metas' and ld+json islands' name / author / line plus a note, and
  ctui-web's status bar says it needs JavaScript. `__NEXT_DATA__` not
  read (per-site shapes).
- **j1. The host subset in C** (ts-engine's s0 -- live tree, events --
  plus s1's binding layer, with the WebIDL names as the second façade
  that note foresaw): the "has to exist" and "cheap" groups, XHR onto
  fetch.c, timers off ctui's loop, observers as described.
- **j2, the SCP frames' part built** (session 145; scp-wiki.md v2c):
  quickjs-ng as `plugins/qjs.so`, the host subset in `prelude.js` (tree
  and writes, classList / style / dataset, events with on...=, timers,
  session localStorage, alert / confirm / prompt, window.open), a
  second per run (the interrupt hook), errors and console into F12.
  Not yet: linked scripts (`src=`), XHR / fetch, observers, `location`
  as a real object, events with capture or non-bubbling ones.
- **j2. QuickJS behind it** (= ts-engine's s2, `plugins/qjs.so`), the
  policy above, a CPU budget per script (the interrupt hook), errors
  into the dev console (F12) that session 128 built. Test corpus: the
  light documents measured here (HN votes, Python's copy button and
  theme toggle, archlinux.org's package suggestions, docs.rs's menus,
  Wikipedia's ToC / collapsibles once its modules load). A narrower,
  safer first corpus: the SCP wiki's `[[html]]` frames
  (notes/scp-wiki.md: 22 small scripts, no network, a smaller host
  subset than j1, and Wikidot's own widgets done in C with no engine).
- **j3. Libraries' shims**: whatever jQuery and MediaWiki's loader need
  beyond j1 (they are most of the light documents' bytes).
- **Not planned**: apps (they need media, workers, canvas, WebAssembly
  and megabytes of framework); own-engine work is ts-engine's s3, a
  closed world, not the web.

## Decided (the user, session 137)

- **Syntax: modern ES from the start**, no lowering front end and no
  ES5-only engine -- it's parser work and buys compatibility outright.
- The rest are contained parts (regex, DOM, HTTP, timers, storage, ...),
  much of it plumbing onto what the browser already has (fetch.c, the
  cascade and `@media`, the view's node -> lines, the cookie jar).

## Open

- [x] Run JS at all in ctui-web (the web-subset decision was no), and
      if so the default: off with per-site opt-in (Chawan's) or the
      first-party policy on: **yes, asked every time for now**; in
      principle everywhere, scoped to the SCP wiki's `[[html]]` frames
      first (the user, session 145).
- [ ] One network primitive: XHR in C + fetch as JS, or the reverse.
- [x] Storage: persist `localStorage` per origin or keep it per session
      (privacy; the cookie jar has the same question, 90s step 3): **per
      session for now** (the user, session 145).
- [ ] The tracker list: a shipped list, or "third party = off" alone.

Measurement recipe (scratchpad, not kept as a tool; say if wanted):
fetch each page with a Firefox UA, take its `<script>`s (skipping
JSON / template types), fetch the `src`s, parse each with acorn
(ecmaVersion latest, script then module), walk the AST counting node
types, member names, call and `new` names; per page "any script has
it". `npm i acorn acorn-walk`, ~150 lines of JS + Python.

Sources: chromestatus.com `/data/featurepopularity` (2026-10-01);
almanac.httparchive.org 2024 JavaScript chapter (and 2022 for
comparisons); this session's scan of 46 pages (2026-10-03).
