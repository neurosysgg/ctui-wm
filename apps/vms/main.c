/* ctui-vms: libvirt's virtual machines in the terminal (phase 12, step
 * 5). Management only: the domains as a table with live state and stats,
 * a details pane, start / shut down / reboot / force off / pause /
 * autostart, a domain's snapshots (a view of their own: take, revert,
 * delete), its XML in $EDITOR (like virsh edit), a new machine (a form
 * handed to virt-install: install.h), the networks and storage pools
 * (pages of their own: start, stop, autostart) -- every change in a child
 * (virt.h) -- and a guest's screen in an external viewer (viewer.h). See
 * docs/vms.md. */
#define _GNU_SOURCE

#include "details.h"
#include "install.h"
#include "viewer.h"
#include "virt.h"
#include "virtev.h"

#include "app/appshell.h"
#include "config.h"

#include "ctui.h"
#include "widgets/dialog.h"
#include "widgets/entry.h"
#include "widgets/form.h"
#include "widgets/table.h"

#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#define STATS_MS 1000
#define RETRY_MS 3000
#define DETAILS_EVERY 5 /* stats ticks between re-reading a running VM's */
#define JOBS 8
#define DEFAULT_URI "qemu:///system"

static CTUI_WM_APPSHELL g_sh;
static CTUI_APP g_app;
static CTUI_WM_CONFIG *g_cfg;
static const char *g_uri = DEFAULT_URI;
static CTUI_WM_VMS g_v = {.lifecycle_id = -1};
static CTUI_TABLE_COLUMN g_columns[] = {
    {.title = "Name"},
    {.title = "State", .width = 10},
    {.title = "CPU", .width = 4, .align_right = 1},
    {.title = "Memory", .width = 8, .align_right = 1},
    {.title = "Disk", .width = 8, .align_right = 1},
    {.title = "Net", .width = 8, .align_right = 1},
};
static CTUI_TABLE g_table = {.columns = g_columns,
                             .column_count = 6,
                             .header = 1,
                             .sort_col = -1};
static char g_sel_uuid[VIR_UUID_STRING_BUFLEN];
static CTUI_WM_VMS_DETAILS g_det;
static char g_det_uuid[VIR_UUID_STRING_BUFLEN];
static char g_viewer[1024];
static int g_ticks;
/* the pages, a tab each in the header */
enum { PAGE_VMS, PAGE_NETS, PAGE_POOLS, PAGES };
static const char *const g_page_names[PAGES] = {"Machines", "Networks",
                                                "Storage"};
static int g_page;
static int g_page_from[PAGES], g_page_to[PAGES]; /* the tabs' cells */

/* the machines page's views: the list, one domain's snapshots, or the
 * new-machine form in the list's place */
enum { VIEW_VMS, VIEW_SNAPS, VIEW_NEW };
static int g_view;
static char g_snap_uuid[VIR_UUID_STRING_BUFLEN]; /* whose */
static CTUI_WM_VMS_SNAP *g_snaps;
static int g_snap_count;
static char g_snap_sel[128]; /* the selected one's name, kept over reloads */
static CTUI_TABLE_COLUMN g_snap_columns[] = {
    {.title = "Snapshot"},
    {.title = "Taken", .width = 16},
    {.title = "State", .width = 9},
    {.title = "Memory", .width = 6},
};
static CTUI_TABLE g_snap_table = {.columns = g_snap_columns,
                                  .column_count = 4,
                                  .header = 1,
                                  .sort_col = -1};
/* the networks and storage pages */
static CTUI_TABLE_COLUMN g_net_columns[] = {
    {.title = "Network"},
    {.title = "State", .width = 8},
    {.title = "Auto", .width = 4},
    {.title = "Mode", .width = 7},
    {.title = "Address", .width = 18},
};
static CTUI_TABLE g_net_table = {.columns = g_net_columns,
                                 .column_count = 5,
                                 .header = 1,
                                 .sort_col = -1};
static char g_net_sel[VIR_UUID_STRING_BUFLEN];
static char g_net_users[256]; /* the running machines on the selected one */
static int g_net_user_count;
static CTUI_TABLE_COLUMN g_pool_columns[] = {
    {.title = "Pool"},
    {.title = "State", .width = 9},
    {.title = "Auto", .width = 4},
    {.title = "Type", .width = 7},
    {.title = "Size", .width = 6, .align_right = 1},
    {.title = "Free", .width = 6, .align_right = 1},
};
static CTUI_TABLE g_pool_table = {.columns = g_pool_columns,
                                  .column_count = 6,
                                  .header = 1,
                                  .sort_col = -1};
/* the networks and storage pages' views: the list, a form for a new
 * network / pool / volume, or one pool's volumes, in the list's place */
enum { OVIEW_LIST, OVIEW_FORM, OVIEW_VOLS };
static int g_oview;
enum { OFORM_NET, OFORM_POOL, OFORM_VOL };
static int g_oform_kind;
static int g_oform_back; /* the view it goes back to */
static char g_of_name[64], g_of_text[1024];
static CTUI_ENTRY g_of_name_e = {.buf = g_of_name,
                                 .cap = sizeof g_of_name,
                                 .placeholder = "its name"};
static CTUI_ENTRY g_of_text_e = {.buf = g_of_text, .cap = sizeof g_of_text};
static const char *const g_net_modes[] = {"NAT: reaches out through the host",
                                          "isolated: host and machines only"};
static const char *const g_vol_formats[] = {"qcow2", "raw"};
enum { OF_NAME, OF_TEXT, OF_CHOICE, OF_SIZE, OF_GAP, OF_CREATE, OF_CANCEL,
       OF_ROWS };
static CTUI_FORM_ROW g_of_rows[OF_ROWS];
static CTUI_FORM g_oform = {.rows = g_of_rows, .count = OF_ROWS, .drag = -1};
static char g_oform_err[200];
/* one pool's volumes */
static char g_vol_pool[VIR_UUID_STRING_BUFLEN];
static CTUI_WM_VMS_VOL *g_vols;
static int g_vol_count;
static char g_vol_sel[256];
static CTUI_TABLE_COLUMN g_vol_columns[] = {
    {.title = "Volume"},
    {.title = "Format", .width = 6},
    {.title = "Size", .width = 6, .align_right = 1},
    {.title = "Used", .width = 6, .align_right = 1},
};
static CTUI_TABLE g_vol_table = {.columns = g_vol_columns,
                                 .column_count = 4,
                                 .header = 1,
                                 .sort_col = -1};
static char g_pool_sel[VIR_UUID_STRING_BUFLEN];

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
static char g_new_name[128], g_new_iso[PATH_MAX], g_new_os[64];
static CTUI_ENTRY g_new_name_e = {.buf = g_new_name,
                                  .cap = sizeof g_new_name,
                                  .placeholder = "a name"};
static CTUI_ENTRY g_new_iso_e = {.buf = g_new_iso,
                                 .cap = sizeof g_new_iso,
                                 .placeholder = "an ISO file, or a URL"};
static CTUI_ENTRY g_new_os_e = {.buf = g_new_os,
                                .cap = sizeof g_new_os,
                                .placeholder = "detect"};
static char *g_isos[ISOS];            /* found ISOs, newest first */
static const char *g_iso_labels[ISOS + 1]; /* their names, then "-" */
static int g_iso_count;
static const char *g_pool_opts[32];
static int g_pool_opt_count;
static const char *g_net_opts[34]; /* networks, then user, none */
static int g_net_opt_count, g_net_opt_user, g_net_opt_none;
static const char *const g_firmwares[] = {"UEFI", "BIOS"};
static CTUI_FORM_ROW g_new_rows[NEW_ROWS];
static CTUI_FORM g_form = {.rows = g_new_rows, .count = NEW_ROWS, .drag = -1};
static char g_new_cmd[2048]; /* what it runs, for the pane */
static char g_new_err[160];  /* what's missing, for the pane */

/* the XML being edited: a file of ours until it's saved or dropped */
static struct {
  char path[PATH_MAX];
  char uuid[VIR_UUID_STRING_BUFLEN];
  char name[128];
  char *orig; /* what libvirt gave: unchanged = nothing to save */
  int kind;   /* EDIT_DOMAIN, EDIT_NET, EDIT_POOL */
} g_edit;
enum { EDIT_DOMAIN, EDIT_NET, EDIT_POOL };
static CTUI_WM_VMS_JOB g_jobs[JOBS];
static CTUI_IO_WATCH *g_job_watch[JOBS];
static CTUI_TIMER *g_stats, *g_retry, *g_soon;
static char g_status[512];
static int g_status_error;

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
static CTUI_DIALOG g_dlg = {.progress = -1};
static int g_dlg_mode;
static char g_dlg_uuid[VIR_UUID_STRING_BUFLEN];
static char g_dlg_snap[256]; /* the snapshot or volume a question is about */
static char g_snap_name[128]; /* a new snapshot's, typed */
static CTUI_ENTRY g_snap_entry = {.buf = g_snap_name,
                                  .cap = sizeof g_snap_name,
                                  .placeholder = "its name"};
static char g_dlg_title[300], g_dlg_text[600];
static int g_menu[CTUI_DIALOG_MAX_BUTTONS]; /* the buttons' actions */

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

static int g_table_w, g_pv_x, g_pv_w;
static CTUI_WIDGET g_header_w, g_table_w_, g_pv_w_, g_rules_w, g_status_w,
    g_dlg_w;

