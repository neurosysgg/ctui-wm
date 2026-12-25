/* ctui-web's tabs (browser_internal.h): each a page of its own -- its
 * history, scroll, pictures and scripts -- one shown. The row under the
 * toolbar shows them while there are two or more: 95's property-sheet
 * tabs where controls are drawn (the shown one raised, open to the page;
 * the others behind the sheet's edge, their titles dimmed), else a row of
 * titles with the shown one in the selection's colours. A tab not shown goes on
 * loading; its scripts wait (their timers fire once it's shown again), its
 * frames and iframes are kept as they are -- their pages, history and
 * scripts. The tabs open are kept for the next start (opentabs.h); a tab
 * held by the pointer is dragged along the row to its place. */
#define _GNU_SOURCE

#include "browser_internal.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

/* the drawn tabs under their titles */
/* where the last draw put each tab: its first column and width in the
 * row (w 0: not shown, the row scrolled past it) */

/* tabs asked for from inside a page's callbacks (a frame's link, a
 * script's window.open), opened once the event is done */
#define LATER WEB_TABS_LATER

int ctui_wm_web_br_tabs_rows(WEB_UI *ui) { return ui->ntabs > 1; }

int ctui_wm_web_br_tab_index(WEB_UI *ui) {
  for (int i = 0; i < ui->ntabs; i++) {
    if (ui->tabs[i] == ui->tab) {
      return i;
    }
  }

  return 0;
}

/* the row came or went: what's under it laid out again */
static void row_changed(WEB_UI *ui, int had) {
  if (had == ctui_wm_web_br_tabs_rows(ui) || !ui->app.comp) {
    return;
  }

  if (!had) {
    ctui_wm_webview_hide(ui->wv); /* its pictures move down a row */
  }

  else {
    ctui_drawn_under_clear(&ui->tb.under);
  }

  ctui_widget_init(&ui->tabs_w, ui->app.comp);
  ctui_widget_init(&ui->page_w, ui->app.comp);
  ctui_widget_init(&ui->tree_w, ui->app.comp);
}

int ctui_wm_web_br_tabs_init(WEB_UI *ui) {
  CTUI_WM_WEB_TAB *web_tab = calloc(1, sizeof *web_tab);
  if (!web_tab) {
    return -1;
  }

  ctui_wm_web_br_tab_setup(ui, web_tab);
  ui->tabs[0] = ui->tab = web_tab;
  ui->ntabs = 1;
  ui->wv = &web_tab->wv;

  return 0;
}

static void tab_free(CTUI_WM_WEB_TAB *tab) {
  if (!tab) {
    return;
  }

  free(tab->lazy);
  ctui_wm_scripts_slot_drop(&tab->scripts);
  ctui_wm_webview_free(&tab->wv);
  free(tab);
}

void ctui_wm_web_br_tabs_free(WEB_UI *ui) {
  for (int i = 0; i < ui->ntabs; i++) {
    if (ui->tabs[i] != ui->tab) {
      tab_free(ui->tabs[i]);
    }
  }

  if (ui->tab) {
    tab_free(ui->tab); /* the one shown last: the pictures' files with it */
  }

  ui->ntabs = 0;
  ui->tab = NULL;
  ui->wv = NULL;

  for (int i = 0; i < ui->tb.nlater; i++) {
    free(ui->tb.later[i].url);
  }

  ui->tb.nlater = 0;
  free(ui->tb.kept.s);
  ui->tb.kept = (CTUI_BUF){0};
  ctui_drawn_under_clear(&ui->tb.under);
  free(ui->tb.under.put);
  free(ui->tb.under.next);
  ui->tb.under = (CTUI_DRAWN_UNDER){0};
}

/* a reopened tab's page opened, at its place, the first time it's shown */
static void wake(CTUI_WM_WEB_TAB *tab) {
  if (!tab->lazy) {
    return;
  }

  ctui_wm_page_resume(&tab->wv.page, tab->lazy, tab->lazy_top, tab->lazy_sel);
  free(tab->lazy);
  tab->lazy = NULL;
}

