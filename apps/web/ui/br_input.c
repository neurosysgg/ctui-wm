/* ctui-web's page view: the keys and the pointer -- the address bar and
 * a page's text field typed into, the toolbar's buttons, links and
 * controls clicked (browser_internal.h) */
#define _GNU_SOURCE

#include "browser_internal.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>

/* --- input --- */

/* the page's text field (its field) typed into where it is on the page
 * (a frame's: in the address bar, what it is before it), its text there
 * to begin with -- first: a key typed while it had the focus, added to
 * it (NULL none) */
void ctui_wm_web_br_field_edit(WEB_UI *ui,
                               const CTUI_KEYPRESS_EVENT_DATA *first) {
  CTUI_WM_PAGE *page = ctui_wm_web_br_pg(ui);
  CTUI_BUF value_buf = {0};
  CTUI_BUF label = {0};

  cmarkup_control_value(page->view.doc, page->field, &value_buf, &label);
  snprintf(ui->field_label, sizeof ui->field_label, "%s",
           label.s && label.len ? label.s : "Text:");
  /* a password field's text as dots, here as on the page */
  const CMARKUP_DOM *dom = cmarkup_dom(page->view.doc);
  const char *type = dom ? cmarkup_dom_attr(dom, page->field, "type") : NULL;
  ui->infield.secret = ui->field_secret = type && !strcasecmp(type, "password");
  int field_row;
  int field_col;
  int w;

  if (page == &ui->wv->page &&
      ctui_wm_markup_view_link_box(&page->view, page->view.sel, &field_row,
                                   &field_col, &w) == 0) {
    ui->editing = EDIT_INFIELD;
    ctui_entry_set(&ui->infield, value_buf.s ? value_buf.s : "");

    if (first) {
      ctui_entry_key(&ui->infield, first);
      ctui_wm_page_field_typed(page, ui->infield.buf, 0);
    }
  }

  else {
    ui->editing = EDIT_FIELD;
    ctui_entry_set(&ui->addr, value_buf.s ? value_buf.s : "");

    if (first) {
      ctui_entry_key(&ui->addr, first);
    }
  }

  free(value_buf.s);
  free(label.s);
  ctui_wm_web_br_status(ui, 0, "");
}

int ctui_wm_web_br_field_follow(WEB_UI *ui) {
  CTUI_WM_PAGE *page = &ui->wv->page;
  if (ui->editing != EDIT_INFIELD) {
    return 0;
  }

  ctui_wm_page_settle(page);
  if (!page->view.width) {
    return 0; /* the selection's where the next layout puts it */
  }

  const CMARKUP_DOM *dom = cmarkup_dom(page->view.doc);
  int now = dom && page->view.sel >= 0
                ? cmarkup_control(page->view.doc, page->view.sel)
                : -1;

  if (now > 0 && now == page->field) {
    return 0;
  }

  if (now <= 0 || !cmarkup_is_field(dom, now)) {
    ui->editing = EDIT_NONE;
    page->field = -1;
    return 1;
  }

  /* what was typed goes along, unless the new field has text of its own */
  char typed[4096];
  snprintf(typed, sizeof typed, "%s", ui->infield.buf);
  page->field = now;
  ctui_wm_web_br_field_edit(ui, NULL);

  if (!*ui->infield.buf && *typed) {
    ctui_entry_set(&ui->infield, typed);
    ctui_wm_page_field_typed(page, ui->infield.buf, 0);
  }

  return 1;
}

/* the selected link is a text field on the page shown (not a frame's):
 * a key typed goes into it */
static int field_selected(WEB_UI *ui) {
  CTUI_WM_PAGE *page = ctui_wm_web_br_pg(ui);
  const CMARKUP_DOM *dom = cmarkup_dom(page->view.doc);
  return dom && page == &ui->wv->page && page->view.sel >= 0 &&
         cmarkup_is_field(dom, cmarkup_control(page->view.doc, page->view.sel));
}

/* a key while the field typed into in place has them: the field's
 * (the page's listeners hear it first) */
