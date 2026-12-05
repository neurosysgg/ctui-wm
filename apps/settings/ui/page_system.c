/* ctui-settings' pages over the supervisor's services (sound, network,
 * bluetooth, power, mouse) and the system's (default apps, autostart,
 * date & time) (settings_internal.h) */
#define _GNU_SOURCE /* fork, setsid, popen */

#include "settings_internal.h"

#include "look/drawn.h"

#include <ctype.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

/* sound, network, bluetooth, power, mouse: the supervisor's services over
 * the hub */

static const CTUI_TABLE_COLUMN LIVE_COLUMNS[] = {
    {.title = "", .width = 34},
    {.title = "", .width = 18},
    {.title = ""},
};

int ctui_wm_settings_live_of(const PAGE *p) {
  switch (p ? p->def->kind : CTUI_WM_SET_ROWS) {
  case CTUI_WM_SET_SOUND:
    return CTUI_WM_LIVE_SOUND;
  case CTUI_WM_SET_NETWORK:
    return CTUI_WM_LIVE_NETWORK;
  case CTUI_WM_SET_BLUETOOTH:
    return CTUI_WM_LIVE_BLUETOOTH;
  case CTUI_WM_SET_POWER:
    return CTUI_WM_LIVE_POWER;
  case CTUI_WM_SET_MOUSE:
    return CTUI_WM_LIVE_MOUSE;
  default:
    return -1;
  }
}

static const char *live_cell(void *ctx, int row, int col, char *scratch,
                             size_t cap) {
  ctui_wm_live_cell(ctx, row, col, scratch, cap);
  return scratch;
}

static unsigned char live_fg(void *ctx, int row) {
  SETTINGS_UI *ui =
      ((LIVE_PAGE *)((char *)ctx - offsetof(LIVE_PAGE, live)))->ui;
  const CTUI_WM_LIVE *l = ctx;
  return l->rows[row].kind == CTUI_WM_LIVE_HEAD ? ui->sh.style.title_fg : 0;
}

/* over a live page's table just rendered by self: in a look, its rows'
 * controls over the cells whose text they start (the glyphs stay where
 * nothing is drawn) */
void ctui_wm_settings_live_controls(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  const CTUI_TABLE *t = self->widget_data;
  if (!ctui_drawn_on() || !t || t->cell != live_cell) {
    return;
  }
  const CTUI_WM_LIVE *l = t->ctx;
  const CTUI_STYLE *st = ctui_style_of(t->style);
  int line = t->header ? 1 : 0, cols = ctui_table_width(t, self->w, self->h);
  for (int r = t->scroll; r < t->count && line < self->h; r++, line++) {
    unsigned char bg = r == t->selected ? st->sel_bg : st->bg;
    for (int col = 0; col < t->column_count; col++) {
      int cells, value, max, x, w;
      CTUI_WM_LIVE_CTL kind =
          ctui_wm_live_control(l, r, col, &cells, &value, &max);
      ctui_table_column_span(t, cols, col, &x, &w);
      if (kind == CTUI_WM_LIVE_CTL_NONE || cells > w) {
        continue;
      }
      CTUI_LOOK_CONTROL c = {.value = value, .max = max};
      switch (kind) {
      case CTUI_WM_LIVE_CTL_MARK:
        c.kind = CTUI_LOOK_CTL_RADIO;
        c.flags = value ? CTUI_LOOK_CTL_CHECKED : 0;
        break;
      case CTUI_WM_LIVE_CTL_BAR:
        c.kind = CTUI_LOOK_CTL_SLIDER;
        break;
      case CTUI_WM_LIVE_CTL_SIGNAL:
        c.kind = CTUI_LOOK_CTL_SIGNAL;
        break;
      case CTUI_WM_LIVE_CTL_SWITCH:
        c.kind = CTUI_LOOK_CTL_TOGGLE;
        c.flags = value ? CTUI_LOOK_CTL_CHECKED : 0;
        break;
      case CTUI_WM_LIVE_CTL_LOCK:
        c.kind = CTUI_LOOK_CTL_PICTO;
        c.picto = CTUI_LOOK_PICTO_LOCK;
        break;
      default:
        continue;
      }
      /* the word under a switch is shorter than it: blank its cells */
      unsigned int id = ctui_drawn_id(&c, ctui_drawn_look(), cells, 1);
      if (!id) {
        continue;
      }
      for (int i = 0; i < cells; i++) {
        ctui_widget_putc(self, comp, line, x + i, ' ', st->fg, bg);
      }
      ctui_drawn_put(self, comp, line, x, id, cells, 1, bg);
    }
  }
}

