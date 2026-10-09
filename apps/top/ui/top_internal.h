#ifndef CTUI_WM_TOP_INTERNAL_H
#define CTUI_WM_TOP_INTERNAL_H

/* ctui-top's screen, shared between its files: main.c (setup, the tick,
 * `dump`), boxes.c (the CPU, memory, disks and network boxes), table.c
 * (the processes), input.c (keys, mouse, the menu, help), props.c (a
 * process's Properties window). */

#include "arrange.h"
#include "graphs.h"
#include "plist.h"
#include "procinfo.h"
#include "sys/collect.h"
#include "sys/hist.h"

#include "app/appshell.h"
#include "base/config.h"

#include "look/drawn.h"
#include "widgets/dialog.h"
#include "widgets/entry.h"
#include "widgets/popmenu.h"
#include "widgets/table.h"

#define TOP_MIN_EVERY 250
#define TOP_MAX_EVERY 60000

extern CTUI_WM_APPSHELL g_sh;
extern CTUI_WM_TOP g_t;
extern CTUI_WM_TOP_PLIST g_pl;
extern CTUI_TABLE g_table;
extern unsigned g_shown; /* 1 << CTUI_WM_TOP_BOX_* */
extern int g_every_ms;   /* the tick */
extern char g_net[32];   /* the interface the network box shows */
extern CTUI_WM_TOP_RECT g_box[CTUI_WM_TOP_BOXES];
extern int g_filtering; /* typing into the filter */
extern CTUI_ENTRY g_filter;
extern CTUI_DIALOG g_dlg;
extern CTUI_POPMENU g_menu;
extern char g_msg[256]; /* the status line's news, until the next key */
extern int g_msg_err;
extern int g_props_open;
extern int g_big_open;
extern CTUI_TIMER *g_tick;

/* the histories, one sample a tick */
extern CTUI_WM_TOP_RING g_cpu_hist, g_cpu_kern, g_mem_hist;
extern CTUI_WM_TOP_RING *g_core_hist; /* g_t.cpu.ncores of them */
extern int g_core_hist_n;
extern CTUI_WM_TOP_RATES g_rx, g_tx; /* g_net's */
extern int g_gpu;                    /* the card the GPU box shows */
extern CTUI_WM_TOP_RING g_gpu_hist, g_gpu_mem_hist; /* its load, its memory
                                                     * controller's */

extern CTUI_WIDGET g_boxes_w, g_table_w, g_status_w, g_props_w, g_big_w,
    g_menu_w, g_dlg_w;

/* main.c */
void ctui_wm_top_tick_now(void);
void ctui_wm_top_relayout(void);
/* the GPU box's next card */
void ctui_wm_top_next_gpu(void);
/* the tick at ms (clamped), the timer started again */
void ctui_wm_top_every(int ms);
const char *ctui_wm_top_user(unsigned uid, void *ctx);
const CTUI_WM_TOP_NET *ctui_wm_top_net_shown(void);

/* boxes.c */
void ctui_wm_top_boxes_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp);
void ctui_wm_top_boxes_free(void);
/* the graphs drawn this frame (the boxes', then the big one's) */
extern CTUI_WM_TOP_GRAPH_SET g_graphs;
/* a Task Manager graph over cols x rows cells of self, what's kind,
 * index, span and big as given: v green, v2 (or NULL) red, remembered
 * in g_graphs */
void ctui_wm_top_graph(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp,
                       CTUI_DRAWN_LIVE *lv, const CTUI_WM_TOP_GRAPH *what,
                       int row, int col, int cols, int rows,
                       const unsigned char *v, const unsigned char *v2,
                       int count);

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
void ctui_wm_top_menu_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp);
/* the status line's news (err: in the error colour) */
void ctui_wm_top_msg(int err, const char *fmt, ...);
/* sig to the process pid + start (comm for the message), the outcome
 * said on the status line */
void ctui_wm_top_send(int pid, unsigned long long start, const char *comm,
                      int sig);

/* big.c: a graph in a window of its own, its whole history */
void ctui_wm_top_big_open(const CTUI_WM_TOP_GRAPH *g);
void ctui_wm_top_big_close(void);
int ctui_wm_top_big_key(const CTUI_KEYPRESS_EVENT_DATA *kp);
/* a press outside the window closes it: 1 then */
int ctui_wm_top_big_mouse(const CTUI_MOUSE_EVENT_DATA *m);
void ctui_wm_top_big_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp);

/* props.c: the Properties window over the rest while open */
void ctui_wm_top_props_open(const CTUI_WM_TOP_PROC *p);
void ctui_wm_top_props_close(void);
void ctui_wm_top_props_tick(void);
int ctui_wm_top_props_key(const CTUI_KEYPRESS_EVENT_DATA *kp);
int ctui_wm_top_props_mouse(const CTUI_MOUSE_EVENT_DATA *m);
void ctui_wm_top_props_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp);

#endif
