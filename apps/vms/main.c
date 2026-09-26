/* ctui-vms: libvirt's virtual machines in the terminal (phase 12, step
 * 5). Management only: the domains as a table with live state and stats,
 * a details pane, start / shut down / reboot / force off / pause /
 * autostart, a domain's snapshots (a view of their own: take, revert,
 * delete), its XML in $EDITOR (like virsh edit) -- every change in a child
 * (virt.h) -- and a guest's screen in an external viewer (viewer.h). See
 * docs/vms.md. */
#define _GNU_SOURCE

#include "details.h"
#include "viewer.h"
#include "virt.h"
#include "virtev.h"

#include "app/appshell.h"
#include "config.h"

#include "ctui.h"
#include "widgets/dialog.h"
#include "widgets/entry.h"
#include "widgets/table.h"

#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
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
/* the snapshots view: one domain's snapshots in the list's place */
enum { VIEW_VMS, VIEW_SNAPS };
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
/* the XML being edited: a file of ours until it's saved or dropped */
static struct {
  char path[PATH_MAX];
  char uuid[VIR_UUID_STRING_BUFLEN];
  char name[128];
  char *orig; /* what libvirt gave: unchanged = nothing to save */
} g_edit;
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
};
static CTUI_DIALOG g_dlg = {.progress = -1};
static int g_dlg_mode;
static char g_dlg_uuid[VIR_UUID_STRING_BUFLEN];
static char g_dlg_snap[128]; /* the snapshot a question is about */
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

static void refresh(void) {
  if (ctui_wm_vms_refresh(&g_v) == 0) {
    table_sync();
    details_load(1);
    if (g_view == VIEW_SNAPS) {
      snaps_load();
    }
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
    if (j->action == CTUI_WM_VMS_DEFINE) {
      edit_done(j);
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
  }
  return 1;
}

/* a in a child, with its argument (virt.h); snap names the snapshot for
 * messages. 0, or -1 (said in the status line) */
static int act_arg(CTUI_WM_VM *vm, CTUI_WM_VMS_ACTION a, const char *arg,
                   const char *snap) {
  if (job_for(vm->uuid)) {
    status(1, "%s is busy: wait for it", vm->name);
    return -1;
  }
  int slot = 0;
  while (slot < JOBS && g_jobs[slot].pid > 0) {
    slot++;
  }
  if (slot == JOBS || ctui_wm_vms_job_start(&g_jobs[slot], g_v.uri,
                                             vm->uuid, vm->name, a, arg,
                                             snap) != 0) {
    status(1, "can't %s %s: no helper process", ctui_wm_vms_action_name(a),
           vm->name);
    return -1;
  }
  g_job_watch[slot] =
      ctui_io_watch(g_jobs[slot].fd, CTUI_IO_READ, &g_status_w, on_job);
  g_status[0] = '\0';
  return 0;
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
  g_table_w_.widget_data = &g_table;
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
  g_table_w_.widget_data = &g_snap_table;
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
  int i = ctui_wm_vms_find(&g_v, g_edit.uuid);
  if (i < 0 || act_arg(&g_v.vms[i], CTUI_WM_VMS_DEFINE, xml, NULL) != 0) {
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
  const char *dir = getenv("XDG_RUNTIME_DIR");
  snprintf(g_edit.path, sizeof g_edit.path, "%s/ctui-vms-%s-XXXXXX.xml",
           dir && dir[0] ? dir : "/tmp", vm->name);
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
  snprintf(g_edit.uuid, sizeof g_edit.uuid, "%s", vm->uuid);
  snprintf(g_edit.name, sizeof g_edit.name, "%s", vm->name);
  g_edit.orig = xml;
  edit_run();
}

/* the saving child is done: saved, or the file back in the editor */
static void edit_done(const CTUI_WM_VMS_JOB *j) {
  if (!j->err[0]) {
    int i = ctui_wm_vms_find(&g_v, j->uuid);
    status(0, "%s: XML saved%s", j->name,
           i >= 0 && active(&g_v.vms[i]) ? " (in effect from its next start)"
                                         : "");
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
  const CTUI_WM_VM *svm = g_view == VIEW_SNAPS ? snap_vm() : NULL;
  char title[192];
  snprintf(title, sizeof title, svm ? "Snapshots of %s" : "Virtual machines",
           svm ? svm->name : "");
  ctui_widget_puts_cut(self, comp, 0, x, title, self->w - 2, st->title_fg,
                       st->bg);
  x += ctui_utf8_width(title);
  char right[160];
  if (svm) {
    snprintf(right, sizeof right, "%d snapshot%s \xc2\xb7 Esc: back",
             g_snap_count, g_snap_count == 1 ? "" : "s");
  } else if (!g_v.conn) {
    snprintf(right, sizeof right, "not connected");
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
  ctui_table_render(self, comp);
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

static void pv_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  const CTUI_STYLE *st = &g_sh.style;
  if (g_view == VIEW_SNAPS) {
    if (self->w > 0) {
      snap_render(self, comp);
    }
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
  if (!text[0] && g_view == VIEW_SNAPS) {
    text = snap_selected() ? "t take \xc2\xb7 r revert \xc2\xb7 D delete "
                             "\xc2\xb7 m menu \xc2\xb7 Esc back \xc2\xb7 q quit"
                           : "t take a snapshot \xc2\xb7 Esc back \xc2\xb7 q quit";
  }
  if (!text[0]) {
    text = !vm ? "q quit"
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
                 "snapshots \xc2\xb7 e edit XML \xc2\xb7 m menu \xc2\xb7 q quit";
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
  if (kp->type == CTUI_KEY_CHAR && (kp->ch == 'q' || kp->ch == 0x03)) {
    ctui_app_quit();
    return 0;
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
  if (!g_v.conn || !ctui_widget_contains(&g_table_w_, m->row, m->col)) {
    return 0;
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
             "$EDITOR, and a\nguest's screen in its viewer.\nURI: the config's \"vms\": {\"uri\"}, else "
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
  ctui_event_register("input", CTUI_KEYPRESS_EVENT, &g_header_w, on_key);
  ctui_event_register("input", CTUI_MOUSE_EVENT, &g_header_w, on_mouse);

  ctui_wm_vms_event_init();
  g_v.notify = notify;
  connect_now();
  g_stats = ctui_timer_register(STATS_MS, &g_header_w, on_stats);

  ctui_app_run(&g_app, screen, 0);

  edit_clear(); /* a save still running has the text already */
  snaps_close();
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
