/* getline() and strdup() are POSIX, not C11 */
#define _POSIX_C_SOURCE 200809L

#include "xdg/icontheme.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#define CTUI_WM_ICON_MAX_BASES 16
#define CTUI_WM_ICON_MAX_THEMES 16

typedef enum { FIXED, SCALABLE, THRESHOLD } DIR_TYPE;

typedef struct {
  char *name;
  int size, min, max, threshold, scale;
  DIR_TYPE type;
} SUBDIR;

/* a theme's index.theme, read once per lookup */
typedef struct {
  char *name;
  int installed;
  SUBDIR *dirs;
  int count;
  char *inherits;
} THEME;

typedef struct {
  char *bases[CTUI_WM_ICON_MAX_BASES];
  int base_count;
  THEME themes[CTUI_WM_ICON_MAX_THEMES];
  int theme_count;
  /* themes already searched for this name, so an Inherits loop ends */
  const char *seen[CTUI_WM_ICON_MAX_THEMES];
  int seen_count;
} SEARCH;

static const char *const EXTS[] = {"png", "svg", "xpm"};

static int is_file(const char *path) {
  struct stat st;
  return stat(path, &st) == 0 && S_ISREG(st.st_mode);
}

static void add_base(SEARCH *s, const char *fmt, const char *a, const char *b) {
  if (s->base_count >= CTUI_WM_ICON_MAX_BASES || !a || !*a) {
    return;
  }
  size_t len = strlen(fmt) + strlen(a) + (b ? strlen(b) : 0) + 1;
  char *p = malloc(len);
  snprintf(p, len, fmt, a, b ? b : "");
  s->bases[s->base_count++] = p;
}

static void bases_init(SEARCH *s) {
  const char *home = getenv("HOME");
  add_base(s, "%s/.icons", home, NULL);
  const char *data = getenv("XDG_DATA_HOME");
  if (data && *data) {
    add_base(s, "%s/icons", data, NULL);
  } else {
    add_base(s, "%s/.local/share/icons", home, NULL);
  }
  const char *dirs = getenv("XDG_DATA_DIRS");
  char *copy = strdup(dirs && *dirs ? dirs : "/usr/local/share:/usr/share");
  for (char *save = NULL, *d = strtok_r(copy, ":", &save); d;
       d = strtok_r(NULL, ":", &save)) {
    add_base(s, "%s/icons", d, NULL);
  }
  free(copy);
  add_base(s, "%s", "/usr/share/pixmaps", NULL);
}

static void search_free(SEARCH *s) {
  for (int i = 0; i < s->base_count; i++) {
    free(s->bases[i]);
  }
  for (int i = 0; i < s->theme_count; i++) {
    THEME *t = &s->themes[i];
    for (int k = 0; k < t->count; k++) {
      free(t->dirs[k].name);
    }
    free(t->dirs);
    free(t->inherits);
    free(t->name);
  }
}

static char *trim(char *s) {
  while (*s == ' ' || *s == '\t') {
    s++;
  }
  size_t n = strlen(s);
  while (n && (s[n - 1] == '\n' || s[n - 1] == '\r' || s[n - 1] == ' ')) {
    s[--n] = '\0';
  }
  return s;
}

/* the value of key in [section] of an INI file (malloc'd), NULL if none */
static char *ini_get(const char *path, const char *section, const char *key) {
  FILE *f = fopen(path, "r");
  if (!f) {
    return NULL;
  }
  char *line = NULL, *value = NULL;
  size_t cap = 0;
  int in = 0;
  size_t klen = strlen(key);
  while (!value && getline(&line, &cap, f) > 0) {
    char *l = trim(line);
    if (*l == '[') {
      char *end = strchr(l, ']');
      in = end && (size_t)(end - l - 1) == strlen(section) &&
           strncmp(l + 1, section, strlen(section)) == 0;
    } else if (in && strncmp(l, key, klen) == 0) {
      char *v = trim(l + klen);
      if (*v == '=') {
        value = strdup(trim(v + 1));
      }
    }
  }
  free(line);
  fclose(f);
  return value;
}

/* one [section] of an index.theme, as far as we care */
typedef struct {
  char *name;
  SUBDIR d;
  int has_size;
} SECTION;

static void set_field(SUBDIR *d, int *has_size, const char *key,
                      const char *v) {
  if (strcmp(key, "Size") == 0) {
    d->size = atoi(v);
    *has_size = 1;
  } else if (strcmp(key, "Type") == 0) {
    d->type = strcmp(v, "Fixed") == 0      ? FIXED
              : strcmp(v, "Scalable") == 0 ? SCALABLE
                                           : THRESHOLD;
  } else if (strcmp(key, "MinSize") == 0) {
    d->min = atoi(v);
  } else if (strcmp(key, "MaxSize") == 0) {
    d->max = atoi(v);
  } else if (strcmp(key, "Threshold") == 0) {
    d->threshold = atoi(v);
  } else if (strcmp(key, "Scale") == 0) {
    d->scale = atoi(v);
  }
}

