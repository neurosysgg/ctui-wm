/* ctui-git's Status page: what's staged, changed and untracked, the
 * selected file's diff; staging a file or a hunk, discarding, committing;
 * the one change to the index, the worktree or the refs going on (the
 * Branches page's too) */
#define _GNU_SOURCE

#include "git_internal.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

/* --- the status --- */

const CTUI_WM_GIT_ENTRY *ctui_wm_git_st_entry(GIT_UI *ui, int row) {
  return row >= 0 && row < ui->srow_count && ui->srows[row].entry >= 0
             ? &ui->ents[ui->srows[row].entry]
             : NULL;
}

/* the section's letter for e: the index's or the worktree's */
char ctui_wm_git_st_letter(const CTUI_WM_GIT_ENTRY *e, int sec) {
  return sec == SEC_STAGED                     ? e->x
         : sec == SEC_UNSTAGED                 ? e->y
         : e->kind == CTUI_WM_GIT_ST_UNTRACKED ? '?'
                                               : 'U';
}

static void st_rows_build(GIT_UI *ui) {
  free(ui->srows);
  ui->srows = calloc(ui->ent_count * 2 + SECS, sizeof *ui->srows);
  ui->srow_count = 0;
  if (!ui->srows) {
    return;
  }
  for (int sec = 0; sec < SECS; sec++) {
    int title = ui->srow_count;
    for (int i = 0; i < ui->ent_count; i++) {
      const CTUI_WM_GIT_ENTRY *e = &ui->ents[i];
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
      if (ui->srow_count == title) {
        ui->srows[ui->srow_count++] = (SROW){sec, -1};
      }
      ui->srows[ui->srow_count++] = (SROW){sec, i};
    }
  }
}

/* the selectable row nearest to row, looking dir-wards first */
static int st_near(GIT_UI *ui, int row, int dir) {
  if (!ui->srow_count) {
    return 0;
  }
  row = row < 0 ? 0 : row >= ui->srow_count ? ui->srow_count - 1 : row;
  for (int d = dir;; d = -d) {
    for (int r = row; r >= 0 && r < ui->srow_count; r += d) {
      if (ui->srows[r].entry >= 0) {
        return r;
      }
    }
    if (d != dir) {
      return row;
    }
  }
}

static void diff_load(GIT_UI *ui, int keep);

void ctui_wm_git_st_select(GIT_UI *ui, int row, int dir) {
  int was = ui->st_sel;
  ui->st_sel = st_near(ui, row, dir);
  if (ui->st_sel != was || !ui->dv_path[0]) {
    diff_load(ui, 0);
  }
}

static void st_done(CTUI_WM_GIT_JOB *j) {
  GIT_UI *ui = j->ctx;
  ui->st_loading = 0;
  /* where the selection was: the same path in the same section, else the
   * same place (the next file after one was staged) */
  const CTUI_WM_GIT_ENTRY *old = ctui_wm_git_st_entry(ui, ui->st_sel);
  char path[4096] = "";
  int sec = ui->st_sel < ui->srow_count ? ui->srows[ui->st_sel].sec : -1;
  if (old) {
    snprintf(path, sizeof path, "%s", old->path);
  }
  if (j->status != 0) {
    ctui_wm_git_first_line(j->err, ui->st_err, sizeof ui->st_err);
    if (!ui->st_err[0]) {
      snprintf(ui->st_err, sizeof ui->st_err, "git status failed");
    }
  } else {
    ui->st_err[0] = '\0';
    ctui_wm_git_entries_free(ui->ents, ui->ent_count);
    ui->ent_count = ctui_wm_git_status_parse(
        j->out.s ? j->out.s : "", j->out.len, &ui->st_sum, &ui->ents);
    st_rows_build(ui);
  }
  ctui_wm_git_clear(j);
  ui->st_loaded = 1;
  int at = -1;
  for (int r = 0; r < ui->srow_count && path[0]; r++) {
    const CTUI_WM_GIT_ENTRY *e = ctui_wm_git_st_entry(ui, r);
    if (e && ui->srows[r].sec == sec && !strcmp(e->path, path)) {
      at = r;
    }
  }
  int same = at >= 0;
  ui->st_sel = st_near(ui, same ? at : ui->st_sel, 1);
  if (!ctui_wm_git_st_entry(ui, ui->st_sel)) {
    ui->st_focus = 0;
  }
  diff_load(ui, same);
  if (ui->st_again) {
    ui->st_again = 0;
    ctui_wm_git_status_refresh(ui);
  }
}

