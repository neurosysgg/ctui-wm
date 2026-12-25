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

int ctui_wm_settings_live_of(const PAGE *page) {
  switch (page ? page->def->kind : CTUI_WM_SET_ROWS) {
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
  const CTUI_WM_LIVE *live = ctx;
  return live->rows[row].kind == CTUI_WM_LIVE_HEAD ? ui->sh.style.title_fg : 0;
}

/* over a live page's table just rendered by self: in a look, its rows'
 * controls over the cells whose text they start (the glyphs stay where
 * nothing is drawn) */
void ctui_wm_settings_live_controls(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  const CTUI_TABLE *table = self->widget_data;
  if (!ctui_drawn_on() || !table || table->cell != live_cell) {
    return;
  }

  const CTUI_WM_LIVE *live = table->ctx;
  const CTUI_STYLE *style = ctui_style_of(table->style);
  int line = table->header ? 1 : 0;
  int cols = ctui_table_width(table, self->w, self->h);

  for (int r = table->scroll; r < table->count && line < self->h; r++, line++) {
    unsigned char bg = r == table->selected ? style->sel_bg : style->bg;
    for (int col = 0; col < table->column_count; col++) {
      int cells;
      int value;
      int max;
      int x;
      int w;
      CTUI_WM_LIVE_CTL kind =
          ctui_wm_live_control(live, r, col, &cells, &value, &max);

      ctui_table_column_span(table, cols, col, &x, &w);
      if (kind == CTUI_WM_LIVE_CTL_NONE || cells > w) {
        continue;
      }

      CTUI_LOOK_CONTROL control = {.value = value, .max = max};
      switch (kind) {
      case CTUI_WM_LIVE_CTL_MARK:
        control.kind = CTUI_LOOK_CTL_RADIO;
        control.flags = value ? CTUI_LOOK_CTL_CHECKED : 0;
        break;
      case CTUI_WM_LIVE_CTL_BAR:
        control.kind = CTUI_LOOK_CTL_SLIDER;
        break;
      case CTUI_WM_LIVE_CTL_SIGNAL:
        control.kind = CTUI_LOOK_CTL_SIGNAL;
        break;
      case CTUI_WM_LIVE_CTL_SWITCH:
        control.kind = CTUI_LOOK_CTL_TOGGLE;
        control.flags = value ? CTUI_LOOK_CTL_CHECKED : 0;
        break;
      case CTUI_WM_LIVE_CTL_LOCK:
        control.kind = CTUI_LOOK_CTL_PICTO;
        control.picto = CTUI_LOOK_PICTO_LOCK;
        break;
      default:
        continue;
      }

      /* the word under a switch is shorter than it: blank its cells */
      unsigned int id = ctui_drawn_id(&control, ctui_drawn_look(), cells, 1);
      if (!id) {
        continue;
      }

      for (int i = 0; i < cells; i++) {
        ctui_widget_putc(self, comp, line, x + i, ' ', style->fg, bg);
      }

      ctui_drawn_put(self, comp, line, x, id, cells, 1, bg);
    }
  }
}

/* the cursor off a heading, in dir */
void ctui_wm_settings_live_fix(SETTINGS_UI *ui, int slot, int dir) {
  CTUI_TABLE *table = &ui->lv[slot].table;
  int at = ctui_wm_live_next(&ui->lv[slot].live, table->selected, dir);

  if (at < 0) {
    at = ctui_wm_live_next(&ui->lv[slot].live, table->selected, -dir);
  }

  if (at >= 0 && at != table->selected) {
    ctui_table_select(table, at);
  }
}

static int live_message(CTUI_WM_HUBCONN *conn, const CTUI_JSON *msg) {
  SETTINGS_UI *ui = conn->userdata;
  int slot = 0;

  while (slot < LIVE_N - 1 && conn != &ui->lv[slot].conn) {
    slot++;
  }

  if (!msg) {
    ctui_wm_live_clear(&ui->lv[slot].live);
    ui->lv[slot].live.got = 0;
    ui->lv[slot].table.count = 0;

    return 1;
  }

  if (!ctui_wm_live_take(&ui->lv[slot].live, msg)) {
    return 0;
  }

  ui->lv[slot].table.count = ui->lv[slot].live.count;
  ctui_table_select(&ui->lv[slot].table, ui->lv[slot].table.selected);
  ctui_wm_settings_live_fix(ui, slot, 1);

  return 1;
}

/* the page's hub connection, from its first showing on */
void ctui_wm_settings_live_start(SETTINGS_UI *ui, int slot) {
  if (ui->lv[slot].started) {
    return;
  }

  ui->lv[slot].started = 1;
  ui->lv[slot].live.page = (CTUI_WM_LIVE_PAGE)slot;
  ui->lv[slot].owner = ctui_widget_make(0, 0, 0, 0, NULL, NULL, NULL);
  ui->lv[slot].ui = ui;
  ui->lv[slot].conn = (CTUI_WM_HUBCONN){.role = ctui_wm_live_role(slot),
                                        .userdata = ui,
                                        .widget = &ui->lv[slot].owner,
                                        .on_message = live_message};
  ui->lv[slot].table = (CTUI_TABLE){.columns = LIVE_COLUMNS,
                                    .column_count = 3,
                                    .sort_col = -1,
                                    .cell = live_cell,
                                    .row_fg = live_fg,
                                    .ctx = &ui->lv[slot].live,
                                    .style = &ui->sh.style};
  ctui_wm_hubconn_start(&ui->lv[slot].conn);
}

void ctui_wm_settings_live_send(SETTINGS_UI *ui, int slot, const char *verb) {
  char line[CTUI_WM_HUBCONN_CMD_MAX];
  char what[160];

  if (ctui_wm_live_command(&ui->lv[slot].live, ui->lv[slot].table.selected,
                           verb, line, sizeof line, what, sizeof what) != 0) {
    return;
  }

  if (ctui_wm_hubconn_send(&ui->lv[slot].conn, line) != 0) {
    ctui_wm_settings_status(ui, 1, "ctui-wm isn't answering.");
  }

  else if (what[0]) {
    ctui_wm_settings_status(ui, 0, "%s", what);
  }
}

static void live_confirm_done(SETTINGS_UI *ui, int pick) {
  if (pick == 0) {
    int slot = ui->sys.lv_forget >> 16;
    ctui_table_select(&ui->lv[slot].table, ui->sys.lv_forget & 0xffff);
    ctui_wm_settings_live_send(
        ui, slot, slot == CTUI_WM_LIVE_NETWORK ? "forget" : "remove");
  }
}

int ctui_wm_settings_in_path(const char *name) {
  const char *path = getenv("PATH");
  char buf[4096];

  while (path && *path) {
    size_t len = strcspn(path, ":");
    snprintf(buf, sizeof buf, "%.*s/%s", (int)len, path, name);

    if (len && access(buf, X_OK) == 0) {
      return 1;
    }

    path += len + (path[len] == ':');
  }

  return 0;
}

/* a GUI program, on its own (not our child once it runs) */
int ctui_wm_settings_spawn_detached(const char *prog) {
  CTUI_WM_SPAWN spawn = {.argv = (const char *[]){prog, NULL},
                         .flags = CTUI_WM_SPAWN_DETACH};
  CTUI_WM_PROC proc;
  return ctui_wm_spawn(&spawn, &proc);
}

/* the page's full tool: a terminal one here, else a GUI one */
static void live_tool(SETTINGS_UI *ui, int slot) {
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

  if (!tui[slot][0] && !gui[slot][0]) {
    ctui_wm_settings_status(ui, 0, "Nothing more to open for this page.");
    return;
  }

  for (int i = 0; tui[slot][i]; i++) {
    if (ctui_wm_settings_in_path(tui[slot][i])) {
      char *argv[] = {(char *)tui[slot][i], NULL};
      ctui_wm_appshell_run_here(NULL, argv);
      ctui_wm_settings_status(ui, 0, "Back from %s.", tui[slot][i]);

      return;
    }
  }

  for (int i = 0; gui[slot][i]; i++) {
    if (ctui_wm_settings_in_path(gui[slot][i]) &&
        ctui_wm_settings_spawn_detached(gui[slot][i]) == 0) {
      ctui_wm_settings_status(ui, 0, "%s opened.", gui[slot][i]);
      return;
    }
  }

  ctui_wm_settings_status(ui, 1, "None of %s%s%s is installed.",
                          tui[slot][0] ? tui[slot][0] : "",
                          tui[slot][0] && gui[slot][0] ? ", " : "",
                          gui[slot][0] ? gui[slot][0] : "");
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
  }

  else {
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
  CTUI_WM_LIVE *live = &ui->lv[CTUI_WM_LIVE_MOUSE].live;
  char line[CTUI_WM_HUBCONN_CMD_MAX];
  char what[160];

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
            ctui_wm_live_mouse_level(live, ui->sys.mb.row, (int)dpi, line,
                                     sizeof line, what, sizeof what),
            line, what);
    return;
  }

  int number = ui->sys.mb.rows[MB_DOES].value;
  char want[80];

  if (number == MB_KEY_OPT) {
    const char *text = ui->sys.mb.text + strspn(ui->sys.mb.text, " ");
    if (!*text) {
      snprintf(ui->sys.mb.problem, sizeof ui->sys.mb.problem,
               "✗ which key: ctrl+c, super+d, f5, ...");
      ctui_form_focus(&ui->box.form, MB_KEY);
      return;
    }

    snprintf(want, sizeof want, "key:%s", text);
    for (char *c = want; *c; c++) {
      *c = *c == ' ' ? '+' : (char)tolower((unsigned char)*c);
    }
  }

  else {
    snprintf(want, sizeof want, "%s", MB_NAMES[number]);
  }

  mb_send(ui,
          ctui_wm_live_mouse_button(live, ui->sys.mb.row, want, line,
                                    sizeof line, what, sizeof what),
          line, what);
}

