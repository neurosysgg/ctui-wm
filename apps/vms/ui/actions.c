/* ctui-vms: the machines' list and details pane, the jobs (virt.h),
 * the actions, snapshots, the XML in $EDITOR, the menus */
#define _GNU_SOURCE

#include "vms_internal.h"

#include "viewer.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

static char g_sel_uuid[VIR_UUID_STRING_BUFLEN];
static char g_det_uuid[VIR_UUID_STRING_BUFLEN];
static int g_ticks;
static char g_snap_uuid[VIR_UUID_STRING_BUFLEN]; /* whose */
/* the XML being edited: a file of ours until it's saved or dropped */
static struct {
  char path[PATH_MAX];
  char uuid[VIR_UUID_STRING_BUFLEN];
  char name[128];
  char *orig; /* what libvirt gave: unchanged = nothing to save */
  int kind;   /* EDIT_DOMAIN, EDIT_NET, EDIT_POOL */
} g_edit;
static CTUI_IO_WATCH *g_job_watch[JOBS];
static char g_dlg_uuid[VIR_UUID_STRING_BUFLEN];
static char g_snap_name[128]; /* a new snapshot's, typed */
static CTUI_ENTRY g_snap_entry = {.buf = g_snap_name,
                                  .cap = sizeof g_snap_name,
                                  .placeholder = "its name"};

/* --- the details pane's content --- */

static void details_load(int force) {
  CTUI_WM_VM *vm = ctui_wm_vms_selected();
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
  CTUI_WM_VM *vm = ctui_wm_vms_selected();
  snprintf(g_sel_uuid, sizeof g_sel_uuid, "%s", vm ? vm->uuid : "");
}

static void snaps_load(void);

/* the left pane's widget shows the page's table (or the form) */
void ctui_wm_vms_table_bind(void) {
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

void ctui_wm_vms_page_refresh(void) {
  if (ctui_wm_vms_refresh(&g_v) == 0) {
    table_sync();
    details_load(1);
    if (g_page == PAGE_VMS && g_view == VIEW_SNAPS) {
      snaps_load();
    }
  }
  if (g_page == PAGE_NETS && ctui_wm_vms_refresh_nets(&g_v) == 0) {
    ctui_wm_vms_nets_sync();
  }
  if (g_page == PAGE_POOLS && ctui_wm_vms_refresh_pools(&g_v) == 0) {
    ctui_wm_vms_pools_sync();
  }
}

void ctui_wm_vms_select_moved(void) {
  CTUI_WM_VM *vm = ctui_wm_vms_selected();
  snprintf(g_sel_uuid, sizeof g_sel_uuid, "%s", vm ? vm->uuid : "");
  details_load(0);
}

int ctui_wm_vms_on_stats(CTUI_WIDGET *self, CTUI_EVENT *ev) {
  (void)self;
  (void)ev;
  if (!g_v.conn) {
    return 0;
  }
  int any = 0;
  for (int i = 0; i < g_v.count; i++) {
    any |= ctui_wm_vms_active(&g_v.vms[i]);
  }
  if (!any) {
    return 0;
  }
  ctui_wm_vms_stats(&g_v, ctui_wm_vms_now_ms());
  CTUI_WM_VM *vm = ctui_wm_vms_selected();
  if (vm && ctui_wm_vms_running(vm) && ++g_ticks % DETAILS_EVERY == 0) {
    details_load(1); /* a fresh guest's address shows up late */
  }
  return 1;
}

static int on_retry(CTUI_WIDGET *self, CTUI_EVENT *ev) {
  (void)self;
  (void)ev;
  ctui_wm_vms_connect_now();
  return 1;
}

void ctui_wm_vms_connect_now(void) {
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
    ctui_wm_vms_stats(&g_v, ctui_wm_vms_now_ms());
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
    ctui_wm_vms_status(1, "lost the connection to libvirt: reconnecting");
    ctui_wm_vms_connect_now();
  } else if (g_v.changed) {
    ctui_wm_vms_page_refresh();
  }
  return 1;
}

