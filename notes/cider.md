# Cider's API, and Cider in ctui-mus (study, session 178; the user's calls and steps, session 212)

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

## The user's calls (session 212): full integration

"Ideally the end-goal here is (reasonably) full integration into
ctui-mus." The four open questions answered:

- **Mixed playlists**: a `cider:` entry sits in any ctui-mus playlist
  beside local files and plays through Cider when the sequence reaches
  it (below, c4). Not the study's separate-panels-only plan.
- **Apple playlist edits**: yes, through `/api/v2/playlists` (c5).
- **Lyrics**: yes, into session 211's `lyrics` panel. A new token was
  approved with the scope (`playback queue library audio lyrics`; the
  old one kept as `cider.token.old`).
- **Visualizers (c6)**: wanted, but "let's discuss the architecture of
  this once we get there, I have ideas": nothing designed before that
  talk. Talked through in session 214: their idea was to splice Cider's
  stream into ctui-mus directly (taken from PipeWire, not pw-cat, the
  plumbing following source changes), with ctui-mus's own DSP on top
  (crossfade, mix, EQ) later. Split in two at their word: the **tap**
  now (a passive capture into the visualizers), the **insert** (Cider's
  stream moved to a sink of ours, through a mixer + the DSP chain, out
  our output) later. RAM only, both: never a file, socket or log.

Checked again this session: still Cider 4.0.9.1, `events/catalog`
identical to c0's recording, the old token still good.

**Lyrics, from Cider's runtime code** (the routes aren't in the
catalogue; Cider serves its newer code itself, cached under
`~/.config/sh.cider.genten/Cache/`, not in `app.asar`):
`GET /api/v2/lyrics/current?words=&ttml=`, `/lyrics/:id` (+
`provider=apple-music|musixmatch|netease|user`), `/lyrics/:id/
variations[/:n]` (community ones), `/lyrics/:id/translations?language=`,
`/lyrics/languages`. A reply is `{id, source: {provider, timingType
(Line|Word|...), language, contributorName?}, writers[], lines: [{start,
end (seconds), text, empty, songPart, isDuet, isBackground, words?}]}`;
errors 404 `LYRICS_NOT_FOUND` / `NO_CURRENT_TRACK`, 504
`LYRICS_TIMEOUT`. Times: a catalogue song 0.8 s (cached after: 5 ms);
`current` on a paused, not yet rendered track 9 s for a 404. **Every
lyrics call resets Cider's own lyrics engine** (`lyricsList = []`, then
loads the asked song): asking for another song's would change what
Cider's window shows, so ctui-mus only ever asks for the current one.
Recorded: `~/.cache/ctui-mus/cider-c0/v2_lyrics_*.json`.

