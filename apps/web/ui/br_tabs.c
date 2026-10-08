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

CTUI_WM_WEB_TAB *g_tabs[CTUI_WM_WEB_TABS];
int g_ntabs;
CTUI_WM_WEB_TAB *g_tab;
CTUI_WM_WEBVIEW *g_wv;
CTUI_WIDGET g_tabs_w;

/* the drawn tabs under their titles */
static CTUI_DRAWN_UNDER g_under;
/* where the last draw put each tab: its first column and width in the
 * row (w 0: not shown, the row scrolled past it) */
static int g_at[CTUI_WM_WEB_TABS], g_w[CTUI_WM_WEB_TABS];

/* tabs asked for from inside a page's callbacks (a frame's link, a
 * script's window.open), opened once the event is done */
#define LATER 8
static struct {
  char *url;
  int show;
  char name[64];
} g_later[LATER];
static int g_nlater;

int ctui_wm_web_br_tabs_rows(void) { return g_ntabs > 1; }

int ctui_wm_web_br_tab_index(void) {
  for (int i = 0; i < g_ntabs; i++) {
    if (g_tabs[i] == g_tab) {
      return i;
    }
  }
  return 0;
}

/* the row came or went: what's under it laid out again */
static void row_changed(int had) {
  if (had == ctui_wm_web_br_tabs_rows() || !g_app.comp) {
    return;
  }
  if (!had) {
    ctui_wm_webview_hide(g_wv); /* its pictures move down a row */
  } else {
    ctui_drawn_under_clear(&g_under);
  }
  ctui_widget_init(&g_tabs_w, g_app.comp);
  ctui_widget_init(&g_page_w, g_app.comp);
  ctui_widget_init(&g_tree_w, g_app.comp);
}

int ctui_wm_web_br_tabs_init(void) {
  CTUI_WM_WEB_TAB *t = calloc(1, sizeof *t);
  if (!t) {
    return -1;
  }
  ctui_wm_web_br_tab_setup(t);
  g_tabs[0] = g_tab = t;
  g_ntabs = 1;
  g_wv = &t->wv;
  return 0;
}

static void tab_free(CTUI_WM_WEB_TAB *t) {
  ctui_wm_scripts_slot_drop(&t->scripts);
  ctui_wm_webview_free(&t->wv);
  free(t);
}

void ctui_wm_web_br_tabs_free(void) {
  for (int i = 0; i < g_ntabs; i++) {
    if (g_tabs[i] != g_tab) {
      tab_free(g_tabs[i]);
    }
  }
  if (g_tab) {
    tab_free(g_tab); /* the one shown last: the pictures' files with it */
  }
  g_ntabs = 0;
  g_tab = NULL;
  g_wv = NULL;
  for (int i = 0; i < g_nlater; i++) {
    free(g_later[i].url);
  }
  g_nlater = 0;
  ctui_drawn_under_clear(&g_under);
  free(g_under.put);
  free(g_under.next);
  g_under = (CTUI_DRAWN_UNDER){0};
}

void ctui_wm_web_br_tab_show(int i) {
  if (i < 0 || i >= g_ntabs || g_tabs[i] == g_tab || g_dlg.open) {
    return;
  }
  ctui_wm_web_br_scripts_away();
  if (g_editing != EDIT_NONE) {
    ctui_wm_web_br_edit(0);
  }
  g_tab = g_tabs[i];
  g_wv = &g_tab->wv;
  ctui_wm_webview_show(g_wv);
  ctui_wm_inspector_page(&g_wv->page);
  ctui_wm_web_br_status(0, "");
  ctui_wm_web_br_addr_follow();
  ctui_wm_web_br_title();
}

