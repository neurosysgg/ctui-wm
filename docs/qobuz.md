# ctui-qobuz

`ctui-qobuz` fetches the music you have **bought** on Qobuz into a
folder of your own. It is a command-line tool only; there is no screen.

## The line it keeps

- **Purchases only.** It lists and downloads what your account has bought,
  in the best format you ask for and that Qobuz sells it in. It does not
  download streams, and it does not touch DRM. Nothing here plays the
  catalogue.
- **Your keys, your account.** ctui-qobuz ships no Qobuz keys and fetches
  none. The app id, secret and private key it signs with are yours to hold,
  for example a partner key Qobuz issued to you. Nothing in this repo
  derives them. Signing in goes through Qobuz's own login page in your
  browser.
- What you download is under Qobuz's terms for your purchases, as it would
  be through their own app.

## Use

```sh
ctui-qobuz login        # prints an address: sign in there, paste back where the browser lands
ctui-qobuz whoami       # who's signed in, and their subscription
ctui-qobuz purchases    # what's been bought
ctui-qobuz sync --dry-run
ctui-qobuz sync         # the purchases not fetched yet, into music_dir
ctui-qobuz logout
```

## Settings

`~/.config/ctui-wm/qobuz.json` (or the file `$CTUI_WM_QOBUZ` names),
written by hand:

```json
{
  "app_id": "...", "app_secret": "...", "private_key": "...",
  "music_dir": "~/Music/Qobuz",
  "format": 27,
  "redirect_url": "http://localhost/"
}
```

`format` is the best one wanted: 27 is FLAC 24 bit up to 192 kHz, 7 is 24
bit up to 96 kHz, 6 is CD quality and 5 is MP3. The session lives in
`$XDG_STATE_HOME/ctui-qobuz/session.json` with mode 0600.

## Without an account

To try it with no account, run against a fake server:
`tools/qobuz_fake.py conf DIR --port N` writes a qobuz.json with made-up
keys, and `tools/qobuz_fake.py serve --port N` serves the fake (the code
`good` signs in).
