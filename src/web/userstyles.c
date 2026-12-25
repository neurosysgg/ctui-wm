/* The user's own style sheets (userstyles.h). */
#define _GNU_SOURCE

#include "userstyles.h"

#include "ctui.h"

#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

/* a folder's worth; a sheet bigger than this is left out */
#define FILES_MAX 256
#define FILE_MAX (1 << 20)

typedef struct CTUI_WM_USERSHEET {
  char *name;
  char *text;
  size_t len;
  long long mtime_ns;
  long long size;
} SHEET;

int ctui_wm_userstyles_path(char *out, size_t cap) {
  const char *xdg = getenv("XDG_CONFIG_HOME");
  const char *home = getenv("HOME");
  int written =
      xdg && xdg[0] == '/' ? snprintf(out, cap, "%s/ctui-web/styles", xdg)
      : home && home[0] ? snprintf(out, cap, "%s/.config/ctui-web/styles", home)
                        : -1;

  return written < 0 || (size_t)written >= cap ? -1 : 0;
}

static void sheet_free(SHEET *sheet) {
  free(sheet->name);
  free(sheet->text);
}

void ctui_wm_userstyles_close(CTUI_WM_USERSTYLES *us) {
  for (int i = 0; i < us->n; i++) {
    sheet_free(&us->v[i]);
  }

  free(us->v);
  free(us->dir);
  memset(us, 0, sizeof *us);
}

int ctui_wm_userstyles_open(CTUI_WM_USERSTYLES *us, const char *dir) {
  ctui_wm_userstyles_close(us);
  if (!dir || !(us->dir = strdup(dir))) {
    return dir ? -1 : 0;
  }

  ctui_wm_userstyles_refresh(us);
  return 0;
}

static int css_name(const char *name) {
  size_t len = strlen(name);
  return name[0] != '.' && len > 4 && !strcmp(name + len - 4, ".css");
}

static int by_name(const void *a, const void *b) {
  return strcmp(*(char *const *)a, *(char *const *)b);
}

/* path's text (a regular file, FILE_MAX at most), NULL else */
static char *slurp(const char *path, size_t *len) {
  FILE *file = fopen(path, "rb");
  if (!file) {
    return NULL;
  }

  char *buf = malloc(FILE_MAX + 1);
  size_t got = buf ? fread(buf, 1, FILE_MAX + 1, file) : 0;

  fclose(file);
  if (!buf || got > FILE_MAX) {
    free(buf);
    return NULL;
  }

  buf[got] = '\0';
  *len = got;
  return buf;
}

int ctui_wm_userstyles_refresh(CTUI_WM_USERSTYLES *us) {
  if (!us->dir) {
    return 0;
  }

  char *names[FILES_MAX];
  int name_count = 0;
  DIR *folder = opendir(us->dir);

  for (struct dirent *entry;
       folder && (entry = readdir(folder)) && name_count < FILES_MAX;) {
    if (css_name(entry->d_name) &&
        (names[name_count] = strdup(entry->d_name))) {
      name_count++;
    }
  }

  if (folder) {
    closedir(folder);
  }

  if (name_count) {
    qsort(names, (size_t)name_count, sizeof *names, by_name);
  }

  SHEET *sheet = name_count ? calloc((size_t)name_count, sizeof *sheet) : NULL;
  if (name_count && !sheet) {
    for (int i = 0; i < name_count; i++) {
      free(names[i]);
    }

    return 0;
  }

  int count = 0;
  int changed = 0;

  for (int i = 0; i < name_count; i++) {
    char path[4096];
    struct stat file_info;
    snprintf(path, sizeof path, "%s/%s", us->dir, names[i]);
    int ok = stat(path, &file_info) == 0 && S_ISREG(file_info.st_mode);

    if (!ok || file_info.st_size > FILE_MAX) {
      if (ok) {
        ctui_logf(E_INF, "[CTUI_WM:USERSTYLES] - %s left out: over %d KB\n",
                  path, FILE_MAX >> 10);
      }

      free(names[i]);
      continue;
    }

    long long mtime = (long long)file_info.st_mtim.tv_sec * 1000000000LL +
                      file_info.st_mtim.tv_nsec;
    SHEET *old = NULL;

    for (int k = 0; k < us->n && !old; k++) {
      old =
          us->v[k].name && !strcmp(us->v[k].name, names[i]) ? &us->v[k] : NULL;
    }

    SHEET *user_sheet = &sheet[count];
    if (old && old->mtime_ns == mtime &&
        old->size == (long long)file_info.st_size) {
      *user_sheet = *old;
      memset(old, 0, sizeof *old);
      free(names[i]);
      count++;
      continue;
    }

    user_sheet->name = names[i];
    user_sheet->mtime_ns = mtime;
    user_sheet->size = (long long)file_info.st_size;
    user_sheet->text = slurp(path, &user_sheet->len);

    if (!user_sheet->text) {
      ctui_logf(E_WRN, "[CTUI_WM:USERSTYLES] - %s left out: unreadable\n",
                path);
      free(user_sheet->name);
      memset(user_sheet, 0, sizeof *user_sheet);
      continue;
    }

    ctui_logf(E_INF, "[CTUI_WM:USERSTYLES] - %s read (%zu bytes)\n", path,
              user_sheet->len);
    changed = 1;
    count++;
  }

  /* those left over are gone */
  for (int k = 0; k < us->n; k++) {
    changed |= us->v[k].name != NULL;
    sheet_free(&us->v[k]);
  }

  free(us->v);
  us->v = sheet;
  us->n = count;

  return changed;
}

const char *ctui_wm_userstyles_get(const CTUI_WM_USERSTYLES *us, int i,
                                   size_t *len, const char **name) {
  if (us->off || i < 0 || i >= us->n) {
    return NULL;
  }

  *len = us->v[i].len;
  *name = us->v[i].name;
  return us->v[i].text;
}

void ctui_wm_userstyles_set_on(CTUI_WM_USERSTYLES *us, int on) {
  us->off = !on;
}

int ctui_wm_userstyles_on(const CTUI_WM_USERSTYLES *us) { return !us->off; }

int ctui_wm_userstyles_count(const CTUI_WM_USERSTYLES *us) { return us->n; }
