/* the zone's grid: winsize.h. ioctl(TIOCGWINSZ) isn't C11 */
#define _DEFAULT_SOURCE

#include "base/winsize.h"

#include "ctui.h"

#include <string.h>
#include <unistd.h>

static int g_rows, g_cols;

void ctui_wm_winsize_set(int rows, int cols) {
  g_rows = rows > 0 && cols > 0 ? rows : 0;
  g_cols = rows > 0 && cols > 0 ? cols : 0;
}

int ctui_wm_winsize(struct winsize *size) {
  memset(size, 0, sizeof *size);
  if (!g_rows) {
    if (ioctl(STDOUT_FILENO, TIOCGWINSZ, size) == 0) {
      return 0;
    }

    memset(size, 0, sizeof *size);
    return -1;
  }

  size->ws_row = (unsigned short)g_rows;
  size->ws_col = (unsigned short)g_cols;
  int cell_w;
  int cell_h;

  if (ctui_cell_px(&cell_w, &cell_h) == 0) {
    size->ws_xpixel = (unsigned short)(cell_w * g_cols);
    size->ws_ypixel = (unsigned short)(cell_h * g_rows);
  }

  return 0;
}
