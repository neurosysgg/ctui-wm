/* a FLAC file's tags written as it is downloaded (flac.h) */
/* strncasecmp() */
#define _DEFAULT_SOURCE

#include "flac.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#define STREAMINFO 0
#define PADDING 1
#define COMMENT 4
#define PAD_BYTES 4096
#define BLOCK_MAX 0xffffffu

static uint32_t le32(const unsigned char *p) {
  return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 |
         (uint32_t)p[3] << 24;
}

static void put_le32(CTUI_BUF *b, uint32_t v) {
  char c[4] = {(char)(v & 255), (char)(v >> 8 & 255), (char)(v >> 16 & 255),
               (char)(v >> 24)};
  ctui_buf_add(b, c, 4);
}

static void put_head(CTUI_BUF *b, int last, int type, size_t len) {
  char c[4] = {(char)((last ? 0x80 : 0) | type), (char)(len >> 16 & 255),
               (char)(len >> 8 & 255), (char)(len & 255)};
  ctui_buf_add(b, c, 4);
}

/* the field name's length in "FIELD=value" (no '=': all of it) */
static size_t field_len(const char *s, size_t n) {
  const char *eq = memchr(s, '=', n);
  return eq ? (size_t)(eq - s) : n;
}

/* whether tags set the field of comment c (n bytes) */
static int replaced(const char *const *tags, const char *c, size_t n) {
  size_t fl = field_len(c, n);
  for (int i = 0; tags && tags[i]; i++) {
    size_t tl = field_len(tags[i], strlen(tags[i]));
    if (tl == fl && !strncasecmp(tags[i], c, fl)) {
      return 1;
    }
  }
  return 0;
}

/* the new comment block's body: the old one's vendor and the comments
 * tags don't replace (old: NULL or a block's body), then tags */
static void comment(CTUI_BUF *b, const unsigned char *old, size_t n,
                    const char *const *tags) {
  static const char own[] = "ctui-qobuz";
  const unsigned char *vendor = (const unsigned char *)own;
  size_t vlen = sizeof own - 1, at = 0;
  uint32_t count = 0;
  int ok = 0;
  if (old && n >= 8) {
    uint32_t vl = le32(old);
    if (vl <= n - 8) {
      at = 4 + vl;
      count = le32(old + at);
      at += 4;
      ok = 1;
      vendor = old + 4;
      vlen = vl;
    }
  }
  /* the old comments that stay: checked whole first, a broken list
   * keeps none of them */
  size_t start = at;
  uint32_t kept = 0;
  for (uint32_t i = 0; ok && i < count; i++) {
    if (n - at < 4 || le32(old + at) > n - at - 4) {
      ok = 0;
      break;
    }
    uint32_t cl = le32(old + at);
    if (!replaced(tags, (const char *)old + at + 4, cl)) {
      kept++;
    }
    at += 4 + cl;
  }
  uint32_t added = 0;
  for (int i = 0; tags && tags[i]; i++) {
    const char *eq = strchr(tags[i], '=');
    added += eq && eq[1];
  }
  put_le32(b, (uint32_t)vlen);
  ctui_buf_add(b, (const char *)vendor, vlen);
  put_le32(b, (ok ? kept : 0) + added);
  at = start;
  for (uint32_t i = 0; ok && i < count; i++) {
    uint32_t cl = le32(old + at);
    if (!replaced(tags, (const char *)old + at + 4, cl)) {
      put_le32(b, cl);
      ctui_buf_add(b, (const char *)old + at + 4, cl);
    }
    at += 4 + cl;
  }
  for (int i = 0; tags && tags[i]; i++) {
    const char *eq = strchr(tags[i], '=');
    if (eq && eq[1]) {
      size_t l = strlen(tags[i]);
      put_le32(b, (uint32_t)l);
      ctui_buf_add(b, tags[i], l);
    }
  }
}