/* reads index into t: every section in one pass, then the Directories (+
 * ScaledDirectories) that have one with a Size, in the listed order */
static void parse_index(const char *index, THEME *t) {
  FILE *f = fopen(index, "r");
  if (!f) {
    return;
  }
  SECTION *secs = NULL;
  int nsec = 0, cur = -1; /* cur: -1 none, -2 [Icon Theme] */
  char *dirlist[2] = {NULL, NULL};
  char *line = NULL;
  size_t cap = 0;
  while (getline(&line, &cap, f) > 0) {
    char *l = trim(line);
    char *eq;
    if (*l == '[') {
      char *end = strchr(l, ']');
      if (!end) {
        cur = -1;
        continue;
      }
      *end = '\0';
      if (strcmp(l + 1, "Icon Theme") == 0) {
        cur = -2;
        continue;
      }
      secs = realloc(secs, (size_t)(nsec + 1) * sizeof(*secs));
      secs[nsec] = (SECTION){.name = strdup(l + 1),
                             .d = {.threshold = 2,
                                   .scale = 1,
                                   .type = THRESHOLD,
                                   .min = -1,
                                   .max = -1}};
      cur = nsec++;
    } else if (cur != -1 && (eq = strchr(l, '='))) {
      *eq = '\0';
      char *key = trim(l), *v = trim(eq + 1);
      if (cur >= 0) {
        set_field(&secs[cur].d, &secs[cur].has_size, key, v);
      } else if (strcmp(key, "Inherits") == 0 && !t->inherits) {
        t->inherits = strdup(v);
      } else if (strcmp(key, "Directories") == 0 && !dirlist[0]) {
        dirlist[0] = strdup(v);
      } else if (strcmp(key, "ScaledDirectories") == 0 && !dirlist[1]) {
        dirlist[1] = strdup(v);
      }
    }
  }
  free(line);
  fclose(f);
  for (int pass = 0; pass < 2; pass++) {
    for (char *save = NULL,
              *d = dirlist[pass] ? strtok_r(dirlist[pass], ",", &save) : NULL;
         d; d = strtok_r(NULL, ",", &save)) {
      d = trim(d);
      for (int i = 0; i < nsec; i++) {
        if (secs[i].has_size && strcmp(secs[i].name, d) == 0) {
          SUBDIR sd = secs[i].d;
          sd.min = sd.min < 0 ? sd.size : sd.min;
          sd.max = sd.max < 0 ? sd.size : sd.max;
          sd.name = strdup(d);
          t->dirs = realloc(t->dirs, (size_t)(t->count + 1) * sizeof(*t->dirs));
          t->dirs[t->count++] = sd;
          break;
        }
      }
    }
    free(dirlist[pass]);
  }
  for (int i = 0; i < nsec; i++) {
    free(secs[i].name);
  }
  free(secs);
}

/* theme's index, loaded on first use; NULL if it isn't installed */
static const THEME *load_theme(SEARCH *s, const char *theme) {
  for (int i = 0; i < s->theme_count; i++) {
    if (strcmp(s->themes[i].name, theme) == 0) {
      return s->themes[i].installed ? &s->themes[i] : NULL;
    }
  }
  if (s->theme_count >= CTUI_WM_ICON_MAX_THEMES) {
    return NULL;
  }
  THEME *t = &s->themes[s->theme_count++];
  *t = (THEME){.name = strdup(theme)};
  char index[4096];
  for (int b = 0; !t->installed && b < s->base_count; b++) {
    snprintf(index, sizeof index, "%s/%s/index.theme", s->bases[b], theme);
    t->installed = is_file(index);
  }
  if (t->installed) {
    parse_index(index, t);
  }
  return t->installed ? t : NULL;
}

/* the spec's DirectorySizeDistance (0: DirectoryMatchesSize), at scale 1 */
static int distance(const SUBDIR *d, int size) {
  int lo, hi;
  switch (d->type) {
  case FIXED:
    return abs(d->size * d->scale - size);
  case SCALABLE:
    lo = d->min;
    hi = d->max;
    break;
  default:
    lo = d->size - d->threshold;
    hi = d->size + d->threshold;
    break;
  }
  if (size < lo * d->scale) {
    return d->min * d->scale - size;
  }
  if (size > hi * d->scale) {
    return size - d->max * d->scale;
  }
  return 0;
}

/* name in theme itself (not its parents): an exact size, else the
 * closest. 1 if found */
static int lookup(const SEARCH *s, const SUBDIR *dirs, int count,
                  const char *theme, const char *name, int size, char *out,
                  size_t cap) {
  int best = -1;
  char path[4096];
  /* scale-1 directories first: exactly our size ends the search */
  for (int want_exact = 1; want_exact >= 0; want_exact--) {
    for (int i = 0; i < count; i++) {
      const SUBDIR *d = &dirs[i];
      int dist = distance(d, size);
      if ((want_exact && (dist != 0 || d->scale != 1)) ||
          (!want_exact && best >= 0 && dist >= best)) {
        continue;
      }
      for (int b = 0; b < s->base_count; b++) {
        for (size_t e = 0; e < sizeof EXTS / sizeof *EXTS; e++) {
          snprintf(path, sizeof path, "%s/%s/%s/%s.%s", s->bases[b], theme,
                   d->name, name, EXTS[e]);
          if (!is_file(path)) {
            continue;
          }
          snprintf(out, cap, "%s", path);
          if (want_exact) {
            return 1;
          }
          best = dist;
          goto next_dir;
        }
      }
    next_dir:;
    }
  }
  return best >= 0;
}

