/* ID3v2 (2.2-2.4), ID3v1 and MPEG audio's frames (meta.h). Ported from
 * ctui-mus's decoders/id3.c, read frame by frame from the source (a big
 * picture is never read unless asked for), v2.2 and unsynchronisation
 * added. */
#include "meta.h"

#include "tagtext.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* a text frame's most */
#define TEXT_MAX (64 * 1024)

static uint32_t synchsafe(const unsigned char *bytes) {
  return (uint32_t)(bytes[0] & 0x7F) << 21 | (uint32_t)(bytes[1] & 0x7F) << 14 |
         (uint32_t)(bytes[2] & 0x7F) << 7 | (uint32_t)(bytes[3] & 0x7F);
}

/* FF 00 -> FF in place: the new length */
static size_t unsync(unsigned char *bytes, size_t len) {
  size_t off = 0;
  for (size_t i = 0; i < len; i++) {
    bytes[off++] = bytes[i];
    if (bytes[i] == 0xFF && i + 1 < len && bytes[i + 1] == 0) {
      i++;
    }
  }

  return off;
}

/* a text frame's body (an encoding byte, then the text) as UTF-8 */
static size_t frame_text(char *out, size_t cap, const unsigned char *bytes,
                         size_t len) {
  if (len < 1) {
    out[0] = '\0';
    return 0;
  }

  if (bytes[0] == 1 || bytes[0] == 2) {
    return meta_utf16_text(out, cap, bytes + 1, len - 1, 0, bytes[0] == 1);
  }

  return meta_tag_text(out, cap, bytes + 1, len - 1);
}

/* ID3v1's genres, which TCON may still give as "(17)" */
const char *const ctui_wm_meta_genres[] = {"Blues",
                                           "Classic Rock",
                                           "Country",
                                           "Dance",
                                           "Disco",
                                           "Funk",
                                           "Grunge",
                                           "Hip-Hop",
                                           "Jazz",
                                           "Metal",
                                           "New Age",
                                           "Oldies",
                                           "Other",
                                           "Pop",
                                           "R&B",
                                           "Rap",
                                           "Reggae",
                                           "Rock",
                                           "Techno",
                                           "Industrial",
                                           "Alternative",
                                           "Ska",
                                           "Death Metal",
                                           "Pranks",
                                           "Soundtrack",
                                           "Euro-Techno",
                                           "Ambient",
                                           "Trip-Hop",
                                           "Vocal",
                                           "Jazz+Funk",
                                           "Fusion",
                                           "Trance",
                                           "Classical",
                                           "Instrumental",
                                           "Acid",
                                           "House",
                                           "Game",
                                           "Sound Clip",
                                           "Gospel",
                                           "Noise",
                                           "AlternRock",
                                           "Bass",
                                           "Soul",
                                           "Punk",
                                           "Space",
                                           "Meditative",
                                           "Instrumental Pop",
                                           "Instrumental Rock",
                                           "Ethnic",
                                           "Gothic",
                                           "Darkwave",
                                           "Techno-Industrial",
                                           "Electronic",
                                           "Pop-Folk",
                                           "Eurodance",
                                           "Dream",
                                           "Southern Rock",
                                           "Comedy",
                                           "Cult",
                                           "Gangsta",
                                           "Top 40",
                                           "Christian Rap",
                                           "Pop/Funk",
                                           "Jungle",
                                           "Native American",
                                           "Cabaret",
                                           "New Wave",
                                           "Psychedelic",
                                           "Rave",
                                           "Showtunes",
                                           "Trailer",
                                           "Lo-Fi",
                                           "Tribal",
                                           "Acid Punk",
                                           "Acid Jazz",
                                           "Polka",
                                           "Retro",
                                           "Musical",
                                           "Rock & Roll",
                                           "Hard Rock"};
#define GENRES ctui_wm_meta_genres
#define NGENRES (int)(sizeof ctui_wm_meta_genres / sizeof *ctui_wm_meta_genres)
const int ctui_wm_meta_ngenres = NGENRES;

