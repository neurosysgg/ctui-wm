/* mkstemp, fchmod are POSIX, not C11 */
#define _POSIX_C_SOURCE 200809L

#include "hcache.h"

#include "imap.h"

#include "ctui.h"

#include <dirent.h>
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define BOX_MAGIC "ctui-mail-box 1\n"
#define FOLDERS_MAGIC "ctui-mail-folders 1\n"
#define MAX_UIDS (4 << 20) /* imapc.h's CTUI_WM_IMAPC_MAX_UIDS */
#define MAX_FILE (256ll << 20)

void ctui_wm_mail_box_free(CTUI_WM_MAIL_BOX *box) {
  free(box->uids);
  free(box->sums);
  *box = (CTUI_WM_MAIL_BOX){-1, -1, -1, NULL, 0, NULL, 0};
}

/* --- where --- */

int ctui_wm_mail_hcache_dir(const CTUI_WM_MAIL_ACCOUNT *account, char *out,
                            size_t cap) {
  const char *xdg = getenv("XDG_CACHE_HOME");
  const char *home = getenv("HOME");
  int written = xdg && xdg[0] == '/' ? snprintf(out, cap, "%s/ctui-mail/", xdg)
                : home && home[0]
                    ? snprintf(out, cap, "%s/.cache/ctui-mail/", home)
                    : -1;

  if (written <= 0 || (size_t)written >= cap) {
    return -1;
  }

  char who[600];
  snprintf(who, sizeof who, "%s@%s", account->in.user, account->in.host);

  for (char *c = who; *c; c++) {
    if (*c == '/' || (unsigned char)*c < ' ' || *c == 0x7f) {
      *c = '_';
    }
  }

  if (!strcmp(who, ".") || !strcmp(who, "..")) {
    who[0] = '_';
  }

  int more = snprintf(out + written, cap - (size_t)written, "%s", who);
  return more > 0 && (size_t)more < cap - (size_t)written ? 0 : -1;
}

/* dir and its parents made (0700) */
static int mkdirs(const char *dir) {
  char path[4096];
  size_t len = strlen(dir);

  if (len >= sizeof path) {
    return -1;
  }

  memcpy(path, dir, len + 1);
  for (size_t i = 1; i <= len; i++) {
    if (path[i] == '/' || path[i] == '\0') {
      char ch = path[i];
      path[i] = '\0';

      if (mkdir(path, 0700) != 0 && errno != EEXIST) {
        return -1;
      }

      path[i] = ch;
    }
  }

  return 0;
}

static uint64_t hash(const char *text) {
  uint64_t h = 0xcbf29ce484222325ULL;
  for (const unsigned char *c = (const unsigned char *)text; *c; c++) {
    h = (h ^ *c) * 0x100000001b3ULL;
  }

  return h;
}

static int box_path(const char *dir, const char *mailbox, char *out,
                    size_t cap) {
  int written = snprintf(out, cap, "%s/box-%016llx", dir,
                         (unsigned long long)hash(mailbox));
  return written > 0 && (size_t)written < cap ? 0 : -1;
}

/* --- writing --- */

/* `text` with tabs, line breaks and other control bytes as spaces appended */
static void add_clean(CTUI_BUF *buf, const char *text) {
  for (const char *cur = text; *cur; cur++) {
    char ch = (unsigned char)*cur < ' ' || *cur == 0x7f ? ' ' : *cur;
    ctui_buf_add(buf, &ch, 1);
  }
}

void ctui_wm_mail_hcache_box_format(const char *mailbox,
                                    const CTUI_WM_MAIL_BOX *box,
                                    CTUI_BUF *out) {
  ctui_buf_add(out, BOX_MAGIC, strlen(BOX_MAGIC));
  ctui_buf_add(out, "mailbox ", 8);
  add_clean(out, mailbox);
  ctui_buf_printf(out, "\nvalidity %lld\nmodseq %lld\nuidnext %lld\nuids ",
                  box->validity, box->modseq, box->uidnext);
  CTUI_BUF set = {0};

  ctui_wm_imap_set_of(&set, box->uids, box->n);
  if (set.s) {
    ctui_buf_add(out, set.s, set.len);
  }

  free(set.s);
  ctui_buf_add(out, "\n", 1);

  for (int i = 0; i < box->nsums; i++) {
    const CTUI_WM_MAIL_SUMMARY *sum = &box->sums[i];
    ctui_buf_printf(out, "m %u %u %lld %lld\t", sum->uid, sum->flags, sum->date,
                    sum->size);
    add_clean(out, sum->from);
    ctui_buf_add(out, "\t", 1);
    add_clean(out, sum->to);
    ctui_buf_add(out, "\t", 1);
    add_clean(out, sum->subject);
    ctui_buf_add(out, "\n", 1);
  }
}

