/* ctui-vms: the layout, the drawing, the tables' cells */
#define _GNU_SOURCE

#include "vms_internal.h"

#include "look/drawn.h"

#include <stdio.h>
#include <string.h>
#include <time.h>

static const char *const PAGE_NAMES[PAGES] = {"Machines", "Networks",
                                              "Storage"};

/* --- layout --- */

static void layout_panes(VMS_UI *ui, int cols) {
  if (cols >= 96) {
    ui->table_cols = cols * 55 / 100;
    ui->table_cols = ui->table_cols < 60 ? 60 : ui->table_cols;
    ui->pv_x = ui->table_cols + 1;
    ui->pv_cols = cols - ui->pv_x;
  }

  else {
    ui->table_cols = cols;
    ui->pv_x = cols;
    ui->pv_cols = 0;
  }
}

void ctui_wm_vms_header_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  VMS_UI *ui = self->widget_data;
  layout_panes(ui, comp->cols);
  self->x = 0;
  self->y = 0;
  self->w = comp->cols;
  self->h = 1;
}

void ctui_wm_vms_table_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  VMS_UI *ui = VMS_UI_OF(self, table_w);
  self->x = 1;
  self->y = 1;
  self->w = ui->table_cols - 2;
  self->h = comp->rows - 2;
}

void ctui_wm_vms_pv_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  VMS_UI *ui = self->widget_data;
  self->x = ui->pv_x + 1;
  self->y = 1;
  self->w = ui->pv_cols > 1 ? ui->pv_cols - 2 : 0;
  self->h = comp->rows - 2;
}

void ctui_wm_vms_full_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  self->x = 0;
  self->y = 0;
  self->w = comp->cols;
  self->h = comp->rows;
}

void ctui_wm_vms_status_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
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

void ctui_wm_vms_header_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  VMS_UI *ui = self->widget_data;
  const CTUI_STYLE *style = &ui->sh.style;
  int x = 1;
  /* in the look 95's tabs on the face, else [the shown one] */
  int look = ctui_wm_appshell_bar(self, 0, 0, self->w);

  for (int part_at = 0; part_at < PAGES; part_at++) {
    char tab[32];
    int cur = part_at == ui->page;
    snprintf(tab, sizeof tab, cur && !look ? "[%s]" : " %s ",
             PAGE_NAMES[part_at]);
    int w = ctui_utf8_width(tab);

    ui->page_from[part_at] = self->x + x;
    if (look && x + w <= self->w &&
        ctui_wm_appshell_sheet_tab(self, 0, x, w, cur,
                                   ui->page_hover == part_at + 1)) {
      ctui_widget_puts_cut(self, comp, 0, x, tab, self->w - x, style->fg,
                           style->bg);
    }

    else {
      ctui_widget_puts_cut(self, comp, 0, x, tab, self->w - x,
                           cur ? style->title_fg : style->dim_fg, style->bg);
    }

    x += w;
    ui->page_to[part_at] = self->x + x;
  }

  const CTUI_WM_VM *svm = ui->page == PAGE_VMS && ui->view == VIEW_SNAPS
                              ? ctui_wm_vms_snap_vm(ui)
                              : NULL;
  char title[192] = "";

  if (svm) {
    snprintf(title, sizeof title, " \xe2\x80\xba Snapshots of %s", svm->name);
  }

  else if (ui->page == PAGE_VMS && ui->view == VIEW_NEW) {
    snprintf(title, sizeof title, " \xe2\x80\xba New machine");
  }

  if (title[0] && x < self->w) {
    ctui_widget_puts_cut(self, comp, 0, x, title, self->w - x, style->title_fg,
                         style->bg);
    x += ctui_utf8_width(title);
  }

  char right[160];
  if (!ui->v.conn) {
    snprintf(right, sizeof right, "not connected");
  }

  else if (svm) {
    snprintf(right, sizeof right, "%d snapshot%s \xc2\xb7 Esc: back",
             ui->snap.count, ui->snap.count == 1 ? "" : "s");
  }

  else if (ui->page == PAGE_NETS) {
    snprintf(right, sizeof right, "%d network%s", ui->v.net_count,
             ui->v.net_count == 1 ? "" : "s");
  }

  else if (ui->page == PAGE_POOLS) {
    snprintf(right, sizeof right, "%d pool%s", ui->v.pool_count,
             ui->v.pool_count == 1 ? "" : "s");
  }

  else {
    int on = 0;
    for (int i = 0; i < ui->v.count; i++) {
      on += ctui_wm_vms_active(&ui->v.vms[i]);
    }

    snprintf(right, sizeof right, "%d running \xc2\xb7 %d VM%s", on,
             ui->v.count, ui->v.count == 1 ? "" : "s");
  }

  int width = ctui_utf8_width(right);
  char uri[300];
  snprintf(uri, sizeof uri, " \xc2\xb7 %s", ui->v.conn ? ui->v.uri : ui->uri);
  int room = self->w - x - width - 3;

  if (room > 4) {
    ctui_widget_puts_cut(self, comp, 0, x, uri, room, style->dim_fg, style->bg);
  }

  if (self->w > width + x + 2) {
    ctui_widget_puts(self, comp, 0, self->w - width - 1, right, style->dim_fg,
                     style->bg);
  }
}