/* the cursor off a heading, in dir */
void ctui_wm_settings_live_fix(SETTINGS_UI *ui, int k, int dir) {
  CTUI_TABLE *t = &ui->lv[k].table;
  int at = ctui_wm_live_next(&ui->lv[k].live, t->selected, dir);
  if (at < 0) {
    at = ctui_wm_live_next(&ui->lv[k].live, t->selected, -dir);
  }
  if (at >= 0 && at != t->selected) {
    ctui_table_select(t, at);
  }
}

static int live_message(CTUI_WM_HUBCONN *conn, const CTUI_JSON *msg) {
  SETTINGS_UI *ui = conn->userdata;
  int k = 0;
  while (k < LIVE_N - 1 && conn != &ui->lv[k].conn) {
    k++;
  }
  if (!msg) {
    ctui_wm_live_clear(&ui->lv[k].live);
    ui->lv[k].live.got = 0;
    ui->lv[k].table.count = 0;
    return 1;
  }
  if (!ctui_wm_live_take(&ui->lv[k].live, msg)) {
    return 0;
  }
  ui->lv[k].table.count = ui->lv[k].live.count;
  ctui_table_select(&ui->lv[k].table, ui->lv[k].table.selected);
  ctui_wm_settings_live_fix(ui, k, 1);
  return 1;
}

/* the page's hub connection, from its first showing on */
void ctui_wm_settings_live_start(SETTINGS_UI *ui, int k) {
  if (ui->lv[k].started) {
    return;
  }
  ui->lv[k].started = 1;
  ui->lv[k].live.page = (CTUI_WM_LIVE_PAGE)k;
  ui->lv[k].owner = ctui_widget_make(0, 0, 0, 0, NULL, NULL, NULL);
  ui->lv[k].ui = ui;
  ui->lv[k].conn = (CTUI_WM_HUBCONN){.role = ctui_wm_live_role(k),
                                     .userdata = ui,
                                     .widget = &ui->lv[k].owner,
                                     .on_message = live_message};
  ui->lv[k].table = (CTUI_TABLE){.columns = LIVE_COLUMNS,
                                 .column_count = 3,
                                 .sort_col = -1,
                                 .cell = live_cell,
                                 .row_fg = live_fg,
                                 .ctx = &ui->lv[k].live,
                                 .style = &ui->sh.style};
  ctui_wm_hubconn_start(&ui->lv[k].conn);
}

void ctui_wm_settings_live_send(SETTINGS_UI *ui, int k, const char *verb) {
  char line[CTUI_WM_HUBCONN_CMD_MAX], what[160];
  if (ctui_wm_live_command(&ui->lv[k].live, ui->lv[k].table.selected, verb,
                           line, sizeof line, what, sizeof what) != 0) {
    return;
  }
  if (ctui_wm_hubconn_send(&ui->lv[k].conn, line) != 0) {
    ctui_wm_settings_status(ui, 1, "ctui-wm isn't answering.");
  } else if (what[0]) {
    ctui_wm_settings_status(ui, 0, "%s", what);
  }
}

static void live_confirm_done(SETTINGS_UI *ui, int pick) {
  if (pick == 0) {
    int k = ui->sys.lv_forget >> 16;
    ctui_table_select(&ui->lv[k].table, ui->sys.lv_forget & 0xffff);
    ctui_wm_settings_live_send(ui, k,
                               k == CTUI_WM_LIVE_NETWORK ? "forget" : "remove");
  }
}

int ctui_wm_settings_in_path(const char *name) {
  const char *path = getenv("PATH");
  char buf[4096];
  while (path && *path) {
    size_t n = strcspn(path, ":");
    snprintf(buf, sizeof buf, "%.*s/%s", (int)n, path, name);
    if (n && access(buf, X_OK) == 0) {
      return 1;
    }
    path += n + (path[n] == ':');
  }
  return 0;
}

/* a GUI program, on its own (not our child once it runs) */
int ctui_wm_settings_spawn_detached(const char *prog) {
  CTUI_WM_SPAWN s = {.argv = (const char *[]){prog, NULL},
                     .flags = CTUI_WM_SPAWN_DETACH};
  CTUI_WM_PROC p;
  return ctui_wm_spawn(&s, &p);
}

