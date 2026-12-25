/* ctui-vms: the machines' list and details pane, the jobs (virt.h),
 * the actions, snapshots, the XML in $EDITOR, the menus */
#define _GNU_SOURCE

#include "base/fileread.h"
#include "vms_internal.h"

#include "viewer.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

/* --- the details pane's content --- */

static void details_load(VMS_UI *ui, int force) {
  CTUI_WM_VM *vm = ctui_wm_vms_selected(ui);
  if (!vm) {
    ui->det_uuid[0] = '\0';
    return;
  }

  if (!force && !strcmp(ui->det_uuid, vm->uuid)) {
    return;
  }

  snprintf(ui->det_uuid, sizeof ui->det_uuid, "%s", vm->uuid);
  ctui_wm_vms_details(&ui->v, ui->table.selected, &ui->det);
  const CTUI_JSON *viewers =
      ctui_json_get(ui->cfg ? ui->cfg->vms : NULL, "viewers");

  if (ctui_wm_vms_viewer(viewers, vm->name, vm->uuid, ui->v.uri,
                         ui->det.looking_glass, getenv("PATH"), ui->viewer,
                         sizeof ui->viewer) != 0) {
    ui->viewer[0] = '\0';
  }
}

/* --- the list --- */

static void table_sync(VMS_UI *ui) {
  ui->table.count = ui->v.count;
  int at = ui->sel_uuid[0] ? ctui_wm_vms_find(&ui->v, ui->sel_uuid) : -1;
  ctui_table_select(&ui->table, at >= 0 ? at : ui->table.selected);
  CTUI_WM_VM *vm = ctui_wm_vms_selected(ui);

  snprintf(ui->sel_uuid, sizeof ui->sel_uuid, "%s", vm ? vm->uuid : "");
}

static void snaps_load(VMS_UI *ui);

/* the left pane's widget shows the page's table (or the form) */
void ctui_wm_vms_table_bind(VMS_UI *ui) {
  void *data = ui->page != PAGE_VMS && ui->oview == OVIEW_FORM
                   ? (void *)&ui->oform.form
               : ui->page == PAGE_POOLS && ui->oview == OVIEW_VOLS
                   ? (void *)&ui->vol.table
               : ui->page == PAGE_NETS  ? (void *)&ui->net.table
               : ui->page == PAGE_POOLS ? (void *)&ui->pool.table
               : ui->view == VIEW_SNAPS ? (void *)&ui->snap.table
               : ui->view == VIEW_NEW   ? (void *)&ui->inst.form
                                        : (void *)&ui->table;
  ui->table_w.widget_data = data;
}

void ctui_wm_vms_page_refresh(VMS_UI *ui) {
  if (ctui_wm_vms_refresh(&ui->v) == 0) {
    table_sync(ui);
    details_load(ui, 1);

    if (ui->page == PAGE_VMS && ui->view == VIEW_SNAPS) {
      snaps_load(ui);
    }
  }

  if (ui->page == PAGE_NETS && ctui_wm_vms_refresh_nets(&ui->v) == 0) {
    ctui_wm_vms_nets_sync(ui);
  }

  if (ui->page == PAGE_POOLS && ctui_wm_vms_refresh_pools(&ui->v) == 0) {
    ctui_wm_vms_pools_sync(ui);
  }
}

void ctui_wm_vms_select_moved(VMS_UI *ui) {
  CTUI_WM_VM *vm = ctui_wm_vms_selected(ui);
  snprintf(ui->sel_uuid, sizeof ui->sel_uuid, "%s", vm ? vm->uuid : "");
  details_load(ui, 0);
}

int ctui_wm_vms_on_stats(CTUI_WIDGET *self, CTUI_EVENT *event) {
  VMS_UI *ui = self->widget_data;
  (void)event;

  if (!ui->v.conn) {
    return 0;
  }

  int any = 0;
  for (int i = 0; i < ui->v.count; i++) {
    any |= ctui_wm_vms_active(&ui->v.vms[i]);
  }

  if (!any) {
    return 0;
  }

  ctui_wm_vms_stats(&ui->v, ctui_wm_vms_now_ms());
  CTUI_WM_VM *vm = ctui_wm_vms_selected(ui);

  if (vm && ctui_wm_vms_running(vm) && ++ui->ticks % DETAILS_EVERY == 0) {
    details_load(ui, 1); /* a fresh guest's address shows up late */
  }

  return 1;
}

static int on_retry(CTUI_WIDGET *self, CTUI_EVENT *event) {
  VMS_UI *ui = self->widget_data;
  (void)event;
  ctui_wm_vms_connect_now(ui);

  return 1;
}

