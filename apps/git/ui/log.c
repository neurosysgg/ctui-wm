/* ctui-git's Log page: the open repo's log as a commit graph, streamed
 * from git log a page at a time; and one commit's view (on the Log page or
 * the Branches page: a stash) */
#define _GNU_SOURCE

#include "git_internal.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define LOG_PAGE 2000 /* commits read ahead of the cursor */

/* --- the log --- */

void ctui_wm_git_rows_free(GIT_UI *ui) {
  for (int i = 0; i < ui->row_count; i++) {
    ctui_wm_git_commit_free(&ui->rows[i].c);
    free(ui->rows[i].cells);
  }

  free(ui->rows);
  ui->rows = NULL;
  ui->row_count = ui->row_cap = 0;
  ctui_wm_git_graph_free(&ui->graph);
}

static int filtered(GIT_UI *ui) { return ui->filter[0] != '\0'; }

static void log_on_data(CTUI_WM_GIT_JOB *job) {
  GIT_UI *ui = job->ctx;
  size_t at = 0;
  size_t used;
  CTUI_WM_GIT_COMMIT commit;

  while ((used = ctui_wm_git_log_parse(job->out.s + at, job->out.len - at,
                                       &commit))) {
    at += used;
    if (!commit.rec) {
      continue;
    }

    if (ui->row_count == ui->row_cap) {
      int cap = ui->row_cap ? ui->row_cap * 2 : 1024;
      ROW *row = realloc(ui->rows, cap * sizeof *row);

      if (!row) {
        ctui_wm_git_commit_free(&commit);
        break;
      }

      ui->rows = row;
      ui->row_cap = cap;
    }

    ROW *row = &ui->rows[ui->row_count];
    *row = (ROW){.c = commit};

    if (!filtered(ui)) {
      /* a filtered log's parents aren't in it: no graph */
      ctui_wm_git_graph_add(&ui->graph, commit.hash, commit.parents,
                            commit.parent_count, &row->cells, &row->ncells,
                            &row->col);
    }

    if (ui->reselect[0] && !strcmp(ui->reselect, commit.hash)) {
      ui->reselect[0] = '\0';
      ui->log_table.count = ui->row_count + 1;
      ctui_table_select(&ui->log_table, ui->row_count);
    }

    ui->row_count++;
  }

  ctui_wm_git_take(job, at);
  ui->log_table.count = ui->row_count;

  if (ui->row_count >= ui->log_want && !ui->log_paused) {
    ui->log_paused = 1;
    ctui_wm_git_pause(job, 1);
  }
}

static void log_on_done(CTUI_WM_GIT_JOB *job) {
  GIT_UI *ui = job->ctx;
  log_on_data(job);
  ui->log_running = 0;
  ui->log_paused = 0;

  if (job->status != 0 && !ui->row_count) {
    ctui_wm_git_first_line(job->err, ui->log_err, sizeof ui->log_err);
    if (!ui->log_err[0]) {
      snprintf(ui->log_err, sizeof ui->log_err, "git log failed");
    }
  }

  ui->reselect[0] = '\0';
  ctui_wm_git_clear(job);
  ctui_logf(E_INF, "[CTUI_WM:GIT] log of %s: %d commits", ui->repo,
            ui->row_count);
}

void ctui_wm_git_log_start(GIT_UI *ui) {
  ctui_wm_git_kill(&ui->log_job);
  ctui_wm_git_rows_free(ui);
  ui->log_err[0] = '\0';
  ui->log_table.count = 0;
  ui->log_table.selected = ui->log_table.scroll = 0;

  if (!ui->repo[0]) {
    return;
  }

  char pattern[300];
  const char *args[24];
  int total = 0;

  args[total++] = "log";
  args[total++] = CTUI_WM_GIT_LOG_FORMAT;
  args[total++] = "--date-order";
  args[total++] = "--decorate=full";

  if (ui->log_all) {
    args[total++] = "--branches";
    args[total++] = "--tags";
    args[total++] = "--remotes";
  }

  args[total++] = ui->log_ref[0] ? ui->log_ref : "HEAD";
  if (ui->filter[0] == ':') {
    args[total++] = "--";
    args[total++] = ui->filter + 1;
  }

  else if (ui->filter[0]) {
    /* git ANDs --author with --grep: one or the other */
    if (ui->filter[0] == '@') {
      snprintf(pattern, sizeof pattern, "--author=%s", ui->filter + 1);
    }

    else {
      snprintf(pattern, sizeof pattern, "--grep=%s", ui->filter);
    }

    args[total++] = "--regexp-ignore-case";
    args[total++] = "--fixed-strings";
    args[total++] = pattern;
  }

  args[total] = NULL;
  ui->log_job.on_data = log_on_data;
  ui->log_job.on_done = log_on_done;
  ui->log_job.ctx = ui;
  ui->log_want = LOG_PAGE;
  ui->log_paused = 0;

  if (ctui_wm_git_start(&ui->log_job, ui->repo, args) != 0) {
    snprintf(ui->log_err, sizeof ui->log_err, "%s", ui->log_job.err);
    return;
  }

  ui->log_running = 1;
}

/* the cursor came near the end of what's read: read another page */
void ctui_wm_git_log_more(GIT_UI *ui) {
  if (ui->log_paused && ui->log_table.selected + LOG_PAGE / 2 > ui->row_count) {
    ui->log_want = ui->row_count + LOG_PAGE;
    ui->log_paused = 0;
    ctui_wm_git_pause(&ui->log_job, 0);
  }
}

