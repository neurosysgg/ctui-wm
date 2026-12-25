/* ctui-settings' cases on a scratch config; no hub, no Wayland, scratch
 * dirs; the config after each as CASE.config.json */
#include "screens.h"

#include <errno.h>

#define K(lit) CTUI_HS_KEYS(lit)

static const CTUI_HARNESS_STEP start_[] = {
    CTUI_HS_UNTIL("keymap and key repeat"), CTUI_HS_NIDLE, CTUI_HS_DUMP,
    CTUI_HS_NLIST("ui/w"), CTUI_HS_END};

static const CTUI_HARNESS_STEP pages_[] = {
    CTUI_HS_UNTIL("keymap and key repeat"),
    CTUI_HS_NIDLE,
    CTUI_HS_NKEY("down"),
    CTUI_HS_NIDLE,
    CTUI_HS_DUMP,
    CTUI_HS_NKEY("down"),
    CTUI_HS_NIDLE,
    CTUI_HS_DUMP,
    CTUI_HS_NKEY("down"),
    CTUI_HS_NIDLE,
    CTUI_HS_DUMP,
    CTUI_HS_NKEY("down"),
    CTUI_HS_NIDLE,
    CTUI_HS_DUMP,
    CTUI_HS_NKEY("down"),
    CTUI_HS_NIDLE,
    CTUI_HS_DUMP,
    CTUI_HS_NKEY("down"),
    CTUI_HS_NIDLE,
    CTUI_HS_DUMP,
    CTUI_HS_NKEY("down"),
    CTUI_HS_NIDLE,
    CTUI_HS_DUMP,
    CTUI_HS_NKEY("down"),
    CTUI_HS_NIDLE,
    CTUI_HS_DUMP,
    CTUI_HS_NKEY("down"),
    CTUI_HS_NIDLE,
    CTUI_HS_DUMP,
    CTUI_HS_NKEY("down"),
    CTUI_HS_NIDLE,
    CTUI_HS_DUMP,
    CTUI_HS_NKEY("down"),
    CTUI_HS_NIDLE,
    CTUI_HS_DUMP,
    CTUI_HS_NKEY("down"),
    CTUI_HS_NIDLE,
    CTUI_HS_DUMP,
    CTUI_HS_NKEY("down"),
    CTUI_HS_NIDLE,
    CTUI_HS_DUMP,
    CTUI_HS_NKEY("down"),
    CTUI_HS_NIDLE,
    CTUI_HS_DUMP,
    CTUI_HS_NKEY("down"),
    CTUI_HS_NIDLE,
    CTUI_HS_DUMP,
    CTUI_HS_NKEY("down"),
    CTUI_HS_NIDLE,
    CTUI_HS_DUMP,
    CTUI_HS_NKEY("down"),
    CTUI_HS_NIDLE,
    CTUI_HS_DUMP,
    CTUI_HS_NKEY("down"),
    CTUI_HS_NIDLE,
    CTUI_HS_DUMP,
    CTUI_HS_END};

static const CTUI_HARNESS_STEP kbd_[] = {CTUI_HS_UNTIL("keymap and key repeat"),
                                         CTUI_HS_NIDLE,
                                         CTUI_HS_NKEY("enter"),
                                         CTUI_HS_NIDLE,
                                         CTUI_HS_DUMP,
                                         CTUI_HS_NKEY("down down down right"),
                                         CTUI_HS_NIDLE,
                                         CTUI_HS_DUMP,
                                         CTUI_HS_NKEY("up up up enter"),
                                         CTUI_HS_UNTIL("Saved;"),
                                         CTUI_HS_NIDLE,
                                         CTUI_HS_NIDLE,
                                         CTUI_HS_DUMP,
                                         CTUI_HS_NKEY("d e"),
                                         CTUI_HS_NIDLE,
                                         CTUI_HS_DUMP,
                                         CTUI_HS_NKEY("esc"),
                                         CTUI_HS_NKEY("esc"),
                                         CTUI_HS_NIDLE,
                                         CTUI_HS_DUMP,
                                         CTUI_HS_END};

