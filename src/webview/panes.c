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

void ctui_wm_panes_init(CTUI_WM_PANES *panes, const CTUI_WM_PANES_OPS *ops) {
  memset(panes, 0, sizeof *panes);
  panes->ops = *ops;
}

void ctui_wm_panes_restyle(CTUI_WM_PANES *panes) {
  for (int i = 0; i < panes->n; i++) {
    ctui_wm_page_restyle(&panes->panes[i].page);
  }
}

static void drop(CTUI_WM_PANES *panes) {
  for (int i = 0; i < panes->n; i++) {
    ctui_drawn_under_clear(&panes->panes[i].under);
    free(panes->panes[i].under.put);
    free(panes->panes[i].under.next);
    ctui_wm_page_free(&panes->panes[i].page);
  }

  free(panes->panes);
  panes->panes = NULL;
  panes->n = panes->focus = panes->nback = panes->nfwd = 0;
  ctui_wm_frames_free(&panes->frames);
}

void ctui_wm_panes_hide(CTUI_WM_PANES *panes) {
  for (int i = 0; i < panes->n; i++) {
    ctui_drawn_under_clear(&panes->panes[i].under);
  }
}

void ctui_wm_panes_free(CTUI_WM_PANES *panes) {
  drop(panes);
  panes->of_body = panes->of_url = NULL;
}

/* a link aimed at a frame (page.h's aim): in the pane it names, else in
 * the frameset's place */
static int aim(void *ctx, const char *url, const char *target) {
  CTUI_WM_PANES *panes = ((PANE *)ctx)->of;
  int named_at = ctui_wm_frames_named(&panes->frames, target);

  for (int i = 0; named_at >= 0 && i < panes->n; i++) {
    if (panes->panes[i].frame == named_at) {
      ctui_wm_page_open(&panes->panes[i].page, url);
      return 1;
    }
  }

  /* _blank: a window of its own; _top, _parent (the frameset: there's
   * one level), a name of no pane: the frameset's place */
  if (!strcasecmp(target, "_blank") && panes->ops.blank) {
    panes->ops.blank(panes->ops.ctx, url);
    return 1;
  }

  if (panes->ops.top) {
    panes->ops.top(panes->ops.ctx, url);
    return 1;
  }

  return 0;
}

int ctui_wm_panes_sync(CTUI_WM_PANES *panes, CTUI_WM_PAGE *top) {
  if (top->cur.body == panes->of_body && top->cur.url == panes->of_url) {
    return 0;
  }

  int had = panes->n;
  drop(panes);
  panes->of_body = top->cur.body;
  panes->of_url = top->cur.url;

  if (!top->cur.body || top->source ||
      !ctui_wm_frames_parse(top->cur.body, top->cur.len, &panes->frames)) {
    ctui_wm_frames_free(&panes->frames);
    return had != 0;
  }

  panes->panes = calloc((size_t)panes->frames.panes, sizeof *panes->panes);
  if (!panes->panes) {
    ctui_wm_frames_free(&panes->frames);
    return had != 0;
  }

  for (int i = 0; i < panes->frames.n; i++) {
    if (panes->frames.f[i].kind != CTUI_WM_FRAME_PANE) {
      continue;
    }

    PANE *pane = &panes->panes[panes->n++];
    pane->of = panes;
    pane->frame = i;
    pane->w = ctui_widget_make(0, 0, 0, 0, NULL, NULL, NULL);
    ctui_wm_page_init(&pane->page, panes->ops.fx);

    if (panes->ops.setup) {
      panes->ops.setup(panes->ops.ctx, &pane->page);
    }

    pane->page.reader = top->reader;
    pane->page.aim = aim;
    pane->page.aim_ctx = pane;
    char url[4096];
    const char *src =
        ctui_wm_frames_str(&panes->frames, panes->frames.f[i].src);
    char rule[256] = "";

    if (src[0] && ctui_wm_page_resolve(top, src, url, sizeof url) == 0) {
      if (ctui_wm_page_may_load_why(top, url, CTUI_WM_FILTER_SUBDOCUMENT, rule,
                                    sizeof rule)) {
        ctui_wm_page_open(&pane->page, url);
      }

      else if (rule[0]) {
        ctui_wm_page_frame_blocked(&pane->page, url, rule);
      }
    }
  }

  /* the keys to the largest, the content frame more often than not */
  panes->focus = panes->n - 1;
  return 1;
}

int ctui_wm_panes_count(const CTUI_WM_PANES *panes) { return panes->n; }

/* the panes that went to another page since last looked at: onto the
 * history (a new step forgets what was forward) */
