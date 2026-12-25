/* ctui-files' cases on a copy of the playground (never Enter on a file:
 * xdg-open); the tree after each as CASE.tree */
#include "screens.h"

#include <errno.h>

#define K(lit) CTUI_HS_KEYS(lit)

static const CTUI_HARNESS_STEP start_[] = {
    CTUI_HS_UNTIL("12 items"), CTUI_HS_NIDLE, CTUI_HS_DUMP, CTUI_HS_END};

/* through the app's nodes (notes/ui-nodes.md): each write is answered
 * once its frame is drawn, so no QUIET between them */
static const CTUI_HARNESS_STEP nav_[] = {
    CTUI_HS_UNTIL("12 items"),
    CTUI_HS_NIDLE,
    CTUI_HS_NKEY("down down down down down down down enter"),
    CTUI_HS_DUMP,
    CTUI_HS_NKEY("down down"),
    CTUI_HS_DUMP,
    CTUI_HS_NKEY("."),
    CTUI_HS_DUMP,
    CTUI_HS_NKEY("s"),
    CTUI_HS_DUMP,
    CTUI_HS_NKEY("S"),
    CTUI_HS_DUMP,
    CTUI_HS_NKEY("ctrl+f a 1"),
    CTUI_HS_DUMP,
    CTUI_HS_NKEY("enter"),
    CTUI_HS_NKEY("esc"),
    CTUI_HS_DUMP,
    CTUI_HS_NKEY("left"),
    CTUI_HS_DUMP,
    CTUI_HS_END};

static const CTUI_HARNESS_STEP marks_[] = {
    CTUI_HS_UNTIL("12 items"),
    CTUI_HS_NIDLE,
    CTUI_HS_NKEY("down down down down down down down enter"),
    CTUI_HS_NKEY("space space"),
    CTUI_HS_NIDLE,
    CTUI_HS_DUMP,
    CTUI_HS_NKEY("ctrl+a"),
    CTUI_HS_NIDLE,
    CTUI_HS_DUMP,
    CTUI_HS_NKEY("ctrl+a"),
    CTUI_HS_NIDLE,
    CTUI_HS_DUMP,
    CTUI_HS_END};

static const CTUI_HARNESS_STEP ops_[] = {
    CTUI_HS_UNTIL("12 items"),
    CTUI_HS_NIDLE,
    CTUI_HS_NKEY("down down down down down down down enter"),
    CTUI_HS_NKEY("down down down y"),
    CTUI_HS_NIDLE,
    CTUI_HS_DUMP,
    CTUI_HS_NKEY("left"),
    CTUI_HS_NKEY("up up up up enter"),
    CTUI_HS_NKEY("p"),
    CTUI_HS_NIDLE,
    CTUI_HS_DUMP,
    CTUI_HS_NKEY("r"),
    CTUI_HS_NIDLE,
    CTUI_HS_DUMP,
    CTUI_HS_NKEY("esc"),
    CTUI_HS_NKEY("n"),
    CTUI_HS_NKEY("z z enter"),
    CTUI_HS_NIDLE,
    CTUI_HS_DUMP,
    CTUI_HS_NKEY("D"),
    CTUI_HS_NIDLE,
    CTUI_HS_DUMP,
    CTUI_HS_NKEY("esc"),
    CTUI_HS_NKEY("d"),
    CTUI_HS_NIDLE,
    CTUI_HS_DUMP,
    CTUI_HS_END};

static const CTUI_HARNESS_STEP tabs_[] = {CTUI_HS_UNTIL("12 items"),
                                          CTUI_HS_NIDLE,
                                          CTUI_HS_NKEY("ctrl+t"),
                                          CTUI_HS_NKEY("down enter"),
                                          CTUI_HS_NIDLE,
                                          CTUI_HS_DUMP,
                                          CTUI_HS_NKEY("["),
                                          CTUI_HS_NIDLE,
                                          CTUI_HS_DUMP,
                                          CTUI_HS_NKEY("]"),
                                          CTUI_HS_NKEY("ctrl+w"),
                                          CTUI_HS_NIDLE,
                                          CTUI_HS_DUMP,
                                          CTUI_HS_END};

static const CTUI_HARNESS_STEP goto_[] = {CTUI_HS_UNTIL("12 items"),
                                          CTUI_HS_NIDLE,
                                          CTUI_HS_NKEY(":"),
                                          CTUI_HS_NIDLE,
                                          CTUI_HS_DUMP,
                                          CTUI_HS_NKEY("esc"),
                                          CTUI_HS_NIDLE,
                                          CTUI_HS_DUMP,
                                          CTUI_HS_END};

