/* ctui-settings' pages over the supervisor's services (sound, network,
 * bluetooth, power, mouse) and the system's (default apps, autostart,
 * date & time) (settings_internal.h) */
#define _GNU_SOURCE /* fork, setsid, popen */

#include "settings_internal.h"

#include "widgets/drawn.h"

#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

/* sound, network, bluetooth, power, mouse: the supervisor's services over
 * the hub */

LIVE_PAGE g_lv[LIVE_N];
static int g_lv_forget; /* the row a confirm is about */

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
  const CTUI_WM_LIVE *l = ctx;
  return l->rows[row].kind == CTUI_WM_LIVE_HEAD ? g_sh.style.title_fg : 0;
}

/* over a live page's table just rendered by self: in a look, its rows'
 * controls over the cells whose text they start (the glyphs stay where
 * nothing is drawn) */
void ctui_wm_settings_live_controls(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  const CTUI_TABLE *t = self->widget_data;
  if (!ctui_wm_drawn_on() || !t || t->ctx == NULL) {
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
      CTUI_WM_CONTROL c = {.value = value, .max = max};
      switch (kind) {
      case CTUI_WM_LIVE_CTL_MARK:
        c.kind = CTUI_WM_CTL_RADIO;
        c.flags = value ? CTUI_WM_CTL_CHECKED : 0;
        break;
      case CTUI_WM_LIVE_CTL_BAR:
        c.kind = CTUI_WM_CTL_SLIDER;
        break;
      case CTUI_WM_LIVE_CTL_SIGNAL:
        c.kind = CTUI_WM_CTL_SIGNAL;
        break;
      case CTUI_WM_LIVE_CTL_SWITCH:
        c.kind = CTUI_WM_CTL_TOGGLE;
        c.flags = value ? CTUI_WM_CTL_CHECKED : 0;
        break;
      case CTUI_WM_LIVE_CTL_LOCK:
        c.kind = CTUI_WM_CTL_PICTO;
        c.picto = CTUI_WM_PICTO_LOCK;
        break;
      default:
        continue;
      }
      /* the word under a switch is shorter than it: blank its cells */
      unsigned int id = ctui_wm_drawn_id(&c, ctui_wm_drawn_look(), cells, 1);
      if (!id) {
        continue;
      }
      for (int i = 0; i < cells; i++) {
        ctui_widget_putc(self, comp, line, x + i, ' ', st->fg, bg);
      }
      ctui_wm_drawn_put(self, comp, line, x, id, cells, 1, bg);
    }
  }
}

/* the cursor off a heading, in dir */
void ctui_wm_settings_live_fix(int k, int dir) {
  CTUI_TABLE *t = &g_lv[k].table;
  int at = ctui_wm_live_next(&g_lv[k].live, t->selected, dir);
  if (at < 0) {
    at = ctui_wm_live_next(&g_lv[k].live, t->selected, -dir);
  }
  if (at >= 0 && at != t->selected) {
    ctui_table_select(t, at);
  }
}

static int live_message(CTUI_WM_HUBCONN *conn, const CTUI_WM_JSON *msg) {
  int k = 0;
  while (k < LIVE_N - 1 && conn != &g_lv[k].conn) {
    k++;
  }
  if (!msg) {
    ctui_wm_live_clear(&g_lv[k].live);
    g_lv[k].live.got = 0;
    g_lv[k].table.count = 0;
    return 1;
  }
  if (!ctui_wm_live_take(&g_lv[k].live, msg)) {
    return 0;
  }
  g_lv[k].table.count = g_lv[k].live.count;
  ctui_table_select(&g_lv[k].table, g_lv[k].table.selected);
  ctui_wm_settings_live_fix(k, 1);
  return 1;
}

