/* strdup() is POSIX, not C11 */
#define _POSIX_C_SOURCE 200809L

/* The tray menu: the tree (menu.c) without a bus and its JSON as the hub
 * sends it, and the popup (widgets/menuview.c) loading, navigating and
 * rendering that JSON. Reading GetLayout and the Event/AboutToShow calls
 * are covered by the private-bus run with tools/sni_item.py --menu (see
 * HISTORY.md). */
#include "look/icon.h"
#include "services/menu.h"
#include "widgets/menuview.h"

#include "drawn_fixture.h"

#include "ctui.h"
#include "ctui_test.h"

#include <stdlib.h>
#include <string.h>

static void fill_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  self->w = comp->cols;
  self->h = comp->rows;
}

static CTUI_WM_MENU_NODE *item(CTUI_WM_MENU_NODE *parent, int id,
                               const char *label) {
  CTUI_WM_MENU_NODE *node = ctui_wm_menu_node_add(parent, id);
  node->label = ctui_wm_menu_label(label);
  return node;
}

/* Open | --- | [x] Check | Disabled | Hidden | More > (Sub, Deeper >
 * (Bottom)) | Quit */
static void build(CTUI_WM_MENU *menu) {
  *menu = (CTUI_WM_MENU){
      .open = 1, .gen = 7, .up = 1, .anchor_y = 1224, .cell_h = 20};
  menu->key = strdup(":1.5/StatusNotifierItem");
  menu->title = strdup("Fake");
  item(&menu->root, 1, "_Open");
  ctui_wm_menu_node_add(&menu->root, 2)->separator = 1;
  CTUI_WM_MENU_NODE *check = item(&menu->root, 3, "_Check");

  check->toggle = CTUI_WM_MENU_TOGGLE_CHECK;
  check->state = 1;
  item(&menu->root, 4, "Disabled")->enabled = 0;
  item(&menu->root, 5, "Hidden with a very long label")->visible = 0;
  CTUI_WM_MENU_NODE *more = item(&menu->root, 6, "_More");

  more->submenu = 1;
  item(more, 10, "Sub");
  CTUI_WM_MENU_NODE *deeper = item(more, 11, "Deeper");

  deeper->submenu = 1;
  item(deeper, 12, "Bottom");
  item(&menu->root, 9, "_Quit");
}

static void test_tree(void) {
  char *line = ctui_wm_menu_label("_Save __as__ x_");
  CTUI_TEST_ASSERT(strcmp(line, "Save _as_ x") == 0,
                   "mnemonic markers go, doubled underscores stay single");
  free(line);

  CTUI_WM_MENU menu;
  build(&menu);
  CTUI_TEST_ASSERT(ctui_wm_menu_node_find(&menu.root, 12) &&
                       strcmp(ctui_wm_menu_node_find(&menu.root, 12)->label,
                              "Bottom") == 0 &&
                       !ctui_wm_menu_node_find(&menu.root, 99),
                   "find walks the whole tree");

  int cols;
  int lines;
  ctui_wm_menu_size(&menu, &cols, &lines);
  CTUI_TEST_ASSERT(cols == 8 + 8 && lines == 6,
                   "size: the widest visible label (\"Disabled\"; hidden "
                   "ones don't count) plus room for marks, top-level rows");

  CTUI_BUF buf = {0};
  ctui_wm_menu_json(&menu, &buf);
  CTUI_TEST_ASSERT(
      !strstr(buf.s, "Hidden") && strstr(buf.s, "\"gen\":7") &&
          strstr(buf.s, "\"toggle\":\"check\",\"state\":1") &&
          strstr(buf.s, "\"label\":\"Bottom\"") &&
          strstr(buf.s, "\"up\":true,\"anchor_y\":1224,\"cell_h\":20"),
      "JSON: hidden items left out, toggles, nested submenus, "
      "placement");
  free(buf.s);
  ctui_wm_menu_free(&menu);
  CTUI_TEST_ASSERT(!menu.open && !menu.root.count && !menu.key,
                   "free drops the tree");
}

