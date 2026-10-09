/* ctui-top's Properties window: one process as a 95 property sheet --
 * General, Performance (its own Task Manager graphs from the moment it
 * opened), I/O -- with End Process and OK. It follows its process by pid
 * + start time; when that ends, the window says so. */
#define _GNU_SOURCE
#include "top_internal.h"

#include "act.h"

#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

enum { TAB_GENERAL, TAB_PERF, TAB_IO, TABS };
static const char *const TAB_NAMES[TABS] = {"General", "Performance", "I/O"};

#define PROPS_W 66
#define PROPS_H 20

int g_props_open;
static int g_pid, g_tab, g_gone;
static unsigned long long g_start;
static CTUI_WM_TOP_PROC g_last; /* its row as last seen */
static char g_cmd[512];
static CTUI_WM_TOP_DETAILS g_det;
static CTUI_WM_TOP_RATES g_cpu, g_mem;
static CTUI_DRAWN_LIVE g_lv_cpu, g_lv_mem;
static unsigned char g_cpu_pct[CTUI_WM_TOP_HIST], g_mem_pct[CTUI_WM_TOP_HIST];
/* the last render's cells, for clicks */
static int g_tab_row, g_tab_from[TABS], g_tab_to[TABS];
static int g_btn_row, g_end_from, g_end_to, g_ok_from, g_ok_to;

static const CTUI_STYLE *st(void) { return &g_sh.style; }

static void sample(void) {
  const CTUI_WM_TOP_PROC *p = ctui_wm_top_proc(&g_t, g_pid);
  if (!p || p->start != g_start || ctui_wm_top_details(&g_t, p, &g_det) != 0) {
    g_gone = 1;
    return;
  }
  g_last = *p;
  snprintf(g_cmd, sizeof g_cmd, "%s", p->cmdline[0] ? p->cmdline : p->comm);
  ctui_wm_top_rates_push(&g_cpu, p->cpu);
  ctui_wm_top_rates_push(&g_mem, (double)p->rss);
}

void ctui_wm_top_props_open(const CTUI_WM_TOP_PROC *p) {
  g_props_open = 1;
  g_pid = p->pid;
  g_start = p->start;
  g_gone = 0;
  g_tab = TAB_GENERAL;
  g_cpu.count = g_mem.count = 0;
  sample();
}

void ctui_wm_top_props_close(void) {
  g_props_open = 0;
  ctui_drawn_live_free(&g_lv_cpu);
  ctui_drawn_live_free(&g_lv_mem);
}

void ctui_wm_top_props_tick(void) {
  if (g_props_open && !g_gone) {
    sample();
  }
}

static void end_process(void) {
  if (!g_gone) {
    ctui_wm_top_send(g_last.pid, g_last.start, g_last.comm, SIGTERM);
  }
}

static void tab_step(int step) {
  g_tab = ((g_tab + step) % TABS + TABS) % TABS;
}

int ctui_wm_top_props_key(const CTUI_KEYPRESS_EVENT_DATA *kp) {
  switch (kp->type) {
  case CTUI_KEY_ESC:
  case CTUI_KEY_ENTER:
    ctui_wm_top_props_close();
    return 1;
  case CTUI_KEY_LEFT:
  case CTUI_KEY_BACKTAB:
    tab_step(-1);
    return 1;
  case CTUI_KEY_RIGHT:
  case CTUI_KEY_TAB:
    tab_step(1);
    return 1;
  case CTUI_KEY_DELETE:
    end_process();
    return 1;
  case CTUI_KEY_CHAR:
    if (kp->ch == 'q') {
      ctui_wm_top_props_close();
    }
    return 1;
  default:
    return 1;
  }
}

