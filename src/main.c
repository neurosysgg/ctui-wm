/* realpath() is XSI, close_range() Linux: not C11 */
#define _GNU_SOURCE

#include "base/config.h"
#include "base/fileread.h"
#include "base/hub.h"
#include "base/libc.h"
#include "base/plugin.h"
#include "compositor/outman.h"
#include "docs.h"
#include "launcher/run.h"
#include "mux.h"
#include "services/wgconf.h"
#include "shot.h"
#include "super/super.h"
#include "xdg/icontheme.h"
#include "xdg/mime.h"
#include "zone/zone.h"

#include "ctui.h"

#include <limits.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

static void usage(FILE *file) {
  fprintf(
      file,
      "usage: ctui-wm [-c CONFIG] [-v]               run the supervisor\n"
      "       ctui-wm check [-c CONFIG]              validate + print "
      "zones\n"
      "       ctui-wm zone [-c CONFIG] [-v] SCREEN/ZONE\n"
      "                                              run one zone here\n"
      "       ctui-wm popup [-c CONFIG] [-v]         notification popups "
      "(the\n"
      "                                              supervisor starts "
      "it)\n"
      "       ctui-wm osd [-c CONFIG] [-v]           the on-screen display "
      "(ditto)\n"
      "       ctui-wm menu [-c CONFIG] [-v]          a tray item's menu "
      "(ditto)\n"
      "       ctui-wm clip-popup [-c CONFIG] [-v]    the clipboard popup "
      "(ditto)\n"
      "       ctui-wm widget-popup [-c CONFIG] [-v] SCREEN/ZONE/N|NAME=ARG\n"
      "                                              a clicked widget "
      "in full (ditto)\n"
      "       ctui-wm clipboard                      show/hide the "
      "clipboard popup\n"
      "                                              (Meta+V once "
      "plasmashell is gone)\n"
      "       ctui-wm launcher-popup [-c CONFIG] [-v]\n"
      "                                              the launcher popup "
      "(ditto)\n"
      "       ctui-wm prompt-popup [-c CONFIG] [-v]  an agent's question "
      "(ditto)\n"
      "       ctui-wm switcher-popup [-c CONFIG] [-v]\n"
      "                                              the Alt+Tab window "
      "switcher (ditto)\n"
      "       ctui-wm screenshot                     select an area and "
      "capture it:\n"
      "                                              the shot popup "
      "over it\n"
      "       ctui-wm shot-capture [-c CONFIG]       its capture (the "
      "supervisor runs it)\n"
      "       ctui-wm shot-popup [-c CONFIG] [-v] FILE\n"
      "                                              its popup (ditto)\n"
      "       ctui-wm launcher                       show/hide the "
      "launcher\n"
      "                                              (Meta once "
      "plasmashell is gone)\n"
      "       ctui-wm restore                        stop every zone "
      "and start them\n"
      "                                              again from the "
      "config (tabs lost)\n"
      "       ctui-wm start                          the start menu, "
      "centered\n"
      "       ctui-wm session [lock|suspend|logout|reboot|poweroff]\n"
      "                                              the session menu, "
      "or one of its\n"
      "                                              items right away\n"
      "       ctui-wm window ACTION                  a window action on "
      "the focused\n"
      "                                              window (river): "
      "fullscreen, zone main, ...\n"
      "       ctui-wm vpn import FILE [NAME] | up|down|delete NAME\n"
      "                                              a WireGuard tunnel "
      "(a wg-quick\n"
      "                                              .conf; NAME: the "
      "file's name)\n"
      "       ctui-wm layout [edit|close|save|revert]\n"
      "                                              the zone layout "
      "editor: toggle it,\n"
      "                                              or save/drop what "
      "it changed\n"
      "       ctui-wm layout-editor [-c CONFIG] [-v] SCREEN\n"
      "                                              its overlay on "
      "SCREEN (the\n"
      "                                              supervisor starts "
      "it)\n"
      "       ctui-wm lock [-c CONFIG] [-v] [--preview] [--ready-fd=N]\n"
      "                                              lock the screen "
      "(--preview: in a\n"
      "                                              window, nothing "
      "locked)\n"
      "       ctui-wm wm [-c CONFIG] [-v]            river's window "
      "manager (the\n"
      "                                              supervisor starts "
      "it under river)\n"
      "       ctui-wm ctl [--to=unix:SOCKET] [-v] new-tab | layout NAME |\n"
      "                                       arrange NAME | group | ungroup |\n"
      "                                       fold | unsplit |\n"
      "                                       move-group left|right |\n"
      "                                       rename-group [NAME] |\n"
      "                                       rename [NAME] | tab N |\n"
      "                                       pane N | arrange-menu\n"
      "                                              drive a terminal "
      "zone\n"
      "       ctui-wm ctl [--to=term:SOCKET] ... | ls | focus DIR |\n"
      "                                       move-pane DIR | move-tab "
      "left|right |\n"
      "                                       close-pane\n"
      "                                              drive a ctui-term "
      "(found in\n"
      "                                              $CTUI_WM_TERM_SOCKET "
      "inside one)\n"
      "       ctui-wm run [--name=NAME] [--app=ID] -- COMMAND...\n"
      "                                              run COMMAND, "
      "notify if it fails\n"
      "                                              quickly (the "
      "launcher uses it)\n"
      "       ctui-wm icon [--theme=NAME] [--size=PX] NAME...\n"
      "                                              print an icon "
      "name's file\n"
      "       ctui-wm open [--print] FILE|DIRECTORY|URL\n"
      "                                              open it in its "
      "default app\n"
      "       ctui-wm outputs                        the monitors, their "
      "modes, and the\n"
      "                                              \"outputs\" lines "
      "that keep them\n"
      "       ctui-wm docs [--viewer=CMD] [--path] [PAGE]\n"
      "                                              read the manual "
      "(PAGE: index,\n"
      "                                              config, widgets, "
      "...)\n"
      "\n"
      "CONFIG defaults to $CTUI_WM_CONFIG, else "
      "$XDG_CONFIG_HOME/ctui-wm/config.json.\n"
      "The supervisor reloads its config on SIGHUP.\n");
}

