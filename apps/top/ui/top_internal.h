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

#include <stddef.h>

#define TOP_MIN_EVERY 250
#define TOP_MAX_EVERY 60000

/* the processes table's columns (table.c's COL_*) */
#define TOP_COLS 9
/* the Properties window's tabs (props.c's TAB_*) */
#define TOP_PROPS_TABS 3

/* the screen's whole state: one, made in main(), handed to every function
 * here as `ui` (callbacks find it in their widget's userdata, or the
 * table's and the process list's ctx) */
typedef struct {
  CTUI_WM_APPSHELL sh;
  CTUI_APP app;
  CTUI_SCREEN *screen;
  CTUI_WM_CONFIG *cfg;
  CTUI_WM_TOP t;
  CTUI_WM_TOP_PLIST pl;
  unsigned shown; /* 1 << CTUI_WM_TOP_BOX_* */
  int every_ms;   /* the tick */
  CTUI_TIMER *tick;
  char net[32]; /* the interface the network box shows */
  CTUI_WM_TOP_RECT box[CTUI_WM_TOP_BOXES];
  CTUI_WM_TOP_SIZES sizes; /* the seams dragged (input.c) */
  struct {
    int seam; /* the one held: CTUI_WM_TOP_SEAM_*, or -1 */
    int off;  /* its line - the pointer, as pressed */
  } seam;
  /* the histories, one sample a tick */
  CTUI_WM_TOP_RING cpu_hist, cpu_kern, mem_hist;
  CTUI_WM_TOP_RING *core_hist; /* t.cpu.ncores of them */
  int core_hist_n;
  CTUI_WM_TOP_RATES rx, tx;                /* net's */
  int gpu;                                 /* the card the GPU box shows */
  CTUI_WM_TOP_RING gpu_hist, gpu_mem_hist; /* its load, its memory
                                            * controller's */
  CTUI_WIDGET boxes_w, table_w, status_w, props_w, big_w, menu_w, dlg_w;
  /* the user names, looked up once per uid */
  struct {
    unsigned uid;
    char name[32];
  } users[64];
  int nusers;
  char user_scratch[32]; /* past 64 of them */
  /* the boxes (boxes.c): the live images, one per graph, rewritten in
   * place each tick */
  struct {
    CTUI_DRAWN_LIVE cpu, mem, net, gpu;
    CTUI_DRAWN_LIVE *core;
    int core_n;
    /* the samples a graph shows (the network's, scaled) */
    unsigned char rx_pct[CTUI_WM_TOP_HIST], tx_pct[CTUI_WM_TOP_HIST];
  } lv;
  /* the graphs drawn this frame (the boxes', then the big one's) */
  CTUI_WM_TOP_GRAPH_SET graphs;
  /* the processes (table.c) */
  CTUI_TABLE table;
  CTUI_TABLE_COLUMN shown_cols[TOP_COLS]; /* the columns shown */
  int col_of[TOP_COLS];                   /* their COL_* */
  /* input.c */
  char filter_buf[sizeof((CTUI_WM_TOP_PLIST *)0)->filter];
  CTUI_ENTRY filter;
  int filtering; /* typing into the filter */
  CTUI_DIALOG dlg;
  int dlg_kind;
  char dlg_text[200];
  CTUI_POPMENU menu;
  CTUI_POPMENU_ITEM prio_items[5], menu_items[12];
  /* what the menu or the question is about: the row's process then */
  struct {
    int pid;
    unsigned long long start;
    char comm[64];
    int nice;
  } target;
  char msg[256]; /* the status line's news, until the next key */
  int msg_err;
  /* where the pointer was last (a graph's value under it) */
  struct {
    int on, row, col, px;
  } ptr;
  char hover[160];
  /* the big graph (big.c) */
  struct {
    int open;
    CTUI_WM_TOP_G_KIND kind;
    int index;
    CTUI_DRAWN_LIVE lv;
    unsigned char rx[CTUI_WM_TOP_HIST], tx[CTUI_WM_TOP_HIST];
    /* the window's cells, the last render's (a click outside closes it) */
    int row, col, rows, cols;
  } big;
  /* the Properties window (props.c) */
  struct {
    int open;
    int pid, tab, gone;
    unsigned long long start;
    CTUI_WM_TOP_PROC last; /* its row as last seen */
    char cmd[512];
    CTUI_WM_TOP_DETAILS det;
    CTUI_WM_TOP_RATES cpu, mem;
    CTUI_DRAWN_LIVE lv_cpu, lv_mem;
    unsigned char cpu_pct[CTUI_WM_TOP_HIST], mem_pct[CTUI_WM_TOP_HIST];
    /* the last render's cells, for clicks */
    int tab_row, tab_from[TOP_PROPS_TABS], tab_to[TOP_PROPS_TABS];
    int btn_row, end_from, end_to, ok_from, ok_to;
  } props;
} TOP_UI;

