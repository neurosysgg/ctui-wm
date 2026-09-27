/* ctui-git: a local git browser in the terminal (the pile, step a). The
 * repos under the config's scan dirs with their branch, changes and
 * ahead/behind; a repo's log as a commit graph (graph.h), streamed from
 * git log and read a page at a time; a commit's view: its header, its
 * files, its patch with the changed words marked. Local only: nothing is
 * fetched or pushed. Every read is a git child (gitrun.h); see
 * docs/git.md. */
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
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#define LOADERS 4       /* repos read at once */
#define LOG_PAGE 2000   /* commits read ahead of the cursor */
#define SHOW_MAX (16u << 20) /* a commit's output shown, at most */
#define MAX_LANES 24

static CTUI_WM_APPSHELL g_sh;
static CTUI_APP g_app;
static CTUI_WM_CONFIG *g_cfg;

enum { PAGE_REPOS, PAGE_LOG, PAGES };
static const char *const g_page_names[PAGES] = {"Repos", "Log"};
static int g_page;
static int g_page_from[PAGES], g_page_to[PAGES];

/* --- the repos --- */
typedef struct {
  char *path;
  char name[256];
  CTUI_WM_GIT_SUMMARY sum;
  long long last; /* the last commit's time, 0 = none */
  int state;      /* 0 waiting, 1 reading, 2 read, -1 failed */
  char err[160];
} REPO;
static REPO *g_repos;
static int g_repo_count;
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

/* --- one commit's view --- */
enum { VIEW_LOG, VIEW_COMMIT };
static int g_view;
static CTUI_WM_GIT_VIEW g_cv;
static CTUI_WM_GIT_JOB g_cv_job;
static int g_cv_loading;
static char g_cv_err[512];
static int g_cv_top, g_cv_hscroll, g_cv_page, g_cv_stat0;

/* --- the dialog: the log's filter --- */
static CTUI_DIALOG g_dlg = {.progress = -1};
static char g_filter_text[256];
static CTUI_ENTRY g_filter_entry = {.buf = g_filter_text,
                                    .cap = sizeof g_filter_text,
                                    .placeholder = "words, @author, :path"};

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
  return strcmp(((const REPO *)a)->name, ((const REPO *)b)->name);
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
  g_repo_count = 0;
}

/* the config's "git": {"scan": [dirs], "depth": N, "repos": [dirs]};
 * without it ~/Projects, else ~, two levels down */
