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

static void load(const CTUI_WM_TRAY *tray, CTUI_WM_TRAYBAR *traybar) {
  CTUI_BUF buf = {0};
  ctui_wm_tray_json(tray, &buf);
  char err[128] = "";
  CTUI_JSON *msg = ctui_json_parse(buf.s, err, sizeof err);

  CTUI_TEST_ASSERT(msg && !strchr(buf.s, '\n'),
                   "tray JSON parses and is one line");
  CTUI_TEST_ASSERT(ctui_wm_traybar_load(traybar, msg),
                   "widget takes the snapshot");
  ctui_json_free(msg);
  free(buf.s);
}

/* --- the bus side: tools/sni_item.py, its menu --- */

static char g_json[8192], g_menu_json[8192];
static CTUI_WM_MENU g_menu;

static void bus_changed(CTUI_WM_TRAY *tray, void *userdata) {
  (void)userdata;
  CTUI_BUF out = {0};

  ctui_wm_tray_json(tray, &out);
  snprintf(g_json, sizeof g_json, "%s", out.s);
  free(out.s);
}

static void menu_changed(CTUI_WM_MENU *menu, void *userdata) {
  (void)userdata;
  CTUI_BUF out = {0};

  ctui_wm_menu_json(menu, &out);
  snprintf(g_menu_json, sizeof g_menu_json, "%s", out.s);
  free(out.s);
}

/* what the supervisor does: the item's menu opened */
static void bus_menu(CTUI_WM_TRAY *tray, CTUI_WM_TRAY_ITEM *item,
                     void *userdata) {
  (void)userdata;
  ctui_wm_menu_open(&g_menu, tray->bus, item->key, item->title, item->service,
                    item->menu);
}

static int json_has(void *text) { return strstr(g_json, text) != NULL; }

static int has_not(void *text) { return !strstr(g_json, text); }

static int menu_has(void *text) { return strstr(g_menu_json, text) != NULL; }

static const char *key_of(const CTUI_WM_TRAY *tray, const char *title) {
  for (int i = 0; i < tray->count; i++) {
    if (tray->items[i].title && strstr(tray->items[i].title, title)) {
      return tray->items[i].key;
    }
  }

  return "";
}

