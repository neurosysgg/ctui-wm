/* plasma.c's press logic: which of plasmashell's shortcuts are ours, and
 * a double Meta (KWin's activateLauncherMenu plus kglobalaccel's shortcut)
 * counting once; the bus side -- the name dance around plasmashell's unit,
 * kglobalaccel registration, /PlasmaShell -- against tools/kde_fake.py on
 * a private bus (tests/bus_fake.h). */
/* mkdtemp(), kill(), usleep() are POSIX, not C11 */
#define _DEFAULT_SOURCE

#include "services/plasma.h"

#include "ctui.h"
#include "ctui_test.h"

#include "bus_fake.h"

/* --- the bus side: tools/kde_fake.py --- */

static int g_actions[3];

static void on_action(CTUI_WM_PLASMA_ACTION a, void *userdata) {
  (void)userdata;
  g_actions[a]++;
}

static int has_name(void *arg) { return ((CTUI_WM_PLASMA *)arg)->have_name; }

static int lost_name(void *arg) { return !((CTUI_WM_PLASMA *)arg)->want_name; }

static int counted(void *arg) { return g_actions[*(int *)arg] > 0; }

/* KWin's lone Meta: /PlasmaShell activateLauncherMenu */
static sd_bus_message *shell_call(BUS_FAKE *f, const char *iface,
                                  const char *member) {
  sd_bus_message *m = NULL;
  sd_bus_message_new_method_call(f->client, &m, "org.kde.plasmashell",
                                 "/PlasmaShell", iface, member);
  return bus_fake_call(f, m, 3000);
}

static void test_bus(void) {
  BUS_FAKE f;
  if (bus_fake_open(&f) != 0 || !bus_fake_client(&f)) {
    bus_fake_close(&f);
    return;
  }
  CTUI_TEST_ASSERT(bus_fake_run(&f, "kde", "org.kde.KSplash", NULL) == 0,
                   "the fake KDE is up");
  CTUI_WM_PLASMA p;
  ctui_wm_plasma_init(&p);
  p.action = on_action;
  ctui_wm_plasma_set(&p, 1, 1);
  CTUI_TEST_ASSERT(ctui_wm_plasma_bus(&p, f.bus) == 0, "on the bus");
  CTUI_TEST_ASSERT(
      bus_fake_logged(&f, "kde", "LoadUnit plasma-plasmashell.service", 3000) &&
          bus_fake_until(&f, has_name, &p, 3000) &&
          strcmp(p.unit_state, "inactive") == 0,
      "plasmashell's unit inactive: the name is ours");
  CTUI_TEST_ASSERT(
      bus_fake_logged(&f, "kde",
                      "setShortcut plasmashell/activate application launcher",
                      3000) &&
          bus_fake_logged(&f, "kde",
                          "setShortcut plasmashell/show-on-mouse-pos", 3000) &&
          bus_fake_logged(&f, "kde", "setStage desktop", 3000),
      "both shortcuts taken over, ksplash told");

  int which = CTUI_WM_PLASMA_LAUNCHER;
  bus_fake_signal(&f, "kde", SIGUSR2);
  CTUI_TEST_ASSERT(bus_fake_until(&f, counted, &which, 3000),
                   "the launcher's shortcut: our launcher");
  sd_bus_message *r =
      shell_call(&f, "org.kde.PlasmaShell", "activateLauncherMenu");
  CTUI_TEST_ASSERT(r && !sd_bus_message_is_method_error(r, NULL) &&
                       g_actions[CTUI_WM_PLASMA_LAUNCHER] == 1,
                   "KWin's Meta right after: the same press, dropped");
  sd_bus_message_unref(r);
  usleep(CTUI_WM_PLASMA_REPEAT_MS * 1000);
  r = shell_call(&f, "org.kde.PlasmaShell", "activateLauncherMenu");
  CTUI_TEST_ASSERT(g_actions[CTUI_WM_PLASMA_LAUNCHER] == 2,
                   "a later Meta: counted");
  sd_bus_message_unref(r);
  which = CTUI_WM_PLASMA_CLIPBOARD;
  bus_fake_signal(&f, "kde", SIGHUP);
  CTUI_TEST_ASSERT(bus_fake_until(&f, counted, &which, 3000),
                   "Meta+V: our clipboard popup");
  r = shell_call(&f, "org.kde.PlasmaShell", "toggleDashboard");
  CTUI_TEST_ASSERT(r && sd_bus_message_is_method_error(r, NULL),
                   "the rest of plasmashell's methods: refused");
  sd_bus_message_unref(r);
  r = shell_call(&f, "org.freedesktop.DBus.Introspectable", "Introspect");
  const char *xml = "";
  CTUI_TEST_ASSERT(r && sd_bus_message_read(r, "s", &xml) >= 0 &&
                       strstr(xml, "activateLauncherMenu"),
                   "introspected");
  sd_bus_message_unref(r);

  /* plasmashell starting: the shortcuts and the name given back */
  bus_fake_signal(&f, "kde", SIGUSR1);
  CTUI_TEST_ASSERT(
      bus_fake_until(&f, lost_name, &p, 3000) &&
          bus_fake_logged(&f, "kde",
                          "setInactive plasmashell/activate application "
                          "launcher",
                          3000) &&
          !p.have_name,
      "plasmashell starting: everything given back");
  bus_fake_signal(&f, "kde", SIGUSR1);
  CTUI_TEST_ASSERT(bus_fake_until(&f, has_name, &p, 3000),
                   "stopped again: ours again");
  ctui_wm_plasma_set(&p, 1, 0);
  CTUI_TEST_ASSERT(bus_fake_logged(&f, "kde",
                                   "setInactive plasmashell/show-on-mouse-pos",
                                   3000),
                   "the clipboard's not wanted any more: given back");
  ctui_wm_plasma_free(&p);
  bus_fake_close(&f);

  /* no systemd on the bus: queued for the name all the same */
  if (bus_fake_open(&f) != 0) {
    return;
  }
  bus_fake_run(&f, "kde", "org.kde.KSplash", "--no-systemd", NULL);
  ctui_wm_plasma_init(&p);
  ctui_wm_plasma_bus(&p, f.bus);
  CTUI_TEST_ASSERT(bus_fake_until(&f, has_name, &p, 3000) && !p.unit_path[0],
                   "no systemd: the name taken anyway");
  ctui_wm_plasma_free(&p);
  bus_fake_close(&f);
}

