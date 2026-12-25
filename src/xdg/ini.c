/* INI files edited in place: see ini.h */
#define _GNU_SOURCE /* strndup */
#include "xdg/ini.h"

#include "base/fileread.h"

#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

/* the line at `cur`: its end (at '\n' or '\0') */
static const char *eol(const char *cur) {
  const char *end = strchr(cur, '\n');
  return end ? end : cur + strlen(cur);
}

/* "[name]" on the line [`cur`, `end`): 1 with the name's span */
static int header(const char *cur, const char *end, const char **names,
                  size_t *len) {
  while (cur < end && (*cur == ' ' || *cur == '\t')) {
    cur++;
  }

  if (cur == end || *cur != '[') {
    return 0;
  }

  const char *close = memchr(cur, ']', (size_t)(end - cur));
  if (!close) {
    return 0;
  }

  *names = cur + 1;
  *len = (size_t)(close - cur - 1);
  return 1;
}

/* "key=" on the line [`cur`, `end`) (blanks around the key allowed): 1 with the
 * value's start */
static int is_key(const char *cur, const char *end, const char *key,
                  const char **value) {
  while (cur < end && (*cur == ' ' || *cur == '\t')) {
    cur++;
  }

  size_t len = strlen(key);
  if ((size_t)(end - cur) <= len || strncmp(cur, key, len) != 0) {
    return 0;
  }

  cur += len;
  while (cur < end && (*cur == ' ' || *cur == '\t')) {
    cur++;
  }

  if (cur == end || *cur != '=') {
    return 0;
  }

  cur++;
  while (cur < end && (*cur == ' ' || *cur == '\t')) {
    cur++;
  }

  *value = cur;
  return 1;
}

/* where [section] is: its first line after the header (*body), the end of
 * its last non-blank line (*end: where a new key goes); 0 if it isn't */
static int find(const char *text, const char *section, const char **body,
                const char **end) {
  int in = 0;
  for (const char *cur = text; *cur;) {
    const char *stop = eol(cur);
    const char *name;
    size_t len;

    if (header(cur, stop, &name, &len)) {
      if (in) {
        return 1;
      }

      in = len == strlen(section) && strncmp(name, section, len) == 0;
      if (in) {
        *body = *stop ? stop + 1 : stop;
        *end = *body;
      }
    }

    else if (in) {
      const char *query = cur;
      while (query < stop &&
             (*query == ' ' || *query == '\t' || *query == '\r')) {
        query++;
      }

      if (query < stop) {
        *end = *stop ? stop + 1 : stop;
      }
    }

    cur = *stop ? stop + 1 : stop;
  }

  return in;
}

int ctui_wm_ini_get(const char *text, const char *section, const char *key,
                    char *out, size_t cap) {
  const char *body;
  const char *end;

  if (!find(text, section, &body, &end)) {
    return 0;
  }

  for (const char *cur = body; cur < end;) {
    const char *stop = eol(cur);
    const char *value;

    if (is_key(cur, stop, key, &value)) {
      size_t len = (size_t)(stop - value);
      while (len && (value[len - 1] == '\r' || value[len - 1] == ' ')) {
        len--;
      }

      snprintf(out, cap, "%.*s", (int)len, value);
      return 1;
    }

    cur = *stop ? stop + 1 : stop;
  }

  return 0;
}

char *ctui_wm_ini_set(const char *text, const char *section, const char *key,
                      const char *value) {
  const char *body;
  const char *end;
  size_t len = strlen(text);
  size_t room =
      len + strlen(section) + strlen(key) + (value ? strlen(value) : 0) + 16;
  char *out = malloc(room);

  if (!out) {
    return NULL;
  }

  if (!find(text, section, &body, &end)) {
    if (!value) {
      memcpy(out, text, len + 1);
      return out;
    }

    /* a new section at the end, after a blank line */
    int nl = len && text[len - 1] != '\n';
    snprintf(out, room, "%s%s%s[%s]\n%s=%s\n", text, nl ? "\n" : "",
             len ? "\n" : "", section, key, value);
    return out;
  }

  for (const char *cur = body; cur < end;) {
    const char *stop = eol(cur);
    const char *val;

    if (is_key(cur, stop, key, &val)) {
      size_t head = (size_t)(value ? val - text : cur - text);
      const char *rest = value ? stop : (*stop ? stop + 1 : stop);

      snprintf(out, room, "%.*s%s%s", (int)head, text, value ? value : "",
               rest);
      return out;
    }

    cur = *stop ? stop + 1 : stop;
  }

  if (!value) {
    memcpy(out, text, len + 1);
    return out;
  }

  /* after the section's last line */
  size_t head = (size_t)(end - text);
  int nl = head && text[head - 1] != '\n';

  snprintf(out, room, "%.*s%s%s=%s\n%s", (int)head, text, nl ? "\n" : "", key,
           value, text + head);
  return out;
}

char *ctui_wm_ini_load(const char *path) {
  char *text = ctui_wm_file_read(path, NULL);
  return text || errno != ENOENT ? text : strdup("");
}

static void mkdirs(const char *path) {
  char dir[PATH_MAX];
  snprintf(dir, sizeof dir, "%s", path);

  for (char *cur = dir + 1; *cur; cur++) {
    if (*cur == '/') {
      *cur = '\0';
      mkdir(dir, 0755);
      *cur = '/';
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

  size_t len = strlen(text);
  size_t done = 0;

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
