/* ctui-vms: the layout, the drawing, the tables' cells */
#define _GNU_SOURCE

#include "vms_internal.h"

#include "look/drawn.h"

#include <stdio.h>
#include <string.h>
#include <time.h>

static const char *const g_page_names[PAGES] = {"Machines", "Networks",
                                                "Storage"};
static int g_table_w, g_pv_x, g_pv_w;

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

void ctui_wm_vms_header_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  layout_panes(comp->cols);
  self->x = 0;
  self->y = 0;
  self->w = comp->cols;
  self->h = 1;
}

void ctui_wm_vms_table_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  self->x = 1;
  self->y = 1;
  self->w = g_table_w - 2;
  self->h = comp->rows - 2;
}

void ctui_wm_vms_pv_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  self->x = g_pv_x + 1;
  self->y = 1;
  self->w = g_pv_w > 1 ? g_pv_w - 2 : 0;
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
  const CTUI_STYLE *st = &g_sh.style;
  int x = 1;
  /* in the look 95's tabs on the face, else [the shown one] */
  int look = ctui_wm_appshell_bar(self, 0, 0, self->w);
  for (int p = 0; p < PAGES; p++) {
    char tab[32];
    int cur = p == g_page;
    snprintf(tab, sizeof tab, cur && !look ? "[%s]" : " %s ", g_page_names[p]);
    int w = ctui_utf8_width(tab);
    g_page_from[p] = self->x + x;
    if (look && x + w <= self->w &&
        ctui_wm_appshell_sheet_tab(self, 0, x, w, cur)) {
      ctui_widget_puts_cut(self, comp, 0, x, tab, self->w - x, st->fg, st->bg);
    } else {
      ctui_widget_puts_cut(self, comp, 0, x, tab, self->w - x,
                           cur ? st->title_fg : st->dim_fg, st->bg);
    }
    x += w;
    g_page_to[p] = self->x + x;
  }
  const CTUI_WM_VM *svm =
      g_page == PAGE_VMS && g_view == VIEW_SNAPS ? ctui_wm_vms_snap_vm() : NULL;
  char title[192] = "";
  if (svm) {
    snprintf(title, sizeof title, " \xe2\x80\xba Snapshots of %s", svm->name);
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
      on += ctui_wm_vms_active(&g_v.vms[i]);
    }
    snprintf(right, sizeof right, "%d running \xc2\xb7 %d VM%s", on, g_v.count,
             g_v.count == 1 ? "" : "s");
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

void ctui_wm_vms_rules_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  const CTUI_STYLE *st = &g_sh.style;
  if (!g_pv_w) {
    return;
  }
  if (ctui_wm_appshell_splitter(self, comp, 1, g_pv_x - 1, self->h - 2,
                                st->bg)) {
    return;
  }
  for (int r = 1; r < self->h - 1; r++) {
    ctui_widget_putc(self, comp, r, g_pv_x - 1, 0x2502, st->dim_fg, st->bg);
  }
}

void ctui_wm_vms_table_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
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
      ctui_widget_puts_cut(self, comp, 1, 0, "no volumes: n makes one", self->w,
                           st->dim_fg, st->bg);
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
    ctui_widget_puts_cut(self, comp, 1, 0, "no virtual machines here", self->w,
                         st->dim_fg, st->bg);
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

/* in a look: Task Manager's CPU history beside the CPU line, GRAPH_ROWS
 * high (the rows after it move down); 0 when it isn't drawn */
#define GRAPH_ROWS 3
CTUI_DRAWN_LIVE g_cpu_graph;

