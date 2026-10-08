/* ctui-web's page view: the menu bar (n6) and its drop-downs, Bookmarks'
 * folders cascaded beside them, a link's own menu; what an item does
 * (browser_internal.h) */
#define _GNU_SOURCE

#include "browser_internal.h"

#include <string.h>
#include <time.h>

/* --- the menus (n6) --- */

/* what the menus are made from, now (the strings the page's) */
static CTUI_WM_WEB_STATE menu_state(void) {
  static const char *pages[1 + 2 * 64];
  int n = 0;
  for (int i = g_wv->page.nback > 64 ? g_wv->page.nback - 64 : 0;
       i < g_wv->page.nback; i++) {
    const CTUI_WM_PAGE_STOP *s = &g_wv->page.back[i];
    pages[n++] = s->title[0] ? s->title : s->url;
  }
  int here = n;
  if (g_wv->page.cur.url) {
    pages[n++] = g_wv->page.title[0] ? g_wv->page.title : g_wv->page.cur.url;
  }
  for (int i = g_wv->page.nfwd - 1, k = 0; i >= 0 && k < 64; i--, k++) {
    const CTUI_WM_PAGE_STOP *s = &g_wv->page.fwd[i];
    pages[n++] = s->title[0] ? s->title : s->url;
  }
  static const char *tabs[CTUI_WM_WEB_TABS];
  for (int i = 0; i < g_ntabs; i++) {
    tabs[i] = ctui_wm_web_br_tab_label(i);
  }
  return (CTUI_WM_WEB_STATE){.back = g_wv->page.nback,
                             .fwd = g_wv->page.nfwd,
                             .loading = g_wv->page.job != 0 || g_loading,
                             .shown = g_wv->page.cur.url != NULL,
                             .reader = ctui_wm_web_br_pg()->reader,
                             .source = ctui_wm_web_br_pg()->source,
                             .tree = ctui_wm_inspector_shape() & 1,
                             .logins = ctui_wm_web_br_logins_count(),
                             .trusted = ctui_wm_web_br_filters_off(),
                             .styles = ctui_wm_userstyles_on(),
                             .pages = pages,
                             .npages = g_wv->page.cur.url ? n : 0,
                             .here = here,
                             .bookmarks = g_bookmarks.b,
                             .nbookmarks = g_bookmarks.n,
                             .tabs = tabs,
                             .ntabs = g_ntabs,
                             .tab = ctui_wm_web_br_tab_index()};
}

/* label at (row, col) of self in cell, its '&' letter underlined: its
 * columns */
static int menu_label(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp, int row,
                      int col, const char *label, const CTUI_CELL *cell) {
  char text[256];
  int letter;
  ctui_wm_web_menus_label(label, text, sizeof text, &letter);
  int c = 0;
  for (size_t i = 0; text[i];) {
    int cw;
    size_t k = ctui_utf8_cluster(text + i, strlen(text + i), NULL, &cw);
    if (k == 0) {
      break;
    }
    CTUI_CELL t = *cell;
    if (c == letter) {
      t.attr |= CTUI_ATTR_UNDERLINE;
    }
    ctui_widget_puts_cell(self, comp, row, col + c, text + i, k, &t);
    c += cw;
    i += k;
  }
  return c;
}

/* the menu bar's titles, the open one highlighted */
void ctui_wm_web_br_menu_bar_draw(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  CTUI_CELL face = ctui_wm_pagelook_cell(g_text, g_face, 0);
  CTUI_CELL hi = ctui_wm_pagelook_cell(g_accent_text, g_accent, 0);
  for (int m = 0; m < CTUI_WM_WEB_MENUS; m++) {
    int col = ctui_wm_web_menu_col(m), w = ctui_wm_web_menu_width(m);
    const CTUI_CELL *c = m == g_menus.open ? &hi : &face;
    ctui_wm_web_br_fill(self, comp, 0, col, w, c);
    menu_label(self, comp, 0, col + 1, ctui_wm_web_menu_title(m), c);
  }
}

