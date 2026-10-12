/* Matroska and WebM (meta.h): the segment's Info (length, title), its
 * first video and audio tracks, its global tags and a cover among its
 * attachments. EBML elements are read one header at a time; clusters (the
 * media) are stepped over by their size, or found past through the
 * SeekHead when the tags and attachments sit after them (ffmpeg's and
 * mkvmerge's tags do). */
#include "meta.h"

#include <stdlib.h>
#include <string.h>
#include <strings.h>

#define ID_EBML 0x1A45DFA3u
#define ID_DOCTYPE 0x4282u
#define ID_SEGMENT 0x18538067u
#define ID_SEEKHEAD 0x114D9B74u
#define ID_SEEK 0x4DBBu
#define ID_SEEKID 0x53ABu
#define ID_SEEKPOS 0x53ACu
#define ID_INFO 0x1549A966u
#define ID_SCALE 0x2AD7B1u
#define ID_DURATION 0x4489u
#define ID_TITLE 0x7BA9u
#define ID_TRACKS 0x1654AE6Bu
#define ID_TRACK 0xAEu
#define ID_TRACKTYPE 0x83u
#define ID_CODEC 0x86u
#define ID_DEFDUR 0x23E383u
#define ID_VIDEO 0xE0u
#define ID_WIDTH 0xB0u
#define ID_HEIGHT 0xBAu
#define ID_AUDIO 0xE1u
#define ID_RATE 0xB5u
#define ID_OUTRATE 0x78B5u
#define ID_CHANNELS 0x9Fu
#define ID_DEPTH 0x6264u
#define ID_TAGS 0x1254C367u
#define ID_TAG 0x7373u
#define ID_TARGETS 0x63C0u
#define ID_TARGETTYPE 0x68CAu
#define ID_TAGTRACK 0x63C5u
#define ID_SIMPLETAG 0x67C8u
#define ID_TAGNAME 0x45A3u
#define ID_TAGSTRING 0x4487u
#define ID_ATTACHMENTS 0x1941A469u
#define ID_FILE 0x61A7u
#define ID_FILENAME 0x466Eu
#define ID_FILEMIME 0x4660u
#define ID_FILEDATA 0x465Cu
#define ID_CLUSTER 0x1F43B675u

typedef struct {
  uint32_t id;
  long long body, end;
  int unknown; /* a live stream's size: up to its parent's end */
} EL;

/* a variable-length integer at p (n bytes there): its length, 0 if bad.
 * id: the marker bit kept (EBML IDs are written with it) */
static int vint(const unsigned char *p, size_t n, int id,
                unsigned long long *v) {
  if (!n || !p[0]) {
    return 0;
  }
  int len = 1;
  while (!(p[0] & (0x80 >> (len - 1)))) {
    len++;
  }
  if ((size_t)len > n || (id && len > 4)) {
    return 0;
  }
  unsigned long long x = id ? p[0] : p[0] & (0xFFu >> len);
  for (int i = 1; i < len; i++) {
    x = x << 8 | p[i];
  }
  *v = x;
  return len;
}

/* the element at *at within [.., limit) into *e, *at past it: 0, or -1 */
static int el_next(const META_SRC *s, long long *at, long long limit, EL *e) {
  unsigned char h[12] = {0};
  size_t n = *at < limit ? ctui_wm_meta_src_read(s, *at, h, sizeof h) : 0;
  if ((long long)n > limit - *at) {
    n = (size_t)(limit - *at);
  }
  unsigned long long id, size;
  int a = vint(h, n, 1, &id), b = a ? vint(h + a, n - (size_t)a, 0, &size) : 0;
  if (!a || !b) {
    return -1;
  }
  e->id = (uint32_t)id;
  e->body = *at + a + b;
  /* all ones: unknown */
  e->unknown = size == (1ULL << (7 * b)) - 1;
  e->end = e->unknown || size > (unsigned long long)(limit - e->body)
               ? limit
               : e->body + (long long)size;
  *at = e->end;
  return 0;
}

