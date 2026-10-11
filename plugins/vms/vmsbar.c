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
                          CTUI_WM_VMSBAR_VM *cur, int n, long long dt_ms) {
  for (int i = 0; i < n; i++) {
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
      } else {
        cur[i].cpu_pct = 0; /* restarted meanwhile */
      }
    }
  }
}

int ctui_wm_vmsbar_stat(const char *line, unsigned long long *busy,
                        unsigned long long *total) {
  unsigned long long v[8] = {0};
  if (strncmp(line, "cpu ", 4) != 0 ||
      sscanf(line + 4, "%llu %llu %llu %llu %llu %llu %llu %llu", &v[0], &v[1],
             &v[2], &v[3], &v[4], &v[5], &v[6], &v[7]) < 4) {
    return -1;
  }
  *total = 0;
  for (int i = 0; i < 8; i++) {
    *total += v[i];
  }
  *busy = *total - v[3] - v[4]; /* idle and iowait aren't busy */
  return 0;
}

int ctui_wm_vmsbar_mem(const char *meminfo) {
  unsigned long long total = 0, avail = 0;
  const char *t = strstr(meminfo, "MemTotal:");
  const char *a = strstr(meminfo, "MemAvailable:");
  if (!t || !a || sscanf(t + 9, "%llu", &total) != 1 ||
      sscanf(a + 13, "%llu", &avail) != 1 || !total || avail > total) {
    return -1;
  }
  return (int)((double)(total - avail) * 100 / (double)total + 0.5);
}

void ctui_wm_vmsbar_line(const CTUI_WM_VMSBAR *b, char *out, size_t cap) {
  size_t o = (size_t)snprintf(out, cap, "\xe2\xac\xa2 ");
  if (b->error[0]) {
    snprintf(out + o, cap - o, "%s", b->error);
    return;
  }
  if (!b->count) {
    o += (size_t)snprintf(out + o, cap - o, "none");
  }
  for (int i = 0; i < b->count && o < cap; i++) {
    const CTUI_WM_VMSBAR_VM *v = &b->vms[i];
    char pct[8] = "";
    if (v->cpu_pct >= 0) {
      snprintf(pct, sizeof pct, " %d%%", v->cpu_pct);
    }
    o += (size_t)snprintf(out + o, cap - o, "%s%s%s", i ? " \xc2\xb7 " : "",
                          v->name, pct);
  }
  if (b->host_cpu >= 0 && o < cap) {
    snprintf(out + o, cap - o, " \xe2\x94\x82 host %d%%", b->host_cpu);
  }
}

