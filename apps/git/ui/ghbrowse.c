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
#define CACHE_N GIT_CACHE_N
#define HIST_N GIT_HIST_N

/* the files fetched, by blob hash; the shown one's bytes are the
 * textview's, so it's never the one dropped */
typedef GIT_CACHED CACHED;

/* the state's starting values (main.c's ui_init()) */
void ctui_wm_git_ghb_init(GIT_UI *ui) {
  ui->ghb.tree_job = ui->ghb.file_job = ui->ghb.dir_job =
      (CTUI_WM_GIT_JOB){.fd = -1, .err_fd = -1};
  ui->ghb.shown = ui->ghb.fetching = ui->ghb.kind = -1;
  ui->ghb.find_entry = (CTUI_ENTRY){.buf = ui->ghb.find_text,
                                    .cap = sizeof ui->ghb.find_text,
                                    .placeholder = "words in the path"};
}

static const CTUI_WM_GH_ENTRY *entry(GIT_UI *ui, int i) {
  return i >= 0 && i < ui->ghb.tree.count ? &ui->ghb.tree.e[i] : NULL;
}

static int sel_entry(GIT_UI *ui) {
  return ui->ghb.sel >= 0 && ui->ghb.sel < ui->ghb.ntrows
             ? ui->ghb.trows[ui->ghb.sel]
             : -1;
}

/* --- the cache --- */

static CACHED *cache_get(GIT_UI *ui, const char *sha) {
  for (int i = 0; i < CACHE_N; i++) {
    if (ui->ghb.cache[i].data && !strcmp(ui->ghb.cache[i].sha, sha)) {
      ui->ghb.cache[i].use = ++ui->ghb.tick;
      return &ui->ghb.cache[i];
    }
  }

  return NULL;
}

/* data (malloc'd, len bytes) kept under sha, the least used ones dropped
 * to make room */
static CACHED *cache_put(GIT_UI *ui, const char *sha, char *data, size_t len) {
  const CTUI_WM_GH_ENTRY *shown = entry(ui, ui->ghb.shown);
  for (;;) {
    int free_slot = -1;
    int lru = -1;

    for (int i = 0; i < CACHE_N; i++) {
      if (!ui->ghb.cache[i].data) {
        free_slot = free_slot < 0 ? i : free_slot;
      }

      else if ((!shown || strcmp(ui->ghb.cache[i].sha, shown->sha)) &&
               (lru < 0 || ui->ghb.cache[i].use < ui->ghb.cache[lru].use)) {
        lru = i;
      }
    }

    if (free_slot >= 0 && ui->ghb.cache_bytes + len <= CACHE_BYTES) {
      CACHED *cached = &ui->ghb.cache[free_slot];
      snprintf(cached->sha, sizeof cached->sha, "%s", sha);
      cached->data = data;
      cached->len = len;
      cached->use = ++ui->ghb.tick;
      ui->ghb.cache_bytes += len;

      return cached;
    }

    if (lru < 0) {
      free(data); /* nothing left to drop */
      return NULL;
    }

    ui->ghb.cache_bytes -= ui->ghb.cache[lru].len;
    free(ui->ghb.cache[lru].data);
    ui->ghb.cache[lru] = (CACHED){0};
  }
}

static void cache_free(GIT_UI *ui) {
  for (int i = 0; i < CACHE_N; i++) {
    free(ui->ghb.cache[i].data);
    ui->ghb.cache[i] = (CACHED){0};
  }

  ui->ghb.cache_bytes = 0;
}

/* --- the tree's rows --- */

static void rows_update(GIT_UI *ui) {
  int *rows =
      realloc(ui->ghb.trows,
              (ui->ghb.tree.count ? ui->ghb.tree.count : 1) * sizeof *rows);
  if (!rows) {
    return;
  }

  ui->ghb.trows = rows;
  ui->ghb.ntrows =
      ctui_wm_gh_tree_rows(&ui->ghb.tree, ui->ghb.find, ui->ghb.trows);

  if (ui->ghb.sel >= ui->ghb.ntrows) {
    ui->ghb.sel = ui->ghb.ntrows - 1;
  }

  if (ui->ghb.sel < 0) {
    ui->ghb.sel = 0;
  }
}

/* the cursor onto entry i, its directories opened (the filter left if i
 * isn't among what it found) */
static void select_entry(GIT_UI *ui, int i) {
  if (!entry(ui, i)) {
    return;
  }

  ctui_wm_gh_tree_reveal(&ui->ghb.tree, i);
  rows_update(ui);

  for (int pass = 0; pass < 2; pass++) {
    for (int r = 0; r < ui->ghb.ntrows; r++) {
      if (ui->ghb.trows[r] == i) {
        ui->ghb.sel = r;
        return;
      }
    }

    ui->ghb.find[0] = '\0';
    rows_update(ui);
  }
}

/* --- the file --- */

static void file_clear(GIT_UI *ui) {
  ctui_wm_page_clear(ctui_wm_git_web_readme(ui));
  ctui_textview_free(&ui->ghb.tv);
  ui->ghb.kind = -1;
  ui->ghb.file_msg[0] = '\0';
  ui->ghb.file_msg_error = 0;
}

static void file_msg(GIT_UI *ui, int error, const char *fmt, ...)
    __attribute__((format(printf, 3, 4)));
static void file_msg(GIT_UI *ui, int error, const char *fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(ui->ghb.file_msg, sizeof ui->ghb.file_msg, fmt, ap);
  va_end(ap);
  ui->ghb.file_msg_error = error;
}

