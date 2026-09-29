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

void ctui_wm_mail_box_free(CTUI_WM_MAIL_BOX *b) {
  free(b->uids);
  free(b->sums);
  *b = (CTUI_WM_MAIL_BOX){-1, -1, -1, NULL, 0, NULL, 0};
}

/* --- where --- */

int ctui_wm_mail_hcache_dir(const CTUI_WM_MAIL_ACCOUNT *a, char *out,
                            size_t cap) {
  const char *xdg = getenv("XDG_CACHE_HOME"), *home = getenv("HOME");
  int n = xdg && xdg[0] == '/' ? snprintf(out, cap, "%s/ctui-mail/", xdg)
          : home && home[0] ? snprintf(out, cap, "%s/.cache/ctui-mail/", home)
                            : -1;
  if (n <= 0 || (size_t)n >= cap) {
    return -1;
  }
  char who[600];
  snprintf(who, sizeof who, "%s@%s", a->in.user, a->in.host);
  for (char *c = who; *c; c++) {
    if (*c == '/' || (unsigned char)*c < ' ' || *c == 0x7f) {
      *c = '_';
    }
  }
  if (!strcmp(who, ".") || !strcmp(who, "..")) {
    who[0] = '_';
  }
  int m = snprintf(out + n, cap - (size_t)n, "%s", who);
  return m > 0 && (size_t)m < cap - (size_t)n ? 0 : -1;
}

/* dir and its parents made (0700) */
static int mkdirs(const char *dir) {
  char p[4096];
  size_t n = strlen(dir);
  if (n >= sizeof p) {
    return -1;
  }
  memcpy(p, dir, n + 1);
  for (size_t i = 1; i <= n; i++) {
    if (p[i] == '/' || p[i] == '\0') {
      char c = p[i];
      p[i] = '\0';
      if (mkdir(p, 0700) != 0 && errno != EEXIST) {
        return -1;
      }
      p[i] = c;
    }
  }
  return 0;
}

static uint64_t hash(const char *s) {
  uint64_t h = 0xcbf29ce484222325ULL;
  for (const unsigned char *c = (const unsigned char *)s; *c; c++) {
    h = (h ^ *c) * 0x100000001b3ULL;
  }
  return h;
}

static int box_path(const char *dir, const char *mailbox, char *out,
                    size_t cap) {
  int n = snprintf(out, cap, "%s/box-%016llx", dir,
                   (unsigned long long)hash(mailbox));
  return n > 0 && (size_t)n < cap ? 0 : -1;
}

/* --- writing --- */

/* s with tabs, line breaks and other control bytes as spaces appended */
static void add_clean(CTUI_WM_BUF *b, const char *s) {
  for (const char *p = s; *p; p++) {
    char c = (unsigned char)*p < ' ' || *p == 0x7f ? ' ' : *p;
    ctui_wm_buf_add(b, &c, 1);
  }
}

void ctui_wm_mail_hcache_box_format(const char *mailbox,
                                    const CTUI_WM_MAIL_BOX *b,
                                    CTUI_WM_BUF *out) {
  ctui_wm_buf_add(out, BOX_MAGIC, strlen(BOX_MAGIC));
  ctui_wm_buf_add(out, "mailbox ", 8);
  add_clean(out, mailbox);
  ctui_wm_buf_printf(out, "\nvalidity %lld\nmodseq %lld\nuidnext %lld\nuids ",
                     b->validity, b->modseq, b->uidnext);
  CTUI_WM_BUF set = {0};
  ctui_wm_imap_set_of(&set, b->uids, b->n);
  if (set.s) {
    ctui_wm_buf_add(out, set.s, set.len);
  }
  free(set.s);
  ctui_wm_buf_add(out, "\n", 1);
  for (int i = 0; i < b->nsums; i++) {
    const CTUI_WM_MAIL_SUMMARY *m = &b->sums[i];
    ctui_wm_buf_printf(out, "m %u %u %lld %lld\t", m->uid, m->flags, m->date,
                       m->size);
    add_clean(out, m->from);
    ctui_wm_buf_add(out, "\t", 1);
    add_clean(out, m->to);
    ctui_wm_buf_add(out, "\t", 1);
    add_clean(out, m->subject);
    ctui_wm_buf_add(out, "\n", 1);
  }
}

