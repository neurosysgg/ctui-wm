/* the launcher: running things, placing their windows, pinned apps */
#define _GNU_SOURCE

#include "super/super_internal.h"

#include "base/jsonedit.h"

#include <signal.h>
#include <sys/stat.h>
#include <time.h>

/* how long a launch has to show its window */
#define CTUI_WM_PLACE_MS 20000

/* --- the launcher --- */

void ctui_wm_super_launcher_send(SUPER *super, int client) {
  CTUI_BUF buf = {0};
  ctui_buf_add(&buf, "{\"launcher\":", 12);
  ctui_wm_launcher_hist_json(&super->launcher, &buf);
  ctui_buf_add(&buf, "}", 1);
  ctui_wm_hub_send(super->hub, client, buf.s);
  free(buf.s);
}

/* starts/stops the launcher to match the config */
void ctui_wm_super_launcher_apply(SUPER *super) {
  const CTUI_WM_LAUNCHER_CFG *config = &super->cfg->launcher;
  if (config->enabled && !super->launcher_on) {
    ctui_wm_launcher_init(&super->launcher);
    snprintf(super->launcher_path, sizeof super->launcher_path,
             "%s/launcher.json", super->state_dir);
    super->launcher.hist_max = config->history;
    ctui_wm_launcher_hist_read(&super->launcher, super->launcher_path);
    super->launcher_on = 1;
  }

  else if (!config->enabled && super->launcher_on) {
    ctui_wm_launcher_free(&super->launcher);
    super->launcher_on = 0;
  }

  if (super->launcher_on) {
    super->launcher.hist_max = config->history;
    /* for the pinned apps: a reload is also how a new pin gets its app */
    ctui_wm_apps_scan(&super->launcher.apps, NULL);
    super->windows_dirty = super->windows_on;
  }
}

const CHILD *ctui_wm_super_terminal_zone(const SUPER *super) {
  const char *want = super->cfg->launcher.zone;
  for (int i = 0; i < super->child_count; i++) {
    const CHILD *child = &super->children[i];
    char name[130];

    snprintf(name, sizeof name, "%s/%s", child->screen, child->zone);
    if (child->cfg->terminal && child->cfg->ctui) {
      continue; /* ctui-term: no kitty to open tabs in */
    }

    if (want ? strcmp(want, name) == 0 : child->cfg->terminal) {
      return child->parked ? NULL : child;
    }
  }

  return NULL;
}

const CHILD *ctui_wm_super_terminal_any(const SUPER *super) {
  const CHILD *child = ctui_wm_super_terminal_zone(super);
  const char *want = super->cfg->launcher.zone;

  for (int i = 0; !child && i < super->child_count; i++) {
    const CHILD *term = &super->children[i];
    char name[130];

    snprintf(name, sizeof name, "%s/%s", term->screen, term->zone);
    if (term->cfg->terminal && term->cfg->ctui && !term->parked &&
        (!want || strcmp(want, name) == 0)) {
      child = term;
    }
  }

  return child;
}

/* a ctui-term zone's new tab: its `launch` verb (docs/term.md) */
static int term_tab(const CHILD *z, const char *cwd, const char *line) {
  line = line ? line : "";
  if (strchr(cwd, '\n') || strchr(cwd, '\t') || strchr(line, '\n')) {
    ctui_log(E_WRN, "[CTUI_WM:LAUNCHER] - a line or folder ctui-term's "
                    "launch can't carry\n");
    return -1;
  }

  CTUI_BUF buf = {0};
  ctui_buf_printf(&buf, "launch %s\t%s", cwd, line);
  int rc = ctui_wm_super_term_send(z, buf.s);

  free(buf.s);
  return rc;
}

/* opens a tab in the terminal zone running line, in cwd (NULL: home) */
static void launcher_tab(SUPER *super, const char *cwd, const char *line) {
  const CHILD *z = ctui_wm_super_terminal_any(super);
  if (!z || z->pid <= 0) {
    ctui_log(E_WRN, "[CTUI_WM:LAUNCHER] - no running terminal zone for a "
                    "tab\n");
    return;
  }

  if (!cwd) {
    cwd = super->launcher_on ? super->launcher.home : getenv("HOME");
  }

  if (z->cfg->ctui) {
    int rc = term_tab(z, cwd ? cwd : "", line);
    ctui_logf(rc == 0 ? E_INF : E_WRN,
              "[CTUI_WM:LAUNCHER] - tab in %s/%s for \"%s\": %s @ tick %d\n",
              z->screen, z->zone, line, rc == 0 ? "ok" : "failed",
              ctui_tick_advance());

    if (rc == 0) {
      char name[130];
      snprintf(name, sizeof name, "%s/%s", z->screen, z->zone);
      ctui_wm_super_zone_focus_later(super, name, CTUI_WM_SUPER_REFOCUS_MS);
    }

    return;
  }

  CTUI_WM_KITTY kitty = {0};
  snprintf(kitty.path, sizeof kitty.path, "%s",
           ctui_wm_zone_socket(z->screen, z->zone));
  CTUI_WM_MUX mux;

  if (ctui_wm_mux_load(&mux, &kitty) != 0) {
    ctui_logf(E_WRN, "[CTUI_WM:LAUNCHER] - can't read %s/%s's tabs\n",
              z->screen, z->zone);
    return;
  }

  int rc = ctui_wm_mux_new_tab(&kitty, &mux, cwd, line);
  ctui_logf(rc == 0 ? E_INF : E_WRN,
            "[CTUI_WM:LAUNCHER] - tab in %s/%s for \"%s\": %s @ tick %d\n",
            z->screen, z->zone, line, rc == 0 ? "ok" : "failed",
            ctui_tick_advance());
  ctui_wm_mux_free(&mux);

  /* the new tab has the keyboard: kitty focuses it, but under river the
   * zone itself only gets the keyboard back from us once the launcher's
   * popup is gone (none has it after a focused popup unmaps) */
  if (rc == 0) {
    char name[130];
    snprintf(name, sizeof name, "%s/%s", z->screen, z->zone);
    ctui_wm_super_zone_focus_later(super, name, CTUI_WM_SUPER_REFOCUS_MS);
  }
}

