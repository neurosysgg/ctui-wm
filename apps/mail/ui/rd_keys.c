/* ctui-mail's reader: keys and the mouse, for the sidebar, the list and
 * the open message */
#define _GNU_SOURCE

#include "ui/reader_internal.h"

#include <string.h>

static int is_char(const CTUI_KEYPRESS_EVENT_DATA *keypress, uint32_t ch) {
  return keypress->type == CTUI_KEY_CHAR && keypress->ch == ch &&
         !(keypress->mods & (CTUI_MOD_CTRL | CTUI_MOD_ALT));
}

static void side_move(MAIL_UI *ui, int to) {
  ctui_wm_mail_rd_side_select(ui, to);
}

static int side_key(MAIL_UI *ui, const CTUI_KEYPRESS_EVENT_DATA *keypress) {
  int page = ui->side_page > 1 ? ui->side_page - 1 : 1;
  switch (keypress->type) {
  case CTUI_KEY_UP:
    side_move(ui, ui->side_sel - 1);
    return 1;
  case CTUI_KEY_DOWN:
    side_move(ui, ui->side_sel + 1);
    return 1;
  case CTUI_KEY_PGUP:
    side_move(ui, ui->side_sel - page);
    return 1;
  case CTUI_KEY_PGDN:
    side_move(ui, ui->side_sel + page);
    return 1;
  case CTUI_KEY_HOME:
    side_move(ui, 0);
    return 1;
  case CTUI_KEY_END:
    side_move(ui, ui->nside - 1);
    return 1;
  case CTUI_KEY_ENTER:
  case CTUI_KEY_RIGHT:
    ctui_wm_mail_rd_side_activate(ui);
    return 1;
  case CTUI_KEY_LEFT:
    /* to the account's row; there, fold it */
    if (ui->side_sel >= 0 && ui->side_sel < ui->nside) {
      SROW side_row = ui->side[ui->side_sel];
      if (side_row.folder >= 0) {
        for (int i = ui->side_sel; i >= 0; i--) {
          if (ui->side[i].acc == side_row.acc && ui->side[i].folder < 0) {
            side_move(ui, i);
            break;
          }
        }
      }

      else if (!ui->acc[side_row.acc].closed && ui->acc[side_row.acc].listed) {
        ctui_wm_mail_rd_side_activate(ui);
      }
    }

    return 1;
  case CTUI_KEY_CHAR:
    if (is_char(keypress, 'j')) {
      side_move(ui, ui->side_sel + 1);
      return 1;
    }

    if (is_char(keypress, 'k')) {
      side_move(ui, ui->side_sel - 1);
      return 1;
    }

    return 0;
  default:
    return 0;
  }
}

static int list_key(MAIL_UI *ui, const CTUI_KEYPRESS_EVENT_DATA *keypress) {
  if (keypress->type == CTUI_KEY_LEFT || is_char(keypress, 'h')) {
    ui->focus = FOCUS_SIDE;
    return 1;
  }

  if (ui->cur < 0 || ui->opening || ctui_wm_mail_rd_rows(ui) == 0) {
    return 0;
  }

  ctui_wm_mail_rd_list_fit(ui);
  if ((keypress->type == CTUI_KEY_UP || keypress->type == CTUI_KEY_DOWN) &&
      (keypress->mods & CTUI_MOD_SHIFT)) {
    ctui_wm_mail_act_mark_extend(ui, keypress->type == CTUI_KEY_UP ? -1 : 1);
    return 1;
  }

  if (keypress->type == CTUI_KEY_CHAR &&
      (keypress->ch == 0x01 ||
       (keypress->ch == 'a' && (keypress->mods & CTUI_MOD_CTRL)))) {
    ctui_wm_mail_act_mark_all(ui);
    return 1;
  }

  if (is_char(keypress, 'j') || is_char(keypress, 'k')) {
    ctui_table_select(&ui->list,
                      ui->list.selected + (keypress->ch == 'j' ? 1 : -1));
    return 1;
  }

  if (keypress->type == CTUI_KEY_RIGHT || is_char(keypress, 'l')) {
    ctui_wm_mail_rd_message_open(ui, ui->list.selected);
    return 1;
  }

  int what = ctui_table_key(&ui->list, keypress);
  if (what == CTUI_TABLE_ACTIVATE) {
    ctui_wm_mail_rd_message_open(ui, ui->list.selected);
  }

  return what != CTUI_TABLE_NONE;
}

