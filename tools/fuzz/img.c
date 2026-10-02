/* a web page's pictures (plugins/img: PNG, JPEG, GIF, WebP through their
 * libraries, the GIF's first frame and the scaling ours) decoded, at a
 * size from the first byte; a decoded picture fits what was asked. An
 * animated GIF's / WebP's frames too, a few, in a small budget: each the
 * same size, fitting. */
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
  CTUI_WM_IMAGE_FRAME *fr = NULL;
  int n = 0;
  size_t budget = (size_t)(data[0] & 15) << 14;
  if (ctui_wm_imgdec_frames(data + 1, size - 1, max, 1 + (data[0] & 7), budget,
                            &fr, &n, &w, &h, &nw, &nh, err, sizeof err) == 0) {
    FUZZ_CHECK(fr && n >= 1 && n <= 1 + (data[0] & 7) && w > 0 && h > 0 &&
                   (!max || (w <= max && h <= max)) &&
                   (n == 1 || (size_t)w * (size_t)h * 4 * (size_t)n <=
                                  budget + (size_t)w * (size_t)h * 4),
               "%d frames of %dx%d (max %d, budget %zu)", n, w, h, max, budget);
    unsigned sum = 0;
    for (int k = 0; k < n; k++) {
      FUZZ_CHECK(fr[k].rgba && fr[k].gap_ms > 0, "frame %d: gap %d", k,
                 fr[k].gap_ms);
      for (size_t i = 0; i < (size_t)w * (size_t)h * 4; i++) {
        sum += fr[k].rgba[i];
      }
    }
    (void)sum;
  } else {
    FUZZ_CHECK(!fr && !n && err[0], "no frames, but some came or no why");
  }
  ctui_wm_imgdec_frames_free(fr, n);
  return 0;
}
