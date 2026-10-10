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
  for (const char *p = app->mimetypes; p && *p;) {
    size_t n = strcspn(p, ";");
    if (n == len && strncmp(p, type, len) == 0) {
      return 1;
    }
    p += n + (p[n] == ';');
  }
  return 0;
}

int ctui_wm_defaults_candidates(const CTUI_WM_APPS *apps,
                                const CTUI_WM_DEFAULT_KIND *k,
                                const CTUI_WM_APP **out, int max) {
  int n = 0;
  const CTUI_WM_APP *def = ctui_wm_mime_default(apps, k->types[0]);
  if (def && n < max) {
    out[n++] = def;
  }
  for (int i = 0; i < apps->count && n < max; i++) { /* sorted by name */
    const CTUI_WM_APP *a = &apps->apps[i];
    if (a != def && !a->hidden && handles(a, k->types[0])) {
      out[n++] = a;
    }
  }
  return n;
}

char *ctui_wm_defaults_write(const char *text, const CTUI_WM_DEFAULT_KIND *k,
                             const char *id) {
  char *cur = strdup(text);
  char value[300];
  snprintf(value, sizeof value, "%s;", id);
  for (int i = 0; cur && k->types[i]; i++) {
    char *next =
        ctui_wm_ini_set(cur, "Default Applications", k->types[i], value);
    free(cur);
    cur = next;
  }
  return cur;
}

void ctui_wm_defaults_path(char *out, size_t cap) {
  const char *x = getenv("XDG_CONFIG_HOME");
  if (x && *x) {
    snprintf(out, cap, "%s/mimeapps.list", x);
  } else {
    snprintf(out, cap, "%s/.config/mimeapps.list",
             getenv("HOME") ? getenv("HOME") : ".");
  }
}

/* --- autostart --- */

/* a ';'-list names one of the ':'-separated desktops */
static int names_desktop(const char *list, const char *desktops) {
  for (const char *d = desktops; d && *d;) {
    size_t n = strcspn(d, ":");
    for (const char *p = list; *p;) {
      size_t m = strcspn(p, ";");
      if (m == n && n && strncasecmp(p, d, n) == 0) {
        return 1;
      }
      p += m + (p[m] == ';');
    }
    d += n + (d[n] == ':');
  }
  return 0;
}

static void read_entry(CTUI_WM_AUTOSTART *a) {
  char *text = ctui_wm_ini_load(a->path);
  char v[256];
  const char *desktops = getenv("XDG_CURRENT_DESKTOP");
  snprintf(a->name, sizeof a->name, "%s", a->file);
  a->enabled = 1;
  a->here = 1;
  if (!text) {
    return;
  }
  if (ctui_wm_ini_get(text, "Desktop Entry", "Name", v, sizeof v)) {
    snprintf(a->name, sizeof a->name, "%s", v);
  }
  if ((ctui_wm_ini_get(text, "Desktop Entry", "Hidden", v, sizeof v) &&
       strcmp(v, "true") == 0) ||
      (ctui_wm_ini_get(text, "Desktop Entry", "X-GNOME-Autostart-enabled", v,
                       sizeof v) &&
       strcmp(v, "false") == 0)) {
    a->enabled = 0;
  }
  if (ctui_wm_ini_get(text, "Desktop Entry", "OnlyShowIn", v, sizeof v)) {
    a->here = names_desktop(v, desktops);
  }
  if (ctui_wm_ini_get(text, "Desktop Entry", "NotShowIn", v, sizeof v) &&
      names_desktop(v, desktops)) {
    a->here = 0;
  }
  free(text);
}

static void user_dir(char *out, size_t cap) {
  const char *x = getenv("XDG_CONFIG_HOME");
  if (x && *x) {
    snprintf(out, cap, "%s/autostart", x);
  } else {
    snprintf(out, cap, "%s/.config/autostart",
             getenv("HOME") ? getenv("HOME") : ".");
  }
}

static int by_name(const void *pa, const void *pb) {
  const CTUI_WM_AUTOSTART *a = pa, *b = pb;
  int c = strcasecmp(a->name, b->name);
  return c ? c : strcmp(a->file, b->file); /* one Name, two files */
}

/* dir's .desktop files into the list: user ones first, a system one only
 * where the user has none of that name */