static const CTUI_HARNESS_STEP preview_[] = {
    CTUI_HS_UNTIL("12 items"),
    CTUI_HS_NIDLE,
    CTUI_HS_NKEY("down down down down down down down down down enter"),
    CTUI_HS_NKEY("down down"),
    CTUI_HS_NIDLE,
    CTUI_HS_DUMP,
    CTUI_HS_NKEY("down"),
    CTUI_HS_NIDLE,
    CTUI_HS_DUMP,
    CTUI_HS_NKEY("tab"),
    CTUI_HS_NIDLE,
    CTUI_HS_DUMP,
    CTUI_HS_NKEY("tab"),
    CTUI_HS_NIDLE,
    CTUI_HS_DUMP,
    CTUI_HS_NKEY("tab"),
    CTUI_HS_NIDLE,
    CTUI_HS_DUMP,
    CTUI_HS_END};

static const CTUI_HARNESS_STEP archive_[] = {
    CTUI_HS_UNTIL("12 items"),
    CTUI_HS_NIDLE,
    CTUI_HS_NKEY("down down down down down down down down down down"),
    CTUI_HS_NKEY("enter"),
    CTUI_HS_NIDLE,
    CTUI_HS_DUMP,
    CTUI_HS_NKEY("enter"),
    CTUI_HS_NIDLE,
    CTUI_HS_DUMP,
    CTUI_HS_NKEY("down"),
    CTUI_HS_NIDLE,
    CTUI_HS_DUMP,
    CTUI_HS_NKEY("left"),
    CTUI_HS_NKEY("left"),
    CTUI_HS_NIDLE,
    CTUI_HS_DUMP,
    CTUI_HS_END};

static const CTUI_HARNESS_STEP search_[] = {
    CTUI_HS_UNTIL("12 items"),
    CTUI_HS_NIDLE,
    CTUI_HS_NKEY("/"),
    CTUI_HS_NIDLE,
    CTUI_HS_DUMP,
    CTUI_HS_NKEY("t x t space - i s : e m p t y enter"),
    CTUI_HS_NIDLE,
    CTUI_HS_DUMP,
    CTUI_HS_NKEY("down ctrl+f r"),
    CTUI_HS_NIDLE,
    CTUI_HS_DUMP,
    CTUI_HS_NKEY("esc"),
    CTUI_HS_NKEY("o"),
    CTUI_HS_NIDLE,
    CTUI_HS_DUMP,
    CTUI_HS_NKEY("/ enter"),
    CTUI_HS_NKEY("backspace"),
    CTUI_HS_NIDLE,
    CTUI_HS_DUMP,
    CTUI_HS_END};

static const CTUI_HARNESS_STEP form_[] = {
    CTUI_HS_UNTIL("12 items"),
    CTUI_HS_NIDLE,
    CTUI_HS_NKEY("F"),
    CTUI_HS_NKEY("down right right right right"),
    CTUI_HS_NIDLE,
    CTUI_HS_DUMP,
    CTUI_HS_NKEY("enter"),
    CTUI_HS_NIDLE,
    CTUI_HS_DUMP,
    CTUI_HS_NKEY("ctrl+s"),
    CTUI_HS_NKEY("ctrl+u T x t enter"),
    CTUI_HS_NIDLE,
    CTUI_HS_DUMP,
    CTUI_HS_NKEY("esc"),
    CTUI_HS_NKEY("tab tab end"),
    CTUI_HS_NKEY("enter"),
    CTUI_HS_NIDLE,
    CTUI_HS_DUMP,
    CTUI_HS_NKEY("F"),
    CTUI_HS_NIDLE,
    CTUI_HS_DUMP,
    CTUI_HS_NKEY("esc esc"),
    CTUI_HS_NKEY("tab tab end"),
    CTUI_HS_NKEY("d"),
    CTUI_HS_NKEY("left enter"),
    CTUI_HS_NIDLE,
    CTUI_HS_DUMP,
    CTUI_HS_END};

static const CTUI_HARNESS_STEP complete_[] = {
    CTUI_HS_UNTIL("12 items"),
    CTUI_HS_NIDLE,
    CTUI_HS_NKEY("/ e x t : p n g space b i"),
    CTUI_HS_NIDLE,
    CTUI_HS_DUMP,
    CTUI_HS_NKEY("down tab"),
    CTUI_HS_NIDLE,
    CTUI_HS_DUMP,
    CTUI_HS_NKEY("space - c o v tab"),
    CTUI_HS_NIDLE,
    CTUI_HS_DUMP,
    CTUI_HS_NKEY("esc esc"),
    CTUI_HS_NKEY("F"),
    CTUI_HS_NKEY("down right"),
    CTUI_HS_NKEY("down down down down down down down space"),
    CTUI_HS_NIDLE,
    CTUI_HS_DUMP,
    CTUI_HS_END};