**Mixed playlists, how**: player-core owns the sequence (order, queue,
stop-after: `sequence.c`), so the hand-over goes there, Cider-blind: an
**external entry** is one whose path has a scheme the GUI registered
(`cider:`). The core doesn't open it: it reports the entry (a state of
its own, `list_index` set, the output idle) and waits; the GUI's front
plays it in Cider (`play-id`, Cider's autoplay off while it does so its
queue doesn't run on), watches the events until it ends (or the user
skips), then tells the core it's done (or "next" / "prev" / a seek
target); the core advances by its own order as for a local track.
Shuffle, the queue, stop-after and repeat stay one implementation.
Apple entries in a playlist carry their title / artist / album /
duration (the library can't read tags from them), refreshed from the
catalogue when seen. The gap at a hand-over: Cider's start latency
(~0.3-1 s), measured in c4.

## Remote players as plugins (the user's call, session 212)

"A similar idea to our existing plugin system on this, to make
integrating other sources like YT Music etc. easier down the line": the
GUI and player-core never talk to Cider, only to **`MUS_REMOTE`**
(ctui-mus `src/remote/remote.h`), a vtable Cider fills first. Its rules
are the decoder plugins' (`src/player/plugin.h`): one vtable per
player, a NULL slot = not implemented, slots only ever appended.

- **A remote player is something else that plays** (Cider; later MPRIS
  in general: one plugin would drive spotifyd, a browser tab, ...). A
  service whose audio ctui-mus decodes itself is a `MUS_SOURCE`
  instead (its search gives URLs player-core plays: the DSP and the
  visualizers for free). Which one YT Music would be depends on how it's
  played; the streaming line (DRM, ToS) applies either way.
- **Commands + a status, never a blocking getter**: a remote is
  event-driven and its commands return before they're done. The slots
  queue and return; `status()` is a cheap copy (link, state, position,
  the current item's info, volume, shuffle / repeat, generations, the
  last error) read every GUI tick.
- **A remote claims a URI scheme** (`cider:`; `cider:songs/1440871397`,
  `cider:library-songs/i.abc`): playlist files stay lists of URIs, and
  c4's external entries in player-core only see "a registered scheme".
- **The slots** (required: `start`, `stop`, `status`, `play`, `pause`,
  `resume`, `stop_playing`, `seek`; optional, NULL when not had):
  - general media info: `status()`'s current item (title, artist,
    album, length, track / disc, its URI and artwork URL); `cover()` the
    current item's picture bytes (fetched by the plugin, 1 here / 0
    coming / -1 none); `describe(uri)` an item that isn't playing
    (c4's playlist rows; same 1 / 0 / -1);
  - playback: `play(uri)` an item (c3 / c4), `pause`, `resume`,
    `stop_playing`, `seek`, `volume`, `next` / `prev` (the remote's own
    queue: Cider started from its own window), `order` (shuffle on / off,
    repeat none / one / all);
  - `lyrics()` the current item's (1 / 0 / -1, the lyrics panel's);
    `connect()` asks for access (Cider: its approve dialog), the result
    in the status's link;
  - appended later: browse / search (c3's panels for any remote that has
    them), the remote's queue, playlist writes (c5), and **the
    visualizers' slot, `audio()` (c6: the stream to capture)**.
- **In-tree first, a `.so` later**: Cider's code reads JSON with ctui's
  parser, and a plugin `.so` links none of ctui-mus's core, so the dlopen
  form waits until a second remote brings heavy libraries of its own;
  the vtable is the same either way.
- **The GUI's front** (`src/gui/front.c`): the active player is the one
  that last started playing (local or a remote); starting one pauses the
  other, Cider started from its own window included. The toolbar,
  status panels, window title, now playing, art, properties and lyrics
  read the front's `MUS_PLAYER_STATUS` (the remote's filled in: `output`
  its name, `path` its URI); the playlist's "follow the playing row"
  stays player-core's.

## Steps (revised, session 212)

| Step | What | Size |
|---|---|---|
| c1 | `src/remote/cider.c`: the v2 calls (playback, queue, audio, library, amapi search / catalog, playlists, lyrics), the token request, replies into structs; the engine.io poller and its packet parser; `tools/cider_fake.py` from the recordings; tests; a fuzz case for the packets | ~1 |
| c2 | `MUS_REMOTE` (above) with Cider as its first; the front: the active player behind the GUI's one face (now playing, transport, seek, volume, shuffle / repeat, cover); "not running" / access states, Connect; Cider's lyrics into the `lyrics` panel; `tools/cider_fake.py` | ~1.25 |
| c3 | Panels: the Apple library tree, catalogue search, Cider's queue; love / dislike / add to library | ~1 |
| c4 | Mixed playlists: player-core's external entries, `cider:` entries (from the panels by drag / menu, kept in playlist files with their tags), the hand-over both ways | ~1 |
| c5 | Apple playlist edits through `/api/v2/playlists` (create, rename, add / remove / move, history + restore) -- built, session 213 | ~0.5 |
| c6 | The visualizers on Cider's audio: the tap (a passive PipeWire capture of Cider's stream into audiovis-core), the user's call in session 214 -- built, session 214 | ~1 |
| c7 | The insert: Cider's stream through ctui-mus's DSP (crossfade with local tracks, EQ) -- deferred by the user (session 214) to a set of tasks of its own, not designed | ? |