static void test_bus(void) {
  BUS_FAKE fake;
  if (bus_fake_open(&fake) != 0) {
    return;
  }

  CTUI_WM_TRAY tray;
  ctui_wm_tray_init(&tray);
  tray.changed = bus_changed;
  tray.menu = bus_menu;
  g_menu.changed = menu_changed;
  CTUI_TEST_ASSERT(ctui_wm_tray_bus(&tray, fake.bus) == 0,
                   "the host on the bus");
  bus_fake_settle(&fake, 50);
  CTUI_TEST_ASSERT(tray.watching, "nobody else: we're the watcher too");
  bus_fake_run(&fake, "sni_item", NULL, "--menu", "--title", "Fake", NULL);
  CTUI_TEST_ASSERT(
      bus_fake_logged(&fake, "sni_item", "registered", 5000) &&
          bus_fake_until(&fake, json_has, "\"title\":\"Fake\"", 3000),
      "an item registered with our watcher, read (%s)", g_json);
  CTUI_TEST_ASSERT(strstr(g_json, "\"id\":\"fake-item\"") &&
                       strstr(g_json, "\"status\":\"Active\"") &&
                       strstr(g_json, "\"menu\":true"),
                   "its properties, and a menu");
  bus_fake_run(&fake, "sni_item:steam", NULL, "--title", "Steam", "--id",
               "steam", "--no-activate", "--register-by-name", "--menu", NULL);
  CTUI_TEST_ASSERT(
      bus_fake_logged(&fake, "sni_item:steam", "registered", 5000) &&
          bus_fake_until(&fake, json_has, "\"title\":\"Steam\"", 3000),
      "one registered by its name");

  bus_fake_signal(&fake, "sni_item", SIGUSR1);
  CTUI_TEST_ASSERT(
      bus_fake_until(&fake, json_has, "\"title\":\"Fake #1\"", 3000),
      "NewTitle: read again");
  bus_fake_signal(&fake, "sni_item", SIGUSR2);
  CTUI_TEST_ASSERT(bus_fake_until(&fake, json_has, "\"NeedsAttention\"", 3000),
                   "NewStatus");
  char key[256];

  snprintf(key, sizeof key, "%s", key_of(&tray, "Fake"));
  CTUI_TEST_ASSERT(
      ctui_wm_tray_action(&tray, key, "activate", 0) == 0 &&
          bus_fake_logged(&fake, "sni_item", "Activate 0 0", 3000) &&
          ctui_wm_tray_action(&tray, key, "secondary", 0) == 0 &&
          bus_fake_logged(&fake, "sni_item", "SecondaryActivate", 3000) &&
          ctui_wm_tray_action(&tray, key, "scroll", -240) == 0 &&
          bus_fake_logged(&fake, "sni_item", "Scroll -240 vertical", 3000),
      "clicks and the wheel reach the item");
  CTUI_TEST_ASSERT(ctui_wm_tray_action(&tray, key, "poke", 0) == -1 &&
                       ctui_wm_tray_action(&tray, "nobody/x", "activate", 0) ==
                           -1,
                   "an unknown action or item: refused");

  /* its menu: opened on a right-click, clicked, grown, closed */
  CTUI_TEST_ASSERT(
      ctui_wm_tray_action(&tray, key, "context", 0) == 0 &&
          bus_fake_until(&fake, menu_has, "\"label\":\"Bottom\"", 3000),
      "context: its menu read, submenus too (%s)", g_menu_json);
  CTUI_TEST_ASSERT(strstr(g_menu_json, "\"open\":true") &&
                       strstr(g_menu_json, "\"label\":\"Open window\"") &&
                       strstr(g_menu_json, "\"separator\":true") &&
                       strstr(g_menu_json, "\"toggle\":\"radio\"") &&
                       !strstr(g_menu_json, "Hidden"),
                   "labels, a separator, toggles; hidden ones left out");
  CTUI_TEST_ASSERT(
      ctui_wm_menu_show(&g_menu, 7) == 0 &&
          bus_fake_logged(&fake, "sni_item", "AboutToShow 7", 3000),
      "a submenu shown: the app told");
  bus_fake_signal(&fake, "sni_item", SIGHUP);
  CTUI_TEST_ASSERT(
      bus_fake_until(&fake, menu_has, "\"label\":\"Added 14\"", 3000),
      "LayoutUpdated: read again");
  CTUI_TEST_ASSERT(ctui_wm_menu_click(&g_menu, 6) == -1,
                   "a disabled item can't be clicked");
  CTUI_TEST_ASSERT(ctui_wm_menu_click(&g_menu, 3) == 0 &&
                       bus_fake_logged(&fake, "sni_item",
                                       "Event 3 clicked 'Show _hidden'",
                                       3000) &&
                       !g_menu.open,
                   "a click: the app told, the menu closed");
  CTUI_TEST_ASSERT(
      ctui_wm_tray_action(&tray, key_of(&tray, "Steam"), "activate", 0) == 0 &&
          bus_fake_logged(&fake, "sni_item:steam", "GetLayout", 3000) &&
          g_menu.open && strstr(g_menu.title, "Steam"),
      "an item without Activate (libayatana): its menu instead");

  bus_fake_signal(&fake, "sni_item", SIGTERM);
  CTUI_TEST_ASSERT(bus_fake_until(&fake, has_not, "Fake #1", 3000) &&
                       strstr(g_json, "Steam"),
                   "an item gone: dropped, the other stays");
  ctui_wm_menu_free(&g_menu);
  ctui_wm_tray_free(&tray);
  bus_fake_close(&fake);
}

