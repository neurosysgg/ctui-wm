/* The battery store (battery.c) without a bus: what its JSON makes of
 * UPower's devices and power-profiles-daemon; and the battery widget
 * (widgets/batview.c) rendering both layouts and hit-testing. The bus side
 * against tools/upower_fake.py and tools/logind_fake.py on a private bus
 * (tests/bus_fake.h). */
/* strdup() is POSIX, not C11 */
#define _GNU_SOURCE

#include "services/battery.h"
#include "widgets/batview.h"

#include "ctui.h"
#include "ctui_test.h"

#include "bus_fake.h"
#include "drawn_fixture.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

/* the block across restarts: its state file, and wanting it back before
 * it's known where it's held */
static void test_block_state(void) {
  char dir[] = "/tmp/ctui-wm-block-XXXXXX";
  if (!mkdtemp(dir)) {
    return;
  }

  char path[64];
  snprintf(path, sizeof path, "%s/block.json", dir);
  CTUI_TEST_ASSERT(ctui_wm_battery_block_load(path, "boot-a") == 0,
                   "no file: off");
  CTUI_TEST_ASSERT(ctui_wm_battery_block_save(path, 1, "boot-a") == 0 &&
                       ctui_wm_battery_block_load(path, "boot-a") == 1,
                   "saved on: on again for the same boot");
  CTUI_TEST_ASSERT(ctui_wm_battery_block_load(path, "boot-b") == 0,
                   "but not after a reboot");
  CTUI_TEST_ASSERT(ctui_wm_battery_block_save(path, 0, "boot-a") == 0 &&
                       ctui_wm_battery_block_load(path, "boot-a") == 0,
                   "saved off: off");
  unlink(path);
  rmdir(dir);

  CTUI_WM_BATTERY battery;
  ctui_wm_battery_init(&battery);
  CTUI_TEST_ASSERT(ctui_wm_battery_set_block(&battery, 1) == -1 &&
                       !battery.block,
                   "the switch is refused before powerdevil/logind is known");
  ctui_wm_battery_want_block(&battery);
  CTUI_BUF out = {0};

  ctui_wm_battery_json(&battery, &out);
  CTUI_TEST_ASSERT(battery.block &&
                       strstr(out.s, "\"available\":false,\"on\":true"),
                   "wanting it back holds it as wanted until then");
  free(out.s);
  ctui_wm_battery_free(&battery);
}

static void fill_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  self->w = comp->cols;
  self->h = comp->rows;
}

static CTUI_JSON *snapshot(const CTUI_WM_BATTERY *battery) {
  CTUI_BUF buf = {0};
  ctui_wm_battery_json(battery, &buf);
  char err[128] = "";
  CTUI_JSON *msg = ctui_json_parse(buf.s, err, sizeof err);

  CTUI_TEST_ASSERT(msg && !strchr(buf.s, '\n'),
                   "battery JSON parses and is one line");
  free(buf.s);
  return msg;
}

static void load(const CTUI_WM_BATTERY *battery, CTUI_WM_BATVIEW *view) {
  CTUI_JSON *msg = snapshot(battery);
  CTUI_TEST_ASSERT(ctui_wm_batview_load(view, msg),
                   "widget takes the snapshot");
  ctui_json_free(msg);
}

static CTUI_SCREEN *render(CTUI_WM_BATVIEW *view, int rows, int cols) {
  CTUI_SCREEN *screen = ctui_screen_create(rows, cols);
  CTUI_WIDGET widget =
      ctui_widget_make(0, 0, 0, 0, view, ctui_wm_batview_render, fill_layout);
  CTUI_WIDGET *widgets[] = {&widget};
  CTUI_APP app;
  ctui_app_init(&app, widgets, 1, rows, cols);
  ctui_app_render(&app, screen);
  ctui_app_free(&app);

  return screen;
}

