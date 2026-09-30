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

void ctui_wm_super_start_free(CTUI_WM_START *s) {
  for (int i = 0; i < s->count; i++) {
    free(s->entries[i].arg);
    free(s->entries[i].name);
  }
  free(s->entries);
  *s = (CTUI_WM_START){0};
}

/* an action: its menu id */
static int entry(BUILD *b, CTUI_WM_START_KIND kind, const char *arg,
                 const char *name) {
  CTUI_WM_START *s = b->out;
  s->entries = realloc(s->entries, (size_t)(s->count + 1) * sizeof *s->entries);
  s->entries[s->count] = (CTUI_WM_START_ENTRY){
      .kind = kind, .arg = strdup(arg), .name = strdup(name ? name : arg)};
  return ++s->count;
}

static CTUI_WM_MENU_NODE *item(CTUI_WM_MENU_NODE *root, int id,
                               const char *label, const char *icon) {
  CTUI_WM_MENU_NODE *n = ctui_wm_menu_node_add(root, id);
  n->label = strdup(label);
  if (icon && *icon) {
    n->icon_name = strdup(icon);
  }
  return n;
}

/* a separator, unless it would lead, follow another or end the menu (the
 * end is trimmed after) */
static void separator(BUILD *b, CTUI_WM_MENU_NODE *root) {
  if (root->count && !root->children[root->count - 1].separator) {
    ctui_wm_menu_node_add(root, b->next_id++)->separator = 1;
  }
}

/* whether root already starts app id */
static int listed(const BUILD *b, const char *id) {
  for (int i = 0; i < b->out->count; i++) {
    if (b->out->entries[i].kind == CTUI_WM_START_APP &&
        strcmp(b->out->entries[i].arg, id) == 0) {
      return 1;
    }
  }
  return 0;
}

static void app_item(BUILD *b, CTUI_WM_MENU_NODE *root,
                     const CTUI_WM_APP *app) {
  item(root, entry(b, CTUI_WM_START_APP, app->id, app->name), app->name,
       app->icon);
}

/* the most launched first, the latest among equals */
static int by_use(const void *x, const void *y) {
  const CTUI_WM_HIST *a = *(const CTUI_WM_HIST *const *)x;
  const CTUI_WM_HIST *b = *(const CTUI_WM_HIST *const *)y;
  if (a->count != b->count) {
    return b->count - a->count;
  }
  return (b->last > a->last) - (b->last < a->last);
}

static void frequent(BUILD *b, CTUI_WM_MENU_NODE *root) {
  if (!b->hist_count) {
    return;
  }
  const CTUI_WM_HIST **order = malloc((size_t)b->hist_count * sizeof *order);
  for (int i = 0; i < b->hist_count; i++) {
    order[i] = &b->hist[i];
  }
  qsort(order, (size_t)b->hist_count, sizeof *order, by_use);
  for (int i = 0, shown = 0; i < b->hist_count && shown < FREQUENT; i++) {
    const CTUI_WM_HIST *h = order[i];
    if (h->app) {
      const CTUI_WM_APP *app = ctui_wm_apps_find(b->apps, h->key);
      if (!app || listed(b, app->id)) {
        continue; /* uninstalled since, or in the menu already */
      }
      app_item(b, root, app);
    } else {
      item(root, entry(b, CTUI_WM_START_LINE, h->key, NULL), h->key, NULL);
    }
    shown++;
  }
  free(order);
}

static int session_id(void *arg, const char *action) {
  return entry(arg, CTUI_WM_START_SESSION, action, NULL);
}

static int items(BUILD *b, const CTUI_WM_JSON *list, CTUI_WM_MENU_NODE *root,
                 int depth);

