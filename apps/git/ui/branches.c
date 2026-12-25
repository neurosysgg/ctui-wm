/* ctui-git's Branches page: the branches, remote branches, tags and
 * stashes; switching, creating, renaming, deleting, stashing */
#define _GNU_SOURCE

#include "git_internal.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* a name to type: a new branch's, a tag's, a stash's message */

/* --- the branches, tags and stashes --- */

const CTUI_WM_GIT_REF *ctui_wm_git_br_ref(GIT_UI *ui, int row) {
  return row >= 0 && row < ui->brow_count && ui->brows[row].entry >= 0
             ? &ui->refs[ui->brows[row].entry]
             : NULL;
}

int ctui_wm_git_br_near(GIT_UI *ui, int row, int dir) {
  if (!ui->brow_count) {
    return 0;
  }

  row = row < 0 ? 0 : row >= ui->brow_count ? ui->brow_count - 1 : row;
  for (int step = dir;; step = -step) {
    for (int r = row; r >= 0 && r < ui->brow_count; r += step) {
      if (ui->brows[r].entry >= 0) {
        return r;
      }
    }

    if (step != dir) {
      return row;
    }
  }
}

static void br_rows_build(GIT_UI *ui) {
  free(ui->brows);
  ui->brows = calloc(ui->ref_count + CTUI_WM_GIT_R_KINDS, sizeof *ui->brows);
  ui->brow_count = 0;

  for (int k = 0; ui->brows && k < CTUI_WM_GIT_R_KINDS; k++) {
    int title = ui->brow_count;
    for (int i = 0; i < ui->ref_count; i++) {
      if (ui->refs[i].kind != k) {
        continue;
      }

      if (ui->brow_count == title) {
        ui->brows[ui->brow_count++] = (SROW){k, -1};
      }

      ui->brows[ui->brow_count++] = (SROW){k, i};
    }
  }
}

static void br_done(CTUI_WM_GIT_JOB *job) {
  GIT_UI *ui = job->ctx;
  if (job->status != 0 && job == &ui->br_job) {
    ctui_wm_git_first_line(job->err, ui->br_err, sizeof ui->br_err);
  }

  if (--ui->br_pending > 0) {
    return; /* the other one's still reading */
  }

  const CTUI_WM_GIT_REF *old = ctui_wm_git_br_ref(ui, ui->br_sel);
  char name[512] = "";
  int kind = old ? old->kind : -1;

  if (old) {
    snprintf(name, sizeof name, "%s", old->name);
  }

  ctui_wm_git_refs_free(ui->refs, ui->ref_count);
  ui->refs = NULL;
  ui->ref_count = 0;

  if (!ui->br_err[0]) {
    ctui_wm_git_refs_parse(ui->br_job.out.s ? ui->br_job.out.s : "",
                           ui->br_job.out.len, 0, &ui->refs, &ui->ref_count);
    /* no stashes: git stash list says nothing, or fails in a new repo */
    if (ui->bs_job.status == 0) {
      ctui_wm_git_refs_parse(ui->bs_job.out.s ? ui->bs_job.out.s : "",
                             ui->bs_job.out.len, 1, &ui->refs, &ui->ref_count);
    }
  }

  ctui_wm_git_clear(&ui->br_job);
  ctui_wm_git_clear(&ui->bs_job);
  br_rows_build(ui);
  int at = -1;
  int head = -1;

  for (int r = 0; r < ui->brow_count; r++) {
    const CTUI_WM_GIT_REF *ref = ctui_wm_git_br_ref(ui, r);
    if (ref && ref->kind == kind && !strcmp(ref->name, name)) {
      at = r;
    }

    if (ref && ref->head) {
      head = r;
    }
  }

  /* the first read starts on the branch HEAD is on */
  ui->br_sel = ctui_wm_git_br_near(ui,
                                   at >= 0                       ? at
                                   : !ui->br_loaded && head >= 0 ? head
                                                                 : ui->br_sel,
                                   1);
  ui->br_loaded = 1;

  if (ui->br_again) {
    ui->br_again = 0;
    ctui_wm_git_branches_refresh(ui);
  }
}

void ctui_wm_git_branches_refresh(GIT_UI *ui) {
  if (!ui->repo[0]) {
    return;
  }

  if (ui->br_pending) {
    ui->br_again = 1;
    return;
  }

  ui->br_err[0] = '\0';
  const char *refs[] = {"for-each-ref",
                        CTUI_WM_GIT_REFS_FORMAT,
                        "--sort=-creatordate",
                        "refs/heads",
                        "refs/remotes",
                        "refs/tags",
                        NULL};
  const char *stash[] = {"stash", "list", CTUI_WM_GIT_STASH_FORMAT, NULL};

  ui->br_job.on_done = ui->bs_job.on_done = br_done;
  ui->br_job.ctx = ui->bs_job.ctx = ui;

  if (ctui_wm_git_start(&ui->br_job, ui->repo, refs) != 0) {
    snprintf(ui->br_err, sizeof ui->br_err, "%s", ui->br_job.err);
    return;
  }

  ui->br_pending = 1;
  if (ctui_wm_git_start(&ui->bs_job, ui->repo, stash) == 0) {
    ui->br_pending++;
  }

  else {
    ui->bs_job.status = -1;
  }
}