static unsigned long long el_uint(const META_SRC *s, const EL *e) {
  unsigned char b[8];
  long long len = e->end - e->body;
  size_t n = ctui_wm_meta_src_read(s, e->body, b, len > 8 ? 8 : (size_t)len);
  unsigned long long v = 0;
  for (size_t i = 0; i < n; i++) {
    v = v << 8 | b[i];
  }
  return v;
}

static double el_float(const META_SRC *s, const EL *e) {
  unsigned char b[8];
  long long len = e->end - e->body;
  if (len == 4 && ctui_wm_meta_src_read(s, e->body, b, 4) == 4) {
    uint32_t u = meta_be32(b);
    float f;
    memcpy(&f, &u, sizeof f);
    return f;
  }
  if (len == 8 && ctui_wm_meta_src_read(s, e->body, b, 8) == 8) {
    uint64_t u = (uint64_t)meta_be32(b) << 32 | meta_be32(b + 4);
    double d;
    memcpy(&d, &u, sizeof d);
    return d;
  }
  return 0;
}

/* the element's bytes as a string (cap bytes at most, NUL-terminated) */
static void el_str(const META_SRC *s, const EL *e, char *out, size_t cap) {
  long long len = e->end - e->body;
  size_t n = len < (long long)cap - 1 ? (size_t)len : cap - 1;
  n = ctui_wm_meta_src_read(s, e->body, out, n);
  out[n] = '\0';
}

typedef struct {
  double scale, duration; /* Info's: ns a tick, ticks */
  double track_secs;      /* a track's DURATION tag, without Info's */
  int video, audio;       /* the first of each taken */
  int need_audio;
  long long seg;     /* where the segment's children start */
  long long seek[4]; /* Info, Tracks, Tags, Attachments: -1 none */
  int done[4];
} MKV;

enum { S_INFO, S_TRACKS, S_TAGS, S_ATTACH };

static void info(MKV *m, META_REC *r, const META_SRC *s, const EL *in) {
  EL e;
  long long at = in->body;
  for (int i = 0; i < 256 && el_next(s, &at, in->end, &e) == 0; i++) {
    if (e.id == ID_SCALE) {
      unsigned long long v = el_uint(s, &e);
      m->scale = v ? (double)v : m->scale;
    } else if (e.id == ID_DURATION) {
      m->duration = el_float(s, &e);
    } else if (e.id == ID_TITLE) {
      char t[1024];
      el_str(s, &e, t, sizeof t);
      ctui_wm_meta_text_once(r, META_TITLE, t, strlen(t));
    }
  }
}

static const struct {
  const char *id, *name;
} CODECS[] = {
    {"V_MPEG4/ISO/AVC", "H264"},
    {"V_MPEGH/ISO/HEVC", "HEVC"},
    {"V_AV1", "AV1"},
    {"V_VP9", "VP9"},
    {"V_VP8", "VP8"},
    {"V_MPEG4/ISO/", "MPEG4"},
    {"V_MPEG2", "MPEG2"},
    {"V_MPEG1", "MPEG1"},
    {"V_THEORA", "Theora"},
    {"V_PRORES", "ProRes"},
    {"V_MJPEG", "MJPEG"},
    {"V_FFV1", "FFV1"},
    {"V_MS/VFW/FOURCC", "VfW"},
    {"V_REAL/", "Real"},
    {"A_OPUS", "Opus"},
    {"A_VORBIS", "Vorbis"},
    {"A_AAC", "AAC"},
    {"A_FLAC", "FLAC"},
    {"A_MPEG/L3", "MP3"},
    {"A_MPEG/L2", "MP2"},
    {"A_AC3", "AC-3"},
    {"A_EAC3", "E-AC-3"},
    {"A_DTS", "DTS"},
    {"A_TRUEHD", "TrueHD"},
    {"A_PCM/", "PCM"},
    {"A_ALAC", "ALAC"},
    {"A_WAVPACK4", "WavPack"},
    {"A_TTA1", "TTA"},
    {"A_MS/ACM", "ACM"},
};

