/* ctui-vms: libvirt's virtual machines in the terminal (phase 12, step
 * 5). Management only: the domains as a table with live state and stats,
 * a details pane, start / shut down / reboot / force off / pause /
 * autostart (each in a child: virt.h), and a guest's screen in an
 * external viewer (viewer.h). See docs/vms.md. */
#define _GNU_SOURCE

#include "details.h"
#include "viewer.h"
#include "virt.h"
#include "virtev.h"

#include "app/appshell.h"
#include "config.h"

#include "ctui.h"
#include "widgets/dialog.h"
#include "widgets/table.h"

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
static CTUI_WM_VMS_JOB g_jobs[JOBS];
static CTUI_IO_WATCH *g_job_watch[JOBS];
static CTUI_TIMER *g_stats, *g_retry, *g_soon;
static char g_status[512];
static int g_status_error;

/* the dialog: an action's menu, or a question */
enum { DLG_MENU, DLG_DESTROY };
static CTUI_DIALOG g_dlg = {.progress = -1};
static int g_dlg_mode;
static char g_dlg_uuid[VIR_UUID_STRING_BUFLEN];
static char g_dlg_title[160], g_dlg_text[320];
static int g_menu[CTUI_DIALOG_MAX_BUTTONS]; /* the buttons' actions */

enum { ACT_VIEW = 100, ACT_CANCEL };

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

static void refresh(void) {
  if (ctui_wm_vms_refresh(&g_v) == 0) {
    table_sync();
    details_load(1);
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
    if (j->err[0]) {
      status(1, "can't %s %s: %s", ctui_wm_vms_action_name(j->action),
             j->name, j->err);
    } else if (j->action == CTUI_WM_VMS_SHUTDOWN) {
      status(0, "%s is shutting down", j->name);
    } else if (j->action == CTUI_WM_VMS_REBOOT) {
      status(0, "%s is rebooting", j->name);
    }
    j->pid = 0;
    refresh(); /* autostart sends no event; the rest are here already */
  }
  return 1;
}

static void act(CTUI_WM_VM *vm, CTUI_WM_VMS_ACTION a) {
  if (job_for(vm->uuid)) {
    status(1, "%s is busy: wait for it", vm->name);
    return;
  }
  int slot = 0;
  while (slot < JOBS && g_jobs[slot].pid > 0) {
    slot++;
  }
  if (slot == JOBS ||
      ctui_wm_vms_job_start(&g_jobs[slot], g_v.uri, vm->uuid, vm->name, a) !=
          0) {
    status(1, "can't %s %s: no helper process", ctui_wm_vms_action_name(a),
           vm->name);
    return;
  }
  g_job_watch[slot] =
      ctui_io_watch(g_jobs[slot].fd, CTUI_IO_READ, &g_status_w, on_job);
  g_status[0] = '\0';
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
  } else if (vm->state == VIR_DOMAIN_PAUSED) {
    menu_add("Resume", CTUI_WM_VMS_RESUME);
    menu_add("View", ACT_VIEW);
    menu_add("Force off", CTUI_WM_VMS_DESTROY);
  } else if (active(vm)) {
    menu_add("View", ACT_VIEW);
    menu_add("Force off", CTUI_WM_VMS_DESTROY);
  } else {
    menu_add("Start", CTUI_WM_VMS_START);
    menu_add("View", ACT_VIEW);
    if (vm->persistent) {
      menu_add(vm->autostart ? "Autostart off" : "Autostart on",
               vm->autostart ? CTUI_WM_VMS_AUTOSTART_OFF
                             : CTUI_WM_VMS_AUTOSTART_ON);
    }
  }
  menu_add("Cancel", ACT_CANCEL);
  g_dlg.width = 64;
  dialog_open(DLG_MENU, vm->uuid, 0);
}

static void dialog_done(int pick) {
  int i = ctui_wm_vms_find(&g_v, g_dlg_uuid);
  CTUI_WM_VM *vm = i >= 0 ? &g_v.vms[i] : NULL;
  if (!vm || pick < 0) {
    return;
  }
  if (g_dlg_mode == DLG_DESTROY) {
    if (pick == 0) {
      act(vm, CTUI_WM_VMS_DESTROY);
    }
    return;
  }
  int a = g_menu[pick];
  if (a == ACT_VIEW) {
    view(vm);
  } else if (a == CTUI_WM_VMS_DESTROY) {
    destroy_ask(vm);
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
  const char *title = "Virtual machines";
  ctui_widget_puts(self, comp, 0, x, title, st->title_fg, st->bg);
  x += ctui_utf8_width(title);
  char right[160];
  if (!g_v.conn) {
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

static void pv_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  const CTUI_STYLE *st = &g_sh.style;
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
  if (!text[0]) {
    text = !vm ? "q quit"
           : running(vm)
               ? "v view \xc2\xb7 S shut down \xc2\xb7 r reboot \xc2\xb7 p "
                 "pause \xc2\xb7 F force off \xc2\xb7 m menu \xc2\xb7 q quit"
           : vm->state == VIR_DOMAIN_PAUSED
               ? "p resume \xc2\xb7 v view \xc2\xb7 F force off \xc2\xb7 m "
                 "menu \xc2\xb7 q quit"
           : active(vm)
               ? "v view \xc2\xb7 F force off \xc2\xb7 m menu \xc2\xb7 q quit"
               : "s start \xc2\xb7 v view \xc2\xb7 a autostart \xc2\xb7 m "
                 "menu \xc2\xb7 q quit";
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
    static const char *const doing[] = {
        "starting…", "stopping…", "rebooting…", "forcing…",
        "pausing…",  "resuming…", NULL,         NULL,
    };
    if (j && doing[j->action]) {
      return doing[j->action];
    }
    return ctui_wm_vms_state_name(vm->state);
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
             "down,\npause, force off, autostart, and a guest's screen in "
             "its viewer.\nURI: the config's \"vms\": {\"uri\"}, else "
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