static void noticed(CTUI_WM_PANES *panes) {
  for (int i = 0; i < panes->n; i++) {
    PANE *pane = &panes->panes[i];
    if (pane->page.nback > pane->nback) {
      if (panes->nback == HISTORY) {
        memmove(panes->back, panes->back + 1,
                sizeof *panes->back * (HISTORY - 1));
        panes->nback--;
      }

      panes->back[panes->nback++] = i;
      panes->nfwd = 0;
    }

    pane->nback = pane->page.nback;
  }
}

int ctui_wm_panes_can_back(CTUI_WM_PANES *panes) {
  noticed(panes);
  return panes->nback > 0;
}

int ctui_wm_panes_can_forward(const CTUI_WM_PANES *panes) {
  return panes->nfwd > 0;
}

int ctui_wm_panes_back(CTUI_WM_PANES *panes) {
  noticed(panes);
  while (panes->nback > 0) {
    int slot = panes->back[--panes->nback];
    if (ctui_wm_page_back(&panes->panes[slot].page)) {
      panes->panes[slot].nback = panes->panes[slot].page.nback;
      if (panes->nfwd < HISTORY) {
        panes->fwd[panes->nfwd++] = slot;
      }

      return 1;
    }
  }

  return 0;
}

int ctui_wm_panes_forward(CTUI_WM_PANES *panes) {
  noticed(panes);
  while (panes->nfwd > 0) {
    int slot = panes->fwd[--panes->nfwd];
    if (ctui_wm_page_forward(&panes->panes[slot].page)) {
      panes->panes[slot].nback = panes->panes[slot].page.nback;
      if (panes->nback < HISTORY) {
        panes->back[panes->nback++] = slot;
      }

      return 1;
    }
  }

  return 0;
}

CTUI_WM_PAGE *ctui_wm_panes_focus(CTUI_WM_PANES *panes, CTUI_WIDGET **w) {
  if (!panes->n) {
    return NULL;
  }

  if (w) {
    *w = &panes->panes[panes->focus].w;
  }

  return &panes->panes[panes->focus].page;
}

void ctui_wm_panes_cycle(CTUI_WM_PANES *panes, int dir) {
  for (int k = 0; panes->n && k < panes->n; k++) {
    panes->focus = (panes->focus + (dir < 0 ? panes->n - 1 : 1)) % panes->n;
    if (panes->panes[panes->focus].w.w > 0 &&
        panes->panes[panes->focus].w.h > 0) {
      break; /* one that shows */
    }
  }
}

CTUI_WM_PAGE *ctui_wm_panes_at(CTUI_WM_PANES *panes, int row, int col,
                               CTUI_WIDGET **w, int focus) {
  for (int i = 0; i < panes->n; i++) {
    PANE *pane = &panes->panes[i];
    if (pane->w.w > 0 && pane->w.h > 0 &&
        ctui_widget_contains(&pane->w, row, col)) {
      if (focus) {
        panes->focus = i;
      }

      if (w) {
        *w = &pane->w;
      }

      return &pane->page;
    }
  }

  return NULL;
}

const char *ctui_wm_panes_name(const CTUI_WM_PANES *panes) {
  if (!panes->n) {
    return "";
  }

  const CTUI_WM_FRAME *frame =
      &panes->frames.f[panes->panes[panes->focus].frame];
  const char *text = ctui_wm_frames_str(&panes->frames, frame->title);
  return text[0] ? text : ctui_wm_frames_str(&panes->frames, frame->name);
}

/* the box-drawing line for a cell of the lines between panes, by which
 * of its neighbours are lines too (up, down, left, right) */
static const char *line_glyph(int up, int down, int count, int right) {
  static const char *const GLYPHS[16] = {"│", "─", "─", "─", "│", "┌",
                                         "┐", "┬", "│", "└", "┘", "┴",
                                         "│", "├", "┤", "┼"};
  return GLYPHS[(right ? 1 : 0) | (count ? 2 : 0) | (down ? 4 : 0) |
                (up ? 8 : 0)];
}

