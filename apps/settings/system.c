/* ctui-settings' System models: see system.h */
#define _GNU_SOURCE /* strcasecmp, strdup */
#include "system.h"

#include "xdg/ini.h"
#include "xdg/mime.h"

#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

/* --- default apps --- */

#define TYPES(...)                                                             \
  (const char *const[]) { __VA_ARGS__, NULL }

const CTUI_WM_DEFAULT_KIND ctui_wm_default_kinds[] = {
    {"Web browser", TYPES("x-scheme-handler/https", "x-scheme-handler/http",
                          "text/html", "application/xhtml+xml")},
    {"Email", TYPES("x-scheme-handler/mailto")},
    {"File manager", TYPES("inode/directory")},
    {"Text editor", TYPES("text/plain")},
    {"Images", TYPES("image/png", "image/jpeg", "image/gif", "image/webp")},
    {"Videos", TYPES("video/mp4", "video/x-matroska", "video/webm")},
    {"Music", TYPES("audio/mpeg", "audio/flac", "audio/ogg", "audio/x-wav")},
    {"PDF documents", TYPES("application/pdf")},
    {"Archives", TYPES("application/zip", "application/x-tar",
                       "application/x-7z-compressed")},
};
const int ctui_wm_default_kind_count =
    sizeof ctui_wm_default_kinds / sizeof *ctui_wm_default_kinds;

/* app lists type in its MimeType= */
static int handles(const CTUI_WM_APP *app, const char *type) {
  size_t len = strlen(type);
  for (const char *cur = app->mimetypes; cur && *cur;) {
    size_t text_len = strcspn(cur, ";");
    if (text_len == len && strncmp(cur, type, len) == 0) {
      return 1;
    }

    cur += text_len + (cur[text_len] == ';');
  }

  return 0;
}

int ctui_wm_defaults_candidates(const CTUI_WM_APPS *apps,
                                const CTUI_WM_DEFAULT_KIND *kind,
                                const CTUI_WM_APP **out, int max) {
  int total = 0;
  const CTUI_WM_APP *def = ctui_wm_mime_default(apps, kind->types[0]);

  if (def && total < max) {
    out[total++] = def;
  }

  for (int i = 0; i < apps->count && total < max; i++) {
    /* sorted by name */
    const CTUI_WM_APP *app = &apps->apps[i];
    if (app != def && !app->hidden && handles(app, kind->types[0])) {
      out[total++] = app;
    }
  }

  return total;
}

char *ctui_wm_defaults_write(const char *text, const CTUI_WM_DEFAULT_KIND *kind,
                             const char *id) {
  char *cur = strdup(text);
  char value[300];

  snprintf(value, sizeof value, "%s;", id);
  for (int i = 0; cur && kind->types[i]; i++) {
    char *next =
        ctui_wm_ini_set(cur, "Default Applications", kind->types[i], value);
    free(cur);
    cur = next;
  }

  return cur;
}

void ctui_wm_defaults_path(char *out, size_t cap) {
  const char *x = getenv("XDG_CONFIG_HOME");
  if (x && *x) {
    snprintf(out, cap, "%s/mimeapps.list", x);
  }

  else {
    snprintf(out, cap, "%s/.config/mimeapps.list",
             getenv("HOME") ? getenv("HOME") : ".");
  }
}

/* --- autostart --- */

/* a ';'-list names one of the ':'-separated desktops */
static int names_desktop(const char *list, const char *desktops) {
  for (const char *desktop_at = desktops; desktop_at && *desktop_at;) {
    size_t len = strcspn(desktop_at, ":");
    for (const char *cur = list; *cur;) {
      size_t text_len = strcspn(cur, ";");
      if (text_len == len && len && strncasecmp(cur, desktop_at, len) == 0) {
        return 1;
      }

      cur += text_len + (cur[text_len] == ';');
    }

    desktop_at += len + (desktop_at[len] == ':');
  }

  return 0;
}

static void read_entry(CTUI_WM_AUTOSTART *autostart) {
  char *text = ctui_wm_ini_load(autostart->path);
  char value[256];
  const char *desktops = getenv("XDG_CURRENT_DESKTOP");

  snprintf(autostart->name, sizeof autostart->name, "%s", autostart->file);
  autostart->enabled = 1;
  autostart->here = 1;

  if (!text) {
    return;
  }

  if (ctui_wm_ini_get(text, "Desktop Entry", "Name", value, sizeof value)) {
    snprintf(autostart->name, sizeof autostart->name, "%s", value);
  }

  if ((ctui_wm_ini_get(text, "Desktop Entry", "Hidden", value, sizeof value) &&
       strcmp(value, "true") == 0) ||
      (ctui_wm_ini_get(text, "Desktop Entry", "X-GNOME-Autostart-enabled",
                       value, sizeof value) &&
       strcmp(value, "false") == 0)) {
    autostart->enabled = 0;
  }

  if (ctui_wm_ini_get(text, "Desktop Entry", "OnlyShowIn", value,
                      sizeof value)) {
    autostart->here = names_desktop(value, desktops);
  }

  if (ctui_wm_ini_get(text, "Desktop Entry", "NotShowIn", value,
                      sizeof value) &&
      names_desktop(value, desktops)) {
    autostart->here = 0;
  }

  free(text);
}

