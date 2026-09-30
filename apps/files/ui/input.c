/* ctui-files: keys, the mouse, kitty's drag and drop (dnd.h) */
#define _GNU_SOURCE

#include "files_internal.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

/* --- input --- */

static int filter_key(const CTUI_KEYPRESS_EVENT_DATA *kp) {
  if (kp->type == CTUI_KEY_ESC) {
    ctui_entry_clear(&g_filter);
    g_focus = FOCUS_TABLE;
    ctui_wm_files_ui_review();
    return 1;
  }
  if (kp->type == CTUI_KEY_ENTER || kp->type == CTUI_KEY_DOWN ||
      kp->type == CTUI_KEY_UP) {
    g_focus = FOCUS_TABLE;
    if (kp->type != CTUI_KEY_ENTER) {
      ctui_table_key(&g_table, kp);
      ctui_wm_files_ui_preview_update();
    }
    return 1;
  }
  size_t len = strlen(g_dir.filter);
  if (!ctui_entry_key(&g_filter, kp)) {
    return 0;
  }
  if (strlen(g_dir.filter) != len) {
    ctui_wm_files_view(&g_dir);
    g_table.selected = 0;
    g_table.scroll = 0;
    ctui_wm_files_ui_table_sync();
    g_pv_name[0] = '\0';
    ctui_wm_files_ui_preview_update();
  }
  return 1;
}

