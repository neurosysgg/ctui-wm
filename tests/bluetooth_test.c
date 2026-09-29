/* The Bluetooth store (bluetooth.c) without a bus: what its JSON makes of
 * bluez's objects, the scan timer; and the bluetooth widget
 * (widgets/btview.c) rendering both layouts and hit-testing. The bus side
 * runs against tools/bluez_fake.py on a private bus (see HISTORY.md). */
/* strdup() is POSIX, not C11 */
#define _POSIX_C_SOURCE 200809L

#include "services/bluetooth.h"
#include "widgets/btview.h"

#include "ctui.h"
#include "ctui_test.h"

#include "drawn_fixture.h"
#include <stdlib.h>
#include <string.h>

static void fill_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  self->w = comp->cols;
  self->h = comp->rows;
}

static CTUI_WM_JSON *snapshot(const CTUI_WM_BLUETOOTH *bt) {
  CTUI_WM_BUF b = {0};
  ctui_wm_bluetooth_json(bt, &b);
  char err[128] = "";
  CTUI_WM_JSON *msg = ctui_wm_json_parse(b.s, err, sizeof err);
  CTUI_TEST_ASSERT(msg && !strchr(b.s, '\n'),
                   "bluetooth JSON parses and is one line");
  free(b.s);
  return msg;
}

static void load(const CTUI_WM_BLUETOOTH *bt, CTUI_WM_BTVIEW *bv) {
  CTUI_WM_JSON *msg = snapshot(bt);
  CTUI_TEST_ASSERT(ctui_wm_btview_load(bv, msg), "widget takes the snapshot");
  ctui_wm_json_free(msg);
}

static CTUI_SCREEN *render(CTUI_WM_BTVIEW *bv, int rows, int cols) {
  CTUI_SCREEN *screen = ctui_screen_create(rows, cols);
  CTUI_WIDGET w =
      ctui_widget_make(0, 0, 0, 0, bv, ctui_wm_btview_render, fill_layout);
  CTUI_WIDGET *widgets[] = {&w};
  CTUI_APP app;
  ctui_app_init(&app, widgets, 1, rows, cols);
  ctui_app_render(&app, screen);
  ctui_app_free(&app);
  return screen;
}

static void device(CTUI_WM_BLUETOOTH *bt, const char *path, const char *name,
                   const char *address, const char *icon, const char *adapter,
                   int paired, int connected, int battery, int rssi) {
  CTUI_WM_BT_DEVICE *d = ctui_wm_bluetooth_device(bt, path);
  d->name = strdup(name);
  d->address = strdup(address);
  d->icon = strdup(icon);
  d->adapter = strdup(adapter);
  d->named = 1;
  d->paired = paired;
  d->connected = connected;
  d->battery = battery;
  d->rssi = rssi;
}

static const CTUI_WM_JSON *dev_at(const CTUI_WM_JSON *msg, int i) {
  const CTUI_WM_JSON *devs =
      ctui_wm_json_get(ctui_wm_json_get(msg, "bluetooth"), "devices");
  return devs && i < devs->count ? &devs->items[i] : NULL;
}

static const char *field(const CTUI_WM_JSON *v, const char *key) {
  return ctui_wm_json_str(ctui_wm_json_get(v, key), "?");
}

static int count(const CTUI_WM_JSON *msg) {
  return ctui_wm_json_get(ctui_wm_json_get(msg, "bluetooth"), "devices")->count;
}

