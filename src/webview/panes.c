/* ctui-web's frames as panes (panes.h). */
#define _GNU_SOURCE

#include "webview/panes.h"

#include "look/drawn.h"
#include "web/filter.h"
#include "web/frames.h"
#include "webview/pagectl.h"

#include <stdlib.h>
#include <string.h>
#include <strings.h>

typedef struct {
  CTUI_WM_PAGE page;
  CTUI_WIDGET w; /* where it was last drawn (screen cells) */
  CTUI_DRAWN_UNDER under;
  int frame; /* its index in g_frames */
  int nback; /* its page's back stack when last looked at */
} PANE;

static CTUI_WM_PANES_OPS g_ops;
static CTUI_WM_FRAMES g_frames;
static PANE *g_panes;
static int g_n, g_focus;
/* the frames history, as Netscape's: which pane went to another page,
 * in order -- back undoes the last of them, wherever it was */
#define HISTORY 256
static int g_back[HISTORY], g_fwd[HISTORY], g_nback, g_nfwd;
/* what the panes were made for: the top page's document */
static const char *g_of_body, *g_of_url;

void ctui_wm_panes_init(const CTUI_WM_PANES_OPS *ops) { g_ops = *ops; }

void ctui_wm_panes_restyle(void) {
  for (int i = 0; i < g_n; i++) {
    ctui_wm_page_restyle(&g_panes[i].page);
  }
}

static void drop(void) {
  for (int i = 0; i < g_n; i++) {
    ctui_drawn_under_clear(&g_panes[i].under);
    free(g_panes[i].under.put);
    free(g_panes[i].under.next);
    ctui_wm_page_free(&g_panes[i].page);
  }
  free(g_panes);
  g_panes = NULL;
  g_n = g_focus = g_nback = g_nfwd = 0;
  ctui_wm_frames_free(&g_frames);
}

void ctui_wm_panes_free(void) {
  drop();
  g_of_body = g_of_url = NULL;
}

/* a link aimed at a frame (page.h's aim): in the pane it names, else in
 * the frameset's place */
static int aim(void *ctx, const char *url, const char *target) {
  (void)ctx;
  int k = ctui_wm_frames_named(&g_frames, target);
  for (int i = 0; k >= 0 && i < g_n; i++) {
    if (g_panes[i].frame == k) {
      ctui_wm_page_open(&g_panes[i].page, url);
      return 1;
    }
  }
  /* _blank: a window of its own; _top, _parent (the frameset: there's
   * one level), a name of no pane: the frameset's place */
  if (!strcasecmp(target, "_blank") && g_ops.blank) {
    g_ops.blank(url);
    return 1;
  }
  if (g_ops.top) {
    g_ops.top(url);
    return 1;
  }
  return 0;
}

int ctui_wm_panes_sync(CTUI_WM_PAGE *top) {
  if (top->cur.body == g_of_body && top->cur.url == g_of_url) {
    return 0;
  }
  int had = g_n;
  drop();
  g_of_body = top->cur.body;
  g_of_url = top->cur.url;
  if (!top->cur.body || top->source ||
      !ctui_wm_frames_parse(top->cur.body, top->cur.len, &g_frames)) {
    ctui_wm_frames_free(&g_frames);
    return had != 0;
  }
  g_panes = calloc((size_t)g_frames.panes, sizeof *g_panes);
  if (!g_panes) {
    ctui_wm_frames_free(&g_frames);
    return had != 0;
  }
  for (int i = 0; i < g_frames.n; i++) {
    if (g_frames.f[i].kind != CTUI_WM_FRAME_PANE) {
      continue;
    }
    PANE *p = &g_panes[g_n++];
    p->frame = i;
    p->w = ctui_widget_make(0, 0, 0, 0, NULL, NULL, NULL);
    ctui_wm_page_init(&p->page, g_ops.fx);
    if (g_ops.setup) {
      g_ops.setup(&p->page);
    }
    p->page.reader = top->reader;
    p->page.aim = aim;
    p->page.aim_ctx = p;
    char url[4096];
    const char *src = ctui_wm_frames_str(&g_frames, g_frames.f[i].src);
    if (src[0] && ctui_wm_page_resolve(top, src, url, sizeof url) == 0 &&
        ctui_wm_page_may_load(top, url, CTUI_WM_FILTER_SUBDOCUMENT)) {
      ctui_wm_page_open(&p->page, url);
    }
  }
  /* the keys to the largest, the content frame more often than not */
  g_focus = g_n - 1;
  return 1;
}

