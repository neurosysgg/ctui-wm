/* The OSD state (osd.c) driven through ctui_wm_osd_call() as the DBus
 * layer would, its JSON, and the popup widget (widgets/osdview.c)
 * rendering it; its object called on a private bus (tests/bus_fake.h).
 * The name dance around plasmashell's unit is covered live -- see
 * HISTORY.md. */
/* setenv(), mkdtemp() (drawn_fixture.h), kill() are POSIX, not C11 */
#define _DEFAULT_SOURCE

#include "services/osd.h"
#include "widgets/osdview.h"

#include "bus_fake.h"
#include "drawn_fixture.h"

#include "ctui.h"
#include "ctui_test.h"

#include <stdlib.h>
#include <string.h>

static int g_changes;
static void count_change(void *userdata) {
  (void)userdata;
  g_changes++;
}

static void fill_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  self->w = comp->cols;
  self->h = comp->rows;
}

static void load(const CTUI_WM_OSD *osd, CTUI_WM_OSDVIEW *view) {
  CTUI_BUF buf = {0};
  ctui_wm_osd_json(osd, &buf);
  char err[128] = "";
  CTUI_JSON *msg = ctui_json_parse(buf.s, err, sizeof err);

  CTUI_TEST_ASSERT(msg && ctui_wm_osdview_load(view, msg),
                   "OSD JSON parses into the view");
  ctui_json_free(msg);
  free(buf.s);
}

/* kded6 calling /org/kde/osdService on a private bus */
static sd_bus_message *osd_call(BUS_FAKE *fake, const char *iface,
                                const char *member) {
  sd_bus_message *msg = NULL;
  const char *us = NULL;

  sd_bus_get_unique_name(fake->bus, &us);
  sd_bus_message_new_method_call(fake->client, &msg, us, "/org/kde/osdService",
                                 iface, member);
  return msg;
}

static void test_bus(void) {
  BUS_FAKE fake;
  if (bus_fake_open(&fake) != 0 || !bus_fake_client(&fake)) {
    bus_fake_close(&fake);
    return;
  }

  CTUI_WM_OSD osd;
  ctui_wm_osd_init(&osd);
  CTUI_TEST_ASSERT(ctui_wm_osd_bus(&osd, fake.bus) == 0, "exported");
  sd_bus_message *msg = osd_call(&fake, "org.kde.osdService", "volumeChanged");
  sd_bus_message_append(msg, "ii", 45, 150);
  sd_bus_message *reply = bus_fake_call(&fake, msg, 3000);

  CTUI_TEST_ASSERT(reply && !sd_bus_message_is_method_error(reply, NULL) &&
                       osd.visible && osd.value == 45 && osd.max == 150,
                   "volumeChanged(ii): shown, its maximum kept");
  sd_bus_message_unref(reply);
  msg = osd_call(&fake, "org.kde.osdService", "screenBrightnessChanged");
  sd_bus_message_append(msg, "issi(iiii)", 70, "display1", "DELL U2720Q", 0, 0,
                        0, 3840, 2160);
  reply = bus_fake_call(&fake, msg, 3000);
  CTUI_TEST_ASSERT(reply && !sd_bus_message_is_method_error(reply, NULL) &&
                       osd.value == 70 && strcmp(osd.text, "DELL U2720Q") == 0,
                   "a struct among the arguments: skipped, the rest read");
  sd_bus_message_unref(reply);
  msg = osd_call(&fake, "org.kde.osdService", "frobnicate");
  reply = bus_fake_call(&fake, msg, 3000);
  CTUI_TEST_ASSERT(reply &&
                       sd_bus_message_is_method_error(
                           reply, "org.freedesktop.DBus.Error.UnknownMethod"),
                   "an unknown method: refused");
  sd_bus_message_unref(reply);
  msg = osd_call(&fake, "org.freedesktop.DBus.Introspectable", "Introspect");
  reply = bus_fake_call(&fake, msg, 3000);
  const char *xml = "";

  CTUI_TEST_ASSERT(reply && sd_bus_message_read(reply, "s", &xml) >= 0 &&
                       strstr(xml, "volumeChanged"),
                   "introspected: its methods listed");
  sd_bus_message_unref(reply);
  msg = osd_call(&fake, "org.example.Other", "volumeChanged");
  reply = bus_fake_call(&fake, msg, 3000);
  CTUI_TEST_ASSERT(reply && sd_bus_message_is_method_error(reply, NULL),
                   "another interface: not ours");
  sd_bus_message_unref(reply);
  msg = osd_call(&fake, "org.kde.osdService", "hide");
  reply = bus_fake_call(&fake, msg, 3000);
  CTUI_TEST_ASSERT(reply && !osd.visible, "hide");
  sd_bus_message_unref(reply);
  ctui_wm_osd_free(&osd);
  bus_fake_close(&fake);
}

