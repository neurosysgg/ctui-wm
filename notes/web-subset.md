# The web's common subset: which HTML and CSS gets a page "mostly there"

Study, session 116 (2026-10-01); w0 and most of w1 built in session 117
(below, "Built"). The question: what
subset of HTML elements and CSS properties does the web actually use,
and is there a reasonable set to implement so pages in ctui-web /
ctui-feeds / ctui-mail look like their authors meant, not just like
their text.

## The numbers

**CSS properties** (Chrome's use counters, chromestatus.com
`/data/csspopularity`, 2026-09-29: share of page loads using a
property; the `-webkit-` duplicates left out). ~830 properties exist;

| used on at least | properties |
|---|---|
| 50% of pages | 97 |
| 20% | 192 |
| 5% | 312 |
| 1% | 403 |

The top of the list, % of pages: display 93, width 92, height 92,
position 91, margin 91, padding 91, color 90, border 90, top 90,
font-size 89, left 89, background-color 89, font-family 88,
font-weight 87, text-align 87, background 87, overflow 86, opacity 86,
z-index 86, border-radius 86, line-height 86, box-sizing 85, cursor 84,
transform 84, max-width 83, text-decoration 83, box-shadow 82,
white-space 81, vertical-align 81, min-height 81, content 80,
align-items 80, justify-content 80, transition 80, visibility 79,
background-image 78, font-style 78, outline 77, flex-direction 75,
max-height 74, text-transform 72, pointer-events 72, float 72, custom
properties (`--x`) 71, flex 70, flex-wrap 70, animation 69,
overflow-x/y 65-68, letter-spacing 68, list-style 67, gap 66,
text-overflow 65, clear 59, word-break 57, object-fit 55, filter 53,
border-collapse 49, grid-template-columns 48, inset 46, direction 46,
clip-path 46, overflow-wrap 44, order 42, aspect-ratio 38,
margin-inline-* 32, grid-template-rows 29.

