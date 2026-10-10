/* The tray store (tray.c) without a bus, its JSON as the hub sends it,
 * and the tray widget (widgets/traybar.c) rendering and hit-testing that
 * JSON. The bus side (host + fallback watcher) and the item's dbusmenu
 * (menu.c) against tools/sni_item.py on a private bus (tests/bus_fake.h). */
/* strdup(), mkdtemp(), kill() are POSIX, not C11 */
#define _DEFAULT_SOURCE

#include "services/menu.h"
#include "services/tray.h"
#include "widgets/traybar.h"

#include "ctui.h"
#include "ctui_test.h"

#include "bus_fake.h"
#include "drawn_fixture.h"

#include <stdlib.h>
#include <string.h>

static void fill_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  self->w = comp->cols;
  self->h = comp->rows;
}

static void load(const CTUI_WM_TRAY *t, CTUI_WM_TRAYBAR *tb) {
  CTUI_BUF b = {0};
  ctui_wm_tray_json(t, &b);
  char err[128] = "";
  CTUI_JSON *msg = ctui_json_parse(b.s, err, sizeof err);
  CTUI_TEST_ASSERT(msg && !strchr(b.s, '\n'),
                   "tray JSON parses and is one line");
  CTUI_TEST_ASSERT(ctui_wm_traybar_load(tb, msg), "widget takes the snapshot");
  ctui_json_free(msg);
  free(b.s);
}

/* --- the bus side: tools/sni_item.py, its menu --- */

static char g_json[8192], g_menu_json[8192];
static CTUI_WM_MENU g_menu;

static void bus_changed(CTUI_WM_TRAY *t, void *userdata) {
  (void)userdata;
  CTUI_BUF out = {0};
  ctui_wm_tray_json(t, &out);
  snprintf(g_json, sizeof g_json, "%s", out.s);
  free(out.s);
}

static void menu_changed(CTUI_WM_MENU *m, void *userdata) {
  (void)userdata;
  CTUI_BUF out = {0};
  ctui_wm_menu_json(m, &out);
  snprintf(g_menu_json, sizeof g_menu_json, "%s", out.s);
  free(out.s);
}

/* what the supervisor does: the item's menu opened */
static void bus_menu(CTUI_WM_TRAY *t, CTUI_WM_TRAY_ITEM *item, void *userdata) {
  (void)userdata;
  ctui_wm_menu_open(&g_menu, t->bus, item->key, item->title, item->service,
                    item->menu);
}

static int json_has(void *text) { return strstr(g_json, text) != NULL; }

static int has_not(void *text) { return !strstr(g_json, text); }

static int menu_has(void *text) { return strstr(g_menu_json, text) != NULL; }

static const char *key_of(const CTUI_WM_TRAY *t, const char *title) {
  for (int i = 0; i < t->count; i++) {
    if (t->items[i].title && strstr(t->items[i].title, title)) {
      return t->items[i].key;
    }
  }
  return "";
}

