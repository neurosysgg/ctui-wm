/* ctui-feeds' reader: keys and the mouse, for the sidebar, the list and
 * the open item, and the dialogs (add, filter, rename, folder, remove) */
#define _GNU_SOURCE

#include "ui/feeds_internal.h"

#include <stdio.h>
#include <string.h>

static char g_entry_text[1024];
static CTUI_ENTRY g_entry = {.buf = g_entry_text, .cap = sizeof g_entry_text};
static int g_dlg_feed = -1; /* the feed a rename/folder/remove is about */
static char g_dlg_text[1200];

static int is_char(const CTUI_KEYPRESS_EVENT_DATA *kp, uint32_t ch) {
  return kp->type == CTUI_KEY_CHAR && kp->ch == ch &&
         !(kp->mods & (CTUI_MOD_CTRL | CTUI_MOD_ALT));
}

/* --- the dialogs --- */

void ctui_wm_feeds_rd_dlg_open(int kind, const char *title, const char *text,
                               const char *fill, const char *ok,
                               const char *placeholder) {
  g_dlg_kind = kind;
  g_dlg.title = title;
  g_dlg.text = text;
  g_dlg.entry = NULL;
  if (fill) {
    g_entry.style = &g_sh.style;
    g_entry.placeholder = placeholder;
    ctui_entry_set(&g_entry, fill);
    g_dlg.entry = &g_entry;
  }
  g_dlg.buttons[0] = ok;
  g_dlg.buttons[1] = "Cancel";
  g_dlg.button_count = 2;
  g_dlg.width = 64;
  g_dlg.focus = 0;
  g_dlg.open = 1;
}

static void add_ask(void) {
  ctui_wm_feeds_rd_dlg_open(
      DLG_ADD, "Add a feed",
      "A feed's URL, or a site's (the feed it names is found), or "
      "@user@host for a Mastodon account.",
      "", "Add", "https://…");
}

static void filter_ask(void) {
  ctui_wm_feeds_rd_dlg_open(
      DLG_FILTER, "Filter",
      "Items whose title or feed has all of these words (any case). "
      "Empty: all.",
      g_filter, "Filter", "words");
}

static int side_feed_or_say(void) {
  int f = ctui_wm_feeds_rd_side_feed();
  if (f < 0) {
    ctui_wm_feeds_rd_status(0, "pick a feed on the left first");
  }
  return f;
}

static void rename_ask(void) {
  int f = side_feed_or_say();
  if (f < 0) {
    return;
  }
  g_dlg_feed = f;
  snprintf(g_dlg_text, sizeof g_dlg_text,
           "Its name here (empty: the feed's own, \"%s\").",
           g_st.feeds[f].title[0] ? g_st.feeds[f].title : g_st.feeds[f].url);
  ctui_wm_feeds_rd_dlg_open(DLG_RENAME, "Rename", g_dlg_text,
                            g_st.feeds[f].name, "Rename",
                            "the feed's own name");
}

static void folder_ask(void) {
  int f = side_feed_or_say();
  if (f < 0) {
    return;
  }
  g_dlg_feed = f;
  snprintf(g_dlg_text, sizeof g_dlg_text,
           "The folder %s goes into (a new name makes one; empty: none).",
           ctui_wm_feeds_label(&g_st.feeds[f]));
  ctui_wm_feeds_rd_dlg_open(DLG_FOLDER, "Folder", g_dlg_text,
                            g_st.feeds[f].folder, "Move", "no folder");
}

void ctui_wm_feeds_rd_ask_remove(int f) {
  if (f < 0 || f >= g_st.n) {
    return;
  }
  g_dlg_feed = f;
  snprintf(g_dlg_text, sizeof g_dlg_text,
           "Unsubscribe from %s? Its items go too, starred ones included.",
           ctui_wm_feeds_label(&g_st.feeds[f]));
  ctui_wm_feeds_rd_dlg_open(DLG_REMOVE, "Remove", g_dlg_text, NULL, "Remove",
                            NULL);
  g_dlg.focus = 1;
}

static void remove_ask(void) {
  int f = side_feed_or_say();
  if (f >= 0) {
    ctui_wm_feeds_rd_ask_remove(f);
  }
}

