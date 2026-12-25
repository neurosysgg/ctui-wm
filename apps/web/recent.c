/* mkstemp, fchmod, strdup, strndup are POSIX, not C11 */
#define _POSIX_C_SOURCE 200809L

#include "recent.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define FILE_MAX (1 << 20)

int ctui_wm_web_recent_path(char *out, size_t cap) {
  const char *xdg = getenv("XDG_STATE_HOME");
  const char *home = getenv("HOME");
  int written =
      xdg && xdg[0] == '/' ? snprintf(out, cap, "%s/ctui-web/recent", xdg)
      : home && home[0]
          ? snprintf(out, cap, "%s/.local/state/ctui-web/recent", home)
          : -1;

  return written > 0 && (size_t)written < cap ? 0 : -1;
}

static void clear(CTUI_WM_WEB_RECENT *recent) {
  for (int i = 0; i < recent->n; i++) {
    free(recent->p[i].url);
    free(recent->p[i].title);
  }

  recent->n = 0;
}

void ctui_wm_web_recent_free(CTUI_WM_WEB_RECENT *recent) { clear(recent); }

/* a field copied, tabs and line breaks (and other controls) as spaces */
static char *field(const char *text, size_t len) {
  char *buf = malloc(len + 1);
  if (!buf) {
    return NULL;
  }

  for (size_t i = 0; i < len; i++) {
    buf[i] = (unsigned char)text[i] < 0x20 ? ' ' : text[i];
  }

  buf[len] = '\0';
  return buf;
}

static int find(const CTUI_WM_WEB_RECENT *recent, const char *url) {
  for (int i = 0; i < recent->n; i++) {
    if (!strcmp(recent->p[i].url, url)) {
      return i;
    }
  }

  return -1;
}

void ctui_wm_web_recent_parse(CTUI_WM_WEB_RECENT *recent, const char *text,
                              size_t len) {
  clear(recent);
  for (size_t i = 0; i < len && recent->n < CTUI_WM_WEB_RECENT_MAX;) {
    const char *newline = memchr(text + i, '\n', len - i);
    size_t line_len = newline ? (size_t)(newline - (text + i)) : len - i;
    const char *line = text + i;
    const char *end = line + line_len;
    i += line_len + 1;
    const char *found = memchr(line, '\t', line_len);
    const char *at =
        found ? memchr(found + 1, '\t', (size_t)(end - found - 1)) : NULL;

    if (!at || at == found + 1) {
      continue;
    }

    /* the seconds: digits up to the tab (the buffer isn't a string) */
    long long when = 0;
    const char *date_at = line;

    while (date_at < found && *date_at >= '0' && *date_at <= '9' &&
           when < 1000000000000LL) {
      when = when * 10 + (*date_at++ - '0');
    }

    char *url = date_at == found && date_at > line
                    ? field(found + 1, (size_t)(at - found - 1))
                    : NULL;
    if (!url || find(recent, url) >= 0) {
      free(url);
      continue;
    }

    char *title = field(at + 1, (size_t)(end - at - 1));
    if (!title) {
      free(url);
      continue;
    }

    recent->p[recent->n++] = (CTUI_WM_WEB_RECENT_PAGE){when, url, title};
  }
}

static void load(CTUI_WM_WEB_RECENT *recent) {
  FILE *file = recent->path[0] ? fopen(recent->path, "r") : NULL;
  if (!file) {
    return;
  }

  char *buf = malloc(FILE_MAX);
  size_t got = buf ? fread(buf, 1, FILE_MAX, file) : 0;

  fclose(file);
  if (buf) {
    ctui_wm_web_recent_parse(recent, buf, got);
  }

  free(buf);
}

void ctui_wm_web_recent_open(CTUI_WM_WEB_RECENT *recent, const char *path) {
  memset(recent, 0, sizeof *recent);
  if (path) {
    snprintf(recent->path, sizeof recent->path, "%s", path);
  }

  load(recent);
}

/* path's folder and its parents made (0700) */
static int mkdirs(const char *path) {
  char file_path[4096];
  snprintf(file_path, sizeof file_path, "%s", path);
  char *slash = strrchr(file_path, '/');

  if (!slash || slash == file_path) {
    return 0;
  }

  *slash = '\0';
  for (char *c = file_path + 1;; c++) {
    if (*c == '/' || *c == '\0') {
      char key = *c;
      *c = '\0';

      if (mkdir(file_path, 0700) != 0 && errno != EEXIST) {
        return -1;
      }

      if (!key) {
        return 0;
      }

      *c = key;
    }
  }
}