void ctui_wm_vms_rules_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  VMS_UI *ui = self->widget_data;
  const CTUI_STYLE *style = &ui->sh.style;

  if (!ui->pv_cols) {
    return;
  }

  if (ctui_wm_appshell_splitter(self, comp, 1, ui->pv_x - 1, self->h - 2,
                                style->bg)) {
    return;
  }

  for (int r = 1; r < self->h - 1; r++) {
    ctui_widget_putc(self, comp, r, ui->pv_x - 1, 0x2502, style->dim_fg,
                     style->bg);
  }
}

void ctui_wm_vms_table_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  VMS_UI *ui = VMS_UI_OF(self, table_w);
  const CTUI_STYLE *style = &ui->sh.style;

  if (!ui->v.conn) {
    ctui_widget_puts_cut(self, comp, 1, 0,
                         ui->v.error[0] ? ui->v.error : "connecting…", self->w,
                         style->error_fg, style->bg);
    ctui_widget_puts_cut(self, comp, 2, 0, "trying again every few seconds",
                         self->w, style->dim_fg, style->bg);
    return;
  }

  if ((ui->page == PAGE_VMS && ui->view == VIEW_NEW) ||
      (ui->page != PAGE_VMS && ui->oview == OVIEW_FORM)) {
    ctui_form_render(self, comp);
    return;
  }

  ctui_table_render(self, comp);
  if (ui->page == PAGE_POOLS && ui->oview == OVIEW_VOLS) {
    if (!ui->vol.count && self->h > 1) {
      ctui_widget_puts_cut(self, comp, 1, 0, "no volumes: n makes one", self->w,
                           style->dim_fg, style->bg);
    }

    return;
  }

  if (ui->page == PAGE_NETS || ui->page == PAGE_POOLS) {
    if (!(ui->page == PAGE_NETS ? ui->v.net_count : ui->v.pool_count) &&
        self->h > 1) {
      ctui_widget_puts_cut(self, comp, 1, 0,
                           ui->page == PAGE_NETS ? "no networks here"
                                                 : "no storage pools here",
                           self->w, style->dim_fg, style->bg);
    }

    return;
  }

  if (ui->view == VIEW_SNAPS) {
    if (!ui->snap.count && self->h > 1) {
      ctui_widget_puts_cut(self, comp, 1, 0, "no snapshots: t takes one",
                           self->w, style->dim_fg, style->bg);
    }

    return;
  }

  if (!ui->v.count && self->h > 1) {
    ctui_widget_puts_cut(self, comp, 1, 0, "no virtual machines here", self->w,
                         style->dim_fg, style->bg);
  }
}

/* one line of the details pane: label (dim, padded) and text */
static void line(VMS_UI *ui, CTUI_WIDGET *self, CTUI_COMPOSITOR *comp, int *row,
                 const char *label, const char *text, unsigned char fg) {
  const CTUI_STYLE *style = &ui->sh.style;
  if (*row >= self->h) {
    return;
  }

  int x = 0;
  if (label) {
    ctui_widget_puts_cut(self, comp, *row, 0, label, self->w, style->dim_fg,
                         style->bg);
    x = 10;
  }

  if (text && x < self->w) {
    ctui_widget_puts_cut(self, comp, *row, x, text, self->w - x,
                         fg ? fg : style->fg, style->bg);
  }

  (*row)++;
}

/* the CPU history as bars, newest at the right */
static void graph(VMS_UI *ui, CTUI_WIDGET *self, CTUI_COMPOSITOR *comp, int row,
                  int x, int w, const CTUI_WM_VM *vm) {
  const CTUI_STYLE *style = &ui->sh.style;
  for (int c = 0; c < w; c++) {
    int i = vm->hist_count - w + c;
    if (i < 0) {
      ctui_widget_putc(self, comp, row, x + c, 0x2581, style->dim_fg,
                       style->bg);
      continue;
    }

    int level = (vm->hist[i] * 8 + 50) / 100; /* 0-8 eighths */
    ctui_widget_putc(self, comp, row, x + c,
                     level ? 0x2580 + (uint32_t)(level > 8 ? 8 : level)
                           : 0x2581,
                     level ? CTUI_COLOR_GREEN : style->dim_fg, style->bg);
  }
}

/* in a look: Task Manager's CPU history beside the CPU line, GRAPH_ROWS
 * high (the rows after it move down); 0 when it isn't drawn */
#define GRAPH_ROWS 3

static int drawn_graph(VMS_UI *ui, CTUI_WIDGET *self, CTUI_COMPOSITOR *comp,
                       int *row, int w, const CTUI_WM_VM *vm) {
  if (!ctui_drawn_on() || *row - 1 + GRAPH_ROWS > self->h) {
    return 0;
  }

  CTUI_LOOK_CONTROL control = {.kind = CTUI_LOOK_CTL_GRAPH,
                               .flags = CTUI_LOOK_CTL_BARE,
                               .samples = vm->hist,
                               .count = vm->hist_count};
  unsigned int id = ctui_drawn_live_id(&ui->cpu_graph, &control,
                                       ctui_drawn_look(), w, GRAPH_ROWS);

  if (!id) {
    return 0;
  }

  ctui_drawn_put(self, comp, *row - 1, 16, id, w, GRAPH_ROWS, ui->sh.style.bg);
  *row += GRAPH_ROWS - 1;
  return 1;
}