static CTUI_WM_BATTERY_DEV *device(CTUI_WM_BATTERY *battery, const char *path,
                                   const char *model, const char *native,
                                   unsigned type, unsigned state,
                                   double percent) {
  CTUI_WM_BATTERY_DEV *dev = ctui_wm_battery_device(battery, path);
  dev->name = strdup(model);
  dev->native = strdup(native);
  dev->type = type;
  dev->state = state;
  dev->percent = percent;
  dev->warning = 1;
  dev->present = dev->loaded = 1;

  return dev;
}

static const char *field(const CTUI_JSON *value, const char *key) {
  return ctui_json_str(ctui_json_get(value, key), "?");
}

/* --- the bus side: tools/upower_fake.py, then without it --- */

static char g_json[8192];

static void bus_changed(CTUI_WM_BATTERY *battery, void *userdata) {
  (void)userdata;
  CTUI_BUF out = {0};

  ctui_wm_battery_json(battery, &out);
  snprintf(g_json, sizeof g_json, "%s", out.s);
  free(out.s);
}

static int json_has(void *text) { return strstr(g_json, text) != NULL; }

static int has_not(void *text) { return !strstr(g_json, text); }

static int all_loaded(void *arg) {
  CTUI_WM_BATTERY *battery = arg;
  int total = 0;

  for (int i = 0; i < battery->count; i++) {
    total += battery->devices[i].loaded;
  }

  return battery->loaded && total == 4 && battery->profile &&
         battery->agent_loaded && battery->blocker_count == 1;
}

static int no_daemon(void *arg) {
  CTUI_WM_BATTERY *battery = arg;
  return !battery->owner && !battery->profile && battery->logind;
}

/* powerdevil's AddInhibition replied: its cookie kept */
static int cookie_kept(void *arg) {
  const CTUI_WM_BATTERY *battery = arg;
  return battery->cookie != 0;
}

/* logind's Inhibit replied: the fd it hands over is ours */
static int fd_held(void *arg) {
  const CTUI_WM_BATTERY *battery = arg;
  return battery->inhibit_fd >= 0;
}

