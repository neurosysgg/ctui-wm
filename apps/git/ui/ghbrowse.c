/* ctui-git's GitHub page, a repo browsed in memory: its whole tree in one
 * gh call, its files fetched when opened (raw, by their blob's hash) into
 * a cache in this process, the front page (a README) shown first, its
 * links followed inside the repo. A tree GitHub cut (ghtree.h) is read
 * further a directory at a time, as they're opened. Nothing goes to disk;
 * all of it is gone when the browse is left. */
#define _GNU_SOURCE

#include "git_internal.h"

#include "base/libc.h"
#include "ghtree.h"
#include "widgets/textview.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define TREE_MAX (96u << 20)    /* the tree's JSON (linux's: ~16 MB) */
#define FILE_MAX (8u << 20)     /* a file bigger isn't fetched */
#define CACHE_BYTES (64u << 20) /* the files kept, at most */
#define CACHE_N 64
#define HIST_N 32

int g_gh_browse;

static char g_b_repo[256], g_b_branch[256];
static CTUI_WM_GH_TREE g_tree;
static CTUI_WM_GIT_JOB g_tree_job = {.fd = -1, .err_fd = -1};
static CTUI_WM_GIT_JOB g_file_job = {.fd = -1, .err_fd = -1};
static int g_tree_loading;
static char g_tree_err[512];
/* a directory GitHub's cut tree left unread, being listed ("" the top) */
static CTUI_WM_GIT_JOB g_dir_job = {.fd = -1, .err_fd = -1};
static char g_dir_path[4096];
static int g_dir_running;
static char g_pending[4096]; /* a link's path waiting for that, "" = none */

/* the tree's rows (ghtree.h's), the cursor */
static int *g_trows;
static int g_ntrows, g_sel, g_scroll, g_tree_page;
static char g_find[256]; /* "" = the tree, else the files matching */
static int g_focus;      /* 0 the tree, 1 the file */

/* the file: shown, being fetched (-1 = none), or why not */
static int g_shown = -1, g_fetching = -1;
static char g_file_msg[512];
static int g_file_msg_error;
static int g_kind = -1; /* CTUI_WM_GH_SHOW_* of what's shown */
static CTUI_TEXTVIEW g_tv;
static char *g_hist[HIST_N]; /* the files shown before (paths): Backspace */
static int g_nhist;

/* the files fetched, by blob hash; the shown one's bytes are the
 * textview's, so it's never the one dropped */
typedef struct {
  char sha[41];
  char *data;
  size_t len;
  unsigned long use;
} CACHED;
static CACHED g_cache[CACHE_N];
static size_t g_cache_bytes;
static unsigned long g_tick;

static char g_find_text[256];
static CTUI_ENTRY g_find_entry = {.buf = g_find_text,
                                  .cap = sizeof g_find_text,
                                  .placeholder = "words in the path"};

static const CTUI_WM_GH_ENTRY *entry(int i) {
  return i >= 0 && i < g_tree.count ? &g_tree.e[i] : NULL;
}

static int sel_entry(void) {
  return g_sel >= 0 && g_sel < g_ntrows ? g_trows[g_sel] : -1;
}

/* --- the cache --- */

static CACHED *cache_get(const char *sha) {
  for (int i = 0; i < CACHE_N; i++) {
    if (g_cache[i].data && !strcmp(g_cache[i].sha, sha)) {
      g_cache[i].use = ++g_tick;
      return &g_cache[i];
    }
  }
  return NULL;
}

/* data (malloc'd, len bytes) kept under sha, the least used ones dropped
 * to make room */
static CACHED *cache_put(const char *sha, char *data, size_t len) {
  const CTUI_WM_GH_ENTRY *shown = entry(g_shown);
  for (;;) {
    int free_slot = -1, lru = -1;
    for (int i = 0; i < CACHE_N; i++) {
      if (!g_cache[i].data) {
        free_slot = free_slot < 0 ? i : free_slot;
      } else if ((!shown || strcmp(g_cache[i].sha, shown->sha)) &&
                 (lru < 0 || g_cache[i].use < g_cache[lru].use)) {
        lru = i;
      }
    }
    if (free_slot >= 0 && g_cache_bytes + len <= CACHE_BYTES) {
      CACHED *c = &g_cache[free_slot];
      snprintf(c->sha, sizeof c->sha, "%s", sha);
      c->data = data;
      c->len = len;
      c->use = ++g_tick;
      g_cache_bytes += len;
      return c;
    }
    if (lru < 0) {
      free(data); /* nothing left to drop */
      return NULL;
    }
    g_cache_bytes -= g_cache[lru].len;
    free(g_cache[lru].data);
    g_cache[lru] = (CACHED){0};
  }
}

