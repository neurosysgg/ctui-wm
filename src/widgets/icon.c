/* strdup() is POSIX, not C11 */
#define _POSIX_C_SOURCE 200809L

#include "widgets/icon.h"

#include <stdlib.h>
#include <string.h>

/* the paths placed so far; path i is image id i + 1 */
static char **g_paths;
static int g_count;
static int g_enabled;

void ctui_wm_icon_enable(int on) { g_enabled = on; }

int ctui_wm_icon_enabled(void) { return g_enabled; }

unsigned int ctui_wm_icon_id(const char *path) {
  if (!g_enabled || !path || !path[0]) {
    return 0;
  }
  for (int i = 0; i < g_count; i++) {
    if (strcmp(g_paths[i], path) == 0) {
      return (unsigned int)i + 1;
    }
  }
  g_paths = realloc(g_paths, (size_t)(g_count + 1) * sizeof *g_paths);
  g_paths[g_count++] = strdup(path);
  unsigned int id = (unsigned int)g_count;
  ctui_gfx_kitty_place_file(id, path, CTUI_WM_ICON_COLS, 1);
  return id;
}

void ctui_wm_icon_put(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp, int row,
                      int col, unsigned int id, unsigned char bg) {
  if (id) {
    ctui_widget_put_kitty_placeholder(self, comp, row, col, id,
                                      CTUI_WM_ICON_COLS, 1, bg);
  }
}

void ctui_wm_icon_reset(void) {
  for (int i = 0; i < g_count; i++) {
    free(g_paths[i]);
  }
  free(g_paths);
  g_paths = NULL;
  g_count = 0;
}
