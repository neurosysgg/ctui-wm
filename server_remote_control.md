# Server: a local remote control (pile, recon session 105)

The idea (the user, 2026-09-30): a local remote control -- the phone (or
another machine on the LAN) opens a page and drives ctui-wm through its
control commands (`ctui-wm ctl`, the hub), maybe polling what's on screen.
The server is built (session 165), the pages too (session 166, r5):
v1 is done and in use on the user's iPhone ("Built" below).

## Decided (the user)

- A server of our own, **contained**: TLS + HTTP + static files + PHP.
  The real leg work is delegated -- to PHP (phpanta) for the pages and the
  actions, to `openssl` for the certificates, to mbedtls for the handshake.
- **No heavy auth in C**: nothing beyond what TLS already gives
  (no WebAuthn/CBOR/COSE, no sessions of our own).

## Recon (what exists, session 105)

- `plugins/net` (~1.5k lines) is a client: `conn.c` (read/write with
  deadlines, line reader, keepalive), `http.c` (request format, reply
  parse, a streaming decoder: Content-Length/chunked -- its head parser
  expects a status line, a server needs a request-line variant), `tls.c`
  (mbedtls 4, `MBEDTLS_SSL_IS_CLIENT` only; one global mutex around
  mbedtls calls since session 93: TLS work is serialised).
- The site today (`/srv/http/neurosys`, phpanta vendored): Apache 2.4 +
  `mod_proxy_fcgi` -> php-fpm 8.5 at `/run/php-fpm/php-fpm.sock`, pool user
  **`http`** (`/etc/php/php-fpm.d/www.conf`) -- so it can't reach the hub
  socket or kitty's (0700 runtime dir, the trust check). That rules out
  "phpanta under Apache talks to ctui-wm" without a bridge.
- What phpanta reads from `$_SERVER`: `REQUEST_METHOD`, `REQUEST_URI`,
  `SERVER_PROTOCOL`, `CONTENT_TYPE`, `CONTENT_LENGTH`, `REMOTE_ADDR`,
  `DOCUMENT_ROOT`, `SERVER_SOFTWARE`, `HTTP_AUTHORIZATION`, `HTTP_REFERER`
  (+ `PHP_AUTH_USER/PW`, PHP's own). Multipart uploads and `php://input`
  are PHP's; `FileBody` flushes as it goes (the reply streams).
- `public/.htaccess` rules a server must mirror: strip `v-xxxxxxxx` asset
  segments (and cache those immutable), `.user.ini` -> `index.php`,
  anything not a real file -> `index.php`, HTTPS redirect, Authorization
  passed through; cache tiers 1 h (css/js) / 30 d (images, fonts).
- `php-cgi` is not installed (`pacman -S php-cgi`); `php-fpm` is.
- Precedent: `~/Projects/ff-yt-remote` (a phpanta service + a local helper).

## Built since (session 110, for ctui-mail's dev mail server)

The server core exists now, in `plugins/net` (kept out of net.so and the
clients: `NET_SERVE_SRC`): `tls.c`'s server side
(`ctui_wm_tls_server_new(cert, key, client_ca)` -- the client-CA
argument is the mutual TLS below, not exercised yet -- and
`ctui_wm_tls_accept()`), `conn.c`'s `ctui_wm_conn_adopt()` /
`ctui_wm_conn_accept_tls()`, `listen.c` (bound sockets, one poll, a
thread per connection under a cap, a stop fd) and `httpd.c` (request
heads parsed and fuzzed, Content-Length bodies, keep-alive, a handler per
request). Its first user is `tools/mailsink` (HTTP pages of caught
mail). `tools/certs` does the CA + server certificate half of
`tools/remote-certs` below. Left for ctui-remote: static files, the
routing table, CGI, client certificates (and handing their subject to
PHP), `.p12` export.

## The shape

**Auth is the handshake (mutual TLS).**

- `tools/remote-certs` (sh, `openssl` CLI): a private CA once, the server
  certificate, one client certificate per device (`.p12` for the phone; iOS
  installs it as a profile, Safari presents it).
- mbedtls on the server side: `MBEDTLS_SSL_IS_SERVER`, the client cert
  checked with `VERIFY_REQUIRED` against that CA -- the call `tls.c` already
  makes, the other way round. No cert -> the handshake fails, no HTTP is
  ever parsed.
- Revoking: client cert fingerprints pinned in config; drop the line.
- The result reaches PHP as Apache's mod_ssl names it (`HTTPS=on`,
  `SSL_CLIENT_VERIFY=SUCCESS`, `SSL_CLIENT_S_DN_CN`, the fingerprint), so
  phpanta can trust it; its passkeys become optional. Any phpanta change is
  phpanta work, in its repo.

