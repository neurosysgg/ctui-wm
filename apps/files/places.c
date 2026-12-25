#define _GNU_SOURCE

#include "places.h"

#include <ctype.h>
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static void add(CTUI_WM_FILES_PLACES *places, const char *label,
                const char *path) {
  if (places->count == CTUI_WM_FILES_PLACES_MAX) {
    return;
  }

  CTUI_WM_FILES_PLACE *item = &places->items[places->count++];
  snprintf(item->label, sizeof item->label, "%s", label);
  snprintf(item->path, sizeof item->path, "%s", path ? path : "");
  item->search = 0;
}

static int is_dir(const char *path) {
  struct stat file_info;
  return stat(path, &file_info) == 0 && S_ISDIR(file_info.st_mode);
}

void ctui_wm_files_url_decode(char *text) {
  char *out = text;
  for (; *text; text++) {
    if (text[0] == '%' && isxdigit((unsigned char)text[1]) &&
        isxdigit((unsigned char)text[2])) {
      char hex[3] = {text[1], text[2], 0};
      *out++ = (char)strtol(hex, NULL, 16);
      text += 2;
    }

    else {
      *out++ = *text;
    }
  }

  *out = '\0';
}

/* user-dirs.dirs' XDG_<NAME>_DIR="$HOME/..." lines, in the file's order
 * (templates and public left out: nobody browses to those) */
static void user_dirs(CTUI_WM_FILES_PLACES *places, const char *home,
                      const char *config) {
  char path[PATH_MAX];
  snprintf(path, sizeof path, "%s/user-dirs.dirs", config);
  FILE *file = fopen(path, "r");

  if (!file) {
    return;
  }

  char line[PATH_MAX + 64];
  while (fgets(line, sizeof line, file)) {
    char name[64];
    char value[PATH_MAX];

    if (sscanf(line, "XDG_%63[A-Z]_DIR=\"%4095[^\"]\"", name, value) != 2 ||
        !strcmp(name, "TEMPLATES") || !strcmp(name, "PUBLICSHARE")) {
      continue;
    }

    char dir[PATH_MAX];
    if (!strncmp(value, "$HOME", 5)) {
      snprintf(dir, sizeof dir, "%s%s", home, value + 5);
    }

    else {
      snprintf(dir, sizeof dir, "%s", value);
    }

    size_t len = strlen(dir);
    while (len > 1 && dir[len - 1] == '/') {
      dir[--len] = '\0'; /* "$HOME/" is $HOME */
    }

    if (strcmp(dir, home) == 0 || !is_dir(dir)) {
      continue; /* unset dirs point at $HOME */
    }

    const char *base = strrchr(dir, '/');
    add(places, base ? base + 1 : dir, dir);
  }

  fclose(file);
}

static void bookmarks(CTUI_WM_FILES_PLACES *places, const char *config) {
  char path[PATH_MAX];
  snprintf(path, sizeof path, "%s/gtk-3.0/bookmarks", config);
  FILE *file = fopen(path, "r");

  if (!file) {
    return;
  }

  int heading = 0;
  char line[PATH_MAX + 256];

  while (fgets(line, sizeof line, file)) {
    line[strcspn(line, "\n")] = '\0';
    if (strncmp(line, "file://", 7) != 0) {
      continue; /* sftp:// and friends: not ours */
    }

    char *url = line + 7;
    char *label = strchr(url, ' ');

    if (label) {
      *label++ = '\0';
    }

    ctui_wm_files_url_decode(url);
    if (!label || !*label) {
      const char *base = strrchr(url, '/');
      label = base && base[1] ? (char *)base + 1 : url;
    }

    if (!heading++) {
      add(places, "Bookmarks", NULL);
    }

    add(places, label, url);
  }

  fclose(file);
}

