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

/* a variable-length integer at `bytes` (`text_len` bytes there): its length,
 * 0 if bad. id: the marker bit kept (EBML IDs are written with it) */
static int vint(const unsigned char *bytes, size_t text_len, int id,
                unsigned long long *value_out) {
  if (!text_len || !bytes[0]) {
    return 0;
  }

  int len = 1;
  while (!(bytes[0] & (0x80 >> (len - 1)))) {
    len++;
  }

  if ((size_t)len > text_len || (id && len > 4)) {
    return 0;
  }

  unsigned long long x = id ? bytes[0] : bytes[0] & (0xFFu >> len);
  for (int i = 1; i < len; i++) {
    x = x << 8 | bytes[i];
  }

  *value_out = x;
  return len;
}

/* the element at *at within [.., limit) into *elem, *at past it: 0, or -1 */
static int el_next(const META_SRC *source, long long *at, long long limit,
                   EL *elem) {
  unsigned char h[12] = {0};
  size_t got =
      *at < limit ? ctui_wm_meta_src_read(source, *at, h, sizeof h) : 0;

  if ((long long)got > limit - *at) {
    got = (size_t)(limit - *at);
  }

  unsigned long long id;
  unsigned long long size;
  int id_len = vint(h, got, 1, &id);
  int size_len = id_len ? vint(h + id_len, got - (size_t)id_len, 0, &size) : 0;

  if (!id_len || !size_len) {
    return -1;
  }

  elem->id = (uint32_t)id;
  elem->body = *at + id_len + size_len;
  /* all ones: unknown */
  elem->unknown = size == (1ULL << (7 * size_len)) - 1;
  elem->end = elem->unknown || size > (unsigned long long)(limit - elem->body)
                  ? limit
                  : elem->body + (long long)size;
  *at = elem->end;

  return 0;
}

static unsigned long long el_uint(const META_SRC *source, const EL *elem) {
  unsigned char bytes[8];
  long long len = elem->end - elem->body;
  size_t got = ctui_wm_meta_src_read(source, elem->body, bytes,
                                     len > 8 ? 8 : (size_t)len);
  unsigned long long value = 0;

  for (size_t i = 0; i < got; i++) {
    value = value << 8 | bytes[i];
  }

  return value;
}

static double el_float(const META_SRC *source, const EL *elem) {
  unsigned char bytes[8];
  long long len = elem->end - elem->body;

  if (len == 4 && ctui_wm_meta_src_read(source, elem->body, bytes, 4) == 4) {
    uint32_t raw = meta_be32(bytes);
    float frac;
    memcpy(&frac, &raw, sizeof frac);

    return frac;
  }

  if (len == 8 && ctui_wm_meta_src_read(source, elem->body, bytes, 8) == 8) {
    uint64_t raw = (uint64_t)meta_be32(bytes) << 32 | meta_be32(bytes + 4);
    double number;
    memcpy(&number, &raw, sizeof number);

    return number;
  }

  return 0;
}

