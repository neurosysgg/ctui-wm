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

void ctui_wm_apps_free(CTUI_WM_APPS *a) {
  for (int i = 0; i < a->count; i++) {
    ctui_wm_app_free(&a->apps[i]);
  }
  free(a->apps);
  *a = (CTUI_WM_APPS){0};
}

/* --- one file --- */

/* a value with the spec's escapes (\s \n \t \r \\) undone */
static char *unescape(const char *s, size_t n) {
  char *out = malloc(n + 1);
  size_t k = 0;
  for (size_t i = 0; i < n; i++) {
    if (s[i] == '\\' && i + 1 < n) {
      char c = s[++i];
      out[k++] = c == 's'   ? ' '
                 : c == 'n' ? '\n'
                 : c == 't' ? '\t'
                 : c == 'r' ? '\r'
                            : c;
    } else {
      out[k++] = s[i];
    }
  }
  out[k] = '\0';
  return out;
}

/* how well a key's [locale] suffix fits lang: 3 exact (ll_CC), 2 the
 * language alone (ll), 1 no suffix, 0 some other locale */
static int locale_rank(const char *suffix, size_t n, const char *lang) {
  if (n == 0) {
    return 1;
  }
  size_t ll = strcspn(lang, "_");
  if (strlen(lang) == n && strncmp(suffix, lang, n) == 0) {
    return 3;
  }
  return n == ll && strncmp(suffix, lang, n) == 0 ? 2 : 0;
}

/* one ';'-separated list contains name */
static int list_has(const char *list, const char *name) {
  size_t n = strlen(name);
  for (const char *p = list; *p;) {
    size_t len = strcspn(p, ";");
    if (len == n && strncmp(p, name, n) == 0) {
      return 1;
    }
    p += len;
    p += *p == ';';
  }
  return 0;
}

/* any of the ':'-separated desktops is in the ';'-separated list */
static int shown_in(const char *list, const char *desktops) {
  char d[256];
  for (const char *p = desktops; *p;) {
    size_t len = strcspn(p, ":");
    if (len < sizeof d) {
      memcpy(d, p, len);
      d[len] = '\0';
      if (list_has(list, d)) {
        return 1;
      }
    }
    p += len;
    p += *p == ':';
  }
  return 0;
}

static int in_path(const char *prog) {
  if (strchr(prog, '/')) {
    return access(prog, X_OK) == 0;
  }
  const char *path = getenv("PATH");
  char buf[4096];
  for (const char *p = path ? path : "/usr/bin:/bin"; *p;) {
    size_t len = strcspn(p, ":");
    if (len &&
        (size_t)snprintf(buf, sizeof buf, "%.*s/%s", (int)len, p, prog) <
            sizeof buf &&
        access(buf, X_OK) == 0) {
      return 1;
    }
    p += len;
    p += *p == ':';
  }
  return 0;
}

/* the [Desktop Action NAME] group (NAME the n bytes at name) appended to
 * app's actions, if it has a Name and an Exec */
