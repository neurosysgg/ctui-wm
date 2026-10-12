/* Vorbis comments, FLAC's metadata blocks and Ogg's header packets
 * (meta.h): written plainly, no libFLAC or libogg -- tags, a picture and
 * the stream's numbers are all a few length-prefixed blocks. */
#include "meta.h"

#include <stdlib.h>
#include <string.h>

/* a FLAC PICTURE block's body (also an Ogg comment's base64'd
 * METADATA_BLOCK_PICTURE): type, MIME, description, sizes, the bytes */
static void picture_block(META_REC *r, const unsigned char *b, size_t n) {
  if (!(r->flags & CTUI_WM_META_COVER)) {
    ctui_wm_meta_num(r, META_COVER, 1);
    return;
  }
  if (n < 8) {
    return;
  }
  uint32_t type = meta_be32(b), ml = meta_be32(b + 4);
  if (ml > n - 8 || n - 8 - ml < 4) {
    return;
  }
  char mime[32];
  size_t mc = ml < sizeof mime - 1 ? ml : sizeof mime - 1;
  memcpy(mime, b + 8, mc);
  mime[mc] = '\0';
  size_t p = 8 + ml;
  uint32_t dl = meta_be32(b + p);
  if (dl > n - p - 4 || n - p - 4 - dl < 20) {
    return;
  }
  p += 4 + dl + 16;
  uint32_t len = meta_be32(b + p);
  p += 4;
  if (len == 0 || len > n - p) {
    return;
  }
  unsigned char *data = malloc(len);
  if (!data) {
    return;
  }
  memcpy(data, b + p, len);
  ctui_wm_meta_picture(r, type == 3 ? 2 : 1, data, len,
                       !strncmp(mime, "image/", 6) ? mime : NULL);
}

/* base64 (RFC 4648, padding optional) in place: the decoded length */
static size_t unbase64(unsigned char *p, size_t n) {
  size_t o = 0;
  uint32_t acc = 0;
  int bits = 0;
  for (size_t i = 0; i < n; i++) {
    unsigned char c = p[i];
    int v = c >= 'A' && c <= 'Z'   ? c - 'A'
            : c >= 'a' && c <= 'z' ? c - 'a' + 26
            : c >= '0' && c <= '9' ? c - '0' + 52
            : c == '+'             ? 62
            : c == '/'             ? 63
                                   : -1;
    if (v < 0) {
      continue;
    }
    acc = acc << 6 | (uint32_t)v;
    bits += 6;
    if (bits >= 8) {
      bits -= 8;
      p[o++] = (unsigned char)(acc >> bits);
    }
  }
  return o;
}

int ctui_wm_meta_vorbis_comment(META_REC *r, const unsigned char *p,
                                size_t len) {
  if (len < 8) {
    return -1;
  }
  uint32_t vendor = meta_le32(p);
  if (vendor > len - 8) {
    return -1;
  }
  size_t at = 4 + vendor;
  uint32_t count = meta_le32(p + at);
  at += 4;
  for (uint32_t i = 0; i < count && at + 4 <= len; i++) {
    uint32_t n = meta_le32(p + at);
    at += 4;
    if (n > len - at) {
      break; /* cut off (a capped read): what came before stands */
    }
    const unsigned char *c = p + at;
    at += n;
    const unsigned char *eq = memchr(c, '=', n);
    if (!eq) {
      continue;
    }
    size_t kl = (size_t)(eq - c), vl = n - kl - 1;
    if (kl == 22 && !memcmp(c, "METADATA_BLOCK_PICTURE", 22)) {
      if (!(r->flags & CTUI_WM_META_COVER)) {
        ctui_wm_meta_num(r, META_COVER, 1);
        continue;
      }
      unsigned char *b = malloc(vl ? vl : 1);
      if (b) {
        memcpy(b, eq + 1, vl);
        picture_block(r, b, unbase64(b, vl));
        free(b);
      }
      continue;
    }
    ctui_wm_meta_tag(r, (const char *)c, kl, eq + 1, vl);
  }
  return 0;
}