void ctui_wm_vms_connect_now(VMS_UI *ui) {
  if (ui->v.conn) {
    ctui_wm_vms_close(&ui->v);
  }

  ui->det_uuid[0] = '\0';
  if (ctui_wm_vms_open(&ui->v, ui->uri) == 0 &&
      ctui_wm_vms_refresh(&ui->v) == 0) {
    if (ui->retry) {
      ctui_timer_cancel(ui->retry);
      ui->retry = NULL;
    }

    table_sync(ui);
    details_load(ui, 1);
    ctui_wm_vms_stats(&ui->v, ctui_wm_vms_now_ms());

    return;
  }

  ctui_wm_vms_close(&ui->v);
  table_sync(ui);

  if (!ui->retry) {
    ui->retry = ctui_timer_register(RETRY_MS, &ui->header_w, on_retry);
  }
}

/* an event or the connection closing, noted inside libvirt's dispatch:
 * acted on from the loop, right after */
static int on_soon(CTUI_WIDGET *self, CTUI_EVENT *event) {
  VMS_UI *ui = self->widget_data;
  (void)event;
  ctui_timer_cancel(ui->soon);
  ui->soon = NULL;

  if (ui->v.lost) {
    ctui_wm_vms_status(ui, 1, "lost the connection to libvirt: reconnecting");
    ctui_wm_vms_connect_now(ui);
  }

  else if (ui->v.changed) {
    ctui_wm_vms_page_refresh(ui);
  }

  return 1;
}

void ctui_wm_vms_notify(void *ctx) {
  VMS_UI *ui = ctx;
  if (!ui->soon) {
    ui->soon = ctui_timer_register(0, &ui->header_w, on_soon);
  }
}

/* --- actions --- */

static void edit_done(VMS_UI *ui, const CTUI_WM_VMS_JOB *j);

static int on_job(CTUI_WIDGET *self, CTUI_EVENT *event) {
  VMS_UI *ui = self->widget_data;
  const CTUI_IO_EVENT_DATA *io = event->event_data;

  for (int i = 0; i < JOBS; i++) {
    CTUI_WM_VMS_JOB *j = &ui->jobs[i];
    if (j->pid <= 0 || j->fd != io->fd || !ctui_wm_vms_job_read(j)) {
      continue;
    }

    ctui_io_unwatch(ui->job_watch[i]);
    ui->job_watch[i] = NULL;
    j->pid = 0;

    if (j->action == CTUI_WM_VMS_DEFINE ||
        j->action == CTUI_WM_VMS_NET_DEFINE ||
        j->action == CTUI_WM_VMS_POOL_DEFINE) {
      edit_done(ui, j);
    }

    else if (j->err[0] && (j->action == CTUI_WM_VMS_VOL_CREATE ||
                           j->action == CTUI_WM_VMS_VOL_DELETE)) {
      ctui_wm_vms_status(ui, 1, "can't %s %s: %s",
                         j->action == CTUI_WM_VMS_VOL_CREATE ? "create volume"
                                                             : "delete volume",
                         j->snap, j->err);
    }

    else if (j->action == CTUI_WM_VMS_VOL_CREATE ||
             j->action == CTUI_WM_VMS_VOL_DELETE) {
      ctui_wm_vms_status(ui, 0, "%s: volume %s %s", j->name, j->snap,
                         j->action == CTUI_WM_VMS_VOL_CREATE ? "created"
                                                             : "deleted");
    }

    else if (!j->err[0] && (j->action == CTUI_WM_VMS_NET_CREATE ||
                            j->action == CTUI_WM_VMS_POOL_CREATE)) {
      ctui_wm_vms_status(ui, 0, "%s created, running, starting with the host",
                         j->name);
      /* selected once the lists are read again (by its name: no uuid
       * yet when it was asked for) */
      int net = j->action == CTUI_WM_VMS_NET_CREATE;

      net ? ctui_wm_vms_refresh_nets(&ui->v)
          : ctui_wm_vms_refresh_pools(&ui->v);
      for (int k = 0; k < (net ? ui->v.net_count : ui->v.pool_count); k++) {
        const char *name = net ? ui->v.nets[k].info.name : ui->v.pools[k].name;
        if (!strcmp(name, j->name)) {
          snprintf(net ? ui->net.sel : ui->pool.sel, VIR_UUID_STRING_BUFLEN,
                   "%s", net ? ui->v.nets[k].uuid : ui->v.pools[k].uuid);
        }
      }
    }

    else if (!j->err[0] && (j->action == CTUI_WM_VMS_NET_UNDEFINE ||
                            j->action == CTUI_WM_VMS_POOL_UNDEFINE)) {
      ctui_wm_vms_status(ui, 0, "%s deleted", j->name);
    }

    else if (j->action == CTUI_WM_VMS_INSTALL) {
      ctui_wm_vms_new_done(ui, j);
      continue; /* it refreshed */
    }

    else if (j->err[0]) {
      ctui_wm_vms_status(ui, 1, "can't %s %s: %s",
                         ctui_wm_vms_action_name(j->action), j->name, j->err);
    }

    else if (j->action == CTUI_WM_VMS_SHUTDOWN) {
      ctui_wm_vms_status(ui, 0, "%s is shutting down", j->name);
    }

    else if (j->action == CTUI_WM_VMS_REBOOT) {
      ctui_wm_vms_status(ui, 0, "%s is rebooting", j->name);
    }

    else if (j->action == CTUI_WM_VMS_SNAP_TAKE) {
      ctui_wm_vms_status(ui, 0, "%s: took snapshot %s", j->name, j->snap);
      snprintf(ui->snap.sel, sizeof ui->snap.sel, "%s", j->snap);
    }

    else if (j->action == CTUI_WM_VMS_SNAP_REVERT) {
      ctui_wm_vms_status(ui, 0, "%s is back at %s", j->name, j->snap);
    }

    else if (j->action == CTUI_WM_VMS_SNAP_DELETE ||
             j->action == CTUI_WM_VMS_SNAP_DELETE_TREE) {
      ctui_wm_vms_status(ui, 0, "%s: deleted %s%s", j->name, j->snap,
                         j->action == CTUI_WM_VMS_SNAP_DELETE_TREE
                             ? " and what came after"
                             : "");
    }

    /* autostart and snapshots send no event; the rest are here already */
    ctui_wm_vms_page_refresh(ui);
    if (ui->oview == OVIEW_VOLS) {
      ctui_wm_vms_vols_load(ui);
    }
  }

  return 1;
}