static void test_bus(void) {
  BUS_FAKE f;
  if (bus_fake_open(&f) != 0) {
    return;
  }
  CTUI_WM_TRAY t;
  ctui_wm_tray_init(&t);
  t.changed = bus_changed;
  t.menu = bus_menu;
  g_menu.changed = menu_changed;
  CTUI_TEST_ASSERT(ctui_wm_tray_bus(&t, f.bus) == 0, "the host on the bus");
  bus_fake_settle(&f, 50);
  CTUI_TEST_ASSERT(t.watching, "nobody else: we're the watcher too");
  bus_fake_run(&f, "sni_item", NULL, "--menu", "--title", "Fake", NULL);
  CTUI_TEST_ASSERT(bus_fake_logged(&f, "sni_item", "registered", 5000) &&
                       bus_fake_until(&f, json_has, "\"title\":\"Fake\"", 3000),
                   "an item registered with our watcher, read (%s)", g_json);
  CTUI_TEST_ASSERT(strstr(g_json, "\"id\":\"fake-item\"") &&
                       strstr(g_json, "\"status\":\"Active\"") &&
                       strstr(g_json, "\"menu\":true"),
                   "its properties, and a menu");
  bus_fake_run(&f, "sni_item:steam", NULL, "--title", "Steam", "--id", "steam",
               "--no-activate", "--register-by-name", "--menu", NULL);
  CTUI_TEST_ASSERT(
      bus_fake_logged(&f, "sni_item:steam", "registered", 5000) &&
          bus_fake_until(&f, json_has, "\"title\":\"Steam\"", 3000),
      "one registered by its name");

  bus_fake_signal(&f, "sni_item", SIGUSR1);
  CTUI_TEST_ASSERT(bus_fake_until(&f, json_has, "\"title\":\"Fake #1\"", 3000),
                   "NewTitle: read again");
  bus_fake_signal(&f, "sni_item", SIGUSR2);
  CTUI_TEST_ASSERT(bus_fake_until(&f, json_has, "\"NeedsAttention\"", 3000),
                   "NewStatus");
  char key[256];
  snprintf(key, sizeof key, "%s", key_of(&t, "Fake"));
  CTUI_TEST_ASSERT(
      ctui_wm_tray_action(&t, key, "activate", 0) == 0 &&
          bus_fake_logged(&f, "sni_item", "Activate 0 0", 3000) &&
          ctui_wm_tray_action(&t, key, "secondary", 0) == 0 &&
          bus_fake_logged(&f, "sni_item", "SecondaryActivate", 3000) &&
          ctui_wm_tray_action(&t, key, "scroll", -240) == 0 &&
          bus_fake_logged(&f, "sni_item", "Scroll -240 vertical", 3000),
      "clicks and the wheel reach the item");
  CTUI_TEST_ASSERT(ctui_wm_tray_action(&t, key, "poke", 0) == -1 &&
                       ctui_wm_tray_action(&t, "nobody/x", "activate", 0) == -1,
                   "an unknown action or item: refused");

  /* its menu: opened on a right-click, clicked, grown, closed */
  CTUI_TEST_ASSERT(
      ctui_wm_tray_action(&t, key, "context", 0) == 0 &&
          bus_fake_until(&f, menu_has, "\"label\":\"Bottom\"", 3000),
      "context: its menu read, submenus too (%s)", g_menu_json);
  CTUI_TEST_ASSERT(strstr(g_menu_json, "\"open\":true") &&
                       strstr(g_menu_json, "\"label\":\"Open window\"") &&
                       strstr(g_menu_json, "\"separator\":true") &&
                       strstr(g_menu_json, "\"toggle\":\"radio\"") &&
                       !strstr(g_menu_json, "Hidden"),
                   "labels, a separator, toggles; hidden ones left out");
  CTUI_TEST_ASSERT(ctui_wm_menu_show(&g_menu, 7) == 0 &&
                       bus_fake_logged(&f, "sni_item", "AboutToShow 7", 3000),
                   "a submenu shown: the app told");
  bus_fake_signal(&f, "sni_item", SIGHUP);
  CTUI_TEST_ASSERT(bus_fake_until(&f, menu_has, "\"label\":\"Added 14\"", 3000),
                   "LayoutUpdated: read again");
  CTUI_TEST_ASSERT(ctui_wm_menu_click(&g_menu, 6) == -1,
                   "a disabled item can't be clicked");
  CTUI_TEST_ASSERT(ctui_wm_menu_click(&g_menu, 3) == 0 &&
                       bus_fake_logged(&f, "sni_item",
                                       "Event 3 clicked 'Show _hidden'",
                                       3000) &&
                       !g_menu.open,
                   "a click: the app told, the menu closed");
  CTUI_TEST_ASSERT(
      ctui_wm_tray_action(&t, key_of(&t, "Steam"), "activate", 0) == 0 &&
          bus_fake_logged(&f, "sni_item:steam", "GetLayout", 3000) &&
          g_menu.open && strstr(g_menu.title, "Steam"),
      "an item without Activate (libayatana): its menu instead");

  kill(bus_fake_pid(&f, "sni_item"), SIGTERM);
  CTUI_TEST_ASSERT(bus_fake_until(&f, has_not, "Fake #1", 3000) &&
                       strstr(g_json, "Steam"),
                   "an item gone: dropped, the other stays");
  ctui_wm_menu_free(&g_menu);
  ctui_wm_tray_free(&t);
  bus_fake_close(&f);
}