void ctui_wm_panes_draw(CTUI_WM_PANES *panes, CTUI_WIDGET *self,
                        CTUI_COMPOSITOR *comp, uint32_t paper,
                        const CTUI_CELL *line, const CTUI_CELL *focus,
                        long long clock_ms) {
  int w = self->w;
  int h = self->h;
  CTUI_WM_FRAME_PANE_AT at[CTUI_WM_FRAMES_MAX];
  int count =
      ctui_wm_frames_place(&panes->frames, w, h, at, CTUI_WM_FRAMES_MAX);
  /* the cells no pane has: the lines between */
  char *is_line = w > 0 && h > 0 ? malloc((size_t)w * (size_t)h) : NULL;

  if (is_line) {
    memset(is_line, 1, (size_t)w * (size_t)h);
  }

  for (int i = 0; i < panes->n; i++) {
    PANE *pane = &panes->panes[i];
    pane->w.x = pane->w.y = pane->w.w = pane->w.h = 0;

    for (int k = 0; k < count; k++) {
      if (at[k].frame != pane->frame) {
        continue;
      }

      pane->w.x = self->x + at[k].x;
      pane->w.y = self->y + at[k].y;
      pane->w.w = at[k].w;
      pane->w.h = at[k].h;

      for (int r = 0; is_line && r < at[k].h; r++) {
        memset(is_line + (size_t)(at[k].y + r) * (size_t)w + at[k].x, 0,
               (size_t)at[k].w);
      }
    }

    if (pane->w.w <= 0 || pane->w.h <= 0) {
      ctui_drawn_under_clear(&pane->under);
      continue;
    }

    ctui_widget_init(&pane->w, comp); /* its part of comp's cells */
    pane->page.view.clock_ms = clock_ms;

    if (pane->page.view.doc) {
      ctui_wm_page_settle(&pane->page);
      ctui_wm_pagectl_draw(&pane->page.view, &pane->w, comp, &pane->under,
                           paper);
    }

    else {
      ctui_drawn_under_clear(&pane->under);
      CTUI_CELL blank = ctui_wm_markup_view_cell(&pane->page.view, 0);

      for (int r = 0; r < pane->w.h; r++) {
        for (int c = 0; c < pane->w.w; c++) {
          ctui_widget_puts_cell(&pane->w, comp, r, c, " ", 1, &blank);
        }
      }

      const char *text = pane->page.job ? "fetching…" : pane->page.err;
      if (text[0] && pane->w.w > 2) {
        ctui_widget_puts_cell(&pane->w, comp, 0, 1, text, strlen(text), &blank);
      }
    }
  }

  const CTUI_WIDGET *focus_widget =
      panes->n ? &panes->panes[panes->focus].w : NULL;
  for (int r = 0; is_line && r < h; r++) {
    for (int c = 0; c < w; c++) {
      if (!is_line[(size_t)r * (size_t)w + c]) {
        continue;
      }
#define LINE_AT(at_row, at_col)                                                \
  ((at_row) >= 0 && (at_row) < h && (at_col) >= 0 && (at_col) < w &&           \
   is_line[(size_t)(at_row) * (size_t)w + (at_col)])
      const char *line_text = line_glyph(LINE_AT(r - 1, c), LINE_AT(r + 1, c),
                                         LINE_AT(r, c - 1), LINE_AT(r, c + 1));
#undef LINE_AT
      /* round the focused pane (beside it, or at its corners) */
      int screen_row = self->y + r;
      int scaled = self->x + c;
      int near = focus_widget && focus_widget->w > 0 &&
                 screen_row >= focus_widget->y - 1 &&
                 screen_row <= focus_widget->y + focus_widget->h &&
                 scaled >= focus_widget->x - 1 &&
                 scaled <= focus_widget->x + focus_widget->w;

      ctui_widget_puts_cell(self, comp, r, c, line_text, strlen(line_text),
                            near ? focus : line);
    }
  }

  free(is_line);
}

int ctui_wm_panes_take(CTUI_WM_PANES *panes, CTUI_WM_FETCHED *fetched) {
  for (int i = 0; i < panes->n; i++) {
    if (ctui_wm_page_take(&panes->panes[i].page, fetched)) {
      noticed(panes);
      return 1;
    }
  }

  return 0;
}

int ctui_wm_panes_loading(CTUI_WM_PANES *panes, long long *got,
                          long long *total) {
  int count = 0;
  for (int i = 0; i < panes->n; i++) {
    long long group_at = 0;
    long long when = 0;

    count += ctui_wm_page_loading(&panes->panes[i].page, &group_at, &when);
    *got += group_at;
    *total += when;
  }

  return count;
}

int ctui_wm_panes_moving(const CTUI_WM_PANES *panes) {
  for (int i = 0; i < panes->n; i++) {
    if (panes->panes[i].page.view.moving) {
      return 1;
    }
  }

  return 0;
}

void ctui_wm_panes_stop(CTUI_WM_PANES *panes) {
  for (int i = 0; i < panes->n; i++) {
    ctui_wm_page_stop_all(&panes->panes[i].page);
  }
}