static int drawn_graph(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp, int *row,
                       int w, const CTUI_WM_VM *vm) {
  if (!ctui_drawn_on() || *row - 1 + GRAPH_ROWS > self->h) {
    return 0;
  }
  CTUI_LOOK_CONTROL c = {.kind = CTUI_LOOK_CTL_GRAPH,
                         .flags = CTUI_LOOK_CTL_BARE,
                         .samples = vm->hist,
                         .count = vm->hist_count};
  unsigned int id =
      ctui_drawn_live_id(&g_cpu_graph, &c, ctui_drawn_look(), w, GRAPH_ROWS);
  if (!id) {
    return 0;
  }
  ctui_drawn_put(self, comp, *row - 1, 16, id, w, GRAPH_ROWS, g_sh.style.bg);
  *row += GRAPH_ROWS - 1;
  return 1;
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
  const CTUI_WM_VMS_SNAP *sn = ctui_wm_vms_snap_selected();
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
    snprintf(buf, sizeof buf, "%d, inside their images (internal)", sn->disks);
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
  const CTUI_WM_VMS_NET *n = ctui_wm_vms_net_selected();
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
  const char *mode = !n->info.forward[0]               ? "isolated (no way out)"
                     : !strcmp(n->info.forward, "nat") ? "NAT to the host's"
                                                         " network"
                     : !strcmp(n->info.forward, "route")  ? "routed"
                     : !strcmp(n->info.forward, "open")   ? "open (routed, no "
                                                            "firewall)"
                     : !strcmp(n->info.forward, "bridge") ? "a host bridge"
                                                          : n->info.forward;
  line(self, comp, &row, "Mode", mode, 0);
  line(self, comp, &row, "Bridge", n->info.bridge[0] ? n->info.bridge : "-", 0);
  line(self, comp, &row, "Address", n->info.ip[0] ? n->info.ip : "-", 0);
  line(self, comp, &row, "DHCP", n->info.dhcp[0] ? n->info.dhcp : "off", 0);
  row++;
  line(self, comp, &row, "Used by",
       g_net_user_count ? g_net_users : "no running machine",
       g_net_user_count ? 0 : st->dim_fg);
}

static void pool_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  const CTUI_STYLE *st = &g_sh.style;
  const CTUI_WM_VMS_POOL *p = ctui_wm_vms_pool_selected();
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
    ctui_wm_vms_human((double)p->capacity, 1, a, sizeof a);
    ctui_wm_vms_human((double)p->allocation, 1, b, sizeof b);
    ctui_wm_vms_human((double)p->available, 1, c, sizeof c);
    snprintf(buf, sizeof buf, "%s \xc2\xb7 %s used \xc2\xb7 %s free", a, b, c);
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
    line(self, comp, &row, "Size", "unknown while it's stopped", st->dim_fg);
  }
}

/* the new network / pool / volume form's side: what comes of it */
static void oform_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  const CTUI_STYLE *st = &g_sh.style;
  int row = 0;
  const CTUI_WM_VMS_POOL *p = ctui_wm_vms_vol_pool();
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
  const CTUI_WM_VMS_POOL *p = ctui_wm_vms_vol_pool();
  int row = 0;
  char buf[320], a[16], b[16];
  snprintf(buf, sizeof buf, "pool %s \xc2\xb7 %d volume%s", p ? p->name : "?",
           g_vol_count, g_vol_count == 1 ? "" : "s");
  line(self, comp, &row, NULL, buf, st->title_fg);
  const CTUI_WM_VMS_VOL *v = ctui_wm_vms_vol_selected();
  if (!v) {
    return;
  }
  row++;
  line(self, comp, &row, "Volume", v->name, 0);
  line(self, comp, &row, "Format", v->format[0] ? v->format : "?", 0);
  ctui_wm_vms_human((double)v->capacity, 1, a, sizeof a);
  ctui_wm_vms_human((double)v->allocation, 1, b, sizeof b);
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

