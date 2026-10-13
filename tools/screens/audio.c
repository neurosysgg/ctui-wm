/* ctui-audio's cases on a tone; PipeWire unreachable (a socket that isn't) */
#include "screens.h"

#define K(lit) CTUI_HS_KEYS(lit)

static const CTUI_HARNESS_STEP start_[] = {
    CTUI_HS_UNTIL("48 kHz"), CTUI_HS_QUIET, CTUI_HS_DUMP, CTUI_HS_END};

static const CTUI_HARNESS_STEP nav_[] = {CTUI_HS_UNTIL("48 kHz"),
                                         CTUI_HS_QUIET,
                                         K(CTUI_HK_RIGHT),
                                         K(CTUI_HK_RIGHT),
                                         K(CTUI_HK_RIGHT),
                                         CTUI_HS_QUIET,
                                         K("\x1b"
                                           "[1;2C"),
                                         K("\x1b"
                                           "[1;2C"),
                                         K("\x1b"
                                           "[1;2C"),
                                         K("\x1b"
                                           "[1;2C"),
                                         CTUI_HS_QUIET,
                                         CTUI_HS_DUMP,
                                         K("z"),
                                         CTUI_HS_QUIET,
                                         CTUI_HS_DUMP,
                                         K("f"),
                                         CTUI_HS_QUIET,
                                         CTUI_HS_DUMP,
                                         K("+"),
                                         K("+"),
                                         CTUI_HS_QUIET,
                                         CTUI_HS_DUMP,
                                         K("-"),
                                         CTUI_HS_QUIET,
                                         CTUI_HS_DUMP,
                                         K("s"),
                                         CTUI_HS_QUIET,
                                         CTUI_HS_DUMP,
                                         CTUI_HS_END};

static const CTUI_HARNESS_STEP edit_[] = {CTUI_HS_UNTIL("48 kHz"),
                                          CTUI_HS_QUIET,
                                          K("\x1b"
                                            "[1;2C"),
                                          K("\x1b"
                                            "[1;2C"),
                                          K("\x1b"
                                            "[1;2C"),
                                          K("\x1b"
                                            "[1;2C"),
                                          K("\x1b"
                                            "[1;2C"),
                                          CTUI_HS_QUIET,
                                          K("\x18"
                                            ""),
                                          CTUI_HS_QUIET,
                                          CTUI_HS_DUMP,
                                          K("\x1b"
                                            "[F"),
                                          K("\x16"
                                            ""),
                                          CTUI_HS_QUIET,
                                          CTUI_HS_DUMP,
                                          K("\x1a"
                                            ""),
                                          CTUI_HS_QUIET,
                                          CTUI_HS_DUMP,
                                          K("\x01"
                                            ""),
                                          K("0"),
                                          CTUI_HS_QUIET,
                                          CTUI_HS_DUMP,
                                          CTUI_HS_END};

static const CTUI_HARNESS_STEP gain_[] = {CTUI_HS_UNTIL("48 kHz"),
                                          CTUI_HS_QUIET,
                                          K("g"),
                                          CTUI_HS_QUIET,
                                          CTUI_HS_DUMP,
                                          K("6"),
                                          K(CTUI_HK_ENTER),
                                          CTUI_HS_QUIET,
                                          CTUI_HS_DUMP,
                                          K("n"),
                                          CTUI_HS_QUIET,
                                          CTUI_HS_DUMP,
                                          K("\x1b"
                                            "[1;2C"),
                                          K("\x1b"
                                            "[1;2C"),
                                          K("i"),
                                          CTUI_HS_QUIET,
                                          CTUI_HS_DUMP,
                                          CTUI_HS_END};

static const CTUI_HARNESS_STEP keys_[] = {
    CTUI_HS_UNTIL("48 kHz"), CTUI_HS_QUIET, K("?"),
    CTUI_HS_QUIET,           CTUI_HS_DUMP,  K(CTUI_HK_ESC),
    CTUI_HS_QUIET,           CTUI_HS_DUMP,  CTUI_HS_END};

static const CTUI_HARNESS_STEP play_[] = {
    CTUI_HS_UNTIL("48 kHz"), CTUI_HS_QUIET, K(" "),
    CTUI_HS_QUIET,           CTUI_HS_DUMP,  K("r"),
    CTUI_HS_QUIET,           CTUI_HS_DUMP,  CTUI_HS_END};

