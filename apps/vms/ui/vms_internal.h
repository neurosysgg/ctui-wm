#ifndef CTUI_WM_VMS_INTERNAL_H
#define CTUI_WM_VMS_INTERNAL_H

/* ctui-vms' screen: its state and functions, shared between its
 * translation units (main.c and one file per concern beside it).
 * Private: nothing outside apps/vms/ui/ includes this; the logic the
 * tests see is apps/vms/NAME.h. */

#include "details.h"
#include "virt.h"

#include "app/appshell.h"
#include "base/config.h"
#include "look/drawn.h"

#include "ctui.h"
#include "widgets/dialog.h"
#include "widgets/entry.h"
#include "widgets/form.h"
#include "widgets/table.h"

#include <limits.h>
#include <stddef.h>

#define STATS_MS 1000
#define RETRY_MS 3000
#define DETAILS_EVERY 5 /* stats ticks between re-reading a running VM's */
#define JOBS 8
#define DEFAULT_URI "qemu:///system"

extern CTUI_WM_APPSHELL g_sh;
extern CTUI_WM_CONFIG *g_cfg;
extern const char *g_uri;
extern CTUI_WM_VMS g_v;
extern CTUI_TABLE g_table;
extern CTUI_WM_VMS_DETAILS g_det;
extern char g_viewer[1024];
/* the pages, a tab each in the header */
enum { PAGE_VMS, PAGE_NETS, PAGE_POOLS, PAGES };
extern int g_page;
extern int g_page_from[PAGES], g_page_to[PAGES]; /* the tabs' cells */

/* the machines page's views: the list, one domain's snapshots, or the
 * new-machine form in the list's place */
enum { VIEW_VMS, VIEW_SNAPS, VIEW_NEW };
extern int g_view;
extern CTUI_WM_VMS_SNAP *g_snaps;
extern int g_snap_count;
extern char g_snap_sel[128]; /* the selected one's name, kept over reloads */
extern CTUI_TABLE g_snap_table;
/* the networks and storage pages */
extern CTUI_TABLE g_net_table;
extern char g_net_sel[VIR_UUID_STRING_BUFLEN];
extern char g_net_users[256]; /* the running machines on the selected one */
extern int g_net_user_count;
extern CTUI_TABLE g_pool_table;
/* the networks and storage pages' views: the list, a form for a new
 * network / pool / volume, or one pool's volumes, in the list's place */
enum { OVIEW_LIST, OVIEW_FORM, OVIEW_VOLS };
extern int g_oview;
enum { OFORM_NET, OFORM_POOL, OFORM_VOL };
extern int g_oform_kind;
enum {
  OF_NAME,
  OF_TEXT,
  OF_CHOICE,
  OF_SIZE,
  OF_GAP,
  OF_CREATE,
  OF_CANCEL,
  OF_ROWS
};
extern CTUI_FORM_ROW g_of_rows[OF_ROWS];
extern CTUI_FORM g_oform;
extern char g_oform_err[200];
/* one pool's volumes */
extern CTUI_WM_VMS_VOL *g_vols;
extern int g_vol_count;
extern char g_vol_sel[256];
extern CTUI_TABLE g_vol_table;
extern char g_pool_sel[VIR_UUID_STRING_BUFLEN];

/* the new-machine form (install.h) */
#define ISOS 24
enum {
  NEW_NAME,
  NEW_ISO,
  NEW_FOUND,
  NEW_OS,
  NEW_GAP1,
  NEW_MEM,
  NEW_CPUS,
  NEW_DISK,
  NEW_POOL,
  NEW_FIRMWARE,
  NEW_NET,
  NEW_GAP2,
  NEW_CREATE,
  NEW_CANCEL,
  NEW_ROWS
};
extern char *g_isos[ISOS]; /* found ISOs, newest first */
extern int g_iso_count;
extern CTUI_FORM_ROW g_new_rows[NEW_ROWS];
extern CTUI_FORM g_form;
extern char g_new_cmd[2048]; /* what it runs, for the pane */
extern char g_new_err[160];  /* what's missing, for the pane */

