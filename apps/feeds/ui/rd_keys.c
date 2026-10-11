/* ctui-feeds' reader: keys and the mouse, for the sidebar, the list and
 * the open item, and the dialogs (add, filter, rename, folder, remove) */
#define _GNU_SOURCE

#include "ui/feeds_internal.h"

#include <stdio.h>
#include <string.h>

static int is_char(const CTUI_KEYPRESS_EVENT_DATA *kp, uint32_t ch) {
  return kp->type == CTUI_KEY_CHAR && kp->ch == ch &&
         !(kp->mods & (CTUI_MOD_CTRL | CTUI_MOD_ALT));
}

/* --- the dialogs --- */

void ctui_wm_feeds_rd_dlg_open(FEEDS_UI *ui, int kind, const char *title,
                               const char *text, const char *fill,
                               const char *ok, const char *placeholder) {
  ui->dlg.kind = kind;
  ui->dlg.box.title = title;
  /* copied: the callers' text is theirs */
  snprintf(ui->dlg.text, sizeof ui->dlg.text, "%s", text ? text : "");
  ui->dlg.box.text = ui->dlg.text;
  ui->dlg.box.entry = NULL;
  if (fill) {
    ui->dlg.entry.style = &ui->sh->style;
    ui->dlg.entry.placeholder = placeholder;
    ctui_entry_set(&ui->dlg.entry, fill);
    ui->dlg.box.entry = &ui->dlg.entry;
  }
  ui->dlg.box.buttons[0] = ok;
  ui->dlg.box.buttons[1] = "Cancel";
  ui->dlg.box.button_count = 2;
  ui->dlg.box.width = 64;
  ui->dlg.box.focus = 0;
  ui->dlg.box.open = 1;
}

static void add_ask(FEEDS_UI *ui) {
  ctui_wm_feeds_rd_dlg_open(
      ui, DLG_ADD, "Add a feed",
      "A feed's URL, or a site's (the feed it names is found), or "
      "@user@host for a Mastodon account.",
      "", "Add", "https://…");
}

static void filter_ask(FEEDS_UI *ui) {
  ctui_wm_feeds_rd_dlg_open(
      ui, DLG_FILTER, "Filter",
      "Items whose title or feed has all of these words (any case). "
      "Empty: all.",
      ui->filter, "Filter", "words");
}

static int side_feed_or_say(FEEDS_UI *ui) {
  int f = ctui_wm_feeds_rd_side_feed(ui);
  if (f < 0) {
    ctui_wm_feeds_rd_status(ui, 0, "pick a feed on the left first");
  }
  return f;
}

static void rename_ask(FEEDS_UI *ui) {
  char text[600];
  int f = side_feed_or_say(ui);
  if (f < 0) {
    return;
  }
  ui->dlg.feed = f;
  snprintf(text, sizeof text, "Its name here (empty: the feed's own, \"%s\").",
           ui->st.feeds[f].title[0] ? ui->st.feeds[f].title
                                    : ui->st.feeds[f].url);
  ctui_wm_feeds_rd_dlg_open(ui, DLG_RENAME, "Rename", text,
                            ui->st.feeds[f].name, "Rename",
                            "the feed's own name");
}

static void folder_ask(FEEDS_UI *ui) {
  char text[600];
  int f = side_feed_or_say(ui);
  if (f < 0) {
    return;
  }
  ui->dlg.feed = f;
  snprintf(text, sizeof text,
           "The folder %s goes into (a new name makes one; empty: none).",
           ctui_wm_feeds_label(&ui->st.feeds[f]));
  ctui_wm_feeds_rd_dlg_open(ui, DLG_FOLDER, "Folder", text,
                            ui->st.feeds[f].folder, "Move", "no folder");
}

void ctui_wm_feeds_rd_ask_remove(FEEDS_UI *ui, int f) {
  char text[600];
  if (f < 0 || f >= ui->st.n) {
    return;
  }
  ui->dlg.feed = f;
  snprintf(text, sizeof text,
           "Unsubscribe from %s? Its items go too, starred ones included.",
           ctui_wm_feeds_label(&ui->st.feeds[f]));
  ctui_wm_feeds_rd_dlg_open(ui, DLG_REMOVE, "Remove", text, NULL, "Remove",
                            NULL);
  ui->dlg.box.focus = 1;
}