static const CTUI_HARNESS_STEP quit_[] = {CTUI_HS_UNTIL("48 kHz"),
                                          CTUI_HS_QUIET,
                                          K("\x1b"
                                            "[1;2C"),
                                          K("\x1b"
                                            "[1;2C"),
                                          K("\x1b"
                                            "[1;2C"),
                                          K("\x1b"
                                            "[3~"),
                                          CTUI_HS_QUIET,
                                          K("q"),
                                          CTUI_HS_QUIET,
                                          CTUI_HS_DUMP,
                                          K(CTUI_HK_ESC),
                                          CTUI_HS_QUIET,
                                          CTUI_HS_DUMP,
                                          CTUI_HS_END};

static const CTUI_HARNESS_STEP save_[] = {CTUI_HS_UNTIL("48 kHz"),
                                          CTUI_HS_QUIET,
                                          K("\x13"
                                            ""),
                                          CTUI_HS_QUIET,
                                          CTUI_HS_DUMP,
                                          K(CTUI_HK_ESC),
                                          CTUI_HS_QUIET,
                                          CTUI_HS_DUMP,
                                          CTUI_HS_END};

static const CTUI_HARNESS_STEP resize_[] = {
    CTUI_HS_UNTIL("48 kHz"), CTUI_HS_QUIET, CTUI_HS_RESIZE(30, 90),
    CTUI_HS_QUIET,           CTUI_HS_DUMP,  CTUI_HS_END};

static const CTUI_HARNESS_STEP mouse_[] = {CTUI_HS_UNTIL("48 kHz"),
                                           CTUI_HS_QUIET,
                                           K("\x1b"
                                             "[<0;20;8M"),
                                           K("\x1b"
                                             "[<32;40;8M"),
                                           K("\x1b"
                                             "[<0;40;8m"),
                                           CTUI_HS_QUIET,
                                           CTUI_HS_DUMP,
                                           CTUI_HS_WHEEL_UP(30, 8),
                                           CTUI_HS_QUIET,
                                           CTUI_HS_DUMP,
                                           CTUI_HS_END};

static const SCREENS_CASE cases[] = {{"start", start_, 30, 100, NULL},
                                     {"nav", nav_, 30, 100, NULL},
                                     {"edit", edit_, 30, 100, NULL},
                                     {"gain", gain_, 30, 100, NULL},
                                     {"keys", keys_, 30, 100, NULL},
                                     {"play", play_, 30, 100, NULL},
                                     {"quit", quit_, 30, 100, NULL},
                                     {"save", save_, 30, 100, NULL},
                                     {"resize", resize_, 30, 100, NULL},
                                     {"mouse", mouse_, 30, 100, NULL},
                                     {0}};

static int prepare(const SCREENS_CASE *c, SCREENS_RUN *run) {
  (void)c;
  const char *s = run->scratch;
  if (screens_sh(
          "rm -rf '%s/arun' && mkdir -p '%s/arun/run' '%s/arun/state' && "
          "chmod 700 '%s/arun/run' && cp '%s/asite/tone.wav' '%s/arun/'",
          s, s, s, s, s, s) != 0) {
    return -1;
  }
  screens_env(run, "XDG_STATE_HOME=%s/arun/state", s);
  screens_env(run, "XDG_RUNTIME_DIR=%s/arun/run", s);
  screens_env(run, "HOME=%s/arun", s);
  screens_env(run, "PIPEWIRE_REMOTE=%s/arun/run/no-such-pw", s);
  screens_env(run, "TERM=xterm-256color");
  screens_env(run, "COLORTERM=truecolor");
  static const char *const unset[] = {"WAYLAND_DISPLAY", "DISPLAY",
                                      "KITTY_WINDOW_ID", "PIPEWIRE_RUNTIME_DIR",
                                      NULL};
  run->spawn.unset = unset;
  run->spawn.cwd = screens_fmt(run, "%s/arun", s);
  run->argv[1] = "tone.wav";
  return 0;
}

const SCREENS_APP screens_audio = {"audio", cases, prepare, NULL};
