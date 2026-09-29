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

static void run_sh(SUPER *sv, const char *name, const char *line) {
  const char *argv[] = {"/bin/sh", "-c", line, NULL};
  ctui_wm_super_spawn_run(sv, name, line, argv);
}

static void lock(SUPER *sv) {
  /* "idle"'s locker, so its lock-before-sleep knows about this one */
  if (sv->idle_on && ctui_wm_idle_lock(&sv->idle) == 0) {
    return;
  }
  char config[4200];
  snprintf(config, sizeof config, "--config=%s", sv->config_path);
  const char *argv[] = {sv->self_exe, "lock", config, NULL};
  ctui_wm_super_spawn_run(sv, "Lock screen", "ctui-wm", argv);
}

static void logout(SUPER *sv) {
  if (ctui_wm_hub_count(sv->hub, "wm") > 0) {
    ctui_wm_hub_broadcast(sv->hub, "wm", "{\"wm\":\"exit\"}"); /* river */
    return;
  }
  const char *desktop = getenv("XDG_CURRENT_DESKTOP");
  if (desktop && strstr(desktop, "KDE")) {
    /* ksmserver: stops the whole session before the login screen (a bare
     * terminate-session can leave KWin behind, docs/troubleshooting.md) */
    run_sh(sv, "Log out",
           "busctl --user call org.kde.Shutdown /Shutdown org.kde.Shutdown "
           "logout");
    return;
  }
  run_sh(sv, "Log out", "loginctl terminate-session \"$XDG_SESSION_ID\"");
}

static void run(SUPER *sv, int item) {
  ctui_logf(E_INF, "[CTUI_WM:SESSION] - %s\n", ITEMS[item].action);
  switch (item) {
  case SESSION_LOCK:
    lock(sv);
    break;
  case SESSION_SUSPEND:
    run_sh(sv, "Suspend", "systemctl suspend");
    break;
  case SESSION_LOGOUT:
    logout(sv);
    break;
  case SESSION_REBOOT:
    run_sh(sv, "Reboot", "systemctl reboot");
    break;
  case SESSION_POWEROFF:
    run_sh(sv, "Power off", "systemctl poweroff");
    break;
  }
}

static void clicked(CTUI_WM_MENU *m, int id, void *userdata) {
  (void)m;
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
    CTUI_WM_MENU_NODE *n =
        ctui_wm_menu_node_add(root, confirm ? (*next_id)++ : id);
    n->label = strdup(ITEMS[i].label);
    if (confirm) {
      n->submenu = 1;
      ctui_wm_menu_node_add(n, id)->label = strdup(ITEMS[i].confirm);
    }
  }
}

int ctui_wm_super_session_run(SUPER *sv, const char *action) {
  for (int i = 1; i < ITEM_COUNT; i++) {
    if (strcmp(action, ITEMS[i].action) == 0) {
      run(sv, i);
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

static void menu(SUPER *sv, const char *output) {
  static const char KEY[] = "session";
  /* pressed again: closes it, whether the popup's focus-out got here
   * first or not */
  if (sv->menu.open && strcmp(sv->menu.key, KEY) == 0) {
    ctui_wm_menu_close(&sv->menu);
    return;
  }
  if (strcmp(sv->menu_closed_key, KEY) == 0 &&
      ctui_wm_super_now_ms() - sv->menu_closed_at < 500) {
    return;
  }
  sv->menu.changed = ctui_wm_super_menu_changed;
  sv->menu.userdata = sv;
  sv->menu_center = 1;
  snprintf(sv->menu_screen, sizeof sv->menu_screen, "%s", output);
  sv->menu_not_before = 0;
  CTUI_WM_MENU_NODE *root = ctui_wm_menu_open_local(&sv->menu, KEY, "Session");
  sv->menu.clicked = clicked;
  sv->menu.up = 0;
  sv->menu.anchor_y = 0;
  sv->menu.cell_h = 0; /* not known: the popup doesn't move itself */
  int next = SESSION_SUB;
  ctui_wm_super_session_nodes(root, item_id, NULL, &next);
  ctui_wm_menu_loaded(&sv->menu);
}

void ctui_wm_super_session_command(SUPER *sv, int client,
                                   const CTUI_WM_JSON *msg) {
  (void)client;
  const char *action =
      ctui_wm_json_str(ctui_wm_json_get(msg, "action"), "menu");
  if (strcmp(action, "menu") == 0) {
    const char *output = ctui_wm_json_str(ctui_wm_json_get(msg, "output"), "");
    menu(sv, *output                    ? output
             : sv->cfg->launcher.screen ? sv->cfg->launcher.screen
                                        : "");
    return;
  }
  if (ctui_wm_super_session_run(sv, action) != 0) {
    ctui_logf(E_WRN, "[CTUI_WM:SESSION] - unknown action %s\n", action);
  }
}