static void cache_free(void) {
  for (int i = 0; i < CACHE_N; i++) {
    free(g_cache[i].data);
    g_cache[i] = (CACHED){0};
  }
  g_cache_bytes = 0;
}

/* --- the tree's rows --- */

static void rows_update(void) {
  int *r = realloc(g_trows, (g_tree.count ? g_tree.count : 1) * sizeof *r);
  if (!r) {
    return;
  }
  g_trows = r;
  g_ntrows = ctui_wm_gh_tree_rows(&g_tree, g_find, g_trows);
  if (g_sel >= g_ntrows) {
    g_sel = g_ntrows - 1;
  }
  if (g_sel < 0) {
    g_sel = 0;
  }
}

/* the cursor onto entry i, its directories opened (the filter left if i
 * isn't among what it found) */
static void select_entry(int i) {
  if (!entry(i)) {
    return;
  }
  ctui_wm_gh_tree_reveal(&g_tree, i);
  rows_update();
  for (int pass = 0; pass < 2; pass++) {
    for (int r = 0; r < g_ntrows; r++) {
      if (g_trows[r] == i) {
        g_sel = r;
        return;
      }
    }
    g_find[0] = '\0';
    rows_update();
  }
}

/* --- the file --- */

static void file_clear(void) {
  ctui_wm_page_clear(ctui_wm_git_web_readme());
  ctui_textview_free(&g_tv);
  g_kind = -1;
  g_file_msg[0] = '\0';
  g_file_msg_error = 0;
}

static void file_msg(int error, const char *fmt, ...)
    __attribute__((format(printf, 2, 3)));
static void file_msg(int error, const char *fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(g_file_msg, sizeof g_file_msg, fmt, ap);
  va_end(ap);
  g_file_msg_error = error;
}

static void show(int i, const char *data, size_t len) {
  const CTUI_WM_GH_ENTRY *e = entry(i);
  file_clear();
  g_shown = i;
  g_kind = ctui_wm_gh_show_kind(e->path, data, len);
  if (g_kind == CTUI_WM_GH_SHOW_MD || g_kind == CTUI_WM_GH_SHOW_HTML) {
    /* at its raw file's address: relative pictures come from the repo */
    char url[4096];
    snprintf(url, sizeof url, "https://raw.githubusercontent.com/%s/%s/%s",
             g_b_repo, g_b_branch, e->path);
    if (ctui_wm_page_show(ctui_wm_git_web_readme(), url, data, len,
                          g_kind == CTUI_WM_GH_SHOW_MD
                              ? "text/markdown; charset=utf-8"
                              : "text/html; charset=utf-8") != 0) {
      file_msg(1, "out of memory");
    }
  } else if (g_kind == CTUI_WM_GH_SHOW_BINARY) {
    char size[32];
    ctui_wm_gh_size((long long)(len + 1023) / 1024, size, sizeof size);
    file_msg(0, "A binary file (%s): o opens it on GitHub.", size);
  } else {
    g_tv.wrap = g_kind == CTUI_WM_GH_SHOW_PROSE;
    g_tv.style = &g_sh.style;
    if (ctui_textview_set(&g_tv, data, len) != 0) {
      file_msg(1, "out of memory");
    }
  }
}

static void file_done(CTUI_WM_GIT_JOB *j) {
  int i = g_fetching;
  g_fetching = -1;
  const CTUI_WM_GH_ENTRY *e = entry(i);
  if (j->status != 0 || !e) {
    char msg[512];
    ctui_wm_gh_error(j->err, j->out.s, msg, sizeof msg);
    ctui_wm_git_clear(j);
    if (e) {
      file_clear();
      g_shown = i;
      file_msg(1, "%s", msg[0] ? msg : "gh failed");
    }
    return;
  }
  if (j->cut) {
    ctui_wm_git_clear(j);
    file_clear();
    g_shown = i;
    file_msg(0, "Too big to show here: o opens it on GitHub.");
    return;
  }
  char *data = j->out.s ? j->out.s : strdup("");
  size_t len = j->out.len;
  j->out = (CTUI_BUF){0}; /* the cache's now */
  ctui_wm_git_clear(j);
  const CACHED *c = data ? cache_put(e->sha, data, len) : NULL;
  if (!c) {
    file_clear();
    g_shown = i;
    file_msg(1, "out of memory");
    return;
  }
  show(i, c->data, c->len);
}

/* entry i shown (fetched first unless it's in the cache); push: the file
 * shown before goes on the history */