/* the menu's JSON into a popup */
static void load(CTUI_WM_MENUVIEW *view, const CTUI_WM_MENU *menu) {
  CTUI_BUF buf = {0};
  ctui_wm_menu_json(menu, &buf);
  char err[128] = "";
  CTUI_JSON *msg = ctui_json_parse(buf.s, err, sizeof err);

  CTUI_TEST_ASSERT(msg && ctui_wm_menuview_load(view, msg),
                   "popup takes the menu JSON");
  ctui_json_free(msg);
  free(buf.s);
}

static void test_popup(void) {
  CTUI_WM_MENU menu;
  build(&menu);

  CTUI_WM_MENUVIEW view = ctui_wm_menuview_make();
  load(&view, &menu);
  CTUI_TEST_ASSERT(view.open && view.gen == 7 && view.up && view.cell_h == 20 &&
                       ctui_wm_menuview_rows(&view) == 6,
                   "state and top-level rows");

  ctui_wm_menuview_move(&view, 1);
  CTUI_TEST_ASSERT(view.sel == 0, "down from nothing: the first item");
  ctui_wm_menuview_move(&view, 1);
  CTUI_TEST_ASSERT(view.sel == 2, "down skips the separator");
  ctui_wm_menuview_move(&view, 1);
  CTUI_TEST_ASSERT(view.sel == 4, "...and the disabled item");
  ctui_wm_menuview_move(&view, 1);
  ctui_wm_menuview_move(&view, 1);
  CTUI_TEST_ASSERT(view.sel == 5, "stops at the last one");

  char cmd[256];
  CTUI_TEST_ASSERT(!ctui_wm_menuview_activate(&view, 3, cmd, sizeof cmd) &&
                       !ctui_wm_menuview_activate(&view, 1, cmd, sizeof cmd),
                   "disabled items and separators do nothing");
  CTUI_TEST_ASSERT(ctui_wm_menuview_activate(&view, 2, cmd, sizeof cmd) &&
                       strcmp(cmd, "{\"cmd\":\"menu\",\"action\":\"click\","
                                   "\"gen\":7,\"id\":3}") == 0,
                   "an item: click command with the menu's gen");

  CTUI_TEST_ASSERT(ctui_wm_menuview_activate(&view, 4, cmd, sizeof cmd) &&
                       strstr(cmd, "\"action\":\"show\"") &&
                       strstr(cmd, "\"id\":6") && view.depth == 1 &&
                       ctui_wm_menuview_rows(&view) == 3 && view.sel == 1,
                   "a submenu: entered (back row + 2), 'show' sent, first "
                   "item selected");
  ctui_wm_menuview_activate(&view, 2, cmd, sizeof cmd);
  CTUI_TEST_ASSERT(view.depth == 2 && ctui_wm_menuview_rows(&view) == 2,
                   "two levels deep");

  int rows = 3;
  int cols = 20;
  CTUI_SCREEN *screen = ctui_screen_create(rows, cols);
  CTUI_WIDGET widget =
      ctui_widget_make(0, 0, 0, 0, &view, ctui_wm_menuview_render, fill_layout);
  CTUI_WIDGET *widgets[] = {&widget};
  CTUI_APP app;
  ctui_app_init(&app, widgets, 1, rows, cols);
  ctui_app_render(&app, screen);
  CTUI_TEST_ASSERT(ctui_test_row_contains(screen, 0, "Deeper") &&
                       ctui_test_row_contains(screen, 1, "Bottom"),
                   "renders the back row, then the level's items");

  CTUI_TEST_ASSERT(!ctui_wm_menuview_activate(&view, 0, cmd, sizeof cmd) &&
                       view.depth == 1 && view.sel == 2,
                   "the back row goes up, onto the submenu we left");
  ctui_wm_menuview_back(&view);
  CTUI_TEST_ASSERT(view.depth == 0 && view.sel == 4 &&
                       !ctui_wm_menuview_back(&view),
                   "back to the top, onto 'More'; no further");

  ctui_app_render(&app, screen);
  CTUI_TEST_ASSERT(ctui_test_row_contains(screen, 0, "Open") &&
                       ctui_test_row_contains(screen, 2, "[x] Check"),
                   "top level with toggle marks");
  drawn_begin();
  ctui_app_render(&app, screen);
  CTUI_TEST_ASSERT(drawn_at(screen, 2, 1, 2) &&
                       ctui_test_cell(screen, 2, 5) == 'C' &&
                       !ctui_test_row_contains(screen, 2, "[x]"),
                   "in a look: a drawn check box, the label where it was");
  CTUI_TEST_ASSERT(
      view.under.nput == 1 && view.under.put[0].row == 2 &&
          view.under.put[0].col == 2 && view.under.put[0].cols == cols - 2 &&
          ctui_test_cell(screen, 1, 3) == ' ',
      "the separator an etched groove, no line of text (%d)", view.under.nput);
  int was = view.sel;

  view.sel = 0;
  ctui_app_render(&app, screen);
  const CTUI_CELL *cell = &screen->cells[5]; /* past the toggles column */

  CTUI_TEST_ASSERT(view.under.nput == 2 && view.under.put[0].row == 1 &&
                       view.under.put[0].cols == cols && cell->ch == 'O' &&
                       cell->color_mode == CTUI_COLOR_MODE_RGB_FG &&
                       cell->fg_r == 0xff && cell->bg == CTUI_COLOR_DEFAULT,
                   "the selected row on the accent bar, its text in "
                   "accent_text over the default bg");
  /* in "More": the way back's ◀, "Deeper"'s ▶ on the selection */
  view.path[0] = 6;
  view.depth = 1;
  view.sel = 2;
  ctui_app_render(&app, screen);
  const CTUI_DRAWN_PUT *drawn_put = view.under.put;

  CTUI_TEST_ASSERT(view.under.nput == 3 && drawn_put[0].row == 1 &&
                       drawn_put[0].col == 1 && drawn_put[0].cols == 3 &&
                       drawn_put[1].row == 3 && drawn_put[1].col == cols - 2 &&
                       drawn_put[1].cols == 3 && drawn_put[2].row == 3 &&
                       drawn_put[2].col == 1 && drawn_put[2].cols == cols - 3,
                   "drawn arrows: ◀ at the left, ▶ at the right beside the "
                   "bar (%d)",
                   view.under.nput);
  CTUI_TEST_ASSERT(ctui_test_cell(screen, 0, 3) == 'M' &&
                       !ctui_test_row_contains(screen, 0, "\xe2\x80\xb9") &&
                       !ctui_test_row_contains(screen, 2, "\xe2\x80\xba") &&
                       ctui_test_row_contains(screen, 2, "Deeper"),
                   "no text arrows; the way back's label where it was");
  view.depth = 0;
  view.sel = was;
  drawn_end();
  ctui_drawn_under_clear(&view.under);

  /* the app drops the submenu we're in */
  view.path[0] = 6;
  view.depth = 1;
  CTUI_WM_MENU_NODE *more = ctui_wm_menu_node_find(&menu.root, 6);

  ctui_wm_menu_node_clear(more);
  more->label = strdup("More");
  load(&view, &menu);
  CTUI_TEST_ASSERT(view.depth == 0, "a submenu that's gone: back to the top");

  menu.gen = 8;
  load(&view, &menu);
  CTUI_TEST_ASSERT(!view.open, "another menu (new gen) closes this popup");

  ctui_app_free(&app);
  ctui_screen_free(screen);
  ctui_wm_menuview_clear(&view);
  ctui_wm_menu_free(&menu);
}