static long long now_ms(void) {
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return (long long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

static void status(int error, const char *fmt, ...)
    __attribute__((format(printf, 2, 3)));
static void status(int error, const char *fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(g_status, sizeof g_status, fmt, ap);
  va_end(ap);
  g_status_error = error;
}

static CTUI_WM_VM *selected(void) {
  return g_table.selected >= 0 && g_table.selected < g_v.count
             ? &g_v.vms[g_table.selected]
             : NULL;
}

static int running(const CTUI_WM_VM *vm) {
  return vm->state == VIR_DOMAIN_RUNNING || vm->state == VIR_DOMAIN_BLOCKED;
}

static int active(const CTUI_WM_VM *vm) {
  return running(vm) || vm->state == VIR_DOMAIN_PAUSED ||
         vm->state == VIR_DOMAIN_SHUTDOWN || vm->state == VIR_DOMAIN_PMSUSPENDED;
}

static const CTUI_WM_VMS_JOB *job_for(const char *uuid) {
  for (int i = 0; i < JOBS; i++) {
    if (g_jobs[i].pid > 0 && !strcmp(g_jobs[i].uuid, uuid)) {
      return &g_jobs[i];
    }
  }
  return NULL;
}

/* the table's "1.2G", "340M", "12K", "0"; spelled out (the details pane)
 * "1.2 GiB", "340 MiB", "0 B" */
static void human(double bytes, int spelled, char *out, size_t cap) {
  static const char units[] = "BKMGTP";
  int u = 0;
  while (bytes >= 1000 && u < 5) {
    bytes /= 1024;
    u++;
  }
  const char *fmt = u == 0 || bytes >= 10 ? "%.0f%s%c%s" : "%.1f%s%c%s";
  if (u == 0 && !spelled) {
    snprintf(out, cap, "%.0f", bytes);
    return;
  }
  snprintf(out, cap, fmt, bytes, spelled ? " " : "", units[u],
           spelled && u ? "iB" : "");
}

/* --- the details pane's content --- */

static void details_load(int force) {
  CTUI_WM_VM *vm = selected();
  if (!vm) {
    g_det_uuid[0] = '\0';
    return;
  }
  if (!force && !strcmp(g_det_uuid, vm->uuid)) {
    return;
  }
  snprintf(g_det_uuid, sizeof g_det_uuid, "%s", vm->uuid);
  ctui_wm_vms_details(&g_v, g_table.selected, &g_det);
  const CTUI_WM_JSON *viewers =
      ctui_wm_json_get(g_cfg ? g_cfg->vms : NULL, "viewers");
  if (ctui_wm_vms_viewer(viewers, vm->name, vm->uuid, g_v.uri,
                         g_det.looking_glass, getenv("PATH"), g_viewer,
                         sizeof g_viewer) != 0) {
    g_viewer[0] = '\0';
  }
}

/* --- the list --- */

static void table_sync(void) {
  g_table.count = g_v.count;
  int at = g_sel_uuid[0] ? ctui_wm_vms_find(&g_v, g_sel_uuid) : -1;
  ctui_table_select(&g_table, at >= 0 ? at : g_table.selected);
  CTUI_WM_VM *vm = selected();
  snprintf(g_sel_uuid, sizeof g_sel_uuid, "%s", vm ? vm->uuid : "");
}

static void snaps_load(void);
static void nets_sync(void);
static void pools_sync(void);

/* the left pane's widget shows the page's table (or the form) */
static void table_bind(void) {
  void *data = g_page != PAGE_VMS && g_oview == OVIEW_FORM
                   ? (void *)&g_oform
               : g_page == PAGE_POOLS && g_oview == OVIEW_VOLS
                   ? (void *)&g_vol_table
               : g_page == PAGE_NETS  ? (void *)&g_net_table
               : g_page == PAGE_POOLS ? (void *)&g_pool_table
               : g_view == VIEW_SNAPS ? (void *)&g_snap_table
               : g_view == VIEW_NEW   ? (void *)&g_form
                                      : (void *)&g_table;
  g_table_w_.widget_data = data;
}

static void refresh(void) {
  if (ctui_wm_vms_refresh(&g_v) == 0) {
    table_sync();
    details_load(1);
    if (g_page == PAGE_VMS && g_view == VIEW_SNAPS) {
      snaps_load();
    }
  }
  if (g_page == PAGE_NETS && ctui_wm_vms_refresh_nets(&g_v) == 0) {
    nets_sync();
  }
  if (g_page == PAGE_POOLS && ctui_wm_vms_refresh_pools(&g_v) == 0) {
    pools_sync();
  }
}

static void select_moved(void) {
  CTUI_WM_VM *vm = selected();
  snprintf(g_sel_uuid, sizeof g_sel_uuid, "%s", vm ? vm->uuid : "");
  details_load(0);
}

static int on_stats(CTUI_WIDGET *self, CTUI_EVENT *ev) {
  (void)self;
  (void)ev;
  if (!g_v.conn) {
    return 0;
  }
  int any = 0;
  for (int i = 0; i < g_v.count; i++) {
    any |= active(&g_v.vms[i]);
  }
  if (!any) {
    return 0;
  }
  ctui_wm_vms_stats(&g_v, now_ms());
  CTUI_WM_VM *vm = selected();
  if (vm && running(vm) && ++g_ticks % DETAILS_EVERY == 0) {
    details_load(1); /* a fresh guest's address shows up late */
  }
  return 1;
}

static void connect_now(void);

static int on_retry(CTUI_WIDGET *self, CTUI_EVENT *ev) {
  (void)self;
  (void)ev;
  connect_now();
  return 1;
}

static void connect_now(void) {
  if (g_v.conn) {
    ctui_wm_vms_close(&g_v);
  }
  g_det_uuid[0] = '\0';
  if (ctui_wm_vms_open(&g_v, g_uri) == 0 && ctui_wm_vms_refresh(&g_v) == 0) {
    if (g_retry) {
      ctui_timer_cancel(g_retry);
      g_retry = NULL;
    }
    table_sync();
    details_load(1);
    ctui_wm_vms_stats(&g_v, now_ms());
    return;
  }
  ctui_wm_vms_close(&g_v);
  table_sync();
  if (!g_retry) {
    g_retry = ctui_timer_register(RETRY_MS, &g_header_w, on_retry);
  }
}

/* an event or the connection closing, noted inside libvirt's dispatch:
 * acted on from the loop, right after */
static int on_soon(CTUI_WIDGET *self, CTUI_EVENT *ev) {
  (void)self;
  (void)ev;
  ctui_timer_cancel(g_soon);
  g_soon = NULL;
  if (g_v.lost) {
    status(1, "lost the connection to libvirt: reconnecting");
    connect_now();
  } else if (g_v.changed) {
    refresh();
  }
  return 1;
}

static void notify(void *ctx) {
  (void)ctx;
  if (!g_soon) {
    g_soon = ctui_timer_register(0, &g_header_w, on_soon);
  }
}

/* --- actions --- */

static void edit_done(const CTUI_WM_VMS_JOB *j);
static void new_done(const CTUI_WM_VMS_JOB *j);
static void vols_load(void);
static void vols_open(void);
static CTUI_WM_VMS_POOL *vol_pool(void);
static void obj_edit(void);
static void obj_delete_ask(void);

static int on_job(CTUI_WIDGET *self, CTUI_EVENT *ev) {
  (void)self;
  const CTUI_IO_EVENT_DATA *io = ev->event_data;
  for (int i = 0; i < JOBS; i++) {
    CTUI_WM_VMS_JOB *j = &g_jobs[i];
    if (j->pid <= 0 || j->fd != io->fd || !ctui_wm_vms_job_read(j)) {
      continue;
    }
    ctui_io_unwatch(g_job_watch[i]);
    g_job_watch[i] = NULL;
    j->pid = 0;
    if (j->action == CTUI_WM_VMS_DEFINE ||
        j->action == CTUI_WM_VMS_NET_DEFINE ||
        j->action == CTUI_WM_VMS_POOL_DEFINE) {
      edit_done(j);
    } else if (j->err[0] && (j->action == CTUI_WM_VMS_VOL_CREATE ||
                             j->action == CTUI_WM_VMS_VOL_DELETE)) {
      status(1, "can't %s %s: %s", j->action == CTUI_WM_VMS_VOL_CREATE
                                         ? "create volume"
                                         : "delete volume",
             j->snap, j->err);
    } else if (j->action == CTUI_WM_VMS_VOL_CREATE ||
               j->action == CTUI_WM_VMS_VOL_DELETE) {
      status(0, "%s: volume %s %s", j->name, j->snap,
             j->action == CTUI_WM_VMS_VOL_CREATE ? "created" : "deleted");
    } else if (!j->err[0] && (j->action == CTUI_WM_VMS_NET_CREATE ||
                              j->action == CTUI_WM_VMS_POOL_CREATE)) {
      status(0, "%s created, running, starting with the host", j->name);
      /* selected once the lists are read again (by its name: no uuid
       * yet when it was asked for) */
      int net = j->action == CTUI_WM_VMS_NET_CREATE;
      net ? ctui_wm_vms_refresh_nets(&g_v) : ctui_wm_vms_refresh_pools(&g_v);
      for (int k = 0; k < (net ? g_v.net_count : g_v.pool_count); k++) {
        const char *nm = net ? g_v.nets[k].info.name : g_v.pools[k].name;
        if (!strcmp(nm, j->name)) {
          snprintf(net ? g_net_sel : g_pool_sel, VIR_UUID_STRING_BUFLEN, "%s",
                   net ? g_v.nets[k].uuid : g_v.pools[k].uuid);
        }
      }
    } else if (!j->err[0] && (j->action == CTUI_WM_VMS_NET_UNDEFINE ||
                              j->action == CTUI_WM_VMS_POOL_UNDEFINE)) {
      status(0, "%s deleted", j->name);
    } else if (j->action == CTUI_WM_VMS_INSTALL) {
      new_done(j);
      continue; /* it refreshed */
    } else if (j->err[0]) {
      status(1, "can't %s %s: %s", ctui_wm_vms_action_name(j->action),
             j->name, j->err);
    } else if (j->action == CTUI_WM_VMS_SHUTDOWN) {
      status(0, "%s is shutting down", j->name);
    } else if (j->action == CTUI_WM_VMS_REBOOT) {
      status(0, "%s is rebooting", j->name);
    } else if (j->action == CTUI_WM_VMS_SNAP_TAKE) {
      status(0, "%s: took snapshot %s", j->name, j->snap);
      snprintf(g_snap_sel, sizeof g_snap_sel, "%s", j->snap);
    } else if (j->action == CTUI_WM_VMS_SNAP_REVERT) {
      status(0, "%s is back at %s", j->name, j->snap);
    } else if (j->action == CTUI_WM_VMS_SNAP_DELETE ||
               j->action == CTUI_WM_VMS_SNAP_DELETE_TREE) {
      status(0, "%s: deleted %s%s", j->name, j->snap,
             j->action == CTUI_WM_VMS_SNAP_DELETE_TREE ? " and what came after"
                                                       : "");
    }
    /* autostart and snapshots send no event; the rest are here already */
    refresh();
    if (g_oview == OVIEW_VOLS) {
      vols_load();
    }
  }
  return 1;
}

/* a free job slot, or -1 */
static int job_slot(void) {
  for (int i = 0; i < JOBS; i++) {
    if (g_jobs[i].pid <= 0) {
      return i;
    }
  }
  return -1;
}

static void job_watch(int slot) {
  g_job_watch[slot] =
      ctui_io_watch(g_jobs[slot].fd, CTUI_IO_READ, &g_status_w, on_job);
  g_status[0] = '\0';
}

/* a on the domain / network / pool uuid (named name) in a child, with its
 * argument (virt.h); snap names the snapshot for messages. 0, or -1 (said
 * in the status line) */
static int job_go(const char *uuid, const char *name, CTUI_WM_VMS_ACTION a,
                  const char *arg, const char *snap) {
  if (job_for(uuid)) {
    status(1, "%s is busy: wait for it", name);
    return -1;
  }
  int slot = job_slot();
  if (slot < 0 || ctui_wm_vms_job_start(&g_jobs[slot], g_v.uri, uuid, name,
                                        a, arg, snap) != 0) {
    status(1, "can't %s %s: no helper process", ctui_wm_vms_action_name(a),
           name);
    return -1;
  }
  job_watch(slot);
  return 0;
}

static int act_arg(CTUI_WM_VM *vm, CTUI_WM_VMS_ACTION a, const char *arg,
                   const char *snap) {
  return job_go(vm->uuid, vm->name, a, arg, snap);
}

static void act(CTUI_WM_VM *vm, CTUI_WM_VMS_ACTION a) {
  act_arg(vm, a, NULL, NULL);
}

static void view(CTUI_WM_VM *vm) {
  details_load(0);
  if (!g_viewer[0]) {
    status(1, "no viewer: install virt-viewer, or set \"vms\": {\"viewers\"} "
              "in the config");
    return;
  }
  if (ctui_wm_vms_spawn(g_viewer) != 0) {
    status(1, "can't start the viewer");
    return;
  }
  char prog[64];
  snprintf(prog, sizeof prog, "%.*s", (int)strcspn(g_viewer, " "), g_viewer);
  status(0, "%s: opened in %s", vm->name, prog);
}

static void dialog_open(int mode, const char *uuid, int focus) {
  g_dlg_mode = mode;
  snprintf(g_dlg_uuid, sizeof g_dlg_uuid, "%s", uuid);
  g_dlg.title = g_dlg_title;
  g_dlg.text = g_dlg_text[0] ? g_dlg_text : NULL;
  g_dlg.entry = mode == DLG_SNAP_TAKE ? &g_snap_entry : NULL;
  g_dlg.focus = focus;
  g_dlg.open = 1;
}

static void destroy_ask(CTUI_WM_VM *vm) {
  snprintf(g_dlg_title, sizeof g_dlg_title, "Force %s off?", vm->name);
  snprintf(g_dlg_text, sizeof g_dlg_text,
           "Like pulling its plug: what it hasn't saved is lost. \"Shut "
           "down\" asks it to stop by itself.");
  g_dlg.buttons[0] = "Force off";
  g_dlg.buttons[1] = "Cancel";
  g_dlg.button_count = 2;
  g_dlg.width = 0;
  dialog_open(DLG_DESTROY, vm->uuid, 1); /* Enter doesn't pull it */
}

static void menu_add(const char *label, int action) {
  g_dlg.buttons[g_dlg.button_count] = label;
  g_menu[g_dlg.button_count++] = action;
}

/* --- snapshots --- */

static CTUI_WM_VMS_SNAP *snap_selected(void) {
  return g_view == VIEW_SNAPS && g_snap_table.selected >= 0 &&
                 g_snap_table.selected < g_snap_count
             ? &g_snaps[g_snap_table.selected]
             : NULL;
}

static CTUI_WM_VMS_SNAP *snap_find(const char *name) {
  for (int i = 0; i < g_snap_count; i++) {
    if (!strcmp(g_snaps[i].name, name)) {
      return &g_snaps[i];
    }
  }
  return NULL;
}

/* the domain the snapshots view is about, or NULL */
static CTUI_WM_VM *snap_vm(void) {
  int i = ctui_wm_vms_find(&g_v, g_snap_uuid);
  return i >= 0 ? &g_v.vms[i] : NULL;
}

static void snaps_close(void) {
  g_view = VIEW_VMS;
  table_bind();
  free(g_snaps);
  g_snaps = NULL;
  g_snap_count = 0;
  g_snap_table.count = 0;
  g_snap_sel[0] = '\0';
}

/* (re)reads the view's snapshots, keeping the selected one (fresh: the
 * current one) */
static void snaps_load(void) {
  int i = ctui_wm_vms_find(&g_v, g_snap_uuid);
  if (i < 0) {
    snaps_close();
    status(1, "its machine is gone");
    return;
  }
  CTUI_WM_VMS_SNAP *s = NULL;
  int n = ctui_wm_vms_snapshots(&g_v, i, &s);
  if (n < 0) {
    status(1, "%s", g_v.error);
    n = 0;
  }
  free(g_snaps);
  g_snaps = s;
  g_snap_count = n;
  g_snap_table.count = n;
  int at = -1;
  for (int k = 0; k < n && at < 0; k++) {
    at = (g_snap_sel[0] ? !strcmp(s[k].name, g_snap_sel) : s[k].current)
             ? k
             : -1;
  }
  ctui_table_select(&g_snap_table, at >= 0 ? at : g_snap_table.selected);
  CTUI_WM_VMS_SNAP *sel = snap_selected();
  snprintf(g_snap_sel, sizeof g_snap_sel, "%s", sel ? sel->name : "");
}

static void snaps_open(CTUI_WM_VM *vm) {
  snprintf(g_snap_uuid, sizeof g_snap_uuid, "%s", vm->uuid);
  g_view = VIEW_SNAPS;
  table_bind();
  g_snap_sel[0] = '\0';
  g_snap_table.selected = 0;
  g_snap_table.scroll = 0;
  snaps_load();
}

static void snap_take_ask(CTUI_WM_VM *vm) {
  if (job_for(vm->uuid)) {
    status(1, "%s is busy: wait for it", vm->name);
    return;
  }
  char name[64];
  time_t t = time(NULL);
  struct tm tm;
  strftime(name, sizeof name, "%Y-%m-%d_%H-%M-%S", localtime_r(&t, &tm));
  ctui_entry_set(&g_snap_entry, name);
  snprintf(g_dlg_title, sizeof g_dlg_title, "Snapshot of %s", vm->name);
  snprintf(g_dlg_text, sizeof g_dlg_text, "%s",
           active(vm) ? "Its disks and memory as they are now: it pauses "
                        "while its memory is written."
                      : "Its disks as they are now.");
  g_dlg.buttons[0] = "Take";
  g_dlg.buttons[1] = "Cancel";
  g_dlg.button_count = 2;
  g_dlg.width = 56;
  dialog_open(DLG_SNAP_TAKE, vm->uuid, 0);
}

static void snap_take(CTUI_WM_VM *vm) {
  if (!g_snap_name[0] || strchr(g_snap_name, '/')) {
    status(1, "a snapshot needs a name, without \"/\"");
    return;
  }
  char xml[1024];
  if (ctui_wm_vms_snap_xml(g_snap_name, NULL, xml, sizeof xml) != 0) {
    status(1, "that name is too long");
    return;
  }
  act_arg(vm, CTUI_WM_VMS_SNAP_TAKE, xml, g_snap_name);
}

static void snap_revert_ask(CTUI_WM_VM *vm, const CTUI_WM_VMS_SNAP *sn) {
  int live = strcmp(sn->memory, "no") && sn->memory[0] &&
             strcmp(sn->state, "shutoff");
  snprintf(g_dlg_title, sizeof g_dlg_title, "Revert %s to %s?", vm->name,
           sn->name);
  snprintf(g_dlg_text, sizeof g_dlg_text,
           "What it is now is lost: its disks%s as they are. It comes back "
           "%s. Take a snapshot first to keep the present.",
           active(vm) ? " and memory" : "",
           live ? "running, as it was then" : "shut off");
  g_dlg.buttons[0] = "Revert";
  g_dlg.buttons[1] = "Cancel";
  g_dlg.button_count = 2;
  g_dlg.width = 0;
  snprintf(g_dlg_snap, sizeof g_dlg_snap, "%s", sn->name);
  dialog_open(DLG_SNAP_REVERT, vm->uuid, 1);
}

static void snap_delete_ask(CTUI_WM_VM *vm, const CTUI_WM_VMS_SNAP *sn) {
  snprintf(g_dlg_title, sizeof g_dlg_title, "Delete snapshot %s?", sn->name);
  if (sn->children == 1) {
    snprintf(g_dlg_text, sizeof g_dlg_text,
             "%s stays as it is. The snapshot taken after it stays (based "
             "on what came before it then), unless you delete it too.",
             vm->name);
  } else if (sn->children) {
    snprintf(g_dlg_text, sizeof g_dlg_text,
             "%s stays as it is. The %d snapshots taken after it stay (based "
             "on what came before it then), unless you delete them too.",
             vm->name, sn->children);
  } else {
    snprintf(g_dlg_text, sizeof g_dlg_text,
             "%s stays as it is; only the way back to it goes.", vm->name);
  }
  g_dlg.button_count = 0;
  menu_add("Delete", CTUI_WM_VMS_SNAP_DELETE);
  if (sn->children) {
    menu_add("With what came after", ACT_DELETE_TREE);
  }
  menu_add("Cancel", ACT_CANCEL);
  g_dlg.width = 0;
  snprintf(g_dlg_snap, sizeof g_dlg_snap, "%s", sn->name);
  dialog_open(DLG_SNAP_DELETE, vm->uuid, g_dlg.button_count - 1);
}

static void snap_menu_open(CTUI_WM_VM *vm) {
  CTUI_WM_VMS_SNAP *sn = snap_selected();
  snprintf(g_dlg_title, sizeof g_dlg_title, "%s \xc2\xb7 %s", vm->name,
           sn ? sn->name : "snapshots");
  g_dlg_text[0] = '\0';
  g_dlg.button_count = 0;
  if (sn) {
    menu_add("Revert to it", CTUI_WM_VMS_SNAP_REVERT);
    menu_add("Delete", CTUI_WM_VMS_SNAP_DELETE);
  }
  menu_add("Take a snapshot", ACT_SNAP_TAKE);
  menu_add("Back", ACT_BACK);
  menu_add("Cancel", ACT_CANCEL);
  g_dlg.width = 64;
  snprintf(g_dlg_snap, sizeof g_dlg_snap, "%s", sn ? sn->name : "");
  dialog_open(DLG_SNAP_MENU, vm->uuid, 0);
}

/* --- networks and storage pools --- */

static CTUI_WM_VMS_NET *net_selected(void) {
  return g_page == PAGE_NETS && g_net_table.selected >= 0 &&
                 g_net_table.selected < g_v.net_count
             ? &g_v.nets[g_net_table.selected]
             : NULL;
}

static CTUI_WM_VMS_POOL *pool_selected(void) {
  return g_page == PAGE_POOLS && g_pool_table.selected >= 0 &&
                 g_pool_table.selected < g_v.pool_count
             ? &g_v.pools[g_pool_table.selected]
             : NULL;
}

/* the running machines with an interface on the selected network */
static void net_users(void) {
  g_net_users[0] = '\0';
  g_net_user_count = 0;
  const CTUI_WM_VMS_NET *n = net_selected();
  for (int i = 0; n && i < g_v.count; i++) {
    CTUI_WM_VMS_DETAILS d;
    if (!active(&g_v.vms[i]) || ctui_wm_vms_details(&g_v, i, &d) != 0) {
      continue;
    }
    for (int k = 0; k < d.nic_count && k < CTUI_WM_VMS_NICS; k++) {
      if (!strcmp(d.nics[k].source, n->info.name)) {
        size_t l = strlen(g_net_users);
        snprintf(g_net_users + l, sizeof g_net_users - l, "%s%s",
                 l ? ", " : "", g_v.vms[i].name);
        g_net_user_count++;
        break;
      }
    }
  }
}

static void nets_sync(void) {
  g_net_table.count = g_v.net_count;
  int at = g_net_sel[0] ? ctui_wm_vms_net_find(&g_v, g_net_sel) : -1;
  ctui_table_select(&g_net_table, at >= 0 ? at : g_net_table.selected);
  CTUI_WM_VMS_NET *n = net_selected();
  snprintf(g_net_sel, sizeof g_net_sel, "%s", n ? n->uuid : "");
  net_users();
}

static void pools_sync(void) {
  g_pool_table.count = g_v.pool_count;
  int at = g_pool_sel[0] ? ctui_wm_vms_pool_find(&g_v, g_pool_sel) : -1;
  ctui_table_select(&g_pool_table, at >= 0 ? at : g_pool_table.selected);
  CTUI_WM_VMS_POOL *p = pool_selected();
  snprintf(g_pool_sel, sizeof g_pool_sel, "%s", p ? p->uuid : "");
}

static void page_set(int page) {
  g_page = (page + PAGES) % PAGES;
  g_oview = OVIEW_LIST;
  g_status[0] = '\0';
  table_bind();
  refresh();
}

/* the page's object: its uuid and name, 0; -1 if none is selected */
static int obj_selected(const char **uuid, const char **name, int *active_,
                        int *autostart) {
  CTUI_WM_VMS_NET *n = net_selected();
  CTUI_WM_VMS_POOL *p = pool_selected();
  if (n) {
    *uuid = n->uuid;
    *name = n->info.name;
    *active_ = n->active;
    *autostart = n->autostart;
    return 0;
  }
  if (p) {
    *uuid = p->uuid;
    *name = p->name;
    *active_ = p->active;
    *autostart = p->autostart;
    return 0;
  }
  return -1;
}

/* start, stop, autostart, refresh on the page's object (a network's action,
 * shifted to the pool's on the storage page) */
static void obj_act(CTUI_WM_VMS_ACTION net_action) {
  const char *uuid, *name;
  int on, autostart;
  if (obj_selected(&uuid, &name, &on, &autostart) != 0) {
    return;
  }
  CTUI_WM_VMS_ACTION a =
      g_page == PAGE_POOLS
          ? (CTUI_WM_VMS_ACTION)(net_action - CTUI_WM_VMS_NET_START +
                                 CTUI_WM_VMS_POOL_START)
          : net_action;
  job_go(uuid, name, a, NULL, NULL);
}

static void obj_stop_ask(void) {
  const char *uuid, *name;
  int on, autostart;
  if (obj_selected(&uuid, &name, &on, &autostart) != 0) {
    return;
  }
  if (!on) {
    status(1, "%s isn't running", name);
    return;
  }
  if (g_page == PAGE_NETS) {
    snprintf(g_dlg_title, sizeof g_dlg_title, "Stop network %s?", name);
    if (g_net_user_count) {
      snprintf(g_dlg_text, sizeof g_dlg_text,
               "%s %s on it and lose%s the network (their interfaces stay "
               "cut off until they restart).",
               g_net_users, g_net_user_count == 1 ? "runs" : "run",
               g_net_user_count == 1 ? "s" : "");
    } else {
      snprintf(g_dlg_text, sizeof g_dlg_text,
               "No running machine uses it. Machines on it can't start "
               "until it runs again.");
    }
  } else {
    snprintf(g_dlg_title, sizeof g_dlg_title, "Stop pool %s?", name);
    snprintf(g_dlg_text, sizeof g_dlg_text,
             "Its volumes can't be listed or made while it's stopped; "
             "machines using its files keep running.");
  }
  g_dlg.buttons[0] = "Stop";
  g_dlg.buttons[1] = "Cancel";
  g_dlg.button_count = 2;
  g_dlg.width = 0;
  dialog_open(DLG_OBJ_STOP, uuid, 1);
}

static void obj_menu_open(void) {
  const char *uuid, *name;
  int on, autostart;
  if (obj_selected(&uuid, &name, &on, &autostart) != 0) {
    return;
  }
  snprintf(g_dlg_title, sizeof g_dlg_title, "%s %s \xc2\xb7 %s",
           g_page == PAGE_NETS ? "network" : "pool", name,
           on ? "active" : "inactive");
  g_dlg_text[0] = '\0';
  g_dlg.button_count = 0;
  menu_add(on ? "Stop" : "Start",
           on ? CTUI_WM_VMS_NET_STOP : CTUI_WM_VMS_NET_START);
  menu_add(autostart ? "Autostart off" : "Autostart on",
           autostart ? CTUI_WM_VMS_NET_AUTOSTART_OFF
                     : CTUI_WM_VMS_NET_AUTOSTART_ON);
  if (g_page == PAGE_POOLS && on) {
    menu_add("Volumes", ACT_VOLS);
  }
  menu_add("Edit XML", ACT_EDIT);
  menu_add("Delete", ACT_OBJ_DELETE);
  menu_add("Cancel", ACT_CANCEL);
  g_dlg.width = 56;
  dialog_open(DLG_OBJ_MENU, uuid, 0);
}

static void obj_dialog_done(int pick) {
  if (pick < 0) {
    return;
  }
  if (g_dlg_mode == DLG_OBJ_STOP) {
    if (pick == 0) {
      obj_act(CTUI_WM_VMS_NET_STOP);
    }
    return;
  }
  if (g_dlg_mode == DLG_OBJ_DELETE) {
    const char *uuid, *name;
    int on, autostart;
    if (pick == 0 && obj_selected(&uuid, &name, &on, &autostart) == 0) {
      job_go(uuid, name,
             g_page == PAGE_NETS ? CTUI_WM_VMS_NET_UNDEFINE
                                 : CTUI_WM_VMS_POOL_UNDEFINE,
             NULL, NULL);
    }
    return;
  }
  if (g_dlg_mode == DLG_VOL_DELETE) {
    const CTUI_WM_VMS_POOL *p = vol_pool();
    if (pick == 0 && p) {
      job_go(p->uuid, p->name, CTUI_WM_VMS_VOL_DELETE, g_dlg_snap, g_dlg_snap);
    }
    return;
  }
  int a = g_menu[pick];
  if (a == ACT_VOLS) {
    vols_open();
  } else if (a == ACT_EDIT) {
    obj_edit();
  } else if (a == ACT_OBJ_DELETE) {
    obj_delete_ask();
  } else if (a == CTUI_WM_VMS_NET_STOP) {
    obj_stop_ask();
  } else if (a == CTUI_WM_VMS_POOL_REFRESH) {
    const char *uuid, *name;
    int on, autostart;
    if (obj_selected(&uuid, &name, &on, &autostart) == 0) {
      job_go(uuid, name, CTUI_WM_VMS_POOL_REFRESH, NULL, NULL);
    }
  } else if (a != ACT_CANCEL) {
    obj_act((CTUI_WM_VMS_ACTION)a);
  }
}

/* --- new networks, pools, volumes; a pool's volumes; deletes --- */

static void edit_begin(int kind, const char *uuid, const char *name,
                       char *xml);

static CTUI_WM_VMS_POOL *vol_pool(void) {
  int i = ctui_wm_vms_pool_find(&g_v, g_vol_pool);
  return i >= 0 ? &g_v.pools[i] : NULL;
}

static CTUI_WM_VMS_VOL *vol_selected(void) {
  return g_page == PAGE_POOLS && g_oview == OVIEW_VOLS &&
                 g_vol_table.selected >= 0 && g_vol_table.selected < g_vol_count
             ? &g_vols[g_vol_table.selected]
             : NULL;
}

/* the pool's volumes read again, the selection kept by name */
static void vols_load(void) {
  free(g_vols);
  g_vols = NULL;
  g_vol_count = 0;
  int i = ctui_wm_vms_pool_find(&g_v, g_vol_pool);
  if (i >= 0 && g_v.pools[i].active) {
    int n = ctui_wm_vms_volumes(&g_v, i, &g_vols);
    g_vol_count = n > 0 ? n : 0;
    if (n < 0) {
      status(1, "%s", g_v.error);
    }
  }
  g_vol_table.count = g_vol_count;
  int at = -1;
  for (int k = 0; k < g_vol_count; k++) {
    at = !strcmp(g_vols[k].name, g_vol_sel) ? k : at;
  }
  ctui_table_select(&g_vol_table, at >= 0 ? at : g_vol_table.selected);
  CTUI_WM_VMS_VOL *v = vol_selected();
  snprintf(g_vol_sel, sizeof g_vol_sel, "%s", v ? v->name : "");
}

static void vols_open(void) {
  CTUI_WM_VMS_POOL *p = pool_selected();
  if (!p) {
    return;
  }
  if (!p->active) {
    status(1, "%s isn't running: s starts it", p->name);
    return;
  }
  snprintf(g_vol_pool, sizeof g_vol_pool, "%s", p->uuid);
  g_vol_sel[0] = '\0';
  g_vol_table.selected = 0;
  g_vol_table.scroll = 0;
  g_oview = OVIEW_VOLS;
  table_bind();
  vols_load();
}

static void vols_close(void) {
  g_oview = OVIEW_LIST;
  table_bind();
}

/* a subnet no network here has yet: 192.168.100.0/24 and on */
static void free_subnet(char *out, size_t cap) {
  for (int k = 100; k < 250; k++) {
    char prefix[24];
    snprintf(prefix, sizeof prefix, "192.168.%d.", k);
    int taken = 0;
    for (int i = 0; i < g_v.net_count && !taken; i++) {
      taken = !strncmp(g_v.nets[i].info.ip, prefix, strlen(prefix));
    }
    if (!taken) {
      snprintf(out, cap, "192.168.%d.0/24", k);
      return;
    }
  }
  snprintf(out, cap, "10.77.0.0/24");
}

/* the form for a new network (OFORM_NET), pool or volume, in the list's
 * place */
static void oform_open(int kind) {
  g_oform_kind = kind;
  g_oform_back = g_oview;
  g_oform_err[0] = '\0';
  memset(g_of_rows, 0, sizeof g_of_rows);
  ctui_entry_set(&g_of_name_e, kind == OFORM_VOL ? "disk.qcow2" : "");
  g_of_rows[OF_NAME] = (CTUI_FORM_ROW){.kind = CTUI_FORM_ENTRY,
                                       .label = "Name",
                                       .entry = &g_of_name_e};
  for (int r = OF_TEXT; r <= OF_GAP; r++) {
    g_of_rows[r] = (CTUI_FORM_ROW){.kind = CTUI_FORM_HEADING, .label = ""};
  }
  char text[1024] = "";
  if (kind == OFORM_NET) {
    free_subnet(text, sizeof text);
    g_of_rows[OF_TEXT] = (CTUI_FORM_ROW){.kind = CTUI_FORM_ENTRY,
                                         .label = "Subnet",
                                         .entry = &g_of_text_e};
    g_of_rows[OF_CHOICE] = (CTUI_FORM_ROW){.kind = CTUI_FORM_CHOICE,
                                           .label = "Mode",
                                           .options = g_net_modes,
                                           .option_count = 2};
  } else if (kind == OFORM_POOL) {
    const char *home = getenv("HOME");
    snprintf(text, sizeof text, "%s",
             strstr(g_v.uri, "session") && home ? home
                                                : "/var/lib/libvirt/images/");
    if (strstr(g_v.uri, "session") && home) {
      snprintf(text, sizeof text, "%s/VMs", home);
    }
    g_of_rows[OF_TEXT] = (CTUI_FORM_ROW){.kind = CTUI_FORM_ENTRY,
                                         .label = "Folder",
                                         .hint = "made if it isn't there",
                                         .entry = &g_of_text_e};
  } else {
    const CTUI_WM_VMS_POOL *p = vol_pool();
    int max = p && p->available ? (int)(p->available >> 30) : 64;
    max = max < 1 ? 1 : max > 16384 ? 16384 : max;
    g_of_rows[OF_CHOICE] = (CTUI_FORM_ROW){.kind = CTUI_FORM_CHOICE,
                                           .label = "Format",
                                           .options = g_vol_formats,
                                           .option_count = 2};
    g_of_rows[OF_SIZE] = (CTUI_FORM_ROW){.kind = CTUI_FORM_SLIDER,
                                         .label = "Size",
                                         .hint = "GiB",
                                         .value = max < 20 ? max : 20,
                                         .min = 1,
                                         .max = max};
  }
  ctui_entry_set(&g_of_text_e, text);
  g_of_rows[OF_CREATE] =
      (CTUI_FORM_ROW){.kind = CTUI_FORM_BUTTON, .label = "Create"};
  g_of_rows[OF_CANCEL] =
      (CTUI_FORM_ROW){.kind = CTUI_FORM_BUTTON, .label = "Cancel"};
  g_oview = OVIEW_FORM;
  table_bind();
  ctui_form_focus(&g_oform, OF_NAME);
}

static void oform_close(void) {
  g_oview = g_oform_back;
  table_bind();
  if (g_oview == OVIEW_VOLS) {
    vols_load();
  }
}

static void oform_create(void) {
  char xml[8192], err[200] = "";
  const char *name = g_of_name;
  int rc = -1;
  if (g_oform_kind == OFORM_NET) {
    rc = ctui_wm_vms_net_new_xml(name, g_of_text,
                                 g_of_rows[OF_CHOICE].value == 0, xml,
                                 sizeof xml, err, sizeof err);
    for (int i = 0; rc == 0 && i < g_v.net_count; i++) {
      if (!strcmp(g_v.nets[i].info.name, name)) {
        snprintf(err, sizeof err, "there's a network called %s", name);
        rc = -1;
      }
    }
    rc = rc == 0 ? job_go("", name, CTUI_WM_VMS_NET_CREATE, xml, NULL) : -1;
  } else if (g_oform_kind == OFORM_POOL) {
    char dir[1100];
    const char *home = getenv("HOME");
    if (g_of_text[0] == '~' && home) {
      snprintf(dir, sizeof dir, "%s%s", home, g_of_text + 1);
    } else {
      snprintf(dir, sizeof dir, "%s", g_of_text);
    }
    size_t dl = strlen(dir);
    while (dl > 1 && dir[dl - 1] == '/') {
      dir[--dl] = '\0';
    }
    rc = ctui_wm_vms_pool_new_xml(name, dir, xml, sizeof xml, err,
                                  sizeof err);
    for (int i = 0; rc == 0 && i < g_v.pool_count; i++) {
      if (!strcmp(g_v.pools[i].name, name)) {
        snprintf(err, sizeof err, "there's a pool called %s", name);
        rc = -1;
      }
    }
    rc = rc == 0 ? job_go("", name, CTUI_WM_VMS_POOL_CREATE, xml, NULL) : -1;
  } else {
    const CTUI_WM_VMS_POOL *p = vol_pool();
    rc = p ? ctui_wm_vms_vol_new_xml(
                 name, (unsigned long long)g_of_rows[OF_SIZE].value << 30,
                 g_vol_formats[g_of_rows[OF_CHOICE].value], xml, sizeof xml,
                 err, sizeof err)
           : -1;
    for (int i = 0; rc == 0 && i < g_vol_count; i++) {
      if (!strcmp(g_vols[i].name, name)) {
        snprintf(err, sizeof err, "there's a volume called %s", name);
        rc = -1;
      }
    }
    if (rc == 0) {
      snprintf(g_vol_sel, sizeof g_vol_sel, "%s", name);
      rc = job_go(p->uuid, p->name, CTUI_WM_VMS_VOL_CREATE, xml, name);
    }
  }
  if (rc != 0) {
    if (err[0]) {
      snprintf(g_oform_err, sizeof g_oform_err, "%s", err);
      status(1, "can't create it: %s", err);
    }
    return;
  }
  oform_close();
  status(0, "creating %s\xe2\x80\xa6", name);
}

/* what a key or a click did to the form */
static void oform_did(int what) {
  int row = g_oform.focus;
  if (what == CTUI_FORM_CHANGED) {
    g_oform_err[0] = '\0';
  } else if (what == CTUI_FORM_PRESSED) {
    if (row == OF_CREATE) {
      oform_create();
    } else if (row == OF_CANCEL) {
      oform_close();
    } else {
      ctui_form_focus(&g_oform, row + 1); /* Enter in an entry: the next */
    }
  }
}

static int oform_key(const CTUI_KEYPRESS_EVENT_DATA *kp) {
  if (kp->type == CTUI_KEY_ESC) {
    oform_close();
    return 1;
  }
  oform_did(ctui_form_key(&g_oform, kp));
  return 1;
}

/* the page's network or pool: its XML in $EDITOR */
static void obj_edit(void) {
  const char *uuid, *name;
  int on, autostart;
  if (obj_selected(&uuid, &name, &on, &autostart) != 0) {
    return;
  }
  if (job_for(uuid)) {
    status(1, "%s is busy: wait for it", name);
    return;
  }
  int net = g_page == PAGE_NETS;
  int i = net ? ctui_wm_vms_net_find(&g_v, uuid)
              : ctui_wm_vms_pool_find(&g_v, uuid);
  char *xml = i < 0 ? NULL
              : net ? ctui_wm_vms_net_xml(&g_v, i)
                    : ctui_wm_vms_pool_xml(&g_v, i);
  if (!xml) {
    status(1, "%s", g_v.error);
    return;
  }
  edit_begin(net ? EDIT_NET : EDIT_POOL, uuid, name, xml);
}

static void obj_delete_ask(void) {
  const char *uuid, *name;
  int on, autostart;
  if (obj_selected(&uuid, &name, &on, &autostart) != 0) {
    return;
  }
  if (g_page == PAGE_NETS) {
    snprintf(g_dlg_title, sizeof g_dlg_title, "Delete network %s?", name);
    if (g_net_user_count) {
      snprintf(g_dlg_text, sizeof g_dlg_text,
               "%s %s on it and lose%s it; machines set up for it won't "
               "start until they get another network.",
               g_net_users, g_net_user_count == 1 ? "runs" : "run",
               g_net_user_count == 1 ? "s" : "");
    } else {
      snprintf(g_dlg_text, sizeof g_dlg_text,
               "It stops and is forgotten; machines set up for it won't "
               "start until they get another network.");
    }
  } else {
    const CTUI_WM_VMS_POOL *p = pool_selected();
    snprintf(g_dlg_title, sizeof g_dlg_title, "Delete pool %s?", name);
    snprintf(g_dlg_text, sizeof g_dlg_text,
             "It stops and is forgotten. Its files stay%s%s, volumes and "
             "all.",
             p && p->info.path[0] ? " in " : "",
             p && p->info.path[0] ? p->info.path : "");
  }
  g_dlg.buttons[0] = "Delete";
  g_dlg.buttons[1] = "Cancel";
  g_dlg.button_count = 2;
  g_dlg.width = 0;
  dialog_open(DLG_OBJ_DELETE, uuid, 1);
}

static void vol_delete_ask(void) {
  const CTUI_WM_VMS_VOL *v = vol_selected();
  const CTUI_WM_VMS_POOL *p = vol_pool();
  if (!v || !p) {
    return;
  }
  snprintf(g_dlg_title, sizeof g_dlg_title, "Delete volume %s?", v->name);
  snprintf(g_dlg_text, sizeof g_dlg_text,
           "Its data is gone for good: a machine using it loses that disk.");
  snprintf(g_dlg_snap, sizeof g_dlg_snap, "%s", v->name);
  g_dlg.buttons[0] = "Delete";
  g_dlg.buttons[1] = "Cancel";
  g_dlg.button_count = 2;
  g_dlg.width = 0;
  dialog_open(DLG_VOL_DELETE, p->uuid, 1);
}

/* the volumes view's keys */
static int vol_key(const CTUI_KEYPRESS_EVENT_DATA *kp) {
  uint32_t ch = kp->type == CTUI_KEY_CHAR ? kp->ch : 0;
  if (kp->type == CTUI_KEY_ESC || kp->type == CTUI_KEY_LEFT) {
    vols_close();
    return 1;
  }
  if (ch == 'n') {
    oform_open(OFORM_VOL);
    return 1;
  }
  if (ch == 'D' || kp->type == CTUI_KEY_DELETE) {
    vol_delete_ask();
    return 1;
  }
  if (ch == 'r') {
    vols_load();
    status(0, "read again");
    return 1;
  }
  int what = ctui_table_key(&g_vol_table, kp);
  if (what == CTUI_TABLE_MOVED) {
    CTUI_WM_VMS_VOL *v = vol_selected();
    snprintf(g_vol_sel, sizeof g_vol_sel, "%s", v ? v->name : "");
  }
  return what != CTUI_TABLE_NONE;
}

/* --- a new machine (install.h) --- */

typedef struct {
  char *path;
  time_t mtime;
} ISO;

static int iso_newer(const void *a, const void *b) {
  const ISO *x = a, *y = b;
  return x->mtime < y->mtime ? 1 : x->mtime > y->mtime ? -1 : 0;
}

/* the *.iso files in dir, into isos (up to cap) */
static void isos_in(const char *dir, ISO *isos, int *n, int cap) {
  DIR *d = opendir(dir);
  struct dirent *e;
  while (d && (e = readdir(d)) && *n < cap) {
    size_t l = strlen(e->d_name);
    if (l < 5 || strcasecmp(e->d_name + l - 4, ".iso")) {
      continue;
    }
    char path[PATH_MAX];
    struct stat st;
    snprintf(path, sizeof path, "%s/%s", dir, e->d_name);
    if (stat(path, &st) != 0 || !S_ISREG(st.st_mode)) {
      continue;
    }
    for (int i = 0; i < *n; i++) {
      if (!strcmp(isos[i].path, path)) {
        goto next; /* a pool on ~/Downloads */
      }
    }
    isos[*n].path = strdup(path);
    isos[*n].mtime = st.st_mtime;
    *n += isos[*n].path != NULL;
  next:;
  }
  if (d) {
    closedir(d);
  }
}

/* installers lying around: ~/Downloads, ~, the directory pools */
static void isos_scan(void) {
  for (int i = 0; i < g_iso_count; i++) {
    free(g_isos[i]);
  }
  g_iso_count = 0;
  ISO found[128];
  int n = 0;
  const char *home = getenv("HOME");
  char dir[PATH_MAX];
  if (home) {
    snprintf(dir, sizeof dir, "%s/Downloads", home);
    isos_in(dir, found, &n, 128);
    isos_in(home, found, &n, 128);
  }
  for (int i = 0; i < g_v.pool_count; i++) {
    const CTUI_WM_VMS_POOL *p = &g_v.pools[i];
    if (p->active && !strcmp(p->info.type, "dir") && p->info.path[0]) {
      isos_in(p->info.path, found, &n, 128);
    }
  }
  qsort(found, (size_t)n, sizeof *found, iso_newer);
  for (int i = 0; i < n; i++) {
    if (g_iso_count < ISOS) {
      g_isos[g_iso_count] = found[i].path;
      const char *slash = strrchr(found[i].path, '/');
      g_iso_labels[g_iso_count++] = slash ? slash + 1 : found[i].path;
    } else {
      free(found[i].path);
    }
  }
  g_iso_labels[g_iso_count] = "\xe2\x80\x94"; /* typed above */
}

/* "archlinux-2026.09.01-x86_64.iso" -> "archlinux" */
static void name_from_iso(const char *path, char *out, size_t cap) {
  const char *base = strrchr(path, '/');
  base = base ? base + 1 : path;
  size_t n = strcspn(base, "-_. ");
  snprintf(out, cap, "%.*s", (int)n, base);
}

/* the form into n; iso gets the installer with ~ expanded */
static void new_fill(CTUI_WM_VMS_NEW *n, char *iso, size_t cap) {
  const char *home = getenv("HOME");
  if (g_new_iso[0] == '~' && (g_new_iso[1] == '/' || !g_new_iso[1]) &&
      home) {
    snprintf(iso, cap, "%s%s", home, g_new_iso + 1);
  } else {
    snprintf(iso, cap, "%s", g_new_iso);
  }
  int net = g_new_rows[NEW_NET].value;
  *n = (CTUI_WM_VMS_NEW){
      .uri = g_v.uri,
      .name = g_new_name,
      .iso = iso,
      .os = g_new_os,
      .mem_mib = g_new_rows[NEW_MEM].value * 1024,
      .vcpus = g_new_rows[NEW_CPUS].value,
      .disk_gib = g_new_rows[NEW_DISK].value,
      .pool = g_pool_opt_count ? g_pool_opts[g_new_rows[NEW_POOL].value] : "",
      .uefi = g_new_rows[NEW_FIRMWARE].value == 0,
      .net = net == g_net_opt_user   ? CTUI_WM_VMS_NET_USER
             : net == g_net_opt_none ? CTUI_WM_VMS_NET_NONE
                                     : CTUI_WM_VMS_NET_NETWORK,
      .network = net < g_net_opt_user ? g_net_opts[net] : NULL,
  };
}

/* the command it would run, or what's missing: for the pane */
static void new_update(void) {
  CTUI_WM_VMS_NEW n;
  char iso[PATH_MAX];
  new_fill(&n, iso, sizeof iso);
  const char *why = ctui_wm_vms_new_check(&n);
  snprintf(g_new_err, sizeof g_new_err, "%s", why ? why : "");
  CTUI_WM_VMS_ARGV a;
  if (ctui_wm_vms_new_argv(&n, &a) != 0 ||
      ctui_wm_vms_argv_line(a.argv, g_new_cmd, sizeof g_new_cmd) != 0) {
    snprintf(g_new_cmd, sizeof g_new_cmd, "(too long)");
  }
  g_new_rows[NEW_POOL].disabled = n.disk_gib == 0 || !g_pool_opt_count;
}

static void new_close(void) {
  g_view = VIEW_VMS;
  table_bind();
}

static void new_open(void) {
  if (!g_v.conn) {
    return;
  }
  ctui_wm_vms_refresh_nets(&g_v);
  ctui_wm_vms_refresh_pools(&g_v);
  isos_scan();
  unsigned long long mem_kib = 8ull << 20;
  int cpus = 4;
  ctui_wm_vms_node(&g_v, &mem_kib, &cpus);
  int mem_gib = (int)(mem_kib >> 20);
  mem_gib = mem_gib < 1 ? 1 : mem_gib;

  /* the active pools, "default" first; the largest free space bounds the
   * disk slider */
  g_pool_opt_count = 0;
  unsigned long long most = 0;
  for (int i = 0; i < g_v.pool_count && g_pool_opt_count < 32; i++) {
    const CTUI_WM_VMS_POOL *p = &g_v.pools[i];
    if (!p->active) {
      continue;
    }
    most = p->available > most ? p->available : most;
    if (!strcmp(p->name, "default") && g_pool_opt_count) {
      g_pool_opts[g_pool_opt_count++] = g_pool_opts[0];
      g_pool_opts[0] = p->name;
    } else {
      g_pool_opts[g_pool_opt_count++] = p->name;
    }
  }
  int disk_max = most ? (int)(most >> 30) : 1024;
  disk_max = disk_max > 4096 ? 4096 : disk_max < 8 ? 8 : disk_max;

  /* the networks, "default" first, then user networking and none */
  g_net_opt_count = 0;
  for (int i = 0; i < g_v.net_count && g_net_opt_count < 32; i++) {
    const char *name = g_v.nets[i].info.name;
    if (!strcmp(name, "default") && g_net_opt_count) {
      g_net_opts[g_net_opt_count++] = g_net_opts[0];
      g_net_opts[0] = name;
    } else {
      g_net_opts[g_net_opt_count++] = name;
    }
  }
  g_net_opt_user = g_net_opt_count;
  g_net_opts[g_net_opt_count++] = "user networking";
  g_net_opt_none = g_net_opt_count;
  g_net_opts[g_net_opt_count++] = "none";

  CTUI_FORM_ROW *r = g_new_rows;
  memset(g_new_rows, 0, sizeof g_new_rows);
  r[NEW_NAME] = (CTUI_FORM_ROW){.kind = CTUI_FORM_ENTRY, .label = "Name",
                                .entry = &g_new_name_e};
  r[NEW_ISO] = (CTUI_FORM_ROW){.kind = CTUI_FORM_ENTRY, .label = "Installer",
                               .entry = &g_new_iso_e};
  r[NEW_FOUND] = (CTUI_FORM_ROW){.kind = CTUI_FORM_CHOICE,
                                 .label = "  found",
                                 .options = g_iso_labels,
                                 .option_count = g_iso_count + 1,
                                 .value = g_iso_count,
                                 .disabled = !g_iso_count,
                                 .hint = g_iso_count ? NULL
                                                     : "no ISO in ~/Downloads, "
                                                       "~ or a pool"};
  r[NEW_OS] = (CTUI_FORM_ROW){.kind = CTUI_FORM_ENTRY, .label = "OS",
                              .entry = &g_new_os_e};
  r[NEW_GAP1] = (CTUI_FORM_ROW){.kind = CTUI_FORM_HEADING, .label = ""};
  r[NEW_MEM] = (CTUI_FORM_ROW){.kind = CTUI_FORM_SLIDER,
                               .label = "Memory",
                               .min = 1,
                               .max = mem_gib,
                               .value = mem_gib >= 8 ? 4 : (mem_gib + 1) / 2,
                               .hint = "GiB"};
  r[NEW_CPUS] = (CTUI_FORM_ROW){.kind = CTUI_FORM_SLIDER,
                                .label = "vCPUs",
                                .min = 1,
                                .max = cpus,
                                .value = cpus >= 4 ? 2 : 1};
  r[NEW_DISK] = (CTUI_FORM_ROW){.kind = CTUI_FORM_SLIDER,
                                .label = "Disk",
                                .min = 0,
                                .max = disk_max,
                                .step = 8,
                                .value = disk_max >= 32 ? 32 : disk_max,
                                .hint = "GiB (0: none)"};
  r[NEW_POOL] = (CTUI_FORM_ROW){.kind = CTUI_FORM_CHOICE,
                                .label = "  in pool",
                                .options = g_pool_opts,
                                .option_count = g_pool_opt_count,
                                .hint = g_pool_opt_count ? NULL
                                                         : "none active"};
  r[NEW_FIRMWARE] = (CTUI_FORM_ROW){.kind = CTUI_FORM_CHOICE,
                                    .label = "Firmware",
                                    .options = g_firmwares,
                                    .option_count = 2};
  r[NEW_NET] = (CTUI_FORM_ROW){.kind = CTUI_FORM_CHOICE,
                               .label = "Network",
                               .options = g_net_opts,
                               .option_count = g_net_opt_count,
                               .value = g_net_opt_user > 0 ? 0
                                                           : g_net_opt_user};
  r[NEW_GAP2] = (CTUI_FORM_ROW){.kind = CTUI_FORM_HEADING, .label = ""};
  r[NEW_CREATE] = (CTUI_FORM_ROW){.kind = CTUI_FORM_BUTTON,
                                  .label = "Create"};
  r[NEW_CANCEL] = (CTUI_FORM_ROW){.kind = CTUI_FORM_BUTTON,
                                  .label = "Cancel"};
  g_form.scroll = 0;
  ctui_form_focus(&g_form, 0);
  g_view = VIEW_NEW;
  table_bind();
  new_update();
}

static void new_create(void) {
  CTUI_WM_VMS_NEW n;
  char iso[PATH_MAX];
  new_fill(&n, iso, sizeof iso);
  const char *why = ctui_wm_vms_new_check(&n);
  struct stat st;
  if (!why && strstr(iso, "://") == NULL &&
      (stat(iso, &st) != 0 || !S_ISREG(st.st_mode))) {
    why = "no such installer file";
  }
  for (int i = 0; !why && i < g_v.count; i++) {
    why = strcmp(g_v.vms[i].name, n.name) ? NULL : "that name is taken";
  }
  CTUI_WM_VMS_ARGV a;
  if (!why && ctui_wm_vms_new_argv(&n, &a) != 0) {
    why = "its command came out too long";
  }
  int slot = why ? -1 : job_slot();
  if (!why && (slot < 0 || ctui_wm_vms_job_run(&g_jobs[slot], a.argv, n.name,
                                               CTUI_WM_VMS_INSTALL) != 0)) {
    why = "no helper process";
  }
  if (why) {
    status(1, "can't create %s: %s", n.name[0] ? n.name : "it", why);
    return;
  }
  job_watch(slot);
  new_close();
  status(0, "creating %s: virt-install runs\xe2\x80\xa6", n.name);
}

/* virt-install is done: the machine runs its installer, shown */
static void new_done(const CTUI_WM_VMS_JOB *j) {
  refresh();
  if (j->err[0]) {
    status(1, "can't create %s: %s", j->name, j->err);
    return;
  }
  for (int i = 0; i < g_v.count; i++) {
    if (!strcmp(g_v.vms[i].name, j->name)) {
      if (g_page == PAGE_VMS && g_view == VIEW_VMS) {
        ctui_table_select(&g_table, i);
        select_moved();
      }
      view(&g_v.vms[i]);
      break;
    }
  }
  status(0, "%s created: its installer runs, in its viewer", j->name);
}

/* what a key or a click did to the form (the focused row's) */
static void new_form_did(int what) {
  int row = g_form.focus;
  CTUI_FORM_ROW *found = &g_new_rows[NEW_FOUND];
  if (what == CTUI_FORM_CHANGED && row == NEW_FOUND &&
      found->value < g_iso_count) {
    const char *path = g_isos[found->value], *home = getenv("HOME");
    size_t hl = home ? strlen(home) : 0;
    char shown[PATH_MAX];
    if (hl > 1 && !strncmp(path, home, hl) && path[hl] == '/') {
      snprintf(shown, sizeof shown, "~%s", path + hl); /* new_fill expands */
      path = shown;
    }
    ctui_entry_set(&g_new_iso_e, path);
    if (!g_new_name[0]) {
      char name[64];
      name_from_iso(g_isos[found->value], name, sizeof name);
      ctui_entry_set(&g_new_name_e, name);
    }
  } else if (what == CTUI_FORM_CHANGED && row == NEW_ISO) {
    found->value = g_iso_count; /* typed: none of the found */
  } else if (what == CTUI_FORM_PRESSED) {
    if (row == NEW_CREATE) {
      new_create();
      return;
    }
    if (row == NEW_CANCEL) {
      new_close();
      return;
    }
    ctui_form_focus(&g_form, row + 1); /* Enter in an entry: the next */
  }
  new_update();
}

static int new_key(const CTUI_KEYPRESS_EVENT_DATA *kp) {
  if (kp->type == CTUI_KEY_ESC) {
    new_close();
    return 1;
  }
  new_form_did(ctui_form_key(&g_form, kp));
  return 1;
}

/* --- the XML in $EDITOR (virsh edit) --- */

static void edit_clear(void) {
  if (g_edit.path[0]) {
    unlink(g_edit.path);
  }
  free(g_edit.orig);
  memset(&g_edit, 0, sizeof g_edit);
}

/* the edited file's text, malloc'd, or NULL */
static char *slurp(const char *path) {
  FILE *f = fopen(path, "r");
  if (!f) {
    return NULL;
  }
  char *buf = NULL;
  size_t len = 0, cap = 0;
  for (;;) {
    if (len + 4096 + 1 > cap) {
      cap = cap ? cap * 2 : 16384;
      char *b = realloc(buf, cap);
      if (!b) {
        free(buf);
        fclose(f);
        return NULL;
      }
      buf = b;
    }
    size_t n = fread(buf + len, 1, cap - len - 1, f);
    len += n;
    if (n == 0) {
      break;
    }
  }
  int bad = ferror(f);
  fclose(f);
  if (bad) {
    free(buf);
    return NULL;
  }
  buf[len] = '\0';
  return buf;
}

/* the editor on the file, then its text saved (in a child: edit_done) */
static void edit_run(void) {
  char *const argv[] = {"sh", "-c", "exec ${VISUAL:-${EDITOR:-vi}} \"$1\"",
                        "sh", g_edit.path, NULL};
  int rc = ctui_wm_appshell_run_here(NULL, argv);
  if (rc != 0) {
    status(1, "the editor %s (%d): %s's XML left as it was",
           rc < 0 ? "didn't start" : "gave up", rc, g_edit.name);
    edit_clear();
    return;
  }
  char *xml = slurp(g_edit.path);
  if (!xml) {
    status(1, "can't read %s back: %s", g_edit.path, strerror(errno));
    edit_clear();
    return;
  }
  if (!strcmp(xml, g_edit.orig)) {
    status(0, "%s: no changes", g_edit.name);
    free(xml);
    edit_clear();
    return;
  }
  int i = g_edit.kind == EDIT_DOMAIN ? ctui_wm_vms_find(&g_v, g_edit.uuid) : 0;
  rc = i < 0 ? -1
       : g_edit.kind == EDIT_DOMAIN
               ? act_arg(&g_v.vms[i], CTUI_WM_VMS_DEFINE, xml, NULL)
               : job_go(g_edit.uuid, g_edit.name,
                        g_edit.kind == EDIT_NET ? CTUI_WM_VMS_NET_DEFINE
                                                : CTUI_WM_VMS_POOL_DEFINE,
                        xml, NULL);
  if (rc != 0) {
    status(1, "can't save %s's XML now: your changes are in %s", g_edit.name,
           g_edit.path);
    g_edit.path[0] = '\0'; /* kept for them */
    edit_clear();
  }
  free(xml);
}

static void edit_start(CTUI_WM_VM *vm) {
  if (g_edit.path[0]) {
    status(1, "%s's XML is still being saved", g_edit.name);
    return;
  }
  if (!vm->persistent) {
    status(1, "%s is transient: it has no XML kept to edit", vm->name);
    return;
  }
  if (job_for(vm->uuid)) {
    status(1, "%s is busy: wait for it", vm->name);
    return;
  }
  char *xml = ctui_wm_vms_xml(&g_v, (int)(vm - g_v.vms));
  if (!xml) {
    status(1, "%s", g_v.error);
    return;
  }
  edit_begin(EDIT_DOMAIN, vm->uuid, vm->name, xml);
}

/* xml (malloc'd, taken over) into a file of ours, then the editor on it */
static void edit_begin(int kind, const char *uuid, const char *name,
                       char *xml) {
  if (g_edit.path[0]) {
    status(1, "%s's XML is still being saved", g_edit.name);
    free(xml);
    return;
  }
  const char *dir = getenv("XDG_RUNTIME_DIR");
  snprintf(g_edit.path, sizeof g_edit.path, "%s/ctui-vms-%s-XXXXXX.xml",
           dir && dir[0] ? dir : "/tmp", name);
  int fd = mkstemps(g_edit.path, 4); /* 0600: it can hold a password */
  size_t len = strlen(xml), off = 0;
  while (fd >= 0 && off < len) {
    ssize_t w = write(fd, xml + off, len - off);
    if (w < 0 && errno == EINTR) {
      continue;
    }
    if (w <= 0) {
      break;
    }
    off += (size_t)w;
  }
  if (fd < 0 || off < len || close(fd) != 0) {
    status(1, "can't write %s: %s", g_edit.path, strerror(errno));
    if (fd < 0) {
      g_edit.path[0] = '\0';
    }
    free(xml);
    edit_clear();
    return;
  }
  snprintf(g_edit.uuid, sizeof g_edit.uuid, "%s", uuid);
  snprintf(g_edit.name, sizeof g_edit.name, "%s", name);
  g_edit.orig = xml;
  g_edit.kind = kind;
  edit_run();
}

/* the saving child is done: saved, or the file back in the editor */
static void edit_done(const CTUI_WM_VMS_JOB *j) {
  if (!j->err[0]) {
    int i = ctui_wm_vms_find(&g_v, j->uuid);
    int n = ctui_wm_vms_net_find(&g_v, j->uuid);
    int p = ctui_wm_vms_pool_find(&g_v, j->uuid);
    int on = (i >= 0 && active(&g_v.vms[i])) || (n >= 0 && g_v.nets[n].active) ||
             (p >= 0 && g_v.pools[p].active);
    status(0, "%s: XML saved%s", j->name,
           on ? " (in effect from its next start)" : "");
    edit_clear();
    return;
  }
  snprintf(g_dlg_title, sizeof g_dlg_title, "%s's XML wasn't saved",
           j->name);
  snprintf(g_dlg_text, sizeof g_dlg_text, "%s", j->err);
  g_dlg.buttons[0] = "Edit again";
  g_dlg.buttons[1] = "Discard";
  g_dlg.button_count = 2;
  g_dlg.width = 64;
  dialog_open(DLG_EDIT_FAILED, j->uuid, 0);
}

/* a machine's menu: what fits its state, the rest under "More" (one row
 * of at most CTUI_DIALOG_MAX_BUTTONS) */
static void menu_open(CTUI_WM_VM *vm) {
  snprintf(g_dlg_title, sizeof g_dlg_title, "%s \xc2\xb7 %s", vm->name,
           ctui_wm_vms_state_name(vm->state));
  g_dlg_text[0] = '\0';
  g_dlg.button_count = 0;
  if (running(vm)) {
    menu_add("View", ACT_VIEW);
    menu_add("Shut down", CTUI_WM_VMS_SHUTDOWN);
    menu_add("Reboot", CTUI_WM_VMS_REBOOT);
    menu_add("Pause", CTUI_WM_VMS_SUSPEND);
    menu_add("Force off", CTUI_WM_VMS_DESTROY);
    menu_add("More\xe2\x80\xa6", ACT_MORE); /* no room for Cancel: Esc */
  } else {
    if (vm->state == VIR_DOMAIN_PAUSED) {
      menu_add("Resume", CTUI_WM_VMS_RESUME);
    } else if (!active(vm)) {
      menu_add("Start", CTUI_WM_VMS_START);
    }
    menu_add("View", ACT_VIEW);
    if (active(vm)) {
      menu_add("Force off", CTUI_WM_VMS_DESTROY);
    }
    menu_add("More\xe2\x80\xa6", ACT_MORE);
    menu_add("Cancel", ACT_CANCEL);
  }
  g_dlg.width = 72;
  dialog_open(DLG_MENU, vm->uuid, 0);
}

static void more_open(CTUI_WM_VM *vm) {
  g_dlg.button_count = 0;
  menu_add("Snapshots", ACT_SNAPS);
  menu_add("New machine", ACT_NEW);
  if (vm->persistent) {
    menu_add("Edit XML", ACT_EDIT);
    menu_add(vm->autostart ? "Autostart off" : "Autostart on",
             vm->autostart ? CTUI_WM_VMS_AUTOSTART_OFF
                           : CTUI_WM_VMS_AUTOSTART_ON);
  }
  menu_add("Cancel", ACT_CANCEL);
  g_dlg.width = 64;
  dialog_open(DLG_MORE, vm->uuid, 0);
}

static void dialog_done(int pick) {
  if (g_dlg_mode == DLG_OBJ_MENU || g_dlg_mode == DLG_OBJ_STOP ||
      g_dlg_mode == DLG_OBJ_DELETE || g_dlg_mode == DLG_VOL_DELETE) {
    obj_dialog_done(pick);
    return;
  }
  if (g_dlg_mode == DLG_EDIT_FAILED) {
    if (pick == 0) {
      edit_run();
    } else {
      status(0, "%s: changes dropped", g_edit.name);
      edit_clear();
    }
    return;
  }
  int i = ctui_wm_vms_find(&g_v, g_dlg_uuid);
  CTUI_WM_VM *vm = i >= 0 ? &g_v.vms[i] : NULL;
  if (!vm || pick < 0) {
    return;
  }
  int a = g_menu[pick];
  const CTUI_WM_VMS_SNAP *sn = snap_find(g_dlg_snap);
  switch (g_dlg_mode) {
  case DLG_DESTROY:
    if (pick == 0) {
      act(vm, CTUI_WM_VMS_DESTROY);
    }
    return;
  case DLG_SNAP_TAKE:
    if (pick == 0) {
      snap_take(vm);
    }
    return;
  case DLG_SNAP_REVERT:
    if (pick == 0) {
      act_arg(vm, CTUI_WM_VMS_SNAP_REVERT, g_dlg_snap, g_dlg_snap);
    }
    return;
  case DLG_SNAP_DELETE:
    if (a == CTUI_WM_VMS_SNAP_DELETE || a == ACT_DELETE_TREE) {
      act_arg(vm,
              a == ACT_DELETE_TREE ? CTUI_WM_VMS_SNAP_DELETE_TREE
                                   : CTUI_WM_VMS_SNAP_DELETE,
              g_dlg_snap, g_dlg_snap);
    }
    return;
  case DLG_SNAP_MENU:
    if (a == CTUI_WM_VMS_SNAP_REVERT && sn) {
      snap_revert_ask(vm, sn);
    } else if (a == CTUI_WM_VMS_SNAP_DELETE && sn) {
      snap_delete_ask(vm, sn);
    } else if (a == ACT_SNAP_TAKE) {
      snap_take_ask(vm);
    } else if (a == ACT_BACK) {
      snaps_close();
    }
    return;
  }
  if (a == ACT_VIEW) {
    view(vm);
  } else if (a == CTUI_WM_VMS_DESTROY) {
    destroy_ask(vm);
  } else if (a == ACT_MORE) {
    more_open(vm);
  } else if (a == ACT_SNAPS) {
    snaps_open(vm);
  } else if (a == ACT_NEW) {
    new_open();
  } else if (a == ACT_EDIT) {
    edit_start(vm);
  } else if (a != ACT_CANCEL) {
    act(vm, (CTUI_WM_VMS_ACTION)a);
  }
}

/* --- layout --- */

static void layout_panes(int cols) {
  if (cols >= 96) {
    g_table_w = cols * 55 / 100;
    g_table_w = g_table_w < 60 ? 60 : g_table_w;
    g_pv_x = g_table_w + 1;
    g_pv_w = cols - g_pv_x;
  } else {
    g_table_w = cols;
    g_pv_x = cols;
    g_pv_w = 0;
  }
}

static void header_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  layout_panes(comp->cols);
  self->x = 0;
  self->y = 0;
  self->w = comp->cols;
  self->h = 1;
}

static void table_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  self->x = 1;
  self->y = 1;
  self->w = g_table_w - 2;
  self->h = comp->rows - 2;
}

