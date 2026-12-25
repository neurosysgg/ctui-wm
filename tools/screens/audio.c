/* ctui-audio's cases on a tone; PipeWire unreachable (a socket that isn't) */
#include "screens.h"

#define K(lit) CTUI_HS_KEYS(lit)

static const CTUI_HARNESS_STEP start_[] = {CTUI_HS_UNTIL("48 kHz"),
                                           CTUI_HS_NIDLE, CTUI_HS_DUMP,
                                           CTUI_HS_NLIST("ui/w"), CTUI_HS_END};

static const CTUI_HARNESS_STEP nav_[] = {
    CTUI_HS_UNTIL("48 kHz"),
    CTUI_HS_NIDLE,
    CTUI_HS_NKEY("right right right"),
    CTUI_HS_NKEY("shift+right shift+right shift+right shift+right"),
    CTUI_HS_NIDLE,
    CTUI_HS_DUMP,
    CTUI_HS_NKEY("z"),
    CTUI_HS_NIDLE,
    CTUI_HS_DUMP,
    CTUI_HS_NKEY("f"),
    CTUI_HS_NIDLE,
    CTUI_HS_DUMP,
    CTUI_HS_NKEY("+ +"),
    CTUI_HS_NIDLE,
    CTUI_HS_DUMP,
    CTUI_HS_NKEY("-"),
    CTUI_HS_NIDLE,
    CTUI_HS_DUMP,
    CTUI_HS_NKEY("s"),
    CTUI_HS_NIDLE,
    CTUI_HS_DUMP,
    CTUI_HS_END};

static const CTUI_HARNESS_STEP edit_[] = {
    CTUI_HS_UNTIL("48 kHz"),
    CTUI_HS_NIDLE,
    CTUI_HS_NKEY("shift+right shift+right shift+right shift+right shift+right"),
    CTUI_HS_NKEY("ctrl+x"),
    CTUI_HS_NIDLE,
    CTUI_HS_DUMP,
    CTUI_HS_NKEY("end ctrl+v"),
    CTUI_HS_NIDLE,
    CTUI_HS_DUMP,
    CTUI_HS_NKEY("ctrl+z"),
    CTUI_HS_NIDLE,
    CTUI_HS_DUMP,
    CTUI_HS_NKEY("ctrl+a 0"),
    CTUI_HS_NIDLE,
    CTUI_HS_DUMP,
    CTUI_HS_END};

static const CTUI_HARNESS_STEP gain_[] = {
    CTUI_HS_UNTIL("48 kHz"),
    CTUI_HS_NIDLE,
    CTUI_HS_NKEY("g"),
    CTUI_HS_NIDLE,
    CTUI_HS_DUMP,
    CTUI_HS_NKEY("6 enter"),
    CTUI_HS_NIDLE,
    CTUI_HS_DUMP,
    CTUI_HS_NKEY("n"),
    CTUI_HS_NIDLE,
    CTUI_HS_DUMP,
    CTUI_HS_NKEY("shift+right shift+right i"),
    CTUI_HS_NIDLE,
    CTUI_HS_DUMP,
    CTUI_HS_NLIST("ui/w"),
    CTUI_HS_END};

static const CTUI_HARNESS_STEP keys_[] = {
    CTUI_HS_UNTIL("48 kHz"), CTUI_HS_NIDLE, CTUI_HS_NKEY("?"),
    CTUI_HS_NIDLE,           CTUI_HS_DUMP,  CTUI_HS_NKEY("esc"),
    CTUI_HS_NIDLE,           CTUI_HS_DUMP,  CTUI_HS_END};

static const CTUI_HARNESS_STEP play_[] = {
    CTUI_HS_UNTIL("48 kHz"), CTUI_HS_NIDLE, CTUI_HS_NKEY("space"),
    CTUI_HS_NIDLE,           CTUI_HS_DUMP,  CTUI_HS_NKEY("r"),
    CTUI_HS_NIDLE,           CTUI_HS_DUMP,  CTUI_HS_END};

static const CTUI_HARNESS_STEP quit_[] = {
    CTUI_HS_UNTIL("48 kHz"),
    CTUI_HS_NIDLE,
    CTUI_HS_NKEY("shift+right shift+right shift+right delete"),
    CTUI_HS_NKEY("q"),
    CTUI_HS_NIDLE,
    CTUI_HS_DUMP,
    CTUI_HS_NKEY("esc"),
    CTUI_HS_NIDLE,
    CTUI_HS_DUMP,
    CTUI_HS_END};

/* the file chooser runs in this terminal, ctui-audio waiting for it:
 * its loop doesn't answer meanwhile, so keys go through the pty */
static const CTUI_HARNESS_STEP save_[] = {CTUI_HS_UNTIL("48 kHz"),
                                          CTUI_HS_NIDLE,
                                          K("\x13"
                                            ""),
                                          CTUI_HS_QUIET,
                                          CTUI_HS_DUMP,
                                          K(CTUI_HK_ESC),
                                          CTUI_HS_QUIET,
                                          CTUI_HS_DUMP,
                                          CTUI_HS_END};

static const CTUI_HARNESS_STEP resize_[] = {
    CTUI_HS_UNTIL("48 kHz"), CTUI_HS_NIDLE, CTUI_HS_RESIZE(30, 90),
    CTUI_HS_QUIET,           CTUI_HS_DUMP,  CTUI_HS_END};

static const CTUI_HARNESS_STEP mouse_[] = {CTUI_HS_UNTIL("48 kHz"),
                                           CTUI_HS_NIDLE,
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

static int prepare(const SCREENS_CASE *test_case, SCREENS_RUN *run) {
  (void)test_case;
  const char *text = run->scratch;

  if (screens_sh(
          "rm -rf '%s/arun' && mkdir -p '%s/arun/run' '%s/arun/state' && "
          "chmod 700 '%s/arun/run' && cp '%s/asite/tone.wav' '%s/arun/'",
          text, text, text, text, text, text) != 0) {
    return -1;
  }

  screens_env(run, "XDG_STATE_HOME=%s/arun/state", text);
  screens_env(run, "XDG_RUNTIME_DIR=%s/arun/run", text);
  screens_env(run, "HOME=%s/arun", text);
  screens_env(run, "PIPEWIRE_REMOTE=%s/arun/run/no-such-pw", text);
  screens_env(run, "TERM=xterm-256color");
  screens_env(run, "COLORTERM=truecolor");
  static const char *const unset[] = {"WAYLAND_DISPLAY", "DISPLAY",
                                      "KITTY_WINDOW_ID", "PIPEWIRE_RUNTIME_DIR",
                                      NULL};

  run->spawn.unset = unset;
  run->spawn.cwd = screens_fmt(run, "%s/arun", text);
  run->argv[1] = "tone.wav";

  return 0;
}

const SCREENS_APP screens_audio = {"audio", cases, prepare, NULL};
