/* plugins/pix.so (ctui-rs's libctuirs_pix.a behind plugin.h's `image` and
 * `pix` slots), loaded through the loader as the apps do: a picture img
 * doesn't decode (a BMP) known and decoded, a thumbnail fitted, a tagged
 * PNG made and read back, the metadata JSON, junk refused with a reason,
 * and loading again after unloading (it's linked -z nodelete: the Rust
 * side's threads outlive a dlclose). Built only with ctui-rs there. */
/* setenv() is POSIX, not C11 */
#define _POSIX_C_SOURCE 200809L
#define _GNU_SOURCE /* memmem */

#include "base/plugin.h"

#include "ctui.h"
#include "ctui_test.h"

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

static void le16(uint8_t *bytes, unsigned value) {
  bytes[0] = value & 0xff;
  bytes[1] = value >> 8;
}

static void le32(uint8_t *bytes, uint32_t value) {
  le16(bytes, value & 0xffff);
  le16(bytes + 2, value >> 16);
}

/* a w x 2 24-bit BMP (bottom-up): the top row red, the bottom row blue */
static size_t bmp(uint8_t *out, int w) {
  int stride = (w * 3 + 3) & ~3;
  size_t size = 54 + (size_t)stride * 2;

  memset(out, 0, size);
  out[0] = 'B';
  out[1] = 'M';
  le32(out + 2, (uint32_t)size);
  le32(out + 10, 54);
  le32(out + 14, 40);
  le32(out + 18, (uint32_t)w);
  le32(out + 22, 2);
  le16(out + 26, 1);
  le16(out + 28, 24);

  for (int x = 0; x < w; x++) {
    out[54 + x * 3 + 0] = 255;
    out[54 + stride + x * 3 + 2] = 255;
  }

  return size;
}

static void test_pix(void) {
  char err[256] = "";
  setenv("CTUI_WM_PLUGIN_PATH", "plugins", 1);
  const CTUI_WM_PLUGIN *plugin =
      ctui_wm_plugin_load("pix", NULL, err, sizeof err);

  CTUI_TEST_ASSERT(
      plugin && plugin->image && plugin->pix && plugin->pix->thumb &&
          plugin->pix->png && plugin->pix->meta_json,
      "plugins/pix.so loads, with its image and pix slots (%s)", err);
  if (!plugin || !plugin->image || !plugin->pix || !plugin->pix->thumb ||
      !plugin->pix->png || !plugin->pix->meta_json) {
    return;
  }

  uint8_t file[256];
  size_t len = bmp(file, 8);

  CTUI_TEST_ASSERT(plugin->image->kind(file, len) == 'b', "a BMP is 'b'");
  CTUI_TEST_ASSERT(plugin->image->kind("junk", 4) == 0, "junk is nothing");

  unsigned char *px = NULL;
  int w = 0;
  int h = 0;
  int new_w = 0;
  int new_h = 0;
  CTUI_TEST_ASSERT(plugin->image->decode(file, len, 0, &px, &w, &h, &new_w,
                                         &new_h, err, sizeof err) == 0 &&
                       w == 8 && h == 2 && px[0] == 255 && px[2] == 0 &&
                       px[8 * 4 + 2] == 255,
                   "decoded, the top row red (%s)", err);
  const char *text[] = {"Thumb::MTime", "42", NULL};
  unsigned char *png = NULL;
  size_t plen = 0;

  CTUI_TEST_ASSERT(
      plugin->pix->png(px, w, h, text, &png, &plen, err, sizeof err) == 0 &&
          memmem(png, plen,
                 "Thumb::MTime\0"
                 "42",
                 15),
      "a PNG with its tEXt (%s)", err);
  free(px);
  CTUI_TEST_ASSERT(png && plugin->image->kind(png, plen) == 'p',
                   "the PNG is one");
  free(png);

  CTUI_TEST_ASSERT(plugin->pix->thumb(file, len, 4, &px, &w, &h, &new_w, &new_h,
                                      err, sizeof err) == 0 &&
                       w == 4 && h == 1 && new_w == 8 && new_h == 2,
                   "a thumbnail fits 4 x 4, its own size kept (%s)", err);
  free(px);

  err[0] = '\0';
  CTUI_TEST_ASSERT(plugin->image->decode(file, 60, 0, &px, &w, &h, NULL, NULL,
                                         err, sizeof err) == -1 &&
                       err[0],
                   "a cut file is refused with a reason (%s)", err);
  char *json = plugin->pix->meta_json(file, len, err, sizeof err);

  CTUI_TEST_ASSERT(json && strstr(json, "\"format\":\"bmp\"") &&
                       strstr(json, "\"summary\":{"),
                   "metadata as JSON");
  free(json);

  ctui_wm_plugin_unload_all();
  plugin = ctui_wm_plugin_load("pix", NULL, err, sizeof err);
  CTUI_TEST_ASSERT(plugin && plugin->image &&
                       plugin->image->kind(file, len) == 'b',
                   "loads again after unloading (%s)", err);
  ctui_wm_plugin_unload_all();
}

int main(void) {
  ctui_log_init(E_ALL);
  test_pix();
  return ctui_test_summary();
}