int ctui_wm_panes_count(void) { return g_n; }

/* the panes that went to another page since last looked at: onto the
 * history (a new step forgets what was forward) */
static void noticed(void) {
  for (int i = 0; i < g_n; i++) {
    PANE *p = &g_panes[i];
    if (p->page.nback > p->nback) {
      if (g_nback == HISTORY) {
        memmove(g_back, g_back + 1, sizeof *g_back * (HISTORY - 1));
        g_nback--;
      }
      g_back[g_nback++] = i;
      g_nfwd = 0;
    }
    p->nback = p->page.nback;
  }
}

int ctui_wm_panes_can_back(void) {
  noticed();
  return g_nback > 0;
}

int ctui_wm_panes_can_forward(void) { return g_nfwd > 0; }

int ctui_wm_panes_back(void) {
  noticed();
  while (g_nback > 0) {
    int k = g_back[--g_nback];
    if (ctui_wm_page_back(&g_panes[k].page)) {
      g_panes[k].nback = g_panes[k].page.nback;
      if (g_nfwd < HISTORY) {
        g_fwd[g_nfwd++] = k;
      }
      return 1;
    }
  }
  return 0;
}

int ctui_wm_panes_forward(void) {
  noticed();
  while (g_nfwd > 0) {
    int k = g_fwd[--g_nfwd];
    if (ctui_wm_page_forward(&g_panes[k].page)) {
      g_panes[k].nback = g_panes[k].page.nback;
      if (g_nback < HISTORY) {
        g_back[g_nback++] = k;
      }
      return 1;
    }
  }
  return 0;
}

CTUI_WM_PAGE *ctui_wm_panes_focus(CTUI_WIDGET **w) {
  if (!g_n) {
    return NULL;
  }
  if (w) {
    *w = &g_panes[g_focus].w;
  }
  return &g_panes[g_focus].page;
}

void ctui_wm_panes_cycle(int dir) {
  for (int k = 0; g_n && k < g_n; k++) {
    g_focus = (g_focus + (dir < 0 ? g_n - 1 : 1)) % g_n;
    if (g_panes[g_focus].w.w > 0 && g_panes[g_focus].w.h > 0) {
      break; /* one that shows */
    }
  }
}

CTUI_WM_PAGE *ctui_wm_panes_at(int row, int col, CTUI_WIDGET **w, int focus) {
  for (int i = 0; i < g_n; i++) {
    PANE *p = &g_panes[i];
    if (p->w.w > 0 && p->w.h > 0 && ctui_widget_contains(&p->w, row, col)) {
      if (focus) {
        g_focus = i;
      }
      if (w) {
        *w = &p->w;
      }
      return &p->page;
    }
  }
  return NULL;
}

const char *ctui_wm_panes_name(void) {
  if (!g_n) {
    return "";
  }
  const CTUI_WM_FRAME *f = &g_frames.f[g_panes[g_focus].frame];
  const char *t = ctui_wm_frames_str(&g_frames, f->title);
  return t[0] ? t : ctui_wm_frames_str(&g_frames, f->name);
}

/* the box-drawing line for a cell of the lines between panes, by which
 * of its neighbours are lines too (up, down, left, right) */
static const char *line_glyph(int u, int d, int l, int r) {
  static const char *const g[16] = {"│", "─", "─", "─", "│", "┌", "┐", "┬",
                                    "│", "└", "┘", "┴", "│", "├", "┤", "┼"};
  return g[(r ? 1 : 0) | (l ? 2 : 0) | (d ? 4 : 0) | (u ? 8 : 0)];
}

