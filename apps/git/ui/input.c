/* ctui-git's keys and mouse, page by page, and the dialog's answers */
#define _GNU_SOURCE

#include "git_internal.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static char g_filter_text[256];
static CTUI_ENTRY g_filter_entry = {.buf = g_filter_text,
                                    .cap = sizeof g_filter_text,
                                    .placeholder = "words, @author, :path"};

/* --- input --- */

/* a page that shows a repo wants one open (unless there are none) */
static int page_ok(int page) {
  return page == PAGE_REPOS || page == PAGE_GITHUB || g_repo[0] ||
         !g_repo_count;
}

/* to page; one that wants a repo is skipped in dir (Tab's), or stays
 * where it is (0: a click) */
static void page_set(int page, int dir) {
  page = (page + PAGES) % PAGES;
  if (!page_ok(page)) {
    ctui_wm_git_status(0, "pick a repo first: Enter on it");
    while (dir && !page_ok(page)) {
      page = (page + dir + PAGES) % PAGES;
    }
    if (!page_ok(page)) {
      return;
    }
  }
  g_page = page;
  if (g_page == PAGE_STATUS) {
    ctui_wm_git_status_refresh();
  } else if (g_page == PAGE_BRANCHES) {
    ctui_wm_git_branches_refresh();
  } else if (g_page == PAGE_LOG && !ctui_wm_git_cv_shown() && g_log_stale) {
    ctui_wm_git_log_reload();
  }
}

static void filter_ask(void) {
  g_dlg_kind = DLG_FILTER;
  ctui_entry_set(&g_filter_entry, g_filter);
  g_dlg.title = "Filter the log";
  g_dlg.text = "Commits whose message has these words (any case); "
               "\"@name\" for an author's, \":path\" for a file's or a "
               "directory's history.";
  g_dlg.buttons[0] = "Filter";
  g_dlg.buttons[1] = "Clear";
  g_dlg.buttons[2] = "Cancel";
  g_dlg.button_count = 3;
  g_dlg.width = 60;
  g_dlg.entry = &g_filter_entry;
  g_dlg.focus = 0;
  g_dlg.open = 1;
}

static void dialog_done(int pick) {
  if (g_dlg_kind >= DLG_BRANCH) {
    if (pick == 0 || pick == 1) {
      ctui_wm_git_name_done(pick);
    }
  } else if (g_dlg_kind == DLG_COMMIT) {
    if (pick == 0 || pick == 1) {
      ctui_wm_git_commit_run(pick == 1);
    }
  } else if (g_dlg_kind == DLG_SEARCH) {
    ctui_wm_git_gh_asked(pick);
  } else if (g_dlg_kind == DLG_FIND) {
    ctui_wm_git_ghb_found(pick);
  } else if (g_dlg_kind == DLG_CLONE) {
    ctui_wm_git_mem_asked(pick);
  } else if (g_dlg_kind == DLG_KEEP) {
    ctui_wm_git_mem_keep_done(pick);
  } else if (g_dlg_kind == DLG_CONFIRM) {
    if (pick == 0) {
      ctui_wm_git_op_start(g_confirm_what, g_confirm_args, &g_confirm_patch,
                           g_confirm_moves);
      if (g_op_running && !strcmp(g_confirm_args[0], "branch") &&
          !strcmp(g_confirm_args[1], "-d")) {
        snprintf(g_op_force, sizeof g_op_force, "%s", g_confirm_arg);
      }
    }
    free(g_confirm_patch.s);
    g_confirm_patch = (CTUI_WM_BUF){0};
  } else if (pick == 0 || pick == 1) {
    snprintf(g_filter, sizeof g_filter, "%s", pick == 0 ? g_filter_text : "");
    ctui_wm_git_log_start();
  }
}