static void pv_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  self->x = g_pv_x + 1;
  self->y = 1;
  self->w = g_pv_w > 1 ? g_pv_w - 2 : 0;
  self->h = comp->rows - 2;
}

static void full_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  self->x = 0;
  self->y = 0;
  self->w = comp->cols;
  self->h = comp->rows;
}

static void status_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  self->x = 0;
  self->y = comp->rows - 1;
  self->w = comp->cols;
  self->h = 1;
}

/* --- rendering --- */

static unsigned char state_fg(const CTUI_WM_VM *vm) {
  switch (vm->state) {
  case VIR_DOMAIN_RUNNING:
  case VIR_DOMAIN_BLOCKED:
    return CTUI_COLOR_GREEN;
  case VIR_DOMAIN_PAUSED:
  case VIR_DOMAIN_SHUTDOWN:
  case VIR_DOMAIN_PMSUSPENDED:
    return CTUI_COLOR_YELLOW;
  case VIR_DOMAIN_CRASHED:
    return CTUI_COLOR_RED;
  default:
    return 0;
  }
}

static void header_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  const CTUI_STYLE *st = &g_sh.style;
  int x = 1;
  for (int p = 0; p < PAGES; p++) {
    char tab[32];
    snprintf(tab, sizeof tab, p == g_page ? "[%s]" : " %s ", g_page_names[p]);
    g_page_from[p] = self->x + x;
    ctui_widget_puts_cut(self, comp, 0, x, tab, self->w - x,
                         p == g_page ? st->title_fg : st->dim_fg, st->bg);
    x += ctui_utf8_width(tab);
    g_page_to[p] = self->x + x;
  }
  const CTUI_WM_VM *svm =
      g_page == PAGE_VMS && g_view == VIEW_SNAPS ? snap_vm() : NULL;
  char title[192] = "";
  if (svm) {
    snprintf(title, sizeof title, " \xe2\x80\xba Snapshots of %s",
             svm->name);
  } else if (g_page == PAGE_VMS && g_view == VIEW_NEW) {
    snprintf(title, sizeof title, " \xe2\x80\xba New machine");
  }
  if (title[0] && x < self->w) {
    ctui_widget_puts_cut(self, comp, 0, x, title, self->w - x, st->title_fg,
                         st->bg);
    x += ctui_utf8_width(title);
  }
  char right[160];
  if (!g_v.conn) {
    snprintf(right, sizeof right, "not connected");
  } else if (svm) {
    snprintf(right, sizeof right, "%d snapshot%s \xc2\xb7 Esc: back",
             g_snap_count, g_snap_count == 1 ? "" : "s");
  } else if (g_page == PAGE_NETS) {
    snprintf(right, sizeof right, "%d network%s", g_v.net_count,
             g_v.net_count == 1 ? "" : "s");
  } else if (g_page == PAGE_POOLS) {
    snprintf(right, sizeof right, "%d pool%s", g_v.pool_count,
             g_v.pool_count == 1 ? "" : "s");
  } else {
    int on = 0;
    for (int i = 0; i < g_v.count; i++) {
      on += active(&g_v.vms[i]);
    }
    snprintf(right, sizeof right, "%d running \xc2\xb7 %d VM%s", on,
             g_v.count, g_v.count == 1 ? "" : "s");
  }
  int rw = ctui_utf8_width(right);
  char uri[300];
  snprintf(uri, sizeof uri, " \xc2\xb7 %s", g_v.conn ? g_v.uri : g_uri);
  int room = self->w - x - rw - 3;
  if (room > 4) {
    ctui_widget_puts_cut(self, comp, 0, x, uri, room, st->dim_fg, st->bg);
  }
  if (self->w > rw + x + 2) {
    ctui_widget_puts(self, comp, 0, self->w - rw - 1, right, st->dim_fg,
                     st->bg);
  }
}

