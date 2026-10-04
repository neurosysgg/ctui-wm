# The SCP wiki in ctui-web: layout, Wikidot's widgets, the authors' JavaScript

Study, 2026-10-03, nothing built. The user reads the SCP wiki
(scp-wiki.wikidot.com) in ctui-web and found it a good reader, with two
problems: the sidebar sits above the entry, and some entries use
JavaScript. This note covers both. The JavaScript part reads as a
narrow case of notes/js-subset.md (which picks the light documents as
j2's corpus) and asks what a "web v2" aimed at this wiki would need.

Short version: **the layout is two small fixes, and most of what the
wiki does in the browser needs no JavaScript engine at all.** The wiki
has three layers of script:

1. **Wikidot's own scripts** (`WIKIDOT.combined.js`, YUI): collapsible
   blocks on 42% of entries, tab views on 7%. A built-in rule for these
   two widgets would cover them, the way `<details>` already works.
2. **Authors' `[[html]]` blocks**: 3 of 198 random entries, 25 of the
   71 pages tagged `interactive`. Each one is its own document in an
   iframe with no network access. Two thirds of them have no script or
   0.1-15 KB of it
   over ~40 DOM calls plus `alert`/`prompt`, which is a strict subset of
   js-subset's j1.
3. **Games and apps**: 100-600 KB of script, canvas and WebAudio, or
   hosted on github.io / itch.io. These stay closed, the same as the
   apps in js-subset.

The measured numbers and the steps are below.

## What was measured

Scratchpad, this session (not kept as a tool; the recipe is at the
end):

- **198 random entries**: 22 picked from each of the series I-IX index
  pages.
- **All 71 pages tagged `interactive`**
  (`system:page-tags/tag/interactive`), plus their 34 `[[html]]` frames
  (`/PAGE/html/HASH`, served by the wiki itself) and the 3 scripts
  those frames load from `local--files`.
- **The scripts**: parsed with acorn and walked for syntax and names,
  as in js-subset.md.

## 1. The sidebar above the entry

**The cause.** The HTML has `#side-bar` before `#main-content`. The
theme (`cdn.scpwiki.com/theme/en/sigma/css/sigma.min.css`) moves it
out of the way in two different ways, depending on the viewport width:

- **Over 767px** (96+ columns at 8 px per cell): `#side-bar
  {position:absolute; top:.5rem; left:1.5rem; width:13.75rem}`. The
  article leaves a gap for it: `#main-content {margin: 0 1.5rem 0
  17rem}`.
- **767px or less**: `#side-bar {position:fixed; left:-25rem;
  width:15rem; ...}`, an off-screen drawer that the ≡ button opens
  through `#side-bar:target {left:0}`.

ctui-web lays absolute and fixed boxes out where they appear in the
source (web-subset.md, w3: "flowed in place"). Both layouts therefore
draw the sidebar as an ordinary block above the article. There is a
rule that hides boxes moved off-screen (`src/markup/cascade.c`, the
`left: -9999px` idiom), but it needs `left <= -500px`, and -25rem is
-400px.

**The fixes**, smallest first:

- **l1. An off-screen box is gone** (~15 lines in cascade.c, plus a
  test). A `fixed`/`absolute` box with `left + width <= 0` (or `top +
  height <= 0`), when the width is known, is hidden. The -500px rule
  stays as the fallback. This fixes every slide-in drawer menu, not
  only this one. The ≡ button then does nothing, because `:target` is
  `PC_NEVER` (`select.c`) until step t1 below.
- **l2. An absolute box in a reserved gap is laid out as a float**
  (~50-80 lines in layout_box.c, plus tests). The box must have a
  `left` and a real width, and the next in-flow sibling's
  `margin-left` must cover it (`left + width <= margin-left`). Such a
  box is laid out as `float:left`, moved over by its `left`. The same
  holds for `right`. The gap check keeps dropdowns, badges and
  tooltips out of this. Floats exist since session 131, and the
  article lays out exactly as now because its own margin keeps it
  clear of the float. The result is the sidebar beside the entry, as
  in a browser.
- **Both done** (session 144, `src/markup/cascade.c`: l1 by `left` /
  `right` / `top` with the box's size, l2 as `asides()` after the
  cascade). At 140 columns SCP-173's sidebar sits beside the entry; at
  80 it's gone.
- **Not needed for this**: real out-of-flow positioning (out of flow,
  placed against the containing block, drawn on top). That is w3's
  real version, a session or two of work.

**A second bug**: reader mode picks the wrong part of the page.
`ctui-web dump https://scp-wiki.wikidot.com/scp-173` (reader, the
default) prints only Wikidot's hidden page-tools help ("Click here to
edit contents of this page.", ..., "Wikidot.com Privacy Policy."). The
article never appears. The reader's choice of block needs to rank
`#page-content` (lots of text, `<p>`s) above a `display:none` list of
help strings.

The likely cause (session 143, read from the code, not yet checked on
the page): `src/markup/reader.c` doesn't use the DOM or the cascade.
It scans the raw source with markup.c's tag reader into a flat element
list of its own, and "hidden" there is only the `hidden` and
`aria-hidden` attributes (`markup.c`, `t->hidden`). Wikidot's help
block is hidden by `style="display:none"`, so the reader keeps and
scores it. The narrow fix: an inline `display:none` counts as hidden.
The real one (PLAN.md "Web v2", set 0): the reader on the DOM, with the
cascade's `display` to go by.

Checked later in session 143: the help block is `<div
id="page-options-bottom-tips" style="display: none;">`, as guessed. With
the narrow fix in, the help strings go, and the reader picks the next
wrong block: the theme's "failed to load" notice (the
`ios-cache-issue-notification` text), which only the linked
sigma.min.css hides. So the narrow fix is not enough on this wiki: the
choice has to see the cascade. **Fixed** (session 143): the reader works
on the page's tree with its cascade; SCP-173 in reader mode is the
entry.