void ctui_wm_vms_pv_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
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
  CTUI_WM_VM *vm = ctui_wm_vms_selected();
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
  const CTUI_WM_VMS_JOB *j = ctui_wm_vms_job_for(vm->uuid);
  if (j) {
    snprintf(buf, sizeof buf, "%s \xc2\xb7 %s…",
             ctui_wm_vms_state_name(vm->state),
             ctui_wm_vms_action_name(j->action));
  } else {
    snprintf(buf, sizeof buf, "%s%s%s", ctui_wm_vms_state_name(vm->state),
             why ? " \xc2\xb7 " : "", why ? why : "");
  }
  line(self, comp, &row, NULL, buf, state_fg(vm));
  ctui_wm_vms_human((double)vm->max_kib * 1024, 1, a, sizeof a);
  snprintf(buf, sizeof buf, "%d vCPU%s \xc2\xb7 %s \xc2\xb7 autostart %s",
           vm->vcpus, vm->vcpus == 1 ? "" : "s", a,
           !vm->persistent ? "n/a (transient)"
           : vm->autostart ? "on"
                           : "off");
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

  if (ctui_wm_vms_active(vm) && vm->have_rates) {
    snprintf(buf, sizeof buf, "%3.0f%%", vm->rates.cpu);
    line(self, comp, &row, "CPU", buf, 0);
    int gw = self->w - 16;
    if (gw > 4 && !drawn_graph(self, comp, &row, gw, vm) &&
        row - 1 < self->h) {
      graph(self, comp, row - 1, 16, gw, vm);
    }
    ctui_wm_vms_human((double)vm->mem_kib * 1024, 1, a, sizeof a);
    if (vm->last.rss_kib) {
      ctui_wm_vms_human((double)vm->last.rss_kib * 1024, 1, b, sizeof b);
      snprintf(buf, sizeof buf, "%s \xc2\xb7 %s on the host", a, b);
    } else {
      snprintf(buf, sizeof buf, "%s", a);
    }
    line(self, comp, &row, "Memory", buf, 0);
    ctui_wm_vms_human(vm->rates.rd, 1, a, sizeof a);
    ctui_wm_vms_human(vm->rates.wr, 1, b, sizeof b);
    snprintf(buf, sizeof buf, "read %s/s \xc2\xb7 write %s/s", a, b);
    line(self, comp, &row, "Disk", buf, 0);
    ctui_wm_vms_human(vm->rates.rx, 1, a, sizeof a);
    ctui_wm_vms_human(vm->rates.tx, 1, b, sizeof b);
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
  snprintf(buf, sizeof buf, "%s%s%s",
           g_det.graphics[0] ? g_det.graphics : "none",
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

void ctui_wm_vms_status_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  ctui_wm_appshell_panel(self, 0, 0, self->w, self->h);
  const CTUI_STYLE *st = &g_sh.style;
  const char *text = g_status;
  CTUI_WM_VM *vm = ctui_wm_vms_selected();
  if (!text[0] && g_page != PAGE_VMS && g_oview == OVIEW_FORM) {
    text =
        "\xe2\x86\x91\xe2\x86\x93 Tab move \xc2\xb7 \xe2\x86\x90\xe2\x86\x92 "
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
    text =
        "\xe2\x86\x91\xe2\x86\x93 Tab move \xc2\xb7 \xe2\x86\x90\xe2\x86\x92 "
        "change \xc2\xb7 Enter on Create \xc2\xb7 Esc cancel";
  }
  if (!text[0] && g_view == VIEW_SNAPS) {
    text = ctui_wm_vms_snap_selected()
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
                       g_status[0] ? g_status_error ? st->error_fg : st->fg
                                   : st->dim_fg,
                       st->bg);
}

void ctui_wm_vms_dlg_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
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

/* in a look: the current snapshot's dot, its indent before it */
int ctui_wm_vms_snap_cell_icon(void *ctx, int row, int col, CTUI_WIDGET *self,
                               CTUI_COMPOSITOR *comp, int line, int x, int w,
                               const CTUI_CELL *pen) {
  (void)ctx;
  const CTUI_WM_VMS_SNAP *sn = &g_snaps[row];
  int in = 2 * (sn->depth > 8 ? 8 : sn->depth);
  if (col != 0 || !sn->current || !ctui_drawn_on() || w < in + 2) {
    return 0;
  }
  ctui_wm_appshell_picto(self, comp, line, x + in, 2, CTUI_LOOK_PICTO_DOT, 0,
                         0, 0, -1, "\xe2\x97\x8f", pen->fg, pen->bg);
  return in + 2; /* the text's indent drawn here */
}

const char *ctui_wm_vms_snap_cell(void *ctx, int row, int col, char *scratch,
                                  size_t cap) {
  (void)ctx;
  const CTUI_WM_VMS_SNAP *sn = &g_snaps[row];
  switch (col) {
  case 0: {
    int indent = sn->depth > 8 ? 8 : sn->depth;
    snprintf(scratch, cap, "%*s%s%s", indent * 2, "",
             sn->current && !ctui_drawn_on() ? "\xe2\x97\x8f " : "",
             sn->name);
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

const char *ctui_wm_vms_net_cell(void *ctx, int row, int col, char *scratch,
                                 size_t cap) {
  (void)ctx;
  (void)scratch;
  (void)cap;
  const CTUI_WM_VMS_NET *n = &g_v.nets[row];
  const CTUI_WM_VMS_JOB *j = ctui_wm_vms_job_for(n->uuid);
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

const char *ctui_wm_vms_pool_cell(void *ctx, int row, int col, char *scratch,
                                  size_t cap) {
  (void)ctx;
  const CTUI_WM_VMS_POOL *p = &g_v.pools[row];
  const CTUI_WM_VMS_JOB *j = ctui_wm_vms_job_for(p->uuid);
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
    ctui_wm_vms_human((double)(col == 4 ? p->capacity : p->available), 0,
                      scratch, cap);
    return scratch;
  }
  return "";
}

const char *ctui_wm_vms_vol_cell(void *ctx, int row, int col, char *scratch,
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
    ctui_wm_vms_human((double)(col == 2 ? v->capacity : v->allocation), 0,
                      scratch, cap);
    return scratch;
  }
  return "";
}

unsigned char ctui_wm_vms_obj_row_fg(void *ctx, int row) {
  int on = ctx == &g_net_table ? g_v.nets[row].active : g_v.pools[row].active;
  return on ? CTUI_COLOR_GREEN : 0;
}

unsigned char ctui_wm_vms_snap_row_fg(void *ctx, int row) {
  (void)ctx;
  return g_snaps[row].current ? CTUI_COLOR_GREEN : 0;
}

const char *ctui_wm_vms_cell(void *ctx, int row, int col, char *scratch,
                             size_t cap) {
  (void)ctx;
  const CTUI_WM_VM *vm = &g_v.vms[row];
  int live = ctui_wm_vms_active(vm) && vm->have_rates;
  switch (col) {
  case 0:
    return vm->name;
  case 1: {
    const CTUI_WM_VMS_JOB *j = ctui_wm_vms_job_for(vm->uuid);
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
    ctui_wm_vms_human(
        (double)(ctui_wm_vms_active(vm) ? vm->mem_kib : vm->max_kib) * 1024, 0,
        scratch, cap);
    return scratch;
  case 4:
  case 5: {
    if (!live) {
      return "";
    }
    double r =
        col == 4 ? vm->rates.rd + vm->rates.wr : vm->rates.rx + vm->rates.tx;
    if (r < 1) {
      return "\xc2\xb7"; /* idle */
    }
    ctui_wm_vms_human(r, 0, scratch, cap);
    size_t l = strlen(scratch);
    snprintf(scratch + l, cap - l, "/s");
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
  (void)ctx;
  const CTUI_WM_VM *vm = &g_v.vms[row];
  if (col != 1 || !ctui_drawn_on() || w < 3) {
    return 0;
  }
  unsigned char fg = state_fg(vm);
  long tint = fg == CTUI_COLOR_GREEN    ? 0x2eb82eL
              : fg == CTUI_COLOR_YELLOW ? 0xe8b010L
              : fg == CTUI_COLOR_RED    ? 0xd83030L
                                        : -1;
  int n = ctui_wm_appshell_picto(self, comp, line, x, w, CTUI_LOOK_PICTO_DOT,
                                 fg != 0, 1, !fg, tint, NULL, pen->fg, pen->bg);
  return n ? n + 1 : 0; /* and a space */
}

unsigned char ctui_wm_vms_row_fg(void *ctx, int row) {
  (void)ctx;
  return state_fg(&g_v.vms[row]);
}
