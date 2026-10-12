/* MPEG-4 / QuickTime (meta.h): the first sound track's sample entry and
 * length (a video's first video track's too), iTunes' tags
 * (moov/udta/meta/ilst) and cover. Boxes are read
 * from the source one header at a time: moov may come after the media, and
 * nothing big (the sample tables, a cover not asked for) is read. */
#include "meta.h"

#include <stdlib.h>
#include <string.h>

typedef struct {
  char type[5];
  long long body, end;
} BOX;

/* the box at *at within [.., limit) into *b, *at past it: 0, or -1 */
static int box_next(const META_SRC *s, long long *at, long long limit, BOX *b) {
  unsigned char h[16];
  if (*at + 8 > limit || ctui_wm_meta_src_read(s, *at, h, 8) != 8) {
    return -1;
  }
  unsigned long long size = meta_be32(h);
  long long hl = 8;
  if (size == 1) {
    if (ctui_wm_meta_src_read(s, *at + 8, h + 8, 8) != 8) {
      return -1;
    }
    size = (unsigned long long)meta_be32(h + 8) << 32 | meta_be32(h + 12);
    hl = 16;
  } else if (size == 0) {
    size = (unsigned long long)(limit - *at);
  }
  if (size < (unsigned long long)hl ||
      size > (unsigned long long)(limit - *at)) {
    return -1;
  }
  memcpy(b->type, h + 4, 4);
  b->type[4] = '\0';
  b->body = *at + hl;
  b->end = *at + (long long)size;
  *at = b->end;
  return 0;
}

/* the first child of type in [from, to) */
static int box_find(const META_SRC *s, long long from, long long to,
                    const char *type, BOX *b) {
  for (int i = 0; i < 4096 && box_next(s, &from, to, b) == 0; i++) {
    if (!memcmp(b->type, type, 4)) {
      return 0;
    }
  }
  return -1;
}

/* a path of boxes below [from, to): "mdia/minf/stbl" */
static int box_path(const META_SRC *s, long long from, long long to,
                    const char *path, BOX *b) {
  for (const char *p = path; *p; p += p[4] == '/' ? 5 : 4) {
    if (box_find(s, from, to, p, b) != 0) {
      return -1;
    }
    from = b->body;
    to = b->end;
    if (!p[4]) {
      break;
    }
  }
  return 0;
}

static unsigned char *box_read(const META_SRC *s, const BOX *b, size_t cap,
                               size_t *n) {
  long long len = b->end - b->body;
  *n = len > (long long)cap ? cap : (size_t)len;
  return ctui_wm_meta_src_dup(s, b->body, *n);
}

/* an AudioSpecificConfig's bits, MSB first */
typedef struct {
  const unsigned char *p;
  size_t n, at; /* bytes, the bit read next */
} BITS;

static unsigned bits(BITS *b, int k) {
  unsigned v = 0;
  for (int i = 0; i < k; i++, b->at++) {
    v = v << 1 |
        (b->at / 8 < b->n ? (b->p[b->at / 8] >> (7 - b->at % 8)) & 1 : 0);
  }
  return v;
}

static int asc_freq(BITS *b) {
  static const int RATES[13] = {96000, 88200, 64000, 48000, 44100, 32000, 24000,
                                22050, 16000, 12000, 11025, 8000,  7350};
  unsigned i = bits(b, 4);
  return i == 15 ? (int)bits(b, 24) : i < 13 ? RATES[i] : 0;
}

/* the rate SBR plays at (HE-AAC), from its config: signalled first
 * (object type 5 or 29) or after GASpecificConfig (the 0x2B7 sync); 0
 * when there's none */
static int asc_rate(const unsigned char *p, size_t n) {
  BITS b = {p, n, 0};
  unsigned aot = bits(&b, 5);
  if (aot == 31) {
    aot = 32 + bits(&b, 6);
  }
  asc_freq(&b);
  bits(&b, 4); /* channels */
  if (aot == 5 || aot == 29) {
    return asc_freq(&b);
  }
  if (aot != 2 || n * 8 < b.at + 3 + 16) {
    return 0;
  }
  if (bits(&b, 3) & 2) { /* GASpecificConfig: dependsOnCoreCoder's delay */
    bits(&b, 14);
  }
  if (n * 8 >= b.at + 16 && bits(&b, 11) == 0x2B7 && bits(&b, 5) == 5 &&
      bits(&b, 1)) {
    return asc_freq(&b);
  }
  return 0;
}