## 2. Wikidot's own widgets: no engine needed

In the 198 random entries, inside `#page-content` and excluding the
boilerplate ones (the licensing box, the theme's "failed to load"
notice):

| what | entries | how it works |
|---|---|---|
| collapsible blocks | 84 (42%) | `.collapsible-block` > `-folded` (a link) + `-unfolded` (`style="display:none"`, the content); Wikidot's JS swaps them |
| footnotes | 119 (60%) | `footnoteref` links to anchors; hover previews by JS |
| tab views | 14 (7%) | YUI `yui-navset`: `ul.yui-nav` + `div.yui-content` > one div per tab, all but the selected one hidden |
| `[[html]]` frames | 3 (1.5%) | see 3 |

**Collapsibles hide the story.** Their content is in the HTML, but
behind `display:none` until a script swaps the two halves. The labels
are "+ Conversation Log", "+ SCP-2099 Recovery Logs", "Open
Document-039", "+ Show Appended Images". On 4 in 10 entries, part of
the text cannot be reached without JavaScript. This was found from the
markup only. Check it with `ctui-web dump --all` on scp-1228 once the
binary is built again: the tree was in another session's hands this
session.

Footnotes already work as anchors, which is enough.

**The fix is one built-in rule per widget**, in C, next to
`<details>`/`<summary>` (`ctui_wm_markup_control_do()`, form.c):

- **k1. Collapsible**: activating `.collapsible-block-link` flips the
  block's state. Its folded/unfolded halves get their `display` from
  that state, not from the inline style. This is the same path
  `<details open>` takes (`ctui_wm_markup_state_set()` + restyle).
  About 60-100 lines plus a test page.
- **k2. Tab view**: activating a `ul.yui-nav` link selects that tab:
  the `selected` class on its `li`, and only the matching
  `div.yui-content` child shown. Reader mode could instead show every
  tab in turn under its name. About 80 lines.
- **When the rules apply**: only on Wikidot pages (the
  `WIKIDOT.combined.js` script or `wikidot.com` in the URL). The
  classes are Wikidot's own, so a site check keeps other pages
  unaffected.

