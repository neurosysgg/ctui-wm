/* realpath() is XSI, close_range() Linux: not C11 */
#define _GNU_SOURCE

#include "base/config.h"
#include "base/hub.h"
#include "base/libc.h"
#include "base/plugin.h"
#include "compositor/outman.h"
#include "docs.h"
#include "launcher/run.h"
#include "mux.h"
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

/* `ctui-wm ctl ...`: one multiplexer action against a terminal zone's
 * kitty, for keybindings (the supervisor maps them to this) */
static int run_ctl(int argc, char **argv) {
  CTUI_WM_KITTY k;
  int have_to = 0, verbosity = E_WRN | E_ERR;
  int i = 0;
  for (; i < argc && argv[i][0] == '-'; i++) {
    if (strncmp(argv[i], "--to=unix:", 10) == 0 &&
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

int main(int argc, char **argv) {
  const char *mode = "super";
  const char *config = NULL;
  const char *target = NULL;
  int verbosity = E_WRN | E_ERR;
  int handoff_fd = -1;
  int preview = 0, ready_fd = -1;

  int i = 1;
  if (i < argc && strcmp(argv[i], "help") == 0) {
    usage(stdout);
    return 0;
  }
  if (i < argc && strcmp(argv[i], "ctl") == 0) {
    return run_ctl(argc - 2, argv + 2);
  }
  if (i < argc && strcmp(argv[i], "run") == 0) {
    return ctui_wm_run_main(argc - 2, argv + 2);
  }
  if (i < argc && strcmp(argv[i], "icon") == 0) {
    return run_icon(argc - 2, argv + 2);
  }
  if (i < argc && strcmp(argv[i], "open") == 0) {
    return ctui_wm_mime_main(argc - 2, argv + 2);
  }
  if (i < argc && strcmp(argv[i], "docs") == 0) {
    return ctui_wm_docs_main(argc - 2, argv + 2);
  }
  if (i < argc && strcmp(argv[i], "outputs") == 0) {
    return run_outputs(argc - 2, argv + 2);
  }
  if (i < argc &&
      (strcmp(argv[i], "clipboard") == 0 || strcmp(argv[i], "launcher") == 0 ||
       strcmp(argv[i], "screenshot") == 0 || strcmp(argv[i], "restore") == 0)) {
    const char *cmd =
        argv[i][0] == 'c'   ? "{\"cmd\":\"clipboard\",\"action\":\"popup\"}"
        : argv[i][0] == 's' ? "{\"cmd\":\"screenshot\",\"action\":\"take\"}"
        : argv[i][0] == 'r' ? "{\"cmd\":\"restore\"}"
                            : "{\"cmd\":\"launcher\",\"action\":\"popup\"}";
    if (ctui_wm_hub_tell(ctui_wm_hub_socket(), cmd) != 0) {
      fprintf(stderr, "ctui-wm: no supervisor running (%s)\n",
              ctui_wm_hub_socket());
      return 1;
    }
    return 0;
  }
  if (i < argc && strcmp(argv[i], "start") == 0) {
    if (i + 1 < argc) {
      usage(stderr);
      return 2;
    }
    if (ctui_wm_hub_tell(ctui_wm_hub_socket(), "{\"cmd\":\"start\"}") != 0) {
      fprintf(stderr, "ctui-wm: no supervisor running (%s)\n",
              ctui_wm_hub_socket());
      return 1;
    }
    return 0;
  }
  if (i < argc && strcmp(argv[i], "session") == 0) {
    const char *action = i + 1 < argc ? argv[i + 1] : "menu";
    static const char *actions[] = {"menu",   "lock",   "suspend",
                                    "logout", "reboot", "poweroff"};
    size_t k = 0;
    while (k < sizeof actions / sizeof *actions &&
           strcmp(action, actions[k]) != 0) {
      k++;
    }
    if (k == sizeof actions / sizeof *actions || i + 2 < argc) {
      usage(stderr);
      return 2;
    }
    char cmd[96];
    snprintf(cmd, sizeof cmd, "{\"cmd\":\"session\",\"action\":\"%s\"}",
             action);
    if (ctui_wm_hub_tell(ctui_wm_hub_socket(), cmd) != 0) {
      fprintf(stderr, "ctui-wm: no supervisor running (%s)\n",
              ctui_wm_hub_socket());
      return 1;
    }
    return 0;
  }
  if (i < argc && strcmp(argv[i], "window") == 0) {
    /* the rest is one action with its argument: "zone main" */
    CTUI_BUF what = {0};
    for (int k = i + 1; k < argc; k++) {
      ctui_buf_printf(&what, "%s%s", k > i + 1 ? " " : "", argv[k]);
    }
    if (!what.s) {
      usage(stderr);
      return 2;
    }
    CTUI_BUF cmd = {0};
    ctui_buf_printf(&cmd, "{\"cmd\":\"window\",\"action\":\"do\",\"do\":");
    ctui_json_quote(&cmd, what.s);
    ctui_buf_add(&cmd, "}", 1);
    int rc = ctui_wm_hub_tell(ctui_wm_hub_socket(), cmd.s);
    free(what.s);
    free(cmd.s);
    if (rc != 0) {
      fprintf(stderr, "ctui-wm: no supervisor running (%s)\n",
              ctui_wm_hub_socket());
      return 1;
    }
    return 0;
  }
  if (i < argc && strcmp(argv[i], "layout") == 0) {
    const char *action = i + 1 < argc ? argv[i + 1] : "toggle";
    static const char *actions[] = {"toggle", "edit", "close", "save",
                                    "revert"};
    size_t k = 0;
    while (k < sizeof actions / sizeof *actions &&
           strcmp(action, actions[k]) != 0) {
      k++;
    }
    if (k == sizeof actions / sizeof *actions || i + 2 < argc) {
      usage(stderr);
      return 2;
    }
    char cmd[96];
    snprintf(cmd, sizeof cmd, "{\"cmd\":\"layout\",\"action\":\"%s\"}", action);
    if (ctui_wm_hub_tell(ctui_wm_hub_socket(), cmd) != 0) {
      fprintf(stderr, "ctui-wm: no supervisor running (%s)\n",
              ctui_wm_hub_socket());
      return 1;
    }
    return 0;
  }
  if (i < argc &&
      (strcmp(argv[i], "zone") == 0 || strcmp(argv[i], "layout-editor") == 0 ||
       strcmp(argv[i], "popup") == 0 || strcmp(argv[i], "osd") == 0 ||
       strcmp(argv[i], "menu") == 0 || strcmp(argv[i], "clip-popup") == 0 ||
       strcmp(argv[i], "launcher-popup") == 0 ||
       strcmp(argv[i], "prompt-popup") == 0 ||
       strcmp(argv[i], "switcher-popup") == 0 ||
       strcmp(argv[i], "shot-capture") == 0 ||
       strcmp(argv[i], "shot-popup") == 0 ||
       strcmp(argv[i], "widget-popup") == 0 || strcmp(argv[i], "lock") == 0 ||
       strcmp(argv[i], "wm") == 0 || strcmp(argv[i], "check") == 0)) {
    mode = argv[i++];
  }
  for (; i < argc; i++) {
    if (strcmp(argv[i], "-h") == 0 || strcmp(argv[i], "--help") == 0) {
      usage(stdout);
      return 0;
    } else if (strcmp(argv[i], "-v") == 0) {
      verbosity = E_ALL;
    } else if (strcmp(argv[i], "-c") == 0 && i + 1 < argc) {
      config = argv[++i];
    } else if (strncmp(argv[i], "--config=", 9) == 0) {
      config = argv[i] + 9;
    } else if (strcmp(mode, "super") == 0 &&
               strncmp(argv[i], "--handoff=", 10) == 0) {
      /* internal: a re-exec'd supervisor's inheritance (super.h) */
      handoff_fd = atoi(argv[i] + 10);
    } else if (strcmp(mode, "zone") == 0 &&
               strncmp(argv[i], "--box=", 6) == 0) {
      /* internal: the surface the supervisor made (zone.h) */
      if (ctui_wm_zone_parse_box(argv[i] + 6) != 0) {
        usage(stderr);
        return 2;
      }
    } else if (strcmp(mode, "zone") != 0 && strcmp(mode, "super") != 0 &&
               strncmp(argv[i], "--window=", 9) == 0) {
      /* internal: an overlay's window as the supervisor made it */
      if (ctui_wm_zone_parse_window(argv[i] + 9) != 0) {
        usage(stderr);
        return 2;
      }
    } else if (strcmp(mode, "lock") == 0 && strcmp(argv[i], "--preview") == 0) {
      preview = 1;
    } else if (strcmp(mode, "lock") == 0 &&
               strncmp(argv[i], "--ready-fd=", 11) == 0) {
      ready_fd = atoi(argv[i] + 11);
    } else if (!target && argv[i][0] != '-' && strcmp(mode, "super") != 0) {
      target = argv[i];
    } else {
      usage(stderr);
      return 2;
    }
  }
  if (!config) {
    config = ctui_wm_config_default_path();
  }
  /* the supervisor chdir()s into its state dir and hands the path to
   * every zone, so a relative path has to be pinned down now */
  static char abs_config[PATH_MAX];
  if (realpath(config, abs_config)) {
    config = abs_config;
  }

  if (strcmp(mode, "check") == 0) {
    return ctui_wm_super_check(config);
  }
  if (strcmp(mode, "super") == 0) {
    return ctui_wm_super_run(config, verbosity, handoff_fd);
  }

  if (strcmp(mode, "popup") == 0 || strcmp(mode, "osd") == 0 ||
      strcmp(mode, "menu") == 0 || strcmp(mode, "clip-popup") == 0 ||
      strcmp(mode, "launcher-popup") == 0 ||
      strcmp(mode, "prompt-popup") == 0 ||
      strcmp(mode, "switcher-popup") == 0) {
    char err[512];
    CTUI_WM_CONFIG *cfg = ctui_wm_config_load(config, err, sizeof err);
    if (!cfg) {
      fprintf(stderr, "ctui-wm: %s\n", err);
      return 1;
    }
    int rc = strcmp(mode, "osd") == 0    ? ctui_wm_osd_run(cfg, verbosity)
             : strcmp(mode, "menu") == 0 ? ctui_wm_menu_run(cfg, verbosity)
             : strcmp(mode, "clip-popup") == 0
                 ? ctui_wm_clippopup_run(cfg, verbosity)
             : strcmp(mode, "launcher-popup") == 0
                 ? ctui_wm_launcher_popup_run(cfg, verbosity)
             : strcmp(mode, "prompt-popup") == 0
                 ? ctui_wm_prompt_popup_run(cfg, verbosity)
             : strcmp(mode, "switcher-popup") == 0
                 ? ctui_wm_switcher_popup_run(cfg, verbosity)
                 : ctui_wm_popup_run(cfg, verbosity);
    ctui_wm_config_free(cfg);
    return rc;
  }

  if (strcmp(mode, "shot-capture") == 0 || strcmp(mode, "shot-popup") == 0) {
    if (strcmp(mode, "shot-popup") == 0 && !target) {
      usage(stderr);
      return 2;
    }
    char err[512];
    CTUI_WM_CONFIG *cfg = ctui_wm_config_load(config, err, sizeof err);
    if (!cfg) {
      fprintf(stderr, "ctui-wm: %s\n", err);
      return 1;
    }
    int rc = strcmp(mode, "shot-capture") == 0
                 ? ctui_wm_shot_capture_main(cfg)
                 : ctui_wm_shot_popup_run(cfg, target, verbosity);
    ctui_wm_config_free(cfg);
    return rc;
  }

  if (strcmp(mode, "layout-editor") == 0) {
    char err[512];
    CTUI_WM_CONFIG *cfg = ctui_wm_config_load(config, err, sizeof err);
    if (!cfg || !target) {
      fprintf(stderr, "ctui-wm: %s\n", cfg ? "which SCREEN?" : err);
      ctui_wm_config_free(cfg);
      return cfg ? 2 : 1;
    }
    int rc = ctui_wm_layout_editor_run(cfg, target, verbosity);
    ctui_wm_config_free(cfg);
    return rc;
  }

  if (strcmp(mode, "lock") == 0) {
    char err[512];
    CTUI_WM_CONFIG *cfg = ctui_wm_config_load(config, err, sizeof err);
    /* a broken config must not keep the screen from locking */
    static CTUI_WM_CONFIG empty;
    if (!cfg) {
      fprintf(stderr, "ctui-wm: %s\n", err);
    }
    const CTUI_WM_CONFIG *use = cfg ? cfg : &empty;
    ctui_log_init(verbosity);
    char perr[512];
    const CTUI_WM_PLUGIN *lock =
        ctui_wm_plugin_load("lock", use, perr, sizeof perr);
    int rc = 2; /* nothing locked */
    if (!lock || !lock->lock) {
      fprintf(stderr, "ctui-wm lock: %s\n",
              lock ? "the lock plugin can't lock" : perr);
      ctui_logf(E_ERR, "[CTUI_WM:PLUGIN] - %s\n", lock ? "no lock slot" : perr);
    } else {
      rc = lock->lock(use, preview, ready_fd);
    }
    ctui_wm_plugin_unload_all();
    ctui_log_shutdown();
    if (cfg) {
      ctui_wm_config_free(cfg);
    }
    return rc;
  }

  if (strcmp(mode, "wm") == 0) {
    char err[512];
    CTUI_WM_CONFIG *cfg = ctui_wm_config_load(config, err, sizeof err);
    /* a broken config must not leave the session without window management */
    static CTUI_WM_CONFIG empty;
    if (!cfg) {
      fprintf(stderr, "ctui-wm: %s\n", err);
    }
    const CTUI_WM_CONFIG *use = cfg ? cfg : &empty;
    ctui_log_init(verbosity);
    char perr[512];
    const CTUI_WM_PLUGIN *river =
        ctui_wm_plugin_load("river", use, perr, sizeof perr);
    int rc = 1;
    if (!river || !river->wm) {
      fprintf(stderr, "ctui-wm wm: %s\n",
              river ? "the river plugin has no window manager" : perr);
      ctui_logf(E_ERR, "[CTUI_WM:PLUGIN] - %s\n", river ? "no wm slot" : perr);
    } else {
      rc = river->wm(use, config);
    }
    ctui_wm_plugin_unload_all();
    ctui_log_shutdown();
    if (cfg) {
      ctui_wm_config_free(cfg);
    }
    return rc;
  }

  if (strcmp(mode, "widget-popup") == 0) {
    char screen[64], zone[64], which[200];
    int index = -1;
    /* SCREEN/ZONE/N, or SCREEN/ZONE/NAME=ARG: a widget not in the config */
    if (!target ||
        sscanf(target, "%63[^/]/%63[^/]/%199s", screen, zone, which) != 3 ||
        (!strchr(which, '=') && sscanf(which, "%d", &index) != 1)) {
      usage(stderr);
      return 2;
    }
    char err[512];
    CTUI_WM_CONFIG *cfg = ctui_wm_config_load(config, err, sizeof err);
    if (!cfg) {
      fprintf(stderr, "ctui-wm: %s\n", err);
      return 1;
    }
    int rc = ctui_wm_widget_popup_run(
        cfg, screen, zone, index, strchr(which, '=') ? which : NULL, verbosity);
    ctui_wm_config_free(cfg);
    return rc;
  }

  /* kitty's watcher nudges tab strips with SIGUSR1 as soon as they exist;
   * until the strip installs its handler, that must not kill us */
  signal(SIGUSR1, SIG_IGN);
  /* the binary to re-exec when the supervisor asks: the file we were
   * started from, even once a new build has replaced it */
  static char self_exe[PATH_MAX];
  ssize_t len = readlink("/proc/self/exe", self_exe, sizeof self_exe - 1);
  self_exe[len > 0 ? len : 0] = '\0';

  char screen[64], zone[64];
  if (!target || sscanf(target, "%63[^/]/%63s", screen, zone) != 2) {
    usage(stderr);
    return 2;
  }
  char err[512];
  CTUI_WM_CONFIG *cfg = ctui_wm_config_load(config, err, sizeof err);
  if (!cfg) {
    /* still come up, so the error is visible in the zone itself rather
     * than a panel that flashes and dies */
    static CTUI_WM_CONFIG empty;
    fprintf(stderr, "ctui-wm: %s\n", err);
    return ctui_wm_zone_run(&empty, screen, zone, verbosity);
  }
  int rc = ctui_wm_zone_run(cfg, screen, zone, verbosity);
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