static void infield_key(WEB_UI *ui, const CTUI_KEYPRESS_EVENT_DATA *keypress) {
  CTUI_WM_PAGE *page = &ui->wv->page;
  if (ctui_wm_page_keydown(page, keypress)) {
    return;
  }

  char text[4096];
  snprintf(text, sizeof text, "%s", ui->infield.buf);

  if (keypress->type == CTUI_KEY_ENTER) {
    /* set, its form sent when Enter sends it */
    ui->editing = EDIT_NONE;
    ctui_wm_web_br_did(ui, ctui_wm_page_field_text(page, text));
  }

  else if (keypress->type == CTUI_KEY_ESC) {
    /* left as it was, the focus off it: the keys are the app's again */
    ui->editing = EDIT_NONE;
    page->field = -1;
    page->view.sel = -1;
    ctui_wm_page_focus_moved(page);
    ctui_wm_web_br_status(ui, 0, "");
  }

  else if (keypress->type == CTUI_KEY_TAB ||
           keypress->type == CTUI_KEY_BACKTAB ||
           keypress->type == CTUI_KEY_UP || keypress->type == CTUI_KEY_DOWN) {
    /* kept, and on to the next (the previous) control or link */
    ui->editing = EDIT_NONE;
    ctui_wm_page_field_typed(page, text, 1);
    CTUI_KEYPRESS_EVENT_DATA data = *keypress;

    if (keypress->type == CTUI_KEY_UP || keypress->type == CTUI_KEY_DOWN) {
      data = (CTUI_KEYPRESS_EVENT_DATA){
          .type = CTUI_KEY_TAB,
          .mods = keypress->type == CTUI_KEY_UP ? CTUI_MOD_SHIFT : 0};
    }

    ctui_wm_page_key(page, &data);
  }

  else {
    ctui_entry_key(&ui->infield, keypress);
    if (strcmp(text, ui->infield.buf)) {
      ctui_wm_page_field_typed(page, ui->infield.buf, 0);
    }
  }
}

/* a key that types something (a field with the focus takes it) */
static int typing(const CTUI_KEYPRESS_EVENT_DATA *keypress) {
  return keypress->type == CTUI_KEY_CHAR &&
         !(keypress->mods & (CTUI_MOD_CTRL | CTUI_MOD_ALT)) &&
         keypress->ch >= 0x20 && keypress->ch != 0x7f;
}

static int is_char(const CTUI_KEYPRESS_EVENT_DATA *keypress, uint32_t ch) {
  return keypress->type == CTUI_KEY_CHAR && keypress->ch == ch &&
         !(keypress->mods & (CTUI_MOD_CTRL | CTUI_MOD_ALT));
}

/* Ctrl+letter: its control code, or the letter with Ctrl (kitty's keys) */
static int is_ctrl(const CTUI_KEYPRESS_EVENT_DATA *keypress, char letter) {
  return keypress->type == CTUI_KEY_CHAR &&
         (keypress->ch == (uint32_t)(letter & 0x1f) ||
          ((keypress->mods & CTUI_MOD_CTRL) &&
           (keypress->ch == (uint32_t)letter ||
            keypress->ch == (uint32_t)(letter - 32))));
}

/* the tabs' keys, wherever the keys are (the address bar, a field):
 * Ctrl+T a new one, Ctrl+W this one closed, Ctrl+PgDn / Ctrl+PgUp the
 * next / previous, Alt+1..9 the first nine (9: the last) */
static int tab_key(WEB_UI *ui, const CTUI_KEYPRESS_EVENT_DATA *keypress) {
  int cur = ctui_wm_web_br_tab_index(ui);
  if (is_ctrl(keypress, 't')) {
    ctui_wm_web_br_tab_open(ui, "", 1, "");
    ctui_wm_web_br_edit(ui, 1);
  }

  else if (is_ctrl(keypress, 'w')) {
    ctui_wm_web_br_tab_close(ui, cur);
  }

  else if ((keypress->mods & CTUI_MOD_CTRL) &&
           (keypress->type == CTUI_KEY_PGDN ||
            keypress->type == CTUI_KEY_PGUP)) {
    int to = cur + (keypress->type == CTUI_KEY_PGDN ? 1 : -1);
    ctui_wm_web_br_tab_show(ui, (to + ui->ntabs) % ui->ntabs);
  }

  else if (keypress->type == CTUI_KEY_CHAR && (keypress->mods & CTUI_MOD_ALT) &&
           !(keypress->mods & CTUI_MOD_CTRL) && keypress->ch >= '1' &&
           keypress->ch <= '9') {
    ctui_wm_web_br_tab_show(ui, keypress->ch == '9' ? ui->ntabs - 1
                                                    : (int)keypress->ch - '1');
  }

  else {
    return 0;
  }

  return 1;
}

