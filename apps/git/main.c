/* ctui-git: a local git browser and stager in the terminal (the pile). The
 * repos under the config's scan dirs with their branch, changes and
 * ahead/behind; a repo's log as a commit graph (graph.h), streamed from
 * git log and read a page at a time; a commit's view: its header, its
 * files, its patch with the changed words marked; the status: what's
 * staged, changed and untracked, a file's diff, staging a file or a hunk,
 * discarding, committing; the branches, tags and stashes: switching,
 * creating, renaming, deleting, stashing. Local only: nothing is fetched or pushed. Every
 * git call is a child (gitrun.h); see docs/git.md. */
#define _GNU_SOURCE

#include "gitrun.h"
#include "graph.h"
#include "parse.h"

#include "app/appshell.h"
#include "config.h"

#include "ctui.h"
#include "widgets/dialog.h"
#include "widgets/entry.h"
#include "widgets/table.h"

#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <fcntl.h>
#include <sys/inotify.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#define LOADERS 4       /* repos read at once */
#define LOG_PAGE 2000   /* commits read ahead of the cursor */
#define SHOW_MAX (16u << 20) /* a commit's output shown, at most */
#define MAX_LANES 24
#define REFRESH_MS 200 /* .git changing: the status read again after */

static CTUI_WM_APPSHELL g_sh;
static CTUI_APP g_app;
static CTUI_WM_CONFIG *g_cfg;

enum { PAGE_REPOS, PAGE_LOG, PAGE_STATUS, PAGE_BRANCHES, PAGES };
static const char *const g_page_names[PAGES] = {"Repos", "Log", "Status",
                                                "Branches"};
static int g_page;
static int g_page_from[PAGES], g_page_to[PAGES];

/* --- the repos --- */
#define SUB_LEVELS 4 /* submodules in submodules, this deep */
typedef struct {
  char *path;
  char name[256]; /* a submodule's: its parent's name/its path */
  int leaf; /* where in name what the table shows starts (a submodule's path) */
  int parent, level; /* a submodule's parent (-1: none) and its depth */
  int kids, open;    /* its submodules; they're shown */
  CTUI_WM_GIT_SUMMARY sum;
  long long last; /* the last commit's time, 0 = none */
  int state;      /* 0 waiting, 1 reading, 2 read, -1 failed */
  char err[160];
} REPO;
/* the repos in tree order: each one followed by its submodules */
static REPO *g_repos;
static int g_repo_count, g_top_count;
static int *g_vis, g_vis_count; /* the table's rows: repos shown */
static struct {
  CTUI_WM_GIT_JOB job;
  int repo, stage;
} g_loaders[LOADERS];
static CTUI_TABLE_COLUMN g_repo_columns[] = {
    {.title = "Repo"},
    {.title = "Branch", .width = 18},
    {.title = "Changes", .width = 14},
    {.title = "Sync", .width = 8},
    {.title = "Last", .width = 6, .align_right = 1},
};
static CTUI_TABLE g_repo_table = {.columns = g_repo_columns,
                                  .column_count = 5,
                                  .header = 1,
                                  .sort_col = -1};

/* --- the open repo's log --- */
typedef struct {
  CTUI_WM_GIT_COMMIT c;
  CTUI_WM_GIT_GCELL *cells;
  int ncells, col;
} ROW;
static char g_repo[4096]; /* its top, "" = none open */
static char g_repo_name[256];
static ROW *g_rows;
static int g_row_count, g_row_cap;
static CTUI_WM_GIT_GRAPH g_graph;
static CTUI_WM_GIT_JOB g_log_job;
static int g_log_running, g_log_want, g_log_paused;
static int g_log_all;          /* every branch, tag and remote, not HEAD's */
/* "" = none; words in the message, "@name" an author, ":path" a file's or
 * a dir's history */
static char g_filter[256];
static char g_reselect[65];    /* re-select this commit when it arrives */
static char g_log_err[512];
static CTUI_TABLE g_log_table = {.sort_col = -1};
static int g_log_stale; /* HEAD or a branch moved: read again when shown */
static char g_log_ref[512]; /* whose history: "" = HEAD's */
static char g_log_ref_name[512]; /* its short name, for the header */

/* --- one commit's view --- */
enum { VIEW_LOG, VIEW_COMMIT };
static int g_view, g_cv_from; /* the commit view, and the page it's on */
static CTUI_WM_GIT_VIEW g_cv;
static CTUI_WM_GIT_JOB g_cv_job;
static int g_cv_loading;
static char g_cv_err[512];
static int g_cv_top, g_cv_hscroll, g_cv_page, g_cv_stat0;

/* --- the status: what's staged, changed, untracked --- */
enum { SEC_CONFLICT, SEC_STAGED, SEC_UNSTAGED, SEC_UNTRACKED, SECS };
static const char *const g_sec_names[SECS] = {"Conflicts", "Staged",
                                              "Unstaged", "Untracked"};
typedef struct {
  int sec, entry; /* entry -1: the section's title */
} SROW;
static CTUI_WM_GIT_ENTRY *g_ents;
static int g_ent_count;
static CTUI_WM_GIT_SUMMARY g_st_sum;
static SROW *g_srows;
static int g_srow_count, g_st_sel, g_st_scroll, g_st_page;
static CTUI_WM_GIT_JOB g_st_job;
static int g_st_loaded, g_st_loading, g_st_again;
static char g_st_err[512];
static int g_st_focus; /* 0 the list, 1 the diff */
/* the selected path's diff (as staged or as not), a line cursor in it */
static CTUI_WM_GIT_VIEW g_dv;
static CTUI_WM_GIT_JOB g_dv_job;
static int g_dv_loading, g_dv_sec;
static char g_dv_err[512];
static char g_dv_path[4096]; /* whose it is, "" = none */
static int g_dv_cur, g_dv_top, g_dv_hscroll, g_dv_page;
/* a change to the index, the worktree or the refs: one at a time */
static CTUI_WM_GIT_JOB g_op_job;
static int g_op_running, g_op_moves; /* moves: HEAD or a branch */
static char g_op_what[64], g_op_patch[4200];
static char g_op_force[4096]; /* a branch -d: its name, for asking about -D */
/* following the repo's .git: its index, HEAD's reflog, the refs */
enum { WD_GIT, WD_LOGS, WD_COMMON, WD_REFS, WD_HEADS, WD_TAGS, WDS };
static int g_inotify = -1, g_wds[WDS] = {-1, -1, -1, -1, -1, -1};
static int g_refs_moved;
static CTUI_TIMER *g_refresh;

/* --- the branches, remote branches, tags, stashes --- */
static const char *const g_kind_names[CTUI_WM_GIT_R_KINDS] = {
    "Branches", "Remote branches", "Tags", "Stashes"};
static CTUI_WM_GIT_REF *g_refs;
static int g_ref_count;
static SROW *g_brows; /* sec: the kind; entry: into g_refs */
static int g_brow_count, g_br_sel, g_br_scroll, g_br_page;
static CTUI_WM_GIT_JOB g_br_job, g_bs_job;
static int g_br_loaded, g_br_pending, g_br_again;
static char g_br_err[512];

/* --- the dialog: the log's filter, a commit's message, a question, a
 * name --- */
enum { DLG_FILTER, DLG_COMMIT, DLG_CONFIRM, DLG_BRANCH, DLG_RENAME, DLG_TAG,
       DLG_STASH };
static int g_dlg_kind;
static CTUI_DIALOG g_dlg = {.progress = -1};
static char g_filter_text[256];
static CTUI_ENTRY g_filter_entry = {.buf = g_filter_text,
                                    .cap = sizeof g_filter_text,
                                    .placeholder = "words, @author, :path"};
static char g_msg_text[1024];
static CTUI_ENTRY g_msg_entry = {.buf = g_msg_text,
                                 .cap = sizeof g_msg_text,
                                 .placeholder = "the commit's message"};
/* a name to type: a new branch's, a tag's, a stash's message */
static char g_name_text[512];
static CTUI_ENTRY g_name_entry = {.buf = g_name_text,
                                  .cap = sizeof g_name_text};
static char g_name_at[512]; /* where a new branch or tag goes, the old name */
/* what the question would run if answered yes, and the question */
static char g_confirm_text[4300], g_confirm_what[64];
static const char *g_confirm_args[12];
static char g_confirm_arg[4096];
static CTUI_WM_BUF g_confirm_patch;
static int g_confirm_moves;

static char g_status[512];
static int g_status_error;
static CTUI_WIDGET g_header_w, g_body_w, g_status_w, g_dlg_w;

static void status(int error, const char *fmt, ...)
    __attribute__((format(printf, 2, 3)));
static void status(int error, const char *fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(g_status, sizeof g_status, fmt, ap);
  va_end(ap);
  g_status_error = error;
}

/* git's complaint, its first line */
static void first_line(const char *s, char *out, size_t cap) {
  const char *p = s;
  if (!strncmp(p, "fatal: ", 7)) {
    p += 7;
  }
  size_t n = strcspn(p, "\n");
  snprintf(out, cap, "%.*s", (int)n, p);
}

static void title_set(void) {
  char t[300];
  if (g_repo[0]) {
    snprintf(t, sizeof t, "Git \xc2\xb7 %s", g_repo_name);
  } else {
    snprintf(t, sizeof t, "Git");
  }
  ctui_wm_appshell_title(t);
}

/* --- repos --- */

static void home_short(const char *path, char *out, size_t cap) {
  const char *home = getenv("HOME");
  size_t hl = home ? strlen(home) : 0;
  if (hl && !strncmp(path, home, hl) && (path[hl] == '/' || !path[hl])) {
    snprintf(out, cap, "~%s", path + hl);
  } else {
    snprintf(out, cap, "%s", path);
  }
}

static void tilde(const char *in, char *out, size_t cap) {
  const char *home = getenv("HOME");
  if (in[0] == '~' && (in[1] == '/' || !in[1]) && home) {
    snprintf(out, cap, "%s%s", home, in + 1);
  } else {
    snprintf(out, cap, "%s", in);
  }
}

static int repo_cmp(const void *a, const void *b) {
  return strcasecmp(((const REPO *)a)->name, ((const REPO *)b)->name);
}

static void loader_next(int slot);

static void loader_done(CTUI_WM_GIT_JOB *j) {
  int slot = (int)(intptr_t)j->ctx;
  REPO *r = &g_repos[g_loaders[slot].repo];
  if (g_loaders[slot].stage == 0) {
    if (j->status != 0) {
      first_line(j->err, r->err, sizeof r->err);
      r->state = -1;
      ctui_wm_git_clear(j);
      loader_next(slot);
      return;
    }
    ctui_wm_git_status_sum(j->out.s ? j->out.s : "", j->out.len, &r->sum);
    ctui_wm_git_clear(j);
    g_loaders[slot].stage = 1;
    const char *args[] = {"log", "-1", "--format=%ct", NULL};
    if (ctui_wm_git_start(j, r->path, args) != 0) {
      r->state = 2;
      loader_next(slot);
    }
    return;
  }
  r->last = j->status == 0 && j->out.s ? strtoll(j->out.s, NULL, 10) : 0;
  r->state = 2;
  ctui_wm_git_clear(j);
  loader_next(slot);
}

/* the slot's next repo still waiting, if any */
static void loader_next(int slot) {
  for (int i = 0; i < g_repo_count; i++) {
    REPO *r = &g_repos[i];
    if (r->state != 0) {
      continue;
    }
    r->state = 1;
    g_loaders[slot].repo = i;
    g_loaders[slot].stage = 0;
    CTUI_WM_GIT_JOB *j = &g_loaders[slot].job;
    j->on_done = loader_done;
    j->ctx = (void *)(intptr_t)slot;
    const char *args[] = {"status", "--porcelain=v2", "--branch", "-z",
                          NULL};
    if (ctui_wm_git_start(j, r->path, args) != 0) {
      snprintf(r->err, sizeof r->err, "%.159s", j->err);
      r->state = -1;
      continue;
    }
    return;
  }
}

static void repos_free(void) {
  for (int s = 0; s < LOADERS; s++) {
    ctui_wm_git_kill(&g_loaders[s].job);
    ctui_wm_git_clear(&g_loaders[s].job);
  }
  for (int i = 0; i < g_repo_count; i++) {
    free(g_repos[i].path);
  }
  free(g_repos);
  g_repos = NULL;
  g_repo_count = g_top_count = 0;
  free(g_vis);
  g_vis = NULL;
  g_vis_count = 0;
}

/* the rows shown: the top-level repos, a submodule when every repo above
 * it is open */
static void vis_build(void) {
  free(g_vis);
  g_vis = calloc(g_repo_count ? g_repo_count : 1, sizeof *g_vis);
  g_vis_count = 0;
  for (int i = 0; g_vis && i < g_repo_count; i++) {
    int shown = 1;
    for (int p = g_repos[i].parent; p >= 0; p = g_repos[p].parent) {
      shown &= g_repos[p].open;
    }
    if (shown) {
      g_vis[g_vis_count++] = i;
    }
  }
  g_repo_table.count = g_vis_count;
}

static REPO *repo_selected(void) {
  int row = g_repo_table.selected;
  return row >= 0 && row < g_vis_count ? &g_repos[g_vis[row]] : NULL;
}

/* repo i's submodules open or closed; the selection stays on it */
static void repo_fold(int i, int open) {
  if (!g_repos[i].kids || g_repos[i].open == open) {
    return;
  }
  g_repos[i].open = open;
  vis_build();
  for (int r = 0; r < g_vis_count; r++) {
    if (g_vis[r] == i) {
      ctui_table_select(&g_repo_table, r);
    }
  }
}

/* the submodules of g_repos[parent] (and theirs) after it, into *out */
static void subs_add(REPO **out, int *count, int *cap, int parent) {
  if ((*out)[parent].level >= SUB_LEVELS) {
    return;
  }
  char **paths = NULL;
  int n = 0, pcap = 0;
  ctui_wm_git_submodules((*out)[parent].path, &paths, &n, &pcap);
  for (int k = 0; k < n; k++) {
    if (*count == *cap) {
      int c = *cap * 2 + 8;
      REPO *nr = realloc(*out, c * sizeof *nr);
      if (!nr) {
        free(paths[k]);
        continue;
      }
      *out = nr;
      *cap = c;
    }
    const REPO *p = &(*out)[parent];
    REPO *r = &(*out)[(*count)++];
    *r = (REPO){.path = paths[k], .parent = parent, .level = p->level + 1};
    size_t pl = strlen(p->path);
    /* through a copy: gcc can't tell p and r apart (-Wrestrict) */
    char name[sizeof r->name];
    snprintf(name, sizeof name, "%.127s/%.127s", p->name, r->path + pl + 1);
    memcpy(r->name, name, sizeof name);
    size_t nl = strlen(p->name) + 1;
    r->leaf = nl < strlen(r->name) ? (int)nl : 0;
    (*out)[parent].kids++;
    subs_add(out, count, cap, *count - 1);
  }
  free(paths);
}

/* root_of[from..count) = root, root_of grown to count; once a realloc
 * fails it's NULL for good (every repo then named from ~), not a shorter
 * array than paths */
static void root_mark(int **root_of, int *lost, int from, int count,
                      int root) {
  int *ro = *lost ? NULL : realloc(*root_of, (count + 1) * sizeof *ro);
  if (!ro) {
    free(*root_of);
    *root_of = NULL;
    *lost = 1;
    return;
  }
  *root_of = ro;
  for (int k = from; k < count; k++) {
    ro[k] = root;
  }
}