/* argv as one shell line, every word single-quoted; a quote or a
 * backslash steps outside the quotes (`'\''`, `'\\'`), which reads the
 * same in POSIX shells and fish (fish escapes both inside '...') */
static void quote_argv(char *const *argv, CTUI_BUF *buf) {
  for (int i = 0; argv[i]; i++) {
    ctui_buf_add(buf, i ? " '" : "'", i ? 2 : 1);
    for (const char *cur = argv[i]; *cur; cur++) {
      if (*cur == '\\') {
        ctui_buf_add(buf, "'\\\\'", 4);
      }

      else if (*cur == '\'') {
        ctui_buf_add(buf, "'\\''", 4);
      }

      else {
        ctui_buf_add(buf, cur, 1);
      }
    }

    ctui_buf_add(buf, "'", 1);
  }
}

static void place_add(SUPER *super, pid_t pid, const char *app) {
  if (!super->windows_on) {
    ctui_log(E_WRN, "[CTUI_WM:LAUNCHER] - ctrl+Enter needs the window list "
                    "(a top-level \"windows\" object)\n");
    return;
  }

  if (super->place_count == CTUI_WM_MAX_PLACES) {
    free(super->places[0].app);
    memmove(super->places, super->places + 1,
            (CTUI_WM_MAX_PLACES - 1) * sizeof *super->places);
    super->place_count--;
  }

  super->places[super->place_count++] =
      (PLACE){.pid = pid,
              .app = app ? strdup(app) : NULL,
              .seq = super->windows.next_seq,
              .until = ctui_wm_super_now_ms() + CTUI_WM_PLACE_MS};
}

/* pid is ancestor or one of its descendants (a few levels up /proc) */
static int descends_from(pid_t pid, pid_t ancestor) {
  for (int depth = 0; pid > 1 && depth < 8; depth++) {
    if (pid == ancestor) {
      return 1;
    }

    char path[64];
    char buf[512];
    snprintf(path, sizeof path, "/proc/%d/stat", (int)pid);
    FILE *file = fopen(path, "r");

    if (!file) {
      return 0;
    }

    size_t got = fread(buf, 1, sizeof buf - 1, file);
    fclose(file);
    buf[got] = '\0';
    /* "pid (comm) state ppid ...", comm may hold anything but ')' last */
    char *real_path = strrchr(buf, ')');
    int ppid;

    if (!real_path || sscanf(real_path + 1, " %*c %d", &ppid) != 1) {
      return 0;
    }

    pid = ppid;
  }

  return 0;
}

/* moves windows that arrived for a pending ctrl+Enter into the zone */
void ctui_wm_super_place_check(SUPER *super) {
  long now = ctui_wm_super_now_ms();
  const CHILD *z =
      super->place_count ? ctui_wm_super_terminal_any(super) : NULL;

  for (int i = 0; i < super->place_count; i++) {
    PLACE *place = &super->places[i];
    const CTUI_WM_WINDOW *hit = NULL;
    const CTUI_WM_APP *app =
        place->app && super->launcher_on
            ? ctui_wm_apps_find(&super->launcher.apps, place->app)
            : NULL;

    for (int k = 0; z && !hit && k < super->windows.count; k++) {
      const CTUI_WM_WINDOW *w = &super->windows.windows[k];
      /* no pid (the wlr backend) and no app to go by: the first window
       * that shows up after the launch is the best guess there is */
      if (w->seq >= place->seq &&
          ((w->pid > 0 && place->pid > 0 &&
            descends_from(w->pid, place->pid)) ||
           (app && ctui_wm_apps_owns(app, w->app, w->cls)) ||
           (w->pid <= 0 && !app))) {
        hit = w;
      }
    }

    if (hit) {
      ctui_wm_windows_place(&super->windows, hit->id, z->screen, z->rect.x,
                            z->rect.y, z->rect.w, z->rect.h);
    }

    else if (z && now < place->until) {
      continue;
    }

    else {
      ctui_logf(E_WRN,
                "[CTUI_WM:LAUNCHER] - no window to place for pid %d "
                "(%s)\n",
                (int)place->pid, z ? "timed out" : "no terminal zone");
    }

    free(place->app);
    memmove(place, place + 1,
            (size_t)(super->place_count - i - 1) * sizeof *place);
    super->place_count--;
    i--;
  }
}

