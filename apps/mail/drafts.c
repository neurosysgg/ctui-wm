#define _DEFAULT_SOURCE
#include "drafts.h"

#include "base/config.h"
#include "json/json.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

int ctui_wm_mail_drafts_dir(char *out, size_t cap) {
  const char *st = getenv("XDG_STATE_HOME"), *home = getenv("HOME");
  char base[4096];
  if (st && *st) {
    snprintf(base, sizeof base, "%s", st);
  } else if (home && *home) {
    snprintf(base, sizeof base, "%s/.local/state", home);
  } else {
    return -1;
  }
  for (char *p = base + 1; *p; p++) {
    if (*p == '/') {
      *p = '\0';
      mkdir(base, 0700);
      *p = '/';
    }
  }
  mkdir(base, 0700);
  char mail[4200];
  snprintf(mail, sizeof mail, "%s/ctui-mail", base);
  mkdir(mail, 0700);
  if ((size_t)snprintf(out, cap, "%s/drafts", mail) >= cap) {
    return -1;
  }
  return mkdir(out, 0700) == 0 || errno == EEXIST ? 0 : -1;
}

void ctui_wm_mail_draft_path(const char *dir, char *out, size_t cap) {
  static unsigned n; /* the drafts this process named: never twice (a
                      * global on purpose: the process is what it counts) */
  snprintf(out, cap, "%s/%lld-%d-%u.json", dir, (long long)time(NULL),
           (int)getpid(), ++n);
}

static void field(CTUI_BUF *b, const char *key, const char *v, int last) {
  ctui_buf_printf(b, "  \"%s\": ", key);
  ctui_json_quote(b, v ? v : "");
  ctui_buf_add(b, last ? "\n" : ",\n", last ? 1 : 2);
}

int ctui_wm_mail_draft_save(const char *path, const CTUI_WM_MAIL_UNSENT *d) {
  CTUI_BUF b = {0};
  ctui_buf_printf(&b,
                  "{\n  \"kind\": %d,\n  \"orig_uid\": %u,\n"
                  "  \"saved\": %lld,\n",
                  d->kind, d->orig_uid,
                  d->saved ? d->saved : (long long)time(NULL));
  field(&b, "account", d->account, 0);
  field(&b, "orig_box", d->orig_box, 0);
  field(&b, "to", d->to, 0);
  field(&b, "cc", d->cc, 0);
  field(&b, "bcc", d->bcc, 0);
  field(&b, "subject", d->subject, 0);
  field(&b, "in_reply_to", d->in_reply_to, 0);
  field(&b, "references", d->references, 0);
  field(&b, "body", d->body, 1);
  ctui_buf_add(&b, "}\n", 2);
  if (!b.s) {
    return -1;
  }
  char tmp[4200];
  snprintf(tmp, sizeof tmp, "%s.tmp", path);
  int fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
  int ok = fd >= 0;
  for (size_t off = 0; ok && off < b.len;) {
    ssize_t w = write(fd, b.s + off, b.len - off);
    if (w < 0 && errno == EINTR) {
      continue;
    }
    ok = w > 0;
    off += w > 0 ? (size_t)w : 0;
  }
  if (fd >= 0) {
    ok &= fsync(fd) == 0;
    close(fd);
  }
  free(b.s);
  if (!ok || rename(tmp, path) != 0) {
    unlink(tmp);
    return -1;
  }
  return 0;
}

static char *str(const CTUI_JSON *j, const char *key) {
  return strdup(ctui_json_str(ctui_json_get(j, key), ""));
}

int ctui_wm_mail_draft_load(const char *path, CTUI_WM_MAIL_UNSENT *d) {
  memset(d, 0, sizeof *d);
  char *text = ctui_wm_config_read(path);
  char err[128];
  CTUI_JSON *j = text ? ctui_json_parse(text, err, sizeof err) : NULL;
  free(text);
  if (!j) {
    return -1;
  }
  snprintf(d->account, sizeof d->account, "%s",
           ctui_json_str(ctui_json_get(j, "account"), ""));
  snprintf(d->orig_box, sizeof d->orig_box, "%s",
           ctui_json_str(ctui_json_get(j, "orig_box"), ""));
  d->kind = ctui_json_int(ctui_json_get(j, "kind"), 0);
  d->orig_uid = ctui_json_uint(ctui_json_get(j, "orig_uid"), 0);
  d->saved = ctui_json_llong(ctui_json_get(j, "saved"), 0);
  d->to = str(j, "to");
  d->cc = str(j, "cc");
  d->bcc = str(j, "bcc");
  d->subject = str(j, "subject");
  d->body = str(j, "body");
  d->in_reply_to = str(j, "in_reply_to");
  d->references = str(j, "references");
  ctui_json_free(j);
  if (!d->to || !d->cc || !d->bcc || !d->subject || !d->body ||
      !d->in_reply_to || !d->references) {
    ctui_wm_mail_draft_free(d);
    return -1;
  }
  return 0;
}

void ctui_wm_mail_draft_free(CTUI_WM_MAIL_UNSENT *d) {
  free(d->to);
  free(d->cc);
  free(d->bcc);
  free(d->subject);
  free(d->body);
  free(d->in_reply_to);
  free(d->references);
  memset(d, 0, sizeof *d);
}

int ctui_wm_mail_drafts_newest(const char *dir, char *out, size_t cap) {
  out[0] = '\0';
  DIR *d = opendir(dir);
  if (!d) {
    return 0;
  }
  int n = 0;
  time_t best = 0;
  struct dirent *de;
  while ((de = readdir(d))) {
    size_t l = strlen(de->d_name);
    if (l < 6 || strcmp(de->d_name + l - 5, ".json") != 0) {
      continue;
    }
    char path[4400];
    snprintf(path, sizeof path, "%s/%s", dir, de->d_name);
    struct stat st;
    if (stat(path, &st) != 0 || !S_ISREG(st.st_mode)) {
      continue;
    }
    n++;
    if (!out[0] || st.st_mtime > best) {
      best = st.st_mtime;
      snprintf(out, cap, "%s", path);
    }
  }
  closedir(d);
  return n;
}