int main(void) {
  ctui_log_init(E_ALL);

  /* --- keys --- */
  char *service;
  char *path;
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
  CTUI_WM_TRAY kept_tray;
  ctui_wm_tray_init(&kept_tray);

  CTUI_WM_TRAY_ITEM *kde =
      ctui_wm_tray_add(&kept_tray, "org.kde.StatusNotifierItem-12-1");
  CTUI_TEST_ASSERT(!ctui_wm_tray_item_sent(kde, ":1.42", "/StatusNotifierItem"),
                   "a well-known item: its owner unknown, no match");
  kde->owner = strdup(":1.42");
  CTUI_TEST_ASSERT(
      ctui_wm_tray_item_sent(kde, ":1.42", "/StatusNotifierItem") &&
          !ctui_wm_tray_item_sent(kde, ":1.43", "/StatusNotifierItem") &&
          !ctui_wm_tray_item_sent(kde, ":1.42", "/Other"),
      "... then its owner's signals are its own, on its path");
  CTUI_WM_TRAY_ITEM *unique_item =
      ctui_wm_tray_add(&kept_tray, ":1.85/StatusNotifierItem");

  CTUI_TEST_ASSERT(
      ctui_wm_tray_item_sent(unique_item, ":1.85", "/StatusNotifierItem"),
      "a unique-name item matches by its service");
  ctui_wm_tray_free(&kept_tray);

  /* --- the store --- */
  CTUI_WM_TRAY tray;
  ctui_wm_tray_init(&tray);

  CTUI_WM_TRAY_ITEM *firewall_item =
      ctui_wm_tray_add(&tray, ":1.85/StatusNotifierItem");
  ctui_wm_tray_set(firewall_item, "Title", "Firewall \"public\"");
  ctui_wm_tray_set(firewall_item, "Id", "firewall-applet");
  ctui_wm_tray_set(firewall_item, "Status", "Active");
  ctui_wm_tray_set(firewall_item, "Menu", "/MenuBar");
  ctui_wm_tray_set(firewall_item, "WindowId", "ignored");
  firewall_item->loaded = 1;
  CTUI_WM_TRAY_ITEM *steam =
      ctui_wm_tray_add(&tray, ":1.100/org/ayatana/NotificationItem/steam");

  ctui_wm_tray_set(steam, "Id", "steam");
  ctui_wm_tray_set(steam, "Status", "NeedsAttention");
  ctui_wm_tray_set(steam, "Menu", "/NO_DBUSMENU");
  steam->loaded = 1;
  CTUI_WM_TRAY_ITEM *hid = ctui_wm_tray_add(&tray, ":1.7/StatusNotifierItem");

  ctui_wm_tray_set(hid, "Title", "Mic");
  ctui_wm_tray_set(hid, "Status", "Passive");
  hid->loaded = 1;
  ctui_wm_tray_add(&tray, ":1.9/StatusNotifierItem"); /* never loaded */
  CTUI_TEST_ASSERT(tray.count == 4 &&
                       ctui_wm_tray_add(&tray, ":1.85/StatusNotifierItem") ==
                           &tray.items[0] &&
                       tray.count == 4,
                   "adding a known key returns it");
  CTUI_TEST_ASSERT(strcmp(tray.items[1].service, ":1.100") == 0,
                   "items know their service");

  CTUI_BUF buf = {0};
  ctui_wm_tray_json(&tray, &buf);
  CTUI_TEST_ASSERT(strstr(buf.s, "\"title\":\"Firewall \\\"public\\\"\"") &&
                       strstr(buf.s, "\"menu\":true") &&
                       !strstr(buf.s, ":1.9/") && !strstr(buf.s, "ignored"),
                   "JSON: quoted strings, menu flag, unloaded items left out");
  const char *steam_at = strstr(buf.s, "steam\"");

  CTUI_TEST_ASSERT(steam_at && strstr(steam_at, "\"menu\":false"),
                   "/NO_DBUSMENU means no menu");
  free(buf.s);

  /* --- the widget --- */
  CTUI_WM_TRAYBAR traybar = ctui_wm_traybar_make();
  traybar.max_width = 8;
  load(&tray, &traybar);
  CTUI_TEST_ASSERT(traybar.count == 3 &&
                       strcmp(traybar.items[1].label, "steam") == 0 &&
                       traybar.items[1].attention && traybar.items[2].passive,
                   "labels fall back to the id; status flags");

  int rows = 1;
  int cols = 30;
  CTUI_SCREEN *screen = ctui_screen_create(rows, cols);
  CTUI_WIDGET widget = ctui_widget_make(0, 0, 0, 0, &traybar,
                                        ctui_wm_traybar_render, fill_layout);
  CTUI_WIDGET *widgets[] = {&widget};
  CTUI_APP app;
  ctui_app_init(&app, widgets, 1, rows, cols);
  ctui_app_render(&app, screen);
  CTUI_TEST_ASSERT(ctui_test_row_contains(screen, 0, "Firewal… steam") &&
                       !ctui_test_row_contains(screen, 0, "Mic"),
                   "titles cut to max_width with \"…\", passive hidden");
  CTUI_TEST_ASSERT(screen->cells[9].fg == CTUI_COLOR_RED,
                   "attention in attention_fg");

  char cmd[256];
  CTUI_TEST_ASSERT(ctui_wm_traybar_click(&traybar, 3, CTUI_MOUSE_PRESS, 0, cmd,
                                         sizeof cmd) &&
                       strcmp(cmd, "{\"cmd\":\"tray\",\"key\":\":1.85/"
                                   "StatusNotifierItem\",\"action\":"
                                   "\"activate\",\"delta\":0}") == 0,
                   "left click activates");
  CTUI_TEST_ASSERT(ctui_wm_traybar_click(&traybar, 10, CTUI_MOUSE_PRESS, 2, cmd,
                                         sizeof cmd) &&
                       strstr(cmd, "steam") &&
                       strstr(cmd, "\"action\":\"context\""),
                   "right click asks for the context menu");
  CTUI_TEST_ASSERT(ctui_wm_traybar_click(&traybar, 10, CTUI_MOUSE_SCROLL_DOWN,
                                         -1, cmd, sizeof cmd) &&
                       strstr(cmd, "\"action\":\"scroll\",\"delta\":-120"),
                   "wheel scrolls");
  CTUI_TEST_ASSERT(
      !ctui_wm_traybar_click(&traybar, 8, CTUI_MOUSE_PRESS, 0, cmd, sizeof cmd),
      "the gap between items isn't clickable");

  traybar.show_passive = 1;
  traybar.align_right = 1;
  ctui_app_render(&app, screen);
  CTUI_TEST_ASSERT(ctui_test_row_contains(screen, 0, "Firewal… steam Mic") &&
                       ctui_test_cell(screen, 0, cols - 1) == 'c',
                   "passive shown on request, right aligned");

  /* in a look: 95's tray, the items in a sunken well a column wider each
   * side */
  drawn_begin();
  ctui_app_render(&app, screen);
  const CTUI_DRAWN_UNDER *drawn_under = &traybar.under;

  CTUI_TEST_ASSERT(drawn_under->nput == 1 && drawn_under->put[0].col == 11 &&
                       drawn_under->put[0].cols == 20 &&
                       ctui_test_cell(screen, 0, cols - 2) == 'c' &&
                       ctui_wm_traybar_click(&traybar, 26, CTUI_MOUSE_PRESS, 0,
                                             cmd, sizeof cmd),
                   "a well under the items and a column each side, the "
                   "items in from the edge, hits where they are (%d)",
                   drawn_under->nput);
  traybar.well = 0;
  ctui_app_render(&app, screen);
  CTUI_TEST_ASSERT(drawn_under->nput == 0 &&
                       ctui_test_cell(screen, 0, cols - 1) == 'c',
                   "\"well\": false: the items bare at the edge");
  traybar.well = 1;
  drawn_end();
  ctui_drawn_under_clear(&traybar.under);

  char err[128] = "";
  CTUI_JSON *labels = ctui_json_parse(
      "{\"steam\": \"St\", \"firewall-applet\": \"\"}", err, sizeof err);

  traybar.labels = labels;
  load(&tray, &traybar);
  CTUI_TEST_ASSERT(traybar.count == 2 &&
                       strcmp(traybar.items[0].label, "St") == 0,
                   "labels rename by id, \"\" hides");
  traybar.labels = NULL;
  ctui_json_free(labels);
  ctui_app_free(&app);
  ctui_screen_free(screen);

  /* --- removal --- */
  CTUI_TEST_ASSERT(ctui_wm_tray_remove(&tray, ":1.100/org/ayatana/"
                                              "NotificationItem/steam") == 0 &&
                       tray.count == 3 &&
                       ctui_wm_tray_remove(&tray, "nope") == -1,
                   "remove by key");
  ctui_wm_traybar_clear(&traybar);
  ctui_wm_tray_free(&tray);
  CTUI_TEST_ASSERT(tray.count == 0 && tray.items == NULL,
                   "free resets the store");
  test_bus();

  return ctui_test_summary();
}
