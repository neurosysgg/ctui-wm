/* ctui-vms: libvirt's virtual machines in the terminal (phase 12, step
 * 5). Management only: the domains as a table with live state and stats,
 * a details pane, start / shut down / reboot / force off / pause /
 * autostart, a domain's snapshots (a view of their own: take, revert,
 * delete), its XML in $EDITOR (like virsh edit), a new machine (a form
 * handed to virt-install: install.h), the networks and storage pools
 * (pages of their own: start, stop, autostart) -- every change in a child
 * (virt.h) -- and a guest's screen in an external viewer (viewer.h). See
 * docs/vms.md. The screen's other files are beside this one, one per
 * concern, sharing its state through vms_internal.h. */
#define _GNU_SOURCE

#include "vms_internal.h"

#include "look/drawn.h"

#include "virtev.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

/* the tables' columns, copied into the state (the State column widens in
 * a look) */
static const CTUI_TABLE_COLUMN VM_COLUMNS[] = {
    {.title = "Name"},
    {.title = "State", .width = 10},
    {.title = "CPU", .width = 4, .align_right = 1},
    {.title = "Memory", .width = 8, .align_right = 1},
    {.title = "Disk", .width = 8, .align_right = 1},
    {.title = "Net", .width = 8, .align_right = 1},
};
static const CTUI_TABLE_COLUMN SNAP_COLUMNS[] = {
    {.title = "Snapshot"},
    {.title = "Taken", .width = 16},
    {.title = "State", .width = 9},
    {.title = "Memory", .width = 6},
};
static const CTUI_TABLE_COLUMN NET_COLUMNS[] = {
    {.title = "Network"},
    {.title = "State", .width = 8},
    {.title = "Auto", .width = 4},
    {.title = "Mode", .width = 7},
    {.title = "Address", .width = 18},
};
static const CTUI_TABLE_COLUMN POOL_COLUMNS[] = {
    {.title = "Pool"},
    {.title = "State", .width = 9},
    {.title = "Auto", .width = 4},
    {.title = "Type", .width = 7},
    {.title = "Size", .width = 6, .align_right = 1},
    {.title = "Free", .width = 6, .align_right = 1},
};
static const CTUI_TABLE_COLUMN VOL_COLUMNS[] = {
    {.title = "Volume"},
    {.title = "Format", .width = 6},
    {.title = "Size", .width = 6, .align_right = 1},
    {.title = "Used", .width = 6, .align_right = 1},
};

/* a table over cols (copied into to), its callbacks handed ui */
static CTUI_TABLE table_make(VMS_UI *ui, CTUI_TABLE_COLUMN *to,
                             const CTUI_TABLE_COLUMN *cols, int count) {
  memcpy(to, cols, (size_t)count * sizeof *cols);
  return (CTUI_TABLE){.columns = to,
                      .column_count = count,
                      .header = 1,
                      .sort_col = -1,
                      .ctx = ui,
                      .style = &ui->sh.style};
}

static CTUI_ENTRY entry_make(char *buf, size_t cap, const char *placeholder) {
  return (CTUI_ENTRY){.buf = buf, .cap = cap, .placeholder = placeholder};
}

/* the state's starting values: what isn't zero, and what points into it */
static void ui_init(VMS_UI *ui) {
  ui->uri = DEFAULT_URI;
  ui->v.lifecycle_id = -1;
  ui->v.notify = ctui_wm_vms_notify;
  ui->v.ctx = ui;
  ui->table = table_make(ui, ui->columns, VM_COLUMNS, 6);
  ui->table.cell = ctui_wm_vms_cell;
  ui->table.cell_icon = ctui_wm_vms_cell_icon;
  ui->table.row_fg = ctui_wm_vms_row_fg;
  ui->snap.table = table_make(ui, ui->snap.columns, SNAP_COLUMNS, 4);
  ui->snap.table.cell = ctui_wm_vms_snap_cell;
  ui->snap.table.cell_icon = ctui_wm_vms_snap_cell_icon;
  ui->snap.table.row_fg = ctui_wm_vms_snap_row_fg;
  ui->snap.entry = entry_make(ui->snap.name, sizeof ui->snap.name, "its name");
  ui->net.table = table_make(ui, ui->net.columns, NET_COLUMNS, 5);
  ui->net.table.cell = ctui_wm_vms_net_cell;
  ui->net.table.row_fg = ctui_wm_vms_net_row_fg;
  ui->pool.table = table_make(ui, ui->pool.columns, POOL_COLUMNS, 6);
  ui->pool.table.cell = ctui_wm_vms_pool_cell;
  ui->pool.table.row_fg = ctui_wm_vms_pool_row_fg;
  ui->vol.table = table_make(ui, ui->vol.columns, VOL_COLUMNS, 4);
  ui->vol.table.cell = ctui_wm_vms_vol_cell;
  ui->oform.form = (CTUI_FORM){.rows = ui->oform.rows,
                               .count = OF_ROWS,
                               .drag = -1,
                               .style = &ui->sh.style};
  ui->oform.name_e =
      entry_make(ui->oform.name, sizeof ui->oform.name, "its name");
  ui->oform.text_e = entry_make(ui->oform.text, sizeof ui->oform.text, NULL);
  ui->inst.form = (CTUI_FORM){.rows = ui->inst.rows,
                              .count = NEW_ROWS,
                              .drag = -1,
                              .style = &ui->sh.style};
  ui->inst.name_e = entry_make(ui->inst.name, sizeof ui->inst.name, "a name");
  ui->inst.iso_e =
      entry_make(ui->inst.iso, sizeof ui->inst.iso, "an ISO file, or a URL");
  ui->inst.os_e = entry_make(ui->inst.os, sizeof ui->inst.os, "detect");
  ui->dlg.box = (CTUI_DIALOG){.progress = -1, .style = &ui->sh.style};
}