/* the config's "git": {"scan": [dirs], "depth": N, "repos": [dirs]};
 * without it ~/Projects, else ~, two levels down */
static void repos_scan(void) {
  char sel[4096] = "";
  if (repo_selected()) {
    snprintf(sel, sizeof sel, "%s", repo_selected()->path);
  }
  /* which were open: they stay open */
  char **opened = calloc(g_repo_count + 1, sizeof *opened);
  int nopened = 0;
  for (int i = 0; opened && i < g_repo_count; i++) {
    if (g_repos[i].open) {
      opened[nopened++] = strdup(g_repos[i].path);
    }
  }
  repos_free();
  const CTUI_WM_JSON *git = g_cfg ? g_cfg->git : NULL;
  const CTUI_WM_JSON *scan = ctui_wm_json_get(git, "scan");
  const CTUI_WM_JSON *extra = ctui_wm_json_get(git, "repos");
  long long depth =
      ctui_wm_json_llong(ctui_wm_json_get(git, "depth"), 2);
  char **paths = NULL;
  const char **roots = NULL;
  int count = 0, cap = 0;
  int nroots = scan ? scan->count : 1;
  roots = calloc(nroots + (extra ? extra->count : 0) + 1, sizeof *roots);
  int *root_of = NULL, lost = 0;
  char def[4096];
  if (!scan) {
    tilde("~/Projects", def, sizeof def);
    struct stat st;
    if (stat(def, &st) != 0) {
      tilde("~", def, sizeof def);
    }
  }
  for (int i = 0; i < nroots; i++) {
    char dir[4096];
    if (scan) {
      const char *s = ctui_wm_json_str(&scan->items[i], NULL);
      if (!s) {
        continue;
      }
      tilde(s, dir, sizeof dir);
    } else {
      snprintf(dir, sizeof dir, "%s", def);
    }
    int from = count;
    ctui_wm_git_scan(dir, depth > 0 ? (int)depth : 1, &paths, &count, &cap);
    root_mark(&root_of, &lost, from, count, i);
    roots[i] = strdup(dir);
  }
  for (int i = 0; extra && i < extra->count; i++) {
    const char *s = ctui_wm_json_str(&extra->items[i], NULL);
    char dir[4096];
    if (!s) {
      continue;
    }
    tilde(s, dir, sizeof dir);
    int from = count;
    ctui_wm_git_scan(dir, 0, &paths, &count, &cap);
    root_mark(&root_of, &lost, from, count, -1);
  }
  g_repos = calloc(count ? count : 1, sizeof *g_repos);
  for (int i = 0; g_repos && i < count; i++) {
    REPO *r = &g_repos[g_repo_count];
    int dup = 0;
    for (int k = 0; k < g_repo_count; k++) {
      dup |= !strcmp(g_repos[k].path, paths[i]);
    }
    if (dup) {
      free(paths[i]);
      continue;
    }
    r->path = paths[i];
    const char *root = root_of && root_of[i] >= 0 ? roots[root_of[i]] : NULL;
    size_t rl = root ? strlen(root) : 0;
    if (root && !strncmp(r->path, root, rl) && r->path[rl] == '/') {
      snprintf(r->name, sizeof r->name, "%s", r->path + rl + 1);
    } else {
      home_short(r->path, r->name, sizeof r->name);
    }
    g_repo_count++;
  }
  for (int i = 0; i < nroots; i++) {
    free((char *)roots[i]);
  }
  free(roots);
  free(root_of);
  free(paths);
  if (g_repo_count) {
    qsort(g_repos, g_repo_count, sizeof *g_repos, repo_cmp);
  }
  /* the tree: each repo, then its submodules */
  g_top_count = g_repo_count;
  int tcap = g_repo_count + 8, n = 0;
  REPO *tree = calloc(tcap, sizeof *tree);
  for (int i = 0; tree && i < g_top_count; i++) {
    tree[n] = g_repos[i];
    tree[n].parent = -1;
    tree[n].leaf = 0;
    n++;
    subs_add(&tree, &n, &tcap, n - 1);
  }
  if (tree) {
    free(g_repos);
    g_repos = tree;
    g_repo_count = n;
  }
  for (int i = 0; i < g_repo_count; i++) {
    for (int k = 0; k < nopened; k++) {
      g_repos[i].open |= g_repos[i].kids && !strcmp(g_repos[i].path, opened[k]);
    }
  }
  for (int k = 0; k < nopened; k++) {
    free(opened[k]);
  }
  free(opened);
  vis_build();
  int at = 0;
  for (int r = 0; r < g_vis_count; r++) {
    if (!strcmp(g_repos[g_vis[r]].path, sel)) {
      at = r;
    }
  }
  ctui_table_select(&g_repo_table, at);
  for (int s = 0; s < LOADERS; s++) {
    loader_next(s);
  }
  ctui_logf(E_INF, "[CTUI_WM:GIT] %d repos found, %d submodules",
            g_top_count, g_repo_count - g_top_count);
}

/* --- the log --- */

static void rows_free(void) {
  for (int i = 0; i < g_row_count; i++) {
    ctui_wm_git_commit_free(&g_rows[i].c);
    free(g_rows[i].cells);
  }
  free(g_rows);
  g_rows = NULL;
  g_row_count = g_row_cap = 0;
  ctui_wm_git_graph_free(&g_graph);
}

static int filtered(void) { return g_filter[0] != '\0'; }

static void log_on_data(CTUI_WM_GIT_JOB *j) {
  size_t at = 0, used;
  CTUI_WM_GIT_COMMIT c;
  while ((used = ctui_wm_git_log_parse(j->out.s + at, j->out.len - at, &c))) {
    at += used;
    if (!c.rec) {
      continue;
    }
    if (g_row_count == g_row_cap) {
      int cap = g_row_cap ? g_row_cap * 2 : 1024;
      ROW *r = realloc(g_rows, cap * sizeof *r);
      if (!r) {
        ctui_wm_git_commit_free(&c);
        break;
      }
      g_rows = r;
      g_row_cap = cap;
    }
    ROW *r = &g_rows[g_row_count];
    *r = (ROW){.c = c};
    if (!filtered()) {
      /* a filtered log's parents aren't in it: no graph */
      ctui_wm_git_graph_add(&g_graph, c.hash, c.parents, c.parent_count,
                            &r->cells, &r->ncells, &r->col);
    }
    if (g_reselect[0] && !strcmp(g_reselect, c.hash)) {
      g_reselect[0] = '\0';
      g_log_table.count = g_row_count + 1;
      ctui_table_select(&g_log_table, g_row_count);
    }
    g_row_count++;
  }
  ctui_wm_git_take(j, at);
  g_log_table.count = g_row_count;
  if (g_row_count >= g_log_want && !g_log_paused) {
    g_log_paused = 1;
    ctui_wm_git_pause(j, 1);
  }
}

static void log_on_done(CTUI_WM_GIT_JOB *j) {
  log_on_data(j);
  g_log_running = 0;
  g_log_paused = 0;
  if (j->status != 0 && !g_row_count) {
    first_line(j->err, g_log_err, sizeof g_log_err);
    if (!g_log_err[0]) {
      snprintf(g_log_err, sizeof g_log_err, "git log failed");
    }
  }
  g_reselect[0] = '\0';
  ctui_wm_git_clear(j);
  ctui_logf(E_INF, "[CTUI_WM:GIT] log of %s: %d commits", g_repo,
            g_row_count);
}

static void log_start(void) {
  ctui_wm_git_kill(&g_log_job);
  rows_free();
  g_log_err[0] = '\0';
  g_log_table.count = 0;
  g_log_table.selected = g_log_table.scroll = 0;
  if (!g_repo[0]) {
    return;
  }
  char pattern[300];
  const char *args[24];
  int n = 0;
  args[n++] = "log";
  args[n++] = CTUI_WM_GIT_LOG_FORMAT;
  args[n++] = "--date-order";
  args[n++] = "--decorate=full";
  if (g_log_all) {
    args[n++] = "--branches";
    args[n++] = "--tags";
    args[n++] = "--remotes";
  }
  args[n++] = g_log_ref[0] ? g_log_ref : "HEAD";
  if (g_filter[0] == ':') {
    args[n++] = "--";
    args[n++] = g_filter + 1;
  } else if (g_filter[0]) {
    /* git ANDs --author with --grep: one or the other */
    if (g_filter[0] == '@') {
      snprintf(pattern, sizeof pattern, "--author=%s", g_filter + 1);
    } else {
      snprintf(pattern, sizeof pattern, "--grep=%s", g_filter);
    }
    args[n++] = "--regexp-ignore-case";
    args[n++] = "--fixed-strings";
    args[n++] = pattern;
  }
  args[n] = NULL;
  g_log_job.on_data = log_on_data;
  g_log_job.on_done = log_on_done;
  g_log_want = LOG_PAGE;
  g_log_paused = 0;
  if (ctui_wm_git_start(&g_log_job, g_repo, args) != 0) {
    snprintf(g_log_err, sizeof g_log_err, "%s", g_log_job.err);
    return;
  }
  g_log_running = 1;
}

/* the cursor came near the end of what's read: read another page */
static void log_more(void) {
  if (g_log_paused && g_log_table.selected + LOG_PAGE / 2 > g_row_count) {
    g_log_want = g_row_count + LOG_PAGE;
    g_log_paused = 0;
    ctui_wm_git_pause(&g_log_job, 0);
  }
}

static void status_clear(void);
static void branches_clear(void);
static void watch_repo(void);

static void repo_open(const char *path) {
  char name[256];
  home_short(path, name, sizeof name);
  for (int i = 0; i < g_repo_count; i++) {
    if (!strcmp(g_repos[i].path, path)) {
      snprintf(name, sizeof name, "%s", g_repos[i].name);
    }
  }
  if (strcmp(path, g_repo) != 0) {
    snprintf(g_repo, sizeof g_repo, "%s", path);
    snprintf(g_repo_name, sizeof g_repo_name, "%s", name);
    g_filter[0] = '\0';
    g_log_ref[0] = '\0';
    g_view = VIEW_LOG;
    g_log_stale = 0;
    log_start();
    status_clear();
    branches_clear();
    watch_repo();
  }
  g_page = PAGE_LOG;
  title_set();
}

static const ROW *log_selected(void) {
  return g_log_table.selected < g_row_count ? &g_rows[g_log_table.selected]
                                            : NULL;
}

/* --- a commit --- */

static void cv_done(CTUI_WM_GIT_JOB *j) {
  g_cv_loading = 0;
  g_cv.cut = j->cut;
  if ((j->status != 0 && !j->cut) ||
      ctui_wm_git_view_build(&g_cv, j->out.s ? j->out.s : "", j->out.len) !=
          0) {
    first_line(j->err, g_cv_err, sizeof g_cv_err);
    if (!g_cv_err[0]) {
      snprintf(g_cv_err, sizeof g_cv_err, "git show failed");
    }
  }
  g_cv_stat0 = -1;
  for (int i = 0; i < g_cv.line_count; i++) {
    if (g_cv.lines[i].kind == CTUI_WM_GIT_L_STAT) {
      g_cv_stat0 = i;
      break;
    }
  }
  ctui_wm_git_clear(j);
}

/* the commit view is up on the page shown */
static int cv_shown(void) {
  return g_view == VIEW_COMMIT && g_page == g_cv_from;
}

static void commit_open(const char *hash) {
  ctui_wm_git_view_free(&g_cv);
  g_cv_err[0] = '\0';
  g_cv_top = g_cv_hscroll = 0;
  g_cv_stat0 = -1;
  g_view = VIEW_COMMIT;
  g_cv_from = g_page;
  const char *args[] = {"show",
                        "--patch",
                        "--diff-merges=first-parent",
                        "-M",
                        "--no-ext-diff",
                        "--decorate=full",
                        CTUI_WM_GIT_SHOW_FORMAT,
                        hash,
                        NULL};
  g_cv_job.on_done = cv_done;
  g_cv_job.out_max = SHOW_MAX;
  if (ctui_wm_git_start(&g_cv_job, g_repo, args) != 0) {
    snprintf(g_cv_err, sizeof g_cv_err, "%s", g_cv_job.err);
    return;
  }
  g_cv_loading = 1;
}

static void log_reload(void);

static void commit_close(void) {
  ctui_wm_git_kill(&g_cv_job);
  ctui_wm_git_view_free(&g_cv);
  g_cv_loading = 0;
  g_view = VIEW_LOG;
  if (g_log_stale) {
    log_reload();
  }
}

static void cv_scroll(int to) {
  int max = g_cv.line_count - (g_cv_page > 0 ? g_cv_page : 1);
  to = to > max ? max : to;
  g_cv_top = to < 0 ? 0 : to;
}

/* the file before or after the top line (dir -1 / 1) */
static void cv_file(int dir) {
  int best = -1;
  for (int i = 0; i < g_cv.file_count; i++) {
    int l = g_cv.files[i].line;
    if (dir > 0 && l > g_cv_top) {
      best = l;
      break;
    }
    if (dir < 0 && l < g_cv_top) {
      best = l;
    }
  }
  if (best >= 0) {
    cv_scroll(best);
  } else if (dir < 0) {
    cv_scroll(0);
  }
}

/* the text to the terminal's clipboard (OSC 52: kitty writes it) */
static void clip(const char *s) {
  size_t n = strlen(s);
  size_t bl = ctui_util_base64_len(n);
  char *b = malloc(bl + 1);
  if (!b) {
    return;
  }
  ctui_util_base64_encode((const unsigned char *)s, n, b, bl + 1);
  printf("\x1b]52;c;%s\x07", b);
  fflush(stdout);
  free(b);
}

/* --- the status --- */

static const CTUI_WM_GIT_ENTRY *st_entry(int row) {
  return row >= 0 && row < g_srow_count && g_srows[row].entry >= 0
             ? &g_ents[g_srows[row].entry]
             : NULL;
}

/* the section's letter for e: the index's or the worktree's */
static char st_letter(const CTUI_WM_GIT_ENTRY *e, int sec) {
  return sec == SEC_STAGED ? e->x : sec == SEC_UNSTAGED ? e->y : e->kind ==
                     CTUI_WM_GIT_ST_UNTRACKED
                 ? '?'
                 : 'U';
}

static void st_rows_build(void) {
  free(g_srows);
  g_srows = calloc(g_ent_count * 2 + SECS, sizeof *g_srows);
  g_srow_count = 0;
  if (!g_srows) {
    return;
  }
  for (int sec = 0; sec < SECS; sec++) {
    int title = g_srow_count;
    for (int i = 0; i < g_ent_count; i++) {
      const CTUI_WM_GIT_ENTRY *e = &g_ents[i];
      int in = sec == SEC_CONFLICT    ? e->kind == CTUI_WM_GIT_ST_CONFLICT
               : sec == SEC_UNTRACKED ? e->kind == CTUI_WM_GIT_ST_UNTRACKED
               : e->kind == CTUI_WM_GIT_ST_CONFLICT ||
                       e->kind == CTUI_WM_GIT_ST_UNTRACKED
                   ? 0
               : sec == SEC_STAGED ? e->x != '.'
                                   : e->y != '.';
      if (!in) {
        continue;
      }
      if (g_srow_count == title) {
        g_srows[g_srow_count++] = (SROW){sec, -1};
      }
      g_srows[g_srow_count++] = (SROW){sec, i};
    }
  }
}

