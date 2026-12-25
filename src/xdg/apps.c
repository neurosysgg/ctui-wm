/* strdup/strcasecmp/dirent are POSIX, not C11 */
#define _DEFAULT_SOURCE

#include "xdg/apps.h"

#include "ctui.h"

#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

void ctui_wm_app_free(CTUI_WM_APP *app) {
  free(app->id);
  free(app->path);
  free(app->name);
  free(app->generic);
  free(app->keywords);
  free(app->exec);
  free(app->icon);
  free(app->wmclass);
  free(app->mimetypes);

  for (int i = 0; i < app->action_count; i++) {
    free(app->actions[i].id);
    free(app->actions[i].name);
    free(app->actions[i].exec);
    free(app->actions[i].icon);
  }

  free(app->actions);
  *app = (CTUI_WM_APP){0};
}

void ctui_wm_apps_free(CTUI_WM_APPS *apps) {
  for (int i = 0; i < apps->count; i++) {
    ctui_wm_app_free(&apps->apps[i]);
  }

  free(apps->apps);
  *apps = (CTUI_WM_APPS){0};
}

/* --- one file --- */

/* a value with the spec's escapes (\s \n \t \r \\) undone */
static char *unescape(const char *text, size_t len) {
  char *out = malloc(len + 1);
  size_t slot = 0;

  for (size_t i = 0; i < len; i++) {
    if (text[i] == '\\' && i + 1 < len) {
      char ch = text[++i];
      out[slot++] = ch == 's'   ? ' '
                    : ch == 'n' ? '\n'
                    : ch == 't' ? '\t'
                    : ch == 'r' ? '\r'
                                : ch;
    }

    else {
      out[slot++] = text[i];
    }
  }

  out[slot] = '\0';
  return out;
}

/* how well a key's [locale] suffix fits lang: 3 exact (ll_CC), 2 the
 * language alone, 1 no suffix, 0 some other locale */
static int locale_rank(const char *suffix, size_t len, const char *lang) {
  if (len == 0) {
    return 1;
  }

  size_t lang_len = strcspn(lang, "_");
  if (strlen(lang) == len && strncmp(suffix, lang, len) == 0) {
    return 3;
  }

  return len == lang_len && strncmp(suffix, lang, len) == 0 ? 2 : 0;
}

/* one ';'-separated list contains name */
static int list_has(const char *list, const char *name) {
  size_t text_len = strlen(name);
  for (const char *cur = list; *cur;) {
    size_t len = strcspn(cur, ";");
    if (len == text_len && strncmp(cur, name, text_len) == 0) {
      return 1;
    }

    cur += len;
    cur += *cur == ';';
  }

  return 0;
}

/* any of the ':'-separated desktops is in the ';'-separated list */
static int shown_in(const char *list, const char *desktops) {
  char desktop[256];
  for (const char *cur = desktops; *cur;) {
    size_t len = strcspn(cur, ":");
    if (len < sizeof desktop) {
      memcpy(desktop, cur, len);
      desktop[len] = '\0';

      if (list_has(list, desktop)) {
        return 1;
      }
    }

    cur += len;
    cur += *cur == ':';
  }

  return 0;
}

static int in_path(const char *prog) {
  if (strchr(prog, '/')) {
    return access(prog, X_OK) == 0;
  }

  const char *path = getenv("PATH");
  char buf[4096];

  for (const char *cur = path ? path : "/usr/bin:/bin"; *cur;) {
    size_t len = strcspn(cur, ":");
    if (len &&
        (size_t)snprintf(buf, sizeof buf, "%.*s/%s", (int)len, cur, prog) <
            sizeof buf &&
        access(buf, X_OK) == 0) {
      return 1;
    }

    cur += len;
    cur += *cur == ':';
  }

  return 0;
}

/* the [Desktop Action NAME] group (NAME the `text_len` bytes at name)
 * appended to app's actions, if it has a Name and an Exec */
