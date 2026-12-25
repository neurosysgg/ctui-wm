/* the start menu (docs/config.md "start"): the start widget's click (or
 * `ctui-wm start`, the river action "start") opens a local menu in the
 * tray menu's popup -- ctui-wm's own apps, the launcher's most used, Run…
 * and the session items -- from the top-level "start" ("items": words and
 * the user's own entries), at the widget or centered on a screen. */
#define _GNU_SOURCE

#include "super/super_internal.h"

#include <stdlib.h>
#include <string.h>

/* the default menu */
static const char *const DEFAULT_ITEMS[] = {"ctui-apps", "-", "frequent",
                                            "run",       "-", "session"};

/* ctui-wm's apps as contrib/ installs them, in the menu's order */
static const char *const CTUI_APPS[] = {
    "ctui-files.desktop", "ctui-settings.desktop", "ctui-git.desktop",
    "ctui-mail.desktop",  "ctui-feeds.desktop",    "ctui-audio.desktop",
    "ctui-vms.desktop",   "ctui-wm-docs.desktop"};

/* the launcher's most used shown under "frequent" */
#define FREQUENT 5
/* submenus in submenus, at most */
#define MAX_DEPTH 4
/* menu ids of separators and submenus: past any entry's */
#define NODE_IDS 100000

typedef struct {
  const CTUI_WM_APPS *apps;
  const CTUI_WM_HIST *hist;
  int hist_count, launcher;
  CTUI_WM_START *out;
  int next_id; /* separators', submenus' */
  char *err;
  size_t err_cap;
} BUILD;

void ctui_wm_super_start_free(CTUI_WM_START *start) {
  for (int i = 0; i < start->count; i++) {
    free(start->entries[i].arg);
    free(start->entries[i].name);
  }

  free(start->entries);
  *start = (CTUI_WM_START){0};
}

/* an action: its menu id */
static int entry(BUILD *build, CTUI_WM_START_KIND kind, const char *arg,
                 const char *name) {
  CTUI_WM_START *start = build->out;
  start->entries = realloc(start->entries,
                           (size_t)(start->count + 1) * sizeof *start->entries);
  start->entries[start->count] = (CTUI_WM_START_ENTRY){
      .kind = kind, .arg = strdup(arg), .name = strdup(name ? name : arg)};

  return ++start->count;
}

static CTUI_WM_MENU_NODE *item(CTUI_WM_MENU_NODE *root, int id,
                               const char *label, const char *icon) {
  CTUI_WM_MENU_NODE *node = ctui_wm_menu_node_add(root, id);
  node->label = strdup(label);

  if (icon && *icon) {
    node->icon_name = strdup(icon);
  }

  return node;
}

/* a separator, unless it would lead, follow another or end the menu (the
 * end is trimmed after) */
static void separator(BUILD *build, CTUI_WM_MENU_NODE *root) {
  if (root->count && !root->children[root->count - 1].separator) {
    ctui_wm_menu_node_add(root, build->next_id++)->separator = 1;
  }
}

/* whether root already starts app id */
static int listed(const BUILD *build, const char *id) {
  for (int i = 0; i < build->out->count; i++) {
    if (build->out->entries[i].kind == CTUI_WM_START_APP &&
        strcmp(build->out->entries[i].arg, id) == 0) {
      return 1;
    }
  }

  return 0;
}

static void app_item(BUILD *build, CTUI_WM_MENU_NODE *root,
                     const CTUI_WM_APP *app) {
  item(root, entry(build, CTUI_WM_START_APP, app->id, app->name), app->name,
       app->icon);
}

/* the most launched first, the latest among equals */
static int by_use(const void *x, const void *y) {
  const CTUI_WM_HIST *a = *(const CTUI_WM_HIST *const *)x;
  const CTUI_WM_HIST *b = *(const CTUI_WM_HIST *const *)y;

  if (a->count != b->count) {
    return b->count - a->count;
  }

  if (a->last != b->last) {
    return (b->last > a->last) - (b->last < a->last);
  }

  return strcmp(a->key, b->key); /* a total order: qsort isn't stable */
}