/* the keyboard page's fields written through the nodes: typed as keys
 * (ui/w/NAME/fields/LABEL), the focus in the page first */
static const CTUI_HARNESS_STEP typed_[] = {
    CTUI_HS_UNTIL("keymap and key repeat"),
    CTUI_HS_NIDLE,
    CTUI_HS_NKEY("enter"),
    CTUI_HS_NWRITE("ui/w/page/keyboard/fields/rate", "60"),
    CTUI_HS_NWRITE("ui/w/page/keyboard/fields/delay", "250"),
    CTUI_HS_NEQ("ui/w/page/keyboard/focus", "delay"),
    CTUI_HS_NREFUSED("ui/w/page/keyboard/fields/rate", "62", EINVAL),
    CTUI_HS_NREFUSED("ui/w/page/keyboard/fields/rate", "200", ERANGE),
    CTUI_HS_NIDLE,
    CTUI_HS_DUMP,
    CTUI_HS_NWRITE("ui/w/page/keyboard/fields/rate", "100"),
    CTUI_HS_NWRITE("ui/w/page/keyboard/fields/delay", "100"),
    CTUI_HS_NIDLE,
    CTUI_HS_DUMP,
    CTUI_HS_NLIST("ui/w/page/keyboard"),
    CTUI_HS_END};

static const CTUI_HARNESS_STEP dropdown_[] = {
    CTUI_HS_UNTIL("keymap and key repeat"),
    CTUI_HS_NIDLE,
    CTUI_HS_NKEY("down down down down down down down down enter"),
    CTUI_HS_NKEY("space"),
    CTUI_HS_NIDLE,
    CTUI_HS_DUMP,
    CTUI_HS_NKEY("down enter"),
    CTUI_HS_NIDLE,
    CTUI_HS_DUMP,
    CTUI_HS_NKEY("space"),
    CTUI_HS_NKEY("esc"),
    CTUI_HS_NIDLE,
    CTUI_HS_DUMP,
    CTUI_HS_NLIST("ui/w"),
    CTUI_HS_END};

static const CTUI_HARNESS_STEP zones_[] = {
    CTUI_HS_UNTIL("keymap and key repeat"),
    CTUI_HS_NIDLE,
    CTUI_HS_NKEY(
        "down down down down down down down down down down down enter"),
    CTUI_HS_NKEY("enter"),
    CTUI_HS_NIDLE,
    CTUI_HS_DUMP,
    CTUI_HS_NKEY("o"),
    CTUI_HS_NIDLE,
    CTUI_HS_DUMP,
    CTUI_HS_NKEY("esc"),
    CTUI_HS_NKEY("e"),
    CTUI_HS_NIDLE,
    CTUI_HS_DUMP,
    CTUI_HS_NKEY("esc"),
    CTUI_HS_NKEY("s"),
    CTUI_HS_NIDLE,
    CTUI_HS_DUMP,
    CTUI_HS_NKEY("esc"),
    CTUI_HS_NKEY("a"),
    CTUI_HS_NIDLE,
    CTUI_HS_DUMP,
    CTUI_HS_NKEY("esc"),
    CTUI_HS_NKEY("d"),
    CTUI_HS_NIDLE,
    CTUI_HS_DUMP,
    CTUI_HS_NKEY("esc"),
    CTUI_HS_NKEY("]"),
    CTUI_HS_NIDLE,
    CTUI_HS_DUMP,
    CTUI_HS_END};

