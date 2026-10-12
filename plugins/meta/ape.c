/* APEv2 / APEv1 tags (Monkey's Audio, WavPack, Musepack, some MP3s) and
 * Monkey's Audio's own header (meta.h). The header's layout before and
 * after version 3.98 as ctui-mus's plugins/ape/apefile.c reads it. */
#include "meta.h"

#include <stdlib.h>
#include <string.h>
#include <strings.h>

/* one item: a text by its key, a cover from "Cover Art (Front)" (else
 * another): a file name, a NUL, the picture */
static void item(META_REC *r, const char *key, const unsigned char *v,
                 size_t len, uint32_t flags) {
  int text = ((flags >> 1) & 3) == 0;
  if (!text && !strncasecmp(key, "Cover Art (", 11)) {
    if (!(r->flags & CTUI_WM_META_COVER)) {
      ctui_wm_meta_num(r, META_COVER, 1);
      return;
    }
    const unsigned char *nul = memchr(v, 0, len);
    if (!nul || (size_t)(nul - v) + 1 >= len) {
      return;
    }
    size_t at = (size_t)(nul - v) + 1;
    unsigned char *b = malloc(len - at);
    if (b) {
      memcpy(b, v + at, len - at);
      ctui_wm_meta_picture(r, strcasecmp(key, "Cover Art (Front)") ? 1 : 2, b,
                           len - at, NULL);
    }
    return;
  }
  if (text) {
    ctui_wm_meta_tag(r, key, strlen(key), v, len);
  }
}

int ctui_wm_meta_apetag(META_REC *r, const META_SRC *s, long long end) {
  unsigned char f[32];
  if (end < 32 || ctui_wm_meta_src_read(s, end - 32, f, 32) != 32 ||
      memcmp(f, "APETAGEX", 8)) {
    return -1;
  }
  uint32_t size = meta_le32(f + 12), count = meta_le32(f + 16);
  if (size < 32 || size > end) {
    return -1;
  }
  size_t n = size - 32;
  size_t cap = r->flags & CTUI_WM_META_COVER ? META_COVER_MAX : META_BLOCK_MAX;
  if (n > cap) {
    n = cap;
  }
  unsigned char *b = ctui_wm_meta_src_dup(s, end - size, n);
  if (!b) {
    return n ? -1 : 0;
  }
  size_t p = 0;
  for (uint32_t i = 0; i < count && p + 9 <= n; i++) {
    uint32_t vl = meta_le32(b + p), fl = meta_le32(b + p + 4);
    size_t k = p + 8, ke = k;
    while (ke < n && b[ke]) {
      ke++;
    }
    if (ke >= n || ke - k > 255 || vl > n - ke - 1) {
      break;
    }
    item(r, (const char *)b + k, b + ke + 1, vl, fl);
    p = ke + 1 + vl;
  }
  free(b);
  return 0;
}

int ctui_wm_meta_ape(META_REC *r, const META_SRC *s) {
  long long at = 0;
  ctui_wm_meta_id3v2(r, s, 0, s->size, &at);
  unsigned char h[80];
  if (ctui_wm_meta_src_read(s, at, h, 6) != 6 ||
      (memcmp(h, "MAC ", 4) && memcmp(h, "MACF", 4))) {
    return -1;
  }
  int version = (int)meta_le16(h + 4), bits, ch, rate;
  uint32_t frames, final, per;
  if (version >= 3980) {
    /* a descriptor (its size in it), then the header */
    if (ctui_wm_meta_src_read(s, at, h, 52) != 52) {
      return -1;
    }
    uint32_t desc = meta_le32(h + 8);
    if (desc < 52 || desc > 4096 ||
        ctui_wm_meta_src_read(s, at + desc, h, 24) != 24) {
      return -1;
    }
    per = meta_le32(h + 4);
    final = meta_le32(h + 8);
    frames = meta_le32(h + 12);
    bits = (int)meta_le16(h + 16);
    ch = (int)meta_le16(h + 18);
    rate = (int)meta_le32(h + 20);
  } else {
    if (ctui_wm_meta_src_read(s, at, h, 32) != 32) {
      return -1;
    }
    int level = (int)meta_le16(h + 6), flags = (int)meta_le16(h + 8);
    ch = (int)meta_le16(h + 10);
    rate = (int)meta_le32(h + 12);
    frames = meta_le32(h + 24);
    final = meta_le32(h + 28);
    bits = (flags & 1) ? 8 : (flags & 8) ? 24 : 16;
    per = version >= 3950                                         ? 73728 * 4
          : version >= 3900 || (version >= 3800 && level == 4000) ? 73728
                                                                  : 9216;
  }
  double samples = frames ? (double)(frames - 1) * per + final : 0;
  ctui_wm_meta_audio(r, "APE", rate, ch, bits, rate > 0 ? samples / rate : 0);
  ctui_wm_meta_tail_tags(r, s, NULL);
  return 0;
}

