/* clock_gettime(), strdup() */
#define _POSIX_C_SOURCE 200809L

#include "vmsbar.h"

#include "base/config.h"
#include "base/hub.h"
#include "look/drawn.h"
#include "widgets/runtime.h"

#include <libvirt/virterror.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

/* how often it tries again without libvirt */
#define VMSBAR_RETRY_MS 10000

/* the config's libvirt URI, from the plugin's init() (the widget slot
 * takes no config) */
static char g_default_uri[256];

void ctui_wm_vmsbar_default_uri(const char *uri) {
  snprintf(g_default_uri, sizeof g_default_uri, "%s", uri ? uri : "");
}

CTUI_WM_VMSBAR ctui_wm_vmsbar_make(void) {
  return (CTUI_WM_VMSBAR){.fg = CTUI_COLOR_DEFAULT,
                          .bg = CTUI_COLOR_DEFAULT,
                          .dim_fg = CTUI_COLOR_BLUE,
                          .bar_fg = CTUI_COLOR_CYAN,
                          .every_ms = 2000,
                          .host_cpu = -1,
                          .host_mem = -1};
}

void ctui_wm_vmsbar_rates(const CTUI_WM_VMSBAR_VM *prev, int prev_n,
                          CTUI_WM_VMSBAR_VM *cur, int count, long long dt_ms) {
  for (int i = 0; i < count; i++) {
    cur[i].cpu_pct = -1;
    for (int k = 0; k < prev_n && dt_ms > 0; k++) {
      if (strcmp(prev[k].uuid, cur[i].uuid) != 0) {
        continue;
      }

      if (cur[i].cpu_ns >= prev[k].cpu_ns) {
        double pct =
            (double)(cur[i].cpu_ns - prev[k].cpu_ns) /
            ((double)dt_ms * 1e6 * (cur[i].vcpus > 0 ? cur[i].vcpus : 1)) *
            100.0;
        cur[i].cpu_pct = pct > 100 ? 100 : (int)(pct + 0.5);
      }

      else {
        cur[i].cpu_pct = 0; /* restarted meanwhile */
      }
    }
  }
}

int ctui_wm_vmsbar_stat(const char *line, unsigned long long *busy,
                        unsigned long long *total) {
  unsigned long long ticks[8] = {0};
  if (strncmp(line, "cpu ", 4) != 0 ||
      sscanf(line + 4, "%llu %llu %llu %llu %llu %llu %llu %llu", &ticks[0],
             &ticks[1], &ticks[2], &ticks[3], &ticks[4], &ticks[5], &ticks[6],
             &ticks[7]) < 4) {
    return -1;
  }

  *total = 0;
  for (int i = 0; i < 8; i++) {
    *total += ticks[i];
  }

  *busy = *total - ticks[3] - ticks[4]; /* idle and iowait aren't busy */
  return 0;
}

int ctui_wm_vmsbar_mem(const char *meminfo) {
  unsigned long long total = 0;
  unsigned long long avail = 0;
  const char *text = strstr(meminfo, "MemTotal:");
  const char *found = strstr(meminfo, "MemAvailable:");

  if (!text || !found || sscanf(text + 9, "%llu", &total) != 1 ||
      sscanf(found + 13, "%llu", &avail) != 1 || !total || avail > total) {
    return -1;
  }

  return (int)((double)(total - avail) * 100 / (double)total + 0.5);
}

