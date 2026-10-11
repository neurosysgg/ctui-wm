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
_Static_assert(TABS == TOP_PROPS_TABS, "top_internal.h's count");
static const char *const TAB_NAMES[TABS] = {"General", "Performance", "I/O"};

#define PROPS_W 66
#define PROPS_H 20

static const CTUI_STYLE *st(TOP_UI *ui) { return &ui->sh.style; }

static void sample(TOP_UI *ui) {
  const CTUI_WM_TOP_PROC *p = ctui_wm_top_proc(&ui->t, ui->props.pid);
  if (!p || p->start != ui->props.start ||
      ctui_wm_top_details(&ui->t, p, &ui->props.det) != 0) {
    ui->props.gone = 1;
    return;
  }
  ui->props.last = *p;
  snprintf(ui->props.cmd, sizeof ui->props.cmd, "%s",
           p->cmdline[0] ? p->cmdline : p->comm);
  ctui_wm_top_rates_push(&ui->props.cpu, p->cpu);
  ctui_wm_top_rates_push(&ui->props.mem, (double)p->rss);
}

void ctui_wm_top_props_open(TOP_UI *ui, const CTUI_WM_TOP_PROC *p) {
  ui->props.open = 1;
  ui->props.pid = p->pid;
  ui->props.start = p->start;
  ui->props.gone = 0;
  ui->props.tab = TAB_GENERAL;
  ui->props.cpu.count = ui->props.mem.count = 0;
  sample(ui);
}

void ctui_wm_top_props_close(TOP_UI *ui) {
  ui->props.open = 0;
  ctui_drawn_live_free(&ui->props.lv_cpu);
  ctui_drawn_live_free(&ui->props.lv_mem);
}

void ctui_wm_top_props_tick(TOP_UI *ui) {
  if (ui->props.open && !ui->props.gone) {
    sample(ui);
  }
}

static void end_process(TOP_UI *ui) {
  if (!ui->props.gone) {
    ctui_wm_top_send(ui, ui->props.last.pid, ui->props.last.start,
                     ui->props.last.comm, SIGTERM);
  }
}

static void tab_step(TOP_UI *ui, int step) {
  ui->props.tab = ((ui->props.tab + step) % TABS + TABS) % TABS;
}

int ctui_wm_top_props_key(TOP_UI *ui, const CTUI_KEYPRESS_EVENT_DATA *kp) {
  switch (kp->type) {
  case CTUI_KEY_ESC:
  case CTUI_KEY_ENTER:
    ctui_wm_top_props_close(ui);
    return 1;
  case CTUI_KEY_LEFT:
  case CTUI_KEY_BACKTAB:
    tab_step(ui, -1);
    return 1;
  case CTUI_KEY_RIGHT:
  case CTUI_KEY_TAB:
    tab_step(ui, 1);
    return 1;
  case CTUI_KEY_DELETE:
    end_process(ui);
    return 1;
  case CTUI_KEY_CHAR:
    if (kp->ch == 'q') {
      ctui_wm_top_props_close(ui);
    }
    return 1;
  default:
    return 1;
  }
}

int ctui_wm_top_props_mouse(TOP_UI *ui, const CTUI_MOUSE_EVENT_DATA *m) {
  int on_tab = 0;
  for (int i = 0; m->row == ui->props.tab_row && i < TABS; i++) {
    on_tab |= m->col >= ui->props.tab_from[i] && m->col < ui->props.tab_to[i];
  }
  if (on_tab || (m->row == ui->props.btn_row &&
                 ((m->col >= ui->props.end_from && m->col < ui->props.end_to) ||
                  (m->col >= ui->props.ok_from && m->col < ui->props.ok_to)))) {
    ctui_pointer_shape("pointer");
  }
  if (ctui_wm_appshell_hovering(m)) {
    return 0;
  }
  if (m->action != CTUI_MOUSE_PRESS || m->button != 0) {
    return 1;
  }
  if (m->row == ui->props.tab_row) {
    for (int i = 0; i < TABS; i++) {
      if (m->col >= ui->props.tab_from[i] && m->col < ui->props.tab_to[i]) {
        ui->props.tab = i;
      }
    }
  } else if (m->row == ui->props.btn_row) {
    if (m->col >= ui->props.end_from && m->col < ui->props.end_to) {
      end_process(ui);
    } else if (m->col >= ui->props.ok_from && m->col < ui->props.ok_to) {
      ctui_wm_top_props_close(ui);
    }
  }
  return 1;
}

