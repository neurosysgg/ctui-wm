/* ASF -- WMA and WMV (meta.h): the header object's children, GUID-named:
 * File Properties (the length less the preroll), the first audio and video
 * Stream Properties (WAVEFORMATEX, BITMAPINFOHEADER), the Extended Stream
 * Properties' frame time (inside the Header Extension), Content
 * Description (title, author) and Extended Content Description (WM/
 * tags, WM/Picture). Strings are UTF-16LE. */
#include "meta.h"

#include "tagtext.h"

#include <stdlib.h>
#include <string.h>

#define G(a, b, c, d0, d1, d2, d3, d4, d5, d6, d7)                             \
  {(a) & 0xFF,                                                                 \
   (a) >> 8 & 0xFF,                                                            \
   (a) >> 16 & 0xFF,                                                           \
   (unsigned)(a) >> 24,                                                        \
   (b) & 0xFF,                                                                 \
   (b) >> 8,                                                                   \
   (c) & 0xFF,                                                                 \
   (c) >> 8,                                                                   \
   d0,                                                                         \
   d1,                                                                         \
   d2,                                                                         \
   d3,                                                                         \
   d4,                                                                         \
   d5,                                                                         \
   d6,                                                                         \
   d7}

static const unsigned char HEADER[16] =
    G(0x75B22630u, 0x668E, 0x11CF, 0xA6, 0xD9, 0x00, 0xAA, 0x00, 0x62, 0xCE,
      0x6C);
static const unsigned char FILEPROPS[16] =
    G(0x8CABDCA1u, 0xA947, 0x11CF, 0x8E, 0xE4, 0x00, 0xC0, 0x0C, 0x20, 0x53,
      0x65);
static const unsigned char STREAM[16] =
    G(0xB7DC0791u, 0xA9B7, 0x11CF, 0x8E, 0xE6, 0x00, 0xC0, 0x0C, 0x20, 0x53,
      0x65);
static const unsigned char AUDIO[16] =
    G(0xF8699E40u, 0x5B4D, 0x11CF, 0xA8, 0xFD, 0x00, 0x80, 0x5F, 0x5C, 0x44,
      0x2B);
static const unsigned char VIDEO[16] =
    G(0xBC19EFC0u, 0x5B4D, 0x11CF, 0xA8, 0xFD, 0x00, 0x80, 0x5F, 0x5C, 0x44,
      0x2B);
static const unsigned char CONTENT[16] =
    G(0x75B22633u, 0x668E, 0x11CF, 0xA6, 0xD9, 0x00, 0xAA, 0x00, 0x62, 0xCE,
      0x6C);
static const unsigned char EXTCONTENT[16] =
    G(0xD2D0A440u, 0xE307, 0x11D2, 0x97, 0xF0, 0x00, 0xA0, 0xC9, 0x5E, 0xA8,
      0x50);
static const unsigned char HEADEREXT[16] =
    G(0x5FBF03B5u, 0xA92E, 0x11CF, 0x8E, 0xE3, 0x00, 0xC0, 0x0C, 0x20, 0x53,
      0x65);
static const unsigned char EXTSTREAM[16] =
    G(0x14E6A5CBu, 0xC672, 0x4332, 0x83, 0x99, 0xA9, 0x69, 0x52, 0x06, 0x5B,
      0x5A);
#undef G

static unsigned long long le64(const unsigned char *p) {
  return (unsigned long long)meta_le32(p + 4) << 32 | meta_le32(p);
}

typedef struct {
  int audio, video, video_stream;
  double secs;
  /* the Extended Stream Properties' frame times, by stream number (the
   * Header Extension may come before the streams) */
  double frame_100ns[128];
} ASF;

/* UTF-16LE (len bytes) as a field's text */
static void text16(META_REC *r, int f, const unsigned char *s, size_t len) {
  char t[1024];
  meta_utf16_text(t, sizeof t, s, len, 1, 0);
  ctui_wm_meta_text(r, f, t, strlen(t));
}

