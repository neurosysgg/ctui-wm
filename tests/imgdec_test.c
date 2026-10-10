/* plugins/img's decoding (imgdec.c) on small pictures in tests/data/img/
 * (made with ImageMagick): a PNG with clear and half-clear pixels, a
 * JPEG scaled down while it's decoded, an interlaced GIF with a clear
 * colour, a lossless WebP; told apart by their bytes; what isn't one,
 * a truncated one, a huge one refused before its pixels exist; an
 * animated GIF's and WebP's frames composed, their gaps, cut short. */
#define _GNU_SOURCE

#include "imgdec.h"

#include "ctui.h"
#include "ctui_test.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static unsigned char *slurp(const char *name, size_t *len) {
  char path[256];
  snprintf(path, sizeof path, "tests/data/img/%s", name);
  FILE *f = fopen(path, "rb");
  if (!f) {
    *len = 0;
    return NULL;
  }
  fseek(f, 0, SEEK_END);
  long n = ftell(f);
  fseek(f, 0, SEEK_SET);
  if (n < 0) {
    fclose(f);
    *len = 0;
    return NULL;
  }
  unsigned char *b = malloc((size_t)n + 1);
  if (!b) {
    fclose(f);
    *len = 0;
    return NULL;
  }
  *len = fread(b, 1, (size_t)n, f);
  fclose(f);
  return b;
}

static const unsigned char *px(const unsigned char *rgba, int w, int x, int y) {
  return rgba + ((size_t)y * (size_t)w + (size_t)x) * 4;
}