void ctui_wm_vmsbar_line(const CTUI_WM_VMSBAR *vmsbar, char *out, size_t cap) {
  size_t written = (size_t)snprintf(out, cap, "\xe2\xac\xa2 ");
  if (vmsbar->error[0]) {
    snprintf(out + written, cap - written, "%s", vmsbar->error);
    return;
  }

  if (!vmsbar->count) {
    written += (size_t)snprintf(out + written, cap - written, "none");
  }

  for (int i = 0; i < vmsbar->count && written < cap; i++) {
    const CTUI_WM_VMSBAR_VM *machine = &vmsbar->vms[i];
    char pct[8] = "";

    if (machine->cpu_pct >= 0) {
      snprintf(pct, sizeof pct, " %d%%", machine->cpu_pct);
    }

    written += (size_t)snprintf(out + written, cap - written, "%s%s%s",
                                i ? " \xc2\xb7 " : "", machine->name, pct);
  }

  if (vmsbar->host_cpu >= 0 && written < cap) {
    snprintf(out + written, cap - written, " \xe2\x94\x82 host %d%%",
             vmsbar->host_cpu);
  }
}

static long long mono_ms(void) {
  struct timespec now;
  clock_gettime(CLOCK_MONOTONIC, &now);
  return (long long)now.tv_sec * 1000 + now.tv_nsec / 1000000;
}

static void quiet(void *ctx, virErrorPtr vir_err) {
  (void)ctx;
  (void)vir_err;
}

static int busier(const void *a, const void *b) {
  const CTUI_WM_VMSBAR_VM *x = a;
  const CTUI_WM_VMSBAR_VM *y = b;

  if (x->cpu_pct != y->cpu_pct) {
    return y->cpu_pct - x->cpu_pct;
  }

  return strcmp(x->name, y->name);
}

/* the host's CPU and memory, from /proc */
static void host_sample(CTUI_WM_VMSBAR *vmsbar) {
  char buf[4096];
  FILE *file = fopen("/proc/stat", "r");
  unsigned long long busy;
  unsigned long long total;

  if (file && fgets(buf, sizeof buf, file) &&
      ctui_wm_vmsbar_stat(buf, &busy, &total) == 0) {
    if (vmsbar->host_total && total > vmsbar->host_total) {
      vmsbar->host_cpu = (int)((double)(busy - vmsbar->host_busy) * 100 /
                                   (double)(total - vmsbar->host_total) +
                               0.5);
    }

    vmsbar->host_busy = busy;
    vmsbar->host_total = total;
  }

  if (file) {
    fclose(file);
  }

  file = fopen("/proc/meminfo", "r");
  size_t got = file ? fread(buf, 1, sizeof buf - 1, file) : 0;

  buf[got] = '\0';
  if (file) {
    fclose(file);
  }

  vmsbar->host_mem = ctui_wm_vmsbar_mem(buf);
}

/* the running machines, read again: 0, or -1 (the connection's gone) */
static int vms_sample(CTUI_WM_VMSBAR *vmsbar) {
  virDomainPtr *doms = NULL;
  int total = virConnectListAllDomains(vmsbar->conn, &doms,
                                       VIR_CONNECT_LIST_DOMAINS_ACTIVE);

  if (total < 0) {
    return -1;
  }

  CTUI_WM_VMSBAR_VM cur[CTUI_WM_VMSBAR_MAX];
  int count = 0;

  for (int i = 0; i < total; i++) {
    virDomainInfo info;
    if (count < CTUI_WM_VMSBAR_MAX && virDomainGetInfo(doms[i], &info) == 0) {
      CTUI_WM_VMSBAR_VM *machine = &cur[count++];
      snprintf(machine->name, sizeof machine->name, "%s",
               virDomainGetName(doms[i]));
      virDomainGetUUIDString(doms[i], machine->uuid);
      machine->cpu_ns = info.cpuTime;
      machine->vcpus = info.nrVirtCpu;
      machine->mem_kib = info.memory;
    }

    virDomainFree(doms[i]);
  }

  free(doms);
  long long now = mono_ms();

  ctui_wm_vmsbar_rates(vmsbar->vms, vmsbar->count, cur, count,
                       vmsbar->sampled_ms ? now - vmsbar->sampled_ms : 0);
  qsort(cur, (size_t)count, sizeof *cur, busier);
  memcpy(vmsbar->vms, cur, (size_t)count * sizeof *cur);
  vmsbar->count = count;
  vmsbar->sampled_ms = now;

  return 0;
}

