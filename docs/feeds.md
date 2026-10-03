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
ctui-feeds import subscriptions.csv  # keep YouTube's (Google Takeout)
ctui-feeds export [FILE.opml]    # the subscriptions as OPML (stdout)
ctui-feeds follow SERVICE LIST ACCOUNT  # keep a service's list subscribed
ctui-feeds unfollow SERVICE LIST ACCOUNT
ctui-feeds lists                 # the lists kept (and the ones there are)
ctui-feeds sync                  # sync every list now
```

What `add` (and `a` in the reader) takes:

- a feed's URL: `https://archlinux.org/feeds/news/`
- a site's page: the feed it names is found (`https://blog.example.org`)
- `@user@host`: a Mastodon account's public posts
  (`@Gargron@mastodon.social`)
- a service's page, turned into its feed (below): a GitHub repository
  (`github.com/neovim/neovim`: its releases; `.../tags` or
  `.../commits/BRANCH`: those) or user (`github.com/torvalds`: their
  activity); a YouTube channel (`youtube.com/@name`, `@name`,
  `.../channel/UC...`, or the id alone) or playlist (a URL with
  `list=`: its videos); a SoundCloud artist (`soundcloud.com/name`:
  their tracks)
- without `https://` it's added for you; `feed://` links work too

Some feeds worth knowing: a YouTube channel is
`https://www.youtube.com/feeds/videos.xml?channel_id=ID` (what `@name`
turns into), Hacker News `https://news.ycombinator.com/rss`.

A SoundCloud artist's feed carries only what they let into it: many
have none there (of 198 artists one account followed, 107 had an empty
feed), so an artist can be subscribed and still show nothing.

## Reading

On the left: **All**, **Starred**, then your feeds (those in a folder
under it, with the folder's count), each with its unread count; a `!`
marks a feed whose last fetch failed (select it to see why). On the
right, the chosen one's items, newest first, across feeds: unread ones
marked `●` and bright, starred `★`, ones with a sound file (a podcast
episode) `♪`, `↓` while it downloads, `♫` once it's downloaded.

Enter opens an item over the list: its title, feed, author, date, link,
then its text, drawn as ctui-web draws a page at the item's link (with a
`"look"` in kitty its pictures fetched and shown, its boxes and tables
drawn; elsewhere as text, images as their description). Opening an item marks it read. When
the feed carries no text (only a link), Enter fetches the linked page and
shows that instead, in reader mode (Enter again: back); `o` opens it in
your browser.