static int table_key(const CTUI_KEYPRESS_EVENT_DATA *kp) {
  uint32_t ch = kp->type == CTUI_KEY_CHAR ? kp->ch : 0;
  if (ctui_wm_files_ui_in_trash() && !g_choose) {
    if (ch == 'u') {
      ctui_wm_files_ui_restore();
      return 1;
    }
    if (ch == 'E') {
      ctui_wm_files_ui_empty_ask();
      return 1;
    }
    if (ch == 'd' || kp->type == CTUI_KEY_DELETE) {
      ctui_wm_files_ui_delete_ask(); /* from the trash: for good */
      return 1;
    }
    /* nothing goes into the trash but by trashing */
    if ((ch && strchr("pnrx\x16\x18", (int)ch)) || kp->type == CTUI_KEY_F2 ||
        kp->type == CTUI_KEY_F7) {
      ctui_wm_files_ui_status("not in the trash: u restores, y copies out");
      return 1;
    }
  }
  if (in_archive()) {
    if (ch == 'X') {
      ctui_wm_files_ui_arc_extract_here();
      return 1;
    }
    if (ch == 0x12) { /* ctrl+r: the archive read again */
      char file[PATH_MAX], inner[PATH_MAX];
      snprintf(file, sizeof file, "%s", g_arc.file);
      snprintf(inner, sizeof inner, "%s", g_arc.inner);
      if (ctui_wm_files_ui_arc_open(file) == 0 && inner[0]) {
        ctui_wm_files_ui_arc_go(inner, NULL);
      }
      return 1;
    }
    /* read-only: nothing is written into an archive */
    if ((ch && strchr("xpnrdDe\x16\x18", (int)ch)) || kp->type == CTUI_KEY_F2 ||
        kp->type == CTUI_KEY_F7 || kp->type == CTUI_KEY_DELETE) {
      ctui_wm_files_ui_status(
          "an archive is read-only: X extracts, y copies out");
      return 1;
    }
  }
  if (g_choose) {
    /* a chooser picks; it doesn't copy, move or delete */
    if (ch == 0x13 || kp->type == CTUI_KEY_F10) { /* ctrl+s */
      ctui_wm_files_ui_choose_accept();
      return 1;
    }
    if (ch == 'f') {
      ctui_wm_files_ui_choose_filter_next();
      return 1;
    }
    if ((ch && strchr("yxpdDre\x03\x18\x16", (int)ch)) ||
        kp->type == CTUI_KEY_DELETE || kp->type == CTUI_KEY_F2) {
      return 1;
    }
    CTUI_WM_FILE *f = ctui_wm_files_ui_selected();
    if (g_choose == CTUI_WM_FILES_CHOOSE_SAVE && kp->type == CTUI_KEY_ENTER) {
      /* Enter saves, as the footer says: on a file under its name, on a
       * folder into the one shown (Right goes into it) */
      if (f && !f->is_dir) {
        ctui_entry_set(&g_save_entry, f->name);
      }
      ctui_wm_files_ui_choose_accept();
      return 1;
    }
    if (f && !f->is_dir &&
        (kp->type == CTUI_KEY_ENTER || kp->type == CTUI_KEY_RIGHT ||
         ch == 'l')) {
      if (g_choose == CTUI_WM_FILES_CHOOSE_SAVE) {
        ctui_entry_set(&g_save_entry, f->name);
      }
      if (!ctui_wm_files_ui_choosing_dir()) {
        ctui_wm_files_ui_choose_accept();
      }
      return 1;
    }
  }
  if (kp->type == CTUI_KEY_RIGHT || ch == 'l') {
    ctui_wm_files_ui_open_selected();
    return 1;
  }
  if (kp->type == CTUI_KEY_LEFT || ch == 'h' || ch == 0x7f || ch == 0x08) {
    ctui_wm_files_ui_go_up();
    return 1;
  }
  if (kp->type == CTUI_KEY_F2) {
    ctui_wm_files_ui_rename_ask();
    return 1;
  }
  if (kp->type == CTUI_KEY_F7) {
    ctui_wm_files_ui_mkdir_ask();
    return 1;
  }
  if (kp->type == CTUI_KEY_DELETE) {
    if (kp->mods & CTUI_MOD_SHIFT) {
      ctui_wm_files_ui_delete_ask();
    } else {
      ctui_wm_files_ui_trash();
    }
    return 1;
  }
  switch (ch) {
  case 'y':
  case 0x03: /* ctrl+c */
    ctui_wm_files_ui_clip_set(CTUI_WM_FILES_COPY);
    return 1;
  case 'x':
  case 0x18: /* ctrl+x */
    ctui_wm_files_ui_clip_set(CTUI_WM_FILES_CUT);
    return 1;
  case 'p':
  case 0x16: /* ctrl+v */
    ctui_wm_files_ui_paste();
    return 1;
  case 'r':
    ctui_wm_files_ui_rename_ask();
    return 1;
  case 'n':
    ctui_wm_files_ui_mkdir_ask();
    return 1;
  case 'd':
    ctui_wm_files_ui_trash();
    return 1;
  case 'D':
    ctui_wm_files_ui_delete_ask();
    return 1;
  case 0x01: /* ctrl+a */
    ctui_wm_files_ui_mark_all();
    return 1;
  case '/':
    g_focus = FOCUS_FILTER;
    g_filter.cursor = strlen(g_dir.filter);
    return 1;
  case '.':
    g_dir.hidden = !g_dir.hidden;
    ctui_wm_files_ui_review();
    ctui_wm_files_ui_status(g_dir.hidden ? "showing hidden files"
                                         : "hiding hidden files");
    return 1;
  case 's': {
    static const char *const by[] = {"name", "size", "time"};
    g_dir.sort = (g_dir.sort + 1) % 3;
    g_dir.desc = 0;
    ctui_wm_files_ui_review();
    ctui_wm_files_ui_status("sorted by %s", by[g_dir.sort]);
    return 1;
  }
  case 'S':
    g_dir.desc = !g_dir.desc;
    ctui_wm_files_ui_review();
    return 1;
  case '~':
    g_dir.filter[0] = '\0';
    ctui_wm_files_ui_go(g_home, NULL);
    return 1;
  case 'e':
    ctui_wm_files_ui_edit_selected();
    return 1;
  case 'g':
    ctui_wm_files_ui_git_here();
    return 1;
  case 0x12: /* ctrl+r */
    ctui_wm_files_ui_go(g_dir.path, NULL);
    ctui_wm_files_ui_status("reloaded");
    return 1;
  case 'j':
  case 'k': {
    CTUI_KEYPRESS_EVENT_DATA arrow = {.type = ch == 'j' ? CTUI_KEY_DOWN
                                                        : CTUI_KEY_UP};
    kp = &arrow;
    int what = ctui_table_key(&g_table, kp);
    ctui_wm_files_ui_preview_update();
    return what != CTUI_TABLE_NONE;
  }
  default:
    break;
  }
  int what = ctui_table_key(&g_table, kp);
  if (what == CTUI_TABLE_ACTIVATE) {
    ctui_wm_files_ui_open_selected();
  } else if (what == CTUI_TABLE_MARK) {
    ctui_wm_files_ui_marks_from_table();
    ctui_wm_files_ui_preview_update();
  } else if (what == CTUI_TABLE_MOVED) {
    g_status[0] = '\0';
    ctui_wm_files_ui_preview_update();
  }
  return what != CTUI_TABLE_NONE;
}

