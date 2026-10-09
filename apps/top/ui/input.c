/* ctui-top's keys and mouse, the help box and the status bar. */
#define _GNU_SOURCE
#include "top_internal.h"

#include "act.h"

#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

static char g_filter_buf[sizeof g_pl.filter];
CTUI_ENTRY g_filter = {.buf = g_filter_buf,
                       .cap = sizeof g_filter_buf,
                       .placeholder = "a name, part of a command, or a pid"};
int g_filtering;
CTUI_DIALOG g_dlg = {.progress = -1};
CTUI_POPMENU g_menu;
char g_msg[256];
int g_msg_err;

enum { DLG_HELP = 1, DLG_KILL };
static int g_dlg_kind;
/* what the menu or the question is about: the row's process then */
static struct {
  int pid;
  unsigned long long start;
  char comm[64];
  int nice;
} g_target;

enum { ACT_TERM = 1, ACT_KILL, ACT_SIG, ACT_PRIO, ACT_PROPS };

/* the keys in a column 23 cells wide (the arrows are one cell each) */
static const char HELP[] =
    "\xe2\x86\x91\xe2\x86\x93 PgUp PgDn Home End  move in the processes\n"
    "Enter                  the process's Properties\n"
    "Del / Shift+Del        End Process (TERM) / Kill (KILL, asks)\n"
    "m, right click         the process's menu: signals, priority\n"
    "t                      the tree; \xe2\x86\x90 \xe2\x86\x92 fold, unfold\n"
    "/ or f                 filter (Enter keeps it, Esc clears it)\n"
    "s / S                  sort by the next / previous column\n"
    "r                      reverse the order\n"
    "u                      your processes only, or everyone's\n"
    "1 2 3 4 5              CPU, memory + disks, network, processes, GPU\n"
    "g                      the GPU box's next card\n"
    "i / I                  the network's next / previous interface\n"
    "+ / -                  a slower / faster tick\n"
    "q                      quit\n"
    "\n"
    "Graphs: the green line is the total, the red one the kernel's time "
    "(the CPU) or what's sent (the network). A header click sorts. Signals "
    "and priorities only reach your own processes.";

void ctui_wm_top_msg(int err, const char *fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(g_msg, sizeof g_msg, fmt, ap);
  va_end(ap);
  g_msg_err = err;
}

static void open_help(void) {
  g_dlg_kind = DLG_HELP;
  g_dlg.open = 1;
  g_dlg.title = "ctui-top keys";
  g_dlg.text = HELP;
  g_dlg.buttons[0] = "OK";
  g_dlg.button_count = 1;
  g_dlg.focus = 0;
  g_dlg.width = 66;
  g_dlg.style = &g_sh.style;
}

static const char *sig_name(int sig) {
  switch (sig) {
  case SIGTERM:
    return "End Process (TERM)";
  case SIGKILL:
    return "Kill";
  case SIGSTOP:
    return "Stop";
  case SIGCONT:
    return "Continue";
  case SIGHUP:
    return "Hang up";
  case SIGINT:
    return "Interrupt";
  default:
    return "a signal";
  }
}

void ctui_wm_top_send(int pid, unsigned long long start, const char *comm,
                      int sig) {
  int err = ctui_wm_top_signal("", pid, start, sig);
  if (err) {
    ctui_wm_top_msg(1, "%s to %s (%d): %s", sig_name(sig), comm, pid,
                    ctui_wm_top_act_error(err));
  } else {
    ctui_wm_top_msg(0, "%s sent to %s (%d)", sig_name(sig), comm, pid);
  }
}

static int aim(void) {
  const CTUI_WM_TOP_PROC *p = ctui_wm_top_plist_cursor(&g_pl, &g_t);
  if (!p) {
    return 0;
  }
  g_target.pid = p->pid;
  g_target.start = p->start;
  g_target.nice = p->nice;
  snprintf(g_target.comm, sizeof g_target.comm, "%s", p->comm);
  return 1;
}

static int mine(void) {
  const CTUI_WM_TOP_PROC *p = ctui_wm_top_proc(&g_t, g_target.pid);
  return p && (p->uid == g_pl.uid || geteuid() == 0);
}

