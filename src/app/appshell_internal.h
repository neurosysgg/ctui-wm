#ifndef CTUI_WM_APPSHELL_INTERNAL_H
#define CTUI_WM_APPSHELL_INTERNAL_H

#include "app/appshell.h"

/* appshell.c and appshell_look.c (the look's half: the control hook,
 * what's drawn under the app's text, the chrome helpers) */

/* the style's control hook (ctui's widgets/style.h), set by init when the
 * config has a look */
int ctui_wm_appshell_draw_control(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp,
                                  int row, int col, int cols,
                                  const CTUI_CONTROL *control, unsigned char bg,
                                  void *arg);

#endif