A link in the item's text (Tab to it, Enter, or a click) opens in the
same page view as [ctui-web](web.md#reading-a-page)'s: reader mode (`r`
switches), links followed there, ⌫ / Alt+← back and Alt+→ forward
through the pages (back from the first: the item's text again), F5 /
ctrl+r fetch the page again, `o` / `y` open or copy the selected link
(else the page's), `q` / Esc / ← back to the item's text. With a `"look"`
in the config, the item and its pages are drawn in it -- pictures,
iframes and frames as in ctui-web.

| Key | In the list | In an item |
| --- | --- | --- |
| Enter | open the item | the selected link (in the page view); none selected: the linked page |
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
| P | play its episode (downloaded first) | the same |
| D | download its episode | the same |
| d | delete its download (or stop it) | the same |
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

### Episodes

An item with a sound file (a podcast's episode) says so on its Media
line: the file's type and size, and whether it's downloaded. `D`
downloads it, with its progress on that line; `P` plays it, downloading
it first if it isn't yet (it plays once it's there). Playing opens it in
ctui-audio in a new tab of the terminal zone (in this terminal outside
ctui-wm) for what that reads -- mp3, Ogg/Opus, FLAC, WAV -- and anything
else (M4A/AAC, video) in your default app for it. `d` deletes the
download, or stops one still running.

Downloads go to `~/.cache/ctui-feeds/media/` (`$XDG_CACHE_HOME`), a file
per episode. One broken off (the net went away, ctui-feeds quit) goes on
from where it stopped the next time, when the server allows it. The
folder keeps up to 2 GB: after each download, the ones played or
downloaded longest ago go first.

## Services and their lists

Some sites keep a list of what you follow there: the repositories you
starred on GitHub, the people you follow. ctui-feeds can keep such a
list subscribed: every entry becomes a feed in a folder of its own, and
the list is synced once a day (by the watcher, or `s` / `ctui-feeds
sync` now):

- an entry the list gained is subscribed into its folder (the watcher
  says so: "2 new follows: GitHub starred: you")
- one it lost stays subscribed, marked `×` on the left and "no longer
  in it" in the list, for you to remove (`d`) or keep; nothing
  disappears on its own
- one you unticked when adding the list, or removed later, is never
  subscribed again, whatever the list does

The lists there are, so far:

| Service | List | Its entries become | Account |
| --- | --- | --- | --- |
| `github` | `starred` | each starred repository's releases | a GitHub user name |
| `github` | `following` | each followed user's activity | a GitHub user name |
| `youtube` | `subscriptions` | each channel's videos | the path of Takeout's `subscriptions.csv` |
| `soundcloud` | `following` | each followed artist's tracks | a SoundCloud user name |

GitHub's lists are read without a login: its API allows 60 calls an
hour that way (a sync is one per hundred entries, and one that finds the
list unchanged doesn't count).

YouTube shows your subscriptions only to you, logged in; Google Takeout
exports them (takeout.google.com: "YouTube and YouTube Music", only
"subscriptions" ticked is enough): `subscriptions.csv`, inside
`Takeout/YouTube and YouTube Music/subscriptions/`. `ctui-feeds import
subscriptions.csv` keeps it as a list (into `YouTube` unless
`--folder=` says otherwise); its sync reads the file again, so a newer
export saved over it brings the channels you subscribed to since, and
marks the ones you left.

SoundCloud's list comes through the API its own web app uses, which is
unofficial: it wants the app's client id, which ctui-feeds finds in the
app's scripts, keeps (`services.json` in the state folder) and looks up
again when SoundCloud stops taking it. It can break when SoundCloud
changes its app; the list's sync then fails and says so.

In the reader, **Services** at the bottom of the left side shows the
lists kept (their folder, how many feeds, the last sync) and, below them,
what there is to add. The single feeds come first: "GitHub · A
repository's commits" (or releases, or tags) asks which repository
(`owner/repo`, or its URL), then the folder -- the one your last GitHub
feed went into, else `GitHub` -- and subscribes it; "A user's activity"
the same with a user name. For a list, Enter on its "Add" row asks whose list, fetches
it and shows every entry ticked (already subscribed ones marked `✓`):
Space unticks one, `*` ticks all or none, Enter asks for the folder
(`GitHub starred` unless you say otherwise) and subscribes. A list's own
page (Enter on it, or its row on the left) shows its entries and their
state; Enter on one shows its feed, `d` removes that feed, `s` syncs now,
`x` stops keeping the list (its feeds stay). On the left, `s` on a list
syncs it (on Services: all of them), `d` stops keeping it.

From a shell, `ctui-feeds follow github starred USER --folder=Stars`
adds a list with every entry (no preview); `lists` shows the lists and
the entries they lost.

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
that long (a week at most), and so are its other feeds: nothing goes to
that host until then. Reddit does that to anything without a login
after a request or two. Requests to one host are spaced a quarter of a
second apart (GitHub's API a second), so a folder of fifty GitHub feeds
takes a few seconds rather than fifty requests at once.

## The watcher

`ctui-feeds watch` checks every feed when it's due, in the background,
and puts a feed icon in the tray:

- the icon is grey with nothing unread, orange with something, and asks
  for attention after new items came (a click, or opening the reader,
  settles it)
- its tooltip: how many are unread in how many feeds, failing ones, the
  next check
- a notification per list that gained entries (they're subscribed and
  fetched right away)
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
make install-autostart WATCHERS=ctui-feeds
```

(Without `WATCHERS=` it installs both watchers', ctui-mail's and
ctui-feeds'.) The entry gets the installed binary's full path: systemd
starts the autostart entries with a PATH of only `/usr/local/bin:/usr/bin`,
so a bare `ctui-feeds` in `~/.local/bin` would be skipped at login
(`journalctl --user -b | grep autostart-generator` says "Exec binary ...
does not exist").

Its log is `~/.local/state/ctui-wm/apps/feeds.log`.

## What's kept

Everything lives in `~/.local/state/ctui-feeds/` (`$XDG_STATE_HOME`):
`feeds.json` holds the subscriptions (URL, your name for it, its folder;
fine to edit by hand while ctui-feeds isn't running), `items/` a file
per feed with its items and what you marked, `lists.json` the services'
lists kept and every entry each has had (followed, no longer in it, or
dismissed). An item stays as long as
its feed still lists it; after that, starred ones stay for good and the
others for 90 days (500 per feed at most; of a feed longer than that --
big podcasts list thousands of episodes -- only the newest 500 are read
at all). Two ctui-feeds running at once
(and the watcher) share the files safely: each save merges what the
other wrote, and each follows the other's writes.