static const CTUI_HARNESS_STEP zlevels_[] = {
    CTUI_HS_UNTIL("keymap and key repeat"),
    CTUI_HS_NIDLE,
    CTUI_HS_NKEY(
        "down down down down down down down down down down down enter"),
    CTUI_HS_NKEY("esc"),
    CTUI_HS_NKEY("enter down"),
    CTUI_HS_NIDLE,
    CTUI_HS_DUMP,
    CTUI_HS_NKEY("A"),
    CTUI_HS_NIDLE,
    CTUI_HS_DUMP,
    CTUI_HS_NKEY("esc"),
    CTUI_HS_NKEY("D"),
    CTUI_HS_NIDLE,
    CTUI_HS_DUMP,
    CTUI_HS_NKEY("esc"),
    CTUI_HS_END};

static const CTUI_HARNESS_STEP keys_[] = {
    CTUI_HS_UNTIL("keymap and key repeat"),
    CTUI_HS_NIDLE,
    CTUI_HS_NKEY(
        "down down down down down down down down down down down down enter"),
    CTUI_HS_NIDLE,
    CTUI_HS_DUMP,
    CTUI_HS_NKEY("down down e"),
    CTUI_HS_NIDLE,
    CTUI_HS_DUMP,
    CTUI_HS_NKEY("esc"),
    CTUI_HS_NKEY("a"),
    CTUI_HS_NIDLE,
    CTUI_HS_DUMP,
    CTUI_HS_NKEY("esc"),
    CTUI_HS_NKEY("d"),
    CTUI_HS_NIDLE,
    CTUI_HS_DUMP,
    CTUI_HS_END};

static const CTUI_HARNESS_STEP rules_[] = {
    CTUI_HS_UNTIL("keymap and key repeat"),
    CTUI_HS_NIDLE,
    CTUI_HS_NKEY(
        "down down down down down down down down down down down down down enter"),
    CTUI_HS_NIDLE,
    CTUI_HS_DUMP,
    CTUI_HS_NKEY("a"),
    CTUI_HS_NIDLE,
    CTUI_HS_DUMP,
    CTUI_HS_NKEY("esc"),
    CTUI_HS_NKEY("enter"),
    CTUI_HS_NIDLE,
    CTUI_HS_DUMP,
    CTUI_HS_NKEY("esc"),
    CTUI_HS_END};

static const CTUI_HARNESS_STEP live_[] = {
    CTUI_HS_UNTIL("keymap and key repeat"),
    CTUI_HS_NIDLE,
    CTUI_HS_NKEY("down down down down down enter"),
    CTUI_HS_NIDLE,
    CTUI_HS_DUMP,
    CTUI_HS_NKEY("esc down enter"),
    CTUI_HS_NIDLE,
    CTUI_HS_DUMP,
    CTUI_HS_END};

static const CTUI_HARNESS_STEP displays_[] = {
    CTUI_HS_UNTIL("keymap and key repeat"),
    CTUI_HS_NIDLE,
    CTUI_HS_NKEY("down down down down enter"),
    CTUI_HS_NIDLE,
    CTUI_HS_DUMP,
    CTUI_HS_END};

static const CTUI_HARNESS_STEP services_[] = {
    CTUI_HS_UNTIL("keymap and key repeat"),
    CTUI_HS_NIDLE,
    CTUI_HS_NKEY("down down down down down down down down down down enter"),
    CTUI_HS_NIDLE,
    CTUI_HS_DUMP,
    CTUI_HS_NKEY("space"),
    CTUI_HS_NIDLE,
    CTUI_HS_DUMP,
    CTUI_HS_NKEY("esc"),
    CTUI_HS_NKEY("down space"),
    CTUI_HS_NIDLE,
    CTUI_HS_DUMP,
    CTUI_HS_NKEY("esc"),
    CTUI_HS_UNTIL("Saved;"),
    CTUI_HS_NIDLE,
    CTUI_HS_NIDLE,
    CTUI_HS_DUMP,
    CTUI_HS_END};

