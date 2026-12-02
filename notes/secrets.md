# A secret store of our own

Session 354 (2026-12-02), a study only, nothing built. The user's question,
asked while the Plasma packages were being removed: KWallet is the
last piece of KDE that still does a job in the session. What would it mean
to replace it with our own store? Earlier rulings: notes/STACK.md row 17 rated the
secret service "**don't**" write. Its KDE-replacement table had "oo7 or
gnome-keyring with PAM unlock; **migrate** `kdewallet` ... an evening,
carefully", and it named the wallet migration "the riskiest step" of a
KDE-free session. PLAN.md's OAuth item (feeds) and ctui-wm-integrations.md
already put tokens "in the secret store".

## What's there today (measured on the live machine)

- `ksecretd` (kwallet 6, Qt, ~48 MB RSS) owns `org.freedesktop.secrets`,
  `org.kde.secretservicecompat` and the Secret *portal* backend
  (`org.freedesktop.impl.portal.desktop.kwallet`). It starts from
  `pam_kwallet5` in greetd's PAM stack (`auto_start force_run`,
  docs/login.md). The login password is handed over by
  `/usr/lib/pam_kwallet_init` in river's init.
- `kwalletd6` is the **native** KWallet API (`org.kde.kwalletd6`, also
  answers as kwalletd/kwalletd5). It is D-Bus activated: today it started 20 minutes after
  login, so some client still uses that API.
- Both daemons keep everything in one wallet, `~/.local/share/kwalletd/kdewallet.kwl` (14.5 KB,
  Blowfish, key from the login password + `kdewallet.salt`). Next to it is
  `kdewallet_attributes.json` (11 KB, the Secret Service items' attributes,
  **plaintext**: labels, schemas, application names; no secret values).
- What's in the wallet, by client and API:

  | Client | API | Entries |
  |---|---|---|
  | Zen (and an old Firefox) | Secret Service, `mozilla.firefox` | "Zen Encrypted Storage" |
  | Claude desktop, Cider | Secret Service (libsecret, Chromium `os_crypt` v2) **and** native (`Claude Keys`, `Cider Keys`, qtkeychain-shaped, from the Plasma days) | "Safe Storage" keys |
  | some Chromium | native only | "Chromium Safe Storage" |
  | gh | Secret Service (go-keyring) | the github.com token, two entries |
  | concord (Discord client) | Secret Service (rust `keyring` 3.6) | the token |
  | JetBrains IDEs + Toolbox | Secret Service and native (qtkeychain) | GitHub credentials, the account, AI |
  | Remmina | Secret Service and native | RDP passwords |
  | (SSH host passwords) | Secret Service, `org.gnome.keyring.NetworkPassword` | two strato.hosting logins |
  | xdg-desktop-portal | the Secret portal | one master secret per sandboxed or portal-using app (Claude, Cider, JetBrains x6) |

  **Why it is risky:** a Chromium/Electron "Safe Storage" key encrypts
  that app's cookies and saved logins on disk. Zen's encrypted storage key does the same for
  Zen. If a migration loses or changes such a key, the app doesn't fail
  loudly: it signs out and its stored data becomes unreadable. A migration has to copy every
  value byte for byte, and it has to be checked app by app.

## The options

