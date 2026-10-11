/* ctui-git's keys and mouse, page by page, and the dialog's answers */
#define _GNU_SOURCE

#include "git_internal.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* --- input --- */

/* a page that shows a repo wants one open (unless there are none) */
static int page_ok(GIT_UI *ui, int page) {
  return page == PAGE_REPOS || page == PAGE_GITHUB || ui->repo[0] ||
         !ui->repo_count;
}

/* to page; one that wants a repo is skipped in dir (Tab's), or stays
 * where it is (0: a click) */
static void page_set(GIT_UI *ui, int page, int dir) {
  page = (page + PAGES) % PAGES;
  if (!page_ok(ui, page)) {
    ctui_wm_git_status(ui, 0, "pick a repo first: Enter on it");
    while (dir && !page_ok(ui, page)) {
      page = (page + dir + PAGES) % PAGES;
    }
    if (!page_ok(ui, page)) {
      return;
    }
  }
  ui->page = page;
  if (ui->page == PAGE_STATUS) {
    ctui_wm_git_status_refresh(ui);
  } else if (ui->page == PAGE_BRANCHES) {
    ctui_wm_git_branches_refresh(ui);
  } else if (ui->page == PAGE_LOG && !ctui_wm_git_cv_shown(ui) &&
             ui->log_stale) {
    ctui_wm_git_log_reload(ui);
  }
}

static void filter_ask(GIT_UI *ui) {
  ui->dlg_kind = DLG_FILTER;
  ctui_entry_set(&ui->filter_entry, ui->filter);
  ui->dlg.title = "Filter the log";
  ui->dlg.text = "Commits whose message has these words (any case); "
                 "\"@name\" for an author's, \":path\" for a file's or a "
                 "directory's history.";
  ui->dlg.buttons[0] = "Filter";
  ui->dlg.buttons[1] = "Clear";
  ui->dlg.buttons[2] = "Cancel";
  ui->dlg.button_count = 3;
  ui->dlg.width = 60;
  ui->dlg.entry = &ui->filter_entry;
  ui->dlg.focus = 0;
  ui->dlg.open = 1;
}

static void dialog_done(GIT_UI *ui, int pick) {
  if (ui->dlg_kind >= DLG_BRANCH) {
    if (pick == 0 || pick == 1) {
      ctui_wm_git_name_done(ui, pick);
    }
  } else if (ui->dlg_kind == DLG_COMMIT) {
    if (pick == 0 || pick == 1) {
      ctui_wm_git_commit_run(ui, pick == 1);
    }
  } else if (ui->dlg_kind == DLG_SEARCH) {
    ctui_wm_git_gh_asked(ui, pick);
  } else if (ui->dlg_kind == DLG_FIND) {
    ctui_wm_git_ghb_found(ui, pick);
  } else if (ui->dlg_kind == DLG_CLONE) {
    ctui_wm_git_mem_asked(ui, pick);
  } else if (ui->dlg_kind == DLG_KEEP) {
    ctui_wm_git_mem_keep_done(ui, pick);
  } else if (ui->dlg_kind == DLG_CONFIRM) {
    if (pick == 0) {
      ctui_wm_git_op_start(ui, ui->confirm_what, ui->confirm_args,
                           &ui->confirm_patch, ui->confirm_moves);
      if (ui->op_running && !strcmp(ui->confirm_args[0], "branch") &&
          !strcmp(ui->confirm_args[1], "-d")) {
        snprintf(ui->op_force, sizeof ui->op_force, "%s", ui->confirm_arg);
      }
    }
    free(ui->confirm_patch.s);
    ui->confirm_patch = (CTUI_BUF){0};
  } else if (pick == 0 || pick == 1) {
    snprintf(ui->filter, sizeof ui->filter, "%s",
             pick == 0 ? ui->filter_text : "");
    ctui_wm_git_log_start(ui);
  }
}