static void parse_action(CTUI_WM_APP *app, const char *text, const char *name,
                         size_t n, const char *lang) {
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
      in_group = len == 16 + n + 1 &&
                 strncmp(line, "[Desktop Action ", 16) == 0 &&
                 strncmp(line + 16, name, n) == 0 && line[16 + n] == ']';
    } else if (in_group && len && line[0] != '#') {
      const char *eq = memchr(line, '=', len);
      size_t klen = eq ? (size_t)(eq - line) : 0;
      while (klen && line[klen - 1] == ' ') {
        klen--;
      }
      const char *v = eq ? eq + 1 : line;
      while (v < line + len && *v == ' ') {
        v++;
      }
      const char *br = eq ? memchr(line, '[', klen) : NULL;
      size_t base = br ? (size_t)(br - line) : klen;
      size_t slen = br && line[klen - 1] == ']' ? klen - base - 2 : 0;
      for (int k = 0; eq && k < NKEYS; k++) {
        if (strlen(keys[k]) != base || strncmp(line, keys[k], base) != 0) {
          continue;
        }
        int r = k == NAME ? locale_rank(br ? br + 1 : "", slen, lang) : !br;
        if (r > rank[k]) {
          free(val[k]);
          val[k] = unescape(v, (size_t)(line + len - v));
          rank[k] = r;
        }
      }
    }
    line = next;
  }
  if (val[NAME] && val[EXEC] && *val[EXEC]) {
    app->actions = realloc(app->actions, (size_t)(app->action_count + 1) *
                                             sizeof *app->actions);
    app->actions[app->action_count++] =
        (CTUI_WM_APP_ACTION){.id = strndup(name, n),
                             .name = val[NAME],
                             .exec = val[EXEC],
                             .icon = val[ICON] ? val[ICON] : strdup("")};
  } else {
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
  int in_entry = 0, seen_entry = 0, hidden = 0, nodisplay = 0, terminal = 0;

  for (const char *line = text; *line;) {
    size_t len = strcspn(line, "\n");
    const char *next = line + len + (line[len] == '\n');
    while (len && (line[len - 1] == '\r' || line[len - 1] == ' ')) {
      len--;
    }
    if (len && line[0] == '[') {
      in_entry = len == 15 && strncmp(line, "[Desktop Entry]", 15) == 0;
      seen_entry |= in_entry;
    } else if (in_entry && len && line[0] != '#') {
      const char *eq = memchr(line, '=', len);
      if (eq) {
        size_t klen = (size_t)(eq - line);
        while (klen && line[klen - 1] == ' ') {
          klen--;
        }
        const char *v = eq + 1;
        while (v < line + len && *v == ' ') {
          v++;
        }
        size_t vlen = (size_t)(line + len - v);
        const char *br = memchr(line, '[', klen);
        size_t base = br ? (size_t)(br - line) : klen;
        const char *suffix = br ? br + 1 : "";
        size_t slen = br && line[klen - 1] == ']' ? klen - base - 2 : 0;
        for (int k = 0; k < NKEYS; k++) {
          if (strlen(keys[k]) != base || strncmp(line, keys[k], base) != 0) {
            continue;
          }
          /* only the display strings are localized */
          int r = k <= KEYWORDS ? locale_rank(suffix, slen, lang) : !br;
          if (r > rank[k]) {
            free(val[k]);
            val[k] = unescape(v, vlen);
            rank[k] = r;
          }
        }
        if (!br && vlen >= 4 && strncmp(v, "true", 4) == 0) {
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
  } else if (hidden) {
    rc = 1;
  } else if (!val[TYPE] || strcmp(val[TYPE], "Application") != 0 ||
             !val[EXEC] || !*val[EXEC] || !val[NAME]) {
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
    for (const char *p = val[ACTIONS] ? val[ACTIONS] : ""; *p;) {
      size_t len = strcspn(p, ";");
      if (len) {
        parse_action(app, text, p, len, lang);
      }
      p += len;
      p += *p == ';';
    }
  }
  for (int k = 0; k < NKEYS; k++) {
    free(val[k]);
  }
  return rc;
}

/* --- the index --- */

static int find_index(const CTUI_WM_APPS *a, const char *id) {
  size_t n = strlen(id);
  int bare = n < 8 || strcmp(id + n - 8, ".desktop") != 0;
  for (int i = 0; i < a->count; i++) {
    const char *have = a->apps[i].id;
    if (bare ? strncmp(have, id, n) == 0 && strcmp(have + n, ".desktop") == 0
             : strcmp(have, id) == 0) {
      return i;
    }
  }
  return -1;
}

const CTUI_WM_APP *ctui_wm_apps_find(const CTUI_WM_APPS *a, const char *id) {
  int i = find_index(a, id);
  return i >= 0 && a->apps[i].exec ? &a->apps[i] : NULL;
}

static char *read_small(const char *path) {
  FILE *f = fopen(path, "rb");
  if (!f) {
    return NULL;
  }
  char *buf = malloc(64 * 1024 + 1);
  size_t n = fread(buf, 1, 64 * 1024, f);
  fclose(f);
  buf[n] = '\0';
  return buf;
}

typedef struct {
  const char *lang, *desktops;
} SCAN;

/* path's entry as id, unless id is taken (a dir earlier in precedence
 * had it) or not a .desktop; 1 = added */
static int add_file(CTUI_WM_APPS *a, const SCAN *sc, const char *path,
                    const char *id) {
  size_t n = strlen(id);
  if (n < 9 || strcmp(id + n - 8, ".desktop") != 0 || find_index(a, id) >= 0) {
    return 0;
  }
  char *text = read_small(path);
  if (!text) {
    return 0;
  }
  CTUI_WM_APP app = {0};
  int rc = ctui_wm_apps_parse(&app, text, sc->lang, sc->desktops);
  free(text);
  if (rc < 0) {
    return 0;
  }
  if (a->count == a->cap) {
    a->cap = a->cap ? a->cap * 2 : 256;
    a->apps = realloc(a->apps, (size_t)a->cap * sizeof *a->apps);
  }
  /* a Hidden=true entry is kept without an exec: it shadows the id */
  app.id = strdup(id);
  app.path = strdup(path);
  a->apps[a->count++] = app;
  return 1;
}

/* dir/rel (rel "" at the top), recursing; prefix is the id so far */
static void scan_dir(CTUI_WM_APPS *a, const SCAN *sc, const char *dir,
                     const char *prefix, int depth) {
  DIR *d = opendir(dir);
  if (!d) {
    return;
  }
  struct dirent *e;
  while ((e = readdir(d))) {
    if (e->d_name[0] == '.') {
      continue;
    }
    char path[4096], id[1024];
    if ((size_t)snprintf(path, sizeof path, "%s/%s", dir, e->d_name) >=
            sizeof path ||
        (size_t)snprintf(id, sizeof id, "%s%s", prefix, e->d_name) >=
            sizeof id) {
      continue;
    }
    struct stat st;
    if (stat(path, &st) != 0) {
      continue;
    }
    if (S_ISDIR(st.st_mode)) {
      if (depth < 4) {
        char sub[1024 + 2];
        snprintf(sub, sizeof sub, "%s-", id);
        scan_dir(a, sc, path, sub, depth + 1);
      }
      continue;
    }
    add_file(a, sc, path, id);
  }
  closedir(d);
}

static int by_name(const void *pa, const void *pb) {
  const CTUI_WM_APP *x = pa, *y = pb;
  int c = strcasecmp(x->name ? x->name : "", y->name ? y->name : "");
  return c ? c : strcmp(x->id, y->id);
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
  } else {
    snprintf(dir, sizeof dir, "%s/.local/share/applications",
             getenv("HOME") ? getenv("HOME") : "");
  }
  fn(dir, arg);
  const char *data = getenv("XDG_DATA_DIRS");
  if (!data || !*data) {
    data = "/usr/local/share:/usr/share";
  }
  for (const char *p = data; *p;) {
    size_t len = strcspn(p, ":");
    if (len && (size_t)snprintf(dir, sizeof dir, "%.*s/applications", (int)len,
                                p) < sizeof dir) {
      fn(dir, arg);
    }
    p += len;
    p += *p == ':';
  }
}

typedef struct {
  CTUI_WM_APPS *a;
  const SCAN *sc;
  const char *const *ids; /* NULL: every file */
  int id_count;
} EACH;

static void scan_one(const char *dir, void *arg) {
  EACH *e = arg;
  if (!e->ids) {
    scan_dir(e->a, e->sc, dir, "", 0);
    return;
  }
  /* only the ids' own files, at the top of dir (an id from a subdir,
   * "kde-foo.desktop" as kde/foo.desktop, is left to the full scan) */
  for (int i = 0; i < e->id_count; i++) {
    char id[1024], path[4096 + 1024];
    size_t n = strlen(e->ids[i]);
    snprintf(id, sizeof id, "%s%s", e->ids[i],
             n >= 8 && strcmp(e->ids[i] + n - 8, ".desktop") == 0 ? ""
                                                                  : ".desktop");
    if (!strchr(id, '/') &&
        (size_t)snprintf(path, sizeof path, "%s/%s", dir, id) < sizeof path &&
        access(path, R_OK) == 0) {
      add_file(e->a, e->sc, path, id);
    }
  }
}

/* drops the deleted (Hidden=true) ones now that they've shadowed theirs,
 * sorts by name */
static void scan_done(CTUI_WM_APPS *a) {
  int k = 0;
  for (int i = 0; i < a->count; i++) {
    if (a->apps[i].exec) {
      a->apps[k++] = a->apps[i];
    } else {
      ctui_wm_app_free(&a->apps[i]);
    }
  }
  a->count = k;
  if (a->count) { /* apps is NULL without any */
    qsort(a->apps, (size_t)a->count, sizeof *a->apps, by_name);
  }
}

void ctui_wm_apps_scan(CTUI_WM_APPS *a, const char *const *dirs) {
  ctui_wm_apps_free(a);
  char lang[64];
  SCAN sc = scan_ctx(lang, sizeof lang);
  EACH e = {.a = a, .sc = &sc};
  each_dir(dirs, scan_one, &e);
  scan_done(a);
  ctui_logf(E_INF, "[CTUI_WM:APPS] - %d desktop entries indexed @ tick %d\n",
            a->count, ctui_tick_advance());
}

void ctui_wm_apps_scan_ids(CTUI_WM_APPS *a, const char *const *dirs,
                           const char *const *ids, int id_count) {
  ctui_wm_apps_free(a);
  char lang[64];
  SCAN sc = scan_ctx(lang, sizeof lang);
  EACH e = {.a = a, .sc = &sc, .ids = ids, .id_count = id_count};
  if (id_count > 0) {
    each_dir(dirs, scan_one, &e);
  }
  scan_done(a);
}

/* --- Exec --- */

typedef struct {
  char **v;
  int n, cap;
} ARGS;

static void args_push(ARGS *a, char *s) {
  if (a->n + 2 > a->cap) {
    a->cap = a->cap ? a->cap * 2 : 8;
    a->v = realloc(a->v, (size_t)a->cap * sizeof *a->v);
  }
  a->v[a->n++] = s;
  a->v[a->n] = NULL;
}

void ctui_wm_apps_argv_free(char **argv) {
  for (int i = 0; argv && argv[i]; i++) {
    free(argv[i]);
  }
  free(argv);
}

/* appends s to the growing word *w (length *n) */
static void word_add(char **w, size_t *n, const char *s, size_t len) {
  *w = realloc(*w, *n + len + 1);
  memcpy(*w + *n, s, len);
  *n += len;
  (*w)[*n] = '\0';
}

char **ctui_wm_apps_argv(const CTUI_WM_APP *app) {
  return ctui_wm_apps_argv_for(app, NULL);
}

char **ctui_wm_apps_action_argv(const CTUI_WM_APP *app, int i) {
  if (i < 0 || i >= app->action_count) {
    return NULL;
  }
  CTUI_WM_APP a = *app;
  a.exec = app->actions[i].exec;
  return ctui_wm_apps_argv_for(&a, NULL);
}

char **ctui_wm_apps_argv_for(const CTUI_WM_APP *app, const char *target) {
  ARGS a = {0};
  const char *p = app->exec;
  int placed = 0; /* target went in through a field code */
  for (;;) {
    while (*p == ' ' || *p == '\t') {
      p++;
    }
    if (!*p) {
      break;
    }
    char *w = NULL;
    size_t n = 0;
    int quoted = 0, codes_only = 1, dropped = 0;
    while (*p && (quoted || (*p != ' ' && *p != '\t'))) {
      if (*p == '"') {
        quoted = !quoted;
        codes_only = 0;
        word_add(&w, &n, "", 0);
        p++;
      } else if (quoted && *p == '\\' && p[1]) {
        word_add(&w, &n, p + 1, 1);
        codes_only = 0;
        p += 2;
      } else if (*p == '%' && p[1]) {
        char c = p[1];
        p += 2;
        if (c == '%') {
          word_add(&w, &n, "%", 1);
          codes_only = 0;
        } else if (c == 'c') {
          word_add(&w, &n, app->name, strlen(app->name));
          codes_only = 0;
        } else if (c == 'k') {
          const char *k = app->path ? app->path : "";
          word_add(&w, &n, k, strlen(k));
          codes_only = 0;
        } else if (c == 'i' && !quoted && !n && *app->icon) {
          args_push(&a, strdup("--icon"));
          word_add(&w, &n, app->icon, strlen(app->icon));
          codes_only = 0;
        } else if (target && !placed && !quoted && strchr("fFuU", c)) {
          /* never inside quotes (the spec forbids it there): Exec=sh -c
           * "tool %f" would make a file name part of a script. Dropped
           * there, and the target goes last as a word of its own. */
          word_add(&w, &n, target, strlen(target));
          codes_only = 0;
          placed = 1;
        } else {
          /* %f %F %u %U without a target (or a second one), and the
           * deprecated ones */
          dropped = 1;
        }
      } else {
        word_add(&w, &n, p, 1);
        codes_only = 0;
        p++;
      }
    }
    if (quoted) {
      free(w);
      ctui_wm_apps_argv_free(a.v);
      ctui_logf(E_WRN, "[CTUI_WM:APPS] - %s: unbalanced quote in Exec\n",
                app->id ? app->id : app->name);
      return NULL;
    }
    /* a word that was nothing but a dropped field code goes entirely */
    if (w && !(codes_only && dropped)) {
      args_push(&a, w);
    } else {
      free(w);
    }
  }
  if (!a.n) {
    free(a.v);
    return NULL;
  }
  /* an Exec that takes no file: the target goes last, as KDE's does */
  if (target && !placed) {
    args_push(&a, strdup(target));
  }
  return a.v;
}

/* --- windows --- */

int ctui_wm_apps_owns(const CTUI_WM_APP *app, const char *win_app,
                      const char *cls) {
  size_t n = strlen(app->id);
  if (n > 8 && strcmp(app->id + n - 8, ".desktop") == 0) {
    n -= 8;
  }
  if (win_app && *win_app &&
      ((strlen(win_app) == n && strncmp(win_app, app->id, n) == 0) ||
       strcmp(win_app, app->id) == 0)) {
    return 1;
  }
  if (!cls || !*cls) {
    return 0;
  }
  if (*app->wmclass && strcasecmp(cls, app->wmclass) == 0) {
    return 1;
  }
  return strlen(cls) == n && strncasecmp(cls, app->id, n) == 0;
}

const CTUI_WM_APP *ctui_wm_apps_owner(const CTUI_WM_APPS *a,
                                      const char *win_app, const char *cls) {
  /* the desktop file name first: a class can match more than one app */
  for (int pass = 0; pass < 2; pass++) {
    for (int i = 0; i < a->count; i++) {
      if (a->apps[i].exec &&
          ctui_wm_apps_owns(&a->apps[i], win_app, pass ? cls : NULL)) {
        return &a->apps[i];
      }
    }
  }
  return NULL;
}