/* a fragmented file's track id's length in its timescale: every moof's
 * traf for it, its trun's sample durations (else tfhd's default, else
 * trex's) added up; *samples how many there were */
static unsigned long long fragments(const META_SRC *s, long long from,
                                    uint32_t id, uint32_t trex_dur,
                                    unsigned long long *samples) {
  unsigned long long total = 0;
  BOX moof, traf, b;
  unsigned char h[32];
  for (int i = 0; i < 1 << 16 && box_next(s, &from, s->size, &moof) == 0; i++) {
    if (memcmp(moof.type, "moof", 4)) {
      continue;
    }
    long long at = moof.body;
    while (box_next(s, &at, moof.end, &traf) == 0) {
      if (memcmp(traf.type, "traf", 4) ||
          box_find(s, traf.body, traf.end, "tfhd", &b) != 0 ||
          ctui_wm_meta_src_read(s, b.body, h, 32) < 8 ||
          meta_be32(h + 4) != id) {
        continue;
      }
      uint32_t fl = meta_be32(h) & 0xFFFFFF, dur = trex_dur;
      size_t p = 8 + ((fl & 1) ? 8 : 0) + ((fl & 2) ? 4 : 0);
      if ((fl & 8) && p + 4 <= 32) {
        dur = meta_be32(h + p);
      }
      long long tat = traf.body;
      while (box_next(s, &tat, traf.end, &b) == 0) {
        if (memcmp(b.type, "trun", 4) ||
            ctui_wm_meta_src_read(s, b.body, h, 8) != 8) {
          continue;
        }
        uint32_t tf = meta_be32(h) & 0xFFFFFF, n = meta_be32(h + 4);
        *samples += n;
        if (!(tf & 0x100)) {
          total += (unsigned long long)n * dur;
          continue;
        }
        long long q = b.body + 8 + ((tf & 1) ? 4 : 0) + ((tf & 4) ? 4 : 0);
        int stride = 4 * (1 + !!(tf & 0x200) + !!(tf & 0x400) + !!(tf & 0x800));
        for (uint32_t k = 0; k < n && q + 4 <= b.end; k++, q += stride) {
          if (ctui_wm_meta_src_read(s, q, h, 4) != 4) {
            break;
          }
          total += meta_be32(h);
        }
      }
    }
  }
  return total;
}

/* what a trak says of itself */
typedef struct {
  char handler[5]; /* "soun", "vide", ... */
  double secs;
  unsigned long long samples;
  BOX entry; /* its first sample entry */
} TRAK;

/* a trak's handler, length (frag: a fragmented file's whole length from
 * mehd; else counted from its fragments after moov), sample count and
 * first sample entry: 0, or -1 */
