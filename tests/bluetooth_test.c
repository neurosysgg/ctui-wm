/* The Bluetooth store (bluetooth.c) without a bus: what its JSON makes of
 * bluez's objects, the scan timer; and the bluetooth widget
 * (widgets/btview.c) rendering both layouts and hit-testing. The bus side
 * and the pairing agent (agents/btagent.c) against tools/bluez_fake.py on
 * a private bus (tests/bus_fake.h). */
/* strdup(), mkdtemp(), kill() are POSIX, not C11 */
#define _DEFAULT_SOURCE

#include "agents/btagent.h"
#include "services/bluetooth.h"
#include "widgets/btview.h"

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

static CTUI_JSON *snapshot(const CTUI_WM_BLUETOOTH *bluetooth) {
  CTUI_BUF buf = {0};
  ctui_wm_bluetooth_json(bluetooth, &buf);
  char err[128] = "";
  CTUI_JSON *msg = ctui_json_parse(buf.s, err, sizeof err);

  CTUI_TEST_ASSERT(msg && !strchr(buf.s, '\n'),
                   "bluetooth JSON parses and is one line");
  free(buf.s);
  return msg;
}

static void load(const CTUI_WM_BLUETOOTH *bluetooth, CTUI_WM_BTVIEW *view) {
  CTUI_JSON *msg = snapshot(bluetooth);
  CTUI_TEST_ASSERT(ctui_wm_btview_load(view, msg), "widget takes the snapshot");
  ctui_json_free(msg);
}

static CTUI_SCREEN *render(CTUI_WM_BTVIEW *view, int rows, int cols) {
  CTUI_SCREEN *screen = ctui_screen_create(rows, cols);
  CTUI_WIDGET widget =
      ctui_widget_make(0, 0, 0, 0, view, ctui_wm_btview_render, fill_layout);
  CTUI_WIDGET *widgets[] = {&widget};
  CTUI_APP app;
  ctui_app_init(&app, widgets, 1, rows, cols);
  ctui_app_render(&app, screen);
  ctui_app_free(&app);

  return screen;
}

static void device(CTUI_WM_BLUETOOTH *bluetooth, const char *path,
                   const char *name, const char *address, const char *icon,
                   const char *adapter, int paired, int connected, int battery,
                   int rssi) {
  CTUI_WM_BT_DEVICE *bt_device = ctui_wm_bluetooth_device(bluetooth, path);
  bt_device->name = strdup(name);
  bt_device->address = strdup(address);
  bt_device->icon = strdup(icon);
  bt_device->adapter = strdup(adapter);
  bt_device->named = 1;
  bt_device->paired = paired;
  bt_device->connected = connected;
  bt_device->battery = battery;
  bt_device->rssi = rssi;
}

static const CTUI_JSON *dev_at(const CTUI_JSON *msg, int i) {
  const CTUI_JSON *devs =
      ctui_json_get(ctui_json_get(msg, "bluetooth"), "devices");
  return devs && i < devs->count ? &devs->items[i] : NULL;
}

static const char *field(const CTUI_JSON *value, const char *key) {
  return ctui_json_str(ctui_json_get(value, key), "?");
}

static int count(const CTUI_JSON *msg) {
  return ctui_json_get(ctui_json_get(msg, "bluetooth"), "devices")->count;
}

/* --- the bus side: tools/bluez_fake.py, the agent answering prompts --- */

static char g_json[8192];

static void bus_changed(CTUI_WM_BLUETOOTH *bluetooth, void *userdata) {
  (void)userdata;
  CTUI_BUF out = {0};

  ctui_wm_bluetooth_json(bluetooth, &out);
  snprintf(g_json, sizeof g_json, "%s", out.s);
  free(out.s);
}

static int json_has(void *text) { return strstr(g_json, text) != NULL; }

static int has_not(void *text) { return !strstr(g_json, text); }

static int loaded(void *arg) {
  CTUI_WM_BLUETOOTH *bluetooth = arg;
  return bluetooth->loaded && bluetooth->device_count == 3;
}

static int asking(void *arg) {
  CTUI_WM_PROMPTS *prompts = arg;
  return prompts->count > 0;
}