static void parse_action(CTUI_WM_APP *app, const char *text, const char *name,
                         size_t text_len, const char *lang) {
  enum { NAME, EXEC, ICON, NKEYS };
  static const char *const keys[NKEYS] = {"Name", "Exec", "Icon"};
  char *val[NKEYS] = {0};
  int rank[NKEYS] = {0};
  int in_group = 0;

  for (const char *line = text; *line;) {
    size_t len = strcspn(line, "\n");
    const char *next = line + len + (line[len] == '\n');

    while (len && (line[len - 1] == '\r' || line[len - 1] == ' ')) {
      len--;
    }

    if (len && line[0] == '[') {
      in_group = len == 16 + text_len + 1 &&
                 strncmp(line, "[Desktop Action ", 16) == 0 &&
                 strncmp(line + 16, name, text_len) == 0 &&
                 line[16 + text_len] == ']';
    }

    else if (in_group && len && line[0] != '#') {
      const char *equals = memchr(line, '=', len);
      size_t klen = equals ? (size_t)(equals - line) : 0;

      while (klen && line[klen - 1] == ' ') {
        klen--;
      }

      const char *value = equals ? equals + 1 : line;
      while (value < line + len && *value == ' ') {
        value++;
      }

      const char *found = equals ? memchr(line, '[', klen) : NULL;
      size_t base = found ? (size_t)(found - line) : klen;
      size_t slen = found && line[klen - 1] == ']' ? klen - base - 2 : 0;

      for (int k = 0; equals && k < NKEYS; k++) {
        if (strlen(keys[k]) != base || strncmp(line, keys[k], base) != 0) {
          continue;
        }

        int result = k == NAME ? locale_rank(found ? found + 1 : "", slen, lang)
                               : !found;
        if (result > rank[k]) {
          free(val[k]);
          val[k] = unescape(value, (size_t)(line + len - value));
          rank[k] = result;
        }
      }
    }

    line = next;
  }

  if (val[NAME] && val[EXEC] && *val[EXEC]) {
    app->actions = realloc(app->actions, (size_t)(app->action_count + 1) *
                                             sizeof *app->actions);
    app->actions[app->action_count++] =
        (CTUI_WM_APP_ACTION){.id = strndup(name, text_len),
                             .name = val[NAME],
                             .exec = val[EXEC],
                             .icon = val[ICON] ? val[ICON] : strdup("")};
  }

  else {
    free(val[NAME]);
    free(val[EXEC]);
    free(val[ICON]);
  }
}