static void show(GIT_UI *ui, int i, const char *data, size_t len) {
  const CTUI_WM_GH_ENTRY *gh_entry = entry(ui, i);
  file_clear(ui);
  ui->ghb.shown = i;
  ui->ghb.kind = ctui_wm_gh_show_kind(gh_entry->path, data, len);

  if (ui->ghb.kind == CTUI_WM_GH_SHOW_MD ||
      ui->ghb.kind == CTUI_WM_GH_SHOW_HTML) {
    /* at its raw file's address: relative pictures come from the repo */
    char url[4096];
    snprintf(url, sizeof url, "https://raw.githubusercontent.com/%s/%s/%s",
             ui->ghb.repo, ui->ghb.branch, gh_entry->path);

    if (ctui_wm_page_show(ctui_wm_git_web_readme(ui), url, data, len,
                          ui->ghb.kind == CTUI_WM_GH_SHOW_MD
                              ? "text/markdown; charset=utf-8"
                              : "text/html; charset=utf-8") != 0) {
      file_msg(ui, 1, "out of memory");
    }
  }

  else if (ui->ghb.kind == CTUI_WM_GH_SHOW_BINARY) {
    char size[32];
    ctui_wm_gh_size((long long)(len + 1023) / 1024, size, sizeof size);
    file_msg(ui, 0, "A binary file (%s): o opens it on GitHub.", size);
  }

  else {
    ui->ghb.tv.wrap = ui->ghb.kind == CTUI_WM_GH_SHOW_PROSE;
    ui->ghb.tv.style = &ui->sh.style;

    if (ctui_textview_set(&ui->ghb.tv, data, len) != 0) {
      file_msg(ui, 1, "out of memory");
    }
  }
}

static void file_done(CTUI_WM_GIT_JOB *job) {
  GIT_UI *ui = job->ctx;
  int i = ui->ghb.fetching;
  ui->ghb.fetching = -1;
  const CTUI_WM_GH_ENTRY *gh_entry = entry(ui, i);

  if (job->status != 0 || !gh_entry) {
    char msg[512];
    ctui_wm_gh_error(job->err, job->out.s, msg, sizeof msg);
    ctui_wm_git_clear(job);

    if (gh_entry) {
      file_clear(ui);
      ui->ghb.shown = i;
      file_msg(ui, 1, "%s", msg[0] ? msg : "gh failed");
    }

    return;
  }

  if (job->cut) {
    ctui_wm_git_clear(job);
    file_clear(ui);
    ui->ghb.shown = i;
    file_msg(ui, 0, "Too big to show here: o opens it on GitHub.");

    return;
  }

  char *data = job->out.s ? job->out.s : strdup("");
  size_t len = job->out.len;

  job->out = (CTUI_BUF){0}; /* the cache's now */
  ctui_wm_git_clear(job);
  const CACHED *cached = data ? cache_put(ui, gh_entry->sha, data, len) : NULL;

  if (!cached) {
    file_clear(ui);
    ui->ghb.shown = i;
    file_msg(ui, 1, "out of memory");

    return;
  }

  show(ui, i, cached->data, cached->len);
}

/* entry i shown (fetched first unless it's in the cache); push: the file
 * shown before goes on the history */
static void file_open(GIT_UI *ui, int i, int push) {
  const CTUI_WM_GH_ENTRY *gh_entry = entry(ui, i);
  if (!gh_entry || gh_entry->type == CTUI_WM_GH_DIR) {
    return;
  }

  if (push && ui->ghb.shown >= 0 && ui->ghb.shown != i) {
    if (ui->ghb.nhist == HIST_N) {
      free(ui->ghb.hist[0]);
      memmove(ui->ghb.hist, ui->ghb.hist + 1,
              (HIST_N - 1) * sizeof *ui->ghb.hist);
      ui->ghb.nhist--;
    }

    if ((ui->ghb.hist[ui->ghb.nhist] =
             strdup(ui->ghb.tree.e[ui->ghb.shown].path))) {
      ui->ghb.nhist++;
    }
  }

  ctui_wm_git_kill(&ui->ghb.file_job);
  ctui_wm_git_clear(&ui->ghb.file_job);
  ui->ghb.fetching = -1;

  if (gh_entry->type == CTUI_WM_GH_SUB) {
    file_clear(ui);
    ui->ghb.shown = i;
    file_msg(ui, 0, "A submodule: another repo, at its commit %.10s.",
             gh_entry->sha);

    return;
  }

  if (gh_entry->size > (long long)FILE_MAX) {
    char size[32];
    ctui_wm_gh_size(gh_entry->size / 1024, size, sizeof size);
    file_clear(ui);
    ui->ghb.shown = i;
    file_msg(ui, 0, "Too big to show here (%s): o opens it on GitHub.", size);

    return;
  }

  const CACHED *cached = cache_get(ui, gh_entry->sha);
  if (cached) {
    show(ui, i, cached->data, cached->len);
    return;
  }

  char buf[512];
  const char *args[8];

  if (ctui_wm_gh_blob_args(ui->ghb.repo, gh_entry->sha, buf, sizeof buf,
                           args) != 0) {
    file_clear(ui);
    ui->ghb.shown = i;
    file_msg(ui, 1, "GitHub sent no hash for it");

    return;
  }

  ui->ghb.file_job.on_done = file_done;
  ui->ghb.file_job.ctx = ui;
  ui->ghb.file_job.out_max = FILE_MAX;

  if (ctui_wm_gh_start(&ui->ghb.file_job, args) != 0) {
    file_clear(ui);
    ui->ghb.shown = i;
    file_msg(ui, 1, "%s", ui->ghb.file_job.err);

    return;
  }

  ui->ghb.fetching = i;
}

/* --- a cut tree read further --- */

static void dir_read(GIT_UI *ui, const char *path);
static void reach(GIT_UI *ui, const char *path);

/* the entries a merge moves, by path */
typedef struct {
  char *shown, *fetching, *sel;
} SPOT;