static void scan(CTUI_WM_AUTOSTART **list, int *n, int *cap, const char *dir,
                 int user) {
  DIR *d = opendir(dir);
  struct dirent *e;
  while (d && (e = readdir(d))) {
    size_t len = strlen(e->d_name);
    if (len < 9 || strcmp(e->d_name + len - 8, ".desktop") != 0) {
      continue;
    }
    int k = 0;
    while (k < *n && strcmp((*list)[k].file, e->d_name) != 0) {
      k++;
    }
    if (k == *n) {
      if (*n == *cap) {
        int nc = *cap ? *cap * 2 : 32;
        CTUI_WM_AUTOSTART *g = realloc(*list, (size_t)nc * sizeof **list);
        if (!g) {
          break;
        }
        *list = g;
        *cap = nc;
      }
      CTUI_WM_AUTOSTART *a = &(*list)[(*n)++];
      memset(a, 0, sizeof *a);
      snprintf(a->file, sizeof a->file, "%s", e->d_name);
      snprintf(a->path, sizeof a->path, "%s/%s", dir, e->d_name);
    }
    (*list)[k].user |= user;
    (*list)[k].system |= !user;
  }
  if (d) {
    closedir(d);
  }
}

CTUI_WM_AUTOSTART *ctui_wm_autostart_list(int *n) {
  CTUI_WM_AUTOSTART *list = NULL;
  int cap = 0;
  *n = 0;
  char dir[PATH_MAX];
  user_dir(dir, sizeof dir);
  scan(&list, n, &cap, dir, 1);
  const char *dirs = getenv("XDG_CONFIG_DIRS");
  if (!dirs || !*dirs) {
    dirs = "/etc/xdg";
  }
  for (const char *p = dirs; *p;) {
    size_t len = strcspn(p, ":");
    snprintf(dir, sizeof dir, "%.*s/autostart", (int)len, p);
    if (len) {
      scan(&list, n, &cap, dir, 0);
    }
    p += len + (p[len] == ':');
  }
  for (int i = 0; i < *n; i++) {
    read_entry(&list[i]);
  }
  if (*n) {
    qsort(list, (size_t)*n, sizeof *list, by_name);
  }
  return list;
}

int ctui_wm_autostart_set(const CTUI_WM_AUTOSTART *a, int enabled) {
  char *text = ctui_wm_ini_load(a->path); /* the user's, or the system's */
  if (!text) {
    return -1;
  }
  char *t1 =
      ctui_wm_ini_set(text, "Desktop Entry", "Hidden", enabled ? NULL : "true");
  char v[16];
  char *t2 = t1;
  if (t1 && enabled &&
      ctui_wm_ini_get(t1, "Desktop Entry", "X-GNOME-Autostart-enabled", v,
                      sizeof v)) {
    t2 = ctui_wm_ini_set(t1, "Desktop Entry", "X-GNOME-Autostart-enabled",
                         "true");
    free(t1);
  }
  free(text);
  if (!t2) {
    return -1;
  }
  char path[PATH_MAX + 300];
  char dir[PATH_MAX];
  user_dir(dir, sizeof dir);
  snprintf(path, sizeof path, "%s/%s", dir, a->file);
  int rc = ctui_wm_ini_save(path, t2);
  free(t2);
  return rc;
}

/* --- date and time --- */

int ctui_wm_time_parse(const char *text, CTUI_WM_TIMEINFO *out) {
  memset(out, 0, sizeof *out);
  int any = 0;
  for (const char *p = text; p && *p;) {
    size_t n = strcspn(p, "\n");
    const char *eq = memchr(p, '=', n);
    if (eq) {
      size_t k = (size_t)(eq - p);
      const char *v = eq + 1;
      size_t vl = n - k - 1;
      int yes = vl == 3 && strncmp(v, "yes", 3) == 0;
      if (k == 8 && strncmp(p, "Timezone", 8) == 0) {
        snprintf(out->zone, sizeof out->zone, "%.*s", (int)vl, v);
        any = 1;
      } else if (k == 3 && strncmp(p, "NTP", 3) == 0) {
        out->ntp = yes;
      } else if (k == 6 && strncmp(p, "CanNTP", 6) == 0) {
        out->can_ntp = yes;
      } else if (k == 15 && strncmp(p, "NTPSynchronized", 15) == 0) {
        out->synced = yes;
      } else if (k == 8 && strncmp(p, "LocalRTC", 8) == 0) {
        out->local_rtc = yes;
      }
    }
    p += n + (p[n] == '\n');
  }
  return any ? 0 : -1;
}
