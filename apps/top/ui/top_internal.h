#ifndef CTUI_WM_TOP_INTERNAL_H
#define CTUI_WM_TOP_INTERNAL_H

/* ctui-top's screen, shared between its files: main.c (setup, the tick,
 * `dump`), boxes.c (the CPU, memory, disks and network boxes), table.c
 * (the processes), input.c (keys, mouse, help). */

#include "collect.h"
#include "hist.h"
#include "arrange.h"
#include "plist.h"

#include "app/appshell.h"
#include "base/config.h"

#include "look/drawn.h"
#include "widgets/dialog.h"
#include "widgets/entry.h"
#include "widgets/table.h"

#define TOP_MIN_EVERY 250
#define TOP_MAX_EVERY 60000

extern CTUI_WM_APPSHELL g_sh;
extern CTUI_WM_TOP g_t;
extern CTUI_WM_TOP_PLIST g_pl;
extern CTUI_TABLE g_table;
extern unsigned g_shown;  /* 1 << CTUI_WM_TOP_BOX_* */
extern int g_every_ms;    /* the tick */
extern char g_net[32];    /* the interface the network box shows */
extern CTUI_WM_TOP_RECT g_box[CTUI_WM_TOP_BOXES];
extern int g_filtering;   /* typing into the filter */
extern CTUI_ENTRY g_filter;
extern CTUI_DIALOG g_dlg;
extern CTUI_TIMER *g_tick;

/* the histories, one sample a tick */
extern CTUI_WM_TOP_RING g_cpu_hist, g_cpu_kern, g_mem_hist;
extern CTUI_WM_TOP_RING *g_core_hist; /* g_t.cpu.ncores of them */
extern int g_core_hist_n;
extern CTUI_WM_TOP_RATES g_rx, g_tx; /* g_net's */

extern CTUI_WIDGET g_boxes_w, g_table_w, g_status_w, g_dlg_w;

/* main.c */
void ctui_wm_top_tick_now(void);
void ctui_wm_top_relayout(void);
/* the tick at ms (clamped), the timer started again */
void ctui_wm_top_every(int ms);
const char *ctui_wm_top_user(unsigned uid, void *ctx);
const CTUI_WM_TOP_NET *ctui_wm_top_net_shown(void);

/* boxes.c */
void ctui_wm_top_boxes_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp);
void ctui_wm_top_boxes_free(void);

/* table.c */
void ctui_wm_top_table_setup(void);
void ctui_wm_top_table_sync(void);
void ctui_wm_top_table_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp);
void ctui_wm_top_table_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp);
/* a click on the header's shown column: sorts by it (again: reversed) */
int ctui_wm_top_table_sort(int shown);

/* input.c */
int ctui_wm_top_on_key(CTUI_WIDGET *self, CTUI_EVENT *ev);
int ctui_wm_top_on_mouse(CTUI_WIDGET *self, CTUI_EVENT *ev);
void ctui_wm_top_status_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp);
void ctui_wm_top_dlg_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp);

#endif