static void rules_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  const CTUI_STYLE *st = &g_sh.style;
  if (!g_pv_w) {
    return;
  }
  for (int r = 1; r < self->h - 1; r++) {
    ctui_widget_putc(self, comp, r, g_pv_x - 1, 0x2502, st->dim_fg, st->bg);
  }
}

static void table_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  const CTUI_STYLE *st = &g_sh.style;
  if (!g_v.conn) {
    ctui_widget_puts_cut(self, comp, 1, 0,
                         g_v.error[0] ? g_v.error : "connecting…", self->w,
                         st->error_fg, st->bg);
    ctui_widget_puts_cut(self, comp, 2, 0, "trying again every few seconds",
                         self->w, st->dim_fg, st->bg);
    return;
  }
  if ((g_page == PAGE_VMS && g_view == VIEW_NEW) ||
      (g_page != PAGE_VMS && g_oview == OVIEW_FORM)) {
    ctui_form_render(self, comp);
    return;
  }
  ctui_table_render(self, comp);
  if (g_page == PAGE_POOLS && g_oview == OVIEW_VOLS) {
    if (!g_vol_count && self->h > 1) {
      ctui_widget_puts_cut(self, comp, 1, 0, "no volumes: n makes one",
                           self->w, st->dim_fg, st->bg);
    }
    return;
  }
  if (g_page == PAGE_NETS || g_page == PAGE_POOLS) {
    if (!(g_page == PAGE_NETS ? g_v.net_count : g_v.pool_count) &&
        self->h > 1) {
      ctui_widget_puts_cut(self, comp, 1, 0,
                           g_page == PAGE_NETS ? "no networks here"
                                               : "no storage pools here",
                           self->w, st->dim_fg, st->bg);
    }
    return;
  }
  if (g_view == VIEW_SNAPS) {
    if (!g_snap_count && self->h > 1) {
      ctui_widget_puts_cut(self, comp, 1, 0, "no snapshots: t takes one",
                           self->w, st->dim_fg, st->bg);
    }
    return;
  }
  if (!g_v.count && self->h > 1) {
    ctui_widget_puts_cut(self, comp, 1, 0, "no virtual machines here",
                         self->w, st->dim_fg, st->bg);
  }
}