/* "2026-09-26 22:50" */
static void when(long long at_time, char *out, size_t cap) {
  time_t when = (time_t)at_time;
  struct tm tm;

  if (!at_time || !localtime_r(&when, &tm) ||
      !strftime(out, cap, "%Y-%m-%d %H:%M", &tm)) {
    snprintf(out, cap, "?");
  }
}

static const char *snap_state(const CTUI_WM_VMS_SNAP *snap) {
  return !strcmp(snap->state, "shutoff")         ? "shut off"
         : !strcmp(snap->state, "disk-snapshot") ? "disks only"
                                                 : snap->state;
}

/* the selected snapshot, in the details pane's place */
static void snap_render(VMS_UI *ui, CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  const CTUI_STYLE *style = &ui->sh.style;
  const CTUI_WM_VMS_SNAP *snap = ctui_wm_vms_snap_selected(ui);

  if (!snap) {
    return;
  }

  char buf[512];
  int row = 0;

  line(ui, self, comp, &row, NULL, snap->name, style->title_fg);
  if (snap->current) {
    line(ui, self, comp, &row, NULL, "current: the machine went on from here",
         CTUI_COLOR_GREEN);
  }

  row++;
  when(snap->created, buf, sizeof buf);
  line(ui, self, comp, &row, "Taken", buf, 0);
  line(ui, self, comp, &row, "It was", snap_state(snap), 0);
  const char *mem = !strcmp(snap->memory, "internal") ? "kept, in its disk"
                    : !strcmp(snap->memory, "external")
                        ? "kept, in a file of its own"
                        : "not kept: reverting leaves it shut off";

  line(ui, self, comp, &row, "Memory", snap->memory[0] ? mem : "unsaid", 0);
  if (snap->external) {
    snprintf(buf, sizeof buf, "%d, %d in overlay files (external)", snap->disks,
             snap->external);
  }

  else {
    snprintf(buf, sizeof buf, "%d, inside their images (internal)",
             snap->disks);
  }

  line(ui, self, comp, &row, "Disks", buf, 0);
  line(ui, self, comp, &row, "Parent", snap->parent[0] ? snap->parent : "none",
       0);

  if (snap->children) {
    snprintf(buf, sizeof buf, "%d", snap->children);
    line(ui, self, comp, &row, "Children", buf, 0);
  }

  if (snap->description[0]) {
    row++;
    const char *cur = snap->description;

    while (*cur && row < self->h) {
      const char *next;
      size_t len = ctui_util_wrap(cur, self->w, &next);

      snprintf(buf, sizeof buf, "%.*s", (int)len, cur);
      line(ui, self, comp, &row, NULL, buf, 0);
      cur = next;
    }
  }
}

/* text wrapped to the pane from row on, in fg */
static void wrapped(VMS_UI *ui, CTUI_WIDGET *self, CTUI_COMPOSITOR *comp,
                    int *row, const char *text, unsigned char fg) {
  char buf[512];
  for (const char *cur = text; *cur && *row < self->h;) {
    const char *next;
    size_t len = ctui_util_wrap(cur, self->w, &next);

    snprintf(buf, sizeof buf, "%.*s", (int)len, cur);
    line(ui, self, comp, row, NULL, buf, fg);

    if (next == cur) {
      break;
    }

    cur = next;
  }
}

static void net_render(VMS_UI *ui, CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  const CTUI_STYLE *style = &ui->sh.style;
  const CTUI_WM_VMS_NET *vms_net = ctui_wm_vms_net_selected(ui);

  if (!vms_net) {
    return;
  }

  char buf[320];
  int row = 0;

  line(ui, self, comp, &row, NULL, vms_net->info.name, style->title_fg);
  snprintf(buf, sizeof buf, "%s \xc2\xb7 autostart %s%s",
           vms_net->active ? "active" : "inactive",
           vms_net->autostart ? "on" : "off",
           vms_net->persistent ? "" : " \xc2\xb7 transient");
  line(ui, self, comp, &row, NULL, buf, vms_net->active ? CTUI_COLOR_GREEN : 0);
  row++;
  const char *mode =
      !vms_net->info.forward[0]                  ? "isolated (no way out)"
      : !strcmp(vms_net->info.forward, "nat")    ? "NAT to the host's"
                                                   " network"
      : !strcmp(vms_net->info.forward, "route")  ? "routed"
      : !strcmp(vms_net->info.forward, "open")   ? "open (routed, no "
                                                   "firewall)"
      : !strcmp(vms_net->info.forward, "bridge") ? "a host bridge"
                                                 : vms_net->info.forward;

  line(ui, self, comp, &row, "Mode", mode, 0);
  line(ui, self, comp, &row, "Bridge",
       vms_net->info.bridge[0] ? vms_net->info.bridge : "-", 0);
  line(ui, self, comp, &row, "Address",
       vms_net->info.ip[0] ? vms_net->info.ip : "-", 0);
  line(ui, self, comp, &row, "DHCP",
       vms_net->info.dhcp[0] ? vms_net->info.dhcp : "off", 0);
  row++;
  line(ui, self, comp, &row, "Used by",
       ui->net.user_count ? ui->net.users : "no running machine",
       ui->net.user_count ? 0 : style->dim_fg);
}