static void file_open(int i, int push) {
  const CTUI_WM_GH_ENTRY *e = entry(i);
  if (!e || e->type == CTUI_WM_GH_DIR) {
    return;
  }
  if (push && g_shown >= 0 && g_shown != i) {
    if (g_nhist == HIST_N) {
      free(g_hist[0]);
      memmove(g_hist, g_hist + 1, (HIST_N - 1) * sizeof *g_hist);
      g_nhist--;
    }
    if ((g_hist[g_nhist] = strdup(g_tree.e[g_shown].path))) {
      g_nhist++;
    }
  }
  ctui_wm_git_kill(&g_file_job);
  ctui_wm_git_clear(&g_file_job);
  g_fetching = -1;
  if (e->type == CTUI_WM_GH_SUB) {
    file_clear();
    g_shown = i;
    file_msg(0, "A submodule: another repo, at its commit %.10s.", e->sha);
    return;
  }
  if (e->size > (long long)FILE_MAX) {
    char size[32];
    ctui_wm_gh_size(e->size / 1024, size, sizeof size);
    file_clear();
    g_shown = i;
    file_msg(0, "Too big to show here (%s): o opens it on GitHub.", size);
    return;
  }
  const CACHED *c = cache_get(e->sha);
  if (c) {
    show(i, c->data, c->len);
    return;
  }
  char buf[512];
  const char *args[8];
  if (ctui_wm_gh_blob_args(g_b_repo, e->sha, buf, sizeof buf, args) != 0) {
    file_clear();
    g_shown = i;
    file_msg(1, "GitHub sent no hash for it");
    return;
  }
  g_file_job.on_done = file_done;
  g_file_job.out_max = FILE_MAX;
  if (ctui_wm_gh_start(&g_file_job, args) != 0) {
    file_clear();
    g_shown = i;
    file_msg(1, "%s", g_file_job.err);
    return;
  }
  g_fetching = i;
}

/* --- a cut tree read further --- */

static void dir_read(const char *path);
static void reach(const char *path);

/* the entries a merge moves, by path */
typedef struct {
  char *shown, *fetching, *sel;
} SPOT;

static void spot_save(SPOT *sp) {
  const CTUI_WM_GH_ENTRY *a = entry(g_shown), *b = entry(g_fetching),
                         *c = entry(sel_entry());
  sp->shown = a ? strdup(a->path) : NULL;
  sp->fetching = b ? strdup(b->path) : NULL;
  sp->sel = c ? strdup(c->path) : NULL;
}

static void spot_restore(SPOT *sp) {
  g_shown = sp->shown ? ctui_wm_gh_tree_find(&g_tree, sp->shown) : -1;
  g_fetching = sp->fetching ? ctui_wm_gh_tree_find(&g_tree, sp->fetching) : -1;
  rows_update();
  if (sp->sel) {
    select_entry(ctui_wm_gh_tree_find(&g_tree, sp->sel));
  }
  free(sp->shown);
  free(sp->fetching);
  free(sp->sel);
}

static void dir_done(CTUI_WM_GIT_JOB *j) {
  g_dir_running = 0;
  char err[512];
  if (j->status != 0) {
    ctui_wm_gh_error(j->err, j->out.s, err, sizeof err);
    ctui_wm_git_status(1, "GitHub: %s", err[0] ? err : "gh failed");
    ctui_wm_git_clear(j);
    g_pending[0] = '\0';
    return;
  }
  SPOT sp;
  spot_save(&sp);
  int rc = ctui_wm_gh_tree_merge(&g_tree, j->out.s ? j->out.s : "", g_dir_path,
                                 err, sizeof err);
  ctui_wm_git_clear(j);
  spot_restore(&sp);
  ctui_wm_malloc_trim();
  if (rc != 0) {
    ctui_wm_git_status(1, "GitHub's answer: %s", err);
    g_pending[0] = '\0';
    return;
  }
  if (g_pending[0]) {
    char path[sizeof g_pending];
    memcpy(path, g_pending, sizeof path);
    g_pending[0] = '\0';
    reach(path);
  }
}

/* directory path ("" the top) listed and merged into the tree */
static void dir_read(const char *path) {
  int d = path[0] ? ctui_wm_gh_tree_find(&g_tree, path) : -1;
  if (g_dir_running && !strcmp(g_dir_path, path)) {
    return;
  }
  char buf[512];
  const char *args[8];
  if (ctui_wm_gh_tree_args(g_b_repo, d >= 0 ? g_tree.e[d].sha : NULL, 0, buf,
                           sizeof buf, args) != 0) {
    ctui_wm_git_status(1, "GitHub sent no hash for %s", path);
    return;
  }
  ctui_wm_git_kill(&g_dir_job);
  ctui_wm_git_clear(&g_dir_job);
  snprintf(g_dir_path, sizeof g_dir_path, "%s", path);
  g_dir_job.on_done = dir_done;
  g_dir_job.out_max = TREE_MAX;
  g_dir_running = ctui_wm_gh_start(&g_dir_job, args) == 0;
  if (!g_dir_running) {
    ctui_wm_git_status(1, "%s", g_dir_job.err);
  }
}

