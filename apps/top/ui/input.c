/* ctui-top's keys and mouse, the help box and the status bar. */
#define _GNU_SOURCE
#include "top_internal.h"

#include "act.h"

#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

enum { DLG_HELP = 1, DLG_KILL };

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
    "(the CPU) or what's sent (the network). A header click sorts; the lines "
    "between the boxes drag. Signals "
    "and priorities only reach your own processes.";

void ctui_wm_top_msg(TOP_UI *ui, int err, const char *fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(ui->msg, sizeof ui->msg, fmt, ap);
  va_end(ap);
  ui->msg_err = err;
}

static void open_help(TOP_UI *ui) {
  ui->dlg_kind = DLG_HELP;
  ui->dlg.open = 1;
  ui->dlg.title = "ctui-top keys";
  ui->dlg.text = HELP;
  ui->dlg.buttons[0] = "OK";
  ui->dlg.button_count = 1;
  ui->dlg.focus = 0;
  ui->dlg.width = 66;
  ui->dlg.style = &ui->sh.style;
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

void ctui_wm_top_send(TOP_UI *ui, int pid, unsigned long long start,
                      const char *comm, int sig) {
  int err = ctui_wm_top_signal("", pid, start, sig);
  if (err) {
    ctui_wm_top_msg(ui, 1, "%s to %s (%d): %s", sig_name(sig), comm, pid,
                    ctui_wm_top_act_error(err));
  }

  else {
    ctui_wm_top_msg(ui, 0, "%s sent to %s (%d)", sig_name(sig), comm, pid);
  }
}

static int aim(TOP_UI *ui) {
  const CTUI_WM_TOP_PROC *proc = ctui_wm_top_plist_cursor(&ui->pl, &ui->t);
  if (!proc) {
    return 0;
  }

  ui->target.pid = proc->pid;
  ui->target.start = proc->start;
  ui->target.nice = proc->nice;
  snprintf(ui->target.comm, sizeof ui->target.comm, "%s", proc->comm);

  return 1;
}

static int mine(TOP_UI *ui) {
  const CTUI_WM_TOP_PROC *proc = ctui_wm_top_proc(&ui->t, ui->target.pid);
  return proc && (proc->uid == ui->pl.uid || geteuid() == 0);
}

static void ask_kill(TOP_UI *ui) {
  ui->dlg_kind = DLG_KILL;
  snprintf(ui->dlg_text, sizeof ui->dlg_text,
           "Kill %s (%d)? It ends at once, without saving anything.",
           ui->target.comm, ui->target.pid);
  ui->dlg.open = 1;
  ui->dlg.title = "Kill";
  ui->dlg.text = ui->dlg_text;
  ui->dlg.buttons[0] = "Kill";
  ui->dlg.buttons[1] = "Cancel";
  ui->dlg.button_count = 2;
  ui->dlg.focus = 1;
  ui->dlg.width = 52;
  ui->dlg.style = &ui->sh.style;
}

static void dialog_done(TOP_UI *ui, int what) {
  if (what == CTUI_DIALOG_CHOSEN && ui->dlg_kind == DLG_KILL &&
      ui->dlg.focus == 0) {
    ctui_wm_top_send(ui, ui->target.pid, ui->target.start, ui->target.comm,
                     SIGKILL);
  }

  if (what == CTUI_DIALOG_CHOSEN || what == CTUI_DIALOG_CANCEL) {
    ui->dlg_kind = 0;
  }
}

/* the menu, built for the target when it opens */

static void open_menu(TOP_UI *ui, int row, int col) {
  if (!aim(ui)) {
    return;
  }

  unsigned off = mine(ui) ? 0 : CTUI_POPMENU_OFF;
  static const int nices[5] = {CTUI_WM_TOP_PRIO_HIGH, CTUI_WM_TOP_PRIO_ABOVE,
                               CTUI_WM_TOP_PRIO_NORMAL, CTUI_WM_TOP_PRIO_BELOW,
                               CTUI_WM_TOP_PRIO_LOW};
  static const char *const names[5] = {"&High", "&Above Normal", "&Normal",
                                       "&Below Normal", "&Low"};
  int floor = ctui_wm_top_nice_floor();

  for (int i = 0; i < 5; i++) {
    /* a higher priority than now, past what this user may set: greyed */
    unsigned disabled =
        nices[i] < ui->target.nice && nices[i] < floor ? CTUI_POPMENU_OFF : 0;
    unsigned cur = !strcmp(ctui_wm_top_prio_name(ui->target.nice),
                           ctui_wm_top_prio_name(nices[i]))
                       ? CTUI_POPMENU_CHECKED | CTUI_POPMENU_RADIO
                       : 0;

    ui->prio_items[i] = (CTUI_POPMENU_ITEM){.label = names[i],
                                            .act = ACT_PRIO,
                                            .arg = nices[i],
                                            .flags = off | disabled | cur};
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
       .sub = ui->prio_items,
       .sub_count = 5,
       .flags = off},
      {.flags = CTUI_POPMENU_SEP},
      {.label = "P&roperties", .keys = "Enter", .act = ACT_PROPS},
  };
  int count = (int)(sizeof items / sizeof *items);

  memcpy(ui->menu_items, items, sizeof items);
  ui->menu.style = &ui->sh.style;
  ctui_popmenu_open(&ui->menu, ui->menu_items, count, row, col, ui->dlg_w.h,
                    ui->dlg_w.w);
}

