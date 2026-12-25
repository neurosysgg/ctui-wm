#include "widgets/hover.h"

#include "base/hubconn.h"

unsigned long ctui_wm_hover_key(const char *cmd) {
  unsigned long hash = 5381;
  for (const char *text = cmd; text && *text; text++) {
    hash = hash * 33 + (unsigned char)*text;
  }

  return cmd && *cmd ? (hash ? hash : 1) : 0;
}

int ctui_wm_hover_follow(CTUI_WM_HOVER *h, int row, int col, unsigned long key,
                         const char *shape) {
  if (row < 0) {
    key = 0;
  }

  else if (shape) {
    ctui_pointer_shape(shape);
  }

  int changed = key != h->key;
  h->row = row;
  h->col = col;
  h->key = key;

  return changed;
}

int ctui_wm_hover_on(const CTUI_WM_HOVER *h, int row, int col0, int col1) {
  return h->key && h->row == row && h->col >= col0 && h->col < col1;
}

int ctui_wm_hover_click(CTUI_WM_HOVER *h, const CTUI_WIDGET *self,
                        const CTUI_MOUSE_EVENT_DATA *mouse, const void *data,
                        int (*click)(const void *data, int row, int col,
                                     char *out, size_t cap)) {
  if (!ctui_widget_contains(self, mouse->row, mouse->col)) {
    return ctui_wm_hover_follow(h, -1, -1, 0, NULL);
  }

  int row = mouse->row - self->y;
  int col = mouse->col - self->x;
  char cmd[CTUI_WM_HUBCONN_CMD_MAX];
  int hit = click(data, row, col, cmd, sizeof cmd);

  return ctui_wm_hover_follow(h, row, col, hit ? ctui_wm_hover_key(cmd) : 0,
                              hit ? "pointer" : NULL);
}