/* a link opened in a new tab (a middle click, Ctrl+click): link on `page`
 * resolved, a page's address (not a control, a #fragment, a script) */
int ctui_wm_web_br_link_tab(WEB_UI *ui, CTUI_WM_PAGE *page, int link,
                            int show) {
  const char *line =
      link >= 0 ? ctui_wm_markup_view_link_url(&page->view, link) : NULL;
  char url[4096];

  if (!line || !*line || line[0] == '#' ||
      !strncasecmp(line, "javascript:", 11) ||
      cmarkup_control(page->view.doc, link) >= 0 ||
      ctui_wm_page_resolve(page, line, url, sizeof url) != 0) {
    return 0;
  }

  ctui_wm_web_br_tab_open(ui, url, show, "");
  return 1;
}

int ctui_wm_web_br_on_key(CTUI_WIDGET *self, CTUI_EVENT *event) {
  WEB_UI *ui = self->widget_data;
  const CTUI_KEYPRESS_EVENT_DATA *keypress = event->event_data;

  ctui_wm_web_br_hover(
      ui, -1); /* a key moves the page under the pointer, or another comes */
  if (ui->dlg.open) {
    int result = ctui_dialog_key(&ui->dlg, keypress);
    if (result == CTUI_DIALOG_CHOSEN || result == CTUI_DIALOG_CANCEL) {
      ctui_wm_web_br_dlg_done(ui, result == CTUI_DIALOG_CHOSEN ? ui->dlg.focus
                                                               : -1);
    }

    return 1;
  }

  if (ctui_wm_web_br_siteprefs_key(ui, keypress)) {
    return 1;
  }

  if (tab_key(ui, keypress)) {
    return 1;
  }

  if (ui->editing == EDIT_INFIELD) {
    infield_key(ui, keypress);
    return 1;
  }

  if (ui->editing) {
    if (keypress->type == CTUI_KEY_ENTER) {
      char in[sizeof ui->addr_text];
      snprintf(in, sizeof in, "%s", ui->addr_text);

      if (ui->editing == EDIT_FIELD) {
        ui->editing = EDIT_NONE;
        ctui_wm_web_br_did(ui,
                           ctui_wm_page_field_text(ctui_wm_web_br_pg(ui), in));
      }

      else {
        ctui_wm_web_br_edit(ui, 0);
        ctui_wm_web_br_go(ui, in);
      }
    }

    else if (keypress->type == CTUI_KEY_ESC) {
      ctui_wm_web_br_edit(ui, 0);
    }

    else {
      ctui_entry_key(&ui->addr, keypress);
    }

    return 1;
  }

  if (ctui_wm_web_br_menu_key(ui, keypress)) {
    return 1;
  }

  /* a text field with the focus takes what's typed (before the app's
   * letters and the console's) */
  if (typing(keypress) && !ctui_wm_inspector_has_keys(&ui->ins) &&
      field_selected(ui)) {
    CTUI_WM_PAGE *focus_page = ctui_wm_web_br_pg(ui);
    focus_page->field =
        cmarkup_control(focus_page->view.doc, focus_page->view.sel);
    ctui_wm_web_br_field_edit(ui, keypress);

    return 1;
  }

  if (keypress->type == CTUI_KEY_CHAR &&
      (keypress->ch == 0x04 ||
       ((keypress->mods & CTUI_MOD_CTRL) &&
        (keypress->ch == 'd' || keypress->ch == 'D')))) {
    ctui_wm_web_br_menu_act(ui, CTUI_WM_WEB_ACT_ADD_BOOKMARK, 0);
    return 1;
  }

  int shape = ctui_wm_inspector_shape(&ui->ins);
  if (ctui_wm_inspector_key(&ui->ins, keypress)) {
    ctui_wm_web_br_console_moved(ui, shape);
    return 1;
  }

  /* the page's listeners before the app's keys */
  if (ctui_wm_page_keydown(ctui_wm_web_br_pg(ui), keypress)) {
    return 1;
  }

  if (keypress->type == CTUI_KEY_CHAR &&
      (keypress->ch == 0x0f ||
       ((keypress->mods & CTUI_MOD_CTRL) &&
        (keypress->ch == 'o' || keypress->ch == 'O')))) {
    ctui_wm_web_br_open_file(ui);
    return 1;
  }

  if ((keypress->type == CTUI_KEY_CHAR && (keypress->mods & CTUI_MOD_CTRL) &&
       (keypress->ch == 'l' || keypress->ch == 'L' || keypress->ch == 0x0c)) ||
      keypress->type == CTUI_KEY_F6 || is_char(keypress, 'g')) {
    ctui_wm_web_br_edit(ui, 1);
    return 1;
  }

  if (is_char(keypress, 'q')) {
    ctui_app_quit();
    return 1;
  }

  if (is_char(keypress, 'p')) {
    ctui_wm_web_br_logins(ui);
    return 1;
  }

  if (is_char(keypress, 'K')) {
    ctui_wm_web_br_site_ask(ui);
    return 1;
  }

  if (is_char(keypress, 'F')) {
    ctui_wm_web_br_filters_toggle(ui);
    return 1;
  }

  if (is_char(keypress, 'S')) {
    ctui_wm_web_br_siteprefs_show(ui);
    return 1;
  }

  if (is_char(keypress, 'U')) {
    ctui_wm_web_br_style_edit(ui);
    return 1;
  }

  if (is_char(keypress, 'u')) {
    ctui_wm_web_br_styles_toggle(ui);
    return 1;
  }

  if (keypress->type == CTUI_KEY_ESC && !ui->wv->page.job && !ui->loading &&
      ctui_wm_appshell_esc_quits(ui->sh)) {
    ctui_app_quit();
    return 1;
  }

  char url[4096];
  CTUI_WM_PAGE *page = ctui_wm_web_br_pg(ui);

  if (is_char(keypress, 'w') || is_char(keypress, 'W')) {
    if (ctui_wm_panes_count(&ui->wv->panes)) {
      ctui_wm_panes_cycle(&ui->wv->panes, keypress->ch == 'W' ? -1 : 1);
    }

    else {
      ctui_wm_iframes_cycle(&ui->wv->iframes, keypress->ch == 'W' ? -1 : 1);
    }

    ctui_wm_web_br_status(ui, 0, "");
    return 1;
  }

  if (is_char(keypress, 'o')) {
    if (page->err[0] && page->outside[0] && !page->job) {
      ctui_wm_web_br_open_outside(ui, page->outside);
    }

    else if (ctui_wm_page_link(page, url, sizeof url) == 0) {
      ctui_wm_web_br_open_outside(ui, url);
    }

    return 1;
  }

  if (is_char(keypress, 'y')) {
    if (ctui_wm_page_link(page, url, sizeof url) == 0) {
      ctui_wm_web_br_copy(ui, url);
    }

    return 1;
  }

  if (is_char(keypress, 'r')) {
    ctui_wm_web_br_reader(ui, page);
    return 1;
  }

  if (is_char(keypress, 'j') || is_char(keypress, 'k')) {
    CTUI_KEYPRESS_EVENT_DATA data = {.type = keypress->ch == 'j' ? CTUI_KEY_DOWN
                                                                 : CTUI_KEY_UP};
    ctui_wm_markup_view_key(&page->view, &data);
    return 1;
  }

  /* a link a page's menu drops from: the menu, not the link */
  if (keypress->type == CTUI_KEY_ENTER && !keypress->mods &&
      ctui_wm_web_br_page_menu(ui, page->view.sel)) {
    return 1;
  }

  /* in frames: back and forward through the frames' history */
  int alt = (keypress->mods & CTUI_MOD_ALT) != 0;
  if (page != &ui->wv->page &&
      ((keypress->type == CTUI_KEY_CHAR && !alt &&
        (keypress->ch == 0x7F || keypress->ch == 0x08)) ||
       (alt && keypress->type == CTUI_KEY_LEFT))) {
    ctui_wm_web_br_did(ui, ctui_wm_web_br_page_back(ui) ? CTUI_WM_PAGE_DONE
                                                        : CTUI_WM_PAGE_START);
    return 1;
  }

  if (page != &ui->wv->page && alt && keypress->type == CTUI_KEY_RIGHT) {
    ctui_wm_web_br_page_forward(ui);
    return 1;
  }

  int what = ctui_wm_page_key(page, keypress);
  /* reload and Esc: the frameset's too */
  if (keypress->type == CTUI_KEY_ESC && what == CTUI_WM_PAGE_NONE) {
    ctui_wm_web_br_stop_all(ui);
  }

  ctui_wm_web_br_did(ui, what);
  return what != CTUI_WM_PAGE_NONE;
}

