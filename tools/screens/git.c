/* ctui-git's cases on fixtures.sh's scratch repos (no GitHub searches);
 * each case on a fresh copy of them, `git status --short` of alpha after
 * it as CASE.git */
#include "screens.h"

#define K(lit) CTUI_HS_KEYS(lit)

static const CTUI_HARNESS_STEP repos[] = {CTUI_HS_UNTIL("3 repos"),
                                          CTUI_HS_NIDLE,
                                          CTUI_HS_DUMP,
                                          CTUI_HS_NKEY("right"),
                                          CTUI_HS_UNTIL("\xe2\x96\xbe alpha"),
                                          CTUI_HS_QUIET_MS(300),
                                          CTUI_HS_NIDLE,
                                          CTUI_HS_DUMP,
                                          CTUI_HS_NKEY("down down"),
                                          CTUI_HS_NIDLE,
                                          CTUI_HS_DUMP,
                                          CTUI_HS_NKEY("r"),
                                          CTUI_HS_QUIET_MS(400),
                                          CTUI_HS_NIDLE,
                                          CTUI_HS_DUMP,
                                          CTUI_HS_NLIST("ui/w"),
                                          CTUI_HS_END};

static const CTUI_HARNESS_STEP log_[] = {
    CTUI_HS_UNTIL("3 repos"),
    CTUI_HS_NKEY("enter"),
    CTUI_HS_UNTIL("7 commits"),
    CTUI_HS_NIDLE,
    CTUI_HS_NIDLE,
    CTUI_HS_DUMP,
    CTUI_HS_NKEY("down down"),
    CTUI_HS_NIDLE,
    CTUI_HS_DUMP,
    CTUI_HS_NKEY("enter"),
    CTUI_HS_UNTIL("2 files"),
    CTUI_HS_NIDLE,
    CTUI_HS_NIDLE,
    CTUI_HS_DUMP,
    CTUI_HS_NKEY("]"),
    CTUI_HS_NIDLE,
    CTUI_HS_DUMP,
    CTUI_HS_NKEY("esc"),
    CTUI_HS_UNTIL("7 commits"),
    CTUI_HS_NKEY("/"),
    CTUI_HS_NKEY("n u m b e r space 3 enter"),
    CTUI_HS_UNTIL("1 commit"),
    CTUI_HS_NIDLE,
    CTUI_HS_NIDLE,
    CTUI_HS_DUMP,
    CTUI_HS_NKEY("esc"),
    CTUI_HS_UNTIL("7 commits"),
    CTUI_HS_NKEY("a"),
    CTUI_HS_UNTIL("all \xc2\xb7 8 commits"),
    CTUI_HS_NIDLE,
    CTUI_HS_NIDLE,
    CTUI_HS_DUMP,
    CTUI_HS_END};

static const CTUI_HARNESS_STEP status[] = {
    CTUI_HS_UNTIL("3 repos"),
    CTUI_HS_NKEY("enter"),
    CTUI_HS_UNTIL("7 commits"),
    CTUI_HS_NKEY("tab"),
    CTUI_HS_UNTIL("1 staged"),
    CTUI_HS_UNTIL("+staged"),
    CTUI_HS_NIDLE,
    CTUI_HS_NIDLE,
    CTUI_HS_DUMP,
    CTUI_HS_NKEY("down"),
    CTUI_HS_UNTIL("b/file.txt"),
    CTUI_HS_NIDLE,
    CTUI_HS_NIDLE,
    CTUI_HS_DUMP,
    CTUI_HS_NKEY("space"),
    CTUI_HS_UNTIL("2 staged"),
    CTUI_HS_UNTIL("b/untracked.txt"),
    CTUI_HS_NIDLE,
    CTUI_HS_NIDLE,
    CTUI_HS_DUMP,
    CTUI_HS_NKEY("enter"),
    CTUI_HS_UNTIL("unstage hunk"),
    CTUI_HS_NIDLE,
    CTUI_HS_NIDLE,
    CTUI_HS_DUMP,
    CTUI_HS_NKEY("]"),
    CTUI_HS_NIDLE,
    CTUI_HS_DUMP,
    CTUI_HS_NKEY("esc"),
    CTUI_HS_UNTIL("Enter diff"),
    CTUI_HS_NKEY("d"),
    CTUI_HS_UNTIL("Delete the untracked"),
    CTUI_HS_NIDLE,
    CTUI_HS_NIDLE,
    CTUI_HS_DUMP,
    CTUI_HS_NKEY("esc"),
    CTUI_HS_GONE("Delete the untracked"),
    CTUI_HS_NKEY("c"),
    CTUI_HS_UNTIL("A one-line message"),
    CTUI_HS_NIDLE,
    CTUI_HS_NIDLE,
    CTUI_HS_DUMP,
    CTUI_HS_NKEY("esc"),
    CTUI_HS_GONE("A one-line message"),
    CTUI_HS_END};