static int trak_read(const META_SRC *s, const BOX *moov, const BOX *trak,
                     double frag, TRAK *t) {
  BOX mdia, hdlr, mdhd, stbl, stsd, stsz;
  unsigned char h[32];
  memset(t, 0, sizeof *t);
  if (box_find(s, trak->body, trak->end, "mdia", &mdia) != 0 ||
      box_find(s, mdia.body, mdia.end, "hdlr", &hdlr) != 0 ||
      ctui_wm_meta_src_read(s, hdlr.body, h, 12) != 12 ||
      box_find(s, mdia.body, mdia.end, "mdhd", &mdhd) != 0 ||
      box_path(s, mdia.body, mdia.end, "minf/stbl", &stbl) != 0 ||
      box_find(s, stbl.body, stbl.end, "stsd", &stsd) != 0) {
    return -1;
  }
  memcpy(t->handler, h + 8, 4);
  uint32_t ts = 0;
  size_t got = ctui_wm_meta_src_read(s, mdhd.body, h, 32);
  if (got >= 20 && h[0] == 0) {
    ts = meta_be32(h + 12);
    t->secs = ts ? (double)meta_be32(h + 16) / ts : 0;
  } else if (got >= 32 && h[0] == 1) {
    ts = meta_be32(h + 20);
    t->secs = ts ? (double)((unsigned long long)meta_be32(h + 24) << 32 |
                            meta_be32(h + 28)) /
                       ts
                 : 0;
  }
  if ((box_find(s, stbl.body, stbl.end, "stsz", &stsz) == 0 ||
       box_find(s, stbl.body, stbl.end, "stz2", &stsz) == 0) &&
      ctui_wm_meta_src_read(s, stsz.body, h, 12) == 12) {
    t->samples = meta_be32(h + 8);
  }
  BOX tkhd, mvex, trex;
  if (t->secs <= 0) {
    t->secs = frag;
  }
  if ((t->secs <= 0 || !t->samples) && ts &&
      box_find(s, trak->body, trak->end, "tkhd", &tkhd) == 0 &&
      box_find(s, moov->body, moov->end, "mvex", &mvex) == 0 &&
      ctui_wm_meta_src_read(s, tkhd.body, h, 24) == 24) {
    uint32_t id = meta_be32(h + (h[0] == 1 ? 20 : 12)), dflt = 0;
    long long at = mvex.body;
    unsigned char m[16];
    while (box_next(s, &at, mvex.end, &trex) == 0) {
      if (!memcmp(trex.type, "trex", 4) &&
          ctui_wm_meta_src_read(s, trex.body, m, 16) == 16 &&
          meta_be32(m + 4) == id) {
        dflt = meta_be32(m + 12);
      }
    }
    unsigned long long n = 0;
    double secs = (double)fragments(s, moov->end, id, dflt, &n) / ts;
    t->secs = t->secs > 0 ? t->secs : secs;
    t->samples = t->samples ? t->samples : n;
  }
  /* stsd: a full box, an entry count, then the entries */
  long long at = stsd.body + 8;
  return box_next(s, &at, stsd.end, &t->entry);
}

