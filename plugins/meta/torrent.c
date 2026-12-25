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
static int skip(BEN *node);

static int str(BEN *node, const unsigned char **str_out, size_t *size) {
  unsigned long long len = 0;
  const unsigned char *bytes = node->p;

  while (bytes < node->e && *bytes >= '0' && *bytes <= '9' &&
         len < (1ULL << 40)) {
    len = len * 10 + (unsigned)(*bytes++ - '0');
  }

  if (bytes == node->p || bytes >= node->e || *bytes != ':' ||
      len > (unsigned long long)(node->e - bytes - 1)) {
    return -1;
  }

  *str_out = bytes + 1;
  *size = (size_t)len;
  node->p = bytes + 1 + len;

  return 0;
}

static int integer(BEN *node, long long *values) {
  if (node->p >= node->e || *node->p != 'i') {
    return -1;
  }

  const unsigned char *bytes = node->p + 1;
  int neg = bytes < node->e && *bytes == '-';
  bytes += neg;
  long long x = 0;

  while (bytes < node->e && *bytes >= '0' && *bytes <= '9') {
    x = x < (1LL << 58) ? x * 10 + (*bytes - '0') : x;
    bytes++;
  }

  if (bytes >= node->e || *bytes != 'e') {
    return -1;
  }

  node->p = bytes + 1;
  *values = neg ? -x : x;
  return 0;
}

static int skip(BEN *node) {
  if (node->p >= node->e || node->depth > 64) {
    return -1;
  }

  const unsigned char *bytes;
  size_t len;
  long long value;

  switch (*node->p) {
  case 'i':
    return integer(node, &value);
  case 'l':
  case 'd':
    node->p++;
    node->depth++;

    while (node->p < node->e && *node->p != 'e') {
      if (skip(node) != 0) {
        return -1;
      }
    }

    node->depth--;
    if (node->p >= node->e) {
      return -1;
    }

    node->p++;
    return 0;
  default:
    return str(node, &bytes, &len);
  }
}

/* in the dictionary at b->p, key's value: b->p at it, 0; or -1 */
static int dict_find(BEN node, const char *key, BEN *out) {
  if (node.p >= node.e || *node.p != 'd') {
    return -1;
  }

  node.p++;
  size_t len = strlen(key);

  while (node.p < node.e && *node.p != 'e') {
    const unsigned char *key_at;
    size_t size;

    if (str(&node, &key_at, &size) != 0) {
      return -1;
    }

    if (size == len && !memcmp(key_at, key, len)) {
      *out = node;
      return 0;
    }

    if (skip(&node) != 0) {
      return -1;
    }
  }

  return -1;
}

int ctui_wm_meta_torrent(META_REC *record, const META_SRC *source) {
  if (source->size < 2 || source->size > TORRENT_MAX) {
    return -1;
  }

  unsigned char *buf = ctui_wm_meta_src_dup(source, 0, (size_t)source->size);
  if (!buf || buf[0] != 'd') {
    free(buf);
    return -1;
  }

  BEN top = {buf, buf + source->size, 0};
  BEN info;
  BEN node;

  if (dict_find(top, "info", &info) != 0 || info.p >= info.e ||
      *info.p != 'd') {
    free(buf);
    return -1;
  }

  const unsigned char *trie_at;
  size_t str_len;

  if ((dict_find(info, "name.utf-8", &node) == 0 ||
       dict_find(info, "name", &node) == 0) &&
      str(&node, &trie_at, &str_len) == 0) {
    ctui_wm_meta_text(record, META_TITLE, trie_at, str_len);
  }

  long long len;
  long long total = 0;
  long long files = 0;
  BEN list;

  if (dict_find(info, "length", &node) == 0 && integer(&node, &len) == 0) {
    total = len > 0 ? len : 0;
    files = 1;
  }

  else if (dict_find(info, "files", &list) == 0 && list.p < list.e &&
           *list.p == 'l') {
    list.p++;
    while (list.p < list.e && *list.p != 'e' && files < 1 << 24) {
      if (dict_find(list, "length", &node) == 0 && integer(&node, &len) == 0 &&
          len > 0) {
        total += len < (1LL << 50) ? len : 0;
      }

      files++;
      if (skip(&list) != 0) {
        break;
      }
    }
  }

  else if (dict_find(info, "file tree", &node) == 0) {
    files = -1; /* v2-only: its tree not walked */
  }

  if (files > 0) {
    ctui_wm_meta_num(record, META_FILES, files);
    ctui_wm_meta_num(record, META_TOTAL, total);
  }

  /* the tracker: announce's host ("udp://tracker.x.org:1337/announce") */
  if (dict_find(top, "announce", &node) == 0 &&
      str(&node, &trie_at, &str_len) == 0) {
    const unsigned char *h = memchr(trie_at, ':', str_len);
    const unsigned char *stop = trie_at + str_len;
    h = h && h + 2 < stop && h[1] == '/' && h[2] == '/' ? h + 3 : trie_at;
    const unsigned char *bytes = h;

    while (bytes < stop && *bytes != ':' && *bytes != '/') {
      bytes++;
    }

    ctui_wm_meta_text(record, META_TRACKER, h, (size_t)(bytes - h));
  }

  free(buf);
  return 0;
}
