/* ctui-vms against libvirt's test driver (test:///default: a running
 * guest "test", a network and a pool, all in memory, fresh in every
 * connection -- changes made by the action children don't show in the
 * list). Never v / Enter on a running guest (a viewer) nor e (an editor) */
#include "screens.h"

#define K(lit) CTUI_HS_KEYS(lit)

static const CTUI_HARNESS_STEP start_[] = {
    CTUI_HS_UNTIL("1 VM"), CTUI_HS_UNTIL("Net       in"), CTUI_HS_QUIET,
    CTUI_HS_DUMP, CTUI_HS_END};

static const CTUI_HARNESS_STEP pages_[] = {
    CTUI_HS_UNTIL("1 VM"), CTUI_HS_UNTIL("Net       in"),
    CTUI_HS_QUIET,         K(CTUI_HK_TAB),
    CTUI_HS_QUIET,         CTUI_HS_DUMP,
    K(CTUI_HK_DOWN),       CTUI_HS_QUIET,
    CTUI_HS_DUMP,          K(CTUI_HK_TAB),
    CTUI_HS_QUIET,         CTUI_HS_DUMP,
    K(CTUI_HK_TAB),        CTUI_HS_QUIET,
    CTUI_HS_DUMP,          CTUI_HS_END};

static const CTUI_HARNESS_STEP menu_[] = {
    CTUI_HS_UNTIL("1 VM"), CTUI_HS_UNTIL("Net       in"),
    CTUI_HS_QUIET,         K("m"),
    CTUI_HS_QUIET,         CTUI_HS_DUMP,
    K(CTUI_HK_DOWN),       K(CTUI_HK_DOWN),
    CTUI_HS_QUIET,         CTUI_HS_DUMP,
    K(CTUI_HK_ESC),        CTUI_HS_QUIET,
    CTUI_HS_DUMP,          CTUI_HS_END};

static const CTUI_HARNESS_STEP snaps_[] = {CTUI_HS_UNTIL("1 VM"),
                                           CTUI_HS_UNTIL("Net       in"),
                                           CTUI_HS_QUIET,
                                           K("n"),
                                           CTUI_HS_QUIET,
                                           CTUI_HS_DUMP,
                                           K(CTUI_HK_ESC),
                                           CTUI_HS_QUIET,
                                           K("t"),
                                           CTUI_HS_QUIET,
                                           CTUI_HS_DUMP,
                                           K(CTUI_HK_ESC),
                                           CTUI_HS_QUIET,
                                           CTUI_HS_DUMP,
                                           CTUI_HS_END};

static const CTUI_HARNESS_STEP new_[] = {CTUI_HS_UNTIL("1 VM"),
                                         CTUI_HS_UNTIL("Net       in"),
                                         CTUI_HS_QUIET,
                                         K("c"),
                                         CTUI_HS_QUIET,
                                         CTUI_HS_DUMP,
                                         K("a"),
                                         K("b"),
                                         CTUI_HS_QUIET,
                                         K(CTUI_HK_TAB),
                                         CTUI_HS_QUIET,
                                         CTUI_HS_DUMP,
                                         K(CTUI_HK_ESC),
                                         CTUI_HS_QUIET,
                                         CTUI_HS_DUMP,
                                         CTUI_HS_END};

static const CTUI_HARNESS_STEP acts_[] = {CTUI_HS_UNTIL("1 VM"),
                                          CTUI_HS_UNTIL("Net       in"),
                                          CTUI_HS_QUIET,
                                          K("p"),
                                          CTUI_HS_QUIET,
                                          CTUI_HS_DUMP,
                                          K("a"),
                                          CTUI_HS_QUIET,
                                          CTUI_HS_DUMP,
                                          K("s"),
                                          CTUI_HS_QUIET,
                                          CTUI_HS_DUMP,
                                          K("F"),
                                          CTUI_HS_QUIET,
                                          CTUI_HS_DUMP,
                                          K(CTUI_HK_ESC),
                                          CTUI_HS_QUIET,
                                          CTUI_HS_DUMP,
                                          CTUI_HS_END};

static const CTUI_HARNESS_STEP objects_[] = {CTUI_HS_UNTIL("1 VM"),
                                             CTUI_HS_UNTIL("Net       in"),
                                             CTUI_HS_QUIET,
                                             K(CTUI_HK_TAB),
                                             CTUI_HS_QUIET,
                                             K("m"),
                                             CTUI_HS_QUIET,
                                             CTUI_HS_DUMP,
                                             K(CTUI_HK_ESC),
                                             CTUI_HS_QUIET,
                                             K("D"),
                                             CTUI_HS_QUIET,
                                             CTUI_HS_DUMP,
                                             K(CTUI_HK_ESC),
                                             CTUI_HS_QUIET,
                                             K(CTUI_HK_TAB),
                                             CTUI_HS_QUIET,
                                             K("a"),
                                             CTUI_HS_QUIET,
                                             CTUI_HS_DUMP,
                                             K("v"),
                                             CTUI_HS_QUIET,
                                             CTUI_HS_DUMP,
                                             K(CTUI_HK_ESC),
                                             CTUI_HS_QUIET,
                                             CTUI_HS_DUMP,
                                             CTUI_HS_END};

static const CTUI_HARNESS_STEP resize_[] = {CTUI_HS_UNTIL("1 VM"),
                                            CTUI_HS_UNTIL("Net       in"),
                                            CTUI_HS_QUIET,
                                            CTUI_HS_RESIZE(20, 70),
                                            CTUI_HS_QUIET,
                                            CTUI_HS_DUMP,
                                            CTUI_HS_RESIZE(40, 140),
                                            CTUI_HS_QUIET,
                                            CTUI_HS_DUMP,
                                            CTUI_HS_END};

static const SCREENS_CASE cases[] = {{"start", start_, 30, 110, NULL},
                                     {"pages", pages_, 30, 110, NULL},
                                     {"menu", menu_, 30, 110, NULL},
                                     {"snaps", snaps_, 30, 110, NULL},
                                     {"new", new_, 30, 110, NULL},
                                     {"acts", acts_, 30, 110, NULL},
                                     {"objects", objects_, 30, 110, NULL},
                                     {"resize", resize_, 30, 110, NULL},
                                     {0}};

static int prepare(const SCREENS_CASE *c, SCREENS_RUN *run) {
  (void)c;
  const char *s = run->scratch;
  screens_env(run, "TERM=xterm-256color");
  screens_env(run, "COLORTERM=truecolor");
  screens_env(run, "EDITOR=true");
  screens_env(run, "VISUAL=true");
  screens_env(run, "HOME=%s", s);
  static const char *const unset[] = {"WAYLAND_DISPLAY", "DISPLAY",
                                      "KITTY_WINDOW_ID", NULL};
  run->spawn.unset = unset;
  run->spawn.cwd = s;
  run->argv[1] = "-c";
  run->argv[2] = "test:///default";
  return 0;
}

const SCREENS_APP screens_vms = {"vms", cases, prepare, NULL};