/* the selectable row nearest to row, looking dir-wards first */
static int st_near(int row, int dir) {
  if (!g_srow_count) {
    return 0;
  }
  row = row < 0 ? 0 : row >= g_srow_count ? g_srow_count - 1 : row;
  for (int d = dir; ; d = -d) {
    for (int r = row; r >= 0 && r < g_srow_count; r += d) {
      if (g_srows[r].entry >= 0) {
        return r;
      }
    }
    if (d != dir) {
      return row;
    }
  }
}

static void diff_load(int keep);
static void status_refresh(void);

static void st_select(int row, int dir) {
  int was = g_st_sel;
  g_st_sel = st_near(row, dir);
  if (g_st_sel != was || !g_dv_path[0]) {
    diff_load(0);
  }
}

static void st_done(CTUI_WM_GIT_JOB *j) {
  g_st_loading = 0;
  /* where the selection was: the same path in the same section, else the
   * same place (the next file after one was staged) */
  const CTUI_WM_GIT_ENTRY *old = st_entry(g_st_sel);
  char path[4096] = "";
  int sec = g_st_sel < g_srow_count ? g_srows[g_st_sel].sec : -1;
  if (old) {
    snprintf(path, sizeof path, "%s", old->path);
  }
  if (j->status != 0) {
    first_line(j->err, g_st_err, sizeof g_st_err);
    if (!g_st_err[0]) {
      snprintf(g_st_err, sizeof g_st_err, "git status failed");
    }
  } else {
    g_st_err[0] = '\0';
    ctui_wm_git_entries_free(g_ents, g_ent_count);
    g_ent_count = ctui_wm_git_status_parse(j->out.s ? j->out.s : "",
                                           j->out.len, &g_st_sum, &g_ents);
    st_rows_build();
  }
  ctui_wm_git_clear(j);
  g_st_loaded = 1;
  int at = -1;
  for (int r = 0; r < g_srow_count && path[0]; r++) {
    const CTUI_WM_GIT_ENTRY *e = st_entry(r);
    if (e && g_srows[r].sec == sec && !strcmp(e->path, path)) {
      at = r;
    }
  }
  int same = at >= 0;
  g_st_sel = st_near(same ? at : g_st_sel, 1);
  if (!st_entry(g_st_sel)) {
    g_st_focus = 0;
  }
  diff_load(same);
  if (g_st_again) {
    g_st_again = 0;
    status_refresh();
  }
}

static void status_refresh(void) {
  if (!g_repo[0]) {
    return;
  }
  if (g_st_loading) {
    g_st_again = 1;
    return;
  }
  const char *args[] = {"status", "--porcelain=v2", "--branch", "-z", NULL};
  g_st_job.on_done = st_done;
  if (ctui_wm_git_start(&g_st_job, g_repo, args) != 0) {
    snprintf(g_st_err, sizeof g_st_err, "%s", g_st_job.err);
    return;
  }
  g_st_loading = 1;
}

static void diff_done(CTUI_WM_GIT_JOB *j) {
  g_dv_loading = 0;
  /* diff --no-index says 1 for "they differ" */
  if ((j->status != 0 && j->status != 1 && !j->cut)) {
    first_line(j->err, g_dv_err, sizeof g_dv_err);
    if (!g_dv_err[0]) {
      snprintf(g_dv_err, sizeof g_dv_err, "git diff failed");
    }
  } else {
    ctui_wm_git_view_patch(&g_dv, j->out.s ? j->out.s : "", j->out.len);
    g_dv.cut = j->cut;
  }
  ctui_wm_git_clear(j);
  if (g_dv_cur >= g_dv.line_count) {
    g_dv_cur = g_dv.line_count ? g_dv.line_count - 1 : 0;
  }
}

/* the selected path's diff; keep: the same path again (after a stage or a
 * change on disk), the cursor stays where it was */
static void diff_load(int keep) {
  ctui_wm_git_kill(&g_dv_job);
  ctui_wm_git_clear(&g_dv_job);
  g_dv_err[0] = '\0';
  g_dv_loading = 0;
  const CTUI_WM_GIT_ENTRY *e = st_entry(g_st_sel);
  int sec = e ? g_srows[g_st_sel].sec : -1;
  if (!keep || !e || sec != g_dv_sec || strcmp(e->path, g_dv_path)) {
    g_dv_cur = g_dv_top = g_dv_hscroll = 0;
  }
  ctui_wm_git_view_free(&g_dv);
  g_dv_path[0] = '\0';
  if (!e) {
    return;
  }
  snprintf(g_dv_path, sizeof g_dv_path, "%s", e->path);
  g_dv_sec = sec;
  size_t pl = strlen(e->path);
  if (sec == SEC_UNTRACKED && pl && e->path[pl - 1] == '/') {
    snprintf(g_dv_err, sizeof g_dv_err,
             "An untracked directory: space stages what's in it.");
    return;
  }
  /* the plain a/ b/ prefixes and no drivers whatever the user's config
   * says: git apply reads the hunks back */
  const char *args[20];
  int n = 0;
  args[n++] = "--literal-pathspecs";
  args[n++] = "diff";
  args[n++] = "--no-ext-diff";
  args[n++] = "--no-textconv";
  args[n++] = "--no-relative";
  args[n++] = "--src-prefix=a/";
  args[n++] = "--dst-prefix=b/";
  if (sec == SEC_UNTRACKED) {
    args[n++] = "--no-index";
    args[n++] = "--";
    args[n++] = "/dev/null";
    args[n++] = e->path;
  } else {
    if (sec == SEC_STAGED) {
      args[n++] = "--cached";
      args[n++] = "-M";
    }
    args[n++] = "--";
    args[n++] = e->path;
    if (sec == SEC_STAGED && e->orig) {
      args[n++] = e->orig;
    }
  }
  args[n] = NULL;
  g_dv_job.on_done = diff_done;
  g_dv_job.out_max = SHOW_MAX;
  if (ctui_wm_git_start(&g_dv_job, g_repo, args) != 0) {
    snprintf(g_dv_err, sizeof g_dv_err, "%s", g_dv_job.err);
    return;
  }
  g_dv_loading = 1;
}

static void status_clear(void) {
  ctui_wm_git_kill(&g_st_job);
  ctui_wm_git_clear(&g_st_job);
  ctui_wm_git_kill(&g_dv_job);
  ctui_wm_git_clear(&g_dv_job);
  ctui_wm_git_entries_free(g_ents, g_ent_count);
  g_ents = NULL;
  g_ent_count = 0;
  free(g_srows);
  g_srows = NULL;
  g_srow_count = g_st_sel = g_st_scroll = 0;
  g_st_loaded = g_st_loading = g_st_again = g_st_focus = 0;
  g_st_err[0] = '\0';
  g_st_sum = (CTUI_WM_GIT_SUMMARY){0};
  ctui_wm_git_view_free(&g_dv);
  g_dv_path[0] = g_dv_err[0] = '\0';
  g_dv_loading = 0;
}

static void force_ask(const char *branch);
static void branches_refresh(void);

static void op_done(CTUI_WM_GIT_JOB *j) {
  g_op_running = 0;
  if (g_op_patch[0]) {
    unlink(g_op_patch);
    g_op_patch[0] = '\0';
  }
  if (j->status != 0 && g_op_force[0] && strstr(j->err, "not fully merged")) {
    force_ask(g_op_force);
  } else if (j->status != 0) {
    char why[400];
    /* git's "error: " is said by the status line's colour already */
    const char *e = j->err[0] ? j->err : j->out.s ? j->out.s : "";
    first_line(!strncmp(e, "error: ", 7) ? e + 7 : e, why, sizeof why);
    status(1, "%s failed: %s", g_op_what, why[0] ? why : "git said no");
  } else {
    status(0, "%s", g_op_what);
  }
  if (g_op_moves) {
    g_log_stale = 1;
  }
  g_op_force[0] = '\0';
  ctui_wm_git_clear(j);
  if (g_st_loaded || g_page == PAGE_STATUS) {
    status_refresh();
  }
  if (g_br_loaded || g_page == PAGE_BRANCHES) {
    branches_refresh();
  }
  if (g_log_stale && g_page == PAGE_LOG && !cv_shown()) {
    log_reload();
  }
}

/* patch (if any) into a file of its own, for git apply: its path, or NULL */
static const char *patch_file(const CTUI_WM_BUF *patch) {
  const char *dir = getenv("XDG_RUNTIME_DIR");
  snprintf(g_op_patch, sizeof g_op_patch, "%s/ctui-git-XXXXXX",
           dir && *dir ? dir : "/tmp");
  int fd = mkstemp(g_op_patch);
  if (fd < 0) {
    g_op_patch[0] = '\0';
    return NULL;
  }
  size_t at = 0;
  while (at < patch->len) {
    ssize_t w = write(fd, patch->s + at, patch->len - at);
    if (w <= 0) {
      close(fd);
      unlink(g_op_patch);
      g_op_patch[0] = '\0';
      return NULL;
    }
    at += (size_t)w;
  }
  close(fd);
  return g_op_patch;
}

/* runs git args (a "@PATCH" among them: patch's file) as the one change
 * going on; what says what it did */
static void op_start(const char *what, const char *const *args,
                     const CTUI_WM_BUF *patch, int moves) {
  if (g_op_running) {
    status(1, "busy: %s", g_op_what);
    return;
  }
  const char *argv[24];
  int n = 0;
  for (int i = 0; args[i] && n < 23; i++) {
    if (!strcmp(args[i], "@PATCH")) {
      const char *f = patch ? patch_file(patch) : NULL;
      if (!f) {
        status(1, "%s: can't write the patch", what);
        return;
      }
      argv[n++] = f;
    } else {
      argv[n++] = args[i];
    }
  }
  argv[n] = NULL;
  snprintf(g_op_what, sizeof g_op_what, "%s", what);
  g_op_moves = moves;
  g_op_job.on_done = op_done;
  if (ctui_wm_git_start(&g_op_job, g_repo, argv) != 0) {
    status(1, "%s: %s", what, g_op_job.err);
    if (g_op_patch[0]) {
      unlink(g_op_patch);
      g_op_patch[0] = '\0';
    }
    return;
  }
  g_op_running = 1;
}

/* space on the list: the file into the index or out of it */
static void st_toggle_file(void) {
  const CTUI_WM_GIT_ENTRY *e = st_entry(g_st_sel);
  if (!e) {
    return;
  }
  int sec = g_srows[g_st_sel].sec;
  if (sec == SEC_STAGED) {
    const char *args[] = {"--literal-pathspecs", "reset", "-q", "--",
                          e->path, e->orig, NULL};
    op_start("unstaged", args, NULL, 0);
  } else {
    const char *args[] = {"--literal-pathspecs", "add", "--", e->path, NULL};
    op_start(sec == SEC_CONFLICT ? "marked resolved" : "staged", args, NULL,
             0);
  }
}

/* space on the diff: the cursor's hunk into the index or out of it */
static void st_toggle_hunk(void) {
  if (g_dv_loading || !g_dv_path[0]) {
    return;
  }
  if (g_dv_sec == SEC_UNTRACKED || g_dv_sec == SEC_CONFLICT) {
    st_toggle_file();
    return;
  }
  CTUI_WM_BUF patch = {0};
  if (ctui_wm_git_hunk_patch(&g_dv, g_dv_cur, &patch) != 0) {
    status(1, "not in a hunk: move to one ([ ] go hunk to hunk)");
    return;
  }
  if (g_dv_sec == SEC_STAGED) {
    const char *args[] = {"apply", "--cached", "-R", "--whitespace=nowarn",
                          "@PATCH", NULL};
    op_start("hunk unstaged", args, &patch, 0);
  } else {
    const char *args[] = {"apply", "--cached", "--whitespace=nowarn",
                          "@PATCH", NULL};
    op_start("hunk staged", args, &patch, 0);
  }
  free(patch.s);
}

/* asks text; yes runs g_confirm_args (set by the caller) as what */
static void confirm_ask(const char *title, const char *yes, const char *what,
                        int moves, const char *text) {
  snprintf(g_confirm_text, sizeof g_confirm_text, "%s", text);
  snprintf(g_confirm_what, sizeof g_confirm_what, "%s", what);
  g_confirm_moves = moves;
  g_dlg_kind = DLG_CONFIRM;
  g_dlg.title = title;
  g_dlg.text = g_confirm_text;
  g_dlg.buttons[0] = yes;
  g_dlg.buttons[1] = "Cancel";
  g_dlg.button_count = 2;
  g_dlg.width = 60;
  g_dlg.entry = NULL;
  g_dlg.focus = 1;
  g_dlg.open = 1;
}

/* d: the worktree's change thrown away (asked first): the file's on the
 * list, the cursor's hunk on the diff; an untracked file deleted */
static void st_discard(int hunk) {
  const CTUI_WM_GIT_ENTRY *e = st_entry(g_st_sel);
  if (!e) {
    return;
  }
  int sec = g_srows[g_st_sel].sec;
  if (sec == SEC_STAGED || sec == SEC_CONFLICT) {
    status(1, "only what isn't staged is discarded: unstage it first");
    return;
  }
  char q[4300];
  free(g_confirm_patch.s);
  g_confirm_patch = (CTUI_WM_BUF){0};
  snprintf(g_confirm_arg, sizeof g_confirm_arg, "%s", e->path);
  int n = 0;
  if (sec == SEC_UNTRACKED) {
    g_confirm_args[n++] = "--literal-pathspecs";
    g_confirm_args[n++] = "clean";
    g_confirm_args[n++] = "-f";
    g_confirm_args[n++] = "-d";
    g_confirm_args[n++] = "-q";
    g_confirm_args[n++] = "--";
    g_confirm_args[n++] = g_confirm_arg;
    snprintf(q, sizeof q, "Delete the untracked %s? It isn't in git: it "
             "can't be got back.", e->path);
  } else if (hunk && g_dv_sec == SEC_UNSTAGED && !g_dv_loading) {
    if (ctui_wm_git_hunk_patch(&g_dv, g_dv_cur, &g_confirm_patch) != 0) {
      status(1, "not in a hunk: move to one ([ ] go hunk to hunk)");
      return;
    }
    g_confirm_args[n++] = "apply";
    g_confirm_args[n++] = "-R";
    g_confirm_args[n++] = "--whitespace=nowarn";
    g_confirm_args[n++] = "@PATCH";
    snprintf(q, sizeof q, "Throw away this hunk of %s? What isn't staged "
             "can't be got back.", e->path);
  } else {
    g_confirm_args[n++] = "--literal-pathspecs";
    g_confirm_args[n++] = "restore";
    g_confirm_args[n++] = "--worktree";
    g_confirm_args[n++] = "--";
    g_confirm_args[n++] = g_confirm_arg;
    snprintf(q, sizeof q, "Throw away the changes to %s that aren't staged? "
             "They can't be got back.", e->path);
  }
  g_confirm_args[n] = NULL;
  confirm_ask("Discard", "Discard", "discarded", 0, q);
}

static void commit_ask(void) {
  g_dlg_kind = DLG_COMMIT;
  g_dlg.title = "Commit";
  g_dlg.text = g_st_sum.staged
                   ? "A one-line message (C: git commit with your editor "
                     "instead). Amend with it empty keeps the last message."
                   : "Nothing is staged: only Amend (the last commit's "
                     "message, or this one).";
  g_dlg.buttons[0] = "Commit";
  g_dlg.buttons[1] = "Amend";
  g_dlg.buttons[2] = "Cancel";
  g_dlg.button_count = 3;
  g_dlg.width = 64;
  g_dlg.entry = &g_msg_entry;
  g_dlg.focus = 0;
  g_dlg.open = 1;
}

