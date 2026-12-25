/* ctui-web's cases against fixtures.sh's site on 127.0.0.1:8792 */
#include "screens.h"
#include <string.h>

#define K(lit) CTUI_HS_KEYS(lit)

static const CTUI_HARNESS_STEP home_[] = {
    CTUI_HS_UNTIL("the web the way it was"), CTUI_HS_NIDLE, CTUI_HS_DUMP,
    CTUI_HS_END};

static const CTUI_HARNESS_STEP page_[] = {CTUI_HS_UNTIL("Test home"),
                                          CTUI_HS_NIDLE,
                                          CTUI_HS_DUMP,
                                          CTUI_HS_NKEY("tab tab"),
                                          CTUI_HS_NIDLE,
                                          CTUI_HS_DUMP,
                                          CTUI_HS_NKEY("enter"),
                                          CTUI_HS_UNTIL("Back to home"),
                                          CTUI_HS_NIDLE,
                                          CTUI_HS_NIDLE,
                                          CTUI_HS_DUMP,
                                          CTUI_HS_NKEY("backspace"),
                                          CTUI_HS_UNTIL("A paragraph with"),
                                          CTUI_HS_NIDLE,
                                          CTUI_HS_NIDLE,
                                          CTUI_HS_DUMP,
                                          CTUI_HS_NKEY("r"),
                                          CTUI_HS_NIDLE,
                                          CTUI_HS_DUMP,
                                          CTUI_HS_END};

static const CTUI_HARNESS_STEP addr_[] = {CTUI_HS_UNTIL("Test home"),
                                          CTUI_HS_NIDLE,
                                          CTUI_HS_NKEY("ctrl+l"),
                                          CTUI_HS_NIDLE,
                                          CTUI_HS_DUMP,
                                          CTUI_HS_NKEY("t w o . h t m l"),
                                          CTUI_HS_NIDLE,
                                          CTUI_HS_DUMP,
                                          CTUI_HS_NKEY("enter"),
                                          CTUI_HS_NIDLE,
                                          CTUI_HS_DUMP,
                                          CTUI_HS_NLIST("ui/w"),
                                          CTUI_HS_END};

static const CTUI_HARNESS_STEP menus_[] = {CTUI_HS_UNTIL("Test home"),
                                           CTUI_HS_NIDLE,
                                           CTUI_HS_NKEY("F10"),
                                           CTUI_HS_NIDLE,
                                           CTUI_HS_DUMP,
                                           CTUI_HS_NKEY("right"),
                                           CTUI_HS_NIDLE,
                                           CTUI_HS_DUMP,
                                           CTUI_HS_NKEY("right"),
                                           CTUI_HS_NIDLE,
                                           CTUI_HS_DUMP,
                                           CTUI_HS_NKEY("esc"),
                                           CTUI_HS_NKEY("esc"),
                                           CTUI_HS_NIDLE,
                                           CTUI_HS_DUMP,
                                           CTUI_HS_END};

static const CTUI_HARNESS_STEP tabs_[] = {CTUI_HS_UNTIL("Test home"),
                                          CTUI_HS_NIDLE,
                                          K("\x1b"
                                            "[116;5u"),
                                          CTUI_HS_QUIET,
                                          CTUI_HS_DUMP,
                                          K(CTUI_HK_ESC),
                                          CTUI_HS_QUIET,
                                          K("\x1b"
                                            "[6;5~"),
                                          CTUI_HS_QUIET,
                                          CTUI_HS_DUMP,
                                          K("\x1b"
                                            "[119;5u"),
                                          CTUI_HS_QUIET,
                                          CTUI_HS_DUMP,
                                          CTUI_HS_END};

static const CTUI_HARNESS_STEP insp_[] = {CTUI_HS_UNTIL("Test home"),
                                          CTUI_HS_NIDLE,
                                          CTUI_HS_NKEY("t"),
                                          CTUI_HS_NIDLE,
                                          CTUI_HS_DUMP,
                                          CTUI_HS_NKEY("tab down down right"),
                                          CTUI_HS_NIDLE,
                                          CTUI_HS_DUMP,
                                          CTUI_HS_NKEY("2"),
                                          CTUI_HS_NIDLE,
                                          CTUI_HS_DUMP,
                                          CTUI_HS_NKEY("3"),
                                          CTUI_HS_NIDLE,
                                          CTUI_HS_DUMP,
                                          CTUI_HS_NKEY("4"),
                                          CTUI_HS_NIDLE,
                                          CTUI_HS_DUMP,
                                          CTUI_HS_NKEY("t"),
                                          CTUI_HS_NKEY("s l i enter"),
                                          CTUI_HS_NIDLE,
                                          CTUI_HS_DUMP,
                                          CTUI_HS_NKEY("n"),
                                          CTUI_HS_NIDLE,
                                          CTUI_HS_DUMP,
                                          CTUI_HS_END};

static const CTUI_HARNESS_STEP form_[] = {CTUI_HS_UNTIL("A form"),
                                          CTUI_HS_NIDLE,
                                          CTUI_HS_NKEY("tab"),
                                          CTUI_HS_NKEY("x y"),
                                          CTUI_HS_NIDLE,
                                          CTUI_HS_DUMP,
                                          CTUI_HS_NKEY("tab tab"),
                                          CTUI_HS_NIDLE,
                                          CTUI_HS_DUMP,
                                          CTUI_HS_END};

