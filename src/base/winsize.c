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

int ctui_wm_winsize(struct winsize *ws) {
  memset(ws, 0, sizeof *ws);
  if (!g_rows) {
    if (ioctl(STDOUT_FILENO, TIOCGWINSZ, ws) == 0) {
      return 0;
    }
    memset(ws, 0, sizeof *ws);
    return -1;
  }
  ws->ws_row = (unsigned short)g_rows;
  ws->ws_col = (unsigned short)g_cols;
  int cw, ch;
  if (ctui_cell_px(&cw, &ch) == 0) {
    ws->ws_xpixel = (unsigned short)(cw * g_cols);
    ws->ws_ypixel = (unsigned short)(ch * g_rows);
  }
  return 0;
}