void ctui_wm_vms_notify(void *ctx) {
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
    if (j->action == CTUI_WM_VMS_DEFINE ||
        j->action == CTUI_WM_VMS_NET_DEFINE ||
        j->action == CTUI_WM_VMS_POOL_DEFINE) {
      edit_done(j);
    } else if (j->err[0] && (j->action == CTUI_WM_VMS_VOL_CREATE ||
                             j->action == CTUI_WM_VMS_VOL_DELETE)) {
      ctui_wm_vms_status(1, "can't %s %s: %s",
                         j->action == CTUI_WM_VMS_VOL_CREATE ? "create volume"
                                                             : "delete volume",
                         j->snap, j->err);
    } else if (j->action == CTUI_WM_VMS_VOL_CREATE ||
               j->action == CTUI_WM_VMS_VOL_DELETE) {
      ctui_wm_vms_status(0, "%s: volume %s %s", j->name, j->snap,
                         j->action == CTUI_WM_VMS_VOL_CREATE ? "created"
                                                             : "deleted");
    } else if (!j->err[0] && (j->action == CTUI_WM_VMS_NET_CREATE ||
                              j->action == CTUI_WM_VMS_POOL_CREATE)) {
      ctui_wm_vms_status(0, "%s created, running, starting with the host",
                         j->name);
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
      ctui_wm_vms_status(0, "%s deleted", j->name);
    } else if (j->action == CTUI_WM_VMS_INSTALL) {
      ctui_wm_vms_new_done(j);
      continue; /* it refreshed */
    } else if (j->err[0]) {
      ctui_wm_vms_status(1, "can't %s %s: %s",
                         ctui_wm_vms_action_name(j->action), j->name, j->err);
    } else if (j->action == CTUI_WM_VMS_SHUTDOWN) {
      ctui_wm_vms_status(0, "%s is shutting down", j->name);
    } else if (j->action == CTUI_WM_VMS_REBOOT) {
      ctui_wm_vms_status(0, "%s is rebooting", j->name);
    } else if (j->action == CTUI_WM_VMS_SNAP_TAKE) {
      ctui_wm_vms_status(0, "%s: took snapshot %s", j->name, j->snap);
      snprintf(g_snap_sel, sizeof g_snap_sel, "%s", j->snap);
    } else if (j->action == CTUI_WM_VMS_SNAP_REVERT) {
      ctui_wm_vms_status(0, "%s is back at %s", j->name, j->snap);
    } else if (j->action == CTUI_WM_VMS_SNAP_DELETE ||
               j->action == CTUI_WM_VMS_SNAP_DELETE_TREE) {
      ctui_wm_vms_status(0, "%s: deleted %s%s", j->name, j->snap,
                         j->action == CTUI_WM_VMS_SNAP_DELETE_TREE
                             ? " and what came after"
                             : "");
    }
    /* autostart and snapshots send no event; the rest are here already */
    ctui_wm_vms_page_refresh();
    if (g_oview == OVIEW_VOLS) {
      ctui_wm_vms_vols_load();
    }
  }
  return 1;
}

/* a free job slot, or -1 */
int ctui_wm_vms_job_slot(void) {
  for (int i = 0; i < JOBS; i++) {
    if (g_jobs[i].pid <= 0) {
      return i;
    }
  }
  return -1;
}

void ctui_wm_vms_job_watch(int slot) {
  g_job_watch[slot] =
      ctui_io_watch(g_jobs[slot].fd, CTUI_IO_READ, &g_status_w, on_job);
  g_status[0] = '\0';
}

/* a on the domain / network / pool uuid (named name) in a child, with its
 * argument (virt.h); snap names the snapshot for messages. 0, or -1 (said
 * in the status line) */
int ctui_wm_vms_job_go(const char *uuid, const char *name, CTUI_WM_VMS_ACTION a,
                       const char *arg, const char *snap) {
  if (ctui_wm_vms_job_for(uuid)) {
    ctui_wm_vms_status(1, "%s is busy: wait for it", name);
    return -1;
  }
  int slot = ctui_wm_vms_job_slot();
  if (slot < 0 || ctui_wm_vms_job_start(&g_jobs[slot], g_v.uri, uuid, name,
                                        a, arg, snap) != 0) {
    ctui_wm_vms_status(1, "can't %s %s: no helper process",
                       ctui_wm_vms_action_name(a), name);
    return -1;
  }
  ctui_wm_vms_job_watch(slot);
  return 0;
}

static int act_arg(CTUI_WM_VM *vm, CTUI_WM_VMS_ACTION a, const char *arg,
                   const char *snap) {
  return ctui_wm_vms_job_go(vm->uuid, vm->name, a, arg, snap);
}

