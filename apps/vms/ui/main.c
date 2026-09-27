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

#include "virtev.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

/* the state (vms_internal.h says what each is) */
CTUI_WM_APPSHELL g_sh;
static CTUI_APP g_app;
CTUI_WM_CONFIG *g_cfg;
const char *g_uri = DEFAULT_URI;
CTUI_WM_VMS g_v = {.lifecycle_id = -1};
static CTUI_TABLE_COLUMN g_columns[] = {
    {.title = "Name"},
    {.title = "State", .width = 10},
    {.title = "CPU", .width = 4, .align_right = 1},
    {.title = "Memory", .width = 8, .align_right = 1},
    {.title = "Disk", .width = 8, .align_right = 1},
    {.title = "Net", .width = 8, .align_right = 1},
};
CTUI_TABLE g_table = {.columns = g_columns,
                      .column_count = 6,
                      .header = 1,
                      .sort_col = -1};
CTUI_WM_VMS_DETAILS g_det;
char g_viewer[1024];
int g_page;
int g_page_from[PAGES], g_page_to[PAGES]; /* the tabs' cells */

int g_view;
CTUI_WM_VMS_SNAP *g_snaps;
int g_snap_count;
char g_snap_sel[128]; /* the selected one's name, kept over reloads */
static CTUI_TABLE_COLUMN g_snap_columns[] = {
    {.title = "Snapshot"},
    {.title = "Taken", .width = 16},
    {.title = "State", .width = 9},
    {.title = "Memory", .width = 6},
};
CTUI_TABLE g_snap_table = {.columns = g_snap_columns,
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
CTUI_TABLE g_net_table = {.columns = g_net_columns,
                          .column_count = 5,
                          .header = 1,
                          .sort_col = -1};
char g_net_sel[VIR_UUID_STRING_BUFLEN];
char g_net_users[256]; /* the running machines on the selected one */
int g_net_user_count;
static CTUI_TABLE_COLUMN g_pool_columns[] = {
    {.title = "Pool"},
    {.title = "State", .width = 9},
    {.title = "Auto", .width = 4},
    {.title = "Type", .width = 7},
    {.title = "Size", .width = 6, .align_right = 1},
    {.title = "Free", .width = 6, .align_right = 1},
};
CTUI_TABLE g_pool_table = {.columns = g_pool_columns,
                           .column_count = 6,
                           .header = 1,
                           .sort_col = -1};
int g_oview;
int g_oform_kind;
CTUI_FORM_ROW g_of_rows[OF_ROWS];
CTUI_FORM g_oform = {.rows = g_of_rows, .count = OF_ROWS, .drag = -1};
char g_oform_err[200];
CTUI_WM_VMS_VOL *g_vols;
int g_vol_count;
char g_vol_sel[256];
static CTUI_TABLE_COLUMN g_vol_columns[] = {
    {.title = "Volume"},
    {.title = "Format", .width = 6},
    {.title = "Size", .width = 6, .align_right = 1},
    {.title = "Used", .width = 6, .align_right = 1},
};
CTUI_TABLE g_vol_table = {.columns = g_vol_columns,
                          .column_count = 4,
                          .header = 1,
                          .sort_col = -1};
char g_pool_sel[VIR_UUID_STRING_BUFLEN];

char *g_isos[ISOS]; /* found ISOs, newest first */
int g_iso_count;
CTUI_FORM_ROW g_new_rows[NEW_ROWS];
CTUI_FORM g_form = {.rows = g_new_rows, .count = NEW_ROWS, .drag = -1};
char g_new_cmd[2048]; /* what it runs, for the pane */
char g_new_err[160];  /* what's missing, for the pane */

CTUI_WM_VMS_JOB g_jobs[JOBS];
CTUI_TIMER *g_stats, *g_retry, *g_soon;
char g_status[512];
int g_status_error;

CTUI_DIALOG g_dlg = {.progress = -1};
int g_dlg_mode;
char g_dlg_snap[256]; /* the snapshot or volume a question is about */
char g_dlg_title[300], g_dlg_text[600];
int g_menu[CTUI_DIALOG_MAX_BUTTONS]; /* the buttons' actions */

CTUI_WIDGET g_header_w, g_table_w_, g_status_w;
static CTUI_WIDGET g_pv_w_, g_rules_w, g_dlg_w;

long long ctui_wm_vms_now_ms(void) {
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return (long long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

void ctui_wm_vms_status(int error, const char *fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(g_status, sizeof g_status, fmt, ap);
  va_end(ap);
  g_status_error = error;
}

CTUI_WM_VM *ctui_wm_vms_selected(void) {
  return g_table.selected >= 0 && g_table.selected < g_v.count
             ? &g_v.vms[g_table.selected]
             : NULL;
}

int ctui_wm_vms_running(const CTUI_WM_VM *vm) {
  return vm->state == VIR_DOMAIN_RUNNING || vm->state == VIR_DOMAIN_BLOCKED;
}

int ctui_wm_vms_active(const CTUI_WM_VM *vm) {
  return ctui_wm_vms_running(vm) || vm->state == VIR_DOMAIN_PAUSED ||
         vm->state == VIR_DOMAIN_SHUTDOWN || vm->state == VIR_DOMAIN_PMSUSPENDED;
}

const CTUI_WM_VMS_JOB *ctui_wm_vms_job_for(const char *uuid) {
  for (int i = 0; i < JOBS; i++) {
    if (g_jobs[i].pid > 0 && !strcmp(g_jobs[i].uuid, uuid)) {
      return &g_jobs[i];
    }
  }
  return NULL;
}

/* the table's "1.2G", "340M", "12K", "0"; spelled out (the details pane)
 * "1.2 GiB", "340 MiB", "0 B" */
void ctui_wm_vms_human(double bytes, int spelled, char *out, size_t cap) {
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

  g_table.cell = ctui_wm_vms_cell;
  g_table.row_fg = ctui_wm_vms_row_fg;
  g_table.style = &g_sh.style;
  g_snap_table.cell = ctui_wm_vms_snap_cell;
  g_snap_table.row_fg = ctui_wm_vms_snap_row_fg;
  g_snap_table.style = &g_sh.style;
  g_net_table.cell = ctui_wm_vms_net_cell;
  g_net_table.row_fg = ctui_wm_vms_obj_row_fg;
  g_net_table.ctx = &g_net_table;
  g_net_table.style = &g_sh.style;
  g_pool_table.cell = ctui_wm_vms_pool_cell;
  g_pool_table.row_fg = ctui_wm_vms_obj_row_fg;
  g_pool_table.ctx = &g_pool_table;
  g_pool_table.style = &g_sh.style;
  g_form.style = &g_sh.style;
  g_oform.style = &g_sh.style;
  g_vol_table.cell = ctui_wm_vms_vol_cell;
  g_vol_table.style = &g_sh.style;
  g_dlg.style = &g_sh.style;

  g_header_w = ctui_widget_make(0, 0, 0, 0, NULL, ctui_wm_vms_header_render,
                                ctui_wm_vms_header_layout);
  g_table_w_ = ctui_widget_make(0, 0, 0, 0, &g_table, ctui_wm_vms_table_render,
                                ctui_wm_vms_table_layout);
  g_pv_w_ = ctui_widget_make(0, 0, 0, 0, NULL, ctui_wm_vms_pv_render,
                             ctui_wm_vms_pv_layout);
  g_rules_w = ctui_widget_make(0, 0, 0, 0, NULL, ctui_wm_vms_rules_render,
                               ctui_wm_vms_full_layout);
  g_status_w = ctui_widget_make(0, 0, 0, 0, NULL, ctui_wm_vms_status_render,
                                ctui_wm_vms_status_layout);
  g_dlg_w = ctui_widget_make(0, 0, 0, 0, &g_dlg, ctui_wm_vms_dlg_render,
                             ctui_wm_vms_full_layout);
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
  ctui_event_register("input", CTUI_KEYPRESS_EVENT, &g_header_w,
                      ctui_wm_vms_on_key);
  ctui_event_register("input", CTUI_MOUSE_EVENT, &g_header_w,
                      ctui_wm_vms_on_mouse);

  ctui_wm_vms_event_init();
  g_v.notify = ctui_wm_vms_notify;
  ctui_wm_vms_connect_now();
  g_stats = ctui_timer_register(STATS_MS, &g_header_w, ctui_wm_vms_on_stats);

  ctui_app_run(&g_app, screen, 0);

  ctui_wm_vms_edit_clear(); /* a save still running has the text already */
  ctui_wm_vms_snaps_close();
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