void ctui_wm_mail_hcache_folders_format(const CTUI_WM_MAIL_FOLDER *folder,
                                        int count, CTUI_BUF *out) {
  ctui_buf_add(out, FOLDERS_MAGIC, strlen(FOLDERS_MAGIC));
  for (int i = 0; i < count; i++) {
    if (strpbrk(folder[i].name, "\t\r\n")) {
      continue; /* a name we couldn't read back */
    }

    ctui_buf_printf(out, "f %d %d %d %d %lld %lld\t",
                    (unsigned char)folder[i].delim, folder[i].depth,
                    folder[i].special, folder[i].noselect, folder[i].messages,
                    folder[i].unseen);
    ctui_buf_add(out, folder[i].name, strlen(folder[i].name));
    ctui_buf_add(out, "\t", 1);
    add_clean(out, folder[i].label);
    ctui_buf_add(out, "\n", 1);
  }
}

/* text written to path through a temporary file renamed in: 0, or -1 */
static int write_file(const char *dir, const char *path, const CTUI_BUF *buf) {
  if (mkdirs(dir) != 0) {
    ctui_logf(E_WRN, "[CTUI_WM:MAIL] - can't make %s: %s\n", dir,
              strerror(errno));
    return -1;
  }

  char tmp[4200];
  if (snprintf(tmp, sizeof tmp, "%s.XXXXXX", path) >= (int)sizeof tmp) {
    return -1;
  }

  int fd = mkstemp(tmp);
  if (fd < 0) {
    ctui_logf(E_WRN, "[CTUI_WM:MAIL] - can't write %s: %s\n", path,
              strerror(errno));
    return -1;
  }

  (void)fchmod(fd, 0600);
  size_t off = 0;

  while (off < buf->len) {
    ssize_t w = write(fd, buf->s + off, buf->len - off);
    if (w <= 0 && errno != EINTR) {
      break;
    }

    off += w > 0 ? (size_t)w : 0;
  }

  int ok = off == buf->len;
  if (close(fd) != 0) {
    ok = 0;
  }

  if (!ok || rename(tmp, path) != 0) {
    ctui_logf(E_WRN, "[CTUI_WM:MAIL] - can't write %s: %s\n", path,
              strerror(errno));
    unlink(tmp);
    return -1;
  }

  return 0;
}

int ctui_wm_mail_hcache_box_save(const char *dir, const char *mailbox,
                                 const CTUI_WM_MAIL_BOX *box) {
  char path[4200];
  if (box_path(dir, mailbox, path, sizeof path) != 0) {
    return -1;
  }

  CTUI_BUF buf = {0};
  ctui_wm_mail_hcache_box_format(mailbox, box, &buf);
  int rc = buf.s ? write_file(dir, path, &buf) : -1;

  free(buf.s);
  return rc;
}

int ctui_wm_mail_hcache_folders_save(const char *dir,
                                     const CTUI_WM_MAIL_FOLDER *folder,
                                     int count) {
  char path[4200];
  if (snprintf(path, sizeof path, "%s/folders", dir) >= (int)sizeof path) {
    return -1;
  }

  CTUI_BUF buf = {0};
  ctui_wm_mail_hcache_folders_format(folder, count, &buf);
  int rc = buf.s ? write_file(dir, path, &buf) : -1;

  free(buf.s);
  return rc;
}

/* --- reading --- */

/* the next line of [*cur_at, end) (without its '\n') in *text_at, *len: 0, or
 * -1 at the end */