/* the page's full tool: a terminal one here, else a GUI one */
static void live_tool(SETTINGS_UI *ui, int k) {
  static const char *const tui[LIVE_N][3] = {{"wiremix", NULL},
                                             {"nmtui", NULL},
                                             {"bluetui", "bluetoothctl", NULL},
                                             {NULL},
                                             {NULL}};
  static const char *const gui[LIVE_N][3] = {
      {"pwvucontrol", "pavucontrol", NULL},
      {"nm-connection-editor", NULL},
      {"blueman-manager", NULL},
      {NULL},
      {"solaar", NULL}};
  if (!tui[k][0] && !gui[k][0]) {
    ctui_wm_settings_status(ui, 0, "Nothing more to open for this page.");
    return;
  }
  for (int i = 0; tui[k][i]; i++) {
    if (ctui_wm_settings_in_path(tui[k][i])) {
      char *argv[] = {(char *)tui[k][i], NULL};
      ctui_wm_appshell_run_here(NULL, argv);
      ctui_wm_settings_status(ui, 0, "Back from %s.", tui[k][i]);
      return;
    }
  }
  for (int i = 0; gui[k][i]; i++) {
    if (ctui_wm_settings_in_path(gui[k][i]) &&
        ctui_wm_settings_spawn_detached(gui[k][i]) == 0) {
      ctui_wm_settings_status(ui, 0, "%s opened.", gui[k][i]);
      return;
    }
  }
  ctui_wm_settings_status(
      ui, 1, "None of %s%s%s is installed.", tui[k][0] ? tui[k][0] : "",
      tui[k][0] && gui[k][0] ? ", " : "", gui[k][0] ? gui[k][0] : "");
}

/* --- the mouse page's editor: a button's mapping, a DPI level --- */

static const char *const MB_NAMES[] = {"default", "left", "right",
                                       "middle",  "back", "forward"};
enum { MB_KEY_OPT = 6 };

static void mb_send(SETTINGS_UI *ui, int rc, const char *line,
                    const char *what) {
  if (rc != 0) {
    return;
  }
  if (ctui_wm_hubconn_send(&ui->lv[CTUI_WM_LIVE_MOUSE].conn, line) != 0) {
    ctui_wm_settings_status(ui, 1, "ctui-wm isn't answering.");
  } else {
    ctui_wm_settings_status(ui, 0, "%s", what);
    ui->box.open = 0;
  }
}

static void mb_hints(SETTINGS_UI *ui) {
  CTUI_FORM_ROW *w = ui->sys.mb.rows;
  if (ui->sys.mb.level) {
    w[MB_KEY].hint = ui->sys.mb.problem[0] ? ui->sys.mb.problem : "100-25600";
    return;
  }
  w[MB_DOES].hint = w[MB_DOES].value == 0 ? ui->sys.mb.factory : NULL;
  w[MB_KEY].hint = ui->sys.mb.problem[0] ? ui->sys.mb.problem
                   : w[MB_DOES].value == MB_KEY_OPT
                       ? "ctrl/shift/alt/super (alone: held), + a-z, 0-9, "
                         "f1-f12, enter, tab, space, esc, arrows, ..."
                       : "only with \"a key\"";
}

static void mb_save(SETTINGS_UI *ui) {
  CTUI_WM_LIVE *l = &ui->lv[CTUI_WM_LIVE_MOUSE].live;
  char line[CTUI_WM_HUBCONN_CMD_MAX], what[160];
  ui->sys.mb.problem[0] = '\0';
  if (ui->sys.mb.level) {
    char *end = NULL;
    long dpi = strtol(ui->sys.mb.text, &end, 10);
    if (!ui->sys.mb.text[0] || *end || dpi < 100 || dpi > 25600) {
      snprintf(ui->sys.mb.problem, sizeof ui->sys.mb.problem,
               "✗ a number, 100-25600");
      ctui_form_focus(&ui->box.form, MB_KEY);
      return;
    }
    mb_send(ui,
            ctui_wm_live_mouse_level(l, ui->sys.mb.row, (int)dpi, line,
                                     sizeof line, what, sizeof what),
            line, what);
    return;
  }
  int v = ui->sys.mb.rows[MB_DOES].value;
  char want[80];
  if (v == MB_KEY_OPT) {
    const char *t = ui->sys.mb.text + strspn(ui->sys.mb.text, " ");
    if (!*t) {
      snprintf(ui->sys.mb.problem, sizeof ui->sys.mb.problem,
               "✗ which key: ctrl+c, super+d, f5, ...");
      ctui_form_focus(&ui->box.form, MB_KEY);
      return;
    }
    snprintf(want, sizeof want, "key:%s", t);
    for (char *c = want; *c; c++) {
      *c = *c == ' ' ? '+' : (char)tolower((unsigned char)*c);
    }
  } else {
    snprintf(want, sizeof want, "%s", MB_NAMES[v]);
  }
  mb_send(ui,
          ctui_wm_live_mouse_button(l, ui->sys.mb.row, want, line, sizeof line,
                                    what, sizeof what),
          line, what);
}