/* a page's own menu open: the link it drops from, the cell under it */
static int g_pm_link = -1, g_pm_row, g_pm_col;
static int g_pm_logins; /* the page's menu is the saved logins' */

/* the drop-down (level 0) or a submenu's widget */
static CTUI_WIDGET *menu_w(int level) {
  return level > 0 ? &g_sub_w[level - 1] : &g_menu_w;
}

void ctui_wm_web_br_menu_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  int level = *(const int *)self->widget_data, n, *sel;
  const CTUI_WM_WEB_ITEM *items =
      ctui_wm_web_menus_level(&g_menus, level, &n, &sel);
  if (!items) {
    self->x = self->y = self->w = self->h = 0;
    return;
  }
  /* in the text tier: under the bar's row, box drawing round it */
  int text = !ctui_wm_web_br_chrome(comp->cols);
  int w = ctui_wm_web_menus_cols(items, n);
  int page = g_menus.open == CTUI_WM_WEB_MENU_PAGE;
  int h = n + (text ? 2 : 0);
  w = w > comp->cols ? comp->cols : w;
  int x, y;
  if (level > 0) {
    /* beside its item, on the side there's room on (95's) */
    const CTUI_WIDGET *up = menu_w(level - 1);
    x = up->x + up->w + w <= comp->cols ? up->x + up->w : up->x - w;
    y = up->y + g_menus.sub[level - 1].row;
    int top = text ? 1 : MENU_ROWS;
    y = y + h > comp->rows - 1 ? comp->rows - 1 - h : y;
    y = y < top ? top : y;
  } else {
    x = page ? g_pm_col : ctui_wm_web_menu_col(g_menus.open);
    y = page ? g_pm_row : text ? 1 : MENU_ROWS;
    if (page && y + h > comp->rows - 1 && g_pm_row - 1 - h >= MENU_ROWS) {
      y = g_pm_row - 1 - h; /* no room under the link: above it */
    }
  }
  x = x + w > comp->cols ? comp->cols - w : x;
  x = x < 0 ? 0 : x;
  h = y + h > comp->rows - 1 ? comp->rows - 1 - y : h;
  self->x = x;
  self->y = y;
  self->w = w;
  self->h = h > 0 ? h : 0;
}

/* the text tier's cells: the style's, the cursor's reversed */
static void text_cells(CTUI_CELL *face, CTUI_CELL *hi, CTUI_CELL *dim) {
  const CTUI_STYLE *st = &g_sh->style;
  *face = g_look ? ctui_wm_pagelook_cell(g_text, g_face, 0)
                 : (CTUI_CELL){.fg = st->fg, .bg = st->bg};
  *hi = g_look ? ctui_wm_pagelook_cell(g_accent_text, g_accent, 0)
               : (CTUI_CELL){.fg = st->sel_fg, .bg = st->sel_bg};
  *dim = g_look ? ctui_wm_pagelook_cell(g_dim, g_face, 0)
                : (CTUI_CELL){.fg = st->dim_fg, .bg = st->bg};
}

/* the text tier's menu bar, over the address row while a menu is open */
void ctui_wm_web_br_menu_bar_text(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  CTUI_CELL face, hi, dim;
  text_cells(&face, &hi, &dim);
  ctui_wm_web_br_fill(self, comp, 0, 0, self->w, &face);
  for (int m = 0; m < CTUI_WM_WEB_MENUS; m++) {
    int col = ctui_wm_web_menu_col(m), w = ctui_wm_web_menu_width(m);
    const CTUI_CELL *c = m == g_menus.open ? &hi : &face;
    ctui_wm_web_br_fill(self, comp, 0, col, w, c);
    menu_label(self, comp, 0, col + 1, ctui_wm_web_menu_title(m), c);
  }
}