/* a toolbar button pressed */
static void tb_act(WEB_UI *ui, int button) {
  switch (button) {
  case TB_BACK:
    ctui_wm_web_br_did(ui, ctui_wm_web_br_page_back(ui) ? CTUI_WM_PAGE_DONE
                                                        : CTUI_WM_PAGE_START);
    break;
  case TB_FWD:
    ctui_wm_web_br_page_forward(ui);
    break;
  case TB_RELOAD:
    ctui_wm_page_reload(&ui->wv->page);
    break;
  case TB_HOME:
    ctui_wm_web_br_go_home(ui);
    break;
  case TB_STOP:
    ctui_wm_web_br_stop_all(ui);
    break;
  default:
    break;
  }
}

/* the drawn chrome's toolbar: a button held down and let go over it (as
 * 95's), the field clicked into */
/* the toolbar button under the pointer lit (an enabled one, with the
 * hand), the address bar's I-beam; 1 if the lit one changed */
static int chrome_hover(WEB_UI *ui, const CTUI_MOUSE_EVENT_DATA *mouse) {
  int in = ctui_wm_web_br_chrome(ui->bar_w.w) &&
           ctui_widget_contains(&ui->bar_w, mouse->row, mouse->col);
  int row = mouse->row - ui->bar_w.y - MENU_ROWS;
  int col = mouse->col - ui->bar_w.x;
  int button = in && row >= 0 && row < TB_ROWS && col < TBS * TB_COLS
                   ? col / TB_COLS
                   : -1;
  int lit =
      button >= 0 && ctui_wm_web_br_tb_enabled(ui, button) ? button + 1 : 0;

  if (lit) {
    ctui_pointer_shape("pointer");
  }

  else if (in && row == TB_ROWS && col > LOC_COL &&
           col < ui->bar_w.w - ctui_wm_web_br_throb_cols() - 1) {
    ctui_pointer_shape("text");
  }

  int changed = lit != ui->tb_hover;
  ui->tb_hover = lit;
  return changed;
}