/* the editor for live row sel of the mouse page: 1 if it opened */
static int mb_open(SETTINGS_UI *ui, int sel) {
  CTUI_WM_LIVE *l = &ui->lv[CTUI_WM_LIVE_MOUSE].live;
  if (sel < 0 || sel >= l->count) {
    return 0;
  }
  const CTUI_WM_LIVE_ROW *r = &l->rows[sel];
  if (r->kind != CTUI_WM_LIVE_MOUSE_BUTTON &&
      r->kind != CTUI_WM_LIVE_MOUSE_LEVEL) {
    return 0;
  }
  ui->sys.mb.row = sel;
  ui->sys.mb.level = r->kind == CTUI_WM_LIVE_MOUSE_LEVEL;
  ui->sys.mb.problem[0] = '\0';
  ui->sys.mb.entry = (CTUI_ENTRY){.buf = ui->sys.mb.text,
                                  .cap = sizeof ui->sys.mb.text,
                                  .style = &ui->sh.style};
  CTUI_FORM_ROW *w = ui->sys.mb.rows;
  char title[96];
  w[MB_GAP] = (CTUI_FORM_ROW){.kind = CTUI_FORM_HEADING, .label = ""};
  w[MB_SAVE] = (CTUI_FORM_ROW){.kind = CTUI_FORM_BUTTON, .label = "Save"};
  w[MB_CANCEL] = (CTUI_FORM_ROW){.kind = CTUI_FORM_BUTTON, .label = "Cancel"};
  if (ui->sys.mb.level) {
    char dpi[32];
    ctui_wm_live_cell(l, sel, 1, dpi, sizeof dpi);
    ui->sys.mb.entry.placeholder = "1600";
    ctui_entry_set(&ui->sys.mb.entry, dpi); /* "N dpi": the number kept */
    ui->sys.mb.text[strcspn(ui->sys.mb.text, " ")] = '\0';
    ui->sys.mb.entry.cursor = strlen(ui->sys.mb.text);
    w[MB_DOES] = (CTUI_FORM_ROW){.kind = CTUI_FORM_HEADING,
                                 .label = "Written into the mouse with "
                                          "the buttons"};
    w[MB_KEY] = (CTUI_FORM_ROW){
        .kind = CTUI_FORM_ENTRY, .label = "DPI", .entry = &ui->sys.mb.entry};
    snprintf(title, sizeof title, " DPI level %d ", r->index + 1);
    ctui_wm_settings_box_open(ui, title, w, MB_ROWS, MB_SAVE, mb_save,
                              mb_hints);
    ctui_form_focus(&ui->box.form, MB_KEY);
    return 1;
  }
  char now[64], factory[64], want[64];
  ctui_wm_live_mouse_binding(l, sel, now, factory, want, sizeof now);
  snprintf(ui->sys.mb.factory, sizeof ui->sys.mb.factory, "its own: %s",
           factory);
  ui->sys.mb.opts[0] = "as from the factory";
  for (int i = 1; i < MB_KEY_OPT; i++) {
    ui->sys.mb.opts[i] = MB_NAMES[i];
  }
  ui->sys.mb.opts[MB_KEY_OPT] = "a key";
  int value = 0;
  for (int i = 1; i < MB_KEY_OPT; i++) {
    if (strcmp(want, MB_NAMES[i]) == 0) {
      value = i;
    }
  }
  ui->sys.mb.entry.placeholder = "ctrl+c";
  if (strncmp(want, "key:", 4) == 0) {
    value = MB_KEY_OPT;
    ctui_entry_set(&ui->sys.mb.entry, want + 4);
  } else {
    ctui_entry_set(&ui->sys.mb.entry, "");
  }
  w[MB_DOES] = (CTUI_FORM_ROW){.kind = CTUI_FORM_CHOICE,
                               .label = "Does",
                               .options = ui->sys.mb.opts,
                               .option_count = MB_KEY_OPT + 1,
                               .value = value};
  w[MB_KEY] = (CTUI_FORM_ROW){
      .kind = CTUI_FORM_ENTRY, .label = "Key", .entry = &ui->sys.mb.entry};
  snprintf(title, sizeof title, " Button %d: %s ", r->index + 1, factory);
  ctui_wm_settings_box_open(ui, title, w, MB_ROWS, MB_SAVE, mb_save, mb_hints);
  return 1;
}