static void stream_props(META_REC *r, ASF *a, const unsigned char *o,
                         size_t n) {
  if (n < 78) {
    return;
  }
  uint32_t tl = meta_le32(o + 64);
  unsigned num = meta_le16(o + 72) & 0x7F;
  const unsigned char *t = o + 78;
  if (tl > n - 78) {
    return;
  }
  if (!memcmp(o + 24, AUDIO, 16) && !a->audio && tl >= 16) {
    a->audio = 1;
    int fmt = (int)meta_le16(t);
    const char *codec = fmt == 0x160 || fmt == 0x161 ? "WMA"
                        : fmt == 0x162               ? "WMA Pro"
                        : fmt == 0x163               ? "WMA Lossless"
                        : fmt == 0x0A                ? "WMA Voice"
                        : fmt == 0x55                ? "MP3"
                        : fmt == 1                   ? "PCM"
                                                     : NULL;
    int lossless = fmt == 0x163 || fmt == 1;
    ctui_wm_meta_audio(r, codec, (int)meta_le32(t + 4), (int)meta_le16(t + 2),
                       lossless ? (int)meta_le16(t + 14) : 0, 0);
  } else if (!memcmp(o + 24, VIDEO, 16) && !a->video && tl >= 11 + 20) {
    a->video = 1;
    a->video_stream = (int)num;
    /* width, height, a reserved byte, the format data's size, then a
     * BITMAPINFOHEADER */
    const unsigned char *bih = t + 11;
    char cc[5] = {0};
    memcpy(cc, bih + 16, 4);
    static const struct {
      const char *cc, *codec;
    } V[] = {{"WMV1", "WMV7"},  {"WMV2", "WMV8"},  {"WMV3", "WMV9"},
             {"WVC1", "VC-1"},  {"WMVA", "VC-1"},  {"MP43", "MPEG4"},
             {"MP42", "MPEG4"}, {"MP4S", "MPEG4"}, {"M4S2", "MPEG4"},
             {"H264", "H264"}};
    const char *codec = cc;
    for (size_t i = 0; i < sizeof V / sizeof *V; i++) {
      if (!memcmp(cc, V[i].cc, 4)) {
        codec = V[i].codec;
      }
    }
    for (char *c = cc; *c; c++) {
      *c = *c > ' ' && *c < 0x7F ? *c : '\0';
    }
    ctui_wm_meta_video(r, codec, meta_le32(t), meta_le32(t + 4), 0);
  }
}

/* WM/... tags: a name (UTF-16LE), a type, a value */
static void ext_content(META_REC *r, const unsigned char *o, size_t n) {
  static const struct {
    const char *name;
    int field;
  } TAGS[] = {
      {"WM/AlbumTitle", META_ALBUM},  {"WM/AlbumArtist", META_ALBUMARTIST},
      {"WM/Genre", META_GENRE},       {"WM/Year", META_DATE},
      {"WM/Composer", META_COMPOSER}, {"WM/TrackNumber", META_TRACK},
      {"WM/PartOfSet", META_DISC},    {"WM/Picture", META_COVER}};
  if (n < 26) {
    return;
  }
  unsigned count = meta_le16(o + 24);
  size_t p = 26;
  for (unsigned i = 0; i < count && p + 2 <= n; i++) {
    size_t nl = meta_le16(o + p);
    if (p + 2 + nl + 4 > n) {
      return;
    }
    char name[64];
    meta_utf16_text(name, sizeof name, o + p + 2, nl, 1, 0);
    unsigned type = meta_le16(o + p + 2 + nl);
    size_t vl = meta_le16(o + p + 4 + nl);
    const unsigned char *v = o + p + 6 + nl;
    p += 6 + nl + vl;
    if (p > n) {
      return;
    }
    for (size_t k = 0; k < sizeof TAGS / sizeof *TAGS; k++) {
      if (strcmp(name, TAGS[k].name)) {
        continue;
      }
      int f = TAGS[k].field;
      if (f == META_COVER && type == 1 && vl >= 5) {
        /* a picture: its type (3 a front cover), its size, its MIME type
         * and description as NUL-ended UTF-16, the bytes */
        uint32_t len = meta_le32(v + 1);
        size_t at = 5;
        char mime[64];
        size_t m0 = at;
        while (at + 1 < vl && (v[at] || v[at + 1])) {
          at += 2;
        }
        meta_utf16_text(mime, sizeof mime, v + m0, at - m0, 1, 0);
        at += 2;
        while (at + 1 < vl && (v[at] || v[at + 1])) {
          at += 2;
        }
        at += 2;
        unsigned char *b = NULL;
        if (at <= vl && len <= vl - at && (r->flags & CTUI_WM_META_COVER)) {
          b = malloc(len ? len : 1);
          if (b) {
            memcpy(b, v + at, len);
          }
        }
        ctui_wm_meta_picture(r, v[0] == 3 ? 2 : 1, b, b ? len : 0, mime);
      } else if ((f == META_TRACK || f == META_DISC) && type == 3 && vl >= 4) {
        if (meta_le32(v) > 0) {
          ctui_wm_meta_num(r, f, meta_le32(v));
        }
      } else if (type == 0) {
        char t[1024];
        meta_utf16_text(t, sizeof t, v, vl, 1, 0);
        const char *tag = f == META_DATE ? "date" : NULL;
        if (tag) {
          ctui_wm_meta_tag(r, tag, 4, t, strlen(t));
        } else if (f == META_TRACK || f == META_DISC) {
          ctui_wm_meta_tag(r, f == META_TRACK ? "track" : "disc",
                           f == META_TRACK ? 5 : 4, t, strlen(t));
        } else {
          ctui_wm_meta_text_once(r, f, t, strlen(t));
        }
      }
    }
  }
}

