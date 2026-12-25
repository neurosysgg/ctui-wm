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
  struct stat file_info;
  return stat(path, &file_info) == 0 && S_ISREG(file_info.st_mode);
}

static void add_base(SEARCH *search, const char *fmt, const char *a,
                     const char *b) {
  if (search->base_count >= CTUI_WM_ICON_MAX_BASES || !a || !*a) {
    return;
  }

  size_t len = strlen(fmt) + strlen(a) + (b ? strlen(b) : 0) + 1;
  char *buf = malloc(len);

  snprintf(buf, len, fmt, a, b ? b : "");
  search->bases[search->base_count++] = buf;
}

static void bases_init(SEARCH *search) {
  const char *home = getenv("HOME");
  add_base(search, "%s/.icons", home, NULL);
  const char *data = getenv("XDG_DATA_HOME");

  if (data && *data) {
    add_base(search, "%s/icons", data, NULL);
  }

  else {
    add_base(search, "%s/.local/share/icons", home, NULL);
  }

  const char *dirs = getenv("XDG_DATA_DIRS");
  char *copy = strdup(dirs && *dirs ? dirs : "/usr/local/share:/usr/share");

  for (char *save = NULL, *part = strtok_r(copy, ":", &save); part;
       part = strtok_r(NULL, ":", &save)) {
    add_base(search, "%s/icons", part, NULL);
  }

  free(copy);
  add_base(search, "%s", "/usr/share/pixmaps", NULL);
}

static void search_free(SEARCH *search) {
  for (int i = 0; i < search->base_count; i++) {
    free(search->bases[i]);
  }

  for (int i = 0; i < search->theme_count; i++) {
    THEME *theme = &search->themes[i];
    for (int k = 0; k < theme->count; k++) {
      free(theme->dirs[k].name);
    }

    free(theme->dirs);
    free(theme->inherits);
    free(theme->name);
  }
}

static char *trim(char *text) {
  while (*text == ' ' || *text == '\t') {
    text++;
  }

  size_t len = strlen(text);
  while (len && (text[len - 1] == '\n' || text[len - 1] == '\r' ||
                 text[len - 1] == ' ')) {
    text[--len] = '\0';
  }

  return text;
}

/* the value of key in [section] of an INI file (malloc'd), NULL if none */
static char *ini_get(const char *path, const char *section, const char *key) {
  FILE *file = fopen(path, "r");
  if (!file) {
    return NULL;
  }

  char *line = NULL;
  char *value = NULL;
  size_t cap = 0;
  int in = 0;
  size_t klen = strlen(key);

  while (!value && getline(&line, &cap, file) > 0) {
    char *text = trim(line);
    if (*text == '[') {
      char *end = strchr(text, ']');
      in = end && (size_t)(end - text - 1) == strlen(section) &&
           strncmp(text + 1, section, strlen(section)) == 0;
    }

    else if (in && strncmp(text, key, klen) == 0) {
      char *val = trim(text + klen);
      if (*val == '=') {
        value = strdup(trim(val + 1));
      }
    }
  }

  free(line);
  fclose(file);
  return value;
}

/* one [section] of an index.theme, as far as we care */
typedef struct {
  char *name;
  SUBDIR d;
  int has_size;
} SECTION;

static void set_field(SUBDIR *subdir, int *has_size, const char *key,
                      const char *value) {
  if (strcmp(key, "Size") == 0) {
    subdir->size = atoi(value);
    *has_size = 1;
  }

  else if (strcmp(key, "Type") == 0) {
    subdir->type = strcmp(value, "Fixed") == 0      ? FIXED
                   : strcmp(value, "Scalable") == 0 ? SCALABLE
                                                    : THRESHOLD;
  }

  else if (strcmp(key, "MinSize") == 0) {
    subdir->min = atoi(value);
  }

  else if (strcmp(key, "MaxSize") == 0) {
    subdir->max = atoi(value);
  }

  else if (strcmp(key, "Threshold") == 0) {
    subdir->threshold = atoi(value);
  }

  else if (strcmp(key, "Scale") == 0) {
    subdir->scale = atoi(value);
  }
}

/* reads index into `theme`: every section in one pass, then the Directories (+
 * ScaledDirectories) that have one with a Size, in the listed order */