void ctui_wm_mail_hcache_folders_format(const CTUI_WM_MAIL_FOLDER *f, int n,
                                        CTUI_WM_BUF *out) {
  ctui_wm_buf_add(out, FOLDERS_MAGIC, strlen(FOLDERS_MAGIC));
  for (int i = 0; i < n; i++) {
    if (strpbrk(f[i].name, "\t\r\n")) {
      continue; /* a name we couldn't read back */
    }
    ctui_wm_buf_printf(out, "f %d %d %d %d %lld %lld\t",
                       (unsigned char)f[i].delim, f[i].depth, f[i].special,
                       f[i].noselect, f[i].messages, f[i].unseen);
    ctui_wm_buf_add(out, f[i].name, strlen(f[i].name));
    ctui_wm_buf_add(out, "\t", 1);
    add_clean(out, f[i].label);
    ctui_wm_buf_add(out, "\n", 1);
  }
}

/* text written to path through a temporary file renamed in: 0, or -1 */
static int write_file(const char *dir, const char *path, const CTUI_WM_BUF *b) {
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
  while (off < b->len) {
    ssize_t w = write(fd, b->s + off, b->len - off);
    if (w <= 0 && errno != EINTR) {
      break;
    }
    off += w > 0 ? (size_t)w : 0;
  }
  int ok = off == b->len;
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
                                 const CTUI_WM_MAIL_BOX *b) {
  char path[4200];
  if (box_path(dir, mailbox, path, sizeof path) != 0) {
    return -1;
  }
  CTUI_WM_BUF t = {0};
  ctui_wm_mail_hcache_box_format(mailbox, b, &t);
  int rc = t.s ? write_file(dir, path, &t) : -1;
  free(t.s);
  return rc;
}

int ctui_wm_mail_hcache_folders_save(const char *dir,
                                     const CTUI_WM_MAIL_FOLDER *f, int n) {
  char path[4200];
  if (snprintf(path, sizeof path, "%s/folders", dir) >= (int)sizeof path) {
    return -1;
  }
  CTUI_WM_BUF t = {0};
  ctui_wm_mail_hcache_folders_format(f, n, &t);
  int rc = t.s ? write_file(dir, path, &t) : -1;
  free(t.s);
  return rc;
}

/* --- reading --- */

/* the next line of [*p, end) (without its '\n') in *s, *len: 0, or -1 at
 * the end */
static int next_line(const char **p, const char *end, const char **s,
                     size_t *len) {
  if (*p >= end) {
    return -1;
  }
  const char *nl = memchr(*p, '\n', (size_t)(end - *p));
  *s = *p;
  *len = nl ? (size_t)(nl - *p) : (size_t)(end - *p);
  *p = nl ? nl + 1 : end;
  return 0;
}

/* s (n bytes) into out (cap), cut at a character's start */
static void copy_cut(char *out, size_t cap, const char *s, size_t n) {
  if (n >= cap) {
    n = cap - 1;
    while (n > 0 && ((unsigned char)s[n] & 0xC0) == 0x80) {
      n--;
    }
  }
  memcpy(out, s, n);
  out[n] = '\0';
  for (size_t i = 0; i < n; i++) {
    if (out[i] == '\0') {
      out[i] = ' ';
    }
  }
}

/* "key " at the line's start: its value's start, else NULL */
static const char *keyed(const char *s, size_t len, const char *key,
                         size_t *vlen) {
  size_t k = strlen(key);
  if (len <= k || memcmp(s, key, k) != 0 || s[k] != ' ') {
    return NULL;
  }
  *vlen = len - k - 1;
  return s + k + 1;
}

/* a whole number in s (n bytes): 0, or -1 */
static int number(const char *s, size_t n, long long *v) {
  char t[32];
  if (n == 0 || n >= sizeof t) {
    return -1;
  }
  memcpy(t, s, n);
  t[n] = '\0';
  char *e;
  errno = 0;
  *v = strtoll(t, &e, 10);
  return *e || errno ? -1 : 0;
}

/* "m UID FLAGS DATE SIZE\tfrom\tto\tsubject" into m: 0, or -1 */
static int sum_line(const char *s, size_t len, CTUI_WM_MAIL_SUMMARY *m) {
  const char *t1 = memchr(s, '\t', len);
  if (!t1 || len < 2 || s[0] != 'm' || s[1] != ' ') {
    return -1;
  }
  char head[128];
  size_t hl = (size_t)(t1 - s);
  if (hl >= sizeof head) {
    return -1;
  }
  memcpy(head, s, hl);
  head[hl] = '\0';
  unsigned long long uid, flags;
  long long date, size;
  char extra;
  if (sscanf(head, "m %llu %llu %lld %lld %c", &uid, &flags, &date, &size,
             &extra) != 4 ||
      uid == 0 || uid > 0xFFFFFFFFull || flags > 0xFFFFu) {
    return -1;
  }
  const char *end = s + len, *f = t1 + 1;
  const char *t2 = memchr(f, '\t', (size_t)(end - f));
  const char *t3 = t2 ? memchr(t2 + 1, '\t', (size_t)(end - t2 - 1)) : NULL;
  if (!t3) {
    return -1;
  }
  memset(m, 0, sizeof *m);
  m->uid = (unsigned)uid;
  m->flags = (unsigned)flags;
  m->date = date < -1 ? -1 : date;
  m->size = size < -1 ? -1 : size;
  copy_cut(m->from, sizeof m->from, f, (size_t)(t2 - f));
  copy_cut(m->to, sizeof m->to, t2 + 1, (size_t)(t3 - t2 - 1));
  copy_cut(m->subject, sizeof m->subject, t3 + 1, (size_t)(end - t3 - 1));
  return 0;
}