/* tab i shown; its page opened if it waits (woken) */
static void show(WEB_UI *ui, int i, int woken) {
  if (i < 0 || i >= ui->ntabs || ui->tabs[i] == ui->tab || ui->dlg.open) {
    return;
  }

  ctui_wm_web_br_scripts_away(ui);
  if (ui->editing != EDIT_NONE) {
    ctui_wm_web_br_edit(ui, 0);
  }

  ui->tab = ui->tabs[i];
  ui->wv = &ui->tab->wv;
  ctui_wm_webview_show(&ui->views, ui->wv);

  if (woken) {
    wake(ui->tab);
  }

  ctui_wm_inspector_page(&ui->ins, &ui->wv->page);
  ctui_wm_web_br_status(ui, 0, "");
  ctui_wm_web_br_addr_follow(ui);
  ctui_wm_web_br_title(ui);
}

void ctui_wm_web_br_tab_show(WEB_UI *ui, int i) { show(ui, i, 1); }

int ctui_wm_web_br_tab_open(WEB_UI *ui, const char *url, int show,
                            const char *name) {
  if (ui->ntabs == CTUI_WM_WEB_TABS) {
    ctui_wm_web_br_status(ui, 1, "%d tabs open: no more", CTUI_WM_WEB_TABS);
    return -1;
  }

  CTUI_WM_WEB_TAB *tab = calloc(1, sizeof *tab);
  if (!tab) {
    return -1;
  }

  ctui_wm_web_br_tab_setup(ui, tab);
  snprintf(tab->name, sizeof tab->name, "%s", name ? name : "");
  /* laid out as the shown one is: the terminal's size, its cells */
  ctui_wm_webview_start(&tab->wv, ui->wv->vp_cols, ui->wv->vp_rows);
  int at = ctui_wm_web_br_tab_index(ui) + 1;
  int had = ctui_wm_web_br_tabs_rows(ui);

  memmove(&ui->tabs[at + 1], &ui->tabs[at],
          (size_t)(ui->ntabs - at) * sizeof *ui->tabs);
  ui->tabs[at] = tab;
  ui->ntabs++;
  row_changed(ui, had);

  if (url && ctui_wm_page_open(&tab->wv.page, *url ? url : "about:home") != 0) {
    ctui_wm_web_br_status(ui, 1, "can't open %s", url);
  }

  if (show) {
    ctui_wm_web_br_tab_show(ui, at);
  }

  else {
    ctui_wm_web_br_status(ui, 0, "in a new tab (%d of %d): %s", at + 1,
                          ui->ntabs, url);
  }

  return at;
}

void ctui_wm_web_br_tab_later(WEB_UI *ui, const char *url, int show,
                              const char *name) {
  if (ui->tb.nlater == LATER) {
    return;
  }

  char *copy = strdup(url);
  if (!copy) {
    return;
  }

  ui->tb.later[ui->tb.nlater].url = copy;
  ui->tb.later[ui->tb.nlater].show = show;
  snprintf(ui->tb.later[ui->tb.nlater].name,
           sizeof ui->tb.later[ui->tb.nlater].name, "%s", name ? name : "");
  ui->tb.nlater++;
}

int ctui_wm_web_br_tabs_pending(WEB_UI *ui) {
  int count = ui->tb.nlater;
  for (int i = 0; i < count; i++) {
    ctui_wm_web_br_tab_open(ui, ui->tb.later[i].url, ui->tb.later[i].show,
                            ui->tb.later[i].name);
    free(ui->tb.later[i].url);
  }

  ui->tb.nlater = 0;
  return count > 0;
}