static void commit_run(int amend) {
  const char *msg = g_msg_text;
  while (*msg == ' ') {
    msg++;
  }
  if (!amend && !*msg) {
    status(1, "a commit needs a message");
    return;
  }
  if (!amend && !g_st_sum.staged) {
    status(1, "nothing staged to commit");
    return;
  }
  const char *args[6];
  int n = 0;
  args[n++] = "commit";
  if (amend) {
    args[n++] = "--amend";
  }
  if (*msg) {
    args[n++] = "-m";
    args[n++] = msg;
  } else {
    args[n++] = "--no-edit";
  }
  args[n] = NULL;
  op_start(amend ? "amended" : "committed", args, NULL, 1);
  g_msg_text[0] = '\0';
  ctui_entry_set(&g_msg_entry, "");
}

/* C / A: git commit [--amend] here, with the user's editor and hooks; a
 * failure waits for Enter so its words can be read */
static void commit_here(int amend) {
  char *argv[] = {"sh", "-c",
                  "git commit \"$@\" || { st=$?; printf '\\n(git commit: "
                  "%d, Enter goes back) ' \"$st\"; read x; exit \"$st\"; }",
                  "sh", amend ? "--amend" : NULL, NULL};
  int rc = ctui_wm_appshell_run_here(g_repo, argv);
  if (rc == 0) {
    status(0, amend ? "amended" : "committed");
    g_log_stale = 1;
  }
  status_refresh();
}

/* --- the branches, tags and stashes --- */

static const CTUI_WM_GIT_REF *br_ref(int row) {
  return row >= 0 && row < g_brow_count && g_brows[row].entry >= 0
             ? &g_refs[g_brows[row].entry]
             : NULL;
}

static int br_near(int row, int dir) {
  if (!g_brow_count) {
    return 0;
  }
  row = row < 0 ? 0 : row >= g_brow_count ? g_brow_count - 1 : row;
  for (int d = dir;; d = -d) {
    for (int r = row; r >= 0 && r < g_brow_count; r += d) {
      if (g_brows[r].entry >= 0) {
        return r;
      }
    }
    if (d != dir) {
      return row;
    }
  }
}

static void br_rows_build(void) {
  free(g_brows);
  g_brows = calloc(g_ref_count + CTUI_WM_GIT_R_KINDS, sizeof *g_brows);
  g_brow_count = 0;
  for (int k = 0; g_brows && k < CTUI_WM_GIT_R_KINDS; k++) {
    int title = g_brow_count;
    for (int i = 0; i < g_ref_count; i++) {
      if (g_refs[i].kind != k) {
        continue;
      }
      if (g_brow_count == title) {
        g_brows[g_brow_count++] = (SROW){k, -1};
      }
      g_brows[g_brow_count++] = (SROW){k, i};
    }
  }
}

static void br_done(CTUI_WM_GIT_JOB *j) {
  if (j->status != 0 && j == &g_br_job) {
    first_line(j->err, g_br_err, sizeof g_br_err);
  }
  if (--g_br_pending > 0) {
    return; /* the other one's still reading */
  }
  const CTUI_WM_GIT_REF *old = br_ref(g_br_sel);
  char name[512] = "";
  int kind = old ? old->kind : -1;
  if (old) {
    snprintf(name, sizeof name, "%s", old->name);
  }
  ctui_wm_git_refs_free(g_refs, g_ref_count);
  g_refs = NULL;
  g_ref_count = 0;
  if (!g_br_err[0]) {
    ctui_wm_git_refs_parse(g_br_job.out.s ? g_br_job.out.s : "",
                           g_br_job.out.len, 0, &g_refs, &g_ref_count);
    /* no stashes: git stash list says nothing, or fails in a new repo */
    if (g_bs_job.status == 0) {
      ctui_wm_git_refs_parse(g_bs_job.out.s ? g_bs_job.out.s : "",
                             g_bs_job.out.len, 1, &g_refs, &g_ref_count);
    }
  }
  ctui_wm_git_clear(&g_br_job);
  ctui_wm_git_clear(&g_bs_job);
  br_rows_build();
  int at = -1, head = -1;
  for (int r = 0; r < g_brow_count; r++) {
    const CTUI_WM_GIT_REF *f = br_ref(r);
    if (f && f->kind == kind && !strcmp(f->name, name)) {
      at = r;
    }
    if (f && f->head) {
      head = r;
    }
  }
  /* the first read starts on the branch HEAD is on */
  g_br_sel = br_near(at >= 0 ? at : !g_br_loaded && head >= 0 ? head
                                                              : g_br_sel,
                     1);
  g_br_loaded = 1;
  if (g_br_again) {
    g_br_again = 0;
    branches_refresh();
  }
}

static void branches_refresh(void) {
  if (!g_repo[0]) {
    return;
  }
  if (g_br_pending) {
    g_br_again = 1;
    return;
  }
  g_br_err[0] = '\0';
  const char *refs[] = {"for-each-ref", CTUI_WM_GIT_REFS_FORMAT,
                        "--sort=-creatordate", "refs/heads", "refs/remotes",
                        "refs/tags", NULL};
  const char *stash[] = {"stash", "list", CTUI_WM_GIT_STASH_FORMAT, NULL};
  g_br_job.on_done = g_bs_job.on_done = br_done;
  if (ctui_wm_git_start(&g_br_job, g_repo, refs) != 0) {
    snprintf(g_br_err, sizeof g_br_err, "%s", g_br_job.err);
    return;
  }
  g_br_pending = 1;
  if (ctui_wm_git_start(&g_bs_job, g_repo, stash) == 0) {
    g_br_pending++;
  } else {
    g_bs_job.status = -1;
  }
}

static void branches_clear(void) {
  ctui_wm_git_kill(&g_br_job);
  ctui_wm_git_clear(&g_br_job);
  ctui_wm_git_kill(&g_bs_job);
  ctui_wm_git_clear(&g_bs_job);
  ctui_wm_git_refs_free(g_refs, g_ref_count);
  g_refs = NULL;
  g_ref_count = 0;
  free(g_brows);
  g_brows = NULL;
  g_brow_count = g_br_sel = g_br_scroll = 0;
  g_br_loaded = g_br_pending = g_br_again = 0;
  g_br_err[0] = '\0';
}

/* the local branch named name, if there is one */
static const CTUI_WM_GIT_REF *br_local(const char *name) {
  for (int i = 0; i < g_ref_count; i++) {
    if (g_refs[i].kind == CTUI_WM_GIT_R_LOCAL &&
        !strcmp(g_refs[i].name, name)) {
      return &g_refs[i];
    }
  }
  return NULL;
}

/* Enter: onto the branch; a remote one through a local branch following
 * it (made when there's none); a tag detached; a stash shown */
static void br_switch(void) {
  const CTUI_WM_GIT_REF *r = br_ref(g_br_sel);
  if (!r) {
    return;
  }
  if (r->kind == CTUI_WM_GIT_R_STASH) {
    commit_open(r->name);
    return;
  }
  if (r->head) {
    status(0, "already on %s", r->name);
    return;
  }
  char what[128];
  snprintf(what, sizeof what, "on %.100s", r->name);
  if (r->kind == CTUI_WM_GIT_R_LOCAL) {
    const char *args[] = {"switch", "--no-guess", "--", r->name, NULL};
    op_start(what, args, NULL, 1);
  } else if (r->kind == CTUI_WM_GIT_R_TAG) {
    const char *args[] = {"switch", "--detach", r->full, NULL};
    snprintf(what, sizeof what, "on %.100s (detached)", r->name);
    op_start(what, args, NULL, 1);
  } else {
    const char *slash = strchr(r->name, '/');
    const char *local = slash ? slash + 1 : r->name;
    snprintf(what, sizeof what, "on %.100s", local);
    if (br_local(local)) {
      const char *args[] = {"switch", "--no-guess", "--", local, NULL};
      op_start(what, args, NULL, 1);
    } else {
      const char *args[] = {"switch", "-c", local, "--track", r->name, NULL};
      op_start(what, args, NULL, 1);
    }
  }
}

static void name_ask(int kind, const char *title, const char *text,
                     const char *fill, const char *placeholder) {
  g_dlg_kind = kind;
  ctui_entry_set(&g_name_entry, fill ? fill : "");
  g_name_entry.placeholder = placeholder;
  g_dlg.title = title;
  g_dlg.text = text;
  g_dlg.buttons[0] = kind == DLG_BRANCH  ? "Create and switch"
                     : kind == DLG_STASH ? "Stash"
                     : kind == DLG_TAG   ? "Tag"
                                         : "Rename";
  g_dlg.buttons[1] = kind == DLG_BRANCH  ? "Create"
                     : kind == DLG_STASH ? "With untracked"
                                         : "Cancel";
  g_dlg.buttons[2] = "Cancel";
  g_dlg.button_count = kind == DLG_BRANCH || kind == DLG_STASH ? 3 : 2;
  g_dlg.width = 64;
  g_dlg.entry = &g_name_entry;
  g_dlg.focus = 0;
  g_dlg.open = 1;
}

/* a picked button of a name dialog (0, or 1 where it has a second one) */
static void name_done(int pick) {
  const char *name = g_name_text;
  while (*name == ' ') {
    name++;
  }
  if (g_dlg_kind == DLG_STASH) {
    const char *args[8];
    int n = 0;
    args[n++] = "stash";
    args[n++] = "push";
    if (pick == 1) {
      args[n++] = "--include-untracked";
    }
    if (*name) {
      args[n++] = "-m";
      args[n++] = name;
    }
    args[n] = NULL;
    op_start("stashed", args, NULL, 0);
    return;
  }
  if (g_dlg_kind == DLG_RENAME && pick != 0) {
    return;
  }
  if (g_dlg_kind == DLG_TAG && pick != 0) {
    return;
  }
  if (!*name) {
    status(1, "a name, please");
    return;
  }
  char what[160];
  if (g_dlg_kind == DLG_BRANCH) {
    snprintf(what, sizeof what, "%s %.100s", pick == 0 ? "on new" : "made",
             name);
    const char *sw[] = {"switch", "-c", name, g_name_at, NULL};
    const char *br[] = {"branch", "--", name, g_name_at, NULL};
    op_start(what, pick == 0 ? sw : br, NULL, 1);
  } else if (g_dlg_kind == DLG_TAG) {
    snprintf(what, sizeof what, "tagged %.100s", name);
    const char *args[] = {"tag", "--", name, g_name_at, NULL};
    op_start(what, args, NULL, 1);
  } else if (g_dlg_kind == DLG_RENAME) {
    snprintf(what, sizeof what, "renamed to %.100s", name);
    const char *args[] = {"branch", "-m", "--", g_name_at, name, NULL};
    op_start(what, args, NULL, 1);
  }
}

/* where n and t start: the selected ref (a stash: HEAD) */
static void br_at(void) {
  const CTUI_WM_GIT_REF *r = br_ref(g_br_sel);
  snprintf(g_name_at, sizeof g_name_at, "%s",
           r && r->kind != CTUI_WM_GIT_R_STASH ? r->full : "HEAD");
}

static void force_ask(const char *branch) {
  int n = 0;
  snprintf(g_confirm_arg, sizeof g_confirm_arg, "%s", branch);
  g_confirm_args[n++] = "branch";
  g_confirm_args[n++] = "-D";
  g_confirm_args[n++] = "--";
  g_confirm_args[n++] = g_confirm_arg;
  g_confirm_args[n] = NULL;
  char q[700];
  snprintf(q, sizeof q, "%.500s isn't merged into HEAD or its upstream: "
           "its commits may then only be in the reflog. Delete it anyway?",
           branch);
  confirm_ask("Delete", "Delete", "deleted", 1, q);
}

/* d: the branch, tag or stash, asked first; remote branches are the
 * remote's (local-only: nothing is pushed) */
static void br_delete(void) {
  const CTUI_WM_GIT_REF *r = br_ref(g_br_sel);
  if (!r) {
    return;
  }
  if (r->kind == CTUI_WM_GIT_R_REMOTE) {
    status(1, "a remote branch: only the remote deletes it (git push)");
    return;
  }
  if (r->head) {
    status(1, "HEAD is on %s: switch to another branch first", r->name);
    return;
  }
  char q[700];
  int n = 0;
  snprintf(g_confirm_arg, sizeof g_confirm_arg, "%s", r->name);
  free(g_confirm_patch.s);
  g_confirm_patch = (CTUI_WM_BUF){0};
  if (r->kind == CTUI_WM_GIT_R_LOCAL) {
    g_confirm_args[n++] = "branch";
    g_confirm_args[n++] = "-d";
    g_confirm_args[n++] = "--";
    snprintf(q, sizeof q, "Delete the branch %.500s?", r->name);
  } else if (r->kind == CTUI_WM_GIT_R_TAG) {
    g_confirm_args[n++] = "tag";
    g_confirm_args[n++] = "-d";
    g_confirm_args[n++] = "--";
    snprintf(q, sizeof q, "Delete the tag %.500s?", r->name);
  } else {
    g_confirm_args[n++] = "stash";
    g_confirm_args[n++] = "drop";
    snprintf(q, sizeof q, "Drop %.100s (%.400s)? Its changes are then gone.",
             r->name, r->subject);
  }
  g_confirm_args[n++] = g_confirm_arg;
  g_confirm_args[n] = NULL;
  confirm_ask(r->kind == CTUI_WM_GIT_R_STASH ? "Drop" : "Delete",
              r->kind == CTUI_WM_GIT_R_STASH ? "Drop" : "Delete",
              r->kind == CTUI_WM_GIT_R_STASH ? "dropped" : "deleted", 1, q);
}

/* --- following .git --- */

static void watch_repo(void) {
  if (g_inotify < 0) {
    return;
  }
  for (int i = 0; i < WDS; i++) {
    if (g_wds[i] >= 0) {
      inotify_rm_watch(g_inotify, g_wds[i]);
      g_wds[i] = -1;
    }
  }
  CTUI_WM_BUF b = {0};
  const char *args[] = {"rev-parse", "--path-format=absolute", "--git-dir",
                        "--git-common-dir", NULL};
  if (ctui_wm_git_run(g_repo, args, &b) == 0 && b.s) {
    char *common = strchr(b.s, '\n');
    if (common) {
      *common++ = '\0';
      common[strcspn(common, "\n")] = '\0';
      char dir[4200];
      /* the index, HEAD and the refs are replaced by a rename (from their
       * .lock); the reflogs appended to */
      uint32_t ref_ev = IN_MOVED_TO | IN_DELETE | IN_CREATE;
      g_wds[WD_GIT] = inotify_add_watch(g_inotify, b.s,
                                        ref_ev | IN_CLOSE_WRITE);
      snprintf(dir, sizeof dir, "%s/logs", b.s);
      g_wds[WD_LOGS] = inotify_add_watch(g_inotify, dir,
                                         IN_CLOSE_WRITE | IN_MOVED_TO |
                                             IN_CREATE);
      if (strcmp(common, b.s)) {
        g_wds[WD_COMMON] = inotify_add_watch(g_inotify, common, ref_ev);
      }
      const char *sub[] = {"refs", "refs/heads", "refs/tags"};
      for (int i = 0; i < 3; i++) {
        snprintf(dir, sizeof dir, "%s/%s", common, sub[i]);
        g_wds[WD_REFS + i] = inotify_add_watch(g_inotify, dir, ref_ev);
      }
    }
  }
  free(b.s);
}