/* the Header Extension's Extended Stream Properties: a stream's frame
 * time */
static void header_ext(ASF *a, const unsigned char *o, size_t n) {
  if (n < 46) {
    return;
  }
  size_t at = 46, end = 46 + meta_le32(o + 42);
  end = end < n ? end : n;
  while (at + 24 <= end) {
    unsigned long long sz = le64(o + at + 16);
    if (sz < 24 || sz > end - at) {
      return;
    }
    if (!memcmp(o + at, EXTSTREAM, 16) && sz >= 24 + 64) {
      const unsigned char *x = o + at + 24;
      unsigned num = meta_le16(x + 48) & 0x7F;
      a->frame_100ns[num] = (double)le64(x + 52);
    }
    at += sz;
  }
}

int ctui_wm_meta_asf(META_REC *r, const META_SRC *s) {
  unsigned char h[30];
  if (ctui_wm_meta_src_read(s, 0, h, 30) != 30 || memcmp(h, HEADER, 16)) {
    return -1;
  }
  unsigned long long hsize = le64(h + 16);
  if (hsize < 30 || hsize > META_BLOCK_MAX * 4ULL) {
    hsize = META_BLOCK_MAX; /* a big cover: what's before it */
  }
  unsigned char *hd = malloc(hsize);
  size_t n = hd ? ctui_wm_meta_src_read(s, 0, hd, hsize) : 0;
  if (!hd || n < 30) {
    free(hd);
    return -1;
  }
  ASF a = {0};
  unsigned count = (unsigned)meta_le32(h + 24);
  size_t at = 30;
  for (unsigned i = 0; i < count && i < 1024 && at + 24 <= n; i++) {
    unsigned long long sz = le64(hd + at + 16);
    if (sz < 24 || sz > n - at) {
      break;
    }
    const unsigned char *o = hd + at;
    if (!memcmp(o, FILEPROPS, 16) && sz >= 88) {
      double play = (double)le64(o + 64) / 1e7,
             pre = (double)le64(o + 80) / 1e3;
      a.secs = play > pre ? play - pre : play;
    } else if (!memcmp(o, STREAM, 16)) {
      stream_props(r, &a, o, (size_t)sz);
    } else if (!memcmp(o, CONTENT, 16) && sz >= 34) {
      size_t tl = meta_le16(o + 24), al = meta_le16(o + 26);
      if (34 + tl + al <= sz) {
        text16(r, META_TITLE, o + 34, tl);
        text16(r, META_ARTIST, o + 34 + tl, al);
      }
    } else if (!memcmp(o, EXTCONTENT, 16)) {
      ext_content(r, o, (size_t)sz);
    } else if (!memcmp(o, HEADEREXT, 16)) {
      header_ext(&a, o, (size_t)sz);
    }
    at += sz;
  }
  free(hd);
  if (!a.audio && !a.video) {
    return -1;
  }
  double frame = a.frame_100ns[a.video_stream & 0x7F];
  if (a.video && frame > 0) {
    ctui_wm_meta_video(r, NULL, 0, 0, 1e7 / frame);
  }
  if (a.secs > 0 && a.secs < 1e9) {
    ctui_wm_meta_num(r, META_LENGTH, (long long)(a.secs + 0.5));
  }
  return !strcmp(r->pub.kind, "audio") && !a.audio ? -1 : 0;
}