static void dialog_done(int pick) {
  if (pick != 0) {
    return;
  }
  int f = g_dlg_feed;
  g_dlg_feed = -1;
  int feed_ok = f >= 0 && f < g_st.n;
  switch (g_dlg_kind) {
  case DLG_ADD:
    ctui_wm_feeds_rd_add(g_entry_text);
    break;
  case DLG_FILTER:
    snprintf(g_filter, sizeof g_filter, "%s", g_entry_text);
    ctui_wm_feeds_rd_list_build();
    ctui_table_select(&g_list, 0);
    break;
  case DLG_RENAME:
    if (feed_ok) {
      ctui_wm_feeds_rd_rename(f, g_entry_text);
    }
    break;
  case DLG_FOLDER:
    if (feed_ok) {
      ctui_wm_feeds_rd_move(f, g_entry_text);
    }
    break;
  case DLG_REMOVE:
    if (feed_ok) {
      ctui_wm_feeds_rd_remove(f);
    }
    break;
  default:
    ctui_wm_feeds_rd_svc_dialog(g_dlg_kind, g_entry_text);
    break;
  }
}

/* --- the sidebar --- */

static int side_key(const CTUI_KEYPRESS_EVENT_DATA *kp) {
  int page = g_side_page > 1 ? g_side_page - 1 : 1;
  switch (kp->type) {
  case CTUI_KEY_UP:
    ctui_wm_feeds_rd_side_select(g_side_sel - 1);
    return 1;
  case CTUI_KEY_DOWN:
    ctui_wm_feeds_rd_side_select(g_side_sel + 1);
    return 1;
  case CTUI_KEY_PGUP:
    ctui_wm_feeds_rd_side_select(g_side_sel - page);
    return 1;
  case CTUI_KEY_PGDN:
    ctui_wm_feeds_rd_side_select(g_side_sel + page);
    return 1;
  case CTUI_KEY_HOME:
    ctui_wm_feeds_rd_side_select(0);
    return 1;
  case CTUI_KEY_END:
    ctui_wm_feeds_rd_side_select(g_nside - 1);
    return 1;
  case CTUI_KEY_ENTER:
  case CTUI_KEY_RIGHT:
    ctui_wm_feeds_rd_side_activate();
    return 1;
  case CTUI_KEY_LEFT:
  case CTUI_KEY_CHAR:
    if (kp->type == CTUI_KEY_LEFT || is_char(kp, ' ')) {
      /* a feed in a folder: to the folder; a folder: (un)folded */
      if (g_side_sel >= 0 && g_side_sel < g_nside) {
        const SROW *r = &g_side[g_side_sel];
        if (r->kind == SRC_FEED && r->folder[0]) {
          for (int i = g_side_sel; i >= 0; i--) {
            if (g_side[i].kind == SRC_FOLDER) {
              ctui_wm_feeds_rd_side_select(i);
              break;
            }
          }
        } else if (r->kind == SRC_FOLDER) {
          ctui_wm_feeds_rd_fold();
        }
      }
      return 1;
    }
    if (is_char(kp, 'j') || is_char(kp, 'k')) {
      ctui_wm_feeds_rd_side_select(g_side_sel + (kp->ch == 'j' ? 1 : -1));
      return 1;
    }
    int list = g_side_sel >= 0 && g_side_sel < g_nside &&
                       g_side[g_side_sel].kind == SRC_LIST
                   ? g_side[g_side_sel].feed
                   : -1;
    if (is_char(kp, 's') &&
        (list >= 0 ||
         (g_side_sel < g_nside && g_side[g_side_sel].kind == SRC_SERVICES))) {
      for (int i = 0; i < g_st.nlists; i++) {
        if (list < 0 || i == list) {
          ctui_wm_feeds_rd_sync(i);
        }
      }
      return 1;
    }
    if (list >= 0 &&
        (is_char(kp, 'd') || is_char(kp, 'x') ||
         (kp->type == CTUI_KEY_CHAR && kp->ch == 0x7F && !kp->mods))) {
      /* the list's page takes it from there */
      ctui_wm_feeds_rd_side_activate();
      g_focus = FOCUS_LIST;
      return ctui_wm_feeds_rd_svc_key(
          &(CTUI_KEYPRESS_EVENT_DATA){.type = CTUI_KEY_CHAR, .ch = 'x'});
    }
    if (is_char(kp, 'e')) {
      rename_ask();
      return 1;
    }
    if (is_char(kp, 'f')) {
      folder_ask();
      return 1;
    }
    if (is_char(kp, 'd') ||
        (kp->type == CTUI_KEY_CHAR && kp->ch == 0x7F && !kp->mods)) {
      remove_ask();
      return 1;
    }
    return 0;
  default:
    return 0;
  }
}

/* --- the list --- */