/* one line of the details pane: label (dim, padded) and text */
static void line(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp, int *row,
                 const char *label, const char *text, unsigned char fg) {
  const CTUI_STYLE *st = &g_sh.style;
  if (*row >= self->h) {
    return;
  }
  int x = 0;
  if (label) {
    ctui_widget_puts_cut(self, comp, *row, 0, label, self->w, st->dim_fg,
                         st->bg);
    x = 10;
  }
  if (text && x < self->w) {
    ctui_widget_puts_cut(self, comp, *row, x, text, self->w - x,
                         fg ? fg : st->fg, st->bg);
  }
  (*row)++;
}

/* the CPU history as bars, newest at the right */
static void graph(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp, int row, int x,
                  int w, const CTUI_WM_VM *vm) {
  const CTUI_STYLE *st = &g_sh.style;
  for (int c = 0; c < w; c++) {
    int i = vm->hist_count - w + c;
    if (i < 0) {
      ctui_widget_putc(self, comp, row, x + c, 0x2581, st->dim_fg, st->bg);
      continue;
    }
    int level = (vm->hist[i] * 8 + 50) / 100; /* 0-8 eighths */
    ctui_widget_putc(self, comp, row, x + c,
                     level ? 0x2580 + (uint32_t)(level > 8 ? 8 : level)
                           : 0x2581,
                     level ? CTUI_COLOR_GREEN : st->dim_fg, st->bg);
  }
}