static void open_props(TOP_UI *ui) {
  const CTUI_WM_TOP_PROC *proc = ctui_wm_top_plist_cursor(&ui->pl, &ui->t);
  if (proc) {
    ctui_wm_top_props_open(ui, proc);
  }
}

static void menu_chosen(TOP_UI *ui, const CTUI_POPMENU_ITEM *item) {
  if (!item) {
    return;
  }

  switch (item->act) {
  case ACT_TERM:
    ctui_wm_top_send(ui, ui->target.pid, ui->target.start, ui->target.comm,
                     SIGTERM);
    break;
  case ACT_KILL:
    ask_kill(ui);
    break;
  case ACT_SIG:
    ctui_wm_top_send(ui, ui->target.pid, ui->target.start, ui->target.comm,
                     item->arg);
    break;
  case ACT_PRIO: {
    int err =
        ctui_wm_top_renice("", ui->target.pid, ui->target.start, item->arg);
    if (err) {
      ctui_wm_top_msg(ui, 1, "Priority of %s (%d): %s", ui->target.comm,
                      ui->target.pid, ctui_wm_top_act_error(err));
    }

    else {
      ctui_wm_top_msg(ui, 0, "%s (%d) set to %s", ui->target.comm,
                      ui->target.pid, ctui_wm_top_prio_name(item->arg));
    }

    break;
  }

  case ACT_PROPS: {
    const CTUI_WM_TOP_PROC *proc = ctui_wm_top_proc(&ui->t, ui->target.pid);
    if (proc && proc->start == ui->target.start) {
      ctui_wm_top_props_open(ui, proc);
    }

    break;
  }

  default:
    break;
  }
}

/* the cursor row's screen cell, for a menu opened by key */
static void cursor_cell(TOP_UI *ui, int *row, int *col) {
  *row = ui->table_w.y + 1 + ui->table.selected - ui->table.scroll;
  *col = ui->table_w.x + 12;
}

static void filter_changed(TOP_UI *ui) {
  snprintf(ui->pl.filter, sizeof ui->pl.filter, "%s", ui->filter_buf);
  ctui_wm_top_plist_build(&ui->pl, &ui->t);
  ctui_wm_top_table_sync(ui);
}

static void filter_mode(TOP_UI *ui, int on) {
  int had = ui->filtering || ui->pl.filter[0];
  ui->filtering = on;

  if (had != (ui->filtering || ui->pl.filter[0])) {
    ctui_wm_top_relayout(ui); /* the table gives / takes its last row */
  }
}

static void toggle_box(TOP_UI *ui, int box) {
  unsigned bit = 1u << box;
  ui->shown ^= bit;

  if (!ui->shown) {
    ui->shown = bit; /* the last one stays */
  }

  ctui_wm_top_relayout(ui);
}

static void next_net(TOP_UI *ui, int step) {
  int total = ui->t.nnets;
  int at = 0;

  if (total < 2) {
    return;
  }

  for (int i = 0; i < total; i++) {
    if (!strcmp(ui->t.nets[i].name, ui->net)) {
      at = i;
    }
  }

  at = ((at + step) % total + total) % total;
  snprintf(ui->net, sizeof ui->net, "%s", ui->t.nets[at].name);
  ui->rx.count = ui->tx.count = 0; /* its history starts now */
}