**PHP as CGI, not FastCGI.**

- `php-cgi` per request via `src/base/spawn`, **as the user**: the CGI
  variables above, the body on stdin, the reply head (`Status:`,
  `Location`, headers) + body on stdout, streamed out chunked.
- No daemon, no FastCGI framing -- and because PHP runs as the user it
  calls `ctui-wm ctl` itself (zones, focus, send text, launch, screen text
  via kitty get-text, pixels via `shot.so`). The C server knows nothing
  about ctui-wm.
- Cost: ~20-40 ms start-up per request (a guess, measure it; opcache's
  file cache may help). Fine for a remote and for polling the screen at
  ~1 Hz. If it ever isn't: an fpm pool of our own over FastCGI, same
  variables.

**Its own binary, `ctui-remote`**, started as a supervisor service
(config `"remote"`: listen address, web root, certs, pinned fingerprints).
A parser facing the LAN stays out of the supervisor, and a crash takes
down only the remote. Links `plugins/net`'s sources the way ctui-mail
does.

## Size (a guess: ~1k lines of C + tests, ~2 sessions)

| piece | ~lines |
|---|---|
| listener: a thread per connection, a connection cap, timeouts | 250 |
| request parser (+ a fuzz case) | 200 |
| TLS server side + client certs, shared with `tls.c` | 120 |
| static files: MIME types, traversal-safe paths, cache headers | 150 |
| routing: the `.htaccess` rules as a small table | 60 |
| CGI: variables, pipes, reply-head parse (+ a fuzz case), chunked out | 200 |

Left out: compression (we only inflate; would need an encoder), HTTP/2,
access logs, Range.

## Build plan (session 165, the user's calls)

- **v1's allowlist**: media (play/pause, next, previous), the volume,
  lock and suspend; the windows (list, focus, close) and launching an app
  from the launcher's list (no free command line). Not in v1: the screen
  view, typing into windows (into a terminal that is a shell).
- **The PHP side lives here**, `remote/` (phpanta as a submodule), shipped
  with ctui-remote. PHP talks to the hub socket itself (newline-framed
  JSON, the commands `media`, `volume`, `session`, `window`, `app`; the
  `windows` / `media` / `volume` snapshots through a `hello`): no
  `ctui-wm` process per click.
