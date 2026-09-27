/* ctui-git's Branches page: the branches, remote branches, tags and
 * stashes; switching, creating, renaming, deleting, stashing */
#define _GNU_SOURCE

#include "git_internal.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

CTUI_WM_GIT_REF *g_refs;
int g_ref_count;
SROW *g_brows;
int g_brow_count, g_br_sel, g_br_scroll, g_br_page;
static CTUI_WM_GIT_JOB g_br_job, g_bs_job;
int g_br_loaded;
static int g_br_pending, g_br_again;
char g_br_err[512];

/* a name to type: a new branch's, a tag's, a stash's message */
static char g_name_text[512];
static CTUI_ENTRY g_name_entry = {.buf = g_name_text,
                                  .cap = sizeof g_name_text};

/* --- the branches, tags and stashes --- */

const CTUI_WM_GIT_REF *ctui_wm_git_br_ref(int row) {
  return row >= 0 && row < g_brow_count && g_brows[row].entry >= 0
             ? &g_refs[g_brows[row].entry]
             : NULL;
}

int ctui_wm_git_br_near(int row, int dir) {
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
    ctui_wm_git_first_line(j->err, g_br_err, sizeof g_br_err);
  }
  if (--g_br_pending > 0) {
    return; /* the other one's still reading */
  }
  const CTUI_WM_GIT_REF *old = ctui_wm_git_br_ref(g_br_sel);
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
    const CTUI_WM_GIT_REF *f = ctui_wm_git_br_ref(r);
    if (f && f->kind == kind && !strcmp(f->name, name)) {
      at = r;
    }
    if (f && f->head) {
      head = r;
    }
  }
  /* the first read starts on the branch HEAD is on */
  g_br_sel = ctui_wm_git_br_near(at >= 0                     ? at
                                 : !g_br_loaded && head >= 0 ? head
                                                             : g_br_sel,
                                 1);
  g_br_loaded = 1;
  if (g_br_again) {
    g_br_again = 0;
    ctui_wm_git_branches_refresh();
  }
}

void ctui_wm_git_branches_refresh(void) {
  if (!g_repo[0]) {
    return;
  }
  if (g_br_pending) {
    g_br_again = 1;
    return;
  }
  g_br_err[0] = '\0';
  const char *refs[] = {"for-each-ref",
                        CTUI_WM_GIT_REFS_FORMAT,
                        "--sort=-creatordate",
                        "refs/heads",
                        "refs/remotes",
                        "refs/tags",
                        NULL};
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

void ctui_wm_git_branches_clear(void) {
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
void ctui_wm_git_br_switch(void) {
  const CTUI_WM_GIT_REF *r = ctui_wm_git_br_ref(g_br_sel);
  if (!r) {
    return;
  }
  if (r->kind == CTUI_WM_GIT_R_STASH) {
    ctui_wm_git_commit_open(r->name);
    return;
  }
  if (r->head) {
    ctui_wm_git_status(0, "already on %s", r->name);
    return;
  }
  char what[128];
  snprintf(what, sizeof what, "on %.100s", r->name);
  if (r->kind == CTUI_WM_GIT_R_LOCAL) {
    const char *args[] = {"switch", "--no-guess", "--", r->name, NULL};
    ctui_wm_git_op_start(what, args, NULL, 1);
  } else if (r->kind == CTUI_WM_GIT_R_TAG) {
    const char *args[] = {"switch", "--detach", r->full, NULL};
    snprintf(what, sizeof what, "on %.100s (detached)", r->name);
    ctui_wm_git_op_start(what, args, NULL, 1);
  } else {
    const char *slash = strchr(r->name, '/');
    const char *local = slash ? slash + 1 : r->name;
    snprintf(what, sizeof what, "on %.100s", local);
    if (br_local(local)) {
      const char *args[] = {"switch", "--no-guess", "--", local, NULL};
      ctui_wm_git_op_start(what, args, NULL, 1);
    } else {
      const char *args[] = {"switch", "-c", local, "--track", r->name, NULL};
      ctui_wm_git_op_start(what, args, NULL, 1);
    }
  }
}

void ctui_wm_git_name_ask(int kind, const char *title, const char *text,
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
void ctui_wm_git_name_done(int pick) {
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
    ctui_wm_git_op_start("stashed", args, NULL, 0);
    return;
  }
  if (g_dlg_kind == DLG_RENAME && pick != 0) {
    return;
  }
  if (g_dlg_kind == DLG_TAG && pick != 0) {
    return;
  }
  if (!*name) {
    ctui_wm_git_status(1, "a name, please");
    return;
  }
  char what[160];
  if (g_dlg_kind == DLG_BRANCH) {
    snprintf(what, sizeof what, "%s %.100s", pick == 0 ? "on new" : "made",
             name);
    const char *sw[] = {"switch", "-c", name, g_name_at, NULL};
    const char *br[] = {"branch", "--", name, g_name_at, NULL};
    ctui_wm_git_op_start(what, pick == 0 ? sw : br, NULL, 1);
  } else if (g_dlg_kind == DLG_TAG) {
    snprintf(what, sizeof what, "tagged %.100s", name);
    const char *args[] = {"tag", "--", name, g_name_at, NULL};
    ctui_wm_git_op_start(what, args, NULL, 1);
  } else if (g_dlg_kind == DLG_RENAME) {
    snprintf(what, sizeof what, "renamed to %.100s", name);
    const char *args[] = {"branch", "-m", "--", g_name_at, name, NULL};
    ctui_wm_git_op_start(what, args, NULL, 1);
  }
}

/* where n and t start: the selected ref (a stash: HEAD) */
void ctui_wm_git_br_at(void) {
  const CTUI_WM_GIT_REF *r = ctui_wm_git_br_ref(g_br_sel);
  snprintf(g_name_at, sizeof g_name_at, "%s",
           r && r->kind != CTUI_WM_GIT_R_STASH ? r->full : "HEAD");
}

void ctui_wm_git_force_ask(const char *branch) {
  int n = 0;
  snprintf(g_confirm_arg, sizeof g_confirm_arg, "%s", branch);
  g_confirm_args[n++] = "branch";
  g_confirm_args[n++] = "-D";
  g_confirm_args[n++] = "--";
  g_confirm_args[n++] = g_confirm_arg;
  g_confirm_args[n] = NULL;
  char q[700];
  snprintf(q, sizeof q,
           "%.500s isn't merged into HEAD or its upstream: "
           "its commits may then only be in the reflog. Delete it anyway?",
           branch);
  ctui_wm_git_confirm_ask("Delete", "Delete", "deleted", 1, q);
}

/* d: the branch, tag or stash, asked first; remote branches are the
 * remote's (local-only: nothing is pushed) */
void ctui_wm_git_br_delete(void) {
  const CTUI_WM_GIT_REF *r = ctui_wm_git_br_ref(g_br_sel);
  if (!r) {
    return;
  }
  if (r->kind == CTUI_WM_GIT_R_REMOTE) {
    ctui_wm_git_status(
        1, "a remote branch: only the remote deletes it (git push)");
    return;
  }
  if (r->head) {
    ctui_wm_git_status(1, "HEAD is on %s: switch to another branch first",
                       r->name);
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
  ctui_wm_git_confirm_ask(
      r->kind == CTUI_WM_GIT_R_STASH ? "Drop" : "Delete",
      r->kind == CTUI_WM_GIT_R_STASH ? "Drop" : "Delete",
      r->kind == CTUI_WM_GIT_R_STASH ? "dropped" : "deleted", 1, q);
}