/* a free job slot, or -1 */
int ctui_wm_vms_job_slot(VMS_UI *ui) {
  for (int i = 0; i < JOBS; i++) {
    if (ui->jobs[i].pid <= 0) {
      return i;
    }
  }

  return -1;
}

void ctui_wm_vms_job_watch(VMS_UI *ui, int slot) {
  ui->job_watch[slot] =
      ctui_io_watch(ui->jobs[slot].fd, CTUI_IO_READ, &ui->status_w, on_job);
  ui->status[0] = '\0';
}

/* a on the domain / network / pool uuid (named name) in a child, with its
 * argument (virt.h); snap names the snapshot for messages. 0, or -1 (said
 * in the status line) */
int ctui_wm_vms_job_go(VMS_UI *ui, const char *uuid, const char *name,
                       CTUI_WM_VMS_ACTION action, const char *arg,
                       const char *snap) {
  if (ctui_wm_vms_job_for(ui, uuid)) {
    ctui_wm_vms_status(ui, 1, "%s is busy: wait for it", name);
    return -1;
  }

  int slot = ctui_wm_vms_job_slot(ui);
  if (slot < 0 || ctui_wm_vms_job_start(&ui->jobs[slot], ui->v.uri, uuid, name,
                                        action, arg, snap) != 0) {
    ctui_wm_vms_status(ui, 1, "can't %s %s: no helper process",
                       ctui_wm_vms_action_name(action), name);
    return -1;
  }

  ctui_wm_vms_job_watch(ui, slot);
  return 0;
}

static int act_arg(VMS_UI *ui, CTUI_WM_VM *vm, CTUI_WM_VMS_ACTION action,
                   const char *arg, const char *snap) {
  return ctui_wm_vms_job_go(ui, vm->uuid, vm->name, action, arg, snap);
}

void ctui_wm_vms_act(VMS_UI *ui, CTUI_WM_VM *vm, CTUI_WM_VMS_ACTION action) {
  act_arg(ui, vm, action, NULL, NULL);
}

void ctui_wm_vms_view(VMS_UI *ui, CTUI_WM_VM *vm) {
  details_load(ui, 0);
  if (!ui->viewer[0]) {
    ctui_wm_vms_status(
        ui, 1,
        "no viewer: install virt-viewer, or set \"vms\": {\"viewers\"} "
        "in the config");
    return;
  }

  if (ctui_wm_vms_spawn(ui->viewer) != 0) {
    ctui_wm_vms_status(ui, 1, "can't start the viewer");
    return;
  }

  char prog[64];
  snprintf(prog, sizeof prog, "%.*s", (int)strcspn(ui->viewer, " "),
           ui->viewer);
  ctui_wm_vms_status(ui, 0, "%s: opened in %s", vm->name, prog);
}