/* `ctui-wm outputs`: the monitors as wlr-output-management shows them,
 * each with its modes, and the "outputs" line that would keep it so */
static int run_outputs(int argc, char **argv) {
  (void)argv;
  if (argc > 0) {
    fprintf(stderr, "usage: ctui-wm outputs\n");
    return 2;
  }

  char err[256];
  CTUI_WM_OUTMAN *outman = ctui_wm_outman_open(err, sizeof err);

  if (!outman) {
    fprintf(stderr, "ctui-wm: %s\n", err);
    return 1;
  }

  const CTUI_WM_OUTHEAD *heads;
  int count = ctui_wm_outman_heads(outman, &heads);

  for (int i = 0; i < count; i++) {
    const CTUI_WM_OUTHEAD *h = &heads[i];
    printf("%s  %s\n", h->name, h->description);
    CTUI_WM_OUTPUT_CFG st;
    ctui_wm_outman_state(h, &st);

    char mode[64] = "";
    if (h->enabled) {
      ctui_wm_outman_mode_text(st.width, st.height, st.refresh, mode,
                               sizeof mode);
      printf("  \"%s\": { \"mode\": \"%s\", \"x\": %d, \"y\": %d, "
             "\"scale\": %g%s%s%s%s },\n",
             h->name, mode, h->x, h->y, h->scale,
             h->transform ? ", \"transform\": \"" : "",
             h->transform ? ctui_wm_transform_name(h->transform) : "",
             h->transform ? "\"" : "",
             h->adaptive_sync == 1 ? ", \"adaptive_sync\": true" : "");
    }

    else {
      printf("  \"%s\": { \"enabled\": false },\n", h->name);
    }

    for (int k = 0; k < h->mode_count; k++) {
      const CTUI_WM_OUTMODE *out_mode = &h->modes[k];
      ctui_wm_outman_mode_text(out_mode->width, out_mode->height,
                               out_mode->refresh, mode, sizeof mode);
      printf("    %-22s%s%s\n", mode, out_mode->preferred ? " preferred" : "",
             k == h->current ? " current" : "");
    }
  }

  ctui_wm_outman_close(outman);
  return 0;
}

/* ctui-term's control socket in a pane's environment (apps/term/termctl.h's
 * CTUI_WM_TERM_SOCKET_ENV: the apps' headers stay out of here) */
#define CTL_TERM_SOCKET_ENV "CTUI_WM_TERM_SOCKET"

/* the words sent to a ctui-term's socket as a line, its reply printed
 * (`ls`'s on stdout, a failure's on stderr): 0 ok, 1 failed, 2 unknown */
