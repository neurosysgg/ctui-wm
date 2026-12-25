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

static unsigned char *pic(int w, int h, unsigned char value) {
  unsigned char *buf = malloc((size_t)w * (size_t)h * 4);
  memset(buf, value, (size_t)w * (size_t)h * 4);
  return buf;
}

static void fill(CTUI_WM_PHOTO_DOC *photo, int x, int y, int w, int h,
                 unsigned char value) {
  for (int r = y; r < y + h; r++) {
    memset(photo->px + ((size_t)r * (size_t)photo->w + (size_t)x) * 4, value,
           (size_t)w * 4);
  }
}

static unsigned char at(const CTUI_WM_PHOTO_DOC *photo, int x, int y) {
  return photo->px[((size_t)y * (size_t)photo->w + (size_t)x) * 4];
}

static void test_history(void) {
  CTUI_WM_PHOTO_DOC photo;
  ctui_wm_photo_doc_init(&photo, pic(10, 8, 0), 10, 8, "Open", 0);
  CTUI_TEST_ASSERT(!ctui_wm_photo_doc_dirty(&photo) && photo.n == 0 &&
                       !strcmp(ctui_wm_photo_doc_state(&photo, 0), "Open"),
                   "a fresh document: clean, one state");

  ctui_wm_photo_doc_begin(&photo, "Brush", 2, 2, 2, 2);
  fill(&photo, 2, 2, 2, 2, 9);
  /* the stroke went further: grown before painting there */
  ctui_wm_photo_doc_grow(&photo, 5, 5, 2, 2);
  fill(&photo, 5, 5, 2, 2, 7);
  ctui_wm_photo_doc_commit(&photo);
  CTUI_TEST_ASSERT(photo.n == 1 && photo.steps[0].r.x == 2 &&
                       photo.steps[0].r.w == 5 &&
                       ctui_wm_photo_doc_dirty(&photo),
                   "a step keeping only the box it touched (grown)");
  ctui_wm_photo_doc_undo(&photo);
  CTUI_TEST_ASSERT(at(&photo, 2, 2) == 0 && at(&photo, 6, 6) == 0 &&
                       !ctui_wm_photo_doc_dirty(&photo),
                   "undo puts the box back, clean again");
  ctui_wm_photo_doc_redo(&photo);
  CTUI_TEST_ASSERT(at(&photo, 3, 3) == 9 && at(&photo, 6, 6) == 7 &&
                       at(&photo, 4, 5) == 0,
                   "redo paints it again, the rest of the box untouched");

  ctui_wm_photo_doc_begin(&photo, "Fill", 0, 0, 10, 8);
  fill(&photo, 0, 0, 10, 8, 3);
  ctui_wm_photo_doc_cancel(&photo);
  CTUI_TEST_ASSERT(at(&photo, 0, 0) == 0 && at(&photo, 3, 3) == 9 &&
                       photo.n == 1,
                   "a cancelled step leaves the picture as it was");

  /* a crop: the whole picture and its size */
  unsigned char *buf = calloc(80, 1);
  buf[0] = 255;
  ctui_wm_photo_doc_select(&photo, "Rectangular Marquee", buf);
  ctui_wm_photo_doc_begin_full(&photo, "Crop");
  unsigned char *small = pic(4, 3, 5);

  free(photo.px);
  free(photo.mask);
  photo.mask = NULL;
  photo.px = small;
  photo.w = 4;
  photo.h = 3;
  ctui_wm_photo_doc_commit(&photo);
  CTUI_TEST_ASSERT(photo.n == 3 && photo.w == 4 && !photo.mask,
                   "cropped: 4 x 3");
  ctui_wm_photo_doc_undo(&photo);
  CTUI_TEST_ASSERT(photo.w == 10 && photo.h == 8 && at(&photo, 3, 3) == 9 &&
                       photo.mask && photo.mask[0] == 255,
                   "undoing the crop brings the size and selection back");
  ctui_wm_photo_doc_goto(&photo, 0);
  CTUI_TEST_ASSERT(photo.at == 0 && !photo.mask && at(&photo, 3, 3) == 0,
                   "back to the first state");
  ctui_wm_photo_doc_goto(&photo, 3);
  CTUI_TEST_ASSERT(photo.at == 3 && photo.w == 4, "forward to the last");
  ctui_wm_photo_doc_goto(&photo, 1);
  ctui_wm_photo_doc_begin(&photo, "Brush", 0, 0, 1, 1);
  ctui_wm_photo_doc_commit(&photo);
  CTUI_TEST_ASSERT(photo.n == 2 && photo.at == 2 &&
                       !strcmp(ctui_wm_photo_doc_state(&photo, 2), "Brush"),
                   "a new step drops the undone ones");
  CTUI_TEST_ASSERT(ctui_wm_photo_doc_redo(&photo) == -1, "nothing to redo");

  ctui_wm_photo_doc_select(&photo, "Select All", calloc(80, 1));
  ctui_wm_photo_doc_select(&photo, "Deselect", NULL);
  CTUI_TEST_ASSERT(!photo.mask && photo.last_mask,
                   "deselecting keeps it to reselect");
  ctui_wm_photo_doc_free(&photo);

  /* the cap: oldest steps dropped, never the newest */
  ctui_wm_photo_doc_init(&photo, pic(10, 10, 0), 10, 10, "Open", 1000);
  for (int i = 0; i < 5; i++) {
    ctui_wm_photo_doc_begin(&photo, "Fill", 0, 0, 10,
                            10); /* 800 bytes a step */
    fill(&photo, 0, 0, 10, 10, (unsigned char)(i + 1));
    ctui_wm_photo_doc_commit(&photo);
  }

  CTUI_TEST_ASSERT(
      photo.n == 1 && photo.dropped == 4 && photo.at == 1 &&
          ctui_wm_photo_doc_undo(&photo) == 0 && at(&photo, 0, 0) == 4 &&
          ctui_wm_photo_doc_undo(&photo) == -1,
      "over the cap: only the newest step kept (%d steps)", photo.n);
  ctui_wm_photo_doc_free(&photo);
}

