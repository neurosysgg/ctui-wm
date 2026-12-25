/* plugins/meta: the fields, the record and the dispatch (meta.h) */
/* pread(), strncasecmp() are POSIX */
#define _GNU_SOURCE

#include "meta.h"

#include "tagtext.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>

/* every field costs a file's opening: after anything the name or a stat
 * answers (fields.c's are 0-2) */
#define C 10
const CTUI_QUERY_FIELD ctui_wm_meta_fields[META_NFIELDS] = {
    [META_TITLE] = {"title", CTUI_QUERY_TEXT, 0, C, 0},
    [META_ARTIST] = {"artist", CTUI_QUERY_TEXT, 0, C, 0},
    [META_ALBUM] = {"album", CTUI_QUERY_TEXT, 0, C, 0},
    [META_ALBUMARTIST] = {"albumartist", CTUI_QUERY_TEXT, 0, C, 0},
    [META_COMPOSER] = {"composer", CTUI_QUERY_TEXT, 0, C, 0},
    [META_GENRE] = {"genre", CTUI_QUERY_TEXT, 0, C, 0},
    [META_DATE] = {"date", CTUI_QUERY_TEXT, 0, C, 0},
    [META_YEAR] = {"year", CTUI_QUERY_NUMBER, 0, C, 0},
    [META_TRACK] = {"track", CTUI_QUERY_NUMBER, 0, C, 0},
    [META_DISC] = {"disc", CTUI_QUERY_NUMBER, 0, C, 0},
    [META_LENGTH] = {"length", CTUI_QUERY_DURATION, 0, C, 0},
    [META_CODEC] = {"codec", CTUI_QUERY_TEXT, CTUI_QUERY_EXACT, C, 0},
    [META_BITRATE] = {"bitrate", CTUI_QUERY_NUMBER, 0, C, 0},
    [META_SAMPLERATE] = {"samplerate", CTUI_QUERY_NUMBER, 0, C, 0},
    [META_CHANNELS] = {"channels", CTUI_QUERY_NUMBER, 0, C, 0},
    [META_BITS] = {"bits", CTUI_QUERY_NUMBER, 0, C, 0},
    [META_COVER] = {"cover", CTUI_QUERY_FLAG, 0, C, 0},
    [META_WIDTH] = {"width", CTUI_QUERY_NUMBER, 0, C, 0},
    [META_HEIGHT] = {"height", CTUI_QUERY_NUMBER, 0, C, 0},
    [META_CAMERA] = {"camera", CTUI_QUERY_TEXT, 0, C, 0},
    [META_LENS] = {"lens", CTUI_QUERY_TEXT, 0, C, 0},
    [META_TAKEN] = {"taken", CTUI_QUERY_DATE, 0, C, 0},
    [META_TAKEN_AGE] = {"taken-age", CTUI_QUERY_AGE, 0, C, META_TAKEN},
    [META_ISO] = {"iso", CTUI_QUERY_NUMBER, 0, C, 0},
    [META_VCODEC] = {"vcodec", CTUI_QUERY_TEXT, CTUI_QUERY_EXACT, C, 0},
    [META_FPS] = {"fps", CTUI_QUERY_NUMBER, 0, C, 0},
    [META_AUTHOR] = {"author", CTUI_QUERY_TEXT, 0, C, 0},
    [META_TAG] = {"tag", CTUI_QUERY_TEXT, 0, C, 0},
    [META_FM] = {"fm", CTUI_QUERY_TEXT, 0, C, 0},
    [META_PAGES] = {"pages", CTUI_QUERY_NUMBER, 0, C, 0},
    [META_FAMILY] = {"family", CTUI_QUERY_TEXT, 0, C, 0},
    [META_STYLE] = {"style", CTUI_QUERY_TEXT, 0, C, 0},
    [META_WEIGHT] = {"weight", CTUI_QUERY_NUMBER, 0, C, 0},
    [META_GLYPHS] = {"glyphs", CTUI_QUERY_NUMBER, 0, C, 0},
    [META_VARIABLE] = {"variable", CTUI_QUERY_FLAG, 0, C, 0},
    [META_FILES] = {"files", CTUI_QUERY_NUMBER, 0, C, 0},
    [META_TOTAL] = {"total", CTUI_QUERY_SIZE, 0, C, 0},
    [META_TRACKER] = {"tracker", CTUI_QUERY_TEXT, 0, C, 0},
};
#undef C