/* a codec ID's name: its prefix's in CODECS, else the ID less its V_/A_ */
static const char *codec_name(const char *id) {
  for (size_t i = 0; i < sizeof CODECS / sizeof *CODECS; i++) {
    size_t n = strlen(CODECS[i].id);
    if (!strncmp(id, CODECS[i].id, n) &&
        (CODECS[i].id[n - 1] == '/' || !id[n] || id[n] == '/')) {
      return CODECS[i].name;
    }
  }
  return id[0] && id[1] == '_' ? id + 2 : id;
}

static void track(MKV *m, META_REC *r, const META_SRC *s, const EL *t) {
  EL e, k;
  long long at = t->body;
  unsigned long long type = 0, defdur = 0, w = 0, h = 0, ch = 0, bits = 0;
  double rate = 0, outrate = 0;
  char codec[64] = "";
  for (int i = 0; i < 256 && el_next(s, &at, t->end, &e) == 0; i++) {
    if (e.id == ID_TRACKTYPE) {
      type = el_uint(s, &e);
    } else if (e.id == ID_CODEC) {
      el_str(s, &e, codec, sizeof codec);
    } else if (e.id == ID_DEFDUR) {
      defdur = el_uint(s, &e);
    } else if (e.id == ID_VIDEO || e.id == ID_AUDIO) {
      long long a = e.body;
      for (int j = 0; j < 64 && el_next(s, &a, e.end, &k) == 0; j++) {
        if (k.id == ID_WIDTH) {
          w = el_uint(s, &k);
        } else if (k.id == ID_HEIGHT) {
          h = el_uint(s, &k);
        } else if (k.id == ID_RATE) {
          rate = el_float(s, &k);
        } else if (k.id == ID_OUTRATE) {
          outrate = el_float(s, &k);
        } else if (k.id == ID_CHANNELS) {
          ch = el_uint(s, &k);
        } else if (k.id == ID_DEPTH) {
          bits = el_uint(s, &k);
        }
      }
    }
  }
  const char *name = codec_name(codec);
  if (type == 1 && !m->video) {
    m->video = 1;
    ctui_wm_meta_video(r, name, (long long)w, (long long)h,
                       defdur ? 1e9 / (double)defdur : 0);
  } else if (type == 2 && !m->audio) {
    m->audio = 1;
    /* HE-AAC's and Vorbis' rate as played (SBR doubles the core's) */
    double hz = outrate > rate ? outrate : rate;
    int lossless = !strcmp(name, "FLAC") || !strcmp(name, "PCM") ||
                   !strcmp(name, "ALAC") || !strcmp(name, "WavPack") ||
                   !strcmp(name, "TTA") || !strcmp(name, "TrueHD");
    ctui_wm_meta_audio(r, name, hz > 0 && hz < 1e7 ? (int)(hz + 0.5) : 0,
                       ch < 256 ? (int)ch : 0,
                       lossless && bits < 256 ? (int)bits : 0, 0);
  }
}

static void tracks(MKV *m, META_REC *r, const META_SRC *s, const EL *in) {
  EL e;
  long long at = in->body;
  for (int i = 0; i < 1024 && el_next(s, &at, in->end, &e) == 0; i++) {
    if (e.id == ID_TRACK) {
      track(m, r, s, &e);
    }
  }
}

/* "01:02:03.500000000" (a track's DURATION tag, ffmpeg's) in seconds */
static double hms(const char *t) {
  double v = 0, part = 0, frac = 0;
  int colons = 0;
  for (; *t; t++) {
    if (*t >= '0' && *t <= '9') {
      if (frac > 0) {
        part += (*t - '0') * frac;
        frac /= 10;
      } else {
        part = part * 10 + (*t - '0');
      }
    } else if (*t == ':' && colons < 2) {
      v = (v + part) * 60;
      part = 0;
      colons++;
    } else if (*t == '.' && frac == 0) {
      frac = 0.1;
    } else {
      return 0;
    }
  }
  return v + part;
}

/* one SimpleTag (its nested ones aren't fields); album: its Tag targets an
 * album (TargetTypeValue 50 or more), where TITLE is the album's name */