/* one entry of "items": a word or an object */
static int one(BUILD *b, const CTUI_WM_JSON *v, CTUI_WM_MENU_NODE *root,
               int depth) {
  if (v->type == CTUI_WM_JSON_STRING) {
    const char *w = v->string;
    if (strcmp(w, "ctui-apps") == 0) {
      for (size_t i = 0; i < sizeof CTUI_APPS / sizeof *CTUI_APPS; i++) {
        const CTUI_WM_APP *app = ctui_wm_apps_find(b->apps, CTUI_APPS[i]);
        if (app && !listed(b, app->id)) {
          app_item(b, root, app);
        }
      }
    } else if (strcmp(w, "frequent") == 0) {
      frequent(b, root);
    } else if (strcmp(w, "run") == 0) {
      if (b->launcher) {
        item(root, entry(b, CTUI_WM_START_RUN, "run", "Run…"), "Run…", NULL);
      }
    } else if (strcmp(w, "session") == 0) {
      ctui_wm_super_session_nodes(root, session_id, b, &b->next_id);
    } else if (strcmp(w, "-") == 0) {
      separator(b, root);
    } else {
      snprintf(b->err, b->err_cap,
               "start: no item \"%s\" (ctui-apps, frequent, run, session, "
               "\"-\", or an object)",
               w);
      return -1;
    }
    return 0;
  }
  if (v->type != CTUI_WM_JSON_OBJECT) {
    snprintf(b->err, b->err_cap,
             "start: an item is a word or an object ({\"app\"}, {\"name\", "
             "\"exec\"}, {\"name\", \"items\"})");
    return -1;
  }
  const CTUI_WM_JSON *app = ctui_wm_json_get(v, "app");
  const CTUI_WM_JSON *name = ctui_wm_json_get(v, "name");
  const CTUI_WM_JSON *exec = ctui_wm_json_get(v, "exec");
  const CTUI_WM_JSON *icon = ctui_wm_json_get(v, "icon");
  const CTUI_WM_JSON *sub = ctui_wm_json_get(v, "items");
  for (int i = 0; i < v->count; i++) {
    static const char *const keys[] = {"app", "name", "exec", "icon", "items"};
    int known = 0;
    for (size_t k = 0; k < sizeof keys / sizeof *keys; k++) {
      known |= strcmp(v->keys[i], keys[k]) == 0;
    }
    if (!known || v->items[i].type != (strcmp(v->keys[i], "items") == 0
                                           ? CTUI_WM_JSON_ARRAY
                                           : CTUI_WM_JSON_STRING)) {
      snprintf(b->err, b->err_cap,
               "start: \"%s\" in an item isn't one of app, name, exec, icon "
               "(strings) or items (a list)",
               v->keys[i]);
      return -1;
    }
  }
  if (app && !name && !exec && !sub) {
    const CTUI_WM_APP *a = ctui_wm_apps_find(b->apps, app->string);
    if (a) {
      int id = entry(b, CTUI_WM_START_APP, a->id, a->name);
      item(root, id, a->name, icon ? icon->string : a->icon);
    }
    return 0; /* not installed (now): left out */
  }
  if (!app && name && *name->string && exec && !sub) {
    item(root, entry(b, CTUI_WM_START_EXEC, exec->string, name->string),
         name->string, icon ? icon->string : NULL);
    return 0;
  }
  if (!app && name && *name->string && sub && !exec) {
    if (depth >= MAX_DEPTH) {
      snprintf(b->err, b->err_cap, "start: submenus %d deep at most",
               MAX_DEPTH);
      return -1;
    }
    CTUI_WM_MENU_NODE *n =
        item(root, b->next_id++, name->string, icon ? icon->string : NULL);
    n->submenu = 1;
    return items(b, sub, n, depth + 1);
  }
  snprintf(b->err, b->err_cap,
           "start: an item is {\"app\": \"x.desktop\"}, {\"name\", \"exec\"} "
           "or {\"name\", \"items\": [...]}");
  return -1;
}

static int items(BUILD *b, const CTUI_WM_JSON *list, CTUI_WM_MENU_NODE *root,
                 int depth) {
  for (int i = 0; i < list->count; i++) {
    if (one(b, &list->items[i], root, depth) != 0) {
      return -1;
    }
  }
  while (root->count && root->children[root->count - 1].separator) {
    ctui_wm_menu_node_clear(&root->children[--root->count]);
  }
  return 0;
}

int ctui_wm_super_start_build(const CTUI_WM_JSON *start,
                              const CTUI_WM_APPS *apps,
                              const CTUI_WM_HIST *hist, int hist_count,
                              int launcher, CTUI_WM_MENU_NODE *root,
                              CTUI_WM_START *out, char *err, size_t err_cap) {
  static const CTUI_WM_APPS none = {0};
  BUILD b = {.apps = apps ? apps : &none,
             .hist = hist,
             .hist_count = hist ? hist_count : 0,
             .launcher = launcher,
             .out = out,
             .next_id = NODE_IDS,
             .err = err,
             .err_cap = err_cap};
  *out = (CTUI_WM_START){0};
  const CTUI_WM_JSON *list = NULL;
  if (start && start->type != CTUI_WM_JSON_NULL) {
    list = ctui_wm_json_get(start, "items");
    if (start->type != CTUI_WM_JSON_OBJECT ||
        (list && list->type != CTUI_WM_JSON_ARRAY) ||
        (start->count > (list ? 1 : 0))) {
      snprintf(err, err_cap,
               "\"start\" is an object with \"items\": a list of words "
               "(ctui-apps, frequent, run, session, \"-\") and entries");
      return -1;
    }
  }
  int r = 0;
  if (list) {
    r = items(&b, list, root, 0);
  } else {
    for (size_t i = 0; i < sizeof DEFAULT_ITEMS / sizeof *DEFAULT_ITEMS; i++) {
      CTUI_WM_JSON w = {.type = CTUI_WM_JSON_STRING,
                        .string = (char *)DEFAULT_ITEMS[i]};
      one(&b, &w, root, 0);
    }
    CTUI_WM_JSON empty = {.type = CTUI_WM_JSON_ARRAY};
    items(&b, &empty, root, 0); /* trims a trailing separator */
  }
  if (r != 0) {
    ctui_wm_super_start_free(out);
    ctui_wm_menu_node_clear(root);
  }
  return r;
}

