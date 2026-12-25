#ifndef CTUI_WM_TOP_HIST_H
#define CTUI_WM_TOP_HIST_H

#include <stddef.h>

/* ctui-top's histories (one sample a tick, oldest first: what the look's
 * GRAPH takes as it is), the network's scale, and the numbers' text. */

#define CTUI_WM_TOP_HIST 240 /* 8 minutes at 2 s */

/* percentages, 0-100 */
typedef struct {
  unsigned char v[CTUI_WM_TOP_HIST];
  int count;
} CTUI_WM_TOP_RING;

/* rates, bytes/s */
typedef struct {
  double v[CTUI_WM_TOP_HIST];
  int count;
} CTUI_WM_TOP_RATES;

/* pct rounded and clamped to 0-100; a negative one (no rate yet) isn't
 * a sample */
void ctui_wm_top_ring_push(CTUI_WM_TOP_RING *ring, double pct);
void ctui_wm_top_rates_push(CTUI_WM_TOP_RATES *rates, double rate);

/* the last `total` of a (and b, which may be NULL) as 0-100 of one scale into
 * a_out / b_out: the smallest of floor's 1-2-5 steps (1K, 2K, 5K, 10K, ... for
 * a floor of 1K) at or above their peak. The scale; *shown how many went out
 * (the same for both, the newest at the end). */
double ctui_wm_top_scale(const CTUI_WM_TOP_RATES *a, const CTUI_WM_TOP_RATES *b,
                         int total, double floor, unsigned char *a_out,
                         unsigned char *b_out, int *shown);

/* "0", "512B", "1.2K", "34M", "1.5T": three significant figures at most */
void ctui_wm_top_bytes(double byte_count, char *out, size_t cap);
/* "12s", "4:05", "3:04:12", "2d 3:04" */
void ctui_wm_top_uptime(double scale, char *out, size_t cap);

#endif