static int refresh_tick(CTUI_WIDGET *self, CTUI_EVENT *ev) {
  (void)self;
  (void)ev;
  ctui_timer_cancel(g_refresh);
  g_refresh = NULL;
  if (g_st_loaded) {
    status_refresh();
  }
  if (g_refs_moved) {
    g_refs_moved = 0;
    if (g_br_loaded) {
      branches_refresh();
    }
    if (g_page == PAGE_LOG && !cv_shown()) {
      log_reload();
    } else {
      g_log_stale = 1;
    }
  }
  return 1;
}

static int on_inotify(CTUI_WIDGET *self, CTUI_EVENT *ev) {
  (void)ev;
  char buf[4096] __attribute__((aligned(__alignof__(struct inotify_event))));
  ssize_t n;
  int any = 0;
  while ((n = read(g_inotify, buf, sizeof buf)) > 0) {
    for (char *p = buf; p < buf + n;) {
      const struct inotify_event *e = (const struct inotify_event *)p;
      p += sizeof *e + e->len;
      const char *name = e->len ? e->name : "";
      size_t nl = strlen(name);
      if (nl > 5 && !strcmp(name + nl - 5, ".lock")) {
        continue; /* a git at work: the rename after it counts */
      }
      int top = e->wd == g_wds[WD_GIT], common = e->wd == g_wds[WD_COMMON];
      if ((top && strcmp(name, "index") && strcmp(name, "HEAD") &&
           strcmp(name, "MERGE_HEAD") && strcmp(name, "packed-refs")) ||
          (common && strcmp(name, "packed-refs"))) {
        continue;
      }
      any = 1;
      g_refs_moved |= !top || !strcmp(name, "HEAD") ||
                      !strcmp(name, "packed-refs");
    }
  }
  if (any && !g_refresh) {
    g_refresh = ctui_timer_register(REFRESH_MS, self, refresh_tick);
  }
  return 0;
}

static int on_focus(CTUI_WIDGET *self, CTUI_EVENT *ev) {
  (void)self;
  const CTUI_FOCUS_EVENT_DATA *f = ev->event_data;
  /* back from an editor or a shell: files changed there aren't in .git */
  if (f->focused && g_page == PAGE_STATUS && g_repo[0]) {
    status_refresh();
  }
  return 0;
}

/* --- layout --- */

static void header_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  self->x = 0;
  self->y = 0;
  self->w = comp->cols;
  self->h = 1;
}

static void body_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  self->x = 1;
  self->y = 1;
  self->w = comp->cols - 2;
  self->h = comp->rows - 2;
}

static void full_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  self->x = 0;
  self->y = 0;
  self->w = comp->cols;
  self->h = comp->rows;
}

static void status_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  self->x = 0;
  self->y = comp->rows - 1;
  self->w = comp->cols;
  self->h = 1;
}

/* --- rendering --- */

static const unsigned char g_lane_fg[CTUI_WM_GIT_COLORS + 1] = {
    CTUI_COLOR_DEFAULT, CTUI_COLOR_BLUE, CTUI_COLOR_GREEN,  CTUI_COLOR_YELLOW,
    CTUI_COLOR_MAGENTA, CTUI_COLOR_CYAN, CTUI_COLOR_RED,
};

static uint32_t glyph_ch(int g) {
  switch (g) {
  case CTUI_WM_GIT_G_VERT:
    return 0x2502; /* │ */
  case CTUI_WM_GIT_G_COMMIT:
    return 0x25cf; /* ● */
  case CTUI_WM_GIT_G_UP_LEFT:
    return 0x256f; /* ╯ */
  case CTUI_WM_GIT_G_UP_RIGHT:
    return 0x2570; /* ╰ */
  case CTUI_WM_GIT_G_DOWN_LEFT:
    return 0x256e; /* ╮ */
  case CTUI_WM_GIT_G_DOWN_RIGHT:
    return 0x256d; /* ╭ */
  case CTUI_WM_GIT_G_TEE_LEFT:
    return 0x2524; /* ┤ */
  case CTUI_WM_GIT_G_TEE_RIGHT:
    return 0x251c; /* ├ */
  case CTUI_WM_GIT_G_CROSS:
    return 0x253c; /* ┼ */
  case CTUI_WM_GIT_G_HORIZ:
    return 0x2500; /* ─ */
  }
  return ' ';
}

static void header_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  const CTUI_STYLE *st = &g_sh.style;
  int x = 1;
  for (int p = 0; p < PAGES; p++) {
    char tab[32];
    snprintf(tab, sizeof tab, p == g_page ? "[%s]" : " %s ", g_page_names[p]);
    g_page_from[p] = self->x + x;
    ctui_widget_puts_cut(self, comp, 0, x, tab, self->w - x,
                         p == g_page ? st->title_fg : st->dim_fg, st->bg);
    x += ctui_utf8_width(tab);
    g_page_to[p] = self->x + x;
  }
  char title[1100] = "";
  if (cv_shown()) {
    snprintf(title, sizeof title, " \xe2\x80\xba %s \xe2\x80\xba %.10s",
             g_repo_name, g_cv.hash);
  } else if (g_page == PAGE_LOG && g_repo[0] && g_log_ref[0]) {
    snprintf(title, sizeof title, " \xe2\x80\xba %s \xe2\x80\xba %s",
             g_repo_name, g_log_ref_name);
  } else if (g_page != PAGE_REPOS && g_repo[0]) {
    snprintf(title, sizeof title, " \xe2\x80\xba %s", g_repo_name);
  }
  if (title[0] && x < self->w) {
    ctui_widget_puts_cut(self, comp, 0, x, title, self->w - x, st->title_fg,
                         st->bg);
    x += ctui_utf8_width(title);
  }
  char right[400];
  if (g_page == PAGE_REPOS) {
    int busy = 0;
    for (int i = 0; i < g_repo_count; i++) {
      busy += g_repos[i].state == 0 || g_repos[i].state == 1;
    }
    int subs = g_repo_count - g_top_count;
    char sub[48] = "";
    if (subs) {
      snprintf(sub, sizeof sub, " + %d submodule%s", subs,
               subs == 1 ? "" : "s");
    }
    snprintf(right, sizeof right, "%d repo%s%s%s", g_top_count,
             g_top_count == 1 ? "" : "s", sub,
             busy ? " \xc2\xb7 reading…" : "");
  } else if (g_page == PAGE_STATUS) {
    const CTUI_WM_GIT_SUMMARY *u = &g_st_sum;
    char sync[48] = "";
    if (u->ahead || u->behind) {
      snprintf(sync, sizeof sync, " \xe2\x86\x91%d \xe2\x86\x93%d", u->ahead,
               u->behind);
    }
    snprintf(right, sizeof right, "%s%s%s \xc2\xb7 %d staged, %d not, %d new%s",
             g_op_running ? "working… " : "", u->branch, sync, u->staged,
             u->unstaged, u->untracked,
             u->conflicts ? " \xc2\xb7 conflicts" : "");
    if (!g_st_loaded) {
      snprintf(right, sizeof right, "reading…");
    }
  } else if (g_page == PAGE_BRANCHES) {
    int n[CTUI_WM_GIT_R_KINDS] = {0};
    for (int i = 0; i < g_ref_count; i++) {
      n[g_refs[i].kind]++;
    }
    snprintf(right, sizeof right, "%s%d branch%s, %d tag%s, %d stash%s",
             g_op_running ? "working… " : "", n[0], n[0] == 1 ? "" : "es",
             n[2], n[2] == 1 ? "" : "s", n[3], n[3] == 1 ? "" : "es");
    if (!g_br_loaded) {
      snprintf(right, sizeof right, "reading…");
    }
  } else if (cv_shown()) {
    snprintf(right, sizeof right, "%d file%s", g_cv.file_count,
             g_cv.file_count == 1 ? "" : "s");
  } else {
    snprintf(right, sizeof right, "%s%s%s%d%s commit%s",
             g_filter[0] ? "filter: " : "", g_filter,
             g_filter[0] ? " \xc2\xb7 " : g_log_all ? "all \xc2\xb7 " : "",
             g_row_count, g_log_running ? "+" : "",
             g_row_count == 1 ? "" : "s");
  }
  int rw = ctui_utf8_width(right);
  if (self->w > rw + x + 2) {
    ctui_widget_puts(self, comp, 0, self->w - rw - 1, right, st->dim_fg,
                     st->bg);
  }
}

static const char *repo_cell(void *ctx, int row, int col, char *scratch,
                             size_t cap) {
  (void)ctx;
  const REPO *r = &g_repos[g_vis[row]];
  switch (col) {
  case 0:
    /* the tree: two columns a level, ▸/▾ where there are submodules */
    snprintf(scratch, cap, "%*s%s%s", 2 * r->level, "",
             !r->kids ? "  " : r->open ? "\xe2\x96\xbe " : "\xe2\x96\xb8 ",
             r->name + r->leaf);
    return scratch;
  case 1:
    return r->state == 2 ? r->sum.branch : "";
  case 2:
    if (r->state == -1) {
      return r->err;
    }
    if (r->state != 2) {
      return "…";
    }
    if (r->sum.conflicts) {
      snprintf(scratch, cap, "%d conflict%s", r->sum.conflicts,
               r->sum.conflicts == 1 ? "" : "s");
      return scratch;
    }
    if (!r->sum.staged && !r->sum.unstaged && !r->sum.untracked) {
      return "clean";
    }
    scratch[0] = '\0';
    if (r->sum.staged) {
      snprintf(scratch, cap, "+%d ", r->sum.staged);
    }
    if (r->sum.unstaged) {
      size_t l = strlen(scratch);
      snprintf(scratch + l, cap - l, "~%d ", r->sum.unstaged);
    }
    if (r->sum.untracked) {
      size_t l = strlen(scratch);
      snprintf(scratch + l, cap - l, "?%d", r->sum.untracked);
    }
    return scratch;
  case 3:
    if (r->state != 2 || !r->sum.upstream) {
      return r->state == 2 ? "-" : "";
    }
    if (!r->sum.ahead && !r->sum.behind) {
      return "=";
    }
    scratch[0] = '\0';
    if (r->sum.ahead) {
      snprintf(scratch, cap, "\xe2\x86\x91%d ", r->sum.ahead);
    }
    if (r->sum.behind) {
      size_t l = strlen(scratch);
      snprintf(scratch + l, cap - l, "\xe2\x86\x93%d", r->sum.behind);
    }
    return scratch;
  case 4:
    if (r->state != 2 || !r->last) {
      return "";
    }
    ctui_wm_git_age(r->last, time(NULL), scratch, cap);
    return scratch;
  }
  return "";
}

static unsigned char repo_fg(void *ctx, int row) {
  (void)ctx;
  const REPO *r = &g_repos[g_vis[row]];
  if (r->state == -1 || r->sum.conflicts) {
    return CTUI_COLOR_RED;
  }
  if (r->state == 2 && (r->sum.staged || r->sum.unstaged)) {
    return CTUI_COLOR_YELLOW;
  }
  return 0;
}

static void when_short(long long t, char *out, size_t cap) {
  time_t tt = (time_t)t, now = time(NULL);
  struct tm tm, tn;
  localtime_r(&tt, &tm);
  localtime_r(&now, &tn);
  const char *fmt = tm.tm_year == tn.tm_year && tm.tm_yday == tn.tm_yday
                        ? "%H:%M"
                    : tm.tm_year == tn.tm_year ? "%b %d"
                                               : "%Y-%m-%d";
  if (!strftime(out, cap, fmt, &tm)) {
    snprintf(out, cap, "?");
  }
}

static int ref_fg(int kind) {
  switch (kind) {
  case CTUI_WM_GIT_REF_HEAD:
  case CTUI_WM_GIT_REF_CURRENT:
    return CTUI_COLOR_CYAN;
  case CTUI_WM_GIT_REF_BRANCH:
    return CTUI_COLOR_GREEN;
  case CTUI_WM_GIT_REF_REMOTE:
    return CTUI_COLOR_RED;
  case CTUI_WM_GIT_REF_TAG:
    return CTUI_COLOR_YELLOW;
  }
  return CTUI_COLOR_MAGENTA;
}

static void log_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  const CTUI_STYLE *st = &g_sh.style;
  if (!g_repo[0]) {
    ctui_widget_puts_cut(self, comp, 1, 0,
                         "No repo open: pick one on the Repos page (Tab).",
                         self->w, st->dim_fg, st->bg);
    return;
  }
  if (g_log_err[0]) {
    ctui_widget_puts_cut(self, comp, 1, 0, g_log_err, self->w, st->error_fg,
                         st->bg);
    return;
  }
  if (!g_row_count) {
    ctui_widget_puts_cut(self, comp, 1, 0,
                         g_log_running ? "reading…" : "no commits",
                         self->w, st->dim_fg, st->bg);
    return;
  }
  CTUI_TABLE *t = &g_log_table;
  t->page = self->h;
  t->count = g_row_count;
  ctui_table_select(t, t->selected);
  int lanes = 0;
  for (int r = 0; r < self->h && t->scroll + r < g_row_count; r++) {
    int n = g_rows[t->scroll + r].ncells;
    lanes = n > lanes ? n : lanes;
  }
  lanes = lanes > MAX_LANES ? MAX_LANES : lanes;
  int gw = lanes * 2;
  int date_w = 10, author_w = self->w >= 90 ? 16 : 0;
  int right_w = date_w + 1 + (author_w ? author_w + 1 : 0);
  for (int r = 0; r < self->h && t->scroll + r < g_row_count; r++) {
    const ROW *row = &g_rows[t->scroll + r];
    int sel = t->scroll + r == t->selected;
    unsigned char bg = sel ? st->sel_bg : st->bg;
    unsigned char fg = sel ? st->sel_fg : st->fg;
    if (sel) {
      for (int c = 0; c < self->w; c++) {
        ctui_widget_putc(self, comp, r, c, ' ', fg, bg);
      }
    }
    int x = 0;
    int is_head = 0;
    const char *rp = row->c.refs;
    char name[256];
    int kind;
    while ((kind = ctui_wm_git_ref_next(&rp, name, sizeof name))) {
      is_head |= kind == CTUI_WM_GIT_REF_HEAD ||
                 kind == CTUI_WM_GIT_REF_CURRENT;
    }
    if (!row->ncells) {
      ctui_widget_putc(self, comp, r, 0, is_head ? 0x25c9 : 0x25cf, fg, bg);
      x = 2;
    }
    for (int i = 0; i < row->ncells && i < lanes && x + 1 < self->w; i++) {
      const CTUI_WM_GIT_GCELL *c = &row->cells[i];
      uint32_t ch = glyph_ch(c->glyph);
      if (c->glyph == CTUI_WM_GIT_G_COMMIT && is_head) {
        ch = 0x25c9; /* ◉ */
      }
      ctui_widget_putc(self, comp, r, x, ch,
                       c->glyph == CTUI_WM_GIT_G_COMMIT && sel
                           ? fg
                           : g_lane_fg[c->color],
                       bg);
      if (c->fill) {
        ctui_widget_putc(self, comp, r, x + 1, 0x2500,
                         g_lane_fg[c->fill_color], bg);
      }
      x += 2;
    }
    x = (row->ncells ? gw : 2) + 1;
    int text_end = self->w - right_w;
    rp = row->c.refs;
    while ((kind = ctui_wm_git_ref_next(&rp, name, sizeof name)) &&
           x < text_end - 4) {
      char chip[300];
      snprintf(chip, sizeof chip, kind == CTUI_WM_GIT_REF_TAG ? "<%s>" : "[%s]",
               name);
      x += ctui_widget_puts_cut(self, comp, r, x, chip, text_end - x,
                                ref_fg(kind), bg);
      x++;
    }
    if (x < text_end) {
      ctui_widget_puts_cut(self, comp, r, x, row->c.subject, text_end - x, fg,
                           bg);
    }
    unsigned char dim = sel ? st->sel_fg : st->dim_fg;
    int rx = self->w - right_w + 1;
    if (author_w && rx > 0) {
      ctui_widget_puts_cut(self, comp, r, rx, row->c.author, author_w, dim,
                           bg);
      rx += author_w + 1;
    }
    char date[32];
    when_short(row->c.time, date, sizeof date);
    if (rx > 0) {
      ctui_widget_puts_cut(self, comp, r, rx, date, date_w, dim, bg);
    }
  }
}

