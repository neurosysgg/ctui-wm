/* ctui-mail's reader: keys and the mouse, for the sidebar, the list and
 * the open message */
#define _GNU_SOURCE

#include "ui/reader_internal.h"

#include <string.h>

static int is_char(const CTUI_KEYPRESS_EVENT_DATA *kp, uint32_t ch) {
  return kp->type == CTUI_KEY_CHAR && kp->ch == ch &&
         !(kp->mods & (CTUI_MOD_CTRL | CTUI_MOD_ALT));
}

static void side_move(int to) { ctui_wm_mail_rd_side_select(to); }

static int side_key(const CTUI_KEYPRESS_EVENT_DATA *kp) {
  int page = g_side_page > 1 ? g_side_page - 1 : 1;
  switch (kp->type) {
  case CTUI_KEY_UP:
    side_move(g_side_sel - 1);
    return 1;
  case CTUI_KEY_DOWN:
    side_move(g_side_sel + 1);
    return 1;
  case CTUI_KEY_PGUP:
    side_move(g_side_sel - page);
    return 1;
  case CTUI_KEY_PGDN:
    side_move(g_side_sel + page);
    return 1;
  case CTUI_KEY_HOME:
    side_move(0);
    return 1;
  case CTUI_KEY_END:
    side_move(g_nside - 1);
    return 1;
  case CTUI_KEY_ENTER:
  case CTUI_KEY_RIGHT:
    ctui_wm_mail_rd_side_activate();
    return 1;
  case CTUI_KEY_LEFT:
    /* to the account's row; there, fold it */
    if (g_side_sel >= 0 && g_side_sel < g_nside) {
      SROW r = g_side[g_side_sel];
      if (r.folder >= 0) {
        for (int i = g_side_sel; i >= 0; i--) {
          if (g_side[i].acc == r.acc && g_side[i].folder < 0) {
            side_move(i);
            break;
          }
        }
      } else if (!g_acc[r.acc].closed && g_acc[r.acc].listed) {
        ctui_wm_mail_rd_side_activate();
      }
    }
    return 1;
  case CTUI_KEY_CHAR:
    if (is_char(kp, 'j')) {
      side_move(g_side_sel + 1);
      return 1;
    }
    if (is_char(kp, 'k')) {
      side_move(g_side_sel - 1);
      return 1;
    }
    return 0;
  default:
    return 0;
  }
}

static int list_key(const CTUI_KEYPRESS_EVENT_DATA *kp) {
  if (kp->type == CTUI_KEY_LEFT || is_char(kp, 'h')) {
    g_focus = FOCUS_SIDE;
    return 1;
  }
  if (g_cur < 0 || g_opening || ctui_wm_mail_rd_rows() == 0) {
    return 0;
  }
  ctui_wm_mail_rd_list_fit();
  if ((kp->type == CTUI_KEY_UP || kp->type == CTUI_KEY_DOWN) &&
      (kp->mods & CTUI_MOD_SHIFT)) {
    ctui_wm_mail_act_mark_extend(kp->type == CTUI_KEY_UP ? -1 : 1);
    return 1;
  }
  if (kp->type == CTUI_KEY_CHAR &&
      (kp->ch == 0x01 || (kp->ch == 'a' && (kp->mods & CTUI_MOD_CTRL)))) {
    ctui_wm_mail_act_mark_all();
    return 1;
  }
  if (is_char(kp, 'j') || is_char(kp, 'k')) {
    ctui_table_select(&g_list, g_list.selected + (kp->ch == 'j' ? 1 : -1));
    return 1;
  }
  if (kp->type == CTUI_KEY_RIGHT || is_char(kp, 'l')) {
    ctui_wm_mail_rd_message_open(g_list.selected);
    return 1;
  }
  int what = ctui_table_key(&g_list, kp);
  if (what == CTUI_TABLE_ACTIVATE) {
    ctui_wm_mail_rd_message_open(g_list.selected);
  }
  return what != CTUI_TABLE_NONE;
}