static void sort_step(TOP_UI *ui, int step) {
  ui->pl.sort = ((ui->pl.sort + step) % CTUI_WM_TOP_SORTS + CTUI_WM_TOP_SORTS) %
                CTUI_WM_TOP_SORTS;
  ui->pl.desc = ui->pl.sort != CTUI_WM_TOP_SORT_PID &&
                ui->pl.sort != CTUI_WM_TOP_SORT_USER &&
                ui->pl.sort != CTUI_WM_TOP_SORT_NAME;
  ctui_wm_top_plist_build(&ui->pl, &ui->t);
  ctui_wm_top_table_sync(ui);
}

static void rebuild(TOP_UI *ui) {
  ctui_wm_top_plist_build(&ui->pl, &ui->t);
  ctui_wm_top_table_sync(ui);
}

/* ← in the tree: fold the branch, or go up to the parent; → unfold, or
 * down to the first child */
static int tree_key(TOP_UI *ui, int right) {
  int row = ui->pl.selected;
  if (row < 0 || row >= ui->pl.count) {
    return 0;
  }

  const CTUI_WM_TOP_TREEROW *treerow = &ui->pl.info[row];
  if (right) {
    if (treerow->kids && treerow->folded) {
      ctui_wm_top_plist_fold(&ui->pl, &ui->t, row, 0);
    }

    else if (treerow->kids) {
      ctui_wm_top_plist_select(&ui->pl, &ui->t, row + 1);
    }
  }

  else if (treerow->kids && !treerow->folded) {
    ctui_wm_top_plist_fold(&ui->pl, &ui->t, row, 1);
  }

  else {
    int up = ctui_wm_top_plist_parent(&ui->pl, row);
    if (up >= 0) {
      ctui_wm_top_plist_select(&ui->pl, &ui->t, up);
    }
  }

  ctui_wm_top_table_sync(ui);
  return 1;
}

/* the table's keys: the cursor moves, plist follows its process */
static int table_key(TOP_UI *ui, const CTUI_KEYPRESS_EVENT_DATA *keypress) {
  int result = ctui_table_key(&ui->table, keypress);
  if (result == CTUI_TABLE_MOVED) {
    ctui_wm_top_plist_select(&ui->pl, &ui->t, ui->table.selected);
  }

  else if (result == CTUI_TABLE_ACTIVATE) {
    open_props(ui);
  }

  return result != CTUI_TABLE_NONE;
}