static int ctl_term(const char *path, int argc, char **argv) {
  struct sockaddr_un addr = {.sun_family = AF_UNIX};
  if (strlen(path) >= sizeof addr.sun_path) {
    fprintf(stderr, "ctui-wm ctl: socket path too long\n");
    return 2;
  }

  memcpy(addr.sun_path, path, strlen(path) + 1);
  int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);

  if (fd < 0 || connect(fd, (struct sockaddr *)&addr, sizeof addr) != 0) {
    fprintf(stderr, "ctui-wm ctl: no ctui-term at %s\n", path);
    if (fd >= 0) {
      close(fd);
    }

    return 1;
  }

  CTUI_BUF line = {0};
  for (int i = 0; i < argc; i++) {
    ctui_buf_printf(&line, "%s%s", i ? " " : "", argv[i]);
  }

  ctui_buf_add(&line, "\n", 1);
  CTUI_BUF reply = {0};

  if (write(fd, line.s, line.len) == (ssize_t)line.len) {
    char buf[4096];
    ssize_t got;

    while ((got = read(fd, buf, sizeof buf)) > 0) {
      ctui_buf_add(&reply, buf, (size_t)got);
    }
  }

  close(fd);
  free(line.s);
  const char *rest = reply.s ? reply.s : "";
  int rc = strncmp(rest, "ok", 2) == 0        ? 0
           : strncmp(rest, "unknown", 7) == 0 ? 2
           : *rest == '['                     ? 0
                                              : 1;

  if (*rest == '[') {
    fputs(rest, stdout);
  }

  else if (rc) {
    fprintf(stderr, "ctui-wm ctl: %s", *rest ? rest : "no answer\n");
  }

  free(reply.s);
  return rc;
}

/* `ctui-wm ctl ...`: one multiplexer action against a terminal zone's
 * kitty, for keybindings (the supervisor maps them to this) -- or against
 * a ctui-term, over its own socket */
static int run_ctl(int argc, char **argv) {
  CTUI_WM_KITTY kitty;
  int have_to = 0;
  int verbosity = E_WRN | E_ERR;
  const char *term = NULL;
  int i = 0;

  for (; i < argc && argv[i][0] == '-'; i++) {
    if (strncmp(argv[i], "--to=term:", 10) == 0 && argv[i][10]) {
      term = argv[i] + 10;
    }

    else if (strncmp(argv[i], "--to=unix:", 10) == 0 &&
             strlen(argv[i] + 10) < sizeof kitty.path) {
      memset(&kitty, 0, sizeof kitty);
      snprintf(kitty.path, sizeof kitty.path, "%s", argv[i] + 10);
      have_to = 1;
    }

    else if (strcmp(argv[i], "-v") == 0) {
      verbosity = E_ALL;
    }

    else {
      usage(stderr);
      return 2;
    }
  }

  /* inside a ctui-term (and not told a kitty): its socket */
  const char *env = getenv(CTL_TERM_SOCKET_ENV);
  if (!term && !have_to && env && *env) {
    term = env;
  }

  if (term) {
    if (i >= argc) {
      usage(stderr);
      return 2;
    }

    return ctl_term(term, argc - i, argv + i);
  }

  if (!have_to && ctui_wm_kitty_from_env(&kitty) != 0) {
    fprintf(stderr, "ctui-wm ctl: no --to and no $KITTY_LISTEN_ON\n");
    return 2;
  }

  if (i >= argc) {
    usage(stderr);
    return 2;
  }

  const char *action = argv[i];
  const char *param = i + 1 < argc ? argv[i + 1] : NULL;

  ctui_log_init(verbosity);
  CTUI_WM_MUX mux;
  int rc = 1;

  if (ctui_wm_mux_load(&mux, &kitty) != 0) {
    fprintf(stderr, "ctui-wm ctl: can't read kitty's state from %s\n",
            kitty.path);
  }

  else if (strcmp(action, "new-tab") == 0) {
    rc = ctui_wm_mux_new_tab(&kitty, &mux, NULL, NULL) == 0 ? 0 : 1;
  }

  else if (strcmp(action, "layout") == 0 && param) {
    rc = ctui_wm_mux_layout(&kitty, &mux, param) == 0 ? 0 : 1;
  }

  else if (strcmp(action, "arrange") == 0 && param) {
    rc = ctui_wm_mux_arrange(&kitty, &mux, param) == 0 ? 0 : 1;
  }

  else if (strcmp(action, "group") == 0 && !param) {
    rc = ctui_wm_mux_group_left(&kitty, &mux) == 0 ? 0 : 1;
  }

  else if (strcmp(action, "ungroup") == 0 && !param) {
    rc = ctui_wm_mux_ungroup(&kitty, &mux) == 0 ? 0 : 1;
  }

  else if (strcmp(action, "fold") == 0 && !param) {
    rc = ctui_wm_mux_fold(&kitty, &mux, ctui_wm_mux_innermost_group(&mux),
                          -1) == 0
             ? 0
             : 1;
  }

  else if (strcmp(action, "move-group") == 0 && param &&
           (strcmp(param, "left") == 0 || strcmp(param, "right") == 0)) {
    rc = ctui_wm_mux_move_group(&kitty, &mux, ctui_wm_mux_innermost_group(&mux),
                                param[0] == 'l' ? -1 : 1) == 0
             ? 0
             : 1;
  }

  else if (strcmp(action, "unsplit") == 0 && !param) {
    const CTUI_WM_MUX_TAB *tab = ctui_wm_mux_active_tab(&mux);
    rc = tab && ctui_wm_mux_unsplit(&kitty, &mux, tab->id) == 0 ? 0 : 1;
  }

  else if (strcmp(action, "rename-group") == 0 && param) {
    rc = ctui_wm_mux_rename(&kitty, &mux, ctui_wm_mux_innermost_group(&mux),
                            param) == 0
             ? 0
             : 1;
  }

  else if (strcmp(action, "tab") == 0 && param && atoi(param) > 0) {
    /* one past the last tab is no error: the key just does nothing */
    int number = atoi(param);
    rc = number > mux.tab_count ||
                 ctui_wm_mux_focus_tab(&kitty, &mux, mux.tabs[number - 1].id) ==
                     0
             ? 0
             : 1;
  }

  else if (strcmp(action, "pane") == 0 && param && atoi(param) > 0) {
    int id = ctui_wm_mux_pane(ctui_wm_mux_active_tab(&mux), atoi(param));
    rc = !id || ctui_wm_kitty_match(&kitty, "focus-window", "id", id, 0) == 0
             ? 0
             : 1;
  }

  else if (strcmp(action, "rename") == 0 && param) {
    rc =
        ctui_wm_mux_rename_tab(&kitty, ctui_wm_mux_active_tab(&mux), param) == 0
            ? 0
            : 1;
  }

  else if ((strcmp(action, "arrange-menu") == 0 ||
            strcmp(action, "rename") == 0 ||
            strcmp(action, "rename-group") == 0) &&
           !param) {
    /* the supervisor draws menus and prompts; it knows the zone by its
     * socket */
    CTUI_BUF buf = {0};
    ctui_buf_printf(&buf, "{\"cmd\":\"tab\",\"action\":");
    ctui_json_quote(&buf, action);
    ctui_buf_printf(&buf, ",\"socket\":");
    ctui_json_quote(&buf, kitty.path);
    ctui_buf_printf(&buf, "}");
    rc = ctui_wm_hub_tell(ctui_wm_hub_socket(), buf.s) == 0 ? 0 : 1;

    if (rc) {
      fprintf(stderr, "ctui-wm ctl: no supervisor to ask with\n");
    }

    free(buf.s);
  }

  else {
    fprintf(stderr, "ctui-wm ctl: unknown action \"%s\"\n", action);
    rc = 2;
  }

  ctui_wm_mux_free(&mux);
  ctui_log_shutdown();
  return rc;
}