/* the text tier's drop-down: box drawing round its items */
static void menu_render_text(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp,
                             const CTUI_WM_WEB_ITEM *items, int n, int cur) {
  CTUI_CELL face, hi, dim;
  text_cells(&face, &hi, &dim);
  int w = self->w;
  for (int r = 0; r < self->h; r++) {
    ctui_wm_web_br_fill(self, comp, r, 0, w, &face);
    int last = r == self->h - 1;
    const char *l = r == 0 ? "┌" : last ? "└" : "│";
    const char *rr = r == 0 ? "┐" : last ? "┘" : "│";
    ctui_widget_puts_cell(self, comp, r, 0, l, strlen(l), &dim);
    ctui_widget_puts_cell(self, comp, r, w - 1, rr, strlen(rr), &dim);
    if (r == 0 || last) {
      for (int k = 1; k < w - 1; k++) {
        ctui_widget_puts_cell(self, comp, r, k, "─", strlen("─"), &dim);
      }
      continue;
    }
    if (r - 1 >= n) {
      continue;
    }
    const CTUI_WM_WEB_ITEM *it = &items[r - 1];
    int sel = r - 1 == cur;
    int off = (it->flags & CTUI_WM_WEB_ITEM_OFF) != 0;
    const CTUI_CELL *c = sel ? &hi : off ? &dim : &face;
    if (it->flags & CTUI_WM_WEB_ITEM_SEP) {
      ctui_widget_puts_cell(self, comp, r, 0, "├", strlen("├"), &dim);
      ctui_widget_puts_cell(self, comp, r, w - 1, "┤", strlen("┤"), &dim);
      for (int k = 1; k < w - 1; k++) {
        ctui_widget_puts_cell(self, comp, r, k, "─", strlen("─"), &dim);
      }
      continue;
    }
    if (sel) {
      ctui_wm_web_br_fill(self, comp, r, 1, w - 2, &hi);
    }
    if (it->flags & CTUI_WM_WEB_ITEM_CHECKED) {
      const char *mark = it->act == CTUI_WM_WEB_ACT_HISTORY ? "•" : "✓";
      ctui_widget_puts_cell(self, comp, r, 1, mark, strlen(mark), c);
    }
    menu_label(self, comp, r, 3, it->label, c);
    int kw = ctui_utf8_width(it->keys);
    if (kw && w - 2 - kw > 4) {
      ctui_widget_puts_cell(self, comp, r, w - 2 - kw, it->keys,
                            strlen(it->keys), c);
    }
  }
}

/* the open menu's drop-down: a raised box (95's) under its items, the
 * cursor's in the accent */