static void spot_save(GIT_UI *ui, SPOT *spot) {
  const CTUI_WM_GH_ENTRY *a = entry(ui, ui->ghb.shown);
  const CTUI_WM_GH_ENTRY *b = entry(ui, ui->ghb.fetching);
  const CTUI_WM_GH_ENTRY *gh_entry = entry(ui, sel_entry(ui));

  spot->shown = a ? strdup(a->path) : NULL;
  spot->fetching = b ? strdup(b->path) : NULL;
  spot->sel = gh_entry ? strdup(gh_entry->path) : NULL;
}

static void spot_restore(GIT_UI *ui, SPOT *spot) {
  ui->ghb.shown =
      spot->shown ? ctui_wm_gh_tree_find(&ui->ghb.tree, spot->shown) : -1;
  ui->ghb.fetching =
      spot->fetching ? ctui_wm_gh_tree_find(&ui->ghb.tree, spot->fetching) : -1;
  rows_update(ui);

  if (spot->sel) {
    select_entry(ui, ctui_wm_gh_tree_find(&ui->ghb.tree, spot->sel));
  }

  free(spot->shown);
  free(spot->fetching);
  free(spot->sel);
}

static void dir_done(CTUI_WM_GIT_JOB *job) {
  GIT_UI *ui = job->ctx;
  ui->ghb.dir_running = 0;
  char err[512];

  if (job->status != 0) {
    ctui_wm_gh_error(job->err, job->out.s, err, sizeof err);
    ctui_wm_git_status(ui, 1, "GitHub: %s", err[0] ? err : "gh failed");
    ctui_wm_git_clear(job);
    ui->ghb.pending[0] = '\0';

    return;
  }

  SPOT spot;
  spot_save(ui, &spot);

  int rc = ctui_wm_gh_tree_merge(&ui->ghb.tree, job->out.s ? job->out.s : "",
                                 ui->ghb.dir_path, err, sizeof err);
  ctui_wm_git_clear(job);
  spot_restore(ui, &spot);
  ctui_wm_malloc_trim();

  if (rc != 0) {
    ctui_wm_git_status(ui, 1, "GitHub's answer: %s", err);
    ui->ghb.pending[0] = '\0';
    return;
  }

  if (ui->ghb.pending[0]) {
    char path[sizeof ui->ghb.pending];
    memcpy(path, ui->ghb.pending, sizeof path);
    ui->ghb.pending[0] = '\0';
    reach(ui, path);
  }
}

/* directory path ("" the top) listed and merged into the tree */
static void dir_read(GIT_UI *ui, const char *path) {
  int found = path[0] ? ctui_wm_gh_tree_find(&ui->ghb.tree, path) : -1;
  if (ui->ghb.dir_running && !strcmp(ui->ghb.dir_path, path)) {
    return;
  }

  char buf[512];
  const char *args[8];

  if (ctui_wm_gh_tree_args(ui->ghb.repo,
                           found >= 0 ? ui->ghb.tree.e[found].sha : NULL, 0,
                           buf, sizeof buf, args) != 0) {
    ctui_wm_git_status(ui, 1, "GitHub sent no hash for %s", path);
    return;
  }

  ctui_wm_git_kill(&ui->ghb.dir_job);
  ctui_wm_git_clear(&ui->ghb.dir_job);
  snprintf(ui->ghb.dir_path, sizeof ui->ghb.dir_path, "%s", path);
  ui->ghb.dir_job.on_done = dir_done;
  ui->ghb.dir_job.ctx = ui;
  ui->ghb.dir_job.out_max = TREE_MAX;
  ui->ghb.dir_running = ctui_wm_gh_start(&ui->ghb.dir_job, args) == 0;

  if (!ui->ghb.dir_running) {
    ctui_wm_git_status(ui, 1, "%s", ui->ghb.dir_job.err);
  }
}

/* directory i opened (read first if GitHub's cut left it unread) or
 * closed */
static void dir_open(GIT_UI *ui, int i, int open) {
  ui->ghb.tree.e[i].open = open;
  if (open && ui->ghb.tree.e[i].unread) {
    dir_read(ui, ui->ghb.tree.e[i].path);
  }

  rows_update(ui);
}

/* the top's listing still to come: a cut tree's */
static int top_unread(GIT_UI *ui) {
  return ui->ghb.tree.truncated && ui->ghb.dir_running && !ui->ghb.dir_path[0];
}

/* path's entry shown (a directory opened, a file opened); in a cut tree
 * the directory it'd be in read first */
static void reach(GIT_UI *ui, const char *path) {
  int i = path[0] ? ctui_wm_gh_tree_find(&ui->ghb.tree, path)
                  : ctui_wm_gh_tree_front(&ui->ghb.tree);
  const CTUI_WM_GH_ENTRY *gh_entry = entry(ui, i);

  if (!gh_entry) {
    /* the nearest directory above it that's there: unread, read it */
    char dir[4096];
    snprintf(dir, sizeof dir, "%s", path);
    int dir_at = -1;

    for (char *cur = strrchr(dir, '/'); cur && dir_at < 0;
         cur = strrchr(dir, '/')) {
      *cur = '\0';
      dir_at = ctui_wm_gh_tree_find(&ui->ghb.tree, dir);
    }

    const CTUI_WM_GH_ENTRY *dir_entry = entry(ui, dir_at);
    if (dir_entry ? dir_entry->unread : top_unread(ui)) {
      snprintf(ui->ghb.pending, sizeof ui->ghb.pending, "%s", path);
      if (dir_at >= 0) {
        ctui_wm_gh_tree_reveal(&ui->ghb.tree, dir_at);
        dir_open(ui, dir_at, 1);
      }

      ctui_wm_git_status(ui, 0, "reading %s…",
                         dir_at >= 0 ? ui->ghb.tree.e[dir_at].path : "the top");
      return;
    }

    ctui_wm_git_status(ui, 1, "not in the repo: %s", path);
    return;
  }

  select_entry(ui, i);
  if (gh_entry->type == CTUI_WM_GH_DIR) {
    dir_open(ui, i, 1);
    ui->ghb.focus = 0;
  }

  else {
    file_open(ui, i, 1);
    ui->ghb.focus = gh_entry->type != CTUI_WM_GH_SUB;
  }
}

