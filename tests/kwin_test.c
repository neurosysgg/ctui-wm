/* The window list's store (windows.c) fed KWin script events without a
 * bus, the KWin backend's command queue (kwin.c), the generated script, and the
 * window list widget (widgets/winlist.c) filtering, rendering and hit-testing
 * its JSON. The bus side and the script itself run against the live KWin (see
 * HISTORY.md). */
/* setenv(), mkdtemp() (drawn_fixture.h) */
#define _POSIX_C_SOURCE 200809L

#include "compositor/kwin.h"
#include "compositor/windows.h"
#include "widgets/winlist.h"

#include "drawn_fixture.h"

#include "ctui.h"
#include "ctui_test.h"

#include <stdlib.h>
#include <string.h>

static int g_changes;
static void count_change(CTUI_WM_WINDOWS *k, void *userdata) {
  (void)k;
  (void)userdata;
  g_changes++;
}

static void fill_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  self->w = comp->cols;
  self->h = comp->rows;
}

static int event(CTUI_WM_WINDOWS *k, const char *json) {
  char err[128] = "";
  CTUI_JSON *ev = ctui_json_parse(json, err, sizeof err);
  int changed = ctui_wm_windows_event(k, ev);
  ctui_json_free(ev);
  return changed;
}

static void load(const CTUI_WM_WINDOWS *k, CTUI_WM_WINLIST *wl) {
  CTUI_BUF b = {0};
  ctui_wm_windows_json(k, &b);
  char err[128] = "";
  CTUI_JSON *msg = ctui_json_parse(b.s, err, sizeof err);
  CTUI_TEST_ASSERT(msg && !strchr(b.s, '\n'),
                   "windows JSON parses and is one line");
  CTUI_TEST_ASSERT(ctui_wm_winlist_load(wl, msg), "widget takes the snapshot");
  ctui_json_free(msg);
  free(b.s);
}