void ctui_wm_web_br_menu_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  int level = *(const int *)self->widget_data, n = 0, *cur = NULL;
  const CTUI_WM_WEB_ITEM *items =
      ctui_wm_web_menus_level(&g_menus, level, &n, &cur);
  CTUI_DRAWN_UNDER *under = &g_menu_under[level];
  if (items && !ctui_wm_web_br_chrome(comp->cols) && self->w >= 4 &&
      self->h >= 3) {
    if (under->nput) {
      ctui_drawn_under_clear(under);
    }
    menu_render_text(self, comp, items, n, *cur);
    return;
  }
  ctui_drawn_under_begin(under);
  if (!items || self->w < 4 || self->h < 1) {
    ctui_drawn_under_end(under);
    return;
  }
  CTUI_CELL face = ctui_wm_pagelook_cell(g_text, g_face, 0);
  CTUI_CELL hi = ctui_wm_pagelook_cell(g_accent_text, g_accent, 0);
  CTUI_CELL dim = ctui_wm_pagelook_cell(g_dim, g_face, 0);
  for (int r = 0; r < self->h && r < n; r++) {
    const CTUI_WM_WEB_ITEM *it = &items[r];
    int sel = r == *cur;
    int off = (it->flags & CTUI_WM_WEB_ITEM_OFF) != 0;
    const CTUI_CELL *c = sel ? &hi : off ? &dim : &face;
    ctui_wm_web_br_fill(self, comp, r, 0, self->w, &face);
    if (sel) {
      ctui_wm_web_br_fill(self, comp, r, 1, self->w - 2, &hi);
    }
    if (it->flags & CTUI_WM_WEB_ITEM_SEP) {
      for (int k = 1; k < self->w - 1; k++) {
        ctui_widget_puts_cell(self, comp, r, k, "\xe2\x94\x80", 3, &dim);
      }
    } else {
      if (it->flags & CTUI_WM_WEB_ITEM_CHECKED) {
        const char *mark = it->act == CTUI_WM_WEB_ACT_HISTORY ? "\xe2\x80\xa2"
                                                              : "\xe2\x9c\x93";
        ctui_widget_puts_cell(self, comp, r, 1, mark, strlen(mark), c);
      }
      menu_label(self, comp, r, 3, it->label, c);
      int kw = ctui_utf8_width(it->keys);
      if (kw && self->w - 2 - kw > 4) {
        ctui_widget_puts_cell(self, comp, r, self->w - 2 - kw, it->keys,
                              strlen(it->keys), c);
      }
    }
    CTUI_LOOK_CONTROL box = {
        .kind = CTUI_LOOK_CTL_BOX,
        .span = self->w,
        .box = CTUI_LOOK_BOX_OUTSET,
        .sides = 0xf,
        .place = (uint8_t)((r == 0 ? CTUI_LOOK_BOX_TOP : 0) |
                           (r == self->h - 1 ? CTUI_LOOK_BOX_BOTTOM : 0) |
                           CTUI_LOOK_BOX_FLUSH | CTUI_LOOK_BOX_FLUSH_X |
                           CTUI_LOOK_BOX_THICK),
        .under = CTUI_LOOK_CTL_TINT | g_face,
        .fill = CTUI_LOOK_CTL_TINT | g_face};
    if (ctui_drawn_under_z(under, self, r, 0, &box, self->w, 1,
                           CTUI_DRAWN_UNDER_Z + 8 + level)) {
      /* its edges show where the cells are bare: all but the cursor's */
      ctui_wm_web_br_bare(
          self, comp, r, 0, sel ? 1 : self->w,
          off || (it->flags & CTUI_WM_WEB_ITEM_SEP) ? g_dim : g_text, -1, -1);
      if (sel) {
        ctui_wm_web_br_bare(self, comp, r, self->w - 1, 1, g_text, -1, -1);
      }
    }
  }
  ctui_drawn_under_end(under);
}

/* the drop-down laid out again (opened, closed, another menu) */
static void menus_changed(void) {
  ctui_widget_init(&g_menu_w, g_app.comp);
  for (int k = 0; k < CTUI_WM_WEB_SUBMENUS; k++) {
    ctui_widget_init(&g_sub_w[k], g_app.comp);
  }
}

/* link's menu (a page's CSS-only one) dropped down under it, where the
 * chrome is drawn: 1 if it has one */
int ctui_wm_web_br_page_menu(int link) {
  CTUI_WM_PAGE *p = ctui_wm_web_br_pg();
  const CTUI_WM_MARKUP_MENU *mn =
      p->view.doc ? ctui_wm_markup_menu_of(p->view.doc, link) : NULL;
  int row, col;
  if (!mn || ctui_wm_markup_view_link_cell(&p->view, link, &row, &col)) {
    return 0;
  }
  const char *labels[CTUI_WM_MARKUP_MENU_ITEMS] = {0};
  for (int i = 0; i < mn->nitems; i++) {
    labels[i] = mn->items[i].label;
  }
  p->view.sel = link;
  g_pm_link = link;
  g_pm_logins = 0;
  g_pm_row = ctui_wm_web_br_pg_w()->y + row + 1;
  g_pm_col = ctui_wm_web_br_pg_w()->x + col;
  ctui_wm_web_menus_open_page(&g_menus, labels, mn->nitems);
  menus_changed();
  return 1;
}