/* "label    value" on a line of the page */
static void line(TOP_UI *ui, CTUI_WIDGET *self, CTUI_COMPOSITOR *comp, int row,
                 int col, int w, const char *label, const char *value) {
  ctui_widget_puts_cut(self, comp, row, col, label, 12, st(ui)->dim_fg,
                       st(ui)->bg);
  ctui_widget_puts_cut(self, comp, row, col + 13, value, w - 13, st(ui)->fg,
                       st(ui)->bg);
}

static const char *bytes_or(long long b, char *buf, size_t cap) {
  if (b < 0) {
    snprintf(buf, cap, "-");
  } else {
    ctui_wm_top_bytes((double)b, buf, cap);
  }
  return buf;
}

static void general(TOP_UI *ui, CTUI_WIDGET *self, CTUI_COMPOSITOR *comp,
                    int row, int col, int w) {
  const CTUI_WM_TOP_PROC *p = &ui->props.last;
  char v[600], a[32];
  line(ui, self, comp, row++, col, w, "Command", ui->props.cmd);
  line(ui, self, comp, row++, col, w, "Program",
       ui->props.det.exe[0] ? ui->props.det.exe : "-");
  line(ui, self, comp, row++, col, w, "Folder",
       ui->props.det.cwd[0] ? ui->props.det.cwd : "-");
  snprintf(v, sizeof v, "%s (%u)", ctui_wm_top_user(p->uid, ui), p->uid);
  line(ui, self, comp, row++, col, w, "User", v);
  const CTUI_WM_TOP_PROC *pp = ctui_wm_top_proc(&ui->t, p->ppid);
  snprintf(v, sizeof v, "%d%s%s", p->ppid, pp ? "  " : "", pp ? pp->comm : "");
  line(ui, self, comp, row++, col, w, "Parent", v);
  if (ui->props.det.started > 0) {
    time_t when = (time_t)ui->props.det.started;
    struct tm tm;
    localtime_r(&when, &tm);
    strftime(a, sizeof a, "%Y-%m-%d %H:%M:%S", &tm);
    line(ui, self, comp, row++, col, w, "Started", a);
  } else {
    line(ui, self, comp, row++, col, w, "Started", "-");
  }
  snprintf(v, sizeof v, "%c%s", p->state,
           p->state == 'R'   ? "  running"
           : p->state == 'S' ? "  sleeping"
           : p->state == 'D' ? "  waiting on I/O"
           : p->state == 'Z' ? "  ended, not yet collected (zombie)"
           : p->state == 'T' ? "  stopped"
           : p->state == 'I' ? "  idle"
                             : "");
  line(ui, self, comp, row++, col, w, "State", v);
  snprintf(v, sizeof v, "%d", p->threads);
  line(ui, self, comp, row++, col, w, "Threads", v);
  snprintf(v, sizeof v, "%s (nice %d)",
           ctui_wm_top_prio_name(ui->props.det.nice), ui->props.det.nice);
  line(ui, self, comp, row++, col, w, "Priority", v);
  snprintf(v, sizeof v, "%s", ui->props.det.unit[0] ? ui->props.det.unit : "-");
  line(ui, self, comp, row++, col, w, "Unit", v);
  snprintf(v, sizeof v, "%d", ui->props.det.fds);
  line(ui, self, comp, row++, col, w, "Open files",
       ui->props.det.fds < 0 ? "-" : v);
  if (ui->t.gpus.n) {
    if (!p->on_gpu) {
      snprintf(v, sizeof v, "not on it");
    } else if (p->gpu_mem >= 0) {
      ctui_wm_top_bytes((double)p->gpu_mem, a, sizeof a);
      snprintf(v, sizeof v, "on it, %s of its memory", a);
    } else {
      snprintf(v, sizeof v, "on it (its memory not told)");
    }
    line(ui, self, comp, row, col, w, "GPU", v);
  }
}