static int next_line(const char **cur_at, const char *end, const char **text_at,
                     size_t *len) {
  if (*cur_at >= end) {
    return -1;
  }

  const char *newline = memchr(*cur_at, '\n', (size_t)(end - *cur_at));
  *text_at = *cur_at;
  *len = newline ? (size_t)(newline - *cur_at) : (size_t)(end - *cur_at);
  *cur_at = newline ? newline + 1 : end;

  return 0;
}

/* `text` (`len` bytes) into out (cap), cut at a character's start */
static void copy_cut(char *out, size_t cap, const char *text, size_t len) {
  if (len >= cap) {
    len = cap - 1;
    while (len > 0 && ((unsigned char)text[len] & 0xC0) == 0x80) {
      len--;
    }
  }

  memcpy(out, text, len);
  out[len] = '\0';

  for (size_t i = 0; i < len; i++) {
    if (out[i] == '\0') {
      out[i] = ' ';
    }
  }
}

/* "key " at the line's start: its value's start, else NULL */
static const char *keyed(const char *text, size_t len, const char *key,
                         size_t *vlen) {
  size_t text_len = strlen(key);
  if (len <= text_len || memcmp(text, key, text_len) != 0 ||
      text[text_len] != ' ') {
    return NULL;
  }

  *vlen = len - text_len - 1;
  return text + text_len + 1;
}

/* a whole number in `text` (`len` bytes): 0, or -1 */
static int number(const char *text, size_t len, long long *values) {
  char title[32];
  if (len == 0 || len >= sizeof title) {
    return -1;
  }

  memcpy(title, text, len);
  title[len] = '\0';
  char *end;

  errno = 0;
  *values = strtoll(title, &end, 10);
  return *end || errno ? -1 : 0;
}

/* "m UID FLAGS DATE SIZE\tfrom\tto\tsubject" into `summary`: 0, or -1 */
static int sum_line(const char *text, size_t len,
                    CTUI_WM_MAIL_SUMMARY *summary) {
  const char *found = memchr(text, '\t', len);
  if (!found || len < 2 || text[0] != 'm' || text[1] != ' ') {
    return -1;
  }

  char head[128];
  size_t head_len = (size_t)(found - text);

  if (head_len >= sizeof head) {
    return -1;
  }

  memcpy(head, text, head_len);
  head[head_len] = '\0';
  unsigned long long uid;
  unsigned long long flags;
  long long date;
  long long size;
  char extra;

  if (sscanf(head, "m %llu %llu %lld %lld %c", &uid, &flags, &date, &size,
             &extra) != 4 ||
      uid == 0 || uid > 0xFFFFFFFFull || flags > 0xFFFFu) {
    return -1;
  }

  const char *end = text + len;
  const char *field = found + 1;
  const char *at = memchr(field, '\t', (size_t)(end - field));
  const char *third_tab =
      at ? memchr(at + 1, '\t', (size_t)(end - at - 1)) : NULL;

  if (!third_tab) {
    return -1;
  }

  memset(summary, 0, sizeof *summary);
  summary->uid = (unsigned)uid;
  summary->flags = (unsigned)flags;
  summary->date = date < -1 ? -1 : date;
  summary->size = size < -1 ? -1 : size;
  copy_cut(summary->from, sizeof summary->from, field, (size_t)(at - field));
  copy_cut(summary->to, sizeof summary->to, at + 1,
           (size_t)(third_tab - at - 1));
  copy_cut(summary->subject, sizeof summary->subject, third_tab + 1,
           (size_t)(end - third_tab - 1));

  return 0;
}

static int cmp_sum(const void *a, const void *b) {
  unsigned x = ((const CTUI_WM_MAIL_SUMMARY *)a)->uid;
  unsigned y = ((const CTUI_WM_MAIL_SUMMARY *)b)->uid;
  return x < y ? -1 : x > y;
}

