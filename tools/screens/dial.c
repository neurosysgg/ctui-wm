/* ctui-dial (notes/dial.md) in a scratch $HOME: two desktop entries, a
 * $PATH of three commands, a "dial" config of five tiles and a dirs.json
 * (one gone folder, pruned). --dry-run prints the pick instead of
 * exec'ing the shell, so each case ends on that line. */
#include "screens.h"

#include <string.h>

#define K(lit) CTUI_HS_KEYS(lit)

static const CTUI_HARNESS_STEP start_[] = {CTUI_HS_UNTIL("Recent folders"),
                                           CTUI_HS_QUIET,
                                           CTUI_HS_DUMP,
                                           K(CTUI_HK_DOWN),
                                           CTUI_HS_QUIET,
                                           CTUI_HS_DUMP,
                                           K(CTUI_HK_ESC),
                                           CTUI_HS_ENDED,
                                           CTUI_HS_DUMP,
                                           CTUI_HS_END};

static const CTUI_HARNESS_STEP filter_[] = {CTUI_HS_UNTIL("Recent folders"),
                                            K("pro"),
                                            CTUI_HS_QUIET,
                                            CTUI_HS_DUMP,
                                            K(CTUI_HK_DOWN),
                                            K(CTUI_HK_DOWN),
                                            CTUI_HS_QUIET,
                                            CTUI_HS_DUMP,
                                            K(CTUI_HK_ENTER),
                                            CTUI_HS_ENDED,
                                            CTUI_HS_DUMP,
                                            CTUI_HS_END};

static const CTUI_HARNESS_STEP apps_[] = {CTUI_HS_UNTIL("Recent folders"),
                                          K("too"),
                                          CTUI_HS_QUIET,
                                          CTUI_HS_DUMP,
                                          K(CTUI_HK_TAB),
                                          CTUI_HS_QUIET,
                                          CTUI_HS_DUMP,
                                          K(CTUI_HK_ESC),
                                          CTUI_HS_QUIET,
                                          K("ed"),
                                          CTUI_HS_QUIET,
                                          CTUI_HS_DUMP,
                                          K(CTUI_HK_DOWN),
                                          K(CTUI_HK_ENTER),
                                          CTUI_HS_ENDED,
                                          CTUI_HS_DUMP,
                                          CTUI_HS_END};

static const CTUI_HARNESS_STEP keys_[] = {CTUI_HS_UNTIL("Recent folders"),
                                          K("4"), CTUI_HS_ENDED, CTUI_HS_DUMP,
                                          CTUI_HS_END};

static const CTUI_HARNESS_STEP alt_[] = {CTUI_HS_UNTIL("Recent folders"),
                                         K("\x1b"
                                           "2"),
                                         CTUI_HS_ENDED, CTUI_HS_DUMP,
                                         CTUI_HS_END};

static const CTUI_HARNESS_STEP line_[] = {CTUI_HS_UNTIL("Recent folders"),
                                          K("ls -la ~"),
                                          CTUI_HS_QUIET,
                                          CTUI_HS_DUMP,
                                          K(CTUI_HK_ENTER),
                                          CTUI_HS_ENDED,
                                          CTUI_HS_DUMP,
                                          CTUI_HS_END};

static const CTUI_HARNESS_STEP missing_[] = {CTUI_HS_UNTIL("Recent folders"),
                                             K("5"),
                                             CTUI_HS_QUIET,
                                             CTUI_HS_DUMP,
                                             K("\x03"),
                                             CTUI_HS_ENDED,
                                             CTUI_HS_DUMP,
                                             CTUI_HS_END};

static const CTUI_HARNESS_STEP click_[] = {CTUI_HS_UNTIL("Recent folders"),
                                           CTUI_HS_QUIET,
                                           CTUI_HS_CLICK(10, 9),
                                           CTUI_HS_ENDED,
                                           CTUI_HS_DUMP,
                                           CTUI_HS_END};

static const CTUI_HARNESS_STEP small_[] = {CTUI_HS_UNTIL("Recent folders"),
                                           CTUI_HS_QUIET,
                                           CTUI_HS_DUMP,
                                           CTUI_HS_RESIZE(12, 44),
                                           CTUI_HS_QUIET,
                                           CTUI_HS_DUMP,
                                           CTUI_HS_END};