/* "(17)", "(17)Custom" (the text wins), "17" (v2.4), or a name */
static void genre(META_REC *record, const char *str) {
  const char *text = str + (str[0] == '(');
  int code = 0;
  int digits = 0;

  while (text[digits] >= '0' && text[digits] <= '9' && digits < 4) {
    code = code * 10 + text[digits] - '0';
    digits++;
  }

  const char *rest = text + digits;
  if (digits && str[0] == '(' && *rest == ')') {
    rest++;
  }

  else if (!digits || *rest) {
    ctui_wm_meta_tag(record, "genre", 5, str, strlen(str));
    return;
  }

  if (*rest) {
    ctui_wm_meta_tag(record, "genre", 5, rest, strlen(rest));
  }

  else if (code < NGENRES) {
    ctui_wm_meta_tag(record, "genre", 5, GENRES[code], strlen(GENRES[code]));
  }
}

static const struct {
  const char *id, *id22, *tag;
} FRAMES[] = {
    {"TIT2", "TT2", "title"},    {"TPE1", "TP1", "artist"},
    {"TALB", "TAL", "album"},    {"TPE2", "TP2", "albumartist"},
    {"TCOM", "TCM", "composer"}, {"TDRC", NULL, "date"},
    {"TYER", "TYE", "year"},     {"TRCK", "TRK", "track"},
    {"TPOS", "TPA", "disc"},     {"TCON", "TCO", "genre"},
};

/* APIC (v2.2's PIC: a 3-letter format in place of the MIME type): the
 * encoding, the MIME type, the picture's type, a description, the bytes */
static void picture(META_REC *record, unsigned char *bytes, size_t len,
                    int v22) {
  if (len < 4) {
    free(bytes);
    return;
  }

  unsigned char byte = bytes[0];
  size_t pos = 1;
  char mime[32] = "";

  if (v22) {
    if (!memcmp(bytes + 1, "PNG", 3) || !memcmp(bytes + 1, "png", 3)) {
      snprintf(mime, sizeof mime, "image/png");
    }

    pos = 4;
  }

  else {
    size_t mime_from = pos;
    while (mime_from < len && bytes[mime_from]) {
      mime_from++;
    }

    if (mime_from >= len) {
      free(bytes);
      return;
    }

    snprintf(mime, sizeof mime, "%.*s", (int)(mime_from - pos), bytes + pos);
    pos = mime_from + 1;
  }

  if (pos >= len) {
    free(bytes);
    return;
  }

  int front = bytes[pos++] == 3;
  if (byte == 1 || byte == 2) {
    while (pos + 1 < len && (bytes[pos] || bytes[pos + 1])) {
      pos += 2;
    }

    pos += 2;
  }

  else {
    while (pos < len && bytes[pos]) {
      pos++;
    }

    pos++;
  }

  if (pos >= len) {
    free(bytes);
    return;
  }

  memmove(bytes, bytes + pos, len - pos);
  ctui_wm_meta_picture(record, front ? 2 : 1, bytes, len - pos,
                       !strncmp(mime, "image/", 6) ? mime : NULL);
}

static void frame(META_REC *record, const char *id, int v22,
                  unsigned char *bytes, size_t len) {
  if (!strcmp(id, "APIC") || !strcmp(id, "PIC")) {
    picture(record, bytes, len, v22);
    return;
  }

  for (size_t i = 0; i < sizeof FRAMES / sizeof *FRAMES; i++) {
    if (strcmp(id,
               v22 ? (FRAMES[i].id22 ? FRAMES[i].id22 : "") : FRAMES[i].id)) {
      continue;
    }

    char text[1024];
    frame_text(text, sizeof text, bytes, len);

    if (!strcmp(FRAMES[i].tag, "genre")) {
      genre(record, text);
    }

    else {
      ctui_wm_meta_tag(record, FRAMES[i].tag, strlen(FRAMES[i].tag), text,
                       strlen(text));
    }

    break;
  }

  free(bytes);
}