long long ctui_wm_vms_now_ms(void) {
  struct timespec now;
  clock_gettime(CLOCK_MONOTONIC, &now);
  return (long long)now.tv_sec * 1000 + now.tv_nsec / 1000000;
}

void ctui_wm_vms_status(VMS_UI *ui, int error, const char *fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(ui->status, sizeof ui->status, fmt, ap);
  va_end(ap);
  ui->status_error = error;
}

CTUI_WM_VM *ctui_wm_vms_selected(VMS_UI *ui) {
  return ui->table.selected >= 0 && ui->table.selected < ui->v.count
             ? &ui->v.vms[ui->table.selected]
             : NULL;
}

int ctui_wm_vms_running(const CTUI_WM_VM *vm) {
  return vm->state == VIR_DOMAIN_RUNNING || vm->state == VIR_DOMAIN_BLOCKED;
}

int ctui_wm_vms_active(const CTUI_WM_VM *vm) {
  return ctui_wm_vms_running(vm) || vm->state == VIR_DOMAIN_PAUSED ||
         vm->state == VIR_DOMAIN_SHUTDOWN ||
         vm->state == VIR_DOMAIN_PMSUSPENDED;
}

const CTUI_WM_VMS_JOB *ctui_wm_vms_job_for(VMS_UI *ui, const char *uuid) {
  for (int i = 0; i < JOBS; i++) {
    if (ui->jobs[i].pid > 0 && !strcmp(ui->jobs[i].uuid, uuid)) {
      return &ui->jobs[i];
    }
  }

  return NULL;
}

/* the table's "1.2G", "340M", "12K", "0"; spelled out (the details pane)
 * "1.2 GiB", "340 MiB", "0 B" */
void ctui_wm_vms_human(double bytes, int spelled, char *out, size_t cap) {
  static const char units[] = "BKMGTP";
  int unit = 0;

  while (bytes >= 1000 && unit < 5) {
    bytes /= 1024;
    unit++;
  }

  const char *fmt = unit == 0 || bytes >= 10 ? "%.0f%s%c%s" : "%.1f%s%c%s";
  if (unit == 0 && !spelled) {
    snprintf(out, cap, "%.0f", bytes);
    return;
  }

  snprintf(out, cap, fmt, bytes, spelled ? " " : "", units[unit],
           spelled && unit ? "iB" : "");
}

/* --- setup --- */

static void usage(FILE *file) {
  fprintf(
      file,
      "usage: ctui-vms [--config=PATH] [-c URI | --connect=URI]\n"
      "libvirt's virtual machines: their state and load, start, shut "
      "down,\npause, force off, autostart, snapshots, the XML in "
      "$EDITOR, new machines\n(virt-install), networks and storage "
      "pools, and a guest's screen in its viewer.\nURI: the config's \"vms\": {\"uri\"}, else " DEFAULT_URI
      ". See docs/vms.md.\n");
}

/* libvirt's work in a helper: ui/busy (the screen's tests wait it out) */
static int vms_busy(void *user) {
  const VMS_UI *ui = user;
  for (int i = 0; i < JOBS; i++) {
    if (ui->job_watch[i]) {
      return 1;
    }
  }

  return 0;
}

