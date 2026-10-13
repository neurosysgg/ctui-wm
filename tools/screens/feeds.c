/* ctui-feeds' cases on fixtures.sh's feeds (the site on 127.0.0.1:8791) */
#include "screens.h"

#define K(lit) CTUI_HS_KEYS(lit)

static const CTUI_HARNESS_STEP start_[] = {
    CTUI_HS_UNTIL("13 items"), CTUI_HS_QUIET, CTUI_HS_DUMP, CTUI_HS_END};

static const CTUI_HARNESS_STEP open_[] = {CTUI_HS_UNTIL("13 items"),
                                          CTUI_HS_QUIET,
                                          K(CTUI_HK_DOWN),
                                          K(CTUI_HK_DOWN),
                                          K(CTUI_HK_ENTER),
                                          CTUI_HS_QUIET,
                                          CTUI_HS_DUMP,
                                          K("n"),
                                          CTUI_HS_QUIET,
                                          CTUI_HS_DUMP,
                                          K(CTUI_HK_ENTER),
                                          CTUI_HS_QUIET,
                                          CTUI_HS_DUMP,
                                          K("q"),
                                          CTUI_HS_QUIET,
                                          CTUI_HS_DUMP,
                                          CTUI_HS_END};

static const CTUI_HARNESS_STEP side_[] = {CTUI_HS_UNTIL("13 items"),
                                          CTUI_HS_QUIET,
                                          K(CTUI_HK_TAB),
                                          CTUI_HS_QUIET,
                                          CTUI_HS_DUMP,
                                          K(CTUI_HK_DOWN),
                                          K(CTUI_HK_DOWN),
                                          K(CTUI_HK_ENTER),
                                          CTUI_HS_QUIET,
                                          CTUI_HS_DUMP,
                                          K(CTUI_HK_TAB),
                                          K(CTUI_HK_TAB),
                                          K(CTUI_HK_UP),
                                          K(CTUI_HK_LEFT),
                                          CTUI_HS_QUIET,
                                          CTUI_HS_DUMP,
                                          K(" "),
                                          CTUI_HS_QUIET,
                                          CTUI_HS_DUMP,
                                          CTUI_HS_END};

static const CTUI_HARNESS_STEP filter_[] = {CTUI_HS_UNTIL("13 items"),
                                            CTUI_HS_QUIET,
                                            K("/"),
                                            CTUI_HS_QUIET,
                                            CTUI_HS_DUMP,
                                            K("b"),
                                            K("e"),
                                            K("t"),
                                            K("a"),
                                            K(CTUI_HK_ENTER),
                                            CTUI_HS_QUIET,
                                            CTUI_HS_DUMP,
                                            K(CTUI_HK_ESC),
                                            CTUI_HS_QUIET,
                                            CTUI_HS_DUMP,
                                            CTUI_HS_END};

static const CTUI_HARNESS_STEP add_[] = {CTUI_HS_UNTIL("13 items"),
                                         CTUI_HS_QUIET,
                                         K("a"),
                                         CTUI_HS_QUIET,
                                         CTUI_HS_DUMP,
                                         K(CTUI_HK_ESC),
                                         CTUI_HS_QUIET,
                                         CTUI_HS_DUMP,
                                         CTUI_HS_END};

static const CTUI_HARNESS_STEP feedops_[] = {CTUI_HS_UNTIL("13 items"),
                                             CTUI_HS_QUIET,
                                             K("h"),
                                             CTUI_HS_QUIET,
                                             K(CTUI_HK_DOWN),
                                             CTUI_HS_QUIET,
                                             K(CTUI_HK_DOWN),
                                             CTUI_HS_QUIET,
                                             K("e"),
                                             CTUI_HS_QUIET,
                                             CTUI_HS_DUMP,
                                             K(CTUI_HK_ESC),
                                             CTUI_HS_QUIET,
                                             K("f"),
                                             CTUI_HS_QUIET,
                                             CTUI_HS_DUMP,
                                             K(CTUI_HK_ESC),
                                             CTUI_HS_QUIET,
                                             K("d"),
                                             CTUI_HS_QUIET,
                                             CTUI_HS_DUMP,
                                             K(CTUI_HK_ESC),
                                             CTUI_HS_QUIET,
                                             CTUI_HS_DUMP,
                                             K("a"),
                                             CTUI_HS_QUIET,
                                             CTUI_HS_DUMP,
                                             K(CTUI_HK_ESC),
                                             CTUI_HS_QUIET,
                                             K(CTUI_HK_DOWN),
                                             K(CTUI_HK_DOWN),
                                             K(CTUI_HK_DOWN),
                                             K(CTUI_HK_DOWN),
                                             K(CTUI_HK_ENTER),
                                             CTUI_HS_QUIET,
                                             K(CTUI_HK_DOWN),
                                             K(CTUI_HK_ENTER),
                                             CTUI_HS_QUIET,
                                             CTUI_HS_DUMP,
                                             CTUI_HS_END};

