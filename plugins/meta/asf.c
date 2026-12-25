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

static unsigned long long le64(const unsigned char *bytes) {
  return (unsigned long long)meta_le32(bytes + 4) << 32 | meta_le32(bytes);
}

typedef struct {
  int audio, video, video_stream;
  double secs;
  /* the Extended Stream Properties' frame times, by stream number (the
   * Header Extension may come before the streams) */
  double frame_100ns[128];
} ASF;

/* UTF-16LE (len bytes) as a field's text */
static void text16(META_REC *record, int field, const unsigned char *bytes,
                   size_t len) {
  char text[1024];
  meta_utf16_text(text, sizeof text, bytes, len, 1, 0);
  ctui_wm_meta_text(record, field, text, strlen(text));
}

static void stream_props(META_REC *record, ASF *asf, const unsigned char *out,
                         size_t len) {
  if (len < 78) {
    return;
  }

  uint32_t type_len = meta_le32(out + 64);
  unsigned num = meta_le16(out + 72) & 0x7F;
  const unsigned char *trie_at = out + 78;

  if (type_len > len - 78) {
    return;
  }

  if (!memcmp(out + 24, AUDIO, 16) && !asf->audio && type_len >= 16) {
    asf->audio = 1;
    int fmt = (int)meta_le16(trie_at);
    const char *codec = fmt == 0x160 || fmt == 0x161 ? "WMA"
                        : fmt == 0x162               ? "WMA Pro"
                        : fmt == 0x163               ? "WMA Lossless"
                        : fmt == 0x0A                ? "WMA Voice"
                        : fmt == 0x55                ? "MP3"
                        : fmt == 1                   ? "PCM"
                                                     : NULL;
    int lossless = fmt == 0x163 || fmt == 1;

    ctui_wm_meta_audio(record, codec, (int)meta_le32(trie_at + 4),
                       (int)meta_le16(trie_at + 2),
                       lossless ? (int)meta_le16(trie_at + 14) : 0, 0);
  }

  else if (!memcmp(out + 24, VIDEO, 16) && !asf->video && type_len >= 11 + 20) {
    asf->video = 1;
    asf->video_stream = (int)num;
    /* width, height, a reserved byte, the format data's size, then a
     * BITMAPINFOHEADER */
    const unsigned char *bih = trie_at + 11;
    char cc[5] = {0};

    memcpy(cc, bih + 16, 4);
    static const struct {
      const char *cc, *codec;
    } VIDEO_CODECS[] = {{"WMV1", "WMV7"},  {"WMV2", "WMV8"},  {"WMV3", "WMV9"},
                        {"WVC1", "VC-1"},  {"WMVA", "VC-1"},  {"MP43", "MPEG4"},
                        {"MP42", "MPEG4"}, {"MP4S", "MPEG4"}, {"M4S2", "MPEG4"},
                        {"H264", "H264"}};
    const char *codec = cc;

    for (size_t i = 0; i < sizeof VIDEO_CODECS / sizeof *VIDEO_CODECS; i++) {
      if (!memcmp(cc, VIDEO_CODECS[i].cc, 4)) {
        codec = VIDEO_CODECS[i].codec;
      }
    }

    for (char *c = cc; *c; c++) {
      *c = *c > ' ' && *c < 0x7F ? *c : '\0';
    }

    ctui_wm_meta_video(record, codec, meta_le32(trie_at),
                       meta_le32(trie_at + 4), 0);
  }
}

/* WM/... tags: a name (UTF-16LE), a type, a value */
static void ext_content(META_REC *record, const unsigned char *out,
                        size_t text_len) {
  static const struct {
    const char *name;
    int field;
  } TAGS[] = {
      {"WM/AlbumTitle", META_ALBUM},  {"WM/AlbumArtist", META_ALBUMARTIST},
      {"WM/Genre", META_GENRE},       {"WM/Year", META_DATE},
      {"WM/Composer", META_COMPOSER}, {"WM/TrackNumber", META_TRACK},
      {"WM/PartOfSet", META_DISC},    {"WM/Picture", META_COVER}};
  if (text_len < 26) {
    return;
  }

  unsigned count = meta_le16(out + 24);
  size_t pos = 26;

  for (unsigned i = 0; i < count && pos + 2 <= text_len; i++) {
    size_t nl = meta_le16(out + pos);
    if (pos + 2 + nl + 4 > text_len) {
      return;
    }

    char name[64];
    meta_utf16_text(name, sizeof name, out + pos + 2, nl, 1, 0);
    unsigned type = meta_le16(out + pos + 2 + nl);
    size_t value_len = meta_le16(out + pos + 4 + nl);
    const unsigned char *value = out + pos + 6 + nl;

    pos += 6 + nl + value_len;
    if (pos > text_len) {
      return;
    }

    for (size_t k = 0; k < sizeof TAGS / sizeof *TAGS; k++) {
      if (strcmp(name, TAGS[k].name)) {
        continue;
      }

      int field = TAGS[k].field;
      if (field == META_COVER && type == 1 && value_len >= 5) {
        /* a picture: its type (3 a front cover), its size, its MIME type
         * and description as NUL-ended UTF-16, the bytes */
        uint32_t len = meta_le32(value + 1);
        size_t at = 5;
        char mime[64];
        size_t names_at = at;

        while (at + 1 < value_len && (value[at] || value[at + 1])) {
          at += 2;
        }

        meta_utf16_text(mime, sizeof mime, value + names_at, at - names_at, 1,
                        0);
        at += 2;

        while (at + 1 < value_len && (value[at] || value[at + 1])) {
          at += 2;
        }

        at += 2;
        unsigned char *bytes = NULL;

        if (at <= value_len && len <= value_len - at &&
            (record->flags & CTUI_WM_META_COVER)) {
          bytes = malloc(len ? len : 1);
          if (bytes) {
            memcpy(bytes, value + at, len);
          }
        }

        ctui_wm_meta_picture(record, value[0] == 3 ? 2 : 1, bytes,
                             bytes ? len : 0, mime);
      }

      else if ((field == META_TRACK || field == META_DISC) && type == 3 &&
               value_len >= 4) {
        if (meta_le32(value) > 0) {
          ctui_wm_meta_num(record, field, meta_le32(value));
        }
      }

      else if (type == 0) {
        char text[1024];
        meta_utf16_text(text, sizeof text, value, value_len, 1, 0);
        const char *tag = field == META_DATE ? "date" : NULL;

        if (tag) {
          ctui_wm_meta_tag(record, tag, 4, text, strlen(text));
        }

        else if (field == META_TRACK || field == META_DISC) {
          ctui_wm_meta_tag(record, field == META_TRACK ? "track" : "disc",
                           field == META_TRACK ? 5 : 4, text, strlen(text));
        }

        else {
          ctui_wm_meta_text_once(record, field, text, strlen(text));
        }
      }
    }
  }
}