int ctui_wm_mail_hcache_box_parse(const char *text, size_t text_len,
                                  const char *mailbox, CTUI_WM_MAIL_BOX *box) {
  *box = (CTUI_WM_MAIL_BOX){-1, -1, -1, NULL, 0, NULL, 0};
  const char *cur = text;
  const char *end = text + text_len;
  const char *str;
  size_t len;
  size_t value_len;
  const char *value;
  size_t match_len = strlen(BOX_MAGIC);

  if (text_len < match_len || memcmp(text, BOX_MAGIC, match_len) != 0) {
    return -1;
  }

  cur += match_len;
  /* the name as written (cleaned) must be mailbox's */
  CTUI_BUF want = {0};
  add_clean(&want, mailbox);
  int same = next_line(&cur, end, &str, &len) == 0 &&
             (value = keyed(str, len, "mailbox", &value_len)) != NULL &&
             value_len == want.len &&
             (!value_len || !memcmp(value, want.s, value_len));

  free(want.s);
  if (!same) {
    return -1;
  }

  int cap = 0;
  while (next_line(&cur, end, &str, &len) == 0) {
    long long x;
    if ((value = keyed(str, len, "validity", &value_len)) &&
        number(value, value_len, &x) == 0) {
      box->validity = x < -1 ? -1 : x;
    }

    else if ((value = keyed(str, len, "modseq", &value_len)) &&
             number(value, value_len, &x) == 0) {
      box->modseq = x < -1 ? -1 : x;
    }

    else if ((value = keyed(str, len, "uidnext", &value_len)) &&
             number(value, value_len, &x) == 0) {
      box->uidnext = x < -1 ? -1 : x;
    }

    else if ((value = keyed(str, len, "uids", &value_len)) && !box->uids) {
      char *set = malloc(value_len + 1);
      if (!set) {
        break;
      }

      memcpy(set, value, value_len);
      set[value_len] = '\0';

      if (ctui_wm_imap_set_parse(set, MAX_UIDS, &box->uids, &box->n) != 0) {
        box->uids = NULL;
        box->n = 0;
      }

      free(set);
    }

    else if (len && str[0] == 'm') {
      CTUI_WM_MAIL_SUMMARY summary;
      if (sum_line(str, len, &summary) != 0 || box->nsums >= MAX_UIDS) {
        continue;
      }

      if (box->nsums == cap) {
        int col_count = cap ? cap * 2 : 64;
        CTUI_WM_MAIL_SUMMARY *mail_summary =
            realloc(box->sums, (size_t)col_count * sizeof *mail_summary);

        if (!mail_summary) {
          break;
        }

        box->sums = mail_summary;
        cap = col_count;
      }

      box->sums[box->nsums++] = summary;
    }
  }

  if (box->nsums > 1) {
    qsort(box->sums, (size_t)box->nsums, sizeof *box->sums, cmp_sum);
    int line_no = 1;

    for (int i = 1; i < box->nsums; i++) {
      if (box->sums[i].uid != box->sums[line_no - 1].uid) {
        box->sums[line_no++] = box->sums[i];
      }
    }

    box->nsums = line_no;
  }

  return 0;
}

int ctui_wm_mail_hcache_folders_parse(const char *text, size_t text_len,
                                      CTUI_WM_MAIL_FOLDER **folder,
                                      int *field_count) {
  *folder = NULL;
  *field_count = 0;
  size_t match_len = strlen(FOLDERS_MAGIC);

  if (text_len < match_len || memcmp(text, FOLDERS_MAGIC, match_len) != 0) {
    return -1;
  }

  const char *cur = text + match_len;
  const char *end = text + text_len;
  const char *str;
  size_t len;
  int cap = 0;

  while (next_line(&cur, end, &str, &len) == 0) {
    const char *found = memchr(str, '\t', len);
    const char *at =
        found ? memchr(found + 1, '\t', (size_t)(str + len - found - 1)) : NULL;
    char head[160];

    if (!at || (size_t)(found - str) >= sizeof head || at == found + 1 ||
        (size_t)(at - found - 1) >= sizeof(*folder)->name ||
        *field_count >= 100000) {
      continue;
    }

    memcpy(head, str, (size_t)(found - str));
    head[found - str] = '\0';
    int delim;
    int depth;
    int special;
    int noselect;
    long long messages;
    long long unseen;
    char extra;

    if (sscanf(head, "f %d %d %d %d %lld %lld %c", &delim, &depth, &special,
               &noselect, &messages, &unseen, &extra) != 6 ||
        delim < 0 || delim > 127 || depth < 0 || depth > 64 || special < 0 ||
        special > CTUI_WM_MAIL_F_OTHER) {
      continue;
    }

    if (*field_count == cap) {
      int col_count = cap ? cap * 2 : 16;
      CTUI_WM_MAIL_FOLDER *mail_folder =
          realloc(*folder, (size_t)col_count * sizeof *mail_folder);

      if (!mail_folder) {
        break;
      }

      *folder = mail_folder;
      cap = col_count;
    }

    CTUI_WM_MAIL_FOLDER *folder_out = &(*folder)[(*field_count)++];
    memset(folder_out, 0, sizeof *folder_out);
    copy_cut(folder_out->name, sizeof folder_out->name, found + 1,
             (size_t)(at - found - 1));
    copy_cut(folder_out->label, sizeof folder_out->label, at + 1,
             (size_t)(str + len - at - 1));
    folder_out->delim = (char)delim;
    folder_out->depth = depth;
    folder_out->special = special;
    folder_out->noselect = noselect != 0;
    folder_out->messages = messages < -1 ? -1 : messages;
    folder_out->unseen = unseen < -1 ? -1 : unseen;
  }

  return 0;
}