static void frequent(BUILD *build, CTUI_WM_MENU_NODE *root) {
  if (!build->hist_count) {
    return;
  }

  const CTUI_WM_HIST **order =
      malloc((size_t)build->hist_count * sizeof *order);
  for (int i = 0; i < build->hist_count; i++) {
    order[i] = &build->hist[i];
  }

  qsort(order, (size_t)build->hist_count, sizeof *order, by_use);
  for (int i = 0, shown = 0; i < build->hist_count && shown < FREQUENT; i++) {
    const CTUI_WM_HIST *h = order[i];
    if (h->app) {
      const CTUI_WM_APP *app = ctui_wm_apps_find(build->apps, h->key);
      if (!app || listed(build, app->id)) {
        continue; /* uninstalled since, or in the menu already */
      }

      app_item(build, root, app);
    }

    else {
      item(root, entry(build, CTUI_WM_START_LINE, h->key, NULL), h->key, NULL);
    }

    shown++;
  }

  free(order);
}

static int session_id(void *arg, const char *action) {
  return entry(arg, CTUI_WM_START_SESSION, action, NULL);
}

static int items(BUILD *build, const CTUI_JSON *list, CTUI_WM_MENU_NODE *root,
                 int depth);

/* one entry of "items": a word or an object */
static int one(BUILD *build, const CTUI_JSON *value, CTUI_WM_MENU_NODE *root,
               int depth) {
  if (value->type == CTUI_JSON_STRING) {
    const char *w = value->string;
    if (strcmp(w, "ctui-apps") == 0) {
      for (size_t i = 0; i < sizeof CTUI_APPS / sizeof *CTUI_APPS; i++) {
        const CTUI_WM_APP *app = ctui_wm_apps_find(build->apps, CTUI_APPS[i]);
        if (app && !listed(build, app->id)) {
          app_item(build, root, app);
        }
      }
    }

    else if (strcmp(w, "frequent") == 0) {
      frequent(build, root);
    }

    else if (strcmp(w, "run") == 0) {
      if (build->launcher) {
        item(root, entry(build, CTUI_WM_START_RUN, "run", "Run…"), "Run…",
             NULL);
      }
    }

    else if (strcmp(w, "session") == 0) {
      ctui_wm_super_session_nodes(root, session_id, build, &build->next_id);
    }

    else if (strcmp(w, "-") == 0) {
      separator(build, root);
    }

    else {
      snprintf(build->err, build->err_cap,
               "start: no item \"%s\" (ctui-apps, frequent, run, session, "
               "\"-\", or an object)",
               w);
      return -1;
    }

    return 0;
  }

  if (value->type != CTUI_JSON_OBJECT) {
    snprintf(build->err, build->err_cap,
             "start: an item is a word or an object ({\"app\"}, {\"name\", "
             "\"exec\"}, {\"name\", \"items\"})");
    return -1;
  }

  const CTUI_JSON *app = ctui_json_get(value, "app");
  const CTUI_JSON *name = ctui_json_get(value, "name");
  const CTUI_JSON *exec = ctui_json_get(value, "exec");
  const CTUI_JSON *icon = ctui_json_get(value, "icon");
  const CTUI_JSON *sub = ctui_json_get(value, "items");

  for (int i = 0; i < value->count; i++) {
    static const char *const keys[] = {"app", "name", "exec", "icon", "items"};
    int known = 0;

    for (size_t k = 0; k < sizeof keys / sizeof *keys; k++) {
      known |= strcmp(value->keys[i], keys[k]) == 0;
    }

    if (!known || value->items[i].type != (strcmp(value->keys[i], "items") == 0
                                               ? CTUI_JSON_ARRAY
                                               : CTUI_JSON_STRING)) {
      snprintf(build->err, build->err_cap,
               "start: \"%s\" in an item isn't one of app, name, exec, icon "
               "(strings) or items (a list)",
               value->keys[i]);
      return -1;
    }
  }

  if (app && !name && !exec && !sub) {
    const CTUI_WM_APP *found_app = ctui_wm_apps_find(build->apps, app->string);
    if (found_app) {
      int id = entry(build, CTUI_WM_START_APP, found_app->id, found_app->name);
      item(root, id, found_app->name, icon ? icon->string : found_app->icon);
    }

    return 0; /* not installed (now): left out */
  }

  if (!app && name && *name->string && exec && !sub) {
    item(root, entry(build, CTUI_WM_START_EXEC, exec->string, name->string),
         name->string, icon ? icon->string : NULL);
    return 0;
  }

  if (!app && name && *name->string && sub && !exec) {
    if (depth >= MAX_DEPTH) {
      snprintf(build->err, build->err_cap, "start: submenus %d deep at most",
               MAX_DEPTH);
      return -1;
    }

    CTUI_WM_MENU_NODE *node =
        item(root, build->next_id++, name->string, icon ? icon->string : NULL);
    node->submenu = 1;
    return items(build, sub, node, depth + 1);
  }

  snprintf(build->err, build->err_cap,
           "start: an item is {\"app\": \"x.desktop\"}, {\"name\", \"exec\"} "
           "or {\"name\", \"items\": [...]}");
  return -1;
}