void ctui_wm_vms_dialog_open(VMS_UI *ui, int mode, const char *uuid,
                             int focus) {
  ui->dlg.mode = mode;
  snprintf(ui->dlg.uuid, sizeof ui->dlg.uuid, "%s", uuid);
  ui->dlg.box.title = ui->dlg.title;
  ui->dlg.box.text = ui->dlg.text[0] ? ui->dlg.text : NULL;
  ui->dlg.box.entry = mode == DLG_SNAP_TAKE ? &ui->snap.entry : NULL;
  ui->dlg.box.focus = focus;
  ui->dlg.box.open = 1;
}

void ctui_wm_vms_destroy_ask(VMS_UI *ui, CTUI_WM_VM *vm) {
  snprintf(ui->dlg.title, sizeof ui->dlg.title, "Force %s off?", vm->name);
  snprintf(ui->dlg.text, sizeof ui->dlg.text,
           "Like pulling its plug: what it hasn't saved is lost. \"Shut "
           "down\" asks it to stop by itself.");
  ui->dlg.box.buttons[0] = "Force off";
  ui->dlg.box.buttons[1] = "Cancel";
  ui->dlg.box.button_count = 2;
  ui->dlg.box.width = 0;
  ctui_wm_vms_dialog_open(ui, DLG_DESTROY, vm->uuid,
                          1); /* Enter doesn't pull it */
}

void ctui_wm_vms_menu_add(VMS_UI *ui, const char *label, int action) {
  ui->dlg.box.buttons[ui->dlg.box.button_count] = label;
  ui->dlg.menu[ui->dlg.box.button_count++] = action;
}

/* --- snapshots --- */

CTUI_WM_VMS_SNAP *ctui_wm_vms_snap_selected(VMS_UI *ui) {
  return ui->view == VIEW_SNAPS && ui->snap.table.selected >= 0 &&
                 ui->snap.table.selected < ui->snap.count
             ? &ui->snap.list[ui->snap.table.selected]
             : NULL;
}

static CTUI_WM_VMS_SNAP *snap_find(VMS_UI *ui, const char *name) {
  for (int i = 0; i < ui->snap.count; i++) {
    if (!strcmp(ui->snap.list[i].name, name)) {
      return &ui->snap.list[i];
    }
  }

  return NULL;
}

/* the domain the snapshots view is about, or NULL */
CTUI_WM_VM *ctui_wm_vms_snap_vm(VMS_UI *ui) {
  int i = ctui_wm_vms_find(&ui->v, ui->snap.uuid);
  return i >= 0 ? &ui->v.vms[i] : NULL;
}

void ctui_wm_vms_snaps_close(VMS_UI *ui) {
  ui->view = VIEW_VMS;
  ctui_wm_vms_table_bind(ui);
  free(ui->snap.list);
  ui->snap.list = NULL;
  ui->snap.count = 0;
  ui->snap.table.count = 0;
  ui->snap.sel[0] = '\0';
}

/* (re)reads the view's snapshots, keeping the selected one (fresh: the
 * current one) */
static void snaps_load(VMS_UI *ui) {
  int i = ctui_wm_vms_find(&ui->v, ui->snap.uuid);
  if (i < 0) {
    ctui_wm_vms_snaps_close(ui);
    ctui_wm_vms_status(ui, 1, "its machine is gone");
    return;
  }

  CTUI_WM_VMS_SNAP *vms_snap = NULL;
  int total = ctui_wm_vms_snapshots(&ui->v, i, &vms_snap);

  if (total < 0) {
    ctui_wm_vms_status(ui, 1, "%s", ui->v.error);
    total = 0;
  }

  free(ui->snap.list);
  ui->snap.list = vms_snap;
  ui->snap.count = total;
  ui->snap.table.count = total;
  int at = -1;

  for (int k = 0; k < total && at < 0; k++) {
    at = (ui->snap.sel[0] ? !strcmp(vms_snap[k].name, ui->snap.sel)
                          : vms_snap[k].current)
             ? k
             : -1;
  }

  ctui_table_select(&ui->snap.table, at >= 0 ? at : ui->snap.table.selected);
  CTUI_WM_VMS_SNAP *sel = ctui_wm_vms_snap_selected(ui);

  snprintf(ui->snap.sel, sizeof ui->snap.sel, "%s", sel ? sel->name : "");
}

void ctui_wm_vms_snaps_open(VMS_UI *ui, CTUI_WM_VM *vm) {
  snprintf(ui->snap.uuid, sizeof ui->snap.uuid, "%s", vm->uuid);
  ui->view = VIEW_SNAPS;
  ctui_wm_vms_table_bind(ui);
  ui->snap.sel[0] = '\0';
  ui->snap.table.selected = 0;
  ui->snap.table.scroll = 0;
  snaps_load(ui);
}