/* the editor for live row sel of the mouse page: 1 if it opened */
static int mb_open(SETTINGS_UI *ui, int sel) {
  CTUI_WM_LIVE *live = &ui->lv[CTUI_WM_LIVE_MOUSE].live;
  if (sel < 0 || sel >= live->count) {
    return 0;
  }

  const CTUI_WM_LIVE_ROW *live_row = &live->rows[sel];
  if (live_row->kind != CTUI_WM_LIVE_MOUSE_BUTTON &&
      live_row->kind != CTUI_WM_LIVE_MOUSE_LEVEL) {
    return 0;
  }

  ui->sys.mb.row = sel;
  ui->sys.mb.level = live_row->kind == CTUI_WM_LIVE_MOUSE_LEVEL;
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
    ctui_wm_live_cell(live, sel, 1, dpi, sizeof dpi);
    ui->sys.mb.entry.placeholder = "1600";
    ctui_entry_set(&ui->sys.mb.entry, dpi); /* "N dpi": the number kept */
    ui->sys.mb.text[strcspn(ui->sys.mb.text, " ")] = '\0';
    ui->sys.mb.entry.cursor = strlen(ui->sys.mb.text);
    w[MB_DOES] = (CTUI_FORM_ROW){.kind = CTUI_FORM_HEADING,
                                 .label = "Written into the mouse with "
                                          "the buttons"};
    w[MB_KEY] = (CTUI_FORM_ROW){
        .kind = CTUI_FORM_ENTRY, .label = "DPI", .entry = &ui->sys.mb.entry};
    snprintf(title, sizeof title, " DPI level %d ", live_row->index + 1);
    ctui_wm_settings_box_open(ui, title, w, MB_ROWS, MB_SAVE, mb_save,
                              mb_hints);
    ctui_form_focus(&ui->box.form, MB_KEY);

    return 1;
  }

  char now[64];
  char factory[64];
  char want[64];

  ctui_wm_live_mouse_binding(live, sel, now, factory, want, sizeof now);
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
  }

  else {
    ctui_entry_set(&ui->sys.mb.entry, "");
  }

  w[MB_DOES] = (CTUI_FORM_ROW){.kind = CTUI_FORM_CHOICE,
                               .label = "Does",
                               .options = ui->sys.mb.opts,
                               .option_count = MB_KEY_OPT + 1,
                               .value = value};
  w[MB_KEY] = (CTUI_FORM_ROW){
      .kind = CTUI_FORM_ENTRY, .label = "Key", .entry = &ui->sys.mb.entry};
  snprintf(title, sizeof title, " Button %d: %s ", live_row->index + 1,
           factory);
  ctui_wm_settings_box_open(ui, title, w, MB_ROWS, MB_SAVE, mb_save, mb_hints);

  return 1;
}