/* a sound track's codec, rate, channels, bits and length */
static int sound_track(META_REC *r, const META_SRC *s, const TRAK *t) {
  unsigned char h[32];
  const BOX e = t->entry;
  double secs = t->secs;
  if (memcmp(t->handler, "soun", 4) ||
      ctui_wm_meta_src_read(s, e.body, h, 28) != 28) {
    return -1;
  }
  static const struct {
    const char *type, *codec;
  } CODECS[] = {{"mp4a", "AAC"},  {"alac", "ALAC"}, {"fLaC", "FLAC"},
                {"Opus", "Opus"}, {"ac-3", "AC-3"}, {"ec-3", "E-AC-3"},
                {".mp3", "MP3"},  {"lpcm", "PCM"},  {"sowt", "PCM"},
                {"twos", "PCM"},  {"ipcm", "PCM"},  {"fpcm", "PCM"}};
  const char *codec = e.type;
  for (size_t i = 0; i < sizeof CODECS / sizeof *CODECS; i++) {
    if (!memcmp(e.type, CODECS[i].type, 4)) {
      codec = CODECS[i].codec;
    }
  }
  BOX es;
  int sbr_rate = 0;
  unsigned char d[96];
  size_t dn;
  if (!strcmp(codec, "AAC") &&
      box_find(s, e.body + 28, e.end, "esds", &es) == 0 &&
      (dn = ctui_wm_meta_src_read(s, es.body, d, sizeof d)) > 4) {
    /* a full box, then descriptors (a tag, a length of 7-bit bytes): the
     * ES one (3: an id, flags, what they say follows) holds the decoder
     * config (4), whose first byte is the object type */
    size_t p = 4;
    for (int depth = 0; depth < 2 && p < dn; depth++) {
      unsigned char tag = d[p++];
      while (p < dn && (d[p] & 0x80)) {
        p++;
      }
      p++;
      if (tag == 3 && depth == 0 && p + 3 <= dn) {
        unsigned char fl = d[p + 2];
        p += 3 + ((fl & 0x80) ? 2 : 0) + ((fl & 0x20) ? 2 : 0);
        if ((fl & 0x40) && p < dn) {
          p += 1 + d[p];
        }
      } else if (tag == 4 && p < dn) {
        if (d[p] == 0x69 || d[p] == 0x6B) {
          codec = "MP3";
          break;
        }
        /* then the decoder specific info (5): AAC's own config */
        p += 13;
        if (p + 2 < dn && d[p] == 5) {
          p++;
          while (p < dn && (d[p] & 0x80)) {
            p++;
          }
          p++;
          sbr_rate = p < dn ? asc_rate(d + p, dn - p) : 0;
        }
        break;
      } else {
        break;
      }
    }
  }
  int ch = (int)meta_be16(h + 16), bits = (int)meta_be16(h + 18);
  int rate = (int)(meta_be32(h + 24) >> 16);
  if (sbr_rate > rate) {
    rate = sbr_rate; /* HE-AAC: the entry's is the core's, half of it */
  }
  BOX a;
  unsigned char c[28];
  if (!strcmp(codec, "ALAC") &&
      box_find(s, e.body + 28, e.end, "alac", &a) == 0 &&
      ctui_wm_meta_src_read(s, a.body, c, 28) == 28) {
    /* its config: a full box, the frame length, a version, the bit depth,
     * three tuning bytes, channels, ..., the rate (the entry's 16.16 one
     * can't hold 192 kHz) */
    bits = c[9];
    ch = c[13];
    rate = (int)meta_be32(c + 24);
  }
  int lossless = strcmp(codec, "AAC") && strcmp(codec, "MP3") &&
                 strcmp(codec, "Opus") && strncmp(codec, "AC-3", 4) &&
                 strcmp(codec, "E-AC-3");
  ctui_wm_meta_audio(r, codec, rate, ch, lossless ? bits : 0, secs);
  return 0;
}

static const struct {
  const char *type, *tag;
} ITEMS[] = {
    {"\251nam", "title"},    {"\251ART", "artist"},   {"\251alb", "album"},
    {"aART", "albumartist"}, {"\251wrt", "composer"}, {"\251gen", "genre"},
    {"\251day", "date"},
};

/* gnre: an ID3v1 genre, one more than its index */
static void gnre(META_REC *r, unsigned n) {
  if (n >= 1 && n <= (unsigned)ctui_wm_meta_ngenres) {
    const char *g = ctui_wm_meta_genres[n - 1];
    ctui_wm_meta_tag(r, "genre", 5, g, strlen(g));
  }
}

/* one ilst item: its data box (type, locale, the value) */
static void item(META_REC *r, const META_SRC *s, const BOX *it) {
  BOX d;
  if (box_find(s, it->body, it->end, "data", &d) != 0 || d.end - d.body < 8) {
    return;
  }
  BOX v = {"", d.body + 8, d.end};
  if (!memcmp(it->type, "covr", 4)) {
    if (!(r->flags & CTUI_WM_META_COVER)) {
      ctui_wm_meta_num(r, META_COVER, 1);
      return;
    }
    unsigned char t[4];
    size_t n;
    if (ctui_wm_meta_src_read(s, d.body, t, 4) != 4 ||
        v.end - v.body > META_COVER_MAX) {
      return;
    }
    unsigned char *b = box_read(s, &v, META_COVER_MAX, &n);
    uint32_t kind = meta_be32(t);
    ctui_wm_meta_picture(r, 2, b, n,
                         kind == 13   ? "image/jpeg"
                         : kind == 14 ? "image/png"
                                      : NULL);
    return;
  }
  size_t n;
  if (!memcmp(it->type, "trkn", 4) || !memcmp(it->type, "disk", 4)) {
    unsigned char *b = box_read(s, &v, 8, &n);
    if (b && n >= 4 && meta_be16(b + 2) > 0) {
      ctui_wm_meta_num(r, it->type[0] == 't' ? META_TRACK : META_DISC,
                       meta_be16(b + 2));
    }
    free(b);
    return;
  }
  if (!memcmp(it->type, "gnre", 4)) {
    unsigned char *b = box_read(s, &v, 2, &n);
    if (b && n == 2) {
      gnre(r, meta_be16(b));
    }
    free(b);
    return;
  }
  for (size_t i = 0; i < sizeof ITEMS / sizeof *ITEMS; i++) {
    if (!memcmp(it->type, ITEMS[i].type, 4)) {
      unsigned char *b = box_read(s, &v, 64 * 1024, &n);
      if (b) {
        ctui_wm_meta_tag(r, ITEMS[i].tag, strlen(ITEMS[i].tag), b, n);
      }
      free(b);
      return;
    }
  }
}

