/* a web page's pictures (plugins/img: PNG, JPEG, GIF, WebP through their
 * libraries, the GIF's first frame and the scaling ours) decoded, at a
 * size from the first byte; a decoded picture fits what was asked */
#include "fuzz.h"

#include "imgdec.h"

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
  if (size < 1) {
    return 0;
  }
  int max = data[0] < 128 ? 0 : data[0] - 120;
  unsigned char *rgba = NULL;
  int w = 0, h = 0, nw = 0, nh = 0;
  char err[256];
  if (ctui_wm_imgdec_decode(data + 1, size - 1, max, &rgba, &w, &h, &nw, &nh,
                            err, sizeof err) == 0) {
    FUZZ_CHECK(rgba && w > 0 && h > 0 && nw >= w && nh >= h &&
                   (!max || (w <= max && h <= max)) &&
                   (long long)nw * nh <= CTUI_WM_IMGDEC_MAX_AREA,
               "decoded %dx%d of %dx%d (max %d)", w, h, nw, nh, max);
    unsigned sum = 0;
    for (size_t i = 0; i < (size_t)w * (size_t)h * 4; i++) {
      sum += rgba[i];
    }
    (void)sum;
  } else {
    FUZZ_CHECK(!rgba && err[0], "refused, but an image came back or no why");
  }
  free(rgba);
  return 0;
}
