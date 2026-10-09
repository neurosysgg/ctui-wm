# Cider's API, and Cider in ctui-mus (study, session 178)

What Cider 4.0.9 exposes over its local REST API (its "MusicKit route",
`/api/v1/amapi/run-v3`, among the rest), and what driving it from
ctui-mus would take. A study only; nothing built. It updates
`notes/music-streaming.md` "Cider's local API" (session 110, written
from the then-docs): Cider 4 grew a second, scoped API since, and a few
of that section's facts were wrong (below).

Source: the installed bundle (`/usr/lib/cider/resources/app.asar`,
`.vite/build/main-*.js`: the Fastify server, its route table and
handlers; `spa/assets/`: the renderer side), read in session 178.
Cider wasn't running then; **c0 checked it live in session 180** (next
section; where it disagrees with the rest of this note, c0 wins).
Cider ships its own reference for the v2 API inside the bundle and
serves it at `GET /api/v2/events/catalog`: scopes, the token request,
every socket event and its payload. Of everything here, that's the part
most likely to stay current.

## c0: checked live (session 180, Cider 4.0.9.1)

The user approved a token (`auth/request`, scopes playback queue
library audio; kept in `~/.local/state/ctui-mus/cider.token`, 0600).
Every read-only v2 GET, run-v3 / run-v3turbo, the new v2 amapi routes
and a 2-minute socket.io session (the user playing, skipping, seeking,
dragging the volume, toggling shuffle) were recorded into
`~/.cache/ctui-mus/cider-c0/` (outside the repo: it's the user's
library; c1 trims fixtures from it; `eio_record.py` there is the
polling recorder). No command was sent. What's different from the
study:

- **Bound to `127.0.0.1:10767`**, not 0.0.0.0 (`ss -ltnp`). The LAN
  can't reach it; the firewall question below is moot as configured.
- **More API than the bundle read showed** (the catalogue's own list;
  `client/info` says API `version 2.0.0`):
  - **`/api/v2/amapi/*`** (scope `library`): `search?term=&types=
    &limit=1-25`, `catalog/:type/:id`, `raw/v1/...` (any v1 GET,
    `$STOREFRONT` substituted). Replies `{"data": <Apple's JSON>}`;
    Apple's errors as `AMAPI_ERROR` with Apple's status, ours as 400
    `INVALID_REQUEST`. **Use this instead of run-v3**: scoped, real
    HTTP statuses, no storefront lookup. run-v3 still works
    (storefront `de`; an Apple error comes back as HTTP 200 with
    `{"data": {"errors": [...]}}`, no inner `data` array); run-v3turbo
    returns **`{"data": [...]}`, a bare merged array**.
  - **`/api/v2/playlists/*`** (scope `library`): library **writes**
    after all -- create, rename, append / remove / replace / move
    tracks, each write snapshotted first ("Playlist Time Machine",
    `GET .../history`, `POST .../history/restore`), 10 writes / 60 s per
    token, no DELETE of a playlist, catalogue songs need
    `allowLibraryImport: true`. Event `libraryStatus.playlistChanged`.
    So ctui-mus's playlist editing *can* reach Apple playlists (c3).
  - **`lyrics`** scope (`/api/v2/lyrics/*`: current track, per song,
    translations); not in our token (403 `INSUFFICIENT_SCOPE`), a new
    token request adds it. v1 `/api/v1/lyrics/:id` wants a Cider-account
    bearer (401): not for us.
  - `audio/capture` (Windows host only: `supported: false` here),
    `audio/normalization` (`enabled`, `targetLufs` -14),
    listening-mode `cozy`.
- **Error shapes vary**: v2 is `{"error": {"code", "message"}}`, but a
  bad token is **`{"error": "UNAUTHORIZED_APP_TOKEN"}` (a string)**
  with 403; an unknown v2 path is the plain text `File not found`. The
  client takes the status first, the body second.
- Library pages cap at **100** (`limit` 1-100; 400 above), not 200.
  `queue` is `{data: {items, position}, meta}`, each item `{track:
  {id, type, href, attributes}, source, containerContext}`;
  `containerContext.artwork.url` still has `{w}x{h}` in it (everything
  else comes sized). Library ids are `i.` / `l.` / `p.` / `r.`.
- `GET /playback` said `state: "stopped"` while `/playback/state` said
  `paused` (the same moment, nothing playing yet): trust
  `/playback/state` and the events.
- Times: GETs ~1 ms, amapi / run-v3 0.2-0.4 s, run-v3turbo of a library
  0.85 s.
