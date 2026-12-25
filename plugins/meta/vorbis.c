/* Vorbis comments, FLAC's metadata blocks and Ogg's header packets
 * (meta.h): written plainly, no libFLAC or libogg -- tags, a picture and
 * the stream's numbers are all a few length-prefixed blocks. */
#include "meta.h"

#include <stdlib.h>
#include <string.h>

/* a FLAC PICTURE block's body (also an Ogg comment's base64'd
 * METADATA_BLOCK_PICTURE): type, MIME, description, sizes, the bytes */
static void picture_block(META_REC *record, const unsigned char *bytes,
                          size_t text_len) {
  if (!(record->flags & CTUI_WM_META_COVER)) {
    ctui_wm_meta_num(record, META_COVER, 1);
    return;
  }

  if (text_len < 8) {
    return;
  }

  uint32_t type = meta_be32(bytes);
  uint32_t mime_len = meta_be32(bytes + 4);

  if (mime_len > text_len - 8 || text_len - 8 - mime_len < 4) {
    return;
  }

  char mime[32];
  size_t mime_copy = mime_len < sizeof mime - 1 ? mime_len : sizeof mime - 1;

  memcpy(mime, bytes + 8, mime_copy);
  mime[mime_copy] = '\0';
  size_t pos = 8 + mime_len;
  uint32_t desc_len = meta_be32(bytes + pos);

  if (desc_len > text_len - pos - 4 || text_len - pos - 4 - desc_len < 20) {
    return;
  }

  pos += 4 + desc_len + 16;
  uint32_t len = meta_be32(bytes + pos);

  pos += 4;
  if (len == 0 || len > text_len - pos) {
    return;
  }

  unsigned char *data = malloc(len);
  if (!data) {
    return;
  }

  memcpy(data, bytes + pos, len);
  ctui_wm_meta_picture(record, type == 3 ? 2 : 1, data, len,
                       !strncmp(mime, "image/", 6) ? mime : NULL);
}

/* base64 (RFC 4648, padding optional) in place: the decoded length */
static size_t unbase64(unsigned char *bytes, size_t len) {
  size_t off = 0;
  uint32_t acc = 0;
  int bits = 0;

  for (size_t i = 0; i < len; i++) {
    unsigned char ch = bytes[i];
    int value = ch >= 'A' && ch <= 'Z'   ? ch - 'A'
                : ch >= 'a' && ch <= 'z' ? ch - 'a' + 26
                : ch >= '0' && ch <= '9' ? ch - '0' + 52
                : ch == '+'              ? 62
                : ch == '/'              ? 63
                                         : -1;

    if (value < 0) {
      continue;
    }

    acc = acc << 6 | (uint32_t)value;
    bits += 6;

    if (bits >= 8) {
      bits -= 8;
      bytes[off++] = (unsigned char)(acc >> bits);
    }
  }

  return off;
}

int ctui_wm_meta_vorbis_comment(META_REC *record, const unsigned char *bytes,
                                size_t len) {
  if (len < 8) {
    return -1;
  }

  uint32_t vendor = meta_le32(bytes);
  if (vendor > len - 8) {
    return -1;
  }

  size_t at = 4 + vendor;
  uint32_t count = meta_le32(bytes + at);

  at += 4;
  for (uint32_t i = 0; i < count && at + 4 <= len; i++) {
    uint32_t entry_len = meta_le32(bytes + at);
    at += 4;

    if (entry_len > len - at) {
      break; /* cut off (a capped read): what came before stands */
    }

    const unsigned char *entry = bytes + at;
    at += entry_len;
    const unsigned char *eq = memchr(entry, '=', entry_len);

    if (!eq) {
      continue;
    }

    size_t key_len = (size_t)(eq - entry);
    size_t value_len = entry_len - key_len - 1;

    if (key_len == 22 && !memcmp(entry, "METADATA_BLOCK_PICTURE", 22)) {
      if (!(record->flags & CTUI_WM_META_COVER)) {
        ctui_wm_meta_num(record, META_COVER, 1);
        continue;
      }

      unsigned char *buf = malloc(value_len ? value_len : 1);
      if (buf) {
        memcpy(buf, eq + 1, value_len);
        picture_block(record, buf, unbase64(buf, value_len));
        free(buf);
      }

      continue;
    }

    ctui_wm_meta_tag(record, (const char *)entry, key_len, eq + 1, value_len);
  }

  return 0;
}