static int on_timer(CTUI_WIDGET *self, CTUI_EVENT *event) {
  (void)event;
  CTUI_WM_VMSBAR *vmsbar = self->widget_data;

  host_sample(vmsbar);
  if (!vmsbar->conn) {
    virSetErrorFunc(NULL, quiet);
    vmsbar->conn = virConnectOpenReadOnly(vmsbar->uri[0] ? vmsbar->uri : NULL);

    if (!vmsbar->conn) {
      snprintf(vmsbar->error, sizeof vmsbar->error, "no libvirt");
      ctui_timer_cancel(vmsbar->timer);
      vmsbar->timer = ctui_timer_register(VMSBAR_RETRY_MS, self, on_timer);

      return 1;
    }

    vmsbar->error[0] = '\0';
    vmsbar->count = 0;
    vmsbar->sampled_ms = 0;
    ctui_timer_cancel(vmsbar->timer);
    vmsbar->timer = ctui_timer_register(vmsbar->every_ms, self, on_timer);
  }

  if (vms_sample(vmsbar) != 0) {
    virConnectClose(vmsbar->conn);
    vmsbar->conn = NULL;
    snprintf(vmsbar->error, sizeof vmsbar->error, "libvirt went away");
  }

  return 1;
}

/* a row: "label ━━━━──── 12%  extra" */
static void bar_row(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp,
                    const CTUI_WM_VMSBAR *vmsbar, int row, const char *label,
                    int pct, const char *extra) {
  int line_w = self->w / 3;
  line_w = line_w < 6 ? 6 : line_w > 20 ? 20 : line_w;
  ctui_widget_puts_cut(self, comp, row, 0, label, line_w - 1, vmsbar->fg,
                       vmsbar->bg);
  char tail[32];

  /* one width for every row, so the bars end in one column */
  if (pct >= 0) {
    snprintf(tail, sizeof tail, "%4d%% %7s", pct, extra);
  }

  else {
    snprintf(tail, sizeof tail, "   - %7s", extra);
  }

  int width = ctui_utf8_width(tail);
  int box_w = self->w - line_w - width - 1;
  CTUI_LOOK_CONTROL level = {
      .kind = CTUI_LOOK_CTL_LEVEL, .value = pct > 0 ? pct : 0, .max = 100};

  if (box_w > 0 &&
      ctui_drawn_or_text(self, comp, row, line_w, &level, box_w, NULL, box_w,
                         vmsbar->bar_fg, vmsbar->bg)) {
    box_w = 0; /* drawn in the look */
  }

  for (int i = 0; i < box_w; i++) {
    int on = pct > 0 && i < (box_w * pct + 50) / 100;
    ctui_widget_puts(self, comp, row, line_w + i,
                     on ? "\xe2\x94\x81" : "\xe2\x94\x80",
                     on ? vmsbar->bar_fg : vmsbar->dim_fg, vmsbar->bg);
  }

  ctui_widget_puts_cut(self, comp, row, self->w - width, tail, width,
                       vmsbar->dim_fg, vmsbar->bg);
}

void ctui_wm_vmsbar_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  CTUI_WM_VMSBAR *vmsbar = self->widget_data;
  if (self->w <= 0 || self->h <= 0) {
    return;
  }

  if (self->h == 1 || vmsbar->error[0]) {
    char text[512];
    ctui_wm_vmsbar_line(vmsbar, text, sizeof text);
    ctui_widget_puts_cut(self, comp, 0, 0, text, self->w,
                         vmsbar->error[0] ? vmsbar->dim_fg : vmsbar->fg,
                         vmsbar->bg);

    return;
  }

  int row = 0;
  for (int i = 0; i < vmsbar->count && row < self->h - 1; i++, row++) {
    char mem[16];
    snprintf(mem, sizeof mem, "%.1fG",
             (double)vmsbar->vms[i].mem_kib / 1048576.0);
    bar_row(self, comp, vmsbar, row, vmsbar->vms[i].name,
            vmsbar->vms[i].cpu_pct, mem);
  }

  if (!vmsbar->count && row < self->h - 1) {
    ctui_widget_puts_cut(self, comp, row++, 0, "no machines running", self->w,
                         vmsbar->dim_fg, vmsbar->bg);
  }

  char mem[16] = "";
  if (vmsbar->host_mem >= 0) {
    snprintf(mem, sizeof mem, "mem %d%%", vmsbar->host_mem);
  }

  bar_row(self, comp, vmsbar, self->h - 1, "host", vmsbar->host_cpu, mem);
}