static void tags(META_REC *r, const META_SRC *s, const BOX *moov) {
  BOX udta, meta, ilst, it;
  if (box_find(s, moov->body, moov->end, "udta", &udta) != 0 ||
      box_find(s, udta.body, udta.end, "meta", &meta) != 0) {
    return;
  }
  /* ISO's meta is a full box (4 bytes of version and flags), QuickTime's
   * isn't: its children start at once */
  unsigned char h[8];
  long long from = meta.body;
  if (ctui_wm_meta_src_read(s, from, h, 8) == 8 && memcmp(h + 4, "hdlr", 4) &&
      memcmp(h + 4, "ilst", 4)) {
    from += 4;
  }
  if (box_find(s, from, meta.end, "ilst", &ilst) != 0) {
    return;
  }
  long long at = ilst.body;
  for (int i = 0; i < 1024 && box_next(s, &at, ilst.end, &it) == 0; i++) {
    item(r, s, &it);
  }
}

static const struct {
  const char *type, *codec;
} VCODECS[] = {
    {"avc1", "H264"},   {"avc3", "H264"},   {"dva1", "H264"},
    {"dvav", "H264"},   {"hvc1", "HEVC"},   {"hev1", "HEVC"},
    {"dvh1", "HEVC"},   {"dvhe", "HEVC"},   {"av01", "AV1"},
    {"vp09", "VP9"},    {"vp08", "VP8"},    {"mp4v", "MPEG4"},
    {"s263", "H263"},   {"h263", "H263"},   {"jpeg", "MJPEG"},
    {"mjpa", "MJPEG"},  {"mjpb", "MJPEG"},  {"apch", "ProRes"},
    {"apcn", "ProRes"}, {"apcs", "ProRes"}, {"apco", "ProRes"},
    {"ap4h", "ProRes"}, {"ap4x", "ProRes"}, {"mp2v", "MPEG2"},
    {"hdv1", "MPEG2"},  {"xd5c", "MPEG2"},  {"dvc ", "DV"},
    {"dvcp", "DV"},     {"rle ", "RLE"},    {"png ", "PNG"},
};

/* a video track's codec (an encrypted one's from its sinf/frma), coded
 * size and frame rate */
static int video_track(META_REC *r, const META_SRC *s, const TRAK *t) {
  unsigned char h[28];
  const BOX *e = &t->entry;
  if (memcmp(t->handler, "vide", 4) ||
      ctui_wm_meta_src_read(s, e->body, h, 28) != 28) {
    return -1;
  }
  char type[5];
  memcpy(type, e->type, 5);
  BOX sinf, frma;
  unsigned char f[4];
  /* a VisualSampleEntry's own fields are 78 bytes, its boxes after them */
  if (!memcmp(type, "encv", 4) &&
      box_find(s, e->body + 78, e->end, "sinf", &sinf) == 0 &&
      box_find(s, sinf.body, sinf.end, "frma", &frma) == 0 &&
      ctui_wm_meta_src_read(s, frma.body, f, 4) == 4) {
    memcpy(type, f, 4);
  }
  const char *codec = type;
  for (size_t i = 0; i < sizeof VCODECS / sizeof *VCODECS; i++) {
    if (!memcmp(type, VCODECS[i].type, 4)) {
      codec = VCODECS[i].codec;
    }
  }
  for (char *c = type; *c; c++) { /* a fourcc not known, shown as text */
    *c = *c > ' ' && *c < 0x7F ? *c : '\0';
  }
  ctui_wm_meta_video(r, codec, meta_be16(h + 24), meta_be16(h + 26),
                     t->secs > 0 ? (double)t->samples / t->secs : 0);
  return 0;
}