/* where text_run() draws: w columns from column x0 of the widget */
typedef struct {
  int x0, w;
} AREA;

/* draws s (n bytes) at virtual column *vcol, the view shifted left by
 * skip columns: tabs to the next multiple of 8, control bytes as '?' */
static void text_run(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp, AREA a,
                     int row, const char *s, int n, int *vcol, int skip,
                     unsigned char fg, unsigned char bg) {
  const char *end = s + n;
  while (s < end) {
    uint32_t cp;
    int used = ctui_utf8_decode(s, &cp);
    if (used <= 0 || s + used > end) {
      used = 1;
      cp = '?';
    }
    s += used;
    int w;
    if (cp == '\t') {
      w = 8 - *vcol % 8;
      for (int k = 0; k < w; k++) {
        int x = *vcol + k - skip;
        if (x >= 0 && x < a.w) {
          ctui_widget_putc(self, comp, row, a.x0 + x, ' ', fg, bg);
        }
      }
      *vcol += w;
      continue;
    }
    if (cp < 0x20 || cp == 0x7f) {
      cp = '?';
    }
    w = ctui_utf8_cpwidth(cp);
    if (w <= 0) {
      continue;
    }
    int x = *vcol - skip;
    if (x >= 0 && x + w <= a.w) {
      ctui_widget_putc(self, comp, row, a.x0 + x, cp, fg, bg);
    }
    *vcol += w;
    if (*vcol - skip >= a.w) {
      return;
    }
  }
}

static unsigned char stat_fg(char s) {
  switch (s) {
  case 'A':
    return CTUI_COLOR_GREEN;
  case 'D':
    return CTUI_COLOR_RED;
  case 'R':
    return CTUI_COLOR_CYAN;
  case 'B':
    return CTUI_COLOR_MAGENTA;
  }
  return CTUI_COLOR_YELLOW;
}

/* line li of v at row r, shifted left by skip columns, on bg; stat0: the
 * first line of v's list of files (-1: none) */
static void view_line(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp, AREA a,
                      int r, const CTUI_WM_GIT_VIEW *v, int li, int stat0,
                      int skip, unsigned char bg) {
  const CTUI_STYLE *st = &g_sh.style;
  const CTUI_WM_GIT_LINE *l = &v->lines[li];
  const char *s = v->text.s + l->start;
  int vcol = 0;
  unsigned char fg = st->fg;
  switch (l->kind) {
  case CTUI_WM_GIT_L_TITLE:
    fg = li == 0 ? CTUI_COLOR_YELLOW : st->title_fg;
    break;
  case CTUI_WM_GIT_L_META:
  case CTUI_WM_GIT_L_NOTE:
    fg = st->dim_fg;
    break;
  case CTUI_WM_GIT_L_FILE:
    fg = !strncmp(s, "diff --git", 10) ? st->title_fg : st->dim_fg;
    break;
  case CTUI_WM_GIT_L_HUNK:
    fg = CTUI_COLOR_CYAN;
    break;
  case CTUI_WM_GIT_L_ADD:
    fg = CTUI_COLOR_GREEN;
    break;
  case CTUI_WM_GIT_L_DEL:
    fg = CTUI_COLOR_RED;
    break;
  case CTUI_WM_GIT_L_STAT: {
    int fi = stat0 >= 0 ? li - stat0 : -1;
    if (fi >= 0 && fi < v->file_count) {
      const CTUI_WM_GIT_FILE *f = &v->files[fi];
      /* " X path  +a -d": the letter, the path, the counts */
      text_run(self, comp, a, r, s, 2, &vcol, skip, fg, bg);
      text_run(self, comp, a, r, s + 2, 1, &vcol, skip, stat_fg(f->status), bg);
      const char *counts = strstr(s + 3, "  +");
      int pn = counts && counts < s + l->len ? (int)(counts - s) - 3
                                            : l->len - 3;
      text_run(self, comp, a, r, s + 3, pn, &vcol, skip, fg, bg);
      if (counts && counts < s + l->len) {
        const char *minus = strstr(counts, " -");
        int an = minus ? (int)(minus - counts) : l->len - (int)(counts - s);
        text_run(self, comp, a, r, counts, an, &vcol, skip, CTUI_COLOR_GREEN,
                 bg);
        if (minus) {
          text_run(self, comp, a, r, minus, l->len - (int)(minus - s), &vcol,
                   skip, CTUI_COLOR_RED, bg);
        }
      }
      return;
    }
    break;
  }
  }
  if (l->hl_from >= 0 && l->hl_to >= l->hl_from) {
    text_run(self, comp, a, r, s, l->hl_from, &vcol, skip, fg, bg);
    text_run(self, comp, a, r, s + l->hl_from, l->hl_to - l->hl_from, &vcol,
             skip, CTUI_COLOR_BLACK, fg);
    text_run(self, comp, a, r, s + l->hl_to, l->len - l->hl_to, &vcol, skip, fg,
             bg);
  } else {
    text_run(self, comp, a, r, s, l->len, &vcol, skip, fg, bg);
  }
}

static void commit_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  const CTUI_STYLE *st = &g_sh.style;
  g_cv_page = self->h;
  if (g_cv_err[0]) {
    ctui_widget_puts_cut(self, comp, 1, 0, g_cv_err, self->w, st->error_fg,
                         st->bg);
    return;
  }
  if (g_cv_loading) {
    ctui_widget_puts_cut(self, comp, 1, 0, "reading…", self->w, st->dim_fg,
                         st->bg);
    return;
  }
  cv_scroll(g_cv_top);
  for (int r = 0; r < self->h && g_cv_top + r < g_cv.line_count; r++) {
    view_line(self, comp, (AREA){0, self->w}, r, &g_cv, g_cv_top + r,
              g_cv_stat0, g_cv_hscroll, st->bg);
  }
}

static unsigned char letter_fg(char c) {
  switch (c) {
  case 'A':
    return CTUI_COLOR_GREEN;
  case 'D':
    return CTUI_COLOR_RED;
  case 'R':
  case 'C':
    return CTUI_COLOR_CYAN;
  case 'T':
    return CTUI_COLOR_MAGENTA;
  case 'U':
    return CTUI_COLOR_RED;
  case '?':
    return g_sh.style.dim_fg;
  }
  return CTUI_COLOR_YELLOW;
}

/* the list's width beside the diff */
static int st_list_w(int w) {
  int lw = w >= 120 ? 44 : w / 3;
  return lw < 20 ? (w < 20 ? w : 20) : lw;
}

static void st_list_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  const CTUI_STYLE *st = &g_sh.style;
  g_st_page = self->h;
  if (!g_srow_count) {
    ctui_widget_puts_cut(self, comp, 1, 1,
                         g_st_loading ? "reading…" : "Nothing to commit.",
                         self->w - 1, st->dim_fg, st->bg);
    return;
  }
  if (g_st_sel < g_st_scroll) {
    g_st_scroll = g_st_sel;
  } else if (g_st_sel >= g_st_scroll + self->h) {
    g_st_scroll = g_st_sel - self->h + 1;
  }
  if (g_st_sel > 0 && g_st_sel - 1 < g_st_scroll && g_st_scroll > 0 &&
      g_srows[g_st_sel - 1].entry < 0) {
    g_st_scroll--; /* its section's title stays in sight */
  }
  for (int r = 0; r < self->h && g_st_scroll + r < g_srow_count; r++) {
    int row = g_st_scroll + r;
    const SROW *sr = &g_srows[row];
    if (sr->entry < 0) {
      char t[64];
      int count = 0;
      for (int k = row + 1; k < g_srow_count && g_srows[k].entry >= 0; k++) {
        count++;
      }
      snprintf(t, sizeof t, "%s (%d)", g_sec_names[sr->sec], count);
      ctui_widget_puts_cut(self, comp, r, 0, t, self->w,
                           sr->sec == SEC_CONFLICT ? st->error_fg
                                                   : st->title_fg,
                           st->bg);
      continue;
    }
    const CTUI_WM_GIT_ENTRY *e = &g_ents[sr->entry];
    int sel = row == g_st_sel;
    unsigned char bg = sel ? (g_st_focus ? st->dim_fg : st->sel_bg) : st->bg;
    unsigned char fg = sel ? st->sel_fg : st->fg;
    if (sel) {
      for (int c = 0; c < self->w; c++) {
        ctui_widget_putc(self, comp, r, c, ' ', fg, bg);
      }
    }
    char letter = st_letter(e, sr->sec);
    ctui_widget_putc(self, comp, r, 1, (unsigned char)letter,
                     sel ? fg : letter_fg(letter), bg);
    char name[8300];
    if (sr->sec == SEC_STAGED && e->orig) {
      snprintf(name, sizeof name, "%s \xe2\x86\x92 %s", e->orig, e->path);
    } else {
      snprintf(name, sizeof name, "%s", e->path);
    }
    /* a long path shows its end: the file's name */
    int nw = ctui_utf8_width(name), room = self->w - 3;
    const char *show = name;
    while (nw > room && *show) {
      int used = ctui_utf8_decode(show, &(uint32_t){0});
      show += used > 0 ? used : 1;
      nw = ctui_utf8_width(show) + 1;
    }
    if (show != name) {
      ctui_widget_puts_cut(self, comp, r, 3, "…", 1, st->dim_fg, bg);
      ctui_widget_puts_cut(self, comp, r, 4, show, room - 1, fg, bg);
    } else {
      ctui_widget_puts_cut(self, comp, r, 3, name, room, fg, bg);
    }
  }
}

static void dv_scroll_to_cursor(void) {
  int page = g_dv_page > 0 ? g_dv_page : 1;
  if (g_dv_cur < g_dv_top) {
    g_dv_top = g_dv_cur;
  } else if (g_dv_cur >= g_dv_top + page) {
    g_dv_top = g_dv_cur - page + 1;
  }
  int max = g_dv.line_count - page;
  g_dv_top = g_dv_top > max ? max : g_dv_top;
  g_dv_top = g_dv_top < 0 ? 0 : g_dv_top;
}

static void st_diff_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp,
                           AREA a) {
  const CTUI_STYLE *st = &g_sh.style;
  g_dv_page = self->h;
  const char *note = g_dv_err[0]  ? g_dv_err
                     : g_dv_loading ? "reading…"
                     : !g_dv.line_count && g_dv_path[0]
                         ? "No changes to show (a mode change, or an empty "
                           "file)."
                         : NULL;
  if (note || !g_dv.line_count) {
    ctui_widget_puts_cut(self, comp, 1, a.x0 + 1, note ? note : "", a.w - 1,
                         g_dv_err[0] ? st->error_fg : st->dim_fg, st->bg);
    return;
  }
  dv_scroll_to_cursor();
  int hf = -1, ht = -1;
  if (g_dv_sec != SEC_CONFLICT &&
      ctui_wm_git_hunk_at(&g_dv, g_dv_cur, &hf, &ht) != 0) {
    hf = ht = -1;
  }
  /* a gutter marks the hunk space acts on, the text right of it */
  AREA t = {a.x0 + 1, a.w - 1};
  for (int r = 0; r < self->h && g_dv_top + r < g_dv.line_count; r++) {
    int li = g_dv_top + r;
    unsigned char bg = li == g_dv_cur && g_st_focus ? st->sel_bg : st->bg;
    if (li >= hf && li < ht) {
      ctui_widget_putc(self, comp, r, a.x0, 0x258e, /* ▎ */
                       g_st_focus ? CTUI_COLOR_CYAN : st->dim_fg, st->bg);
    }
    if (bg != st->bg) {
      for (int c = 0; c < t.w; c++) {
        ctui_widget_putc(self, comp, r, t.x0 + c, ' ', st->fg, bg);
      }
    }
    view_line(self, comp, t, r, &g_dv, li, -1, g_dv_hscroll, bg);
  }
}

static unsigned char kind_fg(int kind) {
  return kind == CTUI_WM_GIT_R_LOCAL    ? CTUI_COLOR_GREEN
         : kind == CTUI_WM_GIT_R_REMOTE ? CTUI_COLOR_RED
         : kind == CTUI_WM_GIT_R_TAG    ? CTUI_COLOR_YELLOW
                                        : CTUI_COLOR_MAGENTA;
}

/* "ahead 2, behind 1" as "↑2 ↓1"; "gone" as is */
static void track_short(const char *t, char *out, size_t cap) {
  int a = 0, b = 0;
  const char *pa = strstr(t, "ahead "), *pb = strstr(t, "behind ");
  if (pa) {
    a = atoi(pa + 6);
  }
  if (pb) {
    b = atoi(pb + 7);
  }
  if (!strcmp(t, "gone")) {
    snprintf(out, cap, "gone");
  } else if (a && b) {
    snprintf(out, cap, "\xe2\x86\x91%d \xe2\x86\x93%d", a, b);
  } else if (a || b) {
    snprintf(out, cap, "%s%d", a ? "\xe2\x86\x91" : "\xe2\x86\x93", a ? a : b);
  } else {
    snprintf(out, cap, "%s", "");
  }
}