static void parse_index(const char *index, THEME *theme) {
  FILE *file = fopen(index, "r");
  if (!file) {
    return;
  }

  SECTION *secs = NULL;
  /* cur: -1 none, -2 [Icon Theme] */
  int nsec = 0;
  int cur = -1;
  char *dirlist[2] = {NULL, NULL};
  char *line = NULL;
  size_t cap = 0;

  while (getline(&line, &cap, file) > 0) {
    char *value = trim(line);
    char *equals;

    if (*value == '[') {
      char *end = strchr(value, ']');
      if (!end) {
        cur = -1;
        continue;
      }

      *end = '\0';
      if (strcmp(value + 1, "Icon Theme") == 0) {
        cur = -2;
        continue;
      }

      secs = realloc(secs, (size_t)(nsec + 1) * sizeof(*secs));
      secs[nsec] = (SECTION){.name = strdup(value + 1),
                             .d = {.threshold = 2,
                                   .scale = 1,
                                   .type = THRESHOLD,
                                   .min = -1,
                                   .max = -1}};
      cur = nsec++;
    }

    else if (cur != -1 && (equals = strchr(value, '='))) {
      *equals = '\0';
      char *key = trim(value);
      char *text = trim(equals + 1);

      if (cur >= 0) {
        set_field(&secs[cur].d, &secs[cur].has_size, key, text);
      }

      else if (strcmp(key, "Inherits") == 0 && !theme->inherits) {
        theme->inherits = strdup(text);
      }

      else if (strcmp(key, "Directories") == 0 && !dirlist[0]) {
        dirlist[0] = strdup(text);
      }

      else if (strcmp(key, "ScaledDirectories") == 0 && !dirlist[1]) {
        dirlist[1] = strdup(text);
      }
    }
  }

  free(line);
  fclose(file);

  for (int pass = 0; pass < 2; pass++) {
    for (char *save = NULL, *part = dirlist[pass]
                                        ? strtok_r(dirlist[pass], ",", &save)
                                        : NULL;
         part; part = strtok_r(NULL, ",", &save)) {
      part = trim(part);
      for (int i = 0; i < nsec; i++) {
        if (secs[i].has_size && strcmp(secs[i].name, part) == 0) {
          SUBDIR subdir = secs[i].d;
          subdir.min = subdir.min < 0 ? subdir.size : subdir.min;
          subdir.max = subdir.max < 0 ? subdir.size : subdir.max;
          subdir.name = strdup(part);
          theme->dirs = realloc(theme->dirs, (size_t)(theme->count + 1) *
                                                 sizeof(*theme->dirs));
          theme->dirs[theme->count++] = subdir;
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
static const THEME *load_theme(SEARCH *search, const char *theme) {
  for (int i = 0; i < search->theme_count; i++) {
    if (strcmp(search->themes[i].name, theme) == 0) {
      return search->themes[i].installed ? &search->themes[i] : NULL;
    }
  }

  if (search->theme_count >= CTUI_WM_ICON_MAX_THEMES) {
    return NULL;
  }

  THEME *loaded = &search->themes[search->theme_count++];
  *loaded = (THEME){.name = strdup(theme)};
  char index[4096];

  for (int base = 0; !loaded->installed && base < search->base_count; base++) {
    snprintf(index, sizeof index, "%s/%s/index.theme", search->bases[base],
             theme);
    loaded->installed = is_file(index);
  }

  if (loaded->installed) {
    parse_index(index, loaded);
  }

  return loaded->installed ? loaded : NULL;
}

/* the spec's DirectorySizeDistance (0: DirectoryMatchesSize), at scale 1 */
static int distance(const SUBDIR *subdir, int size) {
  int lo;
  int hi;

  switch (subdir->type) {
  case FIXED:
    return abs(subdir->size * subdir->scale - size);
  case SCALABLE:
    lo = subdir->min;
    hi = subdir->max;
    break;
  default:
    lo = subdir->size - subdir->threshold;
    hi = subdir->size + subdir->threshold;
    break;
  }

  if (size < lo * subdir->scale) {
    return subdir->min * subdir->scale - size;
  }

  if (size > hi * subdir->scale) {
    return size - subdir->max * subdir->scale;
  }

  return 0;
}

/* name in theme itself (not its parents): an exact size, else the
 * closest. 1 if found */
static int lookup(const SEARCH *search, const SUBDIR *dirs, int count,
                  const char *theme, const char *name, int size, char *out,
                  size_t cap) {
  int best = -1;
  char path[4096];

  /* scale-1 directories first: exactly our size ends the search */
  for (int want_exact = 1; want_exact >= 0; want_exact--) {
    for (int i = 0; i < count; i++) {
      const SUBDIR *dir = &dirs[i];
      int dist = distance(dir, size);

      if ((want_exact && (dist != 0 || dir->scale != 1)) ||
          (!want_exact && best >= 0 && dist >= best)) {
        continue;
      }

      for (int base = 0; base < search->base_count; base++) {
        for (size_t end = 0; end < sizeof EXTS / sizeof *EXTS; end++) {
          snprintf(path, sizeof path, "%s/%s/%s/%s.%s", search->bases[base],
                   theme, dir->name, name, EXTS[end]);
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

static int seen(SEARCH *search, const char *theme) {
  for (int i = 0; i < search->seen_count; i++) {
    if (strcmp(search->seen[i], theme) == 0) {
      return 1;
    }
  }

  if (search->seen_count < CTUI_WM_ICON_MAX_THEMES) {
    search->seen[search->seen_count++] = theme;
  }

  return 0;
}

/* name in `theme`, else shortened by its last "-part" until one is
 * found: in each theme before going on to the next, as KDE and GTK do (a
 * theme's jetbrains-clion beats hicolor's jetbrains-clion-<uuid>) */
static int lookup_names(const SEARCH *search, const THEME *theme,
                        const char *name, int size, char *out, size_t cap) {
  char name_buf[256];
  snprintf(name_buf, sizeof name_buf, "%s", name);

  for (;;) {
    if (lookup(search, theme->dirs, theme->count, theme->name, name_buf, size,
               out, cap)) {
      return 1;
    }

    char *dash = strrchr(name_buf, '-');
    if (!dash || dash == name_buf) {
      return 0;
    }

    *dash = '\0';
  }
}

/* theme, then its parents depth first. hicolor only when asked for: it's
 * searched last whoever inherits it (as KDE does) */
static int find_in(SEARCH *search, const char *theme, const char *name,
                   int size, int hicolor, char *out, size_t cap) {
  if (!hicolor && strcmp(theme, "hicolor") == 0) {
    return 0;
  }

  const THEME *loaded = load_theme(search, theme);
  if (!loaded || seen(search, loaded->name)) {
    return 0;
  }

  if (lookup_names(search, loaded, name, size, out, cap)) {
    return 1;
  }

  if (!loaded->inherits) {
    return 0;
  }

  char *copy = strdup(loaded->inherits);
  int found = 0;

  for (char *save = NULL, *part = strtok_r(copy, ",", &save); part && !found;
       part = strtok_r(NULL, ",", &save)) {
    found = find_in(search, trim(part), name, size, 0, out, cap);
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

  SEARCH search = {0};
  bases_init(&search);
  int found = find_in(&search, theme, name, size, 0, out, cap) ||
              find_in(&search, "hicolor", name, size, 1, out, cap);
  /* unthemed icons sit right in a base dir (/usr/share/pixmaps) */
  char name_buf[256];

  snprintf(name_buf, sizeof name_buf, "%s", name);
  while (!found) {
    for (int base = 0; !found && base < search.base_count; base++) {
      for (size_t end = 0; !found && end < sizeof EXTS / sizeof *EXTS; end++) {
        char path[4096];
        snprintf(path, sizeof path, "%s/%s.%s", search.bases[base], name_buf,
                 EXTS[end]);

        if (is_file(path)) {
          snprintf(out, cap, "%s", path);
          found = 1;
        }
      }
    }

    char *dash = strrchr(name_buf, '-');
    if (found || !dash || dash == name_buf) {
      break;
    }

    *dash = '\0';
  }

  search_free(&search);
  return found ? 0 : -1;
}

void ctui_wm_icontheme_default(char *out, size_t cap) {
  const char *xdg = getenv("XDG_CONFIG_HOME");
  const char *home = getenv("HOME");
  char dir[4096];

  if (xdg && *xdg) {
    snprintf(dir, sizeof dir, "%s", xdg);
  }

  else {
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
    char *value = ini_get(path, SOURCES[i].section, SOURCES[i].key);

    if (value && *value) {
      snprintf(out, cap, "%s", value);
      free(value);
      return;
    }

    free(value);
  }

  snprintf(out, cap, "hicolor");
}
