/* strdup() is POSIX, not C11 */
#define _POSIX_C_SOURCE 200809L

#include "profile.h"

#include "xdg/ini.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#define SECTIONS 64

/* text's section names, in order, into names (up to SECTIONS): how many */
static int sections(const char *text, char names[][128]) {
  int count = 0;
  for (const char *cur = text; *cur && count < SECTIONS;) {
    while (*cur == ' ' || *cur == '\t') {
      cur++;
    }

    size_t len = strcspn(cur, "\r\n");
    if (*cur == '[') {
      const char *end = memchr(cur, ']', len);
      if (end && (size_t)(end - cur - 1) < sizeof *names) {
        memcpy(names[count], cur + 1, (size_t)(end - cur - 1));
        names[count++][end - cur - 1] = '\0';
      }
    }

    cur += len;
    cur += strspn(cur, "\r\n");
  }

  return count;
}

static int is_dir(const char *path) {
  struct stat file_info;
  return stat(path, &file_info) == 0 && S_ISDIR(file_info.st_mode);
}

/* the profile named in installs.ini/profiles.ini's text: its path into
 * rel, *relative set. 1, or 0 if they name none */
static int pick(const char *installs, const char *profiles, char *rel,
                size_t cap, int *relative) {
  char names[SECTIONS][128];
  int total = sections(installs, names);

  *relative = 1;
  for (int i = 0; i < total; i++) {
    if (ctui_wm_ini_get(installs, names[i], "Default", rel, cap) && rel[0]) {
      return 1;
    }
  }

  total = sections(profiles, names);
  for (int i = 0; i < total; i++) {
    if (!strncmp(names[i], "Install", 7) &&
        ctui_wm_ini_get(profiles, names[i], "Default", rel, cap) && rel[0]) {
      return 1;
    }
  }

  int marked = -1;
  int only = -1;
  int count = 0;
  char value[16];

  for (int i = 0; i < total; i++) {
    if (strncmp(names[i], "Profile", 7) != 0) {
      continue;
    }

    count++;
    only = i;

    if (marked < 0 &&
        ctui_wm_ini_get(profiles, names[i], "Default", value, sizeof value) &&
        !strcmp(value, "1")) {
      marked = i;
    }
  }

  int found = marked >= 0 ? marked : count == 1 ? only : -1;
  if (found < 0) {
    return 0;
  }

  if (!ctui_wm_ini_get(profiles, names[found], "Path", rel, cap) || !rel[0]) {
    return 0;
  }

  *relative = !(ctui_wm_ini_get(profiles, names[found], "IsRelative", value,
                                sizeof value) &&
                !strcmp(value, "0"));
  return 1;
}

int ctui_wm_moz_profile(const char *root, char *out, size_t cap, char *err,
                        size_t err_cap) {
  char path[4096];
  char rel[4096];
  snprintf(path, sizeof path, "%s/installs.ini", root);
  char *installs = ctui_wm_ini_load(path);
  snprintf(path, sizeof path, "%s/profiles.ini", root);
  char *profiles = ctui_wm_ini_load(path);
  int relative = 1;
  int ok = installs && profiles &&
           pick(installs, profiles, rel, sizeof rel, &relative);

  free(installs);
  free(profiles);

  if (!ok) {
    snprintf(err, err_cap, "%s: no profile in installs.ini or profiles.ini",
             root);
    return -1;
  }

  if ((size_t)snprintf(out, cap, "%s%s%s", relative ? root : "",
                       relative ? "/" : "", rel) >= cap) {
    snprintf(err, err_cap, "%s: the profile's path is too long", root);
    return -1;
  }

  if (!is_dir(out)) {
    snprintf(err, err_cap, "%s: no such profile folder", out);
    return -1;
  }

  return 0;
}