int ctui_wm_web_br_logins_menu(int link, const char *const *labels, int n) {
  CTUI_WM_PAGE *p = ctui_wm_web_br_pg();
  int row = 0, col = 0;
  if (link >= 0 && ctui_wm_markup_view_link_cell(&p->view, link, &row, &col)) {
    row = col = 0;
  }
  if (link >= 0) {
    p->view.sel = link;
  }
  g_pm_link = link;
  g_pm_logins = 1;
  g_pm_row = ctui_wm_web_br_pg_w()->y + row + 1;
  g_pm_col = ctui_wm_web_br_pg_w()->x + col;
  ctui_wm_web_menus_open_page(&g_menus, labels, n);
  menus_changed();
  return g_menus.open >= 0;
}

/* what a menu's item does */
void ctui_wm_web_br_menu_act(int act, int arg) {
  char url[4096];
  switch (act) {
  case CTUI_WM_WEB_ACT_OPEN:
    ctui_wm_web_br_edit(1);
    break;
  case CTUI_WM_WEB_ACT_OPEN_FILE:
    ctui_wm_web_br_open_file();
    break;
  case CTUI_WM_WEB_ACT_OUTSIDE:
    if (ctui_wm_page_link(ctui_wm_web_br_pg(), url, sizeof url) == 0) {
      ctui_wm_web_br_open_outside(url);
    }
    break;
  case CTUI_WM_WEB_ACT_QUIT:
    ctui_app_quit();
    break;
  case CTUI_WM_WEB_ACT_LOGINS:
    ctui_wm_web_br_logins();
    break;
  case CTUI_WM_WEB_ACT_COOKIES:
    ctui_wm_web_br_site_ask();
    break;
  case CTUI_WM_WEB_ACT_TRUST:
    ctui_wm_web_br_filters_toggle();
    break;
  case CTUI_WM_WEB_ACT_SITES:
    ctui_wm_web_br_siteprefs_show();
    break;
  case CTUI_WM_WEB_ACT_EDIT_STYLE:
    ctui_wm_web_br_style_edit();
    break;
  case CTUI_WM_WEB_ACT_STYLES:
    ctui_wm_web_br_styles_toggle();
    break;
  case CTUI_WM_WEB_ACT_COPY:
    if (ctui_wm_page_link(ctui_wm_web_br_pg(), url, sizeof url) == 0) {
      ctui_wm_web_br_copy(url);
    }
    break;
  case CTUI_WM_WEB_ACT_RELOAD:
    ctui_wm_page_reload(&g_wv->page);
    break;
  case CTUI_WM_WEB_ACT_STOP:
    ctui_wm_web_br_stop_all();
    break;
  case CTUI_WM_WEB_ACT_READER:
    ctui_wm_web_br_reader(ctui_wm_web_br_pg());
    break;
  case CTUI_WM_WEB_ACT_SOURCE:
    ctui_wm_page_set_source(ctui_wm_web_br_pg(), !ctui_wm_web_br_pg()->source);
    ctui_wm_web_br_status(
        0, ctui_wm_web_br_pg()->source ? "the document's source" : "");
    break;
  case CTUI_WM_WEB_ACT_TREE: {
    CTUI_KEYPRESS_EVENT_DATA t = {.type = CTUI_KEY_CHAR, .ch = 't'};
    ctui_wm_inspector_key(&t);
    ctui_widget_init(&g_page_w, g_app.comp);
    ctui_widget_init(&g_tree_w, g_app.comp);
    break;
  }
  case CTUI_WM_WEB_ACT_BACK:
    ctui_wm_web_br_did(ctui_wm_web_br_page_back() ? CTUI_WM_PAGE_DONE
                                                  : CTUI_WM_PAGE_START);
    break;
  case CTUI_WM_WEB_ACT_FORWARD:
    ctui_wm_web_br_page_forward();
    break;
  case CTUI_WM_WEB_ACT_HOME:
    ctui_wm_web_br_go_home();
    break;
  case CTUI_WM_WEB_ACT_HISTORY:
    ctui_wm_page_go(&g_wv->page, arg);
    break;
  case CTUI_WM_WEB_ACT_ADD_BOOKMARK:
    if (g_wv->page.cur.url) {
      int rc = ctui_wm_bookmarks_add(&g_bookmarks, g_wv->page.cur.url,
                                     g_wv->page.title);
      ctui_wm_web_br_status(rc < 0,
                            rc > 0    ? "bookmarked: %s"
                            : rc == 0 ? "already bookmarked: %s"
                                      : "couldn't save the bookmarks (%s)",
                            rc < 0 ? g_bookmarks.path : g_wv->page.title);
    }
    break;
  case CTUI_WM_WEB_ACT_BOOKMARK:
    if (arg >= 0 && arg < g_bookmarks.n && g_bookmarks.b[arg].url) {
      ctui_wm_web_br_go(g_bookmarks.b[arg].url);
    }
    break;
  case CTUI_WM_WEB_ACT_NEW_TAB:
    ctui_wm_web_br_tab_open("", 1, "");
    ctui_wm_web_br_edit(1);
    break;
  case CTUI_WM_WEB_ACT_CLOSE_TAB:
    ctui_wm_web_br_tab_close(ctui_wm_web_br_tab_index());
    break;
  case CTUI_WM_WEB_ACT_NEXT_TAB:
    ctui_wm_web_br_tab_show((ctui_wm_web_br_tab_index() + arg + g_ntabs) %
                            g_ntabs);
    break;
  case CTUI_WM_WEB_ACT_TAB:
    ctui_wm_web_br_tab_show(arg);
    break;
  case CTUI_WM_WEB_ACT_KEYS:
    ctui_wm_page_open(&g_wv->page, "about:keys");
    break;
  case CTUI_WM_WEB_ACT_ABOUT:
    ctui_wm_page_open(&g_wv->page, "about:ctui-web");
    break;
  case CTUI_WM_WEB_ACT_PAGE_ITEM: {
    if (g_pm_logins) {
      g_pm_logins = 0;
      ctui_wm_web_br_logins_pick(arg);
      break;
    }
    CTUI_WM_PAGE *p = ctui_wm_web_br_pg();
    const CTUI_WM_MARKUP_MENU *mn =
        p->view.doc ? ctui_wm_markup_menu_of(p->view.doc, g_pm_link) : NULL;
    if (mn && ctui_wm_markup_control(p->view.doc, g_pm_link) >= 0) {
      /* a select's option */
      ctui_wm_web_br_did(ctui_wm_page_pick(p, g_pm_link, arg));
    } else if (mn && arg >= 0 && arg < mn->nitems && mn->items[arg].href) {
      ctui_wm_web_br_did(ctui_wm_page_follow_url(p, mn->items[arg].href));
    }
    break;
  }
  default:
    break;
  }
}

