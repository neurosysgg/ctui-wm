/* ctui-top's cases over fixtures.sh's /proc and /sys copy (never Del /
 * kill: the fixture's pids are real) */
#include "screens.h"

#define K(lit) CTUI_HS_KEYS(lit)

static const CTUI_HARNESS_STEP start_[] = {CTUI_HS_UNTIL("1-5 boxes"),
                                           CTUI_HS_NIDLE, CTUI_HS_DUMP,
                                           CTUI_HS_NLIST("ui/w"), CTUI_HS_END};

static const CTUI_HARNESS_STEP nav_[] = {CTUI_HS_UNTIL("1-5 boxes"),
                                         CTUI_HS_NIDLE,
                                         CTUI_HS_NKEY("5"),
                                         CTUI_HS_NKEY("down down"),
                                         CTUI_HS_NIDLE,
                                         CTUI_HS_DUMP,
                                         CTUI_HS_NKEY("t"),
                                         CTUI_HS_NIDLE,
                                         CTUI_HS_DUMP,
                                         CTUI_HS_NKEY("s"),
                                         CTUI_HS_NIDLE,
                                         CTUI_HS_DUMP,
                                         CTUI_HS_NKEY("r"),
                                         CTUI_HS_NIDLE,
                                         CTUI_HS_DUMP,
                                         CTUI_HS_NKEY("u"),
                                         CTUI_HS_NIDLE,
                                         CTUI_HS_DUMP,
                                         CTUI_HS_END};

static const CTUI_HARNESS_STEP filter_[] = {CTUI_HS_UNTIL("1-5 boxes"),
                                            CTUI_HS_NIDLE,
                                            CTUI_HS_NKEY("5 /"),
                                            CTUI_HS_NKEY("k i t"),
                                            CTUI_HS_NIDLE,
                                            CTUI_HS_DUMP,
                                            CTUI_HS_NKEY("enter"),
                                            CTUI_HS_NIDLE,
                                            CTUI_HS_DUMP,
                                            CTUI_HS_NKEY("/"),
                                            CTUI_HS_NKEY("esc"),
                                            CTUI_HS_NIDLE,
                                            CTUI_HS_DUMP,
                                            CTUI_HS_NLIST("ui/w"),
                                            CTUI_HS_END};

static const CTUI_HARNESS_STEP boxes_[] = {CTUI_HS_UNTIL("1-5 boxes"),
                                           CTUI_HS_NIDLE,
                                           CTUI_HS_NKEY("5"),
                                           CTUI_HS_NIDLE,
                                           CTUI_HS_DUMP,
                                           CTUI_HS_NKEY("1"),
                                           CTUI_HS_NIDLE,
                                           CTUI_HS_DUMP,
                                           CTUI_HS_NKEY("2"),
                                           CTUI_HS_NIDLE,
                                           CTUI_HS_DUMP,
                                           CTUI_HS_NKEY("3"),
                                           CTUI_HS_NIDLE,
                                           CTUI_HS_DUMP,
                                           CTUI_HS_NKEY("i"),
                                           CTUI_HS_NIDLE,
                                           CTUI_HS_DUMP,
                                           CTUI_HS_END};

static const CTUI_HARNESS_STEP help_[] = {CTUI_HS_UNTIL("1-5 boxes"),
                                          CTUI_HS_NIDLE,
                                          CTUI_HS_NKEY("5 ?"),
                                          CTUI_HS_NIDLE,
                                          CTUI_HS_DUMP,
                                          CTUI_HS_NKEY("esc"),
                                          CTUI_HS_NIDLE,
                                          CTUI_HS_DUMP,
                                          CTUI_HS_END};

static const CTUI_HARNESS_STEP menu_[] = {CTUI_HS_UNTIL("1-5 boxes"),
                                          CTUI_HS_NIDLE,
                                          CTUI_HS_NKEY("5 down m"),
                                          CTUI_HS_NIDLE,
                                          CTUI_HS_DUMP,
                                          CTUI_HS_NKEY("esc"),
                                          CTUI_HS_NIDLE,
                                          CTUI_HS_DUMP,
                                          CTUI_HS_END};