static int commit_key(GIT_UI *ui, const CTUI_KEYPRESS_EVENT_DATA *kp) {
  int page = ui->cv_page > 1 ? ui->cv_page - 1 : 1;
  switch (kp->type) {
  case CTUI_KEY_ESC:
    ctui_wm_git_commit_close(ui);
    return 1;
  case CTUI_KEY_UP:
    ctui_wm_git_cv_scroll(ui, ui->cv_top - 1);
    return 1;
  case CTUI_KEY_DOWN:
    ctui_wm_git_cv_scroll(ui, ui->cv_top + 1);
    return 1;
  case CTUI_KEY_PGUP:
    ctui_wm_git_cv_scroll(ui, ui->cv_top - page);
    return 1;
  case CTUI_KEY_PGDN:
    ctui_wm_git_cv_scroll(ui, ui->cv_top + page);
    return 1;
  case CTUI_KEY_HOME:
    ctui_wm_git_cv_scroll(ui, 0);
    return 1;
  case CTUI_KEY_END:
    ctui_wm_git_cv_scroll(ui, ui->cv.line_count);
    return 1;
  case CTUI_KEY_LEFT:
    ui->cv_hscroll = ui->cv_hscroll > 8 ? ui->cv_hscroll - 8 : 0;
    return 1;
  case CTUI_KEY_RIGHT:
    ui->cv_hscroll += 8;
    return 1;
  case CTUI_KEY_CHAR:
    switch (kp->ch) {
    case ' ':
      ctui_wm_git_cv_scroll(ui, ui->cv_top + page);
      return 1;
    case 'b':
      ctui_wm_git_cv_scroll(ui, ui->cv_top - page);
      return 1;
    case ']':
    case 'n':
      ctui_wm_git_cv_file(ui, 1);
      return 1;
    case '[':
    case 'p':
      ctui_wm_git_cv_file(ui, -1);
      return 1;
    case 'y':
      if (ui->cv.hash[0]) {
        ctui_wm_git_clip(ui->cv.hash);
        ctui_wm_git_status(ui, 0, "copied %s", ui->cv.hash);
      }
      return 1;
    }
    break;
  default:
    break;
  }
  return 0;
}

static int log_key(GIT_UI *ui, const CTUI_KEYPRESS_EVENT_DATA *kp) {
  const ROW *r = ctui_wm_git_log_selected(ui);
  if (kp->type == CTUI_KEY_CHAR) {
    switch (kp->ch) {
    case '/':
      filter_ask(ui);
      return 1;
    case 'a':
      ui->log_all = !ui->log_all;
      ctui_wm_git_log_reload(ui);
      return 1;
    case 'r':
      ctui_wm_git_log_reload(ui);
      return 1;
    case 'y':
      if (r) {
        ctui_wm_git_clip(r->c.hash);
        ctui_wm_git_status(ui, 0, "copied %s", r->c.hash);
      }
      return 1;
    }
  }
  if (kp->type == CTUI_KEY_ESC && (ui->filter[0] || ui->log_ref[0])) {
    if (ui->filter[0]) {
      ui->filter[0] = '\0';
    } else {
      ui->log_ref[0] = '\0';
    }
    ctui_wm_git_log_start(ui);
    return 1;
  }
  int what = ctui_table_key(&ui->log_table, kp);
  if (what == CTUI_TABLE_ACTIVATE && r) {
    ctui_wm_git_commit_open(ui, r->c.hash);
  }
  ctui_wm_git_log_more(ui);
  return what != CTUI_TABLE_NONE;
}

/* the diff's cursor to the next / previous hunk's first line */
static void dv_hunk(GIT_UI *ui, int dir) {
  for (int i = ui->dv_cur + dir; i >= 0 && i < ui->dv.line_count; i += dir) {
    if (ui->dv.lines[i].kind == CTUI_WM_GIT_L_HUNK) {
      ui->dv_cur = i + 1 < ui->dv.line_count ? i + 1 : i;
      return;
    }
  }
}

static void dv_move(GIT_UI *ui, int to) {
  int max = ui->dv.line_count - 1;
  ui->dv_cur = to > max ? max : to;
  ui->dv_cur = ui->dv_cur < 0 ? 0 : ui->dv_cur;
}

