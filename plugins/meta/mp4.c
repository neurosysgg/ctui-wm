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
static int box_next(const META_SRC *source, long long *at, long long limit,
                    BOX *box) {
  unsigned char h[16];
  if (*at + 8 > limit || ctui_wm_meta_src_read(source, *at, h, 8) != 8) {
    return -1;
  }

  unsigned long long size = meta_be32(h);
  long long head_len = 8;

  if (size == 1) {
    if (ctui_wm_meta_src_read(source, *at + 8, h + 8, 8) != 8) {
      return -1;
    }

    size = (unsigned long long)meta_be32(h + 8) << 32 | meta_be32(h + 12);
    head_len = 16;
  }

  else if (size == 0) {
    size = (unsigned long long)(limit - *at);
  }

  if (size < (unsigned long long)head_len ||
      size > (unsigned long long)(limit - *at)) {
    return -1;
  }

  memcpy(box->type, h + 4, 4);
  box->type[4] = '\0';
  box->body = *at + head_len;
  box->end = *at + (long long)size;
  *at = box->end;

  return 0;
}

/* the first child of type in [from, to) */
static int box_find(const META_SRC *source, long long from, long long to,
                    const char *type, BOX *box) {
  for (int i = 0; i < 4096 && box_next(source, &from, to, box) == 0; i++) {
    if (!memcmp(box->type, type, 4)) {
      return 0;
    }
  }

  return -1;
}

/* a path of boxes below [from, to): "mdia/minf/stbl" */
static int box_path(const META_SRC *source, long long from, long long to,
                    const char *path, BOX *box) {
  for (const char *cur = path; *cur; cur += cur[4] == '/' ? 5 : 4) {
    if (box_find(source, from, to, cur, box) != 0) {
      return -1;
    }

    from = box->body;
    to = box->end;

    if (!cur[4]) {
      break;
    }
  }

  return 0;
}

static unsigned char *box_read(const META_SRC *source, const BOX *box,
                               size_t cap, size_t *size) {
  long long len = box->end - box->body;
  *size = len > (long long)cap ? cap : (size_t)len;
  return ctui_wm_meta_src_dup(source, box->body, *size);
}

/* an AudioSpecificConfig's bits, MSB first */
typedef struct {
  const unsigned char *p;
  size_t n, at; /* bytes, the bit read next */
} BITS;

static unsigned bits(BITS *reader, int bit_count) {
  unsigned value = 0;
  for (int i = 0; i < bit_count; i++, reader->at++) {
    value = value << 1 |
            (reader->at / 8 < reader->n
                 ? (reader->p[reader->at / 8] >> (7 - reader->at % 8)) & 1
                 : 0);
  }

  return value;
}

static int asc_freq(BITS *reader) {
  static const int RATES[13] = {96000, 88200, 64000, 48000, 44100, 32000, 24000,
                                22050, 16000, 12000, 11025, 8000,  7350};
  unsigned i = bits(reader, 4);
  return i == 15 ? (int)bits(reader, 24) : i < 13 ? RATES[i] : 0;
}

/* the rate SBR plays at (HE-AAC), from its config: signalled first
 * (object type 5 or 29) or after GASpecificConfig (the 0x2B7 sync); 0
 * when there's none */
static int asc_rate(const unsigned char *bytes, size_t len) {
  BITS reader = {bytes, len, 0};
  unsigned aot = bits(&reader, 5);

  if (aot == 31) {
    aot = 32 + bits(&reader, 6);
  }

  asc_freq(&reader);
  bits(&reader, 4); /* channels */

  if (aot == 5 || aot == 29) {
    return asc_freq(&reader);
  }

  if (aot != 2 || len * 8 < reader.at + 3 + 16) {
    return 0;
  }

  if (bits(&reader, 3) & 2) {
    /* GASpecificConfig: dependsOnCoreCoder's delay */
    bits(&reader, 14);
  }

  if (len * 8 >= reader.at + 16 && bits(&reader, 11) == 0x2B7 &&
      bits(&reader, 5) == 5 && bits(&reader, 1)) {
    return asc_freq(&reader);
  }

  return 0;
}

/* a fragmented file's track id's length in its timescale: every moof's
 * traf for it, its trun's sample durations (else tfhd's default, else
 * trex's) added up; *samples how many there were */
