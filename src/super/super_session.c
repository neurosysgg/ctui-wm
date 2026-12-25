/* the session menu (super+shift+e under river, `ctui-wm session`): lock,
 * suspend, log out, reboot, power off. A local menu in the tray menu's
 * popup, centered on a screen; the three that end the session are
 * submenus with one "... now" item, so a stray Enter doesn't. */
#define _GNU_SOURCE

#include "super/super_internal.h"

#include <stdlib.h>
#include <string.h>

enum {
  SESSION_LOCK = 1,
  SESSION_SUSPEND,
  SESSION_LOGOUT,
  SESSION_REBOOT,
  SESSION_POWEROFF,
  SESSION_SUB = 100, /* the separator and confirming submenus from here */
};

static const struct {
  const char *action, *label, *confirm;
} ITEMS[] = {
    [SESSION_LOCK] = {"lock", "Lock", NULL},
    [SESSION_SUSPEND] = {"suspend", "Suspend", NULL},
    [SESSION_LOGOUT] = {"logout", "Log out", "Log out now"},
    [SESSION_REBOOT] = {"reboot", "Reboot", "Reboot now"},
    [SESSION_POWEROFF] = {"poweroff", "Power off", "Power off now"},
};
#define ITEM_COUNT (int)(sizeof ITEMS / sizeof *ITEMS)

static void run_sh(SUPER *super, const char *name, const char *line) {
  const char *argv[] = {"/bin/sh", "-c", line, NULL};
  ctui_wm_super_spawn_run(super, name, line, argv);
}

static void lock(SUPER *super) {
  /* "idle"'s locker, so its lock-before-sleep knows about this one */
  if (super->idle_on && ctui_wm_idle_lock(&super->idle) == 0) {
    return;
  }

  char config[4200];
  snprintf(config, sizeof config, "--config=%s", super->config_path);
  const char *argv[] = {super->self_exe, "lock", config, NULL};

  ctui_wm_super_spawn_run(super, "Lock screen", "ctui-wm", argv);
}

static void logout(SUPER *super) {
  if (ctui_wm_hub_count(super->hub, "wm") > 0) {
    ctui_wm_hub_broadcast(super->hub, "wm", "{\"wm\":\"exit\"}"); /* river */
    return;
  }

  const char *desktop = getenv("XDG_CURRENT_DESKTOP");
  if (desktop && strstr(desktop, "KDE")) {
    /* ksmserver: stops the whole session before the login screen (a bare
     * terminate-session can leave KWin behind, docs/troubleshooting.md) */
    run_sh(super, "Log out",
           "busctl --user call org.kde.Shutdown /Shutdown org.kde.Shutdown "
           "logout");
    return;
  }

  run_sh(super, "Log out", "loginctl terminate-session \"$XDG_SESSION_ID\"");
}

static void run(SUPER *super, int item) {
  ctui_logf(E_INF, "[CTUI_WM:SESSION] - %s\n", ITEMS[item].action);
  switch (item) {
  case SESSION_LOCK:
    lock(super);
    break;
  case SESSION_SUSPEND:
    run_sh(super, "Suspend", "systemctl suspend");
    break;
  case SESSION_LOGOUT:
    logout(super);
    break;
  case SESSION_REBOOT:
    run_sh(super, "Reboot", "systemctl reboot");
    break;
  case SESSION_POWEROFF:
    run_sh(super, "Power off", "systemctl poweroff");
    break;
  }
}

static void clicked(CTUI_WM_MENU *menu, int id, void *userdata) {
  (void)menu;
  if (id > 0 && id < ITEM_COUNT) {
    run(userdata, id);
  }
}

void ctui_wm_super_session_nodes(CTUI_WM_MENU_NODE *root,
                                 int (*id_of)(void *arg, const char *action),
                                 void *arg, int *next_id) {
  for (int i = 1; i < ITEM_COUNT; i++) {
    if (i == SESSION_LOGOUT) {
      ctui_wm_menu_node_add(root, (*next_id)++)->separator = 1;
    }

    int confirm = ITEMS[i].confirm != NULL;
    int id = id_of(arg, ITEMS[i].action);
    CTUI_WM_MENU_NODE *node =
        ctui_wm_menu_node_add(root, confirm ? (*next_id)++ : id);

    node->label = strdup(ITEMS[i].label);
    if (confirm) {
      node->submenu = 1;
      ctui_wm_menu_node_add(node, id)->label = strdup(ITEMS[i].confirm);
    }
  }
}

int ctui_wm_super_session_run(SUPER *super, const char *action) {
  for (int i = 1; i < ITEM_COUNT; i++) {
    if (strcmp(action, ITEMS[i].action) == 0) {
      run(super, i);
      return 0;
    }
  }

  return -1;
}

/* the session menu's ids are the items' */
static int item_id(void *arg, const char *action) {
  (void)arg;
  for (int i = 1; i < ITEM_COUNT; i++) {
    if (strcmp(action, ITEMS[i].action) == 0) {
      return i;
    }
  }

  return 0;
}

static void menu(SUPER *super, const char *output) {
  static const char KEY[] = "session";
  /* pressed again: closes it, whether the popup's focus-out got here
   * first or not */
  if (super->menu.open && strcmp(super->menu.key, KEY) == 0) {
    ctui_wm_menu_close(&super->menu);
    return;
  }

  if (strcmp(super->menu_closed_key, KEY) == 0 &&
      ctui_wm_super_now_ms() - super->menu_closed_at < 500) {
    return;
  }

  super->menu.changed = ctui_wm_super_menu_changed;
  super->menu.userdata = super;
  super->menu_center = 1;
  snprintf(super->menu_screen, sizeof super->menu_screen, "%s", output);
  super->menu_not_before = 0;
  CTUI_WM_MENU_NODE *root =
      ctui_wm_menu_open_local(&super->menu, KEY, "Session");

  super->menu.clicked = clicked;
  super->menu.up = 0;
  super->menu.anchor_y = 0;
  super->menu.cell_h = 0; /* not known: the popup doesn't move itself */
  int next = SESSION_SUB;

  ctui_wm_super_session_nodes(root, item_id, NULL, &next);
  ctui_wm_menu_loaded(&super->menu);
}

void ctui_wm_super_session_command(SUPER *super, int client,
                                   const CTUI_JSON *msg) {
  (void)client;
  const char *action = ctui_json_str(ctui_json_get(msg, "action"), "menu");

  if (strcmp(action, "menu") == 0) {
    const char *output = ctui_json_str(ctui_json_get(msg, "output"), "");
    menu(super, *output                       ? output
                : super->cfg->launcher.screen ? super->cfg->launcher.screen
                                              : "");
    return;
  }

  if (ctui_wm_super_session_run(super, action) != 0) {
    ctui_logf(E_WRN, "[CTUI_WM:SESSION] - unknown action %s\n", action);
  }
}