static const CTUI_HARNESS_STEP marks_[] = {CTUI_HS_UNTIL("13 items"),
                                           CTUI_HS_QUIET,
                                           K("s"),
                                           K(CTUI_HK_DOWN),
                                           K("m"),
                                           K(CTUI_HK_DOWN),
                                           K("s"),
                                           CTUI_HS_QUIET,
                                           CTUI_HS_DUMP,
                                           K("M"),
                                           CTUI_HS_QUIET,
                                           CTUI_HS_DUMP,
                                           CTUI_HS_END};

static const CTUI_HARNESS_STEP services_[] = {CTUI_HS_UNTIL("13 items"),
                                              CTUI_HS_QUIET,
                                              K(CTUI_HK_TAB),
                                              K(CTUI_HK_DOWN),
                                              K(CTUI_HK_DOWN),
                                              K(CTUI_HK_DOWN),
                                              K(CTUI_HK_DOWN),
                                              K(CTUI_HK_DOWN),
                                              K(CTUI_HK_DOWN),
                                              K(CTUI_HK_DOWN),
                                              K(CTUI_HK_DOWN),
                                              K(CTUI_HK_ENTER),
                                              CTUI_HS_QUIET,
                                              CTUI_HS_DUMP,
                                              K("a"),
                                              CTUI_HS_QUIET,
                                              CTUI_HS_DUMP,
                                              K(CTUI_HK_ESC),
                                              CTUI_HS_QUIET,
                                              CTUI_HS_DUMP,
                                              CTUI_HS_END};

static const CTUI_HARNESS_STEP mouse_[] = {CTUI_HS_UNTIL("13 items"),
                                           CTUI_HS_QUIET,
                                           CTUI_HS_CLICK(5, 5),
                                           CTUI_HS_QUIET,
                                           CTUI_HS_DUMP,
                                           CTUI_HS_CLICK(60, 6),
                                           CTUI_HS_QUIET,
                                           CTUI_HS_DUMP,
                                           CTUI_HS_CLICK(60, 6),
                                           CTUI_HS_QUIET,
                                           CTUI_HS_DUMP,
                                           CTUI_HS_WHEEL_DOWN(60, 10),
                                           CTUI_HS_QUIET,
                                           CTUI_HS_DUMP,
                                           CTUI_HS_END};

static const CTUI_HARNESS_STEP resize_[] = {CTUI_HS_UNTIL("13 items"),
                                            CTUI_HS_QUIET,
                                            CTUI_HS_RESIZE(30, 90),
                                            CTUI_HS_QUIET,
                                            CTUI_HS_DUMP,
                                            K(CTUI_HK_ENTER),
                                            CTUI_HS_QUIET,
                                            CTUI_HS_RESIZE(24, 70),
                                            CTUI_HS_QUIET,
                                            CTUI_HS_DUMP,
                                            CTUI_HS_END};

static const SCREENS_CASE cases[] = {{"start", start_, 30, 100, NULL},
                                     {"open", open_, 30, 100, NULL},
                                     {"side", side_, 30, 100, NULL},
                                     {"filter", filter_, 30, 100, NULL},
                                     {"add", add_, 30, 100, NULL},
                                     {"feedops", feedops_, 30, 100, NULL},
                                     {"marks", marks_, 30, 100, NULL},
                                     {"services", services_, 30, 100, NULL},
                                     {"mouse", mouse_, 30, 100, NULL},
                                     {"resize", resize_, 30, 100, NULL},
                                     {0}};

static int prepare(const SCREENS_CASE *c, SCREENS_RUN *run) {
  (void)c;
  const char *s = run->scratch;
  if (screens_sh("rm -rf '%s/frun' && cp -a '%s/fstate' '%s/frun'", s, s, s) !=
      0) {
    return -1;
  }
  screens_env(run, "XDG_STATE_HOME=%s/frun/state", s);
  screens_env(run, "XDG_RUNTIME_DIR=%s/frun/run", s);
  screens_env(run, "HOME=%s/frun", s);
  screens_env(run, "XDG_CACHE_HOME=%s/frun/cache", s);
  screens_env(run, "TERM=xterm-256color");
  screens_env(run, "COLORTERM=truecolor");
  static const char *const unset[] = {"WAYLAND_DISPLAY", "DISPLAY",
                                      "KITTY_WINDOW_ID", NULL};
  run->spawn.unset = unset;
  run->spawn.cwd = screens_fmt(run, "%s/frun", s);
  return 0;
}

const SCREENS_APP screens_feeds = {"feeds", cases, prepare, NULL};