int main(void) {
  ctui_log_init(E_ALL);

  /* --- keys --- */
  char *service, *path;
  ctui_wm_tray_split_key(":1.85/org/ayatana/NotificationItem/steam", &service,
                         &path);
  CTUI_TEST_ASSERT(strcmp(service, ":1.85") == 0 &&
                       strcmp(path, "/org/ayatana/NotificationItem/steam") == 0,
                   "key splits at the first slash");
  free(service);
  free(path);
  ctui_wm_tray_split_key("org.kde.StatusNotifierItem-12-1", &service, &path);
  CTUI_TEST_ASSERT(strcmp(service, "org.kde.StatusNotifierItem-12-1") == 0 &&
                       strcmp(path, "/StatusNotifierItem") == 0,
                   "a bare service gets the default path");
  free(service);
  free(path);

  /* M9: kded6's items are well-known names, their signals come from the
   * owner's unique name */
  CTUI_WM_TRAY kt;
  ctui_wm_tray_init(&kt);
  CTUI_WM_TRAY_ITEM *kde =
      ctui_wm_tray_add(&kt, "org.kde.StatusNotifierItem-12-1");
  CTUI_TEST_ASSERT(!ctui_wm_tray_item_sent(kde, ":1.42", "/StatusNotifierItem"),
                   "a well-known item: its owner unknown, no match");
  kde->owner = strdup(":1.42");
  CTUI_TEST_ASSERT(
      ctui_wm_tray_item_sent(kde, ":1.42", "/StatusNotifierItem") &&
          !ctui_wm_tray_item_sent(kde, ":1.43", "/StatusNotifierItem") &&
          !ctui_wm_tray_item_sent(kde, ":1.42", "/Other"),
      "... then its owner's signals are its own, on its path");
  CTUI_WM_TRAY_ITEM *uq = ctui_wm_tray_add(&kt, ":1.85/StatusNotifierItem");
  CTUI_TEST_ASSERT(ctui_wm_tray_item_sent(uq, ":1.85", "/StatusNotifierItem"),
                   "a unique-name item matches by its service");
  ctui_wm_tray_free(&kt);

  /* --- the store --- */
  CTUI_WM_TRAY t;
  ctui_wm_tray_init(&t);
  CTUI_WM_TRAY_ITEM *fw = ctui_wm_tray_add(&t, ":1.85/StatusNotifierItem");
  ctui_wm_tray_set(fw, "Title", "Firewall \"public\"");
  ctui_wm_tray_set(fw, "Id", "firewall-applet");
  ctui_wm_tray_set(fw, "Status", "Active");
  ctui_wm_tray_set(fw, "Menu", "/MenuBar");
  ctui_wm_tray_set(fw, "WindowId", "ignored");
  fw->loaded = 1;
  CTUI_WM_TRAY_ITEM *steam =
      ctui_wm_tray_add(&t, ":1.100/org/ayatana/NotificationItem/steam");
  ctui_wm_tray_set(steam, "Id", "steam");
  ctui_wm_tray_set(steam, "Status", "NeedsAttention");
  ctui_wm_tray_set(steam, "Menu", "/NO_DBUSMENU");
  steam->loaded = 1;
  CTUI_WM_TRAY_ITEM *hid = ctui_wm_tray_add(&t, ":1.7/StatusNotifierItem");
  ctui_wm_tray_set(hid, "Title", "Mic");
  ctui_wm_tray_set(hid, "Status", "Passive");
  hid->loaded = 1;
  ctui_wm_tray_add(&t, ":1.9/StatusNotifierItem"); /* never loaded */
  CTUI_TEST_ASSERT(t.count == 4 &&
                       ctui_wm_tray_add(&t, ":1.85/StatusNotifierItem") ==
                           &t.items[0] &&
                       t.count == 4,
                   "adding a known key returns it");
  CTUI_TEST_ASSERT(strcmp(t.items[1].service, ":1.100") == 0,
                   "items know their service");

  CTUI_BUF b = {0};
  ctui_wm_tray_json(&t, &b);
  CTUI_TEST_ASSERT(strstr(b.s, "\"title\":\"Firewall \\\"public\\\"\"") &&
                       strstr(b.s, "\"menu\":true") && !strstr(b.s, ":1.9/") &&
                       !strstr(b.s, "ignored"),
                   "JSON: quoted strings, menu flag, unloaded items left out");
  const char *steam_at = strstr(b.s, "steam\"");
  CTUI_TEST_ASSERT(steam_at && strstr(steam_at, "\"menu\":false"),
                   "/NO_DBUSMENU means no menu");
  free(b.s);

  /* --- the widget --- */
  CTUI_WM_TRAYBAR tb = ctui_wm_traybar_make();
  tb.max_width = 8;
  load(&t, &tb);
  CTUI_TEST_ASSERT(tb.count == 3 && strcmp(tb.items[1].label, "steam") == 0 &&
                       tb.items[1].attention && tb.items[2].passive,
                   "labels fall back to the id; status flags");

  int rows = 1, cols = 30;
  CTUI_SCREEN *screen = ctui_screen_create(rows, cols);
  CTUI_WIDGET w =
      ctui_widget_make(0, 0, 0, 0, &tb, ctui_wm_traybar_render, fill_layout);
  CTUI_WIDGET *widgets[] = {&w};
  CTUI_APP app;
  ctui_app_init(&app, widgets, 1, rows, cols);
  ctui_app_render(&app, screen);
  CTUI_TEST_ASSERT(ctui_test_row_contains(screen, 0, "Firewal… steam") &&
                       !ctui_test_row_contains(screen, 0, "Mic"),
                   "titles cut to max_width with \"…\", passive hidden");
  CTUI_TEST_ASSERT(screen->cells[9].fg == CTUI_COLOR_RED,
                   "attention in attention_fg");

  char cmd[256];
  CTUI_TEST_ASSERT(
      ctui_wm_traybar_click(&tb, 3, CTUI_MOUSE_PRESS, 0, cmd, sizeof cmd) &&
          strcmp(cmd, "{\"cmd\":\"tray\",\"key\":\":1.85/"
                      "StatusNotifierItem\",\"action\":"
                      "\"activate\",\"delta\":0}") == 0,
      "left click activates");
  CTUI_TEST_ASSERT(
      ctui_wm_traybar_click(&tb, 10, CTUI_MOUSE_PRESS, 2, cmd, sizeof cmd) &&
          strstr(cmd, "steam") && strstr(cmd, "\"action\":\"context\""),
      "right click asks for the context menu");
  CTUI_TEST_ASSERT(ctui_wm_traybar_click(&tb, 10, CTUI_MOUSE_SCROLL_DOWN, -1,
                                         cmd, sizeof cmd) &&
                       strstr(cmd, "\"action\":\"scroll\",\"delta\":-120"),
                   "wheel scrolls");
  CTUI_TEST_ASSERT(
      !ctui_wm_traybar_click(&tb, 8, CTUI_MOUSE_PRESS, 0, cmd, sizeof cmd),
      "the gap between items isn't clickable");

  tb.show_passive = 1;
  tb.align_right = 1;
  ctui_app_render(&app, screen);
  CTUI_TEST_ASSERT(ctui_test_row_contains(screen, 0, "Firewal… steam Mic") &&
                       ctui_test_cell(screen, 0, cols - 1) == 'c',
                   "passive shown on request, right aligned");

  /* in a look: 95's tray, the items in a sunken well a column wider each
   * side */
  drawn_begin();
  ctui_app_render(&app, screen);
  const CTUI_DRAWN_UNDER *u = &tb.under;
  CTUI_TEST_ASSERT(
      u->nput == 1 && u->put[0].col == 11 && u->put[0].cols == 20 &&
          ctui_test_cell(screen, 0, cols - 2) == 'c' &&
          ctui_wm_traybar_click(&tb, 26, CTUI_MOUSE_PRESS, 0, cmd, sizeof cmd),
      "a well under the items and a column each side, the "
      "items in from the edge, hits where they are (%d)",
      u->nput);
  tb.well = 0;
  ctui_app_render(&app, screen);
  CTUI_TEST_ASSERT(u->nput == 0 && ctui_test_cell(screen, 0, cols - 1) == 'c',
                   "\"well\": false: the items bare at the edge");
  tb.well = 1;
  drawn_end();
  ctui_drawn_under_clear(&tb.under);

  char err[128] = "";
  CTUI_JSON *labels = ctui_json_parse(
      "{\"steam\": \"St\", \"firewall-applet\": \"\"}", err, sizeof err);
  tb.labels = labels;
  load(&t, &tb);
  CTUI_TEST_ASSERT(tb.count == 2 && strcmp(tb.items[0].label, "St") == 0,
                   "labels rename by id, \"\" hides");
  tb.labels = NULL;
  ctui_json_free(labels);
  ctui_app_free(&app);
  ctui_screen_free(screen);

  /* --- removal --- */
  CTUI_TEST_ASSERT(ctui_wm_tray_remove(&t, ":1.100/org/ayatana/"
                                           "NotificationItem/steam") == 0 &&
                       t.count == 3 && ctui_wm_tray_remove(&t, "nope") == -1,
                   "remove by key");
  ctui_wm_traybar_clear(&tb);
  ctui_wm_tray_free(&t);
  CTUI_TEST_ASSERT(t.count == 0 && t.items == NULL, "free resets the store");
  test_bus();
  return ctui_test_summary();
}
