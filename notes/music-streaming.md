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

(Superseded for Cider 4 by `notes/cider.md`, session 178: a scoped v2
API, a token-request dialog, run-v3 as a POST, and the port open on
all interfaces, not localhost.)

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

## Qobuz in depth (the user's pick; checked 2026-09-30)

The end goal (the user): the big local collection + something for on
the go / non-permanent listening, both in the TUI.

**Plans**: Studio (12.99 USD/month, 10.83 billed yearly; streaming up
to 24/192, offline in the official mobile apps) and Sublime (yearly
only, ~180 USD: Studio + up to 60 % off Hi-Res purchases). Duo/family/
student variants. The **store** is separate: albums/tracks bought as
DRM-free FLAC (or MP3/16-bit), kept without any subscription. No
official Linux desktop app: play.qobuz.com in the browser (MPRIS via
the browser).

**Purchases, officially**: qobuz.com > My purchases > Download >
"Download from browser" -> a quality pick -> a .zip (Qobuz's help calls
this *the* route for Linux, where Qobuz Downloader, the July 2024
purchase app, doesn't exist yet). Buying: on the site/apps only; no
purchase endpoint for third parties is known.

**The API** (v0.2, REST, partner-only; app_id + secret on request from
api@qobuz.com, approval not guaranteed): `purchase/getUserPurchases`
(bought albums/tracks, a `hires_purchased` flag), `track/getFileUrl`
(signed CDN URLs; `intent=download` for purchases: format_id 5 = MP3
320, 6 = 16/44.1 FLAC, 7 = 24/<=96, 27 = 24/>96; a purchase gets only
the format it was bought in), plus catalogue search, favorites,
playlists. Requests are signed: MD5 over method + sorted params + a
timestamp + the app secret (`request_sig`).

**The hobby tools** (qobuz-dl, streamrip, qobuz-cli, qbzstoredl, ...):
none has its own key. They download play.qobuz.com's `bundle.js`, pull
the web player's app_id and its base64'd secrets out of it, try each
secret against `track/getFileUrl` until one signs, log in with the
user's email/password (or token), and follow Qobuz's rotations by
re-scraping. Two separate issues:
- *Borrowed credentials*: every one of them runs as Qobuz's own web
  player -- the API terms' problem (harmonist issue #605 says it
  plainly and asks Qobuz for a partner id instead).
- *What they fetch*: most download **subscription streams** as files to
  keep. No DRM is broken (the FLAC is plain), but files kept past the
  subscription is music not paid for: the line the user doesn't cross.
  Fetching **purchases** is fine in substance -- it's what the zip
  gives.

**For ctui-wm**, clean first:
1. Local collection = the base (ctui-audio / a library view; for the
   phone a self-hosted Navidrome (OpenSubsonic) + an iOS Subsonic
   client: the collection on the go, official everything).