static void repos_scan(void) {
  char sel[4096] = "";
  if (g_repo_table.selected < g_repo_count) {
    snprintf(sel, sizeof sel, "%s", g_repos[g_repo_table.selected].path);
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
  int *root_of = NULL;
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
    int *ro = realloc(root_of, (count + 1) * sizeof *ro);
    if (ro) {
      root_of = ro;
      for (int k = from; k < count; k++) {
        root_of[k] = i;
      }
    }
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
    int *ro = realloc(root_of, (count + 1) * sizeof *ro);
    if (ro) {
      root_of = ro;
      for (int k = from; k < count; k++) {
        root_of[k] = -1;
      }
    }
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
  qsort(g_repos, g_repo_count, sizeof *g_repos, repo_cmp);
  g_repo_table.count = g_repo_count;
  int at = 0;
  for (int i = 0; i < g_repo_count; i++) {
    if (!strcmp(g_repos[i].path, sel)) {
      at = i;
    }
  }
  ctui_table_select(&g_repo_table, at);
  for (int s = 0; s < LOADERS; s++) {
    loader_next(s);
  }
  ctui_logf(E_INF, "[CTUI_WM:GIT] %d repos found", g_repo_count);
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
  args[n++] = "HEAD";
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
    g_view = VIEW_LOG;
    log_start();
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

static void commit_open(const char *hash) {
  ctui_wm_git_view_free(&g_cv);
  g_cv_err[0] = '\0';
  g_cv_top = g_cv_hscroll = 0;
  g_cv_stat0 = -1;
  g_view = VIEW_COMMIT;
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

static void commit_close(void) {
  ctui_wm_git_kill(&g_cv_job);
  ctui_wm_git_view_free(&g_cv);
  g_cv_loading = 0;
  g_view = VIEW_LOG;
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
  char title[400] = "";
  if (g_page == PAGE_LOG && g_repo[0]) {
    const ROW *r = log_selected();
    if (g_view == VIEW_COMMIT && r) {
      snprintf(title, sizeof title, " \xe2\x80\xba %s \xe2\x80\xba %.10s",
               g_repo_name, g_cv.hash[0] ? g_cv.hash : r->c.hash);
    } else {
      snprintf(title, sizeof title, " \xe2\x80\xba %s", g_repo_name);
    }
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
    snprintf(right, sizeof right, "%d repo%s%s", g_repo_count,
             g_repo_count == 1 ? "" : "s", busy ? " \xc2\xb7 reading…" : "");
  } else if (g_view == VIEW_COMMIT) {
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
  const REPO *r = &g_repos[row];
  switch (col) {
  case 0:
    return r->name;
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
  const REPO *r = &g_repos[row];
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

/* draws s (n bytes) at virtual column *vcol, the view shifted left by
 * skip columns: tabs to the next multiple of 8, control bytes as '?' */
static void text_run(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp, int row,
                     const char *s, int n, int *vcol, int skip,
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
        if (x >= 0 && x < self->w) {
          ctui_widget_putc(self, comp, row, x, ' ', fg, bg);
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
    if (x >= 0 && x + w <= self->w) {
      ctui_widget_putc(self, comp, row, x, cp, fg, bg);
    }
    *vcol += w;
    if (*vcol - skip >= self->w) {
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
    int li = g_cv_top + r;
    const CTUI_WM_GIT_LINE *l = &g_cv.lines[li];
    const char *s = g_cv.text.s + l->start;
    int vcol = 0, skip = g_cv_hscroll;
    unsigned char fg = st->fg, bg = st->bg;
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
      int fi = g_cv_stat0 >= 0 ? li - g_cv_stat0 : -1;
      if (fi >= 0 && fi < g_cv.file_count) {
        const CTUI_WM_GIT_FILE *f = &g_cv.files[fi];
        /* " X path  +a -d": the letter, the path, the counts */
        text_run(self, comp, r, s, 2, &vcol, skip, fg, bg);
        text_run(self, comp, r, s + 2, 1, &vcol, skip, stat_fg(f->status),
                 bg);
        const char *counts = strstr(s + 3, "  +");
        int pn = counts && counts < s + l->len ? (int)(counts - s) - 3
                                              : l->len - 3;
        text_run(self, comp, r, s + 3, pn, &vcol, skip, fg, bg);
        if (counts && counts < s + l->len) {
          const char *minus = strstr(counts, " -");
          int an = minus ? (int)(minus - counts) : l->len - (int)(counts - s);
          text_run(self, comp, r, counts, an, &vcol, skip, CTUI_COLOR_GREEN,
                   bg);
          if (minus) {
            text_run(self, comp, r, minus, l->len - (int)(minus - s), &vcol,
                     skip, CTUI_COLOR_RED, bg);
          }
        }
        continue;
      }
      break;
    }
    }
    if (l->hl_from >= 0 && l->hl_to >= l->hl_from) {
      text_run(self, comp, r, s, l->hl_from, &vcol, skip, fg, bg);
      text_run(self, comp, r, s + l->hl_from, l->hl_to - l->hl_from, &vcol,
               skip, CTUI_COLOR_BLACK, fg);
      text_run(self, comp, r, s + l->hl_to, l->len - l->hl_to, &vcol, skip,
               fg, bg);
    } else {
      text_run(self, comp, r, s, l->len, &vcol, skip, fg, bg);
    }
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
  } else if (g_view == VIEW_COMMIT) {
    commit_render(self, comp);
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
           : g_view == VIEW_COMMIT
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
  if (g_page == PAGE_LOG && !g_repo[0] && g_repo_count) {
    status(0, "pick a repo first: Enter on it");
    g_page = PAGE_REPOS;
  }
}

static void filter_ask(void) {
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
  if (pick == 0 || pick == 1) {
    snprintf(g_filter, sizeof g_filter, "%s", pick == 0 ? g_filter_text : "");
    log_start();
  }
}

static void log_reload(void) {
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
  if (kp->type == CTUI_KEY_ESC && g_filter[0]) {
    g_filter[0] = '\0';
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

static int repos_key(const CTUI_KEYPRESS_EVENT_DATA *kp) {
  if (kp->type == CTUI_KEY_CHAR && kp->ch == 'r') {
    repos_scan();
    return 1;
  }
  int what = ctui_table_key(&g_repo_table, kp);
  if (what == CTUI_TABLE_ACTIVATE && g_repo_table.selected < g_repo_count) {
    repo_open(g_repos[g_repo_table.selected].path);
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
  if (g_page == PAGE_LOG && g_view == VIEW_COMMIT) {
    return commit_key(kp);
  }
  if (kp->type == CTUI_KEY_ESC && !(g_page == PAGE_LOG && g_filter[0])) {
    if (ctui_wm_appshell_esc_quits(&g_sh)) {
      ctui_app_quit();
    }
    return 1;
  }
  return g_page == PAGE_REPOS ? repos_key(kp) : g_repo[0] ? log_key(kp) : 1;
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
    if (what == CTUI_TABLE_SORT) {
      g_repo_table.sort_col = -1;
    } else if (what == CTUI_TABLE_ACTIVATE &&
               g_repo_table.selected < g_repo_count) {
      repo_open(g_repos[g_repo_table.selected].path);
    }
    return what != CTUI_TABLE_NONE;
  }
  if (g_view == VIEW_COMMIT) {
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
             "patch. PATH (or the cwd, when\nit's in a repo) opens that repo's "
             "log. Nothing is fetched or pushed.\nSee docs/git.md.\n");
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
  rows_free();
  ctui_wm_git_view_free(&g_cv);
  repos_free();
  ctui_app_free(&g_app);
  ctui_screen_free(screen);
  ctui_shutdown();
  ctui_wm_config_free(g_cfg);
  return 0;
}