static int st_diff_key(GIT_UI *ui, const CTUI_KEYPRESS_EVENT_DATA *kp) {
  int page = ui->dv_page > 1 ? ui->dv_page - 1 : 1;
  switch (kp->type) {
  case CTUI_KEY_ESC:
    ui->st_focus = 0;
    return 1;
  case CTUI_KEY_UP:
    dv_move(ui, ui->dv_cur - 1);
    return 1;
  case CTUI_KEY_DOWN:
    dv_move(ui, ui->dv_cur + 1);
    return 1;
  case CTUI_KEY_PGUP:
    dv_move(ui, ui->dv_cur - page);
    return 1;
  case CTUI_KEY_PGDN:
    dv_move(ui, ui->dv_cur + page);
    return 1;
  case CTUI_KEY_HOME:
    dv_move(ui, 0);
    return 1;
  case CTUI_KEY_END:
    dv_move(ui, ui->dv.line_count);
    return 1;
  case CTUI_KEY_LEFT:
    ui->dv_hscroll = ui->dv_hscroll > 8 ? ui->dv_hscroll - 8 : 0;
    return 1;
  case CTUI_KEY_RIGHT:
    ui->dv_hscroll += 8;
    return 1;
  case CTUI_KEY_CHAR:
    switch (kp->ch) {
    case ' ':
      ctui_wm_git_st_toggle_hunk(ui);
      return 1;
    case 'd':
      ctui_wm_git_st_discard(ui, 1);
      return 1;
    case ']':
    case 'n':
      dv_hunk(ui, 1);
      return 1;
    case '[':
    case 'p': {
      /* the start of this hunk, or of the one before when there already */
      int f, t;
      if (ctui_wm_git_hunk_at(&ui->dv, ui->dv_cur, &f, &t) == 0 &&
          ui->dv_cur > f + 1) {
        ui->dv_cur = f + 1 < t ? f + 1 : f;
      } else if (ctui_wm_git_hunk_at(&ui->dv, ui->dv_cur, &f, &t) == 0) {
        int pf, pt;
        if (f > 0 && ctui_wm_git_hunk_at(&ui->dv, f - 1, &pf, &pt) == 0) {
          ui->dv_cur = pf + 1 < pt ? pf + 1 : pf;
        }
      } else {
        dv_hunk(ui, -1);
      }
      return 1;
    }
    }
    break;
  default:
    break;
  }
  return 0;
}

static int status_key(GIT_UI *ui, const CTUI_KEYPRESS_EVENT_DATA *kp) {
  if (kp->type == CTUI_KEY_CHAR) {
    switch (kp->ch) {
    case 'r':
      ctui_wm_git_status_refresh(ui);
      return 1;
    case 'a': {
      const char *args[] = {"add", "-A", NULL};
      ctui_wm_git_op_start(ui, "staged everything", args, NULL, 0);
      return 1;
    }
    case 'u': {
      const char *args[] = {"reset", "-q", NULL};
      ctui_wm_git_op_start(ui, "unstaged everything", args, NULL, 0);
      return 1;
    }
    case 'c':
      ctui_wm_git_commit_ask(ui);
      return 1;
    case 'C':
      ctui_wm_git_commit_here(ui, 0);
      return 1;
    case 'A':
      ctui_wm_git_commit_here(ui, 1);
      return 1;
    }
  }
  if (ui->st_focus) {
    return st_diff_key(ui, kp);
  }
  int page = ui->st_page > 1 ? ui->st_page - 1 : 1;
  switch (kp->type) {
  case CTUI_KEY_UP:
    ctui_wm_git_st_select(ui, ui->st_sel - 1, -1);
    return 1;
  case CTUI_KEY_DOWN:
    ctui_wm_git_st_select(ui, ui->st_sel + 1, 1);
    return 1;
  case CTUI_KEY_PGUP:
    ctui_wm_git_st_select(ui, ui->st_sel - page, -1);
    return 1;
  case CTUI_KEY_PGDN:
    ctui_wm_git_st_select(ui, ui->st_sel + page, 1);
    return 1;
  case CTUI_KEY_HOME:
    ctui_wm_git_st_select(ui, 0, 1);
    return 1;
  case CTUI_KEY_END:
    ctui_wm_git_st_select(ui, ui->srow_count - 1, -1);
    return 1;
  case CTUI_KEY_ENTER:
  case CTUI_KEY_RIGHT:
    if (ctui_wm_git_st_entry(ui, ui->st_sel) && ui->dv.line_count) {
      ui->st_focus = 1;
      if (ctui_wm_git_hunk_at(&ui->dv, ui->dv_cur, &(int){0}, &(int){0}) != 0) {
        ui->dv_cur = -1;
        dv_hunk(ui, 1);
        dv_move(ui, ui->dv_cur);
      }
    }
    return 1;
  case CTUI_KEY_CHAR:
    if (kp->ch == ' ') {
      ctui_wm_git_st_toggle_file(ui);
      return 1;
    }
    if (kp->ch == 'd') {
      ctui_wm_git_st_discard(ui, 0);
      return 1;
    }
    break;
  default:
    break;
  }
  return 0;
}