static int chrome_mouse(WEB_UI *ui, const CTUI_MOUSE_EVENT_DATA *mouse) {
  int row = mouse->row - ui->bar_w.y - MENU_ROWS;
  int col = mouse->col - ui->bar_w.x;
  int button =
      row >= 0 && row < TB_ROWS && col < TBS * TB_COLS ? col / TB_COLS : -1;

  if (mouse->action == CTUI_MOUSE_RELEASE && ui->pressed >= 0) {
    int was = ui->pressed;
    ui->pressed = -1;

    if (button == was && ctui_wm_web_br_tb_enabled(ui, button)) {
      tb_act(ui, button);
    }

    return 1;
  }

  if (mouse->action != CTUI_MOUSE_PRESS || mouse->button != 0 ||
      !ctui_widget_contains(&ui->bar_w, mouse->row, mouse->col)) {
    return 0;
  }

  if (button >= 0 && ctui_wm_web_br_tb_enabled(ui, button)) {
    ui->pressed = button;
  }

  else if (row == TB_ROWS && col > LOC_COL &&
           col < ui->bar_w.w - ctui_wm_web_br_throb_cols() - 1) {
    if (!ui->editing) {
      ctui_wm_web_br_edit(ui, 1);
    }

    ctui_entry_click(&ui->addr, col - LOC_COL - 1);
  }

  return 1;
}