static int on_key(CTUI_WIDGET *self, CTUI_EVENT *ev) {
  (void)self;
  const CTUI_KEYPRESS_EVENT_DATA *kp = ev->event_data;
  if (g_dlg.open) {
    int what = ctui_dialog_key(&g_dlg, kp);
    if (what == CTUI_DIALOG_CHOSEN || what == CTUI_DIALOG_CANCEL) {
      ctui_wm_files_ui_dialog_done(what == CTUI_DIALOG_CHOSEN ? g_dlg.focus
                                                              : -1);
    }
    return 1;
  }
  if (g_go.open) {
    return ctui_wm_files_ui_go_key(kp);
  }
  int quit =
      kp->type == CTUI_KEY_CHAR &&
      (kp->ch == 0x03 ? g_focus != FOCUS_TABLE || !ctui_wm_files_ui_selected()
                      : kp->ch == 'q' && g_focus != FOCUS_FILTER);
  if (quit && g_job.from_child >= 0 && !g_quit_armed) {
    g_quit_armed = 1;
    ctui_wm_files_ui_status("%s is still running: q again stops it",
                            ctui_wm_files_ui_job_verb(g_job.kind, 0));
    return 1;
  }
  if (quit) {
    if (g_job.from_child >= 0) {
      ctui_wm_files_job_cancel(&g_job);
      return 1; /* quits once the job's child is done (job_end) */
    }
    ctui_wm_files_ui_quit_app();
    return 0;
  }
  g_quit_armed = 0;
  if (g_focus == FOCUS_FILTER) {
    return filter_key(kp);
  }
  if (g_focus == FOCUS_NAME) {
    if (kp->type == CTUI_KEY_ENTER) {
      ctui_wm_files_ui_choose_accept();
      return 1;
    }
    if (kp->type == CTUI_KEY_ESC) {
      ctui_wm_files_ui_quit_app();
      return 0;
    }
    if (kp->type == CTUI_KEY_UP || kp->type == CTUI_KEY_DOWN ||
        kp->type == CTUI_KEY_TAB || kp->type == CTUI_KEY_BACKTAB) {
      g_focus = FOCUS_TABLE;
      return 1;
    }
    if (kp->type == CTUI_KEY_CHAR && kp->ch == 0x13) {
      ctui_wm_files_ui_choose_accept();
      return 1;
    }
    return ctui_entry_key(&g_save_entry, kp);
  }
  /* anywhere but in a text field: go to, tabs */
  uint32_t gch = kp->type == CTUI_KEY_CHAR ? kp->ch : 0;
  if (gch == ':') {
    ctui_wm_files_ui_go_open();
    return 1;
  }
  if (!g_choose && gch == 0x14) { /* ctrl+t */
    ctui_wm_files_ui_tab_new();
    return 1;
  }
  if (!g_choose && gch == 0x17) { /* ctrl+w */
    ctui_wm_files_ui_tab_close(g_tab_cur);
    return 1;
  }
  if (!g_choose && (gch == '[' || gch == ']') && g_tab_count > 1) {
    ctui_wm_files_ui_tab_switch(
        (g_tab_cur + (gch == ']' ? 1 : g_tab_count - 1)) % g_tab_count);
    return 1;
  }
  if (!g_choose && gch >= '1' && gch <= '9' && (kp->mods & CTUI_MOD_ALT)) {
    ctui_wm_files_ui_tab_switch((int)(gch - '1'));
    return 1;
  }
  if (kp->type == CTUI_KEY_TAB || kp->type == CTUI_KEY_BACKTAB) {
    int order[] = {FOCUS_TABLE, FOCUS_PREVIEW, FOCUS_PLACES, FOCUS_NAME};
    int n = 0, at = 0;
    int shown[4];
    for (int i = 0; i < 4; i++) {
      if ((order[i] == FOCUS_PREVIEW && !g_pv_w) ||
          (order[i] == FOCUS_PLACES && !g_side_w) ||
          (order[i] == FOCUS_NAME && g_choose != CTUI_WM_FILES_CHOOSE_SAVE)) {
        continue;
      }
      if (order[i] == g_focus) {
        at = n;
      }
      shown[n++] = order[i];
    }
    g_focus = shown[(at + (kp->type == CTUI_KEY_TAB ? 1 : n - 1)) % n];
    g_status[0] = '\0'; /* the new pane's keys show at once */
    if (g_focus == FOCUS_PLACES) {
      ctui_wm_files_ui_side_sync();
    }
    return 1;
  }
  if (kp->type == CTUI_KEY_ESC) {
    if (g_dir.filter[0]) {
      ctui_entry_clear(&g_filter);
      ctui_wm_files_ui_review();
      return 1;
    }
    if (ctui_wm_files_marked(&g_dir)) {
      ctui_wm_files_ui_marks_clear();
      return 1;
    }
    if (g_focus != FOCUS_TABLE) {
      g_focus = FOCUS_TABLE;
      return 1;
    }
    if (g_choose || ctui_wm_appshell_esc_quits(&g_sh)) {
      ctui_wm_files_ui_quit_app();
    }
    return 0;
  }
  if (g_focus == FOCUS_PLACES) {
    int what = ctui_tabs_key(&g_side, kp);
    if (what == CTUI_TABS_ACTIVATE ||
        (kp->type == CTUI_KEY_RIGHT && g_side.selected >= 0)) {
      ctui_wm_files_ui_go_place(g_side.selected);
      return 1;
    }
    return what != CTUI_TABS_NONE;
  }
  if (g_focus == FOCUS_PREVIEW && g_md.doc) {
    const char *url = ctui_wm_markup_view_link(&g_md);
    if (kp->type == CTUI_KEY_ENTER && url) {
      ctui_wm_files_ui_follow_link(url);
      return 1;
    }
    if (kp->type == CTUI_KEY_CHAR && (kp->ch == 'n' || kp->ch == 'p')) {
      return ctui_wm_markup_view_select(&g_md, kp->ch == 'n' ? 1 : -1);
    }
    return ctui_wm_markup_view_key(&g_md, kp);
  }
  if (g_focus == FOCUS_PREVIEW) {
    return ctui_textview_key(&g_text, kp);
  }
  return table_key(kp);
}

