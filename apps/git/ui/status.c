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

CTUI_WM_GIT_ENTRY *g_ents;
static int g_ent_count;
CTUI_WM_GIT_SUMMARY g_st_sum;
SROW *g_srows;
int g_srow_count, g_st_sel, g_st_scroll, g_st_page;
static CTUI_WM_GIT_JOB g_st_job;
int g_st_loaded, g_st_loading;
static int g_st_again;
char g_st_err[512];
int g_st_focus;
CTUI_WM_GIT_VIEW g_dv;
static CTUI_WM_GIT_JOB g_dv_job;
int g_dv_loading, g_dv_sec;
char g_dv_err[512];
char g_dv_path[4096];
int g_dv_cur, g_dv_top, g_dv_hscroll, g_dv_page;
CTUI_WM_GIT_JOB g_op_job;
int g_op_running;
static int g_op_moves; /* HEAD or a branch */
static char g_op_what[64];
char g_op_patch[4200];
char g_op_force[4096];

static char g_msg_text[1024];
static CTUI_ENTRY g_msg_entry = {.buf = g_msg_text,
                                 .cap = sizeof g_msg_text,
                                 .placeholder = "the commit's message"};

/* --- the status --- */

const CTUI_WM_GIT_ENTRY *ctui_wm_git_st_entry(int row) {
  return row >= 0 && row < g_srow_count && g_srows[row].entry >= 0
             ? &g_ents[g_srows[row].entry]
             : NULL;
}

