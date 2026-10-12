/* WAV (RIFF) and AIFF / AIFC (meta.h): the format chunk's numbers, the
 * data's length, RIFF's LIST INFO and AIFF's NAME / AUTH texts, and an
 * ID3v2 tag in a chunk of its own ("id3 ", "ID3 "). AVI (RIFF too): its
 * header list's streams. */
#include "meta.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

/* RIFF INFO's texts */
static const struct {
  const char *id, *tag;
} INFO[] = {{"INAM", "title"}, {"IART", "artist"}, {"IPRD", "album"},
            {"IGNR", "genre"}, {"ICRD", "date"},   {"ITRK", "track"},
            {"IPRT", "track"}};

static void info(META_REC *r, const META_SRC *s, long long p, long long end) {
  unsigned char h[8];
  while (p + 8 <= end && ctui_wm_meta_src_read(s, p, h, 8) == 8) {
    uint32_t n = meta_le32(h + 4);
    long long body = p + 8;
    p = body + n + (n & 1);
    if (body + n > end) {
      break;
    }
    for (size_t i = 0; i < sizeof INFO / sizeof *INFO; i++) {
      if (!memcmp(h, INFO[i].id, 4) && n <= 64 * 1024) {
        unsigned char *b = ctui_wm_meta_src_dup(s, body, n);
        if (b) {
          ctui_wm_meta_tag(r, INFO[i].tag, strlen(INFO[i].tag), b, n);
          free(b);
        }
      }
    }
  }
}

int ctui_wm_meta_wav(META_REC *r, const META_SRC *s) {
  unsigned char h[40];
  if (ctui_wm_meta_src_read(s, 0, h, 12) != 12 || memcmp(h, "RIFF", 4) ||
      memcmp(h + 8, "WAVE", 4)) {
    return -1;
  }
  long long p = 12, end = s->size, data = -1, fact = -1;
  int fmt = 0, ch = 0, rate = 0, bits = 0;
  uint32_t byterate = 0;
  for (int i = 0; i < 1024 && p + 8 <= end; i++) {
    if (ctui_wm_meta_src_read(s, p, h, 8) != 8) {
      break;
    }
    uint32_t n = meta_le32(h + 4);
    long long body = p + 8;
    p = body + n + (n & 1);
    long long cend = body + n < end ? body + n : end;
    if (!memcmp(h, "fmt ", 4) && n >= 16) {
      size_t got = ctui_wm_meta_src_read(s, body, h, n < 40 ? n : 40);
      fmt = (int)meta_le16(h);
      if (fmt == 0xFFFE && got >= 26) {
        fmt = (int)meta_le16(h + 24); /* the extensible one's subformat */
      }
      ch = (int)meta_le16(h + 2);
      rate = (int)meta_le32(h + 4);
      byterate = meta_le32(h + 8);
      bits = (int)meta_le16(h + 14);
    } else if (!memcmp(h, "fact", 4) && n >= 4 &&
               ctui_wm_meta_src_read(s, body, h, 4) == 4) {
      fact = meta_le32(h); /* a compressed one's samples: exact */
    } else if (!memcmp(h, "data", 4)) {
      /* what's there: a recording cut short says more than it has */
      data = n == 0xFFFFFFFF || body + n > end ? end - body : (long long)n;
    } else if (!memcmp(h, "LIST", 4) && n >= 4 &&
               ctui_wm_meta_src_read(s, body, h, 4) == 4 &&
               !memcmp(h, "INFO", 4)) {
      info(r, s, body + 4, cend);
    } else if (!memcmp(h, "id3 ", 4) || !memcmp(h, "ID3 ", 4)) {
      ctui_wm_meta_id3v2(r, s, body, cend, NULL);
    }
  }
  if (!fmt) {
    return -1;
  }
  const char *codec =
      fmt == 1 || fmt == 3      ? "PCM"
      : fmt == 2 || fmt == 0x11 ? "ADPCM"
      : fmt == 0x55             ? "MP3"
      : fmt == 6 || fmt == 7    ? "G.711"
      /* Vorbis in WAV (FL Studio's samples): modes 1-3+ */
      : (fmt >= 0x674F && fmt <= 0x6751) || (fmt >= 0x676F && fmt <= 0x6771)
          ? "Vorbis"
          : NULL;
  int pcm = fmt == 1 || fmt == 3;
  double secs = !pcm && fact > 0 && rate > 0 ? (double)fact / rate
                : data > 0 && byterate       ? (double)data / byterate
                                             : 0;
  ctui_wm_meta_audio(r, codec, rate, ch, pcm ? bits : 0, secs);
  return 0;
}

/* an 80-bit IEEE extended (AIFF's sample rate) */
static double extended(const unsigned char *p) {
  int e = (int)((p[0] & 0x7F) << 8 | p[1]);
  unsigned long long m =
      (unsigned long long)meta_be32(p + 2) << 32 | meta_be32(p + 6);
  if (e == 0 && m == 0) {
    return 0;
  }
  return ldexp((double)m, e - 16383 - 63);
}