/* dir (a folder) holds anything */
static int has_entries(const char *dir) {
  DIR *folder = opendir(dir);
  if (!folder) {
    return 0;
  }

  struct dirent *entry;
  int any = 0;

  while (!any && (entry = readdir(folder))) {
    any = strcmp(entry->d_name, ".") != 0 && strcmp(entry->d_name, "..") != 0;
  }

  closedir(folder);
  return any;
}

/* a mounts table line's mount point, the table's \040 escapes decoded;
 * 0 if the line has none */
static int mount_dir(const char *line, char *dir) {
  char dev[PATH_MAX];
  if (sscanf(line, "%4095s %4095s", dev, dir) != 2) {
    return 0;
  }

  char *out = dir;
  for (char *text = dir; *text; text++) {
    if (text[0] == '\\' && text[1] >= '0' && text[1] <= '7' && text[2] &&
        text[3]) {
      *out++ = (char)(((text[1] - '0') << 6) | ((text[2] - '0') << 3) |
                      (text[3] - '0'));
      text += 3;
    }

    else {
      *out++ = *text;
    }
  }

  *out = '\0';
  return 1;
}

/* the drives' trashes with something in them, after the home trash */
static void drive_trashes(CTUI_WM_FILES_PLACES *places, const char *mounts,
                          const char *home_trash) {
  FILE *file = fopen(mounts, "r");
  if (!file) {
    return;
  }

  unsigned uid = (unsigned)getuid();
  char line[PATH_MAX * 2];

  while (fgets(line, sizeof line, file)) {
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
      for (int k = 0; !seen && k < places->count; k++) {
        seen = !strcmp(places->items[k].path, files[i]); /* a bind mount */
      }

      if (seen || !has_entries(files[i])) {
        continue;
      }

      char label[128];
      snprintf(label, sizeof label, "Trash on %s",
               *top ? strrchr(dir, '/') + 1 : "/");
      add(places, label, files[i]);
    }
  }

  fclose(file);
}

/* mount points under /run/media, /media, /mnt: removable drives, mostly */
static void devices(CTUI_WM_FILES_PLACES *places, const char *mounts) {
  FILE *file = fopen(mounts, "r");
  if (!file) {
    return;
  }

  int heading = 0;
  char line[PATH_MAX * 2];

  while (fgets(line, sizeof line, file)) {
    char dir[PATH_MAX];
    if (!mount_dir(line, dir)) {
      continue;
    }

    if (strncmp(dir, "/run/media/", 11) && strncmp(dir, "/media/", 7) &&
        strncmp(dir, "/mnt/", 5)) {
      continue;
    }

    if (!heading++) {
      add(places, "Devices", NULL);
    }

    const char *base = strrchr(dir, '/');
    add(places, base + 1, dir);
  }

  fclose(file);
}

void ctui_wm_files_places_load(CTUI_WM_FILES_PLACES *places, const char *home,
                               const char *config, const char *mounts,
                               const char *trash) {
  places->count = 0;
  add(places, "Places", NULL);
  add(places, "Home", home);
  user_dirs(places, home, config);
  add(places, "Root", "/");

  if (trash) {
    add(places, "Trash", trash);
  }

  drive_trashes(places, mounts, trash);
  bookmarks(places, config);
  devices(places, mounts);
}

void ctui_wm_files_places_searches(CTUI_WM_FILES_PLACES *places,
                                   const CTUI_WM_FILES_SAVED *saved) {
  int heading = -1;
  for (int i = 0; i < places->count && heading < 0; i++) {
    if (places->items[i].search) {
      heading = i - 1; /* the group's own heading is right above */
    }
  }

  if (heading >= 0) {
    places->count = heading;
  }

  if (!saved->count || places->count + 1 >= CTUI_WM_FILES_PLACES_MAX) {
    return;
  }

  add(places, "Searches", NULL);
  for (int i = 0; i < saved->count && places->count < CTUI_WM_FILES_PLACES_MAX;
       i++) {
    add(places, saved->items[i].name, saved->items[i].in);
    places->items[places->count - 1].search = i + 1;
  }
}