**Built** (session 144, `src/markup/widgets.c`): k1 and k2 as a table
with one Wikidot row, matched by the markup's shape (so reader mode
keeps them, the tab view taken whole), and t1 (`:target`, restyled on a
`#` link only where a page's CSS uses it).

These rules are "site shims" in C: what js-subset's j3 calls library
shims, but with no engine behind them. They give most of what a
browser shows on this wiki.

## 3. The `interactive` pages: what they use

71 pages are tagged `interactive`, across SCPs, tales, proposals and
jokes. They do it in these ways (a page can do several):

| how | pages |
|---|---|
| `[[html]]` frames (author HTML + JS) | 25 |
| collapsibles (k1) | 20 |
| CSS `:hover` / `:focus` in the page's own CSS | 20 / 5 |
| an embed from elsewhere (github.io, neocities, itch.io, croquembouche.net) | 11 |
| tab views (k2) | 10 |
| CSS `:target` (CSS-only tabs: scp-7390 and scp-7439 have 42 tab panels each, site-69-ii) | 6 |
| none of these (choose-your-path links between pages, styling) | 16 |

So **about half of the "interactive" pages need no script**. They need
k1/k2, `:target`, and the `:hover` that ctui-web already assumes
(`ctui_wm_css_assume_hover()`).

- **t1. `:target`** matches the element whose id is the URL's
  fragment, and following an in-page link restyles the page. The
  fragment is known when the page loads, so matching is the easy part.
  The cost is the restyle when it changes: the pipeline runs once
  (ts-engine.md), so a link to `#x` reruns the cascade over the whole
  page. That is acceptable at wiki-page sizes; measure it. This step
  also makes the narrow layout's ≡ drawer work.

**The frames.** An `[[html]]` block is served by the wiki as its own
page (`/scp-4500/html/HASH`) and shown in an iframe. ctui-web already
draws iframes in boxes, and a click goes to the frame's own page
(session 141). Every frame loads Wikidot's `html-block-iframe.js`
(2.3 KB), which reports the frame's height to the parent page every
250 ms through a nested iframe. Our frames are sized by us, so that
script is skipped by name.

The 34 frames plus scp-8822's code frame, by size of script (a
frame's `local--files` scripts counted with it):

- **No script (5)**: static HTML (one is an `<audio>` element) that
  already shows today.
- **Tiny checks (8, 0.1-0.5 KB)**: "enter the password", "answer the
  question": scp-245 (2 frames), 7101, 8603, 8817, 9928, 3939, site-69.
  They use `getElementById(...).value`, a comparison, then
  `style.display`, `innerHTML` or `alert`. A few use `localStorage` and
  `setTimeout`.
- **Small documents (14, 1.7-15 KB)**: scp-4500's "Book I/II/..."
  questions (`querySelectorAll` + `classList.add/remove`), scp-4211's
  cognitohazard warnings (4 frames), scp-5000-j, scp-001-and-a-half-j,
  everyone-s-proposal (`prompt`/`alert`), scp-6017 and
  kompas-parapolityczny (quizzes), scp-even-number-j (a form), scp-8822
  (a check run on a timer), scp-9831 (a password), scp-5921 (jQuery
  1.11).
- **Games (8, 15-600 KB)**: actuallyclue-author-page (canvas +
  WebAudio), scp-2212 (jQuery, `localStorage`), rho9-support-assignment,
  somethings-weird-about-navaigate (audio), the-minions-day-at-the-scp
  (audio), departmentalizer (602 KB), the-last-oasis (161 KB),
  scp-7646 (108 KB).

**What the small ones use** (all 32 script units, counted by units
that use each name; the games inflate the tail):

- **Syntax**: `var` 14, arrow 10, template literals 9, `const` 9,
  `let` 7, destructuring 5, spread 3, `for of` 3, `?.` 3, async/await
  2. No classes, generators or modules. Mostly ES5 with a modern
  sprinkle, as js-subset found for the light documents.
- **DOM**: `getElementById` 16, `.value` 13, `innerHTML` 11, `style`
  8, `classList` 8, `addEventListener` 7, `createElement` /
  `appendChild` / `querySelector` 7, `querySelectorAll` 6,
  `textContent` 5, `getAttribute` / `setAttribute` 5 / 4, `className`
  5, `innerText` 4, `on*=` attributes on 15 frames (44 on one).
- **The rest**: `Math.random` / `floor` 11, `setTimeout` 7,
  `setInterval` 4, `alert` 6, `confirm` 2, `prompt` (in the tiny
  checks), `localStorage` 6, `Date` 5, `JSON` 3, `offsetWidth` 6 (most
  of them the `void el.offsetWidth` trick that restarts a CSS
  animation).
- **Never used**: `fetch`, `XMLHttpRequest`, cookies, workers, `Proxy`,
  observers. MutationObserver appears in 2 units, both games.
- **Games only**: `AudioContext` 3, `new Audio` 2, canvas `getContext` /
  `getImageData` 2, `requestAnimationFrame` 3,
  `getBoundingClientRect` 2, `clientX/Y` 3.

## How this fits notes/js-subset.md

The SCP frames are an even better first corpus for j2 than the light
documents picked there:

- **The policy question answers itself.** The host page's scripts are
  all Wikidot's, nitropay's ads and Google Analytics: replaced by k1/k2
  or never run. The authors' scripts sit in frames of their own, served
  by the wiki itself, with no network access and no third parties. So
  the rule is "run scripts in a Wikidot `[[html]]` frame, nothing on
  the host page". It is narrow, safe and easy to explain. js-subset's
  open question ("off with per-site opt-in, or first-party on") stays
  open for the rest of the web.
- **The host subset is smaller than j1.** No network (so the
  XHR-vs-fetch question can wait), no observers, no layout reads except
  the `offsetWidth` lie. Needed: the tree and its writes (`innerHTML`
  through our HTML parser), `classList` / `style` / `className`,
  events (`click`, `input`, `change`, `submit`, `on*` attributes),
  timers, `localStorage` per origin, and `alert` / `confirm` / `prompt`
  as ctui dialogs. Everything js-subset files under "has to exist", and
  `localStorage` from "cheap", but nothing else.
- **The C side is ts-engine.md's s0**: a DOM that can change, restyle
  after a change, and events beyond links. k1/k2 and t1 need the
  restyle and the element state too, so they are the first users of
  s0 without any engine. Built in that order, s0 is proven before
  QuickJS arrives.
- **The engine is unchanged**: QuickJS as `plugins/qjs.so` (j2 = s2),
  modern ES from the start (decided, session 137), the interrupt hook
  as a CPU budget, errors into the F12 console. jQuery (2 frames) is
  j3.
- **Out of reach, as in js-subset**: canvas, WebAudio, and the
  external embeds (an "open in the browser" link for those). Some games
  would partly run: scp-2212 is text plus jQuery and `localStorage`.

## A plan for web v2, if wanted

Each step stands on its own. Each one makes more of the wiki readable.

- **v2a. Layout + reader** (no new machinery): l1, l2, and the
  reader-mode choice bug. About a session.
- **v2b. Wikidot widgets + `:target`**: k1, k2, t1. This needs element
  state and a restyle after a change: the first piece of ts-engine's
  s0, already half there for `<details>` and checkboxes. About a
  session. After this, 42% of entries show text they hide today, and
  about half the `interactive` pages work.
- **v2c. Scripts in `[[html]]` frames**: the rest of s0 (tree writes,
  events), the SCP host subset above in C, QuickJS behind it (j2),
  `html-block-iframe.js` skipped, dialogs for `alert` / `confirm` /
  `prompt`. Test corpus: the 22 tiny and small frames listed in 3,
  which should all work. A few sessions; js-subset's j1 + j2, trimmed
  down.
- **Later or never**: jQuery (j3), audio (`new Audio` could go through
  the existing players), canvas (a picture we draw with kitty's
  graphics, as for images: a study of its own).
- **v2c's first piece built** (session 145; PLAN.md "Web v2", set 4):
  quickjs-ng as `plugins/qjs.so` (vendored, MIT + Unicode V3:
  docs/third-party.md), the page as scripts see it in JavaScript
  (`plugins/qjs/prelude.js`) over an engine-agnostic host table
  (plugin.h's script slot, `src/webview/scripts.c`), the blocks recognised
  by their document's address (`*.wdfiles.com/local--html/PAGE/HASH/HOST/`,
  where the wiki's `/PAGE/html/HASH` redirects), asked each time,
  dialogs modal through ctui's new `ctui_app_run_until()`. The 23 frames
  of the pages listed in 3 (fetched again, run headless with answered
  dialogs and every control clicked): 22 load with no error and answer
  their controls (SCP-245's password opens SCP-245-1-A as in a browser);
  SCP-5921 needs jQuery and MathJax from CDNs (linked scripts, not
  fetched yet: j3's).
- **v2c's rest built** (session 147): linked scripts fetched from the
  block's own wiki only (`SITE.wdfiles.com`, `SITE.wikidot.com`; the
  user's call: CDNs refused), in order; timers on a clock of their own;
  `location`, `document.write()` while loading, focus events that don't
  bubble; the engine's heap said (~0.3 MB a frame). 23 of the 24 frames
  load with no error now -- SCP-5921 writes its problems with
  `document.write` (jQuery only fades one in) -- and scp-even-number-j
  still wants a form's fields by name and a `window.open("")` window to
  write into.

**Triaged** (session 143, PLAN.md "ctui-web as a 90s browser" > "Web
v2"): a cleanup pass first (set 0), then v2a, v2b with the restyle
shared with image-perf's p4 and js-subset's j0 beside it, the rest of
ts-engine's s0 as a step of its own, then v2c.

## Open

- [x] l2 as a heuristic now, or wait for real absolute positioning (w3):
      the heuristic (session 143; session 134's survey: real
      positioning isn't wanted).
- [x] k1/k2 keyed to Wikidot only, or a small table of "site widgets"
      (MediaWiki's collapsibles and tabs look much the same): a small
      table with one Wikidot row (session 143).
- [x] v2c's policy: Wikidot `[[html]]` frames only, or a per-site
      switch from the start: **the frames only for now**, and **asked
      every time** (the user, session 145: in principle scripts should
      run everywhere, behind that question; scoped to the frames first).
- [x] `localStorage` for frames: kept per origin (some entries remember
      progress) or per session: **per session for now** (the user,
      session 145).

Recipe (scratchpad, not kept): fetch the series I-IX index pages, take
22 random `/scp-NNN` links from each, plus the `interactive` tag page's
list (a Firefox UA, 0.4 s between requests). Slice `#page-content` up
to `licensebox`, and count the classes above. Fetch each `/PAGE/html/
HASH` iframe and its `local--files` scripts. Pull the inline `<script>`s
and `on*` attributes, parse them with acorn (ecmaVersion latest), walk
them for syntax node types, member names, calls and `new`, and count
per unit. ~150 lines of Python + JS.