/* the section's letter for e: the index's or the worktree's */
char ctui_wm_git_st_letter(const CTUI_WM_GIT_ENTRY *e, int sec) {
  return sec == SEC_STAGED                     ? e->x
         : sec == SEC_UNSTAGED                 ? e->y
         : e->kind == CTUI_WM_GIT_ST_UNTRACKED ? '?'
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
  for (int d = dir;; d = -d) {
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

void ctui_wm_git_st_select(int row, int dir) {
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
  const CTUI_WM_GIT_ENTRY *old = ctui_wm_git_st_entry(g_st_sel);
  char path[4096] = "";
  int sec = g_st_sel < g_srow_count ? g_srows[g_st_sel].sec : -1;
  if (old) {
    snprintf(path, sizeof path, "%s", old->path);
  }
  if (j->status != 0) {
    ctui_wm_git_first_line(j->err, g_st_err, sizeof g_st_err);
    if (!g_st_err[0]) {
      snprintf(g_st_err, sizeof g_st_err, "git status failed");
    }
  } else {
    g_st_err[0] = '\0';
    ctui_wm_git_entries_free(g_ents, g_ent_count);
    g_ent_count = ctui_wm_git_status_parse(j->out.s ? j->out.s : "", j->out.len,
                                           &g_st_sum, &g_ents);
    st_rows_build();
  }
  ctui_wm_git_clear(j);
  g_st_loaded = 1;
  int at = -1;
  for (int r = 0; r < g_srow_count && path[0]; r++) {
    const CTUI_WM_GIT_ENTRY *e = ctui_wm_git_st_entry(r);
    if (e && g_srows[r].sec == sec && !strcmp(e->path, path)) {
      at = r;
    }
  }
  int same = at >= 0;
  g_st_sel = st_near(same ? at : g_st_sel, 1);
  if (!ctui_wm_git_st_entry(g_st_sel)) {
    g_st_focus = 0;
  }
  diff_load(same);
  if (g_st_again) {
    g_st_again = 0;
    ctui_wm_git_status_refresh();
  }
}

void ctui_wm_git_status_refresh(void) {
  if (!g_repo[0] || ctui_wm_git_mem_shown()) {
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
    ctui_wm_git_first_line(j->err, g_dv_err, sizeof g_dv_err);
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
  const CTUI_WM_GIT_ENTRY *e = ctui_wm_git_st_entry(g_st_sel);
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

void ctui_wm_git_status_clear(void) {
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

static void op_done(CTUI_WM_GIT_JOB *j) {
  g_op_running = 0;
  if (g_op_patch[0]) {
    unlink(g_op_patch);
    g_op_patch[0] = '\0';
  }
  if (j->status != 0 && g_op_force[0] && strstr(j->err, "not fully merged")) {
    ctui_wm_git_force_ask(g_op_force);
  } else if (j->status != 0) {
    char why[400];
    /* git's "error: " is said by the status line's colour already */
    const char *e = j->err[0] ? j->err : j->out.s ? j->out.s : "";
    ctui_wm_git_first_line(!strncmp(e, "error: ", 7) ? e + 7 : e, why,
                           sizeof why);
    ctui_wm_git_status(1, "%s failed: %s", g_op_what,
                       why[0] ? why : "git said no");
  } else {
    ctui_wm_git_status(0, "%s", g_op_what);
  }
  if (g_op_moves) {
    g_log_stale = 1;
  }
  g_op_force[0] = '\0';
  ctui_wm_git_clear(j);
  if (g_st_loaded || g_page == PAGE_STATUS) {
    ctui_wm_git_status_refresh();
  }
  if (g_br_loaded || g_page == PAGE_BRANCHES) {
    ctui_wm_git_branches_refresh();
  }
  if (g_log_stale && g_page == PAGE_LOG && !ctui_wm_git_cv_shown()) {
    ctui_wm_git_log_reload();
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
void ctui_wm_git_op_start(const char *what, const char *const *args,
                          const CTUI_WM_BUF *patch, int moves) {
  if (ctui_wm_git_mem_shown()) {
    ctui_wm_git_status(1, "a clone in memory is only read: K keeps it");
    return;
  }
  if (g_op_running) {
    ctui_wm_git_status(1, "busy: %s", g_op_what);
    return;
  }
  const char *argv[24];
  int n = 0;
  for (int i = 0; args[i] && n < 23; i++) {
    if (!strcmp(args[i], "@PATCH")) {
      const char *f = patch ? patch_file(patch) : NULL;
      if (!f) {
        ctui_wm_git_status(1, "%s: can't write the patch", what);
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
    ctui_wm_git_status(1, "%s: %s", what, g_op_job.err);
    if (g_op_patch[0]) {
      unlink(g_op_patch);
      g_op_patch[0] = '\0';
    }
    return;
  }
  g_op_running = 1;
}

/* space on the list: the file into the index or out of it */
void ctui_wm_git_st_toggle_file(void) {
  const CTUI_WM_GIT_ENTRY *e = ctui_wm_git_st_entry(g_st_sel);
  if (!e) {
    return;
  }
  int sec = g_srows[g_st_sel].sec;
  if (sec == SEC_STAGED) {
    const char *args[] = {
        "--literal-pathspecs", "reset", "-q", "--", e->path, e->orig, NULL};
    ctui_wm_git_op_start("unstaged", args, NULL, 0);
  } else {
    const char *args[] = {"--literal-pathspecs", "add", "--", e->path, NULL};
    ctui_wm_git_op_start(sec == SEC_CONFLICT ? "marked resolved" : "staged",
                         args, NULL, 0);
  }
}

/* space on the diff: the cursor's hunk into the index or out of it */
void ctui_wm_git_st_toggle_hunk(void) {
  if (g_dv_loading || !g_dv_path[0]) {
    return;
  }
  if (g_dv_sec == SEC_UNTRACKED || g_dv_sec == SEC_CONFLICT) {
    ctui_wm_git_st_toggle_file();
    return;
  }
  CTUI_WM_BUF patch = {0};
  if (ctui_wm_git_hunk_patch(&g_dv, g_dv_cur, &patch) != 0) {
    ctui_wm_git_status(1, "not in a hunk: move to one ([ ] go hunk to hunk)");
    return;
  }
  if (g_dv_sec == SEC_STAGED) {
    const char *args[] = {"apply",  "--cached", "-R", "--whitespace=nowarn",
                          "@PATCH", NULL};
    ctui_wm_git_op_start("hunk unstaged", args, &patch, 0);
  } else {
    const char *args[] = {"apply", "--cached", "--whitespace=nowarn", "@PATCH",
                          NULL};
    ctui_wm_git_op_start("hunk staged", args, &patch, 0);
  }
  free(patch.s);
}

/* asks text; yes runs g_confirm_args (set by the caller) as what */
void ctui_wm_git_confirm_ask(const char *title, const char *yes,
                             const char *what, int moves, const char *text) {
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
void ctui_wm_git_st_discard(int hunk) {
  const CTUI_WM_GIT_ENTRY *e = ctui_wm_git_st_entry(g_st_sel);
  if (!e) {
    return;
  }
  int sec = g_srows[g_st_sel].sec;
  if (sec == SEC_STAGED || sec == SEC_CONFLICT) {
    ctui_wm_git_status(1,
                       "only what isn't staged is discarded: unstage it first");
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
    snprintf(q, sizeof q,
             "Delete the untracked %s? It isn't in git: it "
             "can't be got back.",
             e->path);
  } else if (hunk && g_dv_sec == SEC_UNSTAGED && !g_dv_loading) {
    if (ctui_wm_git_hunk_patch(&g_dv, g_dv_cur, &g_confirm_patch) != 0) {
      ctui_wm_git_status(1, "not in a hunk: move to one ([ ] go hunk to hunk)");
      return;
    }
    g_confirm_args[n++] = "apply";
    g_confirm_args[n++] = "-R";
    g_confirm_args[n++] = "--whitespace=nowarn";
    g_confirm_args[n++] = "@PATCH";
    snprintf(q, sizeof q,
             "Throw away this hunk of %s? What isn't staged "
             "can't be got back.",
             e->path);
  } else {
    g_confirm_args[n++] = "--literal-pathspecs";
    g_confirm_args[n++] = "restore";
    g_confirm_args[n++] = "--worktree";
    g_confirm_args[n++] = "--";
    g_confirm_args[n++] = g_confirm_arg;
    snprintf(q, sizeof q,
             "Throw away the changes to %s that aren't staged? "
             "They can't be got back.",
             e->path);
  }
  g_confirm_args[n] = NULL;
  ctui_wm_git_confirm_ask("Discard", "Discard", "discarded", 0, q);
}

void ctui_wm_git_commit_ask(void) {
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

void ctui_wm_git_commit_run(int amend) {
  const char *msg = g_msg_text;
  while (*msg == ' ') {
    msg++;
  }
  if (!amend && !*msg) {
    ctui_wm_git_status(1, "a commit needs a message");
    return;
  }
  if (!amend && !g_st_sum.staged) {
    ctui_wm_git_status(1, "nothing staged to commit");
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
  ctui_wm_git_op_start(amend ? "amended" : "committed", args, NULL, 1);
  g_msg_text[0] = '\0';
  ctui_entry_set(&g_msg_entry, "");
}

/* C / A: git commit [--amend] here, with the user's editor and hooks; a
 * failure waits for Enter so its words can be read */
void ctui_wm_git_commit_here(int amend) {
  char *argv[] = {"sh",
                  "-c",
                  "git commit \"$@\" || { st=$?; printf '\\n(git commit: "
                  "%d, Enter goes back) ' \"$st\"; read x; exit \"$st\"; }",
                  "sh",
                  amend ? "--amend" : NULL,
                  NULL};
  int rc = ctui_wm_appshell_run_here(g_repo, argv);
  if (rc == 0) {
    ctui_wm_git_status(0, amend ? "amended" : "committed");
    g_log_stale = 1;
  }
  ctui_wm_git_status_refresh();
}
