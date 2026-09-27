# ctui-git: git repos

`ctui-git` browses and stages your git repos in the terminal: the repos
under your project dirs with their branch and changes, a repo's log as a
commit graph, a commit's files and patch, its status (staging files or
single hunks, discarding, committing), and its branches, tags and
stashes. It works on your local repos only: it never fetches, pulls or
pushes. Open it from the launcher (Meta, type
`git`), or run it in any terminal:

```sh
ctui-git            # the cwd's repo, if it's in one; else the Repos page
ctui-git ~/src/foo  # that repo's log
```

In [ctui-files](files.md), `g` opens the selected folder's repo (or the
shown folder's) in a new tab.

Four pages, Repos, Log, Status and Branches: Tab (Shift+Tab back) or a
click on the header's tabs switches between them.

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