void ctui_wm_panes_draw(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp,
                        uint32_t paper, const CTUI_CELL *line,
                        const CTUI_CELL *focus, long long clock_ms) {
  int w = self->w, h = self->h;
  CTUI_WM_FRAME_PANE_AT at[CTUI_WM_FRAMES_MAX];
  int n = ctui_wm_frames_place(&g_frames, w, h, at, CTUI_WM_FRAMES_MAX);
  /* the cells no pane has: the lines between */
  char *is_line = w > 0 && h > 0 ? malloc((size_t)w * (size_t)h) : NULL;
  if (is_line) {
    memset(is_line, 1, (size_t)w * (size_t)h);
  }
  for (int i = 0; i < g_n; i++) {
    PANE *p = &g_panes[i];
    p->w.x = p->w.y = p->w.w = p->w.h = 0;
    for (int k = 0; k < n; k++) {
      if (at[k].frame != p->frame) {
        continue;
      }
      p->w.x = self->x + at[k].x;
      p->w.y = self->y + at[k].y;
      p->w.w = at[k].w;
      p->w.h = at[k].h;
      for (int r = 0; is_line && r < at[k].h; r++) {
        memset(is_line + (size_t)(at[k].y + r) * (size_t)w + at[k].x, 0,
               (size_t)at[k].w);
      }
    }
    if (p->w.w <= 0 || p->w.h <= 0) {
      ctui_drawn_under_clear(&p->under);
      continue;
    }
    ctui_widget_init(&p->w, comp); /* its part of comp's cells */
    p->page.view.clock_ms = clock_ms;
    if (p->page.view.doc) {
      ctui_wm_page_settle(&p->page);
      ctui_wm_pagectl_draw(&p->page.view, &p->w, comp, &p->under, paper);
    } else {
      ctui_drawn_under_clear(&p->under);
      CTUI_CELL blank = ctui_wm_markup_view_cell(&p->page.view, 0);
      for (int r = 0; r < p->w.h; r++) {
        for (int c = 0; c < p->w.w; c++) {
          ctui_widget_puts_cell(&p->w, comp, r, c, " ", 1, &blank);
        }
      }
      const char *s = p->page.job ? "fetching…" : p->page.err;
      if (s[0] && p->w.w > 2) {
        ctui_widget_puts_cell(&p->w, comp, 0, 1, s, strlen(s), &blank);
      }
    }
  }
  const CTUI_WIDGET *fw = g_n ? &g_panes[g_focus].w : NULL;
  for (int r = 0; is_line && r < h; r++) {
    for (int c = 0; c < w; c++) {
      if (!is_line[(size_t)r * (size_t)w + c]) {
        continue;
      }
#define LINE_AT(rr, cc)                                                        \
  ((rr) >= 0 && (rr) < h && (cc) >= 0 && (cc) < w &&                           \
   is_line[(size_t)(rr) * (size_t)w + (cc)])
      const char *g = line_glyph(LINE_AT(r - 1, c), LINE_AT(r + 1, c),
                                 LINE_AT(r, c - 1), LINE_AT(r, c + 1));
#undef LINE_AT
      /* round the focused pane (beside it, or at its corners) */
      int sr = self->y + r, sc = self->x + c;
      int near = fw && fw->w > 0 && sr >= fw->y - 1 && sr <= fw->y + fw->h &&
                 sc >= fw->x - 1 && sc <= fw->x + fw->w;
      ctui_widget_puts_cell(self, comp, r, c, g, strlen(g),
                            near ? focus : line);
    }
  }
  free(is_line);
}

int ctui_wm_panes_take(CTUI_WM_FETCHED *r) {
  for (int i = 0; i < g_n; i++) {
    if (ctui_wm_page_take(&g_panes[i].page, r)) {
      noticed();
      return 1;
    }
  }
  return 0;
}

int ctui_wm_panes_loading(long long *got, long long *total) {
  int n = 0;
  for (int i = 0; i < g_n; i++) {
    long long g = 0, t = 0;
    n += ctui_wm_page_loading(&g_panes[i].page, &g, &t);
    *got += g;
    *total += t;
  }
  return n;
}

int ctui_wm_panes_moving(void) {
  for (int i = 0; i < g_n; i++) {
    if (g_panes[i].page.view.moving) {
      return 1;
    }
  }
  return 0;
}

void ctui_wm_panes_stop(void) {
  for (int i = 0; i < g_n; i++) {
    ctui_wm_page_stop_all(&g_panes[i].page);
  }
}