static void remove_ask(FEEDS_UI *ui) {
  int f = side_feed_or_say(ui);
  if (f >= 0) {
    ctui_wm_feeds_rd_ask_remove(ui, f);
  }
}

static void dialog_done(FEEDS_UI *ui, int pick) {
  if (pick != 0) {
    return;
  }
  int f = ui->dlg.feed;
  ui->dlg.feed = -1;
  int feed_ok = f >= 0 && f < ui->st.n;
  switch (ui->dlg.kind) {
  case DLG_ADD:
    ctui_wm_feeds_rd_add(ui, ui->dlg.entry_text);
    break;
  case DLG_FILTER:
    snprintf(ui->filter, sizeof ui->filter, "%s", ui->dlg.entry_text);
    ctui_wm_feeds_rd_list_build(ui);
    ctui_table_select(&ui->list, 0);
    break;
  case DLG_RENAME:
    if (feed_ok) {
      ctui_wm_feeds_rd_rename(ui, f, ui->dlg.entry_text);
    }
    break;
  case DLG_FOLDER:
    if (feed_ok) {
      ctui_wm_feeds_rd_move(ui, f, ui->dlg.entry_text);
    }
    break;
  case DLG_REMOVE:
    if (feed_ok) {
      ctui_wm_feeds_rd_remove(ui, f);
    }
    break;
  default:
    ctui_wm_feeds_rd_svc_dialog(ui, ui->dlg.kind, ui->dlg.entry_text);
    break;
  }
}

/* --- the sidebar --- */

static int side_key(FEEDS_UI *ui, const CTUI_KEYPRESS_EVENT_DATA *kp) {
  int page = ui->side.page > 1 ? ui->side.page - 1 : 1;
  switch (kp->type) {
  case CTUI_KEY_UP:
    ctui_wm_feeds_rd_side_select(ui, ui->side.sel - 1);
    return 1;
  case CTUI_KEY_DOWN:
    ctui_wm_feeds_rd_side_select(ui, ui->side.sel + 1);
    return 1;
  case CTUI_KEY_PGUP:
    ctui_wm_feeds_rd_side_select(ui, ui->side.sel - page);
    return 1;
  case CTUI_KEY_PGDN:
    ctui_wm_feeds_rd_side_select(ui, ui->side.sel + page);
    return 1;
  case CTUI_KEY_HOME:
    ctui_wm_feeds_rd_side_select(ui, 0);
    return 1;
  case CTUI_KEY_END:
    ctui_wm_feeds_rd_side_select(ui, ui->side.n - 1);
    return 1;
  case CTUI_KEY_ENTER:
  case CTUI_KEY_RIGHT:
    ctui_wm_feeds_rd_side_activate(ui);
    return 1;
  case CTUI_KEY_LEFT:
  case CTUI_KEY_CHAR:
    if (kp->type == CTUI_KEY_LEFT || is_char(kp, ' ')) {
      /* a feed in a folder: to the folder; a folder: (un)folded */
      if (ui->side.sel >= 0 && ui->side.sel < ui->side.n) {
        const SROW *r = &ui->side.rows[ui->side.sel];
        if (r->kind == SRC_FEED && r->folder[0]) {
          for (int i = ui->side.sel; i >= 0; i--) {
            if (ui->side.rows[i].kind == SRC_FOLDER) {
              ctui_wm_feeds_rd_side_select(ui, i);
              break;
            }
          }
        } else if (r->kind == SRC_FOLDER) {
          ctui_wm_feeds_rd_fold(ui);
        }
      }
      return 1;
    }
    if (is_char(kp, 'j') || is_char(kp, 'k')) {
      ctui_wm_feeds_rd_side_select(ui, ui->side.sel + (kp->ch == 'j' ? 1 : -1));
      return 1;
    }
    int list = ui->side.sel >= 0 && ui->side.sel < ui->side.n &&
                       ui->side.rows[ui->side.sel].kind == SRC_LIST
                   ? ui->side.rows[ui->side.sel].feed
                   : -1;
    if (is_char(kp, 's') &&
        (list >= 0 || (ui->side.sel < ui->side.n &&
                       ui->side.rows[ui->side.sel].kind == SRC_SERVICES))) {
      for (int i = 0; i < ui->st.nlists; i++) {
        if (list < 0 || i == list) {
          ctui_wm_feeds_rd_sync(ui, i);
        }
      }
      return 1;
    }
    if (list >= 0 &&
        (is_char(kp, 'd') || is_char(kp, 'x') ||
         (kp->type == CTUI_KEY_CHAR && kp->ch == 0x7F && !kp->mods))) {
      /* the list's page takes it from there */
      ctui_wm_feeds_rd_side_activate(ui);
      ui->focus = FOCUS_LIST;
      return ctui_wm_feeds_rd_svc_key(
          ui, &(CTUI_KEYPRESS_EVENT_DATA){.type = CTUI_KEY_CHAR, .ch = 'x'});
    }
    if (is_char(kp, 'e')) {
      rename_ask(ui);
      return 1;
    }
    if (is_char(kp, 'f')) {
      folder_ask(ui);
      return 1;
    }
    if (is_char(kp, 'd') ||
        (kp->type == CTUI_KEY_CHAR && kp->ch == 0x7F && !kp->mods)) {
      remove_ask(ui);
      return 1;
    }
    return 0;
  default:
    return 0;
  }
}