Mind: "used on the page" is not "matters for the page". Almost every
site ships a framework stylesheet (bootstrap, a WordPress theme,
tailwind's preflight) touching most of the top 100 whether the page
needs it or not.

**HTML elements** (HTTP Archive Web Almanac 2021/2024, markup
chapters): a median page uses **32 distinct element types** (90th
percentile 44) and ~600 elements. By count: div 28.7%, a 12.6%, span
11.2%, li 7.7%, script 3.9%, img 3.3%, p 3.1% -- seven tags are ~70%
of all elements. By pages: html/head/body/meta/title/link/script
~99%, div/a/img 95-99%, style 84%, form 70%, button 66%, iframe 55%,
noscript 51%, svg 46%, main 28%, picture 6%, canvas 3%, template
0.5%, dialog 0.1%. Obsolete ones still around: `font` and `center`
on 4.5% of pages each. Custom elements (`<wow-image>`, ...) 7.9%,
always with JS behind them.

**Layout methods** (Almanac 2022 CSS, % of pages): flex 77%, floats
89% (mostly clearfix leftovers), CSS tables 79%, grid 12% then (48%
of pages set `grid-template-columns` now, per Chrome), `position:
sticky` the most `@supports`-tested feature. Units: px 71%, % 18%, em
8%, rem 2%. Media queries: max-width 83%, min-width 79%,
prefers-reduced-motion 34%, prefers-color-scheme 8%. Selectors:
:hover 91%, ::before/::after ~77%, :focus 76%, :not() 59%; median
specificity (0,2,0) -- class-based, shallow.

## What that means for a terminal

1. **The HTML side is small and nearly done.** ~110 elements exist;
   the ~60 that aren't obsolete, media or scripting are all
   "a block", "an inline with a style" or "a table part". What
   `src/markup/html.c` has (p, div, sections, h1-h6, lists, dl,
   blockquote, pre, table, br, hr, img, a, b/i/u/s/code) covers the
   text of nearly every document. Missing for "mostly there": forms
   as visible controls (input/select/textarea/button: 66-70% of pages
   have one, even if only a search box), `details`, `sup`/`sub`,
   `kbd`/`mark`/`abbr`/`q`, `noscript` shown (we run no JS),
   `iframe`/`video`/`audio` as a link line, `picture`/`source`
   (take the `img`), `svg` as a placeholder with its `<title>`.

2. **CSS is where pages stop looking like themselves, and a third of
   the top 100 means nothing in a cell grid.** Sorting the ~100
   properties used on half the web by what a terminal can do with
   them:

   - **Has to be honoured** (without it the text is *wrong*, not
     plain): `display` (none above all), `visibility`, `content`
     (::before/::after text; icon fonts give private-use glyphs to
     drop), `white-space`, `list-style(-type)`, `text-transform`,
     `overflow: hidden` + tiny `width/height` / `clip` / `clip-path`
     (the "visually hidden" idiom that screen-reader-only text uses:
     "Skip to content", "Opens in a new tab", ... end up as junk text
     otherwise), `position: absolute; left: -9999px` (the same idiom,
     older), `direction`.
   - **Cheap and visible** (colours and text attributes, which
     `CTUI_WM_MARKUP_RUN` already carries in kind): `color`,
     `background(-color)` (the colour part), `font-weight`,
     `font-style`, `text-decoration`, `text-align`, `vertical-align`
     (in tables), `opacity: 0` (= hidden), custom properties + `var()`
     (71% of pages; colours go through them), `font-size` only as
     "bigger than body = heading-ish" (bold).
   - **Layout, quantised to cells**: `margin`/`padding` (vertical ->
     blank lines, horizontal -> columns, px/8 or em->1 cell, rounded
     down to 0 below half a cell), `border` (box-drawing, only
     `solid`/`double`, radius -> rounded corners ╭╮ for free),
     `width`/`max-width`/`min-width` (percentages of the viewport
     mostly), `box-sizing`, `float`/`clear` (images beside text; sidebars
     on old sites), `display: flex` + `flex-direction`/`-wrap`/`gap`/
     `justify-content`/`align-items`/`flex(-grow,-shrink,-basis)`/
     `order` (nav bars, card rows, headers: the most common modern
     layout), `display: grid` + `grid-template-columns` (the `repeat(N,
     1fr)` / `minmax()` card grid) + `inline-block`, CSS tables.
   - **Positioning, hard and mostly unwanted**: `position:
     fixed/sticky` (cookie banners, headers that follow you; a terminal
     page is better off with them flowed where they are or dropped),
     `absolute` (overlays, dropdowns; `top/left/right/bottom/inset`,
     `z-index`). A "flow it in place" rule is what text browsers do.
   - **Meaningless here, ignored**: `transform`, `transition`,
     `animation*`, `box-shadow`, `text-shadow`, `filter`,
     `backdrop-filter`, `cursor`, `pointer-events`, `user-select`,
     `will-change`, `outline*`, `font-family`, `letter-spacing`,
     `line-height`, `background-image`/`-position`/`-size`/`-repeat`,
     `mask-*`, `object-fit`, `aspect-ratio` (except for sizing an image
     placeholder), `height` mostly (content decides in a terminal), the
     scrollbar and tap-highlight ones. That's ~35 of the top 100.

   So "mostly there" is **~60 properties**, not 400, and of those
   ~20 carry most of the effect.

3. **The rest of CSS that has to exist for those properties to
   mean anything**: a CSS tokenizer/parser (css-syntax-3: tokens,
   rules, at-rules skipped by block), selectors level 3 plus `:not`,
   `:is`/`:where` (type, .class, #id, [attr], [attr^=], descendant,
   `>`, `+`, `~`, :first-child, :last-child, :nth-child(an+b),
   ::before/::after; `:hover`/`:focus`/... never match -- since session
   200 they match where the pointer and the selected link are),
   specificity +
   the cascade + `!important` + inheritance, `@media` evaluated
   against a pretend viewport, shorthands expanded (margin, padding,
   border, background, font, flex, list-style, inset, gap), `var()`
   with fallbacks, `calc()` of px/%/em only. `@supports` answered for
   the properties we do. Stylesheets from `<style>`, `style=""` and
   `<link rel=stylesheet>` (fetched through `src/web/fetch.c`'s cache:
   one more request per sheet, a framework's sheet can be 200+ KB).

4. **The viewport trick**: tell `@media` the page is ~`cols*8` px wide
   (80 cols -> 640 px). Pages then pick their **mobile layout**:
   hamburger instead of a wide nav, one column, sidebars stacked below
   -- which is exactly what a terminal wants. 83% of pages have
   max-width queries, the breakpoint at 767/768 px, so a common
   terminal width lands on the mobile side of it. (`prefers-color-
   scheme` from the look's paper, `prefers-reduced-motion: reduce`
   always.)

5. **What CSS can't fix: JavaScript.** A share of the web renders
   nothing useful without JS (single-page apps, custom elements,
   "Loading..." shells, `<noscript>` saying "enable JavaScript").
   None of the above helps there; that's a JS engine plus a DOM
   (Chawan does QuickJS, ~a project of its own). The realistic
   target is **documents**: articles, blogs, docs, wikis, forums,
   news, mail -- the pages ctui-web, ctui-feeds and ctui-mail
   actually open -- which are server-rendered and work with CSS
   alone. Reader mode (session 114) stays the answer for the
   rest-of-the-page noise, and for pages where author CSS makes it
   worse.

## Prior art

- **w3m, lynx, links2**: no CSS at all (lynx reads `display:none`
  from style attributes in some builds). Tables and forms only. That's
  roughly where `src/markup` is, minus forms.
- **Chawan** (Nim, 2021-): a TUI browser that does the plan above for
  real: CSS cascade, block/inline/inline-block/flow-root, floats,
  tables, flex (grid in progress), absolute/fixed flowed, colours,
  `@media` against a cell-sized viewport (cells as px via a cell size
  guess), QuickJS for scripts. The proof it works in a terminal and
  looks good; its source is the best reference for the cell
  quantising rules.
- **browsh**: the other end -- headless Firefox rendered into cells.
  Everything works, a whole Firefox per page (hundreds of MB): not
  ctui-wm's footprint.
- **Dillo, NetSurf (libcss)**: small real engines, CSS 2.1-ish, no
  flex/grid for a long time -- and modern sites look broken in them
  mostly for *that* reason. Flex is not optional anymore.

## What we have to build on

- `src/markup`: HTML -> blocks of styled runs -> lines. Its model has
  no box tree: blocks are paragraphs/headings/lists/quotes/code/tables,
  each laid out full width. That's right for markdown and reader mode,
  and it's the thing that has to change: CSS layout needs boxes with
  margins, widths and children laid out side by side (flex rows,
  floats, grids).
- `markup.c`'s tag reader already takes attributes (`hidden`,
  `aria-hidden`); `reader.c` scores class/id words.
- The view draws runs with a role + attrs; truecolour runs would be a
  new field (an RGB pair per run, or a small palette index per
  document).
- `src/web/fetch.c` + cache for the sheets; `src/web/url.c` to resolve
  them.

## A plan, if wanted (each step stands on its own)

- **w0. HTML to the end** (~0.5 session, no CSS): forms as controls
  (shown, not submitted: `[ search… ]`, `[Submit]`, `(•) a ( ) b`,
  `<select>` as its chosen option ▾; submitting a GET form = building
  a URL, cheap, later), `details`/`summary` foldable, sup/sub/kbd/
  mark/abbr/q/small/time, noscript shown, iframe/video/audio/embed as
  a link line, picture->img, svg `<title>`, `font color` and `center`.
- **w1. The cascade, no new layout** (~2 sessions): `src/css/`
  (tokenizer, parser, selectors, cascade, computed values; pure, a
  fuzzer case like `markup`). Used only for the "has to be honoured"
  and "cheap and visible" groups: hidden things gone, generated
  content, colours, bold/italic/underline, alignment, list markers,
  white-space. Pages already stop looking wrong here (the junk text
  goes), and the reader mode gets the same hiding. Budget: ~2-3k lines,
  a few ms per page for a 200 KB framework sheet (selector matching
  indexed by rightmost id/class/tag, the way every engine does it).
- **w2. Boxes in cells** (~2-3 sessions; w2a built in session 121, above:
  boxes and flex on the model's own tree; w2b: floats, vertical-align
  session 131, inline-block and the tables on a grid session 132;
  vertical margins: n4): a box tree between the
  cascade and the lines: block and inline formatting contexts,
  margins/padding/borders quantised, widths, inline-block, floats, the
  existing tables moved onto it, then flex (row/column, wrap, gap,
  grow/shrink, justify/align) -- nav bars and card rows side by side.
  `src/markup`'s blocks become one producer of that tree (markdown
  keeps today's look through a built-in stylesheet: the UA sheet).
- **w3. Grid + positioning** (~1-2 sessions): `grid-template-columns`
  with fr/repeat/minmax + auto-placement (no named areas at first);
  absolute/fixed/sticky flowed in place (fixed banners dropped when
  they cover the page, as reader mode does). Session 144: a placed box
  wholly past an edge is gone (drawers), and one in the gap the next
  block's margin leaves for it floats there (scp-wiki.md l1, l2).
- **Not planned**: JS. If it ever comes, it's QuickJS + a DOM (another
  study), the only way SPAs would open.