int ctui_wm_apps_parse(CTUI_WM_APP *app, const char *text, const char *lang,
                       const char *desktops) {
  /* the localized keys keep the best-ranked value seen so far */
  enum {
    NAME,
    GENERIC,
    KEYWORDS,
    EXEC,
    ICON,
    WMCLASS,
    MIMETYPE,
    TYPE,
    TRYEXEC,
    ONLY,
    NOT,
    ACTIONS,
    NKEYS
  };
  static const char *const keys[NKEYS] = {
      "Name",    "GenericName",    "Keywords",  "Exec",
      "Icon",    "StartupWMClass", "MimeType",  "Type",
      "TryExec", "OnlyShowIn",     "NotShowIn", "Actions"};
  char *val[NKEYS] = {0};
  int rank[NKEYS] = {0};
  int in_entry = 0;
  int seen_entry = 0;
  int hidden = 0;
  int nodisplay = 0;
  int terminal = 0;

  for (const char *line = text; *line;) {
    size_t len = strcspn(line, "\n");
    const char *next = line + len + (line[len] == '\n');

    while (len && (line[len - 1] == '\r' || line[len - 1] == ' ')) {
      len--;
    }

    if (len && line[0] == '[') {
      in_entry = len == 15 && strncmp(line, "[Desktop Entry]", 15) == 0;
      seen_entry |= in_entry;
    }

    else if (in_entry && len && line[0] != '#') {
      const char *equals = memchr(line, '=', len);
      if (equals) {
        size_t klen = (size_t)(equals - line);
        while (klen && line[klen - 1] == ' ') {
          klen--;
        }

        const char *value = equals + 1;
        while (value < line + len && *value == ' ') {
          value++;
        }

        size_t vlen = (size_t)(line + len - value);
        const char *found = memchr(line, '[', klen);
        size_t base = found ? (size_t)(found - line) : klen;
        const char *suffix = found ? found + 1 : "";
        size_t slen = found && line[klen - 1] == ']' ? klen - base - 2 : 0;

        for (int k = 0; k < NKEYS; k++) {
          if (strlen(keys[k]) != base || strncmp(line, keys[k], base) != 0) {
            continue;
          }

          /* only the display strings are localized */
          int result = k <= KEYWORDS ? locale_rank(suffix, slen, lang) : !found;
          if (result > rank[k]) {
            free(val[k]);
            val[k] = unescape(value, vlen);
            rank[k] = result;
          }
        }

        if (!found && vlen >= 4 && strncmp(value, "true", 4) == 0) {
          hidden |= base == 6 && strncmp(line, "Hidden", 6) == 0;
          nodisplay |= base == 9 && strncmp(line, "NoDisplay", 9) == 0;
          terminal |= base == 8 && strncmp(line, "Terminal", 8) == 0;
        }
      }
    }

    line = next;
  }

  int rc = 0;
  if (!seen_entry) {
    rc = -1;
  }

  else if (hidden) {
    rc = 1;
  }

  else if (!val[TYPE] || strcmp(val[TYPE], "Application") != 0 || !val[EXEC] ||
           !*val[EXEC] || !val[NAME]) {
    rc = -1;
  }

  if (rc == 0) {
    *app = (CTUI_WM_APP){0};
    app->name = val[NAME];
    app->generic = val[GENERIC] ? val[GENERIC] : strdup("");
    app->keywords = val[KEYWORDS] ? val[KEYWORDS] : strdup("");
    app->exec = val[EXEC];
    app->icon = val[ICON] ? val[ICON] : strdup("");
    app->wmclass = val[WMCLASS] ? val[WMCLASS] : strdup("");
    app->mimetypes = val[MIMETYPE] ? val[MIMETYPE] : strdup("");
    app->terminal = terminal;
    app->hidden = nodisplay || (val[ONLY] && !shown_in(val[ONLY], desktops)) ||
                  (val[NOT] && shown_in(val[NOT], desktops)) ||
                  (val[TRYEXEC] && *val[TRYEXEC] && !in_path(val[TRYEXEC]));
    val[NAME] = val[GENERIC] = val[KEYWORDS] = val[EXEC] = val[ICON] =
        val[WMCLASS] = val[MIMETYPE] = NULL;

    for (const char *cur = val[ACTIONS] ? val[ACTIONS] : ""; *cur;) {
      size_t len = strcspn(cur, ";");
      if (len) {
        parse_action(app, text, cur, len, lang);
      }

      cur += len;
      cur += *cur == ';';
    }
  }

  for (int k = 0; k < NKEYS; k++) {
    free(val[k]);
  }

  return rc;
}

/* --- the index --- */

static int find_index(const CTUI_WM_APPS *apps, const char *id) {
  size_t len = strlen(id);
  int bare = len < 8 || strcmp(id + len - 8, ".desktop") != 0;

  for (int i = 0; i < apps->count; i++) {
    const char *have = apps->apps[i].id;
    if (bare
            ? strncmp(have, id, len) == 0 && strcmp(have + len, ".desktop") == 0
            : strcmp(have, id) == 0) {
      return i;
    }
  }

  return -1;
}

const CTUI_WM_APP *ctui_wm_apps_find(const CTUI_WM_APPS *apps, const char *id) {
  int i = find_index(apps, id);
  return i >= 0 && apps->apps[i].exec ? &apps->apps[i] : NULL;
}

static char *read_small(const char *path) {
  FILE *file = fopen(path, "rb");
  if (!file) {
    return NULL;
  }

  char *buf = malloc(64 * 1024 + 1);
  size_t got = fread(buf, 1, 64 * 1024, file);

  fclose(file);
  buf[got] = '\0';
  return buf;
}

typedef struct {
  const char *lang, *desktops;
} SCAN;

/* path's entry as id, unless id is taken (a dir earlier in precedence
 * had it) or not a .desktop; 1 = added */