/* the XML being edited (actions.c): what it is */
enum { EDIT_DOMAIN, EDIT_NET, EDIT_POOL };
extern CTUI_WM_VMS_JOB g_jobs[JOBS];
extern CTUI_TIMER *g_stats, *g_retry, *g_soon;
extern char g_status[512];
extern int g_status_error;

/* the dialog: an action's menu, or a question */
enum {
  DLG_MENU,
  DLG_MORE,
  DLG_DESTROY,
  DLG_SNAP_MENU,
  DLG_SNAP_TAKE,
  DLG_SNAP_REVERT,
  DLG_SNAP_DELETE,
  DLG_EDIT_FAILED,
  DLG_OBJ_MENU, /* a network's or a pool's */
  DLG_OBJ_STOP,
  DLG_OBJ_DELETE,
  DLG_VOL_DELETE,
};
extern CTUI_DIALOG g_dlg;
extern int g_dlg_mode;
extern char g_dlg_snap[256]; /* the snapshot or volume a question is about */
extern char g_dlg_title[300], g_dlg_text[600];
extern int g_menu[CTUI_DIALOG_MAX_BUTTONS]; /* the buttons' actions */

enum {
  ACT_VIEW = 100,
  ACT_CANCEL,
  ACT_SNAPS,
  ACT_SNAP_TAKE,
  ACT_EDIT,
  ACT_BACK,
  ACT_DELETE_TREE,
  ACT_MORE,
  ACT_NEW,
  ACT_VOLS,
  ACT_OBJ_DELETE,
};

extern CTUI_WIDGET g_header_w, g_table_w_, g_status_w;

/* main.c */
long long ctui_wm_vms_now_ms(void);
void ctui_wm_vms_status(int error, const char *fmt, ...)
    __attribute__((format(printf, 2, 3)));
CTUI_WM_VM *ctui_wm_vms_selected(void);
int ctui_wm_vms_running(const CTUI_WM_VM *vm);
int ctui_wm_vms_active(const CTUI_WM_VM *vm);
const CTUI_WM_VMS_JOB *ctui_wm_vms_job_for(const char *uuid);
void ctui_wm_vms_human(double bytes, int spelled, char *out, size_t cap);

/* actions.c */
void ctui_wm_vms_table_bind(void);
void ctui_wm_vms_page_refresh(void);
void ctui_wm_vms_select_moved(void);
int ctui_wm_vms_on_stats(CTUI_WIDGET *self, CTUI_EVENT *ev);
void ctui_wm_vms_connect_now(void);
void ctui_wm_vms_notify(void *ctx);
int ctui_wm_vms_job_slot(void);
void ctui_wm_vms_job_watch(int slot);
int ctui_wm_vms_job_go(const char *uuid, const char *name, CTUI_WM_VMS_ACTION a,
                       const char *arg, const char *snap);
void ctui_wm_vms_act(CTUI_WM_VM *vm, CTUI_WM_VMS_ACTION a);
void ctui_wm_vms_view(CTUI_WM_VM *vm);
void ctui_wm_vms_dialog_open(int mode, const char *uuid, int focus);
void ctui_wm_vms_destroy_ask(CTUI_WM_VM *vm);
void ctui_wm_vms_menu_add(const char *label, int action);
CTUI_WM_VMS_SNAP *ctui_wm_vms_snap_selected(void);
CTUI_WM_VM *ctui_wm_vms_snap_vm(void);
void ctui_wm_vms_snaps_close(void);
void ctui_wm_vms_snaps_open(CTUI_WM_VM *vm);
void ctui_wm_vms_snap_take_ask(CTUI_WM_VM *vm);
void ctui_wm_vms_snap_revert_ask(CTUI_WM_VM *vm, const CTUI_WM_VMS_SNAP *sn);
void ctui_wm_vms_snap_delete_ask(CTUI_WM_VM *vm, const CTUI_WM_VMS_SNAP *sn);
void ctui_wm_vms_snap_menu_open(CTUI_WM_VM *vm);
void ctui_wm_vms_edit_clear(void);
void ctui_wm_vms_edit_start(CTUI_WM_VM *vm);
void ctui_wm_vms_edit_begin(int kind, const char *uuid, const char *name,
                            char *xml);