static int no_prompt(void *arg) {
  CTUI_WM_PROMPTS *prompts = arg;
  return prompts->count == 0;
}

static int agent_ready(void *arg) {
  CTUI_WM_BTAGENT *agent = arg;
  return agent->registered;
}

static void test_bus(void) {
  BUS_FAKE fake;
  if (bus_fake_open(&fake) != 0) {
    return;
  }

  CTUI_TEST_ASSERT(bus_fake_run(&fake, "bluez", "org.bluez", NULL) == 0,
                   "the fake bluez is up");
  CTUI_WM_BLUETOOTH bluetooth;
  ctui_wm_bluetooth_init(&bluetooth);
  bluetooth.changed = bus_changed;
  CTUI_WM_PROMPTS prompts;
  ctui_wm_prompts_init(&prompts);

  CTUI_WM_BTAGENT agent = {0};
  CTUI_TEST_ASSERT(ctui_wm_bluetooth_bus(&bluetooth, fake.bus) == 0 &&
                       ctui_wm_btagent_start(&agent, fake.bus, &prompts) == 0,
                   "followed on the bus, the agent exported");
  CTUI_TEST_ASSERT(bus_fake_until(&fake, loaded, &bluetooth, 5000) &&
                       bus_fake_until(&fake, agent_ready, &agent, 3000) &&
                       bus_fake_logged(&fake, "bluez", "default agent", 3000),
                   "bluez's objects read, the agent registered as default");
  CTUI_TEST_ASSERT(
      strstr(g_json, "\"adapter\":{\"name\":\"fakehost\",\"powered\":true") &&
          strstr(g_json, "{\"address\":\"AA:00:00:00:00:01\",\"name\":"
                         "\"Headphones\",\"kind\":\"audio\",\"state\":"
                         "\"connected\",\"battery\":80}") &&
          strstr(g_json, "\"name\":\"Mouse\",\"kind\":\"mouse\",\"state\":"
                         "\"paired\""),
      "the adapter and the paired devices as JSON (%s)", g_json);

  bus_fake_signal(&fake, "bluez", SIGUSR1);
  CTUI_TEST_ASSERT(bus_fake_until(&fake, json_has, "\"battery\":70", 3000),
                   "a battery level change read");
  long now = bus_fake_now_ms();

  CTUI_TEST_ASSERT(
      ctui_wm_bluetooth_command(&bluetooth, "disconnect", "AA:00:00:00:00:01",
                                0, now) == 0 &&
          bus_fake_until(&fake, has_not, "\"state\":\"connected\"", 3000),
      "disconnected");
  CTUI_TEST_ASSERT(
      ctui_wm_bluetooth_command(&bluetooth, "connect", "AA:00:00:00:00:02", 0,
                                now) == 0 &&
          bus_fake_until(&fake, json_has, "\"state\":\"connecting\"", 3000) &&
          bus_fake_until(&fake, json_has,
                         "\"name\":\"Phone\",\"kind\":\"phone\",\"state\":"
                         "\"connected\"",
                         3000),
      "connecting, then connected (%s)", g_json);
  CTUI_TEST_ASSERT(
      ctui_wm_bluetooth_command(&bluetooth, "connect", "no:such", 0, now) ==
              -1 &&
          ctui_wm_bluetooth_command(&bluetooth, "warp", NULL, 0, now) == -1,
      "an unknown device or action: refused");

  /* a scan: two new ones; Speaker pairs (a code to confirm), LED strip
   * doesn't (a wrong passkey) */
  CTUI_TEST_ASSERT(
      ctui_wm_bluetooth_command(&bluetooth, "scan", NULL, 1, now) == 0 &&
          bus_fake_until(&fake, json_has, "\"discovering\":true", 3000) &&
          bus_fake_until(&fake, json_has, "\"LED strip\"", 3000) &&
          strstr(g_json, "\"name\":\"Speaker\",\"kind\":\"audio\",\"state\":"
                         "\"new\""),
      "scanning: the new devices show (%s)", g_json);
  long left = ctui_wm_bluetooth_next_ms(&bluetooth, now);

  CTUI_TEST_ASSERT(left > CTUI_WM_BT_SCAN_MS - 5000 &&
                       left <= CTUI_WM_BT_SCAN_MS,
                   "the scan ends by itself later (%ld ms)", left);
  CTUI_TEST_ASSERT(ctui_wm_bluetooth_command(
                       &bluetooth, "pair", "BB:00:00:00:00:01", 0, now) == 0 &&
                       bus_fake_until(&fake, asking, &prompts, 3000),
                   "pairing Speaker: the agent asks");
  CTUI_TEST_ASSERT(strstr(prompts.items[0].text, "123456") &&
                       strstr(prompts.items[0].text, "Speaker"),
                   "the code to compare, the device named (%s)",
                   prompts.items[0].text);
  ctui_wm_prompts_answer(&prompts, prompts.items[0].id, prompts.items[0].round,
                         NULL, 0);
  CTUI_TEST_ASSERT(bus_fake_logged(&fake, "bluez", "paired Speaker", 3000) &&
                       bus_fake_logged(&fake, "bluez",
                                       "dev_BB_00_00_00_00_01 Trusted = True",
                                       3000) &&
                       bus_fake_logged(&fake, "bluez",
                                       "Connect /org/bluez/hci0/dev_BB", 3000),
                   "accepted: paired, then trusted and connected");
  CTUI_TEST_ASSERT(ctui_wm_bluetooth_command(
                       &bluetooth, "pair", "BB:00:00:00:00:02", 0, now) == 0 &&
                       bus_fake_until(&fake, asking, &prompts, 3000) &&
                       prompts.items[0].field_count == 1,
                   "pairing LED strip: a passkey to enter");
  const char *bad[] = {"12x"};

  ctui_wm_prompts_answer(&prompts, prompts.items[0].id, prompts.items[0].round,
                         bad, 1);
  CTUI_TEST_ASSERT(prompts.count == 1 && prompts.items[0].error,
                   "not a passkey: asked again, with an error");
  const char *zero[] = {"000000"};

  ctui_wm_prompts_answer(&prompts, prompts.items[0].id, prompts.items[0].round,
                         zero, 1);
  CTUI_TEST_ASSERT(
      bus_fake_logged(&fake, "bluez", "Pair LED strip failed", 3000) &&
          bus_fake_until(&fake, has_not, "\"connecting\"", 3000) &&
          prompts.count == 0,
      "the wrong passkey: pairing fails, nothing left hanging");
  ctui_wm_bluetooth_tick(&bluetooth, now + left);
  CTUI_TEST_ASSERT(
      bus_fake_until(&fake, json_has, "\"discovering\":false", 3000) &&
          bus_fake_until(&fake, has_not, "LED strip", 3000) &&
          strstr(g_json, "Speaker") &&
          ctui_wm_bluetooth_next_ms(&bluetooth, now) == -1,
      "the scan's time up: stopped, the unpaired one gone");

  /* bluez asking by itself: a service to allow, a passkey to type */
  bus_fake_signal(&fake, "bluez", SIGHUP);
  CTUI_TEST_ASSERT(bus_fake_until(&fake, asking, &prompts, 3000) &&
                       strstr(prompts.items[0].text, "audio"),
                   "a service to allow, named (%s)",
                   prompts.count ? prompts.items[0].text : "");
  ctui_wm_prompts_answer(&prompts, prompts.items[0].id, prompts.items[0].round,
                         NULL, 0);
  CTUI_TEST_ASSERT(
      bus_fake_logged(&fake, "bluez", "AuthorizeService Phone: allowed", 3000),
      "allowed");
  CTUI_TEST_ASSERT(bus_fake_until(&fake, asking, &prompts, 3000) &&
                       strstr(prompts.items[0].text, "654321"),
                   "the passkey to type shown");
  CTUI_TEST_ASSERT(bus_fake_logged(&fake, "bluez", "Mouse connected", 5000) &&
                       bus_fake_until(&fake, no_prompt, &prompts, 3000),
                   "the device connected: its prompt went by itself");
  bus_fake_signal(&fake, "bluez", SIGHUP);
  CTUI_TEST_ASSERT(bus_fake_until(&fake, asking, &prompts, 3000),
                   "asked again");
  bus_fake_signal(&fake, "bluez", SIGUSR2);
  CTUI_TEST_ASSERT(
      bus_fake_logged(&fake, "bluez", "Cancel", 3000) &&
          bus_fake_logged(&fake, "bluez", "AuthorizeService Phone: ", 3000),
      "bluez cancelled: the request answered");
  ctui_wm_prompts_free(&prompts);
  ctui_wm_prompts_init(&prompts);

  CTUI_TEST_ASSERT(ctui_wm_bluetooth_command(&bluetooth, "remove",
                                             "AA:00:00:00:00:03", 0,
                                             now) == 0 &&
                       bus_fake_until(&fake, has_not, "\"Mouse\"", 3000),
                   "removed: forgotten");
  CTUI_TEST_ASSERT(
      ctui_wm_bluetooth_command(&bluetooth, "power", NULL, 0, now) == 0 &&
          bus_fake_until(&fake, json_has, "\"powered\":false", 3000) &&
          !strstr(g_json, "\"connected\""),
      "switched off: nothing connected (%s)", g_json);

  bus_fake_signal(&fake, "bluez", SIGTERM);
  CTUI_TEST_ASSERT(bus_fake_until(&fake, json_has, "\"adapter\":null", 3000) &&
                       !bluetooth.loaded,
                   "bluez gone: no adapter (%s)", g_json);
  bus_fake_settle(&fake, 50);
  CTUI_TEST_ASSERT(!agent.owner && !agent.registered, "the agent waits for it");
  ctui_wm_btagent_stop(&agent);
  ctui_wm_prompts_free(&prompts);
  ctui_wm_bluetooth_free(&bluetooth);
  bus_fake_close(&fake);
}

