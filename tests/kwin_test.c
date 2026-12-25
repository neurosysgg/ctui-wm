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
static void count_change(CTUI_WM_WINDOWS *windows, void *userdata) {
  (void)windows;
  (void)userdata;
  g_changes++;
}

static void fill_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  self->w = comp->cols;
  self->h = comp->rows;
}

static int event(CTUI_WM_WINDOWS *windows, const char *json) {
  char err[128] = "";
  CTUI_JSON *event_json = ctui_json_parse(json, err, sizeof err);
  int changed = ctui_wm_windows_event(windows, event_json);

  ctui_json_free(event_json);
  return changed;
}

static void load(const CTUI_WM_WINDOWS *windows, CTUI_WM_WINLIST *winlist) {
  CTUI_BUF buf = {0};
  ctui_wm_windows_json(windows, &buf);
  char err[128] = "";
  CTUI_JSON *msg = ctui_json_parse(buf.s, err, sizeof err);

  CTUI_TEST_ASSERT(msg && !strchr(buf.s, '\n'),
                   "windows JSON parses and is one line");
  CTUI_TEST_ASSERT(ctui_wm_winlist_load(winlist, msg),
                   "widget takes the snapshot");
  ctui_json_free(msg);
  free(buf.s);
}

int main(void) {
  ctui_log_init(E_ALL);

  /* --- the store --- */
  CTUI_WM_WINDOWS other_windows;
  CTUI_WM_KWIN kwin;

  ctui_wm_windows_init(&other_windows);
  ctui_wm_kwin_attach(&kwin, &other_windows);
  other_windows.changed = count_change;
  event(&other_windows, "{\"ev\":\"reset\"}");
  CTUI_TEST_ASSERT(g_changes == 0, "reset of an empty store changes nothing");
  CTUI_TEST_ASSERT(
      event(&other_windows,
            "{\"ev\":\"window\",\"id\":\"{a}\",\"caption\":\"zsh — "
            "kitty\",\"class\":\"kitty\",\"app\":\"kitty\",\"output\":"
            "\"DP-1\",\"desktops\":[\"d1\"],\"minimized\":false,\"pid\":"
            "10}") &&
          event(&other_windows,
                "{\"ev\":\"window\",\"id\":\"{b}\",\"caption\":\"Zen\","
                "\"class\":\"zen\",\"output\":\"HDMI-A-1\",\"desktops\":"
                "[\"d1\"],\"minimized\":true}") &&
          event(&other_windows,
                "{\"ev\":\"window\",\"id\":\"{c}\",\"caption\":\"\","
                "\"class\":\"steam\",\"output\":\"DP-1\",\"desktops\":[]"
                "}") &&
          event(&other_windows,
                "{\"ev\":\"window\",\"id\":\"{d}\",\"caption\":\"other "
                "desk\",\"output\":\"DP-1\",\"desktops\":[\"d2\"]}") &&
          other_windows.count == 4 && g_changes == 4,
      "windows get added, each a change");
  CTUI_TEST_ASSERT(
      !event(&other_windows,
             "{\"ev\":\"window\",\"id\":\"{b}\",\"caption\":\"Zen\","
             "\"class\":\"zen\",\"output\":\"HDMI-A-1\",\"desktops\":"
             "[\"d1\"],\"minimized\":true}") &&
          g_changes == 4,
      "an identical update is no change");
  CTUI_TEST_ASSERT(
      event(&other_windows,
            "{\"ev\":\"window\",\"id\":\"{b}\",\"caption\":\"Zen 2\","
            "\"class\":\"zen\",\"output\":\"HDMI-A-1\",\"desktops\":"
            "[\"d1\"],\"minimized\":true}") &&
          strcmp(ctui_wm_windows_find(&other_windows, "{b}")->caption,
                 "Zen 2") == 0 &&
          other_windows.windows[1].id ==
              ctui_wm_windows_find(&other_windows, "{b}")->id,
      "an update changes the window in place");
  CTUI_TEST_ASSERT(
      event(&other_windows, "{\"ev\":\"active\",\"id\":\"{a}\"}") &&
          event(&other_windows, "{\"ev\":\"desktop\",\"id\":\"d1\"}") &&
          !event(&other_windows, "{\"ev\":\"desktop\",\"id\":\"d1\"}"),
      "active window and desktop");
  CTUI_TEST_ASSERT(
      !event(&other_windows, "{\"ev\":\"remove\",\"id\":\"{zz}\"}") &&
          !event(&other_windows, "{\"ev\":\"window\"}") &&
          !event(&other_windows, "{\"ev\":\"bogus\",\"id\":\"x\"}"),
      "unknown ids, missing ids and unknown events are no-ops");
  CTUI_TEST_ASSERT(ctui_wm_windows_find(&other_windows, "{c}")->desktop_count ==
                           0 &&
                       ctui_wm_windows_find(&other_windows, "{a}")->pid == 10,
                   "desktops and pid kept");

  CTUI_BUF buf = {0};
  ctui_wm_windows_json(&other_windows, &buf);
  CTUI_TEST_ASSERT(
      strstr(buf.s, "\"caption\":\"zsh \\u2014 kitty\"") &&
          strstr(buf.s, "\"desktops\":[\"d1\"],\"minimized\":true") &&
          strstr(buf.s, "\"active\":\"{a}\",\"desktop\":\"d1\"}"),
      "JSON: ASCII-escaped captions, desktops, active/desktop");
  free(buf.s);
  buf = (CTUI_BUF){0};
  char *pick[] = {"{c}", "{gone}", "{a}"};
  ctui_wm_windows_json_pick(&other_windows, pick, 3, "{c}", &buf);
  char *c_at = strstr(buf.s, "\"id\":\"{c}\"");
  char *a_at = strstr(buf.s, "\"id\":\"{a}\"");

  CTUI_TEST_ASSERT(c_at && a_at && c_at < a_at && !strstr(buf.s, "{b}") &&
                       !strstr(buf.s, "{gone}") &&
                       strstr(buf.s, "\"active\":\"{c}\"") &&
                       !strstr(buf.s, "},]"),
                   "a pick: those windows in that order, unknown ids left "
                   "out, the given one active");
  free(buf.s);

  /* --- commands --- */
  char *line;
  CTUI_TEST_ASSERT(
      ctui_wm_windows_command(&other_windows, "toggle", "{a}") == 0 &&
          ctui_wm_windows_command(&other_windows, "close", "{b}") == 0 &&
          kwin.queued == 2,
      "commands queue while nobody polls");
  line = kwin.queue[0];
  CTUI_TEST_ASSERT(strcmp(line, "{\"action\":\"toggle\",\"id\":\"{a}\"}") == 0,
                   "a command is a JSON line for the script");
  CTUI_TEST_ASSERT(
      ctui_wm_windows_command(&other_windows, "explode", "{a}") == -1 &&
          ctui_wm_windows_command(&other_windows, "close", "{nope}") == -1 &&
          kwin.queued == 2,
      "unknown actions and windows are refused");
  CTUI_TEST_ASSERT(ctui_wm_windows_next_ms(&other_windows, 0) == -1,
                   "no poll pending, no deadline");

  /* --- the script --- */
  buf = (CTUI_BUF){0};
  ctui_wm_kwin_script(&buf, ":1.42");
  CTUI_TEST_ASSERT(strstr(buf.s, "const SVC = \":1.42\"") &&
                       strstr(buf.s, "\"/org/ctuiwm/KWin\"") &&
                       strstr(buf.s, "\"Poll\"") && !strstr(buf.s, "%s"),
                   "script calls back to the given name");
  free(buf.s);

  /* --- the widget --- */
  CTUI_WM_WINLIST winlist = ctui_wm_winlist_make(0);
  load(&other_windows, &winlist);
  CTUI_TEST_ASSERT(winlist.count == 3 &&
                       strcmp(winlist.items[2].caption, "steam") == 0,
                   "current desktop only, class stands in for no caption");
  winlist.all_desktops = 1;
  load(&other_windows, &winlist);
  CTUI_TEST_ASSERT(winlist.count == 4, "all desktops on request");
  winlist.all_desktops = 0;
  winlist.screen = "DP-1";
  load(&other_windows, &winlist);
  CTUI_TEST_ASSERT(winlist.count == 2 &&
                       strcmp(winlist.items[0].id, "{a}") == 0,
                   "screen filter");
  winlist.screen = NULL;
  load(&other_windows, &winlist);

  int rows = 3;
  int cols = 20;
  CTUI_SCREEN *screen = ctui_screen_create(rows, cols);
  CTUI_WIDGET widget = ctui_widget_make(0, 0, 0, 0, &winlist,
                                        ctui_wm_winlist_render, fill_layout);
  CTUI_WIDGET *widgets[] = {&widget};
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
  CTUI_TEST_ASSERT(winlist.bar_col == cols - 1 &&
                       ctui_test_cell(screen, 1, cols - 1) == 0x2503 &&
                       screen->cells[1 * cols + cols - 1].bg != CTUI_COLOR_CYAN,
                   "three for two rows: a scrollbar in the last column, the "
                   "highlight beside it");

  char cmd[256];
  CTUI_TEST_ASSERT(ctui_wm_winlist_click(&winlist, 1, 0, 0, cmd, sizeof cmd) &&
                       strcmp(cmd, "{\"cmd\":\"window\",\"action\":"
                                   "\"toggle\",\"id\":\"{a}\"}") == 0,
                   "left click toggles");
  CTUI_TEST_ASSERT(ctui_wm_winlist_click(&winlist, 2, 0, 1, cmd, sizeof cmd) &&
                       strstr(cmd, "\"close\"") && strstr(cmd, "{b}"),
                   "middle click closes");
  CTUI_TEST_ASSERT(!ctui_wm_winlist_click(&winlist, 0, 0, 0, cmd, sizeof cmd),
                   "the title isn't clickable");

  CTUI_TEST_ASSERT(ctui_wm_winlist_scroll(&winlist, 5) && winlist.first == 1 &&
                       !ctui_wm_winlist_scroll(&winlist, 1),
                   "scrolling stops with the last item at the bottom");
  ctui_app_render(&app, screen);
  CTUI_TEST_ASSERT(
      ctui_test_row_contains(screen, 2, "steam") &&
          ctui_wm_winlist_click(&winlist, 1, 0, 2, cmd, sizeof cmd) &&
          strstr(cmd, "\"menu\"") && strstr(cmd, "{b}") &&
          strstr(cmd, "\"launcher\":false") && !strstr(cmd, "\"zone\""),
      "scrolled rows hit the right window, right = the menu");
  winlist.zone = "DP-1/widgets";
  winlist.cols = 40;
  winlist.lines = 20;
  CTUI_TEST_ASSERT(ctui_wm_winlist_click(&winlist, 1, 3, 2, cmd, sizeof cmd) &&
                       strstr(cmd, "\"zone\":\"DP-1/widgets\"") &&
                       strstr(cmd, "\"row\":1,\"cols\":40,\"rows\":20"),
                   "the menu request says where the click was");
  winlist.zone = NULL;

  winlist.title = "";
  winlist.first = 0;
  ctui_app_render(&app, screen);
  CTUI_TEST_ASSERT(
      ctui_test_row_contains(screen, 0, "zsh") &&
          ctui_wm_winlist_click(&winlist, 0, 0, 0, cmd, sizeof cmd) &&
          strstr(cmd, "{a}"),
      "no title row with title \"\"");
  winlist.max_width = 3;
  ctui_app_render(&app, screen);
  CTUI_TEST_ASSERT(ctui_test_row_contains(screen, 0, "zs…") &&
                       !ctui_test_row_contains(screen, 0, "zsh") &&
                       screen->cells[cols - 1].bg == CTUI_COLOR_CYAN,
                   "max_width cuts the label with \"…\", the highlight "
                   "still spans");
  winlist.max_width = 0;
  winlist.use_class = 1;
  ctui_app_render(&app, screen);
  CTUI_TEST_ASSERT(ctui_test_row_contains(screen, 0, "kitty") &&
                       !ctui_test_row_contains(screen, 0, "zsh") &&
                       ctui_test_row_contains(screen, 1, "zen"),
                   "label \"class\" lists classes");
  winlist.use_class = 0;
  winlist.title = "windows";
  winlist.follow = 1;
  char *was_active = winlist.active;

  winlist.active = winlist.items[2].id;
  ctui_app_render(&app, screen);
  CTUI_TEST_ASSERT(winlist.first == 1 &&
                       ctui_test_row_contains(screen, 2, "steam") &&
                       screen->cells[2 * cols + cols - 2].bg == CTUI_COLOR_CYAN,
                   "follow: the list scrolls the active window into view");
  winlist.active = winlist.items[0].id;
  ctui_app_render(&app, screen);
  CTUI_TEST_ASSERT(winlist.first == 0, "... back up too");
  winlist.active = was_active;
  winlist.follow = 0;
  winlist.title = "";
  winlist.use_class = 1;
  winlist.use_class = 0;
  winlist.icon_only = 1;
  ctui_app_render(&app, screen);
  CTUI_TEST_ASSERT(ctui_test_row_contains(screen, 0, "kitty"),
                   "label \"icon\" without icons falls back to the class");
  winlist.icon_only = 0;
  ctui_app_free(&app);
  ctui_screen_free(screen);

  /* --- row mode ("tasks") --- */
  CTUI_WM_WINLIST row = ctui_wm_winlist_make(1);
  load(&other_windows, &row);
  rows = 1;
  cols = 30;
  screen = ctui_screen_create(rows, cols);
  widget =
      ctui_widget_make(0, 0, 0, 0, &row, ctui_wm_winlist_render, fill_layout);
  widgets[0] = &widget;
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
  load(&other_windows, &row);
  ctui_app_render(&app, screen);
  CTUI_TEST_ASSERT(ctui_test_row_contains(screen, 0, " ki…   zen   st… "),
                   "labels by class, cut to max_width with \"…\"");
  row.use_class = 0;
  row.max_width = 5;
  load(&other_windows, &row);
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
  const CTUI_DRAWN_UNDER *drawn_under = &row.under;

  /* 3 windows in 60 columns: (61 / 3) - 1 apart, 17 inside 1-col margins */
  CTUI_TEST_ASSERT(
      drawn_under->nput == 3 && drawn_under->put[0].col == 1 &&
          drawn_under->put[0].cols == 19 && drawn_under->put[1].col == 21 &&
          drawn_under->put[2].col == 41 && drawn_under->put[2].cols == 19,
      "a button under each window, all as wide, a column apart "
      "(%d)",
      drawn_under->nput);
  CTUI_TEST_ASSERT(drawn_under->nput == 3 &&
                       drawn_under->put[0].id != drawn_under->put[1].id &&
                       drawn_under->put[1].id == drawn_under->put[2].id,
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
  CTUI_TEST_ASSERT(drawn_under->nput == 0 &&
                       screen->cells[0].bg == CTUI_COLOR_CYAN,
                   "\"buttons\": false keeps the labels");
  row.buttons = 1;
  ctui_app_free(&app);
  ctui_screen_free(screen);

  /* column mode in a look: a list box under the title, the active window
   * on the accent bar within its edges */
  winlist.first = 0;
  winlist.title = "windows";
  rows = 4; /* all three fit: no scrollbar */
  cols = 20;
  screen = ctui_screen_create(rows, cols);
  CTUI_WIDGET list_widget = ctui_widget_make(
      0, 0, 0, 0, &winlist, ctui_wm_winlist_render, fill_layout);
  CTUI_WIDGET *cws[] = {&list_widget};

  ctui_app_init(&app, cws, 1, rows, cols);
  ctui_app_render(&app, screen);
  drawn_under = &winlist.under;
  const CTUI_CELL *z = &screen->cells[1 * cols + 1];

  CTUI_TEST_ASSERT(
      drawn_under->nput == 2 && drawn_under->put[0].row == 2 &&
          drawn_under->put[0].col == 1 && drawn_under->put[0].cols == cols &&
          drawn_under->put[0].rows == 3 && drawn_under->put[1].row == 2 &&
          drawn_under->put[1].col == 2 && drawn_under->put[1].cols == cols - 2,
      "a list box under the list, the bar within it (%d)", drawn_under->nput);
  CTUI_TEST_ASSERT(
      ctui_test_row_contains(screen, 0, "windows  3") && z->ch == 'z' &&
          z->color_mode == CTUI_COLOR_MODE_RGB_FG &&
          z->bg == CTUI_COLOR_DEFAULT &&
          screen->cells[1 * cols + cols - 1].bg != CTUI_COLOR_CYAN &&
          screen->cells[2 * cols + 1].fg == CTUI_COLOR_BLUE,
      "the lines a column in, the active one's text in "
      "accent_text, minimized still dim");
  winlist.buttons = 0;
  ctui_app_render(&app, screen);
  CTUI_TEST_ASSERT(drawn_under->nput == 0 &&
                       screen->cells[1 * cols + cols - 1].bg == CTUI_COLOR_CYAN,
                   "\"buttons\": false: the plain list");
  winlist.buttons = 1;
  winlist.list_box = 0; /* in a well already */
  ctui_app_render(&app, screen);
  CTUI_TEST_ASSERT(drawn_under->nput == 1 && drawn_under->put[0].row == 2 &&
                       drawn_under->put[0].col == 1 &&
                       drawn_under->put[0].cols == cols &&
                       screen->cells[1 * cols].ch == 'z',
                   "in a well: the bar alone across, no box, no inset");
  winlist.list_box = 1;
  ctui_app_free(&app);
  ctui_screen_free(screen);
  drawn_end();
  ctui_drawn_under_clear(&winlist.under);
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
      ctui_wm_windows_set_terminal(&other_windows, "DP-1/main", "vim", TABS,
                                   1) &&
          other_windows.term_focused &&
          strcmp(other_windows.active, "{a}") == 0,
      "the terminal takes the focus, the active window is remembered");
  CTUI_BUF table_buf = {0};

  ctui_wm_windows_json(&other_windows, &table_buf);
  CTUI_TEST_ASSERT(strstr(table_buf.s, "\"active\":\"\"") &&
                       strstr(table_buf.s,
                              "\"terminal\":{\"zone\":\"DP-1/main\","
                              "\"focused\":true,\"title\":\"vim\""),
                   "the snapshot: no active window, the terminal focused");
  free(table_buf.s);
  event(&other_windows, "{\"ev\":\"keyboard\",\"id\":\"layer\"}");
  CTUI_TEST_ASSERT(
      !ctui_wm_windows_set_terminal(&other_windows, "DP-1/main", "vim", TABS,
                                    0) &&
          other_windows.term_focused,
      "the keyboard moving on from the terminal to a bar doesn't give it "
      "back");
  event(&other_windows, "{\"ev\":\"keyboard\",\"id\":\"window\"}");
  CTUI_TEST_ASSERT(
      ctui_wm_windows_set_terminal(&other_windows, "DP-1/main", "vim", TABS,
                                   0) &&
          !other_windows.term_focused &&
          ctui_wm_windows_set_terminal(&other_windows, "DP-1/main", "vim", TABS,
                                       1) &&
          other_windows.term_focused,
      "to a window it does (a strip's late focused:true, after the "
      "window's \"active\", is undone by its false)");
  CTUI_WM_WINLIST kwin_list = ctui_wm_winlist_make(0);

  load(&other_windows, &kwin_list);
  CTUI_TEST_ASSERT(kwin_list.kitty_count == 7 && kwin_list.term_focused &&
                       !*kwin_list.active,
                   "the widget: the part's title and six lines");
  int krows = 11;
  int kcols = 24;
  CTUI_SCREEN *kscreen = ctui_screen_create(krows, kcols);
  CTUI_WIDGET kw_ = ctui_widget_make(0, 0, 0, 0, &kwin_list,
                                     ctui_wm_winlist_render, fill_layout);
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
  CTUI_TEST_ASSERT(
      ctui_wm_winlist_click(&kwin_list, 10, 5, 0, cmd, sizeof cmd) &&
          strstr(cmd, "\"id\":\"terminal\",\"tab\":6,"
                      "\"window\":8"),
      "a click on a pane goes there");
  CTUI_TEST_ASSERT(
      ctui_wm_winlist_click(&kwin_list, 7, 5, 0, cmd, sizeof cmd) &&
          strstr(cmd, "\"tab\":4,\"window\":0"),
      "a click on a tab goes there");
  CTUI_TEST_ASSERT(
      ctui_wm_winlist_click(&kwin_list, 4, 0, 0, cmd, sizeof cmd) &&
          strstr(cmd, "\"tab\":0"),
      "on the title: to the terminal as it is");
  CTUI_TEST_ASSERT(ctui_wm_windows_set_active(&other_windows, "{a}") &&
                       !other_windows.term_focused,
                   "the same window active again takes the focus back");
  load(&other_windows, &kwin_list);
  ctui_app_render(&kapp, kscreen);
  CTUI_TEST_ASSERT(
      kscreen->cells[10 * kcols + kcols - 1].bg == CTUI_COLOR_WHITE &&
          kscreen->cells[1 * kcols + kcols - 1].bg == CTUI_COLOR_CYAN,
      "the window focused: it's lit, the pane idle");
  ctui_wm_windows_set_terminal(
      &other_windows, "DP-1/main", "main",
      "[{\"tab\":6,\"title\":\"main\",\"depth\":0,\"panes\":2,"
      "\"folded\":true,\"active\":true},{\"tab\":6,\"window\":8,\"title\":"
      "\"logs\",\"depth\":1,\"active\":true}]",
      0);
  load(&other_windows, &kwin_list);
  ctui_app_render(&kapp, kscreen);
  CTUI_TEST_ASSERT(
      ctui_test_row_contains(kscreen, 5, " \xe2\x96\xb8 main (2)") &&
          kscreen->cells[5 * kcols + kcols - 1].bg != CTUI_COLOR_WHITE &&
          ctui_test_row_contains(kscreen, 6, "   logs") &&
          kscreen->cells[6 * kcols + kcols - 1].bg == CTUI_COLOR_WHITE,
      "a folded split tab: the header, the pane you're in below it");
  CTUI_TEST_ASSERT(
      ctui_wm_winlist_click(&kwin_list, 5, 3, 0, cmd, sizeof cmd) &&
          strstr(cmd, "\"tab\":6,\"window\":0,\"group\":0"),
      "a split header: to its tab");
  kwin_list.screen = "HDMI-A-1";
  load(&other_windows, &kwin_list);
  CTUI_TEST_ASSERT(kwin_list.kitty_count == 0,
                   "another screen's terminal: not shown");
  kwin_list.screen = NULL;
  kwin_list.kitties = 0;
  load(&other_windows, &kwin_list);
  CTUI_TEST_ASSERT(kwin_list.kitty_count == 0, "\"kitties\": false hides it");
  ctui_app_free(&kapp);
  ctui_screen_free(kscreen);
  ctui_wm_winlist_clear(&kwin_list);
  char *tpick[] = {"{a}", "terminal"};

  table_buf = (CTUI_BUF){0};
  ctui_wm_windows_json_pick(&other_windows, tpick, 2, "terminal", &table_buf);
  CTUI_TEST_ASSERT(strstr(table_buf.s,
                          "{\"id\":\"terminal\",\"caption\":\"main\","
                          "\"class\":\"kitty\"") &&
                       strstr(table_buf.s, "\"output\":\"DP-1\""),
                   "Alt+Tab's list: the terminal as a window");
  free(table_buf.s);
  CTUI_TEST_ASSERT(
      ctui_wm_windows_set_terminal(&other_windows, NULL, NULL, NULL, 0) &&
          !other_windows.term_zone,
      "forgotten");

  /* --- removal, reset --- */
  g_changes = 0;
  CTUI_TEST_ASSERT(
      event(&other_windows, "{\"ev\":\"remove\",\"id\":\"{a}\"}") &&
          other_windows.count == 3 &&
          strcmp(other_windows.windows[0].id, "{b}") == 0,
      "remove keeps the order of the rest");
  CTUI_TEST_ASSERT(event(&other_windows, "{\"ev\":\"reset\"}") &&
                       other_windows.count == 0 && !other_windows.active &&
                       other_windows.desktop,
                   "reset drops windows and active, keeps the desktop");
  ctui_wm_winlist_clear(&winlist);
  ctui_wm_windows_free(&other_windows);
  CTUI_TEST_ASSERT(other_windows.count == 0 && other_windows.windows == NULL &&
                       kwin.queued == 0,
                   "free resets the store and the queue");

  return ctui_test_summary();
}
