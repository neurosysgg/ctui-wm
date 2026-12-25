/* ctui-feeds' cases on fixtures.sh's feeds (the site on 127.0.0.1:8791) */
#include "screens.h"

#define K(lit) CTUI_HS_KEYS(lit)

static const CTUI_HARNESS_STEP start_[] = {CTUI_HS_UNTIL("13 items"),
                                           CTUI_HS_NIDLE, CTUI_HS_DUMP,
                                           CTUI_HS_NLIST("ui/w"), CTUI_HS_END};

static const CTUI_HARNESS_STEP open_[] = {CTUI_HS_UNTIL("13 items"),
                                          CTUI_HS_NIDLE,
                                          CTUI_HS_NKEY("down down enter"),
                                          CTUI_HS_NIDLE,
                                          CTUI_HS_DUMP,
                                          CTUI_HS_NKEY("n"),
                                          CTUI_HS_NIDLE,
                                          CTUI_HS_DUMP,
                                          CTUI_HS_NKEY("enter"),
                                          CTUI_HS_NIDLE,
                                          CTUI_HS_DUMP,
                                          CTUI_HS_NKEY("q"),
                                          CTUI_HS_NIDLE,
                                          CTUI_HS_DUMP,
                                          CTUI_HS_END};

static const CTUI_HARNESS_STEP side_[] = {CTUI_HS_UNTIL("13 items"),
                                          CTUI_HS_NIDLE,
                                          CTUI_HS_NKEY("tab"),
                                          CTUI_HS_NIDLE,
                                          CTUI_HS_DUMP,
                                          CTUI_HS_NKEY("down down enter"),
                                          CTUI_HS_NIDLE,
                                          CTUI_HS_DUMP,
                                          CTUI_HS_NKEY("tab tab up left"),
                                          CTUI_HS_NIDLE,
                                          CTUI_HS_DUMP,
                                          CTUI_HS_NKEY("space"),
                                          CTUI_HS_NIDLE,
                                          CTUI_HS_DUMP,
                                          CTUI_HS_END};

static const CTUI_HARNESS_STEP filter_[] = {CTUI_HS_UNTIL("13 items"),
                                            CTUI_HS_NIDLE,
                                            CTUI_HS_NKEY("/"),
                                            CTUI_HS_NIDLE,
                                            CTUI_HS_DUMP,
                                            CTUI_HS_NKEY("b e t a enter"),
                                            CTUI_HS_NIDLE,
                                            CTUI_HS_DUMP,
                                            CTUI_HS_NKEY("esc"),
                                            CTUI_HS_NIDLE,
                                            CTUI_HS_DUMP,
                                            CTUI_HS_END};

static const CTUI_HARNESS_STEP add_[] = {CTUI_HS_UNTIL("13 items"),
                                         CTUI_HS_NIDLE,
                                         CTUI_HS_NKEY("a"),
                                         CTUI_HS_NIDLE,
                                         CTUI_HS_DUMP,
                                         CTUI_HS_NKEY("esc"),
                                         CTUI_HS_NIDLE,
                                         CTUI_HS_DUMP,
                                         CTUI_HS_END};

static const CTUI_HARNESS_STEP feedops_[] = {
    CTUI_HS_UNTIL("13 items"),
    CTUI_HS_NIDLE,
    CTUI_HS_NKEY("h"),
    CTUI_HS_NKEY("down"),
    CTUI_HS_NKEY("down"),
    CTUI_HS_NKEY("e"),
    CTUI_HS_NIDLE,
    CTUI_HS_DUMP,
    CTUI_HS_NKEY("esc"),
    CTUI_HS_NKEY("f"),
    CTUI_HS_NIDLE,
    CTUI_HS_DUMP,
    CTUI_HS_NKEY("esc"),
    CTUI_HS_NKEY("d"),
    CTUI_HS_NIDLE,
    CTUI_HS_DUMP,
    CTUI_HS_NKEY("esc"),
    CTUI_HS_NIDLE,
    CTUI_HS_DUMP,
    CTUI_HS_NKEY("a"),
    CTUI_HS_NIDLE,
    CTUI_HS_DUMP,
    CTUI_HS_NKEY("esc"),
    CTUI_HS_NKEY("down down down down enter"),
    CTUI_HS_NKEY("down enter"),
    CTUI_HS_NIDLE,
    CTUI_HS_DUMP,
    CTUI_HS_END};