void ctui_wm_git_status_refresh(GIT_UI *ui) {
  if (!ui->repo[0] || ctui_wm_git_mem_shown(ui)) {
    return;
  }
  if (ui->st_loading) {
    ui->st_again = 1;
    return;
  }
  const char *args[] = {"status", "--porcelain=v2", "--branch", "-z", NULL};
  ui->st_job.on_done = st_done;
  ui->st_job.ctx = ui;
  if (ctui_wm_git_start(&ui->st_job, ui->repo, args) != 0) {
    snprintf(ui->st_err, sizeof ui->st_err, "%s", ui->st_job.err);
    return;
  }
  ui->st_loading = 1;
}

static void diff_done(CTUI_WM_GIT_JOB *j) {
  GIT_UI *ui = j->ctx;
  ui->dv_loading = 0;
  /* diff --no-index says 1 for "they differ" */
  if ((j->status != 0 && j->status != 1 && !j->cut)) {
    ctui_wm_git_first_line(j->err, ui->dv_err, sizeof ui->dv_err);
    if (!ui->dv_err[0]) {
      snprintf(ui->dv_err, sizeof ui->dv_err, "git diff failed");
    }
  } else {
    ctui_wm_git_view_patch(&ui->dv, j->out.s ? j->out.s : "", j->out.len);
    ui->dv.cut = j->cut;
  }
  ctui_wm_git_clear(j);
  if (ui->dv_cur >= ui->dv.line_count) {
    ui->dv_cur = ui->dv.line_count ? ui->dv.line_count - 1 : 0;
  }
}

/* the selected path's diff; keep: the same path again (after a stage or a
 * change on disk), the cursor stays where it was */