/* icon-name / icon-data: a column of icons in front of the labels */
static void test_icons(void) {
  CTUI_WM_MENU menu;
  build(&menu);

  int plain;
  int cols;
  int lines;
  ctui_wm_menu_size(&menu, &plain, &lines);

  CTUI_WM_MENU_NODE *open = ctui_wm_menu_node_find(&menu.root, 1);
  open->icon_name = strdup("document-open");
  CTUI_TEST_ASSERT(ctui_wm_menu_has_icons(&menu.root), "an icon name counts");
  ctui_wm_menu_size(&menu, &cols, &lines);
  CTUI_TEST_ASSERT(cols == plain + 3, "the popup is 3 columns wider for them");
  CTUI_BUF buf = {0};

  ctui_wm_menu_json(&menu, &buf);
  CTUI_TEST_ASSERT(!strstr(buf.s, "\"icon\""),
                   "no icon until its PNG is known");
  free(buf.s);
  open->icon_path = strdup("");
  CTUI_TEST_ASSERT(!ctui_wm_menu_has_icons(&menu.root),
                   "looked up and found nothing: no icon column");
  free(open->icon_path);
  open->icon_path = strdup("/cache/open.png");
  buf = (CTUI_BUF){0};
  ctui_wm_menu_json(&menu, &buf);
  CTUI_TEST_ASSERT(strstr(buf.s, "\"icon\":\"/cache/open.png\""),
                   "the PNG goes out with the entry");
  free(buf.s);

  CTUI_WM_MENUVIEW view = ctui_wm_menuview_make();
  load(&view, &menu);
  ctui_icon_enable(1);
  int rows = 3;
  cols = 24;
  CTUI_SCREEN *screen = ctui_screen_create(rows, cols);
  CTUI_WIDGET widget =
      ctui_widget_make(0, 0, 0, 0, &view, ctui_wm_menuview_render, fill_layout);
  CTUI_WIDGET *widgets[] = {&widget};
  CTUI_APP app;
  ctui_app_init(&app, widgets, 1, rows, cols);
  ctui_app_render(&app, screen);
  const CTUI_CELL *row0 = &screen->cells[0];

  CTUI_TEST_ASSERT(row0[5].ch == CTUI_GFX_KITTY_PLACEHOLDER &&
                       row0[6].ch == CTUI_GFX_KITTY_PLACEHOLDER &&
                       ctui_test_row_contains(screen, 0, "Open") &&
                       ctui_test_row_contains(screen, 2, "[x]    Check"),
                   "the icon after the toggle column; others keep its room");
  ctui_app_free(&app);
  ctui_screen_free(screen);
  ctui_icon_enable(0);
  ctui_icon_reset();
  ctui_wm_menuview_clear(&view);
  ctui_wm_menu_free(&menu);
}