static void ask_kill(void) {
  static char text[200];
  g_dlg_kind = DLG_KILL;
  snprintf(text, sizeof text,
           "Kill %s (%d)? It ends at once, without saving anything.",
           g_target.comm, g_target.pid);
  g_dlg.open = 1;
  g_dlg.title = "Kill";
  g_dlg.text = text;
  g_dlg.buttons[0] = "Kill";
  g_dlg.buttons[1] = "Cancel";
  g_dlg.button_count = 2;
  g_dlg.focus = 1;
  g_dlg.width = 52;
  g_dlg.style = &g_sh.style;
}

static void dialog_done(int what) {
  if (what == CTUI_DIALOG_CHOSEN && g_dlg_kind == DLG_KILL &&
      g_dlg.focus == 0) {
    ctui_wm_top_send(g_target.pid, g_target.start, g_target.comm, SIGKILL);
  }
  if (what == CTUI_DIALOG_CHOSEN || what == CTUI_DIALOG_CANCEL) {
    g_dlg_kind = 0;
  }
}

/* the menu, built for the target when it opens */
static CTUI_POPMENU_ITEM g_prio_items[5], g_menu_items[12];

static void open_menu(int row, int col) {
  if (!aim()) {
    return;
  }
  unsigned off = mine() ? 0 : CTUI_POPMENU_OFF;
  static const int nices[5] = {CTUI_WM_TOP_PRIO_HIGH, CTUI_WM_TOP_PRIO_ABOVE,
                               CTUI_WM_TOP_PRIO_NORMAL, CTUI_WM_TOP_PRIO_BELOW,
                               CTUI_WM_TOP_PRIO_LOW};
  static const char *const names[5] = {"&High", "&Above Normal", "&Normal",
                                       "&Below Normal", "&Low"};
  int floor = ctui_wm_top_nice_floor();
  for (int i = 0; i < 5; i++) {
    /* a higher priority than now, past what this user may set: greyed */
    unsigned no =
        nices[i] < g_target.nice && nices[i] < floor ? CTUI_POPMENU_OFF : 0;
    unsigned cur = !strcmp(ctui_wm_top_prio_name(g_target.nice),
                           ctui_wm_top_prio_name(nices[i]))
                       ? CTUI_POPMENU_CHECKED | CTUI_POPMENU_RADIO
                       : 0;
    g_prio_items[i] = (CTUI_POPMENU_ITEM){.label = names[i],
                                          .act = ACT_PRIO,
                                          .arg = nices[i],
                                          .flags = off | no | cur};
  }
  CTUI_POPMENU_ITEM items[] = {
      {.label = "&End Process", .keys = "Del", .act = ACT_TERM, .flags = off},
      {.label = "&Kill", .keys = "Shift+Del", .act = ACT_KILL, .flags = off},
      {.flags = CTUI_POPMENU_SEP},
      {.label = "&Stop", .act = ACT_SIG, .arg = SIGSTOP, .flags = off},
      {.label = "&Continue", .act = ACT_SIG, .arg = SIGCONT, .flags = off},
      {.label = "&Hang Up", .act = ACT_SIG, .arg = SIGHUP, .flags = off},
      {.label = "&Interrupt", .act = ACT_SIG, .arg = SIGINT, .flags = off},
      {.flags = CTUI_POPMENU_SEP},
      {.label = "Set &Priority",
       .sub = g_prio_items,
       .sub_count = 5,
       .flags = off},
      {.flags = CTUI_POPMENU_SEP},
      {.label = "P&roperties", .keys = "Enter", .act = ACT_PROPS},
  };
  int n = (int)(sizeof items / sizeof *items);
  memcpy(g_menu_items, items, sizeof items);
  g_menu.style = &g_sh.style;
  ctui_popmenu_open(&g_menu, g_menu_items, n, row, col, g_dlg_w.h, g_dlg_w.w);
}

static void open_props(void) {
  const CTUI_WM_TOP_PROC *p = ctui_wm_top_plist_cursor(&g_pl, &g_t);
  if (p) {
    ctui_wm_top_props_open(p);
  }
}