/* the next/previous message opened (dir 1 = older, down the list) */
static void step(MAIL_UI *ui, int dir) {
  int row = ui->view_row + dir;
  if (row < 0 || row >= ctui_wm_mail_rd_rows(ui)) {
    ctui_wm_mail_rd_status(ui, 0, "no %s message", dir > 0 ? "older" : "newer");
    return;
  }

  if (!ctui_wm_mail_rd_row(ui, row)) {
    ctui_table_select(&ui->list, row);
    ctui_wm_mail_rd_want_rows(ui);
    ctui_wm_mail_rd_status(ui, 0, "still coming: again in a moment");

    return;
  }

  ctui_wm_mail_rd_message_open(ui, row);
}

static int view_key(MAIL_UI *ui, const CTUI_KEYPRESS_EVENT_DATA *keypress) {
  if (keypress->type == CTUI_KEY_ESC || keypress->type == CTUI_KEY_LEFT ||
      is_char(keypress, 'q') || is_char(keypress, 'h') ||
      (keypress->type == CTUI_KEY_CHAR &&
       (keypress->ch == 0x7F || keypress->ch == 0x08))) {
    ctui_wm_mail_rd_message_close(ui);
    return 1;
  }

  if (keypress->type == CTUI_KEY_TAB || keypress->type == CTUI_KEY_BACKTAB) {
    if (!ctui_wm_markup_view_select(&ui->wv.page.view,
                                    keypress->type == CTUI_KEY_TAB ? 1 : -1)) {
      ctui_wm_mail_rd_status(ui, 0, "no more links");
    }

    return 1;
  }

  if (keypress->type == CTUI_KEY_ENTER) {
    const char *url = ctui_wm_markup_view_link(&ui->wv.page.view);
    if (url) {
      ctui_wm_mail_rd_link(ui, url);
    }

    else {
      ctui_wm_mail_rd_status(ui, 0, "Tab picks a link first");
    }

    return 1;
  }

  if (keypress->type != CTUI_KEY_CHAR ||
      (keypress->mods & (CTUI_MOD_CTRL | CTUI_MOD_ALT))) {
    return ctui_wm_markup_view_key(&ui->wv.page.view, keypress) || 1;
  }

  switch (keypress->ch) {
  case 'n':
  case 'J':
    step(ui, 1);
    return 1;
  case 'p':
  case 'K':
    step(ui, -1);
    return 1;
  case 'j':
    return ctui_wm_markup_view_key(
               &ui->wv.page.view,
               &(CTUI_KEYPRESS_EVENT_DATA){.type = CTUI_KEY_DOWN}) ||
           1;
  case 'k':
    return ctui_wm_markup_view_key(
               &ui->wv.page.view,
               &(CTUI_KEYPRESS_EVENT_DATA){.type = CTUI_KEY_UP}) ||
           1;
  case 'b':
    return ctui_wm_markup_view_key(
               &ui->wv.page.view,
               &(CTUI_KEYPRESS_EVENT_DATA){.type = CTUI_KEY_PGUP}) ||
           1;
  case 'v':
    ctui_wm_mail_rd_switch_body(ui);
    return 1;
  case 'L':
    ctui_wm_mail_web_ask(ui);
    return 1;
  case 'a':
  case 'A':
    if (ui->natts) {
      ui->att_sel = (ui->att_sel + (keypress->ch == 'a' ? 1 : -1) + ui->natts) %
                    ui->natts;
    }

    else {
      ctui_wm_mail_rd_status(ui, 0, "no attachments");
    }

    return 1;
  case 's':
    ctui_wm_mail_rd_attachment(ui, 0);
    return 1;
  case 'o':
    ctui_wm_mail_rd_attachment(ui, 1);
    return 1;
  default:
    return ctui_wm_markup_view_key(&ui->wv.page.view, keypress) || 1;
  }
}