void ctui_wm_vms_act(CTUI_WM_VM *vm, CTUI_WM_VMS_ACTION a) {
  act_arg(vm, a, NULL, NULL);
}

void ctui_wm_vms_view(CTUI_WM_VM *vm) {
  details_load(0);
  if (!g_viewer[0]) {
    ctui_wm_vms_status(
        1, "no viewer: install virt-viewer, or set \"vms\": {\"viewers\"} "
           "in the config");
    return;
  }
  if (ctui_wm_vms_spawn(g_viewer) != 0) {
    ctui_wm_vms_status(1, "can't start the viewer");
    return;
  }
  char prog[64];
  snprintf(prog, sizeof prog, "%.*s", (int)strcspn(g_viewer, " "), g_viewer);
  ctui_wm_vms_status(0, "%s: opened in %s", vm->name, prog);
}

void ctui_wm_vms_dialog_open(int mode, const char *uuid, int focus) {
  g_dlg_mode = mode;
  snprintf(g_dlg_uuid, sizeof g_dlg_uuid, "%s", uuid);
  g_dlg.title = g_dlg_title;
  g_dlg.text = g_dlg_text[0] ? g_dlg_text : NULL;
  g_dlg.entry = mode == DLG_SNAP_TAKE ? &g_snap_entry : NULL;
  g_dlg.focus = focus;
  g_dlg.open = 1;
}

void ctui_wm_vms_destroy_ask(CTUI_WM_VM *vm) {
  snprintf(g_dlg_title, sizeof g_dlg_title, "Force %s off?", vm->name);
  snprintf(g_dlg_text, sizeof g_dlg_text,
           "Like pulling its plug: what it hasn't saved is lost. \"Shut "
           "down\" asks it to stop by itself.");
  g_dlg.buttons[0] = "Force off";
  g_dlg.buttons[1] = "Cancel";
  g_dlg.button_count = 2;
  g_dlg.width = 0;
  ctui_wm_vms_dialog_open(DLG_DESTROY, vm->uuid, 1); /* Enter doesn't pull it */
}

void ctui_wm_vms_menu_add(const char *label, int action) {
  g_dlg.buttons[g_dlg.button_count] = label;
  g_menu[g_dlg.button_count++] = action;
}

/* --- snapshots --- */