/* --- the list --- */

static int list_key(FEEDS_UI *ui, const CTUI_KEYPRESS_EVENT_DATA *kp) {
  if (ui->src_kind == SRC_SERVICES || ui->src_kind == SRC_LIST) {
    return ctui_wm_feeds_rd_svc_key(ui, kp);
  }
  if (kp->type == CTUI_KEY_LEFT || is_char(kp, 'h')) {
    ui->focus = FOCUS_SIDE;
    return 1;
  }
  if (!ui->nrefs) {
    return 0;
  }
  if (is_char(kp, 'm')) {
    ctui_wm_feeds_rd_toggle(ui, ui->list.selected, CTUI_WM_FEEDS_READ);
    return 1;
  }
  if (is_char(kp, 'M')) {
    ctui_wm_feeds_rd_all_read(ui);
    return 1;
  }
  if (is_char(kp, 's')) {
    ctui_wm_feeds_rd_toggle(ui, ui->list.selected, CTUI_WM_FEEDS_STAR);
    return 1;
  }
  if (is_char(kp, 'o')) {
    ctui_wm_feeds_rd_browser(ui, ui->list.selected);
    return 1;
  }
  if (is_char(kp, 'y')) {
    ctui_wm_feeds_rd_copy(ui, ui->list.selected);
    return 1;
  }
  if (is_char(kp, 'P') || is_char(kp, 'D')) {
    ctui_wm_feeds_rd_media_get(ui, ui->list.selected, kp->ch == 'P');
    return 1;
  }
  if (is_char(kp, 'd')) {
    ctui_wm_feeds_rd_media_delete(ui, ui->list.selected);
    return 1;
  }
  if (is_char(kp, 'j') || is_char(kp, 'k')) {
    ctui_table_select(&ui->list, ui->list.selected + (kp->ch == 'j' ? 1 : -1));
    return 1;
  }
  if (kp->type == CTUI_KEY_RIGHT || is_char(kp, 'l')) {
    ctui_wm_feeds_rd_open(ui, ui->list.selected);
    return 1;
  }
  int what = ctui_table_key(&ui->list, kp);
  if (what == CTUI_TABLE_ACTIVATE) {
    ctui_wm_feeds_rd_open(ui, ui->list.selected);
  }
  return what != CTUI_TABLE_NONE;
}

/* --- the open item --- */

static void step(FEEDS_UI *ui, int dir) {
  int row = ui->view_row + dir;
  if (row < 0 || row >= ui->nrefs) {
    ctui_wm_feeds_rd_status(ui, 0, "no %s item", dir > 0 ? "older" : "newer");
    return;
  }
  ctui_wm_feeds_rd_open(ui, row);
}

