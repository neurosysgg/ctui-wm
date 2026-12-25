#ifndef CTUI_WM_GIT_PARSE_H
#define CTUI_WM_GIT_PARSE_H

#include "json/buf.h"

#include <stddef.h>

/* ctui-git's readings of git's machine formats: the log's records, a
 * commit's ref names, `status --porcelain=v2 --branch -z`, a commit
 * (`git show` with CTUI_WM_GIT_SHOW_FORMAT) as the lines of its view, and
 * the repos under a directory. Pure: the tests feed them canned output. */

/* one commit a line: hash, parents, author, author time, ref names in
 * full (--decorate=full), subject; fields split by US, records ended by
 * RS (then git's newline) */
#define CTUI_WM_GIT_LOG_FORMAT "--format=%H%x1f%P%x1f%an%x1f%at%x1f%D%x1f%s%x1e"

typedef struct {
  char *rec; /* the record, fields NUL-split: the others point into it */
  const char *hash, *author, *refs, *subject;
  const char *parents[8]; /* an octopus beyond 8 shows its first 8 */
  int parent_count;
  long long time;
} CTUI_WM_GIT_COMMIT;

/* one record from buf (len bytes) into `commit`: the bytes it used, or 0 while
 * the record isn't whole yet. A record that doesn't parse is used up and
 * leaves commit->rec NULL. */
size_t ctui_wm_git_log_parse(const char *buf, size_t len,
                             CTUI_WM_GIT_COMMIT *commit);
void ctui_wm_git_commit_free(CTUI_WM_GIT_COMMIT *commit);

/* a commit's ref names (%D, full), one at a time */
enum {
  CTUI_WM_GIT_REF_HEAD = 1, /* a detached HEAD */
  CTUI_WM_GIT_REF_CURRENT,  /* the branch HEAD is on */
  CTUI_WM_GIT_REF_BRANCH,
  CTUI_WM_GIT_REF_REMOTE,
  CTUI_WM_GIT_REF_TAG,
  CTUI_WM_GIT_REF_OTHER, /* refs/stash, notes, ... */
};
/* the ref at *str_at: its kind, its short name into name; *str_at moves past
 * it. 0 at the end. */
int ctui_wm_git_ref_next(const char **str_at, char *name, size_t cap);

/* `git status --porcelain=v2 --branch -z`, summed up */
typedef struct {
  char branch[128]; /* "(detached)" when detached */
  int upstream;     /* has one: ahead/behind are against it */
  int ahead, behind;
  int staged, unstaged, untracked, conflicts;
} CTUI_WM_GIT_SUMMARY;
void ctui_wm_git_status_sum(const char *buf, size_t len,
                            CTUI_WM_GIT_SUMMARY *summary);

/* one path of `git status --porcelain=v2 -z`: what the index has against
 * HEAD (x) and the worktree against the index (y), git's letters ('.' =
 * the same); '?' both for an untracked one, conflicts as git gives them */
enum {
  CTUI_WM_GIT_ST_CHANGED = 1,
  CTUI_WM_GIT_ST_RENAMED, /* orig is where it came from */
  CTUI_WM_GIT_ST_CONFLICT,
  CTUI_WM_GIT_ST_UNTRACKED, /* a directory's path ends in '/' */
};
typedef struct {
  int kind;
  char x, y;
  char *path, *orig; /* malloc'd; orig NULL unless renamed or copied */
} CTUI_WM_GIT_ENTRY;
/* the summary (as ctui_wm_git_status_sum) and the paths, in git's order,
 * into *out (malloc'd; ctui_wm_git_entries_free()). The count. */
int ctui_wm_git_status_parse(const char *buf, size_t len,
                             CTUI_WM_GIT_SUMMARY *summary,
                             CTUI_WM_GIT_ENTRY **out);
void ctui_wm_git_entries_free(CTUI_WM_GIT_ENTRY *entry, int count);

/* the branches, remote branches and tags (`git for-each-ref` with
 * CTUI_WM_GIT_REFS_FORMAT over refs/heads refs/remotes refs/tags) and the
 * stashes (`git stash list` with CTUI_WM_GIT_STASH_FORMAT): fields split
 * by US, records ended by RS */
#define CTUI_WM_GIT_REFS_FORMAT                                                \
  "--format=%(refname)%1f%(objectname)%1f%(HEAD)%1f%(upstream:short)%1f"       \
  "%(upstream:track,nobracket)%1f%(creatordate:unix)%1f%(symref)%1f"           \
  "%(contents:subject)%1e"
#define CTUI_WM_GIT_STASH_FORMAT "--format=%gd%x1f%H%x1f%ct%x1f%gs%x1e"