/* directory i opened (read first if GitHub's cut left it unread) or
 * closed */
static void dir_open(int i, int open) {
  g_tree.e[i].open = open;
  if (open && g_tree.e[i].unread) {
    dir_read(g_tree.e[i].path);
  }
  rows_update();
}

/* the top's listing still to come: a cut tree's */
static int top_unread(void) {
  return g_tree.truncated && g_dir_running && !g_dir_path[0];
}

/* path's entry shown (a directory opened, a file opened); in a cut tree
 * the directory it'd be in read first */
static void reach(const char *path) {
  int i = path[0] ? ctui_wm_gh_tree_find(&g_tree, path)
                  : ctui_wm_gh_tree_front(&g_tree);
  const CTUI_WM_GH_ENTRY *e = entry(i);
  if (!e) {
    /* the nearest directory above it that's there: unread, read it */
    char dir[4096];
    snprintf(dir, sizeof dir, "%s", path);
    int d = -1;
    for (char *p = strrchr(dir, '/'); p && d < 0; p = strrchr(dir, '/')) {
      *p = '\0';
      d = ctui_wm_gh_tree_find(&g_tree, dir);
    }
    if (d >= 0 ? g_tree.e[d].unread : top_unread()) {
      snprintf(g_pending, sizeof g_pending, "%s", path);
      if (d >= 0) {
        ctui_wm_gh_tree_reveal(&g_tree, d);
        dir_open(d, 1);
      }
      ctui_wm_git_status(0, "reading %s…",
                         d >= 0 ? g_tree.e[d].path : "the top");
      return;
    }
    ctui_wm_git_status(1, "not in the repo: %s", path);
    return;
  }
  select_entry(i);
  if (e->type == CTUI_WM_GH_DIR) {
    dir_open(i, 1);
    g_focus = 0;
  } else {
    file_open(i, 1);
    g_focus = e->type != CTUI_WM_GH_SUB;
  }
}

/* the cursor's file opened; a directory opened or closed */
static void activate(int focus) {
  int i = sel_entry();
  const CTUI_WM_GH_ENTRY *e = entry(i);
  if (!e) {
    return;
  }
  if (e->type == CTUI_WM_GH_DIR) {
    dir_open(i, !e->open);
    return;
  }
  file_open(i, 1);
  g_focus = focus && e->type != CTUI_WM_GH_SUB;
}

/* --- the tree --- */

static void tree_done(CTUI_WM_GIT_JOB *j) {
  g_tree_loading = 0;
  if (j->status != 0 || j->cut) {
    char msg[512];
    ctui_wm_gh_error(j->err, j->out.s, msg, sizeof msg);
    snprintf(g_tree_err, sizeof g_tree_err, "%s",
             j->cut   ? "the tree is too big to read here"
             : msg[0] ? msg
                      : "gh failed");
    ctui_wm_git_clear(j);
    return;
  }
  char err[256];
  int rc =
      ctui_wm_gh_tree_parse(j->out.s ? j->out.s : "", &g_tree, err, sizeof err);
  ctui_wm_git_clear(j);
  if (rc != 0) {
    snprintf(g_tree_err, sizeof g_tree_err, "GitHub's answer: %s", err);
    return;
  }
  ctui_logf(E_DBG, "[CTUI_WM:GIT] GitHub: %s's tree, %d entries", g_b_repo,
            g_tree.count);
  rows_update();
  ctui_wm_malloc_trim(); /* the JSON's parse was most of the peak */
  if (g_tree.truncated) {
    dir_read(""); /* what the cut left out at the top */
  }
  int front = ctui_wm_gh_tree_front(&g_tree);
  if (front >= 0) {
    select_entry(front);
    file_open(front, 0);
    g_focus = 1;
  }
}

void ctui_wm_git_ghb_close(void) {
  ctui_wm_git_kill(&g_tree_job);
  ctui_wm_git_clear(&g_tree_job);
  ctui_wm_git_kill(&g_file_job);
  ctui_wm_git_clear(&g_file_job);
  ctui_wm_git_kill(&g_dir_job);
  ctui_wm_git_clear(&g_dir_job);
  g_dir_running = 0;
  g_pending[0] = '\0';
  file_clear();
  cache_free();
  while (g_nhist) {
    free(g_hist[--g_nhist]);
  }
  ctui_wm_gh_tree_free(&g_tree);
  free(g_trows);
  g_trows = NULL;
  g_ntrows = g_sel = g_scroll = 0;
  g_shown = g_fetching = -1;
  g_find[0] = g_tree_err[0] = '\0';
  g_tree_loading = g_focus = 0;
  g_gh_browse = 0;
}

