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

static void load(const CTUI_WM_OSD *o, CTUI_WM_OSDVIEW *ov) {
  CTUI_BUF b = {0};
  ctui_wm_osd_json(o, &b);
  char err[128] = "";
  CTUI_JSON *msg = ctui_json_parse(b.s, err, sizeof err);
  CTUI_TEST_ASSERT(msg && ctui_wm_osdview_load(ov, msg),
                   "OSD JSON parses into the view");
  ctui_json_free(msg);
  free(b.s);
}

/* kded6 calling /org/kde/osdService on a private bus */
static sd_bus_message *osd_call(BUS_FAKE *f, const char *iface,
                                const char *member) {
  sd_bus_message *m = NULL;
  const char *us = NULL;
  sd_bus_get_unique_name(f->bus, &us);
  sd_bus_message_new_method_call(f->client, &m, us, "/org/kde/osdService",
                                 iface, member);
  return m;
}

static void test_bus(void) {
  BUS_FAKE f;
  if (bus_fake_open(&f) != 0 || !bus_fake_client(&f)) {
    bus_fake_close(&f);
    return;
  }
  CTUI_WM_OSD o;
  ctui_wm_osd_init(&o);
  CTUI_TEST_ASSERT(ctui_wm_osd_bus(&o, f.bus) == 0, "exported");
  sd_bus_message *m = osd_call(&f, "org.kde.osdService", "volumeChanged");
  sd_bus_message_append(m, "ii", 45, 150);
  sd_bus_message *r = bus_fake_call(&f, m, 3000);
  CTUI_TEST_ASSERT(r && !sd_bus_message_is_method_error(r, NULL) && o.visible &&
                       o.value == 45 && o.max == 150,
                   "volumeChanged(ii): shown, its maximum kept");
  sd_bus_message_unref(r);
  m = osd_call(&f, "org.kde.osdService", "screenBrightnessChanged");
  sd_bus_message_append(m, "issi(iiii)", 70, "display1", "DELL U2720Q", 0, 0, 0,
                        3840, 2160);
  r = bus_fake_call(&f, m, 3000);
  CTUI_TEST_ASSERT(r && !sd_bus_message_is_method_error(r, NULL) &&
                       o.value == 70 && strcmp(o.text, "DELL U2720Q") == 0,
                   "a struct among the arguments: skipped, the rest read");
  sd_bus_message_unref(r);
  m = osd_call(&f, "org.kde.osdService", "frobnicate");
  r = bus_fake_call(&f, m, 3000);
  CTUI_TEST_ASSERT(r && sd_bus_message_is_method_error(
                            r, "org.freedesktop.DBus.Error.UnknownMethod"),
                   "an unknown method: refused");
  sd_bus_message_unref(r);
  m = osd_call(&f, "org.freedesktop.DBus.Introspectable", "Introspect");
  r = bus_fake_call(&f, m, 3000);
  const char *xml = "";
  CTUI_TEST_ASSERT(r && sd_bus_message_read(r, "s", &xml) >= 0 &&
                       strstr(xml, "volumeChanged"),
                   "introspected: its methods listed");
  sd_bus_message_unref(r);
  m = osd_call(&f, "org.example.Other", "volumeChanged");
  r = bus_fake_call(&f, m, 3000);
  CTUI_TEST_ASSERT(r && sd_bus_message_is_method_error(r, NULL),
                   "another interface: not ours");
  sd_bus_message_unref(r);
  m = osd_call(&f, "org.kde.osdService", "hide");
  r = bus_fake_call(&f, m, 3000);
  CTUI_TEST_ASSERT(r && !o.visible, "hide");
  sd_bus_message_unref(r);
  ctui_wm_osd_free(&o);
  bus_fake_close(&f);
}