void ctui_wm_git_branches_clear(GIT_UI *ui) {
  ctui_wm_git_kill(&ui->br_job);
  ctui_wm_git_clear(&ui->br_job);
  ctui_wm_git_kill(&ui->bs_job);
  ctui_wm_git_clear(&ui->bs_job);
  ctui_wm_git_refs_free(ui->refs, ui->ref_count);
  ui->refs = NULL;
  ui->ref_count = 0;
  free(ui->brows);
  ui->brows = NULL;
  ui->brow_count = ui->br_sel = ui->br_scroll = 0;
  ui->br_loaded = ui->br_pending = ui->br_again = 0;
  ui->br_err[0] = '\0';
}

/* the local branch named name, if there is one */
static const CTUI_WM_GIT_REF *br_local(GIT_UI *ui, const char *name) {
  for (int i = 0; i < ui->ref_count; i++) {
    if (ui->refs[i].kind == CTUI_WM_GIT_R_LOCAL &&
        !strcmp(ui->refs[i].name, name)) {
      return &ui->refs[i];
    }
  }

  return NULL;
}

/* Enter: onto the branch; a remote one through a local branch following
 * it (made when there's none); a tag detached; a stash shown */
void ctui_wm_git_br_switch(GIT_UI *ui) {
  const CTUI_WM_GIT_REF *ref = ctui_wm_git_br_ref(ui, ui->br_sel);
  if (!ref) {
    return;
  }

  if (ref->kind == CTUI_WM_GIT_R_STASH) {
    ctui_wm_git_commit_open(ui, ref->name);
    return;
  }

  if (ref->head) {
    ctui_wm_git_status(ui, 0, "already on %s", ref->name);
    return;
  }

  char what[128];
  snprintf(what, sizeof what, "on %.100s", ref->name);

  if (ref->kind == CTUI_WM_GIT_R_LOCAL) {
    const char *args[] = {"switch", "--no-guess", "--", ref->name, NULL};
    ctui_wm_git_op_start(ui, what, args, NULL, 1);
  }

  else if (ref->kind == CTUI_WM_GIT_R_TAG) {
    const char *args[] = {"switch", "--detach", ref->full, NULL};
    snprintf(what, sizeof what, "on %.100s (detached)", ref->name);
    ctui_wm_git_op_start(ui, what, args, NULL, 1);
  }

  else {
    const char *slash = strchr(ref->name, '/');
    const char *local = slash ? slash + 1 : ref->name;

    snprintf(what, sizeof what, "on %.100s", local);
    if (br_local(ui, local)) {
      const char *args[] = {"switch", "--no-guess", "--", local, NULL};
      ctui_wm_git_op_start(ui, what, args, NULL, 1);
    }

    else {
      const char *args[] = {"switch", "-c", local, "--track", ref->name, NULL};
      ctui_wm_git_op_start(ui, what, args, NULL, 1);
    }
  }
}

void ctui_wm_git_name_ask(GIT_UI *ui, int kind, const char *title,
                          const char *text, const char *fill,
                          const char *placeholder) {
  ui->dlg_kind = kind;
  ctui_entry_set(&ui->name_entry, fill ? fill : "");
  ui->name_entry.placeholder = placeholder;
  ui->dlg.title = title;
  ui->dlg.text = text;
  ui->dlg.buttons[0] = kind == DLG_BRANCH  ? "Create and switch"
                       : kind == DLG_STASH ? "Stash"
                       : kind == DLG_TAG   ? "Tag"
                                           : "Rename";
  ui->dlg.buttons[1] = kind == DLG_BRANCH  ? "Create"
                       : kind == DLG_STASH ? "With untracked"
                                           : "Cancel";
  ui->dlg.buttons[2] = "Cancel";
  ui->dlg.button_count = kind == DLG_BRANCH || kind == DLG_STASH ? 3 : 2;
  ui->dlg.width = 64;
  ui->dlg.entry = &ui->name_entry;
  ui->dlg.focus = 0;
  ui->dlg.open = 1;
}

