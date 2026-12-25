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

/* the pages, a tab each in the header */
enum { PAGE_VMS, PAGE_NETS, PAGE_POOLS, PAGES };

/* the machines page's views: the list, one domain's snapshots, or the
 * new-machine form in the list's place */
enum { VIEW_VMS, VIEW_SNAPS, VIEW_NEW };
/* the networks and storage pages */
/* the networks and storage pages' views: the list, a form for a new
 * network / pool / volume, or one pool's volumes, in the list's place */
enum { OVIEW_LIST, OVIEW_FORM, OVIEW_VOLS };
enum { OFORM_NET, OFORM_POOL, OFORM_VOL };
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
/* one pool's volumes */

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

/* the XML being edited (actions.c): what it is */
enum { EDIT_DOMAIN, EDIT_NET, EDIT_POOL };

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

/* the screen's whole state: one, made in main(), handed to every function
 * here as `ui` (callbacks find it in their widget's, table's or the
 * connection's userdata), the way the supervisor's SUPER is */
typedef struct {
  CTUI_WM_APPSHELL sh;
  CTUI_APP app;
  CTUI_WM_CONFIG *cfg;
  const char *uri;
  CTUI_WM_VMS v;    /* the connection and what it lists */
  CTUI_TABLE table; /* the machines */
  CTUI_TABLE_COLUMN columns[6];
  CTUI_WM_VMS_DETAILS det;               /* the selected machine's */
  char sel_uuid[VIR_UUID_STRING_BUFLEN]; /* the selection, kept over reloads */
  char det_uuid[VIR_UUID_STRING_BUFLEN]; /* whose det is */
  int ticks;                             /* stats ticks since det was read */
  char viewer[1024];
  int page;                             /* PAGE_* */
  int page_from[PAGES], page_to[PAGES]; /* the tabs' cells */
  int page_hover; /* 1 + the tab under the pointer (0: none) */
  int view;       /* VIEW_*: the machines page's */
  int oview;      /* OVIEW_*: the other pages' */
  struct {
    CTUI_WM_VMS_SNAP *list;
    int count;
    char uuid[VIR_UUID_STRING_BUFLEN]; /* whose */
    char sel[128]; /* the selected one's name, kept over reloads */
    CTUI_TABLE table;
    CTUI_TABLE_COLUMN columns[4];
    char name[128]; /* a new snapshot's, typed */
    CTUI_ENTRY entry;
  } snap;
  /* the networks and storage pages */
  struct {
    CTUI_TABLE table;
    CTUI_TABLE_COLUMN columns[5];
    char sel[VIR_UUID_STRING_BUFLEN];
    char users[256]; /* the running machines on the selected one */
    int user_count;
  } net;
  struct {
    CTUI_TABLE table;
    CTUI_TABLE_COLUMN columns[6];
    char sel[VIR_UUID_STRING_BUFLEN];
  } pool;
  /* one pool's volumes */
  struct {
    CTUI_WM_VMS_VOL *list;
    int count;
    char pool[VIR_UUID_STRING_BUFLEN]; /* whose */
    char sel[256];
    CTUI_TABLE table;
    CTUI_TABLE_COLUMN columns[4];
  } vol;
  /* the form for a new network, pool or volume */
  struct {
    int kind; /* OFORM_* */
    int back; /* the view it goes back to */
    CTUI_FORM_ROW rows[OF_ROWS];
    CTUI_FORM form;
    char err[200];
    char name[64], text[1024];
    CTUI_ENTRY name_e, text_e;
  } oform;
  /* the new-machine form */
  struct {
    char *isos[ISOS]; /* found ISOs, newest first */
    int iso_count;
    const char *iso_labels[ISOS + 1]; /* their names, then "-" */
    const char *pool_opts[32];
    int pool_opt_count;
    const char *net_opts[34]; /* networks, then user, none */
    int net_opt_count, net_opt_user, net_opt_none;
    CTUI_FORM_ROW rows[NEW_ROWS];
    CTUI_FORM form;
    char cmd[2048]; /* what it runs, for the pane */
    char err[160];  /* what's missing, for the pane */
    char name[128], iso[PATH_MAX], os[64];
    CTUI_ENTRY name_e, iso_e, os_e;
  } inst;
  /* the XML being edited: a file of ours until it's saved or dropped */
  struct {
    char path[PATH_MAX];
    char uuid[VIR_UUID_STRING_BUFLEN];
    char name[128];
    char *orig; /* what libvirt gave: unchanged = nothing to save */
    int kind;   /* EDIT_DOMAIN, EDIT_NET, EDIT_POOL */
  } edit;
  CTUI_WM_VMS_JOB jobs[JOBS];
  CTUI_IO_WATCH *job_watch[JOBS];
  CTUI_TIMER *stats, *retry, *soon;
  char status[512];
  int status_error;
  /* the dialog: an action's menu, or a question */
  struct {
    CTUI_DIALOG box;
    int mode;                          /* DLG_* */
    char uuid[VIR_UUID_STRING_BUFLEN]; /* what it's about */
    char about[256]; /* the snapshot or volume a question is about */
    char title[300], text[600];
    int menu[CTUI_DIALOG_MAX_BUTTONS]; /* the buttons' actions */
  } dlg;
  CTUI_WIDGET header_w, rules_w, table_w, pv_w, status_w, dlg_w;
  int table_cols, pv_x, pv_cols; /* the panes (render.c's layout) */
  CTUI_DRAWN_LIVE cpu_graph;     /* the CPU graph's live image (in a look) */
} VMS_UI;