1. **Keep KWallet** (today). It costs ~48 MB, plus kwalletd6 when activated.
   It needs no Plasma: `kwallet` + `kwallet-pam` survive the Plasma removal
   (session 354's dry run). Nothing to do.
2. **gnome-keyring** (C, 3.4 MB installed, `pam_gnome_keyring`). Mature, and it also
   provides the Secret portal. It needs a migration but no code. It pulls a
   little GNOME (gcr), and it would also start its ssh-agent unless that is turned off.
3. **oo7-daemon** (Rust, 24 MB installed, packaged 0.7.3). It is the newer
   gnome-keyring-compatible server, with its own file format and a PAM
   module. It needs a migration but no code. Unverified: how mature its PAM unlock and
   portal are.
4. **Our own** (below).

## What "our own" means

A daemon in the shape of `ctui-nodefs`/`ctui-remote`: a separate binary
(`apps/secrets/` -> `ctui-secrets`), started by the supervisor or D-Bus
activated, never inside a zone. Its parts:

- **The D-Bus API** (Secret Service spec 0.2) on sd-bus, as the
  notification server and the FileChooser portal already do: `Service`
  (OpenSession, SearchItems, Unlock/Lock, GetSecrets, CreateCollection,
  ReadAlias/SetAlias), `Collection` (CreateItem, SearchItems, Delete,
  properties, ItemCreated/... signals), `Item` (Get/SetSecret, Attributes,
  Label, Delete), `Session`, `Prompt`. The object paths are dynamic (an
  sd-bus fallback vtable + node enumerator). Estimate: the largest part,
  ~1500-2000 lines with tests.
- **Sessions:** `plain` is enough for a user-only bus, and every client falls
  back to it. libsecret tries `dh-ietf1024-sha256-aes128-cbc-pkcs7` first. That
  needs the 1024-bit MODP group 2 (RFC 2409). mbedtls 4's PSA does FFDH only for
  the RFC 7919 groups, so DH means a small modexp of our own or the
  private bignum. HKDF-SHA256 and AES-128-CBC come from PSA (c-serve
  already vendors and builds mbedtls 4).
- **On disk:** one file per collection, encrypted as a whole (AES-256-GCM).
  The key comes from the login password (PBKDF2-SHA256 from PSA; Argon2 would
  have to be vendored). Attributes are encrypted too, unlike kwallet's
  plaintext JSON. Writes are atomic (rename), with a backup kept.
- **Unlock:** the hard part, because it needs the login password at login:
  - a PAM module of ours (`pam_ctui_secrets.so`, in greetd's stack like
    pam_kwallet5). It is small (~200 lines) but it is **security code in the
    login path**: a crash or hang there is a login failure. It must not be
    built without a way back to the stock stack on another VT (docs/login.md);
  - or reuse what we have: ask once through the agents' prompt popup
    (`src/agents/prompt.h`, secrets already wiped after use) on the first request, or
    unlock it from the lock screen's PAM conversation (`plugins/lock`
    already sees the password);
  - or no password: a key sealed with `systemd-creds` (TPM). That is weaker:
    it protects against a stolen disk, not against the logged-in user.
- **Prompts:** Unlock and confirm through the same prompt popup, so it is
  in the look and needs no Qt.
- **Native KWallet API:** not ours. The clients still on it (qtkeychain
  in the KDE-desktop mode, some Chromium) move to the Secret Service when
  `XDG_CURRENT_DESKTOP` isn't KDE, which it already isn't. Their old
  native entries are migrated once, under the names the Secret Service
  path looks for.
- **Secret portal** (`org.freedesktop.impl.portal.Secret`, one call:
  RetrieveSecret). It is small, and it goes in `ctui-wm.portal` next to the
  FileChooser. Its stored per-app secrets have to be migrated too.
- **Migration:** done through the live daemons' D-Bus APIs (read every item
  from ksecretd and every entry from kwalletd6 while the wallet is open). The .kwl format is never parsed. The steps: write
  into ours, compare by reading both back, then switch the bus name
  (stop ksecretd, ours takes `org.freedesktop.secrets`), check each app in the table above, and keep the old wallet
  until all of them pass.
- **Tests:** tests/bus_fake.h's private dbus-daemon, with `secret-tool`
  (libsecret) and python-secretstorage as clients; a fuzz case for the file
  reader. **Never** run against the live wallet: values are the user's (the same rule
  as ctui-mail's credentials).

What it would give us: ~1-2 MB instead of ~48+ MB, no Qt in the session at
all, prompts in the look, and attributes no longer in plaintext. It would also be one store
for our own tokens: Qobuz/OAuth, ctui-mail if it ever leaves Thunderbird's
NSS, the remote's secrets. The password manager (notes/password-manager.md)
stays separate: it reads Zen's logins, it doesn't hold them.

What it costs: weeks rather than an evening. It is a security-sensitive daemon plus a PAM
module, and it guards every other app's keys, so a bug in it means lost
logins, not a glitch. That is the reasoning behind STACK.md's "don't".

## Recommendation

The stance stays: **keep KWallet for now**. It no longer drags in Plasma, so the
removal doesn't touch it. If an own store happens, do it in this order:

- **s0** (an evening, read-only): record which client uses which API
  live (`busctl --user monitor` on both names across a day), and list
  the wallet's entries by name. The user runs that themselves, since it opens their wallet.
- **s1** the daemon with `plain` sessions and the file store, fully on a
  private bus, with clients on fakes;
- **s2** unlock through the prompt popup (no PAM yet);
- **s3** the migration tool with a dry-run diff, then the switch, app by app,
  with the old wallet kept;
- **s4** (optional) the PAM module or the TPM key, DH sessions, the Secret
  portal.

If the goal is only to get rid of KWallet's 48 MB and Qt, the cheaper route is gnome-keyring
(option 2) with the same s0 + s3 migration, and no code of ours.
