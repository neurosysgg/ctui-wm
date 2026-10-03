# ctui-git: git repos

`ctui-git` browses and stages your git repos in the terminal: the repos
under your project dirs with their branch and changes, a repo's log as a
commit graph, a commit's files and patch, its status (staging files or
single hunks, discarding, committing), and its branches, tags and
stashes. It never fetches, pulls or pushes your repos. On its GitHub
page it searches GitHub's repos (through [gh](https://cli.github.com/)),
shows a result's card, browses a found repo's files, README first,
without cloning it, and clones one's history into memory to read its log
and commits (keeping it as a real clone if you like). Open it from the launcher (Meta, type `git`), or
run it in any terminal:

```sh
ctui-git            # the cwd's repo, if it's in one; else the Repos page
ctui-git ~/src/foo  # that repo's log
ctui-git --github   # the GitHub page
ctui-git --github='tui language:c'  # searching for that
```

In [ctui-files](files.md), `g` opens the selected folder's repo (or the
shown folder's) in a new tab.

Five pages, Repos, Log, Status, Branches and GitHub: Tab (Shift+Tab
back) or a click on the header's tabs switches between them. Log,
Status and Branches show the repo you opened on Repos; until you open
one, Tab skips them.

Every read is a `git` command run in the background, with your own git
config (aliases aside). They never take the index lock, so a `git`
you run in the terminal next to it doesn't trip over it. What changes
the index or your files (staging, discarding, committing) is plain
`git add`, `git apply`, `git commit` and so on, hooks included.

## Repos

The repos under the config's `"git"` `"scan"` dirs (default:
`~/Projects`, else your home), two levels down, plus any listed in
`"repos"`. Hidden dirs are left out, and so is what's inside a repo, but
for its submodules: a repo that has some (checked out) shows `▸`, and →
(or Space, a click on `▸`) lists them under it, indented, with their own
branch and changes; ← folds them again (on a submodule: folds its
repo). A submodule shows only under its own repo, however many repos
vendor the same project; the header counts them apart (`19 repos + 5
submodules`). Submodules of submodules nest the same way.

| Column | Shows |
|---|---|
| Repo | its path under the scan dir |
| Branch | the checked-out branch, `(detached)` for a detached HEAD |
| Changes | `clean`, or `+N` staged, `~N` changed, `?N` untracked; conflicts in red |
| Sync | against its upstream, as your last fetch left it: `=` level, `↑N` ahead, `↓N` behind; `-` = no upstream |
| Last | how long ago its last commit was made |

A repo with changes shows in yellow.

| Key | Does |
|---|---|
| ↑ ↓, PgUp PgDn, Home End | move |
| Enter, a click on the selected row | its log |
| → ←, Space | show / fold its submodules |
| `r` | look again (new repos, new state) |

## Log

HEAD's history, newest first (by commit date, children before their
parents), as a graph: each line of history keeps its column, a merge
draws its second parent's line out to the side, and a line ends by
turning into the commit where it forked off. The commit HEAD is on shows
as `◉`. Branches show in brackets (the current one in cyan, others green,
remote ones red), tags in `<angle brackets>` (yellow). The author shows
from 90 columns up.

The log is read about 2000 commits ahead of the cursor, so a huge
history opens at once; the header shows `N+ commits` while there's more.

| Key | Does |
|---|---|
| ↑ ↓, PgUp PgDn, Home End | move |
| Enter, a click on the selected row | the commit (below) |
| `/` | filter: words in the message (any case), `@name` for an author's commits, `:path` for a file's or a directory's history; empty or Clear = all again |
| `a` | all branches, tags and remote branches, not just HEAD's history (again: back) |
| Esc | drop the filter; then, for a branch's log (`l` on Branches), back to HEAD's |
| `y` | copy the commit's hash (to the clipboard, through the terminal) |
| `r` | read again (keeps the cursor on its commit) |

A filtered log has no graph (the commits in between are missing).

## A commit

Its hash, parents, author (and committer, when someone else committed
it), the branches and tags on it, the message, the files it changed with
their added and removed lines (`M` changed, `A` added, `D` deleted, `R`
renamed, `B` binary), then the patch: file headers, hunks in cyan, added
lines green, removed lines red. When one removed line is replaced by one
added line (or a run of them by as many), the part that actually changed
is marked on both. A merge shows what it changed against its first
parent. A patch over 16 MB is cut.

