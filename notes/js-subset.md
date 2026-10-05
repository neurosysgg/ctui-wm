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

## j1 on ordinary pages: the plan (session 149)

Where it starts: quickjs-ng in `plugins/qjs.so`, the host table
(plugin.h's script slot, src/webview/scripts.c), the DOM in
`plugins/qjs/prelude.js` -- already most of the "has to exist" group
(tree, writes, `insertAdjacentHTML`, `outerHTML`, classList / style /
dataset, events with `stopImmediatePropagation`, timers, rAF,
`queueMicrotask`, session storage), run only in the SCP wiki's
`[[html]]` frames, asked every time (web v2 set 4).

**The corpus, measured this session** (each page's own scripts, their
member names against prelude.js): HN `hn.js` (5 KB), Python docs (11
files, 34 KB + an inline one), archlinux.org `homepage.js` (4 KB),
docs.rs `menu.js` / `index.js` (17 KB; rustdoc's own `main.js` and
`storage.js` too, 50 KB). What they call that we don't have:
- the network: `new XMLHttpRequest` + `send` (HN's votes, collapse),
  `fetch(...).then(r => r.json())` (HN's hide, archlinux's
  suggestions);
- `URL` / `URLSearchParams` (HN's click handler, Python's inline
  script: `new URL(el.href, location)` -- there's no `URL` at all yet,
  so HN's one listener throws on every click);
- events' fields: `altKey` / `ctrlKey` / `shiftKey` / `metaKey` /
  `keyCode` / `charCode` (Python's search keys, archlinux's arrows),
  `button` / `clientX` (rustdoc);
- `history.pushState` / `replaceState` (Sphinx's highlight, docs.rs's
  menus, rustdoc);
- `navigator.clipboard.writeText` and `document.execCommand("copy")`
  (Python's copy button, docs.rs's);
- `<select>`'s `options` / `selectedIndex` (Python's version and
  language pickers), `isContentEditable`, `getClientRects`;
- Sphinx's search highlight (`createRange`, `createElementNS`,
  `getBBox`: only on a search result, left out);
- rustdoc's `storage.js` defines custom elements without a feature
  test (`customElements.define`, `attachShadow`): it throws at its end,
  after the theme it's for -- fine; shadow DOM stays out.

**The user's calls (session 149)**:
- **Ordinary pages: asked once per site.** The first page on a site
  with scripts asks; the answer is remembered. Only inline and the
  site's own linked scripts run; another site's are refused and listed
  in F12 (that's the tracker list: no shipped list, "third party = off"
  alone). A byte cap per page keeps the apps closed.
- **The network: one raw primitive in C** -- a request with a callback
  onto fetch.c -- and both `XMLHttpRequest` and `fetch()` written in
  prelude.js over it.
- **Requests: same site only** (the page's registrable domain, the
  cookie jar's notion of a site); anything else refused and logged, no
  CORS machinery yet.
- **The corpus first: the light pages without libraries** (HN, Python
  docs, archlinux.org, docs.rs's menus); j3 (jQuery, then Wikipedia's
  and ArchWiki's MediaWiki loader) after.

**Built (session 149, HISTORY.md): j1a, j1b and j1c**, as below with
these differences: a sheet that comes late restyles a scripted page's
kept tree instead of the scripts waiting for the sheets; a page shown
as "an app" isn't asked about; `ctui-web dump --scripts URL` checks a
page headless. The corpus' results: HN, Python docs, archlinux.org and
docs.rs run without an error.

**j1's rest built (session 150, HISTORY.md): j1 is done.** `[tabindex]`
stops (0 or more, nothing focusable inside), `popstate` (the browser's
Back goes through the pushed entries first; host `history`), a POST
`form.submit()` (host `post`: staged as the user's form, asked about
the same way, own site only), a synchronous XHR that really blocks
(host `wait` over `ctui_wm_fetch_wait()`; 10 s at most, outside the
1 s budget: the user said "capped at the budget", but a server's reply
doesn't fit in a second), replies' headers (the engine's `reply` op,
Set-Cookie left out), multipart FormData with text `Blob` / `File`.
And the user's call on same-site analytics (session 150): **a filter
list as uBlock Origin has, a built-in default and the user's own**
(src/web/filter.c: the network rules' subset; scripts and their
requests now, pictures / sheets / element hiding are privacy-v1's,
PLAN.md).

**Steps** (each stands alone, tests + SAN + lint + fuzz like the rest):

- **j1a. Scripts on ordinary pages** (the policy, no new API):
  - a decisions file beside the cookie jar's, `scripts` in
    $XDG_STATE_HOME/ctui-web/: lines `allow SITE` / `never SITE`
    (# comments, the user may edit it), site = cookies.h's heuristic;
  - the ask, once per site: *Always* (written), *This time* (until the
    app quits), *Never* (written), *Not now* (asked again next time);
    the SCP frames keep their every-time question (a block is the
    author's, not the site's);
  - which scripts: inline ones and linked ones on the page's own site
    (its other hosts: `static.example.org` for `example.org`); the rest
    refused and logged; a cap on a page's linked bytes (512 KB, the
    light documents are 3-200 KB) -- past it the rest is refused and the
    page said to be an app;
  - `defer` (run after parsing, in order) and `async` (when it comes,
    held behind nothing) honoured -- docs.rs and archlinux use them;
  - run once the page's sheets are in, so a re-parse doesn't run a
    page's scripts twice (today a frame's start over when a sheet
    comes: harmless in a frame, a double POST on a page that sends on
    load); what still re-parses (reader mode toggled) starts them over
    and says so;
  - ctui-web's settings: `scripts ask|off` (off: never asked, nothing
    runs), the status bar saying "scripts: N run, M refused".
- **j1b. The network** (corpus: HN's votes / hide / collapse,
  archlinux's suggestions):
  - plugin.h's script host gets a `request` slot (appended): method,
    URL, headers, body, a cookie; its answer through the engine's
    `__netDone(cookie, status, type, body, url)` the way timers fire;
    scripts.c sends it through the page's fetcher with `fetch_as()` and
    the page's site as party (so a signed-in site's cookies go, and its
    replies' come back by the jar's rules), never cached;
  - the same-site check in C (refused: a network error in JS and a line
    in F12), a few in flight per page, cancelled with the page;
  - prelude.js: `XMLHttpRequest` (open / send / readyState /
    onreadystatechange / onload / responseText / response as json /
    status / `setRequestHeader`), `fetch` with `Response` (`ok`,
    `status`, `text()`, `json()`, `headers.get` of Content-Type) and
    `Headers`, `FormData` from a form, `URL` / `URLSearchParams` (in
    JS), `navigator.sendBeacon` = dropped (analytics);
  - `document.cookie` onto the jar: that site's, without HttpOnly ones
    (the jar learns the flag), written ones by the same rules as a
    reply's.
- **j1c. The DOM's gaps** (corpus: Python docs, docs.rs's menus):
  events' fields (modifiers, `keyCode` / `which`, `button`, positions
  in cells x 8/16), capture and the non-bubbling ones (the host's
  "everything bubbles" goes), `history.pushState` / `replaceState`
  (the address shown changes, nothing loads; `popstate` on Back),
  `location` as a real object (`assign` / `replace` / `reload`),
  `navigator.clipboard.writeText` + `execCommand("copy")` onto ctui's
  clipboard (only inside a user's click, as browsers), `<select>`'s
  options, `isContentEditable`, `getClientRects`, `[tabindex]` Tab
  stops, the observers as the host-subset section says
  (MutationObserver from the edit log, Intersection = all visible,
  Resize = start + terminal resize), `matchMedia` /
  `getComputedStyle` answered from the cascade.
- **j3**: below.

## j3: libraries (the plan, session 151)

**Measured this session.** jQuery 3.7.1 on a local page of 24 probes
(selectors, css, classes, events, delegation, ready, ajax, Deferred,
show / hide, serialize, width / offset, parseHTML, wrap): it stops at
load on `document.implementation.createHTMLDocument`; past that 18 of 24
pass. The rest: `parseHTML` (that same document), `.append("<li>")` and
`.wrap()` (appending into a fragment: "can't put it there"),
`.width()` / `.offset()` (`ownerDocument.defaultView`, `pageYOffset`),
`.serialize()` (`form.elements`), `:hidden` (`offsetWidth` is always 0,
`getClientRects()` always one box), a JSON reply that comes empty.
**MediaWiki** (Wikipedia, ArchWiki): its startup module runs, then
nothing -- `mw.loader` puts `<script src=load.php?modules=...>` into
`<head>` and waits for its `onload` (and `<style>` / `<link>` for the
modules' CSS, `script.text` for globalEval); a script a script inserts
isn't run today. Its `isCompatible()` wants `querySelector`,
`localStorage`, regex `dotAll`, `Object.fromEntries`, async generators
(all there). The sizes: an English Wikipedia article's modules come to
83, ~970 KB (jQuery 140 KB, of which ~250 KB Wikimedia's analytics,
tests and banners: wikimediaEvents, eventLogging, centralNotice,
testKitchen, navigationTiming, checkUser.clientHints) plus the 70 KB
startup; ArchWiki's 34, roughly 0.4-0.5 MB. And most jQuery sites load
it from a CDN: refused by "third party off".

**The user's calls (session 151):**
- **CDN libraries: a known-library list.** Well-known libraries at the
  big CDNs (code.jquery.com, cdnjs, ajax.googleapis.com, jsdelivr,
  unpkg) are let through though another site's: fetched without
  cookies or a Referer (we send neither to another site already),
  cached, and checked against the page's `integrity=` hash when it
  gives one (a script whose hash differs isn't run, as browsers do).
- **The cap: 2 MB**, one for all of a page's scripts, inserted ones
  included (Wikipedia and ArchWiki fit, the 5-16 MB apps stay out).
- **MediaWiki's analytics modules run**; their requests go where they
  go: intake-analytics.wikimedia.org (another site: refused),
  sendBeacon (dropped); a same-site `/beacon/` added to the built-in
  filter list. Nothing site-specific in the loader.

**Steps:**
- **j3a. Scripts that scripts insert.** A `<script>` made with
  `createElement` and put into the document runs: with `src`, through
  the host's new `load` slot (judged as a linked one -- own site, the
  known libraries, the filter list, `integrity`, the cap --, fetched,
  run with it as `currentScript`, then `load` / `error` on the element),
  without, its text at once. One from `innerHTML` never runs (the
  standard's "already started"; jQuery runs those itself). `<style>` /
  `<link rel=stylesheet>` a script inserts styles the page. The known
  libraries' list and SRI (SHA-256/384/512, src/base/sha2.c).
- **j3b. jQuery's gaps** (corpus: the 24 probes, as a test page in
  tests/): `document.implementation.createHTMLDocument` (a detached
  document of our tree's), fragments that hold children of their own,
  `defaultView` / `pageXOffset` / `scrollX`, `form.elements`,
  `offsetWidth` / `offsetHeight` / `getClientRects()` answered from the
  cascade (`display: none` -> 0, nothing), the empty JSON reply.
- **j3c. MediaWiki's loader** (corpus: a Wikipedia article and an
  ArchWiki one, `ctui-web dump --scripts`): whatever its modules still
  need, the result checked by what changes on screen -- collapsed
  navboxes and tables (`jquery.makeCollapsible`), the ToC's folds,
  Vector's menus.

**Built (session 151, HISTORY.md): j3a-j3c.** As planned, and what the
corpus found on the way: `:scope` in a script's `querySelectorAll` is
the element asked (jQuery's `find("> tbody > tr")` becomes `:scope >
tbody > tr`: MediaWiki's collapsing found nothing to hide before);
`compareDocumentPosition` (jQuery's `uniqueSort`); `insertAdjacentElement`
(Vector); `performance` / `PerformanceObserver` (centralNotice);
`navigator.platform` (jquery.client); attributes as Attr objects
(Bootstrap's sanitizer); a `<style>`'s `sheet.insertRule()` (anchor.js);
`document.head` made when the page wrote none; `textContent` /
`innerHTML` set keep the old children alive (jQuery's fragments); a j1
bug -- every XMLHttpRequest's `onload` was one shared handler (the
prototype's `__on`), so two requests' callbacks crossed; a button whose
sheet draws its own edges (`::before` / `::after`: MediaWiki's
"[hide]") gets none of ours. Results: Wikipedia (10 scripts, 83
modules, the engine ~1.8 MB) and ArchWiki run clean, navboxes collapse
(the Linux article 1929 -> 1597 lines); getbootstrap.com's docs run
jQuery from jsDelivr after its sha384 check; HN, Python docs,
archlinux.org, docs.rs as before. Left: Vector's own warning
(`vector-toc-unpinned-container`, absent from the page: a browser says
the same).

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
- [x] One network primitive: XHR in C + fetch as JS, or the reverse:
      **neither -- one raw request primitive in C, both in JS** (the
      user, session 149); same site only.
- [x] Storage: persist `localStorage` per origin or keep it per session
      (privacy; the cookie jar has the same question, 90s step 3): **per
      session for now** (the user, session 145).
- [x] The tracker list: a shipped list, or "third party = off" alone:
      **third party off alone** (the user, session 149: only inline
      and the site's own scripts run, asked once per site); **plus a
      filter list for a site's own analytics** (session 150: built-in
      default + the user's, uBlock Origin's syntax).

Measurement recipe (scratchpad, not kept as a tool; say if wanted):
fetch each page with a Firefox UA, take its `<script>`s (skipping
JSON / template types), fetch the `src`s, parse each with acorn
(ecmaVersion latest, script then module), walk the AST counting node
types, member names, call and `new` names; per page "any script has
it". `npm i acorn acorn-walk`, ~150 lines of JS + Python.

Sources: chromestatus.com `/data/featurepopularity` (2026-10-01);
almanac.httparchive.org 2024 JavaScript chapter (and 2022 for
comparisons); this session's scan of 46 pages (2026-10-03).