/* moov (after ftyp, wherever it is), the movie's length (mvhd's: its
 * tracks' as their edit lists play them) and a fragmented file's
 * (mvex/mehd, in mvhd's timescale). 0, or -1 */
static int movie(const META_SRC *s, BOX *moov, double *secs, double *frag) {
  BOX b;
  long long at = 0;
  if (box_next(s, &at, s->size, &b) != 0 || memcmp(b.type, "ftyp", 4) ||
      box_find(s, at, s->size, "moov", moov) != 0) {
    return -1;
  }
  *frag = *secs = 0;
  BOX mvhd, mehd;
  unsigned char h[32];
  size_t got;
  if (box_find(s, moov->body, moov->end, "mvhd", &mvhd) != 0 ||
      (got = ctui_wm_meta_src_read(s, mvhd.body, h, 32)) < 20 ||
      (h[0] == 1 && got < 32)) {
    return 0;
  }
  uint32_t ts = meta_be32(h + (h[0] == 1 ? 20 : 12));
  unsigned long long d =
      h[0] == 1
          ? (unsigned long long)meta_be32(h + 24) << 32 | meta_be32(h + 28)
          : meta_be32(h + 16);
  /* all ones: not known (a fragmented file's) */
  if (ts && d != 0xFFFFFFFFu && d != ~0ULL) {
    *secs = (double)d / ts;
  }
  if (box_path(s, moov->body, moov->end, "mvex/mehd", &mehd) == 0) {
    unsigned char m[12];
    size_t n = ctui_wm_meta_src_read(s, mehd.body, m, 12);
    unsigned long long dur =
        n >= 12 && m[0] == 1
            ? (unsigned long long)meta_be32(m + 4) << 32 | meta_be32(m + 8)
        : n >= 8 ? meta_be32(m + 4)
                 : 0;
    *frag = ts ? (double)dur / ts : 0;
  }
  return 0;
}

/* the first sound track (and video: the first video track too) */
static int mp4_read(META_REC *r, const META_SRC *s, int video) {
  BOX moov = {"", 0, 0}, trak;
  double frag, msecs;
  if (movie(s, &moov, &msecs, &frag) != 0) {
    return -1;
  }
  TRAK t;
  long long at = moov.body;
  int sound = 0, vid = 0;
  double vsecs = 0;
  for (int i = 0; (!sound || (video && !vid)) && i < 64 &&
                  box_next(s, &at, moov.end, &trak) == 0;
       i++) {
    if (memcmp(trak.type, "trak", 4) ||
        trak_read(s, &moov, &trak, frag, &t) != 0) {
      continue;
    }
    if (!sound && sound_track(r, s, &t) == 0) {
      sound = 1;
    } else if (video && !vid && video_track(r, s, &t) == 0) {
      vid = 1;
      vsecs = t.secs;
    }
  }
  if (!sound && !vid) {
    return -1; /* audio: a video, or no track */
  }
  /* a video's: the movie's, else its longest track's (under a second: 0) */
  vsecs = msecs > 0 ? msecs : vsecs;
  if (video && vsecs > 0 && vsecs < 1e9 &&
      (msecs > 0 || !r->v[META_LENGTH].has ||
       (long long)(vsecs + 0.5) > r->v[META_LENGTH].n)) {
    ctui_wm_meta_num(r, META_LENGTH, (long long)(vsecs + 0.5));
  }
  tags(r, s, &moov);
  return 0;
}

int ctui_wm_meta_mp4(META_REC *r, const META_SRC *s) {
  return mp4_read(r, s, 0);
}

int ctui_wm_meta_mp4_video(META_REC *r, const META_SRC *s) {
  return mp4_read(r, s, 1);
}