static int wanted(const char *id, int want_cover) {
  if (!strcmp(id, "APIC") || !strcmp(id, "PIC")) {
    return want_cover ? 2 : 1;
  }

  return id[0] == 'T';
}

/* the frames from `pos` to end of `source` (v2.3/2.4: 10-byte headers, v2.2:
 * 6) */
static void frames(META_REC *record, const META_SRC *source, long long pos,
                   long long end, int major) {
  int head_len = major == 2 ? 6 : 10;
  while (pos + head_len <= end) {
    unsigned char h[10];
    if (ctui_wm_meta_src_read(source, pos, h, (size_t)head_len) !=
            (size_t)head_len ||
        !h[0]) {
      break; /* the padding */
    }

    char id[5] = {0};
    memcpy(id, h, major == 2 ? 3 : 4);
    uint32_t size = major == 2
                        ? (uint32_t)h[3] << 16 | (uint32_t)h[4] << 8 | h[5]
                    : major == 4 ? synchsafe(h + 4)
                                 : meta_be32(h + 4);
    long long body = pos + head_len;

    pos = body + size;
    if (size == 0 || pos > end) {
      break;
    }

    int w = wanted(id, record->flags & CTUI_WM_META_COVER);
    if (w == 1 && id[0] != 'T') {
      ctui_wm_meta_num(record, META_COVER, 1);
      continue;
    }

    if (!w || (w == 1 && size > TEXT_MAX)) {
      continue;
    }

    unsigned flags = major == 2 ? 0 : h[9];
    size_t skip = 0;

    if (major == 4) {
      if (flags & 0x0C) {
        /* compressed, encrypted */
        continue;
      }

      skip = (flags & 0x01) ? 4 : 0; /* a data length indicator */
    }

    else if (major == 3) {
      if (flags & 0xC0) {
        continue;
      }

      skip = (flags & 0x20) ? 1 : 0; /* a group */
    }

    if (skip >= size) {
      continue;
    }

    unsigned char *bytes =
        ctui_wm_meta_src_dup(source, body + (long long)skip, size - skip);
    if (!bytes) {
      continue;
    }

    size_t len = size - skip;
    if (major == 4 && (flags & 0x02)) {
      len = unsync(bytes, len);
    }

    frame(record, id, major == 2, bytes, len);
  }
}

int ctui_wm_meta_id3v2(META_REC *record, const META_SRC *source, long long off,
                       long long end, long long *after) {
  unsigned char h[10];
  if (ctui_wm_meta_src_read(source, off, h, 10) != 10 || memcmp(h, "ID3", 3) ||
      h[3] == 0xFF || h[4] == 0xFF) {
    return -1;
  }

  int major = h[3];
  long long tag_end = off + 10 + synchsafe(h + 6) + ((h[5] & 0x10) ? 10 : 0);

  if (after) {
    *after = tag_end;
  }

  if (tag_end > end) {
    tag_end = end;
  }

  if (major < 2 || major > 4) {
    return 0;
  }

  long long pos = off + 10;
  if ((h[5] & 0x80) && major < 4) {
    /* the whole tag unsynchronised: undone in memory, then read there */
    size_t len = (size_t)(tag_end - pos);
    if (len > META_COVER_MAX) {
      len = META_COVER_MAX;
    }

    unsigned char *bytes = ctui_wm_meta_src_dup(source, pos, len);
    if (!bytes) {
      return 0;
    }

    META_SRC src = {-1, bytes, (long long)unsync(bytes, len)};
    long long skip = 0;

    if (major == 3 && (h[5] & 0x40) && src.size >= 4) {
      skip = 4 + (long long)meta_be32(bytes);
    }

    frames(record, &src, skip, src.size, major);
    free(bytes);
    return 0;
  }

  if (major >= 3 && (h[5] & 0x40)) {
    unsigned char ext_head[4];
    if (ctui_wm_meta_src_read(source, pos, ext_head, 4) != 4) {
      return 0;
    }

    pos +=
        major == 4 ? synchsafe(ext_head) : 4 + (long long)meta_be32(ext_head);
  }

  frames(record, source, pos, tag_end, major);
  return 0;
}