static int items(BUILD *build, const CTUI_JSON *list, CTUI_WM_MENU_NODE *root,
                 int depth) {
  for (int i = 0; i < list->count; i++) {
    if (one(build, &list->items[i], root, depth) != 0) {
      return -1;
    }
  }

  while (root->count && root->children[root->count - 1].separator) {
    ctui_wm_menu_node_clear(&root->children[--root->count]);
  }

  return 0;
}

int ctui_wm_super_start_build(const CTUI_JSON *start, const CTUI_WM_APPS *apps,
                              const CTUI_WM_HIST *hist, int hist_count,
                              int launcher, CTUI_WM_MENU_NODE *root,
                              CTUI_WM_START *out, char *err, size_t err_cap) {
  static const CTUI_WM_APPS none = {0};
  BUILD build = {.apps = apps ? apps : &none,
                 .hist = hist,
                 .hist_count = hist ? hist_count : 0,
                 .launcher = launcher,
                 .out = out,
                 .next_id = NODE_IDS,
                 .err = err,
                 .err_cap = err_cap};
  *out = (CTUI_WM_START){0};
  const CTUI_JSON *list = NULL;

  if (start && start->type != CTUI_JSON_NULL) {
    list = ctui_json_get(start, "items");
    if (start->type != CTUI_JSON_OBJECT ||
        (list && list->type != CTUI_JSON_ARRAY) ||
        (start->count > (list ? 1 : 0))) {
      snprintf(err, err_cap,
               "\"start\" is an object with \"items\": a list of words "
               "(ctui-apps, frequent, run, session, \"-\") and entries");
      return -1;
    }
  }

  int running_at = 0;
  if (list) {
    running_at = items(&build, list, root, 0);
  }

  else {
    for (size_t i = 0; i < sizeof DEFAULT_ITEMS / sizeof *DEFAULT_ITEMS; i++) {
      CTUI_JSON w = {.type = CTUI_JSON_STRING,
                     .string = (char *)DEFAULT_ITEMS[i]};
      one(&build, &w, root, 0);
    }

    CTUI_JSON empty = {.type = CTUI_JSON_ARRAY};
    items(&build, &empty, root, 0); /* trims a trailing separator */
  }

  if (running_at != 0) {
    ctui_wm_super_start_free(out);
    ctui_wm_menu_node_clear(root);
  }

  return running_at;
}

/* --- the menu --- */