/* `ctui-wm icon [--theme=NAME] [--size=PX] NAME...`: where each icon name
 * resolves to (icontheme.h), the way the tray and window list look them up */
static int run_icon(int argc, char **argv) {
  const char *theme = NULL;
  int size = 64;
  int i = 0;
  int rc = 0;

  for (; i < argc && strncmp(argv[i], "--", 2) == 0; i++) {
    if (strncmp(argv[i], "--theme=", 8) == 0) {
      theme = argv[i] + 8;
    }

    else if (strncmp(argv[i], "--size=", 7) == 0 && atoi(argv[i] + 7) > 0) {
      size = atoi(argv[i] + 7);
    }

    else {
      usage(stderr);
      return 2;
    }
  }

  if (i >= argc) {
    usage(stderr);
    return 2;
  }

  for (; i < argc; i++) {
    char path[4096];
    if (ctui_wm_icontheme_find(theme, argv[i], size, path, sizeof path) == 0) {
      printf("%s\n", path);
    }

    else {
      fprintf(stderr, "ctui-wm icon: no icon \"%s\"\n", argv[i]);
      rc = 1;
    }
  }

  return rc;
}

/* one message to the running supervisor; 1 when there is none */
static int tell(const char *cmd) {
  if (ctui_wm_hub_tell(ctui_wm_hub_socket(), cmd) != 0) {
    fprintf(stderr, "ctui-wm: no supervisor running (%s)\n",
            ctui_wm_hub_socket());
    return 1;
  }

  return 0;
}

/* `ctui-wm clipboard|launcher|screenshot|restore|start`: the supervisor's
 * keys from outside (start takes no argument, the others ignore theirs) */