static int commit_key(const CTUI_KEYPRESS_EVENT_DATA *kp) {
  int page = g_cv_page > 1 ? g_cv_page - 1 : 1;
  switch (kp->type) {
  case CTUI_KEY_ESC:
    ctui_wm_git_commit_close();
    return 1;
  case CTUI_KEY_UP:
    ctui_wm_git_cv_scroll(g_cv_top - 1);
    return 1;
  case CTUI_KEY_DOWN:
    ctui_wm_git_cv_scroll(g_cv_top + 1);
    return 1;
  case CTUI_KEY_PGUP:
    ctui_wm_git_cv_scroll(g_cv_top - page);
    return 1;
  case CTUI_KEY_PGDN:
    ctui_wm_git_cv_scroll(g_cv_top + page);
    return 1;
  case CTUI_KEY_HOME:
    ctui_wm_git_cv_scroll(0);
    return 1;
  case CTUI_KEY_END:
    ctui_wm_git_cv_scroll(g_cv.line_count);
    return 1;
  case CTUI_KEY_LEFT:
    g_cv_hscroll = g_cv_hscroll > 8 ? g_cv_hscroll - 8 : 0;
    return 1;
  case CTUI_KEY_RIGHT:
    g_cv_hscroll += 8;
    return 1;
  case CTUI_KEY_CHAR:
    switch (kp->ch) {
    case ' ':
      ctui_wm_git_cv_scroll(g_cv_top + page);
      return 1;
    case 'b':
      ctui_wm_git_cv_scroll(g_cv_top - page);
      return 1;
    case ']':
    case 'n':
      ctui_wm_git_cv_file(1);
      return 1;
    case '[':
    case 'p':
      ctui_wm_git_cv_file(-1);
      return 1;
    case 'y':
      if (g_cv.hash[0]) {
        ctui_wm_git_clip(g_cv.hash);
        ctui_wm_git_status(0, "copied %s", g_cv.hash);
      }
      return 1;
    }
    break;
  default:
    break;
  }
  return 0;
}

static int log_key(const CTUI_KEYPRESS_EVENT_DATA *kp) {
  const ROW *r = ctui_wm_git_log_selected();
  if (kp->type == CTUI_KEY_CHAR) {
    switch (kp->ch) {
    case '/':
      filter_ask();
      return 1;
    case 'a':
      g_log_all = !g_log_all;
      ctui_wm_git_log_reload();
      return 1;
    case 'r':
      ctui_wm_git_log_reload();
      return 1;
    case 'y':
      if (r) {
        ctui_wm_git_clip(r->c.hash);
        ctui_wm_git_status(0, "copied %s", r->c.hash);
      }
      return 1;
    }
  }
  if (kp->type == CTUI_KEY_ESC && (g_filter[0] || g_log_ref[0])) {
    if (g_filter[0]) {
      g_filter[0] = '\0';
    } else {
      g_log_ref[0] = '\0';
    }
    ctui_wm_git_log_start();
    return 1;
  }
  int what = ctui_table_key(&g_log_table, kp);
  if (what == CTUI_TABLE_ACTIVATE && r) {
    ctui_wm_git_commit_open(r->c.hash);
  }
  ctui_wm_git_log_more();
  return what != CTUI_TABLE_NONE;
}

/* the diff's cursor to the next / previous hunk's first line */
static void dv_hunk(int dir) {
  for (int i = g_dv_cur + dir; i >= 0 && i < g_dv.line_count; i += dir) {
    if (g_dv.lines[i].kind == CTUI_WM_GIT_L_HUNK) {
      g_dv_cur = i + 1 < g_dv.line_count ? i + 1 : i;
      return;
    }
  }
}

static void dv_move(int to) {
  int max = g_dv.line_count - 1;
  g_dv_cur = to > max ? max : to;
  g_dv_cur = g_dv_cur < 0 ? 0 : g_dv_cur;
}