- **socket.io over polling works as planned**: handshake
  `0{"sid","upgrades":["websocket"],"pingInterval":25000,
  "pingTimeout":20000,"maxPayload":1000000}`, POST `40` answers `ok`,
  the first poll brings `40{"sid":...}` and `42["message","Hello from
  server"]` (skip it). Then 1-2 packets per poll, at most 3.7 KB, a
  ping (`2`) every 25 s. No token needed, as read.
- Events seen: `playbackTimeDidChange` at **1 Hz** while playing (it
  stops when paused) with a new **`anchor`** (`startEpochMs`,
  `endEpochMs`, `currentTime`, `duration`, `timestamp`): enough to
  interpolate the position locally between events.
  `playerStatus.volumeDidChange` is a bare number, **~200 events for
  one slider drag** (coalesce: keep the last). `shuffleModeDidChange`
  a bare 0/1. `nowPlayingItemDidChange` carries the whole song's
  attributes plus `artistUrl` -- but **not** the `shuffleMode`,
  `repeatMode`, `flavor`, `inLibrary` the catalogue promises (read
  those from their own events / GETs). `playbackStateDidChange` comes
  with the track's attributes and repeats `playing` several times
  around a skip. `queueChanged` `{position, total}`, `smartQueueChanged`
  with a status `message` while Cider analyses tracks.
  `nowPlayingStatusDidChange` `{inLibrary, inFavorites}` (16 in 2 min).
  Not seen (nobody did them): repeat, transitions, quality.

## How it works inside

- One Fastify server in Electron's main process on **`0.0.0.0:10767`**
  (`CIDER_PORT` overrides). It binds every interface, **not localhost
  only** as music-streaming.md said, so the LAN reaches it unless a
  firewall stops it.
- A route doesn't do anything itself: it sends a JS string
  (`CiderApp.RPC.play()`, `...getQueueSlice(0, 50)`) to the renderer
  over an internal socket.io room and, for a GET, waits for the
  answer. So:
  - **controls are fire-and-forget**: a POST returns `{}` once the
    command is *sent*, not done; read the result back from the events;
  - a GET whose renderer doesn't answer gets **504 `RPC_TIMEOUT`**
    after up to 30 s. Our client's deadline should be ~3 s.
  - Arguments pass a zod check (ids/types without quotes, ranges) before
    they're pasted into the JS string.
- Auth: an **`apptoken`** header (not `apitoken`, as the old docs say),
  checked against `spa-config.yml` `connectivity.apiTokens[]`, only
  while `apiTokensRequired` is true (the user's config: true, **no
  tokens at the moment**, `apiTokens: []`). A token has
  **scopes**: `playback queue library audio account plugins config`; a
  token without a `scopes` field (an old one) counts as all of them.
