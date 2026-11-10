#ifndef CTUI_WM_HOSTCTL_H
#define CTUI_WM_HOSTCTL_H

#include "base/hostmsg.h"

#include <stddef.h>
#include <stdint.h>

/* ctui-host's surfaces by zone name, driven by the supervisor's control
 * messages (base/hostmsg.h) through a backend: ui/main.c's layer surfaces
 * on the card, a test's or the fuzzer's fakes. No Vulkan or Wayland in
 * here, so the suites and tools/fuzz/hostctl.c link it alone. */

typedef struct {
  /* a surface for name at s, its link's socket link_fd (the backend's
   * from here, closed by it on a failure too); its handle, or NULL */
  void *(*make)(void *ctx, const char *name, const CTUI_WM_HOSTSET *s,
                int link_fd);
  /* the surface's settings now s: 0, or -1 (the surface closes) */
  int (*set)(void *ctx, void *surf, const CTUI_WM_HOSTSET *s);
  void (*close)(void *ctx, void *surf);
} CTUI_WM_HOSTCTL_OPS;

typedef struct CTUI_WM_HOSTCTL CTUI_WM_HOSTCTL;

CTUI_WM_HOSTCTL *ctui_wm_hostctl_new(const CTUI_WM_HOSTCTL_OPS *ops, void *ctx);
/* every surface closed */
void ctui_wm_hostctl_free(CTUI_WM_HOSTCTL *c);

/* one control message (n bytes) and the fd it carried (-1: none; ours
 * from here: passed on or closed): "surface" makes NAME's (closing one it
 * had), "set" applies its lines, "close" closes it. 0, or -1 for a
 * message refused (logged; fd closed) */
int ctui_wm_hostctl_msg(CTUI_WM_HOSTCTL *c, const char *msg, size_t n, int fd);

/* surf ended on its own (its zone went, the compositor closed it): the
 * backend closed it, the table forgets it */
void ctui_wm_hostctl_gone(CTUI_WM_HOSTCTL *c, void *surf);

/* the surfaces held */
int ctui_wm_hostctl_count(const CTUI_WM_HOSTCTL *c);
/* their handles, up to max into out (a copy: the table may change while
 * the caller goes over them); how many were put */
int ctui_wm_hostctl_surfaces(const CTUI_WM_HOSTCTL *c, void **out, int max);

/* kitty.conf's theme as the host paints it: color0-15, then foreground
 * and background (what a cell on the default takes, as in a kitty) */
#define CTUI_WM_HOSTCTL_COLOURS 18
#define CTUI_WM_HOSTCTL_FG 16
#define CTUI_WM_HOSTCTL_BG 17
/* the script `kitty +runpy` runs for those colours of kitty.conf's theme
 * (its includes, as kitty reads them): a "#rrggbb" line each, color0 on */
extern const char CTUI_WM_HOSTCTL_PALETTE_PY[];
/* that output (n bytes) into pal (0xRRGGBB): 0, or -1 (pal left alone)
 * unless it's CTUI_WM_HOSTCTL_COLOURS such lines exactly */
int ctui_wm_hostctl_palette(const char *out, size_t n,
                            uint32_t pal[CTUI_WM_HOSTCTL_COLOURS]);

#endif