static int scroll(FEEDS_UI *ui, CTUI_KEYTYPE type) {
  ctui_wm_markup_view_key(&ui->item.view,
                          &(CTUI_KEYPRESS_EVENT_DATA){.type = type});
  return 1;
}

/* the page view's keys: its own (links, history, reload), r reader mode,
 * o / y on its link; leaving it: q, Esc, h, Left, or back past its first
 * page */
static int page_key(FEEDS_UI *ui, const CTUI_KEYPRESS_EVENT_DATA *kp) {
  char url[4096];
  if (kp->type == CTUI_KEY_ESC && ui->wv.page.job) {
    ctui_wm_page_stop(&ui->wv.page);
    if (!ui->wv.page.cur.url) {
      ui->view_page = 0;
    }
    return 1;
  }
  if (kp->type == CTUI_KEY_ESC || is_char(kp, 'q') || is_char(kp, 'h') ||
      (kp->type == CTUI_KEY_LEFT && !(kp->mods & CTUI_MOD_ALT))) {
    ui->view_page = 0;
    return 1;
  }
  if (is_char(kp, 'r')) {
    ctui_wm_page_set_reader(&ui->wv.page, !ui->wv.page.reader);
    ctui_wm_feeds_rd_status(ui, 0,
                            ui->wv.page.reader
                                ? "reader mode: the page's content"
                                : "the whole page");
    return 1;
  }
  if (is_char(kp, 'o')) {
    if (ui->wv.page.err[0] && ui->wv.page.outside[0]) {
      ctui_wm_feeds_rd_outside(ui, ui->wv.page.outside);
    } else if (ctui_wm_page_link(&ui->wv.page, url, sizeof url) == 0) {
      ctui_wm_feeds_rd_outside(ui, url);
    }
    return 1;
  }
  if (is_char(kp, 'y')) {
    ctui_wm_feeds_rd_copy(ui, ui->view_row);
    return 1;
  }
  if (is_char(kp, 'j') || is_char(kp, 'k')) {
    CTUI_KEYPRESS_EVENT_DATA k = {.type = kp->ch == 'j' ? CTUI_KEY_DOWN
                                                        : CTUI_KEY_UP};
    ctui_wm_markup_view_key(&ui->wv.page.view, &k);
    return 1;
  }
  switch (ctui_wm_page_key(&ui->wv.page, kp)) {
  case CTUI_WM_PAGE_START:
    ui->view_page = 0;
    return 1;
  case CTUI_WM_PAGE_OUTSIDE:
    ctui_wm_feeds_rd_link(ui, ui->wv.page.outside);
    return 1;
  case CTUI_WM_PAGE_DONE:
    if (ui->wv.page.job) {
      ctui_wm_feeds_rd_status(ui, 0, "fetching %s…", ui->wv.page.want);
    }
    return 1;
  case CTUI_WM_PAGE_FIELD:
  case CTUI_WM_PAGE_POST:
    /* the page's ticks, choices and <details> work here; typing does in
     * ctui-web */
    ui->wv.page.field = -1;
    ctui_wm_feeds_rd_status(ui, 0, "a form's field: ctui-web fills it in");
    return 1;
  default:
    return 0;
  }
}