CTUI_WM_VMS_SNAP *ctui_wm_vms_snap_selected(void) {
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
CTUI_WM_VM *ctui_wm_vms_snap_vm(void) {
  int i = ctui_wm_vms_find(&g_v, g_snap_uuid);
  return i >= 0 ? &g_v.vms[i] : NULL;
}

void ctui_wm_vms_snaps_close(void) {
  g_view = VIEW_VMS;
  ctui_wm_vms_table_bind();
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
    ctui_wm_vms_snaps_close();
    ctui_wm_vms_status(1, "its machine is gone");
    return;
  }
  CTUI_WM_VMS_SNAP *s = NULL;
  int n = ctui_wm_vms_snapshots(&g_v, i, &s);
  if (n < 0) {
    ctui_wm_vms_status(1, "%s", g_v.error);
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
  CTUI_WM_VMS_SNAP *sel = ctui_wm_vms_snap_selected();
  snprintf(g_snap_sel, sizeof g_snap_sel, "%s", sel ? sel->name : "");
}

void ctui_wm_vms_snaps_open(CTUI_WM_VM *vm) {
  snprintf(g_snap_uuid, sizeof g_snap_uuid, "%s", vm->uuid);
  g_view = VIEW_SNAPS;
  ctui_wm_vms_table_bind();
  g_snap_sel[0] = '\0';
  g_snap_table.selected = 0;
  g_snap_table.scroll = 0;
  snaps_load();
}

void ctui_wm_vms_snap_take_ask(CTUI_WM_VM *vm) {
  if (ctui_wm_vms_job_for(vm->uuid)) {
    ctui_wm_vms_status(1, "%s is busy: wait for it", vm->name);
    return;
  }
  char name[64];
  time_t t = time(NULL);
  struct tm tm;
  strftime(name, sizeof name, "%Y-%m-%d_%H-%M-%S", localtime_r(&t, &tm));
  ctui_entry_set(&g_snap_entry, name);
  snprintf(g_dlg_title, sizeof g_dlg_title, "Snapshot of %s", vm->name);
  snprintf(g_dlg_text, sizeof g_dlg_text, "%s",
           ctui_wm_vms_active(vm)
               ? "Its disks and memory as they are now: it pauses "
                 "while its memory is written."
               : "Its disks as they are now.");
  g_dlg.buttons[0] = "Take";
  g_dlg.buttons[1] = "Cancel";
  g_dlg.button_count = 2;
  g_dlg.width = 56;
  ctui_wm_vms_dialog_open(DLG_SNAP_TAKE, vm->uuid, 0);
}

static void snap_take(CTUI_WM_VM *vm) {
  if (!g_snap_name[0] || strchr(g_snap_name, '/')) {
    ctui_wm_vms_status(1, "a snapshot needs a name, without \"/\"");
    return;
  }
  char xml[1024];
  if (ctui_wm_vms_snap_xml(g_snap_name, NULL, xml, sizeof xml) != 0) {
    ctui_wm_vms_status(1, "that name is too long");
    return;
  }
  act_arg(vm, CTUI_WM_VMS_SNAP_TAKE, xml, g_snap_name);
}

void ctui_wm_vms_snap_revert_ask(CTUI_WM_VM *vm, const CTUI_WM_VMS_SNAP *sn) {
  int live = strcmp(sn->memory, "no") && sn->memory[0] &&
             strcmp(sn->state, "shutoff");
  snprintf(g_dlg_title, sizeof g_dlg_title, "Revert %s to %s?", vm->name,
           sn->name);
  snprintf(g_dlg_text, sizeof g_dlg_text,
           "What it is now is lost: its disks%s as they are. It comes back "
           "%s. Take a snapshot first to keep the present.",
           ctui_wm_vms_active(vm) ? " and memory" : "",
           live ? "running, as it was then" : "shut off");
  g_dlg.buttons[0] = "Revert";
  g_dlg.buttons[1] = "Cancel";
  g_dlg.button_count = 2;
  g_dlg.width = 0;
  snprintf(g_dlg_snap, sizeof g_dlg_snap, "%s", sn->name);
  ctui_wm_vms_dialog_open(DLG_SNAP_REVERT, vm->uuid, 1);
}

void ctui_wm_vms_snap_delete_ask(CTUI_WM_VM *vm, const CTUI_WM_VMS_SNAP *sn) {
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
  ctui_wm_vms_menu_add("Delete", CTUI_WM_VMS_SNAP_DELETE);
  if (sn->children) {
    ctui_wm_vms_menu_add("With what came after", ACT_DELETE_TREE);
  }
  ctui_wm_vms_menu_add("Cancel", ACT_CANCEL);
  g_dlg.width = 0;
  snprintf(g_dlg_snap, sizeof g_dlg_snap, "%s", sn->name);
  ctui_wm_vms_dialog_open(DLG_SNAP_DELETE, vm->uuid, g_dlg.button_count - 1);
}

void ctui_wm_vms_snap_menu_open(CTUI_WM_VM *vm) {
  CTUI_WM_VMS_SNAP *sn = ctui_wm_vms_snap_selected();
  snprintf(g_dlg_title, sizeof g_dlg_title, "%s \xc2\xb7 %s", vm->name,
           sn ? sn->name : "snapshots");
  g_dlg_text[0] = '\0';
  g_dlg.button_count = 0;
  if (sn) {
    ctui_wm_vms_menu_add("Revert to it", CTUI_WM_VMS_SNAP_REVERT);
    ctui_wm_vms_menu_add("Delete", CTUI_WM_VMS_SNAP_DELETE);
  }
  ctui_wm_vms_menu_add("Take a snapshot", ACT_SNAP_TAKE);
  ctui_wm_vms_menu_add("Back", ACT_BACK);
  ctui_wm_vms_menu_add("Cancel", ACT_CANCEL);
  g_dlg.width = 64;
  snprintf(g_dlg_snap, sizeof g_dlg_snap, "%s", sn ? sn->name : "");
  ctui_wm_vms_dialog_open(DLG_SNAP_MENU, vm->uuid, 0);
}

/* --- the XML in $EDITOR (virsh edit) --- */

void ctui_wm_vms_edit_clear(void) {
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
    ctui_wm_vms_status(1, "the editor %s (%d): %s's XML left as it was",
                       rc < 0 ? "didn't start" : "gave up", rc, g_edit.name);
    ctui_wm_vms_edit_clear();
    return;
  }
  char *xml = slurp(g_edit.path);
  if (!xml) {
    ctui_wm_vms_status(1, "can't read %s back: %s", g_edit.path,
                       strerror(errno));
    ctui_wm_vms_edit_clear();
    return;
  }
  if (!strcmp(xml, g_edit.orig)) {
    ctui_wm_vms_status(0, "%s: no changes", g_edit.name);
    free(xml);
    ctui_wm_vms_edit_clear();
    return;
  }
  int i = g_edit.kind == EDIT_DOMAIN ? ctui_wm_vms_find(&g_v, g_edit.uuid) : 0;
  rc = i < 0 ? -1
       : g_edit.kind == EDIT_DOMAIN
           ? act_arg(&g_v.vms[i], CTUI_WM_VMS_DEFINE, xml, NULL)
           : ctui_wm_vms_job_go(g_edit.uuid, g_edit.name,
                                g_edit.kind == EDIT_NET
                                    ? CTUI_WM_VMS_NET_DEFINE
                                    : CTUI_WM_VMS_POOL_DEFINE,
                                xml, NULL);
  if (rc != 0) {
    ctui_wm_vms_status(1, "can't save %s's XML now: your changes are in %s",
                       g_edit.name, g_edit.path);
    g_edit.path[0] = '\0'; /* kept for them */
    ctui_wm_vms_edit_clear();
  }
  free(xml);
}