static void test_view(void) {
  CTUI_TEST_ASSERT(fabs(ctui_wm_photo_view_step(1, 1) - 2) < 1e-9 &&
                       fabs(ctui_wm_photo_view_step(1, -1) - 0.6667) < 1e-3 &&
                       fabs(ctui_wm_photo_view_step(0.3, 1) - 0.3333) < 1e-3,
                   "Photoshop's zoom steps");
  CTUI_WM_PHOTO_VIEW view = {.vw = 200, .vh = 100};

  ctui_wm_photo_view_fit(&view, 800, 200);
  CTUI_TEST_ASSERT(fabs(view.zoom - 0.25) < 1e-9 && view.cx == 400,
                   "fit: 800 wide in 200");
  ctui_wm_photo_view_fit(&view, 50, 20);
  CTUI_TEST_ASSERT(view.zoom == 1, "a small picture fits at 100%%, not more");
  view = (CTUI_WM_PHOTO_VIEW){
      .zoom = 1, .cx = 100, .cy = 50, .vw = 200, .vh = 100};
  double image_x;
  double image_y;
  double sx;
  double sy;

  ctui_wm_photo_view_zoom_at(&view, 4, 150, 75);
  ctui_wm_photo_view_to_pic(&view, 150, 75, &image_x, &image_y);
  ctui_wm_photo_view_to_screen(&view, image_x, image_y, &sx, &sy);
  CTUI_TEST_ASSERT(fabs(image_x - 150) < 1e-9 && fabs(image_y - 75) < 1e-9 &&
                       fabs(sx - 150) < 1e-9,
                   "zooming keeps the point under the pointer");
  view.cx = -500;
  ctui_wm_photo_view_clamp(&view, 400, 300);
  CTUI_TEST_ASSERT(view.cx == 25, "panned no further than the edge (%g)",
                   view.cx);

  /* a 4 x 4 picture, left half black, right white; its pyramid */
  unsigned char px[4 * 4 * 4];
  for (int i = 0; i < 16; i++) {
    unsigned char ch = (i % 4) < 2 ? 0 : 255;
    px[i * 4] = px[i * 4 + 1] = px[i * 4 + 2] = ch;
    px[i * 4 + 3] = 255;
  }

  CTUI_WM_PHOTO_PYRAMID pyramid = {0};
  ctui_wm_photo_pyramid_build(&pyramid, px, 4, 4);
  CTUI_TEST_ASSERT(pyramid.n == 1, "a small picture needs no levels");
  ctui_wm_photo_pyramid_free(&pyramid);
  int box_w = 300;
  int box_h = 200;
  unsigned char *big = pic(box_w, box_h, 255);

  for (int y = 0; y < box_h; y++) {
    for (int x = 0; x < box_w / 2; x++) {
      memset(big + ((size_t)y * box_w + (size_t)x) * 4, 0, 3);
    }
  }

  ctui_wm_photo_pyramid_build(&pyramid, big, box_w, box_h);
  CTUI_TEST_ASSERT(pyramid.n == 4 && pyramid.w[1] == 150 && pyramid.w[3] == 38,
                   "levels down to 64 px or so (%d)", pyramid.n);
  unsigned char out[30 * 20 * 4];
  CTUI_WM_PHOTO_VIEW small = {.vw = 30, .vh = 20};
  ctui_wm_photo_view_fit(&small, box_w, box_h);
  unsigned char bg[3] = {128, 128, 128};

  ctui_wm_photo_view_render(&small, &pyramid, out, 30 * 4, bg);
  CTUI_TEST_ASSERT(out[(10 * 30 + 2) * 4] == 0 &&
                       out[(10 * 30 + 27) * 4] == 255,
                   "zoomed out: black left, white right");

  /* an edit, then the levels updated in its box only */
  for (int y = 0; y < 10; y++) {
    memset(big + ((size_t)y * box_w + (size_t)(box_w - 10)) * 4, 0, 40);
  }

  ctui_wm_photo_pyramid_update(&pyramid, big,
                               (CTUI_WM_PHOTO_RECT){box_w - 10, 0, 10, 10});
  CTUI_TEST_ASSERT(pyramid.px[2][((size_t)0 * 75 + 74) * 4] == 0 &&
                       pyramid.px[2][((size_t)10 * 75 + 74) * 4] == 255,
                   "the edit reached level 2, nothing else did");
  /* a view wider than the picture: the pasteboard round it */
  CTUI_WM_PHOTO_VIEW wide = {
      .zoom = 0.05, .cx = box_w / 2.0, .cy = box_h / 2.0, .vw = 30, .vh = 20};

  ctui_wm_photo_view_render(&wide, &pyramid, out, 30 * 4, bg);
  CTUI_TEST_ASSERT(out[0] == 128 && out[1] == 128, "the pasteboard's grey");
  ctui_wm_photo_pyramid_free(&pyramid);

  /* marching ants: a selected square's edge, not its inside */
  unsigned char *buf = calloc((size_t)box_w * box_h, 1);
  ctui_wm_photo_sel_rect(buf, box_w, box_h, 100, 50, 100, 100);
  CTUI_WM_PHOTO_VIEW one = {.zoom = 1,
                            .cx = box_w / 2.0,
                            .cy = box_h / 2.0,
                            .vw = box_w,
                            .vh = box_h};
  unsigned char *out_px = pic(box_w, box_h, 77);

  ctui_wm_photo_view_ants(&one, buf, box_w, box_h, out_px, box_w * 4, 0);
  CTUI_TEST_ASSERT(out_px[((size_t)50 * box_w + 120) * 4] != 77 &&
                       out_px[((size_t)100 * box_w + 150) * 4] == 77 &&
                       out_px[((size_t)10 * box_w + 10) * 4] == 77,
                   "ants on the edge only");
  free(out_px);
  free(buf);
  free(big);
}