static int branches_key(GIT_UI *ui, const CTUI_KEYPRESS_EVENT_DATA *kp) {
  const CTUI_WM_GIT_REF *r = ctui_wm_git_br_ref(ui, ui->br_sel);
  int page = ui->br_page > 1 ? ui->br_page - 1 : 1;
  switch (kp->type) {
  case CTUI_KEY_UP:
    ui->br_sel = ctui_wm_git_br_near(ui, ui->br_sel - 1, -1);
    return 1;
  case CTUI_KEY_DOWN:
    ui->br_sel = ctui_wm_git_br_near(ui, ui->br_sel + 1, 1);
    return 1;
  case CTUI_KEY_PGUP:
    ui->br_sel = ctui_wm_git_br_near(ui, ui->br_sel - page, -1);
    return 1;
  case CTUI_KEY_PGDN:
    ui->br_sel = ctui_wm_git_br_near(ui, ui->br_sel + page, 1);
    return 1;
  case CTUI_KEY_HOME:
    ui->br_sel = ctui_wm_git_br_near(ui, 0, 1);
    return 1;
  case CTUI_KEY_END:
    ui->br_sel = ctui_wm_git_br_near(ui, ui->brow_count - 1, -1);
    return 1;
  case CTUI_KEY_ENTER:
    if (!ctui_wm_git_mem_shown(ui)) {
      ctui_wm_git_br_switch(ui);
      return 1;
    }
    if (r && r->kind == CTUI_WM_GIT_R_STASH) {
      return 1;
    }
    break; /* nothing checked out: its log (l) */
  case CTUI_KEY_CHAR:
    if (ctui_wm_git_mem_shown(ui) && kp->ch > 0 && kp->ch < 0x80 &&
        strchr("ntRdsap", (int)kp->ch)) {
      ctui_wm_git_status(ui, 1, "a clone in memory is only read: K keeps it");
      return 1;
    }
    break;
  default:
    return 0;
  }
  switch (kp->type == CTUI_KEY_ENTER ? 'l' : kp->ch) {
  case 'r':
    ctui_wm_git_branches_refresh(ui);
    return 1;
  case 'l':
    if (r) {
      snprintf(ui->log_ref, sizeof ui->log_ref, "%s", r->full);
      snprintf(ui->log_ref_name, sizeof ui->log_ref_name, "%s", r->name);
      ui->filter[0] = '\0';
      ui->view = VIEW_LOG;
      ctui_wm_git_log_start(ui);
      ui->page = PAGE_LOG;
    }
    return 1;
  case 'n':
    ctui_wm_git_br_at(ui);
    ctui_wm_git_name_ask(ui, DLG_BRANCH, "New branch",
                         "A branch at the selection (a stash: at HEAD).", NULL,
                         "its name");
    return 1;
  case 't':
    ctui_wm_git_br_at(ui);
    ctui_wm_git_name_ask(
        ui, DLG_TAG, "New tag",
        "A tag (lightweight) at the selection (a stash: at HEAD).", NULL,
        "its name");
    return 1;
  case 'R':
    if (!r || r->kind != CTUI_WM_GIT_R_LOCAL) {
      ctui_wm_git_status(ui, 1, "only a local branch is renamed here");
      return 1;
    }
    snprintf(ui->name_at, sizeof ui->name_at, "%s", r->name);
    ctui_wm_git_name_ask(ui, DLG_RENAME, "Rename", "The branch's new name.",
                         r->name, NULL);
    return 1;
  case 'd':
    ctui_wm_git_br_delete(ui);
    return 1;
  case 's':
    ctui_wm_git_name_ask(
        ui, DLG_STASH, "Stash",
        "Puts the changes aside (staged and not; With untracked: new "
        "files too), the worktree clean again. A message, if you like.",
        NULL, "a message (optional)");
    return 1;
  case 'a':
  case 'p':
    if (!r || r->kind != CTUI_WM_GIT_R_STASH) {
      ctui_wm_git_status(ui, 1, "select a stash first");
      return 1;
    }
    {
      const char *args[] = {"stash", kp->ch == 'a' ? "apply" : "pop", "--",
                            r->name, NULL};
      ctui_wm_git_op_start(ui, kp->ch == 'a' ? "applied" : "popped", args, NULL,
                           0);
    }
    return 1;
  }
  return 0;
}