static const CTUI_HARNESS_STEP tags_[] = {
    CTUI_HS_UNTIL("12 items"),
    CTUI_HS_NIDLE,
    CTUI_HS_NKEY("down down down down down down down enter"),
    CTUI_HS_NKEY("down down t"),
    CTUI_HS_NIDLE,
    CTUI_HS_DUMP,
    CTUI_HS_NKEY("s o u p down right right right right"),
    CTUI_HS_NIDLE,
    CTUI_HS_DUMP,
    CTUI_HS_NKEY("enter"),
    CTUI_HS_NIDLE,
    CTUI_HS_DUMP,
    CTUI_HS_NKEY("space space t"),
    CTUI_HS_NIDLE,
    CTUI_HS_DUMP,
    CTUI_HS_NKEY("esc"),
    CTUI_HS_NKEY("/ t a g : s o u p enter"),
    CTUI_HS_NIDLE,
    CTUI_HS_DUMP,
    CTUI_HS_END};

static const CTUI_HARNESS_STEP resize_[] = {CTUI_HS_UNTIL("12 items"),
                                            CTUI_HS_NIDLE,
                                            CTUI_HS_RESIZE(24, 60),
                                            CTUI_HS_QUIET,
                                            CTUI_HS_DUMP,
                                            CTUI_HS_RESIZE(40, 140),
                                            CTUI_HS_QUIET,
                                            CTUI_HS_DUMP,
                                            CTUI_HS_END};

static const CTUI_HARNESS_STEP mouse_[] = {CTUI_HS_UNTIL("12 items"),
                                           CTUI_HS_NIDLE,
                                           CTUI_HS_NMOUSE("click 39 5"),
                                           CTUI_HS_NIDLE,
                                           CTUI_HS_DUMP,
                                           CTUI_HS_NMOUSE("click 39 5"),
                                           CTUI_HS_NIDLE,
                                           CTUI_HS_DUMP,
                                           CTUI_HS_NMOUSE("scroll down 39 7"),
                                           CTUI_HS_NIDLE,
                                           CTUI_HS_DUMP,
                                           CTUI_HS_NMOUSE("click 4 5"),
                                           CTUI_HS_NIDLE,
                                           CTUI_HS_DUMP,
                                           CTUI_HS_END};

/* the widgets' own nodes: what a row says, not where it is drawn */
static const CTUI_HARNESS_STEP widgets_[] = {
    CTUI_HS_UNTIL("12 items"), CTUI_HS_NIDLE,
    CTUI_HS_NEQ("ui/w/files/rows", "12"),
    CTUI_HS_NEQ("ui/w/files/selected", "0"),
    CTUI_HS_NEQ("ui/w/files/selected_text", " binary/"),
    CTUI_HS_NEQ("ui/w/places/label", "Home"),
    CTUI_HS_NEQ("ui/w/filter/shown", "0"), /* until ctrl+f */
    /* every widget drawn: the named ones and the rest as KIND/N */
    CTUI_HS_NLIST("ui/w"),
    /* the cursor set from outside: previewed as a move by key is */
    CTUI_HS_NWRITE("ui/w/files/selected", "7"),
    CTUI_HS_NEQ("ui/w/files/selected_text", " names/"), CTUI_HS_DUMP,
    CTUI_HS_NREFUSED("ui/w/files/selected", "12", ERANGE),
    CTUI_HS_NKEY("enter"), CTUI_HS_NWAIT("ui/w/files/rows", "17"),
    CTUI_HS_NKEY("ctrl+f"), CTUI_HS_NTEXT("a1"),
    CTUI_HS_NEQ("ui/w/filter/text", "a1"),
    CTUI_HS_NEQ("ui/w/filter/shown", "1"), CTUI_HS_NEQ("ui/w/files/rows", "2"),
    CTUI_HS_NEQ("ui/w/files/selected_text", " a1.txt"), CTUI_HS_DUMP,
    CTUI_HS_NLIST("ui/w/filter"), CTUI_HS_END};

/* a big table by column (ui/w/NAME/cells, view, find): many/'s 2000
 * files, the rows on screen only */