static int run_tell(const char *word, int argc) {
  if (strcmp(word, "start") == 0) {
    if (argc > 0) {
      usage(stderr);
      return 2;
    }

    return tell("{\"cmd\":\"start\"}");
  }

  return tell(word[0] == 'c'   ? "{\"cmd\":\"clipboard\",\"action\":\"popup\"}"
              : word[0] == 's' ? "{\"cmd\":\"screenshot\",\"action\":\"take\"}"
              : word[0] == 'r' ? "{\"cmd\":\"restore\"}"
                               : "{\"cmd\":\"launcher\",\"action\":\"popup\"}");
}

/* `ctui-wm session|layout [ACTION]`: one of actions (the first when none
 * is given) as {"cmd":CMD,"action":ACTION} */
static int run_action(const char *cmd, const char *const *actions, int nactions,
                      int argc, char **argv) {
  const char *action = argc > 0 ? argv[0] : actions[0];
  int slot = 0;

  while (slot < nactions && strcmp(action, actions[slot]) != 0) {
    slot++;
  }

  if (slot == nactions || argc > 1) {
    usage(stderr);
    return 2;
  }

  char msg[96];
  snprintf(msg, sizeof msg, "{\"cmd\":\"%s\",\"action\":\"%s\"}", cmd, action);
  return tell(msg);
}

static int run_session(int argc, char **argv) {
  static const char *const actions[] = {"menu",   "lock",   "suspend",
                                        "logout", "reboot", "poweroff"};
  return run_action("session", actions, sizeof actions / sizeof *actions, argc,
                    argv);
}

static int run_layout(int argc, char **argv) {
  static const char *const actions[] = {"toggle", "edit", "close", "save",
                                        "revert"};
  return run_action("layout", actions, sizeof actions / sizeof *actions, argc,
                    argv);
}

/* `ctui-wm window ACTION [ARG]`: the rest is one action with its argument,
 * "zone main" */
static int run_window(int argc, char **argv) {
  CTUI_BUF what = {0};
  for (int k = 0; k < argc; k++) {
    ctui_buf_printf(&what, "%s%s", k > 0 ? " " : "", argv[k]);
  }

  if (!what.s) {
    usage(stderr);
    return 2;
  }

  CTUI_BUF cmd = {0};
  ctui_buf_printf(&cmd, "{\"cmd\":\"window\",\"action\":\"do\",\"do\":");
  ctui_json_quote(&cmd, what.s);
  ctui_buf_add(&cmd, "}", 1);
  int rc = tell(cmd.s);

  free(what.s);
  free(cmd.s);
  return rc;
}

/* `ctui-wm vpn import FILE [NAME]`, `ctui-wm vpn up|down|delete NAME`:
 * the vpn widget's WireGuard tunnels (NetworkManager's). The .conf is
 * read and checked here, so a mistake is said where it was typed; the
 * supervisor gets its text. */
static int run_vpn(int argc, char **argv) {
  static const char *const actions[] = {"up", "down", "delete"};
  if (argc < 2 || argc > 3) {
    usage(stderr);
    return 2;
  }

  CTUI_BUF cmd = {0};
  int rc = 2;

  if (strcmp(argv[0], "import") == 0) {
    size_t len = 0;
    char *text = ctui_wm_file_read(argv[1], &len);
    CTUI_WM_WG_CONF conf = {0};
    char err[200];

    if (!text || len > 32 * 1024) {
      /* the hub's line is 64 KiB, escapes included */
      fprintf(stderr, "ctui-wm vpn: can't read %s%s\n", argv[1],
              text ? " (over 32 KiB)" : "");
      free(text);
      return 1;
    }

    if (ctui_wm_wgconf_parse(text, len, &conf, err, sizeof err) < 0) {
      fprintf(stderr, "ctui-wm vpn: %s: %s\n", argv[1], err);
      ctui_wm_wgconf_free(&conf);
      free(text);

      return 1;
    }

    if (conf.skipped[0]) {
      fprintf(stderr, "ctui-wm vpn: not run (wg-quick only): %s\n",
              conf.skipped);
    }

    ctui_wm_wgconf_free(&conf);
    char name[256];
    const char *base = strrchr(argv[1], '/');
    snprintf(name, sizeof name, "%s",
             argc > 2 ? argv[2]
             : base   ? base + 1
                      : argv[1]);
    size_t text_len = strlen(name);

    if (argc == 2 && text_len > 5 &&
        strcmp(name + text_len - 5, ".conf") == 0) {
      name[text_len - 5] = '\0';
    }

    ctui_buf_printf(&cmd,
                    "{\"cmd\":\"vpn\",\"action\":\"wg-import\",\"name\":");
    ctui_json_quote(&cmd, name);
    ctui_buf_add(&cmd, ",\"conf\":", 8);
    ctui_json_quote(&cmd, text);
    ctui_buf_add(&cmd, "}", 1);
    explicit_bzero(text, len);
    free(text);
    rc = 0;
  }

  else if (argc == 2) {
    for (size_t k = 0; k < sizeof actions / sizeof *actions; k++) {
      if (strcmp(argv[0], actions[k]) == 0) {
        ctui_buf_printf(&cmd, "{\"cmd\":\"vpn\",\"action\":\"wg-%s\",\"name\":",
                        actions[k]);
        ctui_json_quote(&cmd, argv[1]);
        ctui_buf_add(&cmd, "}", 1);
        rc = 0;
      }
    }
  }

  if (rc != 0) {
    usage(stderr);
  }

  else {
    rc = tell(cmd.s);
  }

  if (cmd.s) {
    explicit_bzero(cmd.s, strlen(cmd.s));
  }

  free(cmd.s);
  return rc;
}

