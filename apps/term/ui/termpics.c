/* a pane's pictures (notes/terminal.md t3): the placements libghostty
 * keeps for the kitty graphics protocol, as vt.c clips them to the pane,
 * sent to ctui's graphics sink -- the host, over the link -- as pictures
 * drawn into pixel rects of their cells (ctui_gfx_display_px()). A
 * picture stays on the host until it's deleted, so only what changed
 * goes: an unchanged placement keeps its id, a new or moved one is sent
 * (its part of the image, cropped here), one gone is deleted. */
#include "term_ui.h"

#include <stdlib.h>
#include <string.h>

/* ctui-term's block of image ids on the host (icons use 1..256, a
 * border's have the top bit set) */
#define TERM_PIC_ID_BASE 0x60000000u
#define TERM_PIC_ID_SPAN 0x10000000u
/* placements read on the stack; a pane showing more (ctui-top's look:
 * its graphs, frames and faces are well over a hundred) reads them again
 * into the heap */
#define TERM_PICS_STACK 64

struct TERM_PIC {
  CTUI_WM_TERM_VT_IMAGE im;
  int row0, col0; /* the pane's origin it was sent at */
  unsigned id;    /* its id on the host */
};

static unsigned next_id(void) {
  static unsigned n;
  return TERM_PIC_ID_BASE + (n++ % TERM_PIC_ID_SPAN);
}

static int same(const struct TERM_PIC *p, const CTUI_WM_TERM_VT_IMAGE *im,
                int row0, int col0) {
  const CTUI_WM_TERM_VT_IMAGE *a = &p->im;
  return p->row0 == row0 && p->col0 == col0 && a->id == im->id &&
         a->placement == im->placement && a->gen == im->gen &&
         a->sx == im->sx && a->sy == im->sy && a->sw == im->sw &&
         a->sh == im->sh && a->row == im->row && a->col == im->col &&
         a->cols == im->cols && a->rows == im->rows && a->x == im->x &&
         a->y == im->y && a->w == im->w && a->h == im->h && a->z == im->z;
}

void term_pics_drop(TERM_PANE *tp) {
  for (int i = 0; i < tp->npics; i++) {
    ctui_gfx_kitty_delete(tp->pics[i].id);
  }
  free(tp->pics);
  tp->pics = NULL;
  tp->npics = 0;
}

static void draw_list(TERM_PANE *tp, int row0, int col0,
                      const CTUI_WM_TERM_VT_IMAGE *ims, int n, int changed) {
  int moved =
      tp->npics && (tp->pics[0].row0 != row0 || tp->pics[0].col0 != col0);
  tp->pics_frame = tp->ui->frame;
  if (!changed && !moved && n == tp->npics) {
    return;
  }
  struct TERM_PIC *now = n ? calloc((size_t)n, sizeof *now) : NULL;
  if (n && !now) {
    return;
  }
  /* the old ones still shown keep their ids; the rest go */
  char *kept = tp->npics ? calloc((size_t)tp->npics, 1) : NULL;
  for (int i = 0; i < n; i++) {
    now[i] = (struct TERM_PIC){.im = ims[i], .row0 = row0, .col0 = col0};
    for (int j = 0; kept && j < tp->npics; j++) {
      if (!kept[j] && same(&tp->pics[j], &ims[i], row0, col0)) {
        kept[j] = 1;
        now[i].id = tp->pics[j].id;
        break;
      }
    }
  }
  for (int j = 0; j < tp->npics; j++) {
    if (!kept || !kept[j]) {
      ctui_gfx_kitty_delete(tp->pics[j].id);
    }
  }
  free(kept);
  for (int i = 0; i < n; i++) {
    if (now[i].id) {
      continue;
    }
    const CTUI_WM_TERM_VT_IMAGE *im = &now[i].im;
    int w = 0, h = 0;
    unsigned char *px = ctui_wm_term_vt_image_rgba(tp->vt, im, &w, &h);
    if (!px) {
      continue; /* its pixels not there yet: the next change sends it */
    }
    now[i].id = next_id();
    /* 1-based screen cells, as ctui's graphics calls take them */
    ctui_gfx_display_px(row0 + im->row + 1, col0 + im->col + 1, im->cols,
                        im->rows, im->x, im->y, im->w, im->h, px, w, h,
                        now[i].id, im->z);
    free(px);
  }
  /* those that didn't go (no pixels yet) are left out, to come later */
  int m = 0;
  for (int i = 0; i < n; i++) {
    if (now[i].id) {
      now[m++] = now[i];
    }
  }
  free(tp->pics);
  tp->pics = now;
  tp->npics = m;
}

void term_pics_draw(TERM_PANE *tp, int row0, int col0) {
  CTUI_WM_TERM_VT_IMAGE stack[TERM_PICS_STACK];
  int changed = 0;
  int n = ctui_wm_term_vt_images(tp->vt, stack, TERM_PICS_STACK, &changed);
  if (n <= TERM_PICS_STACK) {
    draw_list(tp, row0, col0, stack, n, changed);
    return;
  }
  /* the list is the same until the terminal next changes: read it whole
   * (this call's changed is 0, the first one's counts) */
  CTUI_WM_TERM_VT_IMAGE *ims = malloc((size_t)n * sizeof *ims);
  if (!ims) {
    draw_list(tp, row0, col0, stack, TERM_PICS_STACK, changed);
    return;
  }
  int again = 0;
  int m = ctui_wm_term_vt_images(tp->vt, ims, n, &again);
  draw_list(tp, row0, col0, ims, m < n ? m : n, changed);
  free(ims);
}

void term_pics_hide(TERM_UI *ui) {
  for (int t = 0; t < ui->mux.tab_count; t++) {
    CTUI_WM_TERM_PANE *ps[TERM_MAX_PLACES];
    int n = ctui_wm_term_mux_panes(ui->mux.tabs[t], ps, TERM_MAX_PLACES);
    for (int i = 0; i < n && i < TERM_MAX_PLACES; i++) {
      TERM_PANE *tp = ps[i]->data;
      if (tp && tp->npics && tp->pics_frame != ui->frame) {
        term_pics_drop(tp);
      }
    }
  }
}