static long long mono_ms(void) {
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return (long long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

static void quiet(void *ud, virErrorPtr e) {
  (void)ud;
  (void)e;
}

static int busier(const void *a, const void *b) {
  const CTUI_WM_VMSBAR_VM *x = a, *y = b;
  if (x->cpu_pct != y->cpu_pct) {
    return y->cpu_pct - x->cpu_pct;
  }
  return strcmp(x->name, y->name);
}

/* the host's CPU and memory, from /proc */
static void host_sample(CTUI_WM_VMSBAR *b) {
  char buf[4096];
  FILE *f = fopen("/proc/stat", "r");
  unsigned long long busy, total;
  if (f && fgets(buf, sizeof buf, f) &&
      ctui_wm_vmsbar_stat(buf, &busy, &total) == 0) {
    if (b->host_total && total > b->host_total) {
      b->host_cpu = (int)((double)(busy - b->host_busy) * 100 /
                              (double)(total - b->host_total) +
                          0.5);
    }
    b->host_busy = busy;
    b->host_total = total;
  }
  if (f) {
    fclose(f);
  }
  f = fopen("/proc/meminfo", "r");
  size_t n = f ? fread(buf, 1, sizeof buf - 1, f) : 0;
  buf[n] = '\0';
  if (f) {
    fclose(f);
  }
  b->host_mem = ctui_wm_vmsbar_mem(buf);
}

/* the running machines, read again: 0, or -1 (the connection's gone) */
static int vms_sample(CTUI_WM_VMSBAR *b) {
  virDomainPtr *doms = NULL;
  int n =
      virConnectListAllDomains(b->conn, &doms, VIR_CONNECT_LIST_DOMAINS_ACTIVE);
  if (n < 0) {
    return -1;
  }
  CTUI_WM_VMSBAR_VM cur[CTUI_WM_VMSBAR_MAX];
  int count = 0;
  for (int i = 0; i < n; i++) {
    virDomainInfo info;
    if (count < CTUI_WM_VMSBAR_MAX && virDomainGetInfo(doms[i], &info) == 0) {
      CTUI_WM_VMSBAR_VM *v = &cur[count++];
      snprintf(v->name, sizeof v->name, "%s", virDomainGetName(doms[i]));
      virDomainGetUUIDString(doms[i], v->uuid);
      v->cpu_ns = info.cpuTime;
      v->vcpus = info.nrVirtCpu;
      v->mem_kib = info.memory;
    }
    virDomainFree(doms[i]);
  }
  free(doms);
  long long now = mono_ms();
  ctui_wm_vmsbar_rates(b->vms, b->count, cur, count,
                       b->sampled_ms ? now - b->sampled_ms : 0);
  qsort(cur, (size_t)count, sizeof *cur, busier);
  memcpy(b->vms, cur, (size_t)count * sizeof *cur);
  b->count = count;
  b->sampled_ms = now;
  return 0;
}

static int on_timer(CTUI_WIDGET *self, CTUI_EVENT *ev) {
  (void)ev;
  CTUI_WM_VMSBAR *b = self->widget_data;
  host_sample(b);
  if (!b->conn) {
    virSetErrorFunc(NULL, quiet);
    b->conn = virConnectOpenReadOnly(b->uri[0] ? b->uri : NULL);
    if (!b->conn) {
      snprintf(b->error, sizeof b->error, "no libvirt");
      ctui_timer_cancel(b->timer);
      b->timer = ctui_timer_register(VMSBAR_RETRY_MS, self, on_timer);
      return 1;
    }
    b->error[0] = '\0';
    b->count = 0;
    b->sampled_ms = 0;
    ctui_timer_cancel(b->timer);
    b->timer = ctui_timer_register(b->every_ms, self, on_timer);
  }
  if (vms_sample(b) != 0) {
    virConnectClose(b->conn);
    b->conn = NULL;
    snprintf(b->error, sizeof b->error, "libvirt went away");
  }
  return 1;
}

/* a row: "label ━━━━──── 12%  extra" */
static void bar_row(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp,
                    const CTUI_WM_VMSBAR *b, int row, const char *label,
                    int pct, const char *extra) {
  int lw = self->w / 3;
  lw = lw < 6 ? 6 : lw > 20 ? 20 : lw;
  ctui_widget_puts_cut(self, comp, row, 0, label, lw - 1, b->fg, b->bg);
  char tail[32];
  /* one width for every row, so the bars end in one column */
  if (pct >= 0) {
    snprintf(tail, sizeof tail, "%4d%% %7s", pct, extra);
  } else {
    snprintf(tail, sizeof tail, "   - %7s", extra);
  }
  int tw = ctui_utf8_width(tail);
  int bw = self->w - lw - tw - 1;
  CTUI_LOOK_CONTROL level = {
      .kind = CTUI_LOOK_CTL_LEVEL, .value = pct > 0 ? pct : 0, .max = 100};
  if (bw > 0 && ctui_drawn_or_text(self, comp, row, lw, &level, bw, NULL, bw,
                                   b->bar_fg, b->bg)) {
    bw = 0; /* drawn in the look */
  }
  for (int i = 0; i < bw; i++) {
    int on = pct > 0 && i < (bw * pct + 50) / 100;
    ctui_widget_puts(self, comp, row, lw + i,
                     on ? "\xe2\x94\x81" : "\xe2\x94\x80",
                     on ? b->bar_fg : b->dim_fg, b->bg);
  }
  ctui_widget_puts_cut(self, comp, row, self->w - tw, tail, tw, b->dim_fg,
                       b->bg);
}

void ctui_wm_vmsbar_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  CTUI_WM_VMSBAR *b = self->widget_data;
  if (self->w <= 0 || self->h <= 0) {
    return;
  }
  if (self->h == 1 || b->error[0]) {
    char text[512];
    ctui_wm_vmsbar_line(b, text, sizeof text);
    ctui_widget_puts_cut(self, comp, 0, 0, text, self->w,
                         b->error[0] ? b->dim_fg : b->fg, b->bg);
    return;
  }
  int row = 0;
  for (int i = 0; i < b->count && row < self->h - 1; i++, row++) {
    char mem[16];
    snprintf(mem, sizeof mem, "%.1fG", (double)b->vms[i].mem_kib / 1048576.0);
    bar_row(self, comp, b, row, b->vms[i].name, b->vms[i].cpu_pct, mem);
  }
  if (!b->count && row < self->h - 1) {
    ctui_widget_puts_cut(self, comp, row++, 0, "no machines running", self->w,
                         b->dim_fg, b->bg);
  }
  char mem[16] = "";
  if (b->host_mem >= 0) {
    snprintf(mem, sizeof mem, "mem %d%%", b->host_mem);
  }
  bar_row(self, comp, b, self->h - 1, "host", b->host_cpu, mem);
}

/* a click: ctui-vms in a tab (the hub's "app" command) */
static int handle_mouse(CTUI_WIDGET *self, CTUI_EVENT *ev) {
  const CTUI_MOUSE_EVENT_DATA *m = ev->event_data;
  if (ctui_widget_contains(self, m->row, m->col)) {
    ctui_pointer_shape("pointer"); /* a click opens ctui-vms */
  }
  if (m->action != CTUI_MOUSE_PRESS || m->button != 0 ||
      !ctui_widget_contains(self, m->row, m->col)) {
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
  CTUI_WM_VMSBAR *b = self->widget_data;
  ctui_mouse_enable(CTUI_MOUSE_TRACK_ANY); /* the hand */
  ctui_event_register("input", CTUI_MOUSE_EVENT, self, handle_mouse);
  host_sample(b);
  b->timer = ctui_timer_register(50, self, on_timer); /* the first look */
}

CTUI_WIDGET *ctui_wm_vmsbar_build(const CTUI_JSON *s, char *err, size_t cap) {
  CTUI_WM_VMSBAR *b = malloc(sizeof *b);
  *b = ctui_wm_vmsbar_make();
  double every = ctui_json_num(ctui_json_get(s, "every"), 2);
  if (every < 0.5 || every > 60) {
    snprintf(err, cap, "vms: \"every\" is seconds, 0.5 to 60");
    free(b);
    return NULL;
  }
  b->every_ms = (int)(every * 1000);
  snprintf(b->uri, sizeof b->uri, "%s",
           ctui_json_str(ctui_json_get(s, "uri"), g_default_uri));
  b->fg = ctui_wm_color(ctui_json_get(s, "fg"), b->fg);
  b->bg = ctui_wm_color(ctui_json_get(s, "bg"), b->bg);
  b->dim_fg = ctui_wm_color(ctui_json_get(s, "dim_fg"), b->dim_fg);
  b->bar_fg = ctui_wm_color(ctui_json_get(s, "bar_fg"), b->bar_fg);
  CTUI_WIDGET *w = malloc(sizeof *w);
  *w = ctui_widget_make(0, 0, 0, 0, b, ctui_wm_vmsbar_render, NULL);
  ctui_wm_after_init(w, setup);
  return w;
}
