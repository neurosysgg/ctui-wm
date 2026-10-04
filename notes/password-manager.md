# A password manager: recon

Session 75 (2026-09-27), recon only, not planned yet. The question (the
user's): is there an easy way to use Mozilla's password store / Firefox
Sync for a ctui-wm password manager? And, as a bonus, iCloud?

Sources: the live machine (the user runs **Zen**), ffsclient's repo and
issues, Mozilla's docs (links at the end). Facts that could not be
checked are marked **unverified**.

## The decision

A plugin (`plugins/pass.so`, name open) that reads the **local profile
of a Firefox-based browser**; the browser is a declared dependency and
its Sync does the syncing. Sync, 2FA, sign-in confirmation and the
record format all stay the browser's problem. Talking the Sync protocol
directly comes later as a **sub-plugin / second backend** ("ffsync"),
for what the local profile can't do (below).

## The local profile (backend 1)

What's on this machine:

- Zen keeps its profiles in `~/.config/zen/` (not `~/.zen`, not
  `~/.mozilla/firefox`). The profile in use is the `[Install<hash>]`
  section's `Default=` (`schspqgw.Default (release)`), **not** the
  `Default=1` profile (an unused `xppdaf8b.Default Profile`): discovery
  has to read the `Install` section first.
- In it: `logins.json` (~160 KB, rewritten by Sync the same day),
  `key4.db` (the NSS key database, SQLite), `signedInUser.json` (Sync
  signed in), `logins-backup.json`.
- System `nss` 3.130 is installed.
- Other roots worth probing: `~/.mozilla/firefox`,
  `~/.config/mozilla/firefox` (newer Firefox, XDG), `~/.zen`,
  `~/.librewolf`, flatpak `~/.var/app/<id>/...`.

How to read it:

- Decrypt with NSS rather than reimplementing key4.db: `NSS_Init` the
  profile read-only (`NSS_INIT_READONLY`, `sql:` prefix), the internal
  key slot, `PK11_NeedLogin` / `PK11_CheckUserPassword` if a primary
  password is set (then ask for it: the prompt popup), then
  `PK11SDR_Decrypt` on each entry's base64 `encryptedUsername` /
  `encryptedPassword`. NSS absorbs format changes (Firefox moved these
  from 3DES to AES-256-CBC recently -- **unverified** which version) and
  the primary password. libnss3 is linked by the plugin only, the way
  lock.so keeps PAM/freetype out of every zone process.
- `logins.json` is replaced by rename: inotify on the directory, reload
  on change = Sync's updates show up live.
- Reading `key4.db` while the browser holds it open: firefox_decrypt
  does this routinely; **unverified** here.
- Whether a primary password is set on the user's profile: not checked.

What it doesn't give (accepted, the user: "fine"):

- **Read-only.** Writing `logins.json` behind a running browser gets
  overwritten, and never synced. Edits happen in the browser
  (`about:logins`) -- or through backend 2.
- **As fresh as the browser's last sync**: only the browser syncs.
- The format is internal, not an API (stable for years; NSS covers most
  of the risk).
- Secret hygiene is ours: decrypt on demand only, `explicit_bzero`
  after, clear the clipboard on a timeout.

## Firefox Sync directly (backend 2, the sub-plugin, later)

What it adds: writes, and no browser needed. The protocol:

1. Sign in to the Mozilla account (onepw: PBKDF2 + HKDF stretch the
   password into an auth hash and an unwrap key; the password itself is
   never sent). Possibly an email confirmation or a TOTP code.
2. `/account/keys` (key fetch token, Hawk) -> `kB` -> the sync key
   (HKDF).
3. An OAuth token for the `oldsync` scope -> the tokenserver -> Hawk
   credentials + a storage URL.
4. `storage/crypto/keys`, then the `passwords` collection: AES-256-CBC
   + HMAC-SHA256 records; writes are encrypted records too.

In C: libcurl, Hawk signing, HKDF, PBKDF2, AES-CBC/HMAC (OpenSSL);
roughly 1-2k lines (a guess).

Or wrap **ffsclient** (Mikescher/firefox-sync-client, Go, no deps, AUR
`ffsclient-bin`): passwords list/get/create/update/delete, JSON/CSV
output, TOTP, custom auth/token servers; v1.10.0 on 2026-06-14, alive.
The same subprocess pattern as ctui-git.

Risks (either way):

- **Sign-in is fragile.** Mid-2026 logins failed with HTTP 406: Fastly's
  anti-bot on the accounts API (ffsclient #21). v1.10 fixed it by
  solving Fastly's JS challenge cookie -- which Mozilla/Fastly can change
  again. Whether the storage requests (after sign-in) are challenged
  too: **unverified**.
- The sign-in confirmation mail's link is dead (`confirm.` subdomain;
  drop it and it works, ffsclient #20).
- ffsclient takes the password on argv (visible in `ps`) and keeps the
  session with the sync keys in a plain file
  (`~/.config/firefox-sync-client.secret`): pass the password another
  way, keep the session under the runtime dir or behind the lock.
- Cache the session, never the password.

## Rejected

- **mozilla/application-services** (Rust `fxa-client` + `sync15` +
  `logins`): the real implementation (Firefox Android/iOS), but only
  Kotlin/Swift bindings (UniFFI) and an OAuth web flow with registered
  client ids. Heavy Rust for little.
- **Self-hosting** (syncstorage-rs + our own accounts server): Mozilla's
  sync servers don't trust a third-party accounts server, so both would
  be needed. Only if leaving Mozilla altogether.

## iCloud

No Linux route. iCloud Keychain is end-to-end encrypted; joining it
needs a trusted Apple device's approval over an undocumented protocol.
Apple's only non-Apple client is iCloud for Windows + its browser
extension (Windows only); pyicloud and friends don't reach the keychain.

What works instead goes the other way:

1. Make Firefox Sync the one store and use it on the iPhone too:
   Firefox for iOS as the AutoFill provider (Settings -> Passwords ->
   AutoFill; **unverified** on current iOS). The phone fills from the
   store Zen syncs and ctui-wm reads.
2. One-off: export a CSV from Apple's Passwords app, import it into
   Zen, then 1.

Keeping both live means a third-party bridge; not worth it.

## Links

- https://github.com/Mikescher/firefox-sync-client (issues #20, #21)
- https://github.com/mozilla/application-services
- https://mozilla-services.readthedocs.io/en/latest/howtos/run-fxa.html
- https://www.codejam.info/2021/08/scripting-firefox-sync-lockwise-existing-clients.html
  (the protocol and its pitfalls: BrowserID gone, unblock-code mails,
  `reason: 'login'`)
- https://github.com/unode/firefox_decrypt (the NSS route, in Python)

## Plan (session 148, the user's calls)

The user (session 148): this next, **ctui-web the first consumer**.
Decided:

- **Zen live now, our own vault later**: backend 1 reads Zen's profile
  as above (read-only, Zen syncs, about:logins edits); an own encrypted
  vault (imported from Zen, editable, logins saved from ctui-web) comes
  later as a second backend behind the same slot.
- **ctui-web offers, a key fills**: nothing is filled without a key.
- **Secrets in each app**: the consumer loads the plugin, decrypts on
  demand, asks for a primary password once per run if there is one. An
  agent (unlock once per session) comes with the system-wide manager.

What's there already (sessions 91-93, 140): plugins/moz -- profile.c
(installs.ini / profiles.ini, Zen's `[Install]` default), logins.c
(origin, realm, the two encrypted values), keydb.c (NSS read-only in its
own context, unlock, SDR decrypt), the `moz` slot; ctui-mail's vault.c
uses them for Thunderbird. ctui-web: forms with POST, password fields
drawn as ••••, fields typed in place, the page's input / change
listeners, the cookie box (`K`) as the model for a site's box.

### Steps

pw0-pw2 built in session 148 (HISTORY.md); as planned, except: the
pass slot's find() itself returns 1 for the primary password (no
separate "locked" call), `ctui-web passwords` names the store (opt-in),
and a fill's user name field is any text / email / tel input before the
password field in its form.

- **pw0. Recon** (credential files: the user's own `!` command, no
  secrets printed): how many logins Zen has, how many carry
  `formSubmitURL` / `httpRealm` / `usernameField` / `passwordField`,
  origins with more than one login, whether a primary password is set
  and key4.db reads while Zen runs (ctui-mail's Thunderbird: none, yes).
- **pw1. The `pass` slot** (plugin.h, appended): a store of logins any
  backend fills, moz.so's over a browser profile first.
  `open(source)` (a root `~/.config/zen` / `~/.mozilla/firefox` or a
  profile dir: 0, 1 = primary password first, -1), `unlock()`,
  `find(origin, action)` -> the matching logins (id, origin, form
  action, realm, user name decrypted, the field names), `secret(id)`
  (a new string, bzero'd by the caller), `close()`. logins.c grows
  `formSubmitURL`, `usernameField`, `passwordField`, `guid`,
  `timeLastUsed` (fuzz case `logins`). Matching like Firefox: the
  page's origin exact (scheme, host, port), an http login offered on
  https too, never the other way; a stored action's origin has to be
  the form's. Origins are plain text in logins.json, so *whether* a
  site has logins needs no NSS: only the user names and the password
  do (NSS loaded on the first `p`, not per page). logins.json is
  replaced by rename: re-read when its mtime changes.
- **pw2. ctui-web fills** (the first consumer): a page (or frame) with
  a visible password field in a form, on an origin with logins, shows
  ` ◆ 2 logins · p ` in the status bar; `p` (free; ctrl+l is the
  address bar) opens a box like the cookies' `K`: the user names,
  newest used first (one: filled at once). Filling sets the user field
  (by `usernameField`'s name, else the text / email input before the
  password one, Firefox's guess) and the password field as typed
  values, with their input / change events, never submits. Refused
  and said: a cross-origin frame, an http page (unless the login is
  http's own: br_privacy's warning), a form posting to another origin
  than the stored action. A primary password asked in a masked box,
  once per run. To check: a filled value never reaches disk (the
  recent file, the dev console's edit log shown, a saved page).
  Headless: a fake profile (tools/: logins.json + a key4.db made with
  NSS's certutil, a known primary password) and a local login page.
- **pw3. Later** (each its own decision): `ctui-pass` (list, search,
  copy with a clipboard timeout) and the system-wide manager / agent;
  ctui-mail onto the `pass` slot; our own vault as backend 2 (import
  from Zen, saving from ctui-web); Firefox Sync direct as above.
