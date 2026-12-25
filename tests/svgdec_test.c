/* plugins/svg's drawing (svgdec.c, librsvg): an SVG's own size from its
 * width / height, its viewBox, or the default; drawn bigger when small,
 * within the bounds asked; straight alpha out of cairo's premultiplied
 * pixels; what isn't one, or one too big, an error. */
#define _GNU_SOURCE

#include "svgdec.h"

#include "ctui.h"
#include "ctui_test.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static unsigned char *g_px;
static int g_width, g_height, g_natural_w, g_natural_h;
static char g_err[256];

static int draw(const char *svg, int max) {
  free(g_px);
  g_px = NULL;
  g_width = g_height = g_natural_w = g_natural_h = 0;

  return ctui_wm_svgdec_decode(svg, strlen(svg), max, &g_px, &g_width,
                               &g_height, &g_natural_w, &g_natural_h, g_err,
                               sizeof g_err);
}

static const unsigned char *at(int x, int y) {
  return g_px + ((size_t)y * g_width + x) * 4;
}

int main(void) {
  ctui_log_init(E_ALL);
  ctui_wm_svgdec_quiet();
  int rc = draw("<svg xmlns='http://www.w3.org/2000/svg' width='18' "
                "height='18'><rect width='9' height='18' fill='#ff0000'/>"
                "<rect x='9' width='9' height='18' fill='#0000ff' "
                "fill-opacity='0.5'/></svg>",
                0);

  CTUI_TEST_ASSERT(rc == 0 && g_natural_w == 18 && g_natural_h == 18 &&
                       g_width == 72 && g_height == 72,
                   "its own size 18 x 18, drawn at 4x (%d: %d x %d, %d x %d) "
                   "%s",
                   rc, g_natural_w, g_natural_h, g_width, g_height, g_err);
  if (rc == 0) {
    const unsigned char *red = at(10, 36);
    const unsigned char *blue = at(60, 36);

    CTUI_TEST_ASSERT(red[0] == 255 && red[1] == 0 && red[2] == 0 &&
                         red[3] == 255 && blue[2] >= 250 && blue[0] < 5 &&
                         blue[3] > 120 && blue[3] < 135,
                     "straight RGBA: red, half-clear blue at full colour "
                     "(%d %d %d %d)",
                     blue[0], blue[1], blue[2], blue[3]);
  }

  rc = draw("<svg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 400 100'>"
            "<circle cx='50' cy='50' r='40'/></svg>",
            200);
  CTUI_TEST_ASSERT(rc == 0 && g_natural_w == 400 && g_natural_h == 100 &&
                       g_width == 200 && g_height == 50,
                   "no width: its viewBox's size, within max (%d x %d, %d x "
                   "%d)",
                   g_natural_w, g_natural_h, g_width, g_height);
  rc = draw("<svg xmlns='http://www.w3.org/2000/svg' width='100%'>"
            "<rect width='10' height='10'/></svg>",
            0);
  CTUI_TEST_ASSERT(rc == 0 && g_natural_w == 300 && g_natural_h == 150 &&
                       g_width == 300,
                   "neither: 300 x 150 (%d x %d)", g_natural_w, g_natural_h);
  rc = draw("<svg xmlns='http://www.w3.org/2000/svg' width='90' height='20'>"
            "<text x='5' y='15' font-size='11'>build passing</text>"
            "<image href='file:///etc/hostname' width='10' height='10'/>"
            "</svg>",
            0);
  CTUI_TEST_ASSERT(rc == 0 && g_natural_w == 90 && g_width == 256,
                   "a badge's text drawn, what it refers to left (%d x %d)",
                   g_width, g_height);
  rc = draw("<svg xmlns='http://www.w3.org/2000/svg' width='9000000' "
            "height='9000000'/>",
            0);
  CTUI_TEST_ASSERT(rc == -1 && !g_px, "a huge one refused: %s", g_err);
  rc = draw("<html><body>not one</body></html>", 0);
  CTUI_TEST_ASSERT(rc == -1 && !g_px && g_err[0], "not an SVG: %s", g_err);
  rc = draw("<svg xmlns='http://www.w3.org/2000/svg' width='10'", 0);
  CTUI_TEST_ASSERT(rc == -1 && !g_px, "cut short: %s", g_err);
  free(g_px);

  return ctui_test_summary();
}