static void test_sel(void) {
  int w = 20;
  int h = 10;
  unsigned char a[200];
  unsigned char b[200];

  ctui_wm_photo_sel_rect(a, w, h, 0, 0, 10, 10);
  ctui_wm_photo_sel_rect(b, w, h, 5, 0, 10, 10);
  unsigned char *bytes =
      ctui_wm_photo_sel_combine(a, b, w, h, CTUI_WM_PHOTO_SEL_ADD);
  unsigned char *src_px =
      ctui_wm_photo_sel_combine(a, b, w, h, CTUI_WM_PHOTO_SEL_SUB);
  unsigned char *i =
      ctui_wm_photo_sel_combine(a, b, w, h, CTUI_WM_PHOTO_SEL_AND);

  CTUI_TEST_ASSERT(bytes && bytes[14] == 255 && bytes[16] == 0,
                   "add: the union");
  CTUI_TEST_ASSERT(src_px && src_px[2] == 255 && src_px[7] == 0,
                   "subtract: what's left");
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
  free(bytes);
  free(src_px);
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
  CTUI_WM_PHOTO_CATALOG catalog;
  char err[128] = "";
  CTUI_TEST_ASSERT(
      ctui_wm_photo_catalog_parse(&catalog, CATALOG, err, sizeof err) == 0 &&
          catalog.nfilters == 1 && catalog.filters[0].n == 2 &&
          catalog.nadjust == 2 && catalog.adjust[1].sep,
      "parsed: a menu of two, adjustments with a separator (%s)", err);
  CTUI_WM_PHOTO_ITEM *item =
      ctui_wm_photo_catalog_find(&catalog, "gaussianBlur");
  CTUI_TEST_ASSERT(item && item->nparams == 1 && item->params[0].value == 1 &&
                       !strcmp(item->params[0].unit, "px"),
                   "an item and its slider");
  CTUI_WM_PHOTO_ITEM *photo_item =
      ctui_wm_photo_catalog_find(&catalog, "radialBlur");

  if (!item || !photo_item) {
    ctui_wm_photo_catalog_free(&catalog);
    return;
  }

  item->params[0].value = ctui_wm_photo_param_snap(&item->params[0], 4.04);
  CTUI_BUF buf = {0};

  ctui_wm_photo_item_json(item, &buf);
  CTUI_TEST_ASSERT(
      buf.s && !strcmp(buf.s, "{\"filter\":\"gaussianBlur\",\"radius\":4}"),
      "its JSON with the value set (%s)", buf.s ? buf.s : "");
  photo_item->params[0].value = 1;
  photo_item->params[1].value = 1;
  ctui_wm_photo_item_json(photo_item, &buf);
  CTUI_TEST_ASSERT(photo_item->global && buf.s &&
                       !strcmp(buf.s,
                               "{\"filter\":\"radialBlur\",\"amount\":10,"
                               "\"method\":\"zoom\",\"mono\":true}"),
                   "a choice by its value, a check missing from the base "
                   "added (%s)",
                   buf.s ? buf.s : "");
  char text[32];

  ctui_wm_photo_param_text(&photo_item->params[0], text, sizeof text);
  CTUI_TEST_ASSERT(!strcmp(text, "Zoom"), "a choice shows its label");
  ctui_wm_photo_param_text(&item->params[0], text, sizeof text);
  CTUI_TEST_ASSERT(!strcmp(text, "4.0"), "a number with its step's decimals");
  CTUI_TEST_ASSERT(ctui_wm_photo_param_snap(&item->params[0], 5000) == 1000 &&
                       ctui_wm_photo_param_snap(&item->params[0], -3) == 0.1,
                   "clamped to its range");
  ctui_wm_photo_item_reset(photo_item);
  CTUI_TEST_ASSERT(photo_item->params[0].value == 0, "reset to the default");
  CTUI_TEST_ASSERT(!ctui_wm_photo_catalog_find(&catalog, "-"),
                   "no item called -");
  free(buf.s);
  ctui_wm_photo_catalog_free(&catalog);
  CTUI_TEST_ASSERT(
      ctui_wm_photo_catalog_parse(&catalog, "{nope", err, sizeof err) == -1,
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