int main(void) {
  ctui_log_init(E_ALL);
  char err[256];
  unsigned char *rgba;
  int w = 0, h = 0, nw = 0, nh = 0;
  size_t len;

  unsigned char *png = slurp("a.png", &len);
  int rc = ctui_wm_imgdec_decode(png, len, 0, &rgba, &w, &h, &nw, &nh, err,
                                 sizeof err);
  CTUI_TEST_ASSERT(ctui_wm_imgdec_kind(png, len) == 'p' && rc == 0 && w == 4 &&
                       h == 3 && nw == 4 && px(rgba, w, 0, 0)[0] == 255 &&
                       px(rgba, w, 0, 0)[3] == 255 &&
                       px(rgba, w, 1, 0)[3] == 0 &&
                       px(rgba, w, 3, 2)[2] == 255 &&
                       px(rgba, w, 3, 2)[3] > 100 && px(rgba, w, 3, 2)[3] < 160,
                   "a PNG: red, clear, half-clear blue (%s)", err);
  free(rgba);
  /* cut short */
  CTUI_TEST_ASSERT(ctui_wm_imgdec_decode(png, len / 2, 0, &rgba, &w, &h, NULL,
                                         NULL, err, sizeof err) == -1 &&
                       !rgba && err[0],
                   "a truncated PNG: an error (%s)", err);
  free(png);

  unsigned char *jpg = slurp("b.jpg", &len);
  rc = ctui_wm_imgdec_decode(jpg, len, 0, &rgba, &w, &h, &nw, &nh, err,
                             sizeof err);
  CTUI_TEST_ASSERT(ctui_wm_imgdec_kind(jpg, len) == 'j' && rc == 0 &&
                       w == 400 && h == 200 && px(rgba, w, 200, 2)[0] > 200 &&
                       px(rgba, w, 200, 197)[2] > 200 &&
                       px(rgba, w, 0, 0)[3] == 255,
                   "a JPEG: red at the top, blue at the bottom (%s)", err);
  free(rgba);
  rc = ctui_wm_imgdec_decode(jpg, len, 64, &rgba, &w, &h, &nw, &nh, err,
                             sizeof err);
  /* turbojpeg's 1/8 (50 px) is 3/4 of 64 or more: taken as it is */
  CTUI_TEST_ASSERT(
      rc == 0 && w == 50 && h == 25 && nw == 400 && nh == 200 &&
          px(rgba, w, 25, 0)[0] > 180 && px(rgba, w, 25, 24)[2] > 180,
      "fitted into 64 px at a fast factor: %d x %d, its own size %d x %d", w, h,
      nw, nh);
  free(rgba);
  rc = ctui_wm_imgdec_decode(jpg, len, 120, &rgba, &w, &h, &nw, &nh, err,
                             sizeof err);
  CTUI_TEST_ASSERT(rc == 0 && w == 100 && h == 50,
                   "into 120 px: 1/4 (100 px), not 1/8 (under 3/4): %d x %d", w,
                   h);
  free(rgba);
  rc = ctui_wm_imgdec_decode(jpg, len, 300, &rgba, &w, &h, &nw, &nh, err,
                             sizeof err);
  CTUI_TEST_ASSERT(rc == 0 && w == 300 && h == 150 &&
                       px(rgba, w, 150, 2)[0] > 200,
                   "into 300 px: whole (1/2 is under 3/4), then shrunk: %d x "
                   "%d",
                   w, h);
  free(rgba);
  free(jpg);

  unsigned char *gif = slurp("c.gif", &len);
  rc = ctui_wm_imgdec_decode(gif, len, 0, &rgba, &w, &h, NULL, NULL, err,
                             sizeof err);
  CTUI_TEST_ASSERT(
      ctui_wm_imgdec_kind(gif, len) == 'g' && rc == 0 && w == 6 && h == 9 &&
          px(rgba, w, 1, 5)[3] == 255 && px(rgba, w, 1, 5)[0] == 0 &&
          px(rgba, w, 4, 2)[0] == 255 && px(rgba, w, 4, 2)[3] == 255 &&
          px(rgba, w, 0, 0)[3] == 0 && px(rgba, w, 5, 8)[3] == 0,
      "an interlaced GIF: its black and red pixels in their rows, "
      "the rest clear (%s)",
      err);
  free(rgba);
  free(gif);

  unsigned char *webp = slurp("d.webp", &len);
  rc = ctui_wm_imgdec_decode(webp, len, 0, &rgba, &w, &h, NULL, NULL, err,
                             sizeof err);
  CTUI_TEST_ASSERT(ctui_wm_imgdec_kind(webp, len) == 'w' && rc == 0 && w == 8 &&
                       h == 8 && px(rgba, w, 4, 4)[0] == 0x33 &&
                       px(rgba, w, 4, 4)[1] == 0x66 &&
                       px(rgba, w, 4, 4)[2] == 0x99,
                   "a WebP: #336699 (%s)", err);
  free(rgba);
  free(webp);

  unsigned char *svg = slurp("e.svg", &len);
  CTUI_TEST_ASSERT(ctui_wm_imgdec_kind(svg, len) == 0 &&
                       ctui_wm_imgdec_decode(svg, len, 0, &rgba, &w, &h, NULL,
                                             NULL, err, sizeof err) == -1 &&
                       !rgba,
                   "an SVG: not one it reads (%s)", err);
  free(svg);

  /* a PNG header claiming 20000 x 20000: refused before the pixels */
  static const unsigned char huge[] = {
      0x89, 'P', 'N', 'G', '\r', '\n', 0x1a, '\n', 0,    0, 0,    13,
      'I',  'H', 'D', 'R', 0,    0,    0x4e, 0x20, 0,    0, 0x4e, 0x20,
      8,    6,   0,   0,   0,    0xe3, 0x70, 0x46, 0x39, 0, 0,    0,
      0,    'I', 'D', 'A', 'T',  0x35, 0xaf, 0x06, 0x1e};
  CTUI_TEST_ASSERT(ctui_wm_imgdec_decode(huge, sizeof huge, 0, &rgba, &w, &h,
                                         NULL, NULL, err, sizeof err) == -1 &&
                       !rgba,
                   "a huge one refused (%s)", err);
  CTUI_TEST_ASSERT(strstr(err, "too big") != NULL,
                   "by its size, before its pixels: '%s'", err);
  /* a 2 x 2 shrunk to 1 x 1: the clear pixel doesn't darken it */
  const unsigned char four[16] = {255, 0, 0, 255, 255, 0, 0, 255,
                                  0,   0, 0, 0,   255, 0, 0, 255};
  unsigned char one[4];
  ctui_wm_imgdec_shrink(four, 2, 2, one, 1, 1);
  CTUI_TEST_ASSERT(one[0] == 255 && one[1] == 0 && one[3] > 180 && one[3] < 200,
                   "shrinking: premultiplied (%d %d %d %d)", one[0], one[1],
                   one[2], one[3]);
  /* the resampler against the area average in floating point, on a
   * picture with clear and half-clear parts, at odd ratios */
  int sw = 97, sh = 61;
  unsigned char *big = malloc((size_t)sw * sh * 4);
  srand(7);
  for (int i = 0; i < sw * sh; i++) {
    big[i * 4] = (unsigned char)rand();
    big[i * 4 + 1] = (unsigned char)(i * 3);
    big[i * 4 + 2] = (unsigned char)(i / sw * 4);
    big[i * 4 + 3] = i % 7 == 0 ? 0 : i % 5 == 0 ? 128 : 255;
  }
  static const int SIZES[][2] = {{40, 23}, {97, 61}, {1, 1}, {13, 60}};
  int worst = 0;
  for (int t = 0; t < 4; t++) {
    int dw = SIZES[t][0], dh = SIZES[t][1];
    unsigned char *got = malloc((size_t)dw * dh * 4);
    ctui_wm_imgdec_shrink(big, sw, sh, got, dw, dh);
    double fx = (double)sw / dw, fy = (double)sh / dh;
    for (int y = 0; y < dh; y++) {
      for (int x = 0; x < dw; x++) {
        double acc[4] = {0}, area = 0;
        for (int j = (int)(y * fy); j < sh && j < (y + 1) * fy; j++) {
          double wy = (j + 1 < (y + 1) * fy ? j + 1 : (y + 1) * fy) -
                      (j > y * fy ? j : y * fy);
          for (int i = (int)(x * fx); i < sw && i < (x + 1) * fx; i++) {
            double wx = (i + 1 < (x + 1) * fx ? i + 1 : (x + 1) * fx) -
                        (i > x * fx ? i : x * fx);
            const unsigned char *q = big + ((size_t)j * sw + i) * 4;
            double a = q[3] * wx * wy;
            for (int c = 0; c < 3; c++) {
              acc[c] += q[c] * a;
            }
            acc[3] += a;
            area += wx * wy;
          }
        }
        const unsigned char *o = got + ((size_t)y * dw + x) * 4;
        for (int c = 0; c < 4; c++) {
          double want =
              c < 3 ? (acc[3] > 0 ? acc[c] / acc[3] : 0) : acc[3] / area;
          int d = (int)(o[c] - want + (o[c] > want ? 0.5 : -0.5));
          d = d < 0 ? -d : d;
          worst = d > worst ? d : worst;
        }
      }
    }
    free(got);
  }
  free(big);
  CTUI_TEST_ASSERT(
      worst <= 1, "the resampler: the float area average within 1 (%d)", worst);
  /* animations: anim.gif is a 4x4 screen -- red (200 ms), a 2x2 green
   * at the top left disposed to the background (0: 100 ms), a 2x2 blue
   * at the bottom right (50 ms) */
  CTUI_WM_IMAGE_FRAME *fr;
  int n;
  unsigned char *agif = slurp("anim.gif", &len);
  rc = ctui_wm_imgdec_frames(agif, len, 0, 10, 1 << 20, &fr, &n, &w, &h, &nw,
                             &nh, err, sizeof err);
  int ok = rc == 0 && n == 3 && w == 4 && h == 4 && nw == 4 && nh == 4;
  CTUI_TEST_ASSERT(ok, "an animated GIF: 3 frames of its screen (%s)", err);
  if (ok) {
    CTUI_TEST_ASSERT(fr[0].gap_ms == 200 && fr[1].gap_ms == 100 &&
                         fr[2].gap_ms == 50,
                     "their gaps: 200, 0 shown as 100, 50 (%d %d %d)",
                     fr[0].gap_ms, fr[1].gap_ms, fr[2].gap_ms);
    CTUI_TEST_ASSERT(
        px(fr[0].rgba, 4, 3, 3)[0] == 255 &&
            px(fr[1].rgba, 4, 0, 0)[1] == 255 &&
            px(fr[1].rgba, 4, 0, 0)[0] == 0 &&
            px(fr[1].rgba, 4, 3, 3)[0] == 255 &&
            px(fr[2].rgba, 4, 0, 0)[3] == 0 &&
            px(fr[2].rgba, 4, 3, 3)[2] == 255 &&
            px(fr[2].rgba, 4, 3, 0)[0] == 255,
        "composed: green over the red, its rectangle cleared after it, blue "
        "over the rest");
  }
  ctui_wm_imgdec_frames_free(fr, n);
  rc = ctui_wm_imgdec_frames(agif, len, 2, 2, 1 << 20, &fr, &n, &w, &h, NULL,
                             NULL, err, sizeof err);
  CTUI_TEST_ASSERT(rc == 0 && n == 2 && w == 2 && h == 2,
                   "at most 2 frames, scaled to fit 2 px (%d, %d x %d)", n, w,
                   h);
  ctui_wm_imgdec_frames_free(fr, n);
  rc = ctui_wm_imgdec_frames(agif, len, 0, 10, 100, &fr, &n, &w, &h, NULL, NULL,
                             err, sizeof err);
  CTUI_TEST_ASSERT(rc == 0 && n == 1,
                   "a budget of 100 bytes: the first frame only (%d)", n);
  ctui_wm_imgdec_frames_free(fr, n);
  CTUI_TEST_ASSERT(ctui_wm_imgdec_frames(agif, len - 6, 0, 10, 1 << 20, &fr, &n,
                                         &w, &h, NULL, NULL, err,
                                         sizeof err) == 0 &&
                       n == 2,
                   "cut inside its last frame: the two before it (%d)", n);
  ctui_wm_imgdec_frames_free(fr, n);
  free(agif);
  unsigned char *awebp = slurp("anim.webp", &len);
  rc = ctui_wm_imgdec_frames(awebp, len, 0, 10, 1 << 20, &fr, &n, &w, &h, &nw,
                             &nh, err, sizeof err);
  ok = rc == 0 && n == 2 && w == 6 && h == 2;
  CTUI_TEST_ASSERT(ok, "an animated WebP: 2 frames (%s)", err);
  if (ok) {
    CTUI_TEST_ASSERT(fr[0].gap_ms == 300 && fr[1].gap_ms == 70 &&
                         px(fr[0].rgba, 6, 5, 1)[0] == 255 &&
                         px(fr[1].rgba, 6, 0, 0)[2] == 255 &&
                         px(fr[1].rgba, 6, 0, 0)[3] == 255,
                     "red for 300 ms, blue for 70 (%d %d)", fr[0].gap_ms,
                     fr[1].gap_ms);
  }
  ctui_wm_imgdec_frames_free(fr, n);
  rc = ctui_wm_imgdec_decode(awebp, len, 0, &rgba, &w, &h, NULL, NULL, err,
                             sizeof err);
  CTUI_TEST_ASSERT(rc == -1, "decode() leaves an animated WebP to frames()");
  free(awebp);
  png = slurp("a.png", &len);
  CTUI_TEST_ASSERT(ctui_wm_imgdec_frames(png, len, 0, 10, 1 << 20, &fr, &n, &w,
                                         &h, NULL, NULL, err,
                                         sizeof err) == -1 &&
                       !fr && !n,
                   "a PNG: no frames (%s)", err);
  free(png);
  unsigned char *still = slurp("d.webp", &len);
  CTUI_TEST_ASSERT(!still || ctui_wm_imgdec_frames(still, len, 0, 10, 1 << 20,
                                                   &fr, &n, &w, &h, NULL, NULL,
                                                   err, sizeof err) == -1,
                   "a still WebP: decode() it (%s)", err);
  free(still);
  return ctui_test_summary();
}