static void simple_tag(MKV *m, META_REC *r, const META_SRC *s, const EL *st,
                       int album, int for_track) {
  EL e;
  long long at = st->body;
  char name[64] = "", val[1024] = "";
  int has_val = 0;
  for (int i = 0; i < 64 && el_next(s, &at, st->end, &e) == 0; i++) {
    if (e.id == ID_TAGNAME) {
      el_str(s, &e, name, sizeof name);
    } else if (e.id == ID_TAGSTRING) {
      el_str(s, &e, val, sizeof val);
      has_val = 1;
    }
  }
  if (!has_val) {
    return;
  }
  if (for_track) { /* a track's tags: only its length is of use */
    if (!strcasecmp(name, "DURATION") && m->track_secs <= 0) {
      m->track_secs = hms(val);
    }
    return;
  }
  if (album && !strcasecmp(name, "TITLE")) {
    ctui_wm_meta_text_once(r, META_ALBUM, val, strlen(val));
  } else if (album && !strcasecmp(name, "ARTIST")) {
    ctui_wm_meta_text_once(r, META_ALBUMARTIST, val, strlen(val));
  } else if (!strcasecmp(name, "DATE_RELEASED") ||
             !strcasecmp(name, "DATE_RECORDED")) {
    ctui_wm_meta_text_once(r, META_DATE, val, strlen(val));
  } else if (!strcasecmp(name, "PART_NUMBER")) {
    ctui_wm_meta_tag(r, "track", 5, val, strlen(val));
  } else {
    ctui_wm_meta_tag(r, name, strlen(name), val, strlen(val));
  }
}

static void tags(MKV *m, META_REC *r, const META_SRC *s, const EL *in) {
  EL tag, e, k;
  long long at = in->body;
  for (int i = 0; i < 1024 && el_next(s, &at, in->end, &tag) == 0; i++) {
    if (tag.id != ID_TAG) {
      continue;
    }
    int album = 0, for_track = 0;
    long long a = tag.body;
    for (int j = 0; j < 1024 && el_next(s, &a, tag.end, &e) == 0; j++) {
      if (e.id == ID_TARGETS) {
        long long b = e.body;
        for (int q = 0; q < 16 && el_next(s, &b, e.end, &k) == 0; q++) {
          if (k.id == ID_TARGETTYPE) {
            album = el_uint(s, &k) >= 50;
          } else if (k.id == ID_TAGTRACK && el_uint(s, &k)) {
            for_track = 1;
          }
        }
      } else if (e.id == ID_SIMPLETAG) {
        simple_tag(m, r, s, &e, album, for_track);
      }
    }
  }
}

/* an attached picture: cover.jpg (Matroska's names) a front cover, any
 * other image a cover too, of lower rank; fonts and the rest aren't */
static void attachments(META_REC *r, const META_SRC *s, const EL *in) {
  EL f, e;
  long long at = in->body;
  for (int i = 0; i < 256 && el_next(s, &at, in->end, &f) == 0; i++) {
    if (f.id != ID_FILE) {
      continue;
    }
    char name[256] = "", mime[64] = "";
    EL data = {0, 0, 0, 0};
    long long a = f.body;
    for (int j = 0; j < 16 && el_next(s, &a, f.end, &e) == 0; j++) {
      if (e.id == ID_FILENAME) {
        el_str(s, &e, name, sizeof name);
      } else if (e.id == ID_FILEMIME) {
        el_str(s, &e, mime, sizeof mime);
      } else if (e.id == ID_FILEDATA) {
        data = e;
      }
    }
    if (strncmp(mime, "image/", 6) || data.end <= data.body) {
      continue;
    }
    int rank = !strncasecmp(name, "cover.", 6) ? 2 : 1;
    unsigned char *b = NULL;
    size_t n = (size_t)(data.end - data.body);
    if ((r->flags & CTUI_WM_META_COVER) && rank > r->cover_rank &&
        data.end - data.body <= META_COVER_MAX) {
      b = ctui_wm_meta_src_dup(s, data.body, n);
    }
    ctui_wm_meta_picture(r, rank, b, b ? n : 0, mime);
  }
}

