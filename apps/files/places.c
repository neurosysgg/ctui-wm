#define _GNU_SOURCE

#include "places.h"

#include <ctype.h>
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static void add(CTUI_WM_FILES_PLACES *pl, const char *label, const char *path) {
  if (pl->count == CTUI_WM_FILES_PLACES_MAX) {
    return;
  }
  CTUI_WM_FILES_PLACE *p = &pl->items[pl->count++];
  snprintf(p->label, sizeof p->label, "%s", label);
  snprintf(p->path, sizeof p->path, "%s", path ? path : "");
  p->search = 0;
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

/* dir (a folder) holds anything */
static int has_entries(const char *dir) {
  DIR *d = opendir(dir);
  if (!d) {
    return 0;
  }
  struct dirent *e;
  int any = 0;
  while (!any && (e = readdir(d))) {
    any = strcmp(e->d_name, ".") != 0 && strcmp(e->d_name, "..") != 0;
  }
  closedir(d);
  return any;
}

/* a mounts table line's mount point, the table's \040 escapes decoded;
 * 0 if the line has none */
static int mount_dir(const char *line, char *dir) {
  char dev[PATH_MAX];
  if (sscanf(line, "%4095s %4095s", dev, dir) != 2) {
    return 0;
  }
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
  return 1;
}

/* the drives' trashes with something in them, after the home trash */
static void drive_trashes(CTUI_WM_FILES_PLACES *pl, const char *mounts,
                          const char *home_trash) {
  FILE *f = fopen(mounts, "r");
  if (!f) {
    return;
  }
  unsigned uid = (unsigned)getuid();
  char line[PATH_MAX * 2];
  while (fgets(line, sizeof line, f)) {
    char dir[PATH_MAX];
    /* the kernel's and systemd's own file systems hold no one's trash */
    if (!mount_dir(line, dir) || !strncmp(dir, "/proc", 5) ||
        !strncmp(dir, "/sys", 4) || !strncmp(dir, "/dev", 4) ||
        (!strncmp(dir, "/run", 4) && strncmp(dir, "/run/media/", 11))) {
      continue;
    }
    const char *top = strcmp(dir, "/") ? dir : "";
    char files[2][PATH_MAX + 48];
    snprintf(files[0], sizeof files[0], "%s/.Trash-%u/files", top, uid);
    snprintf(files[1], sizeof files[1], "%s/.Trash/%u/files", top, uid);
    for (int i = 0; i < 2; i++) {
      int seen = home_trash && !strcmp(files[i], home_trash);
      for (int k = 0; !seen && k < pl->count; k++) {
        seen = !strcmp(pl->items[k].path, files[i]); /* a bind mount */
      }
      if (seen || !has_entries(files[i])) {
        continue;
      }
      char label[128];
      snprintf(label, sizeof label, "Trash on %s",
               *top ? strrchr(dir, '/') + 1 : "/");
      add(pl, label, files[i]);
    }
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
    char dir[PATH_MAX];
    if (!mount_dir(line, dir)) {
      continue;
    }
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
  drive_trashes(pl, mounts, trash);
  bookmarks(pl, config);
  devices(pl, mounts);
}

void ctui_wm_files_places_searches(CTUI_WM_FILES_PLACES *pl,
                                   const CTUI_WM_FILES_SAVED *s) {
  int heading = -1;
  for (int i = 0; i < pl->count && heading < 0; i++) {
    if (pl->items[i].search) {
      heading = i - 1; /* the group's own heading is right above */
    }
  }
  if (heading >= 0) {
    pl->count = heading;
  }
  if (!s->count || pl->count + 1 >= CTUI_WM_FILES_PLACES_MAX) {
    return;
  }
  add(pl, "Searches", NULL);
  for (int i = 0; i < s->count && pl->count < CTUI_WM_FILES_PLACES_MAX; i++) {
    add(pl, s->items[i].name, s->items[i].in);
    pl->items[pl->count - 1].search = i + 1;
  }
}