static const CTUI_HARNESS_STEP many_[] = {
    CTUI_HS_UNTIL("12 items"), CTUI_HS_NIDLE,
    CTUI_HS_NEQ("ui/w/files/columns", "Name|Size|Modified"),
    CTUI_HS_NWRITE("ui/w/files/find", "name= many/"),
    CTUI_HS_NEQ("ui/w/files/cells/name", " many/"), CTUI_HS_NKEY("enter"),
    CTUI_HS_NWAIT("ui/w/files/rows", "2000"), CTUI_HS_NIDLE,
    CTUI_HS_NEQ("ui/w/files/cells/name", " file-0000.txt"),
    CTUI_HS_NEQ("ui/w/files/cells/size", "2 B"), CTUI_HS_NKEY("pgdn pgdn pgdn"),
    CTUI_HS_DUMP, CTUI_HS_NLIST("ui/w/files/view"),
    CTUI_HS_NWRITE("ui/w/files/find", "name= file-1500.txt"),
    CTUI_HS_NEQ("ui/w/files/selected", "1500"),
    CTUI_HS_NEQ("ui/w/files/cells/size", "5 B"), CTUI_HS_DUMP,
    CTUI_HS_NREFUSED("ui/w/files/find", "name= nothing.txt", ENOENT),
    CTUI_HS_NREFUSED("ui/w/files/find", "nothing", EINVAL),
    /* a dialog nobody named, typed into: its line, then a button */
    CTUI_HS_NKEY("r"), CTUI_HS_NLIST("ui/w/dialog"),
    CTUI_HS_NWRITE("ui/w/dialog/0/entry", "renamed.txt"), CTUI_HS_DUMP,
    CTUI_HS_NREFUSED("ui/w/dialog/0/press", "Nope", ENOENT),
    CTUI_HS_NWRITE("ui/w/dialog/0/press", "Rename"),
    CTUI_HS_NWAIT("ui/w/files/cells/name", " renamed.txt"), CTUI_HS_NIDLE,
    CTUI_HS_DUMP, CTUI_HS_END};

static const SCREENS_CASE cases[] = {{"start", start_, 30, 110, NULL},
                                     {"widgets", widgets_, 30, 110, NULL},
                                     {"nav", nav_, 30, 110, NULL},
                                     {"marks", marks_, 30, 110, NULL},
                                     {"ops", ops_, 30, 110, NULL},
                                     {"tabs", tabs_, 30, 110, NULL},
                                     {"goto", goto_, 30, 110, NULL},
                                     {"preview", preview_, 30, 110, NULL},
                                     {"archive", archive_, 30, 110, NULL},
                                     {"search", search_, 30, 110, NULL},
                                     {"form", form_, 30, 110, NULL},
                                     {"complete", complete_, 30, 110, NULL},
                                     {"tags", tags_, 30, 110, NULL},
                                     {"resize", resize_, 30, 110, NULL},
                                     {"mouse", mouse_, 30, 110, NULL},
                                     {"many", many_, 30, 110, NULL},
                                     {0}};

static int prepare(const SCREENS_CASE *test_case, SCREENS_RUN *run) {
  (void)test_case;
  const char *text = run->scratch;

  if (screens_sh("chmod -R u+w '%s/firun' 2>/dev/null; rm -rf '%s/firun' && "
                 "mkdir -p '%s/firun/run' '%s/firun/data' '%s/firun/state' "
                 "'%s/firun/cache' && chmod 700 '%s/firun/run' && "
                 "cp -a '%s/fplay' '%s/firun/play'",
                 text, text, text, text, text, text, text, text, text) != 0) {
    return -1;
  }

  screens_env(run, "CTUI_WM_PLUGIN_PATH=%s/plugins", run->bindir);
  screens_env(run, "XDG_STATE_HOME=%s/firun/state", text);
  screens_env(run, "XDG_RUNTIME_DIR=%s/firun/run", text);
  screens_env(run, "XDG_DATA_HOME=%s/firun/data", text);
  screens_env(run, "XDG_CACHE_HOME=%s/firun/cache", text);
  screens_env(run, "HOME=%s/firun", text);
  screens_env(run, "TERM=xterm-256color");
  screens_env(run, "COLORTERM=truecolor");
  static const char *const unset[] = {"WAYLAND_DISPLAY", "DISPLAY",
                                      "KITTY_WINDOW_ID",
                                      "DBUS_SESSION_BUS_ADDRESS", NULL};

  run->spawn.unset = unset;
  run->spawn.cwd = screens_fmt(run, "%s/firun/play", text);
  run->argv[1] = run->spawn.cwd;
  run->mask = screens_fmt(run, "%s/firun", text);
  run->mask_as = "RUN";

  return 0;
}

static void finish(const SCREENS_CASE *test_case, SCREENS_RUN *run) {
  screens_sh("cd '%s/firun' && find play data -printf '%%P %%s %%y\\n' | sort "
             "> '%s/%s.tree'",
             run->scratch, run->out, test_case->name);
}

const SCREENS_APP screens_files = {"files", cases, prepare, finish};