static void graph(TOP_UI *ui, CTUI_WIDGET *self, CTUI_COMPOSITOR *comp,
                  CTUI_DRAWN_LIVE *lv, int row, int col, int cols, int rows,
                  const unsigned char *v, int count) {
  if (ctui_drawn_on()) {
    CTUI_LOOK_CONTROL c = {.kind = CTUI_LOOK_CTL_GRAPH,
                           .flags = CTUI_LOOK_CTL_BARE,
                           .samples = v,
                           .count = count};
    unsigned id = ctui_drawn_live_id(lv, &c, ctui_drawn_look(), cols, rows);
    if (id) {
      ctui_drawn_put(self, comp, row, col, id, cols, rows, st(ui)->bg);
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
                       st(ui)->bg);
    }
  }
}

static void performance(TOP_UI *ui, CTUI_WIDGET *self, CTUI_COMPOSITOR *comp,
                        int row, int col, int w, int h) {
  char a[32], b[32], v[96];
  int shown = 0, gw = w, gh = (h - 4) / 2;
  if (gh < 1) {
    return;
  }
  /* CPU on a scale of whole cores (100, 200, 500 %...); memory on its own */
  double cs = ctui_wm_top_scale(&ui->props.cpu, NULL, gw * 2, 100,
                                ui->props.cpu_pct, NULL, &shown);
  snprintf(v, sizeof v, "CPU %.0f %% of a core (scale %.0f %%)",
           ui->props.last.cpu < 0 ? 0 : ui->props.last.cpu, cs);
  ctui_widget_puts_cut(self, comp, row, col, v, w, st(ui)->dim_fg, st(ui)->bg);
  graph(ui, self, comp, &ui->props.lv_cpu, row + 1, col, gw, gh,
        ui->props.cpu_pct, shown);
  double ms = ctui_wm_top_scale(&ui->props.mem, NULL, gw * 2, 1 << 20,
                                ui->props.mem_pct, NULL, &shown);
  ctui_wm_top_bytes((double)ui->props.last.rss, a, sizeof a);
  ctui_wm_top_bytes(ms, b, sizeof b);
  snprintf(v, sizeof v, "Memory %s (scale %s)", a, b);
  ctui_widget_puts_cut(self, comp, row + gh + 1, col, v, w, st(ui)->dim_fg,
                       st(ui)->bg);
  graph(ui, self, comp, &ui->props.lv_mem, row + gh + 2, col, gw, gh,
        ui->props.mem_pct, shown);
  char c1[16], c2[16], c3[16];
  snprintf(v, sizeof v, "Peak %s   Virtual %s   Swapped %s",
           bytes_or(ui->props.det.vm_hwm, c1, sizeof c1),
           bytes_or(ui->props.det.vm_size, c2, sizeof c2),
           bytes_or(ui->props.det.vm_swap, c3, sizeof c3));
  ctui_widget_puts_cut(self, comp, row + 2 * gh + 3, col, v, w, st(ui)->fg,
                       st(ui)->bg);
}

static void io(TOP_UI *ui, CTUI_WIDGET *self, CTUI_COMPOSITOR *comp, int row,
               int col, int w) {
  const CTUI_WM_TOP_PROC *p = &ui->props.last;
  char v[96], a[16];
  if (p->io_read < 0) {
    ctui_widget_puts_cut(self, comp, row, col,
                         "Another user's process: its I/O isn't readable.", w,
                         st(ui)->dim_fg, st(ui)->bg);
    return;
  }
  line(ui, self, comp, row++, col, w, "Disk read",
       bytes_or(p->io_read, a, sizeof a));
  line(ui, self, comp, row++, col, w, "Disk written",
       bytes_or(p->io_write, a, sizeof a));
  if (p->io_read_rate >= 0) {
    char b[16];
    ctui_wm_top_bytes(p->io_read_rate, a, sizeof a);
    ctui_wm_top_bytes(p->io_write_rate, b, sizeof b);
    snprintf(v, sizeof v, "%s/s read, %s/s written", a, b);
    line(ui, self, comp, row++, col, w, "Now", v);
  }
  row++;
  line(ui, self, comp, row++, col, w, "All read",
       bytes_or(ui->props.det.rchar, a, sizeof a));
  line(ui, self, comp, row++, col, w, "All written",
       bytes_or(ui->props.det.wchar, a, sizeof a));
  snprintf(v, sizeof v, "%lld reads, %lld writes", ui->props.det.syscr,
           ui->props.det.syscw);
  line(ui, self, comp, row++, col, w, "Calls",
       ui->props.det.syscr < 0 ? "-" : v);
  ctui_widget_puts_cut(self, comp, row + 1, col,
                       "\"All\" counts pipes, sockets and cached reads too.", w,
                       st(ui)->dim_fg, st(ui)->bg);
}

