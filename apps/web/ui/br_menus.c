/* ctui-web's page view: the menu bar (n6) and its drop-downs, Bookmarks'
 * folders cascaded beside them, a link's own menu; what an item does
 * (browser_internal.h) */
#define _GNU_SOURCE

#include "browser_internal.h"

#include <string.h>
#include <strings.h>
#include <time.h>

/* --- the menus (n6) --- */

/* what the menus are made from, now (the strings the page's) */
static CTUI_WM_WEB_STATE menu_state(WEB_UI *ui) {
  const char **pages = ui->menu_pages;
  int n = 0;
  for (int i = ui->wv->page.nback > 64 ? ui->wv->page.nback - 64 : 0;
       i < ui->wv->page.nback; i++) {
    const CTUI_WM_PAGE_STOP *s = &ui->wv->page.back[i];
    pages[n++] = s->title[0] ? s->title : s->url;
  }
  int here = n;
  if (ui->wv->page.cur.url) {
    pages[n++] =
        ui->wv->page.title[0] ? ui->wv->page.title : ui->wv->page.cur.url;
  }
  for (int i = ui->wv->page.nfwd - 1, k = 0; i >= 0 && k < 64; i--, k++) {
    const CTUI_WM_PAGE_STOP *s = &ui->wv->page.fwd[i];
    pages[n++] = s->title[0] ? s->title : s->url;
  }
  const char **tabs = ui->menu_tabs;
  for (int i = 0; i < ui->ntabs; i++) {
    tabs[i] = ctui_wm_web_br_tab_label(ui, i);
  }
  return (CTUI_WM_WEB_STATE){.back = ui->wv->page.nback,
                             .fwd = ui->wv->page.nfwd,
                             .loading = ui->wv->page.job != 0 || ui->loading,
                             .shown = ui->wv->page.cur.url != NULL,
                             .reader = ctui_wm_web_br_pg(ui)->reader,
                             .source = ctui_wm_web_br_pg(ui)->source,
                             .tree = ctui_wm_inspector_shape(&ui->ins) & 1,
                             .logins = ctui_wm_web_br_logins_count(ui),
                             .trusted = ctui_wm_web_br_filters_off(ui),
                             .styles = ctui_wm_userstyles_on(&ui->styles),
                             .pages = pages,
                             .npages = ui->wv->page.cur.url ? n : 0,
                             .here = here,
                             .bookmarks = ui->bookmarks.b,
                             .nbookmarks = ui->bookmarks.n,
                             .tabs = tabs,
                             .ntabs = ui->ntabs,
                             .tab = ctui_wm_web_br_tab_index(ui)};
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
void ctui_wm_web_br_menu_bar_draw(WEB_UI *ui, CTUI_WIDGET *self,
                                  CTUI_COMPOSITOR *comp) {
  CTUI_CELL face = ctui_wm_pagelook_cell(ui->text, ui->face, 0);
  CTUI_CELL hi = ctui_wm_pagelook_cell(ui->accent_text, ui->accent, 0);
  for (int m = 0; m < CTUI_WM_WEB_MENUS; m++) {
    int col = ctui_wm_web_menu_col(m), w = ctui_wm_web_menu_width(m);
    const CTUI_CELL *c = m == ui->menus.open ? &hi : &face;
    ctui_wm_web_br_fill(self, comp, 0, col, w, c);
    menu_label(self, comp, 0, col + 1, ctui_wm_web_menu_title(m), c);
  }
}

/* a page's own menu open: the link it drops from, the cell under it */

/* the drop-down (level 0) or a submenu's widget */
static CTUI_WIDGET *menu_w(WEB_UI *ui, int level) {
  return level > 0 ? &ui->sub_w[level - 1] : &ui->menu_w;
}

void ctui_wm_web_br_menu_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  WEB_UI *ui =
      WEB_UI_OF((int *)self->widget_data - *(int *)self->widget_data, levels);
  int level = *(const int *)self->widget_data, n, *sel;
  const CTUI_WM_WEB_ITEM *items =
      ctui_wm_web_menus_level(&ui->menus, level, &n, &sel);
  if (!items) {
    self->x = self->y = self->w = self->h = 0;
    return;
  }
  /* in the text tier: under the bar's row, box drawing round it */
  int text = !ctui_wm_web_br_chrome(comp->cols);
  int w = ctui_wm_web_menus_cols(items, n);
  int page = ui->menus.open == CTUI_WM_WEB_MENU_PAGE;
  int h = n + (text ? 2 : 0);
  w = w > comp->cols ? comp->cols : w;
  int x, y;
  if (level > 0) {
    /* beside its item, on the side there's room on (95's) */
    const CTUI_WIDGET *up = menu_w(ui, level - 1);
    x = up->x + up->w + w <= comp->cols ? up->x + up->w : up->x - w;
    y = up->y + ui->menus.sub[level - 1].row;
    y = y + h > comp->rows - 1 ? comp->rows - 1 - h : y;
    y = y < MENU_ROWS ? MENU_ROWS : y;
  } else {
    x = page ? ui->pm_col : ctui_wm_web_menu_col(ui->menus.open);
    y = page ? ui->pm_row : MENU_ROWS;
    if (page && y + h > comp->rows - 1) {
      /* no room under the link: above it, else as high as it fits */
      y = ui->pm_row - 1 - h >= MENU_ROWS ? ui->pm_row - 1 - h
                                          : comp->rows - 1 - h;
      y = y < MENU_ROWS ? MENU_ROWS : y;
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
static void text_cells(WEB_UI *ui, CTUI_CELL *face, CTUI_CELL *hi,
                       CTUI_CELL *dim) {
  const CTUI_STYLE *st = &ui->sh->style;
  *face = ui->look ? ctui_wm_pagelook_cell(ui->text, ui->face, 0)
                   : (CTUI_CELL){.fg = st->fg, .bg = st->bg};
  *hi = ui->look ? ctui_wm_pagelook_cell(ui->accent_text, ui->accent, 0)
                 : (CTUI_CELL){.fg = st->sel_fg, .bg = st->sel_bg};
  *dim = ui->look ? ctui_wm_pagelook_cell(ui->dim, ui->face, 0)
                  : (CTUI_CELL){.fg = st->dim_fg, .bg = st->bg};
}

/* the text tier's menu bar, over the address row while a menu is open */
void ctui_wm_web_br_menu_bar_text(WEB_UI *ui, CTUI_WIDGET *self,
                                  CTUI_COMPOSITOR *comp) {
  CTUI_CELL face, hi, dim;
  text_cells(ui, &face, &hi, &dim);
  ctui_wm_web_br_fill(self, comp, 0, 0, self->w, &face);
  for (int m = 0; m < CTUI_WM_WEB_MENUS; m++) {
    int col = ctui_wm_web_menu_col(m), w = ctui_wm_web_menu_width(m);
    const CTUI_CELL *c = m == ui->menus.open ? &hi : &face;
    ctui_wm_web_br_fill(self, comp, 0, col, w, c);
    menu_label(self, comp, 0, col + 1, ctui_wm_web_menu_title(m), c);
  }
}

/* the text tier's drop-down: box drawing round its items */
static void menu_render_text(WEB_UI *ui, CTUI_WIDGET *self,
                             CTUI_COMPOSITOR *comp,
                             const CTUI_WM_WEB_ITEM *items, int n, int cur) {
  CTUI_CELL face, hi, dim;
  text_cells(ui, &face, &hi, &dim);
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
  WEB_UI *ui =
      WEB_UI_OF((int *)self->widget_data - *(int *)self->widget_data, levels);
  int level = *(const int *)self->widget_data, n = 0, *cur = NULL;
  const CTUI_WM_WEB_ITEM *items =
      ctui_wm_web_menus_level(&ui->menus, level, &n, &cur);
  CTUI_DRAWN_UNDER *under = &ui->menu_under[level];
  if (items && !ctui_wm_web_br_chrome(comp->cols) && self->w >= 4 &&
      self->h >= 3) {
    if (under->nput) {
      ctui_drawn_under_clear(under);
    }
    menu_render_text(ui, self, comp, items, n, *cur);
    return;
  }
  ctui_drawn_under_begin(under);
  if (!items || self->w < 4 || self->h < 1) {
    ctui_drawn_under_end(under);
    return;
  }
  CTUI_CELL face = ctui_wm_pagelook_cell(ui->text, ui->face, 0);
  CTUI_CELL hi = ctui_wm_pagelook_cell(ui->accent_text, ui->accent, 0);
  CTUI_CELL dim = ctui_wm_pagelook_cell(ui->dim, ui->face, 0);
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
        .under = CTUI_LOOK_CTL_TINT | ui->face,
        .fill = CTUI_LOOK_CTL_TINT | ui->face};
    if (ctui_drawn_under_z(under, self, r, 0, &box, self->w, 1,
                           CTUI_DRAWN_UNDER_Z + 8 + level)) {
      /* its edges show where the cells are bare: all but the cursor's */
      ctui_wm_web_br_bare(ui, self, comp, r, 0, sel ? 1 : self->w,
                          off || (it->flags & CTUI_WM_WEB_ITEM_SEP) ? ui->dim
                                                                    : ui->text,
                          -1, -1);
      if (sel) {
        ctui_wm_web_br_bare(ui, self, comp, r, self->w - 1, 1, ui->text, -1,
                            -1);
      }
    }
  }
  ctui_drawn_under_end(under);
}

/* the drop-down laid out again (opened, closed, another menu) */
static void menus_changed(WEB_UI *ui) {
  ctui_widget_init(&ui->menu_w, ui->app.comp);
  for (int k = 0; k < CTUI_WM_WEB_SUBMENUS; k++) {
    ctui_widget_init(&ui->sub_w[k], ui->app.comp);
  }
}

/* link's menu (a page's CSS-only one) dropped down under it, where the
 * chrome is drawn: 1 if it has one */
int ctui_wm_web_br_page_menu(WEB_UI *ui, int link) {
  CTUI_WM_PAGE *p = ctui_wm_web_br_pg(ui);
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
  ui->pm_link = link;
  ui->pm_logins = 0;
  ui->pm_row = ctui_wm_web_br_pg_w(ui)->y + row + 1;
  ui->pm_col = ctui_wm_web_br_pg_w(ui)->x + col;
  ctui_wm_web_menus_open_page(&ui->menus, labels, mn->nitems);
  menus_changed(ui);
  return 1;
}

int ctui_wm_web_br_logins_menu(WEB_UI *ui, int link, const char *const *labels,
                               int n) {
  CTUI_WM_PAGE *p = ctui_wm_web_br_pg(ui);
  int row = 0, col = 0;
  if (link >= 0 && ctui_wm_markup_view_link_cell(&p->view, link, &row, &col)) {
    row = col = 0;
  }
  if (link >= 0) {
    p->view.sel = link;
  }
  ui->pm_link = link;
  ui->pm_logins = 1;
  ui->pm_row = ctui_wm_web_br_pg_w(ui)->y + row + 1;
  ui->pm_col = ctui_wm_web_br_pg_w(ui)->x + col;
  ctui_wm_web_menus_open_page(&ui->menus, labels, n);
  menus_changed(ui);
  return ui->menus.open >= 0;
}

void ctui_wm_web_br_context_menu(WEB_UI *ui, int link, int row, int col) {
  CTUI_WM_PAGE *p = ctui_wm_web_br_pg(ui);
  const char *u =
      link >= 0 ? ctui_wm_markup_view_link_url(&p->view, link) : NULL;
  /* a link that goes somewhere: not a form control, "#", javascript: */
  int is_link = u && *u && u[0] != '#' && strncasecmp(u, "javascript:", 11) &&
                ctui_wm_markup_control(p->view.doc, link) < 0;
  if (is_link) {
    p->view.sel = link;
  }
  CTUI_WM_WEB_STATE st = menu_state(ui);
  ui->pm_link = -1;
  ui->pm_logins = 0;
  ui->pm_row = row + 1;
  ui->pm_col = col;
  ctui_wm_web_menus_open_context(&ui->menus, is_link, &st);
  menus_changed(ui);
}

/* what a menu's item does */
void ctui_wm_web_br_menu_act(WEB_UI *ui, int act, int arg) {
  char url[4096];
  switch (act) {
  case CTUI_WM_WEB_ACT_OPEN:
    ctui_wm_web_br_edit(ui, 1);
    break;
  case CTUI_WM_WEB_ACT_OPEN_FILE:
    ctui_wm_web_br_open_file(ui);
    break;
  case CTUI_WM_WEB_ACT_OUTSIDE:
    if (ctui_wm_page_link(ctui_wm_web_br_pg(ui), url, sizeof url) == 0) {
      ctui_wm_web_br_open_outside(ui, url);
    }
    break;
  case CTUI_WM_WEB_ACT_QUIT:
    ctui_app_quit();
    break;
  case CTUI_WM_WEB_ACT_LOGINS:
    ctui_wm_web_br_logins(ui);
    break;
  case CTUI_WM_WEB_ACT_COOKIES:
    ctui_wm_web_br_site_ask(ui);
    break;
  case CTUI_WM_WEB_ACT_TRUST:
    ctui_wm_web_br_filters_toggle(ui);
    break;
  case CTUI_WM_WEB_ACT_SITES:
    ctui_wm_web_br_siteprefs_show(ui);
    break;
  case CTUI_WM_WEB_ACT_EDIT_STYLE:
    ctui_wm_web_br_style_edit(ui);
    break;
  case CTUI_WM_WEB_ACT_STYLES:
    ctui_wm_web_br_styles_toggle(ui);
    break;
  case CTUI_WM_WEB_ACT_COPY:
    if (ctui_wm_page_link(ctui_wm_web_br_pg(ui), url, sizeof url) == 0) {
      ctui_wm_web_br_copy(ui, url);
    }
    break;
  case CTUI_WM_WEB_ACT_RELOAD:
    ctui_wm_page_reload(&ui->wv->page);
    break;
  case CTUI_WM_WEB_ACT_STOP:
    ctui_wm_web_br_stop_all(ui);
    break;
  case CTUI_WM_WEB_ACT_READER:
    ctui_wm_web_br_reader(ui, ctui_wm_web_br_pg(ui));
    break;
  case CTUI_WM_WEB_ACT_SOURCE:
    ctui_wm_page_set_source(ctui_wm_web_br_pg(ui),
                            !ctui_wm_web_br_pg(ui)->source);
    ctui_wm_web_br_status(
        ui, 0, ctui_wm_web_br_pg(ui)->source ? "the document's source" : "");
    break;
  case CTUI_WM_WEB_ACT_TREE: {
    CTUI_KEYPRESS_EVENT_DATA t = {.type = CTUI_KEY_CHAR, .ch = 't'};
    ctui_wm_inspector_key(&ui->ins, &t);
    ctui_widget_init(&ui->page_w, ui->app.comp);
    ctui_widget_init(&ui->tree_w, ui->app.comp);
    break;
  }
  case CTUI_WM_WEB_ACT_BACK:
    ctui_wm_web_br_did(ui, ctui_wm_web_br_page_back(ui) ? CTUI_WM_PAGE_DONE
                                                        : CTUI_WM_PAGE_START);
    break;
  case CTUI_WM_WEB_ACT_FORWARD:
    ctui_wm_web_br_page_forward(ui);
    break;
  case CTUI_WM_WEB_ACT_HOME:
    ctui_wm_web_br_go_home(ui);
    break;
  case CTUI_WM_WEB_ACT_HISTORY:
    ctui_wm_page_go(&ui->wv->page, arg);
    break;
  case CTUI_WM_WEB_ACT_ADD_BOOKMARK:
    if (ui->wv->page.cur.url) {
      int rc = ctui_wm_bookmarks_add(&ui->bookmarks, ui->wv->page.cur.url,
                                     ui->wv->page.title);
      ctui_wm_web_br_status(ui, rc < 0,
                            rc > 0    ? "bookmarked: %s"
                            : rc == 0 ? "already bookmarked: %s"
                                      : "couldn't save the bookmarks (%s)",
                            rc < 0 ? ui->bookmarks.path : ui->wv->page.title);
    }
    break;
  case CTUI_WM_WEB_ACT_BOOKMARK:
    if (arg >= 0 && arg < ui->bookmarks.n && ui->bookmarks.b[arg].url) {
      ctui_wm_web_br_go(ui, ui->bookmarks.b[arg].url);
    }
    break;
  case CTUI_WM_WEB_ACT_NEW_TAB:
    ctui_wm_web_br_tab_open(ui, "", 1, "");
    ctui_wm_web_br_edit(ui, 1);
    break;
  case CTUI_WM_WEB_ACT_CLOSE_TAB:
    ctui_wm_web_br_tab_close(ui, ctui_wm_web_br_tab_index(ui));
    break;
  case CTUI_WM_WEB_ACT_NEXT_TAB:
    ctui_wm_web_br_tab_show(
        ui, (ctui_wm_web_br_tab_index(ui) + arg + ui->ntabs) % ui->ntabs);
    break;
  case CTUI_WM_WEB_ACT_TAB:
    ctui_wm_web_br_tab_show(ui, arg);
    break;
  case CTUI_WM_WEB_ACT_KEYS:
    ctui_wm_page_open(&ui->wv->page, "about:keys");
    break;
  case CTUI_WM_WEB_ACT_ABOUT:
    ctui_wm_page_open(&ui->wv->page, "about:ctui-web");
    break;
  case CTUI_WM_WEB_ACT_LINK_OPEN:
    ctui_wm_web_br_did(ui, ctui_wm_page_follow(ctui_wm_web_br_pg(ui)));
    break;
  case CTUI_WM_WEB_ACT_LINK_TAB:
    ctui_wm_web_br_link_tab(ui, ctui_wm_web_br_pg(ui),
                            ctui_wm_web_br_pg(ui)->view.sel, arg);
    break;
  case CTUI_WM_WEB_ACT_LINK_BOOKMARK: {
    CTUI_WM_PAGE *p = ctui_wm_web_br_pg(ui);
    const char *t = ctui_wm_markup_view_link_title(&p->view, p->view.sel);
    if (ctui_wm_page_link(p, url, sizeof url) == 0) {
      int rc = ctui_wm_bookmarks_add(&ui->bookmarks, url, t && *t ? t : url);
      ctui_wm_web_br_status(ui, rc < 0,
                            rc > 0    ? "bookmarked: %s"
                            : rc == 0 ? "already bookmarked: %s"
                                      : "couldn't save the bookmarks (%s)",
                            rc < 0 ? ui->bookmarks.path : url);
    }
    break;
  }
  case CTUI_WM_WEB_ACT_PAGE_ITEM: {
    if (ui->pm_logins) {
      ui->pm_logins = 0;
      ctui_wm_web_br_logins_pick(ui, arg);
      break;
    }
    CTUI_WM_PAGE *p = ctui_wm_web_br_pg(ui);
    const CTUI_WM_MARKUP_MENU *mn =
        p->view.doc ? ctui_wm_markup_menu_of(p->view.doc, ui->pm_link) : NULL;
    if (mn && ctui_wm_markup_control(p->view.doc, ui->pm_link) >= 0) {
      /* a select's option */
      ctui_wm_web_br_did(ui, ctui_wm_page_pick(p, ui->pm_link, arg));
    } else if (mn && arg >= 0 && arg < mn->nitems && mn->items[arg].href) {
      ctui_wm_web_br_did(ui, ctui_wm_page_follow_url(p, mn->items[arg].href));
    }
    break;
  }
  default:
    break;
  }
}

/* a key for the menus (where the chrome is drawn): 1 if theirs */
int ctui_wm_web_br_menu_key(WEB_UI *ui, const CTUI_KEYPRESS_EVENT_DATA *kp) {
  CTUI_WM_WEB_STATE st = menu_state(ui);
  int was = ui->menus.open, nsub = ui->menus.nsub, act, arg;
  int rc = ctui_wm_web_menus_key(&ui->menus, kp, &st, &act, &arg);
  if (ui->menus.open != was || ui->menus.nsub != nsub || rc == 2) {
    menus_changed(ui);
  }
  if (rc == 2) {
    ctui_wm_web_br_menu_act(ui, act, arg);
  }
  return rc != 0;
}

/* the mouse over the menu bar or the drop-down: 1 if theirs. A title
 * pressed opens its menu (again: closes it), the pointer over another
 * title while one is open opens that one, over an item puts the cursor
 * there; an item is chosen when let go over it (95's), a press anywhere
 * else closes the menu. */
int ctui_wm_web_br_menu_mouse(WEB_UI *ui, const CTUI_MOUSE_EVENT_DATA *m) {
  /* in the text tier the bar is there only while a menu is open, and the
   * drop-down has a row of box drawing above its items */
  int text = !ctui_wm_web_br_chrome(ui->bar_w.w);
  int on_bar = m->row == ui->bar_w.y && m->col >= ui->bar_w.x &&
               (!text || (ui->menus.open >= 0 &&
                          ui->menus.open != CTUI_WM_WEB_MENU_PAGE));
  int ctui_wm_web_br_title =
      on_bar ? ctui_wm_web_menu_at(m->col - ui->bar_w.x) : -1;
  /* the deepest menu under the pointer (a submenu over the drop-down) */
  int lv = -1;
  for (int k = ui->menus.open >= 0 ? ui->menus.nsub : -1; k >= 0 && lv < 0;
       k--) {
    lv = ctui_widget_contains(menu_w(ui, k), m->row, m->col) ? k : -1;
  }
  int in_drop = lv >= 0, n = 0, *sel = NULL;
  CTUI_WM_WEB_ITEM *items =
      in_drop ? ctui_wm_web_menus_level(&ui->menus, lv, &n, &sel) : NULL;
  int item = items ? ctui_wm_web_menus_item_at(
                         items, n, m->row - menu_w(ui, lv)->y - text)
                   : -1;
  int can = item >= 0 && !(items[item].flags & CTUI_WM_WEB_ITEM_OFF);
  CTUI_WM_WEB_STATE st;
  if (m->action == CTUI_MOUSE_MOTION) {
    if (ui->menus.open < 0) {
      return 0;
    }
    if (ctui_wm_web_br_title >= 0 && ctui_wm_web_br_title != ui->menus.open) {
      st = menu_state(ui);
      ctui_wm_web_menus_open(&ui->menus, ctui_wm_web_br_title, &st);
      menus_changed(ui);
    } else if (can) {
      *sel = item;
      /* over a folder: its submenu beside it; over anything else in this
       * menu: the deeper ones close */
      int open_here = ui->menus.nsub > lv && ui->menus.sub[lv].row == item;
      if (items[item].act == CTUI_WM_WEB_ACT_FOLDER && !open_here) {
        st = menu_state(ui);
        ctui_wm_web_menus_sub(&ui->menus, lv, item, items[item].arg, &st);
        menus_changed(ui);
      } else if (items[item].act != CTUI_WM_WEB_ACT_FOLDER &&
                 ui->menus.nsub > lv) {
        ctui_wm_web_menus_sub_close(&ui->menus, lv);
        menus_changed(ui);
      }
    }
    return 1;
  }
  if (m->button != 0 && m->action != CTUI_MOUSE_RELEASE) {
    return ui->menus.open >= 0 && (in_drop || on_bar);
  }
  if (m->action == CTUI_MOUSE_PRESS) {
    if (ctui_wm_web_br_title >= 0) {
      if (ctui_wm_web_br_title == ui->menus.open) {
        ctui_wm_web_menus_close(&ui->menus);
      } else {
        st = menu_state(ui);
        ctui_wm_web_menus_open(&ui->menus, ctui_wm_web_br_title, &st);
      }
      menus_changed(ui);
      return 1;
    }
    if (ui->menus.open >= 0 && !in_drop) {
      ctui_wm_web_menus_close(&ui->menus);
      menus_changed(ui);
      return 1; /* the press only closes it */
    }
    return in_drop;
  }
  if (m->action == CTUI_MOUSE_RELEASE && can) {
    if (items[item].act == CTUI_WM_WEB_ACT_FOLDER) {
      /* let go over a folder: its submenu (open already, or now) */
      if (!(ui->menus.nsub > lv && ui->menus.sub[lv].row == item)) {
        st = menu_state(ui);
        ctui_wm_web_menus_sub(&ui->menus, lv, item, items[item].arg, &st);
        menus_changed(ui);
      }
      return 1;
    }
    int act = items[item].act, arg = items[item].arg;
    ctui_wm_web_menus_close(&ui->menus);
    menus_changed(ui);
    ctui_wm_web_br_menu_act(ui, act, arg);
    return 1;
  }
  return in_drop;
}