/* --- the menu --- */

static void run_entry(SUPER *sv, const CTUI_WM_START_ENTRY *e) {
  ctui_logf(E_INF, "[CTUI_WM:START] - %s\n", e->name);
  switch (e->kind) {
  case CTUI_WM_START_APP:
    ctui_wm_super_launcher_run(sv, "app", e->arg, "", NULL);
    break;
  case CTUI_WM_START_LINE:
    ctui_wm_super_launcher_run(sv, "line", e->arg, "", NULL);
    break;
  case CTUI_WM_START_EXEC: {
    const char *sh = getenv("SHELL");
    const char *argv[] = {sh && *sh ? sh : "/bin/sh", "-c", e->arg, NULL};
    ctui_wm_super_spawn_run(sv, e->name, e->arg, argv);
    break;
  }
  case CTUI_WM_START_RUN:
    if (sv->launcher_on) {
      ctui_wm_super_kbd_popup_toggle(sv, &sv->launch_pop, 1);
    }
    break;
  case CTUI_WM_START_SESSION:
    ctui_wm_super_session_run(sv, e->arg);
    break;
  }
}

static void clicked(CTUI_WM_MENU *m, int id, void *userdata) {
  (void)m;
  SUPER *sv = userdata;
  if (id > 0 && id <= sv->start.count) {
    run_entry(sv, &sv->start.entries[id - 1]);
  }
}

void ctui_wm_super_start_state(SUPER *sv, int client) {
  int open =
      sv->menu.open && sv->menu.key && strcmp(sv->menu.key, "start") == 0;
  if (client < 0 && open == sv->start_open) {
    return;
  }
  sv->start_open = open;
  char msg[48];
  snprintf(msg, sizeof msg, "{\"start\":{\"open\":%s}}",
           open ? "true" : "false");
  if (client < 0) {
    ctui_wm_hub_broadcast(sv->hub, "start", msg);
  } else {
    ctui_wm_hub_send(sv->hub, client, msg);
  }
}

void ctui_wm_super_start_command(SUPER *sv, int client,
                                 const CTUI_WM_JSON *msg) {
  (void)client;
  static const char KEY[] = "start";
  const char *zone = ctui_wm_json_str(ctui_wm_json_get(msg, "zone"), "");
  if (*zone) {
    /* the widget's click: the menu at it */
    ctui_wm_super_menu_click_from(sv, msg);
    if (ctui_wm_super_menu_anchor(sv, KEY) != 0) {
      ctui_wm_super_start_state(sv, -1);
      return;
    }
  } else {
    /* a key: centered on output, like the session menu */
    if (sv->menu.open && strcmp(sv->menu.key, KEY) == 0) {
      ctui_wm_menu_close(&sv->menu);
      ctui_wm_super_start_state(sv, -1);
      return;
    }
    if (strcmp(sv->menu_closed_key, KEY) == 0 &&
        ctui_wm_super_now_ms() - sv->menu_closed_at < 500) {
      return;
    }
    const char *output = ctui_wm_json_str(ctui_wm_json_get(msg, "output"), "");
    sv->menu.changed = ctui_wm_super_menu_changed;
    sv->menu.userdata = sv;
    sv->menu_center = 1;
    snprintf(sv->menu_screen, sizeof sv->menu_screen, "%s",
             *output                    ? output
             : sv->cfg->launcher.screen ? sv->cfg->launcher.screen
                                        : "");
    sv->menu_not_before = 0;
    sv->menu.up = 0;
    sv->menu.anchor_y = 0;
    sv->menu.cell_h = 0;
  }
  /* rescanned: catches new installs, like a launch does */
  ctui_wm_apps_scan(&sv->launcher.apps, NULL);
  ctui_wm_super_start_free(&sv->start);
  CTUI_WM_MENU_NODE *root = ctui_wm_menu_open_local(&sv->menu, KEY, "Start");
  sv->menu.clicked = clicked;
  char err[256];
  if (ctui_wm_super_start_build(sv->cfg->start, &sv->launcher.apps,
                                sv->launcher_on ? sv->launcher.hist : NULL,
                                sv->launcher_on ? sv->launcher.hist_count : 0,
                                sv->launcher_on, root, &sv->start, err,
                                sizeof err) != 0) {
    /* `ctui-wm check` says so too; the default menu instead */
    ctui_logf(E_WRN, "[CTUI_WM:START] - %s\n", err);
    ctui_wm_super_start_build(NULL, &sv->launcher.apps, NULL, 0,
                              sv->launcher_on, root, &sv->start, err,
                              sizeof err);
  }
  ctui_wm_menu_loaded(&sv->menu);
  ctui_wm_super_start_state(sv, -1);
}
