# Music streaming services (study, session 110)

How far a streaming service -- Apple Music first, it's the user's --
can come into the TUI. A study only; nothing built.

## The wall: the audio is DRM'd

Apple Music's full tracks are encrypted: FairPlay on Apple's own
players, Widevine in every other browser (MusicKit JS on
music.apple.com). A player of our own would have to be a Widevine CDM,
i.e. get around the DRM: out, not a line we cross. So **something
DRM-capable plays and ctui-wm drives it**. On Linux that is one of:

- **Cider** (installed: `cider` 4.0.9, config in
  `~/.config/sh.cider.genten/`): a proprietary Electron (castlabs,
  Widevine) Apple Music client. Up to 256 kbps AAC; no lossless/Atmos
  (Widevine L3, like any Linux browser).
- **music.apple.com in Zen** (its `gmp-widevinecdm` is there): same
  quality, but nothing to drive besides MPRIS.

Lossless, local downloads, "own player" are therefore off the table for
Apple Music, whatever we build.

How Cider plays (looked at the install, session 110 side note): it's a
web app in a Widevine-capable Electron (43.0.0 / Chrome 150, 352 MB in
`/usr/lib/cider`; the Widevine CDM 4.10.3050.0 fetched by the component
updater into `~/.config/sh.cider.genten/WidevineCdm/`, the castlabs
Electron way). Its UI bundles Apple's **MusicKit JS**
(`resources/spa/assets/MusicKit-*.js`): MusicKit gets the encrypted
HLS stream (AAC in fMP4) and asks Apple's license server for keys with
a developer token (Cider's own) + the user's music-user token; the CDM
decrypts inside itself and Chromium's media stack decodes and hands PCM
to PipeWire. Nothing of that is Cider's own -- it's the same path as
music.apple.com in any Chromium/Firefox. A leaner host of our own
(a hidden page running MusicKit JS in a Widevine browser engine) would
need our own developer token (the paid program; borrowing Cider's or
the web player's embedded one is using someone else's credentials),
and still weighs a browser engine: little gained over Cider hidden in
its tray. Getting at the audio before or instead of the CDM is DRM
circumvention: not explored.

## What's already there for free

- **MPRIS**: Cider has it on (`client-options.yml`: `useMpris: true`,
  `mprisPromoted: true`); Zen too. `src/services/media.c` follows any
  MPRIS player, so the media widget already shows Cider's title/artist
  and does play-pause/next/previous/seek. Missing there: cover art
  (`mpris:artUrl`, not read yet) -- a small, general addition.
- **viz**: Cider's audio goes through PipeWire; the visualizer shows it.
- **Last.fm scrobbling** (ctui-wm-integrations.md, ideas): built on
  MPRIS, it would count Cider plays with nothing Apple-specific.

## Cider's local API: the real lever

Cider serves a REST API on `http://localhost:10767` (Settings >
Connectivity > Manage External Application Access; the user's config
has `connectivity.webSockets.enabled: true` and API tokens set up).
Every request carries the token in an **`apptoken`** header (its docs
say `apitoken`: wrong, Cider-2 issue #1353). Documented
(cider.gitbook.io ".../1.client/rpc"):

- `/api/v1/playback/`: `now-playing` (an Apple Music song object:
  artwork URL template, ids, duration), `is-playing`, `play`/`pause`/
  `playpause`/`stop`/`next`/`previous`, `seek {position}`, `volume`,
  `queue` (+ move / remove / clear, 1-based), `play-item {type,id}`,
  `play-next`/`play-later {type,id}`, `play-url`, `add-to-library`,
  `set-rating`, repeat/shuffle/autoplay get + toggle.
- **`/api/v1/amapi/run-v3 {path}`**: runs any Apple Music API v3 GET
  with *Cider's* developer token and the user's music-user token and
  returns the raw JSON. That's the catalogue search
  (`/v1/catalog/{sf}/search?term=...&types=songs,albums,artists,playlists`),
  the library (`/v1/me/library/playlists`, `.../songs`, `.../albums`),
  recently played, recommendations, charts, lyrics-less song details.

So a TUI gets search, library, playlists, queue and control **without an
Apple developer account of our own** and without holding Apple
credentials: Cider holds them. Live state: MPRIS signals (already
followed) cover play state/track changes; Cider also has a socket.io
feed on the same port (event names undocumented: check live if MPRIS
isn't enough -- polling `now-playing` every second while visible is the
fallback).

Caveats:
- **Proprietary and moving**: the docs moved once already (v2.cider.sh
  legacy -> gitbook), header name wrong in them, lyrics endpoint listed
  as non-functional. Verify on 4.0.9 before building (below); keep the
  Cider-specific code in one small file so a change is one place.
- Cider must be running (it can sit hidden in its tray); if it isn't,
  the app says so and offers to start it.
- The token is a secret: read it from Cider's `spa-config.yml`
  (`connectivity.apiTokens`) at start rather than copying it into our
  config -- or, if the user prefers, `apiTokensRequired: false` (the
  port is localhost-only; any local process could then drive playback).
- `run-v3` is GET-only as documented: library *writes* (add to a
  playlist, create one) likely aren't reachable; `add-to-library` for
  the playing song is.

## Without Cider: Apple's own API

- **iTunes Search API** (`itunes.apple.com/search`, `/lookup`; already
  in the integrations table for podcasts): free, no auth, catalogue
  search with artwork and a **30 s unencrypted AAC preview**
  (`previewUrl`). Enough for "look up / preview", not listening.
- **Apple Music API proper** (`api.music.apple.com`): a developer token =
  an ES256 JWT signed with a MusicKit key, which needs the paid Apple
  Developer Program (99 USD/year); the user's library also needs a
  music-user token, only obtainable through MusicKit JS's sign-in in a
  browser. Playback still DRM'd. All cost, no gain over Cider's proxy.

## YouTube Music (the user has it through YouTube Premium)

Far more open in practice, less official:
- **No DRM on the audio** (Widevine only guards paid films/some
  shows). Streams are plain Opus/AAC behind signed, scrambled URLs and
  lately "proof of origin" tokens; yt-dlp keeps up with those. With the
  account's cookies, Premium's 256 kbps AAC (itag 141) is offered.
- **Library/search**: no official YT Music API. The YouTube Data API v3
  (free key, 10k units/day, OAuth for the user's data) sees playlists
  and likes ("LM" playlist) but nothing Music-specific. The Music app's
  own InnerTube API (what `ytmusicapi`, Python, speaks, with browser
  cookies or its OAuth) has search, library, playlists, history, radio,
  lyrics: unofficial, changes now and then.
- **Playing**: mpv + yt-dlp as children (mpv's JSON IPC socket to drive
  it; MPRIS through the mpv-mpris script, so the media widget follows);
  audio only, `--no-video`. Neither is installed yet.
- **Rules**: YouTube's terms forbid access other than through its own
  players, so this breaches ToS (account risk: small, not zero; unlike
  DRM, it isn't circumvention of encryption -- though a Hamburg court
  (2021, youtube-dl/Uberspace) treated the URL scrambling as a technical
  measure; contested). The user's call.
- **ToS-clean alternative**: music.youtube.com in Zen, driven like the
  user's `~/Projects/ff-yt-remote` drives YouTube (extension + Cast);
  MPRIS already shows it.

A ctui-music over this: the same screen as the Cider plan (now
playing, queue, search, library), backends = InnerTube (search/library)
+ mpv (playing); the queue is ours. Heavier than the Cider route (a
second unofficial API to follow, yt-dlp updates), but the player is
ours: no Electron (mpv audio-only: a few tens of MB, a guess to measure).

## Other services, for comparison

| Service | Full playback without a browser/DRM host | Route |
|---|---|---|
| Apple Music | no (FairPlay/Widevine) | drive Cider (above) |
| Spotify | yes (Premium): librespot plays Vorbis, no Widevine | librespot/spotifyd as a Connect device + Web API for library (own client id, free) |
| YouTube Music | yes: yt-dlp gets the audio | mpv child, like YouTube playback (integrations tier 3) |
| Tidal | partly (non-DRM FLAC for many tracks, DRM'd for others) | unofficial, breaks |
| SoundCloud | yes for most | already in feeds (s2); streaming = api-v2 client id |
| Bandcamp / radio | yes | plain HTTP / Icecast (integrations: radio) |

Apple Music is the *least* open of the big ones; Spotify would be the
most integrable (a real player in-process via librespot's protocol,
though that's reverse-engineered too).

## Which service *allows* a third-party client (checked 2026-09-30)

- **Spotify**: control is official -- the Web API (OAuth; dev mode:
  since Feb 2026 Premium-only and 5 users per app, fine for one person;
  extended quota needs a business + 250k MAU) searches, reads the
  library and drives any Spotify Connect device (the desktop app, a
  phone, a speaker). Playing in our own process is not: the Web
  Playback SDK is a browser + Widevine, the embedded SDK is for
  hardware partners; librespot is a reverse-engineered client (ToS, and
  it handles Spotify's own stream encryption: grey, not for us).
- **TIDAL**: a public developer platform (API + SDK, non-commercial use
  allowed) but audio "flows exclusively through the TIDAL Player SDK",
  which exists for Web, Android and iOS only (no native desktop); the
  API alone gives metadata and 30 s previews. Third-party app review has
  been stalled since 2025 (tidal-music discussion #179: nothing moved as
  of April 2026).
- **Qobuz**: the friendliest in spirit (hi-fi partners everywhere,
  audio is plain FLAC, no DRM) but the API is partner-only: an app id +
  secret on request to api@qobuz.com, not guaranteed; hobby tools scrape
  the web player's id (someone else's credentials). Qobuz Connect can't
  be driven by third-party apps.
- **Apple Music**, **YouTube Music**: above.
- **Fully open**: music you own. Bandcamp purchases (DRM-free
  downloads), a local library, a self-hosted Navidrome/Jellyfin
  (OpenSubsonic API): everything official, playing ours (libsndfile /
  ctui-audio, mpv).

So: Spotify is the one that officially lets a TUI *drive* it (search,
library, queue, playback on a Connect device) on a personal key. Nobody
officially lets a native Linux client *play* the stream; Qobuz might,
by email.

## What a build would look like

**ctui-music** (`apps/music/`, a built-in app like ctui-feeds), talking
to Cider over plugins/net's HTTP client (plain HTTP to localhost -- no
TLS):

- *Now playing*: cover (kitty image, the markup/feeds image path),
  title/artist/album, a drawn progress bar in the look, controls,
  volume, shuffle/repeat.
- *Queue*: the table widget, reorder (move-to-position), remove, clear.
- *Search*: entry -> `run-v3` catalogue search -> songs / albums /
  artists / playlists tabs; Enter plays, `n`/`l` play next/later.
- *Library*: playlists, albums, songs, recently played from `me/library`.
- Top-bar: nothing new -- the media widget already shows it via MPRIS;
  its click could open ctui-music when the player is Cider. Cover art
  in the widget is the general MPRIS `artUrl` addition.

Size guess: ~1-2 sessions (API client + parsing ~500 lines, the screen
~800; the JSON and image pieces exist). A fake Cider (`tools/cider_fake.py`,
like mail_fake) makes it testable headless.

Steps if picked:
0. **Live check** (the user, Cider running): `curl -s -H "apptoken: $T"
   localhost:10767/api/v1/playback/now-playing` and one `run-v3` search
   -- confirms 4.0.9 still speaks this API. Also listen on the
   socket.io feed once to see if it's worth it over MPRIS + polling.
1. MPRIS cover art in the media widget (independent, useful for every
   player).
2. `apps/music/cider.c` (client + parsers, tested against recorded
   replies) + the fake.
3. The screen: now playing + queue, then search, then library.