static int st_diff_key(const CTUI_KEYPRESS_EVENT_DATA *kp) {
  int page = g_dv_page > 1 ? g_dv_page - 1 : 1;
  switch (kp->type) {
  case CTUI_KEY_ESC:
    g_st_focus = 0;
    return 1;
  case CTUI_KEY_UP:
    dv_move(g_dv_cur - 1);
    return 1;
  case CTUI_KEY_DOWN:
    dv_move(g_dv_cur + 1);
    return 1;
  case CTUI_KEY_PGUP:
    dv_move(g_dv_cur - page);
    return 1;
  case CTUI_KEY_PGDN:
    dv_move(g_dv_cur + page);
    return 1;
  case CTUI_KEY_HOME:
    dv_move(0);
    return 1;
  case CTUI_KEY_END:
    dv_move(g_dv.line_count);
    return 1;
  case CTUI_KEY_LEFT:
    g_dv_hscroll = g_dv_hscroll > 8 ? g_dv_hscroll - 8 : 0;
    return 1;
  case CTUI_KEY_RIGHT:
    g_dv_hscroll += 8;
    return 1;
  case CTUI_KEY_CHAR:
    switch (kp->ch) {
    case ' ':
      ctui_wm_git_st_toggle_hunk();
      return 1;
    case 'd':
      ctui_wm_git_st_discard(1);
      return 1;
    case ']':
    case 'n':
      dv_hunk(1);
      return 1;
    case '[':
    case 'p': {
      /* the start of this hunk, or of the one before when there already */
      int f, t;
      if (ctui_wm_git_hunk_at(&g_dv, g_dv_cur, &f, &t) == 0 &&
          g_dv_cur > f + 1) {
        g_dv_cur = f + 1 < t ? f + 1 : f;
      } else if (ctui_wm_git_hunk_at(&g_dv, g_dv_cur, &f, &t) == 0) {
        int pf, pt;
        if (f > 0 && ctui_wm_git_hunk_at(&g_dv, f - 1, &pf, &pt) == 0) {
          g_dv_cur = pf + 1 < pt ? pf + 1 : pf;
        }
      } else {
        dv_hunk(-1);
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

static int status_key(const CTUI_KEYPRESS_EVENT_DATA *kp) {
  if (kp->type == CTUI_KEY_CHAR) {
    switch (kp->ch) {
    case 'r':
      ctui_wm_git_status_refresh();
      return 1;
    case 'a': {
      const char *args[] = {"add", "-A", NULL};
      ctui_wm_git_op_start("staged everything", args, NULL, 0);
      return 1;
    }
    case 'u': {
      const char *args[] = {"reset", "-q", NULL};
      ctui_wm_git_op_start("unstaged everything", args, NULL, 0);
      return 1;
    }
    case 'c':
      ctui_wm_git_commit_ask();
      return 1;
    case 'C':
      ctui_wm_git_commit_here(0);
      return 1;
    case 'A':
      ctui_wm_git_commit_here(1);
      return 1;
    }
  }
  if (g_st_focus) {
    return st_diff_key(kp);
  }
  int page = g_st_page > 1 ? g_st_page - 1 : 1;
  switch (kp->type) {
  case CTUI_KEY_UP:
    ctui_wm_git_st_select(g_st_sel - 1, -1);
    return 1;
  case CTUI_KEY_DOWN:
    ctui_wm_git_st_select(g_st_sel + 1, 1);
    return 1;
  case CTUI_KEY_PGUP:
    ctui_wm_git_st_select(g_st_sel - page, -1);
    return 1;
  case CTUI_KEY_PGDN:
    ctui_wm_git_st_select(g_st_sel + page, 1);
    return 1;
  case CTUI_KEY_HOME:
    ctui_wm_git_st_select(0, 1);
    return 1;
  case CTUI_KEY_END:
    ctui_wm_git_st_select(g_srow_count - 1, -1);
    return 1;
  case CTUI_KEY_ENTER:
  case CTUI_KEY_RIGHT:
    if (ctui_wm_git_st_entry(g_st_sel) && g_dv.line_count) {
      g_st_focus = 1;
      if (ctui_wm_git_hunk_at(&g_dv, g_dv_cur, &(int){0}, &(int){0}) != 0) {
        g_dv_cur = -1;
        dv_hunk(1);
        dv_move(g_dv_cur);
      }
    }
    return 1;
  case CTUI_KEY_CHAR:
    if (kp->ch == ' ') {
      ctui_wm_git_st_toggle_file();
      return 1;
    }
    if (kp->ch == 'd') {
      ctui_wm_git_st_discard(0);
      return 1;
    }
    break;
  default:
    break;
  }
  return 0;
}

static int branches_key(const CTUI_KEYPRESS_EVENT_DATA *kp) {
  const CTUI_WM_GIT_REF *r = ctui_wm_git_br_ref(g_br_sel);
  int page = g_br_page > 1 ? g_br_page - 1 : 1;
  switch (kp->type) {
  case CTUI_KEY_UP:
    g_br_sel = ctui_wm_git_br_near(g_br_sel - 1, -1);
    return 1;
  case CTUI_KEY_DOWN:
    g_br_sel = ctui_wm_git_br_near(g_br_sel + 1, 1);
    return 1;
  case CTUI_KEY_PGUP:
    g_br_sel = ctui_wm_git_br_near(g_br_sel - page, -1);
    return 1;
  case CTUI_KEY_PGDN:
    g_br_sel = ctui_wm_git_br_near(g_br_sel + page, 1);
    return 1;
  case CTUI_KEY_HOME:
    g_br_sel = ctui_wm_git_br_near(0, 1);
    return 1;
  case CTUI_KEY_END:
    g_br_sel = ctui_wm_git_br_near(g_brow_count - 1, -1);
    return 1;
  case CTUI_KEY_ENTER:
    if (!ctui_wm_git_mem_shown()) {
      ctui_wm_git_br_switch();
      return 1;
    }
    if (r && r->kind == CTUI_WM_GIT_R_STASH) {
      return 1;
    }
    break; /* nothing checked out: its log (l) */
  case CTUI_KEY_CHAR:
    if (ctui_wm_git_mem_shown() && kp->ch > 0 && kp->ch < 0x80 &&
        strchr("ntRdsap", (int)kp->ch)) {
      ctui_wm_git_status(1, "a clone in memory is only read: K keeps it");
      return 1;
    }
    break;
  default:
    return 0;
  }
  switch (kp->type == CTUI_KEY_ENTER ? 'l' : kp->ch) {
  case 'r':
    ctui_wm_git_branches_refresh();
    return 1;
  case 'l':
    if (r) {
      snprintf(g_log_ref, sizeof g_log_ref, "%s", r->full);
      snprintf(g_log_ref_name, sizeof g_log_ref_name, "%s", r->name);
      g_filter[0] = '\0';
      g_view = VIEW_LOG;
      ctui_wm_git_log_start();
      g_page = PAGE_LOG;
    }
    return 1;
  case 'n':
    ctui_wm_git_br_at();
    ctui_wm_git_name_ask(DLG_BRANCH, "New branch",
                         "A branch at the selection (a stash: at HEAD).", NULL,
                         "its name");
    return 1;
  case 't':
    ctui_wm_git_br_at();
    ctui_wm_git_name_ask(
        DLG_TAG, "New tag",
        "A tag (lightweight) at the selection (a stash: at HEAD).", NULL,
        "its name");
    return 1;
  case 'R':
    if (!r || r->kind != CTUI_WM_GIT_R_LOCAL) {
      ctui_wm_git_status(1, "only a local branch is renamed here");
      return 1;
    }
    snprintf(g_name_at, sizeof g_name_at, "%s", r->name);
    ctui_wm_git_name_ask(DLG_RENAME, "Rename", "The branch's new name.",
                         r->name, NULL);
    return 1;
  case 'd':
    ctui_wm_git_br_delete();
    return 1;
  case 's':
    ctui_wm_git_name_ask(
        DLG_STASH, "Stash",
        "Puts the changes aside (staged and not; With untracked: new "
        "files too), the worktree clean again. A message, if you like.",
        NULL, "a message (optional)");
    return 1;
  case 'a':
  case 'p':
    if (!r || r->kind != CTUI_WM_GIT_R_STASH) {
      ctui_wm_git_status(1, "select a stash first");
      return 1;
    }
    {
      const char *args[] = {"stash", kp->ch == 'a' ? "apply" : "pop", "--",
                            r->name, NULL};
      ctui_wm_git_op_start(kp->ch == 'a' ? "applied" : "popped", args, NULL, 0);
    }
    return 1;
  }
  return 0;
}

static int repos_key(const CTUI_KEYPRESS_EVENT_DATA *kp) {
  if (kp->type == CTUI_KEY_CHAR && kp->ch == 'r') {
    ctui_wm_git_repos_scan();
    return 1;
  }
  REPO *sel = ctui_wm_git_repo_selected();
  if (sel && (kp->type == CTUI_KEY_RIGHT || kp->type == CTUI_KEY_LEFT ||
              (kp->type == CTUI_KEY_CHAR &&
               (kp->ch == ' ' || kp->ch == '+' || kp->ch == '-')))) {
    int i = (int)(sel - g_repos);
    int open = kp->type == CTUI_KEY_RIGHT || kp->ch == '+' ||
               (kp->ch == ' ' && !sel->open);
    if (!open && !sel->open && sel->parent >= 0) {
      /* ← on a submodule: to its parent (and closes it) */
      ctui_wm_git_repo_fold(sel->parent, 0);
    } else {
      ctui_wm_git_repo_fold(i, open);
    }
    return 1;
  }
  int what = ctui_table_key(&g_repo_table, kp);
  if (what == CTUI_TABLE_ACTIVATE && ctui_wm_git_repo_selected()) {
    ctui_wm_git_repo_open(ctui_wm_git_repo_selected()->path);
  }
  return what != CTUI_TABLE_NONE;
}

int ctui_wm_git_on_key(CTUI_WIDGET *self, CTUI_EVENT *ev) {
  (void)self;
  const CTUI_KEYPRESS_EVENT_DATA *kp = ev->event_data;
  if (g_dlg.open) {
    int what = ctui_dialog_key(&g_dlg, kp);
    if (what == CTUI_DIALOG_CHOSEN || what == CTUI_DIALOG_CANCEL) {
      dialog_done(what == CTUI_DIALOG_CHOSEN ? g_dlg.focus : -1);
    }
    return 1;
  }
  g_status[0] = '\0';
  if (kp->type == CTUI_KEY_CHAR && (kp->ch == 0x03 || kp->ch == 'q')) {
    ctui_app_quit();
    return 0;
  }
  if (kp->type == CTUI_KEY_TAB || kp->type == CTUI_KEY_BACKTAB) {
    int dir = kp->type == CTUI_KEY_TAB ? 1 : -1;
    page_set(g_page + dir, dir);
    return 1;
  }
  if (ctui_wm_git_cv_shown()) {
    return commit_key(kp);
  }
  if (kp->type == CTUI_KEY_CHAR && kp->ch == 'K' && g_page != PAGE_GITHUB &&
      g_page != PAGE_REPOS && ctui_wm_git_mem_shown()) {
    ctui_wm_git_mem_keep_ask();
    return 1;
  }
  if (g_page == PAGE_GITHUB && ctui_wm_git_gh_key(kp)) {
    return 1;
  }
  if (g_page == PAGE_STATUS && g_st_focus && kp->type == CTUI_KEY_ESC) {
    g_st_focus = 0;
    return 1;
  }
  if (kp->type == CTUI_KEY_ESC &&
      !(g_page == PAGE_LOG && (g_filter[0] || g_log_ref[0]))) {
    if (ctui_wm_appshell_esc_quits(&g_sh)) {
      ctui_app_quit();
    }
    return 1;
  }
  if (g_page == PAGE_GITHUB) {
    return 0;
  }
  if (!g_repo[0] && g_page != PAGE_REPOS) {
    return 1;
  }
  return g_page == PAGE_REPOS      ? repos_key(kp)
         : g_page == PAGE_STATUS   ? status_key(kp)
         : g_page == PAGE_BRANCHES ? branches_key(kp)
                                   : log_key(kp);
}

int ctui_wm_git_on_mouse(CTUI_WIDGET *self, CTUI_EVENT *ev) {
  (void)self;
  const CTUI_MOUSE_EVENT_DATA *m = ev->event_data;
  int held = ctui_scrollbar_held(m); /* a thumb's drag, wherever it went */
  if (g_dlg.open) {
    int what = ctui_dialog_mouse(&g_dlg, m);
    if (what == CTUI_DIALOG_CHOSEN || what == CTUI_DIALOG_CANCEL) {
      dialog_done(what == CTUI_DIALOG_CHOSEN ? g_dlg.focus : -1);
    }
    return 1;
  }
  if (m->row == g_header_w.y && m->action == CTUI_MOUSE_PRESS &&
      m->button == 0) {
    for (int p = 0; p < PAGES; p++) {
      if (m->col >= g_page_from[p] && m->col < g_page_to[p]) {
        page_set(p, 0);
        return 1;
      }
    }
  }
  if (!held && !ctui_widget_contains(&g_body_w, m->row, m->col)) {
    return 0;
  }
  if (g_page == PAGE_GITHUB) {
    return ctui_wm_git_gh_mouse(m);
  }
  if (g_page == PAGE_REPOS) {
    int what = ctui_table_mouse(&g_repo_table, &g_body_w, m);
    REPO *sel = ctui_wm_git_repo_selected();
    /* a click on ▸/▾ opens or closes, not the log */
    int on_fold = sel && sel->kids && m->col - g_body_w.x <= 2 * sel->level + 2;
    if (what == CTUI_TABLE_SORT) {
      g_repo_table.sort_col = -1;
    } else if (on_fold &&
               (what == CTUI_TABLE_ACTIVATE || what == CTUI_TABLE_MOVED)) {
      ctui_wm_git_repo_fold((int)(sel - g_repos), !sel->open);
    } else if (what == CTUI_TABLE_ACTIVATE && sel) {
      ctui_wm_git_repo_open(sel->path);
    }
    return what != CTUI_TABLE_NONE;
  }
  if (g_page == PAGE_BRANCHES && !ctui_wm_git_cv_shown()) {
    int row = m->row - g_body_w.y;
    int wheel = m->action == CTUI_MOUSE_SCROLL_UP     ? -3
                : m->action == CTUI_MOUSE_SCROLL_DOWN ? 3
                                                      : 0;
    if (wheel) {
      g_br_sel = ctui_wm_git_br_near(g_br_sel + wheel, wheel);
    } else if (m->action == CTUI_MOUSE_PRESS && m->button == 0 &&
               g_br_scroll + row < g_brow_count &&
               g_brows[g_br_scroll + row].entry >= 0) {
      g_br_sel = g_br_scroll + row;
    } else {
      return 0;
    }
    return 1;
  }
  if (g_page == PAGE_STATUS && !ctui_wm_git_cv_shown()) {
    int lw = ctui_wm_git_st_list_w(g_body_w.w);
    int in_list = m->col < g_body_w.x + lw;
    int row = m->row - g_body_w.y;
    int wheel = m->action == CTUI_MOUSE_SCROLL_UP     ? -3
                : m->action == CTUI_MOUSE_SCROLL_DOWN ? 3
                                                      : 0;
    if (wheel && in_list) {
      ctui_wm_git_st_select(g_st_sel + wheel, wheel);
    } else if (wheel) {
      g_dv_top += wheel;
      dv_move(g_dv_cur + wheel);
    } else if (m->action == CTUI_MOUSE_PRESS && m->button == 0 && in_list) {
      g_st_focus = 0;
      if (g_st_scroll + row < g_srow_count &&
          g_srows[g_st_scroll + row].entry >= 0) {
        ctui_wm_git_st_select(g_st_scroll + row, 1);
      }
    } else if (m->action == CTUI_MOUSE_PRESS && m->button == 0 &&
               g_dv.line_count) {
      g_st_focus = 1;
      dv_move(g_dv_top + row);
    } else {
      return 0;
    }
    return 1;
  }
  if (ctui_wm_git_cv_shown()) {
    if (m->action == CTUI_MOUSE_SCROLL_UP) {
      ctui_wm_git_cv_scroll(g_cv_top - 3);
      return 1;
    }
    if (m->action == CTUI_MOUSE_SCROLL_DOWN) {
      ctui_wm_git_cv_scroll(g_cv_top + 3);
      return 1;
    }
    return 0;
  }
  int what = ctui_table_mouse(&g_log_table, &g_body_w, m);
  const ROW *r = ctui_wm_git_log_selected();
  if (what == CTUI_TABLE_ACTIVATE && r) {
    ctui_wm_git_commit_open(r->c.hash);
  }
  ctui_wm_git_log_more();
  return what != CTUI_TABLE_NONE;
}