void ctui_wm_vms_snap_take_ask(VMS_UI *ui, CTUI_WM_VM *vm) {
  if (ctui_wm_vms_job_for(ui, vm->uuid)) {
    ctui_wm_vms_status(ui, 1, "%s is busy: wait for it", vm->name);
    return;
  }

  char name[64];
  time_t when = time(NULL);
  struct tm tm;
  strftime(name, sizeof name, "%Y-%m-%d_%H-%M-%S", localtime_r(&when, &tm));
  ctui_entry_set(&ui->snap.entry, name);
  snprintf(ui->dlg.title, sizeof ui->dlg.title, "Snapshot of %s", vm->name);
  snprintf(ui->dlg.text, sizeof ui->dlg.text, "%s",
           ctui_wm_vms_active(vm)
               ? "Its disks and memory as they are now: it pauses "
                 "while its memory is written."
               : "Its disks as they are now.");
  ui->dlg.box.buttons[0] = "Take";
  ui->dlg.box.buttons[1] = "Cancel";
  ui->dlg.box.button_count = 2;
  ui->dlg.box.width = 56;
  ctui_wm_vms_dialog_open(ui, DLG_SNAP_TAKE, vm->uuid, 0);
}

static void snap_take(VMS_UI *ui, CTUI_WM_VM *vm) {
  if (!ui->snap.name[0] || strchr(ui->snap.name, '/')) {
    ctui_wm_vms_status(ui, 1, "a snapshot needs a name, without \"/\"");
    return;
  }

  char xml[1024];
  if (ctui_wm_vms_snap_xml(ui->snap.name, NULL, xml, sizeof xml) != 0) {
    ctui_wm_vms_status(ui, 1, "that name is too long");
    return;
  }

  act_arg(ui, vm, CTUI_WM_VMS_SNAP_TAKE, xml, ui->snap.name);
}

void ctui_wm_vms_snap_revert_ask(VMS_UI *ui, CTUI_WM_VM *vm,
                                 const CTUI_WM_VMS_SNAP *snap) {
  int live = strcmp(snap->memory, "no") && snap->memory[0] &&
             strcmp(snap->state, "shutoff");
  snprintf(ui->dlg.title, sizeof ui->dlg.title, "Revert %s to %s?", vm->name,
           snap->name);
  snprintf(ui->dlg.text, sizeof ui->dlg.text,
           "What it is now is lost: its disks%s as they are. It comes back "
           "%s. Take a snapshot first to keep the present.",
           ctui_wm_vms_active(vm) ? " and memory" : "",
           live ? "running, as it was then" : "shut off");
  ui->dlg.box.buttons[0] = "Revert";
  ui->dlg.box.buttons[1] = "Cancel";
  ui->dlg.box.button_count = 2;
  ui->dlg.box.width = 0;
  snprintf(ui->dlg.about, sizeof ui->dlg.about, "%s", snap->name);
  ctui_wm_vms_dialog_open(ui, DLG_SNAP_REVERT, vm->uuid, 1);
}

void ctui_wm_vms_snap_delete_ask(VMS_UI *ui, CTUI_WM_VM *vm,
                                 const CTUI_WM_VMS_SNAP *snap) {
  snprintf(ui->dlg.title, sizeof ui->dlg.title, "Delete snapshot %s?",
           snap->name);
  if (snap->children == 1) {
    snprintf(ui->dlg.text, sizeof ui->dlg.text,
             "%s stays as it is. The snapshot taken after it stays (based "
             "on what came before it then), unless you delete it too.",
             vm->name);
  }

  else if (snap->children) {
    snprintf(ui->dlg.text, sizeof ui->dlg.text,
             "%s stays as it is. The %d snapshots taken after it stay (based "
             "on what came before it then), unless you delete them too.",
             vm->name, snap->children);
  }

  else {
    snprintf(ui->dlg.text, sizeof ui->dlg.text,
             "%s stays as it is; only the way back to it goes.", vm->name);
  }

  ui->dlg.box.button_count = 0;
  ctui_wm_vms_menu_add(ui, "Delete", CTUI_WM_VMS_SNAP_DELETE);

  if (snap->children) {
    ctui_wm_vms_menu_add(ui, "With what came after", ACT_DELETE_TREE);
  }

  ctui_wm_vms_menu_add(ui, "Cancel", ACT_CANCEL);
  ui->dlg.box.width = 0;
  snprintf(ui->dlg.about, sizeof ui->dlg.about, "%s", snap->name);
  ctui_wm_vms_dialog_open(ui, DLG_SNAP_DELETE, vm->uuid,
                          ui->dlg.box.button_count - 1);
}

