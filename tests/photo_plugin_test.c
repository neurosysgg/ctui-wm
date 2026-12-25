/* plugins/photo.so (ctui-rs's libctuirs_photo.a behind plugin.h's `photo`
 * slot), loaded through the loader as ctui-photo does: every slot there,
 * a PNG made and read back, a catalog item applied inside a mask, a
 * develop session over the picture, a brush stroke. Built only with
 * ctui-rs there. */
/* setenv() is POSIX, not C11 */
#define _POSIX_C_SOURCE 200809L

#include "base/plugin.h"

#include "ctui.h"
#include "ctui_test.h"

#include <stdlib.h>
#include <string.h>

enum { W = 16, H = 12 };

static void test_photo(void) {
  char err[256] = "";
  setenv("CTUI_WM_PLUGIN_PATH", "plugins", 1);
  const CTUI_WM_PLUGIN *plugin =
      ctui_wm_plugin_load("photo", NULL, err, sizeof err);

  CTUI_TEST_ASSERT(plugin && plugin->photo,
                   "plugins/photo.so loads, its photo slot (%s)", err);
  if (!plugin || !plugin->photo) {
    return;
  }

  const CTUI_WM_PHOTO_OPS *ops = plugin->photo;
  /* every slot filled: the table is all function pointers */
  const void *const *slot = (const void *const *)(const void *)ops;
  int empty = 0;

  for (size_t i = 0; i < sizeof *ops / sizeof(void *); i++) {
    empty += slot[i] == NULL;
  }

  CTUI_TEST_ASSERT(empty == 0, "no slot left NULL (%d)", empty);
  CTUI_TEST_ASSERT(strstr(ops->version(), "ctuirs-photo"), "its version: %s",
                   ops->version());

  unsigned char px[W * H * 4];
  for (int i = 0; i < W * H; i++) {
    px[i * 4] = (unsigned char)(i * 3);
    px[i * 4 + 1] = 100;
    px[i * 4 + 2] = 200;
    px[i * 4 + 3] = 255;
  }

  unsigned char *file = NULL;
  unsigned char *back = NULL;
  size_t len = 0;
  int w = 0;
  int h = 0;

  CTUI_TEST_ASSERT(
      ops->encode(px, W, H, "png", 90, &file, &len, err, sizeof err) == 0 &&
          ops->kind(file, len) && !strcmp(ops->kind(file, len), "png"),
      "a PNG made (%s)", err);
  CTUI_TEST_ASSERT(ops->decode(file, len, 0, &back, &w, &h, err, sizeof err) ==
                           0 &&
                       w == W && h == H && !memcmp(back, px, sizeof px),
                   "and read back the same (%s)", err);
  free(file);
  free(back);

  unsigned char mask[W * H] = {0};
  mask[W + 1] = 255;
  unsigned char was0 = px[0];
  unsigned char was = px[(W + 1) * 4];
  CTUI_TEST_ASSERT(ops->apply(px, W, H, mask, "{\"adjust\":\"invert\"}", NULL,
                              NULL, err, sizeof err) == 0 &&
                       px[0] == was0 && px[(W + 1) * 4] == 255 - was,
                   "an adjustment inside the mask only (%s)", err);
  char *cat = ops->catalog();

  CTUI_TEST_ASSERT(cat && strstr(cat, "\"menu\":\"Blur\""), "the catalog");
  free(cat);

  CTUI_WM_PHOTO_DEV *dev = ops->dev_open_rgba(px, W, H, 0, err, sizeof err);
  CTUI_TEST_ASSERT(dev && ops->dev_set(dev, "light.exposure", 0.5) == 0,
                   "a develop session over the picture (%s)", err);
  unsigned char *out = NULL;

  CTUI_TEST_ASSERT(dev &&
                       ops->dev_render(dev, 8, 8, 1, &out, &w, &h, NULL, err,
                                       sizeof err) == 0 &&
                       w == 8 && h == 6,
                   "rendered to fit 8 x 8 (%s)", err);
  free(out);
  ops->dev_free(dev);

  CTUI_WM_PHOTO_BRUSH brush = {.size = 3,
                               .hardness = 1,
                               .opacity = 1,
                               .flow = 1,
                               .spacing = 0.1f,
                               .color = {0, 0, 0, 1}};
  double line[] = {2, 6, 14, 6};
  int box[4] = {0};

  CTUI_TEST_ASSERT(ops->stroke(px, W, H, &brush, line, 2, NULL, box) == 0 &&
                       box[2] > 0 && px[(6 * W + 8) * 4 + 2] < 40,
                   "a brush stroke, through the brush's copy");

  ctui_wm_plugin_unload_all();
}

int main(void) {
  ctui_log_init(E_ALL);
  test_photo();
  return ctui_test_summary();
}
