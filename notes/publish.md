# ctui-wm goes public

The user's call (2026-11-27, ctui-daw session 127): publish ctui-wm rather
than trim ctui-daw's references to it (`-w`, a ctui-term pane's link,
`look` / `browser.places` from ctui-wm's config.json). This is the plan for
that, modelled on ctui-daw's vetting pass (its notes/REVIEW.md
"Publishing"), which went well. Session 352 made the plan and did p1-p3
and p4's private push; session 353 (2026-11-28) made both repos public,
the same day as ctui-daw's v0.1.0-beta release. All done.

## What's there (measured, session 352)

- 930 commits, one author, `neurosysgg <neuro.sys@neurosys.gg>`, the same
  address ctui and ctui-daw publish under. The first commit is 2026-09-23.
  1302 tracked files. The pack is 10.7 MiB, `.git` 339 MiB on disk (loose
  objects; a gc fixes that). The only blob over 1 MB ever committed is
  HISTORY.md (1.1 MB, about 900 versions).
- **Commit messages**: 627 of 930 carry a Claude Code session
  link. All 930 have `Co-Authored-By`, which ctui-daw kept.
- **Personal paths**: the home directory's path appears in 6 tracked files
  (HISTORY.md, PLAN.md, mem.jsonl (11), notes/files-search.md,
  notes/flp.md, server_remote_control.md). `~/Music` appears in 16, some of
  them as docs examples, some as the user's real library.
- **Accounts**: HISTORY.md and PLAN.md describe the user's mail setup
  (which providers, how many accounts). There are also Qobuz, Cider, Mullvad and Thunderbird / Zen profile
  recon, plus the remote control's devices.
- **Addresses**: `192.168.3.20/.21` (WiZ lights) are in config.example.json,
  docs/config.md, tests and the fuzz seeds. `192.168.1.5` (ctui-remote's
  listen address) is in config.example.json and the docs. They may be the
  real LAN. Six real-looking MACs are in tests/remote_test.c and may be
  fingerprint bytes. Everything else is example.org / .test.
