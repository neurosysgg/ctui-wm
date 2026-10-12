/* ctui-files: the search's results in the main pane (notes/files-search.md
 * f1). `/` opens the query in the status line; Enter runs `ctui-files
 * --search` as a child and its JSON lines become ui->dir, a results
 * listing (dir.h: entries named by their path from the start), so what
 * works on a folder's entries -- open, copy, trash, drag, the preview --
 * works on them. The folder they replaced is kept and comes back on ⌫ (or
 * Esc once the walk is done); going anywhere else forgets it. */
#define _GNU_SOURCE

#include "files_internal.h"

#include <ctype.h>
#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#define SEARCH_CAP 20000    /* results shown at most */
#define SEARCH_BATCH_MS 120 /* results arriving: the view redone this often */

static long long now_ms(void) {
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return (long long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

void ctui_wm_files_ui_search_open(FILES_UI *ui) {
  if (in_archive(ui) || ctui_wm_files_ui_in_trash(ui)) {
    ctui_wm_files_ui_status(ui, "no search in %s",
                            in_archive(ui) ? "an archive" : "the trash");
    return;
  }
  ui->focus = FOCUS_SEARCH;
  ui->srch.entry.cursor = strlen(ui->srch.query);
  ui->status[0] = '\0';
}

/* the child gone: its pipe closed, it waited for */
static void child_end(FILES_UI *ui, int kill_it) {
  if (ui->srch.watch) {
    ctui_io_unwatch(ui->srch.watch);
    ui->srch.watch = NULL;
  }
  if (ui->srch.fd >= 0) {
    close(ui->srch.fd);
    ui->srch.fd = -1;
  }
  if (ui->srch.pid > 0) {
    if (kill_it) {
      kill(ui->srch.pid, SIGTERM);
    }
    int st;
    while (waitpid(ui->srch.pid, &st, 0) < 0 && errno == EINTR) {
    }
    ui->srch.pid = 0;
  }
  if (ui->srch.running) {
    ui->srch.running = 0;
    ui->srch.took = now_ms() - ui->srch.started;
  }
}

/* the results' view redone, the selection on the same entry */
static void results_view(FILES_UI *ui) {
  CTUI_WM_FILE *f = ctui_wm_files_ui_selected(ui);
  char keep[PATH_MAX] = "";
  if (f) {
    snprintf(keep, sizeof keep, "%s", f->name);
  }
  ctui_wm_files_view(&ui->dir);
  int at = keep[0] ? ctui_wm_files_find(&ui->dir, keep) : -1;
  ui->table.selected = at >= 0 ? at : 0;
  ctui_wm_files_ui_table_sync(ui);
  if (!keep[0]) {
    ui->pv_name[0] = '\0';
    ctui_wm_files_ui_preview_update(ui);
  }
}

static int on_batch(CTUI_WIDGET *self, CTUI_EVENT *ev) {
  FILES_UI *ui = self->widget_data;
  (void)ev;
  ctui_timer_cancel(ui->srch.timer);
  ui->srch.timer = NULL;
  if (ui->srch.active) {
    results_view(ui);
  }
  return 1;
}

static void line(FILES_UI *ui, const char *text) {
  CTUI_WM_FILE f;
  char name[PATH_MAX];
  int kind = ctui_wm_files_search_line(text, ui->srch.root, &f, name,
                                       sizeof name, &ui->srch.st);
  if (kind == 1 && ui->dir.all_count < SEARCH_CAP) {
    char cols[1024];
    if (ui->srch.ncols) {
      ctui_wm_files_search_cols(text, &ui->ff, ui->srch.cols, ui->srch.ncols,
                                cols, sizeof cols);
      f.cols = cols;
    }
    ctui_wm_files_add(&ui->dir, &f);
    ui->srch.capped = ui->dir.all_count >= SEARCH_CAP;
  } else if (kind == 0 && !strncmp(text, "ctui-files: ", 12)) {
    ctui_wm_files_ui_status(ui, "%s", text + 12);
  }
}

static int on_output(CTUI_WIDGET *self, CTUI_EVENT *ev) {
  FILES_UI *ui = self->widget_data;
  (void)ev;
  size_t room = sizeof ui->srch.buf - ui->srch.len - 1;
  ssize_t n = read(ui->srch.fd, ui->srch.buf + ui->srch.len, room);
  if (n > 0) {
    ui->srch.len += (size_t)n;
    ui->srch.buf[ui->srch.len] = '\0';
    char *start = ui->srch.buf, *nl;
    while ((nl = strchr(start, '\n')) != NULL) {
      *nl = '\0';
      line(ui, start);
      start = nl + 1;
    }
    ui->srch.len = strlen(start);
    if (ui->srch.len == sizeof ui->srch.buf - 1) {
      ui->srch.len = 0; /* a line longer than any path: dropped */
    } else {
      memmove(ui->srch.buf, start, ui->srch.len + 1);
    }
    if (!ui->srch.timer) {
      ui->srch.timer = ctui_timer_register(SEARCH_BATCH_MS, self, on_batch);
    }
    return 1;
  }
  if (n < 0 && (errno == EAGAIN || errno == EINTR)) {
    return 0;
  }
  child_end(ui, 0);
  results_view(ui);
  ctui_logf(E_INF,
            "[CTUI_WM:FILES] - search \"%s\" in %s: %d found, %lld folders, "
            "%lld ms @ tick %d\n",
            ui->srch.query, ui->srch.root, ui->dir.all_count,
            ui->srch.st.folders, ui->srch.took, ctui_tick_advance());
  return 1;
}

/* the folder shown becomes the one the results go back to */
static void keep_folder(FILES_UI *ui) {
  ui->srch.folder = ui->dir;
  ui->srch.folder_sel = ui->table.selected;
  ui->srch.folder_scroll = ui->table.scroll;
  ui->dir = (CTUI_WM_FILES_DIR){.results = 1,
                                .hidden = ui->srch.folder.hidden,
                                .sort = ui->srch.folder.sort,
                                .desc = ui->srch.folder.desc,
                                .keep = ui->srch.folder.keep,
                                .keep_ctx = ui->srch.folder.keep_ctx,
                                .fields = ui->srch.folder.fields};
  ui->srch.active = 1;
}

/* the results emptied, the settings kept */
static void results_clear(FILES_UI *ui) {
  CTUI_WM_FILES_DIR next = {.results = 1,
                            .hidden = ui->dir.hidden,
                            .sort = ui->dir.sort,
                            .desc = ui->dir.desc,
                            .sort_column = ui->dir.sort_column,
                            .keep = ui->dir.keep,
                            .keep_ctx = ui->dir.keep_ctx,
                            .fields = ui->dir.fields};
  memcpy(next.filter, ui->dir.filter, sizeof next.filter);
  ctui_wm_files_free(&ui->dir);
  ui->dir = next;
}

/* the query's fields as columns after Modified, and the child's --fields */
static void columns(FILES_UI *ui, const CTUI_QUERY *q) {
  FILES_UI_SEARCH *s = &ui->srch;
  s->ncols = ui->ff.meta ? ctui_wm_files_search_columns(&ui->ff, q, s->cols,
                                                        FILES_RESULT_COLS)
                         : 0;
  size_t o = (size_t)snprintf(s->fields_arg, sizeof s->fields_arg, "--fields=");
  for (int i = 0; i < s->ncols; i++) {
    const CTUI_QUERY_FIELD *f = &ui->ff.fields[s->cols[i]];
    snprintf(s->titles[i], sizeof s->titles[i], "%s", f->name);
    s->titles[i][0] = (char)toupper((unsigned char)s->titles[i][0]);
    int text = f->kind == CTUI_QUERY_TEXT;
    ui->rcolumns[4 + i] =
        (CTUI_TABLE_COLUMN){.title = s->titles[i],
                            .width = text                             ? 0
                                     : f->kind == CTUI_QUERY_DATE     ? 10
                                     : f->kind == CTUI_QUERY_DURATION ? 7
                                                                      : 6,
                            .align_right = !text && f->kind != CTUI_QUERY_DATE};
    int k = snprintf(s->fields_arg + o, sizeof s->fields_arg - o, "%s%s",
                     i ? "," : "", f->name);
    o += k > 0 && (size_t)k < sizeof s->fields_arg - o ? (size_t)k : 0;
  }
}

void ctui_wm_files_ui_fields(FILES_UI *ui, const char *query) {
  if (ui->ff.meta || ui->meta_tried || !query[0] || in_archive(ui)) {
    return;
  }
  char err[CTUI_QUERY_ERR_MAX];
  CTUI_QUERY *q = NULL;
  if (ctui_wm_files_filter_compile(query, NULL, &q, err, sizeof err) == 0) {
    ctui_query_free(q);
    return;
  }
  /* whatever the error (meta's names in a keyword or SORT BY fail
   * otherwise): loaded once, the first time a query doesn't parse */
  ui->meta_tried = 1;
  const CTUI_WM_META_OPS *meta = ctui_wm_files_meta();
  if (meta) {
    ctui_wm_files_fields_init(&ui->ff, meta, ui->dir.path);
    ui->dir.fields = &ui->ff;
  }
}

void ctui_wm_files_ui_search_start(FILES_UI *ui) {
  char err[CTUI_QUERY_ERR_MAX];
  CTUI_QUERY *q = NULL;
  ctui_wm_files_ui_fields(ui, ui->srch.query);
  if (ctui_wm_files_filter_compile(ui->srch.query, ui->ff.meta ? &ui->ff : NULL,
                                   &q, err, sizeof err) != 0) {
    ctui_wm_files_ui_status(ui, "%s%s%s", err, ui->ff.meta ? "" : " \xc2\xb7 ",
                            ui->ff.meta ? "" : CTUI_WM_FILES_NO_META);
    ui->focus = FOCUS_SEARCH;
    ui->srch.at[0] = '\0';
    return;
  }
  columns(ui, q);
  ctui_query_free(q);
  child_end(ui, 1);
  if (!ui->srch.active) {
    snprintf(ui->srch.root, sizeof ui->srch.root, "%s",
             ui->srch.at[0]   ? ui->srch.at
             : ui->srch.scope ? ui->home
                              : ui->dir.path);
    keep_folder(ui);
  } else {
    if (ui->srch.at[0]) {
      snprintf(ui->srch.root, sizeof ui->srch.root, "%s", ui->srch.at);
    }
    results_clear(ui);
  }
  ui->srch.at[0] = '\0';
  snprintf(ui->dir.path, sizeof ui->dir.path, "%s", ui->srch.root);
  ui->table.selected = ui->table.scroll = 0;
  ui->srch.st = (CTUI_WM_FILES_WALK_STATS){0};
  ui->srch.capped = 0;
  ui->srch.len = 0;
  ui->status[0] = '\0';
  ui->focus = FOCUS_TABLE;
  ctui_wm_files_ui_table_sync(ui);
  ui->pv_name[0] = '\0';
  ctui_wm_files_ui_preview_update(ui);
  char self[PATH_MAX];
  ssize_t sl = readlink("/proc/self/exe", self, sizeof self - 1);
  if (sl <= 0) {
    ctui_wm_files_ui_status(ui, "can't search: where is ctui-files?");
    return;
  }
  self[sl] = '\0';
  const char *argv[12];
  char limit[32];
  ctui_wm_files_search_argv(
      self, ui->srch.query, ui->srch.root, ui->dir.hidden, SEARCH_CAP,
      ui->srch.ncols ? ui->srch.fields_arg : NULL, limit, sizeof limit, argv);
  CTUI_WM_SPAWN s = {.argv = argv,
                     .out = CTUI_WM_SPAWN_PIPE,
                     .err = CTUI_WM_SPAWN_OUT,
                     .flags = CTUI_WM_SPAWN_NONBLOCK};
  CTUI_WM_PROC p;
  if (ctui_wm_spawn(&s, &p) != 0) {
    ctui_wm_files_ui_status(ui, "can't search: %s", strerror(errno));
    return;
  }
  ui->srch.pid = p.pid;
  ui->srch.fd = p.out;
  ui->srch.running = 1;
  ui->srch.started = now_ms();
  ui->srch.watch =
      ctui_io_watch(ui->srch.fd, CTUI_IO_READ, &ui->status_w, on_output);
  ctui_wm_files_ui_side_sync(ui);
}

void ctui_wm_files_ui_search_stop(FILES_UI *ui) {
  if (ui->srch.running) {
    child_end(ui, 1);
    results_view(ui);
    ctui_wm_files_ui_status(ui, "stopped");
  }
}

void ctui_wm_files_ui_search_back(FILES_UI *ui) {
  if (!ui->srch.active) {
    return;
  }
  child_end(ui, 1);
  if (ui->srch.timer) {
    ctui_timer_cancel(ui->srch.timer);
    ui->srch.timer = NULL;
  }
  ctui_wm_files_free(&ui->dir);
  ui->dir = ui->srch.folder;
  ui->srch.folder = (CTUI_WM_FILES_DIR){0};
  ui->srch.active = 0;
  ui->table.selected = ui->srch.folder_sel;
  ui->table.scroll = ui->srch.folder_scroll;
  ui->status[0] = '\0';
  ctui_wm_files_ui_review(ui);
}

void ctui_wm_files_ui_search_drop(FILES_UI *ui) {
  if (!ui->srch.active) {
    return;
  }
  child_end(ui, 1);
  if (ui->srch.timer) {
    ctui_timer_cancel(ui->srch.timer);
    ui->srch.timer = NULL;
  }
  ctui_wm_files_free(&ui->srch.folder);
  ui->srch.active = 0;
  ui->dir.results = 0;
  ui->dir.path[0] = '\0'; /* whatever comes next is a new folder */
}

void ctui_wm_files_ui_refresh(FILES_UI *ui, const char *select) {
  if (ui->srch.active) {
    ctui_wm_files_ui_search_start(ui);
  } else {
    ctui_wm_files_ui_go(ui, ui->dir.path, select);
  }
}

void ctui_wm_files_ui_search_reveal(FILES_UI *ui) {
  CTUI_WM_FILE *f = ctui_wm_files_ui_selected(ui);
  if (!ui->srch.active || !f) {
    return;
  }
  char path[PATH_MAX], name[PATH_MAX];
  if (ctui_wm_files_join(&ui->dir, f->name, path, sizeof path) != 0) {
    return;
  }
  char *slash = strrchr(path, '/');
  snprintf(name, sizeof name, "%s", slash + 1);
  slash[slash == path ? 1 : 0] = '\0';
  ui->dir.filter[0] = '\0';
  ctui_wm_files_ui_go(ui, path, name);
}

int ctui_wm_files_ui_search_key(FILES_UI *ui,
                                const CTUI_KEYPRESS_EVENT_DATA *kp) {
  if (ctui_wm_files_ui_compl_key(ui, &ui->srch.entry, COMPL_SEARCH, kp)) {
    return 1;
  }
  if (kp->type == CTUI_KEY_ESC) {
    ctui_wm_files_ui_compl_close(ui);
    ui->focus = FOCUS_TABLE;
    ui->status[0] = '\0';
    return 1;
  }
  if (kp->type == CTUI_KEY_ENTER) {
    ctui_wm_files_ui_compl_close(ui);
    if (ui->srch.query[0]) {
      ctui_wm_files_ui_search_start(ui);
    }
    return 1;
  }
  if (kp->type == CTUI_KEY_TAB && !ui->srch.active) {
    ui->srch.scope = !ui->srch.scope;
    return 1;
  }
  ui->status[0] = '\0';
  ctui_entry_key(&ui->srch.entry, kp);
  ctui_wm_files_ui_compl_update(ui, &ui->srch.entry, COMPL_SEARCH);
  return 1;
}

/* the header's left side: what's searched where */
void ctui_wm_files_ui_search_title(FILES_UI *ui, char *out, size_t cap) {
  size_t hl = strlen(ui->home);
  const char *root = ui->srch.root;
  char shown[PATH_MAX + 2];
  if (hl > 1 && !strncmp(root, ui->home, hl) &&
      (root[hl] == '/' || !root[hl])) {
    snprintf(shown, sizeof shown, "~%s", root + hl);
  } else {
    snprintf(shown, sizeof shown, "%s", root);
  }
  snprintf(out, cap, "search: %s \xc2\xb7 %s", shown, ui->srch.query);
}

/* the header's right side: how far it got */
void ctui_wm_files_ui_search_counts(FILES_UI *ui, char *out, size_t cap) {
  char found[64];
  if (ui->dir.filter[0]) {
    snprintf(found, sizeof found, "%d of %d", ui->dir.shown_count,
             ui->dir.all_count);
  } else {
    snprintf(found, sizeof found, "%d%s found", ui->dir.all_count,
             ui->srch.capped ? " (the first)" : "");
  }
  if (ui->srch.running) {
    snprintf(out, cap, "searching \xc2\xb7 %lld folders \xc2\xb7 %s",
             ui->srch.st.folders, found);
  } else {
    char denied[48] = "";
    if (ui->srch.st.denied) {
      snprintf(denied, sizeof denied, " \xc2\xb7 %lld unreadable",
               ui->srch.st.denied);
    }
    char took[32] = ""; /* a walk under a second needs no clock */
    if (ui->srch.took >= 1000) {
      snprintf(took, sizeof took, " \xc2\xb7 %.1f s",
               (double)ui->srch.took / 1000);
    }
    snprintf(out, cap, "%s \xc2\xb7 %lld folders%s%s", found,
             ui->srch.st.folders, denied, took);
  }
}

void ctui_wm_files_ui_search_free(FILES_UI *ui) {
  child_end(ui, 1);
  if (ui->srch.active) {
    ctui_wm_files_free(&ui->srch.folder);
  }
}

void ctui_wm_files_ui_index_rebuild(FILES_UI *ui, int asked) {
  int stale = ctui_wm_files_index_stale(NULL);
  /* by itself for an index there and grown stale, or there and broken (or
   * of an older format: searches walk meanwhile); asked for: one made if
   * there's none ($HOME) */
  char path[PATH_MAX];
  int broken = stale < 0 && ctui_wm_files_index_path(path, sizeof path) == 0 &&
               access(path, F_OK) == 0;
  if (!asked && stale != 1 && !broken) {
    return;
  }
  char self[PATH_MAX];
  ssize_t sl = readlink("/proc/self/exe", self, sizeof self - 1);
  if (sl <= 0) {
    return;
  }
  self[sl] = '\0';
  const char *argv[] = {self, "--index-rebuild", "--background", NULL};
  CTUI_WM_SPAWN s = {.argv = argv, .flags = CTUI_WM_SPAWN_DETACH};
  CTUI_WM_PROC p;
  if (ctui_wm_spawn(&s, &p) != 0) {
    if (asked) {
      ctui_wm_files_ui_status(ui, "can't rebuild the index: %s",
                              strerror(errno));
    }
    return;
  }
  ctui_logf(E_INF, "[CTUI_WM:FILES] - index rebuild started (%s) @ tick %d\n",
            asked ? "asked" : "stale", ctui_tick_advance());
  if (asked) {
    ctui_wm_files_ui_status(ui, stale < 0 ? "indexing your home in the "
                                            "background"
                                          : "rebuilding the index in the "
                                            "background");
  }
}
