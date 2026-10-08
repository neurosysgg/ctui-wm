/* The tray store (tray.c) without a bus, its JSON as the hub sends it,
 * and the tray widget (widgets/traybar.c) rendering and hit-testing that
 * JSON. The bus side (host + fallback watcher) is covered by the
 * private-bus run with tools/sni_item.py (see HISTORY.md). */
/* strdup() is POSIX, not C11 */
#define _POSIX_C_SOURCE 200809L

#include "services/tray.h"
#include "widgets/traybar.h"

#include "ctui.h"
#include "ctui_test.h"

#include "drawn_fixture.h"

#include <stdlib.h>
#include <string.h>

static int g_changes;
static void count_change(CTUI_WM_TRAY *t, void *userdata) {
  (void)t;
  (void)userdata;
  g_changes++;
}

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
  t.changed = count_change;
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
  g_changes = 0;
  CTUI_TEST_ASSERT(ctui_wm_tray_remove(&t, ":1.100/org/ayatana/"
                                           "NotificationItem/steam") == 0 &&
                       t.count == 3 && ctui_wm_tray_remove(&t, "nope") == -1,
                   "remove by key");
  ctui_wm_traybar_clear(&tb);
  ctui_wm_tray_free(&t);
  CTUI_TEST_ASSERT(t.count == 0 && t.items == NULL, "free resets the store");
  return ctui_test_summary();
}