static int list_key(const CTUI_KEYPRESS_EVENT_DATA *kp) {
  if (g_src_kind == SRC_SERVICES || g_src_kind == SRC_LIST) {
    return ctui_wm_feeds_rd_svc_key(kp);
  }
  if (kp->type == CTUI_KEY_LEFT || is_char(kp, 'h')) {
    g_focus = FOCUS_SIDE;
    return 1;
  }
  if (!g_nrefs) {
    return 0;
  }
  if (is_char(kp, 'm')) {
    ctui_wm_feeds_rd_toggle(g_list.selected, CTUI_WM_FEEDS_READ);
    return 1;
  }
  if (is_char(kp, 'M')) {
    ctui_wm_feeds_rd_all_read();
    return 1;
  }
  if (is_char(kp, 's')) {
    ctui_wm_feeds_rd_toggle(g_list.selected, CTUI_WM_FEEDS_STAR);
    return 1;
  }
  if (is_char(kp, 'o')) {
    ctui_wm_feeds_rd_browser(g_list.selected);
    return 1;
  }
  if (is_char(kp, 'y')) {
    ctui_wm_feeds_rd_copy(g_list.selected);
    return 1;
  }
  if (is_char(kp, 'P') || is_char(kp, 'D')) {
    ctui_wm_feeds_rd_media_get(g_list.selected, kp->ch == 'P');
    return 1;
  }
  if (is_char(kp, 'd')) {
    ctui_wm_feeds_rd_media_delete(g_list.selected);
    return 1;
  }
  if (is_char(kp, 'j') || is_char(kp, 'k')) {
    ctui_table_select(&g_list, g_list.selected + (kp->ch == 'j' ? 1 : -1));
    return 1;
  }
  if (kp->type == CTUI_KEY_RIGHT || is_char(kp, 'l')) {
    ctui_wm_feeds_rd_open(g_list.selected);
    return 1;
  }
  int what = ctui_table_key(&g_list, kp);
  if (what == CTUI_TABLE_ACTIVATE) {
    ctui_wm_feeds_rd_open(g_list.selected);
  }
  return what != CTUI_TABLE_NONE;
}

/* --- the open item --- */

static void step(int dir) {
  int row = g_view_row + dir;
  if (row < 0 || row >= g_nrefs) {
    ctui_wm_feeds_rd_status(0, "no %s item", dir > 0 ? "older" : "newer");
    return;
  }
  ctui_wm_feeds_rd_open(row);
}

static int scroll(CTUI_KEYTYPE type) {
  ctui_wm_markup_view_key(&g_item.view,
                          &(CTUI_KEYPRESS_EVENT_DATA){.type = type});
  return 1;
}

/* the page view's keys: its own (links, history, reload), r reader mode,
 * o / y on its link; leaving it: q, Esc, h, Left, or back past its first
 * page */
static int page_key(const CTUI_KEYPRESS_EVENT_DATA *kp) {
  char url[4096];
  if (kp->type == CTUI_KEY_ESC && g_wv.page.job) {
    ctui_wm_page_stop(&g_wv.page);
    if (!g_wv.page.cur.url) {
      g_view_page = 0;
    }
    return 1;
  }
  if (kp->type == CTUI_KEY_ESC || is_char(kp, 'q') || is_char(kp, 'h') ||
      (kp->type == CTUI_KEY_LEFT && !(kp->mods & CTUI_MOD_ALT))) {
    g_view_page = 0;
    return 1;
  }
  if (is_char(kp, 'r')) {
    ctui_wm_page_set_reader(&g_wv.page, !g_wv.page.reader);
    ctui_wm_feeds_rd_status(0, g_wv.page.reader
                                   ? "reader mode: the page's content"
                                   : "the whole page");
    return 1;
  }
  if (is_char(kp, 'o')) {
    if (g_wv.page.err[0] && g_wv.page.outside[0]) {
      ctui_wm_feeds_rd_outside(g_wv.page.outside);
    } else if (ctui_wm_page_link(&g_wv.page, url, sizeof url) == 0) {
      ctui_wm_feeds_rd_outside(url);
    }
    return 1;
  }
  if (is_char(kp, 'y')) {
    ctui_wm_feeds_rd_copy(g_view_row);
    return 1;
  }
  if (is_char(kp, 'j') || is_char(kp, 'k')) {
    CTUI_KEYPRESS_EVENT_DATA k = {.type = kp->ch == 'j' ? CTUI_KEY_DOWN
                                                        : CTUI_KEY_UP};
    ctui_wm_markup_view_key(&g_wv.page.view, &k);
    return 1;
  }
  switch (ctui_wm_page_key(&g_wv.page, kp)) {
  case CTUI_WM_PAGE_START:
    g_view_page = 0;
    return 1;
  case CTUI_WM_PAGE_OUTSIDE:
    ctui_wm_feeds_rd_link(g_wv.page.outside);
    return 1;
  case CTUI_WM_PAGE_DONE:
    if (g_wv.page.job) {
      ctui_wm_feeds_rd_status(0, "fetching %s…", g_wv.page.want);
    }
    return 1;
  case CTUI_WM_PAGE_FIELD:
  case CTUI_WM_PAGE_POST:
    /* the page's ticks, choices and <details> work here; typing does in
     * ctui-web */
    g_wv.page.field = -1;
    ctui_wm_feeds_rd_status(0, "a form's field: ctui-web fills it in");
    return 1;
  default:
    return 0;
  }
}