int main(void) {
  ctui_log_init(E_ALL);

  /* --- the store --- */
  CTUI_WM_WINDOWS k;
  CTUI_WM_KWIN kw;
  ctui_wm_windows_init(&k);
  ctui_wm_kwin_attach(&kw, &k);
  k.changed = count_change;
  event(&k, "{\"ev\":\"reset\"}");
  CTUI_TEST_ASSERT(g_changes == 0, "reset of an empty store changes nothing");
  CTUI_TEST_ASSERT(
      event(&k, "{\"ev\":\"window\",\"id\":\"{a}\",\"caption\":\"zsh — "
                "kitty\",\"class\":\"kitty\",\"app\":\"kitty\",\"output\":"
                "\"DP-1\",\"desktops\":[\"d1\"],\"minimized\":false,\"pid\":"
                "10}") &&
          event(&k, "{\"ev\":\"window\",\"id\":\"{b}\",\"caption\":\"Zen\","
                    "\"class\":\"zen\",\"output\":\"HDMI-A-1\",\"desktops\":"
                    "[\"d1\"],\"minimized\":true}") &&
          event(&k, "{\"ev\":\"window\",\"id\":\"{c}\",\"caption\":\"\","
                    "\"class\":\"steam\",\"output\":\"DP-1\",\"desktops\":[]"
                    "}") &&
          event(&k, "{\"ev\":\"window\",\"id\":\"{d}\",\"caption\":\"other "
                    "desk\",\"output\":\"DP-1\",\"desktops\":[\"d2\"]}") &&
          k.count == 4 && g_changes == 4,
      "windows get added, each a change");
  CTUI_TEST_ASSERT(
      !event(&k, "{\"ev\":\"window\",\"id\":\"{b}\",\"caption\":\"Zen\","
                 "\"class\":\"zen\",\"output\":\"HDMI-A-1\",\"desktops\":"
                 "[\"d1\"],\"minimized\":true}") &&
          g_changes == 4,
      "an identical update is no change");
  CTUI_TEST_ASSERT(
      event(&k, "{\"ev\":\"window\",\"id\":\"{b}\",\"caption\":\"Zen 2\","
                "\"class\":\"zen\",\"output\":\"HDMI-A-1\",\"desktops\":"
                "[\"d1\"],\"minimized\":true}") &&
          strcmp(ctui_wm_windows_find(&k, "{b}")->caption, "Zen 2") == 0 &&
          k.windows[1].id == ctui_wm_windows_find(&k, "{b}")->id,
      "an update changes the window in place");
  CTUI_TEST_ASSERT(event(&k, "{\"ev\":\"active\",\"id\":\"{a}\"}") &&
                       event(&k, "{\"ev\":\"desktop\",\"id\":\"d1\"}") &&
                       !event(&k, "{\"ev\":\"desktop\",\"id\":\"d1\"}"),
                   "active window and desktop");
  CTUI_TEST_ASSERT(!event(&k, "{\"ev\":\"remove\",\"id\":\"{zz}\"}") &&
                       !event(&k, "{\"ev\":\"window\"}") &&
                       !event(&k, "{\"ev\":\"bogus\",\"id\":\"x\"}"),
                   "unknown ids, missing ids and unknown events are no-ops");
  CTUI_TEST_ASSERT(ctui_wm_windows_find(&k, "{c}")->desktop_count == 0 &&
                       ctui_wm_windows_find(&k, "{a}")->pid == 10,
                   "desktops and pid kept");

  CTUI_BUF b = {0};
  ctui_wm_windows_json(&k, &b);
  CTUI_TEST_ASSERT(
      strstr(b.s, "\"caption\":\"zsh \\u2014 kitty\"") &&
          strstr(b.s, "\"desktops\":[\"d1\"],\"minimized\":true") &&
          strstr(b.s, "\"active\":\"{a}\",\"desktop\":\"d1\"}"),
      "JSON: ASCII-escaped captions, desktops, active/desktop");
  free(b.s);
  b = (CTUI_BUF){0};
  char *pick[] = {"{c}", "{gone}", "{a}"};
  ctui_wm_windows_json_pick(&k, pick, 3, "{c}", &b);
  char *c_at = strstr(b.s, "\"id\":\"{c}\""),
       *a_at = strstr(b.s, "\"id\":\"{a}\"");
  CTUI_TEST_ASSERT(c_at && a_at && c_at < a_at && !strstr(b.s, "{b}") &&
                       !strstr(b.s, "{gone}") &&
                       strstr(b.s, "\"active\":\"{c}\"") && !strstr(b.s, "},]"),
                   "a pick: those windows in that order, unknown ids left "
                   "out, the given one active");
  free(b.s);

  /* --- commands --- */
  char *line;
  CTUI_TEST_ASSERT(ctui_wm_windows_command(&k, "toggle", "{a}") == 0 &&
                       ctui_wm_windows_command(&k, "close", "{b}") == 0 &&
                       kw.queued == 2,
                   "commands queue while nobody polls");
  line = kw.queue[0];
  CTUI_TEST_ASSERT(strcmp(line, "{\"action\":\"toggle\",\"id\":\"{a}\"}") == 0,
                   "a command is a JSON line for the script");
  CTUI_TEST_ASSERT(ctui_wm_windows_command(&k, "explode", "{a}") == -1 &&
                       ctui_wm_windows_command(&k, "close", "{nope}") == -1 &&
                       kw.queued == 2,
                   "unknown actions and windows are refused");
  CTUI_TEST_ASSERT(ctui_wm_windows_next_ms(&k, 0) == -1,
                   "no poll pending, no deadline");

  /* --- the script --- */
  b = (CTUI_BUF){0};
  ctui_wm_kwin_script(&b, ":1.42");
  CTUI_TEST_ASSERT(strstr(b.s, "const SVC = \":1.42\"") &&
                       strstr(b.s, "\"/org/ctuiwm/KWin\"") &&
                       strstr(b.s, "\"Poll\"") && !strstr(b.s, "%s"),
                   "script calls back to the given name");
  free(b.s);

  /* --- the widget --- */
  CTUI_WM_WINLIST wl = ctui_wm_winlist_make(0);
  load(&k, &wl);
  CTUI_TEST_ASSERT(wl.count == 3 && strcmp(wl.items[2].caption, "steam") == 0,
                   "current desktop only, class stands in for no caption");
  wl.all_desktops = 1;
  load(&k, &wl);
  CTUI_TEST_ASSERT(wl.count == 4, "all desktops on request");
  wl.all_desktops = 0;
  wl.screen = "DP-1";
  load(&k, &wl);
  CTUI_TEST_ASSERT(wl.count == 2 && strcmp(wl.items[0].id, "{a}") == 0,
                   "screen filter");
  wl.screen = NULL;
  load(&k, &wl);

  int rows = 3, cols = 20;
  CTUI_SCREEN *screen = ctui_screen_create(rows, cols);
  CTUI_WIDGET w =
      ctui_widget_make(0, 0, 0, 0, &wl, ctui_wm_winlist_render, fill_layout);
  CTUI_WIDGET *widgets[] = {&w};
  CTUI_APP app;
  ctui_app_init(&app, widgets, 1, rows, cols);
  ctui_app_render(&app, screen);
  CTUI_TEST_ASSERT(ctui_test_row_contains(screen, 0, "windows  3") &&
                       ctui_test_row_contains(screen, 1, "zsh — kitty") &&
                       ctui_test_row_contains(screen, 2, "Zen 2"),
                   "title with count, then one caption per row");
  CTUI_TEST_ASSERT(screen->cells[1 * cols + cols - 2].bg == CTUI_COLOR_CYAN &&
                       screen->cells[2 * cols].fg == CTUI_COLOR_BLUE,
                   "active row highlighted across, minimized dimmed");
  CTUI_TEST_ASSERT(wl.bar_col == cols - 1 &&
                       ctui_test_cell(screen, 1, cols - 1) == 0x2503 &&
                       screen->cells[1 * cols + cols - 1].bg != CTUI_COLOR_CYAN,
                   "three for two rows: a scrollbar in the last column, the "
                   "highlight beside it");

  char cmd[256];
  CTUI_TEST_ASSERT(ctui_wm_winlist_click(&wl, 1, 0, 0, cmd, sizeof cmd) &&
                       strcmp(cmd, "{\"cmd\":\"window\",\"action\":"
                                   "\"toggle\",\"id\":\"{a}\"}") == 0,
                   "left click toggles");
  CTUI_TEST_ASSERT(ctui_wm_winlist_click(&wl, 2, 0, 1, cmd, sizeof cmd) &&
                       strstr(cmd, "\"close\"") && strstr(cmd, "{b}"),
                   "middle click closes");
  CTUI_TEST_ASSERT(!ctui_wm_winlist_click(&wl, 0, 0, 0, cmd, sizeof cmd),
                   "the title isn't clickable");

  CTUI_TEST_ASSERT(ctui_wm_winlist_scroll(&wl, 5) && wl.first == 1 &&
                       !ctui_wm_winlist_scroll(&wl, 1),
                   "scrolling stops with the last item at the bottom");
  ctui_app_render(&app, screen);
  CTUI_TEST_ASSERT(ctui_test_row_contains(screen, 2, "steam") &&
                       ctui_wm_winlist_click(&wl, 1, 0, 2, cmd, sizeof cmd) &&
                       strstr(cmd, "\"menu\"") && strstr(cmd, "{b}") &&
                       strstr(cmd, "\"launcher\":false") &&
                       !strstr(cmd, "\"zone\""),
                   "scrolled rows hit the right window, right = the menu");
  wl.zone = "DP-1/widgets";
  wl.cols = 40;
  wl.lines = 20;
  CTUI_TEST_ASSERT(ctui_wm_winlist_click(&wl, 1, 3, 2, cmd, sizeof cmd) &&
                       strstr(cmd, "\"zone\":\"DP-1/widgets\"") &&
                       strstr(cmd, "\"row\":1,\"cols\":40,\"rows\":20"),
                   "the menu request says where the click was");
  wl.zone = NULL;

  wl.title = "";
  wl.first = 0;
  ctui_app_render(&app, screen);
  CTUI_TEST_ASSERT(ctui_test_row_contains(screen, 0, "zsh") &&
                       ctui_wm_winlist_click(&wl, 0, 0, 0, cmd, sizeof cmd) &&
                       strstr(cmd, "{a}"),
                   "no title row with title \"\"");
  wl.max_width = 3;
  ctui_app_render(&app, screen);
  CTUI_TEST_ASSERT(ctui_test_row_contains(screen, 0, "zs…") &&
                       !ctui_test_row_contains(screen, 0, "zsh") &&
                       screen->cells[cols - 1].bg == CTUI_COLOR_CYAN,
                   "max_width cuts the label with \"…\", the highlight "
                   "still spans");
  wl.max_width = 0;
  wl.use_class = 1;
  ctui_app_render(&app, screen);
  CTUI_TEST_ASSERT(ctui_test_row_contains(screen, 0, "kitty") &&
                       !ctui_test_row_contains(screen, 0, "zsh") &&
                       ctui_test_row_contains(screen, 1, "zen"),
                   "label \"class\" lists classes");
  wl.use_class = 0;
  wl.title = "windows";
  wl.follow = 1;
  char *was_active = wl.active;
  wl.active = wl.items[2].id;
  ctui_app_render(&app, screen);
  CTUI_TEST_ASSERT(wl.first == 1 &&
                       ctui_test_row_contains(screen, 2, "steam") &&
                       screen->cells[2 * cols + cols - 2].bg == CTUI_COLOR_CYAN,
                   "follow: the list scrolls the active window into view");
  wl.active = wl.items[0].id;
  ctui_app_render(&app, screen);
  CTUI_TEST_ASSERT(wl.first == 0, "... back up too");
  wl.active = was_active;
  wl.follow = 0;
  wl.title = "";
  wl.use_class = 1;
  wl.use_class = 0;
  wl.icon_only = 1;
  ctui_app_render(&app, screen);
  CTUI_TEST_ASSERT(ctui_test_row_contains(screen, 0, "kitty"),
                   "label \"icon\" without icons falls back to the class");
  wl.icon_only = 0;
  ctui_app_free(&app);
  ctui_screen_free(screen);

  /* --- row mode ("tasks") --- */
  CTUI_WM_WINLIST row = ctui_wm_winlist_make(1);
  load(&k, &row);
  rows = 1;
  cols = 30;
  screen = ctui_screen_create(rows, cols);
  w = ctui_widget_make(0, 0, 0, 0, &row, ctui_wm_winlist_render, fill_layout);
  widgets[0] = &w;
  ctui_app_init(&app, widgets, 1, rows, cols);
  ctui_app_render(&app, screen);
  CTUI_TEST_ASSERT(
      ctui_test_row_contains(screen, 0, " zsh — kitty   Zen 2   steam "),
      "one padded label per window, no title");
  CTUI_TEST_ASSERT(screen->cells[0].bg == CTUI_COLOR_CYAN &&
                       screen->cells[12].bg == CTUI_COLOR_CYAN &&
                       screen->cells[13].bg != CTUI_COLOR_CYAN &&
                       screen->cells[15].fg == CTUI_COLOR_BLUE,
                   "active label highlighted with its padding, minimized dim");
  CTUI_TEST_ASSERT(ctui_wm_winlist_click(&row, 0, 16, 0, cmd, sizeof cmd) &&
                       strstr(cmd, "{b}") &&
                       !ctui_wm_winlist_click(&row, 0, 13, 0, cmd, sizeof cmd),
                   "hits by column, gaps miss");
  CTUI_TEST_ASSERT(ctui_wm_winlist_cycle(&row, 1, cmd, sizeof cmd) &&
                       strstr(cmd, "\"activate\"") && strstr(cmd, "{b}") &&
                       ctui_wm_winlist_cycle(&row, -1, cmd, sizeof cmd) &&
                       strstr(cmd, "{c}"),
                   "wheel cycles from the active window, wrapping");
  row.use_class = 1;
  row.max_width = 3;
  load(&k, &row);
  ctui_app_render(&app, screen);
  CTUI_TEST_ASSERT(ctui_test_row_contains(screen, 0, " ki…   zen   st… "),
                   "labels by class, cut to max_width with \"…\"");
  row.use_class = 0;
  row.max_width = 5;
  load(&k, &row);
  ctui_app_render(&app, screen);
  CTUI_TEST_ASSERT(ctui_test_row_contains(screen, 0, " zsh…  ") &&
                       screen->cells[5].bg == CTUI_COLOR_CYAN &&
                       screen->cells[6].bg == CTUI_COLOR_CYAN &&
                       screen->cells[7].bg != CTUI_COLOR_CYAN,
                   "a cut that comes up short is still highlighted to its end");
  ctui_app_free(&app);
  ctui_screen_free(screen);

  row.use_class = 0;
  row.max_width = 24;
  cols = 20;
  screen = ctui_screen_create(rows, cols);
  ctui_app_init(&app, widgets, 1, rows, cols);
  ctui_app_render(&app, screen);
  CTUI_TEST_ASSERT(ctui_test_row_contains(screen, 0, " zsh — kitty  +2") &&
                       !ctui_wm_winlist_click(&row, 0, 15, 0, cmd, sizeof cmd),
                   "what doesn't fit becomes +N, which isn't clickable");
  ctui_app_free(&app);
  ctui_screen_free(screen);

  /* in a look: 95's taskbar buttons under the labels, as wide as fits */
  drawn_begin();
  cols = 60;
  screen = ctui_screen_create(rows, cols);
  ctui_app_init(&app, widgets, 1, rows, cols);
  ctui_app_render(&app, screen);
  const CTUI_DRAWN_UNDER *u = &row.under;
  /* 3 windows in 60 columns: (61 / 3) - 1 apart, 17 inside 1-col margins */
  CTUI_TEST_ASSERT(u->nput == 3 && u->put[0].col == 1 && u->put[0].cols == 19 &&
                       u->put[1].col == 21 && u->put[2].col == 41 &&
                       u->put[2].cols == 19,
                   "a button under each window, all as wide, a column apart "
                   "(%d)",
                   u->nput);
  CTUI_TEST_ASSERT(u->nput == 3 && u->put[0].id != u->put[1].id &&
                       u->put[1].id == u->put[2].id,
                   "the active window's latched down, the others alike");
  CTUI_TEST_ASSERT(screen->cells[0].bg != CTUI_COLOR_CYAN &&
                       screen->cells[22].fg == CTUI_COLOR_BLUE &&
                       ctui_test_row_contains(screen, 0, " zsh — kitty") &&
                       ctui_wm_winlist_click(&row, 0, 22, 0, cmd, sizeof cmd) &&
                       strstr(cmd, "{b}"),
                   "the text on the buttons' face (minimized still dim), "
                   "hits where they are");
  row.buttons = 0;
  ctui_app_render(&app, screen);
  CTUI_TEST_ASSERT(u->nput == 0 && screen->cells[0].bg == CTUI_COLOR_CYAN,
                   "\"buttons\": false keeps the labels");
  row.buttons = 1;
  ctui_app_free(&app);
  ctui_screen_free(screen);

  /* column mode in a look: a list box under the title, the active window
   * on the accent bar within its edges */
  wl.first = 0;
  wl.title = "windows";
  rows = 4; /* all three fit: no scrollbar */
  cols = 20;
  screen = ctui_screen_create(rows, cols);
  CTUI_WIDGET cw =
      ctui_widget_make(0, 0, 0, 0, &wl, ctui_wm_winlist_render, fill_layout);
  CTUI_WIDGET *cws[] = {&cw};
  ctui_app_init(&app, cws, 1, rows, cols);
  ctui_app_render(&app, screen);
  u = &wl.under;
  const CTUI_CELL *z = &screen->cells[1 * cols + 1];
  CTUI_TEST_ASSERT(
      u->nput == 2 && u->put[0].row == 2 && u->put[0].col == 1 &&
          u->put[0].cols == cols && u->put[0].rows == 3 && u->put[1].row == 2 &&
          u->put[1].col == 2 && u->put[1].cols == cols - 2,
      "a list box under the list, the bar within it (%d)", u->nput);
  CTUI_TEST_ASSERT(
      ctui_test_row_contains(screen, 0, "windows  3") && z->ch == 'z' &&
          z->color_mode == CTUI_COLOR_MODE_RGB_FG &&
          z->bg == CTUI_COLOR_DEFAULT &&
          screen->cells[1 * cols + cols - 1].bg != CTUI_COLOR_CYAN &&
          screen->cells[2 * cols + 1].fg == CTUI_COLOR_BLUE,
      "the lines a column in, the active one's text in "
      "accent_text, minimized still dim");
  wl.buttons = 0;
  ctui_app_render(&app, screen);
  CTUI_TEST_ASSERT(u->nput == 0 &&
                       screen->cells[1 * cols + cols - 1].bg == CTUI_COLOR_CYAN,
                   "\"buttons\": false: the plain list");
  wl.buttons = 1;
  wl.list_box = 0; /* in a well already */
  ctui_app_render(&app, screen);
  CTUI_TEST_ASSERT(u->nput == 1 && u->put[0].row == 2 && u->put[0].col == 1 &&
                       u->put[0].cols == cols &&
                       screen->cells[1 * cols].ch == 'z',
                   "in a well: the bar alone across, no box, no inset");
  wl.list_box = 1;
  ctui_app_free(&app);
  ctui_screen_free(screen);
  drawn_end();
  ctui_drawn_under_clear(&wl.under);
  ctui_drawn_under_clear(&row.under);
  ctui_wm_winlist_clear(&row);

  /* --- the terminal zone --- */
  static const char *TABS =
      "[{\"tab\":3,\"title\":\"zsh\",\"depth\":0,\"panes\":1,\"active\":"
      "false},{\"group\":5,\"name\":\"work\",\"depth\":0,\"folded\":false,"
      "\"count\":2},{\"tab\":4,\"title\":\"vim\",\"depth\":1,\"panes\":1,"
      "\"active\":false},{\"tab\":6,\"title\":\"main\",\"depth\":1,"
      "\"panes\":2,\"folded\":false,\"active\":true},{\"tab\":6,\"window\":7,"
      "\"title\":\"nvim\",\"depth\":2,\"active\":false},{\"tab\":6,"
      "\"window\":8,\"title\":\"logs\",\"depth\":2,\"active\":true}]";
  CTUI_TEST_ASSERT(
      ctui_wm_windows_set_terminal(&k, "DP-1/main", "vim", TABS, 1) &&
          k.term_focused && strcmp(k.active, "{a}") == 0,
      "the terminal takes the focus, the active window is remembered");
  CTUI_BUF tb = {0};
  ctui_wm_windows_json(&k, &tb);
  CTUI_TEST_ASSERT(strstr(tb.s, "\"active\":\"\"") &&
                       strstr(tb.s, "\"terminal\":{\"zone\":\"DP-1/main\","
                                    "\"focused\":true,\"title\":\"vim\""),
                   "the snapshot: no active window, the terminal focused");
  free(tb.s);
  event(&k, "{\"ev\":\"keyboard\",\"id\":\"layer\"}");
  CTUI_TEST_ASSERT(
      !ctui_wm_windows_set_terminal(&k, "DP-1/main", "vim", TABS, 0) &&
          k.term_focused,
      "the keyboard moving on from the terminal to a bar doesn't give it "
      "back");
  event(&k, "{\"ev\":\"keyboard\",\"id\":\"window\"}");
  CTUI_TEST_ASSERT(
      ctui_wm_windows_set_terminal(&k, "DP-1/main", "vim", TABS, 0) &&
          !k.term_focused &&
          ctui_wm_windows_set_terminal(&k, "DP-1/main", "vim", TABS, 1) &&
          k.term_focused,
      "to a window it does (a strip's late focused:true, after the "
      "window's \"active\", is undone by its false)");
  CTUI_WM_WINLIST kl = ctui_wm_winlist_make(0);
  load(&k, &kl);
  CTUI_TEST_ASSERT(kl.kitty_count == 7 && kl.term_focused && !*kl.active,
                   "the widget: the part's title and six lines");
  int krows = 11, kcols = 24;
  CTUI_SCREEN *kscreen = ctui_screen_create(krows, kcols);
  CTUI_WIDGET kw_ =
      ctui_widget_make(0, 0, 0, 0, &kl, ctui_wm_winlist_render, fill_layout);
  CTUI_WIDGET *kwidgets[] = {&kw_};
  CTUI_APP kapp;
  ctui_app_init(&kapp, kwidgets, 1, krows, kcols);
  ctui_app_render(&kapp, kscreen);
  CTUI_TEST_ASSERT(
      ctui_test_row_contains(kscreen, 4, "kitties  3") &&
          ctui_test_row_contains(kscreen, 5, " zsh") &&
          ctui_test_row_contains(kscreen, 6, " \xe2\x96\xbe work") &&
          ctui_test_row_contains(kscreen, 7, "   vim") &&
          ctui_test_row_contains(kscreen, 8, "   \xe2\x96\xbe main") &&
          ctui_test_row_contains(kscreen, 9, "     nvim") &&
          ctui_test_row_contains(kscreen, 10, "     logs"),
      "under the windows: kitties, a group and a split tab as headers, "
      "their tabs and panes indented");
  CTUI_TEST_ASSERT(
      kscreen->cells[10 * kcols + kcols - 1].bg == CTUI_COLOR_CYAN &&
          kscreen->cells[8 * kcols + kcols - 1].bg != CTUI_COLOR_CYAN &&
          kscreen->cells[8 * kcols + 3].fg == CTUI_COLOR_BLUE &&
          kscreen->cells[1 * kcols + kcols - 1].bg != CTUI_COLOR_CYAN,
      "the terminal focused: its pane lit (the header as a group's), no "
      "window");
  CTUI_TEST_ASSERT(ctui_wm_winlist_click(&kl, 10, 5, 0, cmd, sizeof cmd) &&
                       strstr(cmd, "\"id\":\"terminal\",\"tab\":6,"
                                   "\"window\":8"),
                   "a click on a pane goes there");
  CTUI_TEST_ASSERT(ctui_wm_winlist_click(&kl, 7, 5, 0, cmd, sizeof cmd) &&
                       strstr(cmd, "\"tab\":4,\"window\":0"),
                   "a click on a tab goes there");
  CTUI_TEST_ASSERT(ctui_wm_winlist_click(&kl, 4, 0, 0, cmd, sizeof cmd) &&
                       strstr(cmd, "\"tab\":0"),
                   "on the title: to the terminal as it is");
  CTUI_TEST_ASSERT(ctui_wm_windows_set_active(&k, "{a}") && !k.term_focused,
                   "the same window active again takes the focus back");
  load(&k, &kl);
  ctui_app_render(&kapp, kscreen);
  CTUI_TEST_ASSERT(
      kscreen->cells[10 * kcols + kcols - 1].bg == CTUI_COLOR_WHITE &&
          kscreen->cells[1 * kcols + kcols - 1].bg == CTUI_COLOR_CYAN,
      "the window focused: it's lit, the pane idle");
  ctui_wm_windows_set_terminal(
      &k, "DP-1/main", "main",
      "[{\"tab\":6,\"title\":\"main\",\"depth\":0,\"panes\":2,"
      "\"folded\":true,\"active\":true},{\"tab\":6,\"window\":8,\"title\":"
      "\"logs\",\"depth\":1,\"active\":true}]",
      0);
  load(&k, &kl);
  ctui_app_render(&kapp, kscreen);
  CTUI_TEST_ASSERT(
      ctui_test_row_contains(kscreen, 5, " \xe2\x96\xb8 main (2)") &&
          kscreen->cells[5 * kcols + kcols - 1].bg != CTUI_COLOR_WHITE &&
          ctui_test_row_contains(kscreen, 6, "   logs") &&
          kscreen->cells[6 * kcols + kcols - 1].bg == CTUI_COLOR_WHITE,
      "a folded split tab: the header, the pane you're in below it");
  CTUI_TEST_ASSERT(ctui_wm_winlist_click(&kl, 5, 3, 0, cmd, sizeof cmd) &&
                       strstr(cmd, "\"tab\":6,\"window\":0,\"group\":0"),
                   "a split header: to its tab");
  kl.screen = "HDMI-A-1";
  load(&k, &kl);
  CTUI_TEST_ASSERT(kl.kitty_count == 0, "another screen's terminal: not shown");
  kl.screen = NULL;
  kl.kitties = 0;
  load(&k, &kl);
  CTUI_TEST_ASSERT(kl.kitty_count == 0, "\"kitties\": false hides it");
  ctui_app_free(&kapp);
  ctui_screen_free(kscreen);
  ctui_wm_winlist_clear(&kl);
  char *tpick[] = {"{a}", "terminal"};
  tb = (CTUI_BUF){0};
  ctui_wm_windows_json_pick(&k, tpick, 2, "terminal", &tb);
  CTUI_TEST_ASSERT(strstr(tb.s, "{\"id\":\"terminal\",\"caption\":\"main\","
                                "\"class\":\"kitty\"") &&
                       strstr(tb.s, "\"output\":\"DP-1\""),
                   "Alt+Tab's list: the terminal as a window");
  free(tb.s);
  CTUI_TEST_ASSERT(ctui_wm_windows_set_terminal(&k, NULL, NULL, NULL, 0) &&
                       !k.term_zone,
                   "forgotten");

  /* --- removal, reset --- */
  g_changes = 0;
  CTUI_TEST_ASSERT(event(&k, "{\"ev\":\"remove\",\"id\":\"{a}\"}") &&
                       k.count == 3 && strcmp(k.windows[0].id, "{b}") == 0,
                   "remove keeps the order of the rest");
  CTUI_TEST_ASSERT(event(&k, "{\"ev\":\"reset\"}") && k.count == 0 &&
                       !k.active && k.desktop,
                   "reset drops windows and active, keeps the desktop");
  ctui_wm_winlist_clear(&wl);
  ctui_wm_windows_free(&k);
  CTUI_TEST_ASSERT(k.count == 0 && k.windows == NULL && kw.queued == 0,
                   "free resets the store and the queue");
  return ctui_test_summary();
}
