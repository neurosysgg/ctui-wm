/* ctui-top's keys and mouse, the help box and the status bar. */
#define _GNU_SOURCE
#include "top_internal.h"

#include <stdio.h>
#include <string.h>

static char g_filter_buf[sizeof g_pl.filter];
CTUI_ENTRY g_filter = {.buf = g_filter_buf,
                       .cap = sizeof g_filter_buf,
                       .placeholder = "a name, part of a command, or a pid"};
int g_filtering;
CTUI_DIALOG g_dlg = {.progress = -1};

/* the keys in a column 23 cells wide (the arrows are one cell each) */
static const char HELP[] =
    "\xe2\x86\x91\xe2\x86\x93 PgUp PgDn Home End  move in the processes\n"
    "/ or f                 filter (Enter keeps it, Esc clears it)\n"
    "s / S                  sort by the next / previous column\n"
    "r                      reverse the order\n"
    "u                      your processes only, or everyone's\n"
    "1 2 3 4                CPU, memory + disks, network, processes\n"
    "\xe2\x86\x90 \xe2\x86\x92                    the network's interface\n"
    "+ / -                  a slower / faster tick\n"
    "q                      quit\n"
    "\n"
    "Graphs: the green line is the total, the red one the kernel's time "
    "(the CPU) or what's sent (the network). A header click sorts.";

static void open_help(void) {
  g_dlg.open = 1;
  g_dlg.title = "ctui-top keys";
  g_dlg.text = HELP;
  g_dlg.buttons[0] = "OK";
  g_dlg.button_count = 1;
  g_dlg.focus = 0;
  g_dlg.width = 64;
  g_dlg.style = &g_sh.style;
}

static void filter_changed(void) {
  snprintf(g_pl.filter, sizeof g_pl.filter, "%s", g_filter_buf);
  ctui_wm_top_plist_build(&g_pl, &g_t);
  ctui_wm_top_table_sync();
}

static void filter_mode(int on) {
  int had = g_filtering || g_pl.filter[0];
  g_filtering = on;
  if (had != (g_filtering || g_pl.filter[0])) {
    ctui_wm_top_relayout(); /* the table gives / takes its last row */
  }
}

static void toggle_box(int box) {
  unsigned bit = 1u << box;
  g_shown ^= bit;
  if (!g_shown) {
    g_shown = bit; /* the last one stays */
  }
  ctui_wm_top_relayout();
}

static void next_net(int step) {
  int n = g_t.nnets, at = 0;
  if (n < 2) {
    return;
  }
  for (int i = 0; i < n; i++) {
    if (!strcmp(g_t.nets[i].name, g_net)) {
      at = i;
    }
  }
  at = ((at + step) % n + n) % n;
  snprintf(g_net, sizeof g_net, "%s", g_t.nets[at].name);
  g_rx.count = g_tx.count = 0; /* its history starts now */
}

static void sort_step(int step) {
  g_pl.sort = ((g_pl.sort + step) % CTUI_WM_TOP_SORTS + CTUI_WM_TOP_SORTS) %
              CTUI_WM_TOP_SORTS;
  g_pl.desc = g_pl.sort != CTUI_WM_TOP_SORT_PID &&
              g_pl.sort != CTUI_WM_TOP_SORT_USER &&
              g_pl.sort != CTUI_WM_TOP_SORT_NAME;
  ctui_wm_top_plist_build(&g_pl, &g_t);
  ctui_wm_top_table_sync();
}

/* the table's keys: the cursor moves, plist follows its process */
static int table_key(const CTUI_KEYPRESS_EVENT_DATA *kp) {
  if (kp->type == CTUI_KEY_ENTER) {
    return 0; /* the details pane is c2's */
  }
  int r = ctui_table_key(&g_table, kp);
  if (r == CTUI_TABLE_MOVED) {
    ctui_wm_top_plist_select(&g_pl, &g_t, g_table.selected);
  }
  return r != CTUI_TABLE_NONE;
}

