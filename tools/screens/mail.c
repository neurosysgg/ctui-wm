/* ctui-mail's cases against the fake IMAP server and mailsink (fresh per
 * case); what mailsink caught as CASE.sink */
#include "screens.h"

#define K(lit) CTUI_HS_KEYS(lit)

/* the inbox read, nothing being sent to the server or fetched (a row not
 * read yet is blank but for an ellipsis), the other folders' counts in
 * (Junk's unread one: fetched in the background, on a screen otherwise
 * at rest) */
#define READY                                                                  \
  CTUI_HS_UNTIL_MS("185 messages", 10000),                                     \
      CTUI_HS_UNTIL("Junk             1"), SETTLED
#define SETTLED                                                                \
  CTUI_HS_GONE("updating"), CTUI_HS_GONE("opening"), CTUI_HS_GONE("reading"),  \
      CTUI_HS_GONE("                          \xe2\x80\xa6"), CTUI_HS_NIDLE

static const CTUI_HARNESS_STEP start_[] = {READY, CTUI_HS_DUMP,
                                           CTUI_HS_NLIST("ui/w"), CTUI_HS_END};

static const CTUI_HARNESS_STEP open_[] = {READY,
                                          CTUI_HS_NKEY("down enter"),
                                          CTUI_HS_UNTIL("r reply"),
                                          SETTLED,
                                          CTUI_HS_NIDLE,
                                          CTUI_HS_DUMP,
                                          CTUI_HS_NKEY("n"),
                                          CTUI_HS_UNTIL("PR #12 merg"),
                                          SETTLED,
                                          CTUI_HS_NIDLE,
                                          CTUI_HS_DUMP,
                                          CTUI_HS_NKEY("v"),
                                          CTUI_HS_UNTIL("plain text"),
                                          SETTLED,
                                          CTUI_HS_NIDLE,
                                          CTUI_HS_DUMP,
                                          CTUI_HS_NKEY("esc"),
                                          CTUI_HS_UNTIL("Enter reads"),
                                          SETTLED,
                                          CTUI_HS_NIDLE,
                                          CTUI_HS_DUMP,
                                          CTUI_HS_END};

static const CTUI_HARNESS_STEP acts_[] = {
    READY,
    CTUI_HS_NKEY("u"),
    CTUI_HS_UNTIL("marked read"),
    SETTLED,
    CTUI_HS_NIDLE,
    CTUI_HS_DUMP,
    CTUI_HS_NKEY("*"),
    CTUI_HS_UNTIL("not flagged"),
    SETTLED,
    CTUI_HS_NIDLE,
    CTUI_HS_DUMP,
    CTUI_HS_NKEY("down d"),
    CTUI_HS_UNTIL("moved to Trash"),
    SETTLED,
    CTUI_HS_NIDLE,
    CTUI_HS_DUMP,
    CTUI_HS_NKEY("z"),
    CTUI_HS_UNTIL("1 message back in Inbox"),
    CTUI_HS_GONE("putting"),
    CTUI_HS_UNTIL("185 messages"),
    SETTLED,
    CTUI_HS_NIDLE,
    CTUI_HS_DUMP,
    CTUI_HS_NKEY("m"),
    SETTLED,
    CTUI_HS_NIDLE,
    CTUI_HS_DUMP,
    CTUI_HS_NKEY("esc"),
    SETTLED,
    CTUI_HS_NKEY("space space"),
    CTUI_HS_UNTIL("1 marked"),
    SETTLED,
    CTUI_HS_NIDLE,
    CTUI_HS_DUMP,
    CTUI_HS_NKEY("esc"),
    SETTLED,
    CTUI_HS_NKEY("e"),
    CTUI_HS_UNTIL("moved to Archiv"),
    SETTLED,
    CTUI_HS_NIDLE,
    CTUI_HS_DUMP,
    CTUI_HS_END};

static const CTUI_HARNESS_STEP search_[] = {
    READY,
    CTUI_HS_NKEY("/"),
    CTUI_HS_NKEY("i s : u n r e a d enter"),
    CTUI_HS_UNTIL("4 found"),
    CTUI_HS_GONE("searching"),
    SETTLED,
    CTUI_HS_NIDLE,
    CTUI_HS_DUMP,
    CTUI_HS_NKEY("esc"),
    CTUI_HS_UNTIL("185 messages"),
    SETTLED,
    CTUI_HS_NIDLE,
    CTUI_HS_DUMP,
    CTUI_HS_END};

static const CTUI_HARNESS_STEP compose_[] = {
    READY,
    CTUI_HS_NKEY("c"),
    CTUI_HS_UNTIL("New mail"),
    CTUI_HS_NIDLE,
    CTUI_HS_NIDLE,
    CTUI_HS_DUMP,
    CTUI_HS_NKEY("b o b @ x . t e s t enter enter enter H i enter T e x t"),
    CTUI_HS_NIDLE,
    CTUI_HS_DUMP,
    CTUI_HS_NKEY("ctrl+enter"),
    CTUI_HS_UNTIL("sent to 1 recipient"),
    SETTLED,
    CTUI_HS_NIDLE,
    CTUI_HS_DUMP,
    CTUI_HS_END};

