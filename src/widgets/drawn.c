#include "widgets/drawn.h"

#include "base/config.h"
#include "widgets/icon.h"
#include "xdg/icons.h"

#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <unistd.h>

static int g_cw, g_ch;

void ctui_wm_drawn_cell(int cw, int ch) {
  g_cw = cw;
  g_ch = ch;
}

static int cell_size(int *cw, int *ch) {
  if (g_cw > 0 && g_ch > 0) {
    *cw = g_cw;
    *ch = g_ch;
    return 0;
  }
  struct winsize ws;
  if (ioctl(STDOUT_FILENO, TIOCGWINSZ, &ws) != 0 || !ws.ws_col || !ws.ws_row ||
      !ws.ws_xpixel || !ws.ws_ypixel) {
    return -1;
  }
  *cw = ws.ws_xpixel / ws.ws_col;
  *ch = ws.ws_ypixel / ws.ws_row;
  return *cw > 0 && *ch > 0 ? 0 : -1;
}

void ctui_wm_drawn_path(const CTUI_WM_CONTROL *c, const CTUI_WM_LOOK *l,
                        int w, int h, char *out, size_t cap) {
  snprintf(out, cap, "%s/look-%016" PRIx64 ".png", ctui_wm_runtime_dir(),
           ctui_wm_control_key(c, l, w, h));
}

unsigned int ctui_wm_drawn_id(const CTUI_WM_CONTROL *c, const CTUI_WM_LOOK *l,
                              int cols, int rows) {
  int cw, ch;
  if (!ctui_wm_icon_enabled() || cols <= 0 || rows <= 0 ||
      cell_size(&cw, &ch) != 0) {
    return 0;
  }
  int w = cols * cw, h = rows * ch;
  char path[4096];
  ctui_wm_drawn_path(c, l, w, h, path, sizeof path);
  struct stat st;
  if (stat(path, &st) != 0) {
    mkdir(ctui_wm_runtime_dir(), 0700);
    unsigned char *rgba = malloc((size_t)w * (size_t)h * 4);
    ctui_wm_control_paint(c, l, rgba, w, h);
    int r = ctui_wm_icons_write_png(path, rgba, w, h);
    free(rgba);
    if (r != 0) {
      ctui_logf(E_WRN, "[CTUI_WM:DRAWN] - can't write %s\n", path);
      return 0;
    }
  }
  return ctui_wm_icon_id_box(path, cols, rows);
}

void ctui_wm_drawn_put(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp, int row,
                       int col, unsigned int id, int cols, int rows,
                       unsigned char bg) {
  if (id) {
    ctui_widget_put_kitty_placeholder(self, comp, row, col, id, cols, rows, bg);
  }
}