int ctui_wm_top_on_key(CTUI_WIDGET *self, CTUI_EVENT *event) {
  TOP_UI *ui = self->widget_data;
  const CTUI_KEYPRESS_EVENT_DATA *keypress = event->event_data;

  if (ctui_popmenu_is_open(&ui->menu)) {
    if (ctui_popmenu_key(&ui->menu, keypress) == CTUI_POPMENU_CHOSEN) {
      menu_chosen(ui, ui->menu.chosen);
    }

    return 1;
  }

  if (ui->dlg.open) {
    dialog_done(ui, ctui_dialog_key(&ui->dlg, keypress));
    return 1;
  }

  if (ui->props.open) {
    return ctui_wm_top_props_key(ui, keypress);
  }

  if (ui->big.open) {
    return ctui_wm_top_big_key(ui, keypress);
  }

  ui->msg[0] = '\0';
  if (ui->filtering) {
    if (keypress->type == CTUI_KEY_ENTER) {
      filter_mode(ui, 0);
      return 1;
    }

    if (keypress->type == CTUI_KEY_ESC) {
      ctui_entry_clear(&ui->filter);
      filter_changed(ui);
      filter_mode(ui, 0);

      return 1;
    }

    if (keypress->type == CTUI_KEY_UP || keypress->type == CTUI_KEY_DOWN ||
        keypress->type == CTUI_KEY_PGUP || keypress->type == CTUI_KEY_PGDN) {
      return table_key(ui, keypress);
    }

    if (ctui_entry_key(&ui->filter, keypress)) {
      filter_changed(ui);
    }

    return 1;
  }

  if (keypress->type == CTUI_KEY_F1) {
    open_help(ui);
    return 1;
  }

  if (keypress->type == CTUI_KEY_ESC && ui->pl.filter[0]) {
    ctui_entry_clear(&ui->filter);
    filter_changed(ui);
    filter_mode(ui, 0);

    return 1;
  }

  if (keypress->type == CTUI_KEY_DELETE) {
    if (aim(ui)) {
      if (keypress->mods & CTUI_MOD_SHIFT) {
        ask_kill(ui);
      }

      else {
        ctui_wm_top_send(ui, ui->target.pid, ui->target.start, ui->target.comm,
                         SIGTERM);
      }
    }

    return 1;
  }

  if (keypress->type == CTUI_KEY_LEFT || keypress->type == CTUI_KEY_RIGHT) {
    return ui->pl.tree && tree_key(ui, keypress->type == CTUI_KEY_RIGHT);
  }

  if (keypress->type != CTUI_KEY_CHAR) {
    return table_key(ui, keypress);
  }

  switch (keypress->ch) {
  case 'q':
    ctui_app_quit();
    return 0;
  case '?':
    open_help(ui);
    return 1;
  case '/':
  case 'f':
    filter_mode(ui, 1);
    return 1;
  case 's':
  case 'S':
    sort_step(ui, keypress->ch == 's' ? 1 : -1);
    return 1;
  case 'r':
    ui->pl.desc = !ui->pl.desc;
    rebuild(ui);
    return 1;
  case 'u':
    ui->pl.own_only = !ui->pl.own_only;
    rebuild(ui);
    return 1;
  case 't':
    ui->pl.tree = !ui->pl.tree;
    rebuild(ui);
    return 1;
  case 'm': {
    int row;
    int col;
    cursor_cell(ui, &row, &col);
    open_menu(ui, row, col);

    return 1;
  }

  case 'i':
  case 'I':
    next_net(ui, keypress->ch == 'i' ? 1 : -1);
    return 1;
  case '1':
    toggle_box(ui, CTUI_WM_TOP_BOX_CPU);
    return 1;
  case '2':
    toggle_box(ui, CTUI_WM_TOP_BOX_MEM);
    return 1;
  case '3':
    toggle_box(ui, CTUI_WM_TOP_BOX_NET);
    return 1;
  case '4':
    toggle_box(ui, CTUI_WM_TOP_BOX_PROCS);
    return 1;
  case '5':
    toggle_box(ui, CTUI_WM_TOP_BOX_GPU);
    return 1;
  case 'g':
    ctui_wm_top_next_gpu(ui);
    return 1;
  case '+':
    ctui_wm_top_every(ui, ui->every_ms < 1000 ? ui->every_ms * 2
                                              : ui->every_ms + 1000);
    return 1;
  case '-':
    ctui_wm_top_every(ui, ui->every_ms <= 1000 ? ui->every_ms / 2
                                               : ui->every_ms - 1000);
    return 1;
  case 'j':
  case 'k': {
    CTUI_KEYPRESS_EVENT_DATA arrow = {
        .type = keypress->ch == 'j' ? CTUI_KEY_DOWN : CTUI_KEY_UP};
    return table_key(ui, &arrow);
  }

  default:
    return 0;
  }
}

/* the value under the pointer, "CPU 3: 42 % · 18 s ago", into out ("" off
 * a graph) */
static void hover_text(TOP_UI *ui, char *out, size_t cap) {
  out[0] = '\0';
  if (!ui->ptr.on || ui->props.open || ui->dlg.open ||
      ctui_popmenu_is_open(&ui->menu)) {
    return;
  }

  const CTUI_WM_TOP_GRAPH *graph = ctui_wm_top_graphs_at(
      &ui->graphs, ui->ptr.row, ui->ptr.col, ui->big.open);
  int cell_w = 0;
  int cell_h = 0;

  if (ctui_drawn_cell_px(&cell_w, &cell_h) != 0) {
    cell_w = cell_h = 0;
  }

  int i = graph ? ctui_wm_top_graph_sample(graph, ui->ptr.col, ui->ptr.px,
                                           cell_w, cell_h)
                : -1;
  if (i < 0) {
    return;
  }

  char ago[32];
  ctui_wm_top_ago(graph->count - 1 - i, ui->every_ms, ago, sizeof ago);
  /* the histories as the graph was handed them: a tick since then moved
   * them on by one at most, which shows on the next frame */
  const CTUI_WM_TOP_RING *a = NULL;
  const CTUI_WM_TOP_RING *b = NULL;
  const char *name = "CPU";
  const char *second = "kernel";
  char core[16];

  switch (graph->kind) {
  case CTUI_WM_TOP_G_CPU:
    a = &ui->cpu_hist;
    b = &ui->cpu_kern;
    break;
  case CTUI_WM_TOP_G_CORE:
    a = graph->index < ui->core_hist_n ? &ui->core_hist[graph->index] : NULL;
    snprintf(core, sizeof core, "CPU %d", graph->index);
    name = core;
    break;
  case CTUI_WM_TOP_G_MEM:
    a = &ui->mem_hist;
    name = "Memory";
    break;
  case CTUI_WM_TOP_G_GPU:
    a = &ui->gpu_hist;
    b = &ui->gpu_mem_hist;
    name = "GPU";
    second = "memory controller";
    break;
  case CTUI_WM_TOP_G_NET: {
    /* the rates themselves: the graph's were scaled */
    int rx_at = ui->rx.count - graph->count + i;
    int tx_at = ui->tx.count - graph->count + i;

    if (rx_at < 0 || rx_at >= ui->rx.count || tx_at < 0 ||
        tx_at >= ui->tx.count) {
      return;
    }

    char rx_text[16];
    char tx[16];

    ctui_wm_top_bytes(ui->rx.v[rx_at], rx_text, sizeof rx_text);
    ctui_wm_top_bytes(ui->tx.v[tx_at], tx, sizeof tx);
    snprintf(out, cap,
             "%s: \xe2\x96\xbc %s/s received \xc2\xb7 \xe2\x96\xb2 %s/s "
             "sent \xc2\xb7 %s",
             ui->net, rx_text, tx, ago);

    return;
  }
  }

  if (!a || i >= a->count) {
    return;
  }

  if (b && b->count == a->count) {
    snprintf(out, cap, "%s: %d %% (%s %d %%) \xc2\xb7 %s", name, a->v[i],
             second, b->v[i], ago);
  }

  else {
    snprintf(out, cap, "%s: %d %% \xc2\xb7 %s", name, a->v[i], ago);
  }
}

