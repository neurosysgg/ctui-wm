/* ctui-git's cases on fixtures.sh's scratch repos (no GitHub searches);
 * each case on a fresh copy of them, `git status --short` of alpha after
 * it as CASE.git */
#include "screens.h"

#define K(lit) CTUI_HS_KEYS(lit)

static const CTUI_HARNESS_STEP repos[] = {CTUI_HS_UNTIL("3 repos"),
                                          CTUI_HS_QUIET,
                                          CTUI_HS_DUMP,
                                          K(CTUI_HK_RIGHT),
                                          CTUI_HS_UNTIL("\xe2\x96\xbe alpha"),
                                          CTUI_HS_QUIET_MS(300),
                                          CTUI_HS_DUMP,
                                          K(CTUI_HK_DOWN),
                                          K(CTUI_HK_DOWN),
                                          CTUI_HS_QUIET,
                                          CTUI_HS_DUMP,
                                          K("r"),
                                          CTUI_HS_QUIET_MS(400),
                                          CTUI_HS_DUMP,
                                          CTUI_HS_END};

static const CTUI_HARNESS_STEP log_[] = {
    CTUI_HS_UNTIL("3 repos"),
    K(CTUI_HK_ENTER),
    CTUI_HS_UNTIL("7 commits"),
    CTUI_HS_QUIET,
    CTUI_HS_DUMP,
    K(CTUI_HK_DOWN),
    K(CTUI_HK_DOWN),
    CTUI_HS_QUIET,
    CTUI_HS_DUMP,
    K(CTUI_HK_ENTER),
    CTUI_HS_UNTIL("2 files"),
    CTUI_HS_QUIET,
    CTUI_HS_DUMP,
    K("]"),
    CTUI_HS_QUIET,
    CTUI_HS_DUMP,
    K(CTUI_HK_ESC),
    CTUI_HS_UNTIL("7 commits"),
    K("/"),
    CTUI_HS_QUIET,
    K("number 3"),
    K(CTUI_HK_ENTER),
    CTUI_HS_UNTIL("1 commit"),
    CTUI_HS_QUIET,
    CTUI_HS_DUMP,
    K(CTUI_HK_ESC),
    CTUI_HS_UNTIL("7 commits"),
    K("a"),
    CTUI_HS_UNTIL("all \xc2\xb7 8 commits"),
    CTUI_HS_QUIET,
    CTUI_HS_DUMP,
    CTUI_HS_END};

static const CTUI_HARNESS_STEP status[] = {
    CTUI_HS_UNTIL("3 repos"),
    K(CTUI_HK_ENTER),
    CTUI_HS_UNTIL("7 commits"),
    K(CTUI_HK_TAB),
    CTUI_HS_UNTIL("1 staged"),
    CTUI_HS_UNTIL("+staged"),
    CTUI_HS_QUIET,
    CTUI_HS_DUMP,
    K(CTUI_HK_DOWN),
    CTUI_HS_UNTIL("b/file.txt"),
    CTUI_HS_QUIET,
    CTUI_HS_DUMP,
    K(" "),
    CTUI_HS_UNTIL("2 staged"),
    CTUI_HS_UNTIL("b/untracked.txt"),
    CTUI_HS_QUIET,
    CTUI_HS_DUMP,
    K(CTUI_HK_ENTER),
    CTUI_HS_UNTIL("unstage hunk"),
    CTUI_HS_QUIET,
    CTUI_HS_DUMP,
    K("]"),
    CTUI_HS_QUIET,
    CTUI_HS_DUMP,
    K(CTUI_HK_ESC),
    CTUI_HS_UNTIL("Enter diff"),
    K("d"),
    CTUI_HS_UNTIL("Delete the untracked"),
    CTUI_HS_QUIET,
    CTUI_HS_DUMP,
    K(CTUI_HK_ESC),
    CTUI_HS_GONE("Delete the untracked"),
    K("c"),
    CTUI_HS_UNTIL("A one-line message"),
    CTUI_HS_QUIET,
    CTUI_HS_DUMP,
    K(CTUI_HK_ESC),
    CTUI_HS_GONE("A one-line message"),
    CTUI_HS_END};