/* the cursor's file opened; a directory opened or closed */
static void activate(GIT_UI *ui, int focus) {
  int i = sel_entry(ui);
  const CTUI_WM_GH_ENTRY *gh_entry = entry(ui, i);

  if (!gh_entry) {
    return;
  }

  if (gh_entry->type == CTUI_WM_GH_DIR) {
    dir_open(ui, i, !gh_entry->open);
    return;
  }

  file_open(ui, i, 1);
  ui->ghb.focus = focus && gh_entry->type != CTUI_WM_GH_SUB;
}

/* --- the tree --- */

static void tree_done(CTUI_WM_GIT_JOB *job) {
  GIT_UI *ui = job->ctx;
  ui->ghb.tree_loading = 0;

  if (job->status != 0 || job->cut) {
    char msg[512];
    ctui_wm_gh_error(job->err, job->out.s, msg, sizeof msg);
    snprintf(ui->ghb.tree_err, sizeof ui->ghb.tree_err, "%s",
             job->cut ? "the tree is too big to read here"
             : msg[0] ? msg
                      : "gh failed");
    ctui_wm_git_clear(job);

    return;
  }

  char err[256];
  int rc = ctui_wm_gh_tree_parse(job->out.s ? job->out.s : "", &ui->ghb.tree,
                                 err, sizeof err);

  ctui_wm_git_clear(job);
  if (rc != 0) {
    snprintf(ui->ghb.tree_err, sizeof ui->ghb.tree_err, "GitHub's answer: %s",
             err);
    return;
  }

  ctui_logf(E_DBG, "[CTUI_WM:GIT] GitHub: %s's tree, %d entries", ui->ghb.repo,
            ui->ghb.tree.count);
  rows_update(ui);
  ctui_wm_malloc_trim(); /* the JSON's parse was most of the peak */

  if (ui->ghb.tree.truncated) {
    dir_read(ui, ""); /* what the cut left out at the top */
  }

  int front = ctui_wm_gh_tree_front(&ui->ghb.tree);
  if (front >= 0) {
    select_entry(ui, front);
    file_open(ui, front, 0);
    ui->ghb.focus = 1;
  }
}

void ctui_wm_git_ghb_close(GIT_UI *ui) {
  ctui_wm_git_kill(&ui->ghb.tree_job);
  ctui_wm_git_clear(&ui->ghb.tree_job);
  ctui_wm_git_kill(&ui->ghb.file_job);
  ctui_wm_git_clear(&ui->ghb.file_job);
  ctui_wm_git_kill(&ui->ghb.dir_job);
  ctui_wm_git_clear(&ui->ghb.dir_job);
  ui->ghb.dir_running = 0;
  ui->ghb.pending[0] = '\0';
  file_clear(ui);
  cache_free(ui);

  while (ui->ghb.nhist) {
    free(ui->ghb.hist[--ui->ghb.nhist]);
  }

  ctui_wm_gh_tree_free(&ui->ghb.tree);
  free(ui->ghb.trows);
  ui->ghb.trows = NULL;
  ui->ghb.ntrows = ui->ghb.sel = ui->ghb.scroll = 0;
  ui->ghb.shown = ui->ghb.fetching = -1;
  ui->ghb.find[0] = ui->ghb.tree_err[0] = '\0';
  ui->ghb.tree_loading = ui->ghb.focus = 0;
  ui->gh_browse = 0;
}

void ctui_wm_git_ghb_open(GIT_UI *ui, const CTUI_WM_GH_REPO *gh_repo) {
  ctui_wm_git_ghb_close(ui);
  snprintf(ui->ghb.repo, sizeof ui->ghb.repo, "%s", gh_repo->full_name);
  snprintf(ui->ghb.branch, sizeof ui->ghb.branch, "%s",
           gh_repo->default_branch ? gh_repo->default_branch : "HEAD");
  ui->gh_browse = 1;
  char buf[512];
  const char *args[8];

  if (ctui_wm_gh_tree_args(ui->ghb.repo, NULL, 1, buf, sizeof buf, args) != 0) {
    snprintf(ui->ghb.tree_err, sizeof ui->ghb.tree_err, "not a repo's name: %s",
             ui->ghb.repo);
    return;
  }

  ui->ghb.tree_job.on_done = tree_done;
  ui->ghb.tree_job.ctx = ui;
  ui->ghb.tree_job.out_max = TREE_MAX;

  if (ctui_wm_gh_start(&ui->ghb.tree_job, args) != 0) {
    snprintf(ui->ghb.tree_err, sizeof ui->ghb.tree_err, "%s",
             ui->ghb.tree_job.err);
    return;
  }

  ui->ghb.tree_loading = 1;
}

/* --- links --- */

static void follow(GIT_UI *ui, const char *url) {
  const CTUI_WM_GH_ENTRY *from = entry(ui, ui->ghb.shown);
  char path[4096];
  int rc = ctui_wm_gh_link(ui->ghb.repo, from ? from->path : "", url, path,
                           sizeof path);

  if (rc == 0) {
    ctui_wm_git_gh_web(ui, url);
    return;
  }

  if (rc < 0) {
    ctui_wm_git_status(ui, 0, "%s: a place in this page (not followed)", url);
    return;
  }

  reach(ui, path);
}