int ctui_wm_top_props_mouse(const CTUI_MOUSE_EVENT_DATA *m) {
  if (m->action != CTUI_MOUSE_PRESS || m->button != 0) {
    return 1;
  }
  if (m->row == g_tab_row) {
    for (int i = 0; i < TABS; i++) {
      if (m->col >= g_tab_from[i] && m->col < g_tab_to[i]) {
        g_tab = i;
      }
    }
  } else if (m->row == g_btn_row) {
    if (m->col >= g_end_from && m->col < g_end_to) {
      end_process();
    } else if (m->col >= g_ok_from && m->col < g_ok_to) {
      ctui_wm_top_props_close();
    }
  }
  return 1;
}

/* "label    value" on a line of the page */
static void line(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp, int row, int col,
                 int w, const char *label, const char *value) {
  ctui_widget_puts_cut(self, comp, row, col, label, 12, st()->dim_fg, st()->bg);
  ctui_widget_puts_cut(self, comp, row, col + 13, value, w - 13, st()->fg,
                       st()->bg);
}

static const char *bytes_or(long long b, char *buf, size_t cap) {
  if (b < 0) {
    snprintf(buf, cap, "-");
  } else {
    ctui_wm_top_bytes((double)b, buf, cap);
  }
  return buf;
}

static void general(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp, int row, int col,
                    int w) {
  const CTUI_WM_TOP_PROC *p = &g_last;
  char v[600], a[32];
  line(self, comp, row++, col, w, "Command", g_cmd);
  line(self, comp, row++, col, w, "Program", g_det.exe[0] ? g_det.exe : "-");
  line(self, comp, row++, col, w, "Folder", g_det.cwd[0] ? g_det.cwd : "-");
  snprintf(v, sizeof v, "%s (%u)", ctui_wm_top_user(p->uid, NULL), p->uid);
  line(self, comp, row++, col, w, "User", v);
  const CTUI_WM_TOP_PROC *pp = ctui_wm_top_proc(&g_t, p->ppid);
  snprintf(v, sizeof v, "%d%s%s", p->ppid, pp ? "  " : "", pp ? pp->comm : "");
  line(self, comp, row++, col, w, "Parent", v);
  if (g_det.started > 0) {
    time_t when = (time_t)g_det.started;
    struct tm tm;
    localtime_r(&when, &tm);
    strftime(a, sizeof a, "%Y-%m-%d %H:%M:%S", &tm);
    line(self, comp, row++, col, w, "Started", a);
  } else {
    line(self, comp, row++, col, w, "Started", "-");
  }
  snprintf(v, sizeof v, "%c%s", p->state,
           p->state == 'R'   ? "  running"
           : p->state == 'S' ? "  sleeping"
           : p->state == 'D' ? "  waiting on I/O"
           : p->state == 'Z' ? "  ended, not yet collected (zombie)"
           : p->state == 'T' ? "  stopped"
           : p->state == 'I' ? "  idle"
                             : "");
  line(self, comp, row++, col, w, "State", v);
  snprintf(v, sizeof v, "%d", p->threads);
  line(self, comp, row++, col, w, "Threads", v);
  snprintf(v, sizeof v, "%s (nice %d)", ctui_wm_top_prio_name(g_det.nice),
           g_det.nice);
  line(self, comp, row++, col, w, "Priority", v);
  snprintf(v, sizeof v, "%s", g_det.unit[0] ? g_det.unit : "-");
  line(self, comp, row++, col, w, "Unit", v);
  snprintf(v, sizeof v, "%d", g_det.fds);
  line(self, comp, row++, col, w, "Open files", g_det.fds < 0 ? "-" : v);
  if (g_t.gpus.n) {
    if (!p->on_gpu) {
      snprintf(v, sizeof v, "not on it");
    } else if (p->gpu_mem >= 0) {
      ctui_wm_top_bytes((double)p->gpu_mem, a, sizeof a);
      snprintf(v, sizeof v, "on it, %s of its memory", a);
    } else {
      snprintf(v, sizeof v, "on it (its memory not told)");
    }
    line(self, comp, row, col, w, "GPU", v);
  }
}

