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

static uint32_t synchsafe(const unsigned char *p) {
  return (uint32_t)(p[0] & 0x7F) << 21 | (uint32_t)(p[1] & 0x7F) << 14 |
         (uint32_t)(p[2] & 0x7F) << 7 | (uint32_t)(p[3] & 0x7F);
}

/* FF 00 -> FF in place: the new length */
static size_t unsync(unsigned char *p, size_t n) {
  size_t o = 0;
  for (size_t i = 0; i < n; i++) {
    p[o++] = p[i];
    if (p[i] == 0xFF && i + 1 < n && p[i + 1] == 0) {
      i++;
    }
  }
  return o;
}

/* a text frame's body (an encoding byte, then the text) as UTF-8 */
static size_t frame_text(char *out, size_t cap, const unsigned char *b,
                         size_t n) {
  if (n < 1) {
    out[0] = '\0';
    return 0;
  }
  if (b[0] == 1 || b[0] == 2) {
    return meta_utf16_text(out, cap, b + 1, n - 1, 0, b[0] == 1);
  }
  return meta_tag_text(out, cap, b + 1, n - 1);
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
static void genre(META_REC *r, const char *t) {
  const char *s = t + (t[0] == '(');
  int code = 0, digits = 0;
  while (s[digits] >= '0' && s[digits] <= '9' && digits < 4) {
    code = code * 10 + s[digits] - '0';
    digits++;
  }
  const char *rest = s + digits;
  if (digits && t[0] == '(' && *rest == ')') {
    rest++;
  } else if (!digits || *rest) {
    ctui_wm_meta_tag(r, "genre", 5, t, strlen(t));
    return;
  }
  if (*rest) {
    ctui_wm_meta_tag(r, "genre", 5, rest, strlen(rest));
  } else if (code < NGENRES) {
    ctui_wm_meta_tag(r, "genre", 5, GENRES[code], strlen(GENRES[code]));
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
static void picture(META_REC *r, unsigned char *b, size_t n, int v22) {
  if (n < 4) {
    free(b);
    return;
  }
  unsigned char enc = b[0];
  size_t p = 1;
  char mime[32] = "";
  if (v22) {
    if (!memcmp(b + 1, "PNG", 3) || !memcmp(b + 1, "png", 3)) {
      snprintf(mime, sizeof mime, "image/png");
    }
    p = 4;
  } else {
    size_t m = p;
    while (m < n && b[m]) {
      m++;
    }
    if (m >= n) {
      free(b);
      return;
    }
    snprintf(mime, sizeof mime, "%.*s", (int)(m - p), b + p);
    p = m + 1;
  }
  if (p >= n) {
    free(b);
    return;
  }
  int front = b[p++] == 3;
  if (enc == 1 || enc == 2) {
    while (p + 1 < n && (b[p] || b[p + 1])) {
      p += 2;
    }
    p += 2;
  } else {
    while (p < n && b[p]) {
      p++;
    }
    p++;
  }
  if (p >= n) {
    free(b);
    return;
  }
  memmove(b, b + p, n - p);
  ctui_wm_meta_picture(r, front ? 2 : 1, b, n - p,
                       !strncmp(mime, "image/", 6) ? mime : NULL);
}

static void frame(META_REC *r, const char *id, int v22, unsigned char *b,
                  size_t n) {
  if (!strcmp(id, "APIC") || !strcmp(id, "PIC")) {
    picture(r, b, n, v22);
    return;
  }
  for (size_t i = 0; i < sizeof FRAMES / sizeof *FRAMES; i++) {
    if (strcmp(id,
               v22 ? (FRAMES[i].id22 ? FRAMES[i].id22 : "") : FRAMES[i].id)) {
      continue;
    }
    char t[1024];
    frame_text(t, sizeof t, b, n);
    if (!strcmp(FRAMES[i].tag, "genre")) {
      genre(r, t);
    } else {
      ctui_wm_meta_tag(r, FRAMES[i].tag, strlen(FRAMES[i].tag), t, strlen(t));
    }
    break;
  }
  free(b);
}

static int wanted(const char *id, int want_cover) {
  if (!strcmp(id, "APIC") || !strcmp(id, "PIC")) {
    return want_cover ? 2 : 1;
  }
  return id[0] == 'T';
}

/* the frames from p to end of s (v2.3/2.4: 10-byte headers, v2.2: 6) */
static void frames(META_REC *r, const META_SRC *s, long long p, long long end,
                   int major) {
  int hl = major == 2 ? 6 : 10;
  while (p + hl <= end) {
    unsigned char h[10];
    if (ctui_wm_meta_src_read(s, p, h, (size_t)hl) != (size_t)hl || !h[0]) {
      break; /* the padding */
    }
    char id[5] = {0};
    memcpy(id, h, major == 2 ? 3 : 4);
    uint32_t size = major == 2
                        ? (uint32_t)h[3] << 16 | (uint32_t)h[4] << 8 | h[5]
                    : major == 4 ? synchsafe(h + 4)
                                 : meta_be32(h + 4);
    long long body = p + hl;
    p = body + size;
    if (size == 0 || p > end) {
      break;
    }
    int w = wanted(id, r->flags & CTUI_WM_META_COVER);
    if (w == 1 && id[0] != 'T') {
      ctui_wm_meta_num(r, META_COVER, 1);
      continue;
    }
    if (!w || (w == 1 && size > TEXT_MAX)) {
      continue;
    }
    unsigned fl = major == 2 ? 0 : h[9];
    size_t skip = 0;
    if (major == 4) {
      if (fl & 0x0C) { /* compressed, encrypted */
        continue;
      }
      skip = (fl & 0x01) ? 4 : 0; /* a data length indicator */
    } else if (major == 3) {
      if (fl & 0xC0) {
        continue;
      }
      skip = (fl & 0x20) ? 1 : 0; /* a group */
    }
    if (skip >= size) {
      continue;
    }
    unsigned char *b =
        ctui_wm_meta_src_dup(s, body + (long long)skip, size - skip);
    if (!b) {
      continue;
    }
    size_t n = size - skip;
    if (major == 4 && (fl & 0x02)) {
      n = unsync(b, n);
    }
    frame(r, id, major == 2, b, n);
  }
}

int ctui_wm_meta_id3v2(META_REC *r, const META_SRC *s, long long off,
                       long long end, long long *after) {
  unsigned char h[10];
  if (ctui_wm_meta_src_read(s, off, h, 10) != 10 || memcmp(h, "ID3", 3) ||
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
  long long p = off + 10;
  if ((h[5] & 0x80) && major < 4) {
    /* the whole tag unsynchronised: undone in memory, then read there */
    size_t n = (size_t)(tag_end - p);
    if (n > META_COVER_MAX) {
      n = META_COVER_MAX;
    }
    unsigned char *b = ctui_wm_meta_src_dup(s, p, n);
    if (!b) {
      return 0;
    }
    META_SRC m = {-1, b, (long long)unsync(b, n)};
    long long q = 0;
    if (major == 3 && (h[5] & 0x40) && m.size >= 4) {
      q = 4 + (long long)meta_be32(b);
    }
    frames(r, &m, q, m.size, major);
    free(b);
    return 0;
  }
  if (major >= 3 && (h[5] & 0x40)) {
    unsigned char e[4];
    if (ctui_wm_meta_src_read(s, p, e, 4) != 4) {
      return 0;
    }
    p += major == 4 ? synchsafe(e) : 4 + (long long)meta_be32(e);
  }
  frames(r, s, p, tag_end, major);
  return 0;
}

int ctui_wm_meta_id3v1(META_REC *r, const META_SRC *s, long long end) {
  unsigned char t[128];
  if (end < 128 || ctui_wm_meta_src_read(s, end - 128, t, 128) != 128 ||
      memcmp(t, "TAG", 3)) {
    return -1;
  }
  ctui_wm_meta_tag(r, "title", 5, t + 3, 30);
  ctui_wm_meta_tag(r, "artist", 6, t + 33, 30);
  ctui_wm_meta_tag(r, "album", 5, t + 63, 30);
  ctui_wm_meta_tag(r, "year", 4, t + 93, 4);
  if (t[125] == 0 && t[126]) { /* v1.1: the comment's last byte a track */
    char n[4];
    snprintf(n, sizeof n, "%u", t[126]);
    ctui_wm_meta_tag(r, "track", 5, n, strlen(n));
  }
  if (t[127] < NGENRES) {
    ctui_wm_meta_tag(r, "genre", 5, GENRES[t[127]], strlen(GENRES[t[127]]));
  }
  return 0;
}

/* an MPEG audio frame header's numbers; 0 if h isn't one */
typedef struct {
  int version; /* 1, 2, 25 (2.5) */
  int layer, kbps, rate, channels, samples;
  size_t len; /* the frame's bytes */
} MPEG;

static int mpeg_header(const unsigned char *h, MPEG *m) {
  if (h[0] != 0xFF || (h[1] & 0xE0) != 0xE0) {
    return 0;
  }
  int v = (h[1] >> 3) & 3, l = (h[1] >> 1) & 3;
  int bi = h[2] >> 4, ri = (h[2] >> 2) & 3, pad = (h[2] >> 1) & 1;
  if (v == 1 || l == 0 || bi == 0 || bi == 15 || ri == 3) {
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
  m->version = v == 3 ? 1 : v == 2 ? 2 : 25;
  m->layer = 4 - l;
  m->kbps = KBPS[m->version != 1][m->layer - 1][bi];
  m->rate = RATES[ri] >> (m->version == 1 ? 0 : m->version == 2 ? 1 : 2);
  m->channels = (h[3] >> 6) == 3 ? 1 : 2;
  m->samples = m->layer == 1                      ? 384
               : m->layer == 2 || m->version == 1 ? 1152
                                                  : 576;
  m->len = m->layer == 1
               ? (size_t)(12 * m->kbps * 1000 / m->rate + pad) * 4
               : (size_t)(m->samples / 8 * m->kbps * 1000 / m->rate + pad);
  return m->len >= 4;
}

int ctui_wm_meta_mp3(META_REC *r, const META_SRC *s) {
  long long start = 0, end;
  ctui_wm_meta_id3v2(r, s, 0, s->size, &start);
  long long more = ctui_wm_meta_id3_skip(s);
  if (more > start) { /* a second tag after it: what it says too */
    ctui_wm_meta_id3v2(r, s, start, s->size, NULL);
    start = more;
  }
  if (start > s->size) {
    start = s->size;
  }
  ctui_wm_meta_tail_tags(r, s, &end);
  /* the first frame within 64 KB whose next two frames are where it says
   * (two in a row turn up by chance in a cover or junk) */
  enum { SCAN = 64 * 1024 };
  unsigned char *b = malloc(SCAN + 4);
  if (!b) {
    return 0;
  }
  size_t n = ctui_wm_meta_src_read(s, start, b, SCAN + 4);
  MPEG m = {0};
  size_t at = 0;
  int found = 0;
  for (; !found && at + 4 <= n; at++) {
    MPEG next, third;
    found = mpeg_header(b + at, &m) &&
            (at + m.len + 4 > n ||
             (mpeg_header(b + at + m.len, &next) && next.rate == m.rate &&
              next.layer == m.layer &&
              (at + m.len + next.len + 4 > n ||
               (mpeg_header(b + at + m.len + next.len, &third) &&
                third.rate == m.rate && third.layer == m.layer))));
  }
  if (!found) {
    free(b);
    return -1;
  }
  at--;
  /* Xing / Info (after the side info) or VBRI (32 bytes in): the count */
  size_t side =
      m.version == 1 ? (m.channels == 1 ? 17 : 32) : (m.channels == 1 ? 9 : 17);
  long long frames = 0, bytes = 0;
  int tagged = 0; /* a Xing / Info / VBRI frame: its own bitrate a dummy */
  const unsigned char *x = b + at + 4 + side;
  if (at + 4 + side + 16 <= n &&
      (!memcmp(x, "Xing", 4) || !memcmp(x, "Info", 4))) {
    tagged = 1;
    uint32_t fl = meta_be32(x + 4);
    size_t q = 8;
    if (fl & 1) {
      frames = meta_be32(x + q);
      q += 4;
    }
    if ((fl & 2) && at + 4 + side + q + 4 <= n) {
      bytes = meta_be32(x + q);
    }
  } else if (at + 4 + 32 + 18 <= n && !memcmp(b + at + 36, "VBRI", 4)) {
    tagged = 1;
    bytes = meta_be32(b + at + 36 + 10);
    frames = meta_be32(b + at + 36 + 14);
  }
  MPEG next;
  if (tagged && frames <= 0 && at + m.len + 4 <= n &&
      mpeg_header(b + at + m.len, &next)) {
    /* a header never filled in (a muxer that didn't go back): the
     * bitrate of the frames after it, as if constant */
    m.kbps = next.kbps;
  }
  free(b);
  long long audio = end - (start + (long long)at);
  double secs = frames > 0 ? (double)frames * m.samples / m.rate
                : m.kbps   ? (double)audio * 8 / (m.kbps * 1000.0)
                           : 0;
  static const char *const CODEC[] = {"MP1", "MP2", "MP3"};
  ctui_wm_meta_audio(r, CODEC[m.layer - 1], m.rate, m.channels, 0, secs);
  if (frames > 0 && secs > 0) {
    ctui_wm_meta_num(
        r, META_BITRATE,
        (long long)((bytes > 0 ? bytes : audio) * 8 / secs / 1000 + 0.5));
  } else {
    ctui_wm_meta_num(r, META_BITRATE, m.kbps);
  }
  return 0;
}