static void back(GIT_UI *ui) {
  if (!ui->ghb.nhist) {
    ctui_wm_git_status(ui, 0, "nothing before this file");
    return;
  }

  char *path = ui->ghb.hist[--ui->ghb.nhist];
  int i = ctui_wm_gh_tree_find(&ui->ghb.tree, path);

  free(path);
  select_entry(ui, i);
  file_open(ui, i, 0);
}

/* the page on github.com of what the focus is on */
static void web_url(GIT_UI *ui, char *out, size_t cap) {
  const CTUI_WM_GH_ENTRY *gh_entry =
      entry(ui, ui->ghb.focus ? ui->ghb.shown : sel_entry(ui));
  ctui_wm_gh_web_url(ui->ghb.repo, ui->ghb.branch,
                     gh_entry ? gh_entry->path : "",
                     gh_entry && gh_entry->type == CTUI_WM_GH_DIR, out, cap);
}

static void find_ask(GIT_UI *ui) {
  ui->dlg_kind = DLG_FIND;
  ctui_entry_set(&ui->ghb.find_entry, ui->ghb.find);
  ui->dlg.title = "Find a file";
  ui->dlg.text = "Files whose path has these words (any case).";
  ui->dlg.buttons[0] = "Find";
  ui->dlg.buttons[1] = "Clear";
  ui->dlg.buttons[2] = "Cancel";
  ui->dlg.button_count = 3;
  ui->dlg.width = 56;
  ui->dlg.entry = &ui->ghb.find_entry;
  ui->dlg.focus = 0;
  ui->dlg.open = 1;
}

void ctui_wm_git_ghb_found(GIT_UI *ui, int pick) {
  if (pick != 0 && pick != 1) {
    return;
  }

  snprintf(ui->ghb.find, sizeof ui->ghb.find, "%s",
           pick == 0 ? ui->ghb.find_text : "");
  int keep = sel_entry(ui);

  ui->ghb.sel = 0;
  rows_update(ui);

  if (!ui->ghb.find[0]) {
    select_entry(ui, keep); /* back in the tree where the cursor was */
  }

  ui->ghb.focus = 0;
  if (ui->ghb.find[0] && !ui->ghb.ntrows) {
    ctui_wm_git_status(ui, 0, "no file's path has %s", ui->ghb.find);
  }
}

/* --- drawing --- */

static int split_w(const GIT_UI *ui, int w) {
  return w < 60 ? 0 : ctui_wm_git_list_w(ui, w);
}

static void tree_rows(GIT_UI *ui, CTUI_WIDGET *self, CTUI_COMPOSITOR *comp);

/* the tree, a scrollbar in its last column when it's longer than its
 * rows */
static void tree_render(GIT_UI *ui, CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  const CTUI_STYLE *style = &ui->sh.style;
  CTUI_WIDGET widget = *self; /* narrower beside it: still self's buffer */

  ui->ghb.tree_bar_col =
      self->w > 8 && ctui_scrollbar_wanted(style, ui->ghb.ntrows, self->h)
          ? self->x - ui->body_w.x + self->w - 1
          : -1;
  widget.w -= ui->ghb.tree_bar_col >= 0;
  tree_rows(ui, &widget, comp);

  if (ui->ghb.tree_bar_col >= 0) {
    ctui_scrollbar_render(self, comp, style, 0, self->w - 1, self->h,
                          ui->ghb.ntrows, self->h, ui->ghb.scroll);
  }
}

static void tree_rows(GIT_UI *ui, CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  const CTUI_STYLE *style = &ui->sh.style;
  ui->ghb.tree_page = self->h;

  if (ui->ghb.sel < ui->ghb.scroll) {
    ui->ghb.scroll = ui->ghb.sel;
  }

  else if (ui->ghb.sel >= ui->ghb.scroll + self->h) {
    ui->ghb.scroll = ui->ghb.sel - self->h + 1;
  }

  for (int r = 0; r < self->h && ui->ghb.scroll + r < ui->ghb.ntrows; r++) {
    int row = ui->ghb.scroll + r;
    int i = ui->ghb.trows[row];
    const CTUI_WM_GH_ENTRY *gh_entry = &ui->ghb.tree.e[i];
    int sel = row == ui->ghb.sel;
    unsigned char bg =
        sel ? (ui->ghb.focus ? style->dim_fg : style->sel_bg) : style->bg;
    unsigned char fg = sel                                 ? style->sel_fg
                       : i == ui->ghb.shown                ? style->mark_fg
                       : gh_entry->type == CTUI_WM_GH_DIR  ? style->title_fg
                       : gh_entry->type == CTUI_WM_GH_FILE ? style->fg
                                                           : style->dim_fg;

    if (sel) {
      for (int c = 0; c < self->w; c++) {
        ctui_widget_putc(self, comp, r, c, ' ', fg, bg);
      }
    }

    int x = ui->ghb.find[0] ? 1 : 1 + 2 * gh_entry->depth;
    if (gh_entry->type == CTUI_WM_GH_DIR) {
      ctui_wm_appshell_picto(self, comp, r, x, 2, CTUI_LOOK_PICTO_EXPANDER,
                             gh_entry->open, 1, 0, -1,
                             gh_entry->open ? "\xe2\x96\xbe" : "\xe2\x96\xb8",
                             sel ? fg : style->dim_fg, bg);
    }

    x += 2;
    char size[32] = "";

    if (gh_entry->type == CTUI_WM_GH_FILE && gh_entry->size >= 1024 &&
        self->w >= 30) {
      ctui_wm_gh_size((gh_entry->size + 1023) / 1024, size, sizeof size);
    }

    else if (gh_entry->type == CTUI_WM_GH_FILE && gh_entry->size >= 0 &&
             self->w >= 30) {
      snprintf(size, sizeof size, "%lld B", gh_entry->size);
    }

    int shown_w = size[0] ? ctui_utf8_width(size) + 1 : 0;
    char name[4200];
    snprintf(name, sizeof name, "%s%s",
             ui->ghb.find[0] ? gh_entry->path : gh_entry->path + gh_entry->name,
             gh_entry->type == CTUI_WM_GH_LINK  ? " \xe2\x86\x97"
             : gh_entry->type == CTUI_WM_GH_SUB ? " @"
                                                : "");
    int room = self->w - x - shown_w - (shown_w ? 1 : 0);

    if (room <= 0) {
      continue;
    }

    /* a found file's long path shows its end: the name */
    const char *text = name;
    if (ui->ghb.find[0]) {
      while (ctui_utf8_width(text) > room && *text) {
        int used = ctui_utf8_decode(text, &(uint32_t){0});
        text += used > 0 ? used : 1;
      }

      if (text != name && room > 1) {
        ctui_widget_puts_cut(self, comp, r, x, "…", 1, style->dim_fg, bg);
        x++, room--;
        text += ctui_utf8_decode(text, &(uint32_t){0});
      }
    }

    ctui_widget_puts_cut(self, comp, r, x, text, room, fg, bg);
    if (shown_w && self->w - shown_w + 1 > x) {
      ctui_widget_puts(self, comp, r, self->w - shown_w, size,
                       sel ? fg : style->dim_fg, bg);
    }
  }
}

