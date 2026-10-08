/* ctui-photo's logic (apps/photo): the document's history (boxes before
 * and after, a crop's whole picture, selections, the cap), the view's
 * zoom steps and coordinates, the pyramid and a rendered view, marching
 * ants, selection masks, the catalog's items and the JSON they send. */

#include "photo/photocatalog.h"
#include "photo/photodoc.h"
#include "photo/photosel.h"
#include "photo/photoview.h"

#include "ctui.h"
#include "ctui_test.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

static unsigned char *pic(int w, int h, unsigned char v) {
  unsigned char *p = malloc((size_t)w * (size_t)h * 4);
  memset(p, v, (size_t)w * (size_t)h * 4);
  return p;
}

static void fill(CTUI_WM_PHOTO_DOC *d, int x, int y, int w, int h,
                 unsigned char v) {
  for (int r = y; r < y + h; r++) {
    memset(d->px + ((size_t)r * (size_t)d->w + (size_t)x) * 4, v,
           (size_t)w * 4);
  }
}

static unsigned char at(const CTUI_WM_PHOTO_DOC *d, int x, int y) {
  return d->px[((size_t)y * (size_t)d->w + (size_t)x) * 4];
}

static void test_history(void) {
  CTUI_WM_PHOTO_DOC d;
  ctui_wm_photo_doc_init(&d, pic(10, 8, 0), 10, 8, "Open", 0);
  CTUI_TEST_ASSERT(!ctui_wm_photo_doc_dirty(&d) && d.n == 0 &&
                       !strcmp(ctui_wm_photo_doc_state(&d, 0), "Open"),
                   "a fresh document: clean, one state");

  ctui_wm_photo_doc_begin(&d, "Brush", 2, 2, 2, 2);
  fill(&d, 2, 2, 2, 2, 9);
  /* the stroke went further: grown before painting there */
  ctui_wm_photo_doc_grow(&d, 5, 5, 2, 2);
  fill(&d, 5, 5, 2, 2, 7);
  ctui_wm_photo_doc_commit(&d);
  CTUI_TEST_ASSERT(d.n == 1 && d.steps[0].r.x == 2 && d.steps[0].r.w == 5 &&
                       ctui_wm_photo_doc_dirty(&d),
                   "a step keeping only the box it touched (grown)");
  ctui_wm_photo_doc_undo(&d);
  CTUI_TEST_ASSERT(at(&d, 2, 2) == 0 && at(&d, 6, 6) == 0 &&
                       !ctui_wm_photo_doc_dirty(&d),
                   "undo puts the box back, clean again");
  ctui_wm_photo_doc_redo(&d);
  CTUI_TEST_ASSERT(at(&d, 3, 3) == 9 && at(&d, 6, 6) == 7 && at(&d, 4, 5) == 0,
                   "redo paints it again, the rest of the box untouched");

  ctui_wm_photo_doc_begin(&d, "Fill", 0, 0, 10, 8);
  fill(&d, 0, 0, 10, 8, 3);
  ctui_wm_photo_doc_cancel(&d);
  CTUI_TEST_ASSERT(at(&d, 0, 0) == 0 && at(&d, 3, 3) == 9 && d.n == 1,
                   "a cancelled step leaves the picture as it was");

  /* a crop: the whole picture and its size */
  unsigned char *m = calloc(80, 1);
  m[0] = 255;
  ctui_wm_photo_doc_select(&d, "Rectangular Marquee", m);
  ctui_wm_photo_doc_begin_full(&d, "Crop");
  unsigned char *small = pic(4, 3, 5);
  free(d.px);
  free(d.mask);
  d.mask = NULL;
  d.px = small;
  d.w = 4;
  d.h = 3;
  ctui_wm_photo_doc_commit(&d);
  CTUI_TEST_ASSERT(d.n == 3 && d.w == 4 && !d.mask, "cropped: 4 x 3");
  ctui_wm_photo_doc_undo(&d);
  CTUI_TEST_ASSERT(d.w == 10 && d.h == 8 && at(&d, 3, 3) == 9 && d.mask &&
                       d.mask[0] == 255,
                   "undoing the crop brings the size and selection back");
  ctui_wm_photo_doc_goto(&d, 0);
  CTUI_TEST_ASSERT(d.at == 0 && !d.mask && at(&d, 3, 3) == 0,
                   "back to the first state");
  ctui_wm_photo_doc_goto(&d, 3);
  CTUI_TEST_ASSERT(d.at == 3 && d.w == 4, "forward to the last");
  ctui_wm_photo_doc_goto(&d, 1);
  ctui_wm_photo_doc_begin(&d, "Brush", 0, 0, 1, 1);
  ctui_wm_photo_doc_commit(&d);
  CTUI_TEST_ASSERT(d.n == 2 && d.at == 2 &&
                       !strcmp(ctui_wm_photo_doc_state(&d, 2), "Brush"),
                   "a new step drops the undone ones");
  CTUI_TEST_ASSERT(ctui_wm_photo_doc_redo(&d) == -1, "nothing to redo");

  ctui_wm_photo_doc_select(&d, "Select All", calloc(80, 1));
  ctui_wm_photo_doc_select(&d, "Deselect", NULL);
  CTUI_TEST_ASSERT(!d.mask && d.last_mask, "deselecting keeps it to reselect");
  ctui_wm_photo_doc_free(&d);

  /* the cap: oldest steps dropped, never the newest */
  ctui_wm_photo_doc_init(&d, pic(10, 10, 0), 10, 10, "Open", 1000);
  for (int i = 0; i < 5; i++) {
    ctui_wm_photo_doc_begin(&d, "Fill", 0, 0, 10, 10); /* 800 bytes a step */
    fill(&d, 0, 0, 10, 10, (unsigned char)(i + 1));
    ctui_wm_photo_doc_commit(&d);
  }
  CTUI_TEST_ASSERT(d.n == 1 && d.dropped == 4 && d.at == 1 &&
                       ctui_wm_photo_doc_undo(&d) == 0 && at(&d, 0, 0) == 4 &&
                       ctui_wm_photo_doc_undo(&d) == -1,
                   "over the cap: only the newest step kept (%d steps)", d.n);
  ctui_wm_photo_doc_free(&d);
}