static int run_help(int argc, char **argv) {
  (void)argc;
  (void)argv;
  usage(stdout);

  return 0;
}

/* the words that are a whole command of their own, given what follows */
static const struct {
  const char *word;
  int (*run)(int argc, char **argv);
} COMMANDS[] = {
    {"help", run_help},
    {"ctl", run_ctl},
    {"run", ctui_wm_run_main},
    {"icon", run_icon},
    {"open", ctui_wm_mime_main},
    {"docs", ctui_wm_docs_main},
    {"outputs", run_outputs},
    {"session", run_session},
    {"window", run_window},
    {"layout", run_layout},
    {"vpn", run_vpn},
};

/* the supervisor's messages from outside, see run_tell */
static const char *const TELLS[] = {"clipboard", "launcher", "screenshot",
                                    "restore", "start"};

/* the words that pick a mode of the process itself, options following
 * (no word: the supervisor) */
static const char *const MODES[] = {"zone",           "layout-editor",
                                    "popup",          "osd",
                                    "menu",           "clip-popup",
                                    "launcher-popup", "prompt-popup",
                                    "switcher-popup", "shot-capture",
                                    "shot-popup",     "widget-popup",
                                    "lock",           "wm",
                                    "check"};

/* a mode and its options, as the command line gave them */
typedef struct {
  const char *mode;
  const char *config;
  const char *target;
  int verbosity;
  int handoff_fd;
  int preview, ready_fd;
} OPTS;

/* argv[i..] as options for opts->mode; -1 to go on, else the exit status */
static int parse_opts(OPTS *opts, int argc, char **argv, int i) {
  for (; i < argc; i++) {
    const char *arg = argv[i];
    int super = strcmp(opts->mode, "super") == 0;
    int zone = strcmp(opts->mode, "zone") == 0;
    int lock = strcmp(opts->mode, "lock") == 0;

    if (strcmp(arg, "-h") == 0 || strcmp(arg, "--help") == 0) {
      usage(stdout);
      return 0;
    }

    else if (strcmp(arg, "-v") == 0) {
      opts->verbosity = E_ALL;
    }

    else if (strcmp(arg, "-c") == 0 && i + 1 < argc) {
      opts->config = argv[++i];
    }

    else if (strncmp(arg, "--config=", 9) == 0) {
      opts->config = arg + 9;
    }

    else if (super && strncmp(arg, "--handoff=", 10) == 0) {
      /* internal: a re-exec'd supervisor's inheritance (super.h) */
      opts->handoff_fd = atoi(arg + 10);
    }

    else if (!super && !lock && strncmp(arg, "--link=", 7) == 0) {
      /* internal: ctui-host's link (zone.h; an overlay's too) */
      char *end;
      long fd = strtol(arg + 7, &end, 10);

      if (*end || end == arg + 7 || fd < 3 || fd > 1023) {
        usage(stderr);
        return 2;
      }

      ctui_wm_zone_set_link((int)fd);
    }

    else if (zone && strncmp(arg, "--box=", 6) == 0) {
      /* internal: the surface the supervisor made (zone.h) */
      if (ctui_wm_zone_parse_box(arg + 6) != 0) {
        usage(stderr);
        return 2;
      }
    }

    else if (!zone && !super && strncmp(arg, "--window=", 9) == 0) {
      /* internal: an overlay's window as the supervisor made it */
      if (ctui_wm_zone_parse_window(arg + 9) != 0) {
        usage(stderr);
        return 2;
      }
    }

    else if (lock && strcmp(arg, "--preview") == 0) {
      opts->preview = 1;
    }

    else if (lock && strncmp(arg, "--ready-fd=", 11) == 0) {
      opts->ready_fd = atoi(arg + 11);
    }

    else if (!opts->target && arg[0] != '-' && !super) {
      opts->target = arg;
    }

    else {
      usage(stderr);
      return 2;
    }
  }

  return -1;
}