/* the page's hub connection, from its first showing on */
void ctui_wm_settings_live_start(int k) {
  if (g_lv[k].started) {
    return;
  }
  g_lv[k].started = 1;
  g_lv[k].live.page = (CTUI_WM_LIVE_PAGE)k;
  g_lv[k].owner = ctui_widget_make(0, 0, 0, 0, NULL, NULL, NULL);
  g_lv[k].conn = (CTUI_WM_HUBCONN){.role = ctui_wm_live_role(k),
                                   .widget = &g_lv[k].owner,
                                   .on_message = live_message};
  g_lv[k].table = (CTUI_TABLE){.columns = LIVE_COLUMNS,
                               .column_count = 3,
                               .sort_col = -1,
                               .cell = live_cell,
                               .row_fg = live_fg,
                               .ctx = &g_lv[k].live,
                               .style = &g_sh.style};
  ctui_wm_hubconn_start(&g_lv[k].conn);
}

void ctui_wm_settings_live_send(int k, const char *verb) {
  char line[CTUI_WM_HUBCONN_CMD_MAX], what[160];
  if (ctui_wm_live_command(&g_lv[k].live, g_lv[k].table.selected, verb, line,
                           sizeof line, what, sizeof what) != 0) {
    return;
  }
  if (ctui_wm_hubconn_send(&g_lv[k].conn, line) != 0) {
    ctui_wm_settings_status(1, "ctui-wm isn't answering.");
  } else if (what[0]) {
    ctui_wm_settings_status(0, "%s", what);
  }
}