/* the next/previous message opened (dir 1 = older, down the list) */
static void step(int dir) {
  int row = g_view_row + dir;
  if (row < 0 || row >= ctui_wm_mail_rd_rows()) {
    ctui_wm_mail_rd_status(0, "no %s message", dir > 0 ? "older" : "newer");
    return;
  }
  if (!ctui_wm_mail_rd_row(row)) {
    ctui_table_select(&g_list, row);
    ctui_wm_mail_rd_want_rows();
    ctui_wm_mail_rd_status(0, "still coming: again in a moment");
    return;
  }
  ctui_wm_mail_rd_message_open(row);
}

static int view_key(const CTUI_KEYPRESS_EVENT_DATA *kp) {
  if (kp->type == CTUI_KEY_ESC || kp->type == CTUI_KEY_LEFT ||
      is_char(kp, 'q') || is_char(kp, 'h') ||
      (kp->type == CTUI_KEY_CHAR && (kp->ch == 0x7F || kp->ch == 0x08))) {
    ctui_wm_mail_rd_message_close();
    return 1;
  }
  if (kp->type == CTUI_KEY_TAB || kp->type == CTUI_KEY_BACKTAB) {
    if (!ctui_wm_markup_view_select(&g_wv.page.view,
                                    kp->type == CTUI_KEY_TAB ? 1 : -1)) {
      ctui_wm_mail_rd_status(0, "no more links");
    }
    return 1;
  }
  if (kp->type == CTUI_KEY_ENTER) {
    const char *url = ctui_wm_markup_view_link(&g_wv.page.view);
    if (url) {
      ctui_wm_mail_rd_link(url);
    } else {
      ctui_wm_mail_rd_status(0, "Tab picks a link first");
    }
    return 1;
  }
  if (kp->type != CTUI_KEY_CHAR ||
      (kp->mods & (CTUI_MOD_CTRL | CTUI_MOD_ALT))) {
    return ctui_wm_markup_view_key(&g_wv.page.view, kp) || 1;
  }
  switch (kp->ch) {
  case 'n':
  case 'J':
    step(1);
    return 1;
  case 'p':
  case 'K':
    step(-1);
    return 1;
  case 'j':
    return ctui_wm_markup_view_key(
               &g_wv.page.view,
               &(CTUI_KEYPRESS_EVENT_DATA){.type = CTUI_KEY_DOWN}) ||
           1;
  case 'k':
    return ctui_wm_markup_view_key(
               &g_wv.page.view,
               &(CTUI_KEYPRESS_EVENT_DATA){.type = CTUI_KEY_UP}) ||
           1;
  case 'b':
    return ctui_wm_markup_view_key(
               &g_wv.page.view,
               &(CTUI_KEYPRESS_EVENT_DATA){.type = CTUI_KEY_PGUP}) ||
           1;
  case 'v':
    ctui_wm_mail_rd_switch_body();
    return 1;
  case 'L':
    ctui_wm_mail_web_ask();
    return 1;
  case 'a':
  case 'A':
    if (g_natts) {
      g_att_sel = (g_att_sel + (kp->ch == 'a' ? 1 : -1) + g_natts) % g_natts;
    } else {
      ctui_wm_mail_rd_status(0, "no attachments");
    }
    return 1;
  case 's':
    ctui_wm_mail_rd_attachment(0);
    return 1;
  case 'o':
    ctui_wm_mail_rd_attachment(1);
    return 1;
  default:
    return ctui_wm_markup_view_key(&g_wv.page.view, kp) || 1;
  }
}

/* what's done to messages, in the list and in an open message: 1 if kp
 * was one */