static int view_key(const CTUI_KEYPRESS_EVENT_DATA *kp) {
  if (g_view_page && page_key(kp)) {
    return 1;
  }
  if (kp->type == CTUI_KEY_ESC || kp->type == CTUI_KEY_LEFT ||
      is_char(kp, 'q') || is_char(kp, 'h') ||
      (kp->type == CTUI_KEY_CHAR && (kp->ch == 0x7F || kp->ch == 0x08))) {
    ctui_wm_feeds_rd_close();
    return 1;
  }
  if (kp->type == CTUI_KEY_TAB || kp->type == CTUI_KEY_BACKTAB) {
    if (!ctui_wm_markup_view_select(&g_item.view,
                                    kp->type == CTUI_KEY_TAB ? 1 : -1)) {
      ctui_wm_feeds_rd_status(0, "no more links");
    }
    return 1;
  }
  if (kp->type == CTUI_KEY_ENTER) {
    const char *url = ctui_wm_markup_view_link(&g_item.view);
    if (url) {
      ctui_wm_feeds_rd_follow(url);
    } else {
      ctui_wm_feeds_rd_page();
    }
    return 1;
  }
  if (kp->type != CTUI_KEY_CHAR ||
      (kp->mods & (CTUI_MOD_CTRL | CTUI_MOD_ALT))) {
    return ctui_wm_markup_view_key(&g_item.view, kp) || 1;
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
    return scroll(CTUI_KEY_DOWN);
  case 'k':
    return scroll(CTUI_KEY_UP);
  case 'b':
    return scroll(CTUI_KEY_PGUP);
  case 'm':
    ctui_wm_feeds_rd_toggle(g_view_row, CTUI_WM_FEEDS_READ);
    return 1;
  case 's':
    ctui_wm_feeds_rd_toggle(g_view_row, CTUI_WM_FEEDS_STAR);
    return 1;
  case 'o':
    ctui_wm_feeds_rd_browser(g_view_row);
    return 1;
  case 'y':
    ctui_wm_feeds_rd_copy(g_view_row);
    return 1;
  case 'P':
  case 'D':
    ctui_wm_feeds_rd_media_get(g_view_row, kp->ch == 'P');
    return 1;
  case 'd':
    ctui_wm_feeds_rd_media_delete(g_view_row);
    return 1;
  default:
    return ctui_wm_markup_view_key(&g_item.view, kp) || 1;
  }
}

int ctui_wm_feeds_rd_on_key(CTUI_WIDGET *self, CTUI_EVENT *ev) {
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
  if (kp->type == CTUI_KEY_CHAR && kp->ch == 0x03) {
    ctui_app_quit();
    return 0;
  }
  if (g_preview) {
    return ctui_wm_feeds_rd_svc_key(kp);
  }
  /* on a page: r is reader mode, F5 reloads the page (R still fetches
   * every feed) */
  if (g_view && g_view_page && (is_char(kp, 'r') || kp->type == CTUI_KEY_F5)) {
    return view_key(kp);
  }
  if (kp->type == CTUI_KEY_F5 || is_char(kp, 'R')) {
    ctui_wm_feeds_rd_refresh(1);
    return 1;
  }
  if (is_char(kp, 'r')) {
    ctui_wm_feeds_rd_refresh(0);
    return 1;
  }
  if (g_view) {
    return view_key(kp);
  }
  if (is_char(kp, 'q') ||
      (kp->type == CTUI_KEY_ESC && ctui_wm_appshell_esc_quits(&g_sh))) {
    ctui_app_quit();
    return 0;
  }
  if (kp->type == CTUI_KEY_ESC && g_filter[0]) {
    g_filter[0] = '\0';
    ctui_wm_feeds_rd_list_build();
    return 1;
  }
  if (is_char(kp, 'a')) {
    add_ask();
    return 1;
  }
  if (is_char(kp, '/')) {
    filter_ask();
    return 1;
  }
  if (kp->type == CTUI_KEY_TAB || kp->type == CTUI_KEY_BACKTAB) {
    g_focus = g_focus == FOCUS_SIDE ? FOCUS_LIST : FOCUS_SIDE;
    return 1;
  }
  return g_focus == FOCUS_SIDE ? side_key(kp) : list_key(kp);
}