/* STREAMINFO's numbers: rate, channels, bits, samples */
static void streaminfo(META_REC *r, const unsigned char *b, const char *codec) {
  int rate = (int)(b[10] << 12 | b[11] << 4 | b[12] >> 4);
  int ch = ((b[12] >> 1) & 7) + 1, bits = ((b[12] & 1) << 4 | b[13] >> 4) + 1;
  unsigned long long total =
      (unsigned long long)(b[13] & 15) << 32 | meta_be32(b + 14);
  ctui_wm_meta_audio(r, codec, rate, ch, bits, rate ? (double)total / rate : 0);
}

int ctui_wm_meta_flac(META_REC *r, const META_SRC *s) {
  long long p = 0;
  ctui_wm_meta_id3v2(r, s, 0, s->size, &p);
  unsigned char h[4];
  if (ctui_wm_meta_src_read(s, p, h, 4) != 4 || memcmp(h, "fLaC", 4)) {
    return -1;
  }
  p += 4;
  int got_info = 0;
  for (int blocks = 0; blocks < 1024; blocks++) {
    if (ctui_wm_meta_src_read(s, p, h, 4) != 4) {
      break;
    }
    int type = h[0] & 0x7F, last = h[0] & 0x80;
    uint32_t len = (uint32_t)h[1] << 16 | (uint32_t)h[2] << 8 | h[3];
    long long body = p + 4;
    p = body + len;
    int want = type == 0 || type == 4 || type == 6;
    size_t cap = type == 6 ? META_COVER_MAX + 4096 : META_BLOCK_MAX;
    if (type == 6 && !(r->flags & CTUI_WM_META_COVER)) {
      ctui_wm_meta_num(r, META_COVER, 1);
      want = 0;
    }
    if (want && (type != 0 || len >= 18)) {
      size_t n = len < cap ? len : cap;
      unsigned char *b = ctui_wm_meta_src_dup(s, body, n);
      if (b) {
        if (type == 0) {
          streaminfo(r, b, "FLAC");
          got_info = 1;
        } else if (type == 4) {
          ctui_wm_meta_vorbis_comment(r, b, n);
        } else {
          picture_block(r, b, n);
        }
        free(b);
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

static int packet_add(PACKET *k, const unsigned char *p, size_t n) {
  if (k->len >= k->max) {
    return 0;
  }
  if (n > k->max - k->len) {
    n = k->max - k->len;
  }
  if (k->len + n > k->cap) {
    size_t cap = k->cap ? k->cap : 4096;
    while (cap < k->len + n) {
      cap *= 2;
    }
    unsigned char *b = realloc(k->buf, cap);
    if (!b) {
      return -1;
    }
    k->buf = b;
    k->cap = cap;
  }
  memcpy(k->buf + k->len, p, n);
  k->len += n;
  return 0;
}

/* the first two packets of the first stream into pk[0..1]; its serial */
static int first_packets(const META_SRC *s, PACKET *pk, uint32_t *serial) {
  long long p = 0;
  int done = 0;
  for (int pages = 0; done < 2 && pages < 8192; pages++) {
    unsigned char h[27 + 255];
    if (ctui_wm_meta_src_read(s, p, h, 27) != 27 || memcmp(h, "OggS", 4)) {
      break;
    }
    int nseg = h[26];
    if (ctui_wm_meta_src_read(s, p + 27, h + 27, (size_t)nseg) !=
        (size_t)nseg) {
      break;
    }
    size_t body = 0;
    for (int i = 0; i < nseg; i++) {
      body += h[27 + i];
    }
    long long at = p + 27 + nseg;
    p = at + (long long)body;
    if (pages == 0) {
      *serial = meta_le32(h + 14);
    } else if (meta_le32(h + 14) != *serial) {
      continue;
    }
    for (int i = 0; i < nseg && done < 2; i++) {
      size_t n = h[27 + i];
      if (n) {
        unsigned char seg[255];
        if (ctui_wm_meta_src_read(s, at, seg, n) != n ||
            packet_add(&pk[done], seg, n) != 0) {
          return done;
        }
      }
      at += (long long)n;
      if (n < 255) {
        done++;
      }
    }
  }
  return done;
}

/* the last page of serial's granule position (-1: none found) */
static long long last_granule(const META_SRC *s, uint32_t serial) {
  enum { TAIL = 64 * 1024 };
  long long from = s->size > TAIL ? s->size - TAIL : 0;
  unsigned char *b = malloc(TAIL);
  if (!b) {
    return -1;
  }
  size_t n = ctui_wm_meta_src_read(s, from, b, TAIL);
  long long g = -1;
  for (size_t i = n >= 27 ? n - 27 + 1 : 0; i-- > 0;) {
    if (!memcmp(b + i, "OggS", 4) && b[i + 4] == 0 &&
        meta_le32(b + i + 14) == serial) {
      unsigned long long v = meta_le32(b + i + 6) |
                             (unsigned long long)meta_le32(b + i + 10) << 32;
      if (v != ~0ULL) {
        g = (long long)(v & 0x7FFFFFFFFFFFFFFFULL);
        break;
      }
    }
  }
  free(b);
  return g;
}

int ctui_wm_meta_ogg(META_REC *r, const META_SRC *s) {
  PACKET pk[2] = {{0}, {0}};
  pk[0].max = 4096;
  pk[1].max =
      r->flags & CTUI_WM_META_COVER ? META_COVER_MAX * 2 : META_BLOCK_MAX;
  uint32_t serial = 0;
  int n = first_packets(s, pk, &serial);
  const unsigned char *id = pk[0].buf, *c = pk[1].buf;
  size_t il = pk[0].len, cl = pk[1].len;
  int rc = 0, rate = 0;
  long long skip = 0;
  if (n < 1 || !id) {
    rc = -1;
  } else if (il >= 30 && !memcmp(id, "\x01vorbis", 7)) {
    rate = (int)meta_le32(id + 12);
    ctui_wm_meta_audio(r, "Vorbis", rate, id[11], 0, 0);
    if (n > 1 && cl > 7 && !memcmp(c, "\x03vorbis", 7)) {
      ctui_wm_meta_vorbis_comment(r, c + 7, cl - 7);
    }
  } else if (il >= 19 && !memcmp(id, "OpusHead", 8)) {
    rate = 48000; /* what Opus decodes at, whatever went in */
    skip = meta_le16(id + 10);
    ctui_wm_meta_audio(r, "Opus", rate, id[9], 0, 0);
    if (n > 1 && cl > 8 && !memcmp(c, "OpusTags", 8)) {
      ctui_wm_meta_vorbis_comment(r, c + 8, cl - 8);
    }
  } else if (il >= 13 + 4 + 18 &&
             !memcmp(id,
                     "\x7F"
                     "FLAC",
                     5) &&
             !memcmp(id + 9, "fLaC", 4)) {
    streaminfo(r, id + 17, "FLAC");
    rate = (int)(id[27] << 12 | id[28] << 4 | id[29] >> 4);
    if (n > 1 && cl > 4 && (c[0] & 0x7F) == 4) {
      ctui_wm_meta_vorbis_comment(r, c + 4, cl - 4);
    }
  } else if (il >= 52 && !memcmp(id, "Speex   ", 8)) {
    rate = (int)meta_le32(id + 36);
    ctui_wm_meta_audio(r, "Speex", rate, (int)meta_le32(id + 48), 0, 0);
    if (n > 1) {
      ctui_wm_meta_vorbis_comment(r, c, cl);
    }
  } else {
    rc = -1;
  }
  if (rc == 0 && rate > 0) {
    long long g = last_granule(s, serial);
    if (g > skip) {
      ctui_wm_meta_audio(r, NULL, 0, 0, 0, (double)(g - skip) / rate);
    }
  }
  free(pk[0].buf);
  free(pk[1].buf);
  return rc;
}