/* the config for a mode that can't do without one: NULL said why */
static CTUI_WM_CONFIG *config_load(const char *path) {
  char err[512];
  CTUI_WM_CONFIG *config = ctui_wm_config_load(path, err, sizeof err);

  if (!config) {
    fprintf(stderr, "ctui-wm: %s\n", err);
  }

  return config;
}

/* the overlays the supervisor starts, each with only a config */
static const struct {
  const char *mode;
  int (*run)(const CTUI_WM_CONFIG *config, int verbosity);
} POPUPS[] = {
    {"popup", ctui_wm_popup_run},
    {"osd", ctui_wm_osd_run},
    {"menu", ctui_wm_menu_run},
    {"clip-popup", ctui_wm_clippopup_run},
    {"launcher-popup", ctui_wm_launcher_popup_run},
    {"prompt-popup", ctui_wm_prompt_popup_run},
    {"switcher-popup", ctui_wm_switcher_popup_run},
};

static int run_shot(const OPTS *opts) {
  int popup = strcmp(opts->mode, "shot-popup") == 0;
  if (popup && !opts->target) {
    usage(stderr);
    return 2;
  }

  CTUI_WM_CONFIG *config = config_load(opts->config);
  if (!config) {
    return 1;
  }

  int rc = popup ? ctui_wm_shot_popup_run(config, opts->target, opts->verbosity)
                 : ctui_wm_shot_capture_main(config);
  ctui_wm_config_free(config);
  return rc;
}

static int run_layout_editor(const OPTS *opts) {
  char err[512];
  CTUI_WM_CONFIG *config = ctui_wm_config_load(opts->config, err, sizeof err);

  if (!config || !opts->target) {
    fprintf(stderr, "ctui-wm: %s\n", config ? "which SCREEN?" : err);
    ctui_wm_config_free(config);
    return config ? 2 : 1;
  }

  int rc = ctui_wm_layout_editor_run(config, opts->target, opts->verbosity);
  ctui_wm_config_free(config);
  return rc;
}

/* lock and wm: a broken config must not keep the screen from locking nor
 * leave the session without window management, so theirs may be empty */
static int run_plugin_mode(const OPTS *opts) {
  int lock = strcmp(opts->mode, "lock") == 0;
  CTUI_WM_CONFIG *config = config_load(opts->config);
  static CTUI_WM_CONFIG empty;
  const CTUI_WM_CONFIG *use = config ? config : &empty;
  ctui_log_init(opts->verbosity);
  char perr[512];
  const CTUI_WM_PLUGIN *plugin =
      ctui_wm_plugin_load(lock ? "lock" : "river", use, perr, sizeof perr);
  int rc = lock ? 2 : 1; /* nothing locked / managed */

  if (lock && (!plugin || !plugin->lock)) {
    fprintf(stderr, "ctui-wm lock: %s\n",
            plugin ? "the lock plugin can't lock" : perr);
    ctui_logf(E_ERR, "[CTUI_WM:PLUGIN] - %s\n", plugin ? "no lock slot" : perr);
  }

  else if (!lock && (!plugin || !plugin->wm)) {
    fprintf(stderr, "ctui-wm wm: %s\n",
            plugin ? "the river plugin has no window manager" : perr);
    ctui_logf(E_ERR, "[CTUI_WM:PLUGIN] - %s\n", plugin ? "no wm slot" : perr);
  }

  else {
    rc = lock ? plugin->lock(use, opts->preview, opts->ready_fd)
              : plugin->wm(use, opts->config);
  }

  ctui_wm_plugin_unload_all();
  ctui_log_shutdown();

  if (config) {
    ctui_wm_config_free(config);
  }

  return rc;
}

static int run_widget_popup(const OPTS *opts) {
  char screen[64];
  char zone[64];
  char which[200];
  int index = -1;

  /* SCREEN/ZONE/N, or SCREEN/ZONE/NAME=ARG: a widget not in the config */
  if (!opts->target ||
      sscanf(opts->target, "%63[^/]/%63[^/]/%199s", screen, zone, which) != 3 ||
      (!strchr(which, '=') && sscanf(which, "%d", &index) != 1)) {
    usage(stderr);
    return 2;
  }

  CTUI_WM_CONFIG *config = config_load(opts->config);
  if (!config) {
    return 1;
  }

  int rc = ctui_wm_widget_popup_run(config, screen, zone, index,
                                    strchr(which, '=') ? which : NULL,
                                    opts->verbosity);
  ctui_wm_config_free(config);
  return rc;
}