static int add_file(CTUI_WM_APPS *apps, const SCAN *scan, const char *path,
                    const char *id) {
  size_t len = strlen(id);
  if (len < 9 || strcmp(id + len - 8, ".desktop") != 0 ||
      find_index(apps, id) >= 0) {
    return 0;
  }

  char *text = read_small(path);
  if (!text) {
    return 0;
  }

  CTUI_WM_APP app = {0};
  int rc = ctui_wm_apps_parse(&app, text, scan->lang, scan->desktops);

  free(text);
  if (rc < 0) {
    return 0;
  }

  if (apps->count == apps->cap) {
    apps->cap = apps->cap ? apps->cap * 2 : 256;
    apps->apps = realloc(apps->apps, (size_t)apps->cap * sizeof *apps->apps);
  }

  /* a Hidden=true entry is kept without an exec: it shadows the id */
  app.id = strdup(id);
  app.path = strdup(path);
  apps->apps[apps->count++] = app;

  return 1;
}

/* dir/rel (rel "" at the top), recursing; prefix is the id so far */
static void scan_dir(CTUI_WM_APPS *apps, const SCAN *scan, const char *dir,
                     const char *prefix, int depth) {
  DIR *folder = opendir(dir);
  if (!folder) {
    return;
  }

  struct dirent *entry;
  while ((entry = readdir(folder))) {
    if (entry->d_name[0] == '.') {
      continue;
    }

    char path[4096];
    char id[1024];

    if ((size_t)snprintf(path, sizeof path, "%s/%s", dir, entry->d_name) >=
            sizeof path ||
        (size_t)snprintf(id, sizeof id, "%s%s", prefix, entry->d_name) >=
            sizeof id) {
      continue;
    }

    struct stat file_info;
    if (stat(path, &file_info) != 0) {
      continue;
    }

    if (S_ISDIR(file_info.st_mode)) {
      if (depth < 4) {
        char sub[1024 + 2];
        snprintf(sub, sizeof sub, "%s-", id);
        scan_dir(apps, scan, path, sub, depth + 1);
      }

      continue;
    }

    add_file(apps, scan, path, id);
  }

  closedir(folder);
}

static int by_name(const void *pa, const void *pb) {
  const CTUI_WM_APP *x = pa;
  const CTUI_WM_APP *y = pb;
  int order = strcasecmp(x->name ? x->name : "", y->name ? y->name : "");

  return order ? order : strcmp(x->id, y->id);
}

static SCAN scan_ctx(char *lang, size_t cap) {
  lang[0] = '\0';
  const char *env = getenv("LC_ALL");

  if (!env || !*env) {
    env = getenv("LC_MESSAGES");
  }

  if (!env || !*env) {
    env = getenv("LANG");
  }

  if (env && strcmp(env, "C") != 0 && strcmp(env, "POSIX") != 0) {
    snprintf(lang, cap, "%.*s", (int)strcspn(env, ".@"), env);
  }

  const char *desktops = getenv("XDG_CURRENT_DESKTOP");
  return (SCAN){.lang = lang, .desktops = desktops ? desktops : ""};
}

/* each applications dir, in precedence order: dirs, else the XDG ones */
static void each_dir(const char *const *dirs,
                     void (*fn)(const char *dir, void *arg), void *arg) {
  if (dirs) {
    for (int i = 0; dirs[i]; i++) {
      fn(dirs[i], arg);
    }

    return;
  }

  char dir[4096];
  const char *home = getenv("XDG_DATA_HOME");

  if (home && *home) {
    snprintf(dir, sizeof dir, "%s/applications", home);
  }

  else {
    snprintf(dir, sizeof dir, "%s/.local/share/applications",
             getenv("HOME") ? getenv("HOME") : "");
  }

  fn(dir, arg);
  const char *data = getenv("XDG_DATA_DIRS");

  if (!data || !*data) {
    data = "/usr/local/share:/usr/share";
  }

  for (const char *cur = data; *cur;) {
    size_t len = strcspn(cur, ":");
    if (len && (size_t)snprintf(dir, sizeof dir, "%.*s/applications", (int)len,
                                cur) < sizeof dir) {
      fn(dir, arg);
    }

    cur += len;
    cur += *cur == ':';
  }
}