static const CTUI_HARNESS_STEP system_[] = {
    CTUI_HS_UNTIL("keymap and key repeat"),
    CTUI_HS_NIDLE,
    CTUI_HS_NKEY(
        "down down down down down down down down down down down down down down down down down down enter"),
    CTUI_HS_NIDLE,
    CTUI_HS_DUMP,
    CTUI_HS_NKEY("enter"),
    CTUI_HS_NIDLE,
    CTUI_HS_DUMP,
    CTUI_HS_NKEY("esc"),
    CTUI_HS_NKEY("esc down enter"),
    CTUI_HS_NIDLE,
    CTUI_HS_DUMP,
    CTUI_HS_NKEY("esc down enter"),
    CTUI_HS_NIDLE,
    CTUI_HS_DUMP,
    CTUI_HS_END};

static const CTUI_HARNESS_STEP look_[] = {
    CTUI_HS_UNTIL("keymap and key repeat"),
    CTUI_HS_NIDLE,
    CTUI_HS_NKEY("down down down down down down down down enter"),
    CTUI_HS_NIDLE,
    CTUI_HS_DUMP,
    CTUI_HS_NKEY("esc down enter"),
    CTUI_HS_NIDLE,
    CTUI_HS_DUMP,
    CTUI_HS_NKEY("down right"),
    CTUI_HS_UNTIL("Saved;"),
    CTUI_HS_NIDLE,
    CTUI_HS_NIDLE,
    CTUI_HS_DUMP,
    CTUI_HS_END};

static const SCREENS_CASE cases[] = {{"start", start_, 34, 110, NULL},
                                     {"pages", pages_, 34, 110, NULL},
                                     {"kbd", kbd_, 34, 110, NULL},
                                     {"typed", typed_, 34, 110, NULL},
                                     {"dropdown", dropdown_, 34, 110, NULL},
                                     {"zones", zones_, 34, 110, NULL},
                                     {"zlevels", zlevels_, 34, 110, NULL},
                                     {"keys", keys_, 34, 110, NULL},
                                     {"rules", rules_, 34, 110, NULL},
                                     {"live", live_, 34, 110, NULL},
                                     {"displays", displays_, 34, 110, NULL},
                                     {"services", services_, 34, 110, NULL},
                                     {"system", system_, 34, 110, NULL},
                                     {"look", look_, 34, 110, NULL},
                                     {0}};

static int prepare(const SCREENS_CASE *test_case, SCREENS_RUN *run) {
  (void)test_case;
  const char *text = run->scratch;

  if (screens_sh("rm -rf '%s/srun' && mkdir -p '%s/srun/run' '%s/srun/state' "
                 "'%s/srun/cfg' && chmod 700 '%s/srun/run' && "
                 "cp '%s/sset/config.json' '%s/srun/cfg/'",
                 text, text, text, text, text, text, text) != 0) {
    return -1;
  }

  screens_env(run, "XDG_STATE_HOME=%s/srun/state", text);
  screens_env(run, "XDG_RUNTIME_DIR=%s/srun/run", text);
  screens_env(run, "XDG_CONFIG_HOME=%s/srun/cfg", text);
  screens_env(run, "HOME=%s/srun", text);
  screens_env(run, "TERM=xterm-256color");
  screens_env(run, "COLORTERM=truecolor");
  static const char *const unset[] = {"WAYLAND_DISPLAY", "DISPLAY",
                                      "KITTY_WINDOW_ID",
                                      "DBUS_SESSION_BUS_ADDRESS", NULL};

  run->spawn.unset = unset;
  run->spawn.cwd = screens_fmt(run, "%s/srun", text);
  run->argv[1] = screens_fmt(run, "--config=%s/srun/cfg/config.json", text);

  return 0;
}

static void finish(const SCREENS_CASE *test_case, SCREENS_RUN *run) {
  screens_sh("cp '%s/srun/cfg/config.json' '%s/%s.config.json'", run->scratch,
             run->out, test_case->name);
}

const SCREENS_APP screens_settings = {"settings", cases, prepare, finish};
