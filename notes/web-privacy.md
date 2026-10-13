# ctui-web privacy after v1

PLAN.md's "ctui-web privacy, after v1" (privacy-v1 done in session 169,
HISTORY.md), planned and started in session 210. Five points left from
v1; the Sites window (the sixth) was done in session 172.

## Where things stood (session 210's survey)

1. **Redirects unjudged.** plugins/net/net.c's `request()` follows up to
   `NET_REDIRECTS` (5) hops itself; `CTUI_WM_HTTP_REQ`'s per-hop hooks
   (`cookie`, `replied`) feed the jar and can't refuse. A redirect to a
   blocked host is fetched; `$removeparam` cleans only the first
   address (page.c's one `ctui_wm_filter_clean()` call).
2. **Hiding's cost.** filter_hide.c already emits only the generic rules
   whose leading `.class` / `#id` the page has, plus every keyless one;
   each restyle walks the DOM for the names (`ctui_wm_page_hide_css`),
   writes the sheet as text and parses it again (`sheets.c`), and the
   keyless rules land in the cascade's `*` / tag buckets, tried on every
   element. Nothing is kept across restyles.
3. **Frames' `$removeparam`** judged by the frame's own address
   (page.c: `doc, doc`), while a frame's block is judged by its top page.
4. **Blocked pictures and frames** look like failed ones: a picture's alt
   or an empty box (and the filter asked again every pass, nothing
   kept); an iframe its link line; a frameset pane empty.
5. **Fingerprinting**: HTTP said `ctui-wm`, scripts `ctui-web` -- two rare
   strings that disagree; no Accept-Language while scripts say "en";
   `screen` and `inner*` the exact viewport; `Date` the host's zone.

## The user's calls (session 210)

- **User-Agent**: a Firefox on Linux, one string for HTTP and
  `navigator.userAgent` (`CTUI_WM_HTTP_BROWSER`, plugin.h). The user
  picked "Firefox ESR"; the string is the current release's (rv:157,
  the Gecko of the user's own Zen 1.23) -- the bigger crowd, and an ESR
  number was a guess. Bump it with Firefox.
- **Screen**: a common 1920x1080 (or the next common size the window
  wouldn't fit in); the window's size to scripts in 100 px steps.
- **Time zone and language**: the real time zone (pages' clocks stay
  right); `Accept-Language: en-US,en;q=0.5`, matching `navigator`.
- **Stand-ins**: a quiet marked box at the blocked thing's size (alt kept),
  a blocked frame saying "blocked: HOST" with a click to load it once.

## Steps (in this order)

- **pv7 fingerprinting** (5). Built (session 210): only a page's requests
  (`ctui_wm_fetch_as()`, and ctui-web's own `ctui_wm_web_ask()`) say
  they're Firefox and send Accept-Language; the weather, mail, feeds,
  Qobuz and the filter lists' updates still say `ctui-wm` (no reason to
  pose there; wttr.in-style services answer browsers with HTML).
  `CTUI_WM_HTTP_REQ.agent` (appended); http.c writes `Accept: */*` only
  when the caller sends no Accept (a caller's Accept went out twice
  before). The qjs host table carries `agent`; navigator's fields as
  Firefox's (`language` en-US, `appVersion` "5.0 (X11)", `oscpu`, the
  fixed `buildID`). scripts.c's `script_media()`: `innerWidth` /
  `outerWidth` / matchMedia / ResizeObserver on the viewport in 100 px
  steps; the page's own @media rules still see it whole (layout).
  Matching on the exact width through matchMedia is closed that way.
- **pv8 redirects judged** (1). Built (session 210). The filter
  refcounted (`ctui_wm_filter_ref()`; free = the last unref; read-only
  once built, regexec on a const regex_t) so a job holds the lists it
  was judged under while the app reads them anew. `CTUI_WM_HTTP_REQ.hop`
  (appended): net.c asks it with each redirect's next address before
  following it -- non-zero stops, the request failing with its why; a
  rewritten address is asked instead. `ctui_wm_fetch_judged()` (the
  lists, the page -- NULL: a document, each hop as a page of its own --,
  the type); the fetcher's `job_hop()` matches, then cleans
  (`$removeparam`); a blocked hop lands in `CTUI_WM_FETCHED.blocked` /
  `blocked_why`. Every page fetch goes through `ctui_wm_page_fetch()`
  (page_console.c): the document, pictures, sheets and scripts, script
  requests; `ctui_wm_page_req_done()` logs a blocked hop's row beside
  the request's. A document stopped so shows the blocked page at the
  hop's address, "(X redirected to it)", its Go there anyway / Trust
  this site as ever. A cached copy of a redirected page answers without
  hops (judged when it was fetched).
- **pv9 frames' top page** (3). Built (session 210): `CTUI_WM_PAGE.top`
  (malloc'd; webview_setup() sets it with party); page.c cleans a
  frame's address by it, and the frame's redirects are judged by it.
  A frame's own parts are still judged by its own address -- uBlock
  Origin's way (a subframe's requests' context is its document).
- **pv10 stand-ins** (4). Built (session 210). Pictures:
  `ctui_wm_page_may_load_why()` says the rule; a blocked picture is kept
  (`CTUI_WM_PAGE_PIC.blocked` 1, judged again when another page asks --
  pictures are kept across pages, and a site may be trusted since; 2 for
  one blocked at a redirect, kept so: judging its own address again
  would fetch it again and again). webview.c's picture() asks
  `ctui_wm_page_standin()` first: drawn at the box's pixels (made again
  when the size changes), opaque grey on clear (the web filter cuts
  alpha to a mask): a frame, hatching every 16 px, a circle with a
  stroke through it in the middle. One without a size keeps its alt
  text (laid out before any picture comes). `ctui_wm_page_picture()`
  skips them (nothing to save). Frames: `ctui_wm_page_frame_blocked()`
  shows a frame's page as one grey line -- "Blocked: HOST (filter
  RULE) · Load it this once", the link the blocked page's go-there
  pass --, in iframes (shown at once: loaded) and frameset panes.
- **pv11 hiding's cost** (2). Built (session 210). Measured first (a
  scratch bench: the user's four lists, a synthetic 5090-element news
  page, 483 hiding rules): making the sheet 0.2 ms, parsing it 0.4 ms,
  the cascade 3.2 ms alone, +11.8 ms with it. Not the sheet then -- the
  rules: 256 keyed by the tag `a` (228 of them `a[href^="https://
  host/"]`), 94 by nothing (`[attr^=...]`), tried on every link /
  element. cascade.c's `value_keys()`: a rule's `[NAME^=v]` / `[NAME=v]`
  (no `i`) keyed by "@NAME:scheme://host" when v names the host whole
  (a '/' after it), else "@NAME^" and v's first 16 bytes; an element
  looks up both keys of each of its attributes' values, and "[NAME" for
  each name (an attribute-only rule without a usable value keyed so). A
  value starting with v has the same keys as far as v's go: exact.
  +11.8 -> +1.5 ms; the cascade alone 3.2 -> 3.4 ms (the attributes'
  lookups). The parsed sheet isn't kept across restyles (0.6 ms; it
  would need shared sheets): not worth it.
