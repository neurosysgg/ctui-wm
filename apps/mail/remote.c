/* Remote content in mails: the senders said yes to (remote.h). */
#define _GNU_SOURCE

#include "remote.h"

#include <ctype.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

int ctui_wm_mail_remote_path(char *out, size_t cap) {
  const char *st = getenv("XDG_STATE_HOME");
  const char *home = getenv("HOME");
  int written =
      st && st[0] == '/' ? snprintf(out, cap, "%s/ctui-mail/remote", st)
      : home && home[0]
          ? snprintf(out, cap, "%s/.local/state/ctui-mail/remote", home)
          : -1;

  return written > 0 && (size_t)written < cap ? 0 : -1;
}

static int push(CTUI_WM_MAIL_REMOTE *remote, const char *addr) {
  if (remote->n == remote->cap) {
    int new_cap = remote->cap ? remote->cap * 2 : 16;
    char **groups = realloc(remote->a, (size_t)new_cap * sizeof *groups);

    if (!groups) {
      return -1;
    }

    remote->a = groups;
    remote->cap = new_cap;
  }

  if (!(remote->a[remote->n] = strdup(addr))) {
    return -1;
  }

  remote->n++;
  return 0;
}

static int has_addr(const CTUI_WM_MAIL_REMOTE *remote, const char *addr) {
  for (int i = 0; i < remote->n; i++) {
    if (!strcmp(remote->a[i], addr)) {
      return 1;
    }
  }

  return 0;
}

int ctui_wm_mail_remote_load(CTUI_WM_MAIL_REMOTE *remote, const char *path) {
  memset(remote, 0, sizeof *remote);
  if (!path) {
    return 0;
  }

  snprintf(remote->path, sizeof remote->path, "%s", path);
  FILE *file = fopen(path, "re");

  if (!file) {
    return 0;
  }

  char line[512];
  int rc = 0;

  while (rc == 0 && fgets(line, sizeof line, file)) {
    char addr[320];
    if (ctui_wm_mail_remote_addr(line, addr, sizeof addr) == 0 &&
        !has_addr(remote, addr)) {
      rc = push(remote, addr);
    }
  }

  fclose(file);
  return rc;
}

void ctui_wm_mail_remote_free(CTUI_WM_MAIL_REMOTE *remote) {
  for (int i = 0; i < remote->n; i++) {
    free(remote->a[i]);
  }

  free(remote->a);
  memset(remote, 0, sizeof *remote);
}

int ctui_wm_mail_remote_addr(const char *from, char *out, size_t cap) {
  if (!from || cap < 2) {
    return -1;
  }

  /* a bare first address (up to a comma, no <> in it), else the first
   * one in <> -- a name's quotes are gone by now (msg.h's), so its
   * comma ("Doe, Jo <jo@x>") is no address's end */
  const char *text = from;
  const char *end = from + strcspn(from, ",<");

  if (*end == '<' || !memchr(text, '@', (size_t)(end - text))) {
    const char *less_at = strchr(from, '<');
    const char *greater = less_at ? strchr(less_at, '>') : NULL;

    if (!greater) {
      return -1;
    }

    text = less_at + 1;
    end = greater;
  }

  while (text < end && isspace((unsigned char)*text)) {
    text++;
  }

  while (end > text && isspace((unsigned char)end[-1])) {
    end--;
  }

  size_t len = (size_t)(end - text);
  const char *at = memchr(text, '@', len);

  if (!len || len >= cap || !at || at == text || at == end - 1) {
    return -1;
  }

  for (size_t i = 0; i < len; i++) {
    unsigned char ch = (unsigned char)text[i];
    if (ch <= ' ' || ch == 0x7f || ch == '<' || ch == '>') {
      return -1;
    }

    out[i] = (char)tolower(ch);
  }

  out[len] = '\0';
  return 0;
}

int ctui_wm_mail_remote_has(const CTUI_WM_MAIL_REMOTE *remote,
                            const char *from) {
  char addr[320];
  return ctui_wm_mail_remote_addr(from, addr, sizeof addr) == 0 &&
         has_addr(remote, addr);
}

/* the file written whole (a temporary one renamed over it) */
static int save(const CTUI_WM_MAIL_REMOTE *remote) {
  if (!remote->path[0]) {
    return 0;
  }

  char dir[4096];
  snprintf(dir, sizeof dir, "%s", remote->path);

  for (char *cur = dir + 1; *cur; cur++) {
    if (*cur == '/') {
      *cur = '\0';
      mkdir(dir, 0700);
      *cur = '/';
    }
  }

  char tmp[4200];
  snprintf(tmp, sizeof tmp, "%s.tmp", remote->path);
  int fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
  FILE *file = fd >= 0 ? fdopen(fd, "w") : NULL;

  if (!file) {
    if (fd >= 0) {
      close(fd);
    }

    return -1;
  }

  for (int i = 0; i < remote->n; i++) {
    fprintf(file, "%s\n", remote->a[i]);
  }

  int bad = ferror(file);
  bad |= fclose(file) != 0;

  if (bad || rename(tmp, remote->path) != 0) {
    unlink(tmp);
    return -1;
  }

  return 0;
}

int ctui_wm_mail_remote_add(CTUI_WM_MAIL_REMOTE *remote, const char *from) {
  char addr[320];
  if (ctui_wm_mail_remote_addr(from, addr, sizeof addr) != 0) {
    return -1;
  }

  if (!has_addr(remote, addr) && push(remote, addr) != 0) {
    return -1;
  }

  return save(remote);
}
