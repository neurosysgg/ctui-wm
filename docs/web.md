# ctui-web

For now ctui-web is the site searches' command line: adding, removing,
importing and checking the sites the [launcher](launcher.md#site-searches)
searches (`gh ctui`, `? query`). Its pages -- a search's results in the
terminal, Wikipedia and other wikis, a web page in reader mode -- are
still to come.

```sh
ctui-web sites                      # the sites: keys, name, (yours), (? default)
ctui-web search aw river            # the URL `aw river` opens; `?` for the default
ctui-web sites add github.com       # a site's own search, found from its page
ctui-web sites add docs.rs rs       # ... under a key you pick
ctui-web sites add 'https://x.org/s?q={q}' x "X"   # one by hand
ctui-web sites remove yt            # gone from the launcher
ctui-web sites default g            # `? query` searches Google
ctui-web sites import zen           # the searches you added in Zen
ctui-web sites import firefox [PROFILE_DIR]
ctui-web sites import bangs bang.js gh aw w        # these DuckDuckGo bangs
ctui-web sites check [KEY...]       # each site searched for "test"
```

Every change goes into `~/.config/ctui-wm/sites.json` (its folder made
if needed), edited in place: your comments and layout stay, the old
file is kept as `sites.json.bak`. The next launcher popup sees it; no
reload.

## Adding a site

`sites add PAGE` fetches the page (`https://` is added when you leave it
out) and looks in its head for the search the site advertises to
browsers: `<link rel="search" type="application/opensearchdescription+xml">`,
an OpenSearch description. From that it takes the site's name, its
results URL, the charset it wants and, when it has them, its
suggestions and results-feed URLs. A description's own URL works too.

The key is the name's first word in lower case (`ArchWiki (en)` ->
`archwiki`). If a site already has that key (shipped or yours), nothing
is written and it says so: give a key of your own as the second word.
Given a key, an entry of yours under it is replaced.

A site that advertises nothing (DuckDuckGo, example.org, many small
sites) you add by hand: a URL with `{q}` where the query goes (a
browser keyword's `%s` works too), a key and optionally a name.

Some sites answer a program differently from a browser: Stack Overflow
refuses the page fetch (403), so its search can't be discovered, and
`sites check` shows crates.io failing some of the time for the same
reason. The shipped entries for both are right; in the browser they
open fine.

## Importing

- `import zen` / `import firefox` read every profile's
  `search.json.mozlz4` (`~/.config/zen/*/`, `~/.mozilla/firefox/*/`, or
  the profile folder you name) and take the search engines you added
  yourself -- the built-in ones (Google, Bing, ...) have no URL in that
  file. An engine's first alias is its key (`@gh` -> `gh`), its other
  aliases stay aliases; one without an alias gets its name's first
  word. Engines that search by POST are skipped. Bookmark keywords
  (a bookmark's URL with `%s`) aren't read.
- `import bangs FILE KEY...` takes the bangs you name from your copy of
  DuckDuckGo's bang list (`https://duckduckgo.com/bang.js`, a JSON
  array). Its licence isn't clear, so no copy ships and it isn't
  imported whole.

## Checking

`sites check` searches every site (or the keys named) for `test`, at
most one request a second per site, and prints `ok`, the HTTP status
of one that answered otherwise, or why it didn't answer. A template
gone stale shows as a 404; a site that turns programs away (403, 429)
isn't necessarily broken. The exit status is 1 if any didn't answer 2xx.