int ctui_wm_settings_live_key(SETTINGS_UI *ui, int k,
                              const CTUI_KEYPRESS_EVENT_DATA *kp) {
  int ch = kp->type == CTUI_KEY_CHAR ? (int)kp->ch : 0;
  CTUI_WM_LIVE *l = &ui->lv[k].live;
  int sel = ui->lv[k].table.selected;
  const CTUI_WM_LIVE_ROW *r = sel >= 0 && sel < l->count ? &l->rows[sel] : NULL;
  if (ch == 'o') {
    live_tool(ui, k);
  } else if (k == CTUI_WM_LIVE_MOUSE &&
             (kp->type == CTUI_KEY_ENTER || ch == ' ') && mb_open(ui, sel)) {
    return 1;
  } else if (kp->type == CTUI_KEY_ENTER || ch == ' ') {
    ctui_wm_settings_live_send(ui, k, "enter");
  } else if ((k == CTUI_WM_LIVE_SOUND || k == CTUI_WM_LIVE_POWER ||
              k == CTUI_WM_LIVE_MOUSE) &&
             (kp->type == CTUI_KEY_LEFT || kp->type == CTUI_KEY_RIGHT ||
              ch == '-' || ch == '+')) {
    ctui_wm_settings_live_send(
        ui, k, kp->type == CTUI_KEY_RIGHT || ch == '+' ? "up" : "down");
  } else if (k == CTUI_WM_LIVE_SOUND && ch == 'm') {
    ctui_wm_settings_live_send(ui, k, "mute");
  } else if (k == CTUI_WM_LIVE_NETWORK && ch == 'w') {
    ctui_wm_settings_live_send(ui, k, "wifi");
  } else if ((k == CTUI_WM_LIVE_NETWORK || k == CTUI_WM_LIVE_BLUETOOTH) &&
             ch == 's') {
    ctui_wm_settings_live_send(ui, k, "scan");
  } else if (k == CTUI_WM_LIVE_BLUETOOTH && ch == 'p') {
    ctui_wm_settings_live_send(ui, k, "power");
  } else if (r && ((k == CTUI_WM_LIVE_NETWORK && ch == 'f') ||
                   (k == CTUI_WM_LIVE_BLUETOOTH && ch == 'r'))) {
    char line[CTUI_WM_HUBCONN_CMD_MAX];
    if (ctui_wm_live_command(l, sel,
                             k == CTUI_WM_LIVE_NETWORK ? "forget" : "remove",
                             line, sizeof line, NULL, 0) != 0) {
      ctui_wm_settings_status(ui, 0, "%s",
                              k == CTUI_WM_LIVE_NETWORK
                                  ? "Only a saved network can be forgotten."
                                  : "Only a paired device can be removed.");
      return 1;
    }
    char name[128];
    ctui_wm_live_cell(l, sel, 0, name, sizeof name);
    ui->sys.lv_forget = k << 16 | sel;
    snprintf(ui->dlg_text, sizeof ui->dlg_text, "%s",
             k == CTUI_WM_LIVE_NETWORK
                 ? "Its saved settings go, the password too."
                 : "It's unpaired: to use it again, pair it again.");
    char title[160];
    snprintf(title, sizeof title, "%s %s?",
             k == CTUI_WM_LIVE_NETWORK ? "Forget" : "Remove",
             name + strspn(name, " "));
    ctui_wm_settings_dialog_open(
        ui, title, live_confirm_done, 1,
        k == CTUI_WM_LIVE_NETWORK ? "Forget" : "Remove", "Keep it", DLG_END);
  } else {
    int old = ui->lv[k].table.selected;
    int what = ctui_table_key(&ui->lv[k].table, kp);
    ctui_wm_settings_live_fix(ui, k, ui->lv[k].table.selected >= old ? 1 : -1);
    return what != CTUI_TABLE_NONE;
  }
  return 1;
}