void ctui_wm_web_br_tab_close(WEB_UI *ui, int i) {
  if (i < 0 || i >= ui->ntabs || ui->dlg.open) {
    return;
  }

  if (ui->ntabs == 1) {
    ctui_wm_web_br_status(ui, 0, "the last tab: q quits");
    return;
  }

  CTUI_WM_WEB_TAB *web_tab = ui->tabs[i];
  if (web_tab == ui->tab) {
    ctui_wm_web_br_tab_show(ui, i + 1 < ui->ntabs ? i + 1 : i - 1);
  }

  if (web_tab == ui->tb.drag) {
    ui->tb.drag = NULL;
  }

  int had = ctui_wm_web_br_tabs_rows(ui);
  memmove(&ui->tabs[i], &ui->tabs[i + 1],
          (size_t)(ui->ntabs - i - 1) * sizeof *ui->tabs);
  ui->ntabs--;
  ui->tabs[ui->ntabs] = NULL;
  tab_free(web_tab);
  row_changed(ui, had);
}

void ctui_wm_web_br_tab_move(WEB_UI *ui, int from, int to) {
  if (from < 0 || from >= ui->ntabs || to < 0 || to >= ui->ntabs ||
      from == to) {
    return;
  }

  CTUI_WM_WEB_TAB *tab = ui->tabs[from];
  if (from < to) {
    memmove(&ui->tabs[from], &ui->tabs[from + 1],
            (size_t)(to - from) * sizeof *ui->tabs);
  }

  else {
    memmove(&ui->tabs[to + 1], &ui->tabs[to],
            (size_t)(from - to) * sizeof *ui->tabs);
  }

  ui->tabs[to] = tab;
}

int ctui_wm_web_br_tab_named(WEB_UI *ui, const char *name) {
  for (int i = 0; name && *name && i < ui->ntabs; i++) {
    if (!strcasecmp(ui->tabs[i]->name, name)) {
      return i;
    }
  }

  return -1;
}

int ctui_wm_web_br_tabs_take(WEB_UI *ui, CTUI_WM_FETCHED *fetched) {
  for (int i = 0; i < ui->ntabs; i++) {
    if (ui->tabs[i] != ui->tab &&
        ctui_wm_webview_take(&ui->tabs[i]->wv, fetched)) {
      return 1;
    }
  }

  return 0;
}

/* --- kept for the next start (opentabs.h) --- */

/* the ticks between looks at whether the tabs changed (~2 s) */
#define KEEP_TICKS 16

/* tab `tab`'s pages as the file's lines: those back (the nearest of them),
 * the one it shows -- or is going to -- and those forward */
static void keep_tab(CTUI_BUF *buf, const CTUI_WM_WEB_TAB *tab, int shown) {
  const CTUI_WM_PAGE *page = &tab->wv.page;
  ctui_wm_web_opentabs_tab(buf, shown, tab->name);
  int max = CTUI_WM_WEB_OPENTABS_STOPS;

  for (int i = page->nback > max ? page->nback - max : 0; i < page->nback;
       i++) {
    const CTUI_WM_PAGE_STOP *stop = &page->back[i];
    ctui_wm_web_opentabs_page(buf, -1, stop->url, stop->title, stop->top,
                              stop->sel);
  }

  if (tab->lazy) {
    ctui_wm_web_opentabs_page(buf, 0, tab->lazy, tab->lazy_title, tab->lazy_top,
                              tab->lazy_sel);
  }

  else if (page->want && page->want_push && page->cur.url) {
    /* a link followed, its page still coming: the one shown goes back */
    ctui_wm_web_opentabs_page(buf, -1, page->cur.url, page->title,
                              page->view.top, page->view.sel);
    ctui_wm_web_opentabs_page(buf, 0, page->want, "", -1, -1);
  }

  else if (page->cur.url) {
    ctui_wm_web_opentabs_page(buf, 0, page->cur.url,
                              page->cur.body ? page->title : page->cur.title,
                              page->cur.body ? page->view.top : page->cur.top,
                              page->cur.body ? page->view.sel : page->cur.sel);
  }

  else {
    ctui_wm_web_opentabs_page(buf, 0, page->want ? page->want : "about:home",
                              "", -1, -1);
  }

  for (int i = page->nfwd > max ? page->nfwd - max : 0; i < page->nfwd; i++) {
    const CTUI_WM_PAGE_STOP *page_stop = &page->fwd[i];
    ctui_wm_web_opentabs_page(buf, 1, page_stop->url, page_stop->title,
                              page_stop->top, page_stop->sel);
  }
}