/* what's done to messages, in the list and in an open message: 1 if `keypress`
 * was one */
static int act_key(MAIL_UI *ui, const CTUI_KEYPRESS_EVENT_DATA *keypress) {
  if (ui->cur < 0 || (!ui->view && (ui->focus != FOCUS_LIST || ui->opening ||
                                    !ctui_wm_mail_rd_rows(ui)))) {
    return 0;
  }

  if (keypress->type == CTUI_KEY_DELETE && !(keypress->mods & CTUI_MOD_CTRL)) {
    ctui_wm_mail_act_move(ui, ACT_TRASH);
    return 1;
  }

  if (keypress->type != CTUI_KEY_CHAR ||
      (keypress->mods & (CTUI_MOD_CTRL | CTUI_MOD_ALT))) {
    return 0;
  }

  switch (keypress->ch) {
  case 'u':
    ctui_wm_mail_act_flag(ui, CTUI_WM_MAIL_SEEN);
    return 1;
  case '*':
  case 'x':
    ctui_wm_mail_act_flag(ui, CTUI_WM_MAIL_FLAGGED);
    return 1;
  case 'd':
    ctui_wm_mail_act_move(ui, ACT_TRASH);
    return 1;
  case 'e':
    ctui_wm_mail_act_move(ui, ACT_ARCHIVE);
    return 1;
  case '!':
    ctui_wm_mail_act_move(ui, ACT_JUNK);
    return 1;
  case 'm':
    ctui_wm_mail_act_move(ui, ACT_PICK);
    return 1;
  default:
    return 0;
  }
}

int ctui_wm_mail_rd_on_key(CTUI_WIDGET *self, CTUI_EVENT *event) {
  MAIL_UI *ui = self->widget_data;
  const CTUI_KEYPRESS_EVENT_DATA *keypress = event->event_data;

  ui->status[0] = '\0';
  if (ctui_wm_mail_web_busy(ui)) {
    return ctui_wm_mail_web_key(ui, keypress);
  }

  if (ctui_wm_mail_act_busy(ui)) {
    return ctui_wm_mail_act_key(ui, keypress) || 1;
  }

  if (ui->writing || ui->dlg.open) {
    return ctui_wm_mail_wr_key(ui, keypress) || 1;
  }

  if (ui->qedit) {
    return ctui_wm_mail_rd_search_key(ui, keypress);
  }

  if (is_char(keypress, 'c')) {
    ctui_wm_mail_wr_start(ui, WR_NEW);
    return 1;
  }

  if (is_char(keypress, 'r') || is_char(keypress, 'R') ||
      is_char(keypress, 'f')) {
    ctui_wm_mail_wr_start(ui, keypress->ch == 'r'   ? WR_REPLY
                              : keypress->ch == 'R' ? WR_REPLY_ALL
                                                    : WR_FORWARD);
    return 1;
  }

  if (keypress->type == CTUI_KEY_CHAR && keypress->ch == 0x03) {
    ctui_app_quit();
    return 0;
  }

  if (keypress->type == CTUI_KEY_F5 || (is_char(keypress, 'g') && !ui->view)) {
    ctui_wm_mail_rd_reload(ui);
    return 1;
  }

  if (act_key(ui, keypress)) {
    return 1;
  }

  if (is_char(keypress, 'z')) {
    ctui_wm_mail_act_undo(ui);
    return 1;
  }

  if (is_char(keypress, '/') && ui->cur >= 0) {
    if (ui->view) {
      ctui_wm_mail_rd_message_close(ui);
    }

    ui->focus = FOCUS_LIST;
    ctui_wm_mail_rd_search_begin(ui);
    return 1;
  }

  if (is_char(keypress, 'w') && ui->search && !ui->view) {
    ctui_wm_mail_rd_search_run(ui, 1);
    return 1;
  }

  if (ui->view) {
    return view_key(ui, keypress);
  }

  if (keypress->type == CTUI_KEY_ESC && ui->focus == FOCUS_LIST &&
      ctui_wm_mail_act_marked(ui)) {
    ctui_wm_mail_act_mark_clear(ui);
    return 1;
  }

  if (keypress->type == CTUI_KEY_ESC && ui->search) {
    ctui_wm_mail_rd_search_end(ui);
    return 1;
  }

  if (is_char(keypress, 'q') ||
      (keypress->type == CTUI_KEY_ESC && ctui_wm_appshell_esc_quits(ui->sh))) {
    ctui_app_quit();
    return 0;
  }

  if (keypress->type == CTUI_KEY_TAB || keypress->type == CTUI_KEY_BACKTAB) {
    ui->focus = ui->focus == FOCUS_SIDE ? FOCUS_LIST : FOCUS_SIDE;
    return 1;
  }

  return ui->focus == FOCUS_SIDE ? side_key(ui, keypress)
                                 : list_key(ui, keypress);
}