const char *const ctui_wm_meta_help[META_NFIELDS] = {
    [META_TITLE] =
        "a song's, video's, note's or document's title (a font's, a torrent's name)",
    [META_ARTIST] = "a song's artist: artist:boards",
    [META_ALBUM] = "a song's album",
    [META_ALBUMARTIST] = "a song's album artist",
    [META_COMPOSER] = "a song's composer",
    [META_GENRE] = "a song's genre",
    [META_DATE] = "a song's, note's or PDF's date as tagged: date:1998",
    [META_YEAR] = "the year in that date: year>1999",
    [META_TRACK] = "a song's track number",
    [META_DISC] = "a song's disc number",
    [META_LENGTH] = "how long a song or video plays: length>5m (90, 3:30, 1h)",
    [META_CODEC] = "a song's (a video's sound's) codec: codec:flac,opus",
    [META_BITRATE] = "kbit/s (the average): bitrate>900",
    [META_SAMPLERATE] = "samples a second: samplerate>48000",
    [META_CHANNELS] = "a song's channels: channels>2",
    [META_BITS] = "bits a sample (lossless): bits:24",
    [META_COVER] = "a song with a picture inside: is:cover",
    [META_WIDTH] = "a picture's or video's width in pixels: width>4000",
    [META_HEIGHT] = "a picture's or video's height: height>=1080",
    [META_CAMERA] = "the camera a photo was taken with: camera:nikon",
    [META_LENS] = "the lens a photo was taken with",
    [META_TAKEN] = "when a photo was taken: taken:2025-06",
    [META_TAKEN_AGE] = "since a photo was taken: taken-age<30d",
    [META_ISO] = "a photo's ISO: iso>3200",
    [META_VCODEC] = "a video's codec: vcodec:av1,hevc (h264 vp9 mpeg4 ...)",
    [META_FPS] = "a video's frames a second, rounded: fps>=50",
    [META_AUTHOR] = "a note's or document's author",
    [META_TAG] = "a note's tags or categories, a PDF's keywords: tag:recipe",
    [META_FM] = "any line of a note's front matter: fm:\"draft: true\"",
    [META_PAGES] = "a PDF's or document's pages (a deck's slides): pages>100",
    [META_FAMILY] = "a font's family: family:\"noto sans\"",
    [META_STYLE] = "a font's style: style:italic",
    [META_WEIGHT] = "a font's weight (400 regular, 700 bold): weight>=600",
    [META_GLYPHS] = "how many glyphs a font has: glyphs>10000",
    [META_VARIABLE] = "a variable font: is:variable",
    [META_FILES] = "how many files a torrent has: files>100",
    [META_TOTAL] = "what a torrent downloads: total>4G",
    [META_TRACKER] = "a torrent's tracker (its host): tracker:example.org",
};

const CTUI_WM_PIX_OPS *ctui_wm_meta_pix;

size_t ctui_wm_meta_src_read(const META_SRC *source, long long off, void *buf,
                             size_t len) {
  if (off < 0 || off >= source->size) {
    return 0;
  }

  if ((long long)len > source->size - off) {
    len = (size_t)(source->size - off);
  }

  if (source->fd < 0) {
    memcpy(buf, source->mem + off, len);
    return len;
  }

  size_t got = 0;
  while (got < len) {
    ssize_t got_len =
        pread(source->fd, (char *)buf + got, len - got, (off_t)(off + got));
    if (got_len <= 0) {
      break;
    }

    got += (size_t)got_len;
  }

  return got;
}

unsigned char *ctui_wm_meta_src_dup(const META_SRC *source, long long off,
                                    size_t count) {
  if (count == 0 || count > META_COVER_MAX) {
    return NULL;
  }

  unsigned char *buf = malloc(count);
  if (buf && ctui_wm_meta_src_read(source, off, buf, count) != count) {
    free(buf);
    buf = NULL;
  }

  return buf;
}

/* the first value of a NUL-separated list, as UTF-8, trimmed */
static char *text_of(const void *raw, size_t len) {
  size_t cap = (len > META_BLOCK_MAX ? META_BLOCK_MAX : len) * 3 + 1;
  char *buf = malloc(cap);

  if (!buf) {
    return NULL;
  }

  size_t size = meta_tag_text(buf, cap, raw, len);
  size_t at = 0;

  while (size > 0 && (unsigned char)buf[size - 1] <= ' ') {
    size--;
  }

  while (at < size && (unsigned char)buf[at] <= ' ') {
    at++;
  }

  memmove(buf, buf + at, size - at);
  buf[size - at] = '\0';

  if (size == at) {
    free(buf);
    return NULL;
  }

  return buf;
}