static void test_view(void) {
  CTUI_TEST_ASSERT(fabs(ctui_wm_photo_view_step(1, 1) - 2) < 1e-9 &&
                       fabs(ctui_wm_photo_view_step(1, -1) - 0.6667) < 1e-3 &&
                       fabs(ctui_wm_photo_view_step(0.3, 1) - 0.3333) < 1e-3,
                   "Photoshop's zoom steps");
  CTUI_WM_PHOTO_VIEW v = {.vw = 200, .vh = 100};
  ctui_wm_photo_view_fit(&v, 800, 200);
  CTUI_TEST_ASSERT(fabs(v.zoom - 0.25) < 1e-9 && v.cx == 400,
                   "fit: 800 wide in 200");
  ctui_wm_photo_view_fit(&v, 50, 20);
  CTUI_TEST_ASSERT(v.zoom == 1, "a small picture fits at 100%%, not more");
  v = (CTUI_WM_PHOTO_VIEW){
      .zoom = 1, .cx = 100, .cy = 50, .vw = 200, .vh = 100};
  double ix, iy, sx, sy;
  ctui_wm_photo_view_zoom_at(&v, 4, 150, 75);
  ctui_wm_photo_view_to_pic(&v, 150, 75, &ix, &iy);
  ctui_wm_photo_view_to_screen(&v, ix, iy, &sx, &sy);
  CTUI_TEST_ASSERT(fabs(ix - 150) < 1e-9 && fabs(iy - 75) < 1e-9 &&
                       fabs(sx - 150) < 1e-9,
                   "zooming keeps the point under the pointer");
  v.cx = -500;
  ctui_wm_photo_view_clamp(&v, 400, 300);
  CTUI_TEST_ASSERT(v.cx == 25, "panned no further than the edge (%g)", v.cx);

  /* a 4 x 4 picture, left half black, right white; its pyramid */
  unsigned char px[4 * 4 * 4];
  for (int i = 0; i < 16; i++) {
    unsigned char c = (i % 4) < 2 ? 0 : 255;
    px[i * 4] = px[i * 4 + 1] = px[i * 4 + 2] = c;
    px[i * 4 + 3] = 255;
  }
  CTUI_WM_PHOTO_PYRAMID pyr = {0};
  ctui_wm_photo_pyramid_build(&pyr, px, 4, 4);
  CTUI_TEST_ASSERT(pyr.n == 1, "a small picture needs no levels");
  ctui_wm_photo_pyramid_free(&pyr);
  int bw = 300, bh = 200;
  unsigned char *big = pic(bw, bh, 255);
  for (int y = 0; y < bh; y++) {
    for (int x = 0; x < bw / 2; x++) {
      memset(big + ((size_t)y * bw + (size_t)x) * 4, 0, 3);
    }
  }
  ctui_wm_photo_pyramid_build(&pyr, big, bw, bh);
  CTUI_TEST_ASSERT(pyr.n == 4 && pyr.w[1] == 150 && pyr.w[3] == 38,
                   "levels down to 64 px or so (%d)", pyr.n);
  unsigned char out[30 * 20 * 4];
  CTUI_WM_PHOTO_VIEW small = {.vw = 30, .vh = 20};
  ctui_wm_photo_view_fit(&small, bw, bh);
  unsigned char bg[3] = {128, 128, 128};
  ctui_wm_photo_view_render(&small, &pyr, out, 30 * 4, bg);
  CTUI_TEST_ASSERT(out[(10 * 30 + 2) * 4] == 0 &&
                       out[(10 * 30 + 27) * 4] == 255,
                   "zoomed out: black left, white right");
  /* an edit, then the levels updated in its box only */
  for (int y = 0; y < 10; y++) {
    memset(big + ((size_t)y * bw + (size_t)(bw - 10)) * 4, 0, 40);
  }
  ctui_wm_photo_pyramid_update(&pyr, big,
                               (CTUI_WM_PHOTO_RECT){bw - 10, 0, 10, 10});
  CTUI_TEST_ASSERT(pyr.px[2][((size_t)0 * 75 + 74) * 4] == 0 &&
                       pyr.px[2][((size_t)10 * 75 + 74) * 4] == 255,
                   "the edit reached level 2, nothing else did");
  /* a view wider than the picture: the pasteboard round it */
  CTUI_WM_PHOTO_VIEW wide = {
      .zoom = 0.05, .cx = bw / 2.0, .cy = bh / 2.0, .vw = 30, .vh = 20};
  ctui_wm_photo_view_render(&wide, &pyr, out, 30 * 4, bg);
  CTUI_TEST_ASSERT(out[0] == 128 && out[1] == 128, "the pasteboard's grey");
  ctui_wm_photo_pyramid_free(&pyr);

  /* marching ants: a selected square's edge, not its inside */
  unsigned char *m = calloc((size_t)bw * bh, 1);
  ctui_wm_photo_sel_rect(m, bw, bh, 100, 50, 100, 100);
  CTUI_WM_PHOTO_VIEW one = {
      .zoom = 1, .cx = bw / 2.0, .cy = bh / 2.0, .vw = bw, .vh = bh};
  unsigned char *o = pic(bw, bh, 77);
  ctui_wm_photo_view_ants(&one, m, bw, bh, o, bw * 4, 0);
  CTUI_TEST_ASSERT(o[((size_t)50 * bw + 120) * 4] != 77 &&
                       o[((size_t)100 * bw + 150) * 4] == 77 &&
                       o[((size_t)10 * bw + 10) * 4] == 77,
                   "ants on the edge only");
  free(o);
  free(m);
  free(big);
}