int main(void) {
  ctui_log_init(E_ALL);

  CTUI_WM_OSD osd;
  ctui_wm_osd_init(&osd);
  osd.changed = count_change;
  osd.timeout_ms = 1000;

  CTUI_WM_OSD_ARGS vol = {.ints = {60, 150}, .int_count = 2};
  CTUI_TEST_ASSERT(ctui_wm_osd_call(&osd, "volumeChanged", &vol, 0) == 0 &&
                       osd.visible && osd.value == 60 && osd.max == 150 &&
                       strcmp(osd.label, "Volume") == 0 &&
                       strcmp(osd.icon, "audio-volume-medium") == 0 &&
                       g_changes == 1,
                   "volumeChanged(ii): value of max, icon by level");
  CTUI_WM_OSD_ARGS mute = {.ints = {0}, .int_count = 1};
  unsigned seq = osd.seq;

  ctui_wm_osd_call(&osd, "volumeChanged", &mute, 500);
  CTUI_TEST_ASSERT(osd.max == 100 &&
                       strcmp(osd.icon, "audio-volume-muted") == 0 &&
                       osd.seq == seq + 1 && osd.until_ms == 1500,
                   "volumeChanged(i): max 100, a repeat extends the timeout");

  CTUI_WM_OSD_ARGS layout = {.strs = {"English (US)"}, .str_count = 1};
  ctui_wm_osd_call(&osd, "kbdLayoutChanged", &layout, 600);
  CTUI_TEST_ASSERT(osd.value == -1 && strcmp(osd.text, "English (US)") == 0,
                   "kbdLayoutChanged: a text OSD");
  CTUI_WM_OSD_ARGS bool_args = {.bools = {1}, .bool_count = 1};

  ctui_wm_osd_call(&osd, "bluetoothEnabledChanged", &bool_args, 600);
  CTUI_TEST_ASSERT(strcmp(osd.text, "Bluetooth on") == 0, "on/off switches");
  CTUI_WM_OSD_ARGS scr = {.ints = {40, 1},
                          .int_count = 2,
                          .strs = {"DP-1", "Dell \"U27\""},
                          .str_count = 2};

  ctui_wm_osd_call(&osd, "screenBrightnessChanged", &scr, 600);
  CTUI_TEST_ASSERT(osd.value == 40 && strcmp(osd.text, "Dell \"U27\"") == 0,
                   "screenBrightnessChanged: value + the display's label");
  CTUI_WM_OSD_ARGS none = {0};

  CTUI_TEST_ASSERT(ctui_wm_osd_call(&osd, "selfDestruct", &none, 600) == -1,
                   "unknown methods are refused");

  CTUI_TEST_ASSERT(ctui_wm_osd_next_ms(&osd, 1000) == 600 &&
                       !ctui_wm_osd_tick(&osd, 1599) && osd.visible,
                   "still up before its time");
  CTUI_TEST_ASSERT(ctui_wm_osd_tick(&osd, 1600) && !osd.visible &&
                       ctui_wm_osd_next_ms(&osd, 1600) == -1,
                   "hides when the time is up");
  ctui_wm_osd_call(&osd, "volumeChanged", &vol, 2000);
  g_changes = 0;
  ctui_wm_osd_call(&osd, "hide", &none, 2100);
  CTUI_TEST_ASSERT(!osd.visible && g_changes == 1, "hide()");

  /* --- the view --- */
  ctui_wm_osd_call(&osd, "volumeChanged", &vol, 3000);
  CTUI_WM_OSDVIEW view = ctui_wm_osdview_make();
  load(&osd, &view);
  int rows = 3;
  int cols = 40;
  CTUI_SCREEN *screen = ctui_screen_create(rows, cols);
  CTUI_WIDGET widget =
      ctui_widget_make(0, 0, 0, 0, &view, ctui_wm_osdview_render, fill_layout);
  CTUI_WIDGET *widgets[] = {&widget};
  CTUI_APP app;
  ctui_app_init(&app, widgets, 1, rows, cols);
  ctui_app_render(&app, screen);
  /* " Volume  " = 9 cols, the number field is "150%" = 4, gaps 3: bar =
   * 40 - 9 - 4 - 3 = 24, 60 of 150 -> 9 cells filled */
  CTUI_TEST_ASSERT(ctui_test_row_contains(screen, 1, " Volume  ") &&
                       ctui_test_row_contains(screen, 1, " 60% ") &&
                       ctui_test_cell(screen, 1, 9) == 0x2588 &&
                       ctui_test_cell(screen, 1, 17) == 0x2588 &&
                       ctui_test_cell(screen, 1, 18) == 0x2591 &&
                       ctui_test_cell(screen, 1, 32) == 0x2591 &&
                       ctui_test_cell(screen, 1, 38) == '%',
                   "a bar of value/max, the number right-aligned");
  drawn_begin();
  ctui_app_render(&app, screen);
  CTUI_TEST_ASSERT(drawn_at(screen, 1, 9, 24) &&
                       ctui_test_row_contains(screen, 1, " Volume  ") &&
                       ctui_test_row_contains(screen, 1, " 60% "),
                   "in a look: the bar drawn over its cells");
  drawn_end();

  /* 95 -> 100 of 100: same bar length, number ends in the same column */
  CTUI_WM_OSD_ARGS v95 = {.ints = {95}, .int_count = 1};
  CTUI_WM_OSD_ARGS v100 = {.ints = {100}, .int_count = 1};

  ctui_wm_osd_call(&osd, "volumeChanged", &v95, 3000);
  load(&osd, &view);
  ctui_app_render(&app, screen);
  uint32_t end95 = ctui_test_cell(screen, 1, 32);
  uint32_t pct95 = ctui_test_cell(screen, 1, 38);

  ctui_wm_osd_call(&osd, "volumeChanged", &v100, 3000);
  load(&osd, &view);
  ctui_app_render(&app, screen);
  CTUI_TEST_ASSERT(end95 == 0x2591 && pct95 == '%' &&
                       ctui_test_cell(screen, 1, 32) == 0x2588 &&
                       ctui_test_cell(screen, 1, 33) == ' ' &&
                       ctui_test_cell(screen, 1, 38) == '%',
                   "95 and 100 percent: the bar keeps its length");

  ctui_wm_osd_call(&osd, "kbdLayoutChanged", &layout, 3100);
  load(&osd, &view);
  ctui_app_render(&app, screen);
  CTUI_TEST_ASSERT(ctui_test_row_contains(screen, 1, "English (US)") &&
                       ctui_test_cell(screen, 1, 14) == 'E',
                   "text centered");
  ctui_app_free(&app);
  ctui_screen_free(screen);
  test_bus();

  return ctui_test_summary();
}
