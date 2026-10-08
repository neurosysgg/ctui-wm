# ctui-remote

`ctui-remote` lets the phone (or another machine on the LAN) drive the
desktop from a web page. It is an HTTPS server that only your devices get
into, and the pages behind it are PHP running as you, talking to ctui-wm's
hub.

The pages are in `remote/` (phpanta, a PHP framework, as a submodule):
what plays and its buttons, the volume, the windows, lock and suspend, and
the apps the launcher offers. That is all they can do -- see
[What the phone can do](#what-the-phone-can-do).

## How you get in

There are no passwords and no logins. Each device has a **client
certificate** from a small CA of your own, and the server asks for it
during the TLS handshake:

- no certificate, or one from another CA: the connection ends in the
  handshake, before any HTTP is read;
- one from your CA whose fingerprint isn't in the config's `devices`:
  the connection is closed, before any HTTP is read;
- one of your devices: served.

To lock a lost phone out, take its line out of `devices` and reload.

## Setting it up

1. PHP's CGI binary: `sudo pacman -S php-cgi`, and phpanta:
   `git submodule update --init remote/phpanta`.
2. The certificates, in `~/.config/ctui-wm/remote` (where the config
   looks by default):

   ```sh
   D=~/.config/ctui-wm/remote
   tools/certs ca $D                          # the CA, once
   tools/certs server $D 192.168.1.5 desktop  # the server's: its LAN address and/or name
   tools/certs client $D phone                # one per device
   ```

   The last one prints the `.p12`'s password and the fingerprint for the
   config, and leaves `clients/phone.p12` in `$D`. Running it again
   makes a new certificate with a new fingerprint: put that one in
   `devices` (the log says "isn't one of the devices" until you do).
3. The config ([config](config.md#remote)):

   ```jsonc
   "remote": {
     "listen": "192.168.1.5",
     "root": "~/Projects/ctui-wm/remote/public",
     "devices": { "phone": "<the fingerprint>" },
   },
   ```

   `ctui-remote check` reads it and says what's missing (a certificate,
   `index.php`, php-cgi). Reload ctui-wm and the supervisor starts it.
4. The phone. Send it `ca.crt` and `clients/phone.p12` (AirDrop, mail).
   On an iPhone, open each to download it as a profile and install it
   (Settings > General > VPN & Device Management), the `.p12` with its
   password. Then trust the CA for websites: Settings > General > About >
   Certificate Trust Settings. Open `https://192.168.1.5:8443/` in Safari
   and pick the certificate when it asks. If Safari only says "the network
   connection was lost", it sent no certificate (the `.p12` isn't
   installed: check for an "Identity" profile) or one that isn't in
   `devices`; the log says which.
5. A firewall has to let port 8443 in from the LAN (firewalld:
   `firewall-cmd --permanent --zone=public --add-rich-rule='rule
   family="ipv4" source address="192.168.1.0/24" port port="8443"
   protocol="tcp" accept'`, then `--reload`). It doesn't get in the way of
   a web server on 80 / 443: ctui-remote has its own port and its own PHP.

## What the phone can do

The main page (`/`) shows, each read from ctui-wm, and follows the
desktop by itself while it's open (every 2 seconds, and at once when you
come back to it; a press shows its result right away). Greyed out means
the desktop isn't reachable just then:

| card | shows | buttons |
|---|---|---|
| Media | the current player's title, artist and name | previous, play / pause, next (greyed when the player can't) |
| Volume | the default output's volume and name | quieter, mute / unmute, louder (5 % a press, never past 100 %) |
| Windows | every window with its icon, the terminal zone first | show (focus it), close (not the terminal zone) |
| Session | | lock, suspend |

"Start an app" lists what the launcher offers (with `"launcher"` in the
config); a tap starts it, as picking it in the launcher would. Icons come
from ctui-wm's own icon cache, looked up the first time they're asked for:
a list may show a few on the first visit and all of them after a refresh.

**Nothing else is possible from the phone**: no logging out, rebooting or
powering off, no typing, no command line, no screen. The list is
`remote/src/CtuiRemote/Desktop/Desktop.php`; each press names its target
by an id from the page, looked up again in ctui-wm before anything is
done (a window closed meanwhile: "That is not there any more."). Each
button is a form carrying a token from your page's session, so another
site open on the phone can't press them for you (the phone would send its
certificate along with any page's request).

What's needed in the config: `"media"`, `"volume"`, `"windows"` and
`"launcher"`, each for its card; one that's off shows as empty.

Without JavaScript the page still works: every button is a form, and the
page reloads after a press (then it doesn't follow by itself: Refresh).

The same page is data for a client that asks for it (`Accept:
application/json`): `{"reachable", "player", "sink", "windows"}`, the
fields as the page shows them, `icon` an address on the server. What a
client can then do is the page's forms, with the token a page gave it.

## What it serves

A request for a file that is in `root` gets the file: its type from its
extension, an ETag (a reload asks again and gets `304`), and phpanta's
cache times (scripts and stylesheets an hour, pictures and fonts 30 days,
a year under `/assets/js/v-XXXXXXXX/`, whose build stamp is stripped).
Everything else, including `.php` files, dotfiles and directories, goes
to `root/index.php`, run by `php-cgi` as you, in `root`.

The CGI gets the usual variables (`REQUEST_METHOD`, `REQUEST_URI`,
`QUERY_STRING`, `HTTP_*`, `REMOTE_ADDR`, ...) and the handshake's
result the way Apache's mod_ssl names it:

| variable | value |
|---|---|
| `HTTPS` | `on` |
| `SSL_CLIENT_VERIFY` | `SUCCESS` |
| `SSL_CLIENT_S_DN_CN` | the certificate's name (`phone`) |
| `SSL_CLIENT_FINGERPRINT` | its SHA-256 |
| `REMOTE_USER` | the device's name in `devices` |

From your own environment it keeps only `HOME`, `USER`, `PATH`, the
locale and the `XDG_*` directories (the hub's socket is under
`XDG_RUNTIME_DIR`). Its reply is sent on as it comes, so a page can
stream; a CGI that doesn't start its reply within `head_ms` gets a `504`
and is stopped.

## Logs

`~/.local/state/ctui-wm/remote/ctui.log`: refused handshakes, devices
that aren't in the config, and with `-v` every request. The pages' own
(PHP's warnings, "ctui-wm is not answering") go to
`remote/data/logs/php-YYYY-MM.log`.

`remote/data/` is made by the first request: `session.key` (what the
pages' form tokens are sealed under, minted on this machine; deleting it
only makes an open page's next press fail once) and `logs/`. Copies of
the icons the pages showed go to `remote/public/icons/`. Both are
ignored by git. Run it by hand
with `ctui-remote -v -c CONFIG` (with the supervisor's one stopped: they
would want the same port).