/* the Header Extension's Extended Stream Properties: a stream's frame
 * time */
static void header_ext(ASF *asf, const unsigned char *out, size_t len) {
  if (len < 46) {
    return;
  }

  size_t at = 46;
  size_t end = 46 + meta_le32(out + 42);

  end = end < len ? end : len;
  while (at + 24 <= end) {
    unsigned long long obj_size = le64(out + at + 16);
    if (obj_size < 24 || obj_size > end - at) {
      return;
    }

    if (!memcmp(out + at, EXTSTREAM, 16) && obj_size >= 24 + 64) {
      const unsigned char *x = out + at + 24;
      unsigned num = meta_le16(x + 48) & 0x7F;

      asf->frame_100ns[num] = (double)le64(x + 52);
    }

    at += obj_size;
  }
}

int ctui_wm_meta_asf(META_REC *record, const META_SRC *source) {
  unsigned char h[30];
  if (ctui_wm_meta_src_read(source, 0, h, 30) != 30 || memcmp(h, HEADER, 16)) {
    return -1;
  }

  unsigned long long hsize = le64(h + 16);
  if (hsize < 30 || hsize > META_BLOCK_MAX * 4ULL) {
    hsize = META_BLOCK_MAX; /* a big cover: what's before it */
  }

  unsigned char *buf = malloc(hsize);
  size_t got = buf ? ctui_wm_meta_src_read(source, 0, buf, hsize) : 0;

  if (!buf || got < 30) {
    free(buf);
    return -1;
  }

  ASF asf = {0};
  unsigned count = (unsigned)meta_le32(h + 24);
  size_t at = 30;

  for (unsigned i = 0; i < count && i < 1024 && at + 24 <= got; i++) {
    unsigned long long obj_size = le64(buf + at + 16);
    if (obj_size < 24 || obj_size > got - at) {
      break;
    }

    const unsigned char *out = buf + at;
    if (!memcmp(out, FILEPROPS, 16) && obj_size >= 88) {
      double play = (double)le64(out + 64) / 1e7;
      double pre = (double)le64(out + 80) / 1e3;

      asf.secs = play > pre ? play - pre : play;
    }

    else if (!memcmp(out, STREAM, 16)) {
      stream_props(record, &asf, out, (size_t)obj_size);
    }

    else if (!memcmp(out, CONTENT, 16) && obj_size >= 34) {
      size_t text_len = meta_le16(out + 24);
      size_t args_len = meta_le16(out + 26);

      if (34 + text_len + args_len <= obj_size) {
        text16(record, META_TITLE, out + 34, text_len);
        text16(record, META_ARTIST, out + 34 + text_len, args_len);
      }
    }

    else if (!memcmp(out, EXTCONTENT, 16)) {
      ext_content(record, out, (size_t)obj_size);
    }

    else if (!memcmp(out, HEADEREXT, 16)) {
      header_ext(&asf, out, (size_t)obj_size);
    }

    at += obj_size;
  }

  free(buf);
  if (!asf.audio && !asf.video) {
    return -1;
  }

  double frame = asf.frame_100ns[asf.video_stream & 0x7F];
  if (asf.video && frame > 0) {
    ctui_wm_meta_video(record, NULL, 0, 0, 1e7 / frame);
  }

  if (asf.secs > 0 && asf.secs < 1e9) {
    ctui_wm_meta_num(record, META_LENGTH, (long long)(asf.secs + 0.5));
  }

  return !strcmp(record->pub.kind, "audio") && !asf.audio ? -1 : 0;
}