int ctui_wm_meta_aiff(META_REC *r, const META_SRC *s) {
  unsigned char h[32];
  if (ctui_wm_meta_src_read(s, 0, h, 12) != 12 || memcmp(h, "FORM", 4) ||
      (memcmp(h + 8, "AIFF", 4) && memcmp(h + 8, "AIFC", 4))) {
    return -1;
  }
  int aifc = h[11] == 'C', got_comm = 0;
  long long p = 12, end = s->size;
  for (int i = 0; i < 1024 && p + 8 <= end; i++) {
    if (ctui_wm_meta_src_read(s, p, h, 8) != 8) {
      break;
    }
    uint32_t n = meta_be32(h + 4);
    long long body = p + 8;
    p = body + n + (n & 1);
    long long cend = body + n < end ? body + n : end;
    if (!memcmp(h, "COMM", 4) && n >= 18 &&
        ctui_wm_meta_src_read(s, body, h, n < 22 ? n : 22) >= 18) {
      int ch = (int)meta_be16(h), bits = (int)meta_be16(h + 6);
      uint32_t frames = meta_be32(h + 2);
      double rate = extended(h + 8);
      const char *codec = "PCM";
      char cc[5] = {0};
      if (aifc && n >= 22) {
        memcpy(cc, h + 18, 4);
        if (memcmp(cc, "NONE", 4) && memcmp(cc, "sowt", 4) &&
            memcmp(cc, "fl32", 4) && memcmp(cc, "fl64", 4) &&
            memcmp(cc, "FL32", 4) && memcmp(cc, "FL64", 4)) {
          codec = cc;
        }
      }
      if (rate < 1 || rate > 1e7) {
        rate = 0;
      }
      /* IMA4 counts packets of 64 samples */
      double samples = (double)frames * (!strcmp(cc, "ima4") ? 64 : 1);
      ctui_wm_meta_audio(r, codec, (int)rate, ch,
                         !strcmp(codec, "PCM") ? bits : 0,
                         rate > 0 ? samples / rate : 0);
      got_comm = 1;
    } else if ((!memcmp(h, "NAME", 4) || !memcmp(h, "AUTH", 4)) &&
               n <= 64 * 1024) {
      unsigned char *b = ctui_wm_meta_src_dup(s, body, n);
      if (b) {
        const char *tag = h[0] == 'N' ? "title" : "artist";
        ctui_wm_meta_tag(r, tag, strlen(tag), b, n);
        free(b);
      }
    } else if (!memcmp(h, "ID3 ", 4) || !memcmp(h, "id3 ", 4)) {
      ctui_wm_meta_id3v2(r, s, body, cend, NULL);
    }
  }
  return got_comm ? 0 : -1;
}

/* AVI's video handlers (strf's compression, else strh's) by their names */
static const struct {
  const char *cc, *codec;
} AVI_CODECS[] = {
    {"H264", "H264"},  {"X264", "H264"},    {"AVC1", "H264"},
    {"HEVC", "HEVC"},  {"H265", "HEVC"},    {"HEV1", "HEVC"},
    {"XVID", "MPEG4"}, {"DIVX", "MPEG4"},   {"DX50", "MPEG4"},
    {"FMP4", "MPEG4"}, {"MP4V", "MPEG4"},   {"DIV3", "MPEG4"},
    {"MP43", "MPEG4"}, {"MP42", "MPEG4"},   {"MJPG", "MJPEG"},
    {"VP80", "VP8"},   {"VP90", "VP9"},     {"AV01", "AV1"},
    {"FFV1", "FFV1"},  {"HFYU", "HuffYUV"}, {"PNG ", "PNG"},
    {"MPG2", "MPEG2"}, {"CVID", "Cinepak"}, {"DVSD", "DV"},
    {"IV50", "Indeo"}, {"IV41", "Indeo"},   {"IV32", "Indeo"},
};

/* what an AVI stream's header and format say: 1 its video, 2 its sound */
typedef struct {
  char type[4], handler[4];
  uint32_t scale, rate, length;
  unsigned char fmt[20]; /* strf's first bytes */
  size_t fmt_n;
} AVI_STREAM;

/* the chunks of LIST strl at [p, end) */
static void avi_strl(const META_SRC *s, long long p, long long end,
                     AVI_STREAM *st) {
  unsigned char h[36];
  memset(st, 0, sizeof *st);
  for (int i = 0; i < 64 && p + 8 <= end; i++) {
    if (ctui_wm_meta_src_read(s, p, h, 8) != 8) {
      break;
    }
    uint32_t n = meta_le32(h + 4);
    long long body = p + 8;
    p = body + n + (n & 1);
    if (!memcmp(h, "strh", 4) && n >= 36 &&
        ctui_wm_meta_src_read(s, body, h, 36) == 36) {
      memcpy(st->type, h, 4);
      memcpy(st->handler, h + 4, 4);
      st->scale = meta_le32(h + 20);
      st->rate = meta_le32(h + 24);
      st->length = meta_le32(h + 32);
    } else if (!memcmp(h, "strf", 4)) {
      st->fmt_n = ctui_wm_meta_src_read(
          s, body, st->fmt, n < sizeof st->fmt ? n : sizeof st->fmt);
    }
  }
}