static const CTUI_HARNESS_STEP props_[] = {CTUI_HS_UNTIL("1-5 boxes"),
                                           CTUI_HS_NIDLE,
                                           CTUI_HS_NKEY("5 down enter"),
                                           CTUI_HS_NIDLE,
                                           CTUI_HS_DUMP,
                                           CTUI_HS_NKEY("right"),
                                           CTUI_HS_NIDLE,
                                           CTUI_HS_DUMP,
                                           CTUI_HS_NKEY("right"),
                                           CTUI_HS_NIDLE,
                                           CTUI_HS_DUMP,
                                           CTUI_HS_NKEY("esc"),
                                           CTUI_HS_NIDLE,
                                           CTUI_HS_DUMP,
                                           CTUI_HS_END};

static const CTUI_HARNESS_STEP resize_[] = {CTUI_HS_UNTIL("1-5 boxes"),
                                            CTUI_HS_NIDLE,
                                            CTUI_HS_NKEY("5"),
                                            CTUI_HS_RESIZE(30, 90),
                                            CTUI_HS_QUIET,
                                            CTUI_HS_NIDLE,
                                            CTUI_HS_DUMP,
                                            CTUI_HS_RESIZE(20, 70),
                                            CTUI_HS_QUIET,
                                            CTUI_HS_NIDLE,
                                            CTUI_HS_DUMP,
                                            CTUI_HS_END};

static const CTUI_HARNESS_STEP speed_[] = {CTUI_HS_UNTIL("1-5 boxes"),
                                           CTUI_HS_NIDLE,
                                           CTUI_HS_NKEY("5 +"),
                                           CTUI_HS_NIDLE,
                                           CTUI_HS_DUMP,
                                           CTUI_HS_NKEY("- -"),
                                           CTUI_HS_NIDLE,
                                           CTUI_HS_DUMP,
                                           CTUI_HS_END};

/* the seams dragged with the mouse: the left side | the processes 20
 * columns right, the band 5 rows down; then a resize keeps the proportions */
static const CTUI_HARNESS_STEP seams_[] = {CTUI_HS_UNTIL("1-5 boxes"),
                                           CTUI_HS_NIDLE,
                                           K("5"),
                                           K("\x1b[<0;51;20M"),
                                           K("\x1b[<32;61;20M"),
                                           K("\x1b[<32;71;20M"),
                                           K("\x1b[<0;71;20m"),
                                           CTUI_HS_QUIET,
                                           CTUI_HS_DUMP,
                                           K("\x1b[<0;30;14M"),
                                           K("\x1b[<32;30;19M"),
                                           K("\x1b[<0;30;19m"),
                                           CTUI_HS_QUIET,
                                           CTUI_HS_DUMP,
                                           CTUI_HS_RESIZE(30, 90),
                                           CTUI_HS_QUIET,
                                           CTUI_HS_DUMP,
                                           CTUI_HS_END};

static const SCREENS_CASE cases[] = {{"start", start_, 40, 120, NULL},
                                     {"nav", nav_, 40, 120, NULL},
                                     {"filter", filter_, 40, 120, NULL},
                                     {"boxes", boxes_, 40, 120, NULL},
                                     {"help", help_, 40, 120, NULL},
                                     {"menu", menu_, 40, 120, NULL},
                                     {"props", props_, 40, 120, NULL},
                                     {"resize", resize_, 40, 120, NULL},
                                     {"speed", speed_, 40, 120, NULL},
                                     {"seams", seams_, 40, 120, NULL},
                                     {0}};

static int prepare(const SCREENS_CASE *test_case, SCREENS_RUN *run) {
  (void)test_case;
  const char *text = run->scratch;

  screens_env(run, "TERM=xterm-256color");
  screens_env(run, "COLORTERM=truecolor");
  static const char *const unset[] = {"WAYLAND_DISPLAY", "DISPLAY",
                                      "KITTY_WINDOW_ID", NULL};

  run->spawn.unset = unset;
  run->spawn.cwd = text;
  run->argv[1] = screens_fmt(run, "--root=%s/troot", text);
  run->argv[2] = "--every=60000";

  return 0;
}

const SCREENS_APP screens_top = {"top", cases, prepare, NULL};