/* under `ctui-wm run`, so a launch that fails right away says so, and
 * lives in a systemd scope named after app rather than ours */
pid_t ctui_wm_super_spawn_run(SUPER *super, const char *name, const char *app,
                              const char *const *argv) {
  int count = 0;
  while (argv[count]) {
    count++;
  }

  const char **args = malloc((size_t)(count + 6) * sizeof *args);
  char name_arg[512];
  char app_arg[256];
  snprintf(name_arg, sizeof name_arg, "--name=%s", name);
  /* a command line's first word, without its directory */
  size_t len = strcspn(app, " \t");
  const char *base = app;

  for (size_t i = 0; i < len; i++) {
    if (app[i] == '/') {
      base = app + i + 1;
    }
  }

  snprintf(app_arg, sizeof app_arg, "--app=%.*s",
           (int)(len - (size_t)(base - app)), base);
  args[0] = super->self_exe;
  args[1] = "run";
  args[2] = name_arg;
  args[3] = app_arg;
  args[4] = "--";
  memcpy(args + 5, argv, (size_t)(count + 1) * sizeof *args);
  pid_t pid = ctui_wm_super_spawn_detached(args);

  free(args);
  return pid;
}

/* app's Exec (action -1) or its desktop action; in a terminal-zone tab
 * for a terminal app or tab, placed into the main zone with place */
static int run_app(SUPER *super, const CTUI_WM_APP *app, int action, int tab,
                   int place) {
  char **argv = action < 0 ? ctui_wm_apps_argv(app)
                           : ctui_wm_apps_action_argv(app, action);
  if (!argv) {
    return -1;
  }

  if (app->terminal || tab) {
    CTUI_BUF line = {0};
    quote_argv(argv, &line);
    launcher_tab(super, NULL, line.s);
    free(line.s);
  }

  else {
    pid_t pid = ctui_wm_super_spawn_run(
        super, action < 0 ? app->name : app->actions[action].name, app->id,
        (const char *const *)argv);
    if (pid > 0 && place) {
      place_add(super, pid, app->id);
    }
  }

  ctui_wm_apps_argv_free(argv);
  return 0;
}

/* target (a path or a URL) with its default app (mime.h), as a pinned
 * app is started */
static void launcher_open(SUPER *super, const char *target) {
  ctui_wm_apps_scan(&super->launcher.apps, NULL);
  const CTUI_WM_APP *app = NULL;
  char **argv = ctui_wm_mime_open_argv(&super->launcher.apps, target, &app);

  if (!argv) {
    ctui_logf(E_WRN, "[CTUI_WM:LAUNCHER] - can't open \"%s\"\n", target);
  }

  else if (app && app->terminal) {
    CTUI_BUF line = {0};
    quote_argv(argv, &line);
    launcher_tab(super, NULL, line.s);
    free(line.s);
  }

  else {
    ctui_wm_super_spawn_run(super, target, app ? app->id : "xdg-open",
                            (const char *const *)argv);
  }

  ctui_wm_apps_argv_free(argv);
}

/* {"cmd":"launcher","action":"run","kind":"app"|"line"|"open"|"search",
 * "arg","mode":""|"tab"|"place"} from the popup (or a pinned app's click);
 * a search's arg is its URL, and line (`!gh ctui`) what the history keeps */
