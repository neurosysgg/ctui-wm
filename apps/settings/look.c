/* ctui-settings' Appearance model: see look.h */
#define _GNU_SOURCE /* strdup */
#include "look.h"

#include <dirent.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

static int is_dir(const char *path) {
  struct stat file_info;
  return stat(path, &file_info) == 0 && S_ISDIR(file_info.st_mode);
}

/* an icon theme's index.theme lists icon directories (a cursor-only
 * theme has none) */
static int has_icons(const char *dir) {
  char path[PATH_MAX];
  snprintf(path, sizeof path, "%s/index.theme", dir);
  FILE *file = fopen(path, "r");

  if (!file) {
    return 0;
  }

  char line[4096];
  int yes = 0;

  while (!yes && fgets(line, sizeof line, file)) {
    yes =
        strncmp(line, "Directories=", 12) == 0 && line[12] && line[12] != '\n';
  }

  fclose(file);
  return yes;
}

static int wanted(CTUI_WM_LOOK_KIND kind, const char *dir) {
  char sub[PATH_MAX];
  switch (kind) {
  case CTUI_WM_LOOK_GTK:
    snprintf(sub, sizeof sub, "%s/gtk-3.0", dir);
    if (is_dir(sub)) {
      return 1;
    }

    snprintf(sub, sizeof sub, "%s/gtk-4.0", dir);
    return is_dir(sub);
  case CTUI_WM_LOOK_ICONS:
    return has_icons(dir);
  case CTUI_WM_LOOK_CURSORS:
    snprintf(sub, sizeof sub, "%s/cursors", dir);
    return is_dir(sub);
  }

  return 0;
}

static int cmp(const void *a, const void *b) {
  const char *x = *(char *const *)a;
  const char *y = *(char *const *)b;
  int order = strcasecmp(x, y);

  return order ? order : strcmp(x, y);
}

char **ctui_wm_look_themes(CTUI_WM_LOOK_KIND kind) {
  const char *sub = kind == CTUI_WM_LOOK_GTK ? "themes" : "icons";
  const char *home = getenv("HOME");
  const char *data_home = getenv("XDG_DATA_HOME");
  const char *data_dirs = getenv("XDG_DATA_DIRS");
  char roots[16][PATH_MAX];
  int new_row = 0;

  if (home) {
    snprintf(roots[new_row++], PATH_MAX, "%s/.%s", home, sub);
  }

  if (data_home && *data_home) {
    snprintf(roots[new_row++], PATH_MAX, "%s/%s", data_home, sub);
  }

  else if (home) {
    snprintf(roots[new_row++], PATH_MAX, "%s/.local/share/%s", home, sub);
  }

  if (!data_dirs || !*data_dirs) {
    data_dirs = "/usr/local/share:/usr/share";
  }

  for (const char *cur = data_dirs; *cur && new_row < 16;) {
    size_t len = strcspn(cur, ":");
    if (len) {
      snprintf(roots[new_row++], PATH_MAX, "%.*s/%s", (int)len, cur, sub);
    }

    cur += len + (cur[len] == ':');
  }

  char **names = NULL;
  int count = 0;
  int cap = 0;

  for (int r = 0; r < new_row; r++) {
    DIR *folder = opendir(roots[r]);
    struct dirent *entry;

    while (folder && (entry = readdir(folder))) {
      if (entry->d_name[0] == '.' || strcmp(entry->d_name, "default") == 0) {
        continue;
      }

      char dir[PATH_MAX + 256];
      snprintf(dir, sizeof dir, "%s/%s", roots[r], entry->d_name);

      if (!wanted(kind, dir)) {
        continue;
      }

      int dup = 0;
      for (int i = 0; i < count && !dup; i++) {
        dup = strcmp(names[i], entry->d_name) == 0;
      }

      if (dup) {
        continue;
      }

      if (count + 1 >= cap) {
        int grown = cap ? cap * 2 : 32;
        char **groups = realloc(names, (size_t)grown * sizeof *names);

        if (!groups) {
          break;
        }

        names = groups;
        cap = grown;
      }

      names[count++] = strdup(entry->d_name);
    }

    if (folder) {
      closedir(folder);
    }
  }

  if (!names) {
    names = calloc(1, sizeof *names);
    return names;
  }

  qsort(names, (size_t)count, sizeof *names, cmp);
  names[count] = NULL;
  return names;
}

void ctui_wm_look_free(char **names) {
  for (int i = 0; names && names[i]; i++) {
    free(names[i]);
  }

  free(names);
}

void ctui_wm_look_quote(const char *text, char *out, size_t cap) {
  size_t len = 0;
  if (cap < 3) {
    return;
  }

  out[len++] = '\'';
  for (; *text && len + 3 < cap; text++) {
    if (*text == '\'' || *text == '\\') {
      out[len++] = '\\';
    }

    out[len++] = *text;
  }

  out[len++] = '\'';
  out[len] = '\0';
}

void ctui_wm_look_unquote(const char *text, char *out, size_t cap) {
  size_t len = 0;
  while (*text == ' ') {
    text++;
  }

  int quoted = *text == '\'' || *text == '"';
  char quote = *text;

  if (quoted) {
    text++;
  }

  for (; *text && *text != '\n' && len + 1 < cap; text++) {
    if (quoted && *text == '\\' && text[1]) {
      text++;
    }

    else if (quoted && *text == quote) {
      break;
    }

    out[len++] = *text;
  }

  out[len] = '\0';
}

const char *ctui_wm_look_ini_key(const char *key) {
  static const char *const MAP[][2] = {
      {"gtk-theme", "gtk-theme-name"},
      {"icon-theme", "gtk-icon-theme-name"},
      {"cursor-theme", "gtk-cursor-theme-name"},
      {"cursor-size", "gtk-cursor-theme-size"},
      {"font-name", "gtk-font-name"},
  };
  for (size_t i = 0; i < sizeof MAP / sizeof *MAP; i++) {
    if (strcmp(MAP[i][0], key) == 0) {
      return MAP[i][1];
    }
  }

  return NULL;
}