static const CTUI_HARNESS_STEP script_[] = {CTUI_HS_UNTIL("scripts: 1 run"),
                                            CTUI_HS_NIDLE,
                                            CTUI_HS_DUMP,
                                            CTUI_HS_NKEY("t 4"),
                                            CTUI_HS_NIDLE,
                                            CTUI_HS_DUMP,
                                            CTUI_HS_NKEY("t ctrl+r"),
                                            CTUI_HS_NIDLE,
                                            CTUI_HS_DUMP,
                                            CTUI_HS_END};

static const CTUI_HARNESS_STEP sites_[] = {CTUI_HS_UNTIL("Test home"),
                                           CTUI_HS_NIDLE,
                                           CTUI_HS_NKEY("S"),
                                           CTUI_HS_NIDLE,
                                           CTUI_HS_DUMP,
                                           CTUI_HS_NKEY("down"),
                                           CTUI_HS_NIDLE,
                                           CTUI_HS_DUMP,
                                           CTUI_HS_NKEY("esc"),
                                           CTUI_HS_NKEY("K"),
                                           CTUI_HS_NIDLE,
                                           CTUI_HS_DUMP,
                                           CTUI_HS_NKEY("esc"),
                                           CTUI_HS_NIDLE,
                                           CTUI_HS_DUMP,
                                           CTUI_HS_END};

static const CTUI_HARNESS_STEP frames_[] = {
    CTUI_HS_UNTIL("Page two"),
    CTUI_HS_UNTIL("\xe2\x94\x82Test home"),
    CTUI_HS_NIDLE,
    CTUI_HS_DUMP,
    CTUI_HS_NKEY("w"),
    CTUI_HS_NIDLE,
    CTUI_HS_DUMP,
    CTUI_HS_NKEY("w"),
    CTUI_HS_NIDLE,
    CTUI_HS_DUMP,
    CTUI_HS_END};

static const CTUI_HARNESS_STEP resize_[] = {CTUI_HS_UNTIL("Test home"),
                                            CTUI_HS_NIDLE,
                                            CTUI_HS_RESIZE(24, 70),
                                            CTUI_HS_QUIET,
                                            CTUI_HS_DUMP,
                                            CTUI_HS_RESIZE(40, 140),
                                            CTUI_HS_QUIET,
                                            CTUI_HS_DUMP,
                                            CTUI_HS_END};

static const SCREENS_CASE cases[] = {
    {"home", home_, 32, 110, NULL},
    {"page", page_, 32, 110, "http://127.0.0.1:8792/"},
    {"addr", addr_, 32, 110, "http://127.0.0.1:8792/"},
    {"menus", menus_, 32, 110, "http://127.0.0.1:8792/"},
    {"tabs", tabs_, 32, 110, "http://127.0.0.1:8792/"},
    {"insp", insp_, 32, 110, "http://127.0.0.1:8792/"},
    {"form", form_, 32, 110, "http://127.0.0.1:8792/form.html"},
    {"script", script_, 32, 110, "http://127.0.0.1:8792/script.html"},
    {"sites", sites_, 32, 110, "http://127.0.0.1:8792/"},
    {"frames", frames_, 32, 110, "http://127.0.0.1:8792/frames.html"},
    {"resize", resize_, 32, 110, "http://127.0.0.1:8792/"},
    {0}};

static int prepare(const SCREENS_CASE *test_case, SCREENS_RUN *run) {
  const char *text = run->scratch;
  if (screens_sh(
          "rm -rf '%s/wrun2' && mkdir -p '%s/wrun2/run' '%s/wrun2/state' "
          "'%s/wrun2/cache' '%s/wrun2/home' && chmod 700 '%s/wrun2/run'",
          text, text, text, text, text, text) != 0) {
    return -1;
  }

  if (strcmp(test_case->name, "script") == 0) {
    screens_sh("XDG_STATE_HOME='%s/wrun2/state' HOME='%s/wrun2/home' '%s' "
               "scripts allow 127.0.0.1 >/dev/null 2>&1",
               text, text, run->bin);
  }

  screens_env(run, "CTUI_WM_PLUGIN_PATH=%s/plugins", run->bindir);
  screens_env(run, "XDG_STATE_HOME=%s/wrun2/state", text);
  screens_env(run, "XDG_RUNTIME_DIR=%s/wrun2/run", text);
  screens_env(run, "XDG_CACHE_HOME=%s/wrun2/cache", text);
  screens_env(run, "XDG_CONFIG_HOME=%s/wrun2/home/.config", text);
  screens_env(run, "HOME=%s/wrun2/home", text);
  screens_env(run, "TERM=xterm-256color");
  screens_env(run, "COLORTERM=truecolor");
  screens_env(run, "TZ=UTC");
  static const char *const unset[] = {"WAYLAND_DISPLAY", "DISPLAY",
                                      "KITTY_WINDOW_ID",
                                      "DBUS_SESSION_BUS_ADDRESS", NULL};

  run->spawn.unset = unset;
  run->spawn.cwd = screens_fmt(run, "%s/wrun2", text);
  run->argv[1] = test_case->arg;
  run->mask = screens_fmt(run, "%s/wrun2", text);
  run->mask_as = "RUN";

  return 0;
}

const SCREENS_APP screens_web = {"web", cases, prepare, NULL};