/* the pointer at `mouse`: 1 when what it reads changed */
static int hover(TOP_UI *ui, const CTUI_MOUSE_EVENT_DATA *mouse) {
  ui->ptr.on = 1;
  ui->ptr.row = mouse->row;
  ui->ptr.col = mouse->col;
  ui->ptr.px = mouse->px;
  char text[sizeof ui->hover];

  hover_text(ui, text, sizeof text);
  if (!strcmp(text, ui->hover)) {
    return 0;
  }

  snprintf(ui->hover, sizeof ui->hover, "%s", text);
  return 1;
}

/* the seams between the boxes: the resize arrows over their edge cells, a
 * left press takes one, motion moves it, a release lets go. 1 when it took
 * the report. */
static int seam_mouse(TOP_UI *ui, const CTUI_MOUSE_EVENT_DATA *mouse) {
  const CTUI_WIDGET *widget = &ui->boxes_w;
  int row = mouse->row - widget->y;
  int col = mouse->col - widget->x;
  int seam_at = ui->seam.seam;

  if (seam_at < 0) {
    seam_at = ctui_widget_contains(widget, mouse->row, mouse->col)
                  ? ctui_wm_top_seam_at(ui->box, row, col)
                  : -1;
  }

  if (seam_at < 0) {
    return 0;
  }

  int across =
      seam_at == CTUI_WM_TOP_SEAM_GPU || seam_at == CTUI_WM_TOP_SEAM_LEFT;
  int at = across ? col : row;

  ctui_pointer_shape(across ? "ew-resize" : "ns-resize");
  if (ui->seam.seam < 0) {
    if (mouse->action != CTUI_MOUSE_PRESS || mouse->button != 0) {
      return 0;
    }

    ui->seam.seam = seam_at;
    ui->seam.off = ctui_wm_top_seam_line(ui->box, seam_at) - at;
    return 1;
  }

  if (mouse->action == CTUI_MOUSE_RELEASE || mouse->button < 0) {
    ui->seam.seam = -1; /* (a release gone elsewhere: the next plain motion) */
    return 1;
  }

  if (mouse->action == CTUI_MOUSE_MOTION &&
      ctui_wm_top_seam_line(ui->box, seam_at) != at + ui->seam.off) {
    ctui_wm_top_seam_drag(&ui->sizes, ui->box, widget->h, widget->w, seam_at,
                          at + ui->seam.off);
    ctui_wm_top_relayout(ui);
  }

  return 1;
}