Where it pays off: ctui-web's full-page view (non-reader), ctui-mail's
HTML mails (almost all newsletters are table layouts with inline
styles: w1 + tables alone make them look designed), ctui-feeds'
linked pages. Mail is the cheapest win: inline `style=""` only, no
fetching, no flex.

## Decided (the user, session 116)

- The plan w0-w3 as above.
- **First consumers: ctui-mail and ctui-feeds** (ctui-web is being
  worked on in parallel; it picks the engine up once it's there).
  Mail's HTML (inline `style=""`, table layouts) and feed items/linked
  pages are server-rendered documents: w0 + w1 show there first.
- **Colours: close to the system theme to start**, then from there.
  Author colours don't come through as they are: the page is drawn in
  the look's/terminal's palette (text, links, headings, code as today),
  author colours at most mapped onto it (nearest) where they carry
  meaning. How far to honour them later is tuned with use.

## Built (session 117, overnight, the user asleep)

The user's ask: as much of this as makes sense, and **the selector
engine in the user's hands** once it's in the browser (navigate by
selector; the element tree shown).

- **Where**: not `src/css/` as sketched above but inside `src/markup/`:
  html.c now needs the cascade and the cascade needs the element tree,
  which needs markup's entity decoder -- one module, no cycle. Files:
  `dom.c` (the tree), `css.c` (tokenizer, sheets, @media/@supports),
  `select.c` (selectors), `cascade.c` (UA sheet, index, computed values);
  public `dom.h` / `css.h`, private `css_internal.h`.
- **The element tree** (`dom.h`): the omitted end tags (p, li, dt/dd,
  tr/td/th, table sections, option), raw text, void and foreign elements,
  a stray `</p>` an empty paragraph as browsers do; bounded at 256 deep.
  html.c no longer streams tags: it walks the tree (same handlers, so
  markdown's HTML blocks and every consumer kept their look: the old
  tests pass unchanged, one expectation aside), recording each element's
  spans -> `ctui_wm_markup_node_lines()` finds an element's lines.
- **Selectors** (`css.h`): level 4 minus namespaces -- `:is/:where/:not/
  :has` (relative, with + ~ >), `:nth-child(an+b of S)`, the `-of-type`s,
  attribute operators with `i`; right-to-left matching with Servo's
  early give-up (a 30-deep descendant chain on a 256-deep tree: instant).
  `:contains(text)` added for people. Specificity per spec.
- **w1, the cascade**: sheets from `<style>` (media honoured) and
  `style=""`; UA sheet as CSS text (display per element, b/i/u/s/small,
  pre, list types by depth, details markers); rules indexed by their
  rightmost id/class/tag; `!important`, inheritance, `inherit/unset`,
  custom properties + `var()` with fallbacks (inherited chains), CSS
  nesting (`&`, implicit descendant, nested @media), `@media` against the
  terminal (cols x 8 px, rows x 16 px; `prefers-color-scheme` from the
  paper; ranges `400px < width < 700px`), `@supports` (true for any
  declaration, `selector()` parsed), `@layer` contents counted (no layer
  order). Honoured: display none/contents/inline vs block (a block tag
  made inline loses its own block: nav rows; an inline one made block
  gets its own), visibility, the screen-reader-only idioms (off-screen,
  clip rect, clip-path inset(50%), 1 px + overflow hidden, height /
  max-height 0 + overflow hidden: mail preheaders), opacity 0, font-size 0,
  text-indent -9999px, `::before/::after` content (strings, attr(),
  quotes; icon-font glyphs dropped), white-space pre/pre-line, text-
  transform, font-weight/style/size (small = dim, big = bold, relative to
  body's size), text-decoration, font-family monospace inline = code,
  list-style-type (none, disc/circle/square, decimal, alpha, roman),
  text-align center/right (`<center>`, `align=` on blocks and cells under
  any rule; a table measures its cells without it).
  **Linked sheets** (session 118): `<link rel=stylesheet>` (not
  alternate, not disabled, `media=` honoured), each its own sheet in the
  page's order with its `<style>`s (`ctui_wm_css_page_sheets()`; one cut
  short can't swallow the next), asked for through a lookup
  (`CTUI_WM_CSS_LINKED`, so markup stays pure); the page view fetches
  them after the page and parses it again when the last comes, keeping
  64 / 12 MB by URL across pages; reader mode carries the `<link>`s with
  the `<style>`s. Measured with `ctui-web dump --all` vs `--no-css`:
  ArchWiki 260 -> 165 lines (sidebar, menus, the TOC its phone layout
  hides), GitHub's repo page 437 -> 262, Wikipedia 1963 -> 1812, LWN
  385 -> 362 (its phone layout: the nav folds into a "Content ▶" menu
  we can't open -- a CSS checkbox toggle), BBC unchanged (inline styles).
  **@import and quotes** (session 119): a sheet's `@import`s (only at
  its top, after @charset/@layer; url()/string, `layer`, `supports()`,
  media) are kept by the parser and asked for through the same lookup,
  which now gets the importing sheet's URL (`from`) and hands back the
  sheet's own (`*url`); each imported sheet goes before its importer
  (8 deep, 64 a page, a cycle cut). A `<style>` with an @import starts a
  sheet of its own. An at-statement may end with the sheet (no `;`).
  `<q>` has the UA's quotes (“ ” outside, ‘ ’ inside, by nesting), the
  `quotes` property (pairs, none, auto; inherited), `no-open-quote`.
  Debian (`debian.css` imported) 147 -> 165 lines (its styles now apply:
  skip link gone, nav as a row, upper case headings; date badges as
  stacked blocks: w2), Python docs 134 -> 126.
  **Colours and counters** (session 120): `color`, `background(-color)`
  computed (`color.c`: CSS's 148 names, hex, rgb/hsl/hwb, oklab/oklch,
  light-dark, currentcolor, translucency blended; HTML's `<font color>`,
  `bgcolor=`, `<body text>` and hex without '#'); the paper behind each
  element is the nearest background blended down (a gradient's first
  stop). Each element gets a **hue** -- what its colour says once drawn
  in the theme's colours, per the decision: the page's own ink (the
  colour most of its non-code text has, not body's: wrappers set it as
  often) says nothing, a grey fainter than that ink on its paper is dim,
  a colour its hue (red, yellow/orange, green, cyan, blue, magenta;
  chroma >= 64). Runs carry it (`hue`, `<pre>` a hue per byte); the view
  draws text and code in the theme's colour of that hue (six new roles,
  the look's toned like the alerts', ANSI without one), links / headings
  / bullets keep theirs. `ctui-web dump --color` prints them as SGR.
  Python's docs: pygments' highlighting comes through (prompts blue,
  strings red, builtins green, output dim); GitHub's muted greys dim.
  Counters (`content.c`): `counter-reset / -increment / -set` on
  elements and their ::before/::after, instances scoped per css-lists-3
  (a sibling's reset takes the place; one used unreset lives at the
  root, as browsers number a lone `h2::before` increment),
  `counter()` / `counters()` in the list styles (+ decimal-leading-zero,
  disc/circle/square). ArchWiki's TOC numbers now show ("2.1Stacking":
  the gap is padding, w2). Found on the way: a shorthand lost to a
  longhand set before it (the UA's `list-style-type` beat a page's
  `list-style: none`; `font` vs the UA's bold) -- a shorthand now clears
  its longhands in cascade order: nav lists, Wikipedia's infobox lists
  lose their bullets.
  **Not yet**: backgrounds as such (a highlighted span, badges: only
  used to judge faint text), `color-mix()`, `lab()/lch()`, relative
  colours; `::marker`.
- **w2a, boxes in cells** (session 121): the cascade computes a box per
  element (`box.c`: padding, margin with auto, border by side and style,
  border-radius, width / min / max, display flex (a row or a column;
  grid stacks), flex-direction/-wrap/-flow, gap, justify-content,
  align-items, flex / -grow / -shrink / -basis, order, float; logical
  inline sides) in cells: 8 px a column, 16 px a line, under 3/4 of one
  nothing. The UA sheet sets none of it, so an unstyled page (and
  markdown) lays out as before. A flex or grid container's children are
  blocks. html.c gives an element a box node only when it shows
  something (side columns, a border, a width, a flex row) or is a flex
  row's item -- around its own node (a div, a paragraph), inside it (an
  item: the marker outside), or on it (a list: its left side becomes
  the indent its markers stand in; a quote); a box is a boundary for
  the walk's implicit closes. Layout (`layout_box.c`): sides capped
  (padding 2, margin 4, a side a tenth of the width), a border side at
  least a column of padding, vertical padding only inside a border,
  vertical margins left to the blank line between blocks; a box too
  narrow for its sides draws its content alone unless all of it fits (a
  tag); a heading's own rule stands for a bottom border. Flex rows:
  items at their basis (flex-basis, else width, else natural width;
  `flex: 1`'s 0% from its content up; never under its widest word),
  wrapped by the page's gap, grown or justified into what's left,
  shared out (water filling, as table columns) when too wide, stacked
  when even the words don't fit; at least a column between items;
  natural widths memoized per layout (nested rows). Inline padding or
  margin is a space (the right side's before the next text, unless
  that's punctuation; not for a background image's room, an external
  link's arrow), `::before` / `::after`'s padding towards the text too
  ("1 Requirements"). Floats and percentage widths outside a flex row
  keep no width (laid out in place: w2b); form controls' borders are
  their brackets. Measured with `ctui-web dump --all` against session
  120's: GitHub's repo page (Primer's PageLayout: the sidebar under the
  README at a basis of 100%, the README in its rounded box, the tabs
  stacked when they don't fit), Debian (the two halves as flex items of
  100% on a phone), ArchWiki (the TOC nested by its margins, numbers
  apart, the article in its border, nav rows), Wikipedia, LWN, Python
  docs; Wikipedia's 1.1 MB page 54 -> 63 ms. User-confirmed. Decided
  (user, session 121): next, before w2b, page controls (buttons,
  inputs, checkboxes, selects, one-line bordered items in a row) drawn
  with kitty graphics as the look's own controls (gui_overhaul.md),
  text as the fallback.
- **Page controls in the look** (session 122, HISTORY.md): buttons,
  fields, drop-downs, check boxes and radio buttons drawn as the look's
  own under their text (a kitty placement below the cells'
  backgrounds), the brackets the text tier; fields `size=` wide (20).
  Left: one-line bordered items as chips (next), then w2b.
- **Chips** (session 123, HISTORY.md): one-line bordered boxes and
  inline bordered elements (badges) as one line in the look's etched
  frame where controls are drawn, the text tier unchanged. Decided
  (user, session 123): PLAN.md's "ctui-web as a 90s browser" phases
  (n1-n6) come before w2b, each taking along the CSS it touches --
  border styles kept per side (n2), vertical margins / padding and
  backgrounds as panels (n4), `:visited` (n3), floats with images
  (n5); w2b keeps inline-block and the tables on the boxes.
- **n4** (session 125, HISTORY.md): where the look draws, backgrounds
  as panels (block, cell and inline), `box-shadow`, `border-color` by
  hue (both tiers), fieldsets, and vertical margins / padding (6 px a
  line, 40 px two, collapsed as the larger) -- the text tier's layout
  unchanged (user: vertical margins only where the look draws).
- **w0, HTML to the end**: form controls (`[ Search… ]`, `☑`, `(•)`,
  `[ Two ▾ ]`, `[ Go ]`, passwords as dots, hidden inputs nothing),
  `<details>` closed = its summary with ▸ (open: ▾ and the content),
  `<sup>`/`<sub>` as Unicode's ² ₂ when all of it has them, `<mark>` in
  the mark colour, video/audio/iframe/embed/object as a link line
  (`[▶ video: title]`, `[embedded: host]`), an svg with a `<title>` as
  `[title]` (aria-hidden ones nothing). Since session 130: forms worked
  and GET forms sent, details folded by key (below).
- **Forms, `:checked`, `::marker`** (session 130, HISTORY.md): in a
  browser's page view (parsed with a state) controls, a details'
  `<summary>` and a check box's label are links; what the user does is
  edits of the tree's attributes (checked, selected, open, value) made
  before the cascade, so `:checked` and `details[open]` rules follow --
  the page parsed again per change. A GET form sent as HTML says
  (implicit submission by Enter too); POST not yet. `::marker`'s
  content (or none) and colour on list items.
- **Floats, `vertical-align`** (session 131, HISTORY.md): a float beside
  the blocks after it (a paragraph wider again below it) when it takes
  at most 40% of the width and leaves 24 columns, else among them as
  before; `clear`; `align=left|right` on tables and pictures; a floated
  picture where frames are drawn. 2-3 line pictures by their line (top,
  middle); cells middle unless said (`valign=` too).
- **Inline-block, tables on a grid** (session 132, HISTORY.md): a
  block holding only inline boxes (at least two, one with a block in
  it or a width) is a wrapping row -- by its text-align, the boxes by
  their vertical-align (bottoms unless said: baselines); text-only
  ones stay in their line. Tables' cells placed on a grid by colspan
  and rowspan (columns only a span makes dropped), a spanning cell's
  width shared over its columns, a rowspan's height to its last row.
  w2b done; w3a (grids) session 134.
- **w3a, grids** (session 134, HISTORY.md): `grid-template-columns`
  (lengths, %, fr, auto, min-/max-content, minmax(), fit-content() as
  auto, repeat(N, ...), repeat(auto-fill / auto-fit, ...), [line names]),
  the `grid-template` / `grid` shorthands' columns, `grid-template-areas`
  (an area's NAME-start / -end lines; columns of their own when none are
  given), `grid-gap` & co. as gap's old names; items by `grid-column`
  (-start, -end: lines, negative from the end, span N, names) and
  `grid-area` (four lines or a name), `order`. Kept beside the styles
  (`CTUI_WM_CSS_GRID`, a box's `grid` its index; the markup carries
  them) -- grids are few on a page, boxes many. Layout
  (`layout_grid.c`): CSS's sparse auto-placement (a cursor that only
  goes forward; a place behind it starts a row), columns from their
  tracks -- fixed, a percentage, the content's, minmax, then the
  shares of what's left (a share under its least frozen there, the
  rest shared again) -- never under their items' widest word (as flex
  items), an empty item keeping its cell, gaps (at least a column)
  only between columns something is in (a button's empty icon columns
  cost nothing: measured and laid out alike), `justify-content` for
  columns narrower than the grid; each row laid out as a flex row's
  items are. When even the columns' least don't fit: one under
  another, as flex does. Rows: session 136 (below). Not yet:
  `grid-auto-flow: column` / dense, subgrid, masonry.
  Found on the way: a flex or grid item under a `display: contents`
  parent wasn't one (MDN's article spread over its columns), and
  `@media` with `calc()` / min() / max() / clamp() was unreadable (MDN
  took its wide layout): both fixed.
