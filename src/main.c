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

static void usage(FILE *f) {
  fprintf(
      f,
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
  CTUI_WM_OUTMAN *m = ctui_wm_outman_open(err, sizeof err);
  if (!m) {
    fprintf(stderr, "ctui-wm: %s\n", err);
    return 1;
  }
  const CTUI_WM_OUTHEAD *heads;
  int n = ctui_wm_outman_heads(m, &heads);
  for (int i = 0; i < n; i++) {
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
    } else {
      printf("  \"%s\": { \"enabled\": false },\n", h->name);
    }
    for (int k = 0; k < h->mode_count; k++) {
      const CTUI_WM_OUTMODE *md = &h->modes[k];
      ctui_wm_outman_mode_text(md->width, md->height, md->refresh, mode,
                               sizeof mode);
      printf("    %-22s%s%s\n", mode, md->preferred ? " preferred" : "",
             k == h->current ? " current" : "");
    }
  }
  ctui_wm_outman_close(m);
  return 0;
}

/* ctui-term's control socket in a pane's environment (apps/term/termctl.h's
 * CTUI_WM_TERM_SOCKET_ENV: the apps' headers stay out of here) */
#define CTL_TERM_SOCKET_ENV "CTUI_WM_TERM_SOCKET"

/* the words sent to a ctui-term's socket as a line, its reply printed
 * (`ls`'s on stdout, a failure's on stderr): 0 ok, 1 failed, 2 unknown */
static int ctl_term(const char *path, int argc, char **argv) {
  struct sockaddr_un a = {.sun_family = AF_UNIX};
  if (strlen(path) >= sizeof a.sun_path) {
    fprintf(stderr, "ctui-wm ctl: socket path too long\n");
    return 2;
  }
  memcpy(a.sun_path, path, strlen(path) + 1);
  int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
  if (fd < 0 || connect(fd, (struct sockaddr *)&a, sizeof a) != 0) {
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
    ssize_t n;
    while ((n = read(fd, buf, sizeof buf)) > 0) {
      ctui_buf_add(&reply, buf, (size_t)n);
    }
  }
  close(fd);
  free(line.s);
  const char *r = reply.s ? reply.s : "";
  int rc = strncmp(r, "ok", 2) == 0        ? 0
           : strncmp(r, "unknown", 7) == 0 ? 2
           : *r == '['                     ? 0
                                           : 1;
  if (*r == '[') {
    fputs(r, stdout);
  } else if (rc) {
    fprintf(stderr, "ctui-wm ctl: %s", *r ? r : "no answer\n");
  }
  free(reply.s);
  return rc;
}

/* `ctui-wm ctl ...`: one multiplexer action against a terminal zone's
 * kitty, for keybindings (the supervisor maps them to this) -- or against
 * a ctui-term, over its own socket */