static int run_zone(const OPTS *opts, char **argv) {
  /* kitty's watcher nudges tab strips with SIGUSR1 as soon as they exist;
   * until the strip installs its handler, that must not kill us */
  signal(SIGUSR1, SIG_IGN);
  /* the binary to re-exec when the supervisor asks: the file we were
   * started from, even once a new build has replaced it */
  static char self_exe[PATH_MAX];
  ssize_t len = readlink("/proc/self/exe", self_exe, sizeof self_exe - 1);
  self_exe[len > 0 ? len : 0] = '\0';

  char screen[64];
  char zone[64];

  if (!opts->target ||
      sscanf(opts->target, "%63[^/]/%63s", screen, zone) != 2) {
    usage(stderr);
    return 2;
  }

  CTUI_WM_CONFIG *config = config_load(opts->config);
  if (!config) {
    /* still come up, so the error is visible in the zone itself rather
     * than a panel that flashes and dies */
    static CTUI_WM_CONFIG empty;
    return ctui_wm_zone_run(&empty, screen, zone, opts->verbosity);
  }

  int rc = ctui_wm_zone_run(config, screen, zone, opts->verbosity);
  ctui_wm_config_free(config);

  if (ctui_wm_zone_reexec_wanted() && self_exe[0]) {
    /* same pid, same pty, same kitty window; what we set to be ignored
     * stays ignored across exec (SIGUSR1: see above), handlers don't */
    signal(SIGUSR1, SIG_IGN);
    signal(SIGUSR2, SIG_IGN);
    /* nothing but the pty may cross (a hub socket would stay a dead client
     * in the supervisor, once per upgrade) */
    ctui_wm_close_range(3, ~0U, CLOSE_RANGE_CLOEXEC);
    execv(self_exe, argv);
    fprintf(stderr, "ctui-wm: re-exec %s failed\n", self_exe);
  }

  return rc;
}

#define COUNT(array) (sizeof(array) / sizeof *(array))

int main(int argc, char **argv) {
  const char *word = argc > 1 ? argv[1] : "";
  for (size_t k = 0; k < COUNT(COMMANDS); k++) {
    if (strcmp(word, COMMANDS[k].word) == 0) {
      return COMMANDS[k].run(argc - 2, argv + 2);
    }
  }

  for (size_t k = 0; k < COUNT(TELLS); k++) {
    if (strcmp(word, TELLS[k]) == 0) {
      return run_tell(word, argc - 2);
    }
  }

  OPTS opts = {.mode = "super",
               .verbosity = E_WRN | E_ERR,
               .handoff_fd = -1,
               .ready_fd = -1};
  int i = 1;

  for (size_t k = 0; k < COUNT(MODES); k++) {
    if (strcmp(word, MODES[k]) == 0) {
      opts.mode = argv[i++];
      break;
    }
  }

  int rc = parse_opts(&opts, argc, argv, i);
  if (rc >= 0) {
    return rc;
  }

  if (!opts.config) {
    opts.config = ctui_wm_config_default_path();
  }

  /* the supervisor chdir()s into its state dir and hands the path to
   * every zone, so a relative path has to be pinned down now */
  static char abs_config[PATH_MAX];
  if (realpath(opts.config, abs_config)) {
    opts.config = abs_config;
  }

  const char *mode = opts.mode;
  if (strcmp(mode, "check") == 0) {
    return ctui_wm_super_check(opts.config);
  }

  if (strcmp(mode, "super") == 0) {
    return ctui_wm_super_run(opts.config, opts.verbosity, opts.handoff_fd);
  }

  for (size_t k = 0; k < COUNT(POPUPS); k++) {
    if (strcmp(mode, POPUPS[k].mode) == 0) {
      CTUI_WM_CONFIG *config = config_load(opts.config);
      if (!config) {
        return 1;
      }

      rc = POPUPS[k].run(config, opts.verbosity);
      ctui_wm_config_free(config);
      return rc;
    }
  }

  if (strcmp(mode, "shot-capture") == 0 || strcmp(mode, "shot-popup") == 0) {
    return run_shot(&opts);
  }

  if (strcmp(mode, "layout-editor") == 0) {
    return run_layout_editor(&opts);
  }

  if (strcmp(mode, "lock") == 0 || strcmp(mode, "wm") == 0) {
    return run_plugin_mode(&opts);
  }

  if (strcmp(mode, "widget-popup") == 0) {
    return run_widget_popup(&opts);
  }

  return run_zone(&opts, argv);
}