static void branches_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  const CTUI_STYLE *st = &g_sh.style;
  g_br_page = self->h;
  if (!g_repo[0]) {
    ctui_widget_puts_cut(self, comp, 1, 0,
                         "No repo open: pick one on the Repos page (Tab).",
                         self->w, st->dim_fg, st->bg);
    return;
  }
  if (g_br_err[0] || !g_brow_count) {
    ctui_widget_puts_cut(self, comp, 1, 1,
                         g_br_err[0]   ? g_br_err
                         : g_br_loaded ? "No branches yet (no commits)."
                                       : "reading…",
                         self->w - 1, g_br_err[0] ? st->error_fg : st->dim_fg,
                         st->bg);
    return;
  }
  if (g_br_sel < g_br_scroll) {
    g_br_scroll = g_br_sel;
  } else if (g_br_sel >= g_br_scroll + self->h) {
    g_br_scroll = g_br_sel - self->h + 1;
  }
  if (g_br_sel > 0 && g_br_sel - 1 < g_br_scroll && g_br_scroll > 0 &&
      g_brows[g_br_sel - 1].entry < 0) {
    g_br_scroll--;
  }
  /* the name column as wide as the longest shown, within reason */
  int name_w = 8;
  for (int i = 0; i < g_ref_count; i++) {
    int w = ctui_utf8_width(g_refs[i].name);
    name_w = w > name_w ? w : name_w;
  }
  int max_name = self->w / 3 > 12 ? self->w / 3 : 12;
  name_w = name_w > max_name ? max_name : name_w;
  int up_w = self->w >= 100 ? 24 : 0, age_w = 6;
  for (int r = 0; r < self->h && g_br_scroll + r < g_brow_count; r++) {
    int row = g_br_scroll + r;
    const SROW *sr = &g_brows[row];
    if (sr->entry < 0) {
      char t[64];
      int count = 0;
      for (int k = row + 1; k < g_brow_count && g_brows[k].entry >= 0; k++) {
        count++;
      }
      snprintf(t, sizeof t, "%s (%d)", g_kind_names[sr->sec], count);
      ctui_widget_puts_cut(self, comp, r, 0, t, self->w, st->title_fg,
                           st->bg);
      continue;
    }
    const CTUI_WM_GIT_REF *f = &g_refs[sr->entry];
    int sel = row == g_br_sel;
    unsigned char bg = sel ? st->sel_bg : st->bg;
    unsigned char fg = sel ? st->sel_fg : st->fg;
    unsigned char dim = sel ? st->sel_fg : st->dim_fg;
    if (sel) {
      for (int c = 0; c < self->w; c++) {
        ctui_widget_putc(self, comp, r, c, ' ', fg, bg);
      }
    }
    int x = 1;
    ctui_widget_putc(self, comp, r, x, f->head ? 0x25c9 : ' ', /* ◉ */
                     sel ? fg : CTUI_COLOR_CYAN, bg);
    x += 2;
    ctui_widget_puts_cut(self, comp, r, x, f->name, name_w,
                         sel ? fg : f->head ? CTUI_COLOR_CYAN
                                            : kind_fg(f->kind),
                         bg);
    x += name_w + 2;
    if (up_w && x + up_w < self->w) {
      char up[300], tr[64];
      track_short(f->track, tr, sizeof tr);
      snprintf(up, sizeof up, "%s%s%s", f->upstream, tr[0] ? " " : "", tr);
      ctui_widget_puts_cut(self, comp, r, x, up, up_w, dim, bg);
      x += up_w + 1;
    }
    int end = self->w - age_w - 1;
    if (x < end) {
      ctui_widget_puts_cut(self, comp, r, x, f->subject, end - x, fg, bg);
    }
    char age[16];
    ctui_wm_git_age(f->time, time(NULL), age, sizeof age);
    if (end > 0) {
      ctui_widget_puts_cut(self, comp, r, self->w - age_w, age, age_w, dim,
                           bg);
    }
  }
}

static void status_page_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  const CTUI_STYLE *st = &g_sh.style;
  if (!g_repo[0]) {
    ctui_widget_puts_cut(self, comp, 1, 0,
                         "No repo open: pick one on the Repos page (Tab).",
                         self->w, st->dim_fg, st->bg);
    return;
  }
  if (g_st_err[0]) {
    ctui_widget_puts_cut(self, comp, 1, 0, g_st_err, self->w, st->error_fg,
                         st->bg);
    return;
  }
  int lw = st_list_w(self->w);
  CTUI_WIDGET l = *self; /* narrower: its buffer is still self's */
  l.w = lw;
  st_list_render(&l, comp);
  for (int r = 0; r < self->h; r++) {
    ctui_widget_putc(self, comp, r, lw, 0x2502, st->dim_fg, st->bg);
  }
  if (self->w - lw - 1 > 2) {
    st_diff_render(self, comp, (AREA){lw + 1, self->w - lw - 1});
  }
}

static void repos_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  const CTUI_STYLE *st = &g_sh.style;
  if (!g_repo_count) {
    ctui_widget_puts_cut(self, comp, 1, 0,
                         "No repos found: the config's \"git\": {\"scan\": "
                         "[dirs]} says where to look (docs/git.md).",
                         self->w, st->dim_fg, st->bg);
    return;
  }
  CTUI_WIDGET t = *self;
  t.widget_data = &g_repo_table;
  ctui_table_render(&t, comp);
}

static void body_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  if (g_page == PAGE_REPOS) {
    repos_render(self, comp);
  } else if (cv_shown()) {
    commit_render(self, comp);
  } else if (g_page == PAGE_STATUS) {
    status_page_render(self, comp);
  } else if (g_page == PAGE_BRANCHES) {
    branches_render(self, comp);
  } else {
    log_render(self, comp);
  }
}

static void status_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  const CTUI_STYLE *st = &g_sh.style;
  const char *text = g_status;
  if (!text[0]) {
    text = g_page == PAGE_REPOS
               ? "Enter log \xc2\xb7 r read again \xc2\xb7 Tab page \xc2\xb7 "
                 "q quit"
           : g_page == PAGE_STATUS && g_st_focus
               ? "space stage/unstage hunk \xc2\xb7 d discard hunk \xc2\xb7 "
                 "[ ] hunk \xc2\xb7 \xe2\x86\x90\xe2\x86\x92 sideways "
                 "\xc2\xb7 Esc files"
           : g_page == PAGE_STATUS
               ? "space stage/unstage \xc2\xb7 Enter diff \xc2\xb7 d discard "
                 "\xc2\xb7 a/u all \xc2\xb7 c commit \xc2\xb7 C/A in editor "
                 "\xc2\xb7 Tab page"
           : g_page == PAGE_BRANCHES && !cv_shown()
               ? "Enter switch \xc2\xb7 l log \xc2\xb7 n new branch \xc2\xb7 t tag "
                 "\xc2\xb7 R rename \xc2\xb7 d delete \xc2\xb7 s stash \xc2\xb7 a/p "
                 "apply/pop \xc2\xb7 Tab page"
           : cv_shown()
               ? "\xe2\x86\x91\xe2\x86\x93 scroll \xc2\xb7 [ ] file \xc2\xb7 "
                 "\xe2\x86\x90\xe2\x86\x92 sideways \xc2\xb7 y copy hash "
                 "\xc2\xb7 Esc back \xc2\xb7 q quit"
               : "Enter commit \xc2\xb7 / filter \xc2\xb7 a all branches "
                 "\xc2\xb7 y copy hash \xc2\xb7 r read again \xc2\xb7 Tab "
                 "page \xc2\xb7 q quit";
  }
  ctui_widget_puts_cut(self, comp, 0, 1, text, self->w - 2,
                       g_status[0] ? g_status_error ? st->error_fg : st->fg
                                   : st->dim_fg,
                       st->bg);
}

static void dlg_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  if (g_dlg.open) {
    ctui_dialog_render(self, comp);
  }
}

/* --- input --- */

static void page_set(int page) {
  g_page = (page + PAGES) % PAGES;
  if (g_page != PAGE_REPOS && !g_repo[0] && g_repo_count) {
    status(0, "pick a repo first: Enter on it");
    g_page = PAGE_REPOS;
  }
  if (g_page == PAGE_STATUS) {
    status_refresh();
  } else if (g_page == PAGE_BRANCHES) {
    branches_refresh();
  } else if (g_page == PAGE_LOG && !cv_shown() && g_log_stale) {
    log_reload();
  }
}

static void filter_ask(void) {
  g_dlg_kind = DLG_FILTER;
  ctui_entry_set(&g_filter_entry, g_filter);
  g_dlg.title = "Filter the log";
  g_dlg.text = "Commits whose message has these words (any case); "
               "\"@name\" for an author's, \":path\" for a file's or a "
               "directory's history.";
  g_dlg.buttons[0] = "Filter";
  g_dlg.buttons[1] = "Clear";
  g_dlg.buttons[2] = "Cancel";
  g_dlg.button_count = 3;
  g_dlg.width = 60;
  g_dlg.entry = &g_filter_entry;
  g_dlg.focus = 0;
  g_dlg.open = 1;
}

static void dialog_done(int pick) {
  if (g_dlg_kind >= DLG_BRANCH) {
    if (pick == 0 || pick == 1) {
      name_done(pick);
    }
  } else if (g_dlg_kind == DLG_COMMIT) {
    if (pick == 0 || pick == 1) {
      commit_run(pick == 1);
    }
  } else if (g_dlg_kind == DLG_CONFIRM) {
    if (pick == 0) {
      op_start(g_confirm_what, g_confirm_args, &g_confirm_patch,
               g_confirm_moves);
      if (g_op_running && !strcmp(g_confirm_args[0], "branch") &&
          !strcmp(g_confirm_args[1], "-d")) {
        snprintf(g_op_force, sizeof g_op_force, "%s", g_confirm_arg);
      }
    }
    free(g_confirm_patch.s);
    g_confirm_patch = (CTUI_WM_BUF){0};
  } else if (pick == 0 || pick == 1) {
    snprintf(g_filter, sizeof g_filter, "%s", pick == 0 ? g_filter_text : "");
    log_start();
  }
}

static void log_reload(void) {
  g_log_stale = 0;
  const ROW *r = log_selected();
  snprintf(g_reselect, sizeof g_reselect, "%s", r ? r->c.hash : "");
  log_start();
}

static int commit_key(const CTUI_KEYPRESS_EVENT_DATA *kp) {
  int page = g_cv_page > 1 ? g_cv_page - 1 : 1;
  switch (kp->type) {
  case CTUI_KEY_ESC:
    commit_close();
    return 1;
  case CTUI_KEY_UP:
    cv_scroll(g_cv_top - 1);
    return 1;
  case CTUI_KEY_DOWN:
    cv_scroll(g_cv_top + 1);
    return 1;
  case CTUI_KEY_PGUP:
    cv_scroll(g_cv_top - page);
    return 1;
  case CTUI_KEY_PGDN:
    cv_scroll(g_cv_top + page);
    return 1;
  case CTUI_KEY_HOME:
    cv_scroll(0);
    return 1;
  case CTUI_KEY_END:
    cv_scroll(g_cv.line_count);
    return 1;
  case CTUI_KEY_LEFT:
    g_cv_hscroll = g_cv_hscroll > 8 ? g_cv_hscroll - 8 : 0;
    return 1;
  case CTUI_KEY_RIGHT:
    g_cv_hscroll += 8;
    return 1;
  case CTUI_KEY_CHAR:
    switch (kp->ch) {
    case ' ':
      cv_scroll(g_cv_top + page);
      return 1;
    case 'b':
      cv_scroll(g_cv_top - page);
      return 1;
    case ']':
    case 'n':
      cv_file(1);
      return 1;
    case '[':
    case 'p':
      cv_file(-1);
      return 1;
    case 'y':
      if (g_cv.hash[0]) {
        clip(g_cv.hash);
        status(0, "copied %s", g_cv.hash);
      }
      return 1;
    }
    break;
  default:
    break;
  }
  return 0;
}

static int log_key(const CTUI_KEYPRESS_EVENT_DATA *kp) {
  const ROW *r = log_selected();
  if (kp->type == CTUI_KEY_CHAR) {
    switch (kp->ch) {
    case '/':
      filter_ask();
      return 1;
    case 'a':
      g_log_all = !g_log_all;
      log_reload();
      return 1;
    case 'r':
      log_reload();
      return 1;
    case 'y':
      if (r) {
        clip(r->c.hash);
        status(0, "copied %s", r->c.hash);
      }
      return 1;
    }
  }
  if (kp->type == CTUI_KEY_ESC && (g_filter[0] || g_log_ref[0])) {
    if (g_filter[0]) {
      g_filter[0] = '\0';
    } else {
      g_log_ref[0] = '\0';
    }
    log_start();
    return 1;
  }
  int what = ctui_table_key(&g_log_table, kp);
  if (what == CTUI_TABLE_ACTIVATE && r) {
    commit_open(r->c.hash);
  }
  log_more();
  return what != CTUI_TABLE_NONE;
}

/* the diff's cursor to the next / previous hunk's first line */
static void dv_hunk(int dir) {
  for (int i = g_dv_cur + dir; i >= 0 && i < g_dv.line_count; i += dir) {
    if (g_dv.lines[i].kind == CTUI_WM_GIT_L_HUNK) {
      g_dv_cur = i + 1 < g_dv.line_count ? i + 1 : i;
      return;
    }
  }
}

static void dv_move(int to) {
  int max = g_dv.line_count - 1;
  g_dv_cur = to > max ? max : to;
  g_dv_cur = g_dv_cur < 0 ? 0 : g_dv_cur;
}

static int st_diff_key(const CTUI_KEYPRESS_EVENT_DATA *kp) {
  int page = g_dv_page > 1 ? g_dv_page - 1 : 1;
  switch (kp->type) {
  case CTUI_KEY_ESC:
    g_st_focus = 0;
    return 1;
  case CTUI_KEY_UP:
    dv_move(g_dv_cur - 1);
    return 1;
  case CTUI_KEY_DOWN:
    dv_move(g_dv_cur + 1);
    return 1;
  case CTUI_KEY_PGUP:
    dv_move(g_dv_cur - page);
    return 1;
  case CTUI_KEY_PGDN:
    dv_move(g_dv_cur + page);
    return 1;
  case CTUI_KEY_HOME:
    dv_move(0);
    return 1;
  case CTUI_KEY_END:
    dv_move(g_dv.line_count);
    return 1;
  case CTUI_KEY_LEFT:
    g_dv_hscroll = g_dv_hscroll > 8 ? g_dv_hscroll - 8 : 0;
    return 1;
  case CTUI_KEY_RIGHT:
    g_dv_hscroll += 8;
    return 1;
  case CTUI_KEY_CHAR:
    switch (kp->ch) {
    case ' ':
      st_toggle_hunk();
      return 1;
    case 'd':
      st_discard(1);
      return 1;
    case ']':
    case 'n':
      dv_hunk(1);
      return 1;
    case '[':
    case 'p': {
      /* the start of this hunk, or of the one before when there already */
      int f, t;
      if (ctui_wm_git_hunk_at(&g_dv, g_dv_cur, &f, &t) == 0 &&
          g_dv_cur > f + 1) {
        g_dv_cur = f + 1 < t ? f + 1 : f;
      } else if (ctui_wm_git_hunk_at(&g_dv, g_dv_cur, &f, &t) == 0) {
        int pf, pt;
        if (f > 0 && ctui_wm_git_hunk_at(&g_dv, f - 1, &pf, &pt) == 0) {
          g_dv_cur = pf + 1 < pt ? pf + 1 : pf;
        }
      } else {
        dv_hunk(-1);
      }
      return 1;
    }
    }
    break;
  default:
    break;
  }
  return 0;
}

static int status_key(const CTUI_KEYPRESS_EVENT_DATA *kp) {
  if (kp->type == CTUI_KEY_CHAR) {
    switch (kp->ch) {
    case 'r':
      status_refresh();
      return 1;
    case 'a': {
      const char *args[] = {"add", "-A", NULL};
      op_start("staged everything", args, NULL, 0);
      return 1;
    }
    case 'u': {
      const char *args[] = {"reset", "-q", NULL};
      op_start("unstaged everything", args, NULL, 0);
      return 1;
    }
    case 'c':
      commit_ask();
      return 1;
    case 'C':
      commit_here(0);
      return 1;
    case 'A':
      commit_here(1);
      return 1;
    }
  }
  if (g_st_focus) {
    return st_diff_key(kp);
  }
  int page = g_st_page > 1 ? g_st_page - 1 : 1;
  switch (kp->type) {
  case CTUI_KEY_UP:
    st_select(g_st_sel - 1, -1);
    return 1;
  case CTUI_KEY_DOWN:
    st_select(g_st_sel + 1, 1);
    return 1;
  case CTUI_KEY_PGUP:
    st_select(g_st_sel - page, -1);
    return 1;
  case CTUI_KEY_PGDN:
    st_select(g_st_sel + page, 1);
    return 1;
  case CTUI_KEY_HOME:
    st_select(0, 1);
    return 1;
  case CTUI_KEY_END:
    st_select(g_srow_count - 1, -1);
    return 1;
  case CTUI_KEY_ENTER:
  case CTUI_KEY_RIGHT:
    if (st_entry(g_st_sel) && g_dv.line_count) {
      g_st_focus = 1;
      if (ctui_wm_git_hunk_at(&g_dv, g_dv_cur, &(int){0}, &(int){0}) != 0) {
        g_dv_cur = -1;
        dv_hunk(1);
        dv_move(g_dv_cur);
      }
    }
    return 1;
  case CTUI_KEY_CHAR:
    if (kp->ch == ' ') {
      st_toggle_file();
      return 1;
    }
    if (kp->ch == 'd') {
      st_discard(0);
      return 1;
    }
    break;
  default:
    break;
  }
  return 0;
}