int ctui_wm_web_br_tab_open(const char *url, int show, const char *name) {
  if (g_ntabs == CTUI_WM_WEB_TABS) {
    ctui_wm_web_br_status(1, "%d tabs open: no more", CTUI_WM_WEB_TABS);
    return -1;
  }
  CTUI_WM_WEB_TAB *t = calloc(1, sizeof *t);
  if (!t) {
    return -1;
  }
  ctui_wm_web_br_tab_setup(t);
  snprintf(t->name, sizeof t->name, "%s", name ? name : "");
  /* laid out as the shown one is: the terminal's size, its cells */
  ctui_wm_webview_start(&t->wv, g_wv->vp_cols, g_wv->vp_rows);
  int at = ctui_wm_web_br_tab_index() + 1, had = ctui_wm_web_br_tabs_rows();
  memmove(&g_tabs[at + 1], &g_tabs[at],
          (size_t)(g_ntabs - at) * sizeof *g_tabs);
  g_tabs[at] = t;
  g_ntabs++;
  row_changed(had);
  if (ctui_wm_page_open(&t->wv.page, url && *url ? url : "about:home") != 0) {
    ctui_wm_web_br_status(1, "can't open %s", url);
  }
  if (show) {
    ctui_wm_web_br_tab_show(at);
  } else {
    ctui_wm_web_br_status(0, "in a new tab (%d of %d): %s", at + 1, g_ntabs,
                          url);
  }
  return at;
}

void ctui_wm_web_br_tab_later(const char *url, int show, const char *name) {
  if (g_nlater == LATER) {
    return;
  }
  char *u = strdup(url);
  if (!u) {
    return;
  }
  g_later[g_nlater].url = u;
  g_later[g_nlater].show = show;
  snprintf(g_later[g_nlater].name, sizeof g_later[g_nlater].name, "%s",
           name ? name : "");
  g_nlater++;
}

int ctui_wm_web_br_tabs_pending(void) {
  int n = g_nlater;
  for (int i = 0; i < n; i++) {
    ctui_wm_web_br_tab_open(g_later[i].url, g_later[i].show, g_later[i].name);
    free(g_later[i].url);
  }
  g_nlater = 0;
  return n > 0;
}

void ctui_wm_web_br_tab_close(int i) {
  if (i < 0 || i >= g_ntabs || g_dlg.open) {
    return;
  }
  if (g_ntabs == 1) {
    ctui_wm_web_br_status(0, "the last tab: q quits");
    return;
  }
  CTUI_WM_WEB_TAB *t = g_tabs[i];
  if (t == g_tab) {
    ctui_wm_web_br_tab_show(i + 1 < g_ntabs ? i + 1 : i - 1);
  }
  int had = ctui_wm_web_br_tabs_rows();
  memmove(&g_tabs[i], &g_tabs[i + 1],
          (size_t)(g_ntabs - i - 1) * sizeof *g_tabs);
  g_ntabs--;
  g_tabs[g_ntabs] = NULL;
  tab_free(t);
  row_changed(had);
}

int ctui_wm_web_br_tab_named(const char *name) {
  for (int i = 0; name && *name && i < g_ntabs; i++) {
    if (!strcasecmp(g_tabs[i]->name, name)) {
      return i;
    }
  }
  return -1;
}

int ctui_wm_web_br_tabs_take(CTUI_WM_FETCHED *r) {
  for (int i = 0; i < g_ntabs; i++) {
    if (g_tabs[i] != g_tab && ctui_wm_webview_take(&g_tabs[i]->wv, r)) {
      return 1;
    }
  }
  return 0;
}

/* --- the row --- */

void ctui_wm_web_br_tabs_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  self->x = 0;
  self->y = ctui_wm_web_br_top_rows(comp->cols);
  self->w = comp->cols;
  self->h = ctui_wm_web_br_tabs_rows();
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

const char *ctui_wm_web_br_tab_label(int i) {
  return i >= 0 && i < g_ntabs ? label(g_tabs[i]) : "";
}

/* each tab's place in a row of cols: as wide as fits (8 to 24 columns),
 * the row scrolled to keep the shown one in it */
static void place(int cols) {
  int n = g_ntabs, w = n ? cols / n : cols;
  w = w > 24 ? 24 : w < 8 ? 8 : w;
  int fit = cols / w, cur = ctui_wm_web_br_tab_index();
  int first = cur - fit + 1 > 0 ? cur - fit + 1 : 0;
  for (int i = 0; i < n; i++) {
    int k = i - first;
    g_at[i] = k * w;
    g_w[i] = k >= 0 && k < fit ? w : 0;
  }
}