/* a click: ctui-vms in a tab (the hub's "app" command) */
static int handle_mouse(CTUI_WIDGET *self, CTUI_EVENT *event) {
  const CTUI_MOUSE_EVENT_DATA *mouse = event->event_data;
  if (ctui_widget_contains(self, mouse->row, mouse->col)) {
    ctui_pointer_shape("pointer"); /* a click opens ctui-vms */
  }

  if (mouse->action != CTUI_MOUSE_PRESS || mouse->button != 0 ||
      !ctui_widget_contains(self, mouse->row, mouse->col)) {
    return 0;
  }

  const char *home = getenv("HOME");
  CTUI_BUF line = {0};

  ctui_buf_add(&line, "{\"cmd\":\"app\",\"action\":\"tab\",\"cwd\":", 34);
  ctui_json_quote(&line, home ? home : "/");
  ctui_buf_add(&line, ",\"argv\":[\"ctui-vms\"]}", 21);

  if (ctui_wm_hub_tell(ctui_wm_hub_socket(), line.s) != 0) {
    ctui_log(E_WRN, "[CTUI_WM:VMS] - the supervisor isn't answering\n");
  }

  free(line.s);
  return 0;
}

static void setup(CTUI_WIDGET *self) {
  CTUI_WM_VMSBAR *vmsbar = self->widget_data;
  ctui_mouse_enable(CTUI_MOUSE_TRACK_ANY); /* the hand */
  ctui_event_register("input", CTUI_MOUSE_EVENT, self, handle_mouse);
  host_sample(vmsbar);
  vmsbar->timer = ctui_timer_register(50, self, on_timer); /* the first look */
}

CTUI_WIDGET *ctui_wm_vmsbar_build(const CTUI_JSON *section, char *err,
                                  size_t cap) {
  CTUI_WM_VMSBAR *vmsbar = malloc(sizeof *vmsbar);
  *vmsbar = ctui_wm_vmsbar_make();
  double every = ctui_json_num(ctui_json_get(section, "every"), 2);

  if (every < 0.5 || every > 60) {
    snprintf(err, cap, "vms: \"every\" is seconds, 0.5 to 60");
    free(vmsbar);
    return NULL;
  }

  vmsbar->every_ms = (int)(every * 1000);
  snprintf(vmsbar->uri, sizeof vmsbar->uri, "%s",
           ctui_json_str(ctui_json_get(section, "uri"), g_default_uri));
  vmsbar->fg = ctui_wm_color(ctui_json_get(section, "fg"), vmsbar->fg);
  vmsbar->bg = ctui_wm_color(ctui_json_get(section, "bg"), vmsbar->bg);
  vmsbar->dim_fg =
      ctui_wm_color(ctui_json_get(section, "dim_fg"), vmsbar->dim_fg);
  vmsbar->bar_fg =
      ctui_wm_color(ctui_json_get(section, "bar_fg"), vmsbar->bar_fg);
  CTUI_WIDGET *widget = malloc(sizeof *widget);

  *widget = ctui_widget_make(0, 0, 0, 0, vmsbar, ctui_wm_vmsbar_render, NULL);
  ctui_wm_after_init(widget, setup);
  return widget;
}