void ctui_wm_super_launcher_run(SUPER *super, const char *kind, const char *arg,
                                const char *mode, const char *line) {
  int tab = strcmp(mode, "tab") == 0;
  int place = strcmp(mode, "place") == 0;
  long now = (long)time(NULL);

  if (strcmp(kind, "app") == 0) {
    /* rescanned each time: it's ~20 ms, and catches new installs */
    ctui_wm_apps_scan(&super->launcher.apps, NULL);
    const CTUI_WM_APP *app = ctui_wm_apps_find(&super->launcher.apps, arg);

    if (!app || run_app(super, app, -1, tab, place) != 0) {
      ctui_logf(E_WRN, "[CTUI_WM:LAUNCHER] - can't start app \"%s\"\n", arg);
      return;
    }

    ctui_wm_launcher_hist_add(&super->launcher, 1, app->id, now);
  }

  else if (strcmp(kind, "line") == 0 && *arg) {
    ctui_wm_launcher_hist_add(&super->launcher, 0, arg, now);
    if (tab) {
      launcher_tab(super, NULL, arg);
    }

    else {
      const char *value = getenv("SHELL");
      const char *argv[] = {value && *value ? value : "/bin/sh", "-c", arg,
                            NULL};
      pid_t pid = ctui_wm_super_spawn_run(super, arg, arg, argv);

      if (pid > 0 && place) {
        place_add(super, pid, NULL);
      }
    }
  }

  else if (strcmp(kind, "open") == 0 && *arg) {
    struct stat file_info;
    if (tab && arg[0] == '/' && stat(arg, &file_info) == 0 &&
        S_ISDIR(file_info.st_mode)) {
      launcher_tab(super, arg, NULL); /* a folder: a shell there */
    }

    else {
      launcher_open(super, arg);
    }

    return;
  }

  else if (strcmp(kind, "search") == 0 && line && *line) {
    /* only the web: a site's template comes from a file anyone may have
     * pasted into */
    if (strncmp(arg, "https://", 8) != 0 && strncmp(arg, "http://", 7) != 0) {
      ctui_logf(E_WRN,
                "[CTUI_WM:LAUNCHER] - a search opens http(s) only, not "
                "\"%s\"\n",
                arg);
      return;
    }

    ctui_wm_launcher_hist_add(&super->launcher, 0, line, now);
    launcher_open(super, arg);
  }

  else {
    return;
  }

  if (super->launcher_on && ctui_wm_launcher_hist_write(
                                &super->launcher, super->launcher_path) != 0) {
    ctui_logf(E_WRN, "[CTUI_WM:LAUNCHER] - can't write %s\n",
              super->launcher_path);
  }
}

/* the popup's icons found since the last time:
 * {"launcher_icons":{"<Icon= name>":"<png>",...}} */
void ctui_wm_super_launcher_icons_send(SUPER *super) {
  CTUI_BUF buf = {0};
  ctui_buf_add(&buf, "{\"launcher_icons\":{", 19);
  int count = 0;

  for (int i = 0; i < super->launch_icon_count; i++) {
    if (super->launch_icons[i].sent) {
      continue;
    }

    CTUI_WM_ICONS *icons = ctui_wm_super_icons(super);
    const char *path = ctui_wm_icons_filtered(
        icons, ctui_wm_icons_name(icons, super->launch_icons[i].name, NULL),
        super->launch_icons[i].name);

    if (!path) {
      continue; /* still looked up (or none: then it's never sent) */
    }

    super->launch_icons[i].sent = 1;
    if (count++) {
      ctui_buf_add(&buf, ",", 1);
    }

    ctui_json_quote(&buf, super->launch_icons[i].name);
    ctui_buf_add(&buf, ":", 1);
    ctui_json_quote(&buf, path);
  }

  ctui_buf_add(&buf, "}}", 2);
  if (count) {
    ctui_wm_hub_send(super->hub, super->launch_icon_client, buf.s);
  }

  free(buf.s);
}

void ctui_wm_super_launcher_icons_clear(SUPER *super) {
  for (int i = 0; i < super->launch_icon_count; i++) {
    free(super->launch_icons[i].name);
  }

  free(super->launch_icons);
  super->launch_icons = NULL;
  super->launch_icon_count = 0;
}

/* {"cmd":"launcher","action":"icons","names":[...]} from the popup */
static void launcher_icons_want(SUPER *super, int client,
                                const CTUI_JSON *names) {
  if (client != super->launch_icon_client) {
    ctui_wm_super_launcher_icons_clear(super);
    super->launch_icon_client = client;
  }

  int count = names && names->type == CTUI_JSON_ARRAY ? names->count : 0;
  for (int i = 0; i < count; i++) {
    const char *name = ctui_json_str(&names->items[i], "");
    int have = !*name;

    for (int k = 0; k < super->launch_icon_count && !have; k++) {
      have = strcmp(super->launch_icons[k].name, name) == 0;
    }

    if (!have) {
      super->launch_icons =
          realloc(super->launch_icons, (size_t)(super->launch_icon_count + 1) *
                                           sizeof *super->launch_icons);
      super->launch_icons[super->launch_icon_count].name = strdup(name);
      super->launch_icons[super->launch_icon_count++].sent = 0;
    }
  }

  ctui_wm_super_launcher_icons_send(super);
}

/* {"cmd":"launcher","action":"icon-paths","names":[...]} (ctui-dial's
 * tiles): answered at once, {"icon_paths":{"<name>":"<png>"|"",...}} --
 * "" once there's none; a name still looked up is left out (asked about
 * again). Nothing kept per client, so it never takes the popup's place */