/* default apps, autostart, date & time */

static const CTUI_TABLE_COLUMN DEF_COLUMNS[] = {
    {.title = "For", .width = 18},
    {.title = "Opens with", .width = 30},
    {.title = ""},
};

static const CTUI_TABLE_COLUMN AUTO_COLUMNS[] = {
    {.title = "Starts", .width = 34},
    {.title = "", .width = 6},
    {.title = ""},
};

static const CTUI_TABLE_COLUMN TIME_COLUMNS[] = {
    {.title = "", .width = 22},
    {.title = ""},
};

static void apps_read(SETTINGS_UI *ui) {
  if (!ui->sys.apps_read) {
    ctui_wm_apps_scan(&ui->sys.apps, NULL);
    ui->sys.apps_read = 1;
  }
}

static const char *def_cell(void *ctx, int row, int col, char *scratch,
                            size_t cap) {
  SETTINGS_UI *ui = ctx;
  const CTUI_WM_DEFAULT_KIND *k = &ctui_wm_default_kinds[row];
  if (col == 0) {
    return k->label;
  }
  const CTUI_WM_APP *a = ctui_wm_mime_default(&ui->sys.apps, k->types[0]);
  if (col == 1) {
    return a ? a->name : "nothing yet";
  }
  snprintf(scratch, cap, "%s", a ? a->id : "");
  return scratch;
}

static void def_chosen(SETTINGS_UI *ui, const char *id) {
  const CTUI_WM_DEFAULT_KIND *k = &ctui_wm_default_kinds[ui->sys.def_kind];
  char path[PATH_MAX];
  ctui_wm_defaults_path(path, sizeof path);
  char *text = ctui_wm_ini_load(path);
  char *out = text ? ctui_wm_defaults_write(text, k, id) : NULL;
  if (!out || ctui_wm_ini_save(path, out) != 0) {
    ctui_wm_settings_status(ui, 1, "Couldn't write %s.", path);
  } else {
    const CTUI_WM_APP *now = ctui_wm_mime_default(&ui->sys.apps, k->types[0]);
    if (now && strcmp(now->id, id) == 0) {
      ctui_wm_settings_status(ui, 0, "%s: %s.", k->label, now->name);
    } else {
      ctui_wm_settings_status(
          ui, 1,
          "Written, but a desktop's own list (e.g. river-mimeapps.list) "
          "still says otherwise.");
    }
  }
  free(text);
  free(out);
}

static void def_pick(SETTINGS_UI *ui, int row) {
  const CTUI_WM_DEFAULT_KIND *k = &ctui_wm_default_kinds[row];
  const CTUI_WM_APP *c[128] = {0};
  int n = ctui_wm_defaults_candidates(&ui->sys.apps, k, c, 128);
  if (n == 0) {
    ctui_wm_settings_status(ui, 1, "No installed app says it opens %s.",
                            k->types[0]);
    return;
  }
  for (int i = 0; i < n; i++) {
    ui->sys.pick_items[i] =
        (CTUI_WM_XKB_ITEM){.name = c[i]->id, .desc = c[i]->name};
  }
  ui->sys.def_kind = row;
  ui->pick.items = ui->sys.pick_items;
  ui->pick.n = n;
  ui->pick.check = CTUI_WM_CHECK_NONE;
  ui->pick.chosen = def_chosen;
  snprintf(ui->pick.title, sizeof ui->pick.title, " %s ", k->label);
  ctui_wm_settings_pick_show(ui, c[0]->id);
}

static void auto_read(SETTINGS_UI *ui) {
  free(ui->sys.autos);
  ui->sys.autos = ctui_wm_autostart_list(&ui->sys.auto_count);
  ui->sys.auto_table.count = ui->sys.auto_count;
  ctui_table_select(&ui->sys.auto_table, ui->sys.auto_table.selected);
}