int main(void) {
  ctui_log_init(E_ALL);

  /* --- the store --- */
  CTUI_WM_BLUETOOTH bt;
  ctui_wm_bluetooth_init(&bt);
  CTUI_WM_JSON *msg = snapshot(&bt);
  CTUI_TEST_ASSERT(
      ctui_wm_json_get(ctui_wm_json_get(msg, "bluetooth"), "adapter")->type ==
              CTUI_WM_JSON_NULL &&
          count(msg) == 0,
      "no adapter: null, no devices");
  ctui_wm_json_free(msg);

  bt.loaded = 1;
  CTUI_WM_BT_ADAPTER *a = ctui_wm_bluetooth_adapter(&bt, "/org/bluez/hci1");
  a->name = strdup("dongle");
  a = ctui_wm_bluetooth_adapter(&bt, "/org/bluez/hci0");
  a->name = strdup("neurosys");
  a->power_state = strdup("on");
  a->powered = 1;
  CTUI_TEST_ASSERT(ctui_wm_bluetooth_main(&bt) == &bt.adapters[1],
                   "the main adapter: the first by path");
  device(&bt, "/d/phone", "iPhone", "08:C7", "phone", "/org/bluez/hci0", 1, 0,
         -1, 0);
  device(&bt, "/d/buds", "AirPods", "AA:01", "audio-headphones",
         "/org/bluez/hci0", 1, 1, 80, 0);
  device(&bt, "/d/mouse", "mx master", "AA:02", "input-mouse",
         "/org/bluez/hci0", 1, 0, -1, 0);
  device(&bt, "/d/led1", "ELK-BLEDDM", "BE:68", "", "/org/bluez/hci0", 0, 0, -1,
         -80);
  device(&bt, "/d/led2", "GBK_H619A", "60:74", "", "/org/bluez/hci0", 0, 0, -1,
         -60);
  device(&bt, "/d/anon", "11-22-33", "11:22", "", "/org/bluez/hci0", 0, 0, -1,
         -40);
  bt.devices[5].named = 0;
  device(&bt, "/d/other", "Other", "CC:01", "phone", "/org/bluez/hci1", 1, 1,
         -1, 0);

  msg = snapshot(&bt);
  const CTUI_WM_JSON *ad =
      ctui_wm_json_get(ctui_wm_json_get(msg, "bluetooth"), "adapter");
  CTUI_TEST_ASSERT(strcmp(field(ad, "name"), "neurosys") == 0 &&
                       ctui_wm_json_bool(ctui_wm_json_get(ad, "powered"), 0) &&
                       !ctui_wm_json_bool(ctui_wm_json_get(ad, "blocked"), 1),
                   "the adapter: name, powered, not blocked");
  CTUI_TEST_ASSERT(count(msg) == 3,
                   "not scanning: the main adapter's paired devices only");
  CTUI_TEST_ASSERT(
      strcmp(field(dev_at(msg, 0), "name"), "AirPods") == 0 &&
          strcmp(field(dev_at(msg, 0), "kind"), "audio") == 0 &&
          strcmp(field(dev_at(msg, 0), "state"), "connected") == 0 &&
          ctui_wm_json_num(ctui_wm_json_get(dev_at(msg, 0), "battery"), 0) ==
              80 &&
          strcmp(field(dev_at(msg, 1), "name"), "iPhone") == 0 &&
          strcmp(field(dev_at(msg, 2), "name"), "mx master") == 0 &&
          strcmp(field(dev_at(msg, 2), "kind"), "mouse") == 0,
      "connected first, then paired by name (case-blind); kinds from the "
      "icon");
  ctui_wm_json_free(msg);

  bt.adapters[1].discovering = 1;
  bt.devices[2].connecting = 1;
  msg = snapshot(&bt);
  CTUI_TEST_ASSERT(
      count(msg) == 5 &&
          strcmp(field(dev_at(msg, 1), "state"), "connecting") == 0 &&
          strcmp(field(dev_at(msg, 3), "name"), "GBK_H619A") == 0 &&
          strcmp(field(dev_at(msg, 3), "state"), "new") == 0 &&
          strcmp(field(dev_at(msg, 4), "name"), "ELK-BLEDDM") == 0,
      "scanning: new named ones after the paired, strongest first; "
      "connecting before paired");
  ctui_wm_json_free(msg);
  bt.devices[2].connecting = 0;

  CTUI_TEST_ASSERT(ctui_wm_bluetooth_next_ms(&bt, 1000) == -1,
                   "no scan of ours: no timer");
  bt.scan_until = 31000;
  CTUI_TEST_ASSERT(ctui_wm_bluetooth_next_ms(&bt, 1000) == 30000 &&
                       ctui_wm_bluetooth_next_ms(&bt, 40000) == 0,
                   "a scan: due at its end");
  ctui_wm_bluetooth_tick(&bt, 31000);
  CTUI_TEST_ASSERT(bt.scan_until == 0, "the tick ends it (no bus: no call)");

  /* --- the widget, full layout --- */
  CTUI_WM_BTVIEW bv = ctui_wm_btview_make();
  load(&bt, &bv);
  CTUI_SCREEN *screen = render(&bv, 7, 32);
  CTUI_TEST_ASSERT(ctui_test_row_contains(screen, 0, "Bluetooth on") &&
                       ctui_test_row_contains(screen, 0, "…"),
                   "header: the switch; … while scanning");
  CTUI_TEST_ASSERT(ctui_test_row_contains(screen, 1, "🎧 AirPods") &&
                       ctui_test_row_contains(screen, 1, "80% ✕"),
                   "connected: battery and the disconnect button");
  CTUI_TEST_ASSERT(ctui_test_row_contains(screen, 2, "📱 iPhone") &&
                       !ctui_test_row_contains(screen, 2, "✕") &&
                       ctui_test_row_contains(screen, 3, "🖱  mx master") &&
                       ctui_test_row_contains(screen, 4, "ᛒ  GBK_H619A"),
                   "paired, then new ones with the generic glyph");
  ctui_screen_free(screen);
  drawn_begin();
  screen = render(&bv, 7, 32);
  CTUI_TEST_ASSERT(drawn_at(screen, 0, 10, 4) && drawn_at(screen, 0, 30, 2) &&
                       drawn_at(screen, 1, 0, 2) &&
                       drawn_at(screen, 1, 30, 2) &&
                       drawn_at(screen, 4, 0, 2) &&
                       ctui_test_row_contains(screen, 1, " AirPods") &&
                       ctui_test_row_contains(screen, 1, "80%"),
                   "in a look: toggle, … chip, the kinds' pictograms, ✕ "
                   "chip");
  ctui_screen_free(screen);
  drawn_end();

  char cmd[256];
  CTUI_TEST_ASSERT(ctui_wm_btview_click(&bv, 0, 11, cmd, sizeof cmd) &&
                       strcmp(cmd, "{\"cmd\":\"bluetooth\",\"action\":"
                                   "\"power\",\"value\":0}") == 0,
                   "\"Bluetooth on\" switches it off");
  CTUI_TEST_ASSERT(ctui_wm_btview_click(&bv, 0, 31, cmd, sizeof cmd) &&
                       strstr(cmd, "\"action\":\"scan\",\"value\":0"),
                   "… stops the scan");
  CTUI_TEST_ASSERT(ctui_wm_btview_click(&bv, 1, 31, cmd, sizeof cmd) &&
                       strstr(cmd, "\"action\":\"disconnect\","
                                   "\"address\":\"AA:01\""),
                   "✕ disconnects");
  CTUI_TEST_ASSERT(!ctui_wm_btview_click(&bv, 1, 5, cmd, sizeof cmd),
                   "the rest of a connected row: nothing");
  CTUI_TEST_ASSERT(ctui_wm_btview_click(&bv, 2, 5, cmd, sizeof cmd) &&
                       strstr(cmd, "\"action\":\"connect\","
                                   "\"address\":\"08:C7\""),
                   "a paired device connects");
  CTUI_TEST_ASSERT(ctui_wm_btview_click(&bv, 4, 5, cmd, sizeof cmd) &&
                       strstr(cmd, "\"action\":\"pair\","
                                   "\"address\":\"60:74\""),
                   "a new one pairs");

  /* --- one row, off, blocked --- */
  screen = render(&bv, 1, 32);
  CTUI_TEST_ASSERT(ctui_test_row_contains(screen, 0, "ᛒ AirPods 80%"),
                   "one row: what's connected");
  ctui_screen_free(screen);
  drawn_begin();
  screen = render(&bv, 1, 32);
  CTUI_TEST_ASSERT(drawn_at(screen, 0, 0, 2) && drawn_cells(screen, 0) == 2 &&
                       ctui_test_row_contains(screen, 0, " AirPods 80%"),
                   "in a look: the rune drawn");
  ctui_screen_free(screen);
  drawn_end();
  bt.adapters[1].discovering = 0;
  bt.devices[1].connected = 0;
  load(&bt, &bv);
  screen = render(&bv, 1, 32);
  CTUI_TEST_ASSERT(ctui_test_row_contains(screen, 0, "ᛒ on"),
                   "... nothing connected: on");
  ctui_screen_free(screen);
  screen = render(&bv, 4, 32);
  CTUI_TEST_ASSERT(ctui_test_row_contains(screen, 0, "↻"), "not scanning: ↻");
  ctui_screen_free(screen);
  CTUI_TEST_ASSERT(ctui_wm_btview_click(&bv, 0, 31, cmd, sizeof cmd) &&
                       strstr(cmd, "\"action\":\"scan\",\"value\":1"),
                   "↻ scans");
  bt.adapters[1].powered = 0;
  free(bt.adapters[1].power_state);
  bt.adapters[1].power_state = strdup("off-blocked");
  load(&bt, &bv);
  screen = render(&bv, 4, 32);
  CTUI_TEST_ASSERT(ctui_test_row_contains(screen, 0, "off (blocked)") &&
                       !ctui_test_row_contains(screen, 1, "iPhone") &&
                       !ctui_test_row_contains(screen, 0, "↻"),
                   "blocked: says so, no devices, no scan");
  ctui_screen_free(screen);
  CTUI_TEST_ASSERT(!ctui_wm_btview_click(&bv, 0, 11, cmd, sizeof cmd),
                   "... and the switch isn't ours to flip");

  ctui_wm_bluetooth_free(&bt);
  load(&bt, &bv);
  screen = render(&bv, 3, 32);
  CTUI_TEST_ASSERT(ctui_test_row_contains(screen, 0, "no bluetooth"),
                   "no bluez: the empty text");
  ctui_screen_free(screen);

  ctui_wm_btview_clear(&bv);
  return ctui_test_summary();
}