int main(void) {
  ctui_log_init(E_ALL);

  /* --- the store --- */
  CTUI_WM_BLUETOOTH bluetooth;
  ctui_wm_bluetooth_init(&bluetooth);

  CTUI_JSON *msg = snapshot(&bluetooth);
  CTUI_TEST_ASSERT(
      ctui_json_get(ctui_json_get(msg, "bluetooth"), "adapter")->type ==
              CTUI_JSON_NULL &&
          count(msg) == 0,
      "no adapter: null, no devices");
  ctui_json_free(msg);

  bluetooth.loaded = 1;
  CTUI_WM_BT_ADAPTER *adapter =
      ctui_wm_bluetooth_adapter(&bluetooth, "/org/bluez/hci1");

  adapter->name = strdup("dongle");
  adapter = ctui_wm_bluetooth_adapter(&bluetooth, "/org/bluez/hci0");
  adapter->name = strdup("neurosys");
  adapter->power_state = strdup("on");
  adapter->powered = 1;
  CTUI_TEST_ASSERT(ctui_wm_bluetooth_main(&bluetooth) == &bluetooth.adapters[1],
                   "the main adapter: the first by path");
  device(&bluetooth, "/d/phone", "iPhone", "08:C7", "phone", "/org/bluez/hci0",
         1, 0, -1, 0);
  device(&bluetooth, "/d/buds", "AirPods", "AA:01", "audio-headphones",
         "/org/bluez/hci0", 1, 1, 80, 0);
  device(&bluetooth, "/d/mouse", "mx master", "AA:02", "input-mouse",
         "/org/bluez/hci0", 1, 0, -1, 0);
  device(&bluetooth, "/d/led1", "ELK-BLEDDM", "BE:68", "", "/org/bluez/hci0", 0,
         0, -1, -80);
  device(&bluetooth, "/d/led2", "GBK_H619A", "60:74", "", "/org/bluez/hci0", 0,
         0, -1, -60);
  device(&bluetooth, "/d/anon", "11-22-33", "11:22", "", "/org/bluez/hci0", 0,
         0, -1, -40);
  bluetooth.devices[5].named = 0;
  device(&bluetooth, "/d/other", "Other", "CC:01", "phone", "/org/bluez/hci1",
         1, 1, -1, 0);

  msg = snapshot(&bluetooth);
  const CTUI_JSON *adapter_json =
      ctui_json_get(ctui_json_get(msg, "bluetooth"), "adapter");

  CTUI_TEST_ASSERT(
      strcmp(field(adapter_json, "name"), "neurosys") == 0 &&
          ctui_json_bool(ctui_json_get(adapter_json, "powered"), 0) &&
          !ctui_json_bool(ctui_json_get(adapter_json, "blocked"), 1),
      "the adapter: name, powered, not blocked");
  CTUI_TEST_ASSERT(count(msg) == 3,
                   "not scanning: the main adapter's paired devices only");
  CTUI_TEST_ASSERT(
      strcmp(field(dev_at(msg, 0), "name"), "AirPods") == 0 &&
          strcmp(field(dev_at(msg, 0), "kind"), "audio") == 0 &&
          strcmp(field(dev_at(msg, 0), "state"), "connected") == 0 &&
          ctui_json_num(ctui_json_get(dev_at(msg, 0), "battery"), 0) == 80 &&
          strcmp(field(dev_at(msg, 1), "name"), "iPhone") == 0 &&
          strcmp(field(dev_at(msg, 2), "name"), "mx master") == 0 &&
          strcmp(field(dev_at(msg, 2), "kind"), "mouse") == 0,
      "connected first, then paired by name (case-blind); kinds from the "
      "icon");
  ctui_json_free(msg);

  bluetooth.adapters[1].discovering = 1;
  bluetooth.devices[2].connecting = 1;
  msg = snapshot(&bluetooth);
  CTUI_TEST_ASSERT(
      count(msg) == 5 &&
          strcmp(field(dev_at(msg, 1), "state"), "connecting") == 0 &&
          strcmp(field(dev_at(msg, 3), "name"), "GBK_H619A") == 0 &&
          strcmp(field(dev_at(msg, 3), "state"), "new") == 0 &&
          strcmp(field(dev_at(msg, 4), "name"), "ELK-BLEDDM") == 0,
      "scanning: new named ones after the paired, strongest first; "
      "connecting before paired");
  ctui_json_free(msg);
  bluetooth.devices[2].connecting = 0;

  CTUI_TEST_ASSERT(ctui_wm_bluetooth_next_ms(&bluetooth, 1000) == -1,
                   "no scan of ours: no timer");
  bluetooth.scan_until = 31000;
  CTUI_TEST_ASSERT(ctui_wm_bluetooth_next_ms(&bluetooth, 1000) == 30000 &&
                       ctui_wm_bluetooth_next_ms(&bluetooth, 40000) == 0,
                   "a scan: due at its end");
  ctui_wm_bluetooth_tick(&bluetooth, 31000);
  CTUI_TEST_ASSERT(bluetooth.scan_until == 0,
                   "the tick ends it (no bus: no call)");

  /* --- the widget, full layout --- */
  CTUI_WM_BTVIEW view = ctui_wm_btview_make();
  load(&bluetooth, &view);
  CTUI_SCREEN *screen = render(&view, 7, 32);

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
  screen = render(&view, 7, 32);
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
  CTUI_TEST_ASSERT(ctui_wm_btview_click(&view, 0, 11, cmd, sizeof cmd) &&
                       strcmp(cmd, "{\"cmd\":\"bluetooth\",\"action\":"
                                   "\"power\",\"value\":0}") == 0,
                   "\"Bluetooth on\" switches it off");
  CTUI_TEST_ASSERT(ctui_wm_btview_click(&view, 0, 31, cmd, sizeof cmd) &&
                       strstr(cmd, "\"action\":\"scan\",\"value\":0"),
                   "… stops the scan");
  CTUI_TEST_ASSERT(ctui_wm_btview_click(&view, 1, 31, cmd, sizeof cmd) &&
                       strstr(cmd, "\"action\":\"disconnect\","
                                   "\"address\":\"AA:01\""),
                   "✕ disconnects");
  CTUI_TEST_ASSERT(!ctui_wm_btview_click(&view, 1, 5, cmd, sizeof cmd),
                   "the rest of a connected row: nothing");
  CTUI_TEST_ASSERT(ctui_wm_btview_click(&view, 2, 5, cmd, sizeof cmd) &&
                       strstr(cmd, "\"action\":\"connect\","
                                   "\"address\":\"08:C7\""),
                   "a paired device connects");
  CTUI_TEST_ASSERT(ctui_wm_btview_click(&view, 4, 5, cmd, sizeof cmd) &&
                       strstr(cmd, "\"action\":\"pair\","
                                   "\"address\":\"60:74\""),
                   "a new one pairs");
  /* more than fit: a scrollbar in the last column, the rows beside it */
  screen = render(&view, 3, 32);
  CTUI_TEST_ASSERT(view.bar_rows == 2 && view.bar_row == 1 &&
                       ctui_test_row_contains(screen, 1,
                                              "80% \xe2\x9c\x95"
                                              "\xe2\x94\x83") &&
                       ctui_test_cell(screen, 2, 31) == 0x2502,
                   "two rows for four: ✕ a column in, the bar's thumb beside "
                   "it, at the top (%d rows from %d)",
                   view.bar_rows, view.bar_row);
  view.first = 2;
  ctui_screen_free(screen);
  screen = render(&view, 3, 32);
  CTUI_TEST_ASSERT(ctui_test_cell(screen, 1, 31) == 0x2502 &&
                       ctui_test_cell(screen, 2, 31) == 0x2503,
                   "scrolled to the end: the thumb at the bottom");
  ctui_screen_free(screen);
  view.first = 0;
  screen = render(&view, 7, 32);
  CTUI_TEST_ASSERT(view.bar_rows == 0 &&
                       ctui_test_cell(screen, 1, 31) == 0x2715,
                   "all fit: none, ✕ at the end again");
  ctui_screen_free(screen);

  /* --- one row, off, blocked --- */
  screen = render(&view, 1, 32);
  CTUI_TEST_ASSERT(ctui_test_row_contains(screen, 0, "ᛒ AirPods 80%"),
                   "one row: what's connected");
  ctui_screen_free(screen);
  drawn_begin();
  screen = render(&view, 1, 32);
  CTUI_TEST_ASSERT(drawn_at(screen, 0, 0, 2) && drawn_cells(screen, 0) == 2 &&
                       ctui_test_row_contains(screen, 0, " AirPods 80%"),
                   "in a look: the rune drawn");
  ctui_screen_free(screen);
  drawn_end();
  bluetooth.adapters[1].discovering = 0;
  bluetooth.devices[1].connected = 0;
  load(&bluetooth, &view);
  screen = render(&view, 1, 32);
  CTUI_TEST_ASSERT(ctui_test_row_contains(screen, 0, "ᛒ on"),
                   "... nothing connected: on");
  ctui_screen_free(screen);
  screen = render(&view, 4, 32);
  CTUI_TEST_ASSERT(ctui_test_row_contains(screen, 0, "↻"), "not scanning: ↻");
  ctui_screen_free(screen);
  CTUI_TEST_ASSERT(ctui_wm_btview_click(&view, 0, 31, cmd, sizeof cmd) &&
                       strstr(cmd, "\"action\":\"scan\",\"value\":1"),
                   "↻ scans");
  bluetooth.adapters[1].powered = 0;
  free(bluetooth.adapters[1].power_state);
  bluetooth.adapters[1].power_state = strdup("off-blocked");
  load(&bluetooth, &view);
  screen = render(&view, 4, 32);
  CTUI_TEST_ASSERT(ctui_test_row_contains(screen, 0, "off (blocked)") &&
                       !ctui_test_row_contains(screen, 1, "iPhone") &&
                       !ctui_test_row_contains(screen, 0, "↻"),
                   "blocked: says so, no devices, no scan");
  ctui_screen_free(screen);
  CTUI_TEST_ASSERT(!ctui_wm_btview_click(&view, 0, 11, cmd, sizeof cmd),
                   "... and the switch isn't ours to flip");

  ctui_wm_bluetooth_free(&bluetooth);
  load(&bluetooth, &view);
  screen = render(&view, 3, 32);
  CTUI_TEST_ASSERT(ctui_test_row_contains(screen, 0, "no bluetooth"),
                   "no bluez: the empty text");
  ctui_screen_free(screen);

  ctui_wm_btview_clear(&view);
  test_bus();
  return ctui_test_summary();
}
