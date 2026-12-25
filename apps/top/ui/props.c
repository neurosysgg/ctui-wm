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
  const CTUI_WM_TOP_PROC *proc = ctui_wm_top_proc(&ui->t, ui->props.pid);
  if (!proc || proc->start != ui->props.start ||
      ctui_wm_top_details(&ui->t, proc, &ui->props.det) != 0) {
    ui->props.gone = 1;
    return;
  }

  ui->props.last = *proc;
  snprintf(ui->props.cmd, sizeof ui->props.cmd, "%s",
           proc->cmdline[0] ? proc->cmdline : proc->comm);
  ctui_wm_top_rates_push(&ui->props.cpu, proc->cpu);
  ctui_wm_top_rates_push(&ui->props.mem, (double)proc->rss);
}

void ctui_wm_top_props_open(TOP_UI *ui, const CTUI_WM_TOP_PROC *proc) {
  ui->props.open = 1;
  ui->props.pid = proc->pid;
  ui->props.start = proc->start;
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

int ctui_wm_top_props_key(TOP_UI *ui,
                          const CTUI_KEYPRESS_EVENT_DATA *keypress) {
  switch (keypress->type) {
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
    if (keypress->ch == 'q') {
      ctui_wm_top_props_close(ui);
    }

    return 1;
  default:
    return 1;
  }
}

int ctui_wm_top_props_mouse(TOP_UI *ui, const CTUI_MOUSE_EVENT_DATA *mouse) {
  int on_tab = 0;
  for (int i = 0; mouse->row == ui->props.tab_row && i < TABS; i++) {
    on_tab |=
        mouse->col >= ui->props.tab_from[i] && mouse->col < ui->props.tab_to[i];
  }

  if (on_tab ||
      (mouse->row == ui->props.btn_row &&
       ((mouse->col >= ui->props.end_from && mouse->col < ui->props.end_to) ||
        (mouse->col >= ui->props.ok_from && mouse->col < ui->props.ok_to)))) {
    ctui_pointer_shape("pointer");
  }

  if (ctui_wm_appshell_hovering(mouse)) {
    return 0;
  }

  if (mouse->action != CTUI_MOUSE_PRESS || mouse->button != 0) {
    return 1;
  }

  if (mouse->row == ui->props.tab_row) {
    for (int i = 0; i < TABS; i++) {
      if (mouse->col >= ui->props.tab_from[i] &&
          mouse->col < ui->props.tab_to[i]) {
        ui->props.tab = i;
      }
    }
  }

  else if (mouse->row == ui->props.btn_row) {
    if (mouse->col >= ui->props.end_from && mouse->col < ui->props.end_to) {
      end_process(ui);
    }

    else if (mouse->col >= ui->props.ok_from && mouse->col < ui->props.ok_to) {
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

static const char *bytes_or(long long byte_count, char *buf, size_t cap) {
  if (byte_count < 0) {
    snprintf(buf, cap, "-");
  }

  else {
    ctui_wm_top_bytes((double)byte_count, buf, cap);
  }

  return buf;
}

static void general(TOP_UI *ui, CTUI_WIDGET *self, CTUI_COMPOSITOR *comp,
                    int row, int col, int w) {
  const CTUI_WM_TOP_PROC *proc = &ui->props.last;
  char value[600];
  char started_text[32];

  line(ui, self, comp, row++, col, w, "Command", ui->props.cmd);
  line(ui, self, comp, row++, col, w, "Program",
       ui->props.det.exe[0] ? ui->props.det.exe : "-");
  line(ui, self, comp, row++, col, w, "Folder",
       ui->props.det.cwd[0] ? ui->props.det.cwd : "-");
  snprintf(value, sizeof value, "%s (%u)", ctui_wm_top_user(proc->uid, ui),
           proc->uid);
  line(ui, self, comp, row++, col, w, "User", value);
  const CTUI_WM_TOP_PROC *top_proc = ctui_wm_top_proc(&ui->t, proc->ppid);

  snprintf(value, sizeof value, "%d%s%s", proc->ppid, top_proc ? "  " : "",
           top_proc ? top_proc->comm : "");
  line(ui, self, comp, row++, col, w, "Parent", value);

  if (ui->props.det.started > 0) {
    time_t when = (time_t)ui->props.det.started;
    struct tm tm;
    localtime_r(&when, &tm);
    strftime(started_text, sizeof started_text, "%Y-%m-%d %H:%M:%S", &tm);
    line(ui, self, comp, row++, col, w, "Started", started_text);
  }

  else {
    line(ui, self, comp, row++, col, w, "Started", "-");
  }

  snprintf(value, sizeof value, "%c%s", proc->state,
           proc->state == 'R'   ? "  running"
           : proc->state == 'S' ? "  sleeping"
           : proc->state == 'D' ? "  waiting on I/O"
           : proc->state == 'Z' ? "  ended, not yet collected (zombie)"
           : proc->state == 'T' ? "  stopped"
           : proc->state == 'I' ? "  idle"
                                : "");
  line(ui, self, comp, row++, col, w, "State", value);
  snprintf(value, sizeof value, "%d", proc->threads);
  line(ui, self, comp, row++, col, w, "Threads", value);
  snprintf(value, sizeof value, "%s (nice %d)",
           ctui_wm_top_prio_name(ui->props.det.nice), ui->props.det.nice);
  line(ui, self, comp, row++, col, w, "Priority", value);
  snprintf(value, sizeof value, "%s",
           ui->props.det.unit[0] ? ui->props.det.unit : "-");
  line(ui, self, comp, row++, col, w, "Unit", value);
  snprintf(value, sizeof value, "%d", ui->props.det.fds);
  line(ui, self, comp, row++, col, w, "Open files",
       ui->props.det.fds < 0 ? "-" : value);

  if (ui->t.gpus.n) {
    if (!proc->on_gpu) {
      snprintf(value, sizeof value, "not on it");
    }

    else if (proc->gpu_mem >= 0) {
      ctui_wm_top_bytes((double)proc->gpu_mem, started_text,
                        sizeof started_text);
      snprintf(value, sizeof value, "on it, %s of its memory", started_text);
    }

    else {
      snprintf(value, sizeof value, "on it (its memory not told)");
    }

    line(ui, self, comp, row, col, w, "GPU", value);
  }
}

static void graph(TOP_UI *ui, CTUI_WIDGET *self, CTUI_COMPOSITOR *comp,
                  CTUI_DRAWN_LIVE *live, int row, int col, int cols, int rows,
                  const unsigned char *value, int count) {
  if (ctui_drawn_on()) {
    CTUI_LOOK_CONTROL control = {.kind = CTUI_LOOK_CTL_GRAPH,
                                 .flags = CTUI_LOOK_CTL_BARE,
                                 .samples = value,
                                 .count = count};
    unsigned id =
        ctui_drawn_live_id(live, &control, ctui_drawn_look(), cols, rows);

    if (id) {
      ctui_drawn_put(self, comp, row, col, id, cols, rows, st(ui)->bg);
      return;
    }
  }

  for (int x = 0; x < cols; x++) {
    int i = count - cols + x;
    int eighths = i >= 0 ? (value[i] * rows * 8 + 50) / 100 : 0;

    for (int y = 0; y < rows; y++) {
      int here = eighths - (rows - 1 - y) * 8;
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
  char rss_text[32];
  char scale_text[32];
  char value[96];
  int shown = 0;
  int gw = w;
  int gh = (h - 4) / 2;

  if (gh < 1) {
    return;
  }

  /* CPU on a scale of whole cores (100, 200, 500 %...); memory on its own */
  double cpu_scale = ctui_wm_top_scale(&ui->props.cpu, NULL, gw * 2, 100,
                                       ui->props.cpu_pct, NULL, &shown);
  snprintf(value, sizeof value, "CPU %.0f %% of a core (scale %.0f %%)",
           ui->props.last.cpu < 0 ? 0 : ui->props.last.cpu, cpu_scale);
  ctui_widget_puts_cut(self, comp, row, col, value, w, st(ui)->dim_fg,
                       st(ui)->bg);
  graph(ui, self, comp, &ui->props.lv_cpu, row + 1, col, gw, gh,
        ui->props.cpu_pct, shown);
  double ms = ctui_wm_top_scale(&ui->props.mem, NULL, gw * 2, 1 << 20,
                                ui->props.mem_pct, NULL, &shown);

  ctui_wm_top_bytes((double)ui->props.last.rss, rss_text, sizeof rss_text);
  ctui_wm_top_bytes(ms, scale_text, sizeof scale_text);
  snprintf(value, sizeof value, "Memory %s (scale %s)", rss_text, scale_text);
  ctui_widget_puts_cut(self, comp, row + gh + 1, col, value, w, st(ui)->dim_fg,
                       st(ui)->bg);
  graph(ui, self, comp, &ui->props.lv_mem, row + gh + 2, col, gw, gh,
        ui->props.mem_pct, shown);
  char hwm_text[16];
  char size_text[16];
  char swap_text[16];

  snprintf(value, sizeof value, "Peak %s   Virtual %s   Swapped %s",
           bytes_or(ui->props.det.vm_hwm, hwm_text, sizeof hwm_text),
           bytes_or(ui->props.det.vm_size, size_text, sizeof size_text),
           bytes_or(ui->props.det.vm_swap, swap_text, sizeof swap_text));
  ctui_widget_puts_cut(self, comp, row + 2 * gh + 3, col, value, w, st(ui)->fg,
                       st(ui)->bg);
}

static void io(TOP_UI *ui, CTUI_WIDGET *self, CTUI_COMPOSITOR *comp, int row,
               int col, int w) {
  const CTUI_WM_TOP_PROC *proc = &ui->props.last;
  char value[96];
  char read_text[16];

  if (proc->io_read < 0) {
    ctui_widget_puts_cut(self, comp, row, col,
                         "Another user's process: its I/O isn't readable.", w,
                         st(ui)->dim_fg, st(ui)->bg);
    return;
  }

  line(ui, self, comp, row++, col, w, "Disk read",
       bytes_or(proc->io_read, read_text, sizeof read_text));
  line(ui, self, comp, row++, col, w, "Disk written",
       bytes_or(proc->io_write, read_text, sizeof read_text));

  if (proc->io_read_rate >= 0) {
    char write_text[16];
    ctui_wm_top_bytes(proc->io_read_rate, read_text, sizeof read_text);
    ctui_wm_top_bytes(proc->io_write_rate, write_text, sizeof write_text);
    snprintf(value, sizeof value, "%s/s read, %s/s written", read_text,
             write_text);
    line(ui, self, comp, row++, col, w, "Now", value);
  }

  row++;
  line(ui, self, comp, row++, col, w, "All read",
       bytes_or(ui->props.det.rchar, read_text, sizeof read_text));
  line(ui, self, comp, row++, col, w, "All written",
       bytes_or(ui->props.det.wchar, read_text, sizeof read_text));
  snprintf(value, sizeof value, "%lld reads, %lld writes", ui->props.det.syscr,
           ui->props.det.syscw);
  line(ui, self, comp, row++, col, w, "Calls",
       ui->props.det.syscr < 0 ? "-" : value);
  ctui_widget_puts_cut(self, comp, row + 1, col,
                       "\"All\" counts pipes, sockets and cached reads too.", w,
                       st(ui)->dim_fg, st(ui)->bg);
}

/* a push button over cols cells of row from col: the look's, else [ x ] */
static void button(TOP_UI *ui, CTUI_WIDGET *self, CTUI_COMPOSITOR *comp,
                   int row, int col, int cols, const char *label, int off) {
  CTUI_CONTROL control = {.kind = CTUI_CONTROL_BUTTON, .disabled = off};
  int drawn = ctui_style_control(st(ui), self, comp, row, col, cols, &control,
                                 st(ui)->bg);
  char text[64];
  snprintf(text, sizeof text, drawn ? "%s" : "[ %s ]", label);
  int width = ctui_utf8_width(text);
  /* off: faint, as ctui marks what can't be chosen (the look greys it) */
  CTUI_CELL pen = {.fg = off ? st(ui)->dim_fg : st(ui)->fg,
                   .bg = st(ui)->bg,
                   .attr = off ? CTUI_ATTR_DIM : 0};

  ctui_widget_puts_cut_cell(self, comp, row, col + (cols - width) / 2, text,
                            cols, &pen);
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

  int row = (self->h - h) / 2;
  int col = (self->w - w) / 2;
  char title[128];

  snprintf(title, sizeof title, "%s (%d) Properties", ui->props.last.comm,
           ui->props.pid);
  ctui_wm_appshell_box(&ui->sh, self, comp, row, col, w, h, title, NULL);
  /* the tabs, the page under them */
  int tabs_row = row + 1;
  int tx = col + 2;

  ui->props.tab_row = self->y + tabs_row;
  for (int i = 0; i < TABS; i++) {
    int text_w = ctui_utf8_width(TAB_NAMES[i]) + 2;
    CTUI_CONTROL control = {.kind = CTUI_CONTROL_TAB,
                            .value = i == ui->props.tab};
    int drawn = ctui_style_control(st(ui), self, comp, tabs_row, tx, text_w,
                                   &control, st(ui)->bg);
    char text[32];

    snprintf(text, sizeof text,
             drawn                ? " %s "
             : i == ui->props.tab ? "[%s]"
                                  : " %s ",
             TAB_NAMES[i]);
    ctui_widget_puts_cut(self, comp, tabs_row, tx, text, text_w,
                         i == ui->props.tab ? st(ui)->title_fg : st(ui)->fg,
                         st(ui)->bg);
    ui->props.tab_from[i] = self->x + tx;
    ui->props.tab_to[i] = self->x + tx + text_w;
    tx += text_w + 1;
  }

  int page_row = tabs_row + 2;
  int page_col = col + 3;
  int page_w = w - 6;

  if (ui->props.gone) {
    ctui_widget_puts_cut(self, comp, page_row, page_col,
                         "This process has ended.", page_w, st(ui)->fg,
                         st(ui)->bg);
  }

  else if (ui->props.tab == TAB_GENERAL) {
    general(ui, self, comp, page_row, page_col, page_w);
  }

  else if (ui->props.tab == TAB_PERF) {
    performance(ui, self, comp, page_row, page_col, page_w, h - 6);
  }

  else {
    io(ui, self, comp, page_row, page_col, page_w);
  }

  int buttons_row = row + h - 2;
  ui->props.btn_row = self->y + buttons_row;
  int box_w = 17;
  int ok = col + w - 3 - box_w;
  int end = ok - 1 - box_w;
  int theirs = ui->props.last.uid != ui->pl.uid && ui->pl.uid != 0;

  button(ui, self, comp, buttons_row, end, box_w, "End Process",
         ui->props.gone || theirs);
  button(ui, self, comp, buttons_row, ok, box_w, "OK", 0);
  ui->props.end_from = self->x + end;
  ui->props.end_to = self->x + end + box_w;
  ui->props.ok_from = self->x + ok;
  ui->props.ok_to = self->x + ok + box_w;
}
