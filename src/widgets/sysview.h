#ifndef CTUI_WM_SYSVIEW_H
#define CTUI_WM_SYSVIEW_H

#include "look/drawn.h"
#include "sys/collect.h"
#include "sys/hist.h"

#include "ctui.h"

/* "widget": "sysmon" -- the machine at a glance (docs/widgets.md) on
 * src/sys's collectors: what "show" names (cpu, mem, gpu, net), read
 * every "every" seconds, drawn by the zone's shape. Too short for a
 * graph each (a bar): labelled meters in a row, the look's LEVEL (text
 * blocks without one), the network as its two rates. Taller (a column's
 * box): Task Manager's graphs stacked, a heading over each, every graph
 * one live image. Only what it shows is read: no process scan, NVML
 * loaded only for "gpu" (no card: no GPU shown). A left click opens
 * ctui-top in a tab of the terminal zone (the hub's app command). */

typedef enum {
  CTUI_WM_SYSVIEW_CPU,
  CTUI_WM_SYSVIEW_MEM,
  CTUI_WM_SYSVIEW_GPU,
  CTUI_WM_SYSVIEW_NET,
  CTUI_WM_SYSVIEW_KINDS,
} CTUI_WM_SYSVIEW_KIND;

#define CTUI_WM_SYSVIEW_MIN_EVERY 500
#define CTUI_WM_SYSVIEW_MAX_EVERY 60000
/* a meter on a bar at most: its label, 12 cells of LEVEL, "100%" */
#define CTUI_WM_SYSVIEW_METER_MAX 22

typedef struct {
  CTUI_WM_SYSVIEW_KIND show[CTUI_WM_SYSVIEW_KINDS]; /* in "show"'s order */
  int nshow;
  int every_ms;
  unsigned char fg, bg, dim_fg;
  char net[32]; /* the interface shown; "" = the busiest */
  CTUI_WM_TOP t;
  CTUI_WM_TOP_RING cpu, kern, mem, gpu, gpu_mem;
  CTUI_WM_TOP_RATES rx, tx;
  /* the network's last samples scaled to one 0-100 (its graph) */
  unsigned char rx_pct[CTUI_WM_TOP_HIST], tx_pct[CTUI_WM_TOP_HIST];
  CTUI_DRAWN_LIVE live[CTUI_WM_SYSVIEW_KINDS];
  int graphs;        /* the last render drew graphs (1) or meters (0) */
  CTUI_TIMER *first; /* the second sample's, soon after the first */
} CTUI_WM_SYSVIEW;

/* cpu + mem every 2 s, the collectors not started yet */
CTUI_WM_SYSVIEW ctui_wm_sysview_make(void);

/* "cpu" -> CTUI_WM_SYSVIEW_CPU, ...; -1 for another name */
int ctui_wm_sysview_kind(const char *name);

/* the collectors under root (NULL / "" the machine; a fixture in tests) */
void ctui_wm_sysview_start(CTUI_WM_SYSVIEW *view, const char *root);

/* one tick at now_ms (monotonic): what's shown read again, the histories
 * pushed */
void ctui_wm_sysview_tick(CTUI_WM_SYSVIEW *view, long long now_ms);

/* whether `kind` is drawn now (a GPU only with a card) */
int ctui_wm_sysview_shows(const CTUI_WM_SYSVIEW *view,
                          CTUI_WM_SYSVIEW_KIND kind);

void ctui_wm_sysview_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp);

/* the hub command a left click asks for (ctui-top in a tab, cwd home),
 * into out; 0 if it doesn't fit */
int ctui_wm_sysview_click(char *out, size_t cap);

/* the first tick, the timer, the mouse; run after ctui_app_init()
 * (ctui_wm_after_init()) */
void ctui_wm_sysview_setup(CTUI_WIDGET *self);

#endif
