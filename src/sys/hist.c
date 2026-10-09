/* ctui-top's histories, the network's scale and the numbers' text. */
#include "sys/hist.h"

#include <stdio.h>
#include <string.h>

void ctui_wm_top_ring_push(CTUI_WM_TOP_RING *r, double pct) {
  if (pct < 0) {
    return;
  }
  if (r->count == CTUI_WM_TOP_HIST) {
    memmove(r->v, r->v + 1, CTUI_WM_TOP_HIST - 1);
    r->count--;
  }
  r->v[r->count++] = (unsigned char)(pct > 100 ? 100 : pct + 0.5);
}

void ctui_wm_top_rates_push(CTUI_WM_TOP_RATES *r, double rate) {
  if (rate < 0) {
    return;
  }
  if (r->count == CTUI_WM_TOP_HIST) {
    memmove(r->v, r->v + 1, (CTUI_WM_TOP_HIST - 1) * sizeof *r->v);
    r->count--;
  }
  r->v[r->count++] = rate;
}

static void scaled(const CTUI_WM_TOP_RATES *r, int from, int n, double scale,
                   unsigned char *out) {
  for (int i = 0; i < n; i++) {
    double v = from + i >= 0 ? r->v[from + i] * 100.0 / scale : 0;
    out[i] = (unsigned char)(v > 100 ? 100 : v + 0.5);
  }
}

double ctui_wm_top_scale(const CTUI_WM_TOP_RATES *a, const CTUI_WM_TOP_RATES *b,
                         int n, double floor, unsigned char *oa,
                         unsigned char *ob, int *shown) {
  int count = a->count;
  if (b && b->count > count) {
    count = b->count;
  }
  if (n > count) {
    n = count;
  }
  double peak = 0;
  for (int i = 0; i < n; i++) {
    int ia = a->count - n + i, ib = b ? b->count - n + i : -1;
    if (ia >= 0 && a->v[ia] > peak) {
      peak = a->v[ia];
    }
    if (ib >= 0 && b->v[ib] > peak) {
      peak = b->v[ib];
    }
  }
  double scale = floor > 0 ? floor : 1;
  for (int k = 0; scale < peak; k++) {
    scale *= k % 3 == 1 ? 2.5 : 2; /* 1, 2, 5, 10, 20, 50, ... */
  }
  scaled(a, a->count - n, n, scale, oa);
  if (b && ob) {
    scaled(b, b->count - n, n, scale, ob);
  }
  *shown = n;
  return scale;
}

void ctui_wm_top_bytes(double b, char *out, size_t cap) {
  static const char units[] = "BKMGTP";
  int u = 0;
  while (b >= 1000 && u < 5) {
    b /= 1024;
    u++;
  }
  if (b < 0.5 && u == 0) {
    snprintf(out, cap, "0");
  } else if (u == 0 || b >= 10) {
    snprintf(out, cap, "%.0f%c", b, units[u]);
  } else {
    snprintf(out, cap, "%.1f%c", b, units[u]);
  }
}

void ctui_wm_top_uptime(double s, char *out, size_t cap) {
  long t = s > 0 ? (long)s : 0;
  long d = t / 86400, h = t / 3600 % 24, m = t / 60 % 60, sec = t % 60;
  if (d) {
    snprintf(out, cap, "%ldd %ld:%02ld", d, h, m);
  } else if (h) {
    snprintf(out, cap, "%ld:%02ld:%02ld", h, m, sec);
  } else if (m) {
    snprintf(out, cap, "%ld:%02ld", m, sec);
  } else {
    snprintf(out, cap, "%lds", sec);
  }
}