void ctui_wm_vms_edit_start(CTUI_WM_VM *vm) {
  if (g_edit.path[0]) {
    ctui_wm_vms_status(1, "%s's XML is still being saved", g_edit.name);
    return;
  }
  if (!vm->persistent) {
    ctui_wm_vms_status(1, "%s is transient: it has no XML kept to edit",
                       vm->name);
    return;
  }
  if (ctui_wm_vms_job_for(vm->uuid)) {
    ctui_wm_vms_status(1, "%s is busy: wait for it", vm->name);
    return;
  }
  char *xml = ctui_wm_vms_xml(&g_v, (int)(vm - g_v.vms));
  if (!xml) {
    ctui_wm_vms_status(1, "%s", g_v.error);
    return;
  }
  ctui_wm_vms_edit_begin(EDIT_DOMAIN, vm->uuid, vm->name, xml);
}

/* xml (malloc'd, taken over) into a file of ours, then the editor on it */
void ctui_wm_vms_edit_begin(int kind, const char *uuid, const char *name,
                            char *xml) {
  if (g_edit.path[0]) {
    ctui_wm_vms_status(1, "%s's XML is still being saved", g_edit.name);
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
    ctui_wm_vms_status(1, "can't write %s: %s", g_edit.path, strerror(errno));
    if (fd < 0) {
      g_edit.path[0] = '\0';
    }
    free(xml);
    ctui_wm_vms_edit_clear();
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
    int on = (i >= 0 && ctui_wm_vms_active(&g_v.vms[i])) ||
             (n >= 0 && g_v.nets[n].active) || (p >= 0 && g_v.pools[p].active);
    ctui_wm_vms_status(0, "%s: XML saved%s", j->name,
                       on ? " (in effect from its next start)" : "");
    ctui_wm_vms_edit_clear();
    return;
  }
  snprintf(g_dlg_title, sizeof g_dlg_title, "%s's XML wasn't saved",
           j->name);
  snprintf(g_dlg_text, sizeof g_dlg_text, "%s", j->err);
  g_dlg.buttons[0] = "Edit again";
  g_dlg.buttons[1] = "Discard";
  g_dlg.button_count = 2;
  g_dlg.width = 64;
  ctui_wm_vms_dialog_open(DLG_EDIT_FAILED, j->uuid, 0);
}

/* --- the menus --- */

/* a machine's menu: what fits its state, the rest under "More" (one row
 * of at most CTUI_DIALOG_MAX_BUTTONS) */