void ctui_wm_vms_snap_menu_open(VMS_UI *ui, CTUI_WM_VM *vm) {
  CTUI_WM_VMS_SNAP *snap = ctui_wm_vms_snap_selected(ui);
  snprintf(ui->dlg.title, sizeof ui->dlg.title, "%s \xc2\xb7 %s", vm->name,
           snap ? snap->name : "snapshots");
  ui->dlg.text[0] = '\0';
  ui->dlg.box.button_count = 0;

  if (snap) {
    ctui_wm_vms_menu_add(ui, "Revert to it", CTUI_WM_VMS_SNAP_REVERT);
    ctui_wm_vms_menu_add(ui, "Delete", CTUI_WM_VMS_SNAP_DELETE);
  }

  ctui_wm_vms_menu_add(ui, "Take a snapshot", ACT_SNAP_TAKE);
  ctui_wm_vms_menu_add(ui, "Back", ACT_BACK);
  ctui_wm_vms_menu_add(ui, "Cancel", ACT_CANCEL);
  ui->dlg.box.width = 64;
  snprintf(ui->dlg.about, sizeof ui->dlg.about, "%s", snap ? snap->name : "");
  ctui_wm_vms_dialog_open(ui, DLG_SNAP_MENU, vm->uuid, 0);
}

/* --- the XML in $EDITOR (virsh edit) --- */

void ctui_wm_vms_edit_clear(VMS_UI *ui) {
  if (ui->edit.path[0]) {
    unlink(ui->edit.path);
  }

  free(ui->edit.orig);
  memset(&ui->edit, 0, sizeof ui->edit);
}

/* the edited file's text, malloc'd, or NULL */
static char *slurp(const char *path) { return ctui_wm_file_read(path, NULL); }

/* the editor on the file, then its text saved (in a child: edit_done) */
static void edit_run(VMS_UI *ui) {
  char *const argv[] = {
      "sh", "-c",          "exec ${VISUAL:-${EDITOR:-vi}} \"$1\"",
      "sh", ui->edit.path, NULL};
  int rc = ctui_wm_appshell_run_here(NULL, argv);

  if (rc != 0) {
    ctui_wm_vms_status(ui, 1, "the editor %s (%d): %s's XML left as it was",
                       rc < 0 ? "didn't start" : "gave up", rc, ui->edit.name);
    ctui_wm_vms_edit_clear(ui);
    return;
  }

  char *xml = slurp(ui->edit.path);
  if (!xml) {
    ctui_wm_vms_status(ui, 1, "can't read %s back: %s", ui->edit.path,
                       strerror(errno));
    ctui_wm_vms_edit_clear(ui);
    return;
  }

  if (!strcmp(xml, ui->edit.orig)) {
    ctui_wm_vms_status(ui, 0, "%s: no changes", ui->edit.name);
    free(xml);
    ctui_wm_vms_edit_clear(ui);

    return;
  }

  int i = ui->edit.kind == EDIT_DOMAIN ? ctui_wm_vms_find(&ui->v, ui->edit.uuid)
                                       : 0;
  rc = i < 0 ? -1
       : ui->edit.kind == EDIT_DOMAIN
           ? act_arg(ui, &ui->v.vms[i], CTUI_WM_VMS_DEFINE, xml, NULL)
           : ctui_wm_vms_job_go(ui, ui->edit.uuid, ui->edit.name,
                                ui->edit.kind == EDIT_NET
                                    ? CTUI_WM_VMS_NET_DEFINE
                                    : CTUI_WM_VMS_POOL_DEFINE,
                                xml, NULL);

  if (rc != 0) {
    ctui_wm_vms_status(ui, 1, "can't save %s's XML now: your changes are in %s",
                       ui->edit.name, ui->edit.path);
    ui->edit.path[0] = '\0'; /* kept for them */
    ctui_wm_vms_edit_clear(ui);
  }

  free(xml);
}

void ctui_wm_vms_edit_start(VMS_UI *ui, CTUI_WM_VM *vm) {
  if (ui->edit.path[0]) {
    ctui_wm_vms_status(ui, 1, "%s's XML is still being saved", ui->edit.name);
    return;
  }

  if (!vm->persistent) {
    ctui_wm_vms_status(ui, 1, "%s is transient: it has no XML kept to edit",
                       vm->name);
    return;
  }

  if (ctui_wm_vms_job_for(ui, vm->uuid)) {
    ctui_wm_vms_status(ui, 1, "%s is busy: wait for it", vm->name);
    return;
  }

  char *xml = ctui_wm_vms_xml(&ui->v, (int)(vm - ui->v.vms));
  if (!xml) {
    ctui_wm_vms_status(ui, 1, "%s", ui->v.error);
    return;
  }

  ctui_wm_vms_edit_begin(ui, EDIT_DOMAIN, vm->uuid, vm->name, xml);
}

