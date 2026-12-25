#ifndef CTUI_WM_GIT_GHTREE_H
#define CTUI_WM_GIT_GHTREE_H

#include <stddef.h>

/* ctui-git's browsing of a GitHub repo in memory: its whole tree in one gh
 * call (git/trees/HEAD?recursive=1), files fetched by their blob's hash
 * (git/blobs/SHA, raw), a README's links followed inside the repo. Nothing
 * here runs gh: these are the argvs and what the answers mean.
 *
 * A big repo's tree comes cut (GitHub stops at ~7 MB of it, in git's
 * order: linux's ends inside drivers/): the directories it stopped in are
 * marked unread, the top is listed alone (not recursive) and merged in,
 * its directories GitHub never reached unread too; an unread directory is
 * listed and merged in when it's opened. */

enum { CTUI_WM_GH_FILE, CTUI_WM_GH_DIR, CTUI_WM_GH_LINK, CTUI_WM_GH_SUB };

typedef struct {
  char *path;     /* from the repo's top: "docs/x.md" */
  int name;       /* where path's last part starts */
  int depth;      /* 0 = at the top */
  int parent;     /* its directory's index, -1 = the top */
  int span;       /* a directory: the entries under it (they follow it) */
  int type;       /* CTUI_WM_GH_* */
  int open;       /* a directory shown open (the app's) */
  int unread;     /* a directory whose entries GitHub didn't all send */
  long long size; /* a file's bytes, -1 = unknown */
  char sha[41];   /* its blob's (a submodule's: its commit) */
} CTUI_WM_GH_ENTRY;

/* entries in display order: each directory followed by what's in it,
 * directories first, then by name (any case) */
typedef struct {
  CTUI_WM_GH_ENTRY *e;
  int count;
  int *by_path;    /* indices sorted by path (bytes), for lookups */
  int files;       /* not directories */
  long long bytes; /* the files' sizes added up */
  int truncated;   /* GitHub sent only part of it */
} CTUI_WM_GH_TREE;

/* argv (8 slots, NULL-terminated) for repo's ("owner/name") tree -- the
 * whole of it (recursive) or one level, sha a tree's hash or NULL for
 * HEAD's -- or one blob raw; the strings go into buf. 0, or -1 for a name
 * or hash that isn't one. */
int ctui_wm_gh_tree_args(const char *repo, const char *sha, int recursive,
                         char *buf, size_t cap, const char **argv);
int ctui_wm_gh_blob_args(const char *repo, const char *sha, char *buf,
                         size_t cap, const char **argv);

/* git/trees' JSON (recursive) into `gh_tree` (emptied first): 0, or -1 with err
 * set. Cut (gh_tree->truncated): the directories the last entry sent is in are
 * unread. */
int ctui_wm_gh_tree_parse(const char *json, CTUI_WM_GH_TREE *gh_tree, char *err,
                          size_t cap);
/* one level's listing (not recursive) of directory dir ("" = the top) merged
 * into `gh_tree`: what `gh_tree` hasn't got is added (its directories
 * unread), dir is read. Entries move: indices from before mean nothing after.
 * 0, or -1 with err set (`gh_tree` as it was). */
int ctui_wm_gh_tree_merge(CTUI_WM_GH_TREE *gh_tree, const char *json,
                          const char *dir, char *err, size_t cap);
void ctui_wm_gh_tree_free(CTUI_WM_GH_TREE *tree);

/* path's entry (a trailing '/' allowed, "" = none), -1 if there's none */
int ctui_wm_gh_tree_find(const CTUI_WM_GH_TREE *tree, const char *path);
/* the rows shown into rows (tree->count of room): without a filter the tree,
 * a closed directory's entries left out; with one (words, any case, all in
 * the path) every file whose path matches. Their number. */
int ctui_wm_gh_tree_rows(const CTUI_WM_GH_TREE *tree, const char *filter,
                         int *rows);
/* the directories above entry i opened */
void ctui_wm_gh_tree_reveal(CTUI_WM_GH_TREE *tree, int i);
/* the repo's front page as GitHub picks it (.github/, the top, docs/: a
 * README, markdown first), else index.md or docs/index.md; -1 = none */
int ctui_wm_gh_tree_front(const CTUI_WM_GH_TREE *tree);

/* a link met in file from (a path in repo) resolved: 1 if it points into
 * the repo -- out its path ("" = the top), relative, root-relative
 * ("/docs") or github.com/OWNER/REPO/blob|tree|raw/REF/PATH; 0 if it's
 * elsewhere (a browser's), -1 if it's only an anchor ("#usage") */
int ctui_wm_gh_link(const char *repo, const char *from, const char *url,
                    char *out, size_t cap);

/* path's page on github.com (a directory's "tree", a file's "blob"),
 * path's bytes escaped */
void ctui_wm_gh_web_url(const char *repo, const char *branch, const char *path,
                        int dir, char *out, size_t cap);

enum {
  CTUI_WM_GH_SHOW_TEXT,  /* code: unwrapped */
  CTUI_WM_GH_SHOW_PROSE, /* .txt, .rst, .adoc, LICENSE: wrapped */
  CTUI_WM_GH_SHOW_MD,
  CTUI_WM_GH_SHOW_HTML,
  CTUI_WM_GH_SHOW_BINARY /* a NUL in its first 8000 bytes */
};
/* how a file (path, its first len bytes of data) is shown */
int ctui_wm_gh_show_kind(const char *path, const char *data, size_t len);

#endif