About 5 sessions to c5.

**c1 built** (session 212, ctui-mus `src/remote/`): `eio.c` (engine.io
packets, socket.io's namespace / ack id taken off), `cider_parse.c`
(what's playing, pages of the library / queue / search, lyrics, error
replies, the events; library entries' types from their id prefixes,
artwork templates sized to 600), `cider.c` (the calls, bodies with ids
checked before they go into a path or JSON, the token request and file),
`cider_live.c` (the event poller + the command sender). Checked
read-only against the real Cider (what's playing, a library page, the
queue, a search, the live link); found on the way: `/playback`'s
`state` is `stopped` for a paused track (the seed asks
`/playback/state` too), library entries carry no `type`. Tests
`tests/gui/cider_test.c` (a loopback Cider), fuzz case `cider`.
`tools/cider_fake.py` moved to c2, where a running ctui-mus needs a
Cider to talk to headless.

**c2 built** (session 212): `src/remote/remote.h` (the vtable above),
`cider_remote.c` (Cider behind it: the cover and lyrics fetched when
first asked for, connect() on a thread of its own), `src/gui/front.c` +
`front_map.c` (the active player; the toolbar, status panels, title, now
playing, art, properties and lyrics read the front), the action
`remote_connect` (no key; "Connect to Cider..." in the right-click menu
while Cider refuses us; a flash once when that starts), properties'
"Location" row for an item that isn't a file, `tools/cider_fake.py` (a
stand-in Cider: v2, engine.io, art, lyrics, the token request).
Decisions on the way: a Cider that hasn't let us in never becomes the
active player (it couldn't be paused, so its track changes would keep
pausing ours); `/playback`'s "stopped" with an item counts as paused;
the order cycles through the four a remote has. Checked headless
against the fake: Cider's track shown in every panel, pause / next /
order sent, a local file played pausing Cider and Cider's own play
pausing ours, Connect from no token to up. Not tried against the real
Cider (its commands play audio: with the user). The user tried it live:
"confirmed working".

**c3 built** (session 212): `MUS_REMOTE` grew the list slots (`list`,
`queue`, the queue's edits, `rate`, `keep`; `in_library`, `rating`, the
queue / library generations in the status), filled by
`src/remote/cider_lists.c` (`cider_remote.c` split: `_internal.h`). Two
panels over them, nothing of Cider in either: `remote` (the library as a
tree -- Playlists, Albums, Artists, Songs, Recently added -- pages of
100 taken in a tick at a time, `/` a catalogue search on top, Enter /
`i` / the menu) and `remote_queue` (Cider's queue, the playing one
marked; Enter, `d`, `K` / `J`, clear). Both in the default layout's
library tabs (the "every panel placed" rule). Where things open: a
library album / playlist its `/songs`, an artist its `/albums`; a
catalogue album / playlist `amapi/catalog/TYPE/ID`'s
`relationships.tracks` (one call, its tracks at once); a catalogue
artist `amapi/raw/v1/catalog/$STOREFRONT/artists/ID/albums` (Cider puts
the storefront in). Checked read-only against the real Cider (every
list shape: 9 playlists, 2024 songs paged, 320 artists, a search of 41,
a catalogue album's 13, an artist's 38, the queue's 13 at 10) and
headless against the fake (browsing, search, play, the queue's edits).
Panels for an existing config: a config's own layout never gains new
panels, so ctui-mus now says once which ones a layout leaves out
(`config/panels_seen.c`, session 212). Not done: a catalogue playlist's
tracks past Apple's first page (its
`relationships.tracks.next`), playing a song from inside an album in
the album's context (Cider's API plays the song alone).