static const CTUI_HARNESS_STEP reply_[] = {
    READY,
    CTUI_HS_NKEY("enter"),
    CTUI_HS_UNTIL("r reply"),
    SETTLED,
    CTUI_HS_NKEY("r"),
    CTUI_HS_UNTIL("Mail \xe2\x80\xba Reply"),
    CTUI_HS_NIDLE,
    CTUI_HS_NIDLE,
    CTUI_HS_DUMP,
    CTUI_HS_NKEY("esc"),
    CTUI_HS_NIDLE,
    CTUI_HS_DUMP,
    CTUI_HS_NKEY("esc"),
    CTUI_HS_NIDLE,
    CTUI_HS_DUMP,
    CTUI_HS_END};

static const CTUI_HARNESS_STEP side_[] = {READY,
                                          CTUI_HS_NKEY("tab"),
                                          CTUI_HS_NKEY("down down enter"),
                                          CTUI_HS_UNTIL("1 message"),
                                          SETTLED,
                                          CTUI_HS_NIDLE,
                                          CTUI_HS_DUMP,
                                          CTUI_HS_NKEY("down enter"),
                                          CTUI_HS_UNTIL("Subject  Termin"),
                                          SETTLED,
                                          CTUI_HS_NIDLE,
                                          CTUI_HS_DUMP,
                                          CTUI_HS_END};

static const CTUI_HARNESS_STEP resize_[] = {READY,
                                            CTUI_HS_RESIZE(24, 70),
                                            CTUI_HS_QUIET,
                                            CTUI_HS_DUMP,
                                            CTUI_HS_NKEY("enter"),
                                            CTUI_HS_UNTIL("r reply"),
                                            SETTLED,
                                            CTUI_HS_RESIZE(40, 140),
                                            CTUI_HS_QUIET,
                                            CTUI_HS_NIDLE,
                                            CTUI_HS_DUMP,
                                            CTUI_HS_END};

static const SCREENS_CASE cases[] = {{"start", start_, 30, 110, NULL},
                                     {"open", open_, 30, 110, NULL},
                                     {"acts", acts_, 30, 110, NULL},
                                     {"search", search_, 30, 110, NULL},
                                     {"compose", compose_, 30, 110, NULL},
                                     {"reply", reply_, 30, 110, NULL},
                                     {"side", side_, 30, 110, NULL},
                                     {"resize", resize_, 30, 110, NULL},
                                     {0}};

static int prepare(const SCREENS_CASE *test_case, SCREENS_RUN *run) {
  (void)test_case;
  const char *text = run->scratch;

  if (screens_sh("rm -rf '%s/mrun' && mkdir -p '%s/mrun/run' '%s/mrun/state' "
                 "'%s/mrun/home' '%s/mrun/sink' && chmod 700 '%s/mrun/run' && "
                 "cp -a '%s/mset/profile' '%s/mrun/profile'",
                 text, text, text, text, text, text, text, text) != 0) {
    return -1;
  }

  if (screens_bg(run,
                 "python3 '%s/tools/mail_fake.py' serve --port 19931 "
                 "> '%s/mrun/imap.log' 2>&1",
                 run->root, text) != 0 ||
      screens_bg(run,
                 "'%s/tools/mailsink' --dir '%s/mrun/sink' --smtp 25261 "
                 "--http 0 --user me@example.test --pass secret "
                 "> '%s/mrun/sink.log' 2>&1",
                 run->root, text, text) != 0 ||
      screens_port(19931, 5000) != 0 || screens_port(25261, 5000) != 0) {
    return -1;
  }

  screens_env(run, "CTUI_WM_PLUGIN_PATH=%s/plugins", run->bindir);
  screens_env(run, "XDG_STATE_HOME=%s/mrun/state", text);
  screens_env(run, "XDG_RUNTIME_DIR=%s/mrun/run", text);
  screens_env(run, "HOME=%s/mrun/home", text);
  screens_env(run, "XDG_CACHE_HOME=%s/mrun/home/.cache", text);
  screens_env(run, "TERM=xterm-256color");
  screens_env(run, "COLORTERM=truecolor");
  screens_env(run, "TZ=UTC");
  static const char *const unset[] = {"WAYLAND_DISPLAY", "DISPLAY",
                                      "KITTY_WINDOW_ID",
                                      "DBUS_SESSION_BUS_ADDRESS", NULL};

  run->spawn.unset = unset;
  run->spawn.cwd = screens_fmt(run, "%s/mrun", text);
  run->argv[1] = screens_fmt(run, "--profile=%s/mrun/profile", text);
  run->mask = screens_fmt(run, "%s/mrun", text);
  run->mask_as = "RUN";

  return 0;
}

static void finish(const SCREENS_CASE *test_case, SCREENS_RUN *run) {
  screens_sh("ls '%s/mrun/sink' | sed 's/[0-9]\\{6,\\}/N/g' > '%s/%s.sink'",
             run->scratch, run->out, test_case->name);
}

const SCREENS_APP screens_mail = {"mail", cases, prepare, finish};