long ctui_wm_qobuz_flac_retag(const unsigned char *buf, size_t n,
                              const char *const *tags, CTUI_BUF *out, char *err,
                              size_t err_cap) {
  if (n < 4) {
    if (memcmp(buf, "fLaC", n)) {
      snprintf(err, err_cap, "not a FLAC file");
      return -1;
    }
    return 0;
  }
  if (memcmp(buf, "fLaC", 4)) {
    snprintf(err, err_cap, "not a FLAC file");
    return -1;
  }
  /* the blocks first: all there, well formed, STREAMINFO first */
  size_t at = 4, old = 0, old_len = 0;
  int last = 0, first = 1, have_old = 0;
  while (!last) {
    if (at > CTUI_WM_QOBUZ_FLAC_HEAD_MAX) {
      snprintf(err, err_cap, "its tags are over 16 MiB");
      return -1;
    }
    if (n - at < 4) {
      return 0;
    }
    last = buf[at] & 0x80;
    int type = buf[at] & 0x7f;
    size_t len =
        (size_t)buf[at + 1] << 16 | (size_t)buf[at + 2] << 8 | buf[at + 3];
    if (type == 127 || (first && (type != STREAMINFO || len != 34)) ||
        (!first && type == STREAMINFO)) {
      snprintf(err, err_cap, "a broken FLAC head");
      return -1;
    }
    if (n - at - 4 < len) {
      if (at + 4 + len > CTUI_WM_QOBUZ_FLAC_HEAD_MAX) {
        snprintf(err, err_cap, "its tags are over 16 MiB");
        return -1;
      }
      return 0;
    }
    if (type == COMMENT && !have_old) {
      have_old = 1;
      old = at + 4;
      old_len = len;
    }
    first = 0;
    at += 4 + len;
  }
  size_t end = at;
  CTUI_BUF c = {0};
  comment(&c, have_old ? buf + old : NULL, old_len, tags);
  if (c.len > BLOCK_MAX) {
    free(c.s);
    snprintf(err, err_cap, "the tags don't fit a block");
    return -1;
  }
  ctui_buf_add(out, "fLaC", 4);
  for (at = 4; at < end;) {
    int type = buf[at] & 0x7f;
    size_t len =
        (size_t)buf[at + 1] << 16 | (size_t)buf[at + 2] << 8 | buf[at + 3];
    if (type != COMMENT && type != PADDING) {
      put_head(out, 0, type, len);
      ctui_buf_add(out, (const char *)buf + at + 4, len);
    }
    if (type == STREAMINFO) {
      put_head(out, 0, COMMENT, c.len);
      ctui_buf_add(out, c.s ? c.s : "", c.len);
    }
    at += 4 + len;
  }
  free(c.s);
  static const char zero[PAD_BYTES];
  put_head(out, 1, PADDING, PAD_BYTES);
  ctui_buf_add(out, zero, PAD_BYTES);
  return (long)end;
}

int ctui_wm_qobuz_flac_feed(CTUI_WM_QOBUZ_FLAC *f, const char *buf, size_t n,
                            char *err, size_t err_cap) {
  if (f->state < 0) {
    snprintf(err, err_cap, "failed before");
    return -1;
  }
  if (f->state == 1) {
    if (f->out(f->ctx, buf, n) != 0) {
      snprintf(err, err_cap, "writing failed");
      f->state = -1;
      return -1;
    }
    return 0;
  }
  ctui_buf_add(&f->head, buf, n);
  if (!f->head.s) {
    if (!n) {
      return 0;
    }
    snprintf(err, err_cap, "out of memory");
    f->state = -1;
    return -1;
  }
  CTUI_BUF out = {0};
  long end = ctui_wm_qobuz_flac_retag((const unsigned char *)f->head.s,
                                      f->head.len, f->tags, &out, err, err_cap);
  if (end < 0 || (end > 0 && !out.s)) {
    free(out.s);
    if (end > 0) {
      snprintf(err, err_cap, "out of memory");
    }
    f->state = -1;
    return -1;
  }
  if (end == 0) {
    return 0;
  }
  int bad = f->out(f->ctx, out.s, out.len) != 0 ||
            ((size_t)end < f->head.len &&
             f->out(f->ctx, f->head.s + end, f->head.len - (size_t)end) != 0);
  free(out.s);
  free(f->head.s);
  memset(&f->head, 0, sizeof f->head);
  if (bad) {
    snprintf(err, err_cap, "writing failed");
    f->state = -1;
    return -1;
  }
  f->state = 1;
  return 0;
}

int ctui_wm_qobuz_flac_end(CTUI_WM_QOBUZ_FLAC *f, char *err, size_t err_cap) {
  if (f->state != 1) {
    snprintf(err, err_cap,
             f->state < 0 ? "failed before" : "it ended inside its head");
    return -1;
  }
  return 0;
}

void ctui_wm_qobuz_flac_free(CTUI_WM_QOBUZ_FLAC *f) {
  free(f->head.s);
  memset(&f->head, 0, sizeof f->head);
}