static int act_key(const CTUI_KEYPRESS_EVENT_DATA *kp) {
  if (g_cur < 0 || (!g_view && (g_focus != FOCUS_LIST || g_opening ||
                                !ctui_wm_mail_rd_rows()))) {
    return 0;
  }
  if (kp->type == CTUI_KEY_DELETE && !(kp->mods & CTUI_MOD_CTRL)) {
    ctui_wm_mail_act_move(ACT_TRASH);
    return 1;
  }
  if (kp->type != CTUI_KEY_CHAR ||
      (kp->mods & (CTUI_MOD_CTRL | CTUI_MOD_ALT))) {
    return 0;
  }
  switch (kp->ch) {
  case 'u':
    ctui_wm_mail_act_flag(CTUI_WM_MAIL_SEEN);
    return 1;
  case '*':
  case 'x':
    ctui_wm_mail_act_flag(CTUI_WM_MAIL_FLAGGED);
    return 1;
  case 'd':
    ctui_wm_mail_act_move(ACT_TRASH);
    return 1;
  case 'e':
    ctui_wm_mail_act_move(ACT_ARCHIVE);
    return 1;
  case '!':
    ctui_wm_mail_act_move(ACT_JUNK);
    return 1;
  case 'm':
    ctui_wm_mail_act_move(ACT_PICK);
    return 1;
  default:
    return 0;
  }
}

int ctui_wm_mail_rd_on_key(CTUI_WIDGET *self, CTUI_EVENT *ev) {
  (void)self;
  const CTUI_KEYPRESS_EVENT_DATA *kp = ev->event_data;
  g_status[0] = '\0';
  if (ctui_wm_mail_web_busy()) {
    return ctui_wm_mail_web_key(kp);
  }
  if (ctui_wm_mail_act_busy()) {
    return ctui_wm_mail_act_key(kp) || 1;
  }
  if (g_writing || g_dlg.open) {
    return ctui_wm_mail_wr_key(kp) || 1;
  }
  if (g_qedit) {
    return ctui_wm_mail_rd_search_key(kp);
  }
  if (is_char(kp, 'c')) {
    ctui_wm_mail_wr_start(WR_NEW);
    return 1;
  }
  if (is_char(kp, 'r') || is_char(kp, 'R') || is_char(kp, 'f')) {
    ctui_wm_mail_wr_start(kp->ch == 'r'   ? WR_REPLY
                          : kp->ch == 'R' ? WR_REPLY_ALL
                                          : WR_FORWARD);
    return 1;
  }
  if (kp->type == CTUI_KEY_CHAR && kp->ch == 0x03) {
    ctui_app_quit();
    return 0;
  }
  if (kp->type == CTUI_KEY_F5 || (is_char(kp, 'g') && !g_view)) {
    ctui_wm_mail_rd_reload();
    return 1;
  }
  if (act_key(kp)) {
    return 1;
  }
  if (is_char(kp, 'z')) {
    ctui_wm_mail_act_undo();
    return 1;
  }
  if (is_char(kp, '/') && g_cur >= 0) {
    if (g_view) {
      ctui_wm_mail_rd_message_close();
    }
    g_focus = FOCUS_LIST;
    ctui_wm_mail_rd_search_begin();
    return 1;
  }
  if (is_char(kp, 'w') && g_search && !g_view) {
    ctui_wm_mail_rd_search_run(1);
    return 1;
  }
  if (g_view) {
    return view_key(kp);
  }
  if (kp->type == CTUI_KEY_ESC && g_focus == FOCUS_LIST &&
      ctui_wm_mail_act_marked()) {
    ctui_wm_mail_act_mark_clear();
    return 1;
  }
  if (kp->type == CTUI_KEY_ESC && g_search) {
    ctui_wm_mail_rd_search_end();
    return 1;
  }
  if (is_char(kp, 'q') ||
      (kp->type == CTUI_KEY_ESC && ctui_wm_appshell_esc_quits(&g_sh))) {
    ctui_app_quit();
    return 0;
  }
  if (kp->type == CTUI_KEY_TAB || kp->type == CTUI_KEY_BACKTAB) {
    g_focus = g_focus == FOCUS_SIDE ? FOCUS_LIST : FOCUS_SIDE;
    return 1;
  }
  return g_focus == FOCUS_SIDE ? side_key(kp) : list_key(kp);
}

