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
  const char *st = getenv("XDG_STATE_HOME"), *home = getenv("HOME");
  int n = st && st[0] == '/' ? snprintf(out, cap, "%s/ctui-mail/remote", st)
          : home && home[0]
              ? snprintf(out, cap, "%s/.local/state/ctui-mail/remote", home)
              : -1;
  return n > 0 && (size_t)n < cap ? 0 : -1;
}

static int push(CTUI_WM_MAIL_REMOTE *r, const char *addr) {
  if (r->n == r->cap) {
    int c = r->cap ? r->cap * 2 : 16;
    char **g = realloc(r->a, (size_t)c * sizeof *g);
    if (!g) {
      return -1;
    }
    r->a = g;
    r->cap = c;
  }
  if (!(r->a[r->n] = strdup(addr))) {
    return -1;
  }
  r->n++;
  return 0;
}

static int has_addr(const CTUI_WM_MAIL_REMOTE *r, const char *addr) {
  for (int i = 0; i < r->n; i++) {
    if (!strcmp(r->a[i], addr)) {
      return 1;
    }
  }
  return 0;
}

int ctui_wm_mail_remote_load(CTUI_WM_MAIL_REMOTE *r, const char *path) {
  memset(r, 0, sizeof *r);
  if (!path) {
    return 0;
  }
  snprintf(r->path, sizeof r->path, "%s", path);
  FILE *f = fopen(path, "re");
  if (!f) {
    return 0;
  }
  char line[512];
  int rc = 0;
  while (rc == 0 && fgets(line, sizeof line, f)) {
    char addr[320];
    if (ctui_wm_mail_remote_addr(line, addr, sizeof addr) == 0 &&
        !has_addr(r, addr)) {
      rc = push(r, addr);
    }
  }
  fclose(f);
  return rc;
}

void ctui_wm_mail_remote_free(CTUI_WM_MAIL_REMOTE *r) {
  for (int i = 0; i < r->n; i++) {
    free(r->a[i]);
  }
  free(r->a);
  memset(r, 0, sizeof *r);
}

int ctui_wm_mail_remote_addr(const char *from, char *out, size_t cap) {
  if (!from || cap < 2) {
    return -1;
  }
  /* a bare first address (up to a comma, no <> in it), else the first
   * one in <> -- a name's quotes are gone by now (msg.h's), so its
   * comma ("Doe, Jo <jo@x>") is no address's end */
  const char *s = from, *e = from + strcspn(from, ",<");
  if (*e == '<' || !memchr(s, '@', (size_t)(e - s))) {
    const char *lt = strchr(from, '<'), *gt = lt ? strchr(lt, '>') : NULL;
    if (!gt) {
      return -1;
    }
    s = lt + 1;
    e = gt;
  }
  while (s < e && isspace((unsigned char)*s)) {
    s++;
  }
  while (e > s && isspace((unsigned char)e[-1])) {
    e--;
  }
  size_t n = (size_t)(e - s);
  const char *at = memchr(s, '@', n);
  if (!n || n >= cap || !at || at == s || at == e - 1) {
    return -1;
  }
  for (size_t i = 0; i < n; i++) {
    unsigned char c = (unsigned char)s[i];
    if (c <= ' ' || c == 0x7f || c == '<' || c == '>') {
      return -1;
    }
    out[i] = (char)tolower(c);
  }
  out[n] = '\0';
  return 0;
}

int ctui_wm_mail_remote_has(const CTUI_WM_MAIL_REMOTE *r, const char *from) {
  char addr[320];
  return ctui_wm_mail_remote_addr(from, addr, sizeof addr) == 0 &&
         has_addr(r, addr);
}

/* the file written whole (a temporary one renamed over it) */
static int save(const CTUI_WM_MAIL_REMOTE *r) {
  if (!r->path[0]) {
    return 0;
  }
  char dir[4096];
  snprintf(dir, sizeof dir, "%s", r->path);
  for (char *p = dir + 1; *p; p++) {
    if (*p == '/') {
      *p = '\0';
      mkdir(dir, 0700);
      *p = '/';
    }
  }
  char tmp[4200];
  snprintf(tmp, sizeof tmp, "%s.tmp", r->path);
  int fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
  FILE *f = fd >= 0 ? fdopen(fd, "w") : NULL;
  if (!f) {
    if (fd >= 0) {
      close(fd);
    }
    return -1;
  }
  for (int i = 0; i < r->n; i++) {
    fprintf(f, "%s\n", r->a[i]);
  }
  int bad = ferror(f);
  bad |= fclose(f) != 0;
  if (bad || rename(tmp, r->path) != 0) {
    unlink(tmp);
    return -1;
  }
  return 0;
}

int ctui_wm_mail_remote_add(CTUI_WM_MAIL_REMOTE *r, const char *from) {
  char addr[320];
  if (ctui_wm_mail_remote_addr(from, addr, sizeof addr) != 0) {
    return -1;
  }
  if (!has_addr(r, addr) && push(r, addr) != 0) {
    return -1;
  }
  return save(r);
}
