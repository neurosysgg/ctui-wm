#include "widgets/lookicons.h"

#include "base/config.h"
#include "look/drawn.h"
#include "look/filter.h"
#include "look/icon.h"
#include "look/png.h"
#include "xdg/icons.h"
#include "xdg/png.h"

#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/stat.h>

/* icons this small are period art (the look's filter, a hand-made one):
 * scaled up by whole factors, not by kitty (which blurs) */
#define PIXEL_ICON 32

static int min2(int a, int b) { return a < b ? a : b; }

/* look/icon.h's prepare hook in a look: a small PNG at the cells' exact px,
 * nearest neighbour, centred ($XDG_RUNTIME_DIR/ctui-wm/icon-KEY.png) */
static int prepare_icon(const char *path, int cols, int rows, char *out,
                        size_t cap) {
  int sw, sh, cw, ch;
  struct stat st;
  if (ctui_wm_png_size(path, &sw, &sh) != 0 || sw > PIXEL_ICON ||
      sh > PIXEL_ICON || ctui_drawn_cell_px(&cw, &ch) != 0) {
    return 0;
  }
  int w = cols * cw, h = rows * ch;
  /* its bigger sibling (icons.h) where that fills more of the cells: 16 px
   * once in 28x30, but 24 */
  char sibling[4096];
  int bw, bh, side = ctui_wm_icons_big_path(path, sw, sibling, sizeof sibling);
  if (side && sw == sh && ctui_wm_png_size(sibling, &bw, &bh) == 0 &&
      bw == side && bh == side && side <= w && side <= h &&
      min2(w / side, h / side) * side > min2(w / sw, h / sh) * sw) {
    path = sibling;
    sw = sh = side;
  }
  if (stat(path, &st) != 0) {
    return 0;
  }
  if (w / sw < 1 || h / sh < 1 || (sw == w && sh == h)) {
    return 0; /* too big for the cells, or their size already (a control) */
  }
  uint64_t k = 0xcbf29ce484222325u;
  for (const char *p = path; *p; p++) {
    k = (k ^ (unsigned char)*p) * 0x100000001b3u;
  }
  const uint64_t v[] = {(uint64_t)st.st_size, (uint64_t)st.st_mtime,
                        (uint64_t)w, (uint64_t)h};
  for (size_t i = 0; i < sizeof v / sizeof *v; i++) {
    for (int b = 0; b < 8; b++) {
      k = (k ^ ((v[i] >> (8 * b)) & 0xff)) * 0x100000001b3u;
    }
  }
  snprintf(out, cap, "%s/icon-%016" PRIx64 ".png", ctui_wm_runtime_dir(), k);
  struct stat done;
  if (stat(out, &done) == 0) {
    return 1;
  }
  unsigned char *src;
  if (ctui_wm_png_load(path, &src, &sw, &sh) != 0) {
    return 0;
  }
  unsigned char *big = malloc((size_t)w * (size_t)h * 4);
  mkdir(ctui_wm_runtime_dir(), 0700);
  int ok = ctui_look_filter_upscale(src, sw, sh, big, w, h) == 0 &&
           ctui_look_png_write(out, big, w, h) == 0;
  free(src);
  free(big);
  return ok;
}

void ctui_wm_lookicons_set(const CTUI_LOOK *l) {
  ctui_drawn_set_dir(ctui_wm_runtime_dir());
  ctui_drawn_set_look(l);
  ctui_icon_set_prepare(l ? prepare_icon : NULL);
}

static void icon_filter(const unsigned char *src, int w, int h,
                        unsigned char *out, int size, void *arg) {
  CTUI_LOOK l = *(const CTUI_LOOK *)arg;
  l.filter.size = size; /* the look's, or its bigger sibling's */
  ctui_look_filter_icon(src, w, h, &l, out);
}

void ctui_wm_lookicons_filter(CTUI_WM_ICONS *ic, const CTUI_LOOK *l) {
  CTUI_WM_ICONS_FILTER f = {0};
  CTUI_LOOK *copy = l && l->filter.on ? malloc(sizeof *copy) : NULL;
  if (copy) {
    *copy = *l; /* the filter's own (its free_arg) */
    const char *data = getenv("XDG_DATA_HOME"), *home = getenv("HOME");
    f = (CTUI_WM_ICONS_FILTER){.fn = icon_filter,
                               .arg = copy,
                               .free_arg = free,
                               .size = l->filter.size,
                               .key = ctui_look_filter_hash(l)};
    if (data && data[0]) {
      snprintf(f.overrides, sizeof f.overrides, "%s/ctui-wm/looks/%s/icons",
               data, l->name);
    } else {
      snprintf(f.overrides, sizeof f.overrides,
               "%s/.local/share/ctui-wm/looks/%s/icons", home ? home : "",
               l->name);
    }
  }
  ctui_wm_icons_set_filter(ic, &f);
}