static unsigned long long fragments(const META_SRC *source, long long from,
                                    uint32_t id, uint32_t trex_dur,
                                    unsigned long long *samples) {
  unsigned long long total = 0;
  BOX moof;
  BOX traf;
  BOX box;
  unsigned char h[32];

  for (int i = 0;
       i < 1 << 16 && box_next(source, &from, source->size, &moof) == 0; i++) {
    if (memcmp(moof.type, "moof", 4)) {
      continue;
    }

    long long at = moof.body;
    while (box_next(source, &at, moof.end, &traf) == 0) {
      if (memcmp(traf.type, "traf", 4) ||
          box_find(source, traf.body, traf.end, "tfhd", &box) != 0 ||
          ctui_wm_meta_src_read(source, box.body, h, 32) < 8 ||
          meta_be32(h + 4) != id) {
        continue;
      }

      uint32_t flags = meta_be32(h) & 0xFFFFFF;
      uint32_t dur = trex_dur;
      size_t pos = 8 + ((flags & 1) ? 8 : 0) + ((flags & 2) ? 4 : 0);

      if ((flags & 8) && pos + 4 <= 32) {
        dur = meta_be32(h + pos);
      }

      long long tat = traf.body;
      while (box_next(source, &tat, traf.end, &box) == 0) {
        if (memcmp(box.type, "trun", 4) ||
            ctui_wm_meta_src_read(source, box.body, h, 8) != 8) {
          continue;
        }

        uint32_t tf_flags = meta_be32(h) & 0xFFFFFF;
        uint32_t run_count = meta_be32(h + 4);

        *samples += run_count;
        if (!(tf_flags & 0x100)) {
          total += (unsigned long long)run_count * dur;
          continue;
        }

        long long run_at =
            box.body + 8 + ((tf_flags & 1) ? 4 : 0) + ((tf_flags & 4) ? 4 : 0);
        int stride = 4 * (1 + !!(tf_flags & 0x200) + !!(tf_flags & 0x400) +
                          !!(tf_flags & 0x800));

        for (uint32_t k = 0; k < run_count && run_at + 4 <= box.end;
             k++, run_at += stride) {
          if (ctui_wm_meta_src_read(source, run_at, h, 4) != 4) {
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
static int trak_read(const META_SRC *source, const BOX *moov, const BOX *trak,
                     double frag, TRAK *track) {
  BOX mdia;
  BOX hdlr;
  BOX mdhd;
  BOX stbl;
  BOX stsd;
  BOX stsz;
  unsigned char h[32];

  memset(track, 0, sizeof *track);
  if (box_find(source, trak->body, trak->end, "mdia", &mdia) != 0 ||
      box_find(source, mdia.body, mdia.end, "hdlr", &hdlr) != 0 ||
      ctui_wm_meta_src_read(source, hdlr.body, h, 12) != 12 ||
      box_find(source, mdia.body, mdia.end, "mdhd", &mdhd) != 0 ||
      box_path(source, mdia.body, mdia.end, "minf/stbl", &stbl) != 0 ||
      box_find(source, stbl.body, stbl.end, "stsd", &stsd) != 0) {
    return -1;
  }

  memcpy(track->handler, h + 8, 4);
  uint32_t stamp = 0;
  size_t got = ctui_wm_meta_src_read(source, mdhd.body, h, 32);

  if (got >= 20 && h[0] == 0) {
    stamp = meta_be32(h + 12);
    track->secs = stamp ? (double)meta_be32(h + 16) / stamp : 0;
  }

  else if (got >= 32 && h[0] == 1) {
    stamp = meta_be32(h + 20);
    track->secs = stamp ? (double)((unsigned long long)meta_be32(h + 24) << 32 |
                                   meta_be32(h + 28)) /
                              stamp
                        : 0;
  }

  if ((box_find(source, stbl.body, stbl.end, "stsz", &stsz) == 0 ||
       box_find(source, stbl.body, stbl.end, "stz2", &stsz) == 0) &&
      ctui_wm_meta_src_read(source, stsz.body, h, 12) == 12) {
    track->samples = meta_be32(h + 8);
  }

  BOX tkhd;
  BOX mvex;
  BOX trex;

  if (track->secs <= 0) {
    track->secs = frag;
  }

  if ((track->secs <= 0 || !track->samples) && stamp &&
      box_find(source, trak->body, trak->end, "tkhd", &tkhd) == 0 &&
      box_find(source, moov->body, moov->end, "mvex", &mvex) == 0 &&
      ctui_wm_meta_src_read(source, tkhd.body, h, 24) == 24) {
    uint32_t id = meta_be32(h + (h[0] == 1 ? 20 : 12));
    uint32_t dflt = 0;
    long long at = mvex.body;
    unsigned char mask[16];

    while (box_next(source, &at, mvex.end, &trex) == 0) {
      if (!memcmp(trex.type, "trex", 4) &&
          ctui_wm_meta_src_read(source, trex.body, mask, 16) == 16 &&
          meta_be32(mask + 4) == id) {
        dflt = meta_be32(mask + 12);
      }
    }

    unsigned long long ticks = 0;
    double secs =
        (double)fragments(source, moov->end, id, dflt, &ticks) / stamp;

    track->secs = track->secs > 0 ? track->secs : secs;
    track->samples = track->samples ? track->samples : ticks;
  }

  /* stsd: a full box, an entry count, then the entries */
  long long at = stsd.body + 8;
  return box_next(source, &at, stsd.end, &track->entry);
}

/* a sound track's codec, rate, channels, bits and length */
static int sound_track(META_REC *record, const META_SRC *source,
                       const TRAK *track) {
  unsigned char h[32];
  const BOX box = track->entry;
  double secs = track->secs;

  if (memcmp(track->handler, "soun", 4) ||
      ctui_wm_meta_src_read(source, box.body, h, 28) != 28) {
    return -1;
  }

  static const struct {
    const char *type, *codec;
  } CODECS[] = {{"mp4a", "AAC"},  {"alac", "ALAC"}, {"fLaC", "FLAC"},
                {"Opus", "Opus"}, {"ac-3", "AC-3"}, {"ec-3", "E-AC-3"},
                {".mp3", "MP3"},  {"lpcm", "PCM"},  {"sowt", "PCM"},
                {"twos", "PCM"},  {"ipcm", "PCM"},  {"fpcm", "PCM"}};
  const char *codec = box.type;

  for (size_t i = 0; i < sizeof CODECS / sizeof *CODECS; i++) {
    if (!memcmp(box.type, CODECS[i].type, 4)) {
      codec = CODECS[i].codec;
    }
  }

  BOX esds;
  int sbr_rate = 0;
  unsigned char data[96];
  size_t dir_len;

  if (!strcmp(codec, "AAC") &&
      box_find(source, box.body + 28, box.end, "esds", &esds) == 0 &&
      (dir_len = ctui_wm_meta_src_read(source, esds.body, data, sizeof data)) >
          4) {
    /* a full box, then descriptors (a tag, a length of 7-bit bytes): the
     * ES one (3: an id, flags, what they say follows) holds the decoder
     * config (4), whose first byte is the object type */
    size_t pos = 4;
    for (int depth = 0; depth < 2 && pos < dir_len; depth++) {
      unsigned char tag = data[pos++];
      while (pos < dir_len && (data[pos] & 0x80)) {
        pos++;
      }

      pos++;
      if (tag == 3 && depth == 0 && pos + 3 <= dir_len) {
        unsigned char flags_byte = data[pos + 2];
        pos +=
            3 + ((flags_byte & 0x80) ? 2 : 0) + ((flags_byte & 0x20) ? 2 : 0);

        if ((flags_byte & 0x40) && pos < dir_len) {
          pos += 1 + data[pos];
        }
      }

      else if (tag == 4 && pos < dir_len) {
        if (data[pos] == 0x69 || data[pos] == 0x6B) {
          codec = "MP3";
          break;
        }

        /* then the decoder specific info (5): AAC's own config */
        pos += 13;
        if (pos + 2 < dir_len && data[pos] == 5) {
          pos++;
          while (pos < dir_len && (data[pos] & 0x80)) {
            pos++;
          }

          pos++;
          sbr_rate = pos < dir_len ? asc_rate(data + pos, dir_len - pos) : 0;
        }

        break;
      }

      else {
        break;
      }
    }
  }

  int ch = (int)meta_be16(h + 16);
  int bits = (int)meta_be16(h + 18);
  int rate = (int)(meta_be32(h + 24) >> 16);

  if (sbr_rate > rate) {
    rate = sbr_rate; /* HE-AAC: the entry's is the core's, half of it */
  }

  BOX alac;
  unsigned char bytes[28];

  if (!strcmp(codec, "ALAC") &&
      box_find(source, box.body + 28, box.end, "alac", &alac) == 0 &&
      ctui_wm_meta_src_read(source, alac.body, bytes, 28) == 28) {
    /* its config: a full box, the frame length, a version, the bit depth,
     * three tuning bytes, channels, ..., the rate (the entry's 16.16 one
     * can't hold 192 kHz) */
    bits = bytes[9];
    ch = bytes[13];
    rate = (int)meta_be32(bytes + 24);
  }

  int lossless = strcmp(codec, "AAC") && strcmp(codec, "MP3") &&
                 strcmp(codec, "Opus") && strncmp(codec, "AC-3", 4) &&
                 strcmp(codec, "E-AC-3");
  ctui_wm_meta_audio(record, codec, rate, ch, lossless ? bits : 0, secs);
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
static void gnre(META_REC *record, unsigned count) {
  if (count >= 1 && count <= (unsigned)ctui_wm_meta_ngenres) {
    const char *ctui_wm_meta_genre = ctui_wm_meta_genres[count - 1];
    ctui_wm_meta_tag(record, "genre", 5, ctui_wm_meta_genre,
                     strlen(ctui_wm_meta_genre));
  }
}

/* one ilst item: its data box (type, locale, the value) */
static void item(META_REC *record, const META_SRC *source, const BOX *tag_box) {
  BOX box;
  if (box_find(source, tag_box->body, tag_box->end, "data", &box) != 0 ||
      box.end - box.body < 8) {
    return;
  }

  BOX value_box = {"", box.body + 8, box.end};
  if (!memcmp(tag_box->type, "covr", 4)) {
    if (!(record->flags & CTUI_WM_META_COVER)) {
      ctui_wm_meta_num(record, META_COVER, 1);
      return;
    }

    unsigned char type_bytes[4];
    size_t len;

    if (ctui_wm_meta_src_read(source, box.body, type_bytes, 4) != 4 ||
        value_box.end - value_box.body > META_COVER_MAX) {
      return;
    }

    unsigned char *bytes = box_read(source, &value_box, META_COVER_MAX, &len);
    uint32_t kind = meta_be32(type_bytes);

    ctui_wm_meta_picture(record, 2, bytes, len,
                         kind == 13   ? "image/jpeg"
                         : kind == 14 ? "image/png"
                                      : NULL);
    return;
  }

  size_t size;
  if (!memcmp(tag_box->type, "trkn", 4) || !memcmp(tag_box->type, "disk", 4)) {
    unsigned char *buf = box_read(source, &value_box, 8, &size);
    if (buf && size >= 4 && meta_be16(buf + 2) > 0) {
      ctui_wm_meta_num(record, tag_box->type[0] == 't' ? META_TRACK : META_DISC,
                       meta_be16(buf + 2));
    }

    free(buf);
    return;
  }

  if (!memcmp(tag_box->type, "gnre", 4)) {
    unsigned char *body_bytes = box_read(source, &value_box, 2, &size);
    if (body_bytes && size == 2) {
      gnre(record, meta_be16(body_bytes));
    }

    free(body_bytes);
    return;
  }

  for (size_t i = 0; i < sizeof ITEMS / sizeof *ITEMS; i++) {
    if (!memcmp(tag_box->type, ITEMS[i].type, 4)) {
      unsigned char *body_bytes =
          box_read(source, &value_box, 64 * 1024, &size);
      if (body_bytes) {
        ctui_wm_meta_tag(record, ITEMS[i].tag, strlen(ITEMS[i].tag), body_bytes,
                         size);
      }

      free(body_bytes);
      return;
    }
  }
}

static void tags(META_REC *record, const META_SRC *source, const BOX *moov) {
  BOX udta;
  BOX meta;
  BOX ilst;
  BOX tag_box;

  if (box_find(source, moov->body, moov->end, "udta", &udta) != 0 ||
      box_find(source, udta.body, udta.end, "meta", &meta) != 0) {
    return;
  }

  /* ISO's meta is a full box (4 bytes of version and flags), QuickTime's
   * isn't: its children start at once */
  unsigned char h[8];
  long long from = meta.body;

  if (ctui_wm_meta_src_read(source, from, h, 8) == 8 &&
      memcmp(h + 4, "hdlr", 4) && memcmp(h + 4, "ilst", 4)) {
    from += 4;
  }

  if (box_find(source, from, meta.end, "ilst", &ilst) != 0) {
    return;
  }

  long long at = ilst.body;
  for (int i = 0; i < 1024 && box_next(source, &at, ilst.end, &tag_box) == 0;
       i++) {
    item(record, source, &tag_box);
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
static int video_track(META_REC *record, const META_SRC *source,
                       const TRAK *track) {
  unsigned char h[28];
  const BOX *box = &track->entry;

  if (memcmp(track->handler, "vide", 4) ||
      ctui_wm_meta_src_read(source, box->body, h, 28) != 28) {
    return -1;
  }

  char type[5];
  memcpy(type, box->type, 5);
  BOX sinf;
  BOX frma;
  unsigned char fourcc[4];

  /* a VisualSampleEntry's own fields are 78 bytes, its boxes after them */
  if (!memcmp(type, "encv", 4) &&
      box_find(source, box->body + 78, box->end, "sinf", &sinf) == 0 &&
      box_find(source, sinf.body, sinf.end, "frma", &frma) == 0 &&
      ctui_wm_meta_src_read(source, frma.body, fourcc, 4) == 4) {
    memcpy(type, fourcc, 4);
  }

  const char *codec = type;
  for (size_t i = 0; i < sizeof VCODECS / sizeof *VCODECS; i++) {
    if (!memcmp(type, VCODECS[i].type, 4)) {
      codec = VCODECS[i].codec;
    }
  }

  for (char *c = type; *c; c++) {
    /* a fourcc not known, shown as text */
    *c = *c > ' ' && *c < 0x7F ? *c : '\0';
  }

  ctui_wm_meta_video(record, codec, meta_be16(h + 24), meta_be16(h + 26),
                     track->secs > 0 ? (double)track->samples / track->secs
                                     : 0);
  return 0;
}

/* moov (after ftyp, wherever it is), the movie's length (mvhd's: its
 * tracks' as their edit lists play them) and a fragmented file's
 * (mvex/mehd, in mvhd's timescale). 0, or -1 */
static int movie(const META_SRC *source, BOX *moov, double *secs,
                 double *frag) {
  BOX box;
  long long at = 0;

  if (box_next(source, &at, source->size, &box) != 0 ||
      memcmp(box.type, "ftyp", 4) ||
      box_find(source, at, source->size, "moov", moov) != 0) {
    return -1;
  }

  *frag = *secs = 0;
  BOX mvhd;
  BOX mehd;
  unsigned char h[32];
  size_t got;

  if (box_find(source, moov->body, moov->end, "mvhd", &mvhd) != 0 ||
      (got = ctui_wm_meta_src_read(source, mvhd.body, h, 32)) < 20 ||
      (h[0] == 1 && got < 32)) {
    return 0;
  }

  uint32_t stamp = meta_be32(h + (h[0] == 1 ? 20 : 12));
  unsigned long long duration =
      h[0] == 1
          ? (unsigned long long)meta_be32(h + 24) << 32 | meta_be32(h + 28)
          : meta_be32(h + 16);

  /* all ones: not known (a fragmented file's) */
  if (stamp && duration != 0xFFFFFFFFu && duration != ~0ULL) {
    *secs = (double)duration / stamp;
  }

  if (box_path(source, moov->body, moov->end, "mvex/mehd", &mehd) == 0) {
    unsigned char mask[12];
    size_t got_len = ctui_wm_meta_src_read(source, mehd.body, mask, 12);
    unsigned long long dur = got_len >= 12 && mask[0] == 1
                                 ? (unsigned long long)meta_be32(mask + 4)
                                           << 32 |
                                       meta_be32(mask + 8)
                             : got_len >= 8 ? meta_be32(mask + 4)
                                            : 0;

    *frag = stamp ? (double)dur / stamp : 0;
  }

  return 0;
}

/* the first sound track (and video: the first video track too) */
static int mp4_read(META_REC *record, const META_SRC *source, int video) {
  BOX moov = {"", 0, 0};
  BOX trak;
  double frag;
  double msecs;

  if (movie(source, &moov, &msecs, &frag) != 0) {
    return -1;
  }

  TRAK track;
  long long at = moov.body;
  int sound = 0;
  int vid = 0;
  double vsecs = 0;

  for (int i = 0; (!sound || (video && !vid)) && i < 64 &&
                  box_next(source, &at, moov.end, &trak) == 0;
       i++) {
    if (memcmp(trak.type, "trak", 4) ||
        trak_read(source, &moov, &trak, frag, &track) != 0) {
      continue;
    }

    if (!sound && sound_track(record, source, &track) == 0) {
      sound = 1;
    }

    else if (video && !vid && video_track(record, source, &track) == 0) {
      vid = 1;
      vsecs = track.secs;
    }
  }

  if (!sound && !vid) {
    return -1; /* audio: a video, or no track */
  }

  /* a video's: the movie's, else its longest track's (under a second: 0) */
  vsecs = msecs > 0 ? msecs : vsecs;
  if (video && vsecs > 0 && vsecs < 1e9 &&
      (msecs > 0 || !record->v[META_LENGTH].has ||
       (long long)(vsecs + 0.5) > record->v[META_LENGTH].n)) {
    ctui_wm_meta_num(record, META_LENGTH, (long long)(vsecs + 0.5));
  }

  tags(record, source, &moov);
  return 0;
}

int ctui_wm_meta_mp4(META_REC *record, const META_SRC *source) {
  return mp4_read(record, source, 0);
}

int ctui_wm_meta_mp4_video(META_REC *record, const META_SRC *source) {
  return mp4_read(record, source, 1);
}