int main(int argc, char **argv) {
  static VMS_UI state;
  VMS_UI *ui = &state;

  ui_init(ui);
  if (ctui_wm_appshell_init(&ui->sh, "vms", &argc, argv) != 0) {
    return 2;
  }

  const char *uri = NULL;
  for (int i = 1; i < argc; i++) {
    const char *arg = argv[i];
    if (!strcmp(arg, "-h") || !strcmp(arg, "--help")) {
      usage(stdout);
      return 0;
    }

    if (!strcmp(arg, "-c") && i + 1 < argc) {
      uri = argv[++i];
    }

    else if (!strncmp(arg, "--connect=", 10)) {
      uri = arg + 10;
    }

    else {
      usage(stderr);
      return 2;
    }
  }

  char err[512] = "";
  ui->cfg = ctui_wm_config_load(ui->sh.config, err, sizeof err);
  const char *cfg_uri =
      ctui_json_str(ctui_json_get(ui->cfg ? ui->cfg->vms : NULL, "uri"), NULL);
  ui->uri = uri ? uri : cfg_uri ? cfg_uri : DEFAULT_URI;

  CTUI_GFX_MODE mode = CTUI_GFX_ANSI16;
  int rows;
  int cols;

  /* a ctui-term pane's link when there's one, else the terminal */
  if (ctui_wm_appshell_start(&ui->sh, E_WRN | E_ERR, &mode, &rows, &cols) !=
      0) {
    fprintf(stderr, "ctui-vms: can't set up the terminal\n");
    return 1;
  }

  CTUI_SCREEN *screen = ctui_screen_create(rows, cols);

  ui->header_w = ctui_widget_make(0, 0, 0, 0, ui, ctui_wm_vms_header_render,
                                  ctui_wm_vms_header_layout);
  ui->table_w =
      ctui_widget_make(0, 0, 0, 0, &ui->table, ctui_wm_vms_table_render,
                       ctui_wm_vms_table_layout);
  ui->pv_w = ctui_widget_make(0, 0, 0, 0, ui, ctui_wm_vms_pv_render,
                              ctui_wm_vms_pv_layout);
  ui->rules_w = ctui_widget_make(0, 0, 0, 0, ui, ctui_wm_vms_rules_render,
                                 ctui_wm_vms_full_layout);
  ui->status_w = ctui_widget_make(0, 0, 0, 0, ui, ctui_wm_vms_status_render,
                                  ctui_wm_vms_status_layout);
  ui->dlg_w = ctui_widget_make(0, 0, 0, 0, &ui->dlg.box, ctui_wm_vms_dlg_render,
                               ctui_wm_vms_full_layout);
  /* the header first: it sets the panes' columns */
  CTUI_WIDGET *widgets[] = {&ui->header_w, &ui->rules_w,  &ui->table_w,
                            &ui->pv_w,     &ui->status_w, &ui->dlg_w};

  if (ctui_app_init(&ui->app, widgets, 6, rows, cols) != 0) {
    ctui_shutdown();
    fprintf(stderr, "ctui-vms: can't set up the app\n");
    return 1;
  }

  ctui_wm_appshell_setup(&ui->sh, &ui->app, &ui->header_w);
  ctui_ui_busy(ui->sh.ui, vms_busy, ui);
  /* the selectors a test reads (node/ui.h; nothing without ui/) */
  ctui_ui_name(ui->sh.ui, &ui->table, "machines", CTUI_UI_RDONLY, NULL, NULL);
  ctui_ui_name(ui->sh.ui, &ui->snap.table, "snapshots", CTUI_UI_RDONLY, NULL,
               NULL);
  ctui_ui_name(ui->sh.ui, &ui->snap.entry, "snapshot_name", CTUI_UI_RDONLY,
               NULL, NULL);
  ctui_ui_name(ui->sh.ui, &ui->net.table, "networks", CTUI_UI_RDONLY, NULL,
               NULL);
  ctui_ui_name(ui->sh.ui, &ui->pool.table, "pools", CTUI_UI_RDONLY, NULL, NULL);
  ctui_ui_name(ui->sh.ui, &ui->vol.table, "volumes", CTUI_UI_RDONLY, NULL,
               NULL);
  ctui_ui_name(ui->sh.ui, &ui->oform.form, "new", CTUI_UI_RDONLY, NULL, NULL);
  ctui_ui_name(ui->sh.ui, &ui->inst.form, "install", CTUI_UI_RDONLY, NULL,
               NULL);
  ctui_ui_name(ui->sh.ui, &ui->dlg.box, "dialog", CTUI_UI_RDONLY, NULL, NULL);

  if (ctui_drawn_on()) {
    ui->columns[1].width += CTUI_DRAWN_PICTO_COLS + 1; /* its light */
  }

  ctui_wm_appshell_title("Virtual Machines");
  ctui_event_register("input", CTUI_KEYPRESS_EVENT, &ui->header_w,
                      ctui_wm_vms_on_key);
  ctui_event_register("input", CTUI_MOUSE_EVENT, &ui->header_w,
                      ctui_wm_vms_on_mouse);

  ctui_wm_vms_event_init();
  ctui_wm_vms_connect_now(ui);
  ui->stats =
      ctui_timer_register(STATS_MS, &ui->header_w, ctui_wm_vms_on_stats);

  ctui_wm_appshell_attach(&ui->sh, screen);
  ctui_app_run(&ui->app, screen, 0);

  ctui_wm_appshell_done(&ui->sh);

  ctui_wm_vms_edit_clear(ui); /* a save still running has the text already */
  ctui_wm_vms_snaps_close(ui);

  for (int i = 0; i < ui->inst.iso_count; i++) {
    free(ui->inst.isos[i]);
  }

  ctui_wm_vms_close(&ui->v);
  ctui_wm_vms_event_free();

  for (int i = 0; i < JOBS; i++) {
    if (ui->jobs[i].pid > 0) {
      close(ui->jobs[i].fd); /* it finishes on its own; nobody waits */
    }
  }

  ctui_drawn_live_free(&ui->cpu_graph);
  ctui_app_free(&ui->app);
  ctui_wm_appshell_stop(&ui->sh); /* the link gives the screen its sink back */
  ctui_screen_free(screen);
  ctui_shutdown();
  ctui_wm_config_free(ui->cfg);

  return 0;
}