/* the state a widget of its own belongs to: for table_w, whose data is
 * whichever table or form shows (the others' data is ui itself) */
#define VMS_UI_OF(self, member)                                                \
  ((VMS_UI *)((char *)(self) - offsetof(VMS_UI, member)))

/* main.c */
long long ctui_wm_vms_now_ms(void);
void ctui_wm_vms_status(VMS_UI *ui, int error, const char *fmt, ...)
    __attribute__((format(printf, 3, 4)));
CTUI_WM_VM *ctui_wm_vms_selected(VMS_UI *ui);
int ctui_wm_vms_running(const CTUI_WM_VM *vm);
int ctui_wm_vms_active(const CTUI_WM_VM *vm);
const CTUI_WM_VMS_JOB *ctui_wm_vms_job_for(VMS_UI *ui, const char *uuid);
void ctui_wm_vms_human(double bytes, int spelled, char *out, size_t cap);

/* actions.c */
void ctui_wm_vms_table_bind(VMS_UI *ui);
void ctui_wm_vms_page_refresh(VMS_UI *ui);
void ctui_wm_vms_select_moved(VMS_UI *ui);
int ctui_wm_vms_on_stats(CTUI_WIDGET *self, CTUI_EVENT *event);
void ctui_wm_vms_connect_now(VMS_UI *ui);
void ctui_wm_vms_notify(void *ctx);
int ctui_wm_vms_job_slot(VMS_UI *ui);
void ctui_wm_vms_job_watch(VMS_UI *ui, int slot);
int ctui_wm_vms_job_go(VMS_UI *ui, const char *uuid, const char *name,
                       CTUI_WM_VMS_ACTION action, const char *arg,
                       const char *snap);
void ctui_wm_vms_act(VMS_UI *ui, CTUI_WM_VM *vm, CTUI_WM_VMS_ACTION action);
void ctui_wm_vms_view(VMS_UI *ui, CTUI_WM_VM *vm);
void ctui_wm_vms_dialog_open(VMS_UI *ui, int mode, const char *uuid, int focus);
void ctui_wm_vms_destroy_ask(VMS_UI *ui, CTUI_WM_VM *vm);
void ctui_wm_vms_menu_add(VMS_UI *ui, const char *label, int action);
CTUI_WM_VMS_SNAP *ctui_wm_vms_snap_selected(VMS_UI *ui);
CTUI_WM_VM *ctui_wm_vms_snap_vm(VMS_UI *ui);
void ctui_wm_vms_snaps_close(VMS_UI *ui);
void ctui_wm_vms_snaps_open(VMS_UI *ui, CTUI_WM_VM *vm);
void ctui_wm_vms_snap_take_ask(VMS_UI *ui, CTUI_WM_VM *vm);
void ctui_wm_vms_snap_revert_ask(VMS_UI *ui, CTUI_WM_VM *vm,
                                 const CTUI_WM_VMS_SNAP *snap);