int ctui_wm_meta_id3v1(META_REC *record, const META_SRC *source,
                       long long end) {
  unsigned char tag[128];
  if (end < 128 || ctui_wm_meta_src_read(source, end - 128, tag, 128) != 128 ||
      memcmp(tag, "TAG", 3)) {
    return -1;
  }

  ctui_wm_meta_tag(record, "title", 5, tag + 3, 30);
  ctui_wm_meta_tag(record, "artist", 6, tag + 33, 30);
  ctui_wm_meta_tag(record, "album", 5, tag + 63, 30);
  ctui_wm_meta_tag(record, "year", 4, tag + 93, 4);

  if (tag[125] == 0 && tag[126]) {
    /* v1.1: the comment's last byte a track */
    char name[4];
    snprintf(name, sizeof name, "%u", tag[126]);
    ctui_wm_meta_tag(record, "track", 5, name, strlen(name));
  }

  if (tag[127] < NGENRES) {
    ctui_wm_meta_tag(record, "genre", 5, GENRES[tag[127]],
                     strlen(GENRES[tag[127]]));
  }

  return 0;
}

/* an MPEG audio frame header's numbers; 0 if h isn't one */
typedef struct {
  int version; /* 1, 2, 25 (2.5) */
  int layer, kbps, rate, channels, samples;
  size_t len; /* the frame's bytes */
} MPEG;

static int mpeg_header(const unsigned char *h, MPEG *mpeg) {
  if (h[0] != 0xFF || (h[1] & 0xE0) != 0xE0) {
    return 0;
  }

  int value = (h[1] >> 3) & 3;
  int layer = (h[1] >> 1) & 3;
  int bitrate_at = h[2] >> 4;
  int rate_at = (h[2] >> 2) & 3;
  int pad = (h[2] >> 1) & 1;

  if (value == 1 || layer == 0 || bitrate_at == 0 || bitrate_at == 15 ||
      rate_at == 3) {
    return 0;
  }

  static const short KBPS[2][3][15] = {
      {{0, 32, 64, 96, 128, 160, 192, 224, 256, 288, 320, 352, 384, 416, 448},
       {0, 32, 48, 56, 64, 80, 96, 112, 128, 160, 192, 224, 256, 320, 384},
       {0, 32, 40, 48, 56, 64, 80, 96, 112, 128, 160, 192, 224, 256, 320}},
      {{0, 32, 48, 56, 64, 80, 96, 112, 128, 144, 160, 176, 192, 224, 256},
       {0, 8, 16, 24, 32, 40, 48, 56, 64, 80, 96, 112, 128, 144, 160},
       {0, 8, 16, 24, 32, 40, 48, 56, 64, 80, 96, 112, 128, 144, 160}}};
  static const int RATES[3] = {44100, 48000, 32000};

  mpeg->version = value == 3 ? 1 : value == 2 ? 2 : 25;
  mpeg->layer = 4 - layer;
  mpeg->kbps = KBPS[mpeg->version != 1][mpeg->layer - 1][bitrate_at];
  mpeg->rate = RATES[rate_at] >> (mpeg->version == 1   ? 0
                                  : mpeg->version == 2 ? 1
                                                       : 2);
  mpeg->channels = (h[3] >> 6) == 3 ? 1 : 2;
  mpeg->samples = mpeg->layer == 1                         ? 384
                  : mpeg->layer == 2 || mpeg->version == 1 ? 1152
                                                           : 576;
  mpeg->len =
      mpeg->layer == 1
          ? (size_t)(12 * mpeg->kbps * 1000 / mpeg->rate + pad) * 4
          : (size_t)(mpeg->samples / 8 * mpeg->kbps * 1000 / mpeg->rate + pad);

  return mpeg->len >= 4;
}