void ctui_wm_git_ghb_open(const CTUI_WM_GH_REPO *r) {
  ctui_wm_git_ghb_close();
  snprintf(g_b_repo, sizeof g_b_repo, "%s", r->full_name);
  snprintf(g_b_branch, sizeof g_b_branch, "%s",
           r->default_branch ? r->default_branch : "HEAD");
  g_gh_browse = 1;
  char buf[512];
  const char *args[8];
  if (ctui_wm_gh_tree_args(g_b_repo, NULL, 1, buf, sizeof buf, args) != 0) {
    snprintf(g_tree_err, sizeof g_tree_err, "not a repo's name: %s", g_b_repo);
    return;
  }
  g_tree_job.on_done = tree_done;
  g_tree_job.out_max = TREE_MAX;
  if (ctui_wm_gh_start(&g_tree_job, args) != 0) {
    snprintf(g_tree_err, sizeof g_tree_err, "%s", g_tree_job.err);
    return;
  }
  g_tree_loading = 1;
}

/* --- links --- */

static void follow(const char *url) {
  const CTUI_WM_GH_ENTRY *from = entry(g_shown);
  char path[4096];
  int rc =
      ctui_wm_gh_link(g_b_repo, from ? from->path : "", url, path, sizeof path);
  if (rc == 0) {
    ctui_wm_git_gh_web(url);
    return;
  }
  if (rc < 0) {
    ctui_wm_git_status(0, "%s: a place in this page (not followed)", url);
    return;
  }
  reach(path);
}

static void back(void) {
  if (!g_nhist) {
    ctui_wm_git_status(0, "nothing before this file");
    return;
  }
  char *path = g_hist[--g_nhist];
  int i = ctui_wm_gh_tree_find(&g_tree, path);
  free(path);
  select_entry(i);
  file_open(i, 0);
}

/* the page on github.com of what the focus is on */
static void web_url(char *out, size_t cap) {
  const CTUI_WM_GH_ENTRY *e = entry(g_focus ? g_shown : sel_entry());
  ctui_wm_gh_web_url(g_b_repo, g_b_branch, e ? e->path : "",
                     e && e->type == CTUI_WM_GH_DIR, out, cap);
}

static void find_ask(void) {
  g_dlg_kind = DLG_FIND;
  ctui_entry_set(&g_find_entry, g_find);
  g_dlg.title = "Find a file";
  g_dlg.text = "Files whose path has these words (any case).";
  g_dlg.buttons[0] = "Find";
  g_dlg.buttons[1] = "Clear";
  g_dlg.buttons[2] = "Cancel";
  g_dlg.button_count = 3;
  g_dlg.width = 56;
  g_dlg.entry = &g_find_entry;
  g_dlg.focus = 0;
  g_dlg.open = 1;
}

void ctui_wm_git_ghb_found(int pick) {
  if (pick != 0 && pick != 1) {
    return;
  }
  snprintf(g_find, sizeof g_find, "%s", pick == 0 ? g_find_text : "");
  int keep = sel_entry();
  g_sel = 0;
  rows_update();
  if (!g_find[0]) {
    select_entry(keep); /* back in the tree where the cursor was */
  }
  g_focus = 0;
  if (g_find[0] && !g_ntrows) {
    ctui_wm_git_status(0, "no file's path has %s", g_find);
  }
}

/* --- drawing --- */

static int split_w(int w) { return w < 60 ? 0 : ctui_wm_git_st_list_w(w); }