**c4 built** (session 213): player-core's **external entries** -- a
scheme registered before it starts (`mus_player_external_scheme()`,
the front's: `cider`) makes an entry of it a state of its own,
`MUS_TRACK_EXTERNAL`: nothing opened, the output played out and closed,
`path` / `list_index` / a track start of its own in the status; the core
waits for `mus_player_cmd_external_done(serial)` (a stale serial
ignored) and goes on by its order, queue and stop-after as after a track
of its own (`advance()`); next / prev / a pick move on from it as from
any track, pause and seek don't apply. **The hand-over** (`gui/front.c`;
its rules pure in `front_map.c`, `mus_handover_step()`): the front sees
`EXTERNAL`, sets the remote's repeat to none if it wasn't (the list
repeats, not Cider), plays the URI there; each tick decides: **done**
(it stopped at its end, paused at or back to 0 after being within 3 s of
it, another item after its end -- autoplay -- or round again from its
end), **left** (another item halfway, stopped halfway, the link gone: the
user took Cider over, the list stops), **failed** (no start within 10 s,
an error before it started, Cider down: flashed and skipped, the list
stopped once as many failed in a row as it has entries). While ours
plays, the toolbar / now playing show Cider's status with the list's
place, order and queue; next / prev / the order go to the list, stop to
both. **Playlist files** keep the tags (`MUS_PLAYLIST_ENTRY.artist /
album / duration`): `#EXTINF:LEN,Artist - Title`, `#EXTART:`, `#EXTALB:`
(other players read them), read back with the title unprefixed; the rows,
grouping and the `/` filter use them. **Adding**: `i` (and the menu's
"Add to playlist") in the Cider panel puts the cursor's song in the
shown playlist, or an album's / a playlist's songs once all their pages
came (gathered over the ticks, shown or not); `i` was "play later"
before (that stays in the menu). Not done: `describe()` (a row's tags
refreshed from the catalogue: the stored ones are shown), the gap at a
hand-over not measured against the real Cider. Checked headless against
the fake (play-id now plays a song alone and stops at its end, as Cider
with autoplay off): a WAV, the Cider song, a WAV played through; next
and stop during the Cider song; Cider down skips it. Tests: player_test
(external entries), cider_test (the hand-over's step), plstore_test /
playlist_test (the tags both ways), remote_view_test (add); fuzz case
`radio` takes the `#EXTINF` length. Not tried against the real Cider.

**c5 built** (session 213): the playlist writes, read from the code
Cider serves itself (`Cache_Data`, its zod schemas): `POST /playlists
{name, tracks[<=100], allowLibraryImport}`, `PATCH /:id {name}`, `POST
/:id/tracks {tracks, allowLibraryImport}`, `DELETE /:id/tracks {indices}`,
`POST /:id/tracks/move {from, to}`, `GET /:id/history` (`{entries:
[{timestamp, trackCount, tracks}]}`), `POST /:id/history/restore
{timestamp}`; track refs `{id, type}` of `songs` / `library-songs` /
`music-videos` / `library-music-videos`, a catalogue one only with
`allowLibraryImport` (it goes into the library: we always pass it, as
Apple Music's own default); `canEdit` false 403, smart 409, a stale
count 409, the Time Machine 10 versions, **10 writes a minute** per
token (429 with Retry-After). `MUS_REMOTE` grew `pl_create / pl_rename
/ pl_add / pl_remove / pl_move / pl_restore`, `MUS_REMOTE_ENTRY.editable`
and `.version`, the kind `VERSION`, and two `where`s: `"playlists"` (the
remote's own, remote-neutral) and `"history:URI"` (newest first: we sort,
Cider's order isn't said). Writes go through `mus_cider_live_write()`
(never folded into a waiting command of the same path, as volume and
seeks are). The panel: `d` / `K` / `J` on a song of an editable
playlist (shown at once; a run of moves sent as one move when the keys
rest 1.2 s, before a removal, or before a rebuild), the menu's **Add to
Apple playlist ▸** (the editable ones, listed by the panel on its own
whenever the library generation moves; then **New playlist...**: the
cursor's songs as its first, an empty one from a section), **Rename the
playlist...**, **History** (a "History: NAME" node on top like the
search's; Enter on a version restores it), and the playlist's **Send to
Apple playlist ▸** for `cider:` entries in a ctui-mus playlist. Checked
headless against the fake (now with the writes, the history, the rate
limit, a read-only "Favourite Songs"): a move sent as one, the history
opened and a version restored, a read-only playlist's songs added to
Mix. Tests: cider_test (every write's path and body, two adds both
sent, a catalogue playlist never written, the history sorted and
titled), remote_view_test (a stub with playlists: moves, removal by the
moved place, adds, new, rename, history, restore), ctxmenu_test; fuzz
`cider` takes the history (3 min). Not run against the real Cider: its
writes change the user's Apple library.

**c6 built** (session 214, the tap). Facts first, from the live graph:
Cider's stream is a pipewire-pulse client node, `application.name` and
`application.process.binary` "Cider", `node.name` "Cider", 48 kHz,
`target.object` pinned to the Focusrite by WirePlumber (it matters for
c7's move); the registry's global props carry `application.name`,
`node.name`, `media.class` and the serial (no bind needed). Chromium
drops the stream after an idle and makes a new node on the next play
(seen: gone at a song's end). `pw-record --target SERIAL` with
`node.passive` captures it (a pipe, measured, nothing kept). **Cider's
volume (MusicKit's, 0.02 here) is applied before the stream**: the
node's own PipeWire volume is 1.0, the capture's peak was -56 dBFS on a
mastered track's outro; scaled back by 1 / volume (linear: an
HTMLMediaElement's volume is) -- not yet checked at a second volume.

Built in ctui-mus: **capture-core** (`src/capture/`, headless, no
ctui): a pw_thread_loop of its own, the registry's `Stream/Output/Audio`
nodes, `mus_capture_pick()` (the newest matching serial), one capture
stream (`target.object` = the serial, `node.passive`,
`node.dont-reconnect` so it never lands on a mic, F32 stereo at the
stream's rate), remade when the picked node changes, dropped when the
front stops following; a PipeWire restart retried every 3 s; a status
through a seqlock snapshot (nothing on stderr: the TUI owns it).
**audiovis-core's inputs**: two SPSC rings (player-core's router sink,
the capture's), `mus_audiovis_select()` (a switch drops the new one's
backlog: `mus_ring_discard()`), a gain per input. `MUS_REMOTE` grew
`audio()` (`MUS_REMOTE_AUDIO`: a capture match, `volume_before`);
Cider's says "Cider", a test's Cider none unless
`CTUI_MUS_CIDER_AUDIO` (a fake never listens to the real one). **The
front** (`audio_tick()`): while the remote is the active player and has
a stream, the capture follows it (started the first time only), the
visualizers read the capture input, its gain `mus_front_capture_gain()`
(1 / volume, at most x1000); otherwise player-core's input. Checked:
tests capture_test (pick; no PipeWire; under `tools/pw-private.sh` a
player of its own captured, gone, a new node captured again, unfollowed:
also under ASan + TSan), audiovis_test (inputs, backlog, gain),
ring_buffer_test, cider_test; end to end on the private PipeWire:
ctui-mus vs the fake Cider (playing) and a stand-in "FakeCider" stream
(`pw-play`), the log saying "capturing FakeCider's mus-test-player" and
the FFTs running on. make check clean, screens same. The user tried it on the real Cider:
"confirmed".

The rest of this note is the study as written
(session 178) and c0; where they disagree with the above, the above
wins.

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