static int cmp_sum(const void *a, const void *b) {
  unsigned x = ((const CTUI_WM_MAIL_SUMMARY *)a)->uid,
           y = ((const CTUI_WM_MAIL_SUMMARY *)b)->uid;
  return x < y ? -1 : x > y;
}

int ctui_wm_mail_hcache_box_parse(const char *text, size_t n,
                                  const char *mailbox, CTUI_WM_MAIL_BOX *b) {
  *b = (CTUI_WM_MAIL_BOX){-1, -1, -1, NULL, 0, NULL, 0};
  const char *p = text, *end = text + n, *s;
  size_t len, vl;
  const char *v;
  size_t ml = strlen(BOX_MAGIC);
  if (n < ml || memcmp(text, BOX_MAGIC, ml) != 0) {
    return -1;
  }
  p += ml;
  /* the name as written (cleaned) must be mailbox's */
  CTUI_WM_BUF want = {0};
  add_clean(&want, mailbox);
  int same = next_line(&p, end, &s, &len) == 0 &&
             (v = keyed(s, len, "mailbox", &vl)) != NULL && vl == want.len &&
             (!vl || !memcmp(v, want.s, vl));
  free(want.s);
  if (!same) {
    return -1;
  }
  int cap = 0;
  while (next_line(&p, end, &s, &len) == 0) {
    long long x;
    if ((v = keyed(s, len, "validity", &vl)) && number(v, vl, &x) == 0) {
      b->validity = x < -1 ? -1 : x;
    } else if ((v = keyed(s, len, "modseq", &vl)) && number(v, vl, &x) == 0) {
      b->modseq = x < -1 ? -1 : x;
    } else if ((v = keyed(s, len, "uidnext", &vl)) && number(v, vl, &x) == 0) {
      b->uidnext = x < -1 ? -1 : x;
    } else if ((v = keyed(s, len, "uids", &vl)) && !b->uids) {
      char *set = malloc(vl + 1);
      if (!set) {
        break;
      }
      memcpy(set, v, vl);
      set[vl] = '\0';
      if (ctui_wm_imap_set_parse(set, MAX_UIDS, &b->uids, &b->n) != 0) {
        b->uids = NULL;
        b->n = 0;
      }
      free(set);
    } else if (len && s[0] == 'm') {
      CTUI_WM_MAIL_SUMMARY m;
      if (sum_line(s, len, &m) != 0 || b->nsums >= MAX_UIDS) {
        continue;
      }
      if (b->nsums == cap) {
        int nc = cap ? cap * 2 : 64;
        CTUI_WM_MAIL_SUMMARY *g = realloc(b->sums, (size_t)nc * sizeof *g);
        if (!g) {
          break;
        }
        b->sums = g;
        cap = nc;
      }
      b->sums[b->nsums++] = m;
    }
  }
  if (b->nsums > 1) {
    qsort(b->sums, (size_t)b->nsums, sizeof *b->sums, cmp_sum);
    int k = 1;
    for (int i = 1; i < b->nsums; i++) {
      if (b->sums[i].uid != b->sums[k - 1].uid) {
        b->sums[k++] = b->sums[i];
      }
    }
    b->nsums = k;
  }
  return 0;
}