/* xml (malloc'd, taken over) into a file of ours, then the editor on it */
void ctui_wm_vms_edit_begin(VMS_UI *ui, int kind, const char *uuid,
                            const char *name, char *xml) {
  if (ui->edit.path[0]) {
    ctui_wm_vms_status(ui, 1, "%s's XML is still being saved", ui->edit.name);
    free(xml);
    return;
  }

  const char *dir = getenv("XDG_RUNTIME_DIR");
  snprintf(ui->edit.path, sizeof ui->edit.path, "%s/ctui-vms-%s-XXXXXX.xml",
           dir && dir[0] ? dir : "/tmp", name);
  int fd = mkstemps(ui->edit.path, 4); /* 0600: it can hold a password */
  size_t len = strlen(xml);
  size_t off = 0;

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
    ctui_wm_vms_status(ui, 1, "can't write %s: %s", ui->edit.path,
                       strerror(errno));
    if (fd < 0) {
      ui->edit.path[0] = '\0';
    }

    free(xml);
    ctui_wm_vms_edit_clear(ui);
    return;
  }

  snprintf(ui->edit.uuid, sizeof ui->edit.uuid, "%s", uuid);
  snprintf(ui->edit.name, sizeof ui->edit.name, "%s", name);
  ui->edit.orig = xml;
  ui->edit.kind = kind;
  edit_run(ui);
}

/* the saving child is done: saved, or the file back in the editor */
static void edit_done(VMS_UI *ui, const CTUI_WM_VMS_JOB *j) {
  if (!j->err[0]) {
    int i = ctui_wm_vms_find(&ui->v, j->uuid);
    int found = ctui_wm_vms_net_find(&ui->v, j->uuid);
    int found_at = ctui_wm_vms_pool_find(&ui->v, j->uuid);
    int on = (i >= 0 && ctui_wm_vms_active(&ui->v.vms[i])) ||
             (found >= 0 && ui->v.nets[found].active) ||
             (found_at >= 0 && ui->v.pools[found_at].active);

    ctui_wm_vms_status(ui, 0, "%s: XML saved%s", j->name,
                       on ? " (in effect from its next start)" : "");
    ctui_wm_vms_edit_clear(ui);
    return;
  }

  snprintf(ui->dlg.title, sizeof ui->dlg.title, "%s's XML wasn't saved",
           j->name);
  snprintf(ui->dlg.text, sizeof ui->dlg.text, "%s", j->err);
  ui->dlg.box.buttons[0] = "Edit again";
  ui->dlg.box.buttons[1] = "Discard";
  ui->dlg.box.button_count = 2;
  ui->dlg.box.width = 64;
  ctui_wm_vms_dialog_open(ui, DLG_EDIT_FAILED, j->uuid, 0);
}

/* --- the menus --- */

/* a machine's menu: what fits its state, the rest under "More" (one row
 * of at most CTUI_DIALOG_MAX_BUTTONS) */
void ctui_wm_vms_menu_open(VMS_UI *ui, CTUI_WM_VM *vm) {
  snprintf(ui->dlg.title, sizeof ui->dlg.title, "%s \xc2\xb7 %s", vm->name,
           ctui_wm_vms_state_name(vm->state));
  ui->dlg.text[0] = '\0';
  ui->dlg.box.button_count = 0;

  if (ctui_wm_vms_running(vm)) {
    ctui_wm_vms_menu_add(ui, "View", ACT_VIEW);
    ctui_wm_vms_menu_add(ui, "Shut down", CTUI_WM_VMS_SHUTDOWN);
    ctui_wm_vms_menu_add(ui, "Reboot", CTUI_WM_VMS_REBOOT);
    ctui_wm_vms_menu_add(ui, "Pause", CTUI_WM_VMS_SUSPEND);
    ctui_wm_vms_menu_add(ui, "Force off", CTUI_WM_VMS_DESTROY);
    /* no room for Cancel: Esc */
    ctui_wm_vms_menu_add(ui, "More\xe2\x80\xa6", ACT_MORE);
  }

  else {
    if (vm->state == VIR_DOMAIN_PAUSED) {
      ctui_wm_vms_menu_add(ui, "Resume", CTUI_WM_VMS_RESUME);
    }

    else if (!ctui_wm_vms_active(vm)) {
      ctui_wm_vms_menu_add(ui, "Start", CTUI_WM_VMS_START);
    }

    ctui_wm_vms_menu_add(ui, "View", ACT_VIEW);
    if (ctui_wm_vms_active(vm)) {
      ctui_wm_vms_menu_add(ui, "Force off", CTUI_WM_VMS_DESTROY);
    }

    ctui_wm_vms_menu_add(ui, "More\xe2\x80\xa6", ACT_MORE);
    ctui_wm_vms_menu_add(ui, "Cancel", ACT_CANCEL);
  }

  ui->dlg.box.width = 72;
  ctui_wm_vms_dialog_open(ui, DLG_MENU, vm->uuid, 0);
}