static void test_bus(void) {
  BUS_FAKE fake;
  if (bus_fake_open(&fake) != 0) {
    return;
  }

  CTUI_TEST_ASSERT(bus_fake_run(&fake, "upower",
                                "org.kde.Solid.PowerManagement.PolicyAgent",
                                NULL) == 0,
                   "the fake UPower is up");
  CTUI_WM_BATTERY battery;
  ctui_wm_battery_init(&battery);
  battery.changed = bus_changed;
  CTUI_TEST_ASSERT(ctui_wm_battery_bus(&battery, fake.bus) == 0 &&
                       ctui_wm_battery_session(&battery, fake.bus) == 0,
                   "followed on the bus");
  CTUI_TEST_ASSERT(bus_fake_until(&fake, all_loaded, &battery, 5000),
                   "devices, profiles and the agent's blockers read (%s)",
                   g_json);
  CTUI_TEST_ASSERT(
      strstr(g_json, "\"on_battery\":true") &&
          strstr(g_json, "{\"kind\":\"battery\",\"name\":\"BAT0\"") &&
          strstr(g_json, "\"state\":\"discharging\",\"time\":7200") &&
          strstr(g_json, "\"profile\":\"balanced\",\"profiles\":"
                         "[\"power-saver\",\"balanced\",\"performance\"]") &&
          strstr(g_json, "\"others\":[{\"app\":\"zen\",\"reason\":"
                         "\"Playing video\"}]") &&
          !strstr(g_json, "\"AC\""),
      "UPower's state as JSON (%s)", g_json);

  CTUI_TEST_ASSERT(ctui_wm_battery_set_profile(&battery, "nope") == -1 &&
                       ctui_wm_battery_set_profile(&battery, "performance") ==
                           0,
                   "a profile that isn't offered is refused");
  CTUI_TEST_ASSERT(
      bus_fake_until(&fake, json_has, "\"profile\":\"performance\"", 3000),
      "the daemon switched, its signal read back");

  bus_fake_signal(&fake, "upower", SIGUSR1);
  CTUI_TEST_ASSERT(bus_fake_until(&fake, json_has,
                                  "\"state\":\"charging\",\"time\":2700",
                                  3000) &&
                       strstr(g_json, "\"on_battery\":false"),
                   "plugged in: charging, time to full (%s)", g_json);
  bus_fake_signal(&fake, "upower", SIGUSR2);
  CTUI_TEST_ASSERT(bus_fake_until(&fake, has_not, "Fake Mouse", 3000),
                   "the mouse went away (DeviceRemoved)");
  bus_fake_signal(&fake, "upower", SIGUSR2);
  CTUI_TEST_ASSERT(bus_fake_until(&fake, json_has, "Fake Mouse", 3000),
                   "and came back (DeviceAdded)");

  CTUI_TEST_ASSERT(
      ctui_wm_battery_set_block(&battery, 1) == 0 &&
          bus_fake_logged(&fake, "upower", "AddInhibition", 3000) &&
          bus_fake_until(&fake, json_has, "\"on\":true", 3000),
      "the block is powerdevil's AddInhibition");
  /* the cookie first; then a while for what mustn't come (ours listed) */
  bus_fake_until(&fake, cookie_kept, &battery, 3000);
  bus_fake_settle(&fake, 100);
  CTUI_TEST_ASSERT(battery.cookie == 1 && battery.blocker_count == 1,
                   "its cookie kept, ours not among the others (%u, %d)",
                   battery.cookie, battery.blocker_count);
  CTUI_TEST_ASSERT(
      ctui_wm_battery_set_block(&battery, 0) == 0 &&
          bus_fake_logged(&fake, "upower", "ReleaseInhibition 1", 3000),
      "switched off: released by its cookie");

  /* UPower and powerdevil gone: nothing to show, the block is logind's */
  ctui_wm_battery_set_block(&battery, 1);
  bus_fake_logged(&fake, "upower", "AddInhibition 5", 3000);
  bus_fake_signal(&fake, "upower", SIGTERM);
  CTUI_TEST_ASSERT(bus_fake_until(&fake, no_daemon, &battery, 3000),
                   "the daemons gone: their state dropped, logind next");
  CTUI_TEST_ASSERT(
      bus_fake_run(&fake, "logind", "org.freedesktop.login1", NULL) == 0,
      "the fake logind is up");
  ctui_wm_battery_set_block(&battery, 0);
  CTUI_TEST_ASSERT(
      ctui_wm_battery_set_block(&battery, 1) == 0 &&
          bus_fake_logged(&fake, "logind", "Inhibit sleep:idle", 3000),
      "the block is logind's Inhibit");
  CTUI_TEST_ASSERT(bus_fake_until(&fake, fd_held, &battery, 3000),
                   "its fd held");
  long now = bus_fake_now_ms();

  CTUI_TEST_ASSERT(ctui_wm_battery_next_ms(&battery, now) == 0,
                   "logind's others are due at once");
  ctui_wm_battery_tick(&battery, now);
  CTUI_TEST_ASSERT(bus_fake_until(&fake, json_has,
                                  "{\"app\":\"Steam\",\"reason\":"
                                  "\"Downloading\"}",
                                  3000) &&
                       ctui_wm_battery_next_ms(&battery, now) > 0,
                   "polled: Steam blocks too; the next poll later (%s)",
                   g_json);
  ctui_wm_battery_set_block(&battery, 0);
  CTUI_TEST_ASSERT(battery.inhibit_fd < 0, "switched off: the fd closed");
  ctui_wm_battery_free(&battery);
  bus_fake_close(&fake);
}