static int in(const CTUI_WIDGET *w, const CTUI_MOUSE_EVENT_DATA *m) {
  return w->w > 0 && ctui_widget_contains(w, m->row, m->col);
}

/* a press on the selected row: it opens on the release, on that row, so
 * the press can start a drag instead (the terminal's drag and drop, which
 * then keeps the release); -1 = none */
static int g_open_row = -1;

static int on_mouse(CTUI_WIDGET *self, CTUI_EVENT *ev) {
  (void)self;
  const CTUI_MOUSE_EVENT_DATA *m = ev->event_data;
  if (g_dlg.open) {
    int what = ctui_dialog_mouse(&g_dlg, m);
    if (what == CTUI_DIALOG_CHOSEN || what == CTUI_DIALOG_CANCEL) {
      ctui_wm_files_ui_dialog_done(what == CTUI_DIALOG_CHOSEN ? g_dlg.focus
                                                              : -1);
    }
    return 1;
  }
  int press = m->action == CTUI_MOUSE_PRESS;
  int wheel =
      m->action == CTUI_MOUSE_SCROLL_UP || m->action == CTUI_MOUSE_SCROLL_DOWN;
  if (ctui_scrollbar_held(m)) { /* a thumb's drag, wherever it went */
    if (g_table.bar.dragging) {
      if (ctui_table_mouse(&g_table, &g_table_w_, m) == CTUI_TABLE_MOVED) {
        ctui_wm_files_ui_preview_update();
      }
    } else if (g_md.doc) {
      ctui_wm_markup_view_mouse(&g_md, &g_text_w, m);
    } else {
      ctui_textview_mouse(&g_text, &g_text_w, m);
    }
    return 1;
  }
  if (g_go.open) {
    if (press) {
      g_go.open = 0; /* a click elsewhere drops it */
    }
    return 1;
  }
  if (press && tab_rows() && m->row == g_oy + 1) {
    int i = ctui_wm_files_ui_tab_at(m->col - g_ox);
    if (i == g_tab_count && m->button == 0) {
      ctui_wm_files_ui_tab_new();
    } else if (i >= 0 && i < g_tab_count && m->button == 1) {
      ctui_wm_files_ui_tab_close(i);
    } else if (i >= 0 && i < g_tab_count && m->button == 0) {
      ctui_wm_files_ui_tab_switch(i);
    }
    return 1;
  }
  if (g_choose && press && m->button == 0 && in(&g_status_w, m) &&
      !g_dir.filter[0]) {
    int col = m->col - g_status_w.x;
    if (g_accept_x >= 0 && col >= g_accept_x && col < g_cancel_x - 1) {
      ctui_wm_files_ui_choose_accept();
    } else if (g_cancel_x >= 0 && col >= g_cancel_x) {
      ctui_wm_files_ui_quit_app();
    } else if (g_choose == CTUI_WM_FILES_CHOOSE_SAVE && col < g_accept_x) {
      g_focus = FOCUS_NAME;
    }
    return 1;
  }
  if (in(&g_side_w_, m)) {
    int row = g_side.scroll + m->row - g_side_w_.y;
    ctui_tabs_mouse(&g_side, &g_side_w_, m);
    if (press && m->button == 0 && row == g_side.selected) {
      ctui_wm_files_ui_go_place(row);
    }
    return 1;
  }
  if (m->action == CTUI_MOUSE_RELEASE && m->button == 0) {
    int row = g_table.scroll + m->row - g_table_w_.y - g_table.header;
    int open = g_open_row >= 0 && in(&g_table_w_, m) && row == g_open_row;
    g_open_row = -1;
    if (open) {
      ctui_wm_files_ui_open_selected();
    }
    return open;
  }
  if (press) {
    g_open_row = -1;
  }
  if (in(&g_table_w_, m)) {
    if (press && g_focus != FOCUS_FILTER) {
      g_focus = FOCUS_TABLE;
    }
    int what = ctui_table_mouse(&g_table, &g_table_w_, m);
    if (what == CTUI_TABLE_SORT) {
      g_dir.sort = g_table.sort_col == 1   ? CTUI_WM_FILES_BY_SIZE
                   : g_table.sort_col == 2 ? CTUI_WM_FILES_BY_TIME
                                           : CTUI_WM_FILES_BY_NAME;
      g_dir.desc = g_table.sort_desc;
      ctui_wm_files_ui_review();
    } else if (what == CTUI_TABLE_ACTIVATE) {
      g_open_row = g_table.selected; /* on the release */
    } else if (what == CTUI_TABLE_MOVED || what == CTUI_TABLE_MENU) {
      ctui_wm_files_ui_preview_update();
    } else if (what == CTUI_TABLE_MARK) {
      ctui_wm_files_ui_marks_from_table();
    }
    return 1;
  }
  if (in(&g_pv_w_, m)) {
    if (press) {
      g_focus = FOCUS_PREVIEW;
    }
    /* the wheel anywhere on the pane, the rest on the text (a link, the
     * scrollbar) */
    const CTUI_WIDGET *at = wheel ? &g_pv_w_ : &g_text_w;
    if (g_md.doc) {
      if (ctui_wm_markup_view_mouse(&g_md, at, m) == 2) {
        ctui_wm_files_ui_follow_link(ctui_wm_markup_view_link(&g_md));
      }
      return 1;
    }
    ctui_textview_mouse(&g_text, at, m);
    return 1;
  }
  return 0;
}