static const CTUI_HARNESS_STEP branches[] = {CTUI_HS_UNTIL("3 repos"),
                                             CTUI_HS_NKEY("enter"),
                                             CTUI_HS_UNTIL("7 commits"),
                                             CTUI_HS_NKEY("tab tab"),
                                             CTUI_HS_UNTIL("3 branches"),
                                             CTUI_HS_NIDLE,
                                             CTUI_HS_NIDLE,
                                             CTUI_HS_DUMP,
                                             CTUI_HS_NKEY("down"),
                                             CTUI_HS_NIDLE,
                                             CTUI_HS_DUMP,
                                             CTUI_HS_NKEY("n"),
                                             CTUI_HS_UNTIL("New branch"),
                                             CTUI_HS_NIDLE,
                                             CTUI_HS_NIDLE,
                                             CTUI_HS_DUMP,
                                             CTUI_HS_NKEY("esc"),
                                             CTUI_HS_GONE("New branch"),
                                             CTUI_HS_NKEY("t"),
                                             CTUI_HS_UNTIL("New tag"),
                                             CTUI_HS_NIDLE,
                                             CTUI_HS_NIDLE,
                                             CTUI_HS_DUMP,
                                             CTUI_HS_NKEY("esc"),
                                             CTUI_HS_GONE("New tag"),
                                             CTUI_HS_NKEY("d"),
                                             CTUI_HS_UNTIL("Delete the branch"),
                                             CTUI_HS_NIDLE,
                                             CTUI_HS_NIDLE,
                                             CTUI_HS_DUMP,
                                             CTUI_HS_NKEY("esc"),
                                             CTUI_HS_GONE("Delete the branch"),
                                             CTUI_HS_NKEY("l"),
                                             CTUI_HS_UNTIL("6 commits"),
                                             CTUI_HS_NIDLE,
                                             CTUI_HS_NIDLE,
                                             CTUI_HS_DUMP,
                                             CTUI_HS_END};

/* Shift+Tab from the log goes back to Repos, not round to GitHub: what
 * the .sh case did too */
static const CTUI_HARNESS_STEP github[] = {CTUI_HS_UNTIL("3 repos"),
                                           CTUI_HS_NKEY("enter"),
                                           CTUI_HS_UNTIL("7 commits"),
                                           CTUI_HS_NKEY("backtab"),
                                           CTUI_HS_UNTIL("Enter log"),
                                           CTUI_HS_NIDLE,
                                           CTUI_HS_NIDLE,
                                           CTUI_HS_DUMP,
                                           CTUI_HS_NKEY("/"),
                                           CTUI_HS_NIDLE,
                                           CTUI_HS_DUMP,
                                           CTUI_HS_NKEY("esc"),
                                           CTUI_HS_NIDLE,
                                           CTUI_HS_DUMP,
                                           CTUI_HS_END};