int ctui_wm_mail_hcache_folders_parse(const char *text, size_t n,
                                      CTUI_WM_MAIL_FOLDER **f, int *nf) {
  *f = NULL;
  *nf = 0;
  size_t ml = strlen(FOLDERS_MAGIC);
  if (n < ml || memcmp(text, FOLDERS_MAGIC, ml) != 0) {
    return -1;
  }
  const char *p = text + ml, *end = text + n, *s;
  size_t len;
  int cap = 0;
  while (next_line(&p, end, &s, &len) == 0) {
    const char *t1 = memchr(s, '\t', len);
    const char *t2 =
        t1 ? memchr(t1 + 1, '\t', (size_t)(s + len - t1 - 1)) : NULL;
    char head[160];
    if (!t2 || (size_t)(t1 - s) >= sizeof head || t2 == t1 + 1 ||
        (size_t)(t2 - t1 - 1) >= sizeof(*f)->name || *nf >= 100000) {
      continue;
    }
    memcpy(head, s, (size_t)(t1 - s));
    head[t1 - s] = '\0';
    int delim, depth, special, noselect;
    long long messages, unseen;
    char extra;
    if (sscanf(head, "f %d %d %d %d %lld %lld %c", &delim, &depth, &special,
               &noselect, &messages, &unseen, &extra) != 6 ||
        delim < 0 || delim > 127 || depth < 0 || depth > 64 || special < 0 ||
        special > CTUI_WM_MAIL_F_OTHER) {
      continue;
    }
    if (*nf == cap) {
      int nc = cap ? cap * 2 : 16;
      CTUI_WM_MAIL_FOLDER *g = realloc(*f, (size_t)nc * sizeof *g);
      if (!g) {
        break;
      }
      *f = g;
      cap = nc;
    }
    CTUI_WM_MAIL_FOLDER *o = &(*f)[(*nf)++];
    memset(o, 0, sizeof *o);
    copy_cut(o->name, sizeof o->name, t1 + 1, (size_t)(t2 - t1 - 1));
    copy_cut(o->label, sizeof o->label, t2 + 1, (size_t)(s + len - t2 - 1));
    o->delim = (char)delim;
    o->depth = depth;
    o->special = special;
    o->noselect = noselect != 0;
    o->messages = messages < -1 ? -1 : messages;
    o->unseen = unseen < -1 ? -1 : unseen;
  }
  return 0;
}

/* path's whole content (NUL-terminated) into *out: its length, or -1 */
static long long read_file(const char *path, char **out) {
  *out = NULL;
  FILE *fp = fopen(path, "rb");
  if (!fp) {
    return -1;
  }
  CTUI_WM_BUF b = {0};
  char chunk[65536];
  for (;;) {
    size_t got = fread(chunk, 1, sizeof chunk, fp);
    ctui_wm_buf_add(&b, chunk, got);
    if (got < sizeof chunk || (long long)b.len >= MAX_FILE) {
      break;
    }
  }
  fclose(fp);
  if (!b.s) {
    return -1;
  }
  *out = b.s;
  return (long long)b.len;
}

int ctui_wm_mail_hcache_box_load(const char *dir, const char *mailbox,
                                 CTUI_WM_MAIL_BOX *b) {
  *b = (CTUI_WM_MAIL_BOX){-1, -1, -1, NULL, 0, NULL, 0};
  char path[4200];
  char *text;
  long long n;
  if (box_path(dir, mailbox, path, sizeof path) != 0 ||
      (n = read_file(path, &text)) < 0) {
    return 0;
  }
  int rc = ctui_wm_mail_hcache_box_parse(text, (size_t)n, mailbox, b);
  free(text);
  return rc == 0;
}

int ctui_wm_mail_hcache_folders_load(const char *dir, CTUI_WM_MAIL_FOLDER **f,
                                     int *nf) {
  *f = NULL;
  *nf = 0;
  char path[4200];
  char *text;
  long long n;
  if (snprintf(path, sizeof path, "%s/folders", dir) >= (int)sizeof path ||
      (n = read_file(path, &text)) < 0) {
    return 0;
  }
  int rc = ctui_wm_mail_hcache_folders_parse(text, (size_t)n, f, nf);
  free(text);
  return rc == 0;
}

int ctui_wm_mail_hcache_prune(const char *dir, const CTUI_WM_MAIL_FOLDER *f,
                              int n) {
  DIR *d = opendir(dir);
  if (!d) {
    return 0;
  }
  int gone = 0;
  struct dirent *e;
  while ((e = readdir(d))) {
    unsigned long long h;
    char extra;
    if (strncmp(e->d_name, "box-", 4) != 0 ||
        sscanf(e->d_name + 4, "%16llx%c", &h, &extra) != 1) {
      continue; /* not a mailbox's (a temporary one included) */
    }
    int keep = 0;
    for (int i = 0; i < n && !keep; i++) {
      keep = hash(f[i].name) == h;
    }
    char path[4200];
    if (!keep &&
        snprintf(path, sizeof path, "%s/%s", dir, e->d_name) <
            (int)sizeof path &&
        unlink(path) == 0) {
      gone++;
    }
  }
  closedir(d);
  return gone;
}
