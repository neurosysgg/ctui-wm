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

typedef struct CTUI_WM_PANE {
  CTUI_WM_PANES *of;
  CTUI_WM_PAGE page;
  CTUI_WIDGET w; /* where it was last drawn (screen cells) */
  CTUI_DRAWN_UNDER under;
  int frame; /* its index in the frames */
  int nback; /* its page's back stack when last looked at */
} PANE;

#define HISTORY CTUI_WM_PANES_HISTORY

void ctui_wm_panes_init(CTUI_WM_PANES *pn, const CTUI_WM_PANES_OPS *ops) {
  memset(pn, 0, sizeof *pn);
  pn->ops = *ops;
}

void ctui_wm_panes_restyle(CTUI_WM_PANES *pn) {
  for (int i = 0; i < pn->n; i++) {
    ctui_wm_page_restyle(&pn->panes[i].page);
  }
}

static void drop(CTUI_WM_PANES *pn) {
  for (int i = 0; i < pn->n; i++) {
    ctui_drawn_under_clear(&pn->panes[i].under);
    free(pn->panes[i].under.put);
    free(pn->panes[i].under.next);
    ctui_wm_page_free(&pn->panes[i].page);
  }
  free(pn->panes);
  pn->panes = NULL;
  pn->n = pn->focus = pn->nback = pn->nfwd = 0;
  ctui_wm_frames_free(&pn->frames);
}

void ctui_wm_panes_hide(CTUI_WM_PANES *pn) {
  for (int i = 0; i < pn->n; i++) {
    ctui_drawn_under_clear(&pn->panes[i].under);
  }
}

void ctui_wm_panes_free(CTUI_WM_PANES *pn) {
  drop(pn);
  pn->of_body = pn->of_url = NULL;
}

/* a link aimed at a frame (page.h's aim): in the pane it names, else in
 * the frameset's place */
static int aim(void *ctx, const char *url, const char *target) {
  CTUI_WM_PANES *pn = ((PANE *)ctx)->of;
  int k = ctui_wm_frames_named(&pn->frames, target);
  for (int i = 0; k >= 0 && i < pn->n; i++) {
    if (pn->panes[i].frame == k) {
      ctui_wm_page_open(&pn->panes[i].page, url);
      return 1;
    }
  }
  /* _blank: a window of its own; _top, _parent (the frameset: there's
   * one level), a name of no pane: the frameset's place */
  if (!strcasecmp(target, "_blank") && pn->ops.blank) {
    pn->ops.blank(pn->ops.ctx, url);
    return 1;
  }
  if (pn->ops.top) {
    pn->ops.top(pn->ops.ctx, url);
    return 1;
  }
  return 0;
}

int ctui_wm_panes_sync(CTUI_WM_PANES *pn, CTUI_WM_PAGE *top) {
  if (top->cur.body == pn->of_body && top->cur.url == pn->of_url) {
    return 0;
  }
  int had = pn->n;
  drop(pn);
  pn->of_body = top->cur.body;
  pn->of_url = top->cur.url;
  if (!top->cur.body || top->source ||
      !ctui_wm_frames_parse(top->cur.body, top->cur.len, &pn->frames)) {
    ctui_wm_frames_free(&pn->frames);
    return had != 0;
  }
  pn->panes = calloc((size_t)pn->frames.panes, sizeof *pn->panes);
  if (!pn->panes) {
    ctui_wm_frames_free(&pn->frames);
    return had != 0;
  }
  for (int i = 0; i < pn->frames.n; i++) {
    if (pn->frames.f[i].kind != CTUI_WM_FRAME_PANE) {
      continue;
    }
    PANE *p = &pn->panes[pn->n++];
    p->of = pn;
    p->frame = i;
    p->w = ctui_widget_make(0, 0, 0, 0, NULL, NULL, NULL);
    ctui_wm_page_init(&p->page, pn->ops.fx);
    if (pn->ops.setup) {
      pn->ops.setup(pn->ops.ctx, &p->page);
    }
    p->page.reader = top->reader;
    p->page.aim = aim;
    p->page.aim_ctx = p;
    char url[4096];
    const char *src = ctui_wm_frames_str(&pn->frames, pn->frames.f[i].src);
    char rule[256] = "";
    if (src[0] && ctui_wm_page_resolve(top, src, url, sizeof url) == 0) {
      if (ctui_wm_page_may_load_why(top, url, CTUI_WM_FILTER_SUBDOCUMENT, rule,
                                    sizeof rule)) {
        ctui_wm_page_open(&p->page, url);
      } else if (rule[0]) {
        ctui_wm_page_frame_blocked(&p->page, url, rule);
      }
    }
  }
  /* the keys to the largest, the content frame more often than not */
  pn->focus = pn->n - 1;
  return 1;
}

int ctui_wm_panes_count(const CTUI_WM_PANES *pn) { return pn->n; }

/* the panes that went to another page since last looked at: onto the
 * history (a new step forgets what was forward) */
static void noticed(CTUI_WM_PANES *pn) {
  for (int i = 0; i < pn->n; i++) {
    PANE *p = &pn->panes[i];
    if (p->page.nback > p->nback) {
      if (pn->nback == HISTORY) {
        memmove(pn->back, pn->back + 1, sizeof *pn->back * (HISTORY - 1));
        pn->nback--;
      }
      pn->back[pn->nback++] = i;
      pn->nfwd = 0;
    }
    p->nback = p->page.nback;
  }
}