/* "2026-09-26 22:50" */
static void when(long long t, char *out, size_t cap) {
  time_t tt = (time_t)t;
  struct tm tm;
  if (!t || !localtime_r(&tt, &tm) ||
      !strftime(out, cap, "%Y-%m-%d %H:%M", &tm)) {
    snprintf(out, cap, "?");
  }
}

static const char *snap_state(const CTUI_WM_VMS_SNAP *sn) {
  return !strcmp(sn->state, "shutoff")         ? "shut off"
         : !strcmp(sn->state, "disk-snapshot") ? "disks only"
                                               : sn->state;
}

/* the selected snapshot, in the details pane's place */
static void snap_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  const CTUI_STYLE *st = &g_sh.style;
  const CTUI_WM_VMS_SNAP *sn = snap_selected();
  if (!sn) {
    return;
  }
  char buf[512];
  int row = 0;
  line(self, comp, &row, NULL, sn->name, st->title_fg);
  if (sn->current) {
    line(self, comp, &row, NULL, "current: the machine went on from here",
         CTUI_COLOR_GREEN);
  }
  row++;
  when(sn->created, buf, sizeof buf);
  line(self, comp, &row, "Taken", buf, 0);
  line(self, comp, &row, "It was", snap_state(sn), 0);
  const char *mem = !strcmp(sn->memory, "internal") ? "kept, in its disk"
                    : !strcmp(sn->memory, "external")
                        ? "kept, in a file of its own"
                        : "not kept: reverting leaves it shut off";
  line(self, comp, &row, "Memory", sn->memory[0] ? mem : "unsaid", 0);
  if (sn->external) {
    snprintf(buf, sizeof buf, "%d, %d in overlay files (external)", sn->disks,
             sn->external);
  } else {
    snprintf(buf, sizeof buf, "%d, inside their images (internal)",
             sn->disks);
  }
  line(self, comp, &row, "Disks", buf, 0);
  line(self, comp, &row, "Parent", sn->parent[0] ? sn->parent : "none", 0);
  if (sn->children) {
    snprintf(buf, sizeof buf, "%d", sn->children);
    line(self, comp, &row, "Children", buf, 0);
  }
  if (sn->description[0]) {
    row++;
    const char *p = sn->description;
    while (*p && row < self->h) {
      const char *next;
      size_t n = ctui_util_wrap(p, self->w, &next);
      snprintf(buf, sizeof buf, "%.*s", (int)n, p);
      line(self, comp, &row, NULL, buf, 0);
      p = next;
    }
  }
}

/* text wrapped to the pane from row on, in fg */
static void wrapped(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp, int *row,
                    const char *text, unsigned char fg) {
  char buf[512];
  for (const char *p = text; *p && *row < self->h;) {
    const char *next;
    size_t n = ctui_util_wrap(p, self->w, &next);
    snprintf(buf, sizeof buf, "%.*s", (int)n, p);
    line(self, comp, row, NULL, buf, fg);
    if (next == p) {
      break;
    }
    p = next;
  }
}

static void net_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  const CTUI_STYLE *st = &g_sh.style;
  const CTUI_WM_VMS_NET *n = net_selected();
  if (!n) {
    return;
  }
  char buf[320];
  int row = 0;
  line(self, comp, &row, NULL, n->info.name, st->title_fg);
  snprintf(buf, sizeof buf, "%s \xc2\xb7 autostart %s%s",
           n->active ? "active" : "inactive", n->autostart ? "on" : "off",
           n->persistent ? "" : " \xc2\xb7 transient");
  line(self, comp, &row, NULL, buf, n->active ? CTUI_COLOR_GREEN : 0);
  row++;
  const char *mode = !n->info.forward[0]            ? "isolated (no way out)"
                     : !strcmp(n->info.forward, "nat") ? "NAT to the host's"
                                                        " network"
                     : !strcmp(n->info.forward, "route") ? "routed"
                     : !strcmp(n->info.forward, "open")  ? "open (routed, no "
                                                          "firewall)"
                     : !strcmp(n->info.forward, "bridge")
                         ? "a host bridge"
                         : n->info.forward;
  line(self, comp, &row, "Mode", mode, 0);
  line(self, comp, &row, "Bridge", n->info.bridge[0] ? n->info.bridge : "-",
       0);
  line(self, comp, &row, "Address", n->info.ip[0] ? n->info.ip : "-", 0);
  line(self, comp, &row, "DHCP", n->info.dhcp[0] ? n->info.dhcp : "off", 0);
  row++;
  line(self, comp, &row, "Used by",
       g_net_user_count ? g_net_users : "no running machine",
       g_net_user_count ? 0 : st->dim_fg);
}

static void pool_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  const CTUI_STYLE *st = &g_sh.style;
  const CTUI_WM_VMS_POOL *p = pool_selected();
  if (!p) {
    return;
  }
  char buf[320], a[16], b[16], c[16];
  int row = 0;
  line(self, comp, &row, NULL, p->name, st->title_fg);
  snprintf(buf, sizeof buf, "%s \xc2\xb7 autostart %s%s",
           p->active ? "active" : "inactive", p->autostart ? "on" : "off",
           p->persistent ? "" : " \xc2\xb7 transient");
  line(self, comp, &row, NULL, buf, p->active ? CTUI_COLOR_GREEN : 0);
  row++;
  line(self, comp, &row, "Type", p->info.type[0] ? p->info.type : "?", 0);
  line(self, comp, &row, "Path", p->info.path[0] ? p->info.path : "-", 0);
  if (p->active && p->capacity) {
    human((double)p->capacity, 1, a, sizeof a);
    human((double)p->allocation, 1, b, sizeof b);
    human((double)p->available, 1, c, sizeof c);
    snprintf(buf, sizeof buf, "%s \xc2\xb7 %s used \xc2\xb7 %s free", a,
             b, c);
    line(self, comp, &row, "Size", buf, 0);
    int bw = self->w - 10;
    if (bw > 4 && row < self->h) {
      int used = (int)((double)p->allocation / (double)p->capacity * bw + 0.5);
      for (int i = 0; i < bw; i++) {
        ctui_widget_putc(self, comp, row, 10 + i, i < used ? 0x2588 : 0x2591,
                         i < used ? CTUI_COLOR_GREEN : st->dim_fg, st->bg);
      }
      row++;
    }
    snprintf(buf, sizeof buf, "%d", p->volumes);
    line(self, comp, &row, "Volumes", p->volumes >= 0 ? buf : "?", 0);
  } else if (!p->active) {
    line(self, comp, &row, "Size", "unknown while it's stopped",
         st->dim_fg);
  }
}

/* the new network / pool / volume form's side: what comes of it */
static void oform_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  const CTUI_STYLE *st = &g_sh.style;
  int row = 0;
  const CTUI_WM_VMS_POOL *p = vol_pool();
  char title[160];
  snprintf(title, sizeof title, "%s",
           g_oform_kind == OFORM_NET    ? "A new network"
           : g_oform_kind == OFORM_POOL ? "A new storage pool"
                                        : "A new volume");
  if (g_oform_kind == OFORM_VOL && p) {
    snprintf(title, sizeof title, "A new volume in %s", p->name);
  }
  line(self, comp, &row, NULL, title, st->title_fg);
  row++;
  if (g_oform_err[0]) {
    wrapped(self, comp, &row, g_oform_err, st->error_fg);
    row++;
  }
  wrapped(self, comp, &row,
          g_oform_kind == OFORM_NET
              ? "The host gets the subnet's first address and hands the "
                "rest out by DHCP. It starts at once and with the host; "
                "machines get it as their network source. More: e edits "
                "its XML once it's made."
          : g_oform_kind == OFORM_POOL
              ? "A folder of disk images (a \"dir\" pool), made if it "
                "isn't there. It starts at once and with the host. Other "
                "kinds (LVM, iSCSI, ...): virsh pool-define, or e on one "
                "to edit its XML."
              : "qcow2 grows as the machine writes to it (snapshots too); "
                "raw takes its whole size at once and is a little faster.",
          st->dim_fg);
}

/* a volume's details */
static void vol_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  const CTUI_STYLE *st = &g_sh.style;
  const CTUI_WM_VMS_POOL *p = vol_pool();
  int row = 0;
  char buf[320], a[16], b[16];
  snprintf(buf, sizeof buf, "pool %s \xc2\xb7 %d volume%s", p ? p->name : "?",
           g_vol_count, g_vol_count == 1 ? "" : "s");
  line(self, comp, &row, NULL, buf, st->title_fg);
  const CTUI_WM_VMS_VOL *v = vol_selected();
  if (!v) {
    return;
  }
  row++;
  line(self, comp, &row, "Volume", v->name, 0);
  line(self, comp, &row, "Format", v->format[0] ? v->format : "?", 0);
  human((double)v->capacity, 1, a, sizeof a);
  human((double)v->allocation, 1, b, sizeof b);
  snprintf(buf, sizeof buf, "%s \xc2\xb7 %s used", a, b);
  line(self, comp, &row, "Size", buf, 0);
  line(self, comp, &row, "Path", v->path, 0);
}

/* what the form runs, instead of a machine's details */
static void new_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  const CTUI_STYLE *st = &g_sh.style;
  int row = 0;
  line(self, comp, &row, NULL, "It runs", st->title_fg);
  wrapped(self, comp, &row, g_new_cmd, st->dim_fg);
  row++;
  if (g_new_err[0]) {
    wrapped(self, comp, &row, g_new_err, st->error_fg);
    row++;
  }
  wrapped(self, comp, &row,
          "The machine starts on its installer and its screen opens in its "
          "viewer. OS: libosinfo's short id (osinfo-query os), empty = "
          "guess from the installer. More options: virt-manager, or e to "
          "edit its XML once it's made.",
          st->dim_fg);
}