static void tree_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  const CTUI_STYLE *st = &g_sh.style;
  g_tree_page = self->h;
  if (g_sel < g_scroll) {
    g_scroll = g_sel;
  } else if (g_sel >= g_scroll + self->h) {
    g_scroll = g_sel - self->h + 1;
  }
  for (int r = 0; r < self->h && g_scroll + r < g_ntrows; r++) {
    int row = g_scroll + r, i = g_trows[row];
    const CTUI_WM_GH_ENTRY *e = &g_tree.e[i];
    int sel = row == g_sel;
    unsigned char bg = sel ? (g_focus ? st->dim_fg : st->sel_bg) : st->bg;
    unsigned char fg = sel                          ? st->sel_fg
                       : i == g_shown               ? st->mark_fg
                       : e->type == CTUI_WM_GH_DIR  ? st->title_fg
                       : e->type == CTUI_WM_GH_FILE ? st->fg
                                                    : st->dim_fg;
    if (sel) {
      for (int c = 0; c < self->w; c++) {
        ctui_widget_putc(self, comp, r, c, ' ', fg, bg);
      }
    }
    int x = g_find[0] ? 1 : 1 + 2 * e->depth;
    if (e->type == CTUI_WM_GH_DIR) {
      ctui_wm_appshell_picto(self, comp, r, x, 2, CTUI_LOOK_PICTO_EXPANDER,
                             e->open, 1, 0, -1,
                             e->open ? "\xe2\x96\xbe" : "\xe2\x96\xb8",
                             sel ? fg : st->dim_fg, bg);
    }
    x += 2;
    char size[32] = "";
    if (e->type == CTUI_WM_GH_FILE && e->size >= 1024 && self->w >= 30) {
      ctui_wm_gh_size((e->size + 1023) / 1024, size, sizeof size);
    } else if (e->type == CTUI_WM_GH_FILE && e->size >= 0 && self->w >= 30) {
      snprintf(size, sizeof size, "%lld B", e->size);
    }
    int sw = size[0] ? ctui_utf8_width(size) + 1 : 0;
    char name[4200];
    snprintf(name, sizeof name, "%s%s", g_find[0] ? e->path : e->path + e->name,
             e->type == CTUI_WM_GH_LINK  ? " \xe2\x86\x97"
             : e->type == CTUI_WM_GH_SUB ? " @"
                                         : "");
    int room = self->w - x - sw - (sw ? 1 : 0);
    if (room <= 0) {
      continue;
    }
    /* a found file's long path shows its end: the name */
    const char *s = name;
    if (g_find[0]) {
      while (ctui_utf8_width(s) > room && *s) {
        int used = ctui_utf8_decode(s, &(uint32_t){0});
        s += used > 0 ? used : 1;
      }
      if (s != name && room > 1) {
        ctui_widget_puts_cut(self, comp, r, x, "…", 1, st->dim_fg, bg);
        x++, room--;
        s += ctui_utf8_decode(s, &(uint32_t){0});
      }
    }
    ctui_widget_puts_cut(self, comp, r, x, s, room, fg, bg);
    if (sw && self->w - sw + 1 > x) {
      ctui_widget_puts(self, comp, r, self->w - sw, size, sel ? fg : st->dim_fg,
                       bg);
    }
  }
}

/* text wrapped at spaces from row 1 */
static void note(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp, const char *text,
                 unsigned char fg) {
  const char *p = text;
  for (int row = 1; *p && row < self->h && self->w > 2;) {
    size_t n = ctui_utf8_prefix(p, self->w - 2, NULL);
    if (p[n]) {
      size_t sp = n;
      while (sp > 0 && p[sp] != ' ') {
        sp--;
      }
      n = sp > 0 ? sp : n;
    }
    ctui_widget_puts_n(self, comp, row++, 1, p, n, fg, g_sh.style.bg);
    p += n;
    p += strspn(p, " ");
  }
}

static void file_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  const CTUI_STYLE *st = &g_sh.style;
  const CTUI_WM_GH_ENTRY *f = entry(g_fetching);
  if (f) {
    char t[4200];
    snprintf(t, sizeof t, "fetching %s…", f->path);
    note(self, comp, t, st->dim_fg);
  } else if (g_file_msg[0]) {
    note(self, comp, g_file_msg, g_file_msg_error ? st->error_fg : st->dim_fg);
  } else if (g_kind == CTUI_WM_GH_SHOW_MD || g_kind == CTUI_WM_GH_SHOW_HTML) {
    ctui_wm_git_web_draw(ctui_wm_git_web_readme(), self, comp);
    return;
  }
  ctui_wm_git_web_hide();
  if (f || g_file_msg[0]) {
    /* said above */
  } else if (g_kind >= 0) {
    CTUI_WIDGET t = *self;
    t.widget_data = &g_tv;
    ctui_textview_render(&t, comp);
  } else if (g_tree.count) {
    note(self, comp,
         "No README here: Enter on a file shows it, f finds one by name.",
         st->dim_fg);
  }
}

/* self's columns from x on, as a widget of its own */
static CTUI_WIDGET right_of(const CTUI_WIDGET *self, int x) {
  CTUI_WIDGET r = *self;
  r.x += x;
  r.w -= x;
  if (r.buf) {
    r.buf += x;
  }
  return r;
}