static void menu_chosen(const CTUI_POPMENU_ITEM *it) {
  if (!it) {
    return;
  }
  switch (it->act) {
  case ACT_TERM:
    ctui_wm_top_send(g_target.pid, g_target.start, g_target.comm, SIGTERM);
    break;
  case ACT_KILL:
    ask_kill();
    break;
  case ACT_SIG:
    ctui_wm_top_send(g_target.pid, g_target.start, g_target.comm, it->arg);
    break;
  case ACT_PRIO: {
    int err = ctui_wm_top_renice("", g_target.pid, g_target.start, it->arg);
    if (err) {
      ctui_wm_top_msg(1, "Priority of %s (%d): %s", g_target.comm, g_target.pid,
                      ctui_wm_top_act_error(err));
    } else {
      ctui_wm_top_msg(0, "%s (%d) set to %s", g_target.comm, g_target.pid,
                      ctui_wm_top_prio_name(it->arg));
    }
    break;
  }
  case ACT_PROPS: {
    const CTUI_WM_TOP_PROC *p = ctui_wm_top_proc(&g_t, g_target.pid);
    if (p && p->start == g_target.start) {
      ctui_wm_top_props_open(p);
    }
    break;
  }
  default:
    break;
  }
}

/* the cursor row's screen cell, for a menu opened by key */
static void cursor_cell(int *row, int *col) {
  *row = g_table_w.y + 1 + g_table.selected - g_table.scroll;
  *col = g_table_w.x + 12;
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

static void rebuild(void) {
  ctui_wm_top_plist_build(&g_pl, &g_t);
  ctui_wm_top_table_sync();
}

/* ← in the tree: fold the branch, or go up to the parent; → unfold, or
 * down to the first child */
static int tree_key(int right) {
  int row = g_pl.selected;
  if (row < 0 || row >= g_pl.count) {
    return 0;
  }
  const CTUI_WM_TOP_TREEROW *r = &g_pl.info[row];
  if (right) {
    if (r->kids && r->folded) {
      ctui_wm_top_plist_fold(&g_pl, &g_t, row, 0);
    } else if (r->kids) {
      ctui_wm_top_plist_select(&g_pl, &g_t, row + 1);
    }
  } else if (r->kids && !r->folded) {
    ctui_wm_top_plist_fold(&g_pl, &g_t, row, 1);
  } else {
    int up = ctui_wm_top_plist_parent(&g_pl, row);
    if (up >= 0) {
      ctui_wm_top_plist_select(&g_pl, &g_t, up);
    }
  }
  ctui_wm_top_table_sync();
  return 1;
}

/* the table's keys: the cursor moves, plist follows its process */
static int table_key(const CTUI_KEYPRESS_EVENT_DATA *kp) {
  int r = ctui_table_key(&g_table, kp);
  if (r == CTUI_TABLE_MOVED) {
    ctui_wm_top_plist_select(&g_pl, &g_t, g_table.selected);
  } else if (r == CTUI_TABLE_ACTIVATE) {
    open_props();
  }
  return r != CTUI_TABLE_NONE;
}

int ctui_wm_top_on_key(CTUI_WIDGET *self, CTUI_EVENT *ev) {
  (void)self;
  const CTUI_KEYPRESS_EVENT_DATA *kp = ev->event_data;
  if (ctui_popmenu_is_open(&g_menu)) {
    if (ctui_popmenu_key(&g_menu, kp) == CTUI_POPMENU_CHOSEN) {
      menu_chosen(g_menu.chosen);
    }
    return 1;
  }
  if (g_dlg.open) {
    dialog_done(ctui_dialog_key(&g_dlg, kp));
    return 1;
  }
  if (g_props_open) {
    return ctui_wm_top_props_key(kp);
  }
  if (g_big_open) {
    return ctui_wm_top_big_key(kp);
  }
  g_msg[0] = '\0';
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
  if (kp->type == CTUI_KEY_DELETE) {
    if (aim()) {
      if (kp->mods & CTUI_MOD_SHIFT) {
        ask_kill();
      } else {
        ctui_wm_top_send(g_target.pid, g_target.start, g_target.comm, SIGTERM);
      }
    }
    return 1;
  }
  if (kp->type == CTUI_KEY_LEFT || kp->type == CTUI_KEY_RIGHT) {
    return g_pl.tree && tree_key(kp->type == CTUI_KEY_RIGHT);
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
    rebuild();
    return 1;
  case 'u':
    g_pl.own_only = !g_pl.own_only;
    rebuild();
    return 1;
  case 't':
    g_pl.tree = !g_pl.tree;
    rebuild();
    return 1;
  case 'm': {
    int row, col;
    cursor_cell(&row, &col);
    open_menu(row, col);
    return 1;
  }
  case 'i':
  case 'I':
    next_net(kp->ch == 'i' ? 1 : -1);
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
  case '5':
    toggle_box(CTUI_WM_TOP_BOX_GPU);
    return 1;
  case 'g':
    ctui_wm_top_next_gpu();
    return 1;
  case '+':
    ctui_wm_top_every(g_every_ms < 1000 ? g_every_ms * 2 : g_every_ms + 1000);
    return 1;
  case '-':
    ctui_wm_top_every(g_every_ms <= 1000 ? g_every_ms / 2 : g_every_ms - 1000);
    return 1;
  case 'j':
  case 'k': {
    CTUI_KEYPRESS_EVENT_DATA arrow = {.type = kp->ch == 'j' ? CTUI_KEY_DOWN
                                                            : CTUI_KEY_UP};
    return table_key(&arrow);
  }
  default:
    return 0;
  }
}

/* where the pointer was last (a graph's value under it) */
static struct {
  int on, row, col, px;
} g_ptr;
static char g_hover[160];

/* the value under the pointer, "CPU 3: 42 % · 18 s ago", into out ("" off
 * a graph) */
static void hover_text(char *out, size_t cap) {
  out[0] = '\0';
  if (!g_ptr.on || g_props_open || g_dlg.open ||
      ctui_popmenu_is_open(&g_menu)) {
    return;
  }
  const CTUI_WM_TOP_GRAPH *g =
      ctui_wm_top_graphs_at(&g_graphs, g_ptr.row, g_ptr.col, g_big_open);
  int cw = 0, ch = 0;
  if (ctui_drawn_cell_px(&cw, &ch) != 0) {
    cw = ch = 0;
  }
  int i = g ? ctui_wm_top_graph_sample(g, g_ptr.col, g_ptr.px, cw, ch) : -1;
  if (i < 0) {
    return;
  }
  char ago[32];
  ctui_wm_top_ago(g->count - 1 - i, g_every_ms, ago, sizeof ago);
  /* the histories as the graph was handed them: a tick since then moved
   * them on by one at most, which shows on the next frame */
  const CTUI_WM_TOP_RING *a = NULL, *b = NULL;
  const char *name = "CPU", *second = "kernel";
  char core[16];
  switch (g->kind) {
  case CTUI_WM_TOP_G_CPU:
    a = &g_cpu_hist;
    b = &g_cpu_kern;
    break;
  case CTUI_WM_TOP_G_CORE:
    a = g->index < g_core_hist_n ? &g_core_hist[g->index] : NULL;
    snprintf(core, sizeof core, "CPU %d", g->index);
    name = core;
    break;
  case CTUI_WM_TOP_G_MEM:
    a = &g_mem_hist;
    name = "Memory";
    break;
  case CTUI_WM_TOP_G_GPU:
    a = &g_gpu_hist;
    b = &g_gpu_mem_hist;
    name = "GPU";
    second = "memory controller";
    break;
  case CTUI_WM_TOP_G_NET: {
    /* the rates themselves: the graph's were scaled */
    int r = g_rx.count - g->count + i, t = g_tx.count - g->count + i;
    if (r < 0 || r >= g_rx.count || t < 0 || t >= g_tx.count) {
      return;
    }
    char rx[16], tx[16];
    ctui_wm_top_bytes(g_rx.v[r], rx, sizeof rx);
    ctui_wm_top_bytes(g_tx.v[t], tx, sizeof tx);
    snprintf(out, cap,
             "%s: \xe2\x96\xbc %s/s received \xc2\xb7 \xe2\x96\xb2 %s/s "
             "sent \xc2\xb7 %s",
             g_net, rx, tx, ago);
    return;
  }
  }
  if (!a || i >= a->count) {
    return;
  }
  if (b && b->count == a->count) {
    snprintf(out, cap, "%s: %d %% (%s %d %%) \xc2\xb7 %s", name, a->v[i],
             second, b->v[i], ago);
  } else {
    snprintf(out, cap, "%s: %d %% \xc2\xb7 %s", name, a->v[i], ago);
  }
}

/* the pointer at m: 1 when what it reads changed */
static int hover(const CTUI_MOUSE_EVENT_DATA *m) {
  g_ptr.on = 1;
  g_ptr.row = m->row;
  g_ptr.col = m->col;
  g_ptr.px = m->px;
  char t[sizeof g_hover];
  hover_text(t, sizeof t);
  if (!strcmp(t, g_hover)) {
    return 0;
  }
  snprintf(g_hover, sizeof g_hover, "%s", t);
  return 1;
}

int ctui_wm_top_on_mouse(CTUI_WIDGET *self, CTUI_EVENT *ev) {
  (void)self;
  const CTUI_MOUSE_EVENT_DATA *m = ev->event_data;
  int moved = hover(m);
  if (ctui_popmenu_is_open(&g_menu)) {
    if (ctui_popmenu_mouse(&g_menu, m) == CTUI_POPMENU_CHOSEN) {
      menu_chosen(g_menu.chosen);
    }
    return 1;
  }
  if (g_dlg.open) {
    dialog_done(ctui_dialog_mouse(&g_dlg, m));
    return 1;
  }
  if (g_props_open) {
    return ctui_wm_top_props_mouse(m);
  }
  if (g_big_open) {
    return ctui_wm_top_big_mouse(m) || moved;
  }
  if (m->action == CTUI_MOUSE_MOTION && m->button < 0) {
    return moved;
  }
  /* a click on a graph: it big, in a window of its own */
  const CTUI_WM_TOP_GRAPH *g =
      ctui_wm_top_graphs_at(&g_graphs, m->row, m->col, 0);
  if (g && m->action == CTUI_MOUSE_PRESS && m->button == 0) {
    ctui_wm_top_big_open(g);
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
  if (r == CTUI_TABLE_MENU) {
    open_menu(m->row, m->col);
  } else if (r == CTUI_TABLE_ACTIVATE) {
    open_props();
  }
  return r != CTUI_TABLE_NONE;
}

void ctui_wm_top_status_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  const CTUI_STYLE *st = &g_sh.style;
  ctui_wm_appshell_panel(self, 0, 0, self->w, self->h);
  for (int x = 0; x < self->w; x++) {
    ctui_widget_putc(self, comp, 0, x, ' ', st->fg, st->bg);
  }
  char line[300];
  /* (again each frame: a tick moves the samples under the pointer) */
  hover_text(g_hover, sizeof g_hover);
  if (g_msg[0]) {
    snprintf(line, sizeof line, " %s", g_msg);
  } else if (g_hover[0]) {
    snprintf(line, sizeof line, " %s", g_hover);
  } else if (g_big_open) {
    snprintf(line, sizeof line,
             " point at the graph for its values \xc2\xb7 Esc close");
  } else if (g_props_open) {
    snprintf(line, sizeof line,
             " \xe2\x86\x90\xe2\x86\x92 tabs \xc2\xb7 Del End Process \xc2\xb7 "
             "Esc close");
  } else if (g_filtering) {
    snprintf(line, sizeof line,
             " type to filter \xc2\xb7 Enter keep \xc2\xb7 Esc clear \xc2\xb7 "
             "\xe2\x86\x91\xe2\x86\x93 move");
  } else {
    snprintf(line, sizeof line,
             " Enter properties \xc2\xb7 Del end \xc2\xb7 m menu \xc2\xb7 t "
             "tree \xc2\xb7 / filter \xc2\xb7 s sort \xc2\xb7 u yours \xc2\xb7 "
             "1-5 boxes \xc2\xb7 ? help \xc2\xb7 q quit");
  }
  ctui_widget_puts_cut(self, comp, 0, 0, line, self->w,
                       g_msg[0] && g_msg_err ? st->error_fg : st->fg, st->bg);
  char tick[32];
  snprintf(tick, sizeof tick, "every %.1f s ", g_every_ms / 1000.0);
  int tw = (int)strlen(tick);
  if (self->w > tw + (int)strlen(line) + 2) {
    ctui_widget_puts(self, comp, 0, self->w - tw, tick, st->dim_fg, st->bg);
  }
}

void ctui_wm_top_dlg_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  ctui_dialog_render(self, comp);
}

void ctui_wm_top_menu_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  ctui_popmenu_render(self, comp);
}
