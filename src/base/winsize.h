#ifndef CTUI_WM_WINSIZE_H
#define CTUI_WM_WINSIZE_H

#include <sys/ioctl.h>

/* the zone's grid as its tty would say it (TIOCGWINSZ on stdout): rows,
 * columns, and the window's size in device px. A zone over a link
 * (ctui-host) has no tty: it tells its grid here instead, the pixels
 * then from ctui_cell_px(). What a click sends the supervisor for a
 * popup under it. 0, or -1 (nothing known; *size zeroed) */
int ctui_wm_winsize(struct winsize *size);

/* the grid a zone over a link has now (its first, then each new one);
 * 0 x 0: back to asking the tty */
void ctui_wm_winsize_set(int rows, int cols);

#endif