/* the page drawn at screen cell (row, col): a frame's (focus: it gets
 * the keys), else the page's own; *w where it's drawn */
static CTUI_WM_PAGE *page_at(WEB_UI *ui, int row, int col, CTUI_WIDGET **w,
                             int focus) {
  return ctui_wm_webview_at(ui->wv, &ui->page_w, row, col, w, focus);
}

int ctui_wm_web_br_on_mouse(CTUI_WIDGET *self, CTUI_EVENT *event) {
  WEB_UI *ui = self->widget_data;
  const CTUI_MOUSE_EVENT_DATA *mouse = event->event_data;

  if (ui->dlg.open) {
    int result = ctui_dialog_mouse(&ui->dlg, mouse);
    if (result == CTUI_DIALOG_CHOSEN || result == CTUI_DIALOG_CANCEL) {
      ctui_wm_web_br_dlg_done(ui, result == CTUI_DIALOG_CHOSEN ? ui->dlg.focus
                                                               : -1);
    }

    return 1;
  }

  if (ctui_wm_web_br_siteprefs_mouse(ui, mouse)) {
    return 1;
  }

  ctui_wm_panes_sync(&ui->wv->panes, &ui->wv->page);
  /* the mouse's own back / forward, anywhere in the window */
  if (mouse->button == CTUI_MOUSE_BUTTON_BACK ||
      mouse->button == CTUI_MOUSE_BUTTON_FORWARD) {
    if (mouse->action == CTUI_MOUSE_PRESS) {
      if (ui->editing) {
        ctui_wm_web_br_edit(ui, 0);
      }

      tb_act(ui, mouse->button == CTUI_MOUSE_BUTTON_BACK ? TB_BACK : TB_FWD);
    }

    return 1;
  }

  if (ctui_wm_web_br_menu_mouse(ui, mouse)) {
    return 1;
  }

  if (ctui_wm_web_br_tabs_mouse(ui, mouse)) {
    return 1;
  }

  if (ctui_wm_appshell_hovering(mouse) && chrome_hover(ui, mouse)) {
    /* the lit button changed: a redraw (the page's link followed too) */
    ctui_wm_webview_hover(ui->wv, &ui->page_w, mouse);
    return 1;
  }

  if (ui->editing == EDIT_INFIELD && mouse->action == CTUI_MOUSE_PRESS) {
    if (ui->infield_cols > 0 && mouse->row == ui->infield_row &&
        mouse->col >= ui->infield_col &&
        mouse->col < ui->infield_col + ui->infield_cols) {
      ctui_entry_click(&ui->infield, mouse->col - ui->infield_col);
      return 1;
    }

    /* a click away: what was typed kept */
    ui->editing = EDIT_NONE;
    ctui_wm_page_field_typed(&ui->wv->page, ui->infield.buf, 1);
  }

  CTUI_WIDGET *page_widget;
  CTUI_WM_PAGE *page = page_at(ui, mouse->row, mouse->col, &page_widget, 0);

  if (ui->wv->hover >= 0 && mouse->action != CTUI_MOUSE_MOTION &&
      ctui_widget_contains(&ui->page_w, mouse->row, mouse->col)) {
    ctui_pointer_shape(
        "pointer"); /* still over the link (a press, a release) */
  }

  if (mouse->action == CTUI_MOUSE_MOTION) {
    if (ctui_wm_webview_hover(ui->wv, &ui->page_w, mouse)) {
      return 1;
    }

    if (mouse->button < 0) {
      return 0; /* only a held one drags (the page's scrollbar) */
    }
  }

  if (ctui_wm_web_br_chrome(ui->bar_w.w) &&
      (ui->pressed >= 0 ||
       ctui_widget_contains(&ui->bar_w, mouse->row, mouse->col))) {
    return chrome_mouse(ui, mouse);
  }

  if (ctui_widget_contains(&ui->bar_w, mouse->row, mouse->col)) {
    if (mouse->action != CTUI_MOUSE_PRESS || mouse->button != 0) {
      return 0;
    }

    int col = mouse->col - ui->bar_w.x;
    if (col < BTNS * BTN_COLS) {
      int button = col / BTN_COLS;
      if (button == BTN_BACK) {
        ctui_wm_web_br_did(ui, ctui_wm_web_br_page_back(ui)
                                   ? CTUI_WM_PAGE_DONE
                                   : CTUI_WM_PAGE_START);
      }

      else if (button == BTN_FWD) {
        ctui_wm_web_br_page_forward(ui);
      }

      else if (ui->wv->page.job || ui->loading) {
        ctui_wm_web_br_stop_all(ui);
      }

      else {
        ctui_wm_page_reload(&ui->wv->page);
      }
    }

    else if (col >= ADDR_COL) {
      if (!ui->editing) {
        ctui_wm_web_br_edit(ui, 1);
      }

      ctui_entry_click(&ui->addr, col - ADDR_COL);
    }

    return 1;
  }

  if (ui->editing && mouse->action == CTUI_MOUSE_PRESS) {
    ctui_wm_web_br_edit(ui, 0);
  }

  int shape = ctui_wm_inspector_shape(&ui->ins);
  if (ctui_wm_inspector_mouse(&ui->ins, &ui->tree_w, mouse)) {
    ctui_wm_web_br_console_moved(ui, shape);
    return 1;
  }

  CTUI_WM_PAGE *had = ctui_wm_web_br_pg(ui);
  if (mouse->action == CTUI_MOUSE_PRESS) {
    /* a click in a frame gives it the keys */
    page = page_at(ui, mouse->row, mouse->col, &page_widget, 1);
  }

  /* a middle click or Ctrl+click on a link: in a new tab, behind */
  if (mouse->action == CTUI_MOUSE_PRESS &&
      (mouse->button == 1 ||
       (mouse->button == 0 && (mouse->mods & CTUI_MOD_CTRL))) &&
      ctui_wm_web_br_link_tab(
          ui, page,
          ctui_wm_markup_view_link_at(&page->view, page_widget, mouse->row,
                                      mouse->col),
          0)) {
    return 1;
  }

  /* a right click: the link's menu there, else the page's */
  if (mouse->action == CTUI_MOUSE_PRESS && mouse->button == 2 &&
      ctui_widget_contains(&ui->page_w, mouse->row, mouse->col)) {
    ctui_wm_web_br_context_menu(
        ui,
        ctui_wm_markup_view_link_at(&page->view, page_widget, mouse->row,
                                    mouse->col),
        mouse->row, mouse->col);
    return 1;
  }

  if (mouse->action == CTUI_MOUSE_PRESS && mouse->button == 0 &&
      ctui_wm_web_br_page_menu(
          ui, ctui_wm_markup_view_link_at(&page->view, page_widget, mouse->row,
                                          mouse->col))) {
    return 1;
  }

  if (mouse->action == CTUI_MOUSE_PRESS && mouse->button == 0 &&
      page == &ui->wv->page) {
    /* the dev console open: the element clicked is the tree's cursor */
    ctui_wm_inspector_pick(
        &ui->ins,
        ctui_wm_page_node_at(page, page_widget, mouse->row, mouse->col));
  }

  int what =
      ctui_wm_webview_mouse(ui->wv, &ui->page_w, &page, page_widget, mouse);
  ctui_wm_web_br_did(ui, what);

  if (mouse->action == CTUI_MOUSE_SCROLL_UP ||
      mouse->action == CTUI_MOUSE_SCROLL_DOWN) {
    /* another link under the pointer, maybe */
    ctui_wm_webview_hover(ui->wv, &ui->page_w, mouse);
  }

  return what != CTUI_WM_PAGE_NONE || ctui_wm_web_br_pg(ui) != had;
}
