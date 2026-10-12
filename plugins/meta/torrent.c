/* BitTorrent metainfo (meta.h): its info dictionary's name, what it
 * downloads (a file's length, or its files' added up) and how many files,
 * and the tracker's host. Bencode read in place: nothing is copied but the
 * strings kept. */
#include "meta.h"

#include <stdlib.h>
#include <string.h>

#define TORRENT_MAX (8 << 20) /* piece hashes make big ones */

typedef struct {
  const unsigned char *p, *e;
  int depth;
} BEN;

/* past the value at b->p: 0, or -1 if it's broken */
static int skip(BEN *b);

static int str(BEN *b, const unsigned char **s, size_t *n) {
  unsigned long long len = 0;
  const unsigned char *p = b->p;
  while (p < b->e && *p >= '0' && *p <= '9' && len < (1ULL << 40)) {
    len = len * 10 + (unsigned)(*p++ - '0');
  }
  if (p == b->p || p >= b->e || *p != ':' ||
      len > (unsigned long long)(b->e - p - 1)) {
    return -1;
  }
  *s = p + 1;
  *n = (size_t)len;
  b->p = p + 1 + len;
  return 0;
}

static int integer(BEN *b, long long *v) {
  if (b->p >= b->e || *b->p != 'i') {
    return -1;
  }
  const unsigned char *p = b->p + 1;
  int neg = p < b->e && *p == '-';
  p += neg;
  long long x = 0;
  while (p < b->e && *p >= '0' && *p <= '9') {
    x = x < (1LL << 58) ? x * 10 + (*p - '0') : x;
    p++;
  }
  if (p >= b->e || *p != 'e') {
    return -1;
  }
  b->p = p + 1;
  *v = neg ? -x : x;
  return 0;
}

static int skip(BEN *b) {
  if (b->p >= b->e || b->depth > 64) {
    return -1;
  }
  const unsigned char *s;
  size_t n;
  long long v;
  switch (*b->p) {
  case 'i':
    return integer(b, &v);
  case 'l':
  case 'd':
    b->p++;
    b->depth++;
    while (b->p < b->e && *b->p != 'e') {
      if (skip(b) != 0) {
        return -1;
      }
    }
    b->depth--;
    if (b->p >= b->e) {
      return -1;
    }
    b->p++;
    return 0;
  default:
    return str(b, &s, &n);
  }
}

/* in the dictionary at b->p, key's value: b->p at it, 0; or -1 */
static int dict_find(BEN b, const char *key, BEN *out) {
  if (b.p >= b.e || *b.p != 'd') {
    return -1;
  }
  b.p++;
  size_t kl = strlen(key);
  while (b.p < b.e && *b.p != 'e') {
    const unsigned char *k;
    size_t n;
    if (str(&b, &k, &n) != 0) {
      return -1;
    }
    if (n == kl && !memcmp(k, key, kl)) {
      *out = b;
      return 0;
    }
    if (skip(&b) != 0) {
      return -1;
    }
  }
  return -1;
}

int ctui_wm_meta_torrent(META_REC *r, const META_SRC *s) {
  if (s->size < 2 || s->size > TORRENT_MAX) {
    return -1;
  }
  unsigned char *buf = ctui_wm_meta_src_dup(s, 0, (size_t)s->size);
  if (!buf || buf[0] != 'd') {
    free(buf);
    return -1;
  }
  BEN top = {buf, buf + s->size, 0}, info, v;
  if (dict_find(top, "info", &info) != 0 || info.p >= info.e ||
      *info.p != 'd') {
    free(buf);
    return -1;
  }
  const unsigned char *t;
  size_t n;
  if ((dict_find(info, "name.utf-8", &v) == 0 ||
       dict_find(info, "name", &v) == 0) &&
      str(&v, &t, &n) == 0) {
    ctui_wm_meta_text(r, META_TITLE, t, n);
  }
  long long len, total = 0, files = 0;
  BEN list;
  if (dict_find(info, "length", &v) == 0 && integer(&v, &len) == 0) {
    total = len > 0 ? len : 0;
    files = 1;
  } else if (dict_find(info, "files", &list) == 0 && list.p < list.e &&
             *list.p == 'l') {
    list.p++;
    while (list.p < list.e && *list.p != 'e' && files < 1 << 24) {
      if (dict_find(list, "length", &v) == 0 && integer(&v, &len) == 0 &&
          len > 0) {
        total += len < (1LL << 50) ? len : 0;
      }
      files++;
      if (skip(&list) != 0) {
        break;
      }
    }
  } else if (dict_find(info, "file tree", &v) == 0) {
    files = -1; /* v2-only: its tree not walked */
  }
  if (files > 0) {
    ctui_wm_meta_num(r, META_FILES, files);
    ctui_wm_meta_num(r, META_TOTAL, total);
  }
  /* the tracker: announce's host ("udp://tracker.x.org:1337/announce") */
  if (dict_find(top, "announce", &v) == 0 && str(&v, &t, &n) == 0) {
    const unsigned char *h = memchr(t, ':', n), *e = t + n;
    h = h && h + 2 < e && h[1] == '/' && h[2] == '/' ? h + 3 : t;
    const unsigned char *c = h;
    while (c < e && *c != ':' && *c != '/') {
      c++;
    }
    ctui_wm_meta_text(r, META_TRACKER, h, (size_t)(c - h));
  }
  free(buf);
  return 0;
}