typedef struct {
  CTUI_WM_APPS *a;
  const SCAN *sc;
  const char *const *ids; /* NULL: every file */
  int id_count;
} EACH;

static void scan_one(const char *dir, void *arg) {
  EACH *each = arg;
  if (!each->ids) {
    scan_dir(each->a, each->sc, dir, "", 0);
    return;
  }

  /* only the ids' own files, at the top of dir (an id from a subdir,
   * "kde-foo.desktop" as kde/foo.desktop, is left to the full scan) */
  for (int i = 0; i < each->id_count; i++) {
    char id[1024];
    char path[4096 + 1024];
    size_t len = strlen(each->ids[i]);

    snprintf(id, sizeof id, "%s%s", each->ids[i],
             len >= 8 && strcmp(each->ids[i] + len - 8, ".desktop") == 0
                 ? ""
                 : ".desktop");
    if (!strchr(id, '/') &&
        (size_t)snprintf(path, sizeof path, "%s/%s", dir, id) < sizeof path &&
        access(path, R_OK) == 0) {
      add_file(each->a, each->sc, path, id);
    }
  }
}

/* drops the deleted (Hidden=true) ones now that they've shadowed theirs,
 * sorts by name */
static void scan_done(CTUI_WM_APPS *apps) {
  int kept_count = 0;
  for (int i = 0; i < apps->count; i++) {
    if (apps->apps[i].exec) {
      apps->apps[kept_count++] = apps->apps[i];
    }

    else {
      ctui_wm_app_free(&apps->apps[i]);
    }
  }

  apps->count = kept_count;
  if (apps->count) {
    /* apps is NULL without any */
    qsort(apps->apps, (size_t)apps->count, sizeof *apps->apps, by_name);
  }
}

void ctui_wm_apps_scan(CTUI_WM_APPS *apps, const char *const *dirs) {
  ctui_wm_apps_free(apps);
  char lang[64];
  SCAN scan = scan_ctx(lang, sizeof lang);
  EACH each = {.a = apps, .sc = &scan};

  each_dir(dirs, scan_one, &each);
  scan_done(apps);
  ctui_logf(E_INF, "[CTUI_WM:APPS] - %d desktop entries indexed @ tick %d\n",
            apps->count, ctui_tick_advance());
}

void ctui_wm_apps_scan_ids(CTUI_WM_APPS *apps, const char *const *dirs,
                           const char *const *ids, int id_count) {
  ctui_wm_apps_free(apps);
  char lang[64];
  SCAN scan = scan_ctx(lang, sizeof lang);
  EACH each = {.a = apps, .sc = &scan, .ids = ids, .id_count = id_count};

  if (id_count > 0) {
    each_dir(dirs, scan_one, &each);
  }

  scan_done(apps);
}

/* --- Exec --- */

typedef struct {
  char **v;
  int n, cap;
} ARGS;

static void args_push(ARGS *args, char *text) {
  if (args->n + 2 > args->cap) {
    args->cap = args->cap ? args->cap * 2 : 8;
    args->v = realloc(args->v, (size_t)args->cap * sizeof *args->v);
  }

  args->v[args->n++] = text;
  args->v[args->n] = NULL;
}

void ctui_wm_apps_argv_free(char **argv) {
  for (int i = 0; argv && argv[i]; i++) {
    free(argv[i]);
  }

  free(argv);
}

/* appends `text` to the growing word *w (length *size) */
static void word_add(char **w, size_t *size, const char *text, size_t len) {
  *w = realloc(*w, *size + len + 1);
  memcpy(*w + *size, text, len);
  *size += len;
  (*w)[*size] = '\0';
}

char **ctui_wm_apps_argv(const CTUI_WM_APP *app) {
  return ctui_wm_apps_argv_for(app, NULL);
}

char **ctui_wm_apps_action_argv(const CTUI_WM_APP *app, int i) {
  if (i < 0 || i >= app->action_count) {
    return NULL;
  }

  CTUI_WM_APP action_app = *app;
  action_app.exec = app->actions[i].exec;
  return ctui_wm_apps_argv_for(&action_app, NULL);
}