int main(void) {
  ctui_log_init(E_ALL);

  CTUI_WM_OSD o;
  ctui_wm_osd_init(&o);
  o.changed = count_change;
  o.timeout_ms = 1000;

  CTUI_WM_OSD_ARGS vol = {.ints = {60, 150}, .int_count = 2};
  CTUI_TEST_ASSERT(
      ctui_wm_osd_call(&o, "volumeChanged", &vol, 0) == 0 && o.visible &&
          o.value == 60 && o.max == 150 && strcmp(o.label, "Volume") == 0 &&
          strcmp(o.icon, "audio-volume-medium") == 0 && g_changes == 1,
      "volumeChanged(ii): value of max, icon by level");
  CTUI_WM_OSD_ARGS mute = {.ints = {0}, .int_count = 1};
  unsigned seq = o.seq;
  ctui_wm_osd_call(&o, "volumeChanged", &mute, 500);
  CTUI_TEST_ASSERT(o.max == 100 && strcmp(o.icon, "audio-volume-muted") == 0 &&
                       o.seq == seq + 1 && o.until_ms == 1500,
                   "volumeChanged(i): max 100, a repeat extends the timeout");

  CTUI_WM_OSD_ARGS layout = {.strs = {"English (US)"}, .str_count = 1};
  ctui_wm_osd_call(&o, "kbdLayoutChanged", &layout, 600);
  CTUI_TEST_ASSERT(o.value == -1 && strcmp(o.text, "English (US)") == 0,
                   "kbdLayoutChanged: a text OSD");
  CTUI_WM_OSD_ARGS bt = {.bools = {1}, .bool_count = 1};
  ctui_wm_osd_call(&o, "bluetoothEnabledChanged", &bt, 600);
  CTUI_TEST_ASSERT(strcmp(o.text, "Bluetooth on") == 0, "on/off switches");
  CTUI_WM_OSD_ARGS scr = {.ints = {40, 1},
                          .int_count = 2,
                          .strs = {"DP-1", "Dell \"U27\""},
                          .str_count = 2};
  ctui_wm_osd_call(&o, "screenBrightnessChanged", &scr, 600);
  CTUI_TEST_ASSERT(o.value == 40 && strcmp(o.text, "Dell \"U27\"") == 0,
                   "screenBrightnessChanged: value + the display's label");
  CTUI_WM_OSD_ARGS none = {0};
  CTUI_TEST_ASSERT(ctui_wm_osd_call(&o, "selfDestruct", &none, 600) == -1,
                   "unknown methods are refused");

  CTUI_TEST_ASSERT(ctui_wm_osd_next_ms(&o, 1000) == 600 &&
                       !ctui_wm_osd_tick(&o, 1599) && o.visible,
                   "still up before its time");
  CTUI_TEST_ASSERT(ctui_wm_osd_tick(&o, 1600) && !o.visible &&
                       ctui_wm_osd_next_ms(&o, 1600) == -1,
                   "hides when the time is up");
  ctui_wm_osd_call(&o, "volumeChanged", &vol, 2000);
  g_changes = 0;
  ctui_wm_osd_call(&o, "hide", &none, 2100);
  CTUI_TEST_ASSERT(!o.visible && g_changes == 1, "hide()");

  /* --- the view --- */
  ctui_wm_osd_call(&o, "volumeChanged", &vol, 3000);
  CTUI_WM_OSDVIEW ov = ctui_wm_osdview_make();
  load(&o, &ov);
  int rows = 3, cols = 40;
  CTUI_SCREEN *screen = ctui_screen_create(rows, cols);
  CTUI_WIDGET w =
      ctui_widget_make(0, 0, 0, 0, &ov, ctui_wm_osdview_render, fill_layout);
  CTUI_WIDGET *widgets[] = {&w};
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
  ctui_wm_osd_call(&o, "volumeChanged", &v95, 3000);
  load(&o, &ov);
  ctui_app_render(&app, screen);
  uint32_t end95 = ctui_test_cell(screen, 1, 32),
           pct95 = ctui_test_cell(screen, 1, 38);
  ctui_wm_osd_call(&o, "volumeChanged", &v100, 3000);
  load(&o, &ov);
  ctui_app_render(&app, screen);
  CTUI_TEST_ASSERT(end95 == 0x2591 && pct95 == '%' &&
                       ctui_test_cell(screen, 1, 32) == 0x2588 &&
                       ctui_test_cell(screen, 1, 33) == ' ' &&
                       ctui_test_cell(screen, 1, 38) == '%',
                   "95 and 100 percent: the bar keeps its length");

  ctui_wm_osd_call(&o, "kbdLayoutChanged", &layout, 3100);
  load(&o, &ov);
  ctui_app_render(&app, screen);
  CTUI_TEST_ASSERT(ctui_test_row_contains(screen, 1, "English (US)") &&
                       ctui_test_cell(screen, 1, 14) == 'E',
                   "text centered");
  ctui_app_free(&app);
  ctui_screen_free(screen);
  test_bus();
  return ctui_test_summary();
}