void ctui_wm_meta_text(META_REC *record, int field, const void *raw,
                       size_t len) {
  char *title = text_of(raw, len);
  if (!title) {
    return;
  }

  free(record->text[field]);
  record->text[field] = title;
  record->v[field].s = title;
  record->v[field].has = 1;
}

void ctui_wm_meta_text_once(META_REC *record, int field, const void *raw,
                            size_t len) {
  if (!record->text[field]) {
    ctui_wm_meta_text(record, field, raw, len);
  }
}

void ctui_wm_meta_num(META_REC *record, int field, long long count) {
  record->v[field].n = count;
  record->v[field].has = 1;
}

/* "3/12" -> 3 */
static void number_tag(META_REC *record, int field, const void *val,
                       size_t len) {
  char text[24];
  size_t size = len < sizeof text - 1 ? len : sizeof text - 1;

  memcpy(text, val, size);
  text[size] = '\0';
  long number = strtol(text, NULL, 10);

  if (number > 0 && !record->v[field].has) {
    ctui_wm_meta_num(record, field, number);
  }
}

static const struct {
  const char *key;
  int field;
} TAGS[] = {
    {"title", META_TITLE},
    {"artist", META_ARTIST},
    {"album", META_ALBUM},
    {"albumartist", META_ALBUMARTIST},
    {"album artist", META_ALBUMARTIST},
    {"album_artist", META_ALBUMARTIST},
    {"composer", META_COMPOSER},
    {"genre", META_GENRE},
    {"date", META_DATE},
    {"year", META_YEAR},
    {"tracknumber", META_TRACK},
    {"track", META_TRACK},
    {"discnumber", META_DISC},
    {"disc", META_DISC},
};

void ctui_wm_meta_tag(META_REC *record, const char *key, size_t key_len,
                      const void *val, size_t len) {
  for (size_t i = 0; i < sizeof TAGS / sizeof *TAGS; i++) {
    if (strlen(TAGS[i].key) != key_len ||
        strncasecmp(TAGS[i].key, key, key_len) != 0) {
      continue;
    }

    switch (TAGS[i].field) {
    case META_TRACK:
    case META_DISC:
      number_tag(record, TAGS[i].field, val, len);
      break;
    case META_DATE: /* DATE over YEAR, whichever comes first */
      ctui_wm_meta_text(record, META_DATE, val, len);
      break;
    case META_YEAR:
      ctui_wm_meta_text_once(record, META_DATE, val, len);
      break;
    default:
      ctui_wm_meta_text_once(record, TAGS[i].field, val, len);
    }

    return;
  }
}

static const char *sniff_picture(const unsigned char *bytes, size_t len) {
  if (len >= 3 && bytes[0] == 0xFF && bytes[1] == 0xD8 && bytes[2] == 0xFF) {
    return "image/jpeg";
  }

  if (len >= 8 && memcmp(bytes, "\x89PNG\r\n\x1a\n", 8) == 0) {
    return "image/png";
  }

  if (len >= 12 && memcmp(bytes, "RIFF", 4) == 0 &&
      memcmp(bytes + 8, "WEBP", 4) == 0) {
    return "image/webp";
  }

  if (len >= 4 && memcmp(bytes, "GIF8", 4) == 0) {
    return "image/gif";
  }

  if (len >= 2 && bytes[0] == 'B' && bytes[1] == 'M') {
    return "image/bmp";
  }

  return "application/octet-stream";
}

void ctui_wm_meta_picture(META_REC *record, int rank, unsigned char *data,
                          size_t len, const char *mime) {
  ctui_wm_meta_num(record, META_COVER, 1);
  if (!(record->flags & CTUI_WM_META_COVER) || rank <= record->cover_rank ||
      !data || !len) {
    free(data);
    return;
  }

  free(record->cover);
  record->cover = data;
  record->pub.cover_len = len;
  snprintf(record->cover_mime, sizeof record->cover_mime, "%s",
           mime && strchr(mime, '/') ? mime : sniff_picture(data, len));
  record->cover_rank = rank;
}