void ctui_wm_git_ghb_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  const CTUI_STYLE *st = &g_sh.style;
  if (g_tree_err[0]) {
    note(self, comp, g_tree_err, st->error_fg);
    return;
  }
  if (g_tree_loading) {
    char t[400];
    snprintf(t, sizeof t, "reading %s's tree…", g_b_repo);
    note(self, comp, t, st->dim_fg);
    return;
  }
  int lw = split_w(self->w);
  if (!lw) { /* narrow: the focused pane alone */
    if (g_focus) {
      file_render(self, comp);
    } else {
      tree_render(self, comp);
    }
    return;
  }
  CTUI_WIDGET l = *self; /* narrower: its buffer is still self's */
  l.w = lw;
  tree_render(&l, comp);
  if (!ctui_wm_appshell_splitter(self, comp, 0, lw, self->h, st->bg)) {
    for (int r = 0; r < self->h; r++) {
      ctui_widget_putc(self, comp, r, lw, 0x2502, st->dim_fg, st->bg);
    }
  }
  CTUI_WIDGET f = right_of(self, lw + 1);
  file_render(&f, comp);
}

const char *ctui_wm_git_ghb_path(void) {
  const CTUI_WM_GH_ENTRY *e = entry(g_fetching >= 0 ? g_fetching : g_shown);
  return e ? e->path : NULL;
}

void ctui_wm_git_ghb_right(char *out, size_t cap) {
  if (g_tree_loading || g_tree_err[0]) {
    snprintf(out, cap, "%s", g_tree_loading ? "reading…" : "");
    return;
  }
  char size[32];
  ctui_wm_gh_size(g_tree.bytes / 1024, size, sizeof size);
  if (g_dir_running) {
    snprintf(out, cap, "reading %s…", g_dir_path[0] ? g_dir_path : "the top");
  } else if (g_find[0]) {
    snprintf(out, cap, "%d found \xc2\xb7 %d files", g_ntrows, g_tree.files);
  } else {
    snprintf(out, cap, "%d file%s \xc2\xb7 %s%s", g_tree.files,
             g_tree.files == 1 ? "" : "s", size,
             g_tree.truncated ? " \xc2\xb7 cut by GitHub" : "");
  }
}

const char *ctui_wm_git_ghb_hint(void) {
  if (g_focus &&
      (g_kind == CTUI_WM_GH_SHOW_MD || g_kind == CTUI_WM_GH_SHOW_HTML)) {
    return "\xe2\x86\x91\xe2\x86\x93 scroll \xc2\xb7 [ ] link \xc2\xb7 Enter "
           "follow \xc2\xb7 Backspace back \xc2\xb7 o web \xc2\xb7 y URL "
           "\xc2\xb7 Esc files";
  }
  if (g_focus) {
    return "\xe2\x86\x91\xe2\x86\x93 scroll \xc2\xb7 \xe2\x86\x90\xe2\x86\x92 "
           "sideways \xc2\xb7 Backspace back \xc2\xb7 o web \xc2\xb7 y URL "
           "\xc2\xb7 Esc files";
  }
  return "Enter open \xc2\xb7 \xe2\x86\x90\xe2\x86\x92 fold \xc2\xb7 f find "
         "\xc2\xb7 c clone "
         "\xc2\xb7 Backspace back \xc2\xb7 o web \xc2\xb7 y URL \xc2\xb7 Esc "
         "card";
}

/* --- keys and mouse --- */

static void move(int to) {
  g_sel = to >= g_ntrows ? g_ntrows - 1 : to;
  g_sel = g_sel < 0 ? 0 : g_sel;
}

static int tree_key(const CTUI_KEYPRESS_EVENT_DATA *kp) {
  int page = g_tree_page > 1 ? g_tree_page - 1 : 1;
  int i = sel_entry();
  const CTUI_WM_GH_ENTRY *e = entry(i);
  switch (kp->type) {
  case CTUI_KEY_UP:
    move(g_sel - 1);
    return 1;
  case CTUI_KEY_DOWN:
    move(g_sel + 1);
    return 1;
  case CTUI_KEY_PGUP:
    move(g_sel - page);
    return 1;
  case CTUI_KEY_PGDN:
    move(g_sel + page);
    return 1;
  case CTUI_KEY_HOME:
    move(0);
    return 1;
  case CTUI_KEY_END:
    move(g_ntrows - 1);
    return 1;
  case CTUI_KEY_ENTER:
    activate(1);
    return 1;
  case CTUI_KEY_RIGHT:
    if (e && e->type == CTUI_WM_GH_DIR && !g_find[0]) {
      if (!e->open) {
        dir_open(i, 1);
      } else if (e->span) {
        move(g_sel + 1);
      }
    } else {
      activate(1);
    }
    return 1;
  case CTUI_KEY_LEFT:
    if (g_find[0] || !e) {
      return 1;
    }
    if (e->type == CTUI_WM_GH_DIR && e->open) {
      dir_open(i, 0);
    } else if (e->parent >= 0) {
      select_entry(e->parent);
    }
    return 1;
  case CTUI_KEY_CHAR:
    if (kp->ch == ' ') {
      activate(0);
      return 1;
    }
    break;
  default:
    break;
  }
  return 0;
}