- Who checks what (the bundle's own hooks):

| Route group | Token | Scope |
|---|---|---|
| `/api/v2/*` (below) | yes | per group |
| `/api/v2/client/info`, `/events/catalog` | yes | none |
| `/api/v2/auth/request` | **no** | none |
| `/api/v1/playback/*` (the old API) | yes | none (any token) |
| `/api/v1/amapi/run-v3`, `run-v3turbo` | yes | **none** (any token) |
| `/api/v1/audiocasts/*` | **no** | -- |
| socket.io's `API:Playback` events | **no** | -- |
| `/_/*` (internal: config, lastfm, discord, local music, ...) | no | only "User-Agent starts with `Cider`" |

  The last row is the renderer's own plumbing; it's not for us, and it
  guards nothing (anyone can send that User-Agent). One more reason to
  firewall the port (below).

## What it exposes: the v2 API (use this one)

Replies are `{"data": ...}`, lists add `"meta": {offset, limit,
total}`, errors are `{"error": {"code", "message"}}` with a proper HTTP
status. Lists take `?offset=` (0-) and `&limit=` (1-200, default 50).
Indexes are **0-based**.

**playback** (scope `playback`):
- `GET /playback` (a whole snapshot), `/playback/now-playing` (the
  Apple Music song's attributes), `/playback/state` (`playing|paused`),
  `/playback/time`, `/playback/audio-quality`.
- `POST /playback/play|pause|stop|toggle|next`,
  `/playback/previous {force?}`, `/playback/seek {position}` (seconds).
- `POST /playback/play-id {type,id}` (alias `play-item`), `play-url
  {url}` (a music.apple.com link), `play-href {href}` (an API href),
  `play-collection {type,id,shuffle?}` (an album/playlist; 422
  `NO_PLAYABLE_TRACKS`).
- `GET/PATCH /playback/rate {rate 0.25-4}`; `GET/PUT /playback/repeat
  {mode none|one|all}` + `POST .../toggle`; the same for `shuffle
  {enabled}` and `autoplay {enabled}`.

**queue** (scope `queue`):
- `GET /queue` (paginated: `items`, `position`), `GET /queue/position`
  (`position`, `total`).
- `POST /queue/jump {index}`, `/queue/add-next {type,id}`,
  `/queue/add-later {type,id}`, `/queue/move {from,to}`,
  `DELETE /queue/items/:index`, `DELETE /queue` (clear),
  `POST /queue/shuffle`.
- `GET /queue/smart-optimizer` + `POST .../toggle` (Cider's own
  reordering).

**audio** (scope `audio`): `GET/PATCH /audio/volume {0-1}`,
`/audio/crossfade` (enabled, 0-30 s, sensitivities, exclusions),
`/audio/automix`, `/audio/atmos` (enabled, binaural, per device),
`/audio/listening-mode {off|game|antifatigue}`.

**library** (scope `library`), read-only, artwork URLs already sized:
- `GET /library/playlists`, `/library/playlists/:id/songs`,
  `/library/albums`, `/library/albums/:id/songs`, `/library/artists`,
  `/library/artists/:id/albums`, `/library/songs`.
- The playing song only: `GET /library/now-playing/status` (`inLibrary`,
  `rating`), `POST .../add`, `DELETE /library/now-playing`, `POST
  .../love`, `.../dislike`, `PUT/DELETE .../rating {-1|0|1}`.

**account** (scope `account`): `GET /client/tokens`, which hands out
**Cider's MusicKit developer token, the user's music-user token and the
storefront**. We don't take it: calling Apple's API ourselves with
Cider's developer token is using someone else's credentials, the line
music-streaming.md already drew. `run-v3` does what we'd want those
tokens for, with Cider making the call.

**config** (`GET /api/v2/config?path=audio.crossfade`, secrets
redacted) and **plugins** (`POST /api/v2/plugins/install {url}`, a
consent dialog in Cider): not needed.

**Getting a token without touching Cider's files**: `POST
/api/v2/auth/request {app_name, app_image?, scopes[]}` makes Cider show
an approve/deny dialog. The request **blocks until the user answers**
(2 min, then 408) and returns `{token, scopes}` on approve. Rate
limited: one dialog at a time (409), 5 s between requests, 3 denials in
5 min ban the address for 15 min (429 + Retry-After). That beats
reading `spa-config.yml` (music-streaming.md's plan): it's scoped, the
user sees and can revoke it, and we never parse Cider's config.

## The "MusicKit route": `/api/v1/amapi/run-v3`

- `POST /api/v1/amapi/run-v3 {"path": "/v1/..."}`: Cider runs that
  **GET** against `api.music.apple.com` with its developer token and the
  user's music-user token (MusicKit's fetch in the renderer). The reply
  is `{"data": <Apple's JSON>}`. On failure it's `{"data": {"data": [],
  "errors": [{code, title}]}}`, e.g. `TOKEN_INVALID` while signed out,
  still with HTTP 200.
- `POST .../run-v3turbo {path}`: the same, but it follows the
  pagination (`next`) in a worker and returns every page merged: a
  whole library in one call.
- **Only GET**: the body has nothing but `path`. So catalogue search
  (`/v1/catalog/{sf}/search?term=&types=songs,albums,artists,playlists`),
  charts, recommendations, recently played, song/album/artist details,
  ISRCs (`/v1/catalog/{sf}/songs?ids=` or `filter[isrc]=`) all work. No
  library *writes*: no new playlist, nothing added to one, no
  reordering. Those exist only as POSTs in Apple's API, and nothing here
  forwards one. The storefront (`{sf}`, e.g. `de`) comes from
  `/v1/me/storefront` through run-v3 itself.
- No scope check: any valid token runs it. Ask for the scopes we use
  anyway (the dialog shows them to the user).

## Live state: socket.io

- socket.io (engine.io v4) on the same port. Cider broadcasts
  `API:Playback` messages `{type, data}` to **every** connected socket,
  token or not (`io.emit`; the auth token only matters for the
  renderer's own private room).
- Events (from the catalogue): `playbackStatus.nowPlayingItemDidChange`
  (name, artist, album, artwork url/w/h, duration ms, inLibrary,
  inFavorites, shuffle/repeat, flavor), `.nowPlayingStatusDidChange`,
  `.playbackStateDidChange` (`playing|paused|stopped`),
  `.playbackTimeDidChange` (~1 Hz: time, duration, remaining,
  isPlaying), `.transitionStarted/Completed` (crossfade, gapless,
  automix), `playerStatus.volumeDidChange|repeatModeDidChange|
  shuffleModeDidChange`, `audioStatus.crossfadeChanged|automixChanged|
  atmosChanged|qualityChanged` (flavor + label: "AAC 256kbps", ...),
  `queueStatus.queueChanged` (position, total), `.smartQueueChanged`.
- From C, without a WebSocket: engine.io's **HTTP long-polling**
  transport is plain HTTP. `GET /socket.io/?EIO=4&transport=polling`
  returns `0{"sid":...,"pingInterval":...}`; `POST` `40` with that
  `sid` joins the default namespace; each further GET returns when
  there's something: packets split by `\x1e`, `2` a ping (answer with a
  POST of `3`), `42["API:Playback",{...}]` an event. ctui-mus's
  `mus_net_http()` does all of that today (it can POST, its replies
  come whole). Around 150 lines plus a parser to fuzz.
- Fallback without it: `GET /api/v2/playback` once a second while
  visible.

## The old v1 API and the rest

- `/api/v1/playback/*` is still there (the session-110 list:
  `now-playing`, `playpause`, `queue` + `move-to-position` /
  `change-to-index` / `remove-by-index` / `clear-queue`, `volume`,
  `add-to-library`, `set-rating`, toggles). Replies are `{"status":"ok",
  ...}` with no error codes, and it has no scopes. v2 replaces all of
  it: use v2.
- `/api/v1/lyrics/:id`: Cider's own lyrics service (submit, a
  leaderboard, a profile). The old docs called it non-functional;
  unverified (c0).
- `/api/v1/parties/*`: Cider's listening parties (create, join, kick).
  Not for us.
- **`/api/v1/audiocasts/audio.mp3`**: Cider's "cast" feature. Once
  `POST /audiocasts/toggle-cast {enable:true}` is sent, the renderer
  encodes what it plays to **MP3** (lamejs, 44.1 kHz VBR) and the server
  streams it chunked to anyone who GETs it, **with no token at all**.
  ctui-mus's m8 radio already plays MP3 streams, so technically it could
  play Cider's audio itself, with ctui-mus's DSP and visualizers. **Not
  proposed**: it's decrypted Apple Music re-encoded lossy-on-lossy
  (AAC 256 -> MP3), seconds of latency, open to the LAN, and it turns
  "drive Cider" into "take Apple's audio out of Cider". That's past the
  controller-only line mus_overhaul.md agreed (Cider "as a *controller
  only*, because of DRM") and close to the streaming line. The user's
  call if ever; it isn't in the steps below.

## Corrections to music-streaming.md (session 110)

- The port is on **all interfaces**, not localhost. With
  `apiTokensRequired: false` anyone on the network could drive playback.
  Even with tokens, socket.io (what's playing) and audiocasts (the
  audio itself) are open to the LAN. Worth a firewall rule for 10767
  unless the phone is to reach it (server_remote_control.md would go
  through the hub anyway).
- "API tokens set up": the config has none now (`apiTokens: []`), so
  c0 starts with getting one (auth/request, or Settings > Connectivity).
- `run-v3` is a **POST** with `{path}`, and its JSON comes wrapped in
  `data`.
- Queue indexes: v2's are 0-based (v1's docs said 1-based).

## Where it fits in ctui-mus

**Not as a `MUS_SOURCE`.** `src/sources/source.h`'s items *play in
player-core* (a URL becomes a playlist entry). Nothing from Apple Music
can: Cider is the player, ctui-mus only the remote. So it's a second
*player*, beside player-core, not a source feeding it.

What the GUI binds today (counted): `mus_player_snapshot()` 11 times,
`mus_player_get_cover()` 4, about 15 `mus_player_cmd_*` (play, pause,
stop, next, prev, seek, volume, play_index, set_list, order, queue add
and clear, stop_after, replaygain), all in `main.c` and
`playlist_view.c`. Small, and it already runs through one snapshot
struct and one command queue (DESIGN.md's boundary). So:

- **A front** (`src/gui/front.c`, GUI-side): "the player that's
  active". Local is player-core as now. Cider fills the same
  `MUS_PLAYER_STATUS` fields the widgets read (state, position, info:
  title/artist/album/duration, volume, order from shuffle/repeat,
  `output` = "Cider", `station`-like a quality label) and maps the
  transport commands to v2 POSTs. Commands that have no Cider meaning
  (replaygain, set_list, stop_after) do nothing there. Starting
  something on one side pauses the other.
- **The Cider client** (`src/remote/cider.c` + `cider_poll.c`,
  GUI-side because it reads JSON with ctui's parser, as `src/sources/`
  does): the v2 calls, run-v3, the token request, the socket.io poller
  on a thread of its own (the sources worker's pattern). Each event
  updates a status copy under a mutex; the front reads it each tick.
- **Cover**: the artwork URL (`is1-ssl.mzstatic.com`, HTTPS, the size
  already in it) fetched through `src/net/` (TLS is there), handed to
  the existing cover path (the `MUS_COVER_ART_SNAPSHOT` shape,
  generation bumped per track). The now-playing and art widgets then
  work unchanged.
- **Panels** (layout_view's panel kinds, in the look):
  - `applemusic`: the library as a tree (playlists / albums / artists /
    songs, paged by 200 through v2 library), Enter plays
    (`play-collection`, or `play-id` for a song), the context menu has
    Play next / Play later (`queue/add-*`).
  - Search: catalogue search through run-v3, results in the same table
    (songs / albums / artists / playlists), the stations panel's shape.
  - `ciderqueue`: Cider's queue, live (`queueChanged` -> refetch the
    slice), jump / move / remove / clear. The local playlist view stays
    local: Apple items never go into ctui-mus playlists (they couldn't
    play without Cider). A `cider:` URI scheme for them is left for
    later.
  - Love / dislike / add-to-library on the now-playing context menu.
- **Visualizers**: nothing from Cider reaches ctui-mus's audio tap.
  Option: a PipeWire *capture* stream on Cider's node (ctui-mus already
  links PipeWire for output) into audiovis's ring while the Cider front
  is active, which is what ctui-wm's viz plugin does. Separate and
  optional.
- **When Cider isn't running**: the panels say so (connection refused
  on 10767) with "Start Cider" (`cider` from PATH, detached). The token
  lives in ctui-mus's state dir (0600); a 403 `UNAUTHORIZED_APP_TOKEN`
  offers a new request.
- **Testable headless**: `tools/cider_fake.py` (Python, like
  ctui-wm's mail/qobuz fakes) speaks v2 + run-v3 + engine.io polling,
  replies recorded from the real Cider in c0. ctui-mus's tests run
  against it; the socket.io/engine.io packet parser gets a fuzz case.

## Effort

| Step | What | Size |
|---|---|---|
| c0 | **Done (session 180)**. The user, live: Cider running, a token approved through `auth/request` (a curl), then `events/catalog`, `playback`, `queue`, one library page, one run-v3 search, and a polling session's events recorded. Settles the shapes and the lyrics question. | ~0.25 |
| c1 | `src/remote/cider.c` (v2 + v2 amapi + auth request, JSON -> structs) + the engine.io poller + `tools/cider_fake.py`; tests against recorded replies; fuzz the packet parser | ~1 (~700 lines + tests) |
| c2 | The front (player-core / Cider behind one face), now playing + transport + seek + volume + cover from Cider; the "not running" / token states | ~1 |
| c3 | Panels: library tree, search, Cider queue, love/add; Apple playlist edits through `/api/v2/playlists` (optional) | ~1-1.5 |
| c4 | (optional) PipeWire capture of Cider's node for the visualizers | ~0.5-1 |

**About 3-4 sessions in all** (c4 extra). That's more than
music-streaming.md's 1-2 for a separate ctui-music app. The difference
is the front, which a standalone app wouldn't need; in exchange Apple
Music lives in ctui-mus's look, layout and widgets instead of a second
player app. Nothing in ctui (the library) changes; it's all ctui-mus
code.

Risks:
- **Cider is proprietary and moves**: v1 -> v2 in one major version,
  the docs wrong twice. Keep everything Cider-specific in
  `src/remote/cider*.c`, and have c0 compare against
  `events/catalog` again after each Cider update.
- **Fire-and-forget controls**: the UI shows the state the events
  report, never the state we asked for (an Apple hiccup otherwise leaves
  the button wrong).
- **Apple's terms**: driving Cider through its own published API is
  what the API is for. Cider's developer token (`client/tokens`) and the
  audiocast stream stay unused (above).

## Open (user)

- Whether to build it, and when (mus_overhaul.md m8 parks providers
  "until the need arises").
- The visualizer capture (c4): wanted or not.
- A firewall rule for port 10767: moot while Cider binds 127.0.0.1
  (c0); only if that changes.
- Lyrics: a new token with the `lyrics` scope if ctui-mus is to show
  them (c0 found the route).