static void launcher_icon_paths(SUPER *super, int client,
                                const CTUI_JSON *names) {
  CTUI_WM_ICONS *icons = ctui_wm_super_icons(super);
  int count = names && names->type == CTUI_JSON_ARRAY ? names->count : 0;
  CTUI_BUF buf = {0};
  ctui_buf_add(&buf, "{\"icon_paths\":{", 15);
  int total = 0;

  for (int i = 0; i < count && i < 64; i++) {
    const char *name = ctui_json_str(&names->items[i], "");
    if (!*name) {
      continue;
    }

    const char *path = ctui_wm_icons_filtered(
        icons, ctui_wm_icons_name(icons, name, NULL), name);
    if (!path && !ctui_wm_icons_idle(icons)) {
      continue;
    }

    if (total++) {
      ctui_buf_add(&buf, ",", 1);
    }

    ctui_json_quote(&buf, name);
    ctui_buf_add(&buf, ":", 1);
    ctui_json_quote(&buf, path ? path : "");
  }

  ctui_buf_add(&buf, "}}", 2);
  ctui_wm_hub_send(super->hub, client, buf.s);
  free(buf.s);
}

/* {"cmd":"launcher","action":"apps"} (the remote's pages): the apps the
 * launcher offers, {"apps":[{"id","name","generic","icon_path"}]} by
 * name; an icon still looked up is "" (and there on a later ask) */
static void launcher_apps_send(SUPER *super, int client) {
  ctui_wm_apps_scan(&super->launcher.apps, NULL);
  CTUI_WM_ICONS *icons = ctui_wm_super_icons(super);
  CTUI_BUF buf = {0};
  ctui_buf_add(&buf, "{\"apps\":[", 9);
  int total = 0;

  for (int i = 0; i < super->launcher.apps.count; i++) {
    const CTUI_WM_APP *app = &super->launcher.apps.apps[i];
    if (app->hidden) {
      continue;
    }

    const char *icon =
        *app->icon
            ? ctui_wm_icons_filtered(
                  icons, ctui_wm_icons_name(icons, app->icon, NULL), app->icon)
            : NULL;
    ctui_buf_add(&buf, total ? ",{\"id\":" : "{\"id\":", total ? 7 : 6);
    total++;
    ctui_json_quote(&buf, app->id);
    ctui_buf_add(&buf, ",\"name\":", 8);
    ctui_json_quote(&buf, app->name);
    ctui_buf_add(&buf, ",\"generic\":", 11);
    ctui_json_quote(&buf, app->generic);
    ctui_buf_add(&buf, ",\"icon_path\":", 13);
    ctui_json_quote(&buf, icon ? icon : "");
    ctui_buf_add(&buf, "}", 1);
  }

  ctui_buf_add(&buf, "]}", 2);
  ctui_wm_hub_send(super->hub, client, buf.s);
  free(buf.s);
}

void ctui_wm_super_launcher_command(SUPER *super, int client,
                                    const CTUI_JSON *msg) {
  if (!super->launcher_on) {
    return;
  }

  const char *action = ctui_json_str(ctui_json_get(msg, "action"), "");
  if (strcmp(action, "apps") == 0) {
    launcher_apps_send(super, client);
  }

  else if (strcmp(action, "icons") == 0) {
    launcher_icons_want(super, client, ctui_json_get(msg, "names"));
  }

  else if (strcmp(action, "icon-paths") == 0) {
    launcher_icon_paths(super, client, ctui_json_get(msg, "names"));
  }

  else if (strcmp(action, "popup") == 0) {
    ctui_wm_super_kbd_popup_toggle(super, &super->launch_pop, 1);
  }

  else if (strcmp(action, "run") == 0) {
    ctui_wm_super_launcher_run(super,
                               ctui_json_str(ctui_json_get(msg, "kind"), ""),
                               ctui_json_str(ctui_json_get(msg, "arg"), ""),
                               ctui_json_str(ctui_json_get(msg, "mode"), ""),
                               ctui_json_str(ctui_json_get(msg, "line"), ""));
  }
  /* "close": the popup is going; its hangup says the same */
}

/* the directory a file opens in: the file's own, or a directory itself */
static void open_dir(const char *path, char *dir, size_t cap) {
  struct stat file_info;
  if (stat(path, &file_info) == 0 && S_ISDIR(file_info.st_mode)) {
    snprintf(dir, cap, "%s", path);
    return;
  }

  const char *slash = strrchr(path, '/');
  size_t len = slash ? (size_t)(slash - path) : 0;

  snprintf(dir, cap, "%.*s", (int)(len ? len : 1), len ? path : "/");
}

void ctui_wm_super_tab_argv(SUPER *super, const char *cwd, char *const *argv) {
  CTUI_BUF line = {0};
  quote_argv(argv, &line);
  launcher_tab(super, cwd, line.s);
  free(line.s);
}

/* from a built-in app (app/appshell.h), whether the launcher is on or not:
 * {"cmd":"app","action":"open","path"}: path (absolute, or a URL) with its
 * default app, a terminal one in a tab in its directory;
 * {"cmd":"app","action":"tab","cwd","argv":[...]}: argv in a tab in cwd */