int ctui_wm_top_on_key(CTUI_WIDGET *self, CTUI_EVENT *ev) {
  (void)self;
  const CTUI_KEYPRESS_EVENT_DATA *kp = ev->event_data;
  if (g_dlg.open) {
    ctui_dialog_key(&g_dlg, kp);
    return 1;
  }
  if (g_filtering) {
    if (kp->type == CTUI_KEY_ENTER) {
      filter_mode(0);
      return 1;
    }
    if (kp->type == CTUI_KEY_ESC) {
      ctui_entry_clear(&g_filter);
      filter_changed();
      filter_mode(0);
      return 1;
    }
    if (kp->type == CTUI_KEY_UP || kp->type == CTUI_KEY_DOWN ||
        kp->type == CTUI_KEY_PGUP || kp->type == CTUI_KEY_PGDN) {
      return table_key(kp);
    }
    if (ctui_entry_key(&g_filter, kp)) {
      filter_changed();
    }
    return 1;
  }
  if (kp->type == CTUI_KEY_F1) {
    open_help();
    return 1;
  }
  if (kp->type == CTUI_KEY_ESC && g_pl.filter[0]) {
    ctui_entry_clear(&g_filter);
    filter_changed();
    filter_mode(0);
    return 1;
  }
  if (kp->type == CTUI_KEY_LEFT || kp->type == CTUI_KEY_RIGHT) {
    next_net(kp->type == CTUI_KEY_LEFT ? -1 : 1);
    return 1;
  }
  if (kp->type != CTUI_KEY_CHAR) {
    return table_key(kp);
  }
  switch (kp->ch) {
  case 'q':
    ctui_app_quit();
    return 0;
  case '?':
    open_help();
    return 1;
  case '/':
  case 'f':
    filter_mode(1);
    return 1;
  case 's':
  case 'S':
    sort_step(kp->ch == 's' ? 1 : -1);
    return 1;
  case 'r':
    g_pl.desc = !g_pl.desc;
    ctui_wm_top_plist_build(&g_pl, &g_t);
    ctui_wm_top_table_sync();
    return 1;
  case 'u':
    g_pl.own_only = !g_pl.own_only;
    ctui_wm_top_plist_build(&g_pl, &g_t);
    ctui_wm_top_table_sync();
    return 1;
  case '1':
    toggle_box(CTUI_WM_TOP_BOX_CPU);
    return 1;
  case '2':
    toggle_box(CTUI_WM_TOP_BOX_MEM);
    return 1;
  case '3':
    toggle_box(CTUI_WM_TOP_BOX_NET);
    return 1;
  case '4':
    toggle_box(CTUI_WM_TOP_BOX_PROCS);
    return 1;
  case '+':
    ctui_wm_top_every(g_every_ms < 1000 ? g_every_ms * 2 : g_every_ms + 1000);
    return 1;
  case '-':
    ctui_wm_top_every(g_every_ms <= 1000 ? g_every_ms / 2
                                         : g_every_ms - 1000);
    return 1;
  case 'j':
  case 'k': {
    CTUI_KEYPRESS_EVENT_DATA arrow = {
        .type = kp->ch == 'j' ? CTUI_KEY_DOWN : CTUI_KEY_UP};
    return table_key(&arrow);
  }
  default:
    return 0;
  }
}

int ctui_wm_top_on_mouse(CTUI_WIDGET *self, CTUI_EVENT *ev) {
  (void)self;
  const CTUI_MOUSE_EVENT_DATA *m = ev->event_data;
  if (g_dlg.open) {
    ctui_dialog_mouse(&g_dlg, m);
    return 1;
  }
  int held = ctui_scrollbar_held(m);
  if (!held && !ctui_widget_contains(&g_table_w, m->row, m->col)) {
    return 0;
  }
  int r = ctui_table_mouse(&g_table, &g_table_w, m);
  if (r == CTUI_TABLE_SORT) {
    return ctui_wm_top_table_sort(g_table.sort_col);
  }
  if (r != CTUI_TABLE_NONE) {
    ctui_wm_top_plist_select(&g_pl, &g_t, g_table.selected);
  }
  return r != CTUI_TABLE_NONE;
}

void ctui_wm_top_status_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  const CTUI_STYLE *st = &g_sh.style;
  ctui_wm_appshell_panel(self, 0, 0, self->w, self->h);
  for (int x = 0; x < self->w; x++) {
    ctui_widget_putc(self, comp, 0, x, ' ', st->fg, st->bg);
  }
  char line[256];
  if (g_filtering) {
    snprintf(line, sizeof line,
             " type to filter \xc2\xb7 Enter keep \xc2\xb7 Esc clear \xc2\xb7 "
             "\xe2\x86\x91\xe2\x86\x93 move");
  } else {
    snprintf(line, sizeof line,
             " / filter \xc2\xb7 s sort \xc2\xb7 r reverse \xc2\xb7 u yours "
             "\xc2\xb7 1-4 boxes \xc2\xb7 +/- tick \xc2\xb7 ? help \xc2\xb7 "
             "q quit");
  }
  ctui_widget_puts_cut(self, comp, 0, 0, line, self->w, st->fg, st->bg);
  char tick[32];
  snprintf(tick, sizeof tick, "every %.1f s ", g_every_ms / 1000.0);
  int tw = (int)strlen(tick);
  if (self->w > tw + 60) {
    ctui_widget_puts(self, comp, 0, self->w - tw, tick, st->dim_fg, st->bg);
  }
}

void ctui_wm_top_dlg_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  ctui_dialog_render(self, comp);
}