static int save(const CTUI_WM_WEB_RECENT *recent) {
  if (!recent->path[0]) {
    return 0;
  }

  char tmp[sizeof recent->path + 16];
  snprintf(tmp, sizeof tmp, "%s.XXXXXX", recent->path);
  int fd = mkdirs(recent->path) == 0 ? mkstemp(tmp) : -1;
  FILE *file = fd >= 0 ? fdopen(fd, "w") : NULL;

  if (!file) {
    if (fd >= 0) {
      close(fd);
      unlink(tmp);
    }

    return -1;
  }

  int ok = 1;
  for (int i = 0; ok && i < recent->n; i++) {
    ok = fprintf(file, "%lld\t%s\t%s\n", recent->p[i].when, recent->p[i].url,
                 recent->p[i].title) > 0;
  }

  if (fclose(file) != 0 || !ok || rename(tmp, recent->path) != 0) {
    unlink(tmp);
    return -1;
  }

  return 0;
}

int ctui_wm_web_recent_add(CTUI_WM_WEB_RECENT *recent, const char *url,
                           const char *title, long long now) {
  /* the file as it is now: another ctui-web may have added since */
  load(recent);
  char *url_text = field(url, strcspn(url, "#"));
  char *text = field(title && *title ? title : url,
                     strlen(title && *title ? title : url));

  if (!url_text || !text || !*url_text) {
    free(url_text);
    free(text);
    return -1;
  }

  int at = find(recent, url_text);
  if (at >= 0) {
    free(recent->p[at].url);
    free(recent->p[at].title);
    memmove(&recent->p[at], &recent->p[at + 1],
            (size_t)(recent->n - at - 1) * sizeof *recent->p);
    recent->n--;
  }

  else if (recent->n == CTUI_WM_WEB_RECENT_MAX) {
    recent->n--;
    free(recent->p[recent->n].url);
    free(recent->p[recent->n].title);
  }

  memmove(&recent->p[1], &recent->p[0], (size_t)recent->n * sizeof *recent->p);
  recent->p[0] = (CTUI_WM_WEB_RECENT_PAGE){now, url_text, text};
  recent->n++;

  return save(recent);
}

/* a page and where it came from: the jar's before the imported ones */
typedef struct {
  CTUI_WM_WEB_RECENT_PAGE p;
  int at;
} SLOT;

/* newest first; a tie (an import has many pages a second) in arrival
 * order, so the jar's title wins the dedup (qsort isn't stable) */
static int newest_first(const void *a, const void *b) {
  const SLOT *x = a;
  const SLOT *y = b;

  if (x->p.when != y->p.when) {
    return (x->p.when < y->p.when) - (x->p.when > y->p.when);
  }

  return (x->at > y->at) - (x->at < y->at);
}

int ctui_wm_web_recent_merge(CTUI_WM_WEB_RECENT *recent,
                             const CTUI_WM_WEB_RECENT_PAGE *in, int count) {
  load(recent);
  SLOT *all =
      malloc(sizeof *all * (size_t)(recent->n + (count > 0 ? count : 0) + 1));

  if (!all) {
    return -1;
  }

  int slot = 0;
  int bad = 0;

  for (int i = 0; i < recent->n; i++) {
    all[slot] = (SLOT){recent->p[i], slot}; /* taken over */
    slot++;
  }

  recent->n = 0;
  for (int i = 0; i < count; i++) {
    const char *text = in[i].title && *in[i].title ? in[i].title : in[i].url;
    char *url_text = field(in[i].url, strcspn(in[i].url, "#"));
    char *title_text = field(text, strlen(text));

    if (!url_text || !title_text || !*url_text) {
      free(url_text);
      free(title_text);
      bad |= !url_text || !title_text;
      continue;
    }

    all[slot] = (SLOT){{in[i].when, url_text, title_text}, slot};
    slot++;
  }

  qsort(all, (size_t)slot, sizeof *all, newest_first);
  for (int i = 0; i < slot; i++) {
    if (recent->n < CTUI_WM_WEB_RECENT_MAX && find(recent, all[i].p.url) < 0) {
      recent->p[recent->n++] = all[i].p;
    }

    else {
      free(all[i].p.url);
      free(all[i].p.title);
    }
  }

  free(all);
  return bad ? -1 : save(recent);
}