static int repos_key(GIT_UI *ui, const CTUI_KEYPRESS_EVENT_DATA *kp) {
  if (kp->type == CTUI_KEY_CHAR && kp->ch == 'r') {
    ctui_wm_git_repos_scan(ui);
    return 1;
  }
  REPO *sel = ctui_wm_git_repo_selected(ui);
  if (sel && (kp->type == CTUI_KEY_RIGHT || kp->type == CTUI_KEY_LEFT ||
              (kp->type == CTUI_KEY_CHAR &&
               (kp->ch == ' ' || kp->ch == '+' || kp->ch == '-')))) {
    int i = (int)(sel - ui->repos);
    int open = kp->type == CTUI_KEY_RIGHT || kp->ch == '+' ||
               (kp->ch == ' ' && !sel->open);
    if (!open && !sel->open && sel->parent >= 0) {
      /* ← on a submodule: to its parent (and closes it) */
      ctui_wm_git_repo_fold(ui, sel->parent, 0);
    } else {
      ctui_wm_git_repo_fold(ui, i, open);
    }
    return 1;
  }
  int what = ctui_table_key(&ui->repo_table, kp);
  if (what == CTUI_TABLE_ACTIVATE && ctui_wm_git_repo_selected(ui)) {
    ctui_wm_git_repo_open(ui, ctui_wm_git_repo_selected(ui)->path);
  }
  return what != CTUI_TABLE_NONE;
}

int ctui_wm_git_on_key(CTUI_WIDGET *self, CTUI_EVENT *ev) {
  GIT_UI *ui = self->widget_data;
  const CTUI_KEYPRESS_EVENT_DATA *kp = ev->event_data;
  if (ui->dlg.open) {
    int what = ctui_dialog_key(&ui->dlg, kp);
    if (what == CTUI_DIALOG_CHOSEN || what == CTUI_DIALOG_CANCEL) {
      dialog_done(ui, what == CTUI_DIALOG_CHOSEN ? ui->dlg.focus : -1);
    }
    return 1;
  }
  ui->status[0] = '\0';
  if (kp->type == CTUI_KEY_CHAR && (kp->ch == 0x03 || kp->ch == 'q')) {
    ctui_app_quit();
    return 0;
  }
  if (kp->type == CTUI_KEY_TAB || kp->type == CTUI_KEY_BACKTAB) {
    int dir = kp->type == CTUI_KEY_TAB ? 1 : -1;
    page_set(ui, ui->page + dir, dir);
    return 1;
  }
  if (ctui_wm_git_cv_shown(ui)) {
    return commit_key(ui, kp);
  }
  if (kp->type == CTUI_KEY_CHAR && kp->ch == 'K' && ui->page != PAGE_GITHUB &&
      ui->page != PAGE_REPOS && ctui_wm_git_mem_shown(ui)) {
    ctui_wm_git_mem_keep_ask(ui);
    return 1;
  }
  if (ui->page == PAGE_GITHUB && ctui_wm_git_gh_key(ui, kp)) {
    return 1;
  }
  if (ui->page == PAGE_STATUS && ui->st_focus && kp->type == CTUI_KEY_ESC) {
    ui->st_focus = 0;
    return 1;
  }
  if (kp->type == CTUI_KEY_ESC &&
      !(ui->page == PAGE_LOG && (ui->filter[0] || ui->log_ref[0]))) {
    if (ctui_wm_appshell_esc_quits(&ui->sh)) {
      ctui_app_quit();
    }
    return 1;
  }
  if (ui->page == PAGE_GITHUB) {
    return 0;
  }
  if (!ui->repo[0] && ui->page != PAGE_REPOS) {
    return 1;
  }
  return ui->page == PAGE_REPOS      ? repos_key(ui, kp)
         : ui->page == PAGE_STATUS   ? status_key(ui, kp)
         : ui->page == PAGE_BRANCHES ? branches_key(ui, kp)
                                     : log_key(ui, kp);
}

/* the pointer moved, no button held: what's under it lit and its shape
 * said (tabs, rows a hand); 1 if something lit changed */