static int view_key(FEEDS_UI *ui, const CTUI_KEYPRESS_EVENT_DATA *kp) {
  if (ui->view_page && page_key(ui, kp)) {
    return 1;
  }
  if (kp->type == CTUI_KEY_ESC || kp->type == CTUI_KEY_LEFT ||
      is_char(kp, 'q') || is_char(kp, 'h') ||
      (kp->type == CTUI_KEY_CHAR && (kp->ch == 0x7F || kp->ch == 0x08))) {
    ctui_wm_feeds_rd_close(ui);
    return 1;
  }
  if (kp->type == CTUI_KEY_TAB || kp->type == CTUI_KEY_BACKTAB) {
    if (!ctui_wm_markup_view_select(&ui->item.view,
                                    kp->type == CTUI_KEY_TAB ? 1 : -1)) {
      ctui_wm_feeds_rd_status(ui, 0, "no more links");
    }
    return 1;
  }
  if (kp->type == CTUI_KEY_ENTER) {
    const char *url = ctui_wm_markup_view_link(&ui->item.view);
    if (url) {
      ctui_wm_feeds_rd_follow(ui, url);
    } else {
      ctui_wm_feeds_rd_page(ui);
    }
    return 1;
  }
  if (kp->type != CTUI_KEY_CHAR ||
      (kp->mods & (CTUI_MOD_CTRL | CTUI_MOD_ALT))) {
    return ctui_wm_markup_view_key(&ui->item.view, kp) || 1;
  }
  switch (kp->ch) {
  case 'n':
  case 'J':
    step(ui, 1);
    return 1;
  case 'p':
  case 'K':
    step(ui, -1);
    return 1;
  case 'j':
    return scroll(ui, CTUI_KEY_DOWN);
  case 'k':
    return scroll(ui, CTUI_KEY_UP);
  case 'b':
    return scroll(ui, CTUI_KEY_PGUP);
  case 'm':
    ctui_wm_feeds_rd_toggle(ui, ui->view_row, CTUI_WM_FEEDS_READ);
    return 1;
  case 's':
    ctui_wm_feeds_rd_toggle(ui, ui->view_row, CTUI_WM_FEEDS_STAR);
    return 1;
  case 'o':
    ctui_wm_feeds_rd_browser(ui, ui->view_row);
    return 1;
  case 'y':
    ctui_wm_feeds_rd_copy(ui, ui->view_row);
    return 1;
  case 'P':
  case 'D':
    ctui_wm_feeds_rd_media_get(ui, ui->view_row, kp->ch == 'P');
    return 1;
  case 'd':
    ctui_wm_feeds_rd_media_delete(ui, ui->view_row);
    return 1;
  default:
    return ctui_wm_markup_view_key(&ui->item.view, kp) || 1;
  }
}

int ctui_wm_feeds_rd_on_key(CTUI_WIDGET *self, CTUI_EVENT *ev) {
  FEEDS_UI *ui = self->widget_data;
  const CTUI_KEYPRESS_EVENT_DATA *kp = ev->event_data;
  if (ui->dlg.box.open) {
    int what = ctui_dialog_key(&ui->dlg.box, kp);
    if (what == CTUI_DIALOG_CHOSEN || what == CTUI_DIALOG_CANCEL) {
      dialog_done(ui, what == CTUI_DIALOG_CHOSEN ? ui->dlg.box.focus : -1);
    }
    return 1;
  }
  ui->status[0] = '\0';
  if (kp->type == CTUI_KEY_CHAR && kp->ch == 0x03) {
    ctui_app_quit();
    return 0;
  }
  if (ui->svc.preview) {
    return ctui_wm_feeds_rd_svc_key(ui, kp);
  }
  /* on a page: r is reader mode, F5 reloads the page (R still fetches
   * every feed) */
  if (ui->view && ui->view_page &&
      (is_char(kp, 'r') || kp->type == CTUI_KEY_F5)) {
    return view_key(ui, kp);
  }
  if (kp->type == CTUI_KEY_F5 || is_char(kp, 'R')) {
    ctui_wm_feeds_rd_refresh(ui, 1);
    return 1;
  }
  if (is_char(kp, 'r')) {
    ctui_wm_feeds_rd_refresh(ui, 0);
    return 1;
  }
  if (ui->view) {
    return view_key(ui, kp);
  }
  if (is_char(kp, 'q') ||
      (kp->type == CTUI_KEY_ESC && ctui_wm_appshell_esc_quits(ui->sh))) {
    ctui_app_quit();
    return 0;
  }
  if (kp->type == CTUI_KEY_ESC && ui->filter[0]) {
    ui->filter[0] = '\0';
    ctui_wm_feeds_rd_list_build(ui);
    return 1;
  }
  if (is_char(kp, 'a')) {
    add_ask(ui);
    return 1;
  }
  if (is_char(kp, '/')) {
    filter_ask(ui);
    return 1;
  }
  if (kp->type == CTUI_KEY_TAB || kp->type == CTUI_KEY_BACKTAB) {
    ui->focus = ui->focus == FOCUS_SIDE ? FOCUS_LIST : FOCUS_SIDE;
    return 1;
  }
  return ui->focus == FOCUS_SIDE ? side_key(ui, kp) : list_key(ui, kp);
}