/* the state a widget of its own belongs to: for those whose data is their
 * table, menu or dialog (the others' data is ui itself) */
#define TOP_UI_OF(self, member)                                                \
  ((TOP_UI *)((char *)(self) - offsetof(TOP_UI, member)))

/* the histories, one sample a tick */

/* main.c */
void ctui_wm_top_tick_now(TOP_UI *ui);
void ctui_wm_top_relayout(TOP_UI *ui);
/* the GPU box's next card */
void ctui_wm_top_next_gpu(TOP_UI *ui);
/* the tick at ms (clamped), the timer started again */
void ctui_wm_top_every(TOP_UI *ui, int ms);
const char *ctui_wm_top_user(unsigned uid, void *ctx);
const CTUI_WM_TOP_NET *ctui_wm_top_net_shown(TOP_UI *ui);

/* boxes.c */
void ctui_wm_top_boxes_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp);
void ctui_wm_top_boxes_free(TOP_UI *ui);
/* a Task Manager graph over cols x rows cells of self, what's kind, index,
 * span and big as given: `value` green, `second` (or NULL) red, remembered in
 * ui->graphs */
void ctui_wm_top_graph(TOP_UI *ui, CTUI_WIDGET *self, CTUI_COMPOSITOR *comp,
                       CTUI_DRAWN_LIVE *live, const CTUI_WM_TOP_GRAPH *what,
                       int row, int col, int cols, int rows,
                       const unsigned char *value, const unsigned char *second,
                       int count);

/* table.c */
void ctui_wm_top_table_setup(TOP_UI *ui);
void ctui_wm_top_table_sync(TOP_UI *ui);
void ctui_wm_top_table_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp);
void ctui_wm_top_table_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp);
/* a click on the header's shown column: sorts by it (again: reversed) */
int ctui_wm_top_table_sort(TOP_UI *ui, int shown);

/* input.c */
int ctui_wm_top_on_key(CTUI_WIDGET *self, CTUI_EVENT *event);
int ctui_wm_top_on_mouse(CTUI_WIDGET *self, CTUI_EVENT *event);
void ctui_wm_top_status_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp);
void ctui_wm_top_dlg_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp);
void ctui_wm_top_menu_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp);
/* the status line's news (err: in the error colour) */
void ctui_wm_top_msg(TOP_UI *ui, int err, const char *fmt, ...);
/* sig to the process pid + start (comm for the message), the outcome
 * said on the status line */
void ctui_wm_top_send(TOP_UI *ui, int pid, unsigned long long start,
                      const char *comm, int sig);

/* big.c: a graph in a window of its own, its whole history */
void ctui_wm_top_big_open(TOP_UI *ui, const CTUI_WM_TOP_GRAPH *graph);
void ctui_wm_top_big_close(TOP_UI *ui);
int ctui_wm_top_big_key(TOP_UI *ui, const CTUI_KEYPRESS_EVENT_DATA *keypress);
/* a press outside the window closes it: 1 then */
int ctui_wm_top_big_mouse(TOP_UI *ui, const CTUI_MOUSE_EVENT_DATA *mouse);
void ctui_wm_top_big_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp);

/* props.c: the Properties window over the rest while open */
void ctui_wm_top_props_open(TOP_UI *ui, const CTUI_WM_TOP_PROC *proc);
void ctui_wm_top_props_close(TOP_UI *ui);
void ctui_wm_top_props_tick(TOP_UI *ui);
int ctui_wm_top_props_key(TOP_UI *ui, const CTUI_KEYPRESS_EVENT_DATA *keypress);
int ctui_wm_top_props_mouse(TOP_UI *ui, const CTUI_MOUSE_EVENT_DATA *mouse);
void ctui_wm_top_props_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp);

#endif