static void more_open(VMS_UI *ui, CTUI_WM_VM *vm) {
  ui->dlg.box.button_count = 0;
  ctui_wm_vms_menu_add(ui, "Snapshots", ACT_SNAPS);
  ctui_wm_vms_menu_add(ui, "New machine", ACT_NEW);

  if (vm->persistent) {
    ctui_wm_vms_menu_add(ui, "Edit XML", ACT_EDIT);
    ctui_wm_vms_menu_add(ui, vm->autostart ? "Autostart off" : "Autostart on",
                         vm->autostart ? CTUI_WM_VMS_AUTOSTART_OFF
                                       : CTUI_WM_VMS_AUTOSTART_ON);
  }

  ctui_wm_vms_menu_add(ui, "Cancel", ACT_CANCEL);
  ui->dlg.box.width = 64;
  ctui_wm_vms_dialog_open(ui, DLG_MORE, vm->uuid, 0);
}

void ctui_wm_vms_dialog_done(VMS_UI *ui, int pick) {
  if (ui->dlg.mode == DLG_OBJ_MENU || ui->dlg.mode == DLG_OBJ_STOP ||
      ui->dlg.mode == DLG_OBJ_DELETE || ui->dlg.mode == DLG_VOL_DELETE) {
    ctui_wm_vms_obj_dialog_done(ui, pick);
    return;
  }

  if (ui->dlg.mode == DLG_EDIT_FAILED) {
    if (pick == 0) {
      edit_run(ui);
    }

    else {
      ctui_wm_vms_status(ui, 0, "%s: changes dropped", ui->edit.name);
      ctui_wm_vms_edit_clear(ui);
    }

    return;
  }

  int i = ctui_wm_vms_find(&ui->v, ui->dlg.uuid);
  CTUI_WM_VM *vm = i >= 0 ? &ui->v.vms[i] : NULL;

  if (!vm || pick < 0) {
    return;
  }

  int action = ui->dlg.menu[pick];
  const CTUI_WM_VMS_SNAP *snap = snap_find(ui, ui->dlg.about);

  switch (ui->dlg.mode) {
  case DLG_DESTROY:
    if (pick == 0) {
      ctui_wm_vms_act(ui, vm, CTUI_WM_VMS_DESTROY);
    }

    return;
  case DLG_SNAP_TAKE:
    if (pick == 0) {
      snap_take(ui, vm);
    }

    return;
  case DLG_SNAP_REVERT:
    if (pick == 0) {
      act_arg(ui, vm, CTUI_WM_VMS_SNAP_REVERT, ui->dlg.about, ui->dlg.about);
    }

    return;
  case DLG_SNAP_DELETE:
    if (action == CTUI_WM_VMS_SNAP_DELETE || action == ACT_DELETE_TREE) {
      act_arg(ui, vm,
              action == ACT_DELETE_TREE ? CTUI_WM_VMS_SNAP_DELETE_TREE
                                        : CTUI_WM_VMS_SNAP_DELETE,
              ui->dlg.about, ui->dlg.about);
    }

    return;
  case DLG_SNAP_MENU:
    if (action == CTUI_WM_VMS_SNAP_REVERT && snap) {
      ctui_wm_vms_snap_revert_ask(ui, vm, snap);
    }

    else if (action == CTUI_WM_VMS_SNAP_DELETE && snap) {
      ctui_wm_vms_snap_delete_ask(ui, vm, snap);
    }

    else if (action == ACT_SNAP_TAKE) {
      ctui_wm_vms_snap_take_ask(ui, vm);
    }

    else if (action == ACT_BACK) {
      ctui_wm_vms_snaps_close(ui);
    }

    return;
  }

  if (action == ACT_VIEW) {
    ctui_wm_vms_view(ui, vm);
  }

  else if (action == CTUI_WM_VMS_DESTROY) {
    ctui_wm_vms_destroy_ask(ui, vm);
  }

  else if (action == ACT_MORE) {
    more_open(ui, vm);
  }

  else if (action == ACT_SNAPS) {
    ctui_wm_vms_snaps_open(ui, vm);
  }

  else if (action == ACT_NEW) {
    ctui_wm_vms_new_open(ui);
  }

  else if (action == ACT_EDIT) {
    ctui_wm_vms_edit_start(ui, vm);
  }

  else if (action != ACT_CANCEL) {
    ctui_wm_vms_act(ui, vm, (CTUI_WM_VMS_ACTION)action);
  }
}