void ctui_wm_web_br_tabs_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  if (!self->h) {
    return;
  }
  const CTUI_STYLE *st = &g_sh->style;
  CTUI_CELL face = g_look ? ctui_wm_pagelook_cell(g_text, g_face, 0)
                          : (CTUI_CELL){.fg = st->fg, .bg = st->bg};
  ctui_wm_web_br_fill(self, comp, 0, 0, self->w, &face);
  place(self->w);
  int drawn = ctui_wm_web_br_chrome(self->w);
  if (drawn) {
    ctui_drawn_under_begin(&g_under);
  }
  for (int i = 0; i < g_ntabs; i++) {
    int w = g_w[i], col = g_at[i], cur = g_tabs[i] == g_tab;
    if (!w) {
      continue;
    }
    /* the title between a column each side (the bevels' room) */
    if (drawn) {
      ctui_widget_puts_cut(self, comp, 0, col + 1, label(g_tabs[i]), w - 2,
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
          .under = CTUI_LOOK_CTL_TINT | g_face};
      if (ctui_drawn_under(&g_under, self, 0, col, &c, w)) {
        ctui_wm_web_br_bare(self, comp, 0, col, w, cur ? g_text : g_dim, -1,
                            -1);
      }
      continue;
    }
    CTUI_CELL sep = g_look ? ctui_wm_pagelook_cell(g_dim, g_face, 0)
                           : (CTUI_CELL){.fg = st->dim_fg, .bg = st->bg};
    ctui_widget_puts_cut(self, comp, 0, col + 1, label(g_tabs[i]), w - 2,
                         cur ? st->sel_fg : st->fg, cur ? st->sel_bg : st->bg);
    if (cur) {
      ctui_widget_puts_cell(self, comp, 0, col, " ", 1,
                            &(CTUI_CELL){.fg = st->sel_fg, .bg = st->sel_bg});
      ctui_widget_puts_cell(self, comp, 0, col + w - 1, " ", 1,
                            &(CTUI_CELL){.fg = st->sel_fg, .bg = st->sel_bg});
    } else if (i + 1 < g_ntabs && g_tabs[i + 1] != g_tab) {
      ctui_widget_puts_cell(self, comp, 0, col + w - 1, "│", strlen("│"), &sep);
    }
    if (g_look) {
      /* the shown one on the page's paper, the others on the face */
      for (int k = 0; k < w; k++) {
        int x = self->x + col + k, y = self->y;
        if (x >= comp->cols || y >= comp->rows) {
          break;
        }
        CTUI_CELL *cell = &comp->cells[y * comp->cols + x];
        uint32_t f = cur ? g_text : (k == w - 1 ? g_dim : g_text);
        uint32_t b = cur ? g_field : g_face;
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
    ctui_drawn_under_end(&g_under);
  } else if (g_under.nput) {
    ctui_drawn_under_clear(&g_under);
  }
}

int ctui_wm_web_br_tabs_mouse(const CTUI_MOUSE_EVENT_DATA *m) {
  if (!g_tabs_w.h || !ctui_widget_contains(&g_tabs_w, m->row, m->col)) {
    return 0;
  }
  int cur = ctui_wm_web_br_tab_index();
  if (m->action == CTUI_MOUSE_SCROLL_UP ||
      m->action == CTUI_MOUSE_SCROLL_DOWN) {
    int to = cur + (m->action == CTUI_MOUSE_SCROLL_DOWN ? 1 : -1);
    ctui_wm_web_br_tab_show(to);
    return 1;
  }
  if (m->action != CTUI_MOUSE_PRESS) {
    return 1;
  }
  int col = m->col - g_tabs_w.x;
  for (int i = 0; i < g_ntabs; i++) {
    if (g_w[i] && col >= g_at[i] && col < g_at[i] + g_w[i]) {
      if (m->button == 1) {
        ctui_wm_web_br_tab_close(i);
      } else if (m->button == 0) {
        ctui_wm_web_br_tab_show(i);
      }
      break;
    }
  }
  return 1;
}