void ctui_wm_meta_audio(META_REC *record, const char *codec, int rate,
                        int channels, int bits, double seconds) {
  if (codec && *codec) {
    ctui_wm_meta_text(record, META_CODEC, codec, strlen(codec));
  }

  if (rate > 0) {
    ctui_wm_meta_num(record, META_SAMPLERATE, rate);
  }

  if (channels > 0) {
    ctui_wm_meta_num(record, META_CHANNELS, channels);
  }

  if (bits > 0) {
    ctui_wm_meta_num(record, META_BITS, bits);
  }

  if (seconds > 0 && seconds < 1e9) {
    ctui_wm_meta_num(record, META_LENGTH, (long long)(seconds + 0.5));
  }
}

void ctui_wm_meta_video(META_REC *record, const char *codec, long long w,
                        long long h, double fps) {
  if (codec && *codec) {
    ctui_wm_meta_text(record, META_VCODEC, codec, strlen(codec));
  }

  if (w > 0 && h > 0 && w < 1 << 20 && h < 1 << 20) {
    ctui_wm_meta_num(record, META_WIDTH, w);
    ctui_wm_meta_num(record, META_HEIGHT, h);
  }

  if (fps > 0.5 && fps < 1e6) {
    ctui_wm_meta_num(record, META_FPS, (long long)(fps + 0.5));
  }
}

/* the suffix's provider, when its name says which */
static const struct {
  const char *ext;
  int (*read)(META_REC *record, const META_SRC *source);
} BY_EXT[] = {
    {"mp3", ctui_wm_meta_mp3},    {"mp2", ctui_wm_meta_mp3},
    {"flac", ctui_wm_meta_flac},  {"ogg", ctui_wm_meta_ogg},
    {"oga", ctui_wm_meta_ogg},    {"opus", ctui_wm_meta_ogg},
    {"spx", ctui_wm_meta_ogg},    {"m4a", ctui_wm_meta_mp4},
    {"m4b", ctui_wm_meta_mp4},    {"mp4", ctui_wm_meta_mp4},
    {"alac", ctui_wm_meta_mp4},   {"wav", ctui_wm_meta_wav},
    {"aif", ctui_wm_meta_aiff},   {"aiff", ctui_wm_meta_aiff},
    {"aifc", ctui_wm_meta_aiff},  {"ape", ctui_wm_meta_ape},
    {"wv", ctui_wm_meta_wavpack}, {"mka", ctui_wm_meta_mkv},
    {"wma", ctui_wm_meta_asf},    {"weba", ctui_wm_meta_mkv},
};

long long ctui_wm_meta_id3_skip(const META_SRC *source) {
  unsigned char h[10];
  long long at = 0;

  /* some taggers stack a second tag after the first */
  for (int i = 0; i < 8 && ctui_wm_meta_src_read(source, at, h, 10) == 10 &&
                  !memcmp(h, "ID3", 3);
       i++) {
    at += 10 +
          ((long long)(h[6] & 0x7F) << 21 | (h[7] & 0x7F) << 14 |
           (h[8] & 0x7F) << 7 | (h[9] & 0x7F)) +
          ((h[5] & 0x10) ? 10 : 0);
  }

  return at;
}

/* the bytes' provider, by their magic (ID3v2 tags skipped) */
static int (*by_magic(const META_SRC *source))(META_REC *, const META_SRC *) {
  unsigned char h[16] = {0};
  long long at = ctui_wm_meta_id3_skip(source);

  memset(h, 0, sizeof h);
  ctui_wm_meta_src_read(source, at, h, sizeof h);

  if (!memcmp(h, "fLaC", 4)) {
    return ctui_wm_meta_flac;
  }

  if (!memcmp(h, "OggS", 4)) {
    return ctui_wm_meta_ogg;
  }

  if (!memcmp(h, "MAC ", 4) || !memcmp(h, "MACF", 4)) {
    return ctui_wm_meta_ape;
  }

  if (!memcmp(h, "RIFF", 4) && !memcmp(h + 8, "WAVE", 4)) {
    return ctui_wm_meta_wav;
  }

  if (!memcmp(h, "FORM", 4) && !memcmp(h + 8, "AIF", 3)) {
    return ctui_wm_meta_aiff;
  }

  if (!memcmp(h + 4, "ftyp", 4)) {
    return ctui_wm_meta_mp4;
  }

  if (!memcmp(h, "wvpk", 4)) {
    return ctui_wm_meta_wavpack;
  }

  if (!memcmp(h, "\x1a\x45\xdf\xa3", 4)) {
    return ctui_wm_meta_mkv;
  }

  if (!memcmp(h, "\x30\x26\xb2\x75\x8e\x66\xcf\x11", 8)) {
    return ctui_wm_meta_asf;
  }

  if (at || (h[0] == 0xFF && (h[1] & 0xE0) == 0xE0)) {
    return ctui_wm_meta_mp3;
  }

  return NULL;
}