/* Tier 2 with a real zsh (its PATH has /usr/bin for this case): ls's
 * options are zsh's own completion, not the launcher's paths */
static const CTUI_HARNESS_STEP zsh_[] = {CTUI_HS_UNTIL("Recent folders"),
                                         K("ls --almost-a"),
                                         CTUI_HS_UNTIL("--almost-all"),
                                         CTUI_HS_QUIET,
                                         CTUI_HS_DUMP,
                                         K(CTUI_HK_TAB),
                                         CTUI_HS_QUIET,
                                         CTUI_HS_DUMP,
                                         K(CTUI_HK_ENTER),
                                         CTUI_HS_ENDED,
                                         CTUI_HS_DUMP,
                                         CTUI_HS_END};

/* a tile's program with remembered folders (its own fixture: a "tool"
 * tile and progs.json): the tile's mark, it opened, 2 picks the second
 * folder; then typing its name lists them */
static const CTUI_HARNESS_STEP progs_[] = {CTUI_HS_UNTIL("Recent folders"),
                                           CTUI_HS_QUIET,
                                           CTUI_HS_DUMP,
                                           K("6"),
                                           CTUI_HS_UNTIL("here ("),
                                           CTUI_HS_QUIET,
                                           CTUI_HS_DUMP,
                                           K("2"),
                                           CTUI_HS_ENDED,
                                           CTUI_HS_DUMP,
                                           CTUI_HS_END};

static const CTUI_HARNESS_STEP progline_[] = {CTUI_HS_UNTIL("Recent folders"),
                                              K("too"),
                                              CTUI_HS_UNTIL("tool in"),
                                              CTUI_HS_QUIET,
                                              CTUI_HS_DUMP,
                                              K(CTUI_HK_ESC),
                                              CTUI_HS_QUIET,
                                              K(CTUI_HK_ESC),
                                              CTUI_HS_ENDED,
                                              CTUI_HS_DUMP,
                                              CTUI_HS_END};

/* a workspace whose folder is asked for (its own fixture): its tile, it
 * opened on the recent folders, 1 picked -- refused here: no ctui-term */
static const CTUI_HARNESS_STEP ws_[] = {CTUI_HS_UNTIL("Recent folders"),
                                        CTUI_HS_QUIET,
                                        CTUI_HS_DUMP,
                                        K("6"),
                                        CTUI_HS_UNTIL("here ("),
                                        CTUI_HS_QUIET,
                                        CTUI_HS_DUMP,
                                        K("1"),
                                        CTUI_HS_UNTIL("need ctui-term"),
                                        CTUI_HS_QUIET,
                                        CTUI_HS_DUMP,
                                        K("\x03"),
                                        CTUI_HS_ENDED,
                                        CTUI_HS_END};

static const SCREENS_CASE cases[] = {{"start", start_, 24, 90, NULL},
                                     {"filter", filter_, 24, 90, NULL},
                                     {"apps", apps_, 24, 90, NULL},
                                     {"keys", keys_, 24, 90, NULL},
                                     {"alt", alt_, 24, 90, NULL},
                                     {"line", line_, 24, 90, NULL},
                                     {"missing", missing_, 24, 90, NULL},
                                     {"click", click_, 24, 90, NULL},
                                     {"small", small_, 24, 90, NULL},
                                     {"progs", progs_, 24, 90, "progs"},
                                     {"progline", progline_, 24, 90, "progs"},
                                     {"ws", ws_, 24, 90, "ws"},
                                     {"zsh", zsh_, 24, 90, "zsh"},
                                     {0}};

