/* APEv2 / APEv1 tags (Monkey's Audio, WavPack, Musepack, some MP3s) and
 * Monkey's Audio's own header (meta.h). The header's layout before and
 * after version 3.98 as ctui-mus's plugins/ape/apefile.c reads it. */
#include "meta.h"

#include <stdlib.h>
#include <string.h>
#include <strings.h>

/* one item: a text by its key, a cover from "Cover Art (Front)" (else
 * another): a file name, a NUL, the picture */
static void item(META_REC *record, const char *key, const unsigned char *value,
                 size_t len, uint32_t flags) {
  int text = ((flags >> 1) & 3) == 0;
  if (!text && !strncasecmp(key, "Cover Art (", 11)) {
    if (!(record->flags & CTUI_WM_META_COVER)) {
      ctui_wm_meta_num(record, META_COVER, 1);
      return;
    }

    const unsigned char *nul = memchr(value, 0, len);
    if (!nul || (size_t)(nul - value) + 1 >= len) {
      return;
    }

    size_t at = (size_t)(nul - value) + 1;
    unsigned char *buf = malloc(len - at);

    if (buf) {
      memcpy(buf, value + at, len - at);
      ctui_wm_meta_picture(record, strcasecmp(key, "Cover Art (Front)") ? 1 : 2,
                           buf, len - at, NULL);
    }

    return;
  }

  if (text) {
    ctui_wm_meta_tag(record, key, strlen(key), value, len);
  }
}

int ctui_wm_meta_apetag(META_REC *record, const META_SRC *source,
                        long long end) {
  unsigned char footer[32];
  if (end < 32 || ctui_wm_meta_src_read(source, end - 32, footer, 32) != 32 ||
      memcmp(footer, "APETAGEX", 8)) {
    return -1;
  }

  uint32_t size = meta_le32(footer + 12);
  uint32_t count = meta_le32(footer + 16);

  if (size < 32 || size > end) {
    return -1;
  }

  size_t len = size - 32;
  size_t cap =
      record->flags & CTUI_WM_META_COVER ? META_COVER_MAX : META_BLOCK_MAX;

  if (len > cap) {
    len = cap;
  }

  unsigned char *bytes = ctui_wm_meta_src_dup(source, end - size, len);
  if (!bytes) {
    return len ? -1 : 0;
  }

  size_t pos = 0;
  for (uint32_t i = 0; i < count && pos + 9 <= len; i++) {
    uint32_t value_len = meta_le32(bytes + pos);
    uint32_t flags = meta_le32(bytes + pos + 4);
    size_t key_at = pos + 8;
    size_t key_end = key_at;

    while (key_end < len && bytes[key_end]) {
      key_end++;
    }

    if (key_end >= len || key_end - key_at > 255 ||
        value_len > len - key_end - 1) {
      break;
    }

    item(record, (const char *)bytes + key_at, bytes + key_end + 1, value_len,
         flags);
    pos = key_end + 1 + value_len;
  }

  free(bytes);
  return 0;
}