static int is_type(const char *mime, const char *major) {
  size_t len = strlen(major);
  return mime && !strncmp(mime, major, len) && mime[len] == '/';
}

/* the audio types a reader here takes (globs2's names; a tracker module,
 * MIDI or a playlist isn't opened: FL Studio's thousands of .fst presets
 * are audio/x-mod by name) */
static const char *const AUDIO[] = {"audio/mpeg",        "audio/mp2",
                                    "audio/flac",        "audio/x-flac",
                                    "audio/ogg",         "audio/x-vorbis+ogg",
                                    "audio/x-opus+ogg",  "audio/x-flac+ogg",
                                    "audio/x-speex+ogg", "audio/x-speex",
                                    "audio/mp4",         "audio/x-m4a",
                                    "audio/x-m4b",       "audio/vnd.wave",
                                    "audio/x-wav",       "audio/wav",
                                    "audio/x-aiff",      "audio/x-aifc",
                                    "audio/aiff",        "audio/x-ape",
                                    "audio/x-wavpack",   "audio/x-musepack",
                                    "audio/matroska",    "audio/x-matroska",
                                    "audio/webm",        "audio/x-ms-wma",
                                    "audio/x-ms-asf",    NULL};

/* the videos: MPEG-4 / QuickTime, Matroska / WebM */
static const char *const VIDEO[] = {"video/mp4",
                                    "video/x-m4v",
                                    "video/quicktime",
                                    "video/3gpp",
                                    "video/3gpp2",
                                    "video/matroska",
                                    "video/x-matroska",
                                    "video/matroska-3d",
                                    "video/webm",
                                    "video/vnd.avi",
                                    "video/x-msvideo",
                                    "video/avi",
                                    "video/x-ms-wmv",
                                    "video/x-ms-asf",
                                    "application/vnd.ms-asf",
                                    NULL};

static const char *const MARKDOWN[] = {"text/markdown", "text/x-markdown",
                                       NULL};

/* the zip-based documents office.c reads */
static const char *const DOCS[] = {
    "application/vnd.openxmlformats-officedocument.wordprocessingml.document",
    "application/vnd.openxmlformats-officedocument.spreadsheetml.sheet",
    "application/vnd.openxmlformats-officedocument.presentationml.presentation",
    "application/vnd.oasis.opendocument.text",
    "application/vnd.oasis.opendocument.spreadsheet",
    "application/vnd.oasis.opendocument.presentation",
    "application/vnd.oasis.opendocument.graphics",
    "application/epub+zip",
    NULL};

static const char *const FONT[] = {"font/ttf",
                                   "font/otf",
                                   "font/collection",
                                   "font/woff",
                                   "font/sfnt",
                                   "application/x-font-ttf",
                                   "application/x-font-otf",
                                   "application/vnd.ms-opentype",
                                   NULL};

static int in(const char *const *list, const char *mime) {
  for (int i = 0; mime && list[i]; i++) {
    if (!strcmp(mime, list[i])) {
      return 1;
    }
  }

  return 0;
}

const char *ctui_wm_meta_kind(const char *name, const char *mime) {
  if (in(AUDIO, mime)) {
    return "audio";
  }

  if (is_type(mime, "image") && !strstr(mime, "svg")) {
    return "image";
  }

  if (in(VIDEO, mime)) {
    return "video";
  }

  if (in(MARKDOWN, mime)) {
    return "markdown";
  }

  if (mime && !strcmp(mime, "application/pdf")) {
    return "pdf";
  }

  if (in(DOCS, mime)) {
    return "document";
  }

  if (mime && !strcmp(mime, "application/x-bittorrent")) {
    return "torrent";
  }

  /* globs2 gives .otf to ODF's formula templates as much as to fonts (at
   * the same weight, magic deciding): it's a font near enough always */
  const char *dot = name ? strrchr(name, '.') : NULL;
  if (in(FONT, mime) || (dot && !strcasecmp(dot, ".otf"))) {
    return "font";
  }

  return NULL;
}

/* what's derived once the provider is done: the year from the date, the
 * average bitrate from the size (a lossless file's, a WAV's) */
