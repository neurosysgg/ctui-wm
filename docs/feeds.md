# ctui-feeds: feeds

`ctui-feeds` reads RSS, Atom and JSON Feed subscriptions in the
terminal: blogs, news sites, YouTube channels, GitHub releases, podcasts,
Mastodon accounts, anything that has a feed. No account anywhere; the
feeds are fetched straight from their sites.

```sh
ctui-feeds                       # read the feeds (below)
ctui-feeds add URL               # subscribe (--folder=NAME puts it in one)
ctui-feeds remove URL            # unsubscribe
ctui-feeds list                  # the subscriptions: unread, last check
ctui-feeds refresh               # fetch every feed now
ctui-feeds import FILE.opml      # subscribe to another reader's feeds
ctui-feeds export [FILE.opml]    # the subscriptions as OPML (stdout)
```

What `add` (and `a` in the reader) takes:

- a feed's URL: `https://archlinux.org/feeds/news/`
- a site's page: the feed it names is found (`https://blog.example.org`)
- `@user@host`: a Mastodon account's public posts
  (`@Gargron@mastodon.social`)
- without `https://` it's added for you; `feed://` links work too

Some feeds worth knowing: a YouTube channel is
`https://www.youtube.com/feeds/videos.xml?channel_id=ID`, a GitHub
repo's releases `https://github.com/OWNER/REPO/releases.atom` (or
`commits.atom`, `tags.atom`), Hacker News `https://news.ycombinator.com/rss`.

## Reading

On the left: **All**, **Starred**, then your feeds (those in a folder
under it, with the folder's count), each with its unread count; a `!`
marks a feed whose last fetch failed (select it to see why). On the
right, the chosen one's items, newest first, across feeds: unread ones
marked `●` and bright, starred `★`, ones with a sound file `♪`.

Enter opens an item over the list: its title, feed, author, date, link,
then its text (the feed's HTML drawn as text; nothing is fetched for it,
images show as their description). Opening an item marks it read. When
the feed carries no text (only a link), Enter fetches the linked page and
shows that instead (Enter again: back); `o` opens it in your browser.

| Key | In the list | In an item |
| --- | --- | --- |
| Enter | open the item | the selected link; no link selected: the page |
| → / l | open the item | |
| ← / h | to the feeds | back to the list |
| ↑ ↓ / j k | move | scroll (Space, b: a page) |
| Tab | to the feeds (and back) | the next link (Shift+Tab: the previous) |
| m | read / unread | mark unread |
| M | every item shown marked read | |
| s | star / unstar | star / unstar |
| o | open the item in the browser | the same |
| y | copy its link | copy the selected link (else the item's) |
| n / p | | the next (older) / previous item |
| / | filter: items whose title or feed has these words (Esc clears) | |
| a | add a feed (into the folder selected on the left) | |
| r | fetch this item's feed again | the same |
| R / F5 | fetch every feed again | the same |
| q | quit | back to the list (Esc too) |

In the feeds: ↑/↓ move, Enter or → shows the row's items, ← on a feed in
a folder goes to its folder, and on a folder (or Space) folds it. On a
feed: `e` renames it (empty: the feed's own name), `f` moves it to a
folder (a new name makes one; empty: none), `d` unsubscribes (asked
first; its items go too, starred ones included). `r` there fetches the
selected feed, or a folder's feeds. The mouse works as it looks: a click
on a feed shows it, on a folder's arrow folds it, on an item selects it
(again: opens it), on a link follows it; the wheel scrolls.

## Fetching

At start, the feeds not fetched in the last 30 minutes are fetched; `r`
and `R` fetch now. Fetches go through a cache
(`~/.cache/ctui-wm/web`, shared with ctui-wm's other web pieces): a
feed's server is asked "changed since?" (ETag / Last-Modified), so an
unchanged feed costs a few bytes, and a server that says how long its
feed stays fresh isn't asked again before then. When a feed can't be
reached, the last copy is shown and the feed is marked `!` ("offline").

A background poller with a tray icon and a notification for new items
is the next step (`ctui-feeds watch`, not there yet).

## What's kept

Everything lives in `~/.local/state/ctui-feeds/` (`$XDG_STATE_HOME`):
`feeds.json` holds the subscriptions (URL, your name for it, its folder;
fine to edit by hand while ctui-feeds isn't running), `items/` a file
per feed with its items and what you marked. An item stays as long as
its feed still lists it; after that, starred ones stay for good and the
others for 90 days (500 per feed at most). Two ctui-feeds running at once
(or the poller later) share the files safely: each save merges what the
other wrote.