static int hover(GIT_UI *ui, const CTUI_MOUSE_EVENT_DATA *m) {
  if (ui->dlg.open) {
    return ctui_dialog_mouse(&ui->dlg, m) != CTUI_DIALOG_NONE;
  }
  int tab = 0;
  for (int p = 0; m->row == ui->header_w.y && p < PAGES; p++) {
    tab = m->col >= ui->page_from[p] && m->col < ui->page_to[p] ? p + 1 : tab;
  }
  if (tab) {
    ctui_pointer_shape("pointer");
  }
  int changed = tab != ui->page_hover;
  ui->page_hover = tab;
  int in = ctui_widget_contains(&ui->body_w, m->row, m->col);
  int row = m->row - ui->body_w.y;
  if (ui->page == PAGE_GITHUB) {
    changed |= ctui_wm_git_gh_hover(ui, m);
  } else if (ui->page == PAGE_REPOS) {
    changed |=
        ctui_table_mouse(&ui->repo_table, &ui->body_w, m) == CTUI_TABLE_HOVER;
  } else if (ctui_wm_git_cv_shown(ui)) {
    return changed;
  } else if (ui->page == PAGE_BRANCHES) {
    if (in && ui->br_scroll + row < ui->brow_count &&
        ui->brows[ui->br_scroll + row].entry >= 0) {
      ctui_pointer_shape("pointer");
    }
  } else if (ui->page == PAGE_STATUS) {
    if (in && m->col < ui->body_w.x + ctui_wm_git_list_w(ui, ui->body_w.w) &&
        ui->st_scroll + row < ui->srow_count &&
        ui->srows[ui->st_scroll + row].entry >= 0) {
      ctui_pointer_shape("pointer");
    }
  } else {
    changed |=
        ctui_table_mouse(&ui->log_table, &ui->body_w, m) == CTUI_TABLE_HOVER;
  }
  return changed;
}