/* text wrapped at spaces from row 1 */
static void note(GIT_UI *ui, CTUI_WIDGET *self, CTUI_COMPOSITOR *comp,
                 const char *text, unsigned char fg) {
  const char *cur = text;
  for (int row = 1; *cur && row < self->h && self->w > 2;) {
    size_t cut = ctui_utf8_prefix(cur, self->w - 2, NULL);
    if (cur[cut]) {
      size_t space_at = cut;
      while (space_at > 0 && cur[space_at] != ' ') {
        space_at--;
      }

      cut = space_at > 0 ? space_at : cut;
    }

    ctui_widget_puts_n(self, comp, row++, 1, cur, cut, fg, ui->sh.style.bg);
    cur += cut;
    cur += strspn(cur, " ");
  }
}

static void file_render(GIT_UI *ui, CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  const CTUI_STYLE *style = &ui->sh.style;
  const CTUI_WM_GH_ENTRY *gh_entry = entry(ui, ui->ghb.fetching);

  if (gh_entry) {
    char text[4200];
    snprintf(text, sizeof text, "fetching %s…", gh_entry->path);
    note(ui, self, comp, text, style->dim_fg);
  }

  else if (ui->ghb.file_msg[0]) {
    note(ui, self, comp, ui->ghb.file_msg,
         ui->ghb.file_msg_error ? style->error_fg : style->dim_fg);
  }

  else if (ui->ghb.kind == CTUI_WM_GH_SHOW_MD ||
           ui->ghb.kind == CTUI_WM_GH_SHOW_HTML) {
    ctui_wm_git_web_draw(ui, ctui_wm_git_web_readme(ui), self, comp);
    return;
  }

  ctui_wm_git_web_hide(ui);
  if (gh_entry || ui->ghb.file_msg[0]) {
    /* said above */
  }

  else if (ui->ghb.kind >= 0) {
    CTUI_WIDGET widget = *self;
    widget.widget_data = &ui->ghb.tv;
    ctui_textview_render(&widget, comp);
  }

  else if (ui->ghb.tree.count) {
    note(ui, self, comp,
         "No README here: Enter on a file shows it, f finds one by name.",
         style->dim_fg);
  }
}

/* self's columns from x on, as a widget of its own */
static CTUI_WIDGET right_of(const CTUI_WIDGET *self, int x) {
  CTUI_WIDGET widget = *self;
  widget.x += x;
  widget.w -= x;

  if (widget.buf) {
    widget.buf += x;
  }

  return widget;
}

void ctui_wm_git_ghb_render(GIT_UI *ui, CTUI_WIDGET *self,
                            CTUI_COMPOSITOR *comp) {
  const CTUI_STYLE *style = &ui->sh.style;
  if (ui->ghb.tree_err[0]) {
    note(ui, self, comp, ui->ghb.tree_err, style->error_fg);
    return;
  }

  if (ui->ghb.tree_loading) {
    char text[400];
    snprintf(text, sizeof text, "reading %s's tree…", ui->ghb.repo);
    note(ui, self, comp, text, style->dim_fg);

    return;
  }

  int line_w = split_w(ui, self->w);
  if (!line_w) {
    /* narrow: the focused pane alone */
    if (ui->ghb.focus) {
      file_render(ui, self, comp);
    }

    else {
      tree_render(ui, self, comp);
    }

    return;
  }

  CTUI_WIDGET widget = *self; /* narrower: its buffer is still self's */
  widget.w = line_w;
  tree_render(ui, &widget, comp);

  if (!ctui_wm_appshell_splitter(self, comp, 0, line_w, self->h, style->bg)) {
    for (int r = 0; r < self->h; r++) {
      ctui_widget_putc(self, comp, r, line_w, 0x2502, style->dim_fg, style->bg);
    }
  }

  CTUI_WIDGET file_area = right_of(self, line_w + 1);
  file_render(ui, &file_area, comp);
}

const char *ctui_wm_git_ghb_path(GIT_UI *ui) {
  const CTUI_WM_GH_ENTRY *gh_entry =
      entry(ui, ui->ghb.fetching >= 0 ? ui->ghb.fetching : ui->ghb.shown);
  return gh_entry ? gh_entry->path : NULL;
}

