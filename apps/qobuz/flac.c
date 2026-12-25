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

static uint32_t le32(const unsigned char *bytes) {
  return (uint32_t)bytes[0] | (uint32_t)bytes[1] << 8 |
         (uint32_t)bytes[2] << 16 | (uint32_t)bytes[3] << 24;
}

static void put_le32(CTUI_BUF *buf, uint32_t value) {
  char cur[4] = {(char)(value & 255), (char)(value >> 8 & 255),
                 (char)(value >> 16 & 255), (char)(value >> 24)};
  ctui_buf_add(buf, cur, 4);
}

static void put_head(CTUI_BUF *buf, int last, int type, size_t len) {
  char cur[4] = {(char)((last ? 0x80 : 0) | type), (char)(len >> 16 & 255),
                 (char)(len >> 8 & 255), (char)(len & 255)};
  ctui_buf_add(buf, cur, 4);
}

/* the field name's length in "FIELD=value" (no '=': all of it) */
static size_t field_len(const char *text, size_t len) {
  const char *equals = memchr(text, '=', len);
  return equals ? (size_t)(equals - text) : len;
}

/* whether tags set the field of comment `cur` (`len` bytes) */
static int replaced(const char *const *tags, const char *cur, size_t len) {
  size_t text_len = field_len(cur, len);
  for (int i = 0; tags && tags[i]; i++) {
    size_t piece_len = field_len(tags[i], strlen(tags[i]));
    if (piece_len == text_len && !strncasecmp(tags[i], cur, text_len)) {
      return 1;
    }
  }

  return 0;
}

/* the new comment block's body: the old one's vendor and the comments
 * tags don't replace (old: NULL or a block's body), then tags */
static void comment(CTUI_BUF *buf, const unsigned char *old, size_t len,
                    const char *const *tags) {
  static const char own[] = "ctui-qobuz";
  const unsigned char *vendor = (const unsigned char *)own;
  size_t vlen = sizeof own - 1;
  size_t at = 0;
  uint32_t count = 0;
  int ok = 0;

  if (old && len >= 8) {
    uint32_t vendor_len = le32(old);
    if (vendor_len <= len - 8) {
      at = 4 + vendor_len;
      count = le32(old + at);
      at += 4;
      ok = 1;
      vendor = old + 4;
      vlen = vendor_len;
    }
  }

  /* the old comments that stay: checked whole first, a broken list
   * keeps none of them */
  size_t start = at;
  uint32_t kept = 0;

  for (uint32_t i = 0; ok && i < count; i++) {
    if (len - at < 4 || le32(old + at) > len - at - 4) {
      ok = 0;
      break;
    }

    uint32_t chunk_len = le32(old + at);
    if (!replaced(tags, (const char *)old + at + 4, chunk_len)) {
      kept++;
    }

    at += 4 + chunk_len;
  }

  uint32_t added = 0;
  for (int i = 0; tags && tags[i]; i++) {
    const char *equals = strchr(tags[i], '=');
    added += equals && equals[1];
  }

  put_le32(buf, (uint32_t)vlen);
  ctui_buf_add(buf, (const char *)vendor, vlen);
  put_le32(buf, (ok ? kept : 0) + added);
  at = start;

  for (uint32_t i = 0; ok && i < count; i++) {
    uint32_t chunk_len = le32(old + at);
    if (!replaced(tags, (const char *)old + at + 4, chunk_len)) {
      put_le32(buf, chunk_len);
      ctui_buf_add(buf, (const char *)old + at + 4, chunk_len);
    }

    at += 4 + chunk_len;
  }

  for (int i = 0; tags && tags[i]; i++) {
    const char *equals = strchr(tags[i], '=');
    if (equals && equals[1]) {
      size_t text_len = strlen(tags[i]);
      put_le32(buf, (uint32_t)text_len);
      ctui_buf_add(buf, tags[i], text_len);
    }
  }
}

long ctui_wm_qobuz_flac_retag(const unsigned char *buf, size_t text_len,
                              const char *const *tags, CTUI_BUF *out, char *err,
                              size_t err_cap) {
  if (text_len < 4) {
    if (memcmp(buf, "fLaC", text_len)) {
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
  size_t at = 4;
  size_t old = 0;
  size_t old_len = 0;
  int last = 0;
  int first = 1;
  int have_old = 0;

  while (!last) {
    if (at > CTUI_WM_QOBUZ_FLAC_HEAD_MAX) {
      snprintf(err, err_cap, "its tags are over 16 MiB");
      return -1;
    }

    if (text_len - at < 4) {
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

    if (text_len - at - 4 < len) {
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
  CTUI_BUF comment_buf = {0};

  comment(&comment_buf, have_old ? buf + old : NULL, old_len, tags);
  if (comment_buf.len > BLOCK_MAX) {
    free(comment_buf.s);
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
      put_head(out, 0, COMMENT, comment_buf.len);
      ctui_buf_add(out, comment_buf.s ? comment_buf.s : "", comment_buf.len);
    }

    at += 4 + len;
  }

  free(comment_buf.s);
  static const char zero[PAD_BYTES];

  put_head(out, 1, PADDING, PAD_BYTES);
  ctui_buf_add(out, zero, PAD_BYTES);
  return (long)end;
}

int ctui_wm_qobuz_flac_feed(CTUI_WM_QOBUZ_FLAC *flac, const char *buf,
                            size_t text_len, char *err, size_t err_cap) {
  if (flac->state < 0) {
    snprintf(err, err_cap, "failed before");
    return -1;
  }

  if (flac->state == 1) {
    if (flac->out(flac->ctx, buf, text_len) != 0) {
      snprintf(err, err_cap, "writing failed");
      flac->state = -1;
      return -1;
    }

    return 0;
  }

  ctui_buf_add(&flac->head, buf, text_len);
  if (!flac->head.s) {
    if (!text_len) {
      return 0;
    }

    snprintf(err, err_cap, "out of memory");
    flac->state = -1;
    return -1;
  }

  CTUI_BUF out = {0};
  long end =
      ctui_wm_qobuz_flac_retag((const unsigned char *)flac->head.s,
                               flac->head.len, flac->tags, &out, err, err_cap);

  if (end < 0 || (end > 0 && !out.s)) {
    free(out.s);
    if (end > 0) {
      snprintf(err, err_cap, "out of memory");
    }

    flac->state = -1;
    return -1;
  }

  if (end == 0) {
    return 0;
  }

  int bad = flac->out(flac->ctx, out.s, out.len) != 0 ||
            ((size_t)end < flac->head.len &&
             flac->out(flac->ctx, flac->head.s + end,
                       flac->head.len - (size_t)end) != 0);
  free(out.s);
  free(flac->head.s);
  memset(&flac->head, 0, sizeof flac->head);

  if (bad) {
    snprintf(err, err_cap, "writing failed");
    flac->state = -1;
    return -1;
  }

  flac->state = 1;
  return 0;
}

int ctui_wm_qobuz_flac_end(CTUI_WM_QOBUZ_FLAC *flac, char *err,
                           size_t err_cap) {
  if (flac->state != 1) {
    snprintf(err, err_cap,
             flac->state < 0 ? "failed before" : "it ended inside its head");
    return -1;
  }

  return 0;
}

void ctui_wm_qobuz_flac_free(CTUI_WM_QOBUZ_FLAC *flac) {
  free(flac->head.s);
  memset(&flac->head, 0, sizeof flac->head);
}