/* a picked button of a name dialog (0, or 1 where it has a second one) */
void ctui_wm_git_name_done(GIT_UI *ui, int pick) {
  const char *name = ui->name_text;
  while (*name == ' ') {
    name++;
  }

  if (ui->dlg_kind == DLG_STASH) {
    const char *args[8];
    int count = 0;

    args[count++] = "stash";
    args[count++] = "push";

    if (pick == 1) {
      args[count++] = "--include-untracked";
    }

    if (*name) {
      args[count++] = "-m";
      args[count++] = name;
    }

    args[count] = NULL;
    ctui_wm_git_op_start(ui, "stashed", args, NULL, 0);
    return;
  }

  if (ui->dlg_kind == DLG_RENAME && pick != 0) {
    return;
  }

  if (ui->dlg_kind == DLG_TAG && pick != 0) {
    return;
  }

  if (!*name) {
    ctui_wm_git_status(ui, 1, "a name, please");
    return;
  }

  char what[160];
  if (ui->dlg_kind == DLG_BRANCH) {
    snprintf(what, sizeof what, "%s %.100s", pick == 0 ? "on new" : "made",
             name);
    const char *switch_args[] = {"switch", "-c", name, ui->name_at, NULL};
    const char *branch_args[] = {"branch", "--", name, ui->name_at, NULL};

    ctui_wm_git_op_start(ui, what, pick == 0 ? switch_args : branch_args, NULL,
                         1);
  }

  else if (ui->dlg_kind == DLG_TAG) {
    snprintf(what, sizeof what, "tagged %.100s", name);
    const char *args[] = {"tag", "--", name, ui->name_at, NULL};

    ctui_wm_git_op_start(ui, what, args, NULL, 1);
  }

  else if (ui->dlg_kind == DLG_RENAME) {
    snprintf(what, sizeof what, "renamed to %.100s", name);
    const char *args[] = {"branch", "-m", "--", ui->name_at, name, NULL};

    ctui_wm_git_op_start(ui, what, args, NULL, 1);
  }
}

/* where n and t start: the selected ref (a stash: HEAD) */
void ctui_wm_git_br_at(GIT_UI *ui) {
  const CTUI_WM_GIT_REF *ref = ctui_wm_git_br_ref(ui, ui->br_sel);
  snprintf(ui->name_at, sizeof ui->name_at, "%s",
           ref && ref->kind != CTUI_WM_GIT_R_STASH ? ref->full : "HEAD");
}

void ctui_wm_git_force_ask(GIT_UI *ui, const char *branch) {
  int count = 0;
  snprintf(ui->confirm_arg, sizeof ui->confirm_arg, "%s", branch);
  ui->confirm_args[count++] = "branch";
  ui->confirm_args[count++] = "-D";
  ui->confirm_args[count++] = "--";
  ui->confirm_args[count++] = ui->confirm_arg;
  ui->confirm_args[count] = NULL;
  char query[700];

  snprintf(query, sizeof query,
           "%.500s isn't merged into HEAD or its upstream: "
           "its commits may then only be in the reflog. Delete it anyway?",
           branch);
  ctui_wm_git_confirm_ask(ui, "Delete", "Delete", "deleted", 1, query);
}

/* d: the branch, tag or stash, asked first; remote branches are the
 * remote's (local-only: nothing is pushed) */
void ctui_wm_git_br_delete(GIT_UI *ui) {
  const CTUI_WM_GIT_REF *ref = ctui_wm_git_br_ref(ui, ui->br_sel);
  if (!ref) {
    return;
  }

  if (ref->kind == CTUI_WM_GIT_R_REMOTE) {
    ctui_wm_git_status(
        ui, 1, "a remote branch: only the remote deletes it (git push)");
    return;
  }

  if (ref->head) {
    ctui_wm_git_status(ui, 1, "HEAD is on %s: switch to another branch first",
                       ref->name);
    return;
  }

  char query[700];
  int count = 0;

  snprintf(ui->confirm_arg, sizeof ui->confirm_arg, "%s", ref->name);
  free(ui->confirm_patch.s);
  ui->confirm_patch = (CTUI_BUF){0};

  if (ref->kind == CTUI_WM_GIT_R_LOCAL) {
    ui->confirm_args[count++] = "branch";
    ui->confirm_args[count++] = "-d";
    ui->confirm_args[count++] = "--";
    snprintf(query, sizeof query, "Delete the branch %.500s?", ref->name);
  }

  else if (ref->kind == CTUI_WM_GIT_R_TAG) {
    ui->confirm_args[count++] = "tag";
    ui->confirm_args[count++] = "-d";
    ui->confirm_args[count++] = "--";
    snprintf(query, sizeof query, "Delete the tag %.500s?", ref->name);
  }

  else {
    ui->confirm_args[count++] = "stash";
    ui->confirm_args[count++] = "drop";
    snprintf(query, sizeof query,
             "Drop %.100s (%.400s)? Its changes are then gone.", ref->name,
             ref->subject);
  }

  ui->confirm_args[count++] = ui->confirm_arg;
  ui->confirm_args[count] = NULL;
  ctui_wm_git_confirm_ask(
      ui, ref->kind == CTUI_WM_GIT_R_STASH ? "Drop" : "Delete",
      ref->kind == CTUI_WM_GIT_R_STASH ? "Drop" : "Delete",
      ref->kind == CTUI_WM_GIT_R_STASH ? "dropped" : "deleted", 1, query);
}
