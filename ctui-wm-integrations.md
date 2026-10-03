# ctui-wm integrations

Outside services brought into the TUI: feeds, search, wikis, and
whatever else talks to the net. This file is the catalogue of what works,
what's missing and the agreed order; PLAN.md picks items up from here
when they're scheduled, and HISTORY.md gets the write-ups once built.

**Status (2026-09-29):** studied (session 91), planned as steps i0-i7
(PLAN.md "Integrations", session 92); i0 + i1 (the shared groundwork,
session 92), i2 (ctui-feeds, the reader, session 95), i3 (`ctui-feeds
watch`, session 97) and the feed sources' groundwork with GitHub as its
first service (s0 + s3, session 100: services' URLs resolved, their
lists kept subscribed) built. The order at the end is agreed with the user;
the steps alternate with ctui-mail's, which changes the same
`plugins/net` and `src/markup`.

## Web tools (study, session 91)

What can be built on what's already here -- `plugins/net` (HTTP/1.1 +
TLS), `src/base/json`, `src/markup` (markdown + HTML -> one model ->
view with links), ctui's app widgets + appshell, kitty images through
the thumbnail path, PipeWire playback (ctui-audio) -- and what's missing.
Every source below was probed on 2026-09-28 with a plain HTTP/1.1 GET/POST,
`User-Agent: ctui-wm`, `Accept-Encoding: identity`, no cookies, no JS:
what our client sent then (since session 134 it offers gzip and keeps
connections open; since session 138 ctui-web sends a site's own cookies
once you've allowed it -- docs/web.md "Cookies" -- everything else
still none).

### Sources, probed

| source | endpoint | result | notes |
|---|---|---|---|
| Wikipedia search | `/w/api.php?action=query&list=search&format=json` | 200 JSON, 2 KB | snippets carry `<span class=searchmatch>` |
| Wikipedia article | `/api/rest_v1/page/html/TITLE` | 200 HTML, 107 KB | Parsoid HTML: clean, links `./Title`; `mobile-html` 67 KB |
| Wikipedia summary | `/api/rest_v1/page/summary/TITLE` | 200 JSON, 2 KB | extract + thumbnail URL: a card |
| Wiktionary | `/api/rest_v1/page/definition/WORD` | 200 JSON | definitions as small HTML |
| ArchWiki (any MediaWiki) | `/api.php?...list=search` | 200 JSON | same code as Wikipedia |
| DuckDuckGo (html) | POST `html.duckduckgo.com/html/` `q=` | 200, 28 KB, 10 results | scraping: `a.result__a`; can captcha, may change |
| DuckDuckGo (lite) | GET `lite.duckduckgo.com/lite/?q=` | 200, 24 KB | a POST got no answer, the GET did |
| DDG Instant Answer | `api.duckduckgo.com/?format=json` | 200 JSON | abstracts/infoboxes only, not web results |
| Marginalia | `api.marginalia.nu/public/search/Q` | 200 JSON | a real JSON search API (key `public`, rate limited, small indie index) |
| Mojeek | `/search?q=` | JS challenge | out |
| Brave (html) | `/search?q=` | 200, 387 KB | heavy, scraping; its API needs a key |
| SearXNG (public) | `?format=json` | "Verifying your browser" | public instances block bots; **self-hosted** SearXNG is the robust JSON route |
| Hacker News | Algolia `hn.algolia.com/api/v1/search` | 200 JSON | + `news.ycombinator.com/rss` |
| Lobsters | `/hottest.json`, `/s/ID.json` | 200 JSON | comments as a tree |
| Stack Exchange | `api.stackexchange.com/2.3/search` | 200 JSON | no key up to a daily quota; bodies are HTML |
| Reddit | `.json` 403, `.rss` 200 (thin) | blocked / throttled | treat as unreliable |
| Mastodon | `/api/v1/timelines/tag/X` | 200 JSON | public reads need no auth; posting = OAuth |
| YouTube channel | `/feeds/videos.xml?channel_id=` | 200 Atom, 22 KB | subscriptions without an account |
| SoundCloud user | `feeds.soundcloud.com/users/soundcloud:users:ID/sounds.rss` | 200 RSS | **2.1 MB, 500 items**, `<enclosure audio/mpeg>` direct mp3s; needs the numeric user id |
| GitHub releases | `github.com/O/R/releases.atom` | 200 Atom | also commits.atom, tags.atom |
| Arch news | `archlinux.org/feeds/news/` | 200 RSS | |
| AUR | `aur.archlinux.org/rpc/v5/search/Q` | 200 JSON | 125 KB for a broad query |
| radio-browser | `/json/stations/search` | 200 JSON | station stream URLs (Icecast: endless bodies) |
| iTunes podcast search | `itunes.apple.com/search?entity=podcast` | 200 JSON | gives feed URLs -> the feed reader |
| Open Library | `/search.json` | 200 JSON | |
| Nominatim (OSM) | `/search?format=json` | 200 JSON | geocoding: the weather widget's place picker |
| ECB rates | `eurofxref-daily.xml` | 200 XML, 1.5 KB | a currency converter in the launcher |
| Gemini | (own protocol, TLS :1965) | not probed | see below: made for exactly this |