static void pv_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  const CTUI_STYLE *st = &g_sh.style;
  if (self->w <= 0) {
    return;
  }
  if (g_page != PAGE_VMS && g_oview == OVIEW_FORM) {
    oform_render(self, comp);
    return;
  }
  if (g_page == PAGE_POOLS && g_oview == OVIEW_VOLS) {
    vol_render(self, comp);
    return;
  }
  if (g_page == PAGE_NETS) {
    net_render(self, comp);
    return;
  }
  if (g_page == PAGE_POOLS) {
    pool_render(self, comp);
    return;
  }
  if (g_view == VIEW_NEW) {
    new_render(self, comp);
    return;
  }
  if (g_view == VIEW_SNAPS) {
    snap_render(self, comp);
    return;
  }
  CTUI_WM_VM *vm = selected();
  if (self->w <= 0 || !vm || !g_v.conn) {
    return;
  }
  char buf[512], a[16], b[16];
  int row = 0;
  if (g_det.title[0]) {
    snprintf(buf, sizeof buf, "%s \xc2\xb7 %s", vm->name, g_det.title);
    line(self, comp, &row, NULL, buf, st->title_fg);
  } else {
    line(self, comp, &row, NULL, vm->name, st->title_fg);
  }
  const char *why = ctui_wm_vms_reason_name(vm->state, vm->reason);
  const CTUI_WM_VMS_JOB *j = job_for(vm->uuid);
  if (j) {
    snprintf(buf, sizeof buf, "%s \xc2\xb7 %s…",
             ctui_wm_vms_state_name(vm->state),
             ctui_wm_vms_action_name(j->action));
  } else {
    snprintf(buf, sizeof buf, "%s%s%s", ctui_wm_vms_state_name(vm->state),
             why ? " \xc2\xb7 " : "", why ? why : "");
  }
  line(self, comp, &row, NULL, buf, state_fg(vm));
  human((double)vm->max_kib * 1024, 1, a, sizeof a);
  snprintf(buf, sizeof buf, "%d vCPU%s \xc2\xb7 %s \xc2\xb7 autostart %s",
           vm->vcpus, vm->vcpus == 1 ? "" : "s", a,
           !vm->persistent ? "n/a (transient)" : vm->autostart ? "on" : "off");
  line(self, comp, &row, NULL, buf, st->dim_fg);
  buf[0] = '\0';
  const char *parts[] = {g_det.os, g_det.machine, g_det.firmware};
  for (int i = 0; i < 3; i++) {
    if (parts[i][0]) {
      size_t l = strlen(buf);
      snprintf(buf + l, sizeof buf - l, "%s%s", l ? " \xc2\xb7 " : "",
               parts[i]);
    }
  }
  if (buf[0]) {
    line(self, comp, &row, NULL, buf, st->dim_fg);
  }
  row++;

  if (active(vm) && vm->have_rates) {
    snprintf(buf, sizeof buf, "%3.0f%%", vm->rates.cpu);
    line(self, comp, &row, "CPU", buf, 0);
    int gw = self->w - 16;
    if (gw > 4 && row - 1 < self->h) {
      graph(self, comp, row - 1, 16, gw, vm);
    }
    human((double)vm->mem_kib * 1024, 1, a, sizeof a);
    if (vm->last.rss_kib) {
      human((double)vm->last.rss_kib * 1024, 1, b, sizeof b);
      snprintf(buf, sizeof buf, "%s \xc2\xb7 %s on the host", a, b);
    } else {
      snprintf(buf, sizeof buf, "%s", a);
    }
    line(self, comp, &row, "Memory", buf, 0);
    human(vm->rates.rd, 1, a, sizeof a);
    human(vm->rates.wr, 1, b, sizeof b);
    snprintf(buf, sizeof buf, "read %s/s \xc2\xb7 write %s/s", a, b);
    line(self, comp, &row, "Disk", buf, 0);
    human(vm->rates.rx, 1, a, sizeof a);
    human(vm->rates.tx, 1, b, sizeof b);
    snprintf(buf, sizeof buf, "in %s/s \xc2\xb7 out %s/s", a, b);
    line(self, comp, &row, "Net", buf, 0);
    row++;
  }

  for (int i = 0; i < g_det.disk_count && i < CTUI_WM_VMS_DISKS; i++) {
    const CTUI_WM_VMS_DISK *d = &g_det.disks[i];
    snprintf(buf, sizeof buf, "%s%s%s%s", d->target,
             strcmp(d->device, "disk") ? " " : "",
             strcmp(d->device, "disk") ? d->device : "",
             d->source[0] ? "" : " (empty)");
    line(self, comp, &row, i ? NULL : "Disks", NULL, 0);
    if (row - 1 < self->h) {
      int x = 10;
      ctui_widget_puts_cut(self, comp, row - 1, x, buf, self->w - x, st->fg,
                           st->bg);
      x += ctui_utf8_width(buf) + 1;
      if (d->source[0] && x < self->w) {
        ctui_widget_puts_cut(self, comp, row - 1, x, d->source, self->w - x,
                             st->dim_fg, st->bg);
      }
    }
  }
  if (g_det.disk_count > CTUI_WM_VMS_DISKS) {
    snprintf(buf, sizeof buf, "and %d more",
             g_det.disk_count - CTUI_WM_VMS_DISKS);
    line(self, comp, &row, NULL, buf, st->dim_fg);
  }
  for (int i = 0; i < g_det.nic_count && i < CTUI_WM_VMS_NICS; i++) {
    const CTUI_WM_VMS_NIC *n = &g_det.nics[i];
    snprintf(buf, sizeof buf, "%s%s%s \xc2\xb7 %s%s%s", n->source,
             n->model[0] ? " \xc2\xb7 " : "", n->model, n->mac,
             n->ip[0] ? " \xc2\xb7 " : "", n->ip);
    line(self, comp, &row, i ? NULL : "Network", buf, 0);
  }
  snprintf(buf, sizeof buf, "%s%s%s", g_det.graphics[0] ? g_det.graphics
                                                        : "none",
           g_det.looking_glass ? " \xc2\xb7 " : "",
           g_det.looking_glass ? "looking-glass" : "");
  line(self, comp, &row, "Display", buf, 0);
  if (g_det.hostdevs) {
    snprintf(buf, sizeof buf, "%d device%s", g_det.hostdevs,
             g_det.hostdevs == 1 ? "" : "s");
    if (g_det.pci_hostdevs) {
      size_t l = strlen(buf);
      snprintf(buf + l, sizeof buf - l, " (%d PCI)", g_det.pci_hostdevs);
    }
    line(self, comp, &row, "Passed", buf, 0);
  }
  if (g_det.snapshots) {
    snprintf(buf, sizeof buf, "%d", g_det.snapshots);
  }
  line(self, comp, &row, "Snapshots", g_det.snapshots ? buf : "none", 0);
  line(self, comp, &row, "Viewer", g_viewer[0] ? g_viewer : "none installed",
       st->dim_fg);
}

static void status_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  const CTUI_STYLE *st = &g_sh.style;
  const char *text = g_status;
  CTUI_WM_VM *vm = selected();
  if (!text[0] && g_page != PAGE_VMS && g_oview == OVIEW_FORM) {
    text = "\xe2\x86\x91\xe2\x86\x93 Tab move \xc2\xb7 \xe2\x86\x90\xe2\x86\x92 "
           "change \xc2\xb7 Enter on Create \xc2\xb7 Esc cancel";
  }
  if (!text[0] && g_page == PAGE_POOLS && g_oview == OVIEW_VOLS) {
    text = "n new volume \xc2\xb7 D delete \xc2\xb7 r read again \xc2\xb7 "
           "Esc back \xc2\xb7 q quit";
  }
  if (!text[0] && g_page != PAGE_VMS) {
    text = g_page == PAGE_NETS
               ? "s start \xc2\xb7 S stop \xc2\xb7 a autostart \xc2\xb7 n new "
                 "\xc2\xb7 e edit \xc2\xb7 D delete \xc2\xb7 m menu \xc2\xb7 "
                 "Tab page \xc2\xb7 q quit"
               : "s start \xc2\xb7 S stop \xc2\xb7 v volumes \xc2\xb7 a "
                 "autostart \xc2\xb7 n new \xc2\xb7 e edit \xc2\xb7 D delete "
                 "\xc2\xb7 r refresh \xc2\xb7 m menu \xc2\xb7 q quit";
  }
  if (!text[0] && g_view == VIEW_NEW) {
    text = "\xe2\x86\x91\xe2\x86\x93 Tab move \xc2\xb7 \xe2\x86\x90\xe2\x86\x92 "
           "change \xc2\xb7 Enter on Create \xc2\xb7 Esc cancel";
  }
  if (!text[0] && g_view == VIEW_SNAPS) {
    text = snap_selected() ? "t take \xc2\xb7 r revert \xc2\xb7 D delete "
                             "\xc2\xb7 m menu \xc2\xb7 Esc back \xc2\xb7 q quit"
                           : "t take a snapshot \xc2\xb7 Esc back \xc2\xb7 q quit";
  }
  if (!text[0]) {
    text = !vm ? "c new machine \xc2\xb7 Tab page \xc2\xb7 q quit"
           : running(vm)
               ? "v view \xc2\xb7 S shut down \xc2\xb7 r reboot \xc2\xb7 p "
                 "pause \xc2\xb7 F force off \xc2\xb7 n snapshots \xc2\xb7 m "
                 "menu \xc2\xb7 q quit"
           : vm->state == VIR_DOMAIN_PAUSED
               ? "p resume \xc2\xb7 v view \xc2\xb7 F force off \xc2\xb7 m "
                 "menu \xc2\xb7 q quit"
           : active(vm)
               ? "v view \xc2\xb7 F force off \xc2\xb7 m menu \xc2\xb7 q quit"
               : "s start \xc2\xb7 v view \xc2\xb7 a autostart \xc2\xb7 n "
                 "snapshots \xc2\xb7 e edit XML \xc2\xb7 c new \xc2\xb7 m menu "
                 "\xc2\xb7 Tab page \xc2\xb7 q quit";
  }
  ctui_widget_puts_cut(self, comp, 0, 1, text, self->w - 2,
                       g_status[0] ? g_status_error ? st->error_fg : st->fg
                                   : st->dim_fg,
                       st->bg);
}

static void dlg_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  if (g_dlg.open) {
    ctui_dialog_render(self, comp);
  }
}

/* --- the table's cells --- */

/* what the State column says while an action runs, NULL = the state */
static const char *doing(CTUI_WM_VMS_ACTION a) {
  switch (a) {
  case CTUI_WM_VMS_START:
    return "starting…";
  case CTUI_WM_VMS_SHUTDOWN:
    return "stopping…";
  case CTUI_WM_VMS_REBOOT:
    return "rebooting…";
  case CTUI_WM_VMS_DESTROY:
    return "forcing…";
  case CTUI_WM_VMS_SUSPEND:
    return "pausing…";
  case CTUI_WM_VMS_RESUME:
    return "resuming…";
  case CTUI_WM_VMS_SNAP_TAKE:
    return "snapshot…";
  case CTUI_WM_VMS_SNAP_REVERT:
    return "reverting…";
  case CTUI_WM_VMS_SNAP_DELETE:
  case CTUI_WM_VMS_SNAP_DELETE_TREE:
    return "deleting…";
  case CTUI_WM_VMS_DEFINE:
    return "saving…";
  default:
    return NULL;
  }
}

static const char *snap_cell(void *ctx, int row, int col, char *scratch,
                             size_t cap) {
  (void)ctx;
  const CTUI_WM_VMS_SNAP *sn = &g_snaps[row];
  switch (col) {
  case 0: {
    int indent = sn->depth > 8 ? 8 : sn->depth;
    snprintf(scratch, cap, "%*s%s%s", indent * 2, "",
             sn->current ? "\xe2\x97\x8f " : "", sn->name);
    return scratch;
  }
  case 1:
    when(sn->created, scratch, cap);
    return scratch;
  case 2:
    return snap_state(sn);
  case 3:
    return !strcmp(sn->memory, "internal") || !strcmp(sn->memory, "external")
               ? "yes"
               : "";
  }
  return "";
}

static const char *net_cell(void *ctx, int row, int col, char *scratch,
                            size_t cap) {
  (void)ctx;
  (void)scratch;
  (void)cap;
  const CTUI_WM_VMS_NET *n = &g_v.nets[row];
  const CTUI_WM_VMS_JOB *j = job_for(n->uuid);
  switch (col) {
  case 0:
    return n->info.name;
  case 1:
    return j ? "busy\xe2\x80\xa6" : n->active ? "active" : "inactive";
  case 2:
    return n->autostart ? "yes" : "";
  case 3:
    return n->info.forward[0] ? n->info.forward : "isolated";
  case 4:
    return n->info.ip;
  }
  return "";
}

static const char *pool_cell(void *ctx, int row, int col, char *scratch,
                             size_t cap) {
  (void)ctx;
  const CTUI_WM_VMS_POOL *p = &g_v.pools[row];
  const CTUI_WM_VMS_JOB *j = job_for(p->uuid);
  switch (col) {
  case 0:
    return p->name;
  case 1:
    return j                                           ? "busy\xe2\x80\xa6"
           : p->state == VIR_STORAGE_POOL_BUILDING     ? "building"
           : p->state == VIR_STORAGE_POOL_DEGRADED     ? "degraded"
           : p->state == VIR_STORAGE_POOL_INACCESSIBLE ? "unreachable"
           : p->active                                 ? "active"
                                                       : "inactive";
  case 2:
    return p->autostart ? "yes" : "";
  case 3:
    return p->info.type;
  case 4:
  case 5:
    if (!p->active || !p->capacity) {
      return "";
    }
    human((double)(col == 4 ? p->capacity : p->available), 0, scratch, cap);
    return scratch;
  }
  return "";
}

static const char *vol_cell(void *ctx, int row, int col, char *scratch,
                            size_t cap) {
  (void)ctx;
  const CTUI_WM_VMS_VOL *v = &g_vols[row];
  switch (col) {
  case 0:
    return v->name;
  case 1:
    return v->format;
  case 2:
  case 3:
    human((double)(col == 2 ? v->capacity : v->allocation), 0, scratch, cap);
    return scratch;
  }
  return "";
}

static unsigned char obj_row_fg(void *ctx, int row) {
  int on = ctx == &g_net_table ? g_v.nets[row].active : g_v.pools[row].active;
  return on ? CTUI_COLOR_GREEN : 0;
}

static unsigned char snap_row_fg(void *ctx, int row) {
  (void)ctx;
  return g_snaps[row].current ? CTUI_COLOR_GREEN : 0;
}

static const char *cell(void *ctx, int row, int col, char *scratch,
                        size_t cap) {
  (void)ctx;
  const CTUI_WM_VM *vm = &g_v.vms[row];
  int live = active(vm) && vm->have_rates;
  switch (col) {
  case 0:
    return vm->name;
  case 1: {
    const CTUI_WM_VMS_JOB *j = job_for(vm->uuid);
    const char *d = j ? doing(j->action) : NULL;
    return d ? d : ctui_wm_vms_state_name(vm->state);
  }
  case 2:
    if (!live) {
      return "";
    }
    snprintf(scratch, cap, "%.0f%%", vm->rates.cpu);
    return scratch;
  case 3:
    human((double)(active(vm) ? vm->mem_kib : vm->max_kib) * 1024, 0,
          scratch, cap);
    return scratch;
  case 4:
  case 5: {
    if (!live) {
      return "";
    }
    double r = col == 4 ? vm->rates.rd + vm->rates.wr
                        : vm->rates.rx + vm->rates.tx;
    if (r < 1) {
      return "\xc2\xb7"; /* idle */
    }
    human(r, 0, scratch, cap);
    size_t l = strlen(scratch);
    snprintf(scratch + l, cap - l, "/s");
    return scratch;
  }
  }
  return "";
}

static unsigned char row_fg(void *ctx, int row) {
  (void)ctx;
  return state_fg(&g_v.vms[row]);
}

/* --- input --- */

