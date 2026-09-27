# web-console: phpanta's admin as a ctui app

Idea (session 75, the user): phpanta answers a third representation,
`application/vnd.ctui+json` (the registrable spelling of "json+ctui": the
`+json` suffix goes last), describing a screen in a small closed
vocabulary -- menus, tables, forms, text -- and a ctui app renders it. A
local management console / web admin "in our style".

## Decided (the user, session 75)

- The client lives here: `apps/console/` -> `ctui-console`, built like the
  phase 12 apps (ctui's entry/table/dialog/textview/form/tabs, one
  `CTUI_STYLE`, `src/app/appshell.h`; logic in `apps/console/*.c`, the
  screen in `apps/console/ui/`).
- **Admin only for now**: exactly what already answers JSON, i.e.
  `/admin/{service}/{version}/{action}`. Site pages stay HTML.
- The order below.

The full example is the user's own site, `/srv/http/neurosys` (app
`NeuroSYS\Site`, phpanta vendored as `phpanta/`, signing CLI
`tools/api.php`). phpanta's standalone checkout sits in
`~/Projects/ff-yt-remote/server/phpanta`; its own CLAUDE.md and docs
govern changes there (`docs/architecture.md`, `docs/machine.md`,
`docs/security.md`). That's phpanta work, done in phpanta's repo with its
tests, the same way ctui changes are ctui work; the site bumps its
submodule after.

## What exists (read session 75)

- `Http/Representation.php`: `Html` | `Json`, picked from `Accept` by
  `ApiController` (`preferred(Html, Json)`, 406 otherwise; answers vary on
  `Accept`, never cached). The signing commands ask for JSON.
- The admin describes itself as types that already render twice (text for
  the CLI, a `Node` for HTML) and serialize to JSON:
  - `ApiListing` (services -> versions -> actions), rows `ListingEntry`
    with `writes()`.
  - `ApiResult` = status + `ResultSection`s (`render()` text,
    `node()` HTML), or a refusal, or a `ResultFile`.
  - `ActionField` (enum): the inputs an action takes -- apply, mirror,
    code, name, passkey, files, target, command, text, file, filename,
    lifetime, once, password; `isFlag()`, `isUpload()`, `isOptional()`,
    `describe()`. `ApiActionFormView` renders them as an HTML form.
- Services (`ApiService`) and their actions:

  | service | actions | kind |
  |---|---|---|
  | update | patch, version, rollback, probe | writes + reads |
  | health | report, runtime, extensions, settings, deployment | reads |
  | capability | runtime, extensions, settings, deployment, errors | reads |
  | access | enrol, passkeys, revoke | writes + a read |
  | machine | system, processes, files, raw, download, upload, folder, rename, delete, run | reads; writes/run only where `data/machine.json` allows |
  | drop | create, list, revoke | writes + a read |

- `ResultSection` kinds: `HealthSection` (with `HealthFact`s),
  `StatsSection`, `ProcessSection`, `DirectorySection`, `FileSection`,
  `TextSection`, `LinkSection`.
- Auth: every call is signed with an ECDSA key the server can't use (the
  signing commands' own) or comes from a browser a passkey unlocked;
  every write needs a fresh signature/tap; an unverified caller learns
  nothing (one answer at every depth). `tools/api.php` (phpanta's
  `tools/lib/Command/ApiCall.php`) takes `[service [version [action]]]
  [--dry-run] [--url origin] [--key file]`, signs, and prints the result
  as text (`ResultReader`/`ListingReader`).
- Not JSON and out of scope: the site's `View/Terminal/` (a
  `<terminal-window>` element whose rows cross as JSON in an attribute --
  styling only, though its typed-row idea is the same one).

## Design

### Server side (phpanta)

- `Representation::Ctui = 'application/vnd.ctui+json'`, negotiated after
  Html/Json; a `MimeType` for it.
- A typed screen tree, never hand-built JSON: an enum of element kinds
  (`menu`, `table`, `form`, `text`, `meter`/`stats`, `link`, `notice`)
  and small readonly classes, serialized in one place. Visible text is
  `Translatable`, put into the request's language at encode time, like
  the HTML tree.
- Each admin type gains a third rendering beside text and `node()`:
  - `ApiListing` -> **menu**; entries that write are marked.
  - `DirectorySection`, `ProcessSection` -> **table** (entries link to
    their own address: a directory entry opens `files/<path>`).
  - `StatsSection` -> key/value rows with **meters**.
  - `TextSection`, `FileSection` -> **text** (a file's metadata as rows +
    the preview).
  - `HealthSection` -> a pass/warn/fail list.
  - `LinkSection` -> **links**.
  - An action with `ActionField`s -> **form**: flags -> checkbox,
    `Password` -> masked entry, `Command`/`Target`/`Name`/`Text` ->
    entry, `Lifetime` -> entry/choice, `Files`/`File` -> a file picked
    locally (ctui-files' chooser), `Passkey` -> not offered (see auth).
  - Refusals -> **notice** with the status.
- Every link/form target is an admin address (a `Path` case filled in),
  so the client never builds one.
- `raw`/`download` stay bytes: the client saves them (or opens them
  through xdg) instead of rendering.

### Client (`apps/console`)

- A small browser for that vocabulary: start at the listing, a menu
  entry/table row/link fetches its address, a form posts, back = a
  history stack. Tabs for several deployments (a config list of
  `{name, url, key}`: the local vhost `phpanta.localhost`, the live
  site, ...).
- Transport: **the signing CLI as a subprocess**, like ctui-git runs
  `git`: no crypto, no TLS, no HTTP in C. `api.php` needs a mode that
  asks for the ctui type and prints the body raw (e.g. `--accept ctui`),
  plus a way to pass form fields (it already has `--target`,
  `--command`, `--dry-run`, ...). Writes = a fresh signature per call,
  which the CLI does anyway.
- The body is outside input: a strict parser (`ctui_wm_json_*`), a
  closed element set (unknown kinds shown as a notice, never guessed), a
  fuzz case in `tools/fuzz/` with seeds from real answers.
- Passkeys don't exist in a terminal (no WebAuthn); the console is a
  signing-key client, like the CLI. `access enrol` (which enrols a
  passkey for a browser) can still be *started* from it if the flow
  allows; otherwise it's listed and points at the browser.

### Streams (later)

Menus/forms/results are request -> screen. Live parts (`machine system`
readings, `run` output) later as newline-delimited screen updates over
phpanta's `StreamResponse`; until then a refresh key (and optionally a
poll interval on stats screens).

## Order

1. phpanta: the representation for the admin (listing, results,
   refusals, action forms), with tests there; `api.php` raw/accept mode.
2. `ctui-console` read-only: browse the listing, show results.
3. Writes: forms through the signer (`--dry-run` first, a confirm dialog
   for writes, as the HTML admin marks them).
4. Streams: live sections.
5. Maybe: site controllers offering the representation too (not now).

## Open

- The screen vocabulary's exact shape (field names, how a table
  declares columns/widths, how a meter states its range) -- settle it in
  phpanta step 1, document it in phpanta's docs as the contract.
- Versioning: the listing is already versioned per service (`v1`); the
  screen format needs its own version (a parameter on the media type,
  `;v=1`, or a field).
- Where the deployments list lives: the console's own config
  (`~/.config/ctui-wm/console.json`?) vs the ctui-wm config.