| Key | Does |
|---|---|
| ↑ ↓, PgUp PgDn (Space, `b`), Home End, the wheel | scroll |
| ← → | scroll sideways (long lines aren't wrapped) |
| `]` `[` (`n` `p`) | the next / previous file's patch |
| `y` | copy the hash |
| Esc | back (to the log; for a stash, to Branches) |

## Status

What `git status` says, in sections: **Conflicts**, **Staged** (in the
index, what the next commit gets), **Unstaged** (changed in your files,
not staged), **Untracked** (new files git doesn't know yet). A file
that's partly staged is in both Staged and Unstaged. The letter is git's:
`M` changed, `A` added, `D` deleted, `R` renamed (`old → new`), `T` type
changed, `?` untracked, `U` a conflict. Beside the list: the selected
file's diff, as staged (for Staged) or as not.

It follows the repo: a `git` run elsewhere (staging, committing,
switching branches) shows up at once, and a change to your files when
you come back to the window (it reads the status again when the
terminal gets the focus), or with `r`.

On the list:

| Key | Does |
|---|---|
| ↑ ↓, PgUp PgDn, Home End, the wheel | move (a click selects) |
| Space | stage the file, or unstage it in Staged; on a conflict: mark it resolved (`git add`) |
| Enter, → | into the diff (below), on its first hunk |
| `d` | discard the file's unstaged changes (`git restore`), or delete an untracked file (`git clean`); asks first |
| `a` | stage everything (`git add -A`) |
| `u` | unstage everything (`git reset`) |
| `c` | commit (below) |
| `C` | `git commit` here, in your editor (hooks and all); `A` the same with `--amend` |
| `r` | read the status again |

In the diff, a cursor line; the hunk it's in is marked by a bar on the
left:

| Key | Does |
|---|---|
| ↑ ↓, PgUp PgDn, Home End | move the cursor (a click puts it there) |
| `]` `[` (`n` `p`) | the next / previous hunk |
| Space | stage the hunk (`git apply --cached`), or unstage it in Staged |
| `d` | discard the hunk from your file (asks first) |
| ← → | scroll sideways |
| Esc | back to the list |

An untracked file is staged whole (Space in its diff too); so is a
binary one.

**Committing**: `c` asks for a one-line message. Commit makes the commit
from what's staged; Amend replaces the last commit with what's staged
now, with this message, or the old one when the line is empty. For a
longer message, `C` opens your editor. If `git commit` fails (a hook
said no, nothing staged, ...) its first line shows in the status bar;
from `C`, git's own words stay on screen until Enter.

Discarding can't be undone: what wasn't staged or committed is gone.

## Branches

In sections: **Branches** (yours; `◉` the one HEAD is on, with its
upstream and how far ahead `↑` or behind `↓` of it it is, as your last
fetch left it), **Remote branches** (read only: they're the remote's),
**Tags**, **Stashes**. Each with its last commit's subject and age;
newest first. It opens on the branch HEAD is on.

| Key | Does |
|---|---|
| ↑ ↓, PgUp PgDn, Home End, the wheel | move (a click selects) |
| Enter | switch to it (`git switch`): a branch; a remote branch through your branch of the same name, made to follow it if there's none; a tag detached. A stash: its changes, in the commit view |
| `l` | its log, on the Log page |
| `n` | a new branch at the selection: Create and switch, or Create |
| `t` | a new tag (lightweight) at the selection |
| `R` | rename your branch |
| `d` | delete the branch, tag or stash (asks first). A branch that isn't merged yet: asks again, since its commits may then be only in the reflog |
| `s` | stash the changes (staged and not; With untracked: new files too), with a message if you like |
| `a`, `p` | apply the selected stash, or pop it (apply and drop) |
| `r` | read again |

Switching with changes in your files works the way `git switch` does:
they come along, unless the other branch changes the same files; then
git refuses, and says why in the status line (stash them first, `s`).

## GitHub

Searches GitHub's repos: `/` asks for the query, in GitHub's own
syntax -- words (in a repo's name, description and topics), `user:NAME`,
`org:NAME`, `language:c`, `topic:tui`, `stars:>100`,
`pushed:>2026-01-01`, `in:readme`, `archived:false`, ... The results
come as a table (name, stars, language, last push, description; an
archived repo dimmed), 50 at a time: moving near the end of the table
loads the next 50, up to GitHub's limit of 1000. The header says how
many of how many and the order.

| Key | Does |
|---|---|
| `/` | a new search |
| ↑ ↓, PgUp PgDn, Home End, the wheel | move (a click selects) |
| Enter, a click on the selected row | its card |
| `b` | browse it (below) |
| `c` | clone it into memory: its log, commits, branches (below) |
| `s` | order by best match, stars, forks, last update (in turn) |
| `o` | open its page in your browser |
| `y` | copy its URL |
| `r` | search again |

A **card** is the repo at a glance: its description, stars, forks, open
issues and size, topics, language, license, default branch, when it was
created and last pushed to, its homepage and page as links; archived,
a fork or a template if it is one. On a card:

| Key | Does |
|---|---|
| ↑ ↓, PgUp PgDn, Home End, space | scroll |
| `n`, `p` | the next / previous result's card |
| `]`, `[` | select the next / previous link (a click selects one) |
| Enter | browse the repo; with a link selected, open the link |
| `c` | clone it into memory (below) |
| `o`, `y` | open / copy the repo's page |
| Esc, ← | back to the results |

Every search is a `gh api` call, run in the background: gh holds your
GitHub login (`gh auth login`, once) and GitHub allows 30 searches a
minute. Without gh the page says so (Arch: `pacman -S github-cli`); a
search GitHub refuses (a user that doesn't exist, the rate limit, not
logged in) shows GitHub's reason. Nothing is kept: the results are gone
when you search again or quit.

### Browsing a repo

`b` on a result (or Enter on its card) browses the repo in memory: its
files as a tree on the left (folders first, sizes on the right), a file
on the right. Its front page opens first, the README GitHub would show
(`.github/`, the top, then `docs/`; markdown first), else `index.md` or
`docs/index.md`. Markdown and HTML show formatted, as ctui-web shows a
page (headings, lists, tables, code, links; with a `"look"` in kitty its
pictures and badges too, relative ones from the repo's raw files), code as is
with a sideways scroll, text files (`.txt`, `.rst`, `.adoc`, `LICENSE`)
wrapped; a binary file or one over 8 MB only says so (`o` opens it on
GitHub).

A link in a README that points into the repo (`docs/usage.md`,
`../LICENSE`, `/src`, or a `github.com/OWNER/REPO/blob/...` URL of the
same repo) opens that file or folder here; one elsewhere opens in your
browser. Backspace goes back to the file before.

On the tree:

| Key | Does |
|---|---|
| ↑ ↓, PgUp PgDn, Home End, the wheel | move |
| Enter, a click | open the file (Enter also moves into it), open / close the folder |
| space | show the file, staying in the tree |
| → ← | open / close a folder (← on a file: its folder) |
| `f` | find files by path (words, any case); Esc leaves the list |
| `c` | clone the repo into memory (below) |
| Backspace | the file shown before |
| `o`, `y` | open / copy the file's or folder's page on GitHub |
| Esc | back to the card |

On a file:

| Key | Does |
|---|---|
| ↑ ↓, PgUp PgDn, Home End, space, the wheel | scroll |
| ← → | sideways (code) |
| `]`, `[` | select the next / previous link (a click follows one) |
| Enter | follow the selected link |
| Backspace | the file shown before |
| `o`, `y` | open / copy its page on GitHub |
| Esc | back to the tree |

The tree is one `gh api` call (`git/trees`, the whole of it: 0.3 s for
most repos, ~3 s for linux) and each file another, fetched when you open
it and kept while you browse (up to 64 MB of them), so going back to one
is instant. GitHub sends at most ~7 MB of a tree: a bigger one (linux)
comes cut, and the header says so. The top is then listed on its own,
and a folder the cut left out is listed when you open it (a link into
one reads it first); `f` finds only in what has been read so far.
Nothing is written to disk: leaving the browse (Esc on the tree) or
quitting drops it all.

### A repo's history, in memory

`c` on a result (in the table, on its card or while browsing it) clones
the repo into memory and opens its Log: the commit graph, a commit's
files and patch, the Branches page (its branches, the remote ones, its
tags), the `/` filter (`:path` for a file's history) -- all as for a
repo of yours. The header names it `OWNER/NAME (in memory)`. The clone
is *blobless*: commits and trees only, so it's small and quick (tig:
1.9 MB, 1 s; kitty: ~22 MB), and a commit's files are fetched from
GitHub when you open the commit (a moment's wait, no more). While it
clones, the status line shows git's progress; `c` on another result
stops that one and clones the new one; `c` on one already cloned opens
it again.

Nothing is checked out, so it's read only: the Status page says so, and
the Branches page's changes (switch, new branch or tag, rename, delete,
stash) are off -- Enter there shows that branch's log instead.

It lives under `$XDG_RUNTIME_DIR/ctui-git/` (tmpfs: memory), one folder
per running ctui-git, removed when it quits (`q`, or the tab closing);
one a crashed ctui-git left behind is removed by the next one that
starts. A repo bigger than 256 MB on GitHub (its size counts every
version of every file, so the clone is a fraction of it), or than half
the free space there, asks first.

`K` (on its Log, Status or Branches page) **keeps** it: a new clone in a
dir you pick (`~/Projects/NAME` by default), made from the one in memory
(`git clone --reference ... --dissociate`: nothing is downloaded twice)
and checked out. It stays blobless -- older commits' files come from
GitHub when git needs them -- with `origin` pointing at GitHub, so
`git fetch`/`pull` work as in any clone. The in-memory one is then
dropped and the kept one opens (and shows up on the Repos page when
it is under your scan dirs).

## Everywhere

| Key | Does |
|---|---|
| Tab, Shift+Tab | the other page |
| `q`, Ctrl+C | quit |

## Config

```jsonc
"git": {
  "scan": ["~/Projects", "~/src"],  // where repos are looked for
  "depth": 2,                        // how many levels down
  "repos": ["~/dotfiles"]            // and these, wherever they are
}
```

See [config: git](config.md#git). The colours are the apps' own
([config: apps](config.md#apps)).
