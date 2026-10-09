/* ctui-web's tabs (browser_internal.h): each a page of its own -- its
 * history, scroll, pictures and scripts -- one shown. The row under the
 * toolbar shows them while there are two or more: 95's property-sheet
 * tabs where controls are drawn (the shown one raised, open to the page;
 * the others behind the sheet's edge, their titles dimmed), else a row of
 * titles with the shown one in the selection's colours. A tab not shown goes on
 * loading; its scripts wait (their timers fire once it's shown again), its
 * frames and iframes are made again from its page when it is. */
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
  } else {
    ctui_drawn_under_clear(&ui->tb.under);
  }
  ctui_widget_init(&ui->tabs_w, ui->app.comp);
  ctui_widget_init(&ui->page_w, ui->app.comp);
  ctui_widget_init(&ui->tree_w, ui->app.comp);
}

int ctui_wm_web_br_tabs_init(WEB_UI *ui) {
  CTUI_WM_WEB_TAB *t = calloc(1, sizeof *t);
  if (!t) {
    return -1;
  }
  ctui_wm_web_br_tab_setup(ui, t);
  ui->tabs[0] = ui->tab = t;
  ui->ntabs = 1;
  ui->wv = &t->wv;
  return 0;
}

static void tab_free(CTUI_WM_WEB_TAB *t) {
  ctui_wm_scripts_slot_drop(&t->scripts);
  ctui_wm_webview_free(&t->wv);
  free(t);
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
  ctui_drawn_under_clear(&ui->tb.under);
  free(ui->tb.under.put);
  free(ui->tb.under.next);
  ui->tb.under = (CTUI_DRAWN_UNDER){0};
}

void ctui_wm_web_br_tab_show(WEB_UI *ui, int i) {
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
  ctui_wm_inspector_page(&ui->ins, &ui->wv->page);
  ctui_wm_web_br_status(ui, 0, "");
  ctui_wm_web_br_addr_follow(ui);
  ctui_wm_web_br_title(ui);
}