void ctui_wm_git_ghb_right(GIT_UI *ui, char *out, size_t cap) {
  if (ui->ghb.tree_loading || ui->ghb.tree_err[0]) {
    snprintf(out, cap, "%s", ui->ghb.tree_loading ? "reading…" : "");
    return;
  }

  char size[32];
  ctui_wm_gh_size(ui->ghb.tree.bytes / 1024, size, sizeof size);

  if (ui->ghb.dir_running) {
    snprintf(out, cap, "reading %s…",
             ui->ghb.dir_path[0] ? ui->ghb.dir_path : "the top");
  }

  else if (ui->ghb.find[0]) {
    snprintf(out, cap, "%d found \xc2\xb7 %d files", ui->ghb.ntrows,
             ui->ghb.tree.files);
  }

  else {
    snprintf(out, cap, "%d file%s \xc2\xb7 %s%s", ui->ghb.tree.files,
             ui->ghb.tree.files == 1 ? "" : "s", size,
             ui->ghb.tree.truncated ? " \xc2\xb7 cut by GitHub" : "");
  }
}

const char *ctui_wm_git_ghb_hint(GIT_UI *ui) {
  if (ui->ghb.focus && (ui->ghb.kind == CTUI_WM_GH_SHOW_MD ||
                        ui->ghb.kind == CTUI_WM_GH_SHOW_HTML)) {
    return "\xe2\x86\x91\xe2\x86\x93 scroll \xc2\xb7 [ ] link \xc2\xb7 Enter "
           "follow \xc2\xb7 Backspace back \xc2\xb7 o web \xc2\xb7 y URL "
           "\xc2\xb7 Esc files";
  }

  if (ui->ghb.focus) {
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

static void move(GIT_UI *ui, int to) {
  ui->ghb.sel = to >= ui->ghb.ntrows ? ui->ghb.ntrows - 1 : to;
  ui->ghb.sel = ui->ghb.sel < 0 ? 0 : ui->ghb.sel;
}

static int tree_key(GIT_UI *ui, const CTUI_KEYPRESS_EVENT_DATA *keypress) {
  int page = ui->ghb.tree_page > 1 ? ui->ghb.tree_page - 1 : 1;
  int i = sel_entry(ui);
  const CTUI_WM_GH_ENTRY *gh_entry = entry(ui, i);

  switch (keypress->type) {
  case CTUI_KEY_UP:
    move(ui, ui->ghb.sel - 1);
    return 1;
  case CTUI_KEY_DOWN:
    move(ui, ui->ghb.sel + 1);
    return 1;
  case CTUI_KEY_PGUP:
    move(ui, ui->ghb.sel - page);
    return 1;
  case CTUI_KEY_PGDN:
    move(ui, ui->ghb.sel + page);
    return 1;
  case CTUI_KEY_HOME:
    move(ui, 0);
    return 1;
  case CTUI_KEY_END:
    move(ui, ui->ghb.ntrows - 1);
    return 1;
  case CTUI_KEY_ENTER:
    activate(ui, 1);
    return 1;
  case CTUI_KEY_RIGHT:
    if (gh_entry && gh_entry->type == CTUI_WM_GH_DIR && !ui->ghb.find[0]) {
      if (!gh_entry->open) {
        dir_open(ui, i, 1);
      }

      else if (gh_entry->span) {
        move(ui, ui->ghb.sel + 1);
      }
    }

    else {
      activate(ui, 1);
    }

    return 1;
  case CTUI_KEY_LEFT:
    if (ui->ghb.find[0] || !gh_entry) {
      return 1;
    }

    if (gh_entry->type == CTUI_WM_GH_DIR && gh_entry->open) {
      dir_open(ui, i, 0);
    }

    else if (gh_entry->parent >= 0) {
      select_entry(ui, gh_entry->parent);
    }

    return 1;
  case CTUI_KEY_CHAR:
    if (keypress->ch == ' ') {
      activate(ui, 0);
      return 1;
    }

    break;
  default:
    break;
  }

  return 0;
}

static int file_key(GIT_UI *ui, const CTUI_KEYPRESS_EVENT_DATA *keypress) {
  int markup = ui->ghb.kind == CTUI_WM_GH_SHOW_MD ||
               ui->ghb.kind == CTUI_WM_GH_SHOW_HTML;
  if (markup && keypress->type == CTUI_KEY_CHAR &&
      (keypress->ch == ']' || keypress->ch == '[')) {
    ctui_wm_markup_view_select(&ctui_wm_git_web_readme(ui)->view,
                               keypress->ch == ']' ? 1 : -1);
    return 1;
  }

  if (markup && keypress->type == CTUI_KEY_ENTER) {
    const char *url =
        ctui_wm_markup_view_link(&ctui_wm_git_web_readme(ui)->view);
    if (url) {
      follow(ui, url);
    }

    return 1;
  }

  if (markup) {
    return ctui_wm_markup_view_key(&ctui_wm_git_web_readme(ui)->view, keypress);
  }

  if (ui->ghb.kind >= 0 && !ui->ghb.file_msg[0]) {
    return ctui_textview_key(&ui->ghb.tv, keypress);
  }

  return 0;
}

int ctui_wm_git_ghb_key(GIT_UI *ui, const CTUI_KEYPRESS_EVENT_DATA *keypress) {
  if (keypress->type == CTUI_KEY_ESC) {
    if (ui->ghb.focus) {
      ui->ghb.focus = 0;
    }

    else if (ui->ghb.find[0]) {
      ctui_wm_git_ghb_found(ui, 1);
    }

    else {
      ctui_wm_git_ghb_close(ui); /* back to the card */
    }

    return 1;
  }

  if (keypress->type == CTUI_KEY_CHAR) {
    char url[4600];
    switch (keypress->ch) {
    case 0x7f:
    case 0x08:
      back(ui);
      return 1;
    case 'o':
      web_url(ui, url, sizeof url);
      ctui_wm_git_gh_web(ui, url);
      return 1;
    case 'y':
      web_url(ui, url, sizeof url);
      ctui_wm_git_clip(url);
      ctui_wm_git_status(ui, 0, "copied %s", url);
      return 1;
    case 'f':
      if (ui->ghb.tree.count) {
        find_ask(ui);
      }

      return 1;
    }
  }

  if (!ui->ghb.tree.count) {
    return 0;
  }

  if (ui->ghb.focus && split_w(ui, ui->body_w.w) == 0 &&
      keypress->type == CTUI_KEY_LEFT &&
      (ui->ghb.kind != CTUI_WM_GH_SHOW_TEXT || ui->ghb.tv.hscroll == 0)) {
    ui->ghb.focus = 0; /* narrow: back to the tree */
    return 1;
  }

  return ui->ghb.focus ? file_key(ui, keypress) : tree_key(ui, keypress);
}

void ctui_wm_git_ghb_hover(GIT_UI *ui, const CTUI_MOUSE_EVENT_DATA *mouse) {
  if (!ui->ghb.tree.count ||
      !ctui_widget_contains(&ui->body_w, mouse->row, mouse->col)) {
    return;
  }

  int line_w = split_w(ui, ui->body_w.w);
  int in_tree = line_w ? mouse->col < ui->body_w.x + line_w : !ui->ghb.focus;

  if (in_tree) {
    if (ui->ghb.scroll + mouse->row - ui->body_w.y < ui->ghb.ntrows) {
      ctui_pointer_shape("pointer"); /* a file, a folder */
    }

    return;
  }

  CTUI_WIDGET widget = line_w ? right_of(&ui->body_w, line_w + 1) : ui->body_w;
  if ((ui->ghb.kind == CTUI_WM_GH_SHOW_MD ||
       ui->ghb.kind == CTUI_WM_GH_SHOW_HTML) &&
      ctui_wm_markup_view_link_at(&ctui_wm_git_web_readme(ui)->view, &widget,
                                  mouse->row, mouse->col) >= 0) {
    ctui_pointer_shape("pointer");
  }
}

int ctui_wm_git_ghb_mouse(GIT_UI *ui, const CTUI_MOUSE_EVENT_DATA *mouse) {
  if (!ui->ghb.tree.count) {
    return 0;
  }

  if (ui->ghb.tree_bar_col >= 0 &&
      (ui->ghb.tree_bar.dragging ||
       ctui_widget_contains(&ui->body_w, mouse->row, mouse->col))) {
    int to = ctui_scrollbar_mouse(&ui->ghb.tree_bar, &ui->body_w, 0,
                                  ui->ghb.tree_bar_col, ui->ghb.tree_page,
                                  ui->ghb.ntrows, ui->ghb.tree_page,
                                  ui->ghb.scroll, mouse);
    if (to >= 0) {
      /* the cursor keeps its line of the view */
      int sel = ui->ghb.sel + to - ui->ghb.scroll;
      ui->ghb.sel = sel < 0                 ? 0
                    : sel >= ui->ghb.ntrows ? ui->ghb.ntrows - 1
                                            : sel;
      ui->ghb.scroll = to;

      return 1;
    }
  }

  int line_w = split_w(ui, ui->body_w.w);
  int in_tree = ctui_scrollbar_held(mouse) ? 0 /* the file's bar is held */
                : line_w                   ? mouse->col < ui->body_w.x + line_w
                                           : !ui->ghb.focus;
  int wheel = mouse->action == CTUI_MOUSE_SCROLL_UP     ? -3
              : mouse->action == CTUI_MOUSE_SCROLL_DOWN ? 3
                                                        : 0;

  if (in_tree) {
    int row = ui->ghb.scroll + mouse->row - ui->body_w.y;
    if (wheel) {
      move(ui, ui->ghb.sel + wheel);
    }

    else if (mouse->action == CTUI_MOUSE_PRESS && mouse->button == 0 &&
             row < ui->ghb.ntrows) {
      int again = row == ui->ghb.sel;
      ui->ghb.focus = 0;
      ui->ghb.sel = row;
      const CTUI_WM_GH_ENTRY *gh_entry = entry(ui, ui->ghb.trows[row]);
      int x = mouse->col - ui->body_w.x;
      int on_fold = gh_entry->type == CTUI_WM_GH_DIR && !ui->ghb.find[0] &&
                    x <= 2 * gh_entry->depth + 2;

      if (again || on_fold || gh_entry->type != CTUI_WM_GH_DIR) {
        activate(ui, 0);
      }
    }

    else {
      return 0;
    }

    return 1;
  }

  CTUI_WIDGET widget = line_w ? right_of(&ui->body_w, line_w + 1) : ui->body_w;
  if (mouse->action == CTUI_MOUSE_PRESS && mouse->button == 0) {
    ui->ghb.focus = 1;
  }

  if (ui->ghb.kind == CTUI_WM_GH_SHOW_MD ||
      ui->ghb.kind == CTUI_WM_GH_SHOW_HTML) {
    if (ctui_wm_markup_view_mouse(&ctui_wm_git_web_readme(ui)->view, &widget,
                                  mouse) == 2) {
      const char *url =
          ctui_wm_markup_view_link(&ctui_wm_git_web_readme(ui)->view);
      if (url) {
        follow(ui, url);
      }
    }

    return 1;
  }

  if (ui->ghb.kind >= 0 && !ui->ghb.file_msg[0]) {
    ctui_textview_mouse(&ui->ghb.tv, &widget, mouse);
  }

  return 1;
}