static void test_sel(void) {
  int w = 20, h = 10;
  unsigned char a[200], b[200];
  ctui_wm_photo_sel_rect(a, w, h, 0, 0, 10, 10);
  ctui_wm_photo_sel_rect(b, w, h, 5, 0, 10, 10);
  unsigned char *u =
      ctui_wm_photo_sel_combine(a, b, w, h, CTUI_WM_PHOTO_SEL_ADD);
  unsigned char *s =
      ctui_wm_photo_sel_combine(a, b, w, h, CTUI_WM_PHOTO_SEL_SUB);
  unsigned char *i =
      ctui_wm_photo_sel_combine(a, b, w, h, CTUI_WM_PHOTO_SEL_AND);
  CTUI_TEST_ASSERT(u && u[14] == 255 && u[16] == 0, "add: the union");
  CTUI_TEST_ASSERT(s && s[2] == 255 && s[7] == 0, "subtract: what's left");
  CTUI_TEST_ASSERT(i && i[2] == 0 && i[7] == 255, "intersect");
  unsigned char *none =
      ctui_wm_photo_sel_combine(b, b, w, h, CTUI_WM_PHOTO_SEL_SUB);
  CTUI_TEST_ASSERT(!none, "nothing left: no selection");
  unsigned char *inv = ctui_wm_photo_sel_invert(a, w, h);
  CTUI_TEST_ASSERT(inv && inv[0] == 0 && inv[15] == 255, "inverse");
  ctui_wm_photo_sel_ellipse(a, w, h, 0, 0, 20, 10);
  CTUI_TEST_ASSERT(a[5 * 20 + 10] == 255 && a[0] == 0 && a[5 * 20] > 0 &&
                       a[5 * 20] < 255,
                   "an ellipse, its edge soft (%d)", a[5 * 20]);
  CTUI_TEST_ASSERT(ctui_wm_photo_sel_mode(1, 1) == CTUI_WM_PHOTO_SEL_AND &&
                       ctui_wm_photo_sel_mode(0, 1) == CTUI_WM_PHOTO_SEL_SUB,
                   "shift / alt as modes");
  free(u);
  free(s);
  free(i);
  free(inv);
}

