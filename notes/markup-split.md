# The markup split out, and c-serve's address filter (plan)

2026-12-11, written from local-llm (`~/Projects/local-llm`, its
notes/web.md). local-llm's agent gets web search: a child that can only
search (SearXNG) and fetch pages, its HTTP from c-serve's client and a
page's text from ctui-web's reader mode. Neither is ready to embed
elsewhere yet. Two pieces of work here, in this order, then local-llm
takes them in as pinned submodules.

## 1. c-serve: each resolved address checked before connecting

local-llm's `fetch` must never reach loopback, the LAN or link-local
(a search result pointing at `127.0.0.1:8888`, a router). Today
`cserve_conn_open()` (src/conn.c) resolves the name and connects in one
step, so a caller can only resolve it first and check that, and the name
can resolve elsewhere the second time (DNS rebinding).

- **An address filter on the request**, beside `hop` in `CSERVE_HTTP_REQ`
  (src/http_types.h): called with each `struct sockaddr` the name resolves
  to, before `connect`; non-zero skips that address, with a reason. If
  every address is skipped, the request fails with that reason ("refused:
  127.0.0.1 is loopback"). NULL: everything goes through, as today.
  A redirect's hop goes through the same filter, since each hop opens its
  own connection.
- **A helper for the usual policy**: `cserve_net_public(addr)`, which is true
  only for global unicast. It refuses 0/8, 10/8, 100.64/10, 127/8,
  169.254/16, 172.16/12, 192.168/16, multicast, the broadcast address,
  `::`, `::1`, fc00::/7, fe80::/10, and v4-mapped v6 judged as its v4.
  Tested per range. A pure function, not fuzzed.
- **Kept connections**: a connection kept open from before was opened
  through the filter of the request that opened it. A request with a
  filter only reuses a connection that was itself opened with one (or
  never reuses kept connections: the simpler choice, if it costs nothing
  measurable).
- **Tests**: tests/net_test.c, a name resolving to 127.0.0.1 refused
  with the filter on and served with it off; a redirect to a loopback URL
  refused.
- ctui-web could use it for the pages it follows, as browsers' Private
  Network Access does. That isn't part of this plan: a browser visiting
  the router is legitimate.

## 2. ctui-wm's markup in its own repo

`src/markup/` (~21k lines: the DOM, CSS and its cascade, HTML and
markdown to the block model, reader mode, layout) is the part of
ctui-web local-llm needs, through `ctui_wm_markup_page(text, len,
reader=1, ...)` and `ctui_wm_markup_layout()`. It moves out the way c-serve
did (HISTORY.md, "c-serve (2026-10-29)"): its own repo with its history
(`git filter-repo`), vendored back as a submodule, ctui-wm's names
renamed mechanically, with no compatibility header.

**What it needs (measured 2026-12-11)**: only ctui's core. Most of it is
`CTUI_BUF` and `ctui_buf_add/printf` (~200 uses); then
`ctui_utf8_cluster/encode/decode`, `ctui_json_*` (reader.c's ld+json),
`CTUI_ATTR_*` and `CTUI_UL_*` (a run's style), `ctui_util_base64_*`,
`ctui_logf` and `ctui_tick_advance` (the debug lines). Also ctui-wm's
`json/buf.h` and `json/json.h`.

- **ctui stays a dependency** (as a submodule, the way c-serve takes
  mbedtls). Its buffer and UTF-8 helpers are what the code is written
  in, and copying them out would fork them. The terminal side doesn't
  come along.
- **`view.c` stays in ctui-wm.** It's the drawing (`widgets/style.h`,
  `widgets/scrollbar.h`): the new repo is pure (parse, cascade, layout
  into lines of runs) and the drawing stays with its app. Whatever else
  turns out to be drawing (`controls.c`, `widgets.c`, `events.c`,
  `form.c`: to be checked) stays with view.c or comes along as model, by
  what it includes.
- **The logging hook** goes the way c-serve's did: one `log.h` hook that
  ctui-wm points at `ctui_logf`, so the library says nothing on its own.
  The tick in the debug lines becomes the caller's, or is dropped.
- **Its users here**: src/web (5 files), src/webview (4), apps/web (5),
  apps/feeds (3), apps/files/ui and apps/mail/ui (1 each), 9 test files, 6
  fuzz targets. The suites (`markup_test.c`, `css_test.c`, the markup
  parts of the others) and the fuzzers over the moved code (`dom.c`,
  `markup.c`, `css.c`, and what else is only theirs) move with it, keeping
  their mode numbers. deps.py, lint.py, coverage.py and musl-check learn
  the submodule, as they did for c-serve.
- **A plain-text output**, for local-llm: the layout's lines at a width as
  text (headings marked, lists and code kept, links numbered and their
  URLs listed after). It may be the new repo's (useful for
  `ctui-web dump` too) or local-llm's adapter over the lines. Decide while
  splitting: if `ctui-web dump` already has it, it moves.
- **The repo's name** is the user's call (by ~/Projects' naming:
  `c-markup`?). Public or private like c-serve when it started:
  notes/publish.md's rules.
- **Checked**: ctui-wm's `make check` green, ctui-web's screens
  unchanged (tools/screens.py against the revision before), each app's
  binary checked as in session 183.

## Done (session 360, 2026-12-11)

Both built and pushed (the user's go, same session): c-serve 10881c9;
c-markup public on GitHub (`neurosysgg/c-markup`, vetted against the
publish scrub lists first); ctui-wm vendors both.

- **1, c-serve** (`../c-serve`, 10881c9): `CSERVE_ADDR_CHECK` and
  `CSERVE_HTTP_REQ.addr` / `addr_ctx` (appended), called with each
  resolved address before `connect` -- a redirect's hop too, since each
  opens its own connection; all skipped: "refused: 127.0.0.1 is
  loopback". `cserve_conn_open_checked()` under it (`open()` is it with
  none). `cserve_net_public()` / `cserve_net_nonpublic()` (why: "loopback",
  "private", ...) and `cserve_net_public_only()`, the ready check. Beyond
  the list above: 192.0.0/24, 198.18/15, the documentation ranges, 240/4;
  v6 only 2000::/3, less 2001:db8::/32, with NAT64's 64:ff9b::/96 and
  6to4's 2002::/16 judged by their IPv4 like a mapped one. Kept
  connections: the pool keys them by the check and its ctx, so a checked
  request takes only one opened under the same check (an unchecked one
  takes any) -- reuse kept, nothing measured needed. net_test: per range
  (25 + 17 IPv4, 17 + 7 IPv6), `localhost` refused under the check and
  served without, /loop's second hop refused, the pool rule both ways
  (143 passed); its `make check` green.
- **2, c-markup** (`~/Projects/c-markup`, the user named it; public on GitHub,
  one commit on the filtered history, 78b61cd): `markup/` (its
  headers stay `"markup/X.h"`: c-serve's `kit/markup.h` is on ctui-wm's
  path, flat names would collide), less view.c/view.h; 449 names renamed
  (`ctui_wm_markup_X` -> `cmarkup_X`, other `ctui_wm_` -> `cmarkup_`,
  checked collision-free). On ctui's core only (buf, utf8, cell's
  attributes, json, base64: an archive of its core, members by need);
  `log.h`'s hook (nothing formatted without one), ctui-wm's
  `src/markup/log_hook.c` puts the lines into ctui's log as before, tag
  and tick. controls.c, widgets.c, events.c, form.c were model (no
  drawing includes): they moved. Its tests: markup (view cases out) and
  css; fuzz/: css (less ctui-web's outline and inspector), dom, markup,
  source, seeds.py from tools/fuzz.py's, first bytes unchanged. Its
  `make check`: SAN, -O2, fuzzers built, clang-format, clang-tidy,
  cppcheck (no baseline), with ctui-wm's WARN set.
- **The plain-text output**: `ctui-web dump` had none (it prints the
  lines bare), so it's c-markup's `cmarkup_plain()`: headings `#`/`##`
  (marked once when wrapped), links `[n]` in reading order with a
  "Links:" list after (URLs as written: local-llm resolves them against
  the page), rules and borders dropped, blank runs kept to one; in the
  markup fuzzer too (2 min clean).
- **ctui-wm**: the `c-markup/` submodule (URL github.com/neurosysgg/
  c-markup, cloned from the local checkout); src/markup/ is view.c +
  log_hook.c; the view's cases are tests/markview_test.c (21; the
  assertions add up: 344 + 441 before = 323 + 441 + 21); the dom, markup
  and source fuzzers left with their seeds; tools/fuzz/css.c stays for
  ctui-web's outline and inspector. Makefile `MARKUP_DIR` (objects under
  `cmarkup/`), deps.py, lint.py, coverage.py, musl-check (`MUSL_MARKUP`)
  know it.

**Open, the user's**: c-serve's commit and push; c-markup on GitHub
(create `neurosysgg/c-markup`, push, notes/publish.md's vetting if
public) -- **only then** ctui-wm's commit, since its pointer must be
fetchable by a clone (until then the submodule's URL leads nowhere).

## After (local-llm's side, not here)

c-serve and the new repo as pinned submodules in local-llm. local-llm's
`make boundary` allows the web tool's file to use them, and ctui's core
through them.
