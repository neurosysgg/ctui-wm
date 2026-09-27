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