static const char CATALOG[] =
    "{\"filters\":[{\"menu\":\"Blur\",\"items\":["
    "{\"id\":\"gaussianBlur\",\"label\":\"Gaussian Blur…\",\"global\":false,"
    "\"base\":{\"filter\":\"gaussianBlur\",\"radius\":1},\"params\":["
    "{\"key\":\"radius\",\"label\":\"Radius\",\"type\":\"num\",\"min\":0.1,"
    "\"max\":1000,\"default\":1,\"step\":0.1,\"unit\":\"px\"}]},"
    "{\"id\":\"radialBlur\",\"label\":\"Radial Blur…\",\"global\":true,"
    "\"base\":{\"filter\":\"radialBlur\",\"amount\":10,\"method\":\"spin\"},"
    "\"params\":[{\"key\":\"method\",\"label\":\"Blur Method\",\"type\":"
    "\"choice\",\"choices\":[[\"spin\",\"Spin\"],[\"zoom\",\"Zoom\"]],"
    "\"default\":\"spin\"},{\"key\":\"mono\",\"label\":\"Mono\",\"type\":"
    "\"bool\",\"default\":false}]}]}],"
    "\"adjustments\":[{\"id\":\"invert\",\"label\":\"Invert\",\"global\":false,"
    "\"base\":{\"adjust\":\"invert\"},\"params\":[]},{\"id\":\"-\"}]}";

static void test_catalog(void) {
  CTUI_WM_PHOTO_CATALOG c;
  char err[128] = "";
  CTUI_TEST_ASSERT(
      ctui_wm_photo_catalog_parse(&c, CATALOG, err, sizeof err) == 0 &&
          c.nfilters == 1 && c.filters[0].n == 2 && c.nadjust == 2 &&
          c.adjust[1].sep,
      "parsed: a menu of two, adjustments with a separator (%s)", err);
  CTUI_WM_PHOTO_ITEM *g = ctui_wm_photo_catalog_find(&c, "gaussianBlur");
  CTUI_TEST_ASSERT(g && g->nparams == 1 && g->params[0].value == 1 &&
                       !strcmp(g->params[0].unit, "px"),
                   "an item and its slider");
  CTUI_WM_PHOTO_ITEM *r = ctui_wm_photo_catalog_find(&c, "radialBlur");
  if (!g || !r) {
    ctui_wm_photo_catalog_free(&c);
    return;
  }
  g->params[0].value = ctui_wm_photo_param_snap(&g->params[0], 4.04);
  CTUI_BUF b = {0};
  ctui_wm_photo_item_json(g, &b);
  CTUI_TEST_ASSERT(
      b.s && !strcmp(b.s, "{\"filter\":\"gaussianBlur\",\"radius\":4}"),
      "its JSON with the value set (%s)", b.s ? b.s : "");
  r->params[0].value = 1;
  r->params[1].value = 1;
  ctui_wm_photo_item_json(r, &b);
  CTUI_TEST_ASSERT(r->global && b.s &&
                       !strcmp(b.s, "{\"filter\":\"radialBlur\",\"amount\":10,"
                                    "\"method\":\"zoom\",\"mono\":true}"),
                   "a choice by its value, a check missing from the base "
                   "added (%s)",
                   b.s ? b.s : "");
  char t[32];
  ctui_wm_photo_param_text(&r->params[0], t, sizeof t);
  CTUI_TEST_ASSERT(!strcmp(t, "Zoom"), "a choice shows its label");
  ctui_wm_photo_param_text(&g->params[0], t, sizeof t);
  CTUI_TEST_ASSERT(!strcmp(t, "4.0"), "a number with its step's decimals");
  CTUI_TEST_ASSERT(ctui_wm_photo_param_snap(&g->params[0], 5000) == 1000 &&
                       ctui_wm_photo_param_snap(&g->params[0], -3) == 0.1,
                   "clamped to its range");
  ctui_wm_photo_item_reset(r);
  CTUI_TEST_ASSERT(r->params[0].value == 0, "reset to the default");
  CTUI_TEST_ASSERT(!ctui_wm_photo_catalog_find(&c, "-"), "no item called -");
  free(b.s);
  ctui_wm_photo_catalog_free(&c);
  CTUI_TEST_ASSERT(ctui_wm_photo_catalog_parse(&c, "{nope", err, sizeof err) ==
                       -1,
                   "bad JSON refused");
}

int main(void) {
  ctui_log_init(E_ALL);
  test_history();
  test_view();
  test_sel();
  test_catalog();
  return ctui_test_summary();
}