char **ctui_wm_apps_argv_for(const CTUI_WM_APP *app, const char *target) {
  ARGS args = {0};
  const char *cur = app->exec;
  int placed = 0; /* target went in through a field code */

  for (;;) {
    while (*cur == ' ' || *cur == '\t') {
      cur++;
    }

    if (!*cur) {
      break;
    }

    char *w = NULL;
    size_t len = 0;
    int quoted = 0;
    int codes_only = 1;
    int dropped = 0;

    while (*cur && (quoted || (*cur != ' ' && *cur != '\t'))) {
      if (*cur == '"') {
        quoted = !quoted;
        codes_only = 0;
        word_add(&w, &len, "", 0);
        cur++;
      }

      else if (quoted && *cur == '\\' && cur[1]) {
        word_add(&w, &len, cur + 1, 1);
        codes_only = 0;
        cur += 2;
      }

      else if (*cur == '%' && cur[1]) {
        char ch = cur[1];
        cur += 2;

        if (ch == '%') {
          word_add(&w, &len, "%", 1);
          codes_only = 0;
        }

        else if (ch == 'c') {
          word_add(&w, &len, app->name, strlen(app->name));
          codes_only = 0;
        }

        else if (ch == 'k') {
          const char *key = app->path ? app->path : "";
          word_add(&w, &len, key, strlen(key));
          codes_only = 0;
        }

        else if (ch == 'i' && !quoted && !len && *app->icon) {
          args_push(&args, strdup("--icon"));
          word_add(&w, &len, app->icon, strlen(app->icon));
          codes_only = 0;
        }

        else if (target && !placed && !quoted && strchr("fFuU", ch)) {
          /* never inside quotes (the spec forbids it there): Exec=sh -c
           * "tool %f" would make a file name part of a script. Dropped
           * there, and the target goes last as a word of its own. */
          word_add(&w, &len, target, strlen(target));
          codes_only = 0;
          placed = 1;
        }

        else {
          /* %f %F %u %U without a target (or a second one), and the
           * deprecated ones */
          dropped = 1;
        }
      }

      else {
        word_add(&w, &len, cur, 1);
        codes_only = 0;
        cur++;
      }
    }

    if (quoted) {
      free(w);
      ctui_wm_apps_argv_free(args.v);
      ctui_logf(E_WRN, "[CTUI_WM:APPS] - %s: unbalanced quote in Exec\n",
                app->id ? app->id : app->name);

      return NULL;
    }

    /* a word that was nothing but a dropped field code goes entirely */
    if (w && !(codes_only && dropped)) {
      args_push(&args, w);
    }

    else {
      free(w);
    }
  }

  if (!args.n) {
    free(args.v);
    return NULL;
  }

  /* an Exec that takes no file: the target goes last, as KDE's does */
  if (target && !placed) {
    args_push(&args, strdup(target));
  }

  return args.v;
}

/* --- windows --- */

int ctui_wm_apps_owns(const CTUI_WM_APP *app, const char *win_app,
                      const char *cls) {
  size_t len = strlen(app->id);
  if (len > 8 && strcmp(app->id + len - 8, ".desktop") == 0) {
    len -= 8;
  }

  if (win_app && *win_app &&
      ((strlen(win_app) == len && strncmp(win_app, app->id, len) == 0) ||
       strcmp(win_app, app->id) == 0)) {
    return 1;
  }

  if (!cls || !*cls) {
    return 0;
  }

  if (*app->wmclass && strcasecmp(cls, app->wmclass) == 0) {
    return 1;
  }

  return strlen(cls) == len && strncasecmp(cls, app->id, len) == 0;
}

const CTUI_WM_APP *ctui_wm_apps_owner(const CTUI_WM_APPS *apps,
                                      const char *win_app, const char *cls) {
  /* the desktop file name first: a class can match more than one app */
  for (int pass = 0; pass < 2; pass++) {
    for (int i = 0; i < apps->count; i++) {
      if (apps->apps[i].exec &&
          ctui_wm_apps_owns(&apps->apps[i], win_app, pass ? cls : NULL)) {
        return &apps->apps[i];
      }
    }
  }

  return NULL;
}