int ctui_wm_feeds_rd_on_mouse(CTUI_WIDGET *self, CTUI_EVENT *ev) {
  (void)self;
  const CTUI_MOUSE_EVENT_DATA *m = ev->event_data;
  if (g_dlg.open) {
    int what = ctui_dialog_mouse(&g_dlg, m);
    if (what == CTUI_DIALOG_CHOSEN || what == CTUI_DIALOG_CANCEL) {
      dialog_done(what == CTUI_DIALOG_CHOSEN ? g_dlg.focus : -1);
    }
    return 1;
  }
  if (ctui_scrollbar_held(m)) { /* a thumb's drag, wherever it went */
    return g_list.bar.dragging
               ? ctui_table_mouse(&g_list, &g_main_w, m) != CTUI_TABLE_NONE
           : g_view_page && g_wv.page.view.bar.dragging
               ? ctui_wm_markup_view_mouse(&g_wv.page.view, &g_mv_area, m) != 0
           : g_item.view.bar.dragging
               ? ctui_wm_markup_view_mouse(&g_item.view, &g_mv_area, m) != 0
               : ctui_wm_feeds_rd_svc_mouse(m);
  }
  if (ctui_widget_contains(&g_side_w, m->row, m->col)) {
    if (m->action == CTUI_MOUSE_SCROLL_UP ||
        m->action == CTUI_MOUSE_SCROLL_DOWN) {
      int top = g_side_top + (m->action == CTUI_MOUSE_SCROLL_UP ? -3 : 3);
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
      ctui_wm_feeds_rd_side_select(row);
      if (g_side[row].kind == SRC_FOLDER && m->col - g_side_w.x <= 2) {
        ctui_wm_feeds_rd_fold(); /* the arrow */
        g_focus = FOCUS_SIDE;
        return 1;
      }
      ctui_wm_feeds_rd_side_activate();
      g_focus = FOCUS_SIDE;
    }
    return 1;
  }
  if (!ctui_widget_contains(&g_main_w, m->row, m->col)) {
    return 0;
  }
  if (g_preview ||
      (!g_view && (g_src_kind == SRC_SERVICES || g_src_kind == SRC_LIST))) {
    g_focus = FOCUS_LIST;
    return ctui_wm_feeds_rd_svc_mouse(m);
  }
  if (!g_view) {
    if (!g_nrefs) {
      return 0;
    }
    g_focus = FOCUS_LIST;
    int what = ctui_table_mouse(&g_list, &g_main_w, m);
    if (what == CTUI_TABLE_ACTIVATE) {
      ctui_wm_feeds_rd_open(g_list.selected);
    } else if (what == CTUI_TABLE_SORT) {
      g_list.sort_col = -1;
    }
    return what != CTUI_TABLE_NONE;
  }
  if (g_mv_area.w > 0 && ctui_widget_contains(&g_mv_area, m->row, m->col)) {
    if (g_view_page) {
      /* an iframe's or a frame's page where it's drawn */
      CTUI_WIDGET *pw;
      CTUI_WM_PAGE *p = ctui_wm_webview_at(&g_wv, &g_mv_area, m->row, m->col,
                                           &pw, m->action == CTUI_MOUSE_PRESS);
      int what = ctui_wm_webview_mouse(&g_wv, &g_mv_area, &p, pw, m);
      if (what == CTUI_WM_PAGE_OUTSIDE) {
        ctui_wm_feeds_rd_link(p->outside);
      } else if (what == CTUI_WM_PAGE_FIELD || what == CTUI_WM_PAGE_POST) {
        p->field = -1;
        ctui_wm_feeds_rd_status(0, "a form's field: ctui-web fills it in");
      }
      return what != CTUI_WM_PAGE_NONE;
    }
    int what = ctui_wm_markup_view_mouse(&g_item.view, &g_mv_area, m);
    if (what == 2) {
      ctui_wm_feeds_rd_follow(ctui_wm_markup_view_link(&g_item.view));
    }
    return what != 0;
  }
  return 0;
}
