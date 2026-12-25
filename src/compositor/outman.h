#ifndef CTUI_WM_OUTMAN_H
#define CTUI_WM_OUTMAN_H

#include "base/config.h"

#include <stddef.h>

/* Monitors as wlr-output-management (wlroots compositors: river, sway,
 * labwc, ...; not KWin) shows and changes them: every connected head,
 * on or off, with its modes, and a whole new configuration applied (or
 * only tested) at once. The supervisor applies the config's "outputs"
 * with it; ctui-settings' Displays page shows and changes them.
 * Everything here is synchronous: each call waits for the compositor's
 * answer, 3 s at most. */

typedef struct {
  int width, height;
  int refresh; /* mHz, 0 = not told */
  int preferred;
} CTUI_WM_OUTMODE;

typedef struct {
  char name[64];         /* the connector, "DP-1" */
  char description[160]; /* "Dell Inc. DELL U2720Q ..." */
  char make[64], model[64], serial[64];
  int phys_w, phys_h; /* mm */
  int enabled;
  CTUI_WM_OUTMODE *modes;
  int mode_count;
  int current; /* the mode it's in, an index into modes; -1 = custom or
                  off */
  int cur_w, cur_h, cur_refresh; /* the current mode's, when current < 0 */
  int x, y;
  int transform; /* wl_output's */
  double scale;
  int adaptive_sync; /* -1 = not told (older protocol), 0, 1 */
} CTUI_WM_OUTHEAD;

typedef struct CTUI_WM_OUTMAN CTUI_WM_OUTMAN;

/* a connection of its own to the compositor ($WAYLAND_DISPLAY), with its
 * heads read: NULL with why in err (no Wayland, no wlr-output-management) */
CTUI_WM_OUTMAN *ctui_wm_outman_open(char *err, size_t err_cap);
void ctui_wm_outman_close(CTUI_WM_OUTMAN *outman);

/* the heads as the compositor last told them; the array is `outman`'s (valid
 * until the next call on `outman`) */
int ctui_wm_outman_heads(CTUI_WM_OUTMAN *outman, const CTUI_WM_OUTHEAD **heads);

/* re-reads the heads (after something else changed them) */
int ctui_wm_outman_refresh(CTUI_WM_OUTMAN *outman);

/* sets[0..count) over the heads as they are: a head named in none stays as it
 * is. test: only asks whether it would work. 0 = done (or would work),
 * -1 with why in err (refused, the heads changed meanwhile: try again,
 * or the connection's gone) */
int ctui_wm_outman_apply(CTUI_WM_OUTMAN *outman, const CTUI_WM_OUTPUT_CFG *sets,
                         int count, int test, char *err, size_t err_cap);

/* --- without a connection (the tests' too) --- */

/* the mode of h that a width x height @ refresh (mHz, 0 = any) asks for:
 * the same size, the refresh nearest (within 1 Hz); with no refresh the
 * preferred one of that size, else the fastest. -1 if none */
int ctui_wm_outman_match(const CTUI_WM_OUTHEAD *h, int width, int height,
                         int refresh);

/* 1 if applying `config` would change h (what `config` leaves out counts as
 * the same) */
int ctui_wm_outman_differs(const CTUI_WM_OUTHEAD *h,
                           const CTUI_WM_OUTPUT_CFG *config);

/* h as it is, as a config would say it (name pointing into h) */
void ctui_wm_outman_state(const CTUI_WM_OUTHEAD *h, CTUI_WM_OUTPUT_CFG *out);

/* "2560x1440@119.998" for a mode (refresh in Hz, the fewest digits) */
void ctui_wm_outman_mode_text(int width, int height, int refresh, char *out,
                              size_t cap);

#endif
