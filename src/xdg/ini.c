/* INI files edited in place: see ini.h */
#define _GNU_SOURCE /* strndup */
#include "xdg/ini.h"

#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

/* the line at p: its end (at '\n' or '\0') */
static const char *eol(const char *p) {
  const char *e = strchr(p, '\n');
  return e ? e : p + strlen(p);
}

/* "[name]" on the line [p, e): 1 with the name's span */
static int header(const char *p, const char *e, const char **n, size_t *len) {
  while (p < e && (*p == ' ' || *p == '\t')) {
    p++;
  }
  if (p == e || *p != '[') {
    return 0;
  }
  const char *close = memchr(p, ']', (size_t)(e - p));
  if (!close) {
    return 0;
  }
  *n = p + 1;
  *len = (size_t)(close - p - 1);
  return 1;
}

/* "key=" on the line [p, e) (blanks around the key allowed): 1 with the
 * value's start */
static int is_key(const char *p, const char *e, const char *key,
                  const char **value) {
  while (p < e && (*p == ' ' || *p == '\t')) {
    p++;
  }
  size_t k = strlen(key);
  if ((size_t)(e - p) <= k || strncmp(p, key, k) != 0) {
    return 0;
  }
  p += k;
  while (p < e && (*p == ' ' || *p == '\t')) {
    p++;
  }
  if (p == e || *p != '=') {
    return 0;
  }
  p++;
  while (p < e && (*p == ' ' || *p == '\t')) {
    p++;
  }
  *value = p;
  return 1;
}

/* where [section] is: its first line after the header (*body), the end of
 * its last non-blank line (*end: where a new key goes); 0 if it isn't */
static int find(const char *text, const char *section, const char **body,
                const char **end) {
  int in = 0;
  for (const char *p = text; *p;) {
    const char *e = eol(p);
    const char *n;
    size_t len;
    if (header(p, e, &n, &len)) {
      if (in) {
        return 1;
      }
      in = len == strlen(section) && strncmp(n, section, len) == 0;
      if (in) {
        *body = *e ? e + 1 : e;
        *end = *body;
      }
    } else if (in) {
      const char *q = p;
      while (q < e && (*q == ' ' || *q == '\t' || *q == '\r')) {
        q++;
      }
      if (q < e) {
        *end = *e ? e + 1 : e;
      }
    }
    p = *e ? e + 1 : e;
  }
  return in;
}

int ctui_wm_ini_get(const char *text, const char *section, const char *key,
                    char *out, size_t cap) {
  const char *body, *end;
  if (!find(text, section, &body, &end)) {
    return 0;
  }
  for (const char *p = body; p < end;) {
    const char *e = eol(p);
    const char *v;
    if (is_key(p, e, key, &v)) {
      size_t len = (size_t)(e - v);
      while (len && (v[len - 1] == '\r' || v[len - 1] == ' ')) {
        len--;
      }
      snprintf(out, cap, "%.*s", (int)len, v);
      return 1;
    }
    p = *e ? e + 1 : e;
  }
  return 0;
}

char *ctui_wm_ini_set(const char *text, const char *section, const char *key,
                      const char *value) {
  const char *body, *end;
  size_t tl = strlen(text);
  size_t room = tl + strlen(section) + strlen(key) +
                (value ? strlen(value) : 0) + 16;
  char *out = malloc(room);
  if (!out) {
    return NULL;
  }
  if (!find(text, section, &body, &end)) {
    if (!value) {
      memcpy(out, text, tl + 1);
      return out;
    }
    /* a new section at the end, after a blank line */
    int nl = tl && text[tl - 1] != '\n';
    snprintf(out, room, "%s%s%s[%s]\n%s=%s\n", text, nl ? "\n" : "",
             tl ? "\n" : "", section, key, value);
    return out;
  }
  for (const char *p = body; p < end;) {
    const char *e = eol(p);
    const char *v;
    if (is_key(p, e, key, &v)) {
      size_t head = (size_t)(value ? v - text : p - text);
      const char *rest = value ? e : (*e ? e + 1 : e);
      snprintf(out, room, "%.*s%s%s", (int)head, text, value ? value : "",
               rest);
      return out;
    }
    p = *e ? e + 1 : e;
  }
  if (!value) {
    memcpy(out, text, tl + 1);
    return out;
  }
  /* after the section's last line */
  size_t head = (size_t)(end - text);
  int nl = head && text[head - 1] != '\n';
  snprintf(out, room, "%.*s%s%s=%s\n%s", (int)head, text, nl ? "\n" : "",
           key, value, text + head);
  return out;
}

char *ctui_wm_ini_load(const char *path) {
  FILE *f = fopen(path, "r");
  if (!f) {
    return errno == ENOENT ? strdup("") : NULL;
  }
  size_t cap = 4096, len = 0;
  char *buf = malloc(cap);
  size_t got;
  while (buf && (got = fread(buf + len, 1, cap - len - 1, f)) > 0) {
    len += got;
    if (cap - len < 2) {
      char *more = realloc(buf, cap * 2);
      if (!more) {
        free(buf);
        buf = NULL;
        break;
      }
      buf = more;
      cap *= 2;
    }
  }
  fclose(f);
  if (buf) {
    buf[len] = '\0';
  }
  return buf;
}

static void mkdirs(const char *path) {
  char dir[PATH_MAX];
  snprintf(dir, sizeof dir, "%s", path);
  for (char *p = dir + 1; *p; p++) {
    if (*p == '/') {
      *p = '\0';
      mkdir(dir, 0755);
      *p = '/';
    }
  }
}

int ctui_wm_ini_save(const char *path, const char *text) {
  char tmp[PATH_MAX + 32];
  snprintf(tmp, sizeof tmp, "%s.tmp-%d", path, (int)getpid());
  mkdirs(path);
  int fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
  if (fd < 0) {
    return -1;
  }
  size_t len = strlen(text), done = 0;
  while (done < len) {
    ssize_t w = write(fd, text + done, len - done);
    if (w < 0 && errno == EINTR) {
      continue;
    }
    if (w <= 0) {
      break;
    }
    done += (size_t)w;
  }
  int ok = done == len;
  ok = close(fd) == 0 && ok;
  if (!ok || rename(tmp, path) != 0) {
    unlink(tmp);
    return -1;
  }
  return 0;
}
