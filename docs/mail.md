# ctui-mail: mail

`ctui-mail` is becoming a mail client for the terminal. For now it
borrows Thunderbird's accounts: it reads Thunderbird's profile
(`~/.thunderbird`, read-only) for the accounts, and Thunderbird's saved
passwords and OAuth2 tokens for signing in. Thunderbird stays the place
you sign in (and sign in again, when a provider asks). Those OAuth2
tokens only work with Thunderbird's own client id, so ctui-mail reads
that id from the Thunderbird installed on this machine: the one the
profile last ran with (its `compatibility.ini`, then that install's
`omni.ja`). None is shipped here, so Gmail and Outlook accounts need
Thunderbird installed, not only its profile. Reading and writing mail
are there:

```sh
ctui-mail            # read mail (below)
ctui-mail accounts   # the accounts, and whether each server's password
                     # or token is saved (never shown)
ctui-mail check      # log into each, count its unread mail (INBOX)
ctui-mail watch      # stay in the tray: unread counts, new mail notified
```

`--profile=DIR` reads another Thunderbird profile than the default one.
With a primary password set in Thunderbird, it's asked for on the
terminal.

## Reading

`ctui-mail` shows your accounts on the left, each with its folders
(Inbox first, then Drafts, Sent, Archive, Junk, Trash, then the rest by
name, subfolders under theirs) and their unread counts; the first
account's Inbox opens at start. On the right, the open folder's messages,
newest first: unread ones marked `●` and bright, flagged `★`, answered
`↩`, forwarded `→`; in Sent and Drafts the column shows whom it went to.
Long folders are read from the server a stretch at a time as you scroll.

Enter opens a message over the list: its headers, its attachments, then
its text. A mail sent as both HTML and plain text shows its HTML first
(`v` switches); HTML is drawn the way [ctui-web](web.md) draws a page
-- its style sheet, tables, grids, headings, lists, quotes, links; with a
`"look"` in kitty its boxes, panels and the pictures sent with it (inline
`cid:` parts) too, elsewhere as text (an image shows as its description).
Nothing is fetched from the web for it until you say so: a mail with
remote pictures or style sheets (and trackers) says how many were
blocked, and `L` asks whether to load them -- for this mail, or always
from its sender (kept, one address a line, in
`~/.local/state/ctui-mail/remote`). Without a look its colours are the
terminal's: red text stays red, faint grey text is dimmed, the rest is
plain (docs/web.md, "Colours"). Plain text
keeps its lines, quotes are coloured by level, links are picked out, a
signature is dimmed. Opening a message marks it read.