In short, anything with a JSON API or a feed works through the client
as it is. HTML search engines work only by scraping, and the ones
fronted by bot walls (Mojeek, public SearXNG) don't answer us at all.

### What's missing (shared by everything below)

In the order they'd be needed:

1. **Reply headers**: `CTUI_WM_HTTP_REPLY` has status + body only. Feeds
   want `ETag`/`Last-Modified` (conditional GETs: polite polling, 304s),
   pages want `Content-Type` (charset, is it HTML/XML/JSON). The parsed
   headers already exist in `http.c` (`CTUI_WM_HTTP_PARSED`); expose
   them in the reply. (The vtable struct is append-only, so the new
   field goes at the end.)
2. **Streaming reads**: the client reads a whole reply, capped at 8 MiB.
   Downloads (podcast enclosures, a SoundCloud mp3), radio (endless
   Icecast bodies) and SSE (an LLM chat) need a body callback or an fd
   to write into: an appended `http_stream` slot. Needs chunked decoding
   done incrementally.
3. **XML/feed front end**: RSS 2.0, Atom, RSS 1.0/RDF, plus JSON Feed
   (json.c). `html.c`'s lenient tokenizer and `ctui_wm_markup_entity()`
   carry most of it; it adds CDATA, namespaced names (`media:`,
   `itunes:`, `content:encoded`, `yt:`), and dates (RFC 822 / RFC 3339).
   Output: a small FEED model (title, link, date, id, summary/content
   as HTML handed to markup, enclosures). It's a parser of outside
   input, so it gets a fuzz target. ~400 lines.
4. **Reader mode for arbitrary HTML**: markup's HTML side renders
   everything; a real page is mostly nav, footers, cookie banners.
   A heuristic option in `html.c`: take `<article>`/`<main>`/
   `[role=main]` if there is one, drop `nav/header/footer/aside/form/
   button/svg`, else keep the block with the most text. Wikipedia's
   Parsoid HTML needs none of this (strip `.mw-ref`/infobox tables
   optionally).