/* the element's bytes as a string (cap bytes at most, NUL-terminated) */
static void el_str(const META_SRC *source, const EL *elem, char *out,
                   size_t cap) {
  long long len = elem->end - elem->body;
  size_t size = len < (long long)cap - 1 ? (size_t)len : cap - 1;

  size = ctui_wm_meta_src_read(source, elem->body, out, size);
  out[size] = '\0';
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

static void info(MKV *mkv, META_REC *record, const META_SRC *source,
                 const EL *in) {
  EL elem;
  long long at = in->body;

  for (int i = 0; i < 256 && el_next(source, &at, in->end, &elem) == 0; i++) {
    if (elem.id == ID_SCALE) {
      unsigned long long value = el_uint(source, &elem);
      mkv->scale = value ? (double)value : mkv->scale;
    }

    else if (elem.id == ID_DURATION) {
      mkv->duration = el_float(source, &elem);
    }

    else if (elem.id == ID_TITLE) {
      char text[1024];
      el_str(source, &elem, text, sizeof text);
      ctui_wm_meta_text_once(record, META_TITLE, text, strlen(text));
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
    size_t len = strlen(CODECS[i].id);
    if (!strncmp(id, CODECS[i].id, len) &&
        (CODECS[i].id[len - 1] == '/' || !id[len] || id[len] == '/')) {
      return CODECS[i].name;
    }
  }

  return id[0] && id[1] == '_' ? id + 2 : id;
}

static void track(MKV *mkv, META_REC *record, const META_SRC *source,
                  const EL *elem) {
  EL kid;
  EL sub_kid;
  long long at = elem->body;
  unsigned long long type = 0;
  unsigned long long defdur = 0;
  unsigned long long w = 0;
  unsigned long long h = 0;
  unsigned long long ch = 0;
  unsigned long long bits = 0;
  double rate = 0;
  double outrate = 0;
  char codec[64] = "";

  for (int i = 0; i < 256 && el_next(source, &at, elem->end, &kid) == 0; i++) {
    if (kid.id == ID_TRACKTYPE) {
      type = el_uint(source, &kid);
    }

    else if (kid.id == ID_CODEC) {
      el_str(source, &kid, codec, sizeof codec);
    }

    else if (kid.id == ID_DEFDUR) {
      defdur = el_uint(source, &kid);
    }

    else if (kid.id == ID_VIDEO || kid.id == ID_AUDIO) {
      long long kid_at = kid.body;
      for (int j = 0;
           j < 64 && el_next(source, &kid_at, kid.end, &sub_kid) == 0; j++) {
        if (sub_kid.id == ID_WIDTH) {
          w = el_uint(source, &sub_kid);
        }

        else if (sub_kid.id == ID_HEIGHT) {
          h = el_uint(source, &sub_kid);
        }

        else if (sub_kid.id == ID_RATE) {
          rate = el_float(source, &sub_kid);
        }

        else if (sub_kid.id == ID_OUTRATE) {
          outrate = el_float(source, &sub_kid);
        }

        else if (sub_kid.id == ID_CHANNELS) {
          ch = el_uint(source, &sub_kid);
        }

        else if (sub_kid.id == ID_DEPTH) {
          bits = el_uint(source, &sub_kid);
        }
      }
    }
  }

  const char *name = codec_name(codec);
  if (type == 1 && !mkv->video) {
    mkv->video = 1;
    ctui_wm_meta_video(record, name, (long long)w, (long long)h,
                       defdur ? 1e9 / (double)defdur : 0);
  }

  else if (type == 2 && !mkv->audio) {
    mkv->audio = 1;
    /* HE-AAC's and Vorbis' rate as played (SBR doubles the core's) */
    double hz = outrate > rate ? outrate : rate;
    int lossless = !strcmp(name, "FLAC") || !strcmp(name, "PCM") ||
                   !strcmp(name, "ALAC") || !strcmp(name, "WavPack") ||
                   !strcmp(name, "TTA") || !strcmp(name, "TrueHD");

    ctui_wm_meta_audio(record, name, hz > 0 && hz < 1e7 ? (int)(hz + 0.5) : 0,
                       ch < 256 ? (int)ch : 0,
                       lossless && bits < 256 ? (int)bits : 0, 0);
  }
}

static void tracks(MKV *mkv, META_REC *record, const META_SRC *source,
                   const EL *in) {
  EL elem;
  long long at = in->body;

  for (int i = 0; i < 1024 && el_next(source, &at, in->end, &elem) == 0; i++) {
    if (elem.id == ID_TRACK) {
      track(mkv, record, source, &elem);
    }
  }
}

/* "01:02:03.500000000" (a track's DURATION tag, ffmpeg's) in seconds */
static double hms(const char *text) {
  double value = 0;
  double part = 0;
  double frac = 0;
  int colons = 0;

  for (; *text; text++) {
    if (*text >= '0' && *text <= '9') {
      if (frac > 0) {
        part += (*text - '0') * frac;
        frac /= 10;
      }

      else {
        part = part * 10 + (*text - '0');
      }
    }

    else if (*text == ':' && colons < 2) {
      value = (value + part) * 60;
      part = 0;
      colons++;
    }

    else if (*text == '.' && frac == 0) {
      frac = 0.1;
    }

    else {
      return 0;
    }
  }

  return value + part;
}

/* one SimpleTag (its nested ones aren't fields); album: its Tag targets an
 * album (TargetTypeValue 50 or more), where TITLE is the album's name */
static void simple_tag(MKV *mkv, META_REC *record, const META_SRC *source,
                       const EL *st, int album, int for_track) {
  EL elem;
  long long at = st->body;
  char name[64] = "";
  char val[1024] = "";
  int has_val = 0;

  for (int i = 0; i < 64 && el_next(source, &at, st->end, &elem) == 0; i++) {
    if (elem.id == ID_TAGNAME) {
      el_str(source, &elem, name, sizeof name);
    }

    else if (elem.id == ID_TAGSTRING) {
      el_str(source, &elem, val, sizeof val);
      has_val = 1;
    }
  }

  if (!has_val) {
    return;
  }

  if (for_track) {
    /* a track's tags: only its length is of use */
    if (!strcasecmp(name, "DURATION") && mkv->track_secs <= 0) {
      mkv->track_secs = hms(val);
    }

    return;
  }

  if (album && !strcasecmp(name, "TITLE")) {
    ctui_wm_meta_text_once(record, META_ALBUM, val, strlen(val));
  }

  else if (album && !strcasecmp(name, "ARTIST")) {
    ctui_wm_meta_text_once(record, META_ALBUMARTIST, val, strlen(val));
  }

  else if (!strcasecmp(name, "DATE_RELEASED") ||
           !strcasecmp(name, "DATE_RECORDED")) {
    ctui_wm_meta_text_once(record, META_DATE, val, strlen(val));
  }

  else if (!strcasecmp(name, "PART_NUMBER")) {
    ctui_wm_meta_tag(record, "track", 5, val, strlen(val));
  }

  else {
    ctui_wm_meta_tag(record, name, strlen(name), val, strlen(val));
  }
}

static void tags(MKV *mkv, META_REC *record, const META_SRC *source,
                 const EL *in) {
  EL tag;
  EL elem;
  EL kid;
  long long at = in->body;

  for (int i = 0; i < 1024 && el_next(source, &at, in->end, &tag) == 0; i++) {
    if (tag.id != ID_TAG) {
      continue;
    }

    int album = 0;
    int for_track = 0;
    long long simple_at = tag.body;

    for (int j = 0;
         j < 1024 && el_next(source, &simple_at, tag.end, &elem) == 0; j++) {
      if (elem.id == ID_TARGETS) {
        long long part_at = elem.body;
        for (int tag_at = 0;
             tag_at < 16 && el_next(source, &part_at, elem.end, &kid) == 0;
             tag_at++) {
          if (kid.id == ID_TARGETTYPE) {
            album = el_uint(source, &kid) >= 50;
          }

          else if (kid.id == ID_TAGTRACK && el_uint(source, &kid)) {
            for_track = 1;
          }
        }
      }

      else if (elem.id == ID_SIMPLETAG) {
        simple_tag(mkv, record, source, &elem, album, for_track);
      }
    }
  }
}

/* an attached picture: cover.jpg (Matroska's names) a front cover, any
 * other image a cover too, of lower rank; fonts and the rest aren't */
static void attachments(META_REC *record, const META_SRC *source,
                        const EL *in) {
  EL elem;
  EL kid;
  long long at = in->body;

  for (int i = 0; i < 256 && el_next(source, &at, in->end, &elem) == 0; i++) {
    if (elem.id != ID_FILE) {
      continue;
    }

    char name[256] = "";
    char mime[64] = "";
    EL data = {0, 0, 0, 0};
    long long kid_at = elem.body;

    for (int j = 0; j < 16 && el_next(source, &kid_at, elem.end, &kid) == 0;
         j++) {
      if (kid.id == ID_FILENAME) {
        el_str(source, &kid, name, sizeof name);
      }

      else if (kid.id == ID_FILEMIME) {
        el_str(source, &kid, mime, sizeof mime);
      }

      else if (kid.id == ID_FILEDATA) {
        data = kid;
      }
    }

    if (strncmp(mime, "image/", 6) || data.end <= data.body) {
      continue;
    }

    int rank = !strncasecmp(name, "cover.", 6) ? 2 : 1;
    unsigned char *picture = NULL;
    size_t len = (size_t)(data.end - data.body);

    if ((record->flags & CTUI_WM_META_COVER) && rank > record->cover_rank &&
        data.end - data.body <= META_COVER_MAX) {
      picture = ctui_wm_meta_src_dup(source, data.body, len);
    }

    ctui_wm_meta_picture(record, rank, picture, picture ? len : 0, mime);
  }
}

/* a top-level element: 1 if it's one of the four, handled */
static int top(MKV *mkv, META_REC *record, const META_SRC *source,
               const EL *elem) {
  int slot = elem->id == ID_INFO          ? S_INFO
             : elem->id == ID_TRACKS      ? S_TRACKS
             : elem->id == ID_TAGS        ? S_TAGS
             : elem->id == ID_ATTACHMENTS ? S_ATTACH
                                          : -1;
  if (slot < 0 || (mkv->done[slot] && slot != S_TAGS)) {
    return 0;
  }

  mkv->done[slot] = 1;
  if (slot == S_INFO) {
    info(mkv, record, source, elem);
  }

  else if (slot == S_TRACKS) {
    tracks(mkv, record, source, elem);
  }

  else if (slot == S_TAGS) {
    tags(mkv, record, source, elem);
  }

  else {
    attachments(record, source, elem);
  }

  return 1;
}

static void seekhead(MKV *mkv, const META_SRC *source, const EL *in) {
  EL elem;
  EL kid;
  long long at = in->body;

  for (int i = 0; i < 256 && el_next(source, &at, in->end, &elem) == 0; i++) {
    if (elem.id != ID_SEEK) {
      continue;
    }

    unsigned long long id = 0;
    unsigned long long pos = 0;
    int has_pos = 0;
    long long kid_at = elem.body;

    for (int j = 0; j < 8 && el_next(source, &kid_at, elem.end, &kid) == 0;
         j++) {
      if (kid.id == ID_SEEKID) {
        id = el_uint(source, &kid);
      }

      else if (kid.id == ID_SEEKPOS) {
        pos = el_uint(source, &kid);
        has_pos = 1;
      }
    }

    int slot = id == ID_INFO          ? S_INFO
               : id == ID_TRACKS      ? S_TRACKS
               : id == ID_TAGS        ? S_TAGS
               : id == ID_ATTACHMENTS ? S_ATTACH
                                      : -1;
    if (slot >= 0 && has_pos && mkv->seek[slot] < 0 &&
        pos < (unsigned long long)source->size) {
      mkv->seek[slot] = mkv->seg + (long long)pos;
    }
  }
}

int ctui_wm_meta_mkv(META_REC *record, const META_SRC *source) {
  EL elem;
  EL seg = {0, 0, 0, 0};
  long long at = 0;
  char doctype[16] = "";

  if (el_next(source, &at, source->size, &elem) != 0 || elem.id != ID_EBML) {
    return -1;
  }

  long long kid_at = elem.body;
  EL kid;

  for (int i = 0; i < 16 && el_next(source, &kid_at, elem.end, &kid) == 0;
       i++) {
    if (kid.id == ID_DOCTYPE) {
      el_str(source, &kid, doctype, sizeof doctype);
    }
  }

  if (strcmp(doctype, "matroska") && strcmp(doctype, "webm")) {
    return -1;
  }

  for (int i = 0; i < 16 && el_next(source, &at, source->size, &seg) == 0 &&
                  seg.id != ID_SEGMENT;
       i++) {
  }

  if (seg.id != ID_SEGMENT) {
    return -1;
  }

  MKV mkv = {.scale = 1e6, .seg = seg.body, .seek = {-1, -1, -1, -1}};
  mkv.need_audio = !strcmp(record->pub.kind, "audio");
  /* the segment's children in order, up to the first cluster when the
   * SeekHead says where the rest are (else stepping over them all) */
  at = seg.body;
  int seen_seekhead = 0;

  for (int i = 0; i < 1 << 17 && el_next(source, &at, seg.end, &elem) == 0;
       i++) {
    if (elem.id == ID_SEEKHEAD) {
      seekhead(&mkv, source, &elem);
      seen_seekhead = 1;
    }

    else if (elem.id == ID_CLUSTER && (elem.unknown || seen_seekhead)) {
      break;
    }

    else {
      top(&mkv, record, source, &elem);
    }
  }

  for (int k = 0; k < 4; k++) {
    long long pos = mkv.seek[k];
    if (!mkv.done[k] && pos >= 0 &&
        el_next(source, &pos, seg.end, &elem) == 0) {
      top(&mkv, record, source, &elem);
    }
  }

  if (!mkv.done[S_TRACKS] ||
      (mkv.need_audio ? !mkv.audio : !mkv.video && !mkv.audio)) {
    return -1;
  }

  double secs =
      mkv.duration > 0 ? mkv.duration * mkv.scale / 1e9 : mkv.track_secs;
  if (secs > 0 && secs < 1e9) {
    ctui_wm_meta_num(record, META_LENGTH, (long long)(secs + 0.5));
  }

  return 0;
}