static int seen(SEARCH *s, const char *theme) {
  for (int i = 0; i < s->seen_count; i++) {
    if (strcmp(s->seen[i], theme) == 0) {
      return 1;
    }
  }
  if (s->seen_count < CTUI_WM_ICON_MAX_THEMES) {
    s->seen[s->seen_count++] = theme;
  }
  return 0;
}

/* name in theme t, else shortened by its last "-part" until one is
 * found: in each theme before going on to the next, as KDE and GTK do (a
 * theme's jetbrains-clion beats hicolor's jetbrains-clion-<uuid>) */
static int lookup_names(const SEARCH *s, const THEME *t, const char *name,
                        int size, char *out, size_t cap) {
  char n[256];
  snprintf(n, sizeof n, "%s", name);
  for (;;) {
    if (lookup(s, t->dirs, t->count, t->name, n, size, out, cap)) {
      return 1;
    }
    char *dash = strrchr(n, '-');
    if (!dash || dash == n) {
      return 0;
    }
    *dash = '\0';
  }
}

/* theme, then its parents depth first. hicolor only when asked for: it's
 * searched last whoever inherits it (as KDE does) */
static int find_in(SEARCH *s, const char *theme, const char *name, int size,
                   int hicolor, char *out, size_t cap) {
  if (!hicolor && strcmp(theme, "hicolor") == 0) {
    return 0;
  }
  const THEME *t = load_theme(s, theme);
  if (!t || seen(s, t->name)) {
    return 0;
  }
  if (lookup_names(s, t, name, size, out, cap)) {
    return 1;
  }
  if (!t->inherits) {
    return 0;
  }
  char *copy = strdup(t->inherits);
  int found = 0;
  for (char *save = NULL, *p = strtok_r(copy, ",", &save); p && !found;
       p = strtok_r(NULL, ",", &save)) {
    found = find_in(s, trim(p), name, size, 0, out, cap);
  }
  free(copy);
  return found;
}

int ctui_wm_icontheme_find(const char *theme, const char *name, int size,
                           char *out, size_t cap) {
  if (!name || !*name || strchr(name, '/')) {
    return -1;
  }
  char user[256];
  if (!theme || !*theme) {
    ctui_wm_icontheme_default(user, sizeof user);
    theme = user;
  }
  SEARCH s = {0};
  bases_init(&s);
  int found = find_in(&s, theme, name, size, 0, out, cap) ||
              find_in(&s, "hicolor", name, size, 1, out, cap);
  /* unthemed icons sit right in a base dir (/usr/share/pixmaps) */
  char n[256];
  snprintf(n, sizeof n, "%s", name);
  while (!found) {
    for (int b = 0; !found && b < s.base_count; b++) {
      for (size_t e = 0; !found && e < sizeof EXTS / sizeof *EXTS; e++) {
        char path[4096];
        snprintf(path, sizeof path, "%s/%s.%s", s.bases[b], n, EXTS[e]);
        if (is_file(path)) {
          snprintf(out, cap, "%s", path);
          found = 1;
        }
      }
    }
    char *dash = strrchr(n, '-');
    if (found || !dash || dash == n) {
      break;
    }
    *dash = '\0';
  }
  search_free(&s);
  return found ? 0 : -1;
}

void ctui_wm_icontheme_default(char *out, size_t cap) {
  const char *xdg = getenv("XDG_CONFIG_HOME");
  const char *home = getenv("HOME");
  char dir[4096];
  if (xdg && *xdg) {
    snprintf(dir, sizeof dir, "%s", xdg);
  } else {
    snprintf(dir, sizeof dir, "%s/.config", home ? home : "");
  }
  static const struct {
    const char *file, *section, *key;
  } SOURCES[] = {
      {"kdeglobals", "Icons", "Theme"},
      {"kdedefaults/kdeglobals", "Icons", "Theme"},
      {"gtk-3.0/settings.ini", "Settings", "gtk-icon-theme-name"},
      {"gtk-4.0/settings.ini", "Settings", "gtk-icon-theme-name"},
  };
  for (size_t i = 0; i < sizeof SOURCES / sizeof *SOURCES; i++) {
    char path[4096 + 64];
    snprintf(path, sizeof path, "%s/%s", dir, SOURCES[i].file);
    char *v = ini_get(path, SOURCES[i].section, SOURCES[i].key);
    if (v && *v) {
      snprintf(out, cap, "%s", v);
      free(v);
      return;
    }
    free(v);
  }
  snprintf(out, cap, "hicolor");
}