static const CTUI_HARNESS_STEP mouse[] = {CTUI_HS_UNTIL("3 repos"),
                                          CTUI_HS_NIDLE,
                                          CTUI_HS_NMOUSE("click 7 2"),
                                          CTUI_HS_UNTIL("7 commits"),
                                          CTUI_HS_NIDLE,
                                          CTUI_HS_NIDLE,
                                          CTUI_HS_DUMP,
                                          CTUI_HS_NMOUSE("click 7 2"),
                                          CTUI_HS_QUIET_MS(300),
                                          CTUI_HS_NIDLE,
                                          CTUI_HS_DUMP,
                                          CTUI_HS_NMOUSE("click 19 0"),
                                          CTUI_HS_UNTIL("1 staged"),
                                          CTUI_HS_UNTIL("+staged"),
                                          CTUI_HS_NIDLE,
                                          CTUI_HS_NIDLE,
                                          CTUI_HS_DUMP,
                                          CTUI_HS_NMOUSE("scroll down 29 7"),
                                          CTUI_HS_NIDLE,
                                          CTUI_HS_DUMP,
                                          CTUI_HS_END};

static const CTUI_HARNESS_STEP resize[] = {CTUI_HS_UNTIL("3 repos"),
                                           CTUI_HS_NKEY("enter"),
                                           CTUI_HS_UNTIL("7 commits"),
                                           CTUI_HS_NIDLE,
                                           CTUI_HS_RESIZE(24, 70),
                                           CTUI_HS_QUIET,
                                           CTUI_HS_NIDLE,
                                           CTUI_HS_DUMP,
                                           CTUI_HS_RESIZE(40, 140),
                                           CTUI_HS_QUIET,
                                           CTUI_HS_NIDLE,
                                           CTUI_HS_DUMP,
                                           CTUI_HS_END};

static const SCREENS_CASE cases[] = {
    {"repos", repos, 32, 110, NULL},   {"log", log_, 32, 110, NULL},
    {"status", status, 32, 110, NULL}, {"branches", branches, 32, 110, NULL},
    {"github", github, 32, 110, NULL}, {"mouse", mouse, 32, 110, NULL},
    {"resize", resize, 32, 110, NULL}, {0}};

static int prepare(const SCREENS_CASE *test_case, SCREENS_RUN *run) {
  (void)test_case;
  const char *text = run->scratch;

  if (screens_sh("rm -rf '%s/grun' && cp -a '%s/gset' '%s/grun' && "
                 "mkdir -p '%s/grun/run' '%s/grun/state' && "
                 "chmod 700 '%s/grun/run'",
                 text, text, text, text, text, text) != 0) {
    return -1;
  }

  screens_env(run, "HOME=%s/grun/home", text);
  screens_env(run, "XDG_STATE_HOME=%s/grun/state", text);
  screens_env(run, "XDG_RUNTIME_DIR=%s/grun/run", text);
  screens_env(run, "XDG_CONFIG_HOME=%s/grun/home/.config", text);
  screens_env(run, "TERM=xterm-256color");
  screens_env(run, "COLORTERM=truecolor");
  screens_env(run, "GIT_CONFIG_NOSYSTEM=1");
  screens_env(run, "PATH=/usr/bin:/bin");
  screens_env(run, "GIT_AUTHOR_DATE=2026-09-09T12:00:00");
  screens_env(run, "GIT_COMMITTER_DATE=2026-09-09T12:00:00");
  static const char *const unset[] = {"WAYLAND_DISPLAY",
                                      "DISPLAY",
                                      "KITTY_WINDOW_ID",
                                      "DBUS_SESSION_BUS_ADDRESS",
                                      "GH_TOKEN",
                                      "GITHUB_TOKEN",
                                      NULL};

  run->spawn.unset = unset;
  run->spawn.cwd = screens_fmt(run, "%s/grun/home", text);
  run->mask = screens_fmt(run, "%s/grun", text);
  run->mask_as = "RUN";

  return 0;
}

static void finish(const SCREENS_CASE *test_case, SCREENS_RUN *run) {
  screens_sh("git -C '%s/grun/home/Projects/alpha' status --short "
             "> '%s/%s.git' 2>&1",
             run->scratch, run->out, test_case->name);
}

const SCREENS_APP screens_git = {"git", cases, prepare, finish};