/* path's whole content (NUL-terminated) into *out: its length, or -1 */
static long long read_file(const char *path, char **out) {
  *out = NULL;
  FILE *file = fopen(path, "rb");

  if (!file) {
    return -1;
  }

  CTUI_BUF buf = {0};
  char chunk[65536];

  for (;;) {
    size_t got = fread(chunk, 1, sizeof chunk, file);
    ctui_buf_add(&buf, chunk, got);

    if (got < sizeof chunk || (long long)buf.len >= MAX_FILE) {
      break;
    }
  }

  fclose(file);
  if (!buf.s) {
    return -1;
  }

  *out = buf.s;
  return (long long)buf.len;
}

int ctui_wm_mail_hcache_box_load(const char *dir, const char *mailbox,
                                 CTUI_WM_MAIL_BOX *box) {
  *box = (CTUI_WM_MAIL_BOX){-1, -1, -1, NULL, 0, NULL, 0};
  char path[4200];
  char *text;
  long long text_len;

  if (box_path(dir, mailbox, path, sizeof path) != 0 ||
      (text_len = read_file(path, &text)) < 0) {
    return 0;
  }

  int rc = ctui_wm_mail_hcache_box_parse(text, (size_t)text_len, mailbox, box);
  free(text);
  return rc == 0;
}

int ctui_wm_mail_hcache_folders_load(const char *dir,
                                     CTUI_WM_MAIL_FOLDER **folder,
                                     int *field_count) {
  *folder = NULL;
  *field_count = 0;
  char path[4200];
  char *text;
  long long text_len;

  if (snprintf(path, sizeof path, "%s/folders", dir) >= (int)sizeof path ||
      (text_len = read_file(path, &text)) < 0) {
    return 0;
  }

  int rc = ctui_wm_mail_hcache_folders_parse(text, (size_t)text_len, folder,
                                             field_count);
  free(text);
  return rc == 0;
}

int ctui_wm_mail_hcache_prune(const char *dir,
                              const CTUI_WM_MAIL_FOLDER *mail_folder,
                              int count) {
  DIR *folder = opendir(dir);
  if (!folder) {
    return 0;
  }

  int gone = 0;
  struct dirent *entry;

  while ((entry = readdir(folder))) {
    unsigned long long h;
    char extra;

    if (strncmp(entry->d_name, "box-", 4) != 0 ||
        sscanf(entry->d_name + 4, "%16llx%c", &h, &extra) != 1) {
      continue; /* not a mailbox's (a temporary one included) */
    }

    int keep = 0;
    for (int i = 0; i < count && !keep; i++) {
      keep = hash(mail_folder[i].name) == h;
    }

    char path[4200];
    if (!keep &&
        snprintf(path, sizeof path, "%s/%s", dir, entry->d_name) <
            (int)sizeof path &&
        unlink(path) == 0) {
      gone++;
    }
  }

  closedir(folder);
  return gone;
}
