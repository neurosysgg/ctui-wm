#ifndef CTUI_WM_HOSTWIN_H
#define CTUI_WM_HOSTWIN_H

/* An app's window drawn by the desktop's ctui-host (notes/kittyless.md
 * z8 step 1): the app asks the host for an xdg toplevel over its control
 * socket (base/hostmsg.h's "window app/PID.N") and is drawn over ctui's
 * link (link/link.h) as a zone is, so it opens no Vulkan device of its
 * own (~+90 MB dirty and 61 MiB VRAM a process on nvidia, session 337).
 * What it would have from ctui's vk/host.h, minus the device: the window
 * is its input source and screen sink (ctui_app_run() as on a terminal,
 * the close button ending the loop), kitty's image calls go to the GPU
 * at exactly the kitty tier, the theme's colours are the host's (kitty's,
 * as its zones'), stdout points at /dev/null while it's open.
 *
 * The host: $CTUI_WM_HOST_SOCKET, else ctui-host.sock in the runtime
 * dir (base/config.h), which the supervisor's ctui-host listens on. A
 * window lives as long as that host: one restarted closes it, and the
 * app's loop ends. Linux only (SCM_RIGHTS, memfd through the link). */

#include "ctui.h"

#include <stddef.h>

typedef struct CTUI_WM_HOSTWIN CTUI_WM_HOSTWIN;

/* the window w x h logical px, titled title (app_id xdg's, the
 * compositor's rules match it), its grid into *rows / *cols for
 * ctui_screen_create(): no ctui_init(), the gfx tier CTUI_GFX_KITTY.
 * NULL when no host answers (why in err) */
CTUI_WM_HOSTWIN *ctui_wm_hostwin_open(const char *title, const char *app_id,
                                      int w, int h, int *rows, int *cols,
                                      char *err, size_t n);

/* the same over a link's end someone else asked the host for: fd, a
 * zone's surface the supervisor made (its --link=FD, super_spawn.c).
 * NULL when the link doesn't start (why in err; fd closed) */
CTUI_WM_HOSTWIN *ctui_wm_hostwin_adopt(int fd, int *rows, int *cols, char *err,
                                       size_t n);

/* screen's frames to the window, its input to ctui_input_loop(), before
 * ctui_app_run() */
void ctui_wm_hostwin_attach(CTUI_WM_HOSTWIN *w, CTUI_SCREEN *screen);

/* its link's app end (link/link.h): drag and drop over the window */
struct CTUI_LINK;
struct CTUI_LINK *ctui_wm_hostwin_link(CTUI_WM_HOSTWIN *w);
/* the window's title now (a newline ends it) */
void ctui_wm_hostwin_title(CTUI_WM_HOSTWIN *w, const char *title);

/* after ctui_app_run() and before the screen's freed (its sink given
 * back): the link closed (the host drops the window), stdout as it was.
 * NULL: nothing */
void ctui_wm_hostwin_close(CTUI_WM_HOSTWIN *w);

/* the control message asking for it into out (cap bytes): its length,
 * or -1 when it doesn't fit (the tests' and hostwin.c's) */
int ctui_wm_hostwin_msg(char *out, size_t cap, const char *name,
                        const char *title, const char *app_id, int w, int h);

#endif