/* --- drag and drop (dnd.h) --- */

/* the entry at screen cell (x, y) in the table, NULL if none */
static CTUI_WM_FILE *entry_at(int x, int y) {
  if (g_table_w_.w <= 0 || !ctui_widget_contains(&g_table_w_, y, x) ||
      x >= g_table_w_.x +
               ctui_table_width(&g_table, g_table_w_.w, g_table_w_.h)) {
    return NULL; /* the scrollbar's column */
  }
  int i = g_table.scroll + y - g_table_w_.y - g_table.header;
  return i >= 0 && i < g_dir.shown_count ? ctui_wm_files_at(&g_dir, i) : NULL;
}

/* a drop goes into the folder under it (a folder row, a place), else the
 * folder shown; not into a trash, a chooser or what we can't write */
static int dnd_target(int x, int y, char *out, size_t cap, void *ud) {
  (void)ud;
  char trash[PATH_MAX];
  if (g_choose || ctui_wm_files_ui_in_trash() || in_archive() || g_dlg.open) {
    return -1;
  }
  if (g_side_w_.w > 0 && ctui_widget_contains(&g_side_w_, y, x)) {
    int i = g_side.scroll + y - g_side_w_.y;
    if (i < 0 || i >= g_places.count || !g_places.items[i].path[0] ||
        ctui_wm_files_view_trash(g_places.items[i].path, g_trash,
                                 (unsigned)getuid(), trash, sizeof trash)) {
      return -1;
    }
    snprintf(out, cap, "%s", g_places.items[i].path);
  } else if (g_table_w_.w > 0 && ctui_widget_contains(&g_table_w_, y, x)) {
    CTUI_WM_FILE *f = entry_at(x, y);
    char path[PATH_MAX];
    if (f && f->is_dir &&
        ctui_wm_files_join(&g_dir, f->name, path, sizeof path) == 0) {
      snprintf(out, cap, "%s", path);
    } else {
      snprintf(out, cap, "%s", g_dir.path);
    }
  } else {
    return -1;
  }
  return access(out, W_OK) == 0 ? 0 : -1;
}