int ctui_wm_settings_live_key(SETTINGS_UI *ui, int slot,
                              const CTUI_KEYPRESS_EVENT_DATA *keypress) {
  int ch = keypress->type == CTUI_KEY_CHAR ? (int)keypress->ch : 0;
  CTUI_WM_LIVE *live = &ui->lv[slot].live;
  int sel = ui->lv[slot].table.selected;
  const CTUI_WM_LIVE_ROW *row =
      sel >= 0 && sel < live->count ? &live->rows[sel] : NULL;

  if (ch == 'o') {
    live_tool(ui, slot);
  }

  else if (slot == CTUI_WM_LIVE_MOUSE &&
           (keypress->type == CTUI_KEY_ENTER || ch == ' ') &&
           mb_open(ui, sel)) {
    return 1;
  }

  else if (keypress->type == CTUI_KEY_ENTER || ch == ' ') {
    ctui_wm_settings_live_send(ui, slot, "enter");
  }

  else if ((slot == CTUI_WM_LIVE_SOUND || slot == CTUI_WM_LIVE_POWER ||
            slot == CTUI_WM_LIVE_MOUSE) &&
           (keypress->type == CTUI_KEY_LEFT ||
            keypress->type == CTUI_KEY_RIGHT || ch == '-' || ch == '+')) {
    ctui_wm_settings_live_send(
        ui, slot,
        keypress->type == CTUI_KEY_RIGHT || ch == '+' ? "up" : "down");
  }

  else if (slot == CTUI_WM_LIVE_SOUND && ch == 'm') {
    ctui_wm_settings_live_send(ui, slot, "mute");
  }

  else if (slot == CTUI_WM_LIVE_NETWORK && ch == 'w') {
    ctui_wm_settings_live_send(ui, slot, "wifi");
  }

  else if ((slot == CTUI_WM_LIVE_NETWORK || slot == CTUI_WM_LIVE_BLUETOOTH) &&
           ch == 's') {
    ctui_wm_settings_live_send(ui, slot, "scan");
  }

  else if (slot == CTUI_WM_LIVE_BLUETOOTH && ch == 'p') {
    ctui_wm_settings_live_send(ui, slot, "power");
  }

  else if (row && ((slot == CTUI_WM_LIVE_NETWORK && ch == 'f') ||
                   (slot == CTUI_WM_LIVE_BLUETOOTH && ch == 'r'))) {
    char line[CTUI_WM_HUBCONN_CMD_MAX];
    if (ctui_wm_live_command(live, sel,
                             slot == CTUI_WM_LIVE_NETWORK ? "forget" : "remove",
                             line, sizeof line, NULL, 0) != 0) {
      ctui_wm_settings_status(ui, 0, "%s",
                              slot == CTUI_WM_LIVE_NETWORK
                                  ? "Only a saved network can be forgotten."
                                  : "Only a paired device can be removed.");
      return 1;
    }

    char name[128];
    ctui_wm_live_cell(live, sel, 0, name, sizeof name);
    ui->sys.lv_forget = slot << 16 | sel;
    snprintf(ui->dlg_text, sizeof ui->dlg_text, "%s",
             slot == CTUI_WM_LIVE_NETWORK
                 ? "Its saved settings go, the password too."
                 : "It's unpaired: to use it again, pair it again.");
    char title[160];

    snprintf(title, sizeof title, "%s %s?",
             slot == CTUI_WM_LIVE_NETWORK ? "Forget" : "Remove",
             name + strspn(name, " "));
    ctui_wm_settings_dialog_open(
        ui, title, live_confirm_done, 1,
        slot == CTUI_WM_LIVE_NETWORK ? "Forget" : "Remove", "Keep it", DLG_END);
  }

  else {
    int old = ui->lv[slot].table.selected;
    int what = ctui_table_key(&ui->lv[slot].table, keypress);

    ctui_wm_settings_live_fix(ui, slot,
                              ui->lv[slot].table.selected >= old ? 1 : -1);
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
  const CTUI_WM_DEFAULT_KIND *ctui_wm_default_kind =
      &ctui_wm_default_kinds[row];

  if (col == 0) {
    return ctui_wm_default_kind->label;
  }

  const CTUI_WM_APP *app =
      ctui_wm_mime_default(&ui->sys.apps, ctui_wm_default_kind->types[0]);
  if (col == 1) {
    return app ? app->name : "nothing yet";
  }

  snprintf(scratch, cap, "%s", app ? app->id : "");
  return scratch;
}

static void def_chosen(SETTINGS_UI *ui, const char *id) {
  const CTUI_WM_DEFAULT_KIND *ctui_wm_default_kind =
      &ctui_wm_default_kinds[ui->sys.def_kind];
  char path[PATH_MAX];
  ctui_wm_defaults_path(path, sizeof path);
  char *text = ctui_wm_ini_load(path);
  char *out =
      text ? ctui_wm_defaults_write(text, ctui_wm_default_kind, id) : NULL;

  if (!out || ctui_wm_ini_save(path, out) != 0) {
    ctui_wm_settings_status(ui, 1, "Couldn't write %s.", path);
  }

  else {
    const CTUI_WM_APP *now =
        ctui_wm_mime_default(&ui->sys.apps, ctui_wm_default_kind->types[0]);
    if (now && strcmp(now->id, id) == 0) {
      ctui_wm_settings_status(ui, 0, "%s: %s.", ctui_wm_default_kind->label,
                              now->name);
    }

    else {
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
  const CTUI_WM_DEFAULT_KIND *ctui_wm_default_kind =
      &ctui_wm_default_kinds[row];
  const CTUI_WM_APP *choices[128] = {0};
  int count = ctui_wm_defaults_candidates(&ui->sys.apps, ctui_wm_default_kind,
                                          choices, 128);

  if (count == 0) {
    ctui_wm_settings_status(ui, 1, "No installed app says it opens %s.",
                            ctui_wm_default_kind->types[0]);
    return;
  }

  for (int i = 0; i < count; i++) {
    ui->sys.pick_items[i] =
        (CTUI_WM_XKB_ITEM){.name = choices[i]->id, .desc = choices[i]->name};
  }

  ui->sys.def_kind = row;
  ui->pick.items = ui->sys.pick_items;
  ui->pick.n = count;
  ui->pick.check = CTUI_WM_CHECK_NONE;
  ui->pick.chosen = def_chosen;
  snprintf(ui->pick.title, sizeof ui->pick.title, " %s ",
           ctui_wm_default_kind->label);
  ctui_wm_settings_pick_show(ui, choices[0]->id);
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
  const CTUI_WM_AUTOSTART *autostart = &ui->sys.autos[row];

  if (col == 0) {
    return autostart->name;
  }

  if (col == 1) {
    return autostart->enabled ? "on" : "off";
  }

  snprintf(scratch, cap, "%s%s%s",
           autostart->here ? "" : "not in this desktop · ", autostart->file,
           autostart->user && autostart->system ? " (yours over the system's)"
           : autostart->user                    ? " (yours)"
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
  FILE *file = popen("timedatectl show 2>/dev/null", "r");
  char buf[2048];
  size_t len = file ? fread(buf, 1, sizeof buf - 1, file) : 0;

  buf[len] = '\0';
  if (file) {
    pclose(file);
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
    time_t when = time(NULL);
    struct tm tm;
    localtime_r(&when, &tm);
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
  FILE *file = popen("timedatectl list-timezones 2>/dev/null", "r");
  CTUI_BUF buf = {0};
  char chunk[4096];
  size_t got;

  while (file && (got = fread(chunk, 1, sizeof chunk, file)) > 0) {
    ctui_buf_add(&buf, chunk, got);
  }

  if (file) {
    pclose(file);
  }

  ui->sys.zone_names_all = buf.s;
  int count = 0;

  for (char *cur = ui->sys.zone_names_all; cur && *cur;) {
    char *end = strchr(cur, '\n');
    if (end) {
      *end = '\0';
    }

    if (count == ui->sys.tz_cap) {
      int cap = ui->sys.tz_cap ? ui->sys.tz_cap * 2 : 512;
      CTUI_WM_XKB_ITEM *item =
          realloc(ui->sys.tz_items, (size_t)cap * sizeof *ui->sys.tz_items);

      if (!item) {
        break;
      }

      ui->sys.tz_items = item;
      ui->sys.tz_cap = cap;
    }

    ui->sys.tz_items[count++] = (CTUI_WM_XKB_ITEM){.name = cur, .desc = ""};
    cur = end ? end + 1 : cur + strlen(cur);
  }

  if (!count) {
    ctui_wm_settings_status(ui, 1, "timedatectl lists no time zones.");
    return;
  }

  ui->pick.items = ui->sys.tz_items;
  ui->pick.n = count;
  ui->pick.check = CTUI_WM_CHECK_NONE;
  ui->pick.chosen = time_zone_chosen;
  snprintf(ui->pick.title, sizeof ui->pick.title, " Time zones ");
  ctui_wm_settings_pick_show(ui, ui->sys.time.zone);
}

int ctui_wm_settings_system_key(SETTINGS_UI *ui, CTUI_WM_SET_PAGE_KIND kind,
                                const CTUI_KEYPRESS_EVENT_DATA *keypress) {
  int ch = keypress->type == CTUI_KEY_CHAR ? (int)keypress->ch : 0;
  int enter = keypress->type == CTUI_KEY_ENTER || ch == ' ';

  if (kind == CTUI_WM_SET_DEFAULTS) {
    if (enter) {
      def_pick(ui, ui->sys.def_table.selected);
      return 1;
    }

    return ctui_table_key(&ui->sys.def_table, keypress) != CTUI_TABLE_NONE;
  }

  if (kind == CTUI_WM_SET_AUTOSTART) {
    if (enter && ui->sys.auto_count) {
      const CTUI_WM_AUTOSTART *autostart =
          &ui->sys.autos[ui->sys.auto_table.selected];
      if (ctui_wm_autostart_set(autostart, !autostart->enabled) != 0) {
        ctui_wm_settings_status(ui, 1, "Couldn't write the autostart entry.");
      }

      else {
        ctui_wm_settings_status(ui, 0, "%s: %s from the next login.",
                                autostart->name,
                                autostart->enabled ? "off" : "on");
      }

      auto_read(ui);
      return 1;
    }

    return ctui_table_key(&ui->sys.auto_table, keypress) != CTUI_TABLE_NONE;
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

  return ctui_table_key(&ui->sys.time_table, keypress) != CTUI_TABLE_NONE;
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
  }

  else if (kind == CTUI_WM_SET_AUTOSTART) {
    auto_read(ui);
  }

  else if (kind == CTUI_WM_SET_TIME) {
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