static int list_key(const CTUI_KEYPRESS_EVENT_DATA *kp) {
  CTUI_WM_VM *vm = selected();
  uint32_t ch = kp->type == CTUI_KEY_CHAR ? kp->ch : 0;
  if (ch == 'c') {
    new_open();
    return 1;
  }
  if (vm && ch) {
    switch (ch) {
    case 's':
      if (vm->state == VIR_DOMAIN_PAUSED) {
        act(vm, CTUI_WM_VMS_RESUME);
      } else if (active(vm)) {
        status(1, "%s is running already", vm->name);
      } else {
        act(vm, CTUI_WM_VMS_START);
      }
      return 1;
    case 'S':
      act(vm, CTUI_WM_VMS_SHUTDOWN);
      return 1;
    case 'r':
      act(vm, CTUI_WM_VMS_REBOOT);
      return 1;
    case 'F':
      if (!active(vm)) {
        status(1, "%s isn't running", vm->name);
      } else {
        destroy_ask(vm);
      }
      return 1;
    case 'p':
      act(vm, vm->state == VIR_DOMAIN_PAUSED ? CTUI_WM_VMS_RESUME
                                             : CTUI_WM_VMS_SUSPEND);
      return 1;
    case 'a':
      if (!vm->persistent) {
        status(1, "%s is transient: no autostart", vm->name);
      } else {
        act(vm, vm->autostart ? CTUI_WM_VMS_AUTOSTART_OFF
                              : CTUI_WM_VMS_AUTOSTART_ON);
      }
      return 1;
    case 'v':
      view(vm);
      return 1;
    case 'm':
      menu_open(vm);
      return 1;
    case 'n':
      snaps_open(vm);
      return 1;
    case 't':
      snap_take_ask(vm);
      return 1;
    case 'e':
      edit_start(vm);
      return 1;
    }
  }
  if (vm && kp->type == CTUI_KEY_ENTER) {
    if (active(vm)) {
      view(vm);
    } else {
      status(0, "%s is off: s starts it, m for more", vm->name);
    }
    return 1;
  }
  int what = ctui_table_key(&g_table, kp);
  if (what == CTUI_TABLE_MOVED) {
    select_moved();
  }
  return what != CTUI_TABLE_NONE;
}

/* the page's cursor moved: remember whose it is */
static void obj_moved(void) {
  if (g_page == PAGE_NETS) {
    CTUI_WM_VMS_NET *n = net_selected();
    snprintf(g_net_sel, sizeof g_net_sel, "%s", n ? n->uuid : "");
    net_users();
  } else {
    CTUI_WM_VMS_POOL *p = pool_selected();
    snprintf(g_pool_sel, sizeof g_pool_sel, "%s", p ? p->uuid : "");
  }
}

/* the networks and storage pages */
static int obj_key(const CTUI_KEYPRESS_EVENT_DATA *kp) {
  const char *uuid, *name;
  int on, autostart;
  int have = obj_selected(&uuid, &name, &on, &autostart) == 0;
  uint32_t ch = kp->type == CTUI_KEY_CHAR ? kp->ch : 0;
  if (have && ch == 's') {
    if (on) {
      status(1, "%s is running already", name);
    } else {
      obj_act(CTUI_WM_VMS_NET_START);
    }
    return 1;
  }
  if (have && ch == 'S') {
    obj_stop_ask();
    return 1;
  }
  if (have && ch == 'a') {
    obj_act(autostart ? CTUI_WM_VMS_NET_AUTOSTART_OFF
                      : CTUI_WM_VMS_NET_AUTOSTART_ON);
    return 1;
  }
  if (have && ch == 'r' && g_page == PAGE_POOLS) {
    if (!on) {
      status(1, "%s isn't running", name);
    } else {
      job_go(uuid, name, CTUI_WM_VMS_POOL_REFRESH, NULL, NULL);
    }
    return 1;
  }
  if (have && (ch == 'm' || kp->type == CTUI_KEY_ENTER)) {
    obj_menu_open();
    return 1;
  }
  if (ch == 'n') {
    oform_open(g_page == PAGE_NETS ? OFORM_NET : OFORM_POOL);
    return 1;
  }
  if (have && ch == 'e') {
    obj_edit();
    return 1;
  }
  if (have && (ch == 'D' || kp->type == CTUI_KEY_DELETE)) {
    obj_delete_ask();
    return 1;
  }
  if (have && (ch == 'v' || kp->type == CTUI_KEY_RIGHT) &&
      g_page == PAGE_POOLS) {
    vols_open();
    return 1;
  }
  CTUI_TABLE *t = g_page == PAGE_NETS ? &g_net_table : &g_pool_table;
  int what = ctui_table_key(t, kp);
  if (what == CTUI_TABLE_MOVED) {
    obj_moved();
  }
  return what != CTUI_TABLE_NONE;
}

static int snap_key(const CTUI_KEYPRESS_EVENT_DATA *kp) {
  CTUI_WM_VM *vm = snap_vm();
  CTUI_WM_VMS_SNAP *sn = snap_selected();
  uint32_t ch = kp->type == CTUI_KEY_CHAR ? kp->ch : 0;
  if (kp->type == CTUI_KEY_ESC || kp->type == CTUI_KEY_LEFT || ch == 'n' ||
      ch == 0x7f || ch == 0x08 || !vm) {
    snaps_close();
    return 1;
  }
  if (ch == 't') {
    snap_take_ask(vm);
    return 1;
  }
  if (ch == 'm') {
    snap_menu_open(vm);
    return 1;
  }
  if (sn && (ch == 'r' || kp->type == CTUI_KEY_ENTER)) {
    snap_revert_ask(vm, sn);
    return 1;
  }
  if (sn && (ch == 'D' || kp->type == CTUI_KEY_DELETE)) {
    snap_delete_ask(vm, sn);
    return 1;
  }
  int what = ctui_table_key(&g_snap_table, kp);
  if (what == CTUI_TABLE_MOVED) {
    sn = snap_selected();
    snprintf(g_snap_sel, sizeof g_snap_sel, "%s", sn ? sn->name : "");
  }
  return what != CTUI_TABLE_NONE;
}

static int on_key(CTUI_WIDGET *self, CTUI_EVENT *ev) {
  (void)self;
  const CTUI_KEYPRESS_EVENT_DATA *kp = ev->event_data;
  if (g_dlg.open) {
    int what = ctui_dialog_key(&g_dlg, kp);
    if (what == CTUI_DIALOG_CHOSEN || what == CTUI_DIALOG_CANCEL) {
      dialog_done(what == CTUI_DIALOG_CHOSEN ? g_dlg.focus : -1);
    }
    return 1;
  }
  g_status[0] = '\0';
  if (kp->type == CTUI_KEY_CHAR && kp->ch == 0x03) {
    ctui_app_quit();
    return 0;
  }
  if (g_page == PAGE_VMS && g_view == VIEW_NEW && g_v.conn) {
    return new_key(kp); /* q is a letter in a name here */
  }
  if (g_page != PAGE_VMS && g_oview == OVIEW_FORM && g_v.conn) {
    return oform_key(kp); /* the same for the small forms */
  }
  if (kp->type == CTUI_KEY_CHAR && kp->ch == 'q') {
    ctui_app_quit();
    return 0;
  }
  if ((kp->type == CTUI_KEY_TAB || kp->type == CTUI_KEY_BACKTAB) &&
      g_v.conn) {
    page_set(g_page + (kp->type == CTUI_KEY_TAB ? 1 : -1));
    return 1;
  }
  if (g_page == PAGE_POOLS && g_oview == OVIEW_VOLS && g_v.conn) {
    return vol_key(kp);
  }
  if (g_page != PAGE_VMS && g_v.conn) {
    if (kp->type == CTUI_KEY_ESC) {
      page_set(PAGE_VMS);
      return 1;
    }
    return obj_key(kp);
  }
  if (g_view == VIEW_SNAPS && g_v.conn) {
    return snap_key(kp);
  }
  if (kp->type == CTUI_KEY_ESC) {
    if (ctui_wm_appshell_esc_quits(&g_sh)) {
      ctui_app_quit();
    }
    return 1;
  }
  if (!g_v.conn) {
    if (kp->type == CTUI_KEY_CHAR && kp->ch == 'R') {
      connect_now();
    }
    return 1;
  }
  return list_key(kp);
}

static int on_mouse(CTUI_WIDGET *self, CTUI_EVENT *ev) {
  (void)self;
  const CTUI_MOUSE_EVENT_DATA *m = ev->event_data;
  if (g_dlg.open) {
    int what = ctui_dialog_mouse(&g_dlg, m);
    if (what == CTUI_DIALOG_CHOSEN || what == CTUI_DIALOG_CANCEL) {
      dialog_done(what == CTUI_DIALOG_CHOSEN ? g_dlg.focus : -1);
    }
    return 1;
  }
  if (g_v.conn && m->row == g_header_w.y && m->action == CTUI_MOUSE_PRESS &&
      m->button == 0) {
    for (int p = 0; p < PAGES; p++) {
      if (m->col >= g_page_from[p] && m->col < g_page_to[p]) {
        page_set(p);
        return 1;
      }
    }
  }
  if (!g_v.conn || !ctui_widget_contains(&g_table_w_, m->row, m->col)) {
    return 0;
  }
  if (g_page == PAGE_VMS && g_view == VIEW_NEW) {
    new_form_did(ctui_form_mouse(&g_form, &g_table_w_, m));
    return 1;
  }
  if (g_page != PAGE_VMS && g_oview == OVIEW_FORM) {
    oform_did(ctui_form_mouse(&g_oform, &g_table_w_, m));
    return 1;
  }
  if (g_page == PAGE_POOLS && g_oview == OVIEW_VOLS) {
    int what = ctui_table_mouse(&g_vol_table, &g_table_w_, m);
    CTUI_WM_VMS_VOL *v = vol_selected();
    snprintf(g_vol_sel, sizeof g_vol_sel, "%s", v ? v->name : "");
    if (what == CTUI_TABLE_SORT) {
      g_vol_table.sort_col = -1;
    } else if (what == CTUI_TABLE_MENU && v) {
      vol_delete_ask();
    }
    return what != CTUI_TABLE_NONE;
  }
  if (g_page != PAGE_VMS) {
    CTUI_TABLE *t = g_page == PAGE_NETS ? &g_net_table : &g_pool_table;
    int what = ctui_table_mouse(t, &g_table_w_, m);
    if (what == CTUI_TABLE_SORT) {
      t->sort_col = -1;
    } else if (what == CTUI_TABLE_MOVED) {
      obj_moved();
    } else if (what == CTUI_TABLE_MENU || what == CTUI_TABLE_ACTIVATE) {
      obj_moved();
      obj_menu_open();
    }
    return what != CTUI_TABLE_NONE;
  }
  if (g_view == VIEW_SNAPS) {
    int what = ctui_table_mouse(&g_snap_table, &g_table_w_, m);
    CTUI_WM_VMS_SNAP *sn = snap_selected();
    snprintf(g_snap_sel, sizeof g_snap_sel, "%s", sn ? sn->name : "");
    if (what == CTUI_TABLE_SORT) {
      g_snap_table.sort_col = -1; /* the tree's order stays */
    } else if (what == CTUI_TABLE_MOVED) {
      g_status[0] = '\0';
    } else if ((what == CTUI_TABLE_MENU || what == CTUI_TABLE_ACTIVATE) &&
               snap_vm()) {
      snap_menu_open(snap_vm());
    }
    return what != CTUI_TABLE_NONE;
  }
  int what = ctui_table_mouse(&g_table, &g_table_w_, m);
  CTUI_WM_VM *vm = selected();
  if (what == CTUI_TABLE_SORT) {
    g_table.sort_col = -1; /* the list stays by name */
  } else if (what == CTUI_TABLE_MOVED) {
    g_status[0] = '\0';
    select_moved();
  } else if (what == CTUI_TABLE_MENU && vm) {
    select_moved();
    menu_open(vm);
  } else if (what == CTUI_TABLE_ACTIVATE && vm) {
    if (active(vm)) {
      view(vm);
    } else {
      menu_open(vm);
    }
  }
  return what != CTUI_TABLE_NONE;
}

/* --- setup --- */

static void usage(FILE *f) {
  fprintf(f, "usage: ctui-vms [--config=PATH] [-c URI | --connect=URI]\n"
             "libvirt's virtual machines: their state and load, start, shut "
             "down,\npause, force off, autostart, snapshots, the XML in "
             "$EDITOR, new machines\n(virt-install), networks and storage "
             "pools, and a guest's screen in its viewer.\nURI: the config's \"vms\": {\"uri\"}, else "
             DEFAULT_URI ". See docs/vms.md.\n");
}

int main(int argc, char **argv) {
  if (ctui_wm_appshell_init(&g_sh, "vms", &argc, argv) != 0) {
    return 2;
  }
  const char *uri = NULL;
  for (int i = 1; i < argc; i++) {
    const char *a = argv[i];
    if (!strcmp(a, "-h") || !strcmp(a, "--help")) {
      usage(stdout);
      return 0;
    }
    if (!strcmp(a, "-c") && i + 1 < argc) {
      uri = argv[++i];
    } else if (!strncmp(a, "--connect=", 10)) {
      uri = a + 10;
    } else {
      usage(stderr);
      return 2;
    }
  }
  char err[512] = "";
  g_cfg = ctui_wm_config_load(g_sh.config, err, sizeof err);
  const char *cfg_uri =
      ctui_wm_json_str(ctui_wm_json_get(g_cfg ? g_cfg->vms : NULL, "uri"),
                       NULL);
  g_uri = uri ? uri : cfg_uri ? cfg_uri : DEFAULT_URI;

  CTUI_GFX_MODE gfx = CTUI_GFX_ANSI16;
  if (ctui_init(E_WRN | E_ERR, &gfx) != 0) {
    fprintf(stderr, "ctui-vms: can't set up the terminal\n");
    return 1;
  }
  int rows, cols;
  ctui_get_termsize(&rows, &cols);
  CTUI_SCREEN *screen = ctui_screen_create(rows, cols);

  g_table.cell = cell;
  g_table.row_fg = row_fg;
  g_table.style = &g_sh.style;
  g_snap_table.cell = snap_cell;
  g_snap_table.row_fg = snap_row_fg;
  g_snap_table.style = &g_sh.style;
  g_net_table.cell = net_cell;
  g_net_table.row_fg = obj_row_fg;
  g_net_table.ctx = &g_net_table;
  g_net_table.style = &g_sh.style;
  g_pool_table.cell = pool_cell;
  g_pool_table.row_fg = obj_row_fg;
  g_pool_table.ctx = &g_pool_table;
  g_pool_table.style = &g_sh.style;
  g_form.style = &g_sh.style;
  g_oform.style = &g_sh.style;
  g_vol_table.cell = vol_cell;
  g_vol_table.style = &g_sh.style;
  g_dlg.style = &g_sh.style;

  g_header_w = ctui_widget_make(0, 0, 0, 0, NULL, header_render,
                                header_layout);
  g_table_w_ = ctui_widget_make(0, 0, 0, 0, &g_table, table_render,
                                table_layout);
  g_pv_w_ = ctui_widget_make(0, 0, 0, 0, NULL, pv_render, pv_layout);
  g_rules_w = ctui_widget_make(0, 0, 0, 0, NULL, rules_render, full_layout);
  g_status_w = ctui_widget_make(0, 0, 0, 0, NULL, status_render,
                                status_layout);
  g_dlg_w = ctui_widget_make(0, 0, 0, 0, &g_dlg, dlg_render, full_layout);
  /* the header first: it sets the panes' columns */
  CTUI_WIDGET *widgets[] = {&g_header_w, &g_rules_w,  &g_table_w_,
                            &g_pv_w_,    &g_status_w, &g_dlg_w};
  if (ctui_app_init(&g_app, widgets, 6, rows, cols) != 0) {
    ctui_shutdown();
    fprintf(stderr, "ctui-vms: can't set up the app\n");
    return 1;
  }
  ctui_wm_appshell_setup(&g_sh, &g_app, &g_header_w);
  ctui_wm_appshell_title("Virtual Machines");
  ctui_event_register("input", CTUI_KEYPRESS_EVENT, &g_header_w, on_key);
  ctui_event_register("input", CTUI_MOUSE_EVENT, &g_header_w, on_mouse);

  ctui_wm_vms_event_init();
  g_v.notify = notify;
  connect_now();
  g_stats = ctui_timer_register(STATS_MS, &g_header_w, on_stats);

  ctui_app_run(&g_app, screen, 0);

  edit_clear(); /* a save still running has the text already */
  snaps_close();
  for (int i = 0; i < g_iso_count; i++) {
    free(g_isos[i]);
  }
  ctui_wm_vms_close(&g_v);
  ctui_wm_vms_event_free();
  for (int i = 0; i < JOBS; i++) {
    if (g_jobs[i].pid > 0) {
      close(g_jobs[i].fd); /* it finishes on its own; nobody waits */
    }
  }
  ctui_app_free(&g_app);
  ctui_screen_free(screen);
  ctui_shutdown();
  ctui_wm_config_free(g_cfg);
  return 0;
}