static void pool_render(VMS_UI *ui, CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  const CTUI_STYLE *style = &ui->sh.style;
  const CTUI_WM_VMS_POOL *pool = ctui_wm_vms_pool_selected(ui);

  if (!pool) {
    return;
  }

  char buf[320];
  char size_text[16];
  char used_text[16];
  char cur[16];
  int row = 0;

  line(ui, self, comp, &row, NULL, pool->name, style->title_fg);
  snprintf(buf, sizeof buf, "%s \xc2\xb7 autostart %s%s",
           pool->active ? "active" : "inactive", pool->autostart ? "on" : "off",
           pool->persistent ? "" : " \xc2\xb7 transient");
  line(ui, self, comp, &row, NULL, buf, pool->active ? CTUI_COLOR_GREEN : 0);
  row++;
  line(ui, self, comp, &row, "Type", pool->info.type[0] ? pool->info.type : "?",
       0);
  line(ui, self, comp, &row, "Path", pool->info.path[0] ? pool->info.path : "-",
       0);

  if (pool->active && pool->capacity) {
    ctui_wm_vms_human((double)pool->capacity, 1, size_text, sizeof size_text);
    ctui_wm_vms_human((double)pool->allocation, 1, used_text, sizeof used_text);
    ctui_wm_vms_human((double)pool->available, 1, cur, sizeof cur);
    snprintf(buf, sizeof buf, "%s \xc2\xb7 %s used \xc2\xb7 %s free", size_text,
             used_text, cur);
    line(ui, self, comp, &row, "Size", buf, 0);
    int box_w = self->w - 10;

    if (box_w > 4 && row < self->h) {
      int used =
          (int)((double)pool->allocation / (double)pool->capacity * box_w +
                0.5);
      for (int i = 0; i < box_w; i++) {
        ctui_widget_putc(self, comp, row, 10 + i, i < used ? 0x2588 : 0x2591,
                         i < used ? CTUI_COLOR_GREEN : style->dim_fg,
                         style->bg);
      }

      row++;
    }

    snprintf(buf, sizeof buf, "%d", pool->volumes);
    line(ui, self, comp, &row, "Volumes", pool->volumes >= 0 ? buf : "?", 0);
  }

  else if (!pool->active) {
    line(ui, self, comp, &row, "Size", "unknown while it's stopped",
         style->dim_fg);
  }
}

/* the new network / pool / volume form's side: what comes of it */
static void oform_render(VMS_UI *ui, CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  const CTUI_STYLE *style = &ui->sh.style;
  int row = 0;
  const CTUI_WM_VMS_POOL *pool = ctui_wm_vms_vol_pool(ui);
  char title[160];

  snprintf(title, sizeof title, "%s",
           ui->oform.kind == OFORM_NET    ? "A new network"
           : ui->oform.kind == OFORM_POOL ? "A new storage pool"
                                          : "A new volume");
  if (ui->oform.kind == OFORM_VOL && pool) {
    snprintf(title, sizeof title, "A new volume in %s", pool->name);
  }

  line(ui, self, comp, &row, NULL, title, style->title_fg);
  row++;

  if (ui->oform.err[0]) {
    wrapped(ui, self, comp, &row, ui->oform.err, style->error_fg);
    row++;
  }

  wrapped(ui, self, comp, &row,
          ui->oform.kind == OFORM_NET
              ? "The host gets the subnet's first address and hands the "
                "rest out by DHCP. It starts at once and with the host; "
                "machines get it as their network source. More: e edits "
                "its XML once it's made."
          : ui->oform.kind == OFORM_POOL
              ? "A folder of disk images (a \"dir\" pool), made if it "
                "isn't there. It starts at once and with the host. Other "
                "kinds (LVM, iSCSI, ...): virsh pool-define, or e on one "
                "to edit its XML."
              : "qcow2 grows as the machine writes to it (snapshots too); "
                "raw takes its whole size at once and is a little faster.",
          style->dim_fg);
}

/* a volume's details */
static void vol_render(VMS_UI *ui, CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  const CTUI_STYLE *style = &ui->sh.style;
  const CTUI_WM_VMS_POOL *pool = ctui_wm_vms_vol_pool(ui);
  int row = 0;
  char buf[320];
  char size_text[16];
  char used_text[16];

  snprintf(buf, sizeof buf, "pool %s \xc2\xb7 %d volume%s",
           pool ? pool->name : "?", ui->vol.count,
           ui->vol.count == 1 ? "" : "s");
  line(ui, self, comp, &row, NULL, buf, style->title_fg);
  const CTUI_WM_VMS_VOL *vms_vol = ctui_wm_vms_vol_selected(ui);

  if (!vms_vol) {
    return;
  }

  row++;
  line(ui, self, comp, &row, "Volume", vms_vol->name, 0);
  line(ui, self, comp, &row, "Format",
       vms_vol->format[0] ? vms_vol->format : "?", 0);
  ctui_wm_vms_human((double)vms_vol->capacity, 1, size_text, sizeof size_text);
  ctui_wm_vms_human((double)vms_vol->allocation, 1, used_text,
                    sizeof used_text);
  snprintf(buf, sizeof buf, "%s \xc2\xb7 %s used", size_text, used_text);
  line(ui, self, comp, &row, "Size", buf, 0);
  line(ui, self, comp, &row, "Path", vms_vol->path, 0);
}

