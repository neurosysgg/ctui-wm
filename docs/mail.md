# ctui-mail: mail

`ctui-mail` is becoming a mail client for the terminal. For now it
borrows Thunderbird's accounts: it reads Thunderbird's profile
(`~/.thunderbird`, read-only) for the accounts, and Thunderbird's saved
passwords and OAuth2 tokens for signing in. Thunderbird stays the place
you sign in (and sign in again, when a provider asks). The reader and
writing mail come later; what's there:

```sh
ctui-mail accounts   # the accounts, and whether each server's password
                     # or token is saved (never shown)
ctui-mail check      # log into each, count its unread mail (INBOX)
ctui-mail watch      # stay in the tray: unread counts, new mail notified
```

`--profile=DIR` reads another Thunderbird profile than the default one.
With a primary password set in Thunderbird, it's asked for on the
terminal.

## The watcher

`ctui-mail watch` keeps one connection per account open and lets the
server tell it about new mail (IMAP IDLE; a server without IDLE is asked
every 3 minutes). Its tray icon:

- is hidden while there's no unread mail (a tray that shows passive
  items still shows it),
- shows while there's unread mail, or an account fails,
- asks for attention when new mail comes, until you click it.

Its tooltip and menu list each account's unread count, or what's wrong
with it and when it tries again. A click, or the menu's **Check now**,
looks again at once; **Quit** ends it. Every new mail brings a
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

One runs per session. To start it with every session, copy its autostart
entry (ctui-wm runs XDG autostart entries, and so does any other desktop):

```sh
cp contrib/ctui-mail-watch.desktop ~/.config/autostart/
```