static int prepare(const SCREENS_CASE *test_case, SCREENS_RUN *run) {
  int progs = test_case->arg && strcmp(test_case->arg, "progs") == 0;
  int is_ws = test_case->arg && strcmp(test_case->arg, "ws") == 0;
  const char *text = run->scratch;

  if (screens_sh(
          "set -e; S='%s'; rm -rf \"$S/h\"; mkdir -p \"$S/h/proj/ctui\" "
          "\"$S/h/proj/daw\" \"$S/h/Music\" \"$S/h/data/applications\" "
          "\"$S/h/sys\" \"$S/h/bin\" \"$S/h/state/ctui-wm\" \"$S/h/run\"; "
          "for t in tool toolbox other; do printf '#!/bin/sh\\n' > "
          "\"$S/h/bin/$t\"; chmod +x \"$S/h/bin/$t\"; done; "
          "printf '[Desktop Entry]\\nType=Application\\nName=Editor\\n"
          "Exec=editor %%%%F\\nTerminal=true\\n' > "
          "\"$S/h/data/applications/editor.desktop\"; "
          "printf '[Desktop Entry]\\nType=Application\\nName=Painter\\n"
          "Exec=painter\\n' > \"$S/h/data/applications/painter.desktop\"; "
          "cat > \"$S/h/config.json\" <<'EOF'\n"
          "{\"screens\": {}, \"dial\": {\"pinned\": ["
          "{\"dir\": \"~/proj/ctui\"}, {\"dir\": \"~/proj/daw\", "
          "\"label\": \"daw\"}, {\"app\": \"painter.desktop\"}, "
          "{\"run\": \"tool --x\", \"dir\": \"~/proj\"}, "
          "{\"app\": \"gone.desktop\"}%s]%s}}\n"
          "EOF\n"
          "now=$(date +%%s); printf '{\"dirs\":["
          "{\"path\":\"%%s/h/proj/ctui\",\"count\":12,\"last\":%%d},"
          "{\"path\":\"%%s/h/proj/daw\",\"count\":9,\"last\":%%d},"
          "{\"path\":\"%%s/h/Music\",\"count\":4,\"last\":%%d},"
          "{\"path\":\"%%s/h/gone\",\"count\":40,\"last\":%%d}]}' "
          "\"$S\" $((now-130)) \"$S\" $((now-4000)) \"$S\" $((now-90000)) "
          "\"$S\" $now > \"$S/h/state/ctui-wm/dirs.json\"; "
          "if [ -n '%s' ]; then printf '{\"dirs\":["
          "{\"path\":\"%%s/h/proj/daw\",\"prog\":\"tool\",\"count\":5,"
          "\"last\":%%d},"
          "{\"path\":\"%%s/h/Music\",\"prog\":\"tool\",\"count\":2,"
          "\"last\":%%d}]}' \"$S\" $((now-60)) \"$S\" $((now-7200)) "
          "> \"$S/h/state/ctui-wm/progs.json\"; fi",
          text, progs ? ", {\"run\": \"tool\"}" : "",
          is_ws
              ? ", \"workspaces\": [{\"name\": \"code\", \"layout\": \"halves\", "
                "\"panes\": [{\"run\": \"tool\", \"dir\": \"ask\"}, {\"run\": "
                "\"other\"}]}]"
              : "",
          progs ? "1" : "") != 0) {
    return -1;
  }

  screens_env(run, "TERM=xterm-256color");
  screens_env(run, "COLORTERM=truecolor");
  screens_env(run, "HOME=%s/h", text);
  /* zsh only where a case asks for it: elsewhere no Tier 2, whose
   * answer would race the screens */
  screens_env(run, "PATH=%s/h/bin%s", text,
              test_case->arg && strcmp(test_case->arg, "zsh") == 0 ? ":/usr/bin"
                                                                   : "");
  screens_env(run, "SHELL=/bin/sh");
  screens_env(run, "XDG_DATA_HOME=%s/h/data", text);
  screens_env(run, "XDG_DATA_DIRS=%s/h/sys", text);
  screens_env(run, "XDG_STATE_HOME=%s/h/state", text);
  screens_env(run, "XDG_RUNTIME_DIR=%s/h/run", text);
  screens_env(run, "XDG_CONFIG_HOME=%s/h", text);
  static const char *const unset[] = {
      "WAYLAND_DISPLAY",     "DISPLAY",
      "KITTY_WINDOW_ID",     "CTUI_TERM_LINK",
      "CTUI_WM_TERM_PANE",   "CTUI_WM_TERM_SOCKET",
      "XDG_CURRENT_DESKTOP", NULL};

  run->spawn.unset = unset;
  run->spawn.cwd = screens_fmt(run, "%s/h", text);
  run->argv[1] = screens_fmt(run, "--config=%s/h/config.json", text);
  run->argv[2] = "--dry-run";
  run->mask = text;
  run->mask_as = "RUN";

  return run->spawn.cwd && run->argv[1] ? 0 : -1;
}

const SCREENS_APP screens_dial = {"dial", cases, prepare, NULL};