static const CTUI_HARNESS_STEP branches[] = {CTUI_HS_UNTIL("3 repos"),
                                             K(CTUI_HK_ENTER),
                                             CTUI_HS_UNTIL("7 commits"),
                                             K(CTUI_HK_TAB),
                                             K(CTUI_HK_TAB),
                                             CTUI_HS_UNTIL("3 branches"),
                                             CTUI_HS_QUIET,
                                             CTUI_HS_DUMP,
                                             K(CTUI_HK_DOWN),
                                             CTUI_HS_QUIET,
                                             CTUI_HS_DUMP,
                                             K("n"),
                                             CTUI_HS_UNTIL("New branch"),
                                             CTUI_HS_QUIET,
                                             CTUI_HS_DUMP,
                                             K(CTUI_HK_ESC),
                                             CTUI_HS_GONE("New branch"),
                                             K("t"),
                                             CTUI_HS_UNTIL("New tag"),
                                             CTUI_HS_QUIET,
                                             CTUI_HS_DUMP,
                                             K(CTUI_HK_ESC),
                                             CTUI_HS_GONE("New tag"),
                                             K("d"),
                                             CTUI_HS_UNTIL("Delete the branch"),
                                             CTUI_HS_QUIET,
                                             CTUI_HS_DUMP,
                                             K(CTUI_HK_ESC),
                                             CTUI_HS_GONE("Delete the branch"),
                                             K("l"),
                                             CTUI_HS_UNTIL("6 commits"),
                                             CTUI_HS_QUIET,
                                             CTUI_HS_DUMP,
                                             CTUI_HS_END};

/* Shift+Tab from the log goes back to Repos, not round to GitHub: what
 * the .sh case did too */
static const CTUI_HARNESS_STEP github[] = {CTUI_HS_UNTIL("3 repos"),
                                           K(CTUI_HK_ENTER),
                                           CTUI_HS_UNTIL("7 commits"),
                                           K(CTUI_HK_BTAB),
                                           CTUI_HS_UNTIL("Enter log"),
                                           CTUI_HS_QUIET,
                                           CTUI_HS_DUMP,
                                           K("/"),
                                           CTUI_HS_QUIET,
                                           CTUI_HS_DUMP,
                                           K(CTUI_HK_ESC),
                                           CTUI_HS_QUIET,
                                           CTUI_HS_DUMP,
                                           CTUI_HS_END};

static const CTUI_HARNESS_STEP mouse[] = {CTUI_HS_UNTIL("3 repos"),
                                          CTUI_HS_QUIET,
                                          CTUI_HS_CLICK(8, 3),
                                          CTUI_HS_UNTIL("7 commits"),
                                          CTUI_HS_QUIET,
                                          CTUI_HS_DUMP,
                                          CTUI_HS_CLICK(8, 3),
                                          CTUI_HS_QUIET_MS(300),
                                          CTUI_HS_DUMP,
                                          CTUI_HS_CLICK(20, 1),
                                          CTUI_HS_UNTIL("1 staged"),
                                          CTUI_HS_UNTIL("+staged"),
                                          CTUI_HS_QUIET,
                                          CTUI_HS_DUMP,
                                          CTUI_HS_WHEEL_DOWN(30, 8),
                                          CTUI_HS_QUIET,
                                          CTUI_HS_DUMP,
                                          CTUI_HS_END};

static const CTUI_HARNESS_STEP resize[] = {CTUI_HS_UNTIL("3 repos"),
                                           K(CTUI_HK_ENTER),
                                           CTUI_HS_UNTIL("7 commits"),
                                           CTUI_HS_QUIET,
                                           CTUI_HS_RESIZE(24, 70),
                                           CTUI_HS_QUIET,
                                           CTUI_HS_DUMP,
                                           CTUI_HS_RESIZE(40, 140),
                                           CTUI_HS_QUIET,
                                           CTUI_HS_DUMP,
                                           CTUI_HS_END};

static const SCREENS_CASE cases[] = {
    {"repos", repos, 32, 110, NULL},   {"log", log_, 32, 110, NULL},
    {"status", status, 32, 110, NULL}, {"branches", branches, 32, 110, NULL},
    {"github", github, 32, 110, NULL}, {"mouse", mouse, 32, 110, NULL},
    {"resize", resize, 32, 110, NULL}, {0}};

static int prepare(const SCREENS_CASE *c, SCREENS_RUN *run) {
  (void)c;
  const char *s = run->scratch;
  if (screens_sh("rm -rf '%s/grun' && cp -a '%s/gset' '%s/grun' && "
                 "mkdir -p '%s/grun/run' '%s/grun/state' && "
                 "chmod 700 '%s/grun/run'",
                 s, s, s, s, s, s) != 0) {
    return -1;
  }
  screens_env(run, "HOME=%s/grun/home", s);
  screens_env(run, "XDG_STATE_HOME=%s/grun/state", s);
  screens_env(run, "XDG_RUNTIME_DIR=%s/grun/run", s);
  screens_env(run, "XDG_CONFIG_HOME=%s/grun/home/.config", s);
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
  run->spawn.cwd = screens_fmt(run, "%s/grun/home", s);
  run->mask = screens_fmt(run, "%s/grun", s);
  run->mask_as = "RUN";
  return 0;
}

static void finish(const SCREENS_CASE *c, SCREENS_RUN *run) {
  screens_sh("git -C '%s/grun/home/Projects/alpha' status --short "
             "> '%s/%s.git' 2>&1",
             run->scratch, run->out, c->name);
}

const SCREENS_APP screens_git = {"git", cases, prepare, finish};