5. **Charsets**: non-UTF-8 pages and feeds (windows-1252, latin-1). iconv
   is in libc on both glibc and musl (musl's covers these).
6. **A fetch-in-the-background pattern for apps**: the net plugin
   blocks. ctui-git's gh calls already run as children watched by the io
   loop; the same shape (a child or thread + a pipe) as an appshell
   helper, plus a cache under `$XDG_CACHE_HOME/ctui-wm/web/`.
7. **A back stack over the markup view**: history of (URL, scroll,
   selected link), `ctui_wm_url_resolve()` for relative links (it
   exists), Backspace/Alt+Left. ctui-git's GitHub browse did a version
   of this for repo files.
8. **Images in pages**: markup shows images as alt text. In kitty, a
   fetched image into the cache -> the ctui-files thumbnail path ->
   `CTUI_GFX_KITTY_IMAGE`. Later, optional: thumbnails in feed lists
   (YouTube) and the Wikipedia summary card are where it pays.

Items 1-2 are `plugins/net`, 3-4 are `src/markup`. **ctui-mail is being
built in parallel and uses both** (net for token refresh, markup's HTML
side for mail bodies; reader mode may help it too), so these changes
should be scheduled with it: land them between its steps, or once it's
done, so both lines don't edit `http.c`/`html.c` at the same time.

### What to build

#### Tier 1: mostly glue (a session or two each once 1-7 exist)

- **ctui-feeds**: RSS/Atom/JSON Feed reader. Feeds list (unread counts)
  / items / the item in the markup view; `o` opens in the browser,
  OPML import/export, folders. Feeds that work without accounts:
  YouTube channels, SoundCloud users, GitHub releases/commits, Arch
  news, HN, Lobsters, Mastodon accounts (`@user.rss`), blogs, podcasts.
  Enclosures: download (streaming, item 2) into the cache and hand the
  file to ctui-audio (libsndfile 1.2 reads mp3) -- or ctui-mus once it's
  a player we launch. Polling runs as a supervisor **service** (the
  plugin `service` slot, like wiz's lights), with conditional GETs,
  a new item goes out as a notification through our own daemon, and an unread
  count sits as a small top-bar widget.
- **Wikipedia/MediaWiki** (in ctui-web below, or its own): search -> summary cards ->
  the article (Parsoid HTML) in the markup view, `./Title` links
  followed in-app, a site setting so ArchWiki, Wiktionary and any other
  MediaWiki use the same code. Launcher hook: `w term` opens it.
- **Web search**: pluggable backends, in order of robustness:
  self-hosted SearXNG (JSON, aggregates everything; a podman
  container, maybe via ctui-vms), Marginalia (JSON, no setup), keyed
  APIs if the user wants (Brave/Kagi), DDG html scraping as a fallback
  that is allowed to break. Results -> Enter fetches the page in reader
  mode, `o` opens it in the real browser. Launcher hook: `? query`.
- **Gemini (+ Gopher)**: Gemini is TLS + one request line + a status
  line + gemtext, a line-based format that maps 1:1 onto the markup
  model (headings, links, lists, quotes, preformatted). A few hundred
  lines on top of `conn.c`/`tls.c` (TOFU certificates, not the CA
  chain). Of all these, the protocol that fits a TUI best. Gopher is
  simpler still.

#### Tier 2: small apps on the same pieces

(Since 2026-09-30: the search half of HN, Stack Exchange, AUR and Open
Library becomes entries of the site-search registry, "Ideas noted"
below; what stays an app is the part a result list can't show.)

- **HN / Lobsters reader**: story lists + threaded comments (Algolia
  gives the tree in one call; Lobsters `s/ID.json`) folded in a tree.
- **Stack Exchange search**: question + accepted/top answers as HTML ->
  markup (code blocks highlighted by role already). Handy in a
  terminal.
- **AUR / Arch packages**: search + info + news before `-Syu` (the Arch
  news feed): a page in ctui-settings or its own small tool.
- **Internet radio**: radio-browser search + play. Needs streaming
  (item 2) *and* a streaming decoder: libsndfile's virtual I/O can read
  mp3 from a pipe-fed buffer; AAC streams would need more (ffmpeg as
  a child is the cheap way). The viz plugin would show it for free.
- **Launcher calculators**: currency (ECB XML), dictionary (Wiktionary),
  place lookup (Nominatim -> the weather widget's location in
  ctui-settings).
- **Mastodon (read only)**: public/tag/account timelines. Posting needs
  OAuth app registration per instance: a later step, like mail's
  credentials.

#### Tier 3: possible, weigh first

- **An LLM chat pane** (Claude API): a JSON POST, but it streams as SSE:
  item 2 again. A key in the secret store (the password-manager work).
- **YouTube playback**: the feed is easy; playback means mpv as a child
  (kitty can't do video, and ffmpeg frames into kitty images would be
  a toy).
- **SoundCloud search/streaming**: the official API is closed to new
  apps; scraping its `client_id` breaks regularly. Following users via
  RSS (above) is the dependable part.
- **A general browser** (forms, cookies, CSS layout, JS): no. Reader
  mode + "open in the real browser" is the line.

#### Ideas noted (the user's; not planned, nothing decided)

- **Last.fm scrobbling** (session 97, noted only). What's played goes to
  the user's Last.fm profile. The pieces as far as known now, to be
  checked when it's picked up:
  - *What plays*: MPRIS, which the supervisor already follows for the
    media widget (`src/services/media.c`: the players on the bus, their
    metadata and playback state), so any player counts, not only ours;
    ctui-audio and ctui-mus could also say what they play directly.
  - *The API*: Last.fm's 2.0 API over plugins/net: `track.updateNowPlaying`
    when a track starts, `track.scrobble` once it counts (Last.fm's rule:
    the track is longer than 30 s and was played for half its length or
    4 minutes, whichever comes first). Calls are form POSTs signed with an
    `api_sig` (an MD5 over the sorted parameters plus the app's secret),
    which means an API account of our own (a key + secret). The MD5
    is `ctui_wm_files_md5_hex` (apps/files); Qobuz's request signature
    needs it too, so whichever comes first moves it to `src/base`.
  - *Login*: the desktop flow, `auth.getToken` -> the user approves in the
    browser -> `auth.getSession`: a session key that doesn't expire, kept
    in the secret store (the password-manager work), not in a file.
  - *Offline*: scrobbles queued on disk and sent later (the API takes up
    to 50 at a time, with their timestamps).
  - *Where it runs*: the same question the feed poller had; the same answer
    is likely: a small process of its own, not a supervisor service (net
    and TLS stay out of the desktop's process). It could also live in the
    supervisor's media service if that turns out to be cheaper.
  - *Also*: ListenBrainz takes the same data with a plain token and JSON
    (no signing), so both could be targets of one scrobbler.
- **Site search: a registry of search templates** (session 110 side
  note, noted only). Most sites' search is one URL with the query in it
  (`https://host/path?q={q}`, sometimes in the path: `/search/{q}`), so
  a generic client plus a data file of entries gives hundreds of "tiny
  search integrations" at almost no code per site. The pieces as far as
  known now, to be checked when it's picked up:
  - *An entry*: name, short keys (`gh`, `aw`, `yt`, ...), the template
    (`{q}` percent-encoded into query or path; a charset if the site
    wants one), and optionally what its results are (below). Plain JSON
    under `$XDG_CONFIG_HOME/ctui-wm/`, a shipped default list merged
    with the user's own (theirs win by key), editable in ctui-settings
    like the rest (jsonedit).
  - *Filling it without writing hundreds by hand*:
    - **OpenSearch description documents**: many sites advertise one
      (`<link rel="search" type="application/opensearchdescription+xml">`
      in their HTML head), and browsers add them from there. It's XML
      with the template (`{searchTerms}`), often a suggestions URL
      (`application/x-suggestions+json`: a JSON array, typeahead for
      free) and sometimes an RSS/Atom results URL. `src/web/xml.c`
      reads it; "add a site" = paste its homepage, we discover the
      rest. Also a way to (re)check the shipped list: every entry's
      homepage re-probed by a tool, broken templates reported.
    - **Existing keyword lists** (DuckDuckGo's `!bang` list: ~13k
      templates as JSON; the user's Firefox/Zen keyword searches in the
      profile's `search.json.mozlz4`). The bang list's licence is
      unclear: an importer the user runs on their own copy, not a list
      we ship.
  - *Three levels of what "search" gives back*, per entry:
    1. **URL only** (every entry): the results page opens in the real
       browser, or in reader mode (item 4) once that exists. This alone
       covers the "hundreds" and is ~a day's work: the launcher hook
       (`gh ctui`, `!aw river`, the `? query` of "Web search" above
       with a default engine) plus the file.
    2. **Structured results where the site gives them**: an
       OpenSearch RSS/Atom results URL goes through the feed parser
       (i1) as it is; a known JSON API (the ones probed above:
       MediaWiki, Stack Exchange, AUR, HN, Open Library, ...) gets a
       small mapping (where the list is, title/url/snippet fields) in
       the entry itself rather than code, so a new JSON site is data
       too. Results shown as a list; Enter -> reader mode, `o` -> browser.
    3. **Scraped HTML results**: per-site extraction rules (a CSS-ish
       selector subset over `html.c`'s tokenizer) -- the part that
       breaks when sites change; only for sites without 1 or 2 that the
       user really wants in the TUI, allowed to break.
  - *Suggestions* (OpenSearch's JSON) as the user types in the
    launcher: one small request per pause in typing; off by default
    (every keystroke leaves the machine).
  - *Planned since 2026-09-30* as PLAN.md's i6a (the registry + the
    launcher hook, URL-only, before i5) and i6b (ctui-web's results
    view + Wiki on it); tier 2's search-only items become entries.
  - *Where it fits*: it is the "Web search" tier-1 item widened: the
    engines there (SearXNG, Marginalia, DDG html) become entries of
    this registry, and ctui-web's Search page is its results view.
    Privacy note: the query goes straight to the site (no aggregator
    in between), with our `User-Agent`, no cookies.

### Suggested shape

Two apps, one shared core:

- `src/web/` (or inside `apps/`, per deps.py): fetch-in-background,
  cache, back stack, reader-mode page view, URL/launcher hooks.
- `ctui-web`: pages like ctui-git's -- Search, Wiki, Page (a URL in
  reader mode), Gemini -- with one page view and back stack.
- `ctui-feeds`: its own binary (persistent state, the poller service,
  notifications), opening items in the same page view.

Order: net reply headers + streaming (1-2) -> feed parser + fuzz (3) ->
ctui-feeds (it pays off daily and needs the least UI invention) ->
reader mode + back stack (4, 7) -> ctui-web with Wikipedia + search ->
Gemini -> tier 2 as wanted. All of it after the mail work settles in
`plugins/net` and `src/markup`, or coordinated with it.