void ctui_wm_web_br_tabs_keep(WEB_UI *ui, int now) {
  if (!now && --ui->tb.keep_in > 0) {
    return;
  }

  ui->tb.keep_in = KEEP_TICKS;
  char path[4096];

  if (!ui->ntabs || ctui_wm_web_opentabs_path(path, sizeof path) != 0) {
    return;
  }

  CTUI_BUF buf = {0};
  ctui_wm_web_opentabs_begin(&buf);

  for (int i = 0; i < ui->ntabs; i++) {
    keep_tab(&buf, ui->tabs[i], ui->tabs[i] == ui->tab);
  }

  if (!buf.s || (ui->tb.kept.s && ui->tb.kept.len == buf.len &&
                 !memcmp(ui->tb.kept.s, buf.s, buf.len))) {
    free(buf.s);
    return;
  }

  if (ctui_wm_web_opentabs_save(path, buf.s, buf.len) != 0) {
    free(buf.s); /* tried again next time */
    return;
  }

  free(ui->tb.kept.s);
  ui->tb.kept = buf;
}

/* the reopened tab `opentab`'s pages put into `tab`: those back and forward its
 * history, the one it showed waiting to be shown */
static void reopen(CTUI_WM_WEB_TAB *tab, const CTUI_WM_WEB_OPENTAB *opentab) {
  snprintf(tab->name, sizeof tab->name, "%s", opentab->name);
  for (int i = 0; i < opentab->n; i++) {
    const CTUI_WM_WEB_OPENPAGE *openpage = &opentab->pages[i];
    if (i != opentab->here) {
      ctui_wm_page_history_add(&tab->wv.page, i > opentab->here, openpage->url,
                               openpage->title, openpage->top, openpage->sel);
    }
  }

  free(tab->lazy);
  tab->lazy = strdup(opentab->pages[opentab->here].url);
  snprintf(tab->lazy_title, sizeof tab->lazy_title, "%s",
           opentab->pages[opentab->here].title);
  tab->lazy_top = opentab->pages[opentab->here].top;
  tab->lazy_sel = opentab->pages[opentab->here].sel;
}

int ctui_wm_web_br_tabs_restore(WEB_UI *ui, int woken) {
  char path[4096];
  CTUI_WM_WEB_OPENTABS opentabs = {0};

  ctui_wm_web_opentabs_load(
      &opentabs,
      ctui_wm_web_opentabs_path(path, sizeof path) == 0 ? path : NULL);
  if (!opentabs.n) {
    return 0;
  }

  reopen(ui->tab, &opentabs.tabs[0]);
  /* each opened after the first: the last first */
  for (int i = opentabs.n - 1; i > 0; i--) {
    int at = ctui_wm_web_br_tab_open(ui, NULL, 0, opentabs.tabs[i].name);
    if (at < 0) {
      break;
    }

    reopen(ui->tabs[at], &opentabs.tabs[i]);
  }

  ctui_wm_web_br_status(ui, 0, "");
  if (opentabs.shown > 0 && opentabs.shown < ui->ntabs) {
    show(ui, opentabs.shown, woken);
  }

  else if (woken) {
    wake(ui->tab);
    ctui_wm_web_br_addr_follow(ui);
  }

  ctui_wm_web_opentabs_free(&opentabs);
  return 1;
}

/* --- the row --- */

void ctui_wm_web_br_tabs_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  WEB_UI *ui = self->widget_data;
  self->x = 0;
  self->y = ctui_wm_web_br_top_rows(comp->cols);
  self->w = comp->cols;
  self->h = ctui_wm_web_br_tabs_rows(ui);
}