static const CTUI_HARNESS_STEP marks_[] = {CTUI_HS_UNTIL("13 items"),
                                           CTUI_HS_NIDLE,
                                           CTUI_HS_NKEY("s down m down s"),
                                           CTUI_HS_NIDLE,
                                           CTUI_HS_DUMP,
                                           CTUI_HS_NKEY("M"),
                                           CTUI_HS_NIDLE,
                                           CTUI_HS_DUMP,
                                           CTUI_HS_END};

static const CTUI_HARNESS_STEP services_[] = {
    CTUI_HS_UNTIL("13 items"),
    CTUI_HS_NIDLE,
    CTUI_HS_NKEY("tab down down down down down down down down enter"),
    CTUI_HS_NIDLE,
    CTUI_HS_DUMP,
    CTUI_HS_NKEY("a"),
    CTUI_HS_NIDLE,
    CTUI_HS_DUMP,
    CTUI_HS_NKEY("esc"),
    CTUI_HS_NIDLE,
    CTUI_HS_DUMP,
    CTUI_HS_END};

static const CTUI_HARNESS_STEP mouse_[] = {CTUI_HS_UNTIL("13 items"),
                                           CTUI_HS_NIDLE,
                                           CTUI_HS_NMOUSE("click 4 4"),
                                           CTUI_HS_NIDLE,
                                           CTUI_HS_DUMP,
                                           CTUI_HS_NMOUSE("click 59 5"),
                                           CTUI_HS_NIDLE,
                                           CTUI_HS_DUMP,
                                           CTUI_HS_NMOUSE("click 59 5"),
                                           CTUI_HS_NIDLE,
                                           CTUI_HS_DUMP,
                                           CTUI_HS_NMOUSE("scroll down 59 9"),
                                           CTUI_HS_NIDLE,
                                           CTUI_HS_DUMP,
                                           CTUI_HS_END};

static const CTUI_HARNESS_STEP resize_[] = {CTUI_HS_UNTIL("13 items"),
                                            CTUI_HS_NIDLE,
                                            CTUI_HS_RESIZE(30, 90),
                                            CTUI_HS_QUIET,
                                            CTUI_HS_DUMP,
                                            CTUI_HS_NKEY("enter"),
                                            CTUI_HS_RESIZE(24, 70),
                                            CTUI_HS_QUIET,
                                            CTUI_HS_NIDLE,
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

static int prepare(const SCREENS_CASE *test_case, SCREENS_RUN *run) {
  (void)test_case;
  const char *text = run->scratch;

  if (screens_sh("rm -rf '%s/frun' && cp -a '%s/fstate' '%s/frun'", text, text,
                 text) != 0) {
    return -1;
  }

  screens_env(run, "XDG_STATE_HOME=%s/frun/state", text);
  screens_env(run, "XDG_RUNTIME_DIR=%s/frun/run", text);
  screens_env(run, "HOME=%s/frun", text);
  screens_env(run, "XDG_CACHE_HOME=%s/frun/cache", text);
  screens_env(run, "TERM=xterm-256color");
  screens_env(run, "COLORTERM=truecolor");
  static const char *const unset[] = {"WAYLAND_DISPLAY", "DISPLAY",
                                      "KITTY_WINDOW_ID", NULL};

  run->spawn.unset = unset;
  run->spawn.cwd = screens_fmt(run, "%s/frun", text);
  return 0;
}

const SCREENS_APP screens_feeds = {"feeds", cases, prepare, NULL};