static void run_entry(SUPER *super, const CTUI_WM_START_ENTRY *start_entry) {
  ctui_logf(E_INF, "[CTUI_WM:START] - %s\n", start_entry->name);
  switch (start_entry->kind) {
  case CTUI_WM_START_APP:
    ctui_wm_super_launcher_run(super, "app", start_entry->arg, "", NULL);
    break;
  case CTUI_WM_START_LINE:
    ctui_wm_super_launcher_run(super, "line", start_entry->arg, "", NULL);
    break;
  case CTUI_WM_START_EXEC: {
    const char *value = getenv("SHELL");
    const char *argv[] = {value && *value ? value : "/bin/sh", "-c",
                          start_entry->arg, NULL};

    ctui_wm_super_spawn_run(super, start_entry->name, start_entry->arg, argv);
    break;
  }

  case CTUI_WM_START_RUN:
    if (super->launcher_on) {
      ctui_wm_super_kbd_popup_toggle(super, &super->launch_pop, 1);
    }

    break;
  case CTUI_WM_START_SESSION:
    ctui_wm_super_session_run(super, start_entry->arg);
    break;
  }
}

static void clicked(CTUI_WM_MENU *menu, int id, void *userdata) {
  (void)menu;
  SUPER *super = userdata;

  if (id > 0 && id <= super->start.count) {
    run_entry(super, &super->start.entries[id - 1]);
  }
}

void ctui_wm_super_start_state(SUPER *super, int client) {
  int open = super->menu.open && super->menu.key &&
             strcmp(super->menu.key, "start") == 0;
  if (client < 0 && open == super->start_open) {
    return;
  }

  super->start_open = open;
  char msg[48];

  snprintf(msg, sizeof msg, "{\"start\":{\"open\":%s}}",
           open ? "true" : "false");
  if (client < 0) {
    ctui_wm_hub_broadcast(super->hub, "start", msg);
  }

  else {
    ctui_wm_hub_send(super->hub, client, msg);
  }
}

void ctui_wm_super_start_command(SUPER *super, int client,
                                 const CTUI_JSON *msg) {
  (void)client;
  static const char KEY[] = "start";
  const char *zone = ctui_json_str(ctui_json_get(msg, "zone"), "");

  if (*zone) {
    /* the widget's click: the menu at it */
    ctui_wm_super_menu_click_from(super, msg);
    if (ctui_wm_super_menu_anchor(super, KEY) != 0) {
      ctui_wm_super_start_state(super, -1);
      return;
    }
  }

  else {
    /* a key: centered on output, like the session menu */
    if (super->menu.open && strcmp(super->menu.key, KEY) == 0) {
      ctui_wm_menu_close(&super->menu);
      ctui_wm_super_start_state(super, -1);
      return;
    }

    if (strcmp(super->menu_closed_key, KEY) == 0 &&
        ctui_wm_super_now_ms() - super->menu_closed_at < 500) {
      return;
    }

    const char *output = ctui_json_str(ctui_json_get(msg, "output"), "");
    super->menu.changed = ctui_wm_super_menu_changed;
    super->menu.userdata = super;
    super->menu_center = 1;
    snprintf(super->menu_screen, sizeof super->menu_screen, "%s",
             *output                       ? output
             : super->cfg->launcher.screen ? super->cfg->launcher.screen
                                           : "");
    super->menu_not_before = 0;
    super->menu.up = 0;
    super->menu.anchor_y = 0;
    super->menu.cell_h = 0;
  }

  /* rescanned: catches new installs, like a launch does */
  ctui_wm_apps_scan(&super->launcher.apps, NULL);
  ctui_wm_super_start_free(&super->start);
  CTUI_WM_MENU_NODE *root = ctui_wm_menu_open_local(&super->menu, KEY, "Start");
  super->menu.clicked = clicked;
  char err[256];

  if (ctui_wm_super_start_build(
          super->cfg->start, &super->launcher.apps,
          super->launcher_on ? super->launcher.hist : NULL,
          super->launcher_on ? super->launcher.hist_count : 0,
          super->launcher_on, root, &super->start, err, sizeof err) != 0) {
    /* `ctui-wm check` says so too; the default menu instead */
    ctui_logf(E_WRN, "[CTUI_WM:START] - %s\n", err);
    ctui_wm_super_start_build(NULL, &super->launcher.apps, NULL, 0,
                              super->launcher_on, root, &super->start, err,
                              sizeof err);
  }

  ctui_wm_menu_loaded(&super->menu);
  ctui_wm_super_start_state(super, -1);
}