- **w3's calc() in lengths** (session 135): `calc()` / `min()` /
  `max()` / `clamp()` wherever box.c reads a length -- padding, margin,
  widths, flex-basis, height, grid tracks (in `minmax()` too) -- and in
  the cascade's off-screen tests (`top`, `left`, `text-indent`); one
  evaluator (`ctui_wm_css_calc()`, box.c) that `@media` now shares. A
  value is px plus a percentage (`calc(100% - 2rem)`: a size's `off`,
  a track's `lo_off` / `hi_off`, in columns, added where the
  percentage is taken); numbers only as factors and divisors, a number
  added to a length unread, as CSS says; min() / max() of a percentage
  and px compare it as one of the viewport's width (what it's of isn't
  known while cascading). `top` <= -200 px now counts as off-screen
  (was -500, sized for `-9999px`): MDN's skip links sit at
  `calc(20em * -1)`. And a grid's `auto` column takes an item's own
  `width` as its content (GitHub's `.Layout-sidebar { width:
  var(--Layout-sidebar-width) }`); a fixed column keeps its width.
- **w3's grid rows** (session 136): `grid-row` (-start, -end),
  `grid-area`'s first and third parts (one number: the row's start
  alone; one name: all four), `grid-template-rows` and grid-template's
  rows before its `/` (their count and line names; no heights: a row is
  as high as what it holds), and each template area's rows (MDN's
  `"sidebar . header" "sidebar . body"`: sidebar-start / -end between
  rows 1 and 3). Placement as CSS's (an occupancy grid): items whose
  row is said first (their column too, or each row's own cursor), then
  the rest by the cursor, skipping cells taken. Rows an item spans are
  one band, laid out together as a table's rowspan: each item at its
  columns' width, the rows as high as their items, a spanning one
  making the band's last row higher if it needs more, the row gap
  inside; `align-items` in its area. A `<button>` laid out as a grid
  (GitHub's ActionList items): its drawn `[ ` / ` ]` aren't grid items
  (CSS's placement put them in a row after the named areas), but round
  its first and last line, a column between, as a flex button's.
  Measured (17 pages vs HEAD, `dump --all --width=100`): MDN's
  article sidebar now beside its title, MDN home's card dates on the
  source's line, go.dev / web.dev / MDN home's hero pictures beside
  their headings (they span the text's rows); GitHub's issue page's
  Copilot menu item `[ ... ]` whole; the rest unchanged (HN: live counts).
- **In the user's hands** (ctui-web, docs/web.md "Looking inside a
  page"): `s` a selector, `n`/`N` through the matches (marked in the
  selection colours, scrolled to); `t` the element tree as a panel
  (fold, the cursor's element marked on the page, `y` copies a selector
  picking it alone, `x` puts it in the finder); `ctui-web query SEL
  [URL|FILE|-] [--html|--attr=N|--path|--tree|--count]` and `ctui-web
  dump` (the page as laid-out text) from a shell.
- **Measured**: Wikipedia's Wayland article (1.1 MB, 7.5k elements, 12
  `<style>`s): tree + cascade + layout 52 ms whole page (the cascade
  ~7 %; an O(n²) anchor dedupe was most of the old 149 ms, now a hash
  set); a query over it ~15 ms.

## Open

- px per cell: a fixed 8x16 guess, or the real cell size from the
  terminal (kitty answers CSI 16 t) -- matters for images and
  `@media`, less for text.
- A second CSS consumer: ctui-wm's own looks are config JSON today;
  a CSS subset could one day style ctui apps (the gui_overhaul looks)
  -- not a goal, but the parser wouldn't care.

Sources: chromestatus.com/metrics/css/popularity (data
`/data/csspopularity`, 2026-09-29); almanac.httparchive.org 2024 +
2021 Markup, 2022 CSS chapters.
