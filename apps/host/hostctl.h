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
  /* a surface for name at `hosts`, its link's socket link_fd (the backend's
   * from here, closed by it on a failure too); its handle, or NULL */
  void *(*make)(void *ctx, const char *name, const CTUI_WM_HOSTSET *hosts,
                int link_fd);
  /* the surface's settings now `hosts`: 0, or -1 (the surface closes) */
  int (*set)(void *ctx, void *surf, const CTUI_WM_HOSTSET *hosts);
  void (*close)(void *ctx, void *surf);
  /* the surface made again at `hosts` for the link it kept (attach): 0, or -1
   * (it closes). NULL: refused */
  int (*attach)(void *ctx, void *surf, const CTUI_WM_HOSTSET *hosts);
  /* the surface's link kept without a surface until an attach (park) */
  void (*park)(void *ctx, void *surf);
  /* the host's own binary again, its surfaces handed on (exec) */
  void (*exec)(void *ctx);
} CTUI_WM_HOSTCTL_OPS;

typedef struct CTUI_WM_HOSTCTL CTUI_WM_HOSTCTL;

CTUI_WM_HOSTCTL *ctui_wm_hostctl_new(const CTUI_WM_HOSTCTL_OPS *ops, void *ctx);
/* every surface closed */
void ctui_wm_hostctl_free(CTUI_WM_HOSTCTL *ctl);

/* one control message (`len` bytes) and the fd it carried (-1: none; ours
 * from here: passed on or closed): "surface" makes NAME's (closing one it
 * had), "window" an app's (its settings' window set: make's to tell), "set"
 * applies its lines, "close" closes it, "attach" makes it again at its
 * lines (all of them), "park" keeps its link without one, "exec" re-execs
 * the host. 0, or -1 for a message refused (logged; fd closed) */
int ctui_wm_hostctl_msg(CTUI_WM_HOSTCTL *ctl, const char *msg, size_t len,
                        int fd);

/* surf ended on its own (its zone went, the compositor closed it): the
 * backend closed it, the table forgets it */
void ctui_wm_hostctl_gone(CTUI_WM_HOSTCTL *ctl, void *surf);

/* a surface the host already has (a handoff's) under name at `hosts`: 0, or -1
 * (out of memory: not held, its caller closes it) */
int ctui_wm_hostctl_adopt(CTUI_WM_HOSTCTL *ctl, const char *name,
                          const CTUI_WM_HOSTSET *hosts, void *surf);
/* the i-th surface's name, settings and handle (0 <= i < count): 0, or -1 */
int ctui_wm_hostctl_entry(const CTUI_WM_HOSTCTL *ctl, int i, const char **name,
                          const CTUI_WM_HOSTSET **hostset, void **surf);

/* the surfaces held */
int ctui_wm_hostctl_count(const CTUI_WM_HOSTCTL *ctl);
/* their handles, up to max into out (a copy: the table may change while
 * the caller goes over them); how many were put */
int ctui_wm_hostctl_surfaces(const CTUI_WM_HOSTCTL *ctl, void **out, int max);

#endif