static int run_ctl(int argc, char **argv) {
  CTUI_WM_KITTY k;
  int have_to = 0, verbosity = E_WRN | E_ERR;
  const char *term = NULL;
  int i = 0;
  for (; i < argc && argv[i][0] == '-'; i++) {
    if (strncmp(argv[i], "--to=term:", 10) == 0 && argv[i][10]) {
      term = argv[i] + 10;
    } else if (strncmp(argv[i], "--to=unix:", 10) == 0 &&
               strlen(argv[i] + 10) < sizeof k.path) {
      memset(&k, 0, sizeof k);
      snprintf(k.path, sizeof k.path, "%s", argv[i] + 10);
      have_to = 1;
    } else if (strcmp(argv[i], "-v") == 0) {
      verbosity = E_ALL;
    } else {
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
  if (!have_to && ctui_wm_kitty_from_env(&k) != 0) {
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
  if (ctui_wm_mux_load(&mux, &k) != 0) {
    fprintf(stderr, "ctui-wm ctl: can't read kitty's state from %s\n", k.path);
  } else if (strcmp(action, "new-tab") == 0) {
    rc = ctui_wm_mux_new_tab(&k, &mux, NULL, NULL) == 0 ? 0 : 1;
  } else if (strcmp(action, "layout") == 0 && param) {
    rc = ctui_wm_mux_layout(&k, &mux, param) == 0 ? 0 : 1;
  } else if (strcmp(action, "arrange") == 0 && param) {
    rc = ctui_wm_mux_arrange(&k, &mux, param) == 0 ? 0 : 1;
  } else if (strcmp(action, "group") == 0 && !param) {
    rc = ctui_wm_mux_group_left(&k, &mux) == 0 ? 0 : 1;
  } else if (strcmp(action, "ungroup") == 0 && !param) {
    rc = ctui_wm_mux_ungroup(&k, &mux) == 0 ? 0 : 1;
  } else if (strcmp(action, "fold") == 0 && !param) {
    rc = ctui_wm_mux_fold(&k, &mux, ctui_wm_mux_innermost_group(&mux), -1) == 0
             ? 0
             : 1;
  } else if (strcmp(action, "move-group") == 0 && param &&
             (strcmp(param, "left") == 0 || strcmp(param, "right") == 0)) {
    rc = ctui_wm_mux_move_group(&k, &mux, ctui_wm_mux_innermost_group(&mux),
                                param[0] == 'l' ? -1 : 1) == 0
             ? 0
             : 1;
  } else if (strcmp(action, "unsplit") == 0 && !param) {
    const CTUI_WM_MUX_TAB *t = ctui_wm_mux_active_tab(&mux);
    rc = t && ctui_wm_mux_unsplit(&k, &mux, t->id) == 0 ? 0 : 1;
  } else if (strcmp(action, "rename-group") == 0 && param) {
    rc = ctui_wm_mux_rename(&k, &mux, ctui_wm_mux_innermost_group(&mux),
                            param) == 0
             ? 0
             : 1;
  } else if (strcmp(action, "tab") == 0 && param && atoi(param) > 0) {
    /* one past the last tab is no error: the key just does nothing */
    int n = atoi(param);
    rc = n > mux.tab_count ||
                 ctui_wm_mux_focus_tab(&k, &mux, mux.tabs[n - 1].id) == 0
             ? 0
             : 1;
  } else if (strcmp(action, "pane") == 0 && param && atoi(param) > 0) {
    int id = ctui_wm_mux_pane(ctui_wm_mux_active_tab(&mux), atoi(param));
    rc = !id || ctui_wm_kitty_match(&k, "focus-window", "id", id, 0) == 0 ? 0
                                                                          : 1;
  } else if (strcmp(action, "rename") == 0 && param) {
    rc = ctui_wm_mux_rename_tab(&k, ctui_wm_mux_active_tab(&mux), param) == 0
             ? 0
             : 1;
  } else if ((strcmp(action, "arrange-menu") == 0 ||
              strcmp(action, "rename") == 0 ||
              strcmp(action, "rename-group") == 0) &&
             !param) {
    /* the supervisor draws menus and prompts; it knows the zone by its
     * socket */
    CTUI_BUF b = {0};
    ctui_buf_printf(&b, "{\"cmd\":\"tab\",\"action\":");
    ctui_json_quote(&b, action);
    ctui_buf_printf(&b, ",\"socket\":");
    ctui_json_quote(&b, k.path);
    ctui_buf_printf(&b, "}");
    rc = ctui_wm_hub_tell(ctui_wm_hub_socket(), b.s) == 0 ? 0 : 1;
    if (rc) {
      fprintf(stderr, "ctui-wm ctl: no supervisor to ask with\n");
    }
    free(b.s);
  } else {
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
  int size = 64, i = 0, rc = 0;
  for (; i < argc && strncmp(argv[i], "--", 2) == 0; i++) {
    if (strncmp(argv[i], "--theme=", 8) == 0) {
      theme = argv[i] + 8;
    } else if (strncmp(argv[i], "--size=", 7) == 0 && atoi(argv[i] + 7) > 0) {
      size = atoi(argv[i] + 7);
    } else {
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
    } else {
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
  int k = 0;
  while (k < nactions && strcmp(action, actions[k]) != 0) {
    k++;
  }
  if (k == nactions || argc > 1) {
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
    CTUI_WM_WG_CONF c = {0};
    char err[200];
    if (!text || len > 32 * 1024) {
      /* the hub's line is 64 KiB, escapes included */
      fprintf(stderr, "ctui-wm vpn: can't read %s%s\n", argv[1],
              text ? " (over 32 KiB)" : "");
      free(text);
      return 1;
    }
    if (ctui_wm_wgconf_parse(text, len, &c, err, sizeof err) < 0) {
      fprintf(stderr, "ctui-wm vpn: %s: %s\n", argv[1], err);
      ctui_wm_wgconf_free(&c);
      free(text);
      return 1;
    }
    if (c.skipped[0]) {
      fprintf(stderr, "ctui-wm vpn: not run (wg-quick only): %s\n", c.skipped);
    }
    ctui_wm_wgconf_free(&c);
    char name[256];
    const char *base = strrchr(argv[1], '/');
    snprintf(name, sizeof name, "%s",
             argc > 2 ? argv[2]
             : base   ? base + 1
                      : argv[1]);
    size_t n = strlen(name);
    if (argc == 2 && n > 5 && strcmp(name + n - 5, ".conf") == 0) {
      name[n - 5] = '\0';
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
  } else if (argc == 2) {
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
  } else {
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

/* argv[i..] as options for o->mode; -1 to go on, else the exit status */
static int parse_opts(OPTS *o, int argc, char **argv, int i) {
  for (; i < argc; i++) {
    const char *a = argv[i];
    int super = strcmp(o->mode, "super") == 0;
    int zone = strcmp(o->mode, "zone") == 0;
    int lock = strcmp(o->mode, "lock") == 0;
    if (strcmp(a, "-h") == 0 || strcmp(a, "--help") == 0) {
      usage(stdout);
      return 0;
    } else if (strcmp(a, "-v") == 0) {
      o->verbosity = E_ALL;
    } else if (strcmp(a, "-c") == 0 && i + 1 < argc) {
      o->config = argv[++i];
    } else if (strncmp(a, "--config=", 9) == 0) {
      o->config = a + 9;
    } else if (super && strncmp(a, "--handoff=", 10) == 0) {
      /* internal: a re-exec'd supervisor's inheritance (super.h) */
      o->handoff_fd = atoi(a + 10);
    } else if (!super && !lock && strncmp(a, "--link=", 7) == 0) {
      /* internal: ctui-host's link (zone.h; an overlay's too) */
      char *end;
      long fd = strtol(a + 7, &end, 10);
      if (*end || end == a + 7 || fd < 3 || fd > 1023) {
        usage(stderr);
        return 2;
      }
      ctui_wm_zone_set_link((int)fd);
    } else if (zone && strncmp(a, "--box=", 6) == 0) {
      /* internal: the surface the supervisor made (zone.h) */
      if (ctui_wm_zone_parse_box(a + 6) != 0) {
        usage(stderr);
        return 2;
      }
    } else if (!zone && !super && strncmp(a, "--window=", 9) == 0) {
      /* internal: an overlay's window as the supervisor made it */
      if (ctui_wm_zone_parse_window(a + 9) != 0) {
        usage(stderr);
        return 2;
      }
    } else if (lock && strcmp(a, "--preview") == 0) {
      o->preview = 1;
    } else if (lock && strncmp(a, "--ready-fd=", 11) == 0) {
      o->ready_fd = atoi(a + 11);
    } else if (!o->target && a[0] != '-' && !super) {
      o->target = a;
    } else {
      usage(stderr);
      return 2;
    }
  }
  return -1;
}

/* the config for a mode that can't do without one: NULL said why */
static CTUI_WM_CONFIG *config_load(const char *path) {
  char err[512];
  CTUI_WM_CONFIG *cfg = ctui_wm_config_load(path, err, sizeof err);
  if (!cfg) {
    fprintf(stderr, "ctui-wm: %s\n", err);
  }
  return cfg;
}

/* the overlays the supervisor starts, each with only a config */
static const struct {
  const char *mode;
  int (*run)(const CTUI_WM_CONFIG *cfg, int verbosity);
} POPUPS[] = {
    {"popup", ctui_wm_popup_run},
    {"osd", ctui_wm_osd_run},
    {"menu", ctui_wm_menu_run},
    {"clip-popup", ctui_wm_clippopup_run},
    {"launcher-popup", ctui_wm_launcher_popup_run},
    {"prompt-popup", ctui_wm_prompt_popup_run},
    {"switcher-popup", ctui_wm_switcher_popup_run},
};

static int run_shot(const OPTS *o) {
  int popup = strcmp(o->mode, "shot-popup") == 0;
  if (popup && !o->target) {
    usage(stderr);
    return 2;
  }
  CTUI_WM_CONFIG *cfg = config_load(o->config);
  if (!cfg) {
    return 1;
  }
  int rc = popup ? ctui_wm_shot_popup_run(cfg, o->target, o->verbosity)
                 : ctui_wm_shot_capture_main(cfg);
  ctui_wm_config_free(cfg);
  return rc;
}

static int run_layout_editor(const OPTS *o) {
  char err[512];
  CTUI_WM_CONFIG *cfg = ctui_wm_config_load(o->config, err, sizeof err);
  if (!cfg || !o->target) {
    fprintf(stderr, "ctui-wm: %s\n", cfg ? "which SCREEN?" : err);
    ctui_wm_config_free(cfg);
    return cfg ? 2 : 1;
  }
  int rc = ctui_wm_layout_editor_run(cfg, o->target, o->verbosity);
  ctui_wm_config_free(cfg);
  return rc;
}

/* lock and wm: a broken config must not keep the screen from locking nor
 * leave the session without window management, so theirs may be empty */
static int run_plugin_mode(const OPTS *o) {
  int lock = strcmp(o->mode, "lock") == 0;
  CTUI_WM_CONFIG *cfg = config_load(o->config);
  static CTUI_WM_CONFIG empty;
  const CTUI_WM_CONFIG *use = cfg ? cfg : &empty;
  ctui_log_init(o->verbosity);
  char perr[512];
  const CTUI_WM_PLUGIN *p =
      ctui_wm_plugin_load(lock ? "lock" : "river", use, perr, sizeof perr);
  int rc = lock ? 2 : 1; /* nothing locked / managed */
  if (lock && (!p || !p->lock)) {
    fprintf(stderr, "ctui-wm lock: %s\n",
            p ? "the lock plugin can't lock" : perr);
    ctui_logf(E_ERR, "[CTUI_WM:PLUGIN] - %s\n", p ? "no lock slot" : perr);
  } else if (!lock && (!p || !p->wm)) {
    fprintf(stderr, "ctui-wm wm: %s\n",
            p ? "the river plugin has no window manager" : perr);
    ctui_logf(E_ERR, "[CTUI_WM:PLUGIN] - %s\n", p ? "no wm slot" : perr);
  } else {
    rc = lock ? p->lock(use, o->preview, o->ready_fd) : p->wm(use, o->config);
  }
  ctui_wm_plugin_unload_all();
  ctui_log_shutdown();
  if (cfg) {
    ctui_wm_config_free(cfg);
  }
  return rc;
}

static int run_widget_popup(const OPTS *o) {
  char screen[64], zone[64], which[200];
  int index = -1;
  /* SCREEN/ZONE/N, or SCREEN/ZONE/NAME=ARG: a widget not in the config */
  if (!o->target ||
      sscanf(o->target, "%63[^/]/%63[^/]/%199s", screen, zone, which) != 3 ||
      (!strchr(which, '=') && sscanf(which, "%d", &index) != 1)) {
    usage(stderr);
    return 2;
  }
  CTUI_WM_CONFIG *cfg = config_load(o->config);
  if (!cfg) {
    return 1;
  }
  int rc =
      ctui_wm_widget_popup_run(cfg, screen, zone, index,
                               strchr(which, '=') ? which : NULL, o->verbosity);
  ctui_wm_config_free(cfg);
  return rc;
}

static int run_zone(const OPTS *o, char **argv) {
  /* kitty's watcher nudges tab strips with SIGUSR1 as soon as they exist;
   * until the strip installs its handler, that must not kill us */
  signal(SIGUSR1, SIG_IGN);
  /* the binary to re-exec when the supervisor asks: the file we were
   * started from, even once a new build has replaced it */
  static char self_exe[PATH_MAX];
  ssize_t len = readlink("/proc/self/exe", self_exe, sizeof self_exe - 1);
  self_exe[len > 0 ? len : 0] = '\0';

  char screen[64], zone[64];
  if (!o->target || sscanf(o->target, "%63[^/]/%63s", screen, zone) != 2) {
    usage(stderr);
    return 2;
  }
  CTUI_WM_CONFIG *cfg = config_load(o->config);
  if (!cfg) {
    /* still come up, so the error is visible in the zone itself rather
     * than a panel that flashes and dies */
    static CTUI_WM_CONFIG empty;
    return ctui_wm_zone_run(&empty, screen, zone, o->verbosity);
  }
  int rc = ctui_wm_zone_run(cfg, screen, zone, o->verbosity);
  ctui_wm_config_free(cfg);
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

#define COUNT(a) (sizeof(a) / sizeof *(a))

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

  OPTS o = {.mode = "super",
            .verbosity = E_WRN | E_ERR,
            .handoff_fd = -1,
            .ready_fd = -1};
  int i = 1;
  for (size_t k = 0; k < COUNT(MODES); k++) {
    if (strcmp(word, MODES[k]) == 0) {
      o.mode = argv[i++];
      break;
    }
  }
  int rc = parse_opts(&o, argc, argv, i);
  if (rc >= 0) {
    return rc;
  }
  if (!o.config) {
    o.config = ctui_wm_config_default_path();
  }
  /* the supervisor chdir()s into its state dir and hands the path to
   * every zone, so a relative path has to be pinned down now */
  static char abs_config[PATH_MAX];
  if (realpath(o.config, abs_config)) {
    o.config = abs_config;
  }

  const char *mode = o.mode;
  if (strcmp(mode, "check") == 0) {
    return ctui_wm_super_check(o.config);
  }
  if (strcmp(mode, "super") == 0) {
    return ctui_wm_super_run(o.config, o.verbosity, o.handoff_fd);
  }
  for (size_t k = 0; k < COUNT(POPUPS); k++) {
    if (strcmp(mode, POPUPS[k].mode) == 0) {
      CTUI_WM_CONFIG *cfg = config_load(o.config);
      if (!cfg) {
        return 1;
      }
      rc = POPUPS[k].run(cfg, o.verbosity);
      ctui_wm_config_free(cfg);
      return rc;
    }
  }
  if (strcmp(mode, "shot-capture") == 0 || strcmp(mode, "shot-popup") == 0) {
    return run_shot(&o);
  }
  if (strcmp(mode, "layout-editor") == 0) {
    return run_layout_editor(&o);
  }
  if (strcmp(mode, "lock") == 0 || strcmp(mode, "wm") == 0) {
    return run_plugin_mode(&o);
  }
  if (strcmp(mode, "widget-popup") == 0) {
    return run_widget_popup(&o);
  }
  return run_zone(&o, argv);
}