static void avi_video(META_REC *r, const AVI_STREAM *st, double *secs) {
  char cc[5] = {0};
  /* BITMAPINFOHEADER: its size, width, height (negative: top-down),
   * planes, bits, the compression */
  if (st->fmt_n >= 20) {
    memcpy(cc, st->fmt + 16, 4);
  }
  if (!cc[0] && !cc[1] && !cc[2] && !cc[3]) {
    memcpy(cc, "RGB", 4); /* BI_RGB */
  }
  const char *codec = cc;
  for (size_t i = 0; i < sizeof AVI_CODECS / sizeof *AVI_CODECS; i++) {
    int same = 1;
    for (int k = 0; k < 4 && same; k++) {
      char c = cc[k] >= 'a' && cc[k] <= 'z' ? (char)(cc[k] - 32) : cc[k];
      same = c == AVI_CODECS[i].cc[k];
    }
    if (same) {
      codec = AVI_CODECS[i].codec;
    }
  }
  for (char *c = cc; *c; c++) {
    *c = *c > ' ' && *c < 0x7F ? *c : '\0';
  }
  int32_t h = st->fmt_n >= 12 ? (int32_t)meta_le32(st->fmt + 8) : 0;
  double fps = st->scale ? (double)st->rate / st->scale : 0;
  ctui_wm_meta_video(
      r, codec, st->fmt_n >= 8 ? (long long)(int32_t)meta_le32(st->fmt + 4) : 0,
      h < 0 ? -(long long)h : h, fps);
  if (fps > 0) {
    *secs = st->length / fps;
  }
}

static void avi_audio(META_REC *r, const AVI_STREAM *st) {
  if (st->fmt_n < 16) {
    return;
  }
  /* WAVEFORMATEX */
  int fmt = (int)meta_le16(st->fmt);
  const char *codec = fmt == 1 || fmt == 3           ? "PCM"
                      : fmt == 2 || fmt == 0x11      ? "ADPCM"
                      : fmt == 0x55                  ? "MP3"
                      : fmt == 0x50                  ? "MP2"
                      : fmt == 0xFF || fmt == 0x1610 ? "AAC"
                      : fmt == 0x2000                ? "AC-3"
                      : fmt == 0x2001                ? "DTS"
                      : fmt == 0x161 || fmt == 0x162 ? "WMA"
                                                     : NULL;
  int pcm = fmt == 1 || fmt == 3;
  ctui_wm_meta_audio(r, codec, (int)meta_le32(st->fmt + 4),
                     (int)meta_le16(st->fmt + 2),
                     pcm ? (int)meta_le16(st->fmt + 14) : 0, 0);
}

int ctui_wm_meta_avi(META_REC *r, const META_SRC *s) {
  unsigned char h[12];
  if (ctui_wm_meta_src_read(s, 0, h, 12) != 12 || memcmp(h, "RIFF", 4) ||
      memcmp(h + 8, "AVI ", 4)) {
    return -1;
  }
  /* RIFF AVI: LIST hdrl first, its LIST strl a stream each */
  long long p = 12, end = s->size;
  int video = 0, audio = 0;
  double secs = 0;
  for (int i = 0; i < 16 && p + 12 <= end; i++) {
    if (ctui_wm_meta_src_read(s, p, h, 12) != 12) {
      break;
    }
    uint32_t n = meta_le32(h + 4);
    long long body = p + 8, cend = body + n < end ? body + n : end;
    p = body + n + (n & 1);
    if (memcmp(h, "LIST", 4) || memcmp(h + 8, "hdrl", 4)) {
      if (!memcmp(h, "LIST", 4) && !memcmp(h + 8, "INFO", 4)) {
        info(r, s, body + 4, cend);
      }
      continue;
    }
    for (long long q = body + 4; q + 12 <= cend;) {
      if (ctui_wm_meta_src_read(s, q, h, 12) != 12) {
        break;
      }
      uint32_t k = meta_le32(h + 4);
      long long kb = q + 8, kend = kb + k < cend ? kb + k : cend;
      q = kb + k + (k & 1);
      AVI_STREAM st;
      if (memcmp(h, "LIST", 4) || memcmp(h + 8, "strl", 4)) {
        continue;
      }
      avi_strl(s, kb + 4, kend, &st);
      if (!memcmp(st.type, "vids", 4) && !video) {
        video = 1;
        avi_video(r, &st, &secs);
      } else if (!memcmp(st.type, "auds", 4) && !audio) {
        audio = 1;
        avi_audio(r, &st);
      }
    }
  }
  if (!video && !audio) {
    return -1;
  }
  if (secs > 0 && secs < 1e9) {
    ctui_wm_meta_num(r, META_LENGTH, (long long)(secs + 0.5));
  }
  return 0;
}