static void graph(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp, CTUI_DRAWN_LIVE *lv,
                  int row, int col, int cols, int rows, const unsigned char *v,
                  int count) {
  if (ctui_drawn_on()) {
    CTUI_LOOK_CONTROL c = {.kind = CTUI_LOOK_CTL_GRAPH,
                           .flags = CTUI_LOOK_CTL_BARE,
                           .samples = v,
                           .count = count};
    unsigned id = ctui_drawn_live_id(lv, &c, ctui_drawn_look(), cols, rows);
    if (id) {
      ctui_drawn_put(self, comp, row, col, id, cols, rows, st()->bg);
      return;
    }
  }
  for (int x = 0; x < cols; x++) {
    int i = count - cols + x;
    int e = i >= 0 ? (v[i] * rows * 8 + 50) / 100 : 0;
    for (int y = 0; y < rows; y++) {
      int here = e - (rows - 1 - y) * 8;
      uint32_t ch = here >= 8  ? 0x2588
                    : here > 0 ? 0x2580 + (uint32_t)here
                               : ' ';
      ctui_widget_putc(self, comp, row + y, col + x, ch, CTUI_COLOR_GREEN,
                       st()->bg);
    }
  }
}

static void performance(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp, int row,
                        int col, int w, int h) {
  char a[32], b[32], v[96];
  int shown = 0, gw = w, gh = (h - 4) / 2;
  if (gh < 1) {
    return;
  }
  /* CPU on a scale of whole cores (100, 200, 500 %...); memory on its own */
  double cs =
      ctui_wm_top_scale(&g_cpu, NULL, gw * 2, 100, g_cpu_pct, NULL, &shown);
  snprintf(v, sizeof v, "CPU %.0f %% of a core (scale %.0f %%)",
           g_last.cpu < 0 ? 0 : g_last.cpu, cs);
  ctui_widget_puts_cut(self, comp, row, col, v, w, st()->dim_fg, st()->bg);
  graph(self, comp, &g_lv_cpu, row + 1, col, gw, gh, g_cpu_pct, shown);
  double ms =
      ctui_wm_top_scale(&g_mem, NULL, gw * 2, 1 << 20, g_mem_pct, NULL, &shown);
  ctui_wm_top_bytes((double)g_last.rss, a, sizeof a);
  ctui_wm_top_bytes(ms, b, sizeof b);
  snprintf(v, sizeof v, "Memory %s (scale %s)", a, b);
  ctui_widget_puts_cut(self, comp, row + gh + 1, col, v, w, st()->dim_fg,
                       st()->bg);
  graph(self, comp, &g_lv_mem, row + gh + 2, col, gw, gh, g_mem_pct, shown);
  char c1[16], c2[16], c3[16];
  snprintf(v, sizeof v, "Peak %s   Virtual %s   Swapped %s",
           bytes_or(g_det.vm_hwm, c1, sizeof c1),
           bytes_or(g_det.vm_size, c2, sizeof c2),
           bytes_or(g_det.vm_swap, c3, sizeof c3));
  ctui_widget_puts_cut(self, comp, row + 2 * gh + 3, col, v, w, st()->fg,
                       st()->bg);
}

static void io(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp, int row, int col,
               int w) {
  const CTUI_WM_TOP_PROC *p = &g_last;
  char v[96], a[16];
  if (p->io_read < 0) {
    ctui_widget_puts_cut(self, comp, row, col,
                         "Another user's process: its I/O isn't readable.", w,
                         st()->dim_fg, st()->bg);
    return;
  }
  line(self, comp, row++, col, w, "Disk read",
       bytes_or(p->io_read, a, sizeof a));
  line(self, comp, row++, col, w, "Disk written",
       bytes_or(p->io_write, a, sizeof a));
  if (p->io_read_rate >= 0) {
    char b[16];
    ctui_wm_top_bytes(p->io_read_rate, a, sizeof a);
    ctui_wm_top_bytes(p->io_write_rate, b, sizeof b);
    snprintf(v, sizeof v, "%s/s read, %s/s written", a, b);
    line(self, comp, row++, col, w, "Now", v);
  }
  row++;
  line(self, comp, row++, col, w, "All read",
       bytes_or(g_det.rchar, a, sizeof a));
  line(self, comp, row++, col, w, "All written",
       bytes_or(g_det.wchar, a, sizeof a));
  snprintf(v, sizeof v, "%lld reads, %lld writes", g_det.syscr, g_det.syscw);
  line(self, comp, row++, col, w, "Calls", g_det.syscr < 0 ? "-" : v);
  ctui_widget_puts_cut(self, comp, row + 1, col,
                       "\"All\" counts pipes, sockets and cached reads too.", w,
                       st()->dim_fg, st()->bg);
}