int ctui_wm_web_br_tab_open(WEB_UI *ui, const char *url, int show,
                            const char *name) {
  if (ui->ntabs == CTUI_WM_WEB_TABS) {
    ctui_wm_web_br_status(ui, 1, "%d tabs open: no more", CTUI_WM_WEB_TABS);
    return -1;
  }
  CTUI_WM_WEB_TAB *t = calloc(1, sizeof *t);
  if (!t) {
    return -1;
  }
  ctui_wm_web_br_tab_setup(ui, t);
  snprintf(t->name, sizeof t->name, "%s", name ? name : "");
  /* laid out as the shown one is: the terminal's size, its cells */
  ctui_wm_webview_start(&t->wv, ui->wv->vp_cols, ui->wv->vp_rows);
  int at = ctui_wm_web_br_tab_index(ui) + 1, had = ctui_wm_web_br_tabs_rows(ui);
  memmove(&ui->tabs[at + 1], &ui->tabs[at],
          (size_t)(ui->ntabs - at) * sizeof *ui->tabs);
  ui->tabs[at] = t;
  ui->ntabs++;
  row_changed(ui, had);
  if (ctui_wm_page_open(&t->wv.page, url && *url ? url : "about:home") != 0) {
    ctui_wm_web_br_status(ui, 1, "can't open %s", url);
  }
  if (show) {
    ctui_wm_web_br_tab_show(ui, at);
  } else {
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
  char *u = strdup(url);
  if (!u) {
    return;
  }
  ui->tb.later[ui->tb.nlater].url = u;
  ui->tb.later[ui->tb.nlater].show = show;
  snprintf(ui->tb.later[ui->tb.nlater].name,
           sizeof ui->tb.later[ui->tb.nlater].name, "%s", name ? name : "");
  ui->tb.nlater++;
}

int ctui_wm_web_br_tabs_pending(WEB_UI *ui) {
  int n = ui->tb.nlater;
  for (int i = 0; i < n; i++) {
    ctui_wm_web_br_tab_open(ui, ui->tb.later[i].url, ui->tb.later[i].show,
                            ui->tb.later[i].name);
    free(ui->tb.later[i].url);
  }
  ui->tb.nlater = 0;
  return n > 0;
}

void ctui_wm_web_br_tab_close(WEB_UI *ui, int i) {
  if (i < 0 || i >= ui->ntabs || ui->dlg.open) {
    return;
  }
  if (ui->ntabs == 1) {
    ctui_wm_web_br_status(ui, 0, "the last tab: q quits");
    return;
  }
  CTUI_WM_WEB_TAB *t = ui->tabs[i];
  if (t == ui->tab) {
    ctui_wm_web_br_tab_show(ui, i + 1 < ui->ntabs ? i + 1 : i - 1);
  }
  int had = ctui_wm_web_br_tabs_rows(ui);
  memmove(&ui->tabs[i], &ui->tabs[i + 1],
          (size_t)(ui->ntabs - i - 1) * sizeof *ui->tabs);
  ui->ntabs--;
  ui->tabs[ui->ntabs] = NULL;
  tab_free(t);
  row_changed(ui, had);
}

int ctui_wm_web_br_tab_named(WEB_UI *ui, const char *name) {
  for (int i = 0; name && *name && i < ui->ntabs; i++) {
    if (!strcasecmp(ui->tabs[i]->name, name)) {
      return i;
    }
  }
  return -1;
}

int ctui_wm_web_br_tabs_take(WEB_UI *ui, CTUI_WM_FETCHED *r) {
  for (int i = 0; i < ui->ntabs; i++) {
    if (ui->tabs[i] != ui->tab && ctui_wm_webview_take(&ui->tabs[i]->wv, r)) {
      return 1;
    }
  }
  return 0;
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
static const char *label(const CTUI_WM_WEB_TAB *t) {
  const CTUI_WM_PAGE *p = &t->wv.page;
  if (!p->cur.url && p->want && !strncasecmp(p->want, "about:home", 10)) {
    return "New Tab";
  }
  if (p->cur.url && p->title[0]) {
    return p->title;
  }
  return p->want ? "Loading…" : "New Tab";
}

const char *ctui_wm_web_br_tab_label(WEB_UI *ui, int i) {
  return i >= 0 && i < ui->ntabs ? label(ui->tabs[i]) : "";
}

/* each tab's place in a row of cols: as wide as fits (8 to 24 columns),
 * the row scrolled to keep the shown one in it */
static void place(WEB_UI *ui, int cols) {
  int n = ui->ntabs, w = n ? cols / n : cols;
  w = w > 24 ? 24 : w < 8 ? 8 : w;
  int fit = cols / w, cur = ctui_wm_web_br_tab_index(ui);
  int first = cur - fit + 1 > 0 ? cur - fit + 1 : 0;
  for (int i = 0; i < n; i++) {
    int k = i - first;
    ui->tb.at[i] = k * w;
    ui->tb.w[i] = k >= 0 && k < fit ? w : 0;
  }
}

void ctui_wm_web_br_tabs_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  WEB_UI *ui = self->widget_data;
  if (!self->h) {
    return;
  }
  const CTUI_STYLE *st = &ui->sh->style;
  CTUI_CELL face = ui->look ? ctui_wm_pagelook_cell(ui->text, ui->face, 0)
                            : (CTUI_CELL){.fg = st->fg, .bg = st->bg};
  ctui_wm_web_br_fill(self, comp, 0, 0, self->w, &face);
  place(ui, self->w);
  int drawn = ctui_wm_web_br_chrome(self->w);
  if (drawn) {
    ctui_drawn_under_begin(&ui->tb.under);
  }
  for (int i = 0; i < ui->ntabs; i++) {
    int w = ui->tb.w[i], col = ui->tb.at[i], cur = ui->tabs[i] == ui->tab;
    if (!w) {
      continue;
    }
    /* the title between a column each side (the bevels' room) */
    if (drawn) {
      ctui_widget_puts_cut(self, comp, 0, col + 1, label(ui->tabs[i]), w - 2,
                           st->fg, st->bg);
      /* the shown one raised, its sides down to the page it's open to;
       * the others behind the sheet: its lit edge under them */
      CTUI_LOOK_CONTROL c = {
          .kind = CTUI_LOOK_CTL_BOX,
          .box = cur ? CTUI_LOOK_BOX_OUTSET : CTUI_LOOK_BOX_INSET,
          .sides = cur ? 1 | 2 | 8 : 4, /* top, right, left; the bottom */
          .place = cur ? CTUI_LOOK_BOX_TOP | CTUI_LOOK_BOX_FLUSH_TOP |
                             CTUI_LOOK_BOX_FLUSH_X
                       : CTUI_LOOK_BOX_BOTTOM | CTUI_LOOK_BOX_FLUSH |
                             CTUI_LOOK_BOX_FLUSH_X,
          .span = w,
          .under = CTUI_LOOK_CTL_TINT | ui->face};
      if (ctui_drawn_under(&ui->tb.under, self, 0, col, &c, w)) {
        ctui_wm_web_br_bare(ui, self, comp, 0, col, w, cur ? ui->text : ui->dim,
                            -1, -1);
      }
      continue;
    }
    CTUI_CELL sep = ui->look ? ctui_wm_pagelook_cell(ui->dim, ui->face, 0)
                             : (CTUI_CELL){.fg = st->dim_fg, .bg = st->bg};
    ctui_widget_puts_cut(self, comp, 0, col + 1, label(ui->tabs[i]), w - 2,
                         cur ? st->sel_fg : st->fg, cur ? st->sel_bg : st->bg);
    if (cur) {
      ctui_widget_puts_cell(self, comp, 0, col, " ", 1,
                            &(CTUI_CELL){.fg = st->sel_fg, .bg = st->sel_bg});
      ctui_widget_puts_cell(self, comp, 0, col + w - 1, " ", 1,
                            &(CTUI_CELL){.fg = st->sel_fg, .bg = st->sel_bg});
    } else if (i + 1 < ui->ntabs && ui->tabs[i + 1] != ui->tab) {
      ctui_widget_puts_cell(self, comp, 0, col + w - 1, "│", strlen("│"), &sep);
    }
    if (ui->look) {
      /* the shown one on the page's paper, the others on the face */
      for (int k = 0; k < w; k++) {
        int x = self->x + col + k, y = self->y;
        if (x >= comp->cols || y >= comp->rows) {
          break;
        }
        CTUI_CELL *cell = &comp->cells[y * comp->cols + x];
        uint32_t f = cur ? ui->text : (k == w - 1 ? ui->dim : ui->text);
        uint32_t b = cur ? ui->field : ui->face;
        cell->fg_r = (unsigned char)(f >> 16);
        cell->fg_g = (unsigned char)(f >> 8);
        cell->fg_b = (unsigned char)f;
        cell->bg_r = (unsigned char)(b >> 16);
        cell->bg_g = (unsigned char)(b >> 8);
        cell->bg_b = (unsigned char)b;
        cell->color_mode = CTUI_COLOR_MODE_RGB;
      }
    }
  }
  if (drawn) {
    ctui_drawn_under_end(&ui->tb.under);
  } else if (ui->tb.under.nput) {
    ctui_drawn_under_clear(&ui->tb.under);
  }
}

int ctui_wm_web_br_tabs_mouse(WEB_UI *ui, const CTUI_MOUSE_EVENT_DATA *m) {
  if (!ui->tabs_w.h || !ctui_widget_contains(&ui->tabs_w, m->row, m->col)) {
    return 0;
  }
  int cur = ctui_wm_web_br_tab_index(ui);
  if (m->action == CTUI_MOUSE_SCROLL_UP ||
      m->action == CTUI_MOUSE_SCROLL_DOWN) {
    int to = cur + (m->action == CTUI_MOUSE_SCROLL_DOWN ? 1 : -1);
    ctui_wm_web_br_tab_show(ui, to);
    return 1;
  }
  if (m->action != CTUI_MOUSE_PRESS) {
    return 1;
  }
  int col = m->col - ui->tabs_w.x;
  for (int i = 0; i < ui->ntabs; i++) {
    if (ui->tb.w[i] && col >= ui->tb.at[i] &&
        col < ui->tb.at[i] + ui->tb.w[i]) {
      if (m->button == 1) {
        ctui_wm_web_br_tab_close(ui, i);
      } else if (m->button == 0) {
        ctui_wm_web_br_tab_show(ui, i);
      }
      break;
    }
  }
  return 1;
}
