# ctui-feeds: feeds

`ctui-feeds` reads RSS, Atom and JSON Feed subscriptions in the
terminal: blogs, news sites, YouTube channels, GitHub releases, podcasts,
Mastodon accounts, anything that has a feed. No account anywhere; the
feeds are fetched straight from their sites.

```sh
ctui-feeds                       # read the feeds (below); --folder=NAME
                                 # or --feed=URL starts on that one
ctui-feeds watch                 # stay in the tray: checks, notifications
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

A feed is fetched every 30 minutes; at start, the reader fetches those
that are due, and `r` and `R` fetch now. Fetches go through a cache
(`~/.cache/ctui-wm/web`, shared with ctui-wm's other web pieces): a
feed's server is asked "changed since?" (ETag / Last-Modified), so an
unchanged feed costs a few bytes, and a server that says how long its
feed stays fresh isn't asked again before then. When a feed can't be
reached, the last copy is shown and the feed is marked `!` ("offline").

A feed that keeps failing is tried less often: the interval doubles with
each failure in a row, up to 2 hours while the net is the problem (you
were offline) and up to a day when its server answers with an error or
something that isn't a feed (a feed that moved or died). Selecting it
says so ("failed 5 times, next try in 8 h"); `r` tries it now anyway.
A server that says "too many requests, come back in N" is left alone
that long (a week at most). Reddit does that to anything without a
login after a request or two.

## The watcher

`ctui-feeds watch` checks every feed when it's due, in the background,
and puts a feed icon in the tray:

- the icon is grey with nothing unread, orange with something, and asks
  for attention after new items came (a click, or opening the reader,
  settles it)
- its tooltip: how many are unread in how many feeds, failing ones, the
  next check
- a notification per feed with new items ("3 new: Arch Linux news", the
  newest titles), or one for all of them when more than three feeds
  brought some; its "Open" opens the reader on that feed
- its menu: All and each folder with their unread counts (a click opens
  the reader there), how many feeds are failing, Open ctui-feeds, Check
  now, Quit; the middle click checks now too

A feed's first fetch never notifies (its whole backlog would be "new").
The reader opens in a tab of the terminal zone, or, outside ctui-wm, in
the first terminal found (`xdg-terminal-exec`, kitty, foot, xterm).
What you read in the reader comes back to the icon at once, and the
reader shows what the watcher fetched while it's open (both follow the
files). After a suspend it looks again once the machine is back.

Between checks it holds the subscriptions and their counts only (about
5 MB, one thread); a check reads a feed's items, merges, writes, and
lets them go. One runs per user; a second one says so and exits. To
have it start with the session:

```sh
cp contrib/ctui-feeds-watch.desktop ~/.config/autostart/
```

Its log is `~/.local/state/ctui-wm/apps/feeds.log`.

## What's kept

Everything lives in `~/.local/state/ctui-feeds/` (`$XDG_STATE_HOME`):
`feeds.json` holds the subscriptions (URL, your name for it, its folder;
fine to edit by hand while ctui-feeds isn't running), `items/` a file
per feed with its items and what you marked. An item stays as long as
its feed still lists it; after that, starred ones stay for good and the
others for 90 days (500 per feed at most). Two ctui-feeds running at once
(and the watcher) share the files safely: each save merges what the
other wrote, and each follows the other's writes.
