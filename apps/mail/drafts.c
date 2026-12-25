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
  const char *st = getenv("XDG_STATE_HOME");
  const char *home = getenv("HOME");
  char base[4096];

  if (st && *st) {
    snprintf(base, sizeof base, "%s", st);
  }

  else if (home && *home) {
    snprintf(base, sizeof base, "%s/.local/state", home);
  }

  else {
    return -1;
  }

  for (char *cur = base + 1; *cur; cur++) {
    if (*cur == '/') {
      *cur = '\0';
      mkdir(base, 0700);
      *cur = '/';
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
  static unsigned count; /* the drafts this process named: never twice (a
                      * global on purpose: the process is what it counts) */
  snprintf(out, cap, "%s/%lld-%d-%u.json", dir, (long long)time(NULL),
           (int)getpid(), ++count);
}

static void field(CTUI_BUF *buf, const char *key, const char *value, int last) {
  ctui_buf_printf(buf, "  \"%s\": ", key);
  ctui_json_quote(buf, value ? value : "");
  ctui_buf_add(buf, last ? "\n" : ",\n", last ? 1 : 2);
}

int ctui_wm_mail_draft_save(const char *path,
                            const CTUI_WM_MAIL_UNSENT *unsent) {
  CTUI_BUF buf = {0};
  ctui_buf_printf(&buf,
                  "{\n  \"kind\": %d,\n  \"orig_uid\": %u,\n"
                  "  \"saved\": %lld,\n",
                  unsent->kind, unsent->orig_uid,
                  unsent->saved ? unsent->saved : (long long)time(NULL));
  field(&buf, "account", unsent->account, 0);
  field(&buf, "orig_box", unsent->orig_box, 0);
  field(&buf, "to", unsent->to, 0);
  field(&buf, "cc", unsent->cc, 0);
  field(&buf, "bcc", unsent->bcc, 0);
  field(&buf, "subject", unsent->subject, 0);
  field(&buf, "in_reply_to", unsent->in_reply_to, 0);
  field(&buf, "references", unsent->references, 0);
  field(&buf, "body", unsent->body, 1);
  ctui_buf_add(&buf, "}\n", 2);

  if (!buf.s) {
    return -1;
  }

  char tmp[4200];
  snprintf(tmp, sizeof tmp, "%s.tmp", path);
  int fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
  int ok = fd >= 0;

  for (size_t off = 0; ok && off < buf.len;) {
    ssize_t w = write(fd, buf.s + off, buf.len - off);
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

  free(buf.s);
  if (!ok || rename(tmp, path) != 0) {
    unlink(tmp);
    return -1;
  }

  return 0;
}

static char *str(const CTUI_JSON *json, const char *key) {
  return strdup(ctui_json_str(ctui_json_get(json, key), ""));
}

int ctui_wm_mail_draft_load(const char *path, CTUI_WM_MAIL_UNSENT *unsent) {
  memset(unsent, 0, sizeof *unsent);
  char *text = ctui_wm_config_read(path);
  char err[128];
  CTUI_JSON *json = text ? ctui_json_parse(text, err, sizeof err) : NULL;

  free(text);
  if (!json) {
    return -1;
  }

  snprintf(unsent->account, sizeof unsent->account, "%s",
           ctui_json_str(ctui_json_get(json, "account"), ""));
  snprintf(unsent->orig_box, sizeof unsent->orig_box, "%s",
           ctui_json_str(ctui_json_get(json, "orig_box"), ""));
  unsent->kind = ctui_json_int(ctui_json_get(json, "kind"), 0);
  unsent->orig_uid = ctui_json_uint(ctui_json_get(json, "orig_uid"), 0);
  unsent->saved = ctui_json_llong(ctui_json_get(json, "saved"), 0);
  unsent->to = str(json, "to");
  unsent->cc = str(json, "cc");
  unsent->bcc = str(json, "bcc");
  unsent->subject = str(json, "subject");
  unsent->body = str(json, "body");
  unsent->in_reply_to = str(json, "in_reply_to");
  unsent->references = str(json, "references");
  ctui_json_free(json);

  if (!unsent->to || !unsent->cc || !unsent->bcc || !unsent->subject ||
      !unsent->body || !unsent->in_reply_to || !unsent->references) {
    ctui_wm_mail_draft_free(unsent);
    return -1;
  }

  return 0;
}

void ctui_wm_mail_draft_free(CTUI_WM_MAIL_UNSENT *unsent) {
  free(unsent->to);
  free(unsent->cc);
  free(unsent->bcc);
  free(unsent->subject);
  free(unsent->body);
  free(unsent->in_reply_to);
  free(unsent->references);
  memset(unsent, 0, sizeof *unsent);
}

int ctui_wm_mail_drafts_newest(const char *dir, char *out, size_t cap) {
  out[0] = '\0';
  DIR *folder = opendir(dir);

  if (!folder) {
    return 0;
  }

  int count = 0;
  time_t best = 0;
  struct dirent *entry;

  while ((entry = readdir(folder))) {
    size_t len = strlen(entry->d_name);
    if (len < 6 || strcmp(entry->d_name + len - 5, ".json") != 0) {
      continue;
    }

    char path[4400];
    snprintf(path, sizeof path, "%s/%s", dir, entry->d_name);
    struct stat file_info;

    if (stat(path, &file_info) != 0 || !S_ISREG(file_info.st_mode)) {
      continue;
    }

    count++;
    if (!out[0] || file_info.st_mtime > best) {
      best = file_info.st_mtime;
      snprintf(out, cap, "%s", path);
    }
  }

  closedir(folder);
  return count;
}