/* what a tab is called: its page's title, else what it's loading */
static const char *label(const CTUI_WM_WEB_TAB *tab) {
  const CTUI_WM_PAGE *page = &tab->wv.page;
  if (tab->lazy) {
    return tab->lazy_title[0] ? tab->lazy_title : tab->lazy;
  }

  if (!page->cur.url && page->want &&
      !strncasecmp(page->want, "about:home", 10)) {
    return "New Tab";
  }

  if (page->cur.url && page->title[0]) {
    return page->title;
  }

  return page->want ? "Loading…" : "New Tab";
}

const char *ctui_wm_web_br_tab_label(WEB_UI *ui, int i) {
  return i >= 0 && i < ui->ntabs ? label(ui->tabs[i]) : "";
}

/* each tab's place in a row of cols: as wide as fits (8 to 24 columns),
 * the row scrolled to keep the shown one in it */
static void place(WEB_UI *ui, int cols) {
  int count = ui->ntabs;
  int w = count ? cols / count : cols;
  w = w > 24 ? 24 : w < 8 ? 8 : w;
  int fit = cols / w;
  int cur = ctui_wm_web_br_tab_index(ui);
  int first = cur - fit + 1 > 0 ? cur - fit + 1 : 0;

  for (int i = 0; i < count; i++) {
    int shown_at = i - first;
    ui->tb.at[i] = shown_at * w;
    ui->tb.w[i] = shown_at >= 0 && shown_at < fit ? w : 0;
  }
}

void ctui_wm_web_br_tabs_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  WEB_UI *ui = self->widget_data;
  if (!self->h) {
    return;
  }

  const CTUI_STYLE *style = &ui->sh->style;
  CTUI_CELL face = ui->look ? ctui_wm_pagelook_cell(ui->text, ui->face, 0)
                            : (CTUI_CELL){.fg = style->fg, .bg = style->bg};

  ctui_wm_web_br_fill(self, comp, 0, 0, self->w, &face);
  place(ui, self->w);
  int drawn = ctui_wm_web_br_chrome(self->w);

  if (drawn) {
    ctui_drawn_under_begin(&ui->tb.under);
  }

  for (int i = 0; i < ui->ntabs; i++) {
    int w = ui->tb.w[i];
    int col = ui->tb.at[i];
    int cur = ui->tabs[i] == ui->tab;

    if (!w) {
      continue;
    }

    /* the title between a column each side (the bevels' room) */
    if (drawn) {
      ctui_widget_puts_cut(self, comp, 0, col + 1, label(ui->tabs[i]), w - 2,
                           style->fg, style->bg);
      /* the shown one raised, its sides down to the page it's open to;
       * the others behind the sheet: its lit edge under them */
      CTUI_LOOK_CONTROL control = {
          .kind = CTUI_LOOK_CTL_BOX,
          .box = cur ? CTUI_LOOK_BOX_OUTSET : CTUI_LOOK_BOX_INSET,
          .sides = cur ? 1 | 2 | 8 : 4, /* top, right, left; the bottom */
          .place = cur ? CTUI_LOOK_BOX_TOP | CTUI_LOOK_BOX_FLUSH_TOP |
                             CTUI_LOOK_BOX_FLUSH_X
                       : CTUI_LOOK_BOX_BOTTOM | CTUI_LOOK_BOX_FLUSH |
                             CTUI_LOOK_BOX_FLUSH_X,
          .span = w,
          .under = CTUI_LOOK_CTL_TINT | ui->face};

      if (ctui_drawn_under(&ui->tb.under, self, 0, col, &control, w)) {
        ctui_wm_web_br_bare(ui, self, comp, 0, col, w, cur ? ui->text : ui->dim,
                            -1, -1);
      }

      continue;
    }

    CTUI_CELL sep = ui->look
                        ? ctui_wm_pagelook_cell(ui->dim, ui->face, 0)
                        : (CTUI_CELL){.fg = style->dim_fg, .bg = style->bg};
    ctui_widget_puts_cut(self, comp, 0, col + 1, label(ui->tabs[i]), w - 2,
                         cur ? style->sel_fg : style->fg,
                         cur ? style->sel_bg : style->bg);

    if (cur) {
      ctui_widget_puts_cell(
          self, comp, 0, col, " ", 1,
          &(CTUI_CELL){.fg = style->sel_fg, .bg = style->sel_bg});
      ctui_widget_puts_cell(
          self, comp, 0, col + w - 1, " ", 1,
          &(CTUI_CELL){.fg = style->sel_fg, .bg = style->sel_bg});
    }

    else if (i + 1 < ui->ntabs && ui->tabs[i + 1] != ui->tab) {
      ctui_widget_puts_cell(self, comp, 0, col + w - 1, "│", strlen("│"), &sep);
    }

    if (ui->look) {
      /* the shown one on the page's paper, the others on the face */
      for (int k = 0; k < w; k++) {
        int x = self->x + col + k;
        int y = self->y;

        if (x >= comp->cols || y >= comp->rows) {
          break;
        }

        CTUI_CELL *cell = &comp->cells[y * comp->cols + x];
        uint32_t flags = cur ? ui->text : (k == w - 1 ? ui->dim : ui->text);
        uint32_t back = cur ? ui->field : ui->face;

        cell->fg_r = (unsigned char)(flags >> 16);
        cell->fg_g = (unsigned char)(flags >> 8);
        cell->fg_b = (unsigned char)flags;
        cell->bg_r = (unsigned char)(back >> 16);
        cell->bg_g = (unsigned char)(back >> 8);
        cell->bg_b = (unsigned char)back;
        cell->color_mode = CTUI_COLOR_MODE_RGB;
      }
    }
  }

  if (drawn) {
    ctui_drawn_under_end(&ui->tb.under);
  }

  else if (ui->tb.under.nput) {
    ctui_drawn_under_clear(&ui->tb.under);
  }
}