static int file_key(const CTUI_KEYPRESS_EVENT_DATA *kp) {
  int markup = g_kind == CTUI_WM_GH_SHOW_MD || g_kind == CTUI_WM_GH_SHOW_HTML;
  if (markup && kp->type == CTUI_KEY_CHAR && (kp->ch == ']' || kp->ch == '[')) {
    ctui_wm_markup_view_select(&ctui_wm_git_web_readme()->view,
                               kp->ch == ']' ? 1 : -1);
    return 1;
  }
  if (markup && kp->type == CTUI_KEY_ENTER) {
    const char *url = ctui_wm_markup_view_link(&ctui_wm_git_web_readme()->view);
    if (url) {
      follow(url);
    }
    return 1;
  }
  if (markup) {
    return ctui_wm_markup_view_key(&ctui_wm_git_web_readme()->view, kp);
  }
  if (g_kind >= 0 && !g_file_msg[0]) {
    return ctui_textview_key(&g_tv, kp);
  }
  return 0;
}

int ctui_wm_git_ghb_key(const CTUI_KEYPRESS_EVENT_DATA *kp) {
  if (kp->type == CTUI_KEY_ESC) {
    if (g_focus) {
      g_focus = 0;
    } else if (g_find[0]) {
      ctui_wm_git_ghb_found(1);
    } else {
      ctui_wm_git_ghb_close(); /* back to the card */
    }
    return 1;
  }
  if (kp->type == CTUI_KEY_CHAR) {
    char url[4600];
    switch (kp->ch) {
    case 0x7f:
    case 0x08:
      back();
      return 1;
    case 'o':
      web_url(url, sizeof url);
      ctui_wm_git_gh_web(url);
      return 1;
    case 'y':
      web_url(url, sizeof url);
      ctui_wm_git_clip(url);
      ctui_wm_git_status(0, "copied %s", url);
      return 1;
    case 'f':
      if (g_tree.count) {
        find_ask();
      }
      return 1;
    }
  }
  if (!g_tree.count) {
    return 0;
  }
  if (g_focus && split_w(g_body_w.w) == 0 && kp->type == CTUI_KEY_LEFT &&
      (g_kind != CTUI_WM_GH_SHOW_TEXT || g_tv.hscroll == 0)) {
    g_focus = 0; /* narrow: back to the tree */
    return 1;
  }
  return g_focus ? file_key(kp) : tree_key(kp);
}

int ctui_wm_git_ghb_mouse(const CTUI_MOUSE_EVENT_DATA *m) {
  if (!g_tree.count) {
    return 0;
  }
  int lw = split_w(g_body_w.w);
  int in_tree = ctui_scrollbar_held(m) ? 0 /* the file's bar is held */
                : lw                   ? m->col < g_body_w.x + lw
                                       : !g_focus;
  int wheel = m->action == CTUI_MOUSE_SCROLL_UP     ? -3
              : m->action == CTUI_MOUSE_SCROLL_DOWN ? 3
                                                    : 0;
  if (in_tree) {
    int row = g_scroll + m->row - g_body_w.y;
    if (wheel) {
      move(g_sel + wheel);
    } else if (m->action == CTUI_MOUSE_PRESS && m->button == 0 &&
               row < g_ntrows) {
      int again = row == g_sel;
      g_focus = 0;
      g_sel = row;
      const CTUI_WM_GH_ENTRY *e = entry(g_trows[row]);
      int x = m->col - g_body_w.x;
      int on_fold =
          e->type == CTUI_WM_GH_DIR && !g_find[0] && x <= 2 * e->depth + 2;
      if (again || on_fold || e->type != CTUI_WM_GH_DIR) {
        activate(0);
      }
    } else {
      return 0;
    }
    return 1;
  }
  CTUI_WIDGET f = lw ? right_of(&g_body_w, lw + 1) : g_body_w;
  if (m->action == CTUI_MOUSE_PRESS && m->button == 0) {
    g_focus = 1;
  }
  if (g_kind == CTUI_WM_GH_SHOW_MD || g_kind == CTUI_WM_GH_SHOW_HTML) {
    if (ctui_wm_markup_view_mouse(&ctui_wm_git_web_readme()->view, &f, m) ==
        2) {
      const char *url =
          ctui_wm_markup_view_link(&ctui_wm_git_web_readme()->view);
      if (url) {
        follow(url);
      }
    }
    return 1;
  }
  if (g_kind >= 0 && !g_file_msg[0]) {
    ctui_textview_mouse(&g_tv, &f, m);
  }
  return 1;
}