int ctui_wm_meta_tail_tags(META_REC *r, const META_SRC *s, long long *end) {
  long long e = s->size;
  unsigned char t[3];
  if (e >= 128 && ctui_wm_meta_src_read(s, e - 128, t, 3) == 3 &&
      !memcmp(t, "TAG", 3)) {
    e -= 128;
  }
  int got = ctui_wm_meta_apetag(r, s, e) == 0;
  got |= ctui_wm_meta_id3v1(r, s, s->size) == 0;
  if (end) {
    *end = e;
  }
  return got ? 0 : -1;
}

/* WavPack: the first block with samples (a file may start with one
 * holding only the original RIFF header): its header's total samples
 * (the file's first block has them) and flags (the depth, mono, float, a
 * rate index), its sub-blocks for more than two channels or a rate the
 * index has none for; then APEv2 at the end */
int ctui_wm_meta_wavpack(META_REC *r, const META_SRC *s) {
  static const int RATES[15] = {6000,  8000,  9600,  11025, 12000,
                                16000, 22050, 24000, 32000, 44100,
                                48000, 64000, 88200, 96000, 192000};
  unsigned char h[32];
  long long at = ctui_wm_meta_id3_skip(s);
  if (ctui_wm_meta_src_read(s, at, h, 32) != 32 || memcmp(h, "wvpk", 4)) {
    return -1;
  }
  uint32_t total = meta_le32(h + 12);
  for (int i = 0; i < 64 && meta_le32(h + 20) == 0; i++) {
    at += 8 + (long long)meta_le32(h + 4);
    if (ctui_wm_meta_src_read(s, at, h, 32) != 32 || memcmp(h, "wvpk", 4)) {
      return -1;
    }
  }
  uint32_t fl = meta_le32(h + 24);
  int ri = (int)((fl >> 23) & 15);
  int rate = ri < 15 ? RATES[ri] : 0;
  int bits = (fl & 0x80) ? 32 : (int)((fl & 3) + 1) * 8;
  int ch = (fl & 4) ? 1 : 2;
  /* the sub-blocks: an id (0x80: a 3-byte size), its size in words */
  long long p = at + 32, end = at + 8 + (long long)meta_le32(h + 4);
  unsigned char b[8];
  for (int i = 0; i < 64 && p + 2 <= end; i++) {
    if (ctui_wm_meta_src_read(s, p, b, 8) < 2) {
      break;
    }
    int id = b[0] & 0x3F, large = b[0] & 0x80;
    long long n = 2LL * (large ? b[1] | b[2] << 8 | b[3] << 16 : b[1]);
    const unsigned char *d = b + (large ? 4 : 2);
    if (id == 0x0D && n >= 1) { /* ID_CHANNEL_INFO: the count first */
      ch = d[0];
    } else if (id == 0x27 && n >= 3 && ri == 15) { /* ID_SAMPLE_RATE */
      rate = d[0] | d[1] << 8 | d[2] << 16;
    }
    p += (large ? 4 : 2) + n;
  }
  ctui_wm_meta_audio(r, "WavPack", rate, ch, bits,
                     rate > 0 && total != 0xFFFFFFFF ? (double)total / rate
                                                     : 0);
  ctui_wm_meta_tail_tags(r, s, NULL);
  return 0;
}