void ctui_wm_super_app_command(SUPER *super, int client, const CTUI_JSON *msg) {
  (void)client;
  const char *action = ctui_json_str(ctui_json_get(msg, "action"), "");

  if (strcmp(action, "open") == 0) {
    const char *path = ctui_json_str(ctui_json_get(msg, "path"), "");
    if (path[0] != '/' && !ctui_wm_mime_is_url(path)) {
      ctui_logf(E_WRN,
                "[CTUI_WM:APP] - open wants an absolute path or a URL, not "
                "\"%s\"\n",
                path);
      return;
    }

    CTUI_WM_APPS apps = {0};
    ctui_wm_apps_scan(&apps, NULL);
    const CTUI_WM_APP *app = NULL;
    char **argv = ctui_wm_mime_open_argv(&apps, path, &app);

    if (!argv) {
      ctui_logf(E_WRN, "[CTUI_WM:APP] - can't open \"%s\"\n", path);
    }

    else if (app && app->terminal) {
      char dir[4096];
      open_dir(path, dir, sizeof dir);
      CTUI_BUF line = {0};

      quote_argv(argv, &line);
      launcher_tab(super, dir, line.s);
      free(line.s);
    }

    else {
      ctui_wm_super_spawn_run(super, path, app ? app->id : "xdg-open",
                              (const char *const *)argv);
    }

    ctui_wm_apps_argv_free(argv);
    ctui_wm_apps_free(&apps);
  }

  else if (strcmp(action, "tab") == 0) {
    const char *cwd = ctui_json_str(ctui_json_get(msg, "cwd"), "");
    const CTUI_JSON *array = ctui_json_get(msg, "argv");

    if (cwd[0] != '/' || !array || array->type != CTUI_JSON_ARRAY ||
        !array->count || array->count > 256) {
      ctui_log(E_WRN, "[CTUI_WM:APP] - tab wants an absolute cwd and an "
                      "argv\n");
      return;
    }

    char *argv[257];
    for (int i = 0; i < array->count; i++) {
      if (array->items[i].type != CTUI_JSON_STRING) {
        ctui_log(E_WRN, "[CTUI_WM:APP] - tab: argv holds strings\n");
        return;
      }

      argv[i] = array->items[i].string;
    }

    argv[array->count] = NULL;
    CTUI_BUF line = {0};

    quote_argv(argv, &line);
    launcher_tab(super, cwd, line.s);
    free(line.s);
  }
}

/* the pinned apps for the tasks row, appended to a windows snapshot:
 * ,"pinned":[{"id","name","icon_path","windows":[ids]}] */
void ctui_wm_super_pinned_json(SUPER *super, CTUI_BUF *buf) {
  const char *const *pinned = super->cfg->launcher.pinned;
  if (!super->launcher_on || !pinned || !pinned[0] || !buf->len) {
    return;
  }

  buf->len--; /* the snapshot's closing brace */
  ctui_buf_add(buf, ",\"pinned\":[", 11);
  int total = 0;

  for (int i = 0; pinned[i]; i++) {
    const CTUI_WM_APP *app =
        ctui_wm_apps_find(&super->launcher.apps, pinned[i]);
    if (!app) {
      continue;
    }

    CTUI_WM_ICONS *icons = ctui_wm_super_icons(super);
    const char *icon =
        *app->icon
            ? ctui_wm_icons_filtered(
                  icons, ctui_wm_icons_name(icons, app->icon, NULL), app->icon)
            : NULL;

    ctui_buf_add(buf, total ? ",{\"id\":" : "{\"id\":", total ? 7 : 6);
    total++;
    ctui_json_quote(buf, app->id);
    ctui_buf_add(buf, ",\"name\":", 8);
    ctui_json_quote(buf, app->name);
    ctui_buf_add(buf, ",\"icon_path\":", 13);
    ctui_json_quote(buf, icon ? icon : "");
    ctui_buf_add(buf, ",\"windows\":[", 12);
    int match = 0;

    for (int k = 0; k < super->windows.count; k++) {
      const CTUI_WM_WINDOW *w = &super->windows.windows[k];
      if (ctui_wm_apps_owns(app, w->app, w->cls)) {
        if (match++) {
          ctui_buf_add(buf, ",", 1);
        }

        ctui_json_quote(buf, w->id);
      }
    }

    ctui_buf_add(buf, "]}", 2);
  }

  ctui_buf_add(buf, "]}", 2);
}

/* --- the tasks row's app menu --- */

enum {
  TASK_NEW = 1,
  TASK_MINIMIZE,
  TASK_CLOSE,
  TASK_PIN,
  TASK_UNPIN,
  TASK_ACTION = 100,
  TASK_OWN = 200
};

/* two desktop ids name the same app, with or without ".desktop" */
static int same_app(const char *a, const char *b) {
  size_t len = strlen(a);
  size_t text_len = strlen(b);

  if (len >= 8 && strcmp(a + len - 8, ".desktop") == 0) {
    len -= 8;
  }

  if (text_len >= 8 && strcmp(b + text_len - 8, ".desktop") == 0) {
    text_len -= 8;
  }

  return len == text_len && strncmp(a, b, len) == 0;
}