/* a drag from a row carries that entry, or every marked one when it's
 * marked */
static int dnd_source(int x, int y, char ***paths, void *ud) {
  (void)ud;
  CTUI_WM_FILE *f = g_choose || g_dlg.open ? NULL : entry_at(x, y);
  g_open_row = -1; /* a drag, not a click */
  if (!f) {
    return 0;
  }
  if (f->marked) {
    int n;
    *paths = ctui_wm_files_ui_targets(&n);
    return n;
  }
  char path[PATH_MAX];
  if (in_archive()) { /* a copy taken out */
    char *one[1];
    char member[PATH_MAX];
    ctui_wm_files_ui_arc_member(f->name, member, sizeof member);
    one[0] = member;
    char **out = ctui_wm_files_ui_arc_extract(one, 1);
    if (!out) {
      return 0;
    }
    *paths = out;
    return 1;
  }
  if (ctui_wm_files_join(&g_dir, f->name, path, sizeof path) != 0) {
    return 0;
  }
  *paths = calloc(1, sizeof **paths);
  (*paths)[0] = strdup(path);
  return 1;
}

/* dropped files are copied in (the job, as a paste would); what's
 * dropped back into the folder it's in stays */
static void dnd_dropped(char **paths, int n, const char *dir, void *ud) {
  (void)ud;
  char **mine = calloc((size_t)n + 1, sizeof *mine);
  int m = 0;
  for (int i = 0; mine && i < n; i++) {
    char parent[PATH_MAX];
    snprintf(parent, sizeof parent, "%s", paths[i]);
    char *slash = strrchr(parent, '/');
    if (slash) {
      slash[slash == parent ? 1 : 0] = '\0';
    }
    if (strcmp(parent, dir) != 0) {
      mine[m++] = strdup(paths[i]);
    }
  }
  if (!m) {
    ctui_wm_files_ui_status("already here");
    free(mine);
    return;
  }
  ctui_wm_files_ui_job_begin(CTUI_WM_FILES_JOB_COPY, mine, m, dir);
}

static int on_osc(CTUI_WIDGET *self, CTUI_EVENT *ev) {
  (void)self;
  const CTUI_OSC_EVENT_DATA *o = ev->event_data;
  return o->code == 72 && ctui_wm_files_dnd_osc(&g_dnd, o->text);
}

void ctui_wm_files_ui_input_setup(void) {
  ctui_event_register("input", CTUI_KEYPRESS_EVENT, &g_header_w, on_key);
  ctui_event_register("input", CTUI_MOUSE_EVENT, &g_header_w, on_mouse);
  ctui_event_register("input", CTUI_OSC_EVENT, &g_header_w, on_osc);
  /* kitty 0.47+ speaks the drag and drop protocol; others never answer */
  const char *term = getenv("TERM");
  g_dnd = (CTUI_WM_FILES_DND){
      .target = dnd_target, .source = dnd_source, .dropped = dnd_dropped};
  g_dnd_ok =
      getenv("KITTY_WINDOW_ID") || (term && !strcmp(term, "xterm-kitty"));
  ctui_wm_files_dnd_enable(&g_dnd, g_dnd_ok);
}