/* the pointer moved, no button held: what's under it lit and its shape
 * said (rows, attachments and links a hand); 1 if something lit changed */
static int hover(MAIL_UI *ui, const CTUI_MOUSE_EVENT_DATA *mouse) {
  if (ctui_wm_mail_web_busy(ui) || ctui_wm_mail_act_busy(ui)) {
    return 0;
  }

  if (ui->writing || ui->dlg.open) {
    return ctui_wm_mail_wr_hover(ui, mouse);
  }

  int changed = 0;
  if (!ui->view && ui->cur >= 0 && !ui->opening && ctui_wm_mail_rd_rows(ui)) {
    changed =
        ctui_table_mouse(&ui->list, &ui->list_area, mouse) == CTUI_TABLE_HOVER;
  }

  if (ctui_widget_contains(&ui->side_w, mouse->row, mouse->col) &&
      ui->side_top + mouse->row - ui->side_w.y < ui->nside) {
    ctui_pointer_shape("pointer"); /* a folder */
  }

  int row_at = mouse->row - ui->main_w.y;
  if (ui->view && ctui_widget_contains(&ui->main_w, mouse->row, mouse->col) &&
      row_at >= ui->att_row0 && row_at < ui->att_row0 + ui->att_rows) {
    ctui_pointer_shape("pointer"); /* an attachment */
  }

  if (ui->view && ui->mv_area.w > 0 &&
      ctui_widget_contains(&ui->mv_area, mouse->row, mouse->col) &&
      ctui_wm_markup_view_link_at(&ui->wv.page.view, &ui->mv_area, mouse->row,
                                  mouse->col) >= 0) {
    ctui_pointer_shape("pointer"); /* a link */
  }

  return changed;
}