static void finish(META_REC *record, long long size) {
  if (record->text[META_DATE] && !record->v[META_YEAR].has) {
    const char *date = record->text[META_DATE];
    while (*date && (*date < '0' || *date > '9')) {
      date++;
    }

    int y = 0;
    int slot = 0;

    for (; slot < 4 && date[slot] >= '0' && date[slot] <= '9'; slot++) {
      y = y * 10 + date[slot] - '0';
    }

    if (slot == 4) {
      ctui_wm_meta_num(record, META_YEAR, y);
    }
  }

  if (!record->v[META_BITRATE].has && record->v[META_LENGTH].n > 0 &&
      (!strcmp(record->pub.kind, "audio") ||
       !strcmp(record->pub.kind, "video"))) {
    ctui_wm_meta_num(
        record, META_BITRATE,
        (long long)((double)size * 8 / record->v[META_LENGTH].n / 1000 + 0.5));
  }

  record->pub.cover = record->cover;
  record->pub.cover_mime = record->cover ? record->cover_mime : NULL;
}

int ctui_wm_meta_read_src(const META_SRC *source, const char *name,
                          const char *mime, int flags, META_REC **out,
                          char *err, size_t err_cap) {
  *out = NULL;
  const char *kind = ctui_wm_meta_kind(name, mime);

  if (!kind) {
    return 1;
  }

  META_REC *record = calloc(1, sizeof *record);
  if (!record) {
    snprintf(err, err_cap, "no memory");
    return -1;
  }

  record->flags = flags;
  record->pub.kind = kind;
  record->pub.v = record->v;
  int rc;

  if (!strcmp(kind, "image")) {
    rc = ctui_wm_meta_image(record, source);
  }

  else if (!strcmp(kind, "markdown")) {
    rc = ctui_wm_meta_markdown(record, source);
  }

  else if (!strcmp(kind, "pdf")) {
    rc = ctui_wm_meta_pdf(record, source);
  }

  else if (!strcmp(kind, "font")) {
    rc = ctui_wm_meta_font(record, source);
  }

  else if (!strcmp(kind, "document")) {
    rc = ctui_wm_meta_office(record, source, mime);
  }

  else if (!strcmp(kind, "torrent")) {
    rc = ctui_wm_meta_torrent(record, source);
  }

  else if (!strcmp(kind, "video")) {
    unsigned char h[12] = {0};
    ctui_wm_meta_src_read(source, 0, h, sizeof h);
    rc = !memcmp(h, "\x1a\x45\xdf\xa3", 4) ? ctui_wm_meta_mkv(record, source)
         : !memcmp(h, "RIFF", 4)           ? ctui_wm_meta_avi(record, source)
         : !memcmp(h, "\x30\x26\xb2\x75", 4)
             ? ctui_wm_meta_asf(record, source)
             : ctui_wm_meta_mp4_video(record, source);
  }

  else {
    int (*read)(META_REC *, const META_SRC *) = by_magic(source);
    const char *dot = name ? strrchr(name, '/') : NULL;

    dot = strrchr(dot ? dot : name ? name : "", '.');
    for (size_t i = 0; !read && dot && i < sizeof BY_EXT / sizeof *BY_EXT;
         i++) {
      if (!strcasecmp(dot + 1, BY_EXT[i].ext)) {
        read = BY_EXT[i].read;
      }
    }

    rc = read ? read(record, source) : -1;
    if (rc != 0) {
      /* tags a reader for its format may not have looked for */
      rc = ctui_wm_meta_tail_tags(record, source, NULL);
    }
  }

  if (rc != 0) {
    snprintf(err, err_cap, "not %s it can read",
             !strcmp(kind, "image")      ? "a picture kind"
             : !strcmp(kind, "video")    ? "a video format"
             : !strcmp(kind, "pdf")      ? "a PDF"
             : !strcmp(kind, "font")     ? "a font format"
             : !strcmp(kind, "document") ? "a document format"
             : !strcmp(kind, "torrent")  ? "a torrent"
                                         : "an audio format");
    ctui_wm_meta_free(&record->pub);
    return -1;
  }

  finish(record, source->size);
  *out = record;
  return 0;
}

void ctui_wm_meta_free(CTUI_WM_META_REC *pub) {
  META_REC *record = (META_REC *)pub;
  if (!record) {
    return;
  }

  for (int i = 0; i < META_NFIELDS; i++) {
    free(record->text[i]);
  }

  free(record->cover);
  free(record);
}