int ctui_wm_top_on_mouse(CTUI_WIDGET *self, CTUI_EVENT *event) {
  TOP_UI *ui = self->widget_data;
  const CTUI_MOUSE_EVENT_DATA *mouse = event->event_data;
  int moved = hover(ui, mouse);

  if (ctui_popmenu_is_open(&ui->menu)) {
    if (ctui_popmenu_mouse(&ui->menu, mouse) == CTUI_POPMENU_CHOSEN) {
      menu_chosen(ui, ui->menu.chosen);
    }

    return 1;
  }

  if (ui->dlg.open) {
    dialog_done(ui, ctui_dialog_mouse(&ui->dlg, mouse));
    return 1;
  }

  if (ui->props.open) {
    return ctui_wm_top_props_mouse(ui, mouse) || moved;
  }

  if (ui->big.open) {
    return ctui_wm_top_big_mouse(ui, mouse) || moved;
  }

  if (seam_mouse(ui, mouse)) {
    return 1;
  }

  if (ctui_wm_appshell_hovering(mouse)) {
    if (ctui_wm_top_graphs_at(&ui->graphs, mouse->row, mouse->col, 0)) {
      ctui_pointer_shape("pointer"); /* a click: the graph big */
    }

    return moved | (ctui_table_mouse(&ui->table, &ui->table_w, mouse) ==
                    CTUI_TABLE_HOVER);
  }

  /* a click on a graph: it big, in a window of its own */
  const CTUI_WM_TOP_GRAPH *graph =
      ctui_wm_top_graphs_at(&ui->graphs, mouse->row, mouse->col, 0);
  if (graph && mouse->action == CTUI_MOUSE_PRESS && mouse->button == 0) {
    ctui_wm_top_big_open(ui, graph);
    return 1;
  }

  int held = ctui_scrollbar_held(mouse);
  if (!held && !ctui_widget_contains(&ui->table_w, mouse->row, mouse->col)) {
    return 0;
  }

  int result = ctui_table_mouse(&ui->table, &ui->table_w, mouse);
  if (result == CTUI_TABLE_SORT) {
    return ctui_wm_top_table_sort(ui, ui->table.sort_col);
  }

  if (result != CTUI_TABLE_NONE) {
    ctui_wm_top_plist_select(&ui->pl, &ui->t, ui->table.selected);
  }

  if (result == CTUI_TABLE_MENU) {
    open_menu(ui, mouse->row, mouse->col);
  }

  else if (result == CTUI_TABLE_ACTIVATE) {
    open_props(ui);
  }

  return result != CTUI_TABLE_NONE;
}

void ctui_wm_top_status_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  TOP_UI *ui = self->widget_data;
  const CTUI_STYLE *style = &ui->sh.style;

  ctui_wm_appshell_panel(self, 0, 0, self->w, self->h);
  for (int x = 0; x < self->w; x++) {
    ctui_widget_putc(self, comp, 0, x, ' ', style->fg, style->bg);
  }

  char line[300];
  /* (again each frame: a tick moves the samples under the pointer) */
  hover_text(ui, ui->hover, sizeof ui->hover);

  if (ui->msg[0]) {
    snprintf(line, sizeof line, " %s", ui->msg);
  }

  else if (ui->hover[0]) {
    snprintf(line, sizeof line, " %s", ui->hover);
  }

  else if (ui->big.open) {
    snprintf(line, sizeof line,
             " point at the graph for its values \xc2\xb7 Esc close");
  }

  else if (ui->props.open) {
    snprintf(line, sizeof line,
             " \xe2\x86\x90\xe2\x86\x92 tabs \xc2\xb7 Del End Process \xc2\xb7 "
             "Esc close");
  }

  else if (ui->filtering) {
    snprintf(line, sizeof line,
             " type to filter \xc2\xb7 Enter keep \xc2\xb7 Esc clear \xc2\xb7 "
             "\xe2\x86\x91\xe2\x86\x93 move");
  }

  else {
    snprintf(line, sizeof line,
             " Enter properties \xc2\xb7 Del end \xc2\xb7 m menu \xc2\xb7 t "
             "tree \xc2\xb7 / filter \xc2\xb7 s sort \xc2\xb7 u yours \xc2\xb7 "
             "1-5 boxes \xc2\xb7 ? help \xc2\xb7 q quit");
  }

  ctui_widget_puts_cut(self, comp, 0, 0, line, self->w,
                       ui->msg[0] && ui->msg_err ? style->error_fg : style->fg,
                       style->bg);
  char tick[32];
  snprintf(tick, sizeof tick, "every %.1f s ", ui->every_ms / 1000.0);
  int len = (int)strlen(tick);

  if (self->w > len + (int)strlen(line) + 2) {
    ctui_widget_puts(self, comp, 0, self->w - len, tick, style->dim_fg,
                     style->bg);
  }
}

void ctui_wm_top_dlg_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  ctui_dialog_render(self, comp);
}

void ctui_wm_top_menu_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  ctui_popmenu_render(self, comp);
}