static const char *auto_cell(void *ctx, int row, int col, char *scratch,
                             size_t cap) {
  SETTINGS_UI *ui = ctx;
  const CTUI_WM_AUTOSTART *a = &ui->sys.autos[row];
  if (col == 0) {
    return a->name;
  }
  if (col == 1) {
    return a->enabled ? "on" : "off";
  }
  snprintf(scratch, cap, "%s%s%s", a->here ? "" : "not in this desktop · ",
           a->file,
           a->user && a->system ? " (yours over the system's)"
           : a->user            ? " (yours)"
                                : "");
  return scratch;
}

static unsigned char auto_fg(void *ctx, int row) {
  SETTINGS_UI *ui = ctx;
  return !ui->sys.autos[row].enabled || !ui->sys.autos[row].here
             ? ui->sh.style.dim_fg
             : 0;
}

/* timedatectl's view */
static void time_read(SETTINGS_UI *ui) {
  FILE *f = popen("timedatectl show 2>/dev/null", "r");
  char buf[2048];
  size_t len = f ? fread(buf, 1, sizeof buf - 1, f) : 0;
  buf[len] = '\0';
  if (f) {
    pclose(f);
  }
  ui->time_ok = ctui_wm_time_parse(buf, &ui->sys.time) == 0;
  ui->sys.time_table.count = ui->time_ok ? 4 : 0;
}

static const char *time_cell(void *ctx, int row, int col, char *scratch,
                             size_t cap) {
  SETTINGS_UI *ui = ctx;
  static const char *const labels[] = {"Time zone", "Network time", "In sync",
                                       "Now"};
  if (col == 0) {
    return labels[row];
  }
  switch (row) {
  case 0:
    return ui->sys.time.zone;
  case 1:
    return !ui->sys.time.can_ntp ? "no NTP service"
           : ui->sys.time.ntp    ? "on"
                                 : "off";
  case 2:
    return ui->sys.time.synced ? "yes" : "not (yet)";
  default: {
    time_t t = time(NULL);
    struct tm tm;
    localtime_r(&t, &tm);
    strftime(scratch, cap, "%A %d %B %Y, %H:%M (%Z)", &tm);
    return scratch;
  }
  }
}

static void time_run(SETTINGS_UI *ui, const char *verb, const char *arg) {
  char *argv[] = {"timedatectl", (char *)verb, (char *)arg, NULL};
  int rc = ctui_wm_appshell_run_here(NULL, argv);
  time_read(ui);
  ctui_wm_settings_status(ui, rc != 0,
                          rc == 0 ? "Done."
                                  : "timedatectl said no (see above, "
                                    "or no permission).");
}

static void time_zone_chosen(SETTINGS_UI *ui, const char *zone) {
  time_run(ui, "set-timezone", zone);
}

static void time_zone_pick(SETTINGS_UI *ui) {
  free(ui->sys.zone_names_all);
  ui->sys.zone_names_all = NULL;
  FILE *f = popen("timedatectl list-timezones 2>/dev/null", "r");
  CTUI_BUF b = {0};
  char chunk[4096];
  size_t got;
  while (f && (got = fread(chunk, 1, sizeof chunk, f)) > 0) {
    ctui_buf_add(&b, chunk, got);
  }
  if (f) {
    pclose(f);
  }
  ui->sys.zone_names_all = b.s;
  int n = 0;
  for (char *p = ui->sys.zone_names_all; p && *p;) {
    char *e = strchr(p, '\n');
    if (e) {
      *e = '\0';
    }
    if (n == ui->sys.tz_cap) {
      int cap = ui->sys.tz_cap ? ui->sys.tz_cap * 2 : 512;
      CTUI_WM_XKB_ITEM *g =
          realloc(ui->sys.tz_items, (size_t)cap * sizeof *ui->sys.tz_items);
      if (!g) {
        break;
      }
      ui->sys.tz_items = g;
      ui->sys.tz_cap = cap;
    }
    ui->sys.tz_items[n++] = (CTUI_WM_XKB_ITEM){.name = p, .desc = ""};
    p = e ? e + 1 : p + strlen(p);
  }
  if (!n) {
    ctui_wm_settings_status(ui, 1, "timedatectl lists no time zones.");
    return;
  }
  ui->pick.items = ui->sys.tz_items;
  ui->pick.n = n;
  ui->pick.check = CTUI_WM_CHECK_NONE;
  ui->pick.chosen = time_zone_chosen;
  snprintf(ui->pick.title, sizeof ui->pick.title, " Time zones ");
  ctui_wm_settings_pick_show(ui, ui->sys.time.zone);
}