void ctui_wm_git_repo_open(GIT_UI *ui, const char *path) {
  char name[256];
  ctui_wm_git_home_short(path, name, sizeof name);

  for (int i = 0; i < ui->repo_count; i++) {
    if (!strcmp(ui->repos[i].path, path)) {
      snprintf(name, sizeof name, "%s", ui->repos[i].name);
    }
  }

  if (ctui_wm_git_mem_name(ui, path)) {
    snprintf(name, sizeof name, "%s (in memory)",
             ctui_wm_git_mem_name(ui, path));
  }

  if (strcmp(path, ui->repo) != 0) {
    snprintf(ui->repo, sizeof ui->repo, "%s", path);
    snprintf(ui->repo_name, sizeof ui->repo_name, "%s", name);
    ui->filter[0] = '\0';
    ui->log_ref[0] = '\0';
    ui->view = VIEW_LOG;
    ui->log_stale = 0;
    ctui_wm_git_log_start(ui);
    ctui_wm_git_status_clear(ui);
    ctui_wm_git_branches_clear(ui);
    ctui_wm_git_watch_repo(ui);
  }

  ui->page = PAGE_LOG;
  ctui_wm_git_title_set(ui);
}

const ROW *ctui_wm_git_log_selected(GIT_UI *ui) {
  return ui->log_table.selected < ui->row_count
             ? &ui->rows[ui->log_table.selected]
             : NULL;
}

void ctui_wm_git_log_reload(GIT_UI *ui) {
  ui->log_stale = 0;
  const ROW *row = ctui_wm_git_log_selected(ui);

  snprintf(ui->reselect, sizeof ui->reselect, "%s", row ? row->c.hash : "");
  ctui_wm_git_log_start(ui);
}

/* --- a commit --- */

static void cv_done(CTUI_WM_GIT_JOB *job) {
  GIT_UI *ui = job->ctx;
  ui->cv_loading = 0;
  ui->cv.cut = job->cut;

  if ((job->status != 0 && !job->cut) ||
      ctui_wm_git_view_build(&ui->cv, job->out.s ? job->out.s : "",
                             job->out.len) != 0) {
    ctui_wm_git_first_line(job->err, ui->cv_err, sizeof ui->cv_err);
    if (!ui->cv_err[0]) {
      snprintf(ui->cv_err, sizeof ui->cv_err, "git show failed");
    }
  }

  ui->cv_stat0 = -1;
  for (int i = 0; i < ui->cv.line_count; i++) {
    if (ui->cv.lines[i].kind == CTUI_WM_GIT_L_STAT) {
      ui->cv_stat0 = i;
      break;
    }
  }

  ctui_wm_git_clear(job);
}

/* the commit view is up on the page shown */
int ctui_wm_git_cv_shown(GIT_UI *ui) {
  return ui->view == VIEW_COMMIT && ui->page == ui->cv_from;
}

void ctui_wm_git_commit_open(GIT_UI *ui, const char *hash) {
  ctui_wm_git_view_free(&ui->cv);
  ui->cv_err[0] = '\0';
  ui->cv_top = ui->cv_hscroll = 0;
  ui->cv_stat0 = -1;
  ui->view = VIEW_COMMIT;
  ui->cv_from = ui->page;
  const char *args[] = {"show",
                        "--patch",
                        "--diff-merges=first-parent",
                        "-M",
                        "--no-ext-diff",
                        "--decorate=full",
                        CTUI_WM_GIT_SHOW_FORMAT,
                        hash,
                        NULL};

  ui->cv_job.on_done = cv_done;
  ui->cv_job.ctx = ui;
  ui->cv_job.out_max = SHOW_MAX;

  if (ctui_wm_git_start(&ui->cv_job, ui->repo, args) != 0) {
    snprintf(ui->cv_err, sizeof ui->cv_err, "%s", ui->cv_job.err);
    return;
  }

  ui->cv_loading = 1;
}

void ctui_wm_git_commit_close(GIT_UI *ui) {
  ctui_wm_git_kill(&ui->cv_job);
  ctui_wm_git_view_free(&ui->cv);
  ui->cv_loading = 0;
  ui->view = VIEW_LOG;

  if (ui->log_stale) {
    ctui_wm_git_log_reload(ui);
  }
}

void ctui_wm_git_cv_scroll(GIT_UI *ui, int to) {
  int max = ui->cv.line_count - (ui->cv_page > 0 ? ui->cv_page : 1);
  to = to > max ? max : to;
  ui->cv_top = to < 0 ? 0 : to;
}

/* the file before or after the top line (dir -1 / 1) */
void ctui_wm_git_cv_file(GIT_UI *ui, int dir) {
  int best = -1;
  for (int i = 0; i < ui->cv.file_count; i++) {
    int line_at = ui->cv.files[i].line;
    if (dir > 0 && line_at > ui->cv_top) {
      best = line_at;
      break;
    }

    if (dir < 0 && line_at < ui->cv_top) {
      best = line_at;
    }
  }

  if (best >= 0) {
    ctui_wm_git_cv_scroll(ui, best);
  }

  else if (dir < 0) {
    ctui_wm_git_cv_scroll(ui, 0);
  }
}

/* the text to the terminal's clipboard (OSC 52: kitty writes it) */
void ctui_wm_git_clip(const char *text) {
  size_t len = strlen(text);
  ctui_wm_appshell_copy(text, len);
}