/* STREAMINFO's numbers: rate, channels, bits, samples */
static void streaminfo(META_REC *record, const unsigned char *bytes,
                       const char *codec) {
  int rate = (int)(bytes[10] << 12 | bytes[11] << 4 | bytes[12] >> 4);
  int ch = ((bytes[12] >> 1) & 7) + 1;
  int bits = ((bytes[12] & 1) << 4 | bytes[13] >> 4) + 1;
  unsigned long long total =
      (unsigned long long)(bytes[13] & 15) << 32 | meta_be32(bytes + 14);

  ctui_wm_meta_audio(record, codec, rate, ch, bits,
                     rate ? (double)total / rate : 0);
}

int ctui_wm_meta_flac(META_REC *record, const META_SRC *source) {
  long long pos = 0;
  ctui_wm_meta_id3v2(record, source, 0, source->size, &pos);
  unsigned char h[4];

  if (ctui_wm_meta_src_read(source, pos, h, 4) != 4 || memcmp(h, "fLaC", 4)) {
    return -1;
  }

  pos += 4;
  int got_info = 0;

  for (int blocks = 0; blocks < 1024; blocks++) {
    if (ctui_wm_meta_src_read(source, pos, h, 4) != 4) {
      break;
    }

    int type = h[0] & 0x7F;
    int last = h[0] & 0x80;
    uint32_t len = (uint32_t)h[1] << 16 | (uint32_t)h[2] << 8 | h[3];
    long long body = pos + 4;
    pos = body + len;
    int want = type == 0 || type == 4 || type == 6;
    size_t cap = type == 6 ? META_COVER_MAX + 4096 : META_BLOCK_MAX;

    if (type == 6 && !(record->flags & CTUI_WM_META_COVER)) {
      ctui_wm_meta_num(record, META_COVER, 1);
      want = 0;
    }

    if (want && (type != 0 || len >= 18)) {
      size_t take = len < cap ? len : cap;
      unsigned char *bytes = ctui_wm_meta_src_dup(source, body, take);

      if (bytes) {
        if (type == 0) {
          streaminfo(record, bytes, "FLAC");
          got_info = 1;
        }

        else if (type == 4) {
          ctui_wm_meta_vorbis_comment(record, bytes, take);
        }

        else {
          picture_block(record, bytes, take);
        }

        free(bytes);
      }
    }

    if (last) {
      break;
    }
  }

  return got_info ? 0 : -1;
}

/* Ogg: the first logical stream's first two packets (its codec's id
 * header and its comments), then its last page's granule for the length */
typedef struct {
  unsigned char *buf; /* the packet so far */
  size_t len, cap, max;
} PACKET;

static int packet_add(PACKET *packet, const unsigned char *bytes,
                      size_t text_len) {
  if (packet->len >= packet->max) {
    return 0;
  }

  if (text_len > packet->max - packet->len) {
    text_len = packet->max - packet->len;
  }

  if (packet->len + text_len > packet->cap) {
    size_t cap = packet->cap ? packet->cap : 4096;
    while (cap < packet->len + text_len) {
      cap *= 2;
    }

    unsigned char *grown = realloc(packet->buf, cap);
    if (!grown) {
      return -1;
    }

    packet->buf = grown;
    packet->cap = cap;
  }

  memcpy(packet->buf + packet->len, bytes, text_len);
  packet->len += text_len;
  return 0;
}

/* the first two packets of the first stream into packet[0..1]; its serial */
static int first_packets(const META_SRC *source, PACKET *packet,
                         uint32_t *serial) {
  long long pos = 0;
  int done = 0;

  for (int pages = 0; done < 2 && pages < 8192; pages++) {
    unsigned char h[27 + 255];
    if (ctui_wm_meta_src_read(source, pos, h, 27) != 27 ||
        memcmp(h, "OggS", 4)) {
      break;
    }

    int nseg = h[26];
    if (ctui_wm_meta_src_read(source, pos + 27, h + 27, (size_t)nseg) !=
        (size_t)nseg) {
      break;
    }

    size_t body = 0;
    for (int i = 0; i < nseg; i++) {
      body += h[27 + i];
    }

    long long at = pos + 27 + nseg;
    pos = at + (long long)body;

    if (pages == 0) {
      *serial = meta_le32(h + 14);
    }

    else if (meta_le32(h + 14) != *serial) {
      continue;
    }

    for (int i = 0; i < nseg && done < 2; i++) {
      size_t len = h[27 + i];
      if (len) {
        unsigned char seg[255];
        if (ctui_wm_meta_src_read(source, at, seg, len) != len ||
            packet_add(&packet[done], seg, len) != 0) {
          return done;
        }
      }

      at += (long long)len;
      if (len < 255) {
        done++;
      }
    }
  }

  return done;
}