static void user_dir(char *out, size_t cap) {
  const char *x = getenv("XDG_CONFIG_HOME");
  if (x && *x) {
    snprintf(out, cap, "%s/autostart", x);
  }

  else {
    snprintf(out, cap, "%s/.config/autostart",
             getenv("HOME") ? getenv("HOME") : ".");
  }
}

static int by_name(const void *pa, const void *pb) {
  const CTUI_WM_AUTOSTART *autostart = pa;
  const CTUI_WM_AUTOSTART *other = pb;
  int order = strcasecmp(autostart->name, other->name);

  return order ? order
               : strcmp(autostart->file, other->file); /* one Name, two files */
}

/* dir's .desktop files into the list: user ones first, a system one only
 * where the user has none of that name */
static void scan(CTUI_WM_AUTOSTART **list, int *count, int *cap,
                 const char *dir, int user) {
  DIR *folder = opendir(dir);
  struct dirent *entry;

  while (folder && (entry = readdir(folder))) {
    size_t len = strlen(entry->d_name);
    if (len < 9 || strcmp(entry->d_name + len - 8, ".desktop") != 0) {
      continue;
    }

    int slot = 0;
    while (slot < *count && strcmp((*list)[slot].file, entry->d_name) != 0) {
      slot++;
    }

    if (slot == *count) {
      if (*count == *cap) {
        int col_count = *cap ? *cap * 2 : 32;
        CTUI_WM_AUTOSTART *autostart =
            realloc(*list, (size_t)col_count * sizeof **list);

        if (!autostart) {
          break;
        }

        *list = autostart;
        *cap = col_count;
      }

      CTUI_WM_AUTOSTART *autostart = &(*list)[(*count)++];
      memset(autostart, 0, sizeof *autostart);
      snprintf(autostart->file, sizeof autostart->file, "%s", entry->d_name);
      snprintf(autostart->path, sizeof autostart->path, "%s/%s", dir,
               entry->d_name);
    }

    (*list)[slot].user |= user;
    (*list)[slot].system |= !user;
  }

  if (folder) {
    closedir(folder);
  }
}

CTUI_WM_AUTOSTART *ctui_wm_autostart_list(int *count) {
  CTUI_WM_AUTOSTART *list = NULL;
  int cap = 0;
  *count = 0;
  char dir[PATH_MAX];

  user_dir(dir, sizeof dir);
  scan(&list, count, &cap, dir, 1);
  const char *dirs = getenv("XDG_CONFIG_DIRS");

  if (!dirs || !*dirs) {
    dirs = "/etc/xdg";
  }

  for (const char *cur = dirs; *cur;) {
    size_t len = strcspn(cur, ":");
    snprintf(dir, sizeof dir, "%.*s/autostart", (int)len, cur);

    if (len) {
      scan(&list, count, &cap, dir, 0);
    }

    cur += len + (cur[len] == ':');
  }

  for (int i = 0; i < *count; i++) {
    read_entry(&list[i]);
  }

  if (*count) {
    qsort(list, (size_t)*count, sizeof *list, by_name);
  }

  return list;
}

int ctui_wm_autostart_set(const CTUI_WM_AUTOSTART *autostart, int enabled) {
  char *text =
      ctui_wm_ini_load(autostart->path); /* the user's, or the system's */
  if (!text) {
    return -1;
  }

  char *first_text =
      ctui_wm_ini_set(text, "Desktop Entry", "Hidden", enabled ? NULL : "true");
  char value[16];
  char *second_text = first_text;

  if (first_text && enabled &&
      ctui_wm_ini_get(first_text, "Desktop Entry", "X-GNOME-Autostart-enabled",
                      value, sizeof value)) {
    second_text = ctui_wm_ini_set(first_text, "Desktop Entry",
                                  "X-GNOME-Autostart-enabled", "true");
    free(first_text);
  }

  free(text);
  if (!second_text) {
    return -1;
  }

  char path[PATH_MAX + 300];
  char dir[PATH_MAX];

  user_dir(dir, sizeof dir);
  snprintf(path, sizeof path, "%s/%s", dir, autostart->file);
  int rc = ctui_wm_ini_save(path, second_text);

  free(second_text);
  return rc;
}

/* --- date and time --- */

int ctui_wm_time_parse(const char *text, CTUI_WM_TIMEINFO *out) {
  memset(out, 0, sizeof *out);
  int any = 0;

  for (const char *cur = text; cur && *cur;) {
    size_t len = strcspn(cur, "\n");
    const char *equals = memchr(cur, '=', len);

    if (equals) {
      size_t key_len = (size_t)(equals - cur);
      const char *value = equals + 1;
      size_t value_len = len - key_len - 1;
      int yes = value_len == 3 && strncmp(value, "yes", 3) == 0;

      if (key_len == 8 && strncmp(cur, "Timezone", 8) == 0) {
        snprintf(out->zone, sizeof out->zone, "%.*s", (int)value_len, value);
        any = 1;
      }

      else if (key_len == 3 && strncmp(cur, "NTP", 3) == 0) {
        out->ntp = yes;
      }

      else if (key_len == 6 && strncmp(cur, "CanNTP", 6) == 0) {
        out->can_ntp = yes;
      }

      else if (key_len == 15 && strncmp(cur, "NTPSynchronized", 15) == 0) {
        out->synced = yes;
      }

      else if (key_len == 8 && strncmp(cur, "LocalRTC", 8) == 0) {
        out->local_rtc = yes;
      }
    }

    cur += len + (cur[len] == '\n');
  }

  return any ? 0 : -1;
}
