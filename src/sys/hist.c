/* ctui-top's histories, the network's scale and the numbers' text. */
#include "sys/hist.h"

#include <stdio.h>
#include <string.h>

void ctui_wm_top_ring_push(CTUI_WM_TOP_RING *ring, double pct) {
  if (pct < 0) {
    return;
  }

  if (ring->count == CTUI_WM_TOP_HIST) {
    memmove(ring->v, ring->v + 1, CTUI_WM_TOP_HIST - 1);
    ring->count--;
  }

  ring->v[ring->count++] = (unsigned char)(pct > 100 ? 100 : pct + 0.5);
}

void ctui_wm_top_rates_push(CTUI_WM_TOP_RATES *rates, double rate) {
  if (rate < 0) {
    return;
  }

  if (rates->count == CTUI_WM_TOP_HIST) {
    memmove(rates->v, rates->v + 1, (CTUI_WM_TOP_HIST - 1) * sizeof *rates->v);
    rates->count--;
  }

  rates->v[rates->count++] = rate;
}

static void scaled(const CTUI_WM_TOP_RATES *rates, int from, int count,
                   double scale, unsigned char *out) {
  for (int i = 0; i < count; i++) {
    double value = from + i >= 0 ? rates->v[from + i] * 100.0 / scale : 0;
    out[i] = (unsigned char)(value > 100 ? 100 : value + 0.5);
  }
}

double ctui_wm_top_scale(const CTUI_WM_TOP_RATES *a, const CTUI_WM_TOP_RATES *b,
                         int total, double floor, unsigned char *a_out,
                         unsigned char *b_out, int *shown) {
  int count = a->count;
  if (b && b->count > count) {
    count = b->count;
  }

  if (total > count) {
    total = count;
  }

  double peak = 0;
  for (int i = 0; i < total; i++) {
    int a_at = a->count - total + i;
    int b_at = b ? b->count - total + i : -1;

    if (a_at >= 0 && a->v[a_at] > peak) {
      peak = a->v[a_at];
    }

    if (b_at >= 0 && b->v[b_at] > peak) {
      peak = b->v[b_at];
    }
  }

  double scale = floor > 0 ? floor : 1;
  for (int k = 0; scale < peak; k++) {
    scale *= k % 3 == 1 ? 2.5 : 2; /* 1, 2, 5, 10, 20, 50, ... */
  }

  scaled(a, a->count - total, total, scale, a_out);
  if (b && b_out) {
    scaled(b, b->count - total, total, scale, b_out);
  }

  *shown = total;
  return scale;
}

void ctui_wm_top_bytes(double byte_count, char *out, size_t cap) {
  static const char units[] = "BKMGTP";
  int unit = 0;

  while (byte_count >= 1000 && unit < 5) {
    byte_count /= 1024;
    unit++;
  }

  if (byte_count < 0.5 && unit == 0) {
    snprintf(out, cap, "0");
  }

  else if (unit == 0 || byte_count >= 10) {
    snprintf(out, cap, "%.0f%c", byte_count, units[unit]);
  }

  else {
    snprintf(out, cap, "%.1f%c", byte_count, units[unit]);
  }
}

void ctui_wm_top_uptime(double scale, char *out, size_t cap) {
  long when = scale > 0 ? (long)scale : 0;
  long days = when / 86400;
  long h = when / 3600 % 24;
  long mins = when / 60 % 60;
  long sec = when % 60;

  if (days) {
    snprintf(out, cap, "%ldd %ld:%02ld", days, h, mins);
  }

  else if (h) {
    snprintf(out, cap, "%ld:%02ld:%02ld", h, mins, sec);
  }

  else if (mins) {
    snprintf(out, cap, "%ld:%02ld", mins, sec);
  }

  else {
    snprintf(out, cap, "%lds", sec);
  }
}