/* a top-level element: 1 if it's one of the four, handled */
static int top(MKV *m, META_REC *r, const META_SRC *s, const EL *e) {
  int k = e->id == ID_INFO          ? S_INFO
          : e->id == ID_TRACKS      ? S_TRACKS
          : e->id == ID_TAGS        ? S_TAGS
          : e->id == ID_ATTACHMENTS ? S_ATTACH
                                    : -1;
  if (k < 0 || (m->done[k] && k != S_TAGS)) {
    return 0;
  }
  m->done[k] = 1;
  if (k == S_INFO) {
    info(m, r, s, e);
  } else if (k == S_TRACKS) {
    tracks(m, r, s, e);
  } else if (k == S_TAGS) {
    tags(m, r, s, e);
  } else {
    attachments(r, s, e);
  }
  return 1;
}

static void seekhead(MKV *m, const META_SRC *s, const EL *in) {
  EL sk, e;
  long long at = in->body;
  for (int i = 0; i < 256 && el_next(s, &at, in->end, &sk) == 0; i++) {
    if (sk.id != ID_SEEK) {
      continue;
    }
    unsigned long long id = 0, pos = 0;
    int has_pos = 0;
    long long a = sk.body;
    for (int j = 0; j < 8 && el_next(s, &a, sk.end, &e) == 0; j++) {
      if (e.id == ID_SEEKID) {
        id = el_uint(s, &e);
      } else if (e.id == ID_SEEKPOS) {
        pos = el_uint(s, &e);
        has_pos = 1;
      }
    }
    int k = id == ID_INFO          ? S_INFO
            : id == ID_TRACKS      ? S_TRACKS
            : id == ID_TAGS        ? S_TAGS
            : id == ID_ATTACHMENTS ? S_ATTACH
                                   : -1;
    if (k >= 0 && has_pos && m->seek[k] < 0 &&
        pos < (unsigned long long)s->size) {
      m->seek[k] = m->seg + (long long)pos;
    }
  }
}

int ctui_wm_meta_mkv(META_REC *r, const META_SRC *s) {
  EL e, seg = {0, 0, 0, 0};
  long long at = 0;
  char doctype[16] = "";
  if (el_next(s, &at, s->size, &e) != 0 || e.id != ID_EBML) {
    return -1;
  }
  long long a = e.body;
  EL d;
  for (int i = 0; i < 16 && el_next(s, &a, e.end, &d) == 0; i++) {
    if (d.id == ID_DOCTYPE) {
      el_str(s, &d, doctype, sizeof doctype);
    }
  }
  if (strcmp(doctype, "matroska") && strcmp(doctype, "webm")) {
    return -1;
  }
  for (int i = 0;
       i < 16 && el_next(s, &at, s->size, &seg) == 0 && seg.id != ID_SEGMENT;
       i++) {
  }
  if (seg.id != ID_SEGMENT) {
    return -1;
  }
  MKV m = {.scale = 1e6, .seg = seg.body, .seek = {-1, -1, -1, -1}};
  m.need_audio = !strcmp(r->pub.kind, "audio");
  /* the segment's children in order, up to the first cluster when the
   * SeekHead says where the rest are (else stepping over them all) */
  at = seg.body;
  int seen_seekhead = 0;
  for (int i = 0; i < 1 << 17 && el_next(s, &at, seg.end, &e) == 0; i++) {
    if (e.id == ID_SEEKHEAD) {
      seekhead(&m, s, &e);
      seen_seekhead = 1;
    } else if (e.id == ID_CLUSTER && (e.unknown || seen_seekhead)) {
      break;
    } else {
      top(&m, r, s, &e);
    }
  }
  for (int k = 0; k < 4; k++) {
    long long p = m.seek[k];
    if (!m.done[k] && p >= 0 && el_next(s, &p, seg.end, &e) == 0) {
      top(&m, r, s, &e);
    }
  }
  if (!m.done[S_TRACKS] || (m.need_audio ? !m.audio : !m.video && !m.audio)) {
    return -1;
  }
  double secs = m.duration > 0 ? m.duration * m.scale / 1e9 : m.track_secs;
  if (secs > 0 && secs < 1e9) {
    ctui_wm_meta_num(r, META_LENGTH, (long long)(secs + 0.5));
  }
  return 0;
}