enum {
  CTUI_WM_GIT_R_LOCAL = 0,
  CTUI_WM_GIT_R_REMOTE,
  CTUI_WM_GIT_R_TAG,
  CTUI_WM_GIT_R_STASH,
  CTUI_WM_GIT_R_KINDS,
};
typedef struct {
  char *rec; /* the record, NUL-split: the strings point into it */
  int kind;
  const char *full; /* refs/heads/main; a stash's stash@{0} */
  const char *name; /* main, origin/main, v1, stash@{0} */
  const char *hash, *upstream, *track, *subject; /* "" = none */
  int head;                                      /* the branch HEAD is on */
  long long time;
} CTUI_WM_GIT_REF;
/* appends buf's refs (stash: it's a stash list) to *refs; a symbolic one
 * (origin/HEAD) is left out. The count after. */
int ctui_wm_git_refs_parse(const char *buf, size_t len, int stash,
                           CTUI_WM_GIT_REF **refs, int *count);
void ctui_wm_git_refs_free(CTUI_WM_GIT_REF *refs, int count);

/* `git show` of one commit: this header (hashes, author, committer, ref
 * names, the message) ended by RS, then the patch */
#define CTUI_WM_GIT_SHOW_FORMAT                                                \
  "--format=%H%x1f%P%x1f%an%x1f%ae%x1f%at%x1f%cn%x1f%ce%x1f%ct%x1f%D%x1f%B%x1e"

enum {
  CTUI_WM_GIT_L_TEXT = 0, /* the message, blank lines */
  CTUI_WM_GIT_L_META,     /* the header's fields */
  CTUI_WM_GIT_L_TITLE,    /* the commit line, the message's subject */
  CTUI_WM_GIT_L_STAT,     /* a file in the list of files */
  CTUI_WM_GIT_L_FILE,     /* diff --git, index, ---, +++, mode, rename */
  CTUI_WM_GIT_L_HUNK,     /* @@ ... @@ */
  CTUI_WM_GIT_L_ADD,
  CTUI_WM_GIT_L_DEL,
  CTUI_WM_GIT_L_CTX,
  CTUI_WM_GIT_L_NOTE, /* \ No newline..., Binary files ... differ */
};

typedef struct {
  size_t start;
  int len;
  unsigned char kind;
  /* an ADD/DEL line paired with its other half: the changed bytes */
  int hl_from, hl_to; /* -1 = none */
} CTUI_WM_GIT_LINE;

typedef struct {
  char path[512];
  char status; /* 'M', 'A', 'D', 'R', 'B' (binary) */
  int adds, dels;
  int line; /* its diff --git line */
} CTUI_WM_GIT_FILE;

typedef struct {
  CTUI_BUF text;
  CTUI_WM_GIT_LINE *lines;
  int line_count, line_cap;
  CTUI_WM_GIT_FILE *files;
  int file_count;
  char hash[65];
  int cut; /* the output was cut short */
} CTUI_WM_GIT_VIEW;

/* git show's output into v's lines: 0, or -1 if the header isn't there */
int ctui_wm_git_view_build(CTUI_WM_GIT_VIEW *view, const char *buf, size_t len);
void ctui_wm_git_view_free(CTUI_WM_GIT_VIEW *view);
/* a bare patch (git diff's) into v's lines and files */
void ctui_wm_git_view_patch(CTUI_WM_GIT_VIEW *view, const char *buf,
                            size_t len);

/* the hunk line is in: its @@ line into *from, one past its last line into
 * *to. 0, or -1 when line isn't in a hunk */
int ctui_wm_git_hunk_at(const CTUI_WM_GIT_VIEW *view, int line, int *from,
                        int *to);
/* the patch `git apply` takes for the hunk line is in: its file's header
 * (diff --git up to the first @@) and that hunk alone. 0, or -1 */
int ctui_wm_git_hunk_patch(const CTUI_WM_GIT_VIEW *view, int line,
                           CTUI_BUF *out);

/* the repos under dir, depth levels down (1 = dir's children), hidden
 * dirs and a repo's insides skipped; each path is added to *paths
 * (malloc'd, the caller frees them and the array). The count. */
int ctui_wm_git_scan(const char *dir, int depth, char ***paths, int *count,
                     int *cap);

/* repo's submodules that are there (checked out: a .git inside), in its
 * .gitmodules' order, added to *paths as absolute paths like
 * ctui_wm_git_scan()'s. Only its own: a submodule's are its own call.
 * The count. */
int ctui_wm_git_submodules(const char *repo, char ***paths, int *count,
                           int *cap);

/* "3 min", "5 h", "2 d", "7 w", "4 mo", "2 y" since `at_time`, at now */
void ctui_wm_git_age(long long at_time, long long now, char *out, size_t cap);

#endif