| Key | In the list | In a message |
| --- | --- | --- |
| Enter | open the message | open the selected link (web links only) |
| → / l | open the message | |
| ← / h | to the folders | back to the list |
| ↑ ↓ / j k | move | scroll (Space, b: a page) |
| Tab | to the folders (and back) | the next link (Shift+Tab: the previous) |
| u | read / unread | mark unread |
| \* or x | flag / unflag (★) | the same |
| L | | load its remote content (this mail, or always from its sender) |
| d or Delete | to Trash | the same (the next message shows) |
| e | archive | the same |
| m | move to a folder (a list: type to narrow it) | the same |
| ! | to Junk (in Junk: back to the Inbox) | the same |
| z | undo the last move | the same |
| / | search (below) | search |
| Space | mark the message (and move down) | |
| shift+↑ ↓ | mark as you go | |
| ctrl+a | mark all | |
| Esc | unmark all, then leave a search | back to the list |
| n / p | | the next (older) / previous message |
| v | | HTML / plain text |
| a / A | | the next / previous attachment |
| o | | open the attachment (with its app; a private temporary copy) |
| s | | save the attachment (ctui-files' chooser, in ~/Downloads) |
| q | quit | back to the list (Esc too) |
| F5 / g | check the folders and the open folder again | |

In the folders: ↑/↓ move, Enter or → opens a folder (on an account's
line: folds it), ← goes to the account's line. The mouse works as it
looks: a click on a folder opens it, on a message selects it (again:
opens it), on a link follows it, on an attachment selects it (again:
opens it); the wheel scrolls.

The open folder stays live: new mail, mail deleted elsewhere and flags
changed by another client show as they happen (IMAP IDLE). A connection
that dropped (sleep, network) is made again on the next action, or
within a minute while a folder is open.

What the reader has seen is kept in a header cache,
`$XDG_CACHE_HOME/ctui-mail/USER@HOST/` (`~/.cache/...`; files readable
by you only): each account's folders with their last counts, and per
folder its message list -- which messages it holds and the lines (flags,
sender, subject, date, size) shown so far. Bodies are never kept. At
start the folders and the first account's Inbox show at once from it,
also offline ("offline" in the header, the list still browsable); the
header says "updating…" while the server is asked what changed. Only
that is fetched: where the server has QRESYNC or CONDSTORE (RFC 7162)
just the messages that went and the flags that changed, elsewhere the
flags of the lines shown; new messages' lines as they scroll into view.
A folder whose server-side identity changed (UIDVALIDITY) is read again
from scratch; a folder gone from the server loses its file. Removing the
folder is always safe: it's only a cache.

## Moving, deleting, flags

`u`, `*`, `d`, `e`, `m` and `!` act on the marked messages, else on the
one under the cursor (or the one open). Several marked: `u` marks them
all read unless all are read already (then unread), `*` likewise.

- **d** moves to the account's Trash, without asking; a message open
  gives its place to the next one. Inside Trash (or on an account without
  one) it deletes for good, and asks first: that can't be undone.
- **e** archives: to the account's Archive folder, else, on Gmail, out of
  the Inbox into All Mail.
- **!** moves to Junk; inside Junk it moves back to the Inbox.
- **m** lists the account's folders: type to narrow the list, ↑/↓ and
  Enter (or a click) move there, Esc doesn't.
- **z** undoes the last move (the last 16 are kept, newest first): the
  messages go back where they were. It needs the server to say where
  they went (UIDPLUS, which all common servers have); where it doesn't,
  the status line says so.

Moved messages leave the list at once and the folders' counts follow; if
the server refuses, they come back and the status line says why. The
server does the moving (IMAP MOVE; on servers without it: copy, mark
deleted, expunge -- there, expunging takes along other messages marked
deleted in that folder, the way Thunderbird's "expunge" does).

## Searching

`/` opens a line over the list: type, Enter searches the open folder on
the server. `w` then searches every folder of the account (on Gmail: All
Mail, Junk and Trash, so nothing shows twice), with a Folder column. The
hits are newest first -- up to 1000 of one folder, 300 of each when
searching them all ("12 of 3400 found" says when there were more). Open,
flag, mark and move them as in a folder; `/` again edits the search, Esc
goes back to the folder.

| What you type | Finds |
| --- | --- |
| `anna rechnung` | both words, each in From, To, Cc or Subject |
| `"Anna Berg"` | the phrase |
| `from:anna` `to:bob` `cc:` `subject:` | in that header (`to:` is To or Cc) |
| `body:vertrag` | in the text; `text:` anywhere (headers too) |
| `is:unread` `is:read` `is:flagged` `is:unflagged` `is:answered` `is:forwarded` `is:draft` | by flag |
| `since:2026-09-01` `before:2w` `on:yesterday` | by date: YYYY-MM-DD, `today`, `yesterday`, or 3d / 2w / 6m / 1y ago |
| `larger:2M` `smaller:50k` | by size |
| `has:attachment` | mails sent as multipart/mixed (nearly all with attachments; some without) |
| `-word`, `-from:x` | not |
| `a or b` | either (the words around `or`) |

Case doesn't matter, and neither do umlauts' encoding (the search goes
to the server as UTF-8). How well words are matched is the server's:
Gmail and Outlook match whole words, most others any part of one.

## Writing

In the reader, `c` writes a new mail; with a mail open, `r` replies to
its sender, `R` to everyone it went to, and `f` forwards it. The screen
takes the reader's place: **From** (the account it goes out through:
←/→ picks another with an outgoing server), **To**, **Cc**, **Bcc**,
**Subject**, then the text.

- Addresses as you'd write them: `anna@example.org, Bob <bob@x.de>;
  "Berg, Anna" <a@b.c>` (commas or semicolons between). Bcc goes only to
  the server, never into the mail.
- Tab / Enter / ↓ go to the next field, shift+Tab / ↑ back; in the text,
  Tab indents (four spaces) and shift+Tab (or ↑ on its first line) goes
  back up.
- The text: arrows, ctrl+arrows by word, Home/End, PgUp/PgDn;
  shift with any of them selects (so does a drag), ctrl+a everything;
  ctrl+c / ctrl+x copy or cut it (to the terminal's clipboard), the
  terminal's own paste (ctrl+shift+v) types it in; ctrl+w / ctrl+Backspace
  a word back, ctrl+k to the line's end; ctrl+z undo, ctrl+y or
  ctrl+shift+z redo. Long lines wrap on screen and go out as written
  (one line per paragraph).
- **ctrl+Enter sends** (without a subject, it asks first). The status
  line says whether the server took it and in how many recipients; one
  it refused is named, and nothing went out then (fix it, send again).
- **Esc** closes: keep it as a draft, throw it away, or go on writing.

A reply starts with the original quoted below "On DATE, NAME wrote:"
(`> ` before each line), its subject "Re: " (once), and goes to its
Reply-To, else its sender -- to the others too with `R`, you left out. A
forward carries the original's headers and text (not its attachments,
yet). Once sent, a reply marks the original answered (`↩`), a forward
forwarded (`→`).

Sending goes through the account's outgoing (SMTP) server as
Thunderbird knows it: TLS from the start (465) or STARTTLS (587) -- a
server that should offer STARTTLS and doesn't gets nothing -- with the
saved password or the OAuth2 token (Gmail, Outlook). The mail is plain
text in UTF-8. A copy goes to the account's Sent folder, except where
the server files one itself (Gmail, Outlook) or Thunderbird's identity
says not to keep one.

While you write, the mail is kept as a draft a few seconds after you
stop typing, in `$XDG_STATE_HOME/ctui-mail/drafts/` (files readable by
you only). It's gone once the mail is sent or thrown away. One left
behind (the tab closed, ctui-mail quit, a crash) is offered back at the
next `c`: go on with it, throw it away, or later.

## The watcher

`ctui-mail watch` keeps one connection per account open and lets the
server tell it about new mail (IMAP IDLE; a server without IDLE is asked
every 3 minutes). Its tray icon:

- is hidden while there's no unread mail (a tray that shows passive
  items still shows it),
- shows while there's unread mail, or an account fails,
- asks for attention when new mail comes, until you click it.

Its tooltip and menu list each account's unread count, or what's wrong
with it and when it tries again. A click on the icon, the menu's **Open
ctui-mail** and a notification's own click open the reader (in a tab of
ctui-wm's terminal zone, else in a terminal of the desktop's); a middle
click, or the menu's **Check now**, looks again at once; **Quit** ends
it. Every new mail brings a
notification with its sender and subject (a few at once: one
notification listing them). New means new since the watcher started:
mail that was unread before isn't announced, mail that came while it was
reconnecting is.

It reconnects by itself: after an error (waiting 5 s, then longer, up to
5 minutes), after the machine resumes from sleep, and every 25 minutes
it renews its IDLE. It reads each account's secret once at start and
keeps it in memory (not on disk; the process can't be core-dumped); OAuth2
access tokens are fetched as needed and never written anywhere either.
It uses about 5 MB.

One runs per session. To start it with every session, install its autostart
entry (systemd starts XDG autostart entries under ctui-wm, as any other
desktop does), with the full path filled in:

```sh
make install-autostart WATCHERS=ctui-mail
```

(Without `WATCHERS=` it installs both watchers', ctui-mail's and
ctui-feeds'.) The entry gets the installed binary's full path: systemd
starts the autostart entries with a PATH of only `/usr/local/bin:/usr/bin`,
so a bare `ctui-mail` in `~/.local/bin` would be skipped at login
(`journalctl --user -b | grep autostart-generator` says "Exec binary ...
does not exist").