/* what the form runs, instead of a machine's details */
static void new_render(VMS_UI *ui, CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  const CTUI_STYLE *style = &ui->sh.style;
  int row = 0;

  line(ui, self, comp, &row, NULL, "It runs", style->title_fg);
  wrapped(ui, self, comp, &row, ui->inst.cmd, style->dim_fg);
  row++;

  if (ui->inst.err[0]) {
    wrapped(ui, self, comp, &row, ui->inst.err, style->error_fg);
    row++;
  }

  wrapped(ui, self, comp, &row,
          "The machine starts on its installer and its screen opens in its "
          "viewer. OS: libosinfo's short id (osinfo-query os), empty = "
          "guess from the installer. More options: virt-manager, or e to "
          "edit its XML once it's made.",
          style->dim_fg);
}

void ctui_wm_vms_pv_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  VMS_UI *ui = self->widget_data;
  const CTUI_STYLE *style = &ui->sh.style;

  if (self->w <= 0) {
    return;
  }

  if (ui->page != PAGE_VMS && ui->oview == OVIEW_FORM) {
    oform_render(ui, self, comp);
    return;
  }

  if (ui->page == PAGE_POOLS && ui->oview == OVIEW_VOLS) {
    vol_render(ui, self, comp);
    return;
  }

  if (ui->page == PAGE_NETS) {
    net_render(ui, self, comp);
    return;
  }

  if (ui->page == PAGE_POOLS) {
    pool_render(ui, self, comp);
    return;
  }

  if (ui->view == VIEW_NEW) {
    new_render(ui, self, comp);
    return;
  }

  if (ui->view == VIEW_SNAPS) {
    snap_render(ui, self, comp);
    return;
  }

  CTUI_WM_VM *vm = ctui_wm_vms_selected(ui);
  if (self->w <= 0 || !vm || !ui->v.conn) {
    return;
  }

  char buf[512];
  char mem_text[16];
  char rss_text[16];
  int row = 0;

  if (ui->det.title[0]) {
    snprintf(buf, sizeof buf, "%s \xc2\xb7 %s", vm->name, ui->det.title);
    line(ui, self, comp, &row, NULL, buf, style->title_fg);
  }

  else {
    line(ui, self, comp, &row, NULL, vm->name, style->title_fg);
  }

  const char *why = ctui_wm_vms_reason_name(vm->state, vm->reason);
  const CTUI_WM_VMS_JOB *j = ctui_wm_vms_job_for(ui, vm->uuid);

  if (j) {
    snprintf(buf, sizeof buf, "%s \xc2\xb7 %s…",
             ctui_wm_vms_state_name(vm->state),
             ctui_wm_vms_action_name(j->action));
  }

  else {
    snprintf(buf, sizeof buf, "%s%s%s", ctui_wm_vms_state_name(vm->state),
             why ? " \xc2\xb7 " : "", why ? why : "");
  }

  line(ui, self, comp, &row, NULL, buf, state_fg(vm));
  ctui_wm_vms_human((double)vm->max_kib * 1024, 1, mem_text, sizeof mem_text);
  snprintf(buf, sizeof buf, "%d vCPU%s \xc2\xb7 %s \xc2\xb7 autostart %s",
           vm->vcpus, vm->vcpus == 1 ? "" : "s", mem_text,
           !vm->persistent ? "n/a (transient)"
           : vm->autostart ? "on"
                           : "off");
  line(ui, self, comp, &row, NULL, buf, style->dim_fg);
  buf[0] = '\0';
  const char *parts[] = {ui->det.os, ui->det.machine, ui->det.firmware};

  for (int i = 0; i < 3; i++) {
    if (parts[i][0]) {
      size_t len = strlen(buf);
      snprintf(buf + len, sizeof buf - len, "%s%s", len ? " \xc2\xb7 " : "",
               parts[i]);
    }
  }

  if (buf[0]) {
    line(ui, self, comp, &row, NULL, buf, style->dim_fg);
  }

  row++;

  if (ctui_wm_vms_active(vm) && vm->have_rates) {
    snprintf(buf, sizeof buf, "%3.0f%%", vm->rates.cpu);
    line(ui, self, comp, &row, "CPU", buf, 0);
    int gw = self->w - 16;

    if (gw > 4 && !drawn_graph(ui, self, comp, &row, gw, vm) &&
        row - 1 < self->h) {
      graph(ui, self, comp, row - 1, 16, gw, vm);
    }

    ctui_wm_vms_human((double)vm->mem_kib * 1024, 1, mem_text, sizeof mem_text);
    if (vm->last.rss_kib) {
      ctui_wm_vms_human((double)vm->last.rss_kib * 1024, 1, rss_text,
                        sizeof rss_text);
      snprintf(buf, sizeof buf, "%s \xc2\xb7 %s on the host", mem_text,
               rss_text);
    }

    else {
      snprintf(buf, sizeof buf, "%s", mem_text);
    }

    line(ui, self, comp, &row, "Memory", buf, 0);
    ctui_wm_vms_human(vm->rates.rd, 1, mem_text, sizeof mem_text);
    ctui_wm_vms_human(vm->rates.wr, 1, rss_text, sizeof rss_text);
    snprintf(buf, sizeof buf, "read %s/s \xc2\xb7 write %s/s", mem_text,
             rss_text);
    line(ui, self, comp, &row, "Disk", buf, 0);
    ctui_wm_vms_human(vm->rates.rx, 1, mem_text, sizeof mem_text);
    ctui_wm_vms_human(vm->rates.tx, 1, rss_text, sizeof rss_text);
    snprintf(buf, sizeof buf, "in %s/s \xc2\xb7 out %s/s", mem_text, rss_text);
    line(ui, self, comp, &row, "Net", buf, 0);
    row++;
  }

  for (int i = 0; i < ui->det.disk_count && i < CTUI_WM_VMS_DISKS; i++) {
    const CTUI_WM_VMS_DISK *disk = &ui->det.disks[i];
    snprintf(buf, sizeof buf, "%s%s%s%s", disk->target,
             strcmp(disk->device, "disk") ? " " : "",
             strcmp(disk->device, "disk") ? disk->device : "",
             disk->source[0] ? "" : " (empty)");
    line(ui, self, comp, &row, i ? NULL : "Disks", NULL, 0);

    if (row - 1 < self->h) {
      int x = 10;
      ctui_widget_puts_cut(self, comp, row - 1, x, buf, self->w - x, style->fg,
                           style->bg);
      x += ctui_utf8_width(buf) + 1;

      if (disk->source[0] && x < self->w) {
        ctui_widget_puts_cut(self, comp, row - 1, x, disk->source, self->w - x,
                             style->dim_fg, style->bg);
      }
    }
  }

  if (ui->det.disk_count > CTUI_WM_VMS_DISKS) {
    snprintf(buf, sizeof buf, "and %d more",
             ui->det.disk_count - CTUI_WM_VMS_DISKS);
    line(ui, self, comp, &row, NULL, buf, style->dim_fg);
  }

  for (int i = 0; i < ui->det.nic_count && i < CTUI_WM_VMS_NICS; i++) {
    const CTUI_WM_VMS_NIC *nic = &ui->det.nics[i];
    snprintf(buf, sizeof buf, "%s%s%s \xc2\xb7 %s%s%s", nic->source,
             nic->model[0] ? " \xc2\xb7 " : "", nic->model, nic->mac,
             nic->ip[0] ? " \xc2\xb7 " : "", nic->ip);
    line(ui, self, comp, &row, i ? NULL : "Network", buf, 0);
  }

  snprintf(buf, sizeof buf, "%s%s%s",
           ui->det.graphics[0] ? ui->det.graphics : "none",
           ui->det.looking_glass ? " \xc2\xb7 " : "",
           ui->det.looking_glass ? "looking-glass" : "");
  line(ui, self, comp, &row, "Display", buf, 0);

  if (ui->det.hostdevs) {
    snprintf(buf, sizeof buf, "%d device%s", ui->det.hostdevs,
             ui->det.hostdevs == 1 ? "" : "s");
    if (ui->det.pci_hostdevs) {
      size_t text_len = strlen(buf);
      snprintf(buf + text_len, sizeof buf - text_len, " (%d PCI)",
               ui->det.pci_hostdevs);
    }

    line(ui, self, comp, &row, "Passed", buf, 0);
  }

  if (ui->det.snapshots) {
    snprintf(buf, sizeof buf, "%d", ui->det.snapshots);
  }

  line(ui, self, comp, &row, "Snapshots", ui->det.snapshots ? buf : "none", 0);
  line(ui, self, comp, &row, "Viewer",
       ui->viewer[0] ? ui->viewer : "none installed", style->dim_fg);
}