/* a push button over cols cells of row from col: the look's, else [ x ] */
static void button(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp, int row, int col,
                   int cols, const char *label, int off) {
  CTUI_CONTROL c = {.kind = CTUI_CONTROL_BUTTON, .disabled = off};
  int drawn =
      ctui_style_control(st(), self, comp, row, col, cols, &c, st()->bg);
  char t[64];
  snprintf(t, sizeof t, drawn ? "%s" : "[ %s ]", label);
  int tw = ctui_utf8_width(t);
  /* off: faint, as ctui marks what can't be chosen (the look greys it) */
  CTUI_CELL pen = {.fg = off ? st()->dim_fg : st()->fg,
                   .bg = st()->bg,
                   .attr = off ? CTUI_ATTR_DIM : 0};
  ctui_widget_puts_cut_cell(self, comp, row, col + (cols - tw) / 2, t, cols,
                            &pen);
}

void ctui_wm_top_props_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  if (!g_props_open) {
    return;
  }
  int w = self->w < PROPS_W ? self->w : PROPS_W;
  int h = self->h < PROPS_H ? self->h : PROPS_H;
  if (w < 30 || h < 10) {
    return;
  }
  int row = (self->h - h) / 2, col = (self->w - w) / 2;
  char title[128];
  snprintf(title, sizeof title, "%s (%d) Properties", g_last.comm, g_pid);
  ctui_wm_appshell_box(&g_sh, self, comp, row, col, w, h, title, NULL);
  /* the tabs, the page under them */
  int tr = row + 1, tx = col + 2;
  g_tab_row = self->y + tr;
  for (int i = 0; i < TABS; i++) {
    int tw = ctui_utf8_width(TAB_NAMES[i]) + 2;
    CTUI_CONTROL c = {.kind = CTUI_CONTROL_TAB, .value = i == g_tab};
    int drawn = ctui_style_control(st(), self, comp, tr, tx, tw, &c, st()->bg);
    char t[32];
    snprintf(t, sizeof t,
             drawn        ? " %s "
             : i == g_tab ? "[%s]"
                          : " %s ",
             TAB_NAMES[i]);
    ctui_widget_puts_cut(self, comp, tr, tx, t, tw,
                         i == g_tab ? st()->title_fg : st()->fg, st()->bg);
    g_tab_from[i] = self->x + tx;
    g_tab_to[i] = self->x + tx + tw;
    tx += tw + 1;
  }
  int pr = tr + 2, pc = col + 3, pw = w - 6;
  if (g_gone) {
    ctui_widget_puts_cut(self, comp, pr, pc, "This process has ended.", pw,
                         st()->fg, st()->bg);
  } else if (g_tab == TAB_GENERAL) {
    general(self, comp, pr, pc, pw);
  } else if (g_tab == TAB_PERF) {
    performance(self, comp, pr, pc, pw, h - 6);
  } else {
    io(self, comp, pr, pc, pw);
  }
  int br = row + h - 2;
  g_btn_row = self->y + br;
  int bw = 17, ok = col + w - 3 - bw, end = ok - 1 - bw;
  int theirs = g_last.uid != g_pl.uid && g_pl.uid != 0;
  button(self, comp, br, end, bw, "End Process", g_gone || theirs);
  button(self, comp, br, ok, bw, "OK", 0);
  g_end_from = self->x + end;
  g_end_to = self->x + end + bw;
  g_ok_from = self->x + ok;
  g_ok_to = self->x + ok + bw;
}