/* a push button over cols cells of row from col: the look's, else [ x ] */
static void button(TOP_UI *ui, CTUI_WIDGET *self, CTUI_COMPOSITOR *comp,
                   int row, int col, int cols, const char *label, int off) {
  CTUI_CONTROL c = {.kind = CTUI_CONTROL_BUTTON, .disabled = off};
  int drawn =
      ctui_style_control(st(ui), self, comp, row, col, cols, &c, st(ui)->bg);
  char t[64];
  snprintf(t, sizeof t, drawn ? "%s" : "[ %s ]", label);
  int tw = ctui_utf8_width(t);
  /* off: faint, as ctui marks what can't be chosen (the look greys it) */
  CTUI_CELL pen = {.fg = off ? st(ui)->dim_fg : st(ui)->fg,
                   .bg = st(ui)->bg,
                   .attr = off ? CTUI_ATTR_DIM : 0};
  ctui_widget_puts_cut_cell(self, comp, row, col + (cols - tw) / 2, t, cols,
                            &pen);
}

void ctui_wm_top_props_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  TOP_UI *ui = self->widget_data;
  if (!ui->props.open) {
    return;
  }
  int w = self->w < PROPS_W ? self->w : PROPS_W;
  int h = self->h < PROPS_H ? self->h : PROPS_H;
  if (w < 30 || h < 10) {
    return;
  }
  int row = (self->h - h) / 2, col = (self->w - w) / 2;
  char title[128];
  snprintf(title, sizeof title, "%s (%d) Properties", ui->props.last.comm,
           ui->props.pid);
  ctui_wm_appshell_box(&ui->sh, self, comp, row, col, w, h, title, NULL);
  /* the tabs, the page under them */
  int tr = row + 1, tx = col + 2;
  ui->props.tab_row = self->y + tr;
  for (int i = 0; i < TABS; i++) {
    int tw = ctui_utf8_width(TAB_NAMES[i]) + 2;
    CTUI_CONTROL c = {.kind = CTUI_CONTROL_TAB, .value = i == ui->props.tab};
    int drawn =
        ctui_style_control(st(ui), self, comp, tr, tx, tw, &c, st(ui)->bg);
    char t[32];
    snprintf(t, sizeof t,
             drawn                ? " %s "
             : i == ui->props.tab ? "[%s]"
                                  : " %s ",
             TAB_NAMES[i]);
    ctui_widget_puts_cut(self, comp, tr, tx, t, tw,
                         i == ui->props.tab ? st(ui)->title_fg : st(ui)->fg,
                         st(ui)->bg);
    ui->props.tab_from[i] = self->x + tx;
    ui->props.tab_to[i] = self->x + tx + tw;
    tx += tw + 1;
  }
  int pr = tr + 2, pc = col + 3, pw = w - 6;
  if (ui->props.gone) {
    ctui_widget_puts_cut(self, comp, pr, pc, "This process has ended.", pw,
                         st(ui)->fg, st(ui)->bg);
  } else if (ui->props.tab == TAB_GENERAL) {
    general(ui, self, comp, pr, pc, pw);
  } else if (ui->props.tab == TAB_PERF) {
    performance(ui, self, comp, pr, pc, pw, h - 6);
  } else {
    io(ui, self, comp, pr, pc, pw);
  }
  int br = row + h - 2;
  ui->props.btn_row = self->y + br;
  int bw = 17, ok = col + w - 3 - bw, end = ok - 1 - bw;
  int theirs = ui->props.last.uid != ui->pl.uid && ui->pl.uid != 0;
  button(ui, self, comp, br, end, bw, "End Process", ui->props.gone || theirs);
  button(ui, self, comp, br, ok, bw, "OK", 0);
  ui->props.end_from = self->x + end;
  ui->props.end_to = self->x + end + bw;
  ui->props.ok_from = self->x + ok;
  ui->props.ok_to = self->x + ok + bw;
}