void ctui_wm_vms_status_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  VMS_UI *ui = self->widget_data;
  ctui_wm_appshell_panel(self, 0, 0, self->w, self->h);
  const CTUI_STYLE *style = &ui->sh.style;
  const char *text = ui->status;
  CTUI_WM_VM *vm = ctui_wm_vms_selected(ui);

  if (!text[0] && ui->page != PAGE_VMS && ui->oview == OVIEW_FORM) {
    text =
        "\xe2\x86\x91\xe2\x86\x93 Tab move \xc2\xb7 \xe2\x86\x90\xe2\x86\x92 "
        "change \xc2\xb7 Enter on Create \xc2\xb7 Esc cancel";
  }

  if (!text[0] && ui->page == PAGE_POOLS && ui->oview == OVIEW_VOLS) {
    text = "n new volume \xc2\xb7 D delete \xc2\xb7 r read again \xc2\xb7 "
           "Esc back \xc2\xb7 q quit";
  }

  if (!text[0] && ui->page != PAGE_VMS) {
    text = ui->page == PAGE_NETS
               ? "s start \xc2\xb7 S stop \xc2\xb7 a autostart \xc2\xb7 n new "
                 "\xc2\xb7 e edit \xc2\xb7 D delete \xc2\xb7 m menu \xc2\xb7 "
                 "Tab page \xc2\xb7 q quit"
               : "s start \xc2\xb7 S stop \xc2\xb7 v volumes \xc2\xb7 a "
                 "autostart \xc2\xb7 n new \xc2\xb7 e edit \xc2\xb7 D delete "
                 "\xc2\xb7 r refresh \xc2\xb7 m menu \xc2\xb7 q quit";
  }

  if (!text[0] && ui->view == VIEW_NEW) {
    text =
        "\xe2\x86\x91\xe2\x86\x93 Tab move \xc2\xb7 \xe2\x86\x90\xe2\x86\x92 "
        "change \xc2\xb7 Enter on Create \xc2\xb7 Esc cancel";
  }

  if (!text[0] && ui->view == VIEW_SNAPS) {
    text = ctui_wm_vms_snap_selected(ui)
               ? "t take \xc2\xb7 r revert \xc2\xb7 D delete "
                 "\xc2\xb7 m menu \xc2\xb7 Esc back \xc2\xb7 q quit"
               : "t take a snapshot \xc2\xb7 Esc back \xc2\xb7 q quit";
  }

  if (!text[0]) {
    text = !vm ? "c new machine \xc2\xb7 Tab page \xc2\xb7 q quit"
           : ctui_wm_vms_running(vm)
               ? "v view \xc2\xb7 S shut down \xc2\xb7 r reboot \xc2\xb7 p "
                 "pause \xc2\xb7 F force off \xc2\xb7 n snapshots \xc2\xb7 m "
                 "menu \xc2\xb7 q quit"
           : vm->state == VIR_DOMAIN_PAUSED
               ? "p resume \xc2\xb7 v view \xc2\xb7 F force off \xc2\xb7 m "
                 "menu \xc2\xb7 q quit"
           : ctui_wm_vms_active(vm)
               ? "v view \xc2\xb7 F force off \xc2\xb7 m menu \xc2\xb7 q quit"
               : "s start \xc2\xb7 v view \xc2\xb7 a autostart \xc2\xb7 n "
                 "snapshots \xc2\xb7 e edit XML \xc2\xb7 c new \xc2\xb7 m menu "
                 "\xc2\xb7 Tab page \xc2\xb7 q quit";
  }

  ctui_widget_puts_cut(self, comp, 0, 1, text, self->w - 2,
                       ui->status[0]
                           ? ui->status_error ? style->error_fg : style->fg
                           : style->dim_fg,
                       style->bg);
}