/* the last page of serial's granule position (-1: none found) */
static long long last_granule(const META_SRC *source, uint32_t serial) {
  enum { TAIL = 64 * 1024 };
  long long from = source->size > TAIL ? source->size - TAIL : 0;
  unsigned char *buf = malloc(TAIL);

  if (!buf) {
    return -1;
  }

  size_t got = ctui_wm_meta_src_read(source, from, buf, TAIL);
  long long group_at = -1;

  for (size_t i = got >= 27 ? got - 27 + 1 : 0; i-- > 0;) {
    if (!memcmp(buf + i, "OggS", 4) && buf[i + 4] == 0 &&
        meta_le32(buf + i + 14) == serial) {
      unsigned long long value =
          meta_le32(buf + i + 6) | (unsigned long long)meta_le32(buf + i + 10)
                                       << 32;
      if (value != ~0ULL) {
        group_at = (long long)(value & 0x7FFFFFFFFFFFFFFFULL);
        break;
      }
    }
  }

  free(buf);
  return group_at;
}

int ctui_wm_meta_ogg(META_REC *record, const META_SRC *source) {
  PACKET packets[2] = {{0}, {0}};
  packets[0].max = 4096;
  packets[1].max =
      record->flags & CTUI_WM_META_COVER ? META_COVER_MAX * 2 : META_BLOCK_MAX;
  uint32_t serial = 0;
  int count = first_packets(source, packets, &serial);
  const unsigned char *id = packets[0].buf;
  const unsigned char *bytes = packets[1].buf;
  size_t ident_len = packets[0].len;
  size_t comment_len = packets[1].len;
  int rc = 0;
  int rate = 0;
  long long skip = 0;

  if (count < 1 || !id) {
    rc = -1;
  }

  else if (ident_len >= 30 && !memcmp(id, "\x01vorbis", 7)) {
    rate = (int)meta_le32(id + 12);
    ctui_wm_meta_audio(record, "Vorbis", rate, id[11], 0, 0);

    if (count > 1 && comment_len > 7 && !memcmp(bytes, "\x03vorbis", 7)) {
      ctui_wm_meta_vorbis_comment(record, bytes + 7, comment_len - 7);
    }
  }

  else if (ident_len >= 19 && !memcmp(id, "OpusHead", 8)) {
    rate = 48000; /* what Opus decodes at, whatever went in */
    skip = meta_le16(id + 10);
    ctui_wm_meta_audio(record, "Opus", rate, id[9], 0, 0);

    if (count > 1 && comment_len > 8 && !memcmp(bytes, "OpusTags", 8)) {
      ctui_wm_meta_vorbis_comment(record, bytes + 8, comment_len - 8);
    }
  }

  else if (ident_len >= 13 + 4 + 18 &&
           !memcmp(id,
                   "\x7F"
                   "FLAC",
                   5) &&
           !memcmp(id + 9, "fLaC", 4)) {
    streaminfo(record, id + 17, "FLAC");
    rate = (int)(id[27] << 12 | id[28] << 4 | id[29] >> 4);

    if (count > 1 && comment_len > 4 && (bytes[0] & 0x7F) == 4) {
      ctui_wm_meta_vorbis_comment(record, bytes + 4, comment_len - 4);
    }
  }

  else if (ident_len >= 52 && !memcmp(id, "Speex   ", 8)) {
    rate = (int)meta_le32(id + 36);
    ctui_wm_meta_audio(record, "Speex", rate, (int)meta_le32(id + 48), 0, 0);

    if (count > 1) {
      ctui_wm_meta_vorbis_comment(record, bytes, comment_len);
    }
  }

  else {
    rc = -1;
  }

  if (rc == 0 && rate > 0) {
    long long group_at = last_granule(source, serial);
    if (group_at > skip) {
      ctui_wm_meta_audio(record, NULL, 0, 0, 0,
                         (double)(group_at - skip) / rate);
    }
  }

  free(packets[0].buf);
  free(packets[1].buf);
  return rc;
}
