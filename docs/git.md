# ctui-git: git repos

`ctui-git` browses your git repos in the terminal: the repos under your
project dirs with their branch and changes, a repo's log as a commit
graph, and a commit's files and patch. It works on your local repos only:
it never fetches, pulls or pushes. Open it from the launcher (Meta, type
`git`), or run it in any terminal:

```sh
ctui-git            # the cwd's repo, if it's in one; else the Repos page
ctui-git ~/src/foo  # that repo's log
```

Two pages, Repos and Log: Tab (Shift+Tab back) or a click on the
header's tabs switches between them.

Every read is a `git` command run in the background, with your own git
config (aliases aside). They never take the index lock, so a `git`
you run in the terminal next to it doesn't trip over it.

## Repos

The repos under the config's `"git"` `"scan"` dirs (default:
`~/Projects`, else your home), two levels down, plus any listed in
`"repos"`. Hidden dirs and what's inside a repo (its submodules) are left
out.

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
| Esc | drop the filter |
| `a` | all branches, tags and remote branches, not just HEAD's history (again: back) |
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
| Esc | back to the log |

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