- Steps (C first, tested headless with `curl --cert`; `php-cgi` is the
  user's to install, the CGI tests run a shell script instead):
  - **r1** `plugins/net`: the client certificate's subject CN and SHA-256
    fingerprint after the handshake (`tls.c`, `conn.h`); httpd replies
    that stream (a handler hands a writer back: chunked out, or until
    close for HTTP/1.0), the peer and connection on the request.
  - **r2** `tools/certs client DIR NAME`: a client certificate and its
    `.p12` for the phone, the fingerprint printed for the config.
  - **r3** `apps/remote` -> `ctui-remote`: config (listen address and
    port, web root, the certificates, pinned fingerprints, the CGI
    program), the routing (`.htaccess`'s rules as a table), static files,
    CGI (variables as mod_ssl names them, the body on stdin, the reply
    head parsed (+ a fuzz case), the rest streamed).
  - **r4** the supervisor runs it: config `"remote"`, respawned like a
    zone's process.
  - **r5** (next session) `remote/`: phpanta, the `desktop` service with
    the allowlist, the phone's pages.

## Built (session 165: r1-r4)

- **r1, `plugins/net`**: `tls.c`'s config split into one `SIDE` for both
  ends; `ctui_wm_tls_peer()` (the other side's certificate: subject CN,
  SHA-256 of its DER through PSA) and `ctui_wm_conn_peer_cert()`; a
  client with a config of its own (`ctui_wm_tls_client_new()`: a CA, a
  certificate to present -- the tests' phone). `httpd.c`: a reply can
  stream (`rep->stream`, writes through `ctui_wm_httpd_out()`: a chunk
  each on HTTP/1.1, the connection kept; until the close on HTTP/1.0;
  dropped for HEAD/204/304; always called once, so it frees its own);
  the request carries its peer and connection; reply headers 4 KB
  (phpanta's CSP and friends). `spawn.h` got `envp` (a child's whole
  environment, set by a plain store after the fork: the CGI's, from a
  threaded server).
- **r2, `tools/certs client DIR NAME`**: `clients/NAME.crt/.key/.p12`
  (clientAuth; the `.p12` sealed with 3DES + a SHA-1 MAC, which every iOS
  imports; a random password printed) and the fingerprint the config
  pins. The test PKI: `tests/data/pki/client-ca.crt`, `phone.*` (its CA),
  `stranger.*` (another CA).
- **r3, `apps/remote` -> `ctui-remote`** (`remote_server.h`: `remote.h`
  is ctui-mail's):
  - `remote_conf.c`: the `"remote"` object (`listen` required, no
    default; `root`; `certs` dir, default `$XDG_CONFIG_HOME/ctui-wm/remote`
    with tools/certs's names; `devices` name -> fingerprint, any case,
    colons fine; `cgi` program or argv, default `php-cgi`; `head_ms` 30 s,
    `idle_ms` 120 s).
  - `remote_serve.c`: per connection, the handshake (VERIFY_REQUIRED
    against `ca.crt`), then the fingerprint must be a device's -- else
    closed before any HTTP; per request, the route.
  - `remote_route.c`: `.htaccess` as code: `/assets/{js,css}/v-XXXXXXXX/`
    stripped (immutable); a real regular file under the root (realpath:
    no symlink out) that isn't PHP and has no dot-segment is served (ETag
    `W/"size-mtime"`, 304, the cache tiers, `nosniff`; > 8 MB streamed);
    `..` is a 400; everything else -> `index.php`. Only GET/HEAD on files
    (405).
  - `remote_cgi.c`: a clean environment (only HOME/USER/PATH/locale/XDG_*
    /PHPRC of ours) + the CGI/1.1 variables + mod_ssl's names
    (`HTTPS=on`, `SSL_CLIENT_VERIFY`, `SSL_CLIENT_S_DN_CN`, ours
    `SSL_CLIENT_FINGERPRINT`, `REMOTE_USER` = the device) + `HTTP_*`
    (repeats joined, `_` names and Proxy dropped); `REDIRECT_STATUS=200`
    for php-cgi; cwd the root; its own process group. The body fed while
    the reply is read (one poll: a 300 KB POST echoed back doesn't
    deadlock). The head parsed (`Status`, `Location` alone = 302, the
    framing's headers dropped, 16 KB cap; fuzzed: `tools/fuzz/http.c`
    mode 5), the rest streamed chunk by chunk; 502 for none/broken, 504
    past `head_ms` (killed), the client gone = killed.
  - `ui/main.c`: `ctui-remote [-c CONFIG] [-v]`, `ctui-remote check`.
- **r4, `src/super/super_remote.c`**: config `"remote"` (an object: the
  supervisor keeps it as JSON text) -> `ctui-remote -c CONFIG` next to
  our binary, cwd `$XDG_STATE_HOME/ctui-wm/remote/` (its ctui.log), its
  own group, tied to us; a reload restarts it when the object changed and
  stops it when it's gone; reaped in `ctui_wm_super_reap()` and respawned
  with the zones' backoff (`ctui_wm_super_backoff()`, now shared).
- Checked: `tests/remote_test.c` (67: config, routes, head, environment,
  the server whole with the test PKI and a shell CGI), net_test's mutual
  TLS + streaming, spawn's envp; 4894/0 plain and SAN; lint; the http
  fuzzer 4 min, 0 crashes. Live: `ctui-remote` with curl (`--cert`): a
  static file and its 304, CGI with the device's name, HTTP/1.0, no cert
  reset in the handshake, the `.p12` opened with its password. A
  supervisor in a headless sway on a private bus: started it, respawned
  it after a kill, a SIGHUP with a new port restarted it there, one
  without `"remote"` stopped it, SIGTERM took it down too.
- Not measured yet: php-cgi's start-up per request (php-cgi isn't
  installed here; the user's `pacman -S php-cgi`).

## Built (session 166: r5)

- **`remote/`**: phpanta as a submodule (`remote/phpanta`, 033cc4f), the
  app `CtuiRemote` (README.md there). `Hub.php` speaks the hub's protocol
  itself (a hello per snapshot read, a command per press, no connection
  kept); `Desktop/Desktop.php` **is the allowlist**: media (play-pause,
  previous, next, on ctui-wm's current player; a skip it can't make isn't
  asked), the default sink's volume (step 5 %, `max` 100 -- below ctui-wm's
  150 % ceiling -- and mute), session lock / suspend, windows activate /
  close (not the terminal zone's entry), launching an app the launcher
  offers. Every target is looked up in a fresh snapshot before the
  command goes out; the actions are enums, so anything else is a 400.
- **Pages**: `/` (cards: Media, Volume, Windows, Session) and `/apps`;
  plain forms, no script (a press = POST + 303 back, a message for the
  next page through the session: "That is not there any more.", "The app
  is starting.", "ctui-wm is not answering" = a 503 page). English and
  German. `public/assets/css/remote.css` hand-written (light / dark).
- **CSRF**: phpanta's `CsrfGuard` on every press. mutual TLS isn't enough
  on its own: the phone's browser presents the certificate with a
  request any page makes. The session key (`data/session.key`) is minted
  by `tools/setup.php`, which `public/index.php` runs first (two stats
  once it exists).
- **Icons**: `IconShelf` copies the PNGs a snapshot names into
  `public/icons/<sha256(path)[:16]>.png` (PNG signature checked, 512 KB
  cap, atomic write), so ctui-remote serves them as static files with its
  cache headers: no php-cgi per icon.
- **ctui-wm, C**: `{"cmd":"launcher","action":"apps"}` answers the asking
  client `{"apps":[{"id","name","generic","icon_path"}]}` (the launcher's
  scan, hidden ones out; icons through the supervisor's lookup -- "" while
  pending: 6 of 100 on the first ask, all 100 a few seconds later).
  `plugins/net/listen.c`: **TCP_NODELAY** on accepted TCP sockets -- a
  reply's head and body are separate writes, and Nagle held the body for
  the head's delayed ACK: ~40 ms on every reply, measured (also
  tools/mailsink's).
- **Measured** (localhost, curl with the client certificate, xdebug
  loaded in the user's php-cgi): a fresh mutual-TLS handshake + a static
  file 4.4 ms (45 before NODELAY), a static file on a kept connection
  0.08 ms (41); through php-cgi: a 404 24 ms, `/` 31 ms (php-cgi
  ~13 ms to start, three hub reads), `/apps` 49 ms (the launcher's scan).
  So the guess of 20-40 ms per request holds; no FastCGI needed.
- **Checked**: `remote/` PHPUnit 9 tests / 80 assertions (a forked fake
  hub: the pages, every press's exact command, nothing off the list
  reaches the hub, no token = 403, icons only as PNGs); ctui-wm 4894/0,
  SAN net + remote, lint 0. Live: a headless sway + a supervisor on a
  private bus with `"remote"` + curl as the phone: the page, the apps
  (100, then their icons), a launch (kitty), the window listed with its
  icon, focused, closed, a forged press 403, a stale one "not there any
  more". Not pressed live: volume (the real PipeWire), lock and suspend
  (this machine).
- **Not done**: phpanta's rule tests (GuidelineTest, BoundaryTest,
  NoDiscardTest) over `remote/src/` -- a site runs them over its own tree
  (the neuroSYS site has copies); copying them in is the user's call.

## Built (session 166, part 2: the live page)

The user's pick after v1. `public/assets/js/remote.js` (plain JS, no
build, like the stylesheet): the page asks for itself again as
phpanta's fragment (`X-Requested-With`: `<title>` + `<main>`) every
`<main data-poll>` ms (2 s `/`, 10 s `/apps`), only while visible, at
once on coming back (and from Safari's back/forward cache), and swaps
in only the parts of `<main>` that changed (keyed by id / tag + class,
compared by their serialised HTML). Presses are the forms' own POSTs
sent from the script: fetch follows ctui-remote's 303, so the answer is
already the page after the press; a poll 300 ms later catches a slow
effect. Header links go the same way with pushState. An answer that
isn't a page (an expired token's 403) reloads; no answer greys the
page. Rendering stays in PHP only: no second copy of the cards in JS.
`Asset.php` links the script and stylesheet by content (ctui-remote's
`v-XXXXXXXX` segment: immutable, a change reaches the phone at once).
`/` with `Accept: application/json` answers `StateJson` (Vary: Accept).
PHPUnit 12 / 100. No browser here to run the script: `node --check`,
the server's half checked live (stamped assets immutable, the fragment,
the JSON from the real desktop); the script user-confirmed on the
iPhone.

## Open

- **The allowlist**: v1's is above (session 165); whatever the remote can
  do, PHP can do as the user, so a new entry is a user call.
- Beyond v1 (each a user call): the screen view (text through kitty
  get-text, pixels through shot.so), typing into windows; a JSON
  representation, later `vnd.ctui+json` (then ctui-console,
  notes/web-console.md, sees it too); the other outputs / per-app
  volume.
- Pushing changes instead of polling (the page polls every 2 s, ~31 ms
  of php-cgi each): a long-lived CGI reply (FileBody flushes); check
  how it behaves before relying on it.
- The global TLS mutex: fine for one phone; per-connection contexts with
  mbedtls threading if more.