/* the pointer moved, no button held: what's under it lit and its shape
 * said (sources, links a hand); 1 if something lit changed */
static int hover(FEEDS_UI *ui, const CTUI_MOUSE_EVENT_DATA *m) {
  if (ui->dlg.box.open) {
    return ctui_dialog_mouse(&ui->dlg.box, m) != CTUI_DIALOG_NONE;
  }
  int changed = 0;
  if (ctui_widget_contains(&ui->side_w, m->row, m->col) &&
      ui->side.top + m->row - ui->side_w.y < ui->side.n) {
    ctui_pointer_shape("pointer"); /* a source, a folder */
  }
  if (ui->svc.preview || (!ui->view && (ui->src_kind == SRC_SERVICES ||
                                        ui->src_kind == SRC_LIST))) {
    changed |= ctui_table_mouse(&ui->svc.tab, &ui->svc.tab_area, m) ==
               CTUI_TABLE_HOVER;
  } else if (!ui->view && ui->nrefs) {
    changed |= ctui_table_mouse(&ui->list, &ui->main_w, m) == CTUI_TABLE_HOVER;
  } else if (ui->view && ui->mv_area.w > 0) {
    if (ui->view_page) {
      changed |= ctui_wm_webview_hover(&ui->wv, &ui->mv_area, m);
    } else if (ctui_widget_contains(&ui->mv_area, m->row, m->col) &&
               ctui_wm_markup_view_link_at(&ui->item.view, &ui->mv_area, m->row,
                                           m->col) >= 0) {
      ctui_pointer_shape("pointer");
    }
  }
  return changed;
}