int ctui_wm_git_on_mouse(CTUI_WIDGET *self, CTUI_EVENT *ev) {
  GIT_UI *ui = self->widget_data;
  const CTUI_MOUSE_EVENT_DATA *m = ev->event_data;
  /* the splitter between a list and its diff or file, dragged: Status's,
   * a GitHub repository's files */
  int split_col = ui->body_w.x + ctui_wm_git_list_w(ui, ui->body_w.w);
  int split =
      !ui->dlg.open && !ctui_wm_git_cv_shown(ui) &&
      ((ui->page == PAGE_STATUS && ui->repo[0] && ui->srow_count) ||
       (ui->page == PAGE_GITHUB && ui->gh_browse && ui->body_w.w >= 60));
  if (split &&
      ctui_wm_appshell_split_mouse(&ui->split, m, ui->body_w.x, split_col,
                                   ui->body_w.y, ui->body_w.y + ui->body_w.h)) {
    return 1; /* (laid out at its next render: the widths are the render's) */
  }
  if (ctui_wm_appshell_hovering(m) && !ctui_scrollbar_held(m)) {
    return hover(ui, m);
  }
  int held = ctui_scrollbar_held(m); /* a thumb's drag, wherever it went */
  if (ui->dlg.open) {
    int what = ctui_dialog_mouse(&ui->dlg, m);
    if (what == CTUI_DIALOG_CHOSEN || what == CTUI_DIALOG_CANCEL) {
      dialog_done(ui, what == CTUI_DIALOG_CHOSEN ? ui->dlg.focus : -1);
    }
    return 1;
  }
  if (m->row == ui->header_w.y && m->action == CTUI_MOUSE_PRESS &&
      m->button == 0) {
    for (int p = 0; p < PAGES; p++) {
      if (m->col >= ui->page_from[p] && m->col < ui->page_to[p]) {
        page_set(ui, p, 0);
        return 1;
      }
    }
  }
  if (!held && !ctui_widget_contains(&ui->body_w, m->row, m->col)) {
    return 0;
  }
  if (ui->page == PAGE_GITHUB) {
    return ctui_wm_git_gh_mouse(ui, m);
  }
  if (ui->page == PAGE_REPOS) {
    int what = ctui_table_mouse(&ui->repo_table, &ui->body_w, m);
    REPO *sel = ctui_wm_git_repo_selected(ui);
    /* a click on ▸/▾ opens or closes, not the log */
    int on_fold =
        sel && sel->kids && m->col - ui->body_w.x <= 2 * sel->level + 2;
    if (what == CTUI_TABLE_SORT) {
      ui->repo_table.sort_col = -1;
    } else if (on_fold &&
               (what == CTUI_TABLE_ACTIVATE || what == CTUI_TABLE_MOVED)) {
      ctui_wm_git_repo_fold(ui, (int)(sel - ui->repos), !sel->open);
    } else if (what == CTUI_TABLE_ACTIVATE && sel) {
      ctui_wm_git_repo_open(ui, sel->path);
    }
    return what != CTUI_TABLE_NONE;
  }
  if (ui->page == PAGE_BRANCHES && !ctui_wm_git_cv_shown(ui) && ui->br_bar_on) {
    int to = ctui_scrollbar_mouse(&ui->br_bar, &ui->body_w, 0, ui->body_w.w - 1,
                                  ui->br_page, ui->brow_count, ui->br_page,
                                  ui->br_scroll, m);
    if (to >= 0) { /* the selection along, to the nearest branch */
      int by = to - ui->br_scroll;
      ui->br_scroll = to;
      ui->br_sel = ctui_wm_git_br_near(ui, ui->br_sel + by, by < 0 ? -1 : 1);
      return 1;
    }
  }
  if (ui->page == PAGE_BRANCHES && !ctui_wm_git_cv_shown(ui)) {
    int row = m->row - ui->body_w.y;
    int wheel = m->action == CTUI_MOUSE_SCROLL_UP     ? -3
                : m->action == CTUI_MOUSE_SCROLL_DOWN ? 3
                                                      : 0;
    if (wheel) {
      ui->br_sel = ctui_wm_git_br_near(ui, ui->br_sel + wheel, wheel);
    } else if (m->action == CTUI_MOUSE_PRESS && m->button == 0 &&
               ui->br_scroll + row < ui->brow_count &&
               ui->brows[ui->br_scroll + row].entry >= 0) {
      ui->br_sel = ui->br_scroll + row;
    } else {
      return 0;
    }
    return 1;
  }
  if (ui->page == PAGE_STATUS && !ctui_wm_git_cv_shown(ui) && ui->st_bar_on) {
    int to = ctui_scrollbar_mouse(
        &ui->st_bar, &ui->body_w, 0, ctui_wm_git_list_w(ui, ui->body_w.w) - 1,
        ui->st_page, ui->srow_count, ui->st_page, ui->st_scroll, m);
    if (to >= 0) {
      int by = to - ui->st_scroll;
      ui->st_scroll = to;
      ctui_wm_git_st_select(ui, ui->st_sel + by, by < 0 ? -1 : 1);
      return 1;
    }
  }
  if (ui->page == PAGE_STATUS && !ctui_wm_git_cv_shown(ui)) {
    int lw = ctui_wm_git_list_w(ui, ui->body_w.w);
    int in_list = m->col < ui->body_w.x + lw;
    int row = m->row - ui->body_w.y;
    int wheel = m->action == CTUI_MOUSE_SCROLL_UP     ? -3
                : m->action == CTUI_MOUSE_SCROLL_DOWN ? 3
                                                      : 0;
    if (wheel && in_list) {
      ctui_wm_git_st_select(ui, ui->st_sel + wheel, wheel);
    } else if (wheel) {
      ui->dv_top += wheel;
      dv_move(ui, ui->dv_cur + wheel);
    } else if (m->action == CTUI_MOUSE_PRESS && m->button == 0 && in_list) {
      ui->st_focus = 0;
      if (ui->st_scroll + row < ui->srow_count &&
          ui->srows[ui->st_scroll + row].entry >= 0) {
        ctui_wm_git_st_select(ui, ui->st_scroll + row, 1);
      }
    } else if (m->action == CTUI_MOUSE_PRESS && m->button == 0 &&
               ui->dv.line_count) {
      ui->st_focus = 1;
      dv_move(ui, ui->dv_top + row);
    } else {
      return 0;
    }
    return 1;
  }
  if (ctui_wm_git_cv_shown(ui)) {
    if (m->action == CTUI_MOUSE_SCROLL_UP) {
      ctui_wm_git_cv_scroll(ui, ui->cv_top - 3);
      return 1;
    }
    if (m->action == CTUI_MOUSE_SCROLL_DOWN) {
      ctui_wm_git_cv_scroll(ui, ui->cv_top + 3);
      return 1;
    }
    return 0;
  }
  int what = ctui_table_mouse(&ui->log_table, &ui->body_w, m);
  const ROW *r = ctui_wm_git_log_selected(ui);
  if (what == CTUI_TABLE_ACTIVATE && r) {
    ctui_wm_git_commit_open(ui, r->c.hash);
  }
  ctui_wm_git_log_more(ui);
  return what != CTUI_TABLE_NONE;
}