int main(void) {
  ctui_log_init(E_ALL);

  CTUI_WM_PLASMA p;
  ctui_wm_plasma_init(&p);
  CTUI_TEST_ASSERT(ctui_wm_plasma_pressed(&p, "plasmashell",
                                          CTUI_WM_PLASMA_LAUNCHER_ACTION,
                                          1000) == CTUI_WM_PLASMA_NONE,
                   "nothing taken over: a press is someone else's");

  ctui_wm_plasma_set(&p, 1, 1); /* no bus: only the flags */
  CTUI_TEST_ASSERT(ctui_wm_plasma_pressed(&p, "plasmashell",
                                          CTUI_WM_PLASMA_LAUNCHER_ACTION,
                                          1000) == CTUI_WM_PLASMA_LAUNCHER,
                   "the launcher's shortcut toggles the launcher");
  CTUI_TEST_ASSERT(
      ctui_wm_plasma_pressed(&p, "plasmashell", CTUI_WM_PLASMA_LAUNCHER_ACTION,
                             1000 + CTUI_WM_PLASMA_REPEAT_MS - 1) ==
          CTUI_WM_PLASMA_NONE,
      "the same Meta arriving a second way is dropped");
  CTUI_TEST_ASSERT(ctui_wm_plasma_pressed(&p, "plasmashell",
                                          CTUI_WM_PLASMA_CLIPBOARD_ACTION,
                                          1100) == CTUI_WM_PLASMA_CLIPBOARD,
                   "Meta+V right after isn't a repeat of Meta");
  CTUI_TEST_ASSERT(ctui_wm_plasma_pressed(&p, "plasmashell",
                                          CTUI_WM_PLASMA_LAUNCHER_ACTION,
                                          1000 + CTUI_WM_PLASMA_REPEAT_MS) ==
                       CTUI_WM_PLASMA_LAUNCHER,
                   "a real second Meta toggles it again");
  CTUI_TEST_ASSERT(ctui_wm_plasma_pressed(&p, "kwin", "Window Close", 5000) ==
                       CTUI_WM_PLASMA_NONE,
                   "another component's shortcut isn't ours");
  CTUI_TEST_ASSERT(ctui_wm_plasma_pressed(&p, "plasmashell",
                                          "manage activities",
                                          5000) == CTUI_WM_PLASMA_NONE,
                   "nor is another plasmashell action");

  ctui_wm_plasma_set(&p, 1, 0);
  CTUI_TEST_ASSERT(ctui_wm_plasma_pressed(&p, "plasmashell",
                                          CTUI_WM_PLASMA_CLIPBOARD_ACTION,
                                          9000) == CTUI_WM_PLASMA_NONE,
                   "clipboard off: Meta+V isn't taken over");

  ctui_wm_plasma_free(&p);
  test_bus();
  ctui_log_shutdown();
  return ctui_test_summary();
}