static int branches_key(const CTUI_KEYPRESS_EVENT_DATA *kp) {
  const CTUI_WM_GIT_REF *r = br_ref(g_br_sel);
  int page = g_br_page > 1 ? g_br_page - 1 : 1;
  switch (kp->type) {
  case CTUI_KEY_UP:
    g_br_sel = br_near(g_br_sel - 1, -1);
    return 1;
  case CTUI_KEY_DOWN:
    g_br_sel = br_near(g_br_sel + 1, 1);
    return 1;
  case CTUI_KEY_PGUP:
    g_br_sel = br_near(g_br_sel - page, -1);
    return 1;
  case CTUI_KEY_PGDN:
    g_br_sel = br_near(g_br_sel + page, 1);
    return 1;
  case CTUI_KEY_HOME:
    g_br_sel = br_near(0, 1);
    return 1;
  case CTUI_KEY_END:
    g_br_sel = br_near(g_brow_count - 1, -1);
    return 1;
  case CTUI_KEY_ENTER:
    br_switch();
    return 1;
  case CTUI_KEY_CHAR:
    break;
  default:
    return 0;
  }
  switch (kp->ch) {
  case 'r':
    branches_refresh();
    return 1;
  case 'l':
    if (r) {
      snprintf(g_log_ref, sizeof g_log_ref, "%s", r->full);
      snprintf(g_log_ref_name, sizeof g_log_ref_name, "%s", r->name);
      g_filter[0] = '\0';
      g_view = VIEW_LOG;
      log_start();
      g_page = PAGE_LOG;
    }
    return 1;
  case 'n':
    br_at();
    name_ask(DLG_BRANCH, "New branch",
             "A branch at the selection (a stash: at HEAD).", NULL,
             "its name");
    return 1;
  case 't':
    br_at();
    name_ask(DLG_TAG, "New tag",
             "A tag (lightweight) at the selection (a stash: at HEAD).", NULL,
             "its name");
    return 1;
  case 'R':
    if (!r || r->kind != CTUI_WM_GIT_R_LOCAL) {
      status(1, "only a local branch is renamed here");
      return 1;
    }
    snprintf(g_name_at, sizeof g_name_at, "%s", r->name);
    name_ask(DLG_RENAME, "Rename", "The branch's new name.", r->name, NULL);
    return 1;
  case 'd':
    br_delete();
    return 1;
  case 's':
    name_ask(DLG_STASH, "Stash",
             "Puts the changes aside (staged and not; With untracked: new "
             "files too), the worktree clean again. A message, if you like.",
             NULL, "a message (optional)");
    return 1;
  case 'a':
  case 'p':
    if (!r || r->kind != CTUI_WM_GIT_R_STASH) {
      status(1, "select a stash first");
      return 1;
    }
    {
      const char *args[] = {"stash", kp->ch == 'a' ? "apply" : "pop", "--",
                            r->name, NULL};
      op_start(kp->ch == 'a' ? "applied" : "popped", args, NULL, 0);
    }
    return 1;
  }
  return 0;
}

static int repos_key(const CTUI_KEYPRESS_EVENT_DATA *kp) {
  if (kp->type == CTUI_KEY_CHAR && kp->ch == 'r') {
    repos_scan();
    return 1;
  }
  REPO *sel = repo_selected();
  if (sel && (kp->type == CTUI_KEY_RIGHT || kp->type == CTUI_KEY_LEFT ||
              (kp->type == CTUI_KEY_CHAR &&
               (kp->ch == ' ' || kp->ch == '+' || kp->ch == '-')))) {
    int i = (int)(sel - g_repos);
    int open = kp->type == CTUI_KEY_RIGHT || kp->ch == '+' ||
               (kp->ch == ' ' && !sel->open);
    if (!open && !sel->open && sel->parent >= 0) {
      /* ← on a submodule: to its parent (and closes it) */
      repo_fold(sel->parent, 0);
    } else {
      repo_fold(i, open);
    }
    return 1;
  }
  int what = ctui_table_key(&g_repo_table, kp);
  if (what == CTUI_TABLE_ACTIVATE && repo_selected()) {
    repo_open(repo_selected()->path);
  }
  return what != CTUI_TABLE_NONE;
}

static int on_key(CTUI_WIDGET *self, CTUI_EVENT *ev) {
  (void)self;
  const CTUI_KEYPRESS_EVENT_DATA *kp = ev->event_data;
  if (g_dlg.open) {
    int what = ctui_dialog_key(&g_dlg, kp);
    if (what == CTUI_DIALOG_CHOSEN || what == CTUI_DIALOG_CANCEL) {
      dialog_done(what == CTUI_DIALOG_CHOSEN ? g_dlg.focus : -1);
    }
    return 1;
  }
  g_status[0] = '\0';
  if (kp->type == CTUI_KEY_CHAR && (kp->ch == 0x03 || kp->ch == 'q')) {
    ctui_app_quit();
    return 0;
  }
  if (kp->type == CTUI_KEY_TAB || kp->type == CTUI_KEY_BACKTAB) {
    page_set(g_page + (kp->type == CTUI_KEY_TAB ? 1 : -1));
    return 1;
  }
  if (cv_shown()) {
    return commit_key(kp);
  }
  if (g_page == PAGE_STATUS && g_st_focus && kp->type == CTUI_KEY_ESC) {
    g_st_focus = 0;
    return 1;
  }
  if (kp->type == CTUI_KEY_ESC &&
      !(g_page == PAGE_LOG && (g_filter[0] || g_log_ref[0]))) {
    if (ctui_wm_appshell_esc_quits(&g_sh)) {
      ctui_app_quit();
    }
    return 1;
  }
  if (!g_repo[0] && g_page != PAGE_REPOS) {
    return 1;
  }
  return g_page == PAGE_REPOS      ? repos_key(kp)
         : g_page == PAGE_STATUS   ? status_key(kp)
         : g_page == PAGE_BRANCHES ? branches_key(kp)
                                   : log_key(kp);
}

static int on_mouse(CTUI_WIDGET *self, CTUI_EVENT *ev) {
  (void)self;
  const CTUI_MOUSE_EVENT_DATA *m = ev->event_data;
  if (g_dlg.open) {
    int what = ctui_dialog_mouse(&g_dlg, m);
    if (what == CTUI_DIALOG_CHOSEN || what == CTUI_DIALOG_CANCEL) {
      dialog_done(what == CTUI_DIALOG_CHOSEN ? g_dlg.focus : -1);
    }
    return 1;
  }
  if (m->row == g_header_w.y && m->action == CTUI_MOUSE_PRESS &&
      m->button == 0) {
    for (int p = 0; p < PAGES; p++) {
      if (m->col >= g_page_from[p] && m->col < g_page_to[p]) {
        page_set(p);
        return 1;
      }
    }
  }
  if (!ctui_widget_contains(&g_body_w, m->row, m->col)) {
    return 0;
  }
  if (g_page == PAGE_REPOS) {
    int what = ctui_table_mouse(&g_repo_table, &g_body_w, m);
    REPO *sel = repo_selected();
    /* a click on ▸/▾ opens or closes, not the log */
    int on_fold = sel && sel->kids && m->col - g_body_w.x <= 2 * sel->level + 2;
    if (what == CTUI_TABLE_SORT) {
      g_repo_table.sort_col = -1;
    } else if (on_fold && (what == CTUI_TABLE_ACTIVATE ||
                           what == CTUI_TABLE_MOVED)) {
      repo_fold((int)(sel - g_repos), !sel->open);
    } else if (what == CTUI_TABLE_ACTIVATE && sel) {
      repo_open(sel->path);
    }
    return what != CTUI_TABLE_NONE;
  }
  if (g_page == PAGE_BRANCHES && !cv_shown()) {
    int row = m->row - g_body_w.y;
    int wheel = m->action == CTUI_MOUSE_SCROLL_UP     ? -3
                : m->action == CTUI_MOUSE_SCROLL_DOWN ? 3
                                                      : 0;
    if (wheel) {
      g_br_sel = br_near(g_br_sel + wheel, wheel);
    } else if (m->action == CTUI_MOUSE_PRESS && m->button == 0 &&
               g_br_scroll + row < g_brow_count &&
               g_brows[g_br_scroll + row].entry >= 0) {
      g_br_sel = g_br_scroll + row;
    } else {
      return 0;
    }
    return 1;
  }
  if (g_page == PAGE_STATUS && !cv_shown()) {
    int lw = st_list_w(g_body_w.w);
    int in_list = m->col < g_body_w.x + lw;
    int row = m->row - g_body_w.y;
    int wheel = m->action == CTUI_MOUSE_SCROLL_UP     ? -3
                : m->action == CTUI_MOUSE_SCROLL_DOWN ? 3
                                                      : 0;
    if (wheel && in_list) {
      st_select(g_st_sel + wheel, wheel);
    } else if (wheel) {
      g_dv_top += wheel;
      dv_move(g_dv_cur + wheel);
    } else if (m->action == CTUI_MOUSE_PRESS && m->button == 0 && in_list) {
      g_st_focus = 0;
      if (g_st_scroll + row < g_srow_count &&
          g_srows[g_st_scroll + row].entry >= 0) {
        st_select(g_st_scroll + row, 1);
      }
    } else if (m->action == CTUI_MOUSE_PRESS && m->button == 0 &&
               g_dv.line_count) {
      g_st_focus = 1;
      dv_move(g_dv_top + row);
    } else {
      return 0;
    }
    return 1;
  }
  if (cv_shown()) {
    if (m->action == CTUI_MOUSE_SCROLL_UP) {
      cv_scroll(g_cv_top - 3);
      return 1;
    }
    if (m->action == CTUI_MOUSE_SCROLL_DOWN) {
      cv_scroll(g_cv_top + 3);
      return 1;
    }
    return 0;
  }
  int what = ctui_table_mouse(&g_log_table, &g_body_w, m);
  const ROW *r = log_selected();
  if (what == CTUI_TABLE_ACTIVATE && r) {
    commit_open(r->c.hash);
  }
  log_more();
  return what != CTUI_TABLE_NONE;
}

/* --- setup --- */

static void usage(FILE *f) {
  fprintf(f, "usage: ctui-git [--config=PATH] [PATH]\n"
             "A local git browser: the repos under the config's \"git\": "
             "{\"scan\"} dirs,\na repo's log as a graph, a commit's files and "
             "patch, its status: staging\nfiles and hunks, committing. PATH (or "
             "the cwd, when it's in a repo) opens\nthat repo's log. Nothing is "
             "fetched or pushed. See docs/git.md.\n");
}

/* the top of the repo dir is in, into out: 0, or -1 if it's in none */
static int repo_top(const char *dir, char *out, size_t cap) {
  CTUI_WM_BUF b = {0};
  const char *args[] = {"rev-parse", "--show-toplevel", NULL};
  int st = ctui_wm_git_run(dir, args, &b);
  int ok = st == 0 && b.s && b.s[0];
  if (ok) {
    b.s[strcspn(b.s, "\n")] = '\0';
    snprintf(out, cap, "%s", b.s);
  }
  free(b.s);
  return ok ? 0 : -1;
}

int main(int argc, char **argv) {
  if (ctui_wm_appshell_init(&g_sh, "git", &argc, argv) != 0) {
    return 2;
  }
  const char *path = NULL;
  for (int i = 1; i < argc; i++) {
    const char *a = argv[i];
    if (!strcmp(a, "-h") || !strcmp(a, "--help")) {
      usage(stdout);
      return 0;
    }
    if (a[0] == '-' || path) {
      usage(stderr);
      return 2;
    }
    path = a;
  }
  char top[4096] = "";
  if (path && repo_top(path, top, sizeof top) != 0) {
    fprintf(stderr, "ctui-git: %s: not in a git repo\n", path);
    return 1;
  }
  if (!path) {
    repo_top(".", top, sizeof top); /* the cwd's, if any */
  }
  char err[512] = "";
  g_cfg = ctui_wm_config_load(g_sh.config, err, sizeof err);

  CTUI_GFX_MODE gfx = CTUI_GFX_ANSI16;
  if (ctui_init(E_WRN | E_ERR, &gfx) != 0) {
    fprintf(stderr, "ctui-git: can't set up the terminal\n");
    return 1;
  }
  int rows, cols;
  ctui_get_termsize(&rows, &cols);
  CTUI_SCREEN *screen = ctui_screen_create(rows, cols);

  g_repo_table.cell = repo_cell;
  g_repo_table.row_fg = repo_fg;
  g_repo_table.style = &g_sh.style;
  g_log_table.style = &g_sh.style;
  g_dlg.style = &g_sh.style;

  g_header_w = ctui_widget_make(0, 0, 0, 0, NULL, header_render,
                                header_layout);
  g_body_w = ctui_widget_make(0, 0, 0, 0, NULL, body_render, body_layout);
  g_status_w = ctui_widget_make(0, 0, 0, 0, NULL, status_render,
                                status_layout);
  g_dlg_w = ctui_widget_make(0, 0, 0, 0, &g_dlg, dlg_render, full_layout);
  CTUI_WIDGET *widgets[] = {&g_header_w, &g_body_w, &g_status_w, &g_dlg_w};
  if (ctui_app_init(&g_app, widgets, 4, rows, cols) != 0) {
    ctui_shutdown();
    fprintf(stderr, "ctui-git: can't set up the app\n");
    return 1;
  }
  ctui_wm_appshell_setup(&g_sh, &g_app, &g_header_w);
  ctui_event_register("input", CTUI_KEYPRESS_EVENT, &g_header_w, on_key);
  ctui_event_register("input", CTUI_MOUSE_EVENT, &g_header_w, on_mouse);
  if (!g_sh.popup) {
    ctui_focus_enable();
    ctui_event_register("input", CTUI_FOCUS_EVENT, &g_status_w, on_focus);
  }
  g_inotify = inotify_init1(IN_NONBLOCK | IN_CLOEXEC);
  if (g_inotify >= 0) {
    ctui_io_watch(g_inotify, CTUI_IO_READ, &g_status_w, on_inotify);
  }
  if (!g_cfg && err[0]) {
    status(1, "config: %s", err);
  }

  repos_scan();
  if (top[0]) {
    repo_open(top);
  } else {
    title_set();
  }

  ctui_app_run(&g_app, screen, 0);

  ctui_wm_git_kill(&g_log_job);
  ctui_wm_git_clear(&g_log_job);
  ctui_wm_git_kill(&g_cv_job);
  ctui_wm_git_clear(&g_cv_job);
  /* a change under way is let finish: it's the user's index */
  if (g_op_running) {
    int st;
    waitpid(g_op_job.pid, &st, 0);
    if (g_op_patch[0]) {
      unlink(g_op_patch);
    }
  }
  status_clear();
  branches_clear();
  free(g_confirm_patch.s);
  if (g_inotify >= 0) {
    close(g_inotify);
  }
  rows_free();
  ctui_wm_git_view_free(&g_cv);
  repos_free();
  ctui_app_free(&g_app);
  ctui_screen_free(screen);
  ctui_shutdown();
  ctui_wm_config_free(g_cfg);
  return 0;
}