/* a key for the menus (where the chrome is drawn): 1 if theirs */
int ctui_wm_web_br_menu_key(const CTUI_KEYPRESS_EVENT_DATA *kp) {
  CTUI_WM_WEB_STATE st = menu_state();
  int was = g_menus.open, nsub = g_menus.nsub, act, arg;
  int rc = ctui_wm_web_menus_key(&g_menus, kp, &st, &act, &arg);
  if (g_menus.open != was || g_menus.nsub != nsub || rc == 2) {
    menus_changed();
  }
  if (rc == 2) {
    ctui_wm_web_br_menu_act(act, arg);
  }
  return rc != 0;
}

/* the mouse over the menu bar or the drop-down: 1 if theirs. A title
 * pressed opens its menu (again: closes it), the pointer over another
 * title while one is open opens that one, over an item puts the cursor
 * there; an item is chosen when let go over it (95's), a press anywhere
 * else closes the menu. */
int ctui_wm_web_br_menu_mouse(const CTUI_MOUSE_EVENT_DATA *m) {
  /* in the text tier the bar is there only while a menu is open, and the
   * drop-down has a row of box drawing above its items */
  int text = !ctui_wm_web_br_chrome(g_bar_w.w);
  int on_bar =
      m->row == g_bar_w.y && m->col >= g_bar_w.x &&
      (!text || (g_menus.open >= 0 && g_menus.open != CTUI_WM_WEB_MENU_PAGE));
  int ctui_wm_web_br_title =
      on_bar ? ctui_wm_web_menu_at(m->col - g_bar_w.x) : -1;
  /* the deepest menu under the pointer (a submenu over the drop-down) */
  int lv = -1;
  for (int k = g_menus.open >= 0 ? g_menus.nsub : -1; k >= 0 && lv < 0; k--) {
    lv = ctui_widget_contains(menu_w(k), m->row, m->col) ? k : -1;
  }
  int in_drop = lv >= 0, n = 0, *sel = NULL;
  CTUI_WM_WEB_ITEM *items =
      in_drop ? ctui_wm_web_menus_level(&g_menus, lv, &n, &sel) : NULL;
  int item =
      items ? ctui_wm_web_menus_item_at(items, n, m->row - menu_w(lv)->y - text)
            : -1;
  int can = item >= 0 && !(items[item].flags & CTUI_WM_WEB_ITEM_OFF);
  CTUI_WM_WEB_STATE st;
  if (m->action == CTUI_MOUSE_MOTION) {
    if (g_menus.open < 0) {
      return 0;
    }
    if (ctui_wm_web_br_title >= 0 && ctui_wm_web_br_title != g_menus.open) {
      st = menu_state();
      ctui_wm_web_menus_open(&g_menus, ctui_wm_web_br_title, &st);
      menus_changed();
    } else if (can) {
      *sel = item;
      /* over a folder: its submenu beside it; over anything else in this
       * menu: the deeper ones close */
      int open_here = g_menus.nsub > lv && g_menus.sub[lv].row == item;
      if (items[item].act == CTUI_WM_WEB_ACT_FOLDER && !open_here) {
        st = menu_state();
        ctui_wm_web_menus_sub(&g_menus, lv, item, items[item].arg, &st);
        menus_changed();
      } else if (items[item].act != CTUI_WM_WEB_ACT_FOLDER &&
                 g_menus.nsub > lv) {
        ctui_wm_web_menus_sub_close(&g_menus, lv);
        menus_changed();
      }
    }
    return 1;
  }
  if (m->button != 0 && m->action != CTUI_MOUSE_RELEASE) {
    return g_menus.open >= 0 && (in_drop || on_bar);
  }
  if (m->action == CTUI_MOUSE_PRESS) {
    if (ctui_wm_web_br_title >= 0) {
      if (ctui_wm_web_br_title == g_menus.open) {
        ctui_wm_web_menus_close(&g_menus);
      } else {
        st = menu_state();
        ctui_wm_web_menus_open(&g_menus, ctui_wm_web_br_title, &st);
      }
      menus_changed();
      return 1;
    }
    if (g_menus.open >= 0 && !in_drop) {
      ctui_wm_web_menus_close(&g_menus);
      menus_changed();
      return 1; /* the press only closes it */
    }
    return in_drop;
  }
  if (m->action == CTUI_MOUSE_RELEASE && can) {
    if (items[item].act == CTUI_WM_WEB_ACT_FOLDER) {
      /* let go over a folder: its submenu (open already, or now) */
      if (!(g_menus.nsub > lv && g_menus.sub[lv].row == item)) {
        st = menu_state();
        ctui_wm_web_menus_sub(&g_menus, lv, item, items[item].arg, &st);
        menus_changed();
      }
      return 1;
    }
    int act = items[item].act, arg = items[item].arg;
    ctui_wm_web_menus_close(&g_menus);
    menus_changed();
    ctui_wm_web_br_menu_act(act, arg);
    return 1;
  }
  return in_drop;
}