/* the tab drawn at the row's column col, -1 none */
static int tab_at(WEB_UI *ui, int col) {
  for (int i = 0; i < ui->ntabs; i++) {
    if (ui->tb.w[i] && col >= ui->tb.at[i] &&
        col < ui->tb.at[i] + ui->tb.w[i]) {
      return i;
    }
  }

  return -1;
}

int ctui_wm_web_br_tabs_mouse(WEB_UI *ui, const CTUI_MOUSE_EVENT_DATA *mouse) {
  int in =
      ui->tabs_w.h && ctui_widget_contains(&ui->tabs_w, mouse->row, mouse->col);
  if (ui->tb.drag) {
    /* held: over another tab it takes that one's place; let go, dropped
     * (wherever the pointer is: the drag's alone) */
    if (mouse->action == CTUI_MOUSE_RELEASE || mouse->button != 0) {
      ui->tb.drag = NULL;
      return 1;
    }

    int to = in ? tab_at(ui, mouse->col - ui->tabs_w.x) : -1;
    for (int i = 0; to >= 0 && i < ui->ntabs; i++) {
      if (ui->tabs[i] == ui->tb.drag) {
        ctui_wm_web_br_tab_move(ui, i, to);
        break;
      }
    }

    return 1;
  }

  if (!in) {
    return 0;
  }

  int cur = ctui_wm_web_br_tab_index(ui);
  if (mouse->action == CTUI_MOUSE_SCROLL_UP ||
      mouse->action == CTUI_MOUSE_SCROLL_DOWN) {
    int to = cur + (mouse->action == CTUI_MOUSE_SCROLL_DOWN ? 1 : -1);
    ctui_wm_web_br_tab_show(ui, to);
    return 1;
  }

  if (mouse->action != CTUI_MOUSE_PRESS) {
    return 1;
  }

  int i = tab_at(ui, mouse->col - ui->tabs_w.x);
  if (i >= 0 && mouse->button == 1) {
    ctui_wm_web_br_tab_close(ui, i);
  }

  else if (i >= 0 && mouse->button == 0) {
    ctui_wm_web_br_tab_show(ui, i);
    ui->tb.drag = ui->tabs[i]; /* moved while it's held */
  }

  return 1;
}