int ctui_wm_mail_rd_on_mouse(CTUI_WIDGET *self, CTUI_EVENT *event) {
  MAIL_UI *ui = self->widget_data;
  const CTUI_MOUSE_EVENT_DATA *mouse = event->event_data;

  /* the folders' splitter (their last column), dragged */
  if (!ui->writing && !ui->dlg.open &&
      ctui_wm_appshell_split_mouse(&ui->split, mouse, 0, ui->side_w.w - 1,
                                   ui->side_w.y, ui->side_w.y + ui->side_w.h)) {
    ctui_wm_appshell_relayout(&ui->app);
    return 1;
  }

  if (ctui_wm_appshell_hovering(mouse) && !ctui_scrollbar_held(mouse)) {
    return hover(ui, mouse);
  }

  if (ctui_wm_mail_web_busy(ui)) {
    return ctui_wm_mail_web_mouse(ui, mouse);
  }

  if (ctui_wm_mail_act_busy(ui)) {
    return ctui_wm_mail_act_mouse(ui, mouse);
  }

  if (ui->writing || ui->dlg.open) {
    return ctui_wm_mail_wr_mouse(ui, mouse);
  }

  if (ui->side_bar_col >= 0 &&
      (ui->side_bar.dragging ||
       ctui_widget_contains(&ui->side_w, mouse->row, mouse->col))) {
    int to = ctui_scrollbar_mouse(&ui->side_bar, &ui->side_w, 0,
                                  ui->side_bar_col, ui->side_page, ui->nside,
                                  ui->side_page, ui->side_top, mouse);
    if (to >= 0) {
      /* the selection keeps its line of the view */
      int sel = ui->side_sel + to - ui->side_top;
      ui->side_sel = sel < 0 ? 0 : sel >= ui->nside ? ui->nside - 1 : sel;
      ui->side_top = to;

      return 1;
    }
  }

  if (ctui_scrollbar_held(mouse)) {
    /* a thumb's drag, wherever it went */
    return ui->list.bar.dragging
               ? ctui_table_mouse(&ui->list, &ui->list_area, mouse) !=
                     CTUI_TABLE_NONE
               : ctui_wm_markup_view_mouse(&ui->wv.page.view, &ui->mv_area,
                                           mouse) != 0;
  }

  if (ctui_widget_contains(&ui->side_w, mouse->row, mouse->col)) {
    if (mouse->action == CTUI_MOUSE_SCROLL_UP ||
        mouse->action == CTUI_MOUSE_SCROLL_DOWN) {
      int delta = mouse->action == CTUI_MOUSE_SCROLL_UP ? -3 : 3;
      int top = ui->side_top + delta;
      int max = ui->nside - ui->side_page;

      ui->side_top = top > max ? max : top;
      ui->side_top = ui->side_top < 0 ? 0 : ui->side_top;

      if (ui->side_sel < ui->side_top) {
        ui->side_sel = ui->side_top;
      }

      else if (ui->side_sel >= ui->side_top + ui->side_page) {
        ui->side_sel = ui->side_top + ui->side_page - 1;
      }

      return 1;
    }

    if (mouse->action != CTUI_MOUSE_PRESS || mouse->button != 0) {
      return 0;
    }

    int row = ui->side_top + mouse->row - ui->side_w.y;
    if (row >= 0 && row < ui->nside) {
      ui->focus = FOCUS_SIDE;
      ctui_wm_mail_rd_side_select(ui, row);

      if (ui->view) {
        ctui_wm_mail_rd_message_close(ui);
      }

      ctui_wm_mail_rd_side_activate(ui);
    }

    return 1;
  }

  if (!ctui_widget_contains(&ui->main_w, mouse->row, mouse->col)) {
    return 0;
  }

  if (!ui->view) {
    if (ui->cur < 0 || ui->opening || !ctui_wm_mail_rd_rows(ui) ||
        !ctui_widget_contains(&ui->list_area, mouse->row, mouse->col)) {
      return 0;
    }

    ui->focus = FOCUS_LIST;
    ctui_wm_mail_rd_list_fit(ui);
    int what = ctui_table_mouse(&ui->list, &ui->list_area, mouse);

    if (what == CTUI_TABLE_ACTIVATE) {
      ctui_wm_mail_rd_message_open(ui, ui->list.selected);
    }

    else if (what == CTUI_TABLE_SORT) {
      ui->list.sort_col = -1;
    }

    return what != CTUI_TABLE_NONE;
  }

  int row_at = mouse->row - ui->main_w.y;
  if (mouse->action == CTUI_MOUSE_PRESS && mouse->button == 0 &&
      row_at >= ui->att_row0 && row_at < ui->att_row0 + ui->att_rows) {
    int first = ui->att_sel >= 4 ? ui->att_sel - 3 : 0;
    int att_at = first + row_at - ui->att_row0;

    if (att_at == ui->att_sel) {
      ctui_wm_mail_rd_attachment(ui, 1);
    }

    else if (att_at < ui->natts) {
      ui->att_sel = att_at;
    }

    return 1;
  }

  if (ui->mv_area.w > 0 &&
      ctui_widget_contains(&ui->mv_area, mouse->row, mouse->col)) {
    int what =
        ctui_wm_markup_view_mouse(&ui->wv.page.view, &ui->mv_area, mouse);
    if (what == 2) {
      ctui_wm_mail_rd_link(ui, ctui_wm_markup_view_link(&ui->wv.page.view));
    }

    return what != 0;
  }

  return 0;
}
