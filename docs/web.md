# ctui-web

ctui-web shows web pages in the terminal, in reader mode (the article,
without the site around it), and is the site searches' command line:
adding, removing, importing and checking the sites the
[launcher](launcher.md#site-searches) searches (`gh ctui`, `? query`).
A search's results as a list and the wikis are still to come.

## Reading a page

```sh
ctui-web https://lwn.net/Articles/1000000/   # that page
ctui-web archlinux.org/news                  # https:// is added
ctui-web open gh river                       # words: a site search (here GitHub's)
ctui-web open terminal colours               # ... the default site's (`? ...`)
ctui-web                                     # the address bar, waiting
```

At the top, back, forward and reload (stop while a page comes) and the
address; below, the page; at the bottom, the page's title, or where the
selected link goes. With a `"look"` in the config (the same as the
zones'), all of it is drawn in it: the buttons as the look draws them,
the page on the look's sunken field, links, headings and bullets in its
accent (lightened until it reads on the field), the selected link as a
selection. Without one, the app colours.

**Reader mode** (on; `r` switches): the page's content only -- its
`<article>` if it has exactly one, else `<main>`, else the block holding
the most paragraph text (with the blocks beside it that score close) --
without navigation, sidebars, footers, forms and buttons, share bars and
comment sections. The page's title comes first when the content has no
heading of its own. `r` shows the whole page from the same copy, no
fetch. Images show as their description (`[a cat]`).

Links are followed inside ctui-web: relative ones against where the page
came from after redirects (and its `<base>`), `#name` ones scroll there
(an HTML `id`, a markdown heading's GitHub name). Each page keeps its
place (the first line shown, the selected link): back and forward put
you where you were, from the copy kept of the last pages, no fetch.
What isn't a page (a PDF, an image, `mailto:`) opens outside with `o`.
Pages go through the same cache as feeds (`~/.cache/ctui-wm/web`): one
that is still fresh opens without the net. Markdown and plain text are
shown as such (a README's `.md` by its type or name).

| Key | |
| --- | --- |
| Tab / Shift+Tab | the next / previous link (a click selects one too) |
| Enter | follow the selected link |
| ⌫ / Alt+← | back |
| Alt+→ | forward |
| ↑ ↓ / j k, PgUp PgDn, Space, Home End | scroll (the wheel too) |
| r | reader mode on / off |
| o | open the selected link (else the page) in your browser |
| y | copy the selected link (else the page's URL) |
| ctrl+l / g / F6 | the address bar: a URL, a host (`lwn.net`), `KEY words` for a site search, other words for the default site's (Enter goes, Esc back) |
| ctrl+r / F5 | fetch the page again (past the cache) |
| Esc | stop a page coming |
| q | quit |

## Site searches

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