static int is_pinned(const SUPER *super, const char *id) {
  const char *const *pinned = super->cfg->launcher.pinned;
  for (int i = 0; pinned && pinned[i]; i++) {
    if (same_app(pinned[i], id)) {
      return 1;
    }
  }

  return 0;
}

char *ctui_wm_super_pin_text(const char *text, const char *id, int pin,
                             char *err, size_t err_cap) {
  static const char *const PATH[] = {"launcher", "pinned", NULL};
  CTUI_JSON *tree = ctui_json_parse(text, err, err_cap);

  if (!tree) {
    return NULL;
  }

  const CTUI_JSON *list =
      ctui_json_get(ctui_json_get(tree, "launcher"), "pinned");
  int count = list && list->type == CTUI_JSON_ARRAY ? list->count : -1;
  int at = -1;

  for (int i = 0; i < count && at < 0; i++) {
    if (same_app(ctui_json_str(&list->items[i], ""), id)) {
      at = i;
    }
  }

  char *out = NULL;
  CTUI_JSON value = {.type = CTUI_JSON_STRING, .string = (char *)id};

  if (pin && at >= 0) {
    out = strdup(text);
  }

  else if (pin && count >= 0) {
    /* the new one last, the user's lines as they were */
    out = ctui_wm_jsonedit_insert(text, PATH, count, &value, err, err_cap);
  }

  else if (pin) {
    CTUI_JSON one = {.type = CTUI_JSON_ARRAY, .items = &value, .count = 1};
    out = ctui_wm_jsonedit_set(text, PATH, &one, err, err_cap);
  }

  else {
    /* every entry naming it, from the last (the indices before stay) */
    out = strdup(text);
    for (int i = count - 1; out && i >= 0; i--) {
      if (same_app(ctui_json_str(&list->items[i], ""), id)) {
        char item[16];
        snprintf(item, sizeof item, "[%d]", i);
        const char *path[] = {"launcher", "pinned", item, NULL};
        char *next = ctui_wm_jsonedit_remove(out, path, err, err_cap);

        free(out);
        out = next;
      }
    }
  }

  ctui_json_free(tree);
  return out;
}

/* app pinned to / unpinned from the tasks row: the config file edited in
 * place (checked first, the old one kept as .bak), then reloaded */
static void task_pin(SUPER *super, const char *id, int pin) {
  if (super->layout_text) {
    ctui_log(E_WRN, "[CTUI_WM:LAUNCHER] - the layout editor has unsaved "
                    "changes: save or revert them before (un)pinning\n");
    return;
  }

  char err[512] = "";
  char *text = ctui_wm_jsonedit_load(super->config_path, err, sizeof err);
  char *edited =
      text ? ctui_wm_super_pin_text(text, id, pin, err, sizeof err) : NULL;
  CTUI_WM_CONFIG *check =
      edited ? ctui_wm_config_parse(edited, super->config_path, err, sizeof err)
             : NULL;

  if (!check ||
      ctui_wm_jsonedit_save(super->config_path, edited, err, sizeof err) != 0) {
    ctui_logf(E_WRN, "[CTUI_WM:LAUNCHER] - can't %s %s: %s\n",
              pin ? "pin" : "unpin", id, err);
  }

  else {
    ctui_logf(E_INF, "[CTUI_WM:LAUNCHER] - %s %s, reloading\n",
              pin ? "pinned" : "unpinned", id);
    /* what `ctui-settings`' save does: a reload like a SIGHUP's */
    kill(getpid(), SIGHUP);
  }

  ctui_wm_config_free(check);
  free(edited);
  free(text);
}

/* the config's own actions for app ("launcher": {"actions"}), keyed by
 * its id with or without ".desktop"; NULL if none */
static const CTUI_JSON *own_actions(const SUPER *super, const char *id) {
  const CTUI_JSON *all = super->cfg->launcher.actions;
  const CTUI_JSON *list = ctui_json_get(all, id);
  size_t len = strlen(id);

  if (!list && len > 8 && strcmp(id + len - 8, ".desktop") == 0) {
    char bare[256];
    snprintf(bare, sizeof bare, "%.*s", (int)(len - 8), id);
    list = ctui_json_get(all, bare);
  }

  return list && list->type == CTUI_JSON_ARRAY ? list : NULL;
}