void ctui_wm_vms_menu_open(CTUI_WM_VM *vm);
void ctui_wm_vms_dialog_done(int pick);

/* objects.c */
CTUI_WM_VMS_NET *ctui_wm_vms_net_selected(void);
CTUI_WM_VMS_POOL *ctui_wm_vms_pool_selected(void);
void ctui_wm_vms_net_users(void);
void ctui_wm_vms_nets_sync(void);
void ctui_wm_vms_pools_sync(void);
void ctui_wm_vms_page_set(int page);
int ctui_wm_vms_obj_selected(const char **uuid, const char **name, int *active_,
                             int *autostart);
void ctui_wm_vms_obj_act(CTUI_WM_VMS_ACTION net_action);
void ctui_wm_vms_obj_stop_ask(void);
void ctui_wm_vms_obj_menu_open(void);
void ctui_wm_vms_obj_dialog_done(int pick);
CTUI_WM_VMS_POOL *ctui_wm_vms_vol_pool(void);
CTUI_WM_VMS_VOL *ctui_wm_vms_vol_selected(void);
void ctui_wm_vms_vols_load(void);
void ctui_wm_vms_vols_open(void);
void ctui_wm_vms_oform_open(int kind);
void ctui_wm_vms_oform_did(int what);
int ctui_wm_vms_oform_key(const CTUI_KEYPRESS_EVENT_DATA *kp);
void ctui_wm_vms_obj_edit(void);
void ctui_wm_vms_obj_delete_ask(void);
void ctui_wm_vms_vol_delete_ask(void);
int ctui_wm_vms_vol_key(const CTUI_KEYPRESS_EVENT_DATA *kp);

/* new.c */
void ctui_wm_vms_new_open(void);
void ctui_wm_vms_new_done(const CTUI_WM_VMS_JOB *j);
void ctui_wm_vms_new_form_did(int what);
int ctui_wm_vms_new_key(const CTUI_KEYPRESS_EVENT_DATA *kp);

/* render.c */
void ctui_wm_vms_header_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp);
void ctui_wm_vms_table_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp);
void ctui_wm_vms_pv_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp);
void ctui_wm_vms_full_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp);
void ctui_wm_vms_status_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp);
void ctui_wm_vms_header_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp);
void ctui_wm_vms_rules_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp);
void ctui_wm_vms_table_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp);
void ctui_wm_vms_pv_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp);
void ctui_wm_vms_status_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp);
void ctui_wm_vms_dlg_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp);
int ctui_wm_vms_snap_cell_icon(void *ctx, int row, int col, CTUI_WIDGET *self,
                                CTUI_COMPOSITOR *comp, int line, int x, int w,
                                const CTUI_CELL *pen);
const char *ctui_wm_vms_snap_cell(void *ctx, int row, int col, char *scratch,
                                  size_t cap);
const char *ctui_wm_vms_net_cell(void *ctx, int row, int col, char *scratch,
                                 size_t cap);
const char *ctui_wm_vms_pool_cell(void *ctx, int row, int col, char *scratch,
                                  size_t cap);
const char *ctui_wm_vms_vol_cell(void *ctx, int row, int col, char *scratch,
                                 size_t cap);
unsigned char ctui_wm_vms_obj_row_fg(void *ctx, int row);
unsigned char ctui_wm_vms_snap_row_fg(void *ctx, int row);
/* render.c: the CPU graph's live image (in a look) */
extern CTUI_DRAWN_LIVE g_cpu_graph;

int ctui_wm_vms_cell_icon(void *ctx, int row, int col, CTUI_WIDGET *self,
                           CTUI_COMPOSITOR *comp, int line, int x, int w,
                           const CTUI_CELL *pen);
const char *ctui_wm_vms_cell(void *ctx, int row, int col, char *scratch,
                             size_t cap);
unsigned char ctui_wm_vms_row_fg(void *ctx, int row);

/* input.c */
int ctui_wm_vms_on_key(CTUI_WIDGET *self, CTUI_EVENT *ev);
int ctui_wm_vms_on_mouse(CTUI_WIDGET *self, CTUI_EVENT *ev);

#endif