void ctui_wm_vms_dlg_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  const CTUI_DIALOG *dialog = self->widget_data;
  if (dialog->open) {
    ctui_dialog_render(self, comp);
  }
}

/* --- the table's cells --- */

/* what the State column says while an action runs, NULL = the state */
static const char *doing(CTUI_WM_VMS_ACTION action) {
  switch (action) {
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

/* in a look: the current snapshot's dot, its indent before it */
int ctui_wm_vms_snap_cell_icon(void *ctx, int row, int col, CTUI_WIDGET *self,
                               CTUI_COMPOSITOR *comp, int line, int x, int w,
                               const CTUI_CELL *pen) {
  VMS_UI *ui = ctx;
  const CTUI_WM_VMS_SNAP *vms_snap = &ui->snap.list[row];
  int in = 2 * (vms_snap->depth > 8 ? 8 : vms_snap->depth);

  if (col != 0 || !vms_snap->current || !ctui_drawn_on() || w < in + 2) {
    return 0;
  }

  ctui_wm_appshell_picto(self, comp, line, x + in, 2, CTUI_LOOK_PICTO_DOT, 0, 0,
                         0, -1, "\xe2\x97\x8f", pen->fg, pen->bg);
  return in + 2; /* the text's indent drawn here */
}

const char *ctui_wm_vms_snap_cell(void *ctx, int row, int col, char *scratch,
                                  size_t cap) {
  VMS_UI *ui = ctx;
  const CTUI_WM_VMS_SNAP *vms_snap = &ui->snap.list[row];

  switch (col) {
  case 0: {
    int indent = vms_snap->depth > 8 ? 8 : vms_snap->depth;
    snprintf(scratch, cap, "%*s%s%s", indent * 2, "",
             vms_snap->current && !ctui_drawn_on() ? "\xe2\x97\x8f " : "",
             vms_snap->name);
    return scratch;
  }

  case 1:
    when(vms_snap->created, scratch, cap);
    return scratch;
  case 2:
    return snap_state(vms_snap);
  case 3:
    return !strcmp(vms_snap->memory, "internal") ||
                   !strcmp(vms_snap->memory, "external")
               ? "yes"
               : "";
  }

  return "";
}

const char *ctui_wm_vms_net_cell(void *ctx, int row, int col, char *scratch,
                                 size_t cap) {
  VMS_UI *ui = ctx;
  (void)scratch;
  (void)cap;
  const CTUI_WM_VMS_NET *net = &ui->v.nets[row];
  const CTUI_WM_VMS_JOB *j = ctui_wm_vms_job_for(ui, net->uuid);

  switch (col) {
  case 0:
    return net->info.name;
  case 1:
    return j ? "busy\xe2\x80\xa6" : net->active ? "active" : "inactive";
  case 2:
    return net->autostart ? "yes" : "";
  case 3:
    return net->info.forward[0] ? net->info.forward : "isolated";
  case 4:
    return net->info.ip;
  }

  return "";
}

const char *ctui_wm_vms_pool_cell(void *ctx, int row, int col, char *scratch,
                                  size_t cap) {
  VMS_UI *ui = ctx;
  const CTUI_WM_VMS_POOL *pool = &ui->v.pools[row];
  const CTUI_WM_VMS_JOB *j = ctui_wm_vms_job_for(ui, pool->uuid);

  switch (col) {
  case 0:
    return pool->name;
  case 1:
    return j                                              ? "busy\xe2\x80\xa6"
           : pool->state == VIR_STORAGE_POOL_BUILDING     ? "building"
           : pool->state == VIR_STORAGE_POOL_DEGRADED     ? "degraded"
           : pool->state == VIR_STORAGE_POOL_INACCESSIBLE ? "unreachable"
           : pool->active                                 ? "active"
                                                          : "inactive";
  case 2:
    return pool->autostart ? "yes" : "";
  case 3:
    return pool->info.type;
  case 4:
  case 5:
    if (!pool->active || !pool->capacity) {
      return "";
    }

    ctui_wm_vms_human((double)(col == 4 ? pool->capacity : pool->available), 0,
                      scratch, cap);
    return scratch;
  }

  return "";
}

const char *ctui_wm_vms_vol_cell(void *ctx, int row, int col, char *scratch,
                                 size_t cap) {
  VMS_UI *ui = ctx;
  const CTUI_WM_VMS_VOL *vms_vol = &ui->vol.list[row];

  switch (col) {
  case 0:
    return vms_vol->name;
  case 1:
    return vms_vol->format;
  case 2:
  case 3:
    ctui_wm_vms_human(
        (double)(col == 2 ? vms_vol->capacity : vms_vol->allocation), 0,
        scratch, cap);
    return scratch;
  }

  return "";
}

unsigned char ctui_wm_vms_net_row_fg(void *ctx, int row) {
  VMS_UI *ui = ctx;
  return ui->v.nets[row].active ? CTUI_COLOR_GREEN : 0;
}

unsigned char ctui_wm_vms_pool_row_fg(void *ctx, int row) {
  VMS_UI *ui = ctx;
  return ui->v.pools[row].active ? CTUI_COLOR_GREEN : 0;
}

unsigned char ctui_wm_vms_snap_row_fg(void *ctx, int row) {
  VMS_UI *ui = ctx;
  return ui->snap.list[row].current ? CTUI_COLOR_GREEN : 0;
}

const char *ctui_wm_vms_cell(void *ctx, int row, int col, char *scratch,
                             size_t cap) {
  VMS_UI *ui = ctx;
  const CTUI_WM_VM *vm = &ui->v.vms[row];
  int live = ctui_wm_vms_active(vm) && vm->have_rates;

  switch (col) {
  case 0:
    return vm->name;
  case 1: {
    const CTUI_WM_VMS_JOB *j = ctui_wm_vms_job_for(ui, vm->uuid);
    const char *doing_text = j ? doing(j->action) : NULL;
    return doing_text ? doing_text : ctui_wm_vms_state_name(vm->state);
  }

  case 2:
    if (!live) {
      return "";
    }

    snprintf(scratch, cap, "%.0f%%", vm->rates.cpu);
    return scratch;
  case 3:
    ctui_wm_vms_human(
        (double)(ctui_wm_vms_active(vm) ? vm->mem_kib : vm->max_kib) * 1024, 0,
        scratch, cap);
    return scratch;
  case 4:
  case 5: {
    if (!live) {
      return "";
    }

    double ratio =
        col == 4 ? vm->rates.rd + vm->rates.wr : vm->rates.rx + vm->rates.tx;
    if (ratio < 1) {
      return "\xc2\xb7"; /* idle */
    }

    ctui_wm_vms_human(ratio, 0, scratch, cap);
    size_t len = strlen(scratch);

    snprintf(scratch + len, cap - len, "/s");
    return scratch;
  }
  }

  return "";
}

/* in a look: the State column's light, its colour state_fg's; a machine
 * that isn't running a ring */
int ctui_wm_vms_cell_icon(void *ctx, int row, int col, CTUI_WIDGET *self,
                          CTUI_COMPOSITOR *comp, int line, int x, int w,
                          const CTUI_CELL *pen) {
  VMS_UI *ui = ctx;
  const CTUI_WM_VM *vm = &ui->v.vms[row];

  if (col != 1 || !ctui_drawn_on() || w < 3) {
    return 0;
  }

  unsigned char fg = state_fg(vm);
  long tint = fg == CTUI_COLOR_GREEN    ? 0x2eb82eL
              : fg == CTUI_COLOR_YELLOW ? 0xe8b010L
              : fg == CTUI_COLOR_RED    ? 0xd83030L
                                        : -1;
  int count =
      ctui_wm_appshell_picto(self, comp, line, x, w, CTUI_LOOK_PICTO_DOT,
                             fg != 0, 1, !fg, tint, NULL, pen->fg, pen->bg);

  return count ? count + 1 : 0; /* and a space */
}

unsigned char ctui_wm_vms_row_fg(void *ctx, int row) {
  VMS_UI *ui = ctx;
  return state_fg(&ui->v.vms[row]);
}
