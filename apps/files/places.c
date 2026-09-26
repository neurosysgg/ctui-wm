#define _GNU_SOURCE

#include "places.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

static void add(CTUI_WM_FILES_PLACES *pl, const char *label,
                const char *path) {
  if (pl->count == CTUI_WM_FILES_PLACES_MAX) {
    return;
  }
  CTUI_WM_FILES_PLACE *p = &pl->items[pl->count++];
  snprintf(p->label, sizeof p->label, "%s", label);
  snprintf(p->path, sizeof p->path, "%s", path ? path : "");
}

static int is_dir(const char *path) {
  struct stat st;
  return stat(path, &st) == 0 && S_ISDIR(st.st_mode);
}

void ctui_wm_files_url_decode(char *s) {
  char *o = s;
  for (; *s; s++) {
    if (s[0] == '%' && isxdigit((unsigned char)s[1]) &&
        isxdigit((unsigned char)s[2])) {
      char hex[3] = {s[1], s[2], 0};
      *o++ = (char)strtol(hex, NULL, 16);
      s += 2;
    } else {
      *o++ = *s;
    }
  }
  *o = '\0';
}

/* user-dirs.dirs' XDG_<NAME>_DIR="$HOME/..." lines, in the file's order
 * (templates and public left out: nobody browses to those) */
static void user_dirs(CTUI_WM_FILES_PLACES *pl, const char *home,
                      const char *config) {
  char path[PATH_MAX];
  snprintf(path, sizeof path, "%s/user-dirs.dirs", config);
  FILE *f = fopen(path, "r");
  if (!f) {
    return;
  }
  char line[PATH_MAX + 64];
  while (fgets(line, sizeof line, f)) {
    char name[64], value[PATH_MAX];
    if (sscanf(line, "XDG_%63[A-Z]_DIR=\"%4095[^\"]\"", name, value) != 2 ||
        !strcmp(name, "TEMPLATES") || !strcmp(name, "PUBLICSHARE")) {
      continue;
    }
    char dir[PATH_MAX];
    if (!strncmp(value, "$HOME", 5)) {
      snprintf(dir, sizeof dir, "%s%s", home, value + 5);
    } else {
      snprintf(dir, sizeof dir, "%s", value);
    }
    size_t n = strlen(dir);
    while (n > 1 && dir[n - 1] == '/') {
      dir[--n] = '\0'; /* "$HOME/" is $HOME */
    }
    if (strcmp(dir, home) == 0 || !is_dir(dir)) {
      continue; /* unset dirs point at $HOME */
    }
    const char *base = strrchr(dir, '/');
    add(pl, base ? base + 1 : dir, dir);
  }
  fclose(f);
}

static void bookmarks(CTUI_WM_FILES_PLACES *pl, const char *config) {
  char path[PATH_MAX];
  snprintf(path, sizeof path, "%s/gtk-3.0/bookmarks", config);
  FILE *f = fopen(path, "r");
  if (!f) {
    return;
  }
  int heading = 0;
  char line[PATH_MAX + 256];
  while (fgets(line, sizeof line, f)) {
    line[strcspn(line, "\n")] = '\0';
    if (strncmp(line, "file://", 7) != 0) {
      continue; /* sftp:// and friends: not ours */
    }
    char *url = line + 7, *label = strchr(url, ' ');
    if (label) {
      *label++ = '\0';
    }
    ctui_wm_files_url_decode(url);
    if (!label || !*label) {
      const char *base = strrchr(url, '/');
      label = base && base[1] ? (char *)base + 1 : url;
    }
    if (!heading++) {
      add(pl, "Bookmarks", NULL);
    }
    add(pl, label, url);
  }
  fclose(f);
}

/* mount points under /run/media, /media, /mnt: removable drives, mostly */
static void devices(CTUI_WM_FILES_PLACES *pl, const char *mounts) {
  FILE *f = fopen(mounts, "r");
  if (!f) {
    return;
  }
  int heading = 0;
  char line[PATH_MAX * 2];
  while (fgets(line, sizeof line, f)) {
    char dev[PATH_MAX], dir[PATH_MAX];
    if (sscanf(line, "%4095s %4095s", dev, dir) != 2) {
      continue;
    }
    /* the table writes a blank as \040 */
    char *o = dir;
    for (char *s = dir; *s; s++) {
      if (s[0] == '\\' && s[1] >= '0' && s[1] <= '7' && s[2] && s[3]) {
        *o++ = (char)(((s[1] - '0') << 6) | ((s[2] - '0') << 3) | (s[3] - '0'));
        s += 3;
      } else {
        *o++ = *s;
      }
    }
    *o = '\0';
    if (strncmp(dir, "/run/media/", 11) && strncmp(dir, "/media/", 7) &&
        strncmp(dir, "/mnt/", 5)) {
      continue;
    }
    if (!heading++) {
      add(pl, "Devices", NULL);
    }
    const char *base = strrchr(dir, '/');
    add(pl, base + 1, dir);
  }
  fclose(f);
}

void ctui_wm_files_places_load(CTUI_WM_FILES_PLACES *pl, const char *home,
                               const char *config, const char *mounts,
                               const char *trash) {
  pl->count = 0;
  add(pl, "Places", NULL);
  add(pl, "Home", home);
  user_dirs(pl, home, config);
  add(pl, "Root", "/");
  if (trash) {
    add(pl, "Trash", trash);
  }
  bookmarks(pl, config);
  devices(pl, mounts);
}
