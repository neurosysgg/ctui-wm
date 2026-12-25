#include "widgets/lookicons.h"

#include "base/config.h"
#include "look/drawn.h"
#include "look/filter.h"
#include "look/icon.h"
#include "look/png.h"
#include "xdg/icons.h"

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
  int shown_w;
  int shown_h;
  int cell_w;
  int cell_h;
  struct stat file_info;

  if (ctui_look_png_size(path, &shown_w, &shown_h) != 0 ||
      shown_w > PIXEL_ICON || shown_h > PIXEL_ICON ||
      ctui_drawn_cell_px(&cell_w, &cell_h) != 0) {
    return 0;
  }

  int w = cols * cell_w;
  int h = rows * cell_h;
  /* its bigger sibling (icons.h) where that fills more of the cells: 16 px
   * once in 28x30, but 24 */
  char sibling[4096];
  int box_w;
  int box_h;
  int side = ctui_wm_icons_big_path(path, shown_w, sibling, sizeof sibling);

  if (side && shown_w == shown_h &&
      ctui_look_png_size(sibling, &box_w, &box_h) == 0 && box_w == side &&
      box_h == side && side <= w && side <= h &&
      min2(w / side, h / side) * side >
          min2(w / shown_w, h / shown_h) * shown_w) {
    path = sibling;
    shown_w = shown_h = side;
  }

  if (stat(path, &file_info) != 0) {
    return 0;
  }

  if (w / shown_w < 1 || h / shown_h < 1 || (shown_w == w && shown_h == h)) {
    return 0; /* too big for the cells, or their size already (a control) */
  }

  uint64_t hash = 0xcbf29ce484222325u;
  for (const char *cur = path; *cur; cur++) {
    hash = (hash ^ (unsigned char)*cur) * 0x100000001b3u;
  }

  const uint64_t hashed[] = {(uint64_t)file_info.st_size,
                             (uint64_t)file_info.st_mtime, (uint64_t)w,
                             (uint64_t)h};
  for (size_t i = 0; i < sizeof hashed / sizeof *hashed; i++) {
    for (int byte_at = 0; byte_at < 8; byte_at++) {
      hash = (hash ^ ((hashed[i] >> (8 * byte_at)) & 0xff)) * 0x100000001b3u;
    }
  }

  snprintf(out, cap, "%s/icon-%016" PRIx64 ".png", ctui_wm_runtime_dir(), hash);
  struct stat done;

  if (stat(out, &done) == 0) {
    return 1;
  }

  unsigned char *src;
  if (ctui_look_png_load(path, &src, &shown_w, &shown_h) != 0) {
    return 0;
  }

  unsigned char *big = malloc((size_t)w * (size_t)h * 4);
  mkdir(ctui_wm_runtime_dir(), 0700);
  int ok = ctui_look_filter_upscale(src, shown_w, shown_h, big, w, h) == 0 &&
           ctui_look_png_write(out, big, w, h) == 0;

  free(src);
  free(big);
  return ok;
}

void ctui_wm_lookicons_set(const CTUI_LOOK *look) {
  ctui_drawn_set_dir(ctui_wm_runtime_dir());
  ctui_drawn_set_look(look);
  ctui_icon_set_prepare(look ? prepare_icon : NULL);
}

static void icon_filter(const unsigned char *src, int w, int h,
                        unsigned char *out, int size, void *arg) {
  CTUI_LOOK look = *(const CTUI_LOOK *)arg;
  look.filter.size = size; /* the look's, or its bigger sibling's */
  ctui_look_filter_icon(src, w, h, &look, out);
}

void ctui_wm_lookicons_filter(CTUI_WM_ICONS *icons, const CTUI_LOOK *look) {
  CTUI_WM_ICONS_FILTER icons_filter = {0};
  CTUI_LOOK *copy = look && look->filter.on ? malloc(sizeof *copy) : NULL;

  if (copy) {
    *copy = *look; /* the filter's own (its free_arg) */
    const char *data = getenv("XDG_DATA_HOME");
    const char *home = getenv("HOME");

    icons_filter = (CTUI_WM_ICONS_FILTER){.fn = icon_filter,
                                          .arg = copy,
                                          .free_arg = free,
                                          .size = look->filter.size,
                                          .key = ctui_look_filter_hash(look)};
    if (data && data[0]) {
      snprintf(icons_filter.overrides, sizeof icons_filter.overrides,
               "%s/ctui-wm/looks/%s/icons", data, look->name);
    }

    else {
      snprintf(icons_filter.overrides, sizeof icons_filter.overrides,
               "%s/.local/share/ctui-wm/looks/%s/icons", home ? home : "",
               look->name);
    }
  }

  ctui_wm_icons_set_filter(icons, &icons_filter);
}