static void task_menu_clicked(CTUI_WM_MENU *menu, int id, void *userdata) {
  (void)menu;
  SUPER *super = userdata;

  if (id == TASK_MINIMIZE || id == TASK_CLOSE) {
    if (super->windows_on && super->task_menu.window[0]) {
      ctui_wm_windows_command(&super->windows,
                              id == TASK_CLOSE             ? "close"
                              : super->task_menu.minimized ? "activate"
                                                           : "minimize",
                              super->task_menu.window);
    }

    return;
  }

  if (id == TASK_PIN || id == TASK_UNPIN) {
    if (super->task_menu.app[0]) {
      task_pin(super, super->task_menu.app, id == TASK_PIN);
    }

    return;
  }

  const CTUI_WM_APP *app =
      super->task_menu.app[0]
          ? ctui_wm_apps_find(&super->launcher.apps, super->task_menu.app)
          : NULL;
  if (app && id >= TASK_OWN) {
    /* one of the config's: a command line, like the launcher's */
    const CTUI_JSON *list = own_actions(super, app->id);
    const CTUI_JSON *array = list && id - TASK_OWN < list->count
                                 ? &list->items[id - TASK_OWN]
                                 : NULL;
    const char *line = ctui_json_str(ctui_json_get(array, "exec"), "");

    if (*line) {
      const char *value = getenv("SHELL");
      const char *argv[] = {value && *value ? value : "/bin/sh", "-c", line,
                            NULL};

      ctui_wm_super_spawn_run(super,
                              ctui_json_str(ctui_json_get(array, "name"), line),
                              app->id, argv);
    }

    return;
  }

  int action = id == TASK_NEW ? -1 : id - TASK_ACTION;
  if (!app || (action >= 0 && action >= app->action_count) ||
      run_app(super, app, action, 0, 0) != 0) {
    ctui_logf(E_WRN, "[CTUI_WM:LAUNCHER] - can't start %s's item %d\n",
              super->task_menu.app, id);
    return;
  }

  ctui_wm_launcher_hist_add(&super->launcher, 1, app->id, (long)time(NULL));
}

static void task_item(CTUI_WM_MENU_NODE *root, int id, const char *label) {
  CTUI_WM_MENU_NODE *node = ctui_wm_menu_node_add(root, id);
  node->label = strdup(label);
}

void ctui_wm_super_task_menu(SUPER *super, const CTUI_JSON *msg) {
  const char *id = ctui_json_str(ctui_json_get(msg, "id"), "");
  int launcher = ctui_json_bool(ctui_json_get(msg, "launcher"), 0);
  const CTUI_WM_WINDOW *win = NULL;

  for (int k = 0; !launcher && super->windows_on && k < super->windows.count;
       k++) {
    if (strcmp(super->windows.windows[k].id, id) == 0) {
      win = &super->windows.windows[k];
    }
  }

  if (!*id || (!launcher && !win)) {
    return;
  }

  char key[512];
  snprintf(key, sizeof key, "task:%s", id);
  ctui_wm_super_menu_click_from(super, msg);

  if (ctui_wm_super_menu_anchor(super, key) != 0) {
    return;
  }

  /* rescanned: catches new installs, like a launch does */
  ctui_wm_apps_scan(&super->launcher.apps, NULL);
  const CTUI_WM_APP *app =
      launcher ? ctui_wm_apps_find(&super->launcher.apps, id)
               : ctui_wm_apps_owner(&super->launcher.apps, win->app, win->cls);

  if (!app && !win) {
    /* a pinned app whose desktop file is gone (uninstalled, renamed by
     * an update) since the tasks row was drawn */
    ctui_logf(E_WRN, "[CTUI_WM:LAUNCHER] - no app \"%s\" for a menu\n", id);
    return;
  }

  snprintf(super->task_menu.app, sizeof super->task_menu.app, "%s",
           app ? app->id : "");
  snprintf(super->task_menu.window, sizeof super->task_menu.window, "%s",
           win ? win->id : "");
  super->task_menu.minimized = win && win->minimized;
  const char *title = app                     ? app->name
                      : win->cls && *win->cls ? win->cls
                                              : win->caption;
  super->menu.clicked = task_menu_clicked;
  CTUI_WM_MENU_NODE *root = ctui_wm_menu_open_local(&super->menu, key, title);

  if (app) {
    task_item(root, TASK_NEW, win ? "New window" : "Open");
    for (int i = 0; i < app->action_count; i++) {
      task_item(root, TASK_ACTION + i, app->actions[i].name);
    }

    const CTUI_JSON *own = own_actions(super, app->id);
    for (int i = 0; own && i < own->count && i < TASK_OWN; i++) {
      task_item(root, TASK_OWN + i,
                ctui_json_str(ctui_json_get(&own->items[i], "name"), "?"));
    }

    if (super->launcher_on) {
      ctui_wm_menu_node_add(root, TASK_ACTION - 2)->separator = 1;
      int pinned = launcher || is_pinned(super, app->id);

      task_item(root, pinned ? TASK_UNPIN : TASK_PIN,
                pinned ? "Unpin from the tasks row" : "Pin to the tasks row");
    }
  }

  if (win) {
    if (app) {
      ctui_wm_menu_node_add(root, TASK_ACTION - 1)->separator = 1;
    }

    task_item(root, TASK_MINIMIZE, win->minimized ? "Restore" : "Minimize");
    task_item(root, TASK_CLOSE, "Close");
  }

  ctui_wm_menu_loaded(&super->menu);
}