int ctui_wm_mail_rd_on_mouse(CTUI_WIDGET *self, CTUI_EVENT *ev) {
  (void)self;
  const CTUI_MOUSE_EVENT_DATA *m = ev->event_data;
  if (ctui_wm_mail_web_busy()) {
    return ctui_wm_mail_web_mouse(m);
  }
  if (ctui_wm_mail_act_busy()) {
    return ctui_wm_mail_act_mouse(m);
  }
  if (g_writing || g_dlg.open) {
    return ctui_wm_mail_wr_mouse(m);
  }
  if (ctui_scrollbar_held(m)) { /* a thumb's drag, wherever it went */
    return g_list.bar.dragging
               ? ctui_table_mouse(&g_list, &g_list_area, m) != CTUI_TABLE_NONE
               : ctui_wm_markup_view_mouse(&g_wv.page.view, &g_mv_area, m) != 0;
  }
  if (ctui_widget_contains(&g_side_w, m->row, m->col)) {
    if (m->action == CTUI_MOUSE_SCROLL_UP ||
        m->action == CTUI_MOUSE_SCROLL_DOWN) {
      int d = m->action == CTUI_MOUSE_SCROLL_UP ? -3 : 3;
      int top = g_side_top + d;
      int max = g_nside - g_side_page;
      g_side_top = top > max ? max : top;
      g_side_top = g_side_top < 0 ? 0 : g_side_top;
      if (g_side_sel < g_side_top) {
        g_side_sel = g_side_top;
      } else if (g_side_sel >= g_side_top + g_side_page) {
        g_side_sel = g_side_top + g_side_page - 1;
      }
      return 1;
    }
    if (m->action != CTUI_MOUSE_PRESS || m->button != 0) {
      return 0;
    }
    int row = g_side_top + m->row - g_side_w.y;
    if (row >= 0 && row < g_nside) {
      g_focus = FOCUS_SIDE;
      ctui_wm_mail_rd_side_select(row);
      if (g_view) {
        ctui_wm_mail_rd_message_close();
      }
      ctui_wm_mail_rd_side_activate();
    }
    return 1;
  }
  if (!ctui_widget_contains(&g_main_w, m->row, m->col)) {
    return 0;
  }
  if (!g_view) {
    if (g_cur < 0 || g_opening || !ctui_wm_mail_rd_rows() ||
        !ctui_widget_contains(&g_list_area, m->row, m->col)) {
      return 0;
    }
    g_focus = FOCUS_LIST;
    ctui_wm_mail_rd_list_fit();
    int what = ctui_table_mouse(&g_list, &g_list_area, m);
    if (what == CTUI_TABLE_ACTIVATE) {
      ctui_wm_mail_rd_message_open(g_list.selected);
    } else if (what == CTUI_TABLE_SORT) {
      g_list.sort_col = -1;
    }
    return what != CTUI_TABLE_NONE;
  }
  int r = m->row - g_main_w.y;
  if (m->action == CTUI_MOUSE_PRESS && m->button == 0 && r >= g_att_row0 &&
      r < g_att_row0 + g_att_rows) {
    int first = g_att_sel >= 4 ? g_att_sel - 3 : 0;
    int k = first + r - g_att_row0;
    if (k == g_att_sel) {
      ctui_wm_mail_rd_attachment(1);
    } else if (k < g_natts) {
      g_att_sel = k;
    }
    return 1;
  }
  if (g_mv_area.w > 0 && ctui_widget_contains(&g_mv_area, m->row, m->col)) {
    int what = ctui_wm_markup_view_mouse(&g_wv.page.view, &g_mv_area, m);
    if (what == 2) {
      ctui_wm_mail_rd_link(ctui_wm_markup_view_link(&g_wv.page.view));
    }
    return what != 0;
  }
  return 0;
}