void ctui_wm_vms_menu_open(CTUI_WM_VM *vm) {
  snprintf(g_dlg_title, sizeof g_dlg_title, "%s \xc2\xb7 %s", vm->name,
           ctui_wm_vms_state_name(vm->state));
  g_dlg_text[0] = '\0';
  g_dlg.button_count = 0;
  if (ctui_wm_vms_running(vm)) {
    ctui_wm_vms_menu_add("View", ACT_VIEW);
    ctui_wm_vms_menu_add("Shut down", CTUI_WM_VMS_SHUTDOWN);
    ctui_wm_vms_menu_add("Reboot", CTUI_WM_VMS_REBOOT);
    ctui_wm_vms_menu_add("Pause", CTUI_WM_VMS_SUSPEND);
    ctui_wm_vms_menu_add("Force off", CTUI_WM_VMS_DESTROY);
    /* no room for Cancel: Esc */
    ctui_wm_vms_menu_add("More\xe2\x80\xa6", ACT_MORE);
  } else {
    if (vm->state == VIR_DOMAIN_PAUSED) {
      ctui_wm_vms_menu_add("Resume", CTUI_WM_VMS_RESUME);
    } else if (!ctui_wm_vms_active(vm)) {
      ctui_wm_vms_menu_add("Start", CTUI_WM_VMS_START);
    }
    ctui_wm_vms_menu_add("View", ACT_VIEW);
    if (ctui_wm_vms_active(vm)) {
      ctui_wm_vms_menu_add("Force off", CTUI_WM_VMS_DESTROY);
    }
    ctui_wm_vms_menu_add("More\xe2\x80\xa6", ACT_MORE);
    ctui_wm_vms_menu_add("Cancel", ACT_CANCEL);
  }
  g_dlg.width = 72;
  ctui_wm_vms_dialog_open(DLG_MENU, vm->uuid, 0);
}

static void more_open(CTUI_WM_VM *vm) {
  g_dlg.button_count = 0;
  ctui_wm_vms_menu_add("Snapshots", ACT_SNAPS);
  ctui_wm_vms_menu_add("New machine", ACT_NEW);
  if (vm->persistent) {
    ctui_wm_vms_menu_add("Edit XML", ACT_EDIT);
    ctui_wm_vms_menu_add(vm->autostart ? "Autostart off" : "Autostart on",
                         vm->autostart ? CTUI_WM_VMS_AUTOSTART_OFF
                                       : CTUI_WM_VMS_AUTOSTART_ON);
  }
  ctui_wm_vms_menu_add("Cancel", ACT_CANCEL);
  g_dlg.width = 64;
  ctui_wm_vms_dialog_open(DLG_MORE, vm->uuid, 0);
}

void ctui_wm_vms_dialog_done(int pick) {
  if (g_dlg_mode == DLG_OBJ_MENU || g_dlg_mode == DLG_OBJ_STOP ||
      g_dlg_mode == DLG_OBJ_DELETE || g_dlg_mode == DLG_VOL_DELETE) {
    ctui_wm_vms_obj_dialog_done(pick);
    return;
  }
  if (g_dlg_mode == DLG_EDIT_FAILED) {
    if (pick == 0) {
      edit_run();
    } else {
      ctui_wm_vms_status(0, "%s: changes dropped", g_edit.name);
      ctui_wm_vms_edit_clear();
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
      ctui_wm_vms_act(vm, CTUI_WM_VMS_DESTROY);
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
      ctui_wm_vms_snap_revert_ask(vm, sn);
    } else if (a == CTUI_WM_VMS_SNAP_DELETE && sn) {
      ctui_wm_vms_snap_delete_ask(vm, sn);
    } else if (a == ACT_SNAP_TAKE) {
      ctui_wm_vms_snap_take_ask(vm);
    } else if (a == ACT_BACK) {
      ctui_wm_vms_snaps_close();
    }
    return;
  }
  if (a == ACT_VIEW) {
    ctui_wm_vms_view(vm);
  } else if (a == CTUI_WM_VMS_DESTROY) {
    ctui_wm_vms_destroy_ask(vm);
  } else if (a == ACT_MORE) {
    more_open(vm);
  } else if (a == ACT_SNAPS) {
    ctui_wm_vms_snaps_open(vm);
  } else if (a == ACT_NEW) {
    ctui_wm_vms_new_open();
  } else if (a == ACT_EDIT) {
    ctui_wm_vms_edit_start(vm);
  } else if (a != ACT_CANCEL) {
    ctui_wm_vms_act(vm, (CTUI_WM_VMS_ACTION)a);
  }
}