int main(void) {
  ctui_log_init(E_ALL);

  /* --- the store --- */
  CTUI_WM_BATTERY battery;
  ctui_wm_battery_init(&battery);

  CTUI_JSON *msg = snapshot(&battery);
  const CTUI_JSON *json = ctui_json_get(msg, "battery");

  CTUI_TEST_ASSERT(!ctui_json_bool(ctui_json_get(json, "loaded"), 1) &&
                       ctui_json_get(json, "devices")->count == 0 &&
                       strcmp(field(json, "profile"), "") == 0,
                   "empty: not loaded, no devices, no profile daemon");
  ctui_json_free(msg);

  battery.loaded = 1;
  device(&battery, "/d/mouse", "Logitech PRO X 2", "hidpp_battery_0", 5, 2,
         55.4);
  CTUI_WM_BATTERY_DEV *kbd = device(&battery, "/d/kbd", "", "hid-kbd", 6, 2, 0);
  kbd->level = 7;
  CTUI_WM_BATTERY_DEV *dev =
      device(&battery, "/d/bat", "BAT0", "BAT0", CTUI_WM_UP_BATTERY, 1, 79.6);

  dev->power_supply = 1;
  dev->to_full = 3000;
  dev->to_empty = 9999;
  device(&battery, "/d/ac", "", "AC", CTUI_WM_UP_LINE_POWER, 0, 0);
  device(&battery, "/d/gone", "Old Pad", "x", 12, 2, 10)->present = 0;
  device(&battery, "/d/new", "New Pad", "y", 12, 2, 10)->loaded = 0;
  CTUI_TEST_ASSERT(ctui_wm_battery_device(&battery, "/d/mouse") ==
                           &battery.devices[0] &&
                       battery.count == 6,
                   "devices are found by path, not added twice");
  static const char *const profiles[] = {"power-saver", "balanced",
                                         "performance", NULL};

  ctui_wm_battery_set_profiles(&battery, profiles);
  battery.profile = strdup("balanced");
  battery.degraded = strdup("");

  msg = snapshot(&battery);
  json = ctui_json_get(msg, "battery");
  const CTUI_JSON *devs = ctui_json_get(json, "devices");

  CTUI_TEST_ASSERT(devs->count == 3,
                   "no line power, nothing absent, nothing unloaded");
  CTUI_TEST_ASSERT(
      strcmp(field(&devs->items[0], "name"), "BAT0") == 0 &&
          strcmp(field(&devs->items[1], "name"), "hid-kbd") == 0 &&
          strcmp(field(&devs->items[2], "name"), "Logitech PRO X 2") == 0,
      "the computer's own first, then by name; no model: the "
      "native path");
  CTUI_TEST_ASSERT(
      strcmp(field(&devs->items[0], "kind"), "battery") == 0 &&
          strcmp(field(&devs->items[0], "state"), "charging") == 0 &&
          ctui_json_num(ctui_json_get(&devs->items[0], "time"), 0) == 3000 &&
          ctui_json_num(ctui_json_get(&devs->items[0], "percent"), 0) == 80 &&
          ctui_json_bool(ctui_json_get(&devs->items[0], "supply"), 0),
      "charging: time to full, percent rounded");
  CTUI_TEST_ASSERT(
      strcmp(field(&devs->items[1], "kind"), "keyboard") == 0 &&
          strcmp(field(&devs->items[1], "level"), "high") == 0 &&
          strcmp(field(&devs->items[2], "level"), "") == 0 &&
          ctui_json_num(ctui_json_get(&devs->items[2], "time"), 1) == 0,
      "a coarse level by name, none for exact percentages; no time known");
  const CTUI_JSON *profile_list = ctui_json_get(json, "profiles");

  CTUI_TEST_ASSERT(strcmp(field(json, "profile"), "balanced") == 0 &&
                       profile_list->count == 3 &&
                       strcmp(ctui_json_str(&profile_list->items[0], ""),
                              "power-saver") == 0,
                   "the profile and its choices");
  ctui_json_free(msg);

  /* adding devices moves them: look it up again */
  dev = ctui_wm_battery_device(&battery, "/d/bat");
  dev->state = 2;
  dev->warning = 3;
  msg = snapshot(&battery);
  devs = ctui_json_get(ctui_json_get(msg, "battery"), "devices");
  CTUI_TEST_ASSERT(ctui_json_num(ctui_json_get(&devs->items[0], "time"), 0) ==
                           9999 &&
                       strcmp(field(&devs->items[0], "warning"), "low") == 0,
                   "discharging: time to empty; a low warning");
  ctui_json_free(msg);
  CTUI_TEST_ASSERT(ctui_wm_battery_remove(&battery, "/d/gone") == 0 &&
                       ctui_wm_battery_remove(&battery, "/d/gone") == -1 &&
                       battery.count == 5,
                   "removed once");
  dev = ctui_wm_battery_device(&battery, "/d/bat");
  dev->state = 1;
  dev->warning = 1;

  /* --- the widget, full layout --- */
  CTUI_WM_BATVIEW view = ctui_wm_batview_make();
  load(&battery, &view);
  CTUI_SCREEN *screen = render(&view, 5, 40);

  CTUI_TEST_ASSERT(
      ctui_test_row_contains(screen, 0, "saver  balanced  performance"),
      "the profiles as buttons");
  CTUI_TEST_ASSERT(ctui_test_row_contains(screen, 1, "🔋 BAT0") &&
                       ctui_test_row_contains(screen, 1, "0:50 ⚡ ▰▰▰▰▱  80%"),
                   "own battery: time to full, ⚡, bar, percent");
  CTUI_TEST_ASSERT(ctui_test_row_contains(screen, 2, "⌨  hid-kbd") &&
                       ctui_test_row_contains(screen, 2, "high") &&
                       !ctui_test_row_contains(screen, 2, "▱"),
                   "a level: no bar");
  CTUI_TEST_ASSERT(ctui_test_row_contains(screen, 3, "🖱  Logitech PRO X 2") &&
                       ctui_test_row_contains(screen, 3, "▰▰▰▱▱  55%") &&
                       !ctui_test_row_contains(screen, 3, ":"),
                   "a mouse: bar and percent, no time");
  ctui_screen_free(screen);

  char cmd[256];
  CTUI_TEST_ASSERT(ctui_wm_batview_click(&view, 0, 0, cmd, sizeof cmd) &&
                       strcmp(cmd,
                              "{\"cmd\":\"battery\",\"action\":"
                              "\"profile\",\"value\":\"power-saver\"}") == 0,
                   "\"saver\" picks power-saver");
  CTUI_TEST_ASSERT(ctui_wm_batview_click(&view, 0, 20, cmd, sizeof cmd) &&
                       strstr(cmd, "\"value\":\"performance\""),
                   "... \"performance\" performance");
  CTUI_TEST_ASSERT(!ctui_wm_batview_click(&view, 0, 6, cmd, sizeof cmd) &&
                       !ctui_wm_batview_click(&view, 1, 2, cmd, sizeof cmd),
                   "between buttons, a device row: nothing");

  /* --- one row --- */
  screen = render(&view, 1, 40);
  CTUI_TEST_ASSERT(ctui_test_row_contains(screen, 0, "🔋 80%⚡  ⌨ high  🖱 55%"),
                   "one row: every battery, ⚡ while charging");
  ctui_screen_free(screen);
  drawn_begin();
  screen = render(&view, 1, 40);
  CTUI_TEST_ASSERT(drawn_at(screen, 0, 0, 2) && drawn_at(screen, 0, 6, 2) &&
                       drawn_at(screen, 0, 10, 2) &&
                       drawn_at(screen, 0, 19, 2) &&
                       drawn_cells(screen, 0) == 8 &&
                       ctui_test_row_contains(screen, 0, "80%") &&
                       ctui_test_row_contains(screen, 0, "high") &&
                       ctui_test_row_contains(screen, 0, "55%"),
                   "in a look: battery, bolt, keyboard, mouse drawn, 2 cells "
                   "each");
  ctui_screen_free(screen);
  drawn_end();

  /* --- the sleep/lock block --- */
  msg = snapshot(&battery);
  const CTUI_JSON *blk = ctui_json_get(ctui_json_get(msg, "battery"), "block");

  CTUI_TEST_ASSERT(!ctui_json_bool(ctui_json_get(blk, "available"), 1) &&
                       !ctui_json_bool(ctui_json_get(blk, "on"), 1) &&
                       ctui_json_get(blk, "others")->count == 0,
                   "powerdevil not asked about yet: no block");
  ctui_json_free(msg);
  CTUI_TEST_ASSERT(ctui_wm_battery_set_block(&battery, 1) == -1 &&
                       !battery.block,
                   "... and it can't be switched on");
  battery.logind = 1;
  msg = snapshot(&battery);
  blk = ctui_json_get(ctui_json_get(msg, "battery"), "block");
  CTUI_TEST_ASSERT(ctui_json_bool(ctui_json_get(blk, "available"), 0) &&
                       ctui_wm_battery_next_ms(&battery, 5000) == 0,
                   "known to be missing: logind's block instead, its "
                   "inhibitors polled");
  ctui_json_free(msg);
  battery.logind = 0;
  CTUI_TEST_ASSERT(ctui_wm_battery_next_ms(&battery, 5000) == -1,
                   "with powerdevil: no polling");
  battery.agent_loaded = 1;
  battery.block = 1;
  ctui_wm_battery_add_blocker(&battery, "zen", "Playing video");
  ctui_wm_battery_add_blocker(&battery, "zen", "Playing video");
  ctui_wm_battery_add_blocker(&battery, "zen", "Playing audio");
  msg = snapshot(&battery);
  blk = ctui_json_get(ctui_json_get(msg, "battery"), "block");
  const CTUI_JSON *others = ctui_json_get(blk, "others");

  CTUI_TEST_ASSERT(
      ctui_json_bool(ctui_json_get(blk, "on"), 0) && others->count == 2 &&
          strcmp(field(&others->items[0], "app"), "zen") == 0 &&
          strcmp(field(&others->items[1], "reason"), "Playing audio") == 0,
      "on; the others, once per app and reason (sleep + idle are one)");
  ctui_json_free(msg);
  load(&battery, &view);
  screen = render(&view, 8, 40);
  CTUI_TEST_ASSERT(
      ctui_test_row_contains(screen, 1, "block sleep & lock: on") &&
          ctui_test_row_contains(screen, 2, "BAT0") &&
          ctui_test_row_contains(screen, 5, "zen: Playing video") &&
          ctui_test_row_contains(screen, 6, "zen: Playing audio"),
      "the switch under the profiles; the others after the "
      "batteries");
  ctui_screen_free(screen);
  CTUI_TEST_ASSERT(ctui_wm_batview_click(&view, 1, 3, cmd, sizeof cmd) &&
                       strcmp(cmd, "{\"cmd\":\"battery\",\"action\":"
                                   "\"block\",\"value\":0}") == 0,
                   "a click on the switch flips it");
  CTUI_TEST_ASSERT(ctui_wm_batview_click(&view, 0, 0, cmd, sizeof cmd) &&
                       strstr(cmd, "\"profile\""),
                   "the profiles still work");
  screen = render(&view, 1, 40);
  CTUI_TEST_ASSERT(ctui_test_row_contains(screen, 0, "☕  🔋 80%"),
                   "one row: ☕ first while it's on");
  ctui_screen_free(screen);
  drawn_begin();
  screen = render(&view, 1, 40);
  CTUI_TEST_ASSERT(drawn_at(screen, 0, 0, 2) && drawn_at(screen, 0, 4, 2),
                   "in a look: the cup drawn too");
  ctui_screen_free(screen);
  drawn_end();

  /* --- monitor brightness --- */
  CTUI_WM_DISPLAY *mon =
      ctui_wm_brightness_display(&battery.brightness, "display1");
  mon->label = strdup("Lenovo G27qc-30");
  mon->value = 7500;
  mon->max = 10000;
  mon->loaded = 1;
  ctui_wm_brightness_display(&battery.brightness, "display0"); /* not loaded */
  msg = snapshot(&battery);
  const CTUI_JSON *mons =
      ctui_json_get(ctui_json_get(msg, "battery"), "displays");

  CTUI_TEST_ASSERT(
      mons && mons->count == 1 &&
          strcmp(field(&mons->items[0], "name"), "display1") == 0 &&
          ctui_json_num(ctui_json_get(&mons->items[0], "percent"), 0) == 75,
      "displays: the loaded ones, as a percentage");
  ctui_json_free(msg);
  mon = ctui_wm_brightness_display(&battery.brightness, "display1");
  CTUI_TEST_ASSERT(
      ctui_wm_brightness_set(&battery.brightness, "display1", 130) == -1 &&
          mon->value == 10000,
      "set: clamped, applied to the store at once (-1: no bus "
      "to send it on)");
  ctui_wm_brightness_step(&battery.brightness, "display1", -5);
  ctui_wm_brightness_step(&battery.brightness, "display1", -5);
  CTUI_TEST_ASSERT(ctui_wm_brightness_percent(mon) == 90,
                   "steps build on each other");
  CTUI_TEST_ASSERT(
      ctui_wm_brightness_set(&battery.brightness, "nope", 50) == -1 &&
          ctui_wm_brightness_set(&battery.brightness, "display0", 50) == -1,
      "no such display, or one not loaded yet: nothing");

  load(&battery, &view);
  screen = render(&view, 8, 40);
  CTUI_TEST_ASSERT(ctui_test_row_contains(screen, 2, "☀ Lenovo G27qc") &&
                       ctui_test_row_contains(screen, 2, "━━━") &&
                       ctui_test_row_contains(screen, 2, "─  90%") &&
                       ctui_test_row_contains(screen, 3, "BAT0"),
                   "a brightness row under the switch, before the batteries");
  ctui_screen_free(screen);
  drawn_begin();
  screen = render(&view, 8, 40);
  CTUI_TEST_ASSERT(
      drawn_at(screen, 1, 20, 4) &&
          ctui_test_row_contains(screen, 1, "block sleep & lock:") &&
          !ctui_test_row_contains(screen, 1, " on"),
      "in a look: the switch a toggle");
  CTUI_TEST_ASSERT(drawn_at(screen, 2, 0, 2) && drawn_at(screen, 2, 17, 18) &&
                       ctui_test_cell(screen, 2, 3) == 'L' &&
                       ctui_test_row_contains(screen, 2, "90%"),
                   "... the sun and a slider on the brightness row");
  CTUI_TEST_ASSERT(drawn_at(screen, 3, 0, 2) && drawn_at(screen, 3, 30, 5) &&
                       ctui_test_row_contains(screen, 3, "BAT0") &&
                       !ctui_test_row_contains(screen, 3, "▰"),
                   "... a battery's pictogram and gauge");
  ctui_screen_free(screen);
  drawn_end();
  CTUI_TEST_ASSERT(ctui_wm_batview_click(&view, 1, 22, cmd, sizeof cmd) &&
                       strstr(cmd, "\"block\""),
                   "... the toggle flips the block");
  ctui_screen_free(render(&view, 8, 40)); /* the text layout's hits again */
  CTUI_TEST_ASSERT(
      ctui_wm_batview_mouse(&view, 2, 5, 1, cmd, sizeof cmd) &&
          strcmp(cmd, "{\"cmd\":\"battery\",\"action\":\"brightness\","
                      "\"display\":\"display1\",\"delta\":5}") == 0 &&
          ctui_wm_batview_mouse(&view, 2, 5, -1, cmd, sizeof cmd) &&
          strstr(cmd, "\"delta\":-5"),
      "the wheel anywhere on the row: a relative step");
  /* the bar: after "☀ " and the name (at most 40/3 = 13 columns) and a
   * space, up to the 4-wide level and its gap */
  CTUI_TEST_ASSERT(
      ctui_wm_batview_mouse(&view, 2, 16, 0, cmd, sizeof cmd) &&
          strstr(cmd, "\"value\":0}") &&
          ctui_wm_batview_mouse(&view, 2, 34, 0, cmd, sizeof cmd) &&
          strstr(cmd, "\"value\":100}"),
      "a click on the bar sets it: its first cell 0, its last "
      "100");
  CTUI_TEST_ASSERT(!ctui_wm_batview_mouse(&view, 2, 3, 0, cmd, sizeof cmd) &&
                       !ctui_wm_batview_mouse(&view, 0, 0, 1, cmd, sizeof cmd),
                   "a click on the name, the wheel on a profile: nothing");
  /* a drag: pressed on the bar (cols 16..34), then moved, off it too */
  CTUI_TEST_ASSERT(
      !ctui_wm_batview_drag(&view, CTUI_MOUSE_PRESS, 2, 25, cmd, sizeof cmd) &&
          !ctui_wm_batview_drag(&view, CTUI_MOUSE_MOTION, 2, 25, cmd,
                                sizeof cmd),
      "a press starts a drag; no move, nothing to send");
  CTUI_TEST_ASSERT(
      ctui_wm_batview_drag(&view, CTUI_MOUSE_MOTION, 5, 30, cmd, sizeof cmd) &&
          strcmp(cmd, "{\"cmd\":\"battery\",\"action\":"
                      "\"brightness\",\"display\":\"display1\","
                      "\"value\":78}") == 0,
      "a move sets the level under it, whatever the row (%s)", cmd);
  CTUI_TEST_ASSERT(
      ctui_wm_batview_drag(&view, CTUI_MOUSE_MOTION, 2, 60, cmd, sizeof cmd) &&
          strstr(cmd, "\"value\":100}") &&
          !ctui_wm_batview_drag(&view, CTUI_MOUSE_MOTION, 2, 70, cmd,
                                sizeof cmd) &&
          ctui_wm_batview_drag(&view, CTUI_MOUSE_MOTION, 2, -3, cmd,
                               sizeof cmd) &&
          strstr(cmd, "\"value\":0}"),
      "past its ends: clamped, and only sent once");
  ctui_wm_batview_drag(&view, CTUI_MOUSE_RELEASE, 2, 20, cmd, sizeof cmd);
  CTUI_TEST_ASSERT(
      !ctui_wm_batview_drag(&view, CTUI_MOUSE_MOTION, 2, 25, cmd, sizeof cmd),
      "released: moves do nothing");

  /* a second monitor with a shorter name: both bars start in one column */
  CTUI_WM_DISPLAY *mon2 =
      ctui_wm_brightness_display(&battery.brightness, "display0");
  mon2->label = strdup("LEN");
  mon2->value = 50;
  mon2->max = 100;
  mon2->loaded = 1;
  load(&battery, &view);
  screen = render(&view, 8, 40);
  int first = -1;
  int second = -1;

  for (int c = 39; c >= 0; c--) {
    uint32_t cell_ch = ctui_test_cell(screen, 2, c);
    uint32_t z = ctui_test_cell(screen, 3, c);

    first = cell_ch == 0x2501 || cell_ch == 0x2500 ? c : first; /* ━ ─ */
    second = z == 0x2501 || z == 0x2500 ? c : second;
  }

  CTUI_TEST_ASSERT(first == 16 && second == 16,
                   "names get one column (the widest, cut to a third): the "
                   "bars line up (%d, %d)",
                   first, second);
  ctui_screen_free(screen);
  ctui_wm_batview_drag(&view, CTUI_MOUSE_PRESS, 2, 3, cmd, sizeof cmd);
  CTUI_TEST_ASSERT(
      !ctui_wm_batview_drag(&view, CTUI_MOUSE_MOTION, 2, 25, cmd, sizeof cmd),
      "a press on the name starts no drag");

  /* no profile daemon, no batteries */
  ctui_wm_battery_free(&battery);
  battery.loaded = 1;
  load(&battery, &view);
  screen = render(&view, 3, 40);
  CTUI_TEST_ASSERT(ctui_test_row_contains(screen, 0, "no batteries") &&
                       view.hit_count == 0,
                   "nothing: the empty text, no buttons");
  ctui_screen_free(screen);

  ctui_wm_batview_clear(&view);
  ctui_wm_battery_free(&battery);
  test_block_state();
  test_bus();

  return ctui_test_summary();
}