int ctui_wm_panes_can_back(CTUI_WM_PANES *pn) {
  noticed(pn);
  return pn->nback > 0;
}

int ctui_wm_panes_can_forward(const CTUI_WM_PANES *pn) { return pn->nfwd > 0; }

int ctui_wm_panes_back(CTUI_WM_PANES *pn) {
  noticed(pn);
  while (pn->nback > 0) {
    int k = pn->back[--pn->nback];
    if (ctui_wm_page_back(&pn->panes[k].page)) {
      pn->panes[k].nback = pn->panes[k].page.nback;
      if (pn->nfwd < HISTORY) {
        pn->fwd[pn->nfwd++] = k;
      }
      return 1;
    }
  }
  return 0;
}

int ctui_wm_panes_forward(CTUI_WM_PANES *pn) {
  noticed(pn);
  while (pn->nfwd > 0) {
    int k = pn->fwd[--pn->nfwd];
    if (ctui_wm_page_forward(&pn->panes[k].page)) {
      pn->panes[k].nback = pn->panes[k].page.nback;
      if (pn->nback < HISTORY) {
        pn->back[pn->nback++] = k;
      }
      return 1;
    }
  }
  return 0;
}

CTUI_WM_PAGE *ctui_wm_panes_focus(CTUI_WM_PANES *pn, CTUI_WIDGET **w) {
  if (!pn->n) {
    return NULL;
  }
  if (w) {
    *w = &pn->panes[pn->focus].w;
  }
  return &pn->panes[pn->focus].page;
}

void ctui_wm_panes_cycle(CTUI_WM_PANES *pn, int dir) {
  for (int k = 0; pn->n && k < pn->n; k++) {
    pn->focus = (pn->focus + (dir < 0 ? pn->n - 1 : 1)) % pn->n;
    if (pn->panes[pn->focus].w.w > 0 && pn->panes[pn->focus].w.h > 0) {
      break; /* one that shows */
    }
  }
}

CTUI_WM_PAGE *ctui_wm_panes_at(CTUI_WM_PANES *pn, int row, int col,
                               CTUI_WIDGET **w, int focus) {
  for (int i = 0; i < pn->n; i++) {
    PANE *p = &pn->panes[i];
    if (p->w.w > 0 && p->w.h > 0 && ctui_widget_contains(&p->w, row, col)) {
      if (focus) {
        pn->focus = i;
      }
      if (w) {
        *w = &p->w;
      }
      return &p->page;
    }
  }
  return NULL;
}

const char *ctui_wm_panes_name(const CTUI_WM_PANES *pn) {
  if (!pn->n) {
    return "";
  }
  const CTUI_WM_FRAME *f = &pn->frames.f[pn->panes[pn->focus].frame];
  const char *t = ctui_wm_frames_str(&pn->frames, f->title);
  return t[0] ? t : ctui_wm_frames_str(&pn->frames, f->name);
}

/* the box-drawing line for a cell of the lines between panes, by which
 * of its neighbours are lines too (up, down, left, right) */
static const char *line_glyph(int u, int d, int l, int r) {
  static const char *const g[16] = {"│", "─", "─", "─", "│", "┌", "┐", "┬",
                                    "│", "└", "┘", "┴", "│", "├", "┤", "┼"};
  return g[(r ? 1 : 0) | (l ? 2 : 0) | (d ? 4 : 0) | (u ? 8 : 0)];
}

void ctui_wm_panes_draw(CTUI_WM_PANES *pn, CTUI_WIDGET *self,
                        CTUI_COMPOSITOR *comp, uint32_t paper,
                        const CTUI_CELL *line, const CTUI_CELL *focus,
                        long long clock_ms) {
  int w = self->w, h = self->h;
  CTUI_WM_FRAME_PANE_AT at[CTUI_WM_FRAMES_MAX];
  int n = ctui_wm_frames_place(&pn->frames, w, h, at, CTUI_WM_FRAMES_MAX);
  /* the cells no pane has: the lines between */
  char *is_line = w > 0 && h > 0 ? malloc((size_t)w * (size_t)h) : NULL;
  if (is_line) {
    memset(is_line, 1, (size_t)w * (size_t)h);
  }
  for (int i = 0; i < pn->n; i++) {
    PANE *p = &pn->panes[i];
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
  const CTUI_WIDGET *fw = pn->n ? &pn->panes[pn->focus].w : NULL;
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

int ctui_wm_panes_take(CTUI_WM_PANES *pn, CTUI_WM_FETCHED *r) {
  for (int i = 0; i < pn->n; i++) {
    if (ctui_wm_page_take(&pn->panes[i].page, r)) {
      noticed(pn);
      return 1;
    }
  }
  return 0;
}

int ctui_wm_panes_loading(CTUI_WM_PANES *pn, long long *got, long long *total) {
  int n = 0;
  for (int i = 0; i < pn->n; i++) {
    long long g = 0, t = 0;
    n += ctui_wm_page_loading(&pn->panes[i].page, &g, &t);
    *got += g;
    *total += t;
  }
  return n;
}

int ctui_wm_panes_moving(const CTUI_WM_PANES *pn) {
  for (int i = 0; i < pn->n; i++) {
    if (pn->panes[i].page.view.moving) {
      return 1;
    }
  }
  return 0;
}

void ctui_wm_panes_stop(CTUI_WM_PANES *pn) {
  for (int i = 0; i < pn->n; i++) {
    ctui_wm_page_stop_all(&pn->panes[i].page);
  }
}