static void live_confirm_done(int pick) {
  if (pick == 0) {
    int k = g_lv_forget >> 16;
    ctui_table_select(&g_lv[k].table, g_lv_forget & 0xffff);
    ctui_wm_settings_live_send(k,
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
static void live_tool(int k) {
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
    ctui_wm_settings_status(0, "Nothing more to open for this page.");
    return;
  }
  for (int i = 0; tui[k][i]; i++) {
    if (ctui_wm_settings_in_path(tui[k][i])) {
      char *argv[] = {(char *)tui[k][i], NULL};
      ctui_wm_appshell_run_here(NULL, argv);
      ctui_wm_settings_status(0, "Back from %s.", tui[k][i]);
      return;
    }
  }
  for (int i = 0; gui[k][i]; i++) {
    if (ctui_wm_settings_in_path(gui[k][i]) &&
        ctui_wm_settings_spawn_detached(gui[k][i]) == 0) {
      ctui_wm_settings_status(0, "%s opened.", gui[k][i]);
      return;
    }
  }
  ctui_wm_settings_status(
      1, "None of %s%s%s is installed.", tui[k][0] ? tui[k][0] : "",
      tui[k][0] && gui[k][0] ? ", " : "", gui[k][0] ? gui[k][0] : "");
}

int ctui_wm_settings_live_key(int k, const CTUI_KEYPRESS_EVENT_DATA *kp) {
  int ch = kp->type == CTUI_KEY_CHAR ? (int)kp->ch : 0;
  CTUI_WM_LIVE *l = &g_lv[k].live;
  int sel = g_lv[k].table.selected;
  const CTUI_WM_LIVE_ROW *r = sel >= 0 && sel < l->count ? &l->rows[sel] : NULL;
  if (ch == 'o') {
    live_tool(k);
  } else if (kp->type == CTUI_KEY_ENTER || ch == ' ') {
    ctui_wm_settings_live_send(k, "enter");
  } else if ((k == CTUI_WM_LIVE_SOUND || k == CTUI_WM_LIVE_POWER ||
              k == CTUI_WM_LIVE_MOUSE) &&
             (kp->type == CTUI_KEY_LEFT || kp->type == CTUI_KEY_RIGHT ||
              ch == '-' || ch == '+')) {
    ctui_wm_settings_live_send(
        k, kp->type == CTUI_KEY_RIGHT || ch == '+' ? "up" : "down");
  } else if (k == CTUI_WM_LIVE_SOUND && ch == 'm') {
    ctui_wm_settings_live_send(k, "mute");
  } else if (k == CTUI_WM_LIVE_NETWORK && ch == 'w') {
    ctui_wm_settings_live_send(k, "wifi");
  } else if ((k == CTUI_WM_LIVE_NETWORK || k == CTUI_WM_LIVE_BLUETOOTH) &&
             ch == 's') {
    ctui_wm_settings_live_send(k, "scan");
  } else if (k == CTUI_WM_LIVE_BLUETOOTH && ch == 'p') {
    ctui_wm_settings_live_send(k, "power");
  } else if (r && ((k == CTUI_WM_LIVE_NETWORK && ch == 'f') ||
                   (k == CTUI_WM_LIVE_BLUETOOTH && ch == 'r'))) {
    char line[CTUI_WM_HUBCONN_CMD_MAX];
    if (ctui_wm_live_command(l, sel,
                             k == CTUI_WM_LIVE_NETWORK ? "forget" : "remove",
                             line, sizeof line, NULL, 0) != 0) {
      ctui_wm_settings_status(0, "%s",
                              k == CTUI_WM_LIVE_NETWORK
                                  ? "Only a saved network can be forgotten."
                                  : "Only a paired device can be removed.");
      return 1;
    }
    char name[128];
    ctui_wm_live_cell(l, sel, 0, name, sizeof name);
    g_lv_forget = k << 16 | sel;
    snprintf(g_dlg_text, sizeof g_dlg_text, "%s",
             k == CTUI_WM_LIVE_NETWORK
                 ? "Its saved settings go, the password too."
                 : "It's unpaired: to use it again, pair it again.");
    static char title[160];
    snprintf(title, sizeof title, "%s %s?",
             k == CTUI_WM_LIVE_NETWORK ? "Forget" : "Remove",
             name + strspn(name, " "));
    ctui_wm_settings_dialog_open(
        title, live_confirm_done, 1,
        k == CTUI_WM_LIVE_NETWORK ? "Forget" : "Remove", "Keep it", DLG_END);
  } else {
    int old = g_lv[k].table.selected;
    int what = ctui_table_key(&g_lv[k].table, kp);
    ctui_wm_settings_live_fix(k, g_lv[k].table.selected >= old ? 1 : -1);
    return what != CTUI_TABLE_NONE;
  }
  return 1;
}

/* default apps, autostart, date & time */

static CTUI_WM_APPS g_apps;
static int g_apps_read;
static CTUI_TABLE g_def_table, g_auto_table, g_time_table;
static CTUI_WM_AUTOSTART *g_auto;
static int g_auto_count;
static CTUI_WM_TIMEINFO g_time;
int g_time_ok;
static CTUI_WM_XKB_ITEM g_pick_items[128]; /* a picker over apps / zones */
static char *g_zone_names_all; /* timedatectl list-timezones' output */
static int g_def_kind;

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

static void apps_read(void) {
  if (!g_apps_read) {
    ctui_wm_apps_scan(&g_apps, NULL);
    g_apps_read = 1;
  }
}

static const char *def_cell(void *ctx, int row, int col, char *scratch,
                            size_t cap) {
  (void)ctx;
  const CTUI_WM_DEFAULT_KIND *k = &ctui_wm_default_kinds[row];
  if (col == 0) {
    return k->label;
  }
  const CTUI_WM_APP *a = ctui_wm_mime_default(&g_apps, k->types[0]);
  if (col == 1) {
    return a ? a->name : "nothing yet";
  }
  snprintf(scratch, cap, "%s", a ? a->id : "");
  return scratch;
}

static void def_chosen(const char *id) {
  const CTUI_WM_DEFAULT_KIND *k = &ctui_wm_default_kinds[g_def_kind];
  char path[PATH_MAX];
  ctui_wm_defaults_path(path, sizeof path);
  char *text = ctui_wm_ini_load(path);
  char *out = text ? ctui_wm_defaults_write(text, k, id) : NULL;
  if (!out || ctui_wm_ini_save(path, out) != 0) {
    ctui_wm_settings_status(1, "Couldn't write %s.", path);
  } else {
    const CTUI_WM_APP *now = ctui_wm_mime_default(&g_apps, k->types[0]);
    if (now && strcmp(now->id, id) == 0) {
      ctui_wm_settings_status(0, "%s: %s.", k->label, now->name);
    } else {
      ctui_wm_settings_status(
          1, "Written, but a desktop's own list (e.g. river-mimeapps.list) "
             "still says otherwise.");
    }
  }
  free(text);
  free(out);
}

static void def_pick(int row) {
  const CTUI_WM_DEFAULT_KIND *k = &ctui_wm_default_kinds[row];
  const CTUI_WM_APP *c[128];
  int n = ctui_wm_defaults_candidates(&g_apps, k, c, 128);
  if (n == 0) {
    ctui_wm_settings_status(1, "No installed app says it opens %s.",
                            k->types[0]);
    return;
  }
  for (int i = 0; i < n; i++) {
    g_pick_items[i] = (CTUI_WM_XKB_ITEM){.name = c[i]->id, .desc = c[i]->name};
  }
  g_def_kind = row;
  g_pick.items = g_pick_items;
  g_pick.n = n;
  g_pick.check = CTUI_WM_CHECK_NONE;
  g_pick.chosen = def_chosen;
  snprintf(g_pick.title, sizeof g_pick.title, " %s ", k->label);
  ctui_wm_settings_pick_show(c[0]->id);
}

static void auto_read(void) {
  free(g_auto);
  g_auto = ctui_wm_autostart_list(&g_auto_count);
  g_auto_table.count = g_auto_count;
  ctui_table_select(&g_auto_table, g_auto_table.selected);
}

static const char *auto_cell(void *ctx, int row, int col, char *scratch,
                             size_t cap) {
  (void)ctx;
  const CTUI_WM_AUTOSTART *a = &g_auto[row];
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
  (void)ctx;
  return !g_auto[row].enabled || !g_auto[row].here ? g_sh.style.dim_fg : 0;
}

/* timedatectl's view */
static void time_read(void) {
  FILE *f = popen("timedatectl show 2>/dev/null", "r");
  char buf[2048];
  size_t len = f ? fread(buf, 1, sizeof buf - 1, f) : 0;
  buf[len] = '\0';
  if (f) {
    pclose(f);
  }
  g_time_ok = ctui_wm_time_parse(buf, &g_time) == 0;
  g_time_table.count = g_time_ok ? 4 : 0;
}

static const char *time_cell(void *ctx, int row, int col, char *scratch,
                             size_t cap) {
  (void)ctx;
  static const char *const labels[] = {"Time zone", "Network time", "In sync",
                                       "Now"};
  if (col == 0) {
    return labels[row];
  }
  switch (row) {
  case 0:
    return g_time.zone;
  case 1:
    return !g_time.can_ntp ? "no NTP service" : g_time.ntp ? "on" : "off";
  case 2:
    return g_time.synced ? "yes" : "not (yet)";
  default: {
    time_t t = time(NULL);
    struct tm tm;
    localtime_r(&t, &tm);
    strftime(scratch, cap, "%A %d %B %Y, %H:%M (%Z)", &tm);
    return scratch;
  }
  }
}

static void time_run(const char *verb, const char *arg) {
  char *argv[] = {"timedatectl", (char *)verb, (char *)arg, NULL};
  int rc = ctui_wm_appshell_run_here(NULL, argv);
  time_read();
  ctui_wm_settings_status(rc != 0, rc == 0 ? "Done."
                                           : "timedatectl said no (see above, "
                                             "or no permission).");
}

static void time_zone_chosen(const char *zone) {
  time_run("set-timezone", zone);
}

static void time_zone_pick(void) {
  free(g_zone_names_all);
  g_zone_names_all = NULL;
  FILE *f = popen("timedatectl list-timezones 2>/dev/null", "r");
  CTUI_WM_BUF b = {0};
  char chunk[4096];
  size_t got;
  while (f && (got = fread(chunk, 1, sizeof chunk, f)) > 0) {
    ctui_wm_buf_add(&b, chunk, got);
  }
  if (f) {
    pclose(f);
  }
  g_zone_names_all = b.s;
  static CTUI_WM_XKB_ITEM *items;
  static int cap;
  int n = 0;
  for (char *p = g_zone_names_all; p && *p;) {
    char *e = strchr(p, '\n');
    if (e) {
      *e = '\0';
    }
    if (n == cap) {
      cap = cap ? cap * 2 : 512;
      CTUI_WM_XKB_ITEM *g = realloc(items, (size_t)cap * sizeof *items);
      if (!g) {
        break;
      }
      items = g;
    }
    items[n++] = (CTUI_WM_XKB_ITEM){.name = p, .desc = ""};
    p = e ? e + 1 : p + strlen(p);
  }
  if (!n) {
    ctui_wm_settings_status(1, "timedatectl lists no time zones.");
    return;
  }
  g_pick.items = items;
  g_pick.n = n;
  g_pick.check = CTUI_WM_CHECK_NONE;
  g_pick.chosen = time_zone_chosen;
  snprintf(g_pick.title, sizeof g_pick.title, " Time zones ");
  ctui_wm_settings_pick_show(g_time.zone);
}

int ctui_wm_settings_system_key(CTUI_WM_SET_PAGE_KIND kind,
                                const CTUI_KEYPRESS_EVENT_DATA *kp) {
  int ch = kp->type == CTUI_KEY_CHAR ? (int)kp->ch : 0;
  int enter = kp->type == CTUI_KEY_ENTER || ch == ' ';
  if (kind == CTUI_WM_SET_DEFAULTS) {
    if (enter) {
      def_pick(g_def_table.selected);
      return 1;
    }
    return ctui_table_key(&g_def_table, kp) != CTUI_TABLE_NONE;
  }
  if (kind == CTUI_WM_SET_AUTOSTART) {
    if (enter && g_auto_count) {
      const CTUI_WM_AUTOSTART *a = &g_auto[g_auto_table.selected];
      if (ctui_wm_autostart_set(a, !a->enabled) != 0) {
        ctui_wm_settings_status(1, "Couldn't write the autostart entry.");
      } else {
        ctui_wm_settings_status(0, "%s: %s from the next login.", a->name,
                                a->enabled ? "off" : "on");
      }
      auto_read();
      return 1;
    }
    return ctui_table_key(&g_auto_table, kp) != CTUI_TABLE_NONE;
  }
  if (!g_time_ok) {
    return 0;
  }
  if (enter && g_time_table.selected == 0) {
    time_zone_pick();
    return 1;
  }
  if (enter && g_time_table.selected == 1 && g_time.can_ntp) {
    time_run("set-ntp", g_time.ntp ? "false" : "true");
    return 1;
  }
  if (ch == 'g') {
    time_read();
    return 1;
  }
  return ctui_table_key(&g_time_table, kp) != CTUI_TABLE_NONE;
}

CTUI_TABLE *ctui_wm_settings_system_table(CTUI_WM_SET_PAGE_KIND kind) {
  return kind == CTUI_WM_SET_DEFAULTS    ? &g_def_table
         : kind == CTUI_WM_SET_AUTOSTART ? &g_auto_table
         : kind == CTUI_WM_SET_TIME      ? &g_time_table
                                         : NULL;
}

/* the page's data, read when it's first shown and when entered */
void ctui_wm_settings_system_read(CTUI_WM_SET_PAGE_KIND kind) {
  if (kind == CTUI_WM_SET_DEFAULTS) {
    apps_read();
  } else if (kind == CTUI_WM_SET_AUTOSTART) {
    auto_read();
  } else if (kind == CTUI_WM_SET_TIME) {
    time_read();
  }
}

void ctui_wm_settings_system_init(void) {
  g_def_table = (CTUI_TABLE){.columns = DEF_COLUMNS,
                             .column_count = 3,
                             .header = 1,
                             .sort_col = -1,
                             .cell = def_cell,
                             .count = ctui_wm_default_kind_count,
                             .style = &g_sh.style};
  g_auto_table = (CTUI_TABLE){.columns = AUTO_COLUMNS,
                              .column_count = 3,
                              .header = 1,
                              .sort_col = -1,
                              .cell = auto_cell,
                              .row_fg = auto_fg,
                              .style = &g_sh.style};
  g_time_table = (CTUI_TABLE){.columns = TIME_COLUMNS,
                              .column_count = 2,
                              .sort_col = -1,
                              .cell = time_cell,
                              .style = &g_sh.style};
}

void ctui_wm_settings_system_free(void) {
  for (int k = 0; k < LIVE_N; k++) {
    ctui_wm_live_clear(&g_lv[k].live);
  }
  free(g_auto);
  free(g_zone_names_all);
  ctui_wm_apps_free(&g_apps);
}
