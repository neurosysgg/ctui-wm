/* ctui-vms against libvirt's test driver (test:///default: a running
 * guest "test", a network and a pool, all in memory, fresh in every
 * connection -- changes made by the action children don't show in the
 * list). Never v / Enter on a running guest (a viewer) nor e (an editor) */
#include "screens.h"

#define K(lit) CTUI_HS_KEYS(lit)

static const CTUI_HARNESS_STEP start_[] = {
    CTUI_HS_UNTIL("1 VM"), CTUI_HS_UNTIL("Net       in"), CTUI_HS_NIDLE,
    CTUI_HS_DUMP,          CTUI_HS_NLIST("ui/w"),         CTUI_HS_END};

static const CTUI_HARNESS_STEP pages_[] = {
    CTUI_HS_UNTIL("1 VM"), CTUI_HS_UNTIL("Net       in"),
    CTUI_HS_NIDLE,         CTUI_HS_NKEY("tab"),
    CTUI_HS_NIDLE,         CTUI_HS_DUMP,
    CTUI_HS_NKEY("down"),  CTUI_HS_NIDLE,
    CTUI_HS_DUMP,          CTUI_HS_NKEY("tab"),
    CTUI_HS_NIDLE,         CTUI_HS_DUMP,
    CTUI_HS_NKEY("tab"),   CTUI_HS_NIDLE,
    CTUI_HS_DUMP,          CTUI_HS_END};

static const CTUI_HARNESS_STEP menu_[] = {CTUI_HS_UNTIL("1 VM"),
                                          CTUI_HS_UNTIL("Net       in"),
                                          CTUI_HS_NIDLE,
                                          CTUI_HS_NKEY("m"),
                                          CTUI_HS_NIDLE,
                                          CTUI_HS_DUMP,
                                          CTUI_HS_NKEY("down down"),
                                          CTUI_HS_NIDLE,
                                          CTUI_HS_DUMP,
                                          CTUI_HS_NKEY("esc"),
                                          CTUI_HS_NIDLE,
                                          CTUI_HS_DUMP,
                                          CTUI_HS_NLIST("ui/w"),
                                          CTUI_HS_END};

static const CTUI_HARNESS_STEP snaps_[] = {
    CTUI_HS_UNTIL("1 VM"), CTUI_HS_UNTIL("Net       in"),
    CTUI_HS_NIDLE,         CTUI_HS_NKEY("n"),
    CTUI_HS_NIDLE,         CTUI_HS_DUMP,
    CTUI_HS_NKEY("esc"),   CTUI_HS_NKEY("t"),
    CTUI_HS_NIDLE,         CTUI_HS_DUMP,
    CTUI_HS_NKEY("esc"),   CTUI_HS_NIDLE,
    CTUI_HS_DUMP,          CTUI_HS_END};

static const CTUI_HARNESS_STEP new_[] = {
    CTUI_HS_UNTIL("1 VM"), CTUI_HS_UNTIL("Net       in"),
    CTUI_HS_NIDLE,         CTUI_HS_NKEY("c"),
    CTUI_HS_NIDLE,         CTUI_HS_DUMP,
    CTUI_HS_NKEY("a b"),   CTUI_HS_NKEY("tab"),
    CTUI_HS_NIDLE,         CTUI_HS_DUMP,
    CTUI_HS_NKEY("esc"),   CTUI_HS_NIDLE,
    CTUI_HS_DUMP,          CTUI_HS_END};

static const CTUI_HARNESS_STEP acts_[] = {CTUI_HS_UNTIL("1 VM"),
                                          CTUI_HS_UNTIL("Net       in"),
                                          CTUI_HS_NIDLE,
                                          CTUI_HS_NKEY("p"),
                                          CTUI_HS_NIDLE,
                                          CTUI_HS_DUMP,
                                          CTUI_HS_NKEY("a"),
                                          CTUI_HS_NIDLE,
                                          CTUI_HS_DUMP,
                                          CTUI_HS_NKEY("s"),
                                          CTUI_HS_NIDLE,
                                          CTUI_HS_DUMP,
                                          CTUI_HS_NKEY("F"),
                                          CTUI_HS_NIDLE,
                                          CTUI_HS_DUMP,
                                          CTUI_HS_NKEY("esc"),
                                          CTUI_HS_NIDLE,
                                          CTUI_HS_DUMP,
                                          CTUI_HS_END};

static const CTUI_HARNESS_STEP objects_[] = {CTUI_HS_UNTIL("1 VM"),
                                             CTUI_HS_UNTIL("Net       in"),
                                             CTUI_HS_NIDLE,
                                             CTUI_HS_NKEY("tab"),
                                             CTUI_HS_NKEY("m"),
                                             CTUI_HS_NIDLE,
                                             CTUI_HS_DUMP,
                                             CTUI_HS_NKEY("esc"),
                                             CTUI_HS_NKEY("D"),
                                             CTUI_HS_NIDLE,
                                             CTUI_HS_DUMP,
                                             CTUI_HS_NKEY("esc"),
                                             CTUI_HS_NKEY("tab"),
                                             CTUI_HS_NKEY("a"),
                                             CTUI_HS_NIDLE,
                                             CTUI_HS_DUMP,
                                             CTUI_HS_NKEY("v"),
                                             CTUI_HS_NIDLE,
                                             CTUI_HS_DUMP,
                                             CTUI_HS_NKEY("esc"),
                                             CTUI_HS_NIDLE,
                                             CTUI_HS_DUMP,
                                             CTUI_HS_END};

static const CTUI_HARNESS_STEP resize_[] = {CTUI_HS_UNTIL("1 VM"),
                                            CTUI_HS_UNTIL("Net       in"),
                                            CTUI_HS_NIDLE,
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

static int prepare(const SCREENS_CASE *test_case, SCREENS_RUN *run) {
  (void)test_case;
  const char *text = run->scratch;

  screens_env(run, "TERM=xterm-256color");
  screens_env(run, "COLORTERM=truecolor");
  screens_env(run, "EDITOR=true");
  screens_env(run, "VISUAL=true");
  screens_env(run, "HOME=%s", text);
  static const char *const unset[] = {"WAYLAND_DISPLAY", "DISPLAY",
                                      "KITTY_WINDOW_ID", NULL};

  run->spawn.unset = unset;
  run->spawn.cwd = text;
  run->argv[1] = "-c";
  run->argv[2] = "test:///default";

  return 0;
}

const SCREENS_APP screens_vms = {"vms", cases, prepare, NULL};
