# Server: a local remote control (pile, recon session 105)

The idea (the user, 2026-09-30): a local remote control -- the phone (or
another machine on the LAN) opens a page and drives ctui-wm through its
control commands (`ctui-wm ctl`, the hub), maybe polling what's on screen.
Nothing built; this is the recon and the shape agreed so far.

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

## Open

- **The allowlist**: whatever the remote can do, PHP can do as the user;
  the list of what the remote may do lives in the PHP service -- design it
  first. (Typing into a terminal zone is a shell.)
- The phpanta side: a `desktop` service (reads: zones, windows, screen
  text, a screenshot; writes: focus, keys/text, launch, the session menu),
  HTML for the phone, JSON, later `vnd.ctui+json` (then ctui-console,
  notes/web-console.md, sees it too).
- Pushing screen changes instead of polling: a long-lived CGI reply
  (FileBody flushes); check how it behaves before relying on it.
- The global TLS mutex: fine for one phone; per-connection contexts with
  mbedtls threading if more.