int ctui_wm_settings_system_key(SETTINGS_UI *ui, CTUI_WM_SET_PAGE_KIND kind,
                                const CTUI_KEYPRESS_EVENT_DATA *kp) {
  int ch = kp->type == CTUI_KEY_CHAR ? (int)kp->ch : 0;
  int enter = kp->type == CTUI_KEY_ENTER || ch == ' ';
  if (kind == CTUI_WM_SET_DEFAULTS) {
    if (enter) {
      def_pick(ui, ui->sys.def_table.selected);
      return 1;
    }
    return ctui_table_key(&ui->sys.def_table, kp) != CTUI_TABLE_NONE;
  }
  if (kind == CTUI_WM_SET_AUTOSTART) {
    if (enter && ui->sys.auto_count) {
      const CTUI_WM_AUTOSTART *a = &ui->sys.autos[ui->sys.auto_table.selected];
      if (ctui_wm_autostart_set(a, !a->enabled) != 0) {
        ctui_wm_settings_status(ui, 1, "Couldn't write the autostart entry.");
      } else {
        ctui_wm_settings_status(ui, 0, "%s: %s from the next login.", a->name,
                                a->enabled ? "off" : "on");
      }
      auto_read(ui);
      return 1;
    }
    return ctui_table_key(&ui->sys.auto_table, kp) != CTUI_TABLE_NONE;
  }
  if (!ui->time_ok) {
    return 0;
  }
  if (enter && ui->sys.time_table.selected == 0) {
    time_zone_pick(ui);
    return 1;
  }
  if (enter && ui->sys.time_table.selected == 1 && ui->sys.time.can_ntp) {
    time_run(ui, "set-ntp", ui->sys.time.ntp ? "false" : "true");
    return 1;
  }
  if (ch == 'g') {
    time_read(ui);
    return 1;
  }
  return ctui_table_key(&ui->sys.time_table, kp) != CTUI_TABLE_NONE;
}

CTUI_TABLE *ctui_wm_settings_system_table(SETTINGS_UI *ui,
                                          CTUI_WM_SET_PAGE_KIND kind) {
  return kind == CTUI_WM_SET_DEFAULTS    ? &ui->sys.def_table
         : kind == CTUI_WM_SET_AUTOSTART ? &ui->sys.auto_table
         : kind == CTUI_WM_SET_TIME      ? &ui->sys.time_table
                                         : NULL;
}

/* the page's data, read when it's first shown and when entered */
void ctui_wm_settings_system_read(SETTINGS_UI *ui, CTUI_WM_SET_PAGE_KIND kind) {
  if (kind == CTUI_WM_SET_DEFAULTS) {
    apps_read(ui);
  } else if (kind == CTUI_WM_SET_AUTOSTART) {
    auto_read(ui);
  } else if (kind == CTUI_WM_SET_TIME) {
    time_read(ui);
  }
}

void ctui_wm_settings_system_init(SETTINGS_UI *ui) {
  ui->sys.def_table = (CTUI_TABLE){.columns = DEF_COLUMNS,
                                   .ctx = ui,
                                   .column_count = 3,
                                   .header = 1,
                                   .sort_col = -1,
                                   .cell = def_cell,
                                   .count = ctui_wm_default_kind_count,
                                   .style = &ui->sh.style};
  ui->sys.auto_table = (CTUI_TABLE){.columns = AUTO_COLUMNS,
                                    .ctx = ui,
                                    .column_count = 3,
                                    .header = 1,
                                    .sort_col = -1,
                                    .cell = auto_cell,
                                    .row_fg = auto_fg,
                                    .style = &ui->sh.style};
  ui->sys.time_table = (CTUI_TABLE){.columns = TIME_COLUMNS,
                                    .ctx = ui,
                                    .column_count = 2,
                                    .sort_col = -1,
                                    .cell = time_cell,
                                    .style = &ui->sh.style};
}

void ctui_wm_settings_system_free(SETTINGS_UI *ui) {
  for (int k = 0; k < LIVE_N; k++) {
    ctui_wm_live_clear(&ui->lv[k].live);
  }
  free(ui->sys.autos);
  free(ui->sys.zone_names_all);
  free(ui->sys.tz_items);
  ctui_wm_apps_free(&ui->sys.apps);
}