static void diff_load(GIT_UI *ui, int keep) {
  ctui_wm_git_kill(&ui->dv_job);
  ctui_wm_git_clear(&ui->dv_job);
  ui->dv_err[0] = '\0';
  ui->dv_loading = 0;
  const CTUI_WM_GIT_ENTRY *e = ctui_wm_git_st_entry(ui, ui->st_sel);
  int sec = e ? ui->srows[ui->st_sel].sec : -1;
  if (!keep || !e || sec != ui->dv_sec || strcmp(e->path, ui->dv_path)) {
    ui->dv_cur = ui->dv_top = ui->dv_hscroll = 0;
  }
  ctui_wm_git_view_free(&ui->dv);
  ui->dv_path[0] = '\0';
  if (!e) {
    return;
  }
  snprintf(ui->dv_path, sizeof ui->dv_path, "%s", e->path);
  ui->dv_sec = sec;
  size_t pl = strlen(e->path);
  if (sec == SEC_UNTRACKED && pl && e->path[pl - 1] == '/') {
    snprintf(ui->dv_err, sizeof ui->dv_err,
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
  ui->dv_job.on_done = diff_done;
  ui->dv_job.ctx = ui;
  ui->dv_job.out_max = SHOW_MAX;
  if (ctui_wm_git_start(&ui->dv_job, ui->repo, args) != 0) {
    snprintf(ui->dv_err, sizeof ui->dv_err, "%s", ui->dv_job.err);
    return;
  }
  ui->dv_loading = 1;
}

void ctui_wm_git_status_clear(GIT_UI *ui) {
  ctui_wm_git_kill(&ui->st_job);
  ctui_wm_git_clear(&ui->st_job);
  ctui_wm_git_kill(&ui->dv_job);
  ctui_wm_git_clear(&ui->dv_job);
  ctui_wm_git_entries_free(ui->ents, ui->ent_count);
  ui->ents = NULL;
  ui->ent_count = 0;
  free(ui->srows);
  ui->srows = NULL;
  ui->srow_count = ui->st_sel = ui->st_scroll = 0;
  ui->st_loaded = ui->st_loading = ui->st_again = ui->st_focus = 0;
  ui->st_err[0] = '\0';
  ui->st_sum = (CTUI_WM_GIT_SUMMARY){0};
  ctui_wm_git_view_free(&ui->dv);
  ui->dv_path[0] = ui->dv_err[0] = '\0';
  ui->dv_loading = 0;
}

static void op_done(CTUI_WM_GIT_JOB *j) {
  GIT_UI *ui = j->ctx;
  ui->op_running = 0;
  if (ui->op_patch[0]) {
    unlink(ui->op_patch);
    ui->op_patch[0] = '\0';
  }
  if (j->status != 0 && ui->op_force[0] && strstr(j->err, "not fully merged")) {
    ctui_wm_git_force_ask(ui, ui->op_force);
  } else if (j->status != 0) {
    char why[400];
    /* git's "error: " is said by the status line's colour already */
    const char *e = j->err[0] ? j->err : j->out.s ? j->out.s : "";
    ctui_wm_git_first_line(!strncmp(e, "error: ", 7) ? e + 7 : e, why,
                           sizeof why);
    ctui_wm_git_status(ui, 1, "%s failed: %s", ui->op_what,
                       why[0] ? why : "git said no");
  } else {
    ctui_wm_git_status(ui, 0, "%s", ui->op_what);
  }
  if (ui->op_moves) {
    ui->log_stale = 1;
  }
  ui->op_force[0] = '\0';
  ctui_wm_git_clear(j);
  if (ui->st_loaded || ui->page == PAGE_STATUS) {
    ctui_wm_git_status_refresh(ui);
  }
  if (ui->br_loaded || ui->page == PAGE_BRANCHES) {
    ctui_wm_git_branches_refresh(ui);
  }
  if (ui->log_stale && ui->page == PAGE_LOG && !ctui_wm_git_cv_shown(ui)) {
    ctui_wm_git_log_reload(ui);
  }
}

/* patch (if any) into a file of its own, for git apply: its path, or NULL */
static const char *patch_file(GIT_UI *ui, const CTUI_BUF *patch) {
  const char *dir = getenv("XDG_RUNTIME_DIR");
  snprintf(ui->op_patch, sizeof ui->op_patch, "%s/ctui-git-XXXXXX",
           dir && *dir ? dir : "/tmp");
  int fd = mkstemp(ui->op_patch);
  if (fd < 0) {
    ui->op_patch[0] = '\0';
    return NULL;
  }
  size_t at = 0;
  while (at < patch->len) {
    ssize_t w = write(fd, patch->s + at, patch->len - at);
    if (w <= 0) {
      close(fd);
      unlink(ui->op_patch);
      ui->op_patch[0] = '\0';
      return NULL;
    }
    at += (size_t)w;
  }
  close(fd);
  return ui->op_patch;
}

/* runs git args (a "@PATCH" among them: patch's file) as the one change
 * going on; what says what it did */
void ctui_wm_git_op_start(GIT_UI *ui, const char *what, const char *const *args,
                          const CTUI_BUF *patch, int moves) {
  if (ctui_wm_git_mem_shown(ui)) {
    ctui_wm_git_status(ui, 1, "a clone in memory is only read: K keeps it");
    return;
  }
  if (ui->op_running) {
    ctui_wm_git_status(ui, 1, "busy: %s", ui->op_what);
    return;
  }
  const char *argv[24];
  int n = 0;
  for (int i = 0; args[i] && n < 23; i++) {
    if (!strcmp(args[i], "@PATCH")) {
      const char *f = patch ? patch_file(ui, patch) : NULL;
      if (!f) {
        ctui_wm_git_status(ui, 1, "%s: can't write the patch", what);
        return;
      }
      argv[n++] = f;
    } else {
      argv[n++] = args[i];
    }
  }
  argv[n] = NULL;
  snprintf(ui->op_what, sizeof ui->op_what, "%s", what);
  ui->op_moves = moves;
  ui->op_job.on_done = op_done;
  ui->op_job.ctx = ui;
  if (ctui_wm_git_start(&ui->op_job, ui->repo, argv) != 0) {
    ctui_wm_git_status(ui, 1, "%s: %s", what, ui->op_job.err);
    if (ui->op_patch[0]) {
      unlink(ui->op_patch);
      ui->op_patch[0] = '\0';
    }
    return;
  }
  ui->op_running = 1;
}

/* space on the list: the file into the index or out of it */
void ctui_wm_git_st_toggle_file(GIT_UI *ui) {
  const CTUI_WM_GIT_ENTRY *e = ctui_wm_git_st_entry(ui, ui->st_sel);
  if (!e) {
    return;
  }
  int sec = ui->srows[ui->st_sel].sec;
  if (sec == SEC_STAGED) {
    const char *args[] = {
        "--literal-pathspecs", "reset", "-q", "--", e->path, e->orig, NULL};
    ctui_wm_git_op_start(ui, "unstaged", args, NULL, 0);
  } else {
    const char *args[] = {"--literal-pathspecs", "add", "--", e->path, NULL};
    ctui_wm_git_op_start(ui, sec == SEC_CONFLICT ? "marked resolved" : "staged",
                         args, NULL, 0);
  }
}

/* space on the diff: the cursor's hunk into the index or out of it */
void ctui_wm_git_st_toggle_hunk(GIT_UI *ui) {
  if (ui->dv_loading || !ui->dv_path[0]) {
    return;
  }
  if (ui->dv_sec == SEC_UNTRACKED || ui->dv_sec == SEC_CONFLICT) {
    ctui_wm_git_st_toggle_file(ui);
    return;
  }
  CTUI_BUF patch = {0};
  if (ctui_wm_git_hunk_patch(&ui->dv, ui->dv_cur, &patch) != 0) {
    ctui_wm_git_status(ui, 1,
                       "not in a hunk: move to one ([ ] go hunk to hunk)");
    return;
  }
  if (ui->dv_sec == SEC_STAGED) {
    const char *args[] = {"apply",  "--cached", "-R", "--whitespace=nowarn",
                          "@PATCH", NULL};
    ctui_wm_git_op_start(ui, "hunk unstaged", args, &patch, 0);
  } else {
    const char *args[] = {"apply", "--cached", "--whitespace=nowarn", "@PATCH",
                          NULL};
    ctui_wm_git_op_start(ui, "hunk staged", args, &patch, 0);
  }
  free(patch.s);
}

/* asks text; yes runs g_confirm_args (set by the caller) as what */
void ctui_wm_git_confirm_ask(GIT_UI *ui, const char *title, const char *yes,
                             const char *what, int moves, const char *text) {
  snprintf(ui->confirm_text, sizeof ui->confirm_text, "%s", text);
  snprintf(ui->confirm_what, sizeof ui->confirm_what, "%s", what);
  ui->confirm_moves = moves;
  ui->dlg_kind = DLG_CONFIRM;
  ui->dlg.title = title;
  ui->dlg.text = ui->confirm_text;
  ui->dlg.buttons[0] = yes;
  ui->dlg.buttons[1] = "Cancel";
  ui->dlg.button_count = 2;
  ui->dlg.width = 60;
  ui->dlg.entry = NULL;
  ui->dlg.focus = 1;
  ui->dlg.open = 1;
}

/* d: the worktree's change thrown away (asked first): the file's on the
 * list, the cursor's hunk on the diff; an untracked file deleted */
void ctui_wm_git_st_discard(GIT_UI *ui, int hunk) {
  const CTUI_WM_GIT_ENTRY *e = ctui_wm_git_st_entry(ui, ui->st_sel);
  if (!e) {
    return;
  }
  int sec = ui->srows[ui->st_sel].sec;
  if (sec == SEC_STAGED || sec == SEC_CONFLICT) {
    ctui_wm_git_status(ui, 1,
                       "only what isn't staged is discarded: unstage it first");
    return;
  }
  char q[4300];
  free(ui->confirm_patch.s);
  ui->confirm_patch = (CTUI_BUF){0};
  snprintf(ui->confirm_arg, sizeof ui->confirm_arg, "%s", e->path);
  int n = 0;
  if (sec == SEC_UNTRACKED) {
    ui->confirm_args[n++] = "--literal-pathspecs";
    ui->confirm_args[n++] = "clean";
    ui->confirm_args[n++] = "-f";
    ui->confirm_args[n++] = "-d";
    ui->confirm_args[n++] = "-q";
    ui->confirm_args[n++] = "--";
    ui->confirm_args[n++] = ui->confirm_arg;
    snprintf(q, sizeof q,
             "Delete the untracked %s? It isn't in git: it "
             "can't be got back.",
             e->path);
  } else if (hunk && ui->dv_sec == SEC_UNSTAGED && !ui->dv_loading) {
    if (ctui_wm_git_hunk_patch(&ui->dv, ui->dv_cur, &ui->confirm_patch) != 0) {
      ctui_wm_git_status(ui, 1,
                         "not in a hunk: move to one ([ ] go hunk to hunk)");
      return;
    }
    ui->confirm_args[n++] = "apply";
    ui->confirm_args[n++] = "-R";
    ui->confirm_args[n++] = "--whitespace=nowarn";
    ui->confirm_args[n++] = "@PATCH";
    snprintf(q, sizeof q,
             "Throw away this hunk of %s? What isn't staged "
             "can't be got back.",
             e->path);
  } else {
    ui->confirm_args[n++] = "--literal-pathspecs";
    ui->confirm_args[n++] = "restore";
    ui->confirm_args[n++] = "--worktree";
    ui->confirm_args[n++] = "--";
    ui->confirm_args[n++] = ui->confirm_arg;
    snprintf(q, sizeof q,
             "Throw away the changes to %s that aren't staged? "
             "They can't be got back.",
             e->path);
  }
  ui->confirm_args[n] = NULL;
  ctui_wm_git_confirm_ask(ui, "Discard", "Discard", "discarded", 0, q);
}

void ctui_wm_git_commit_ask(GIT_UI *ui) {
  ui->dlg_kind = DLG_COMMIT;
  ui->dlg.title = "Commit";
  ui->dlg.text = ui->st_sum.staged
                     ? "A one-line message (C: git commit with your editor "
                       "instead). Amend with it empty keeps the last message."
                     : "Nothing is staged: only Amend (the last commit's "
                       "message, or this one).";
  ui->dlg.buttons[0] = "Commit";
  ui->dlg.buttons[1] = "Amend";
  ui->dlg.buttons[2] = "Cancel";
  ui->dlg.button_count = 3;
  ui->dlg.width = 64;
  ui->dlg.entry = &ui->msg_entry;
  ui->dlg.focus = 0;
  ui->dlg.open = 1;
}

void ctui_wm_git_commit_run(GIT_UI *ui, int amend) {
  const char *msg = ui->msg_text;
  while (*msg == ' ') {
    msg++;
  }
  if (!amend && !*msg) {
    ctui_wm_git_status(ui, 1, "a commit needs a message");
    return;
  }
  if (!amend && !ui->st_sum.staged) {
    ctui_wm_git_status(ui, 1, "nothing staged to commit");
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
  ctui_wm_git_op_start(ui, amend ? "amended" : "committed", args, NULL, 1);
  ui->msg_text[0] = '\0';
  ctui_entry_set(&ui->msg_entry, "");
}

/* C / A: git commit [--amend] here, with the user's editor and hooks; a
 * failure waits for Enter so its words can be read */
void ctui_wm_git_commit_here(GIT_UI *ui, int amend) {
  char *argv[] = {"sh",
                  "-c",
                  "git commit \"$@\" || { st=$?; printf '\\n(git commit: "
                  "%d, Enter goes back) ' \"$st\"; read x; exit \"$st\"; }",
                  "sh",
                  amend ? "--amend" : NULL,
                  NULL};
  int rc = ctui_wm_appshell_run_here(ui->repo, argv);
  if (rc == 0) {
    ctui_wm_git_status(ui, 0, amend ? "amended" : "committed");
    ui->log_stale = 1;
  }
  ctui_wm_git_status_refresh(ui);
}