static int g_clicked, g_changes;
static void on_clicked(CTUI_WM_MENU *menu, int id, void *userdata) {
  (void)menu;
  (void)userdata;
  g_clicked = id;
}
static void on_changed(CTUI_WM_MENU *menu, void *userdata) {
  (void)menu;
  (void)userdata;
  g_changes++;
}

/* a local menu (the tasks row's): no bus, clicks go to a callback */
static void test_local(void) {
  CTUI_WM_MENU menu = {.clicked = on_clicked, .changed = on_changed};
  CTUI_WM_MENU_NODE *root = ctui_wm_menu_open_local(&menu, "task:{a}", "Zen");

  ctui_wm_menu_node_add(root, 1)->label = strdup("New window");
  ctui_wm_menu_node_add(root, 99)->separator = 1;
  ctui_wm_menu_node_add(root, 3)->label = strdup("Close");
  CTUI_TEST_ASSERT(menu.open && !menu.loaded && g_changes == 0,
                   "a local menu isn't shown until it's filled in");
  ctui_wm_menu_loaded(&menu);
  CTUI_BUF buf = {0};

  ctui_wm_menu_json(&menu, &buf);
  CTUI_TEST_ASSERT(menu.loaded && g_changes == 1 &&
                       strstr(buf.s, "\"title\":\"Zen\"") &&
                       strstr(buf.s, "\"label\":\"New window\""),
                   "loaded: it goes out like an app's menu");
  free(buf.s);
  CTUI_TEST_ASSERT(ctui_wm_menu_click(&menu, 99) == -1 && g_clicked == 0,
                   "a separator isn't clickable");
  CTUI_TEST_ASSERT(ctui_wm_menu_click(&menu, 3) == 0 && g_clicked == 3 &&
                       !menu.open,
                   "a click reaches the callback and closes the menu");
  ctui_wm_menu_free(&menu);
}

int main(void) {
  ctui_log_init(E_WRN | E_ERR);
  test_tree();
  test_popup();
  test_icons();
  test_local();
  ctui_log_shutdown();

  return ctui_test_summary();
}