int ctui_wm_meta_mp3(META_REC *record, const META_SRC *source) {
  long long start = 0;
  long long end;
  ctui_wm_meta_id3v2(record, source, 0, source->size, &start);
  long long more = ctui_wm_meta_id3_skip(source);

  if (more > start) {
    /* a second tag after it: what it says too */
    ctui_wm_meta_id3v2(record, source, start, source->size, NULL);
    start = more;
  }

  if (start > source->size) {
    start = source->size;
  }

  ctui_wm_meta_tail_tags(record, source, &end);
  /* the first frame within 64 KB whose next two frames are where it says
   * (two in a row turn up by chance in a cover or junk) */
  enum { SCAN = 64 * 1024 };
  unsigned char *buf = malloc(SCAN + 4);

  if (!buf) {
    return 0;
  }

  size_t got = ctui_wm_meta_src_read(source, start, buf, SCAN + 4);
  MPEG mpeg = {0};
  size_t at = 0;
  int found = 0;

  for (; !found && at + 4 <= got; at++) {
    MPEG next;
    MPEG third;
    found = mpeg_header(buf + at, &mpeg) &&
            (at + mpeg.len + 4 > got ||
             (mpeg_header(buf + at + mpeg.len, &next) &&
              next.rate == mpeg.rate && next.layer == mpeg.layer &&
              (at + mpeg.len + next.len + 4 > got ||
               (mpeg_header(buf + at + mpeg.len + next.len, &third) &&
                third.rate == mpeg.rate && third.layer == mpeg.layer))));
  }

  if (!found) {
    free(buf);
    return -1;
  }

  at--;
  /* Xing / Info (after the side info) or VBRI (32 bytes in): the count */
  size_t side = mpeg.version == 1 ? (mpeg.channels == 1 ? 17 : 32)
                                  : (mpeg.channels == 1 ? 9 : 17);
  long long frames = 0;
  long long bytes = 0;
  int tagged = 0; /* a Xing / Info / VBRI frame: its own bitrate a dummy */
  const unsigned char *x = buf + at + 4 + side;

  if (at + 4 + side + 16 <= got &&
      (!memcmp(x, "Xing", 4) || !memcmp(x, "Info", 4))) {
    tagged = 1;
    uint32_t flags = meta_be32(x + 4);
    size_t toc_at = 8;

    if (flags & 1) {
      frames = meta_be32(x + toc_at);
      toc_at += 4;
    }

    if ((flags & 2) && at + 4 + side + toc_at + 4 <= got) {
      bytes = meta_be32(x + toc_at);
    }
  }

  else if (at + 4 + 32 + 18 <= got && !memcmp(buf + at + 36, "VBRI", 4)) {
    tagged = 1;
    bytes = meta_be32(buf + at + 36 + 10);
    frames = meta_be32(buf + at + 36 + 14);
  }

  MPEG next;
  if (tagged && frames <= 0 && at + mpeg.len + 4 <= got &&
      mpeg_header(buf + at + mpeg.len, &next)) {
    /* a header never filled in (a muxer that didn't go back): the
     * bitrate of the frames after it, as if constant */
    mpeg.kbps = next.kbps;
  }

  free(buf);
  long long audio = end - (start + (long long)at);
  double secs = frames > 0  ? (double)frames * mpeg.samples / mpeg.rate
                : mpeg.kbps ? (double)audio * 8 / (mpeg.kbps * 1000.0)
                            : 0;
  static const char *const CODEC[] = {"MP1", "MP2", "MP3"};

  ctui_wm_meta_audio(record, CODEC[mpeg.layer - 1], mpeg.rate, mpeg.channels, 0,
                     secs);
  if (frames > 0 && secs > 0) {
    ctui_wm_meta_num(
        record, META_BITRATE,
        (long long)((bytes > 0 ? bytes : audio) * 8 / secs / 1000 + 0.5));
  }

  else {
    ctui_wm_meta_num(record, META_BITRATE, mpeg.kbps);
  }

  return 0;
}
