/* ctui-git's Log page: the open repo's log as a commit graph, streamed
 * from git log a page at a time; and one commit's view (on the Log page or
 * the Branches page: a stash) */
#define _GNU_SOURCE

#include "git_internal.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define LOG_PAGE 2000 /* commits read ahead of the cursor */

char g_repo[4096];
char g_repo_name[256];
ROW *g_rows;
int g_row_count;
static int g_row_cap;
static CTUI_WM_GIT_GRAPH g_graph;
CTUI_WM_GIT_JOB g_log_job;
int g_log_running;
static int g_log_want, g_log_paused;
int g_log_all;
char g_filter[256];
static char g_reselect[65]; /* re-select this commit when it arrives */
char g_log_err[512];
CTUI_TABLE g_log_table = {.sort_col = -1};
int g_log_stale;
char g_log_ref[512];
char g_log_ref_name[512];

int g_view;
static int g_cv_from; /* the page the commit view is on */
CTUI_WM_GIT_VIEW g_cv;
CTUI_WM_GIT_JOB g_cv_job;
int g_cv_loading;
char g_cv_err[512];
int g_cv_top, g_cv_hscroll, g_cv_page, g_cv_stat0;

/* --- the log --- */

void ctui_wm_git_rows_free(void) {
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
    ctui_wm_git_first_line(j->err, g_log_err, sizeof g_log_err);
    if (!g_log_err[0]) {
      snprintf(g_log_err, sizeof g_log_err, "git log failed");
    }
  }
  g_reselect[0] = '\0';
  ctui_wm_git_clear(j);
  ctui_logf(E_INF, "[CTUI_WM:GIT] log of %s: %d commits", g_repo, g_row_count);
}

void ctui_wm_git_log_start(void) {
  ctui_wm_git_kill(&g_log_job);
  ctui_wm_git_rows_free();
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
void ctui_wm_git_log_more(void) {
  if (g_log_paused && g_log_table.selected + LOG_PAGE / 2 > g_row_count) {
    g_log_want = g_row_count + LOG_PAGE;
    g_log_paused = 0;
    ctui_wm_git_pause(&g_log_job, 0);
  }
}

void ctui_wm_git_repo_open(const char *path) {
  char name[256];
  ctui_wm_git_home_short(path, name, sizeof name);
  for (int i = 0; i < g_repo_count; i++) {
    if (!strcmp(g_repos[i].path, path)) {
      snprintf(name, sizeof name, "%s", g_repos[i].name);
    }
  }
  if (ctui_wm_git_mem_name(path)) {
    snprintf(name, sizeof name, "%s (in memory)", ctui_wm_git_mem_name(path));
  }
  if (strcmp(path, g_repo) != 0) {
    snprintf(g_repo, sizeof g_repo, "%s", path);
    snprintf(g_repo_name, sizeof g_repo_name, "%s", name);
    g_filter[0] = '\0';
    g_log_ref[0] = '\0';
    g_view = VIEW_LOG;
    g_log_stale = 0;
    ctui_wm_git_log_start();
    ctui_wm_git_status_clear();
    ctui_wm_git_branches_clear();
    ctui_wm_git_watch_repo();
  }
  g_page = PAGE_LOG;
  ctui_wm_git_title_set();
}

const ROW *ctui_wm_git_log_selected(void) {
  return g_log_table.selected < g_row_count ? &g_rows[g_log_table.selected]
                                            : NULL;
}

void ctui_wm_git_log_reload(void) {
  g_log_stale = 0;
  const ROW *r = ctui_wm_git_log_selected();
  snprintf(g_reselect, sizeof g_reselect, "%s", r ? r->c.hash : "");
  ctui_wm_git_log_start();
}

/* --- a commit --- */

static void cv_done(CTUI_WM_GIT_JOB *j) {
  g_cv_loading = 0;
  g_cv.cut = j->cut;
  if ((j->status != 0 && !j->cut) ||
      ctui_wm_git_view_build(&g_cv, j->out.s ? j->out.s : "", j->out.len) !=
          0) {
    ctui_wm_git_first_line(j->err, g_cv_err, sizeof g_cv_err);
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
int ctui_wm_git_cv_shown(void) {
  return g_view == VIEW_COMMIT && g_page == g_cv_from;
}

void ctui_wm_git_commit_open(const char *hash) {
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

void ctui_wm_git_commit_close(void) {
  ctui_wm_git_kill(&g_cv_job);
  ctui_wm_git_view_free(&g_cv);
  g_cv_loading = 0;
  g_view = VIEW_LOG;
  if (g_log_stale) {
    ctui_wm_git_log_reload();
  }
}

void ctui_wm_git_cv_scroll(int to) {
  int max = g_cv.line_count - (g_cv_page > 0 ? g_cv_page : 1);
  to = to > max ? max : to;
  g_cv_top = to < 0 ? 0 : to;
}

/* the file before or after the top line (dir -1 / 1) */
void ctui_wm_git_cv_file(int dir) {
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
    ctui_wm_git_cv_scroll(best);
  } else if (dir < 0) {
    ctui_wm_git_cv_scroll(0);
  }
}

/* the text to the terminal's clipboard (OSC 52: kitty writes it) */
void ctui_wm_git_clip(const char *s) {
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