2. Qobuz purchases land in it: now by the browser zip (a
   `ctui-music import FILE.zip` that unpacks + tags into the collection
   is trivial); with a partner key, a purchases sync (getUserPurchases
   -> getFileUrl intent=download -> the collection, only what's new).
3. Non-permanent listening = the subscription in Qobuz's own apps on
   the phone (offline included) and play.qobuz.com at the desk (the
   media widget follows it); with a partner key, streaming inside
   ctui-music too (plain FLAC -> our player, no browser).
4. The ask: an email to api@qobuz.com describing a personal,
   non-commercial Linux TUI client (purchases sync + library +
   playback for subscribers). Costs nothing; the user's to send.
   Without it: 1, the zip import and the official apps all work.

## Qobuz the web player's way: the user's decision (session 110 side note)

The user's line: run as the web player does (its app id + secret, which
every browser is sent in play.qobuz.com's bundle.js) -- no DRM, no
crypto beyond the MD5 request signature, nothing the browser doesn't
do. Only (a) streaming while the subscription is active, the audio kept
temporary and ideally non-extractable, and (b) downloads of *bought*
music only. A partner key of our own is the step after it works.
Still against the API terms (credentials not issued to us): account
risk small, accepted by the user.

Where the web player's behaviour is the bar, three things to match:
- **Play reporting**: the web player reports each play
  (`track/reportStreamingStart` with {track_id, date, user_id,
  format_id}; `track/reportStreamingEndJson`, batches of up to 50,
  duration played) -- that's what pays the artists. Ours does the same
  (kalinka-plugin-qobuz issue #9 did exactly this).
- **No files for streams**: the web player never writes one. Ours
  streams into memory (a bounded read-ahead buffer, no disk cache),
  has no save/export for streamed tracks, never logs or shows the
  signed URLs. Honest limit: on the user's own machine nothing is truly
  non-extractable (the browser's devtools show the FLAC URL too); the
  guarantee is "no easier than the web player, never by accident".
- **Subscription checked**: at login (the user's subscription/rights in
  `user/login`'s reply) and per track (a non-subscriber's getFileUrl
  comes back as a 30 s sample, as far as known -- confirm in q0:
  treated as "no subscription", not
  played as if whole).
Downloads: only items `purchase/getUserPurchases` lists,
`intent=download`, in the format bought -- what the zip gives.

The secret: scraped at run time from play.qobuz.com (never in the repo
or config), kept in the state dir, re-scraped when getFileUrl answers
400 (a rotation). Login: open question -- Qobuz changed its web login
in 2025 (streamrip #854: a token method); email/password `user/login`
may or may not still work; the user's token from their own browser
session is the fallback. Credentials are the user's to enter/run live.

What's already here: plugins/net (HTTPS, http_stream for bodies as
they arrive, Range for seeking), src/base/json, an MD5
(`ctui_wm_md5_hex`, `src/base/md5.c` since session 133), libsndfile (FLAC from memory via virtual I/O), PipeWire output
(ctui-audio's pw_thread_loop), MPRIS on the reading side
(src/services/media.c; a player needs the serving side). ctui-mus
(~/Projects/ctui-mus) is the local-collection player (own FLAC/MP3
decoders, library view): where Qobuz lives is the user's call.

Draft steps (sizes rough):
- q0 (live, the user): login route, the scrape, one getFileUrl
  (format 27 and 6), one report -- confirms the chain today.
- q1 the client: scrape + sign + login + catalogue/search/album/
  favorites/playlists/purchases, JSON parsers fuzzed, a fake Qobuz
  (`tools/qobuz_fake.py`) for headless tests. ~1 session.
- q2 the player: HTTP -> memory ring -> FLAC decode -> PipeWire,
  seek by Range, subscription/sample checks, play reports; MPRIS
  served. ~1-2 sessions.
- q3 the screen: search, album/artist, favorites/playlists, queue,
  now playing (cover). ~1-2 sessions.
- q4 purchases -> the local collection: new ones downloaded + tagged
  into it (the zip import alongside). ~1 session.
- q5 the ask: api@qobuz.com for a partner key (the user's to send).

Decided (the user, after the draft): **Qobuz lives in ctui-mus, as a
plugin**, on the shared HTTP libraries -- part of the planned ctui-mus
overhaul that makes it fit ctui-wm (how ctui-mus gets plugins/net and
friends is that overhaul's question). **Purchases sync first** (q4
before q2/q3): it only touches music the user owns and feeds the local
collection; streaming after.

## q1 + q4 built, staged in ctui-wm (session 133, 2026-10-03)

**Where**: `apps/qobuz/` -> `ctui-qobuz` (a CLI for now), staged in
ctui-wm on plugins/net, src/base/json and the test/fuzz setup, to move
into ctui-mus with its overhaul (the user, session 133: ctui-mus has no
HTTPS/JSON yet). Only base/ and plugins/net headers: what moves with it.

**The keys are the user's** (decided, session 133): `qobuz.json`
(`~/.config/ctui-wm/qobuz.json`, `$CTUI_WM_QOBUZ`) holds `app_id`,
`app_secret`, `private_key`, filled in by hand -- a partner key of their
own, or whatever they choose to use. Nothing in the repo fetches,
derives or holds them. Why: deriving the web player's secret from its
bundle was blocked by Claude Code's auto-mode safety check (a
third-party-client secret); the user moved that step to themselves
("delegate the scrape to 'let a human do this' and just provide a
config setting for a key"). Other settings: `music_dir`
(`~/Music/Qobuz`), `format` (27), `redirect_url`
(`http://localhost/`), `api` / `web` (a fake's endpoints).

**What the web player does today** (bundle 8.2.0, read 2026-10-03;
field names and flow only):
- *Sign-in is OAuth*: the browser goes to
  `www.qobuz.com/signin/oauth?ext_app_id=ID&redirect_url=URL` and comes
  back to URL with `?code_autorisation=...` (not `code`: the user's
  first try failed on it, session 133); `oauth/callback?code=&private_key=`
  (GET, X-App-Id) answers the token and the user's id (mapped to
  `token` / `userId`); then `user/login` (a form POST, `extra=partner`,
  X-User-Auth-Token) answers the user (`user.credential.parameters`:
  `short_label`, `lossless_streaming`, `hires_streaming`).
- *Signing*: `request_sig` = md5(object + name + the parameters'
  names and values sorted by name + `request_ts` + the secret)
  (`genSignedRequest`; its `sha256()` helper is the md5 of its second
  argument). getFileUrl is signed, getUserPurchases and album/get are
  not. Headers: `X-App-Id`, `X-User-Auth-Token`.
- *Purchases*: `purchase/getUserPurchases` {type: albums|tracks, limit
  50, offset, flat}; `purchase/getUserPurchasesIds` is a cheap ids-only
  list (not used yet).
- *getFileUrl* (track_id, format_id, intent) can now answer
  `url_template` and `file_type` (HLS segments) besides `url`, and
  `sample: true` for a 30 s preview; the player treats "restrictions
  and (not FULL, or a sample, or no URL)" as not playable.

**Built**: `api.c` (the signature, URLs encoded as encodeURIComponent,
Qobuz's `{"status":"error"}` replies as "CODE: message", errors naming
the method, never the signed URL), `account.c` (qobuz.json, a warning
when others can read it, the login chain, session.json 0600 in
`$XDG_STATE_HOME/ctui-qobuz/`), `catalog.c` (albums, tracks with their
version, purchase pages -- a bought track as its album holding it --,
getFileUrl: a sample or segments-only refused), `flac.c` (the head
retagged while downloading: STREAMINFO first, the Vorbis comment
rewritten -- fields we set replaced, the rest kept, the vendor kept --,
padding dropped and 4 KiB put last; then the audio passed through),
`sync.c` (purchases -> `music_dir/ARTIST/ALBUM (YEAR)/[D-]NN
TITLE.flac` + `cover.jpg`, through `.part` files, a file already there
left alone and remembered, `purchases.json` memo track id -> file, a
401 stops it). `ctui-qobuz login [URL|CODE]`, `logout`, `whoami`,
`purchases`, `sync [--dry-run]`. MP3 purchases are written as they come
(no ID3 tagging yet).

**Open, for q0** (the user, live, with their own keys):
1. ~~Whether the sign-in accepts `redirect_url=http://localhost/`~~:
   it does (the user's browser landed on their local Apache page, the
   code in its address as `code_autorisation`). A listener on 127.0.0.1
   (plugins/net's listen/httpd) can take the code itself.
2. Which format a purchase's `intent=download` gives when 27 is asked
   for an album bought in 16 bit (the restrictions say?).
3. Whether a download answers `url` or only `url_template`.
4. ~~The real `oauth/callback` reply's field names~~: the user's
   sign-in went through (session 133), so `token` / `user_id` (or the
   alternatives taken) are what it answers.

**q0 so far** (the user, session 133): sign-in works with their own
keys. First try: "no code in that" (the redirect brings
`code_autorisation`, fixed); second: `oauth/callback: 404: No result
matching given argument` = a wrong private key. A '+' in a pasted code
is read as a blank, as the web player's URLSearchParams does.
Third: `track/getFileUrl: 400: Invalid Request Signature parameter
(request_sig)` -- the request as the web player's, so the secret didn't
sign. `app_secret` may now be a list, tried in turn on the first signed
call; ctui-qobuz says which one signed.

## Importing playlists and liked songs (the user's addition, 2026-09-30)

Bring what's collected elsewhere (Apple Music, YouTube Music, Spotify,
any exported list) into Qobuz as playlists/favorites, and into the
local collection as playlists of what's owned. Only metadata moves
(titles, ids), no audio: nothing near the streaming line. Web services
(Soundiiz, TuneMyMusic) do this by holding both accounts; ours runs
locally with the credentials the Qobuz plugin already has.

**One neutral list in the middle**: a playlist = name + entries (title,
artists, album, duration, ISRC if known, the source's ids). Readers
fill it, a matcher resolves it, writers put it somewhere.

**Readers, what each gives** (the offline ones first: no API, the
user's own export; `?` = to confirm with a real file in m0):
- *Any export*: M3U/M3U8 (`#EXTINF` = duration + "artist - title"),
  XSPF, CSV with named columns (Exportify's, TuneMyMusic's, Soundiiz's).
  Cheap and catches everything else.
- *Apple Music, offline*: the Music app's File > Library > Export
  Playlist (XML plist or tab-separated text: name, artist, album,
  duration; macOS/Windows only), or privacy.apple.com's data export
  (the Apple Media Services part holds the library's tracks and
  playlists as JSON/CSV?). No ISRC in either?
- *Apple Music, live via Cider* (installed; the `run-v3` proxy above):
  `/v1/me/library/playlists` + `.../{id}/tracks`, each library song's
  catalogue song (`relationships/catalog` or
  `/v1/catalog/{sf}/songs?ids=`) carries `isrc`. GET-only is all a
  reader needs. The best Apple route: ISRCs for everything in the
  catalogue.
- *YouTube Music, offline*: Google Takeout's "YouTube and YouTube
  Music" -- `playlists/*.csv` (video ids + dates only) and a music
  library songs CSV with title/artist/album (newer Takeouts?). The
  Takeout CSV reading exists (feeds s1: columns by position,
  localized headers). Video ids without titles resolve keyless through
  `youtube.com/oembed?url=` (title + channel; auto-generated music is
  "ARTIST - Topic" with the bare song title) -- no ISRC anywhere.
- *YouTube Music, live*: the Data API v3 (free key + OAuth: playlists,
  "LM" liked music) or InnerTube (ytmusicapi's way, unofficial).
  Takeout covers it; live only if a re-sync is wanted often.
- *Spotify* (if ever): the Web API's playlists + saved tracks carry
  `external_ids.isrc` (dev mode, Premium, own client id: above); the
  privacy export's `YourLibrary.json` has track URIs, no ISRC.

**The matcher** (the part that decides the quality):
1. ISRC -> the Qobuz track with that ISRC (whether `catalog/search`
   finds by ISRC, or a track's `isrc` field has to be compared on
   search results: m0).
2. Otherwise a search on normalized "artist title" (lowercase,
   accents folded, "feat."/brackets/"- Remastered 2011" split off),
   candidates scored by title + artist similarity, duration within
   ~3 s, album if known; version words (live, remix, acoustic,
   instrumental, radio edit, explicit/clean) must agree.
3. A score above a threshold = matched; below = **a review list**
   (the source entry | the best candidates; Enter picks, `s` skips,
   `/` searches by hand); nothing written until the user accepts it.
4. A memo (source id -> Qobuz id or "skipped") in the state dir, so a
   re-import only asks about what's new -- the same "list kept in
   sync" shape as feeds' lists.json.

**Writers**:
- *Qobuz*: `playlist/create` (name, private) + `playlist/addTracks`
  (batches), or append to an existing one; liked songs ->
  `favorite/create` (track_ids). Through the same web-player session
  as q1 (the user's own account; the ToS caveat as for everything
  there).
- *The local collection*: the same matcher against the library's tags
  (ISRC tag if present, else title/artist/duration) -> an M3U of what's
  owned; the rest as a "missing" list with Qobuz store links (no
  buying through the API: there is none).

**Draft steps** (in ctui-mus with Qobuz; the readers and the matcher
aren't Qobuz-specific, so they sit in its library core, the Qobuz
plugin being one writer):
- m0 (the user): one real file of each export they'd use (Apple's,
  Takeout's), one ISRC lookup on Qobuz -- settles the `?`s.
- m1 readers (M3U/XSPF/CSV, Apple XML/text, Takeout + oEmbed) + the
  neutral list, fuzzed; the matcher against the local collection
  (needs no Qobuz at all). ~1 session.
- m2 Qobuz as matcher target + writer, the review list, the memo.
  Needs q1 (search + playlist writes). ~1 session.
- m3 live readers: Cider (Apple, ISRCs), YT Data API if Takeout isn't
  enough, Spotify only if asked. ~0.5 each.

Order: m1 fits beside q4 (both feed the local collection); m2 right
after q1. Neither needs the player (q2).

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