int ctui_wm_meta_ape(META_REC *record, const META_SRC *source) {
  long long at = 0;
  ctui_wm_meta_id3v2(record, source, 0, source->size, &at);
  unsigned char h[80];

  if (ctui_wm_meta_src_read(source, at, h, 6) != 6 ||
      (memcmp(h, "MAC ", 4) && memcmp(h, "MACF", 4))) {
    return -1;
  }

  int version = (int)meta_le16(h + 4);
  int bits;
  int ch;
  int rate;
  uint32_t frames;
  uint32_t final;
  uint32_t per;

  if (version >= 3980) {
    /* a descriptor (its size in it), then the header */
    if (ctui_wm_meta_src_read(source, at, h, 52) != 52) {
      return -1;
    }

    uint32_t desc = meta_le32(h + 8);
    if (desc < 52 || desc > 4096 ||
        ctui_wm_meta_src_read(source, at + desc, h, 24) != 24) {
      return -1;
    }

    per = meta_le32(h + 4);
    final = meta_le32(h + 8);
    frames = meta_le32(h + 12);
    bits = (int)meta_le16(h + 16);
    ch = (int)meta_le16(h + 18);
    rate = (int)meta_le32(h + 20);
  }

  else {
    if (ctui_wm_meta_src_read(source, at, h, 32) != 32) {
      return -1;
    }

    int level = (int)meta_le16(h + 6);
    int flags = (int)meta_le16(h + 8);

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
  ctui_wm_meta_audio(record, "APE", rate, ch, bits,
                     rate > 0 ? samples / rate : 0);
  ctui_wm_meta_tail_tags(record, source, NULL);

  return 0;
}

int ctui_wm_meta_tail_tags(META_REC *record, const META_SRC *source,
                           long long *end) {
  long long tags_end = source->size;
  unsigned char tag_head[3];

  if (tags_end >= 128 &&
      ctui_wm_meta_src_read(source, tags_end - 128, tag_head, 3) == 3 &&
      !memcmp(tag_head, "TAG", 3)) {
    tags_end -= 128;
  }

  int got = ctui_wm_meta_apetag(record, source, tags_end) == 0;
  got |= ctui_wm_meta_id3v1(record, source, source->size) == 0;

  if (end) {
    *end = tags_end;
  }

  return got ? 0 : -1;
}

/* WavPack: the first block with samples (a file may start with one
 * holding only the original RIFF header): its header's total samples
 * (the file's first block has them) and flags (the depth, mono, float, a
 * rate index), its sub-blocks for more than two channels or a rate the
 * index has none for; then APEv2 at the end */
int ctui_wm_meta_wavpack(META_REC *record, const META_SRC *source) {
  static const int RATES[15] = {6000,  8000,  9600,  11025, 12000,
                                16000, 22050, 24000, 32000, 44100,
                                48000, 64000, 88200, 96000, 192000};
  unsigned char h[32];
  long long at = ctui_wm_meta_id3_skip(source);

  if (ctui_wm_meta_src_read(source, at, h, 32) != 32 || memcmp(h, "wvpk", 4)) {
    return -1;
  }

  uint32_t total = meta_le32(h + 12);
  for (int i = 0; i < 64 && meta_le32(h + 20) == 0; i++) {
    at += 8 + (long long)meta_le32(h + 4);
    if (ctui_wm_meta_src_read(source, at, h, 32) != 32 ||
        memcmp(h, "wvpk", 4)) {
      return -1;
    }
  }

  uint32_t flags = meta_le32(h + 24);
  int rate_at = (int)((flags >> 23) & 15);
  int rate = rate_at < 15 ? RATES[rate_at] : 0;
  int bits = (flags & 0x80) ? 32 : (int)((flags & 3) + 1) * 8;
  int ch = (flags & 4) ? 1 : 2;
  /* the sub-blocks: an id (0x80: a 3-byte size), its size in words */
  long long pos = at + 32;
  long long end = at + 8 + (long long)meta_le32(h + 4);
  unsigned char bytes[8];

  for (int i = 0; i < 64 && pos + 2 <= end; i++) {
    if (ctui_wm_meta_src_read(source, pos, bytes, 8) < 2) {
      break;
    }

    int id = bytes[0] & 0x3F;
    int large = bytes[0] & 0x80;
    long long number =
        2LL * (large ? bytes[1] | bytes[2] << 8 | bytes[3] << 16 : bytes[1]);
    const unsigned char *data = bytes + (large ? 4 : 2);

    if (id == 0x0D && number >= 1) {
      /* ID_CHANNEL_INFO: the count first */
      ch = data[0];
    }

    else if (id == 0x27 && number >= 3 && rate_at == 15) {
      /* ID_SAMPLE_RATE */
      rate = data[0] | data[1] << 8 | data[2] << 16;
    }

    pos += (large ? 4 : 2) + number;
  }

  ctui_wm_meta_audio(record, "WavPack", rate, ch, bits,
                     rate > 0 && total != 0xFFFFFFFF ? (double)total / rate
                                                     : 0);
  ctui_wm_meta_tail_tags(record, source, NULL);
  return 0;
}