- **Keys**: tests/data/pki/*.key are test keys made by tools/certs.
  Publishing them is fine once checked to be only that. No other key-shaped
  strings were found in the tree. History not scanned yet.
- **Monitor names**: `HDMI-A-1` / `DP-1` appear in 24 files. Those are the
  user's setup, and fine to keep as examples.
- **Submodules**: ctui, c-udsp, c-serve and phpanta are PUBLIC on GitHub;
  quickjs-ng is upstream (MIT). The URLs in `.gitmodules` are already
  absolute GitHub ones.
- **Not on GitHub**: ctui-daw (no repo yet), ctui-rs (optional; plugins/pix
  builds only with it), ctui-mus (PRIVATE; referenced in 35 files:
  tools/compat_mus.sh, docs, comments).
- **Licence**: MIT (LICENSE). Third-party material in the tree:
  contrib/kitty (a patch plus a PKGBUILD for a GPL-3 project's fork),
  contrib/nvidia/egl-wayland2 (a PKGBUILD), and small media seeds in
  tests/data (img, meta: a few KB each, origin unchecked). docs/img has three
  screenshots of 200-240 KB each. The icons look code-drawn
  (`lookicons.c`, `photoicons.c`) or read from the system's theme
  (`src/xdg/icontheme.c`); to be confirmed.
- **ctui-daw-owned studies**: notes/daw*.md, flp.md, vst-replace.md,
  render-tests.md, dsp-cache.md, dsp-attributes.md and self-improving.md
  were copied into ctui-daw's notes/ and scrubbed there (song names,
  paths). The copies here are the unscrubbed ones.

## Steps

### p0: the calls (the user)

See "Calls" below. Nothing after this step starts without them.

### p1: the tree (done in session 352, uncommitted)

The private lists used here (song names to labels, mail addresses, machine
names, feed subscriptions) are in `~/.local/share/ctui-wm-publish/`,
outside the repo. p3's `--replace-text` and its final sweep read them.

- **Paths**: the home and mounted-drive paths are gone from
  HISTORY.md, PLAN.md, notes/files-search.md and mem.jsonl. memprobe now
  writes `./` and `~/` instead of the checkout's and home's paths, so new
  log lines stay clean. "neuroSYS" is left only as the public brand (the
  site, two lines).
- **Addresses**: the example LAN addresses (`192.168.3.20/.21`,
  `192.168.1.5`) aren't the user's; their LAN is a different /24, so the
  examples stay (a LAN example reads better than 192.0.2.x). Their /24
  appears only as "8443 opened for 192.168.2.0/24" and "no bulb answered
  on" in HISTORY.md, which is harmless. The live address (`.42`) is not in
  the tree.
- **The "MACs"** in tests/remote_test.c are the test phone certificate's
  SHA-256 fingerprint. tests/data/pki is a test CA and a "dev CA", both
  distinct from the live remote's CA, server and phone certificates
  (fingerprints compared).
- **Wi-Fi**: the user's real SSID was in docs, a
  comment, config.example.json and network_test. It is now
  `HomeWLAN` / `HomeWLAN-5G`; network_test passes.
- **Location**: the user's town was in the weather tests, settings tests
  and a comment, with its coordinates in weather_test. It is now Göttingen
  (still non-ASCII, still percent-encoded); weather and settings pass.
- **Screenshots**: docs/img/btop-after-login*.png showed the town, the
  neighbours' Wi-Fi names and the LAN address. Both are removed and
  docs/resources.md keeps the figures as text. vmhost-console.png is a
  QEMU console and stays. p3 drops the two from the history too.
- **Mail accounts**: the provider mix is reworded in PLAN.md and HISTORY.md as "a few accounts, OAuth2
  and password". None of the user's 31 profile addresses are in the tree or
  the history. The only address present is the public commit one, in the
  kitty patch's From line.
- **Qobuz**: none of the real qobuz.json keys are in the tree or the
  history (`git log -S` per value). Only the default `~/Music/Qobuz` and
  the public redirect URL match.
- **Songs**: the ten ctui-daw-owned notes are removed (call 3).
  self-improving.md and dsp-attributes.md stay: self-improving.md here is
  the whole study (1298 lines; ctui-daw took only its part), and
  dsp-attributes.md is c-µdsp's. Their references now read "ctui-daw's
  notes/X.md" (CLAUDE.md's list too). The remaining song names in
  HISTORY.md, PLAN.md and kittyless.md were mapped to ctui-daw's labels
  (project A-H as in its render-tests.md; I for one more FL project, J for
  another). The hub's `hello` message and a weather line were checked as
  not songs. "hello world MIDI" and "the riddim" stay, as in ctui-daw.
  The tracks' upper-case names (SNARE, BASSES WET LAYER, ...) stay; they
  name no song.
- **Fixtures**: all media seeds are synthetic (ffmpeg's encoders,
  placeholder tags; the PDFs are Ghostscript "Fixture" files). The service
  fixtures are public examples: GitHub's octocat, Flume's public
  SoundCloud profile and followings, big YouTube channels. The user's 114
  feed subscriptions match only public names.
- **Siblings** (call 5): tools/compat_mus.sh skips with a message and exit
  0 when there's no ctui-mus checkout.
- **Secrets**: a grep for token shapes (GitHub, OpenAI, Slack, AWS, Google
  API, JWT, private keys) found only the test PKI. gitleaks isn't installed
  (`sudo pacman -S gitleaks`, the user's to run); p3's sweep wants it.
- **Licences**: docs/third-party.md now lists phpanta and the protocol
  XMLs, and describes contrib/kitty (GPL-3 patch) and egl-wayland2
  (Apache-2.0). The stale line saying there was no licence is gone.
  docs/qobuz.md is new and states the line (call 2), linked from
  docs/index.md.
- The full suite passes (126 suites, 6672 assertions).

#### Found in p1, decided and done (session 352)

- **The Qobuz key hint**: dropped. account.h's network-tab line and "a
  tool's candidates" are gone, and the usage text now says "your own
  keys". notes/music-streaming.md, HISTORY.md and PLAN.md lost the same
  how-to: where the web player's private key shows, and how it derives its
  secret. What stays: the hobby tools' approach, described as the reason
  not to take it, and the user's recorded decisions.
- **Thunderbird's OAuth client**: no longer in the source. apps/mail/omnija.c
  reads the profile's `compatibility.ini` (LastAppDir), maps that
  install's omni.ja and takes `modules/OAuth2Providers.sys.mjs` out of it
  (stored or deflated). oauth.c's `ctui_wm_mail_oauth_clients()` reads
  each provider's `clientId` / `clientSecret`. A refresh without an id
  says so and sends nothing. ctui-mail's load step reads the ids once,
  with a warning when it can't. Checked live against the real install:
  the ids' lengths match what was in the source. Covered by mail_test
  (made-up ids, a zip built in the test both ways, a profile and an
  install on disk) and by fuzz case mail 13 (seeds in fuzz.py: 3 minutes,
  1.5 M runs, clean). docs/mail.md says Thunderbird must be installed.
  The old ids are in p3's replacement list.
- **ctui-photo's icons**: the comment now reads "our own, drawn in the
  late-90s toolbox style".
- **egl-wayland2**: NVIDIA's PR #56 commit is now a patch beside the
  PKGBUILD. The PKGBUILD builds upstream at the PR's base commit plus that
  patch (`git am`). `EGL_WAYLAND2_FORK=DIR` still builds a checkout of
  your own. Checked with `makepkg -o` in a scratch copy: fetched, applied,
  r16, the tree identical to the fork's. docs/resources.md and
  third-party.md were updated.
- **gitleaks** over the publishable tree found one real thing: a
  lobste.rs feed token in tests/data/feeds/lobsters.rss, now zeros, and in
  p3's list for the history. The rest are false positives: an FNV
  constant, wg(8)'s example key, the Qobuz fake's made-up keys and the
  test PKI. Over the history it found the same, plus the FNV constant in
  two older files. gitleaks doesn't flag Thunderbird's old Google secret;
  GitHub's push protection might, so p3 replaces it anyway. The user's
  WireGuard key was checked separately: not in the tree or the history.
- **Found on the way**: libFuzzer's `-fork` mode, which fuzz.py uses,
  crashes in its own driver on today's toolchain. It leaves an empty
  `crash-da39a3...` in every target (the json target too, untouched
  here), with `fuzzer::GlobalEnv::secondsSinceProcessStartUp`. fuzz.py
  would need to run without `-fork` (or `-jobs`) until clang fixes it.
  This is in PLAN.md.

### p2: a stranger can build and run it (done in session 352)

- **README.md** is rewritten for someone new: what it is, its status (a
  personal daily driver, no releases, `main` is what runs), what it needs
  (Arch's package line, the optional libghostty-vt and ctui-rs), build and
  try, the apps with their docs, the documentation, how it's made (written
  with Claude Code; CLAUDE.md, PLAN.md, HISTORY.md and notes/ explained),
  related projects, and the licence with docs/third-party.md. The stale
  phase status and the "dependency chain" naming private projects are
  gone. The Layout section stays.
- **The screenshot**: `tools/readme_shot.sh` makes docs/img/desktop.png
  in a headless river on a private bus. It shows a bar, a widget column,
  two made-up notifications, ctui-files on files_testdir.py's playground
  and ctui-git on a clone of this repo under the scratch home. Nothing of
  the desktop it runs on shows, except that ctui-files lists the
  machine's drive label ("nvme") under Places and Devices. **Run it again
  after p3**: it shows this repo's log.
- **The clean room**: `tools/cleanroom/run` clones HEAD (a bundle) in a
  fresh Arch container whose Dockerfile is README's package list. It
  fetches the submodules from GitHub (every pinned commit is there),
  builds, runs the suites and checks the example config. Its first run
  found:
  - **ctui-host** needs vulkan-icd-loader, vulkan-headers, shaderc and
    tinyxxd; they're in the list now.
  - **spawn** couldn't reset glibc's reserved signals 32/33 when they were
    inherited ignored, and Docker's make hands them on so. It now resets
    them through the kernel; spawn_test covers it.
  - **a gcc warning** in top_test (an unused variable) is fixed.
  - **ctui-term** stays left out there (libghostty-vt is built with Zig);
    README and docs/term.md say so.

  Result: 122 suites, 0 failed, the build warning-free.
- **run_test reached the live user manager**: `ctui-wm run` inside
  ctui-wm's service asks systemd for a scope, and run_test runs from
  there when a session runs in the live desktop. It used the real runtime
  dir for most of its checks, and failed under musl-check, where the
  socket is missing. Now the test uses its scratch runtime dir from the
  start, and run stays quiet when the manager's socket isn't there.
  `make musl-check` passes (123 suites).
- docs/compositors.md (river as the daily desktop) and
  docs/getting-started.md (ctui-host's Vulkan, kitty for terminal zones,
  the clone URL) are brought up to date.
- CLAUDE.md stays as it is: it is the repo's working instructions, and
  naming the author's monitors and live shell in it is harmless. p4
  changes its "local-only repo" line.
- `make check` and `make musl-check` pass.

### p3: the history (done in session 352)

- **The original is kept**: a bundle of every ref, taken before anything
  was rewritten, in `~/.local/share/ctui-wm-publish/` (outside any repo,
  with the rules).
- **The rewrite** ran with `git filter-repo` on a fresh clone. A
  file-info callback and a message callback read rules generated from the
  private lists:
  - *Per file*: p1's own edits (`git diff -U0` from the commit before p1
    to HEAD), whole lines, replayed on every older version where the old
    text held something to scrub.
  - *Global literals*: paths, the SSIDs, the town and its coordinates, the
    lobste.rs token, Thunderbird's ids.
  - *Whole-text regexes in .md files*: older wordings of the mail and
    Qobuz sentences.
  - *Line regexes for song names*: in .md files and commit messages,
    `hello` / `nights` only before a number, a possessive or "live", so
    the hub's hello message stays.
  - *Paths dropped*: the ten DAW notes, the two btop screenshots, and
    compiled `.pyc` files.
  - *Messages*: the Claude Code session links removed (650 messages),
    `Co-Authored-By` kept.
- **Checked**:
  - HEAD's tree after the rewrite is byte-identical to before it (the rules
    are no-ops on today's files).
  - The private sweep (74 terms over every blob and message) finds 0 hits.
  - gitleaks finds only the known false positives (test PKI, wg(8)'s
    example key, the Qobuz fake's keys, an FNV constant).
  - Every distinct line changed in old versions of HISTORY.md, PLAN.md and
    CLAUDE.md was read for false positives: one possessive
    ("project C'") was fixed in the rules and in HEAD.
  - 934 commits became 925: the ones that only touched the dropped notes
    are gone.
- **Commit ids**: filter-repo rewrote the ids quoted in commit messages.
  In today's HISTORY.md, PLAN.md and notes, 251 ids of this repo's commits
  were mapped to the new ones, in one commit after the rewrite. Older
  versions of those files keep the ids from before the rewrite.
- `night-126`, an old local branch, is in the rewritten clone but isn't
  pushed; only `main` goes up.
- **Swapped in** the same session: the checkout's `main` was reset onto the
  rewritten history. The old commits stay reachable only locally
  (`night-126`, the stash, the worktrees, the reflog). The README's
  screenshot was made again on the new log.

### p4: GitHub

- **Done (session 352, the user's call: private first, for their own
  look):** `neurosysgg/ctui-wm` and `neurosysgg/ctui-daw` were created
  private with `gh` and `main` was pushed to each (origin = https, gh
  as the credential helper, like ctui's). A `--recursive` clone of each
  from GitHub resolves every submodule. ctui-daw's three pinned commits
  are on GitHub too.
- **Done (session 353, 2026-11-28):** the user looked both over (the
  day before) and both went public the same day
  (`gh repo edit --visibility public`), with topics; the descriptions were
  there. ctui-daw's README credits ctui-wm, its docs/cli.md and
  docs/config.md link it (ctui-daw 0dc6bc0), and its v0.1.0-beta release
  went up with `make dist`'s tarball. Checked as a stranger: an anonymous
  `--recursive` clone of each resolves every submodule, the release's
  tarball downloads with the sha256 built here. No ctui-wm tags (the
  user's rule: a tag only for a published release).

## Calls (the user's)

Taken in session 352:

1. **History: rewrite and scrub** (filter-repo, as ctui-daw did). The
   private original is kept as a bundle first.
2. **Publish everything**: all 16 apps, the VM host tools, ctui-remote and
   the studies. The Qobuz client stays as it is, and its README states the
   line (purchases only, keys supplied by the user).
3. **The DAW studies are removed here**, in the rewrite too, and point to
   ctui-daw's scrubbed copies.
4. **ctui-wm and ctui-daw go up the same day**, after both passes, so no
   link between them is dead.

Still open, with a default unless the user says otherwise:

5. **Private siblings** (ctui-mus, ctui-rs, µOS, storytold, lightcraft,
   syNESthesia): they stay as names. tools/compat_mus.sh skips cleanly
   without ../ctui-mus, and ctui-rs stays optional.
6. **PLAN.md / HISTORY.md / notes stay public**, scrubbed, as ctui-daw's
   are.

## Effort

p1 is the bulk: about a session, mostly HISTORY.md (about 14 000 lines)
and the notes. p2 is half a session, more if the clean-room build finds
missing packages. p3 is short to run but has to be checked. p4 is an hour.
Call it two to three sessions, as a pass of its own and not mixed with
feature work.