void ctui_wm_vms_snap_delete_ask(VMS_UI *ui, CTUI_WM_VM *vm,
                                 const CTUI_WM_VMS_SNAP *snap);
void ctui_wm_vms_snap_menu_open(VMS_UI *ui, CTUI_WM_VM *vm);
void ctui_wm_vms_edit_clear(VMS_UI *ui);
void ctui_wm_vms_edit_start(VMS_UI *ui, CTUI_WM_VM *vm);
void ctui_wm_vms_edit_begin(VMS_UI *ui, int kind, const char *uuid,
                            const char *name, char *xml);
void ctui_wm_vms_menu_open(VMS_UI *ui, CTUI_WM_VM *vm);
void ctui_wm_vms_dialog_done(VMS_UI *ui, int pick);

/* objects.c */
CTUI_WM_VMS_NET *ctui_wm_vms_net_selected(VMS_UI *ui);
CTUI_WM_VMS_POOL *ctui_wm_vms_pool_selected(VMS_UI *ui);
void ctui_wm_vms_net_users(VMS_UI *ui);
void ctui_wm_vms_nets_sync(VMS_UI *ui);
void ctui_wm_vms_pools_sync(VMS_UI *ui);
void ctui_wm_vms_page_set(VMS_UI *ui, int page);
int ctui_wm_vms_obj_selected(VMS_UI *ui, const char **uuid, const char **name,
                             int *active_, int *autostart);
void ctui_wm_vms_obj_act(VMS_UI *ui, CTUI_WM_VMS_ACTION net_action);
void ctui_wm_vms_obj_stop_ask(VMS_UI *ui);
void ctui_wm_vms_obj_menu_open(VMS_UI *ui);
void ctui_wm_vms_obj_dialog_done(VMS_UI *ui, int pick);
CTUI_WM_VMS_POOL *ctui_wm_vms_vol_pool(VMS_UI *ui);
CTUI_WM_VMS_VOL *ctui_wm_vms_vol_selected(VMS_UI *ui);
void ctui_wm_vms_vols_load(VMS_UI *ui);
void ctui_wm_vms_vols_open(VMS_UI *ui);
void ctui_wm_vms_oform_open(VMS_UI *ui, int kind);
void ctui_wm_vms_oform_did(VMS_UI *ui, int what);
int ctui_wm_vms_oform_key(VMS_UI *ui, const CTUI_KEYPRESS_EVENT_DATA *keypress);
void ctui_wm_vms_obj_edit(VMS_UI *ui);
void ctui_wm_vms_obj_delete_ask(VMS_UI *ui);
void ctui_wm_vms_vol_delete_ask(VMS_UI *ui);
int ctui_wm_vms_vol_key(VMS_UI *ui, const CTUI_KEYPRESS_EVENT_DATA *keypress);

/* new.c */
void ctui_wm_vms_new_open(VMS_UI *ui);
void ctui_wm_vms_new_done(VMS_UI *ui, const CTUI_WM_VMS_JOB *j);
void ctui_wm_vms_new_form_did(VMS_UI *ui, int what);
int ctui_wm_vms_new_key(VMS_UI *ui, const CTUI_KEYPRESS_EVENT_DATA *keypress);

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
unsigned char ctui_wm_vms_net_row_fg(void *ctx, int row);
unsigned char ctui_wm_vms_pool_row_fg(void *ctx, int row);
unsigned char ctui_wm_vms_snap_row_fg(void *ctx, int row);

int ctui_wm_vms_cell_icon(void *ctx, int row, int col, CTUI_WIDGET *self,
                          CTUI_COMPOSITOR *comp, int line, int x, int w,
                          const CTUI_CELL *pen);
const char *ctui_wm_vms_cell(void *ctx, int row, int col, char *scratch,
                             size_t cap);
unsigned char ctui_wm_vms_row_fg(void *ctx, int row);

/* input.c */
int ctui_wm_vms_on_key(CTUI_WIDGET *self, CTUI_EVENT *event);
int ctui_wm_vms_on_mouse(CTUI_WIDGET *self, CTUI_EVENT *event);

#endif