int ctui_wm_feeds_rd_on_mouse(CTUI_WIDGET *self, CTUI_EVENT *ev) {
  FEEDS_UI *ui = self->widget_data;
  const CTUI_MOUSE_EVENT_DATA *m = ev->event_data;
  /* the sidebar's splitter (its last column), dragged */
  if (!ui->dlg.box.open &&
      ctui_wm_appshell_split_mouse(&ui->split, m, 0, ui->side_w.w - 1,
                                   ui->side_w.y, ui->side_w.y + ui->side_w.h)) {
    ctui_wm_appshell_relayout(&ui->app);
    return 1;
  }
  if (ctui_wm_appshell_hovering(m) && !ctui_scrollbar_held(m)) {
    return hover(ui, m);
  }
  if (ui->dlg.box.open) {
    int what = ctui_dialog_mouse(&ui->dlg.box, m);
    if (what == CTUI_DIALOG_CHOSEN || what == CTUI_DIALOG_CANCEL) {
      dialog_done(ui, what == CTUI_DIALOG_CHOSEN ? ui->dlg.box.focus : -1);
    }
    return 1;
  }
  if (ctui_scrollbar_held(m) && !ui->side.bar.dragging) { /* a thumb's drag */
    return ui->list.bar.dragging
               ? ctui_table_mouse(&ui->list, &ui->main_w, m) != CTUI_TABLE_NONE
           : ui->view_page && ui->wv.page.view.bar.dragging
               ? ctui_wm_markup_view_mouse(&ui->wv.page.view, &ui->mv_area,
                                           m) != 0
           : ui->item.view.bar.dragging
               ? ctui_wm_markup_view_mouse(&ui->item.view, &ui->mv_area, m) != 0
               : ctui_wm_feeds_rd_svc_mouse(ui, m);
  }
  if (ui->side.bar_col >= 0 &&
      (ui->side.bar.dragging ||
       ctui_widget_contains(&ui->side_w, m->row, m->col))) {
    int to = ctui_scrollbar_mouse(&ui->side.bar, &ui->side_w, 0,
                                  ui->side.bar_col, ui->side.page, ui->side.n,
                                  ui->side.page, ui->side.top, m);
    if (to >= 0) { /* the selection keeps its line of the view */
      int sel = ui->side.sel + to - ui->side.top;
      ui->side.sel = sel < 0 ? 0 : sel >= ui->side.n ? ui->side.n - 1 : sel;
      ui->side.top = to;
      return 1;
    }
  }
  if (ctui_widget_contains(&ui->side_w, m->row, m->col)) {
    if (m->action == CTUI_MOUSE_SCROLL_UP ||
        m->action == CTUI_MOUSE_SCROLL_DOWN) {
      int top = ui->side.top + (m->action == CTUI_MOUSE_SCROLL_UP ? -3 : 3);
      int max = ui->side.n - ui->side.page;
      ui->side.top = top > max ? max : top;
      ui->side.top = ui->side.top < 0 ? 0 : ui->side.top;
      if (ui->side.sel < ui->side.top) {
        ui->side.sel = ui->side.top;
      } else if (ui->side.sel >= ui->side.top + ui->side.page) {
        ui->side.sel = ui->side.top + ui->side.page - 1;
      }
      return 1;
    }
    if (m->action != CTUI_MOUSE_PRESS || m->button != 0) {
      return 0;
    }
    int row = ui->side.top + m->row - ui->side_w.y;
    if (row >= 0 && row < ui->side.n) {
      ctui_wm_feeds_rd_side_select(ui, row);
      if (ui->side.rows[row].kind == SRC_FOLDER && m->col - ui->side_w.x <= 2) {
        ctui_wm_feeds_rd_fold(ui); /* the arrow */
        ui->focus = FOCUS_SIDE;
        return 1;
      }
      ctui_wm_feeds_rd_side_activate(ui);
      ui->focus = FOCUS_SIDE;
    }
    return 1;
  }
  if (!ctui_widget_contains(&ui->main_w, m->row, m->col)) {
    return 0;
  }
  if (ui->svc.preview || (!ui->view && (ui->src_kind == SRC_SERVICES ||
                                        ui->src_kind == SRC_LIST))) {
    ui->focus = FOCUS_LIST;
    return ctui_wm_feeds_rd_svc_mouse(ui, m);
  }
  if (!ui->view) {
    if (!ui->nrefs) {
      return 0;
    }
    ui->focus = FOCUS_LIST;
    int what = ctui_table_mouse(&ui->list, &ui->main_w, m);
    if (what == CTUI_TABLE_ACTIVATE) {
      ctui_wm_feeds_rd_open(ui, ui->list.selected);
    } else if (what == CTUI_TABLE_SORT) {
      ui->list.sort_col = -1;
    }
    return what != CTUI_TABLE_NONE;
  }
  if (ui->mv_area.w > 0 && ctui_widget_contains(&ui->mv_area, m->row, m->col)) {
    if (ui->view_page) {
      /* an iframe's or a frame's page where it's drawn */
      CTUI_WIDGET *pw;
      CTUI_WM_PAGE *p =
          ctui_wm_webview_at(&ui->wv, &ui->mv_area, m->row, m->col, &pw,
                             m->action == CTUI_MOUSE_PRESS);
      int what = ctui_wm_webview_mouse(&ui->wv, &ui->mv_area, &p, pw, m);
      if (what == CTUI_WM_PAGE_OUTSIDE) {
        ctui_wm_feeds_rd_link(ui, p->outside);
      } else if (what == CTUI_WM_PAGE_FIELD || what == CTUI_WM_PAGE_POST) {
        p->field = -1;
        ctui_wm_feeds_rd_status(ui, 0, "a form's field: ctui-web fills it in");
      }
      return what != CTUI_WM_PAGE_NONE;
    }
    int what = ctui_wm_markup_view_mouse(&ui->item.view, &ui->mv_area, m);
    if (what == 2) {
      ctui_wm_feeds_rd_follow(ui, ctui_wm_markup_view_link(&ui->item.view));
    }
    return what != 0;
  }
  return 0;
}
