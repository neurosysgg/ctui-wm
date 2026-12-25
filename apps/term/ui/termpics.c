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
  static unsigned count;
  return TERM_PIC_ID_BASE + (count++ % TERM_PIC_ID_SPAN);
}

static int same(const struct TERM_PIC *pic, const CTUI_WM_TERM_VT_IMAGE *image,
                int row0, int col0) {
  const CTUI_WM_TERM_VT_IMAGE *vt_image = &pic->im;
  return pic->row0 == row0 && pic->col0 == col0 && vt_image->id == image->id &&
         vt_image->placement == image->placement &&
         vt_image->gen == image->gen && vt_image->sx == image->sx &&
         vt_image->sy == image->sy && vt_image->sw == image->sw &&
         vt_image->sh == image->sh && vt_image->row == image->row &&
         vt_image->col == image->col && vt_image->cols == image->cols &&
         vt_image->rows == image->rows && vt_image->x == image->x &&
         vt_image->y == image->y && vt_image->w == image->w &&
         vt_image->h == image->h && vt_image->z == image->z;
}

void term_pics_drop(TERM_PANE *pane) {
  for (int i = 0; i < pane->npics; i++) {
    ctui_gfx_kitty_delete(pane->pics[i].id);
  }

  free(pane->pics);
  pane->pics = NULL;
  pane->npics = 0;
}

static void draw_list(TERM_PANE *pane, int row0, int col0,
                      const CTUI_WM_TERM_VT_IMAGE *ims, int count,
                      int changed) {
  int moved =
      pane->npics && (pane->pics[0].row0 != row0 || pane->pics[0].col0 != col0);
  pane->pics_frame = pane->ui->frame;

  if (!changed && !moved && count == pane->npics) {
    return;
  }

  struct TERM_PIC *now = count ? calloc((size_t)count, sizeof *now) : NULL;
  if (count && !now) {
    return;
  }

  /* the old ones still shown keep their ids; the rest go */
  char *kept = pane->npics ? calloc((size_t)pane->npics, 1) : NULL;
  for (int i = 0; i < count; i++) {
    now[i] = (struct TERM_PIC){.im = ims[i], .row0 = row0, .col0 = col0};
    for (int j = 0; kept && j < pane->npics; j++) {
      if (!kept[j] && same(&pane->pics[j], &ims[i], row0, col0)) {
        kept[j] = 1;
        now[i].id = pane->pics[j].id;
        break;
      }
    }
  }

  for (int j = 0; j < pane->npics; j++) {
    if (!kept || !kept[j]) {
      ctui_gfx_kitty_delete(pane->pics[j].id);
    }
  }

  free(kept);
  for (int i = 0; i < count; i++) {
    if (now[i].id) {
      continue;
    }

    const CTUI_WM_TERM_VT_IMAGE *image = &now[i].im;
    int w = 0;
    int h = 0;
    unsigned char *px = ctui_wm_term_vt_image_rgba(pane->vt, image, &w, &h);

    if (!px) {
      continue; /* its pixels not there yet: the next change sends it */
    }

    now[i].id = next_id();
    /* 1-based screen cells, as ctui's graphics calls take them */
    ctui_gfx_display_px(row0 + image->row + 1, col0 + image->col + 1,
                        image->cols, image->rows, image->x, image->y, image->w,
                        image->h, px, w, h, now[i].id, image->z);
    free(px);
  }

  /* those that didn't go (no pixels yet) are left out, to come later */
  int mark_at = 0;
  for (int i = 0; i < count; i++) {
    if (now[i].id) {
      now[mark_at++] = now[i];
    }
  }

  free(pane->pics);
  pane->pics = now;
  pane->npics = mark_at;
}

void term_pics_draw(TERM_PANE *pane, int row0, int col0) {
  CTUI_WM_TERM_VT_IMAGE stack[TERM_PICS_STACK];
  int changed = 0;
  int count =
      ctui_wm_term_vt_images(pane->vt, stack, TERM_PICS_STACK, &changed);

  if (count <= TERM_PICS_STACK) {
    draw_list(pane, row0, col0, stack, count, changed);
    return;
  }

  /* the list is the same until the terminal next changes: read it whole
   * (this call's changed is 0, the first one's counts) */
  CTUI_WM_TERM_VT_IMAGE *ims = malloc((size_t)count * sizeof *ims);
  if (!ims) {
    draw_list(pane, row0, col0, stack, TERM_PICS_STACK, changed);
    return;
  }

  int again = 0;
  int total = ctui_wm_term_vt_images(pane->vt, ims, count, &again);

  draw_list(pane, row0, col0, ims, total < count ? total : count, changed);
  free(ims);
}

void term_pics_hide(TERM_UI *ui) {
  for (int tab_at = 0; tab_at < ui->mux.tab_count; tab_at++) {
    CTUI_WM_TERM_PANE *panes[TERM_MAX_PLACES];
    int count =
        ctui_wm_term_mux_panes(ui->mux.tabs[tab_at], panes, TERM_MAX_PLACES);

    for (int i = 0; i < count && i < TERM_MAX_PLACES; i++) {
      TERM_PANE *pane = panes[i]->data;
      if (pane && pane->npics && pane->pics_frame != ui->frame) {
        term_pics_drop(pane);
      }
    }
  }
}
