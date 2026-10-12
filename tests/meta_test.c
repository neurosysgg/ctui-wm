/* plugins/meta's readers (notes/files-search.md f2): the files in
 * tests/data/meta (ctui-mus's fuzz seeds: a file per container, made by
 * real encoders) read field by field, from memory and through a file;
 * then what they don't have, built here byte by byte: ID3v2.2-2.4's
 * encodings, unsynchronisation, an extended header and genre codes,
 * ID3v1.1's track and Windows-1252, APEv2 over ID3v1, a Xing header's
 * length, a front cover over another, an Ogg comment over several pages,
 * RIFF INFO; videos (f3: MP4, a fragmented one, Matroska, WebM, AVI;
 * made by ffmpeg) and markdown's front matter (YAML, TOML, headings);
 * every input cut short at every length without a fault (the fuzzer goes
 * further: tools/fuzz/meta.c). */
#define _GNU_SOURCE

#include "meta.h"

#include "ctui.h"
#include "ctui_test.h"

#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <zlib.h>

static unsigned char *slurp(const char *name, size_t *n) {
  char path[256];
  snprintf(path, sizeof path, "tests/data/meta/%s", name);
  FILE *f = fopen(path, "rb");
  if (!f) {
    *n = 0;
    return NULL;
  }
  unsigned char *b = malloc(1 << 20);
  *n = b ? fread(b, 1, 1 << 20, f) : 0;
  fclose(f);
  return b;
}

/* buf read as name says (mime: its type by name) */
static META_REC *read_mem(const unsigned char *b, size_t n, const char *name,
                          const char *mime, int flags) {
  META_SRC s = {-1, b, (long long)n};
  META_REC *r = NULL;
  char err[256];
  ctui_wm_meta_read_src(&s, name, mime, flags, &r, err, sizeof err);
  return r;
}

static META_REC *read_file(const char *name, const char *mime, int flags) {
  size_t n;
  unsigned char *b = slurp(name, &n);
  META_REC *r = b ? read_mem(b, n, name, mime, flags) : NULL;
  free(b);
  return r;
}

static const char *txt(const META_REC *r, int f) {
  return r && r->v[f].has && r->v[f].s ? r->v[f].s : "";
}

static long long num(const META_REC *r, int f) {
  return r && r->v[f].has ? r->v[f].n : -1;
}

static void test_fixtures(void) {
  META_REC *r = read_file("tagged.flac", "audio/flac", 0);
  CTUI_TEST_ASSERT(r && !strcmp(txt(r, META_TITLE), "seed") &&
                       !strcmp(txt(r, META_CODEC), "FLAC") &&
                       num(r, META_SAMPLERATE) == 8000 &&
                       num(r, META_CHANNELS) == 1 && num(r, META_BITS) == 16,
                   "FLAC: STREAMINFO and the Vorbis comment");
  ctui_wm_meta_free(r ? &r->pub : NULL);

  r = read_file("tagged.opus", "audio/x-opus+ogg", 0);
  CTUI_TEST_ASSERT(r && !strcmp(txt(r, META_TITLE), "Opus Title") &&
                       !strcmp(txt(r, META_ARTIST), "Opus Artist") &&
                       num(r, META_TRACK) == 3 &&
                       !strcmp(txt(r, META_CODEC), "Opus") &&
                       num(r, META_SAMPLERATE) == 48000 &&
                       num(r, META_CHANNELS) == 2 && num(r, META_LENGTH) == 1,
                   "Opus: OpusHead, OpusTags, the last granule (%s %lld)",
                   txt(r, META_TITLE), num(r, META_LENGTH));
  ctui_wm_meta_free(r ? &r->pub : NULL);

  r = read_file("vorbis.ogg", "audio/x-vorbis+ogg", 0);
  CTUI_TEST_ASSERT(r && !strcmp(txt(r, META_TITLE), "Vorbis Title") &&
                       num(r, META_YEAR) == 2019 &&
                       !strcmp(txt(r, META_CODEC), "Vorbis") &&
                       num(r, META_SAMPLERATE) == 44100,
                   "Vorbis: its id header, comments, the year from DATE");
  ctui_wm_meta_free(r ? &r->pub : NULL);

  r = read_file("cover.ogg", "audio/x-vorbis+ogg", 0);
  CTUI_TEST_ASSERT(r && num(r, META_COVER) == 1 && !r->pub.cover,
                   "a cover not asked for: there, not read");
  ctui_wm_meta_free(r ? &r->pub : NULL);
  r = read_file("cover.ogg", "audio/x-vorbis+ogg", CTUI_WM_META_COVER);
  CTUI_TEST_ASSERT(r && r->pub.cover && r->pub.cover_len == 69 &&
                       !strcmp(r->pub.cover_mime, "image/png") &&
                       !memcmp(r->pub.cover, "\x89PNG", 4),
                   "METADATA_BLOCK_PICTURE's base64 decoded");
  ctui_wm_meta_free(r ? &r->pub : NULL);

  r = read_file("lc.m4a", "audio/mp4", CTUI_WM_META_COVER);
  CTUI_TEST_ASSERT(r && !strcmp(txt(r, META_TITLE), "LC Title") &&
                       !strcmp(txt(r, META_ALBUMARTIST), "LC Band") &&
                       !strcmp(txt(r, META_GENRE), "Electronic") &&
                       num(r, META_TRACK) == 4 && num(r, META_DISC) == 2 &&
                       num(r, META_YEAR) == 2024 &&
                       !strcmp(txt(r, META_CODEC), "AAC") &&
                       num(r, META_SAMPLERATE) == 44100 && r->pub.cover &&
                       !strcmp(r->pub.cover_mime, "image/png"),
                   "MP4: ilst's items, mp4a, covr");
  ctui_wm_meta_free(r ? &r->pub : NULL);

  r = read_file("frag.m4a", "audio/mp4", 0);
  CTUI_TEST_ASSERT(r && num(r, META_LENGTH) == 1 &&
                       !strcmp(txt(r, META_TITLE), "LC Title"),
                   "a fragmented MP4: its length from the trun boxes");
  ctui_wm_meta_free(r ? &r->pub : NULL);

  r = read_file("mp3inmp4.m4a", "audio/mp4", 0);
  CTUI_TEST_ASSERT(r && !strcmp(txt(r, META_CODEC), "MP3"),
                   "mp4a holding MP3: esds' object type says so");
  ctui_wm_meta_free(r ? &r->pub : NULL);

  r = read_file("alac24.m4a", "audio/mp4", 0);
  CTUI_TEST_ASSERT(
      r && !strcmp(txt(r, META_CODEC), "ALAC") && num(r, META_BITS) == 24 &&
          num(r, META_SAMPLERATE) == 48000 && num(r, META_CHANNELS) == 1,
      "ALAC: its own config's depth and rate");
  ctui_wm_meta_free(r ? &r->pub : NULL);

  r = read_file("id3.mp3", "audio/mpeg", 0);
  CTUI_TEST_ASSERT(r && !strcmp(txt(r, META_TITLE), "seed") &&
                       !strcmp(txt(r, META_CODEC), "MP3") &&
                       num(r, META_SAMPLERATE) == 8000 &&
                       num(r, META_BITRATE) > 0,
                   "MP3: ID3v2, the first frame");
  ctui_wm_meta_free(r ? &r->pub : NULL);

  r = read_file("info.wav", "audio/vnd.wave", 0);
  CTUI_TEST_ASSERT(r && !strcmp(txt(r, META_TITLE), "T") &&
                       !strcmp(txt(r, META_ARTIST), "A") &&
                       !strcmp(txt(r, META_CODEC), "PCM") &&
                       num(r, META_BITS) == 16,
                   "WAV: fmt and LIST INFO");
  ctui_wm_meta_free(r ? &r->pub : NULL);

  r = read_file("f32.wav", "audio/vnd.wave", 0);
  CTUI_TEST_ASSERT(r && num(r, META_BITS) == 32 &&
                       !strcmp(txt(r, META_CODEC), "PCM"),
                   "WAV: float samples are PCM too");
  ctui_wm_meta_free(r ? &r->pub : NULL);

  r = read_file("id3.aiff", "audio/x-aiff", 0);
  CTUI_TEST_ASSERT(r && !strcmp(txt(r, META_TITLE), "T") &&
                       num(r, META_SAMPLERATE) == 8000 &&
                       num(r, META_BITS) == 16,
                   "AIFF: COMM's 80-bit rate, an ID3 chunk");
  ctui_wm_meta_free(r ? &r->pub : NULL);

  r = read_file("sowt.aifc", "audio/x-aifc", 0);
  CTUI_TEST_ASSERT(r && !strcmp(txt(r, META_CODEC), "PCM"),
                   "AIFC: sowt is PCM");
  ctui_wm_meta_free(r ? &r->pub : NULL);

  r = read_file("tagged.ape", "audio/x-ape", CTUI_WM_META_COVER);
  CTUI_TEST_ASSERT(r && !strcmp(txt(r, META_TITLE), "Tagged Sine") &&
                       !strcmp(txt(r, META_ALBUMARTIST), "Various") &&
                       num(r, META_TRACK) == 3 && num(r, META_DISC) == 2 &&
                       num(r, META_YEAR) == 2026 &&
                       !strcmp(txt(r, META_CODEC), "APE") &&
                       num(r, META_BITS) == 8 && r->pub.cover,
                   "APE: its header and APEv2's items, a cover");
  ctui_wm_meta_free(r ? &r->pub : NULL);

  r = read_file("float.ape", "audio/x-ape", 0);
  CTUI_TEST_ASSERT(r && num(r, META_BITS) == 32, "APE: MACF, the float one");
  ctui_wm_meta_free(r ? &r->pub : NULL);

  static const char *const PICS[][2] = {{"small.jpg", "image/jpeg"},
                                        {"small.png", "image/png"},
                                        {"small.bmp", "image/bmp"},
                                        {"lossy.webp", "image/webp"},
                                        {"alpha.webp", "image/webp"}};
  for (size_t i = 0; i < sizeof PICS / sizeof *PICS; i++) {
    r = read_file(PICS[i][0], PICS[i][1], 0);
    CTUI_TEST_ASSERT(r && !strcmp(r->pub.kind, "image") &&
                         num(r, META_WIDTH) == 16 && num(r, META_HEIGHT) == 8,
                     "%s: 16 x 8 (%lld x %lld)", PICS[i][0], num(r, META_WIDTH),
                     num(r, META_HEIGHT));
    ctui_wm_meta_free(r ? &r->pub : NULL);
  }
  r = read_file("lossless.webp", "image/webp", 0);
  CTUI_TEST_ASSERT(r && num(r, META_WIDTH) == 2 && num(r, META_HEIGHT) == 1,
                   "VP8L's packed size");
  ctui_wm_meta_free(r ? &r->pub : NULL);
}

static void test_kinds(void) {
  CTUI_TEST_ASSERT(
      !strcmp(ctui_wm_meta_kind("a.flac", "audio/flac"), "audio") &&
          !strcmp(ctui_wm_meta_kind("a.jpg", "image/jpeg"), "image"),
      "audio and pictures are taken");
  CTUI_TEST_ASSERT(!ctui_wm_meta_kind("a.m3u", "audio/x-mpegurl") &&
                       !ctui_wm_meta_kind("a.pls", "audio/x-scpls") &&
                       !ctui_wm_meta_kind("a.mid", "audio/midi") &&
                       !ctui_wm_meta_kind("a.svg", "image/svg+xml") &&
                       !ctui_wm_meta_kind("a.txt", "text/plain") &&
                       !ctui_wm_meta_kind("a.mpg", "video/mpeg"),
                   "playlists, MIDI, SVG, text and MPEG-PS aren't");
  CTUI_TEST_ASSERT(
      !strcmp(ctui_wm_meta_kind("a.mkv", "video/matroska"), "video") &&
          !strcmp(ctui_wm_meta_kind("a.avi", "video/vnd.avi"), "video") &&
          !strcmp(ctui_wm_meta_kind("a.mka", "audio/matroska"), "audio") &&
          !strcmp(ctui_wm_meta_kind("a.md", "text/markdown"), "markdown"),
      "videos, Matroska's audio and markdown are");
  META_SRC s = {-1, (const unsigned char *)"hello", 5};
  META_REC *r = NULL;
  char err[128] = "";
  CTUI_TEST_ASSERT(ctui_wm_meta_read_src(&s, "a.txt", "text/plain", 0, &r, err,
                                         sizeof err) == 1 &&
                       !r,
                   "no provider: 1");
  CTUI_TEST_ASSERT(ctui_wm_meta_read_src(&s, "a.flac", "audio/flac", 0, &r, err,
                                         sizeof err) == -1 &&
                       !r && strstr(err, "audio"),
                   "not what its name says: -1 (%s)", err);

  /* through a file, as the plugin reads (pread: the offset untouched) */
  int fd = open("tests/data/meta/lc.m4a", O_RDONLY);
  CTUI_TEST_ASSERT(fd >= 0, "the fixture opens");
  if (fd < 0) {
    return;
  }
  long long size = lseek(fd, 0, SEEK_END);
  lseek(fd, 3, SEEK_SET);
  META_SRC f = {fd, NULL, size};
  int rc =
      ctui_wm_meta_read_src(&f, "lc.m4a", "audio/mp4", 0, &r, err, sizeof err);
  CTUI_TEST_ASSERT(rc == 0 && !strcmp(txt(r, META_ARTIST), "LC Artist") &&
                       lseek(fd, 0, SEEK_CUR) == 3,
                   "from a file descriptor, its offset left alone");
  ctui_wm_meta_free(r ? &r->pub : NULL);
  close(fd);
}

/* --- built here --- */

typedef struct {
  unsigned char *b;
  size_t n, cap;
} BYTES;

static void put(BYTES *o, const void *p, size_t n) {
  if (o->n + n > o->cap) {
    o->cap = (o->n + n) * 2 + 64;
    o->b = realloc(o->b, o->cap);
  }
  memcpy(o->b + o->n, p, n);
  o->n += n;
}

static void put_s(BYTES *o, const char *s) { put(o, s, strlen(s)); }

static void put_be32(BYTES *o, uint32_t v) {
  unsigned char b[4] = {(unsigned char)(v >> 24), (unsigned char)(v >> 16),
                        (unsigned char)(v >> 8), (unsigned char)v};
  put(o, b, 4);
}

static void put_le32(BYTES *o, uint32_t v) {
  unsigned char b[4] = {(unsigned char)v, (unsigned char)(v >> 8),
                        (unsigned char)(v >> 16), (unsigned char)(v >> 24)};
  put(o, b, 4);
}

static void put_synchsafe(BYTES *o, uint32_t v) {
  unsigned char b[4] = {
      (unsigned char)((v >> 21) & 0x7F), (unsigned char)((v >> 14) & 0x7F),
      (unsigned char)((v >> 7) & 0x7F), (unsigned char)(v & 0x7F)};
  put(o, b, 4);
}

/* an ID3v2 frame: id, body (encoding byte included) */
static void frame(BYTES *o, int major, const char *id, const void *body,
                  size_t n) {
  if (major == 2) {
    put(o, id, 3);
    unsigned char sz[3] = {(unsigned char)(n >> 16), (unsigned char)(n >> 8),
                           (unsigned char)n};
    put(o, sz, 3);
  } else {
    put(o, id, 4);
    if (major == 4) {
      put_synchsafe(o, (uint32_t)n);
    } else {
      put_be32(o, (uint32_t)n);
    }
    put(o, "\0\0", 2);
  }
  put(o, body, n);
}

static void id3_header(BYTES *o, int major, int flags, size_t size) {
  put_s(o, "ID3");
  unsigned char h[3] = {(unsigned char)major, 0, (unsigned char)flags};
  put(o, h, 3);
  put_synchsafe(o, (uint32_t)size);
}

/* an MPEG-1 layer III frame of 128 kbit/s at 44.1 kHz, stereo: 417 bytes;
 * xing: a Xing header in it counting frames */
static void mp3_frame(BYTES *o, long xing) {
  unsigned char f[417] = {0xFF, 0xFB, 0x90, 0x00};
  if (xing >= 0) {
    memcpy(f + 4 + 32, "Xing\0\0\0\x01", 8);
    f[4 + 32 + 8] = (unsigned char)(xing >> 24);
    f[4 + 32 + 9] = (unsigned char)(xing >> 16);
    f[4 + 32 + 10] = (unsigned char)(xing >> 8);
    f[4 + 32 + 11] = (unsigned char)xing;
  }
  put(o, f, sizeof f);
}

static void test_id3(void) {
  /* v2.3: UTF-16 with a BOM (an astral character, a surrogate pair),
   * TCON as "(17)", TYER, TRCK "3/12", an extended header */
  BYTES t = {0};
  static const unsigned char TITLE16[] = {1,    0xFF, 0xFE, 'H',  0, 'i', 0,
                                          0x3D, 0xD8, 0x00, 0xDE, 0, 0};
  frame(&t, 3, "TIT2", TITLE16, sizeof TITLE16);
  frame(&t, 3, "TCON", "\0(17)", 5);
  frame(&t, 3, "TYER",
        "\0"
        "1999",
        5);
  frame(&t, 3, "TRCK",
        "\0"
        "3/12",
        5);
  frame(&t, 3, "TPE2", "\0Band", 5);
  BYTES f = {0};
  id3_header(&f, 3, 0x40, 10 + t.n);
  put_be32(&f, 6);
  put(&f, "\0\0\0\0\0\0", 6);
  put(&f, t.b, t.n);
  mp3_frame(&f, -1);
  mp3_frame(&f, -1);
  META_REC *r = read_mem(f.b, f.n, "a.mp3", "audio/mpeg", 0);
  CTUI_TEST_ASSERT(
      r && !strcmp(txt(r, META_TITLE), "Hi\xF0\x9F\x98\x80") &&
          !strcmp(txt(r, META_GENRE), "Rock") &&
          !strcmp(txt(r, META_DATE), "1999") && num(r, META_TRACK) == 3 &&
          !strcmp(txt(r, META_ALBUMARTIST), "Band") &&
          num(r, META_BITRATE) == 128 && num(r, META_SAMPLERATE) == 44100,
      "v2.3: UTF-16 (%s), (17), TYER, 3/12, an extended header",
      txt(r, META_TITLE));
  ctui_wm_meta_free(r ? &r->pub : NULL);

  /* v2.4: UTF-8, TDRC over TYER whichever comes first, genre "17" and
   * "(17)Custom", a frame with a data length indicator; a Xing header */
  free(t.b);
  t = (BYTES){0};
  frame(&t, 4, "TYER",
        "\0"
        "1990",
        5);
  frame(&t, 4, "TDRC",
        "\x03"
        "2001-05-06",
        11);
  frame(&t, 4, "TCON",
        "\x03"
        "(17)Custom",
        11);
  frame(&t, 4, "TALB",
        "\x03"
        "Caf\xC3\xA9",
        6);
  frame(&t, 4, "TPE1", "\x02\0A\0B", 5); /* UTF-16BE, no BOM */
  free(f.b);
  f = (BYTES){0};
  id3_header(&f, 4, 0, t.n + 20);
  put(&f, t.b, t.n);
  put(&f, "\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0", 20); /* padding */
  mp3_frame(&f, 1000);
  mp3_frame(&f, -1);
  r = read_mem(f.b, f.n, "a.mp3", "audio/mpeg", 0);
  CTUI_TEST_ASSERT(r && !strcmp(txt(r, META_DATE), "2001-05-06") &&
                       num(r, META_YEAR) == 2001 &&
                       !strcmp(txt(r, META_GENRE), "Custom") &&
                       !strcmp(txt(r, META_ALBUM), "Caf\xC3\xA9") &&
                       !strcmp(txt(r, META_ARTIST), "AB"),
                   "v2.4: UTF-8, UTF-16BE, TDRC over TYER, (17)Custom");
  /* 1000 frames of 1152 samples at 44.1 kHz: 26.1 s */
  CTUI_TEST_ASSERT(r && num(r, META_LENGTH) == 26,
                   "the Xing header's frame count: %lld s",
                   num(r, META_LENGTH));
  ctui_wm_meta_free(r ? &r->pub : NULL);

  /* v2.2: three-letter frames, PIC */
  free(t.b);
  t = (BYTES){0};
  frame(&t, 2, "TT2", "\0Old", 4);
  frame(&t, 2, "TCO",
        "\0"
        "8",
        2);
  static const unsigned char PIC[] = {0, 'P',  'N', 'G', 3,  'd',
                                      0, 0x89, 'P', 'N', 'G'};
  frame(&t, 2, "PIC", PIC, sizeof PIC);
  free(f.b);
  f = (BYTES){0};
  id3_header(&f, 2, 0, t.n);
  put(&f, t.b, t.n);
  mp3_frame(&f, -1);
  mp3_frame(&f, -1);
  r = read_mem(f.b, f.n, "a.mp3", "audio/mpeg", CTUI_WM_META_COVER);
  CTUI_TEST_ASSERT(r && !strcmp(txt(r, META_TITLE), "Old") &&
                       !strcmp(txt(r, META_GENRE), "Jazz") && r->pub.cover &&
                       r->pub.cover_len == 4 &&
                       !strcmp(r->pub.cover_mime, "image/png"),
                   "v2.2: TT2, TCO's \"8\", PIC");
  ctui_wm_meta_free(r ? &r->pub : NULL);

  /* the whole tag unsynchronised (v2.3): FF 00 back to FF */
  free(t.b);
  t = (BYTES){0};
  frame(&t, 3, "TIT2", "\0\xFF\0x", 4); /* "ÿx" once undone: 3 bytes */
  /* the frame's size counts the undone body: 3 */
  t.b[7] = 3;
  free(f.b);
  f = (BYTES){0};
  id3_header(&f, 3, 0x80, t.n);
  put(&f, t.b, t.n);
  mp3_frame(&f, -1);
  mp3_frame(&f, -1);
  r = read_mem(f.b, f.n, "a.mp3", "audio/mpeg", 0);
  CTUI_TEST_ASSERT(r && !strcmp(txt(r, META_TITLE), "\xC3\xBFx"),
                   "unsynchronisation undone (%s)", txt(r, META_TITLE));
  ctui_wm_meta_free(r ? &r->pub : NULL);

  /* ID3v1.1 alone: a track, Windows-1252 (0x92 a ’), a genre; APEv2
   * before it wins where both say */
  free(f.b);
  f = (BYTES){0};
  mp3_frame(&f, -1);
  mp3_frame(&f, -1);
  BYTES ape = {0};
  put_le32(&ape, 9);
  put_le32(&ape, 0);
  put(&ape, "Title\0Ape Title", 15);
  BYTES tag = {0};
  put(&tag, "APETAGEX", 8);
  put_le32(&tag, 2000);
  put_le32(&tag, (uint32_t)ape.n + 32);
  put_le32(&tag, 1);
  put_le32(&tag, 0);
  put(&tag, "\0\0\0\0\0\0\0\0", 8);
  put(&f, ape.b, ape.n);
  put(&f, tag.b, tag.n);
  unsigned char v1[128] = "TAG";
  memcpy(v1 + 3, "V1 Title", 8);
  memcpy(v1 + 33, "It\x92s", 4);
  memcpy(v1 + 93, "1987", 4);
  v1[126] = 7;
  v1[127] = 17;
  put(&f, v1, sizeof v1);
  r = read_mem(f.b, f.n, "a.mp3", "audio/mpeg", 0);
  CTUI_TEST_ASSERT(r && !strcmp(txt(r, META_TITLE), "Ape Title") &&
                       !strcmp(txt(r, META_ARTIST), "It\xE2\x80\x99s") &&
                       num(r, META_TRACK) == 7 && num(r, META_YEAR) == 1987 &&
                       !strcmp(txt(r, META_GENRE), "Rock"),
                   "APEv2 over ID3v1.1; 1252's quote (%s)",
                   txt(r, META_ARTIST));
  ctui_wm_meta_free(r ? &r->pub : NULL);
  free(ape.b);
  free(tag.b);
  free(t.b);
  free(f.b);
}

/* a FLAC PICTURE block's body: type, MIME, no description, the bytes */
static void flac_picture(BYTES *o, uint32_t type, const char *data) {
  BYTES p = {0};
  put_be32(&p, type);
  put_be32(&p, 9);
  put_s(&p, "image/png");
  put_be32(&p, 0);
  put(&p, "\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0", 16);
  put_be32(&p, (uint32_t)strlen(data));
  put_s(&p, data);
  unsigned char h[4] = {6, (unsigned char)(p.n >> 16),
                        (unsigned char)(p.n >> 8), (unsigned char)p.n};
  put(o, h, 4);
  put(o, p.b, p.n);
  free(p.b);
}

static void test_flac_ogg(void) {
  BYTES f = {0};
  put_s(&f, "fLaC");
  unsigned char si[4 + 34] = {0, 0, 0, 34};
  /* 44100 Hz (0x0AC44), 2 channels, 16 bits, 441000 samples */
  si[4 + 10] = 0x0A;
  si[4 + 11] = 0xC4;
  si[4 + 12] = 0x40 | (1 << 1) | 0;
  si[4 + 13] = 0xF0;
  si[4 + 14] = 0x00;
  si[4 + 15] = 0x06;
  si[4 + 16] = 0xBA;
  si[4 + 17] = 0xA8;
  put(&f, si, sizeof si);
  flac_picture(&f, 4, "back");
  flac_picture(&f, 3, "front");
  size_t last = f.n;
  flac_picture(&f, 5, "leaflet");
  f.b[last] |= 0x80; /* the last block */
  META_REC *r = read_mem(f.b, f.n, "a.flac", "audio/flac", CTUI_WM_META_COVER);
  CTUI_TEST_ASSERT(r && num(r, META_SAMPLERATE) == 44100 &&
                       num(r, META_CHANNELS) == 2 && num(r, META_BITS) == 16 &&
                       num(r, META_LENGTH) == 10 && r->pub.cover &&
                       r->pub.cover_len == 5 &&
                       !memcmp(r->pub.cover, "front", 5),
                   "FLAC: STREAMINFO's bits, the front cover over others");
  CTUI_TEST_ASSERT(r && num(r, META_BITRATE) == 0 && r->v[META_BITRATE].has,
                   "the average bitrate from the size (0 kbit/s here)");
  ctui_wm_meta_free(r ? &r->pub : NULL);
  free(f.b);

  /* an Ogg Vorbis stream whose comment packet runs over three pages */
  BYTES c = {0};
  put_s(&c, "\x03vorbis");
  put_le32(&c, 3);
  put_s(&c, "fix");
  put_le32(&c, 2);
  char big[600];
  memset(big, 'x', sizeof big);
  memcpy(big, "COMMENT=", 8);
  put_le32(&c, sizeof big);
  put(&c, big, sizeof big);
  put_le32(&c, 13);
  put_s(&c, "ARTIST=Pages");
  put(&c, "\x01", 1);
  unsigned char id[30] = "\x01vorbis";
  id[11] = 2;
  id[12] = 0x44;
  id[13] = 0xAC; /* 44100 */
  BYTES o = {0};
  for (int page = 0; page < 5; page++) {
    const unsigned char *body = page == 0 ? id : c.b + (page - 1) * 255;
    size_t n = page == 0  ? sizeof id
               : page < 4 ? (c.n - (size_t)(page - 1) * 255 > 255
                                 ? 255
                                 : c.n - (size_t)(page - 1) * 255)
                          : 0;
    unsigned char h[28] = "OggS";
    long long granule = page == 4 ? 441000 : 0;
    for (int k = 0; k < 8; k++) {
      h[6 + k] = (unsigned char)(granule >> (8 * k));
    }
    h[14] = 7; /* the serial */
    h[26] = 1;
    h[27] = (unsigned char)(page == 4 ? 0 : n);
    put(&o, h, sizeof h);
    if (page < 4) {
      put(&o, body, n);
    }
  }
  r = read_mem(o.b, o.n, "a.ogg", "audio/x-vorbis+ogg", 0);
  CTUI_TEST_ASSERT(r && !strcmp(txt(r, META_ARTIST), "Pages") &&
                       num(r, META_CHANNELS) == 2 && num(r, META_LENGTH) == 10,
                   "Ogg: a comment over three pages, the length (%s %lld)",
                   txt(r, META_ARTIST), num(r, META_LENGTH));
  ctui_wm_meta_free(r ? &r->pub : NULL);
  free(c.b);
  free(o.b);
}

static void test_riff(void) {
  BYTES w = {0}, list = {0};
  put_s(&list, "INFO");
  put_s(&list, "INAM");
  put_le32(&list, 7);
  put(&list,
      "Ca\xEF"
      "d\xE9s\0",
      8); /* padded to even */
  put_s(&list, "ICRD");
  put_le32(&list, 4);
  put_s(&list, "1975");
  put_s(&w, "RIFF");
  put_le32(&w, 0);
  put_s(&w, "WAVE");
  put_s(&w, "fmt ");
  put_le32(&w, 16);
  static const unsigned char FMT[16] = {1,    0,    2, 0, 0x44, 0xAC, 0,  0,
                                        0x10, 0xB1, 2, 0, 4,    0,    16, 0};
  put(&w, FMT, sizeof FMT);
  put_s(&w, "LIST");
  put_le32(&w, (uint32_t)list.n);
  put(&w, list.b, list.n);
  put_s(&w, "data");
  put_le32(&w, 176400 * 3); /* says 3 s, holds 1: cut short */
  unsigned char *second = calloc(176400, 1);
  put(&w, second, 176400);
  free(second);
  META_REC *r = read_mem(w.b, w.n, "a.wav", "audio/vnd.wave", 0);
  CTUI_TEST_ASSERT(r &&
                       !strcmp(txt(r, META_TITLE), "Ca\xC3\xAF"
                                                   "d\xC3\xA9s") &&
                       num(r, META_YEAR) == 1975 && num(r, META_LENGTH) == 1 &&
                       num(r, META_BITS) == 16,
                   "WAV: INFO in Latin-1, a cut-short file's length what it "
                   "holds (%s)",
                   txt(r, META_TITLE));
  ctui_wm_meta_free(r ? &r->pub : NULL);
  free(w.b);
  free(list.b);
}

static void test_video(void) {
  META_REC *r = read_file("h264.mp4", "video/mp4", 0);
  CTUI_TEST_ASSERT(r && !strcmp(r->pub.kind, "video") &&
                       !strcmp(txt(r, META_VCODEC), "H264") &&
                       num(r, META_WIDTH) == 64 && num(r, META_HEIGHT) == 48 &&
                       num(r, META_FPS) == 25 && num(r, META_LENGTH) == 2 &&
                       !strcmp(txt(r, META_CODEC), "AAC") &&
                       num(r, META_SAMPLERATE) == 44100 &&
                       !strcmp(txt(r, META_TITLE), "Clip Title") &&
                       num(r, META_YEAR) == 2024 && num(r, META_BITRATE) > 0,
                   "MP4: H.264 and AAC, its tags (%s %lldx%lld %lld fps)",
                   txt(r, META_VCODEC), num(r, META_WIDTH), num(r, META_HEIGHT),
                   num(r, META_FPS));
  ctui_wm_meta_free(r ? &r->pub : NULL);

  r = read_file("av1frag.mp4", "video/mp4", 0);
  CTUI_TEST_ASSERT(r && !strcmp(txt(r, META_VCODEC), "AV1") &&
                       num(r, META_FPS) == 10 && num(r, META_LENGTH) == 1 &&
                       num(r, META_WIDTH) == 64,
                   "fragmented MP4: frames and length from its fragments "
                   "(%lld fps, %lld s)",
                   num(r, META_FPS), num(r, META_LENGTH));
  ctui_wm_meta_free(r ? &r->pub : NULL);

  r = read_file("vp9.webm", "video/webm", 0);
  CTUI_TEST_ASSERT(
      r && !strcmp(txt(r, META_VCODEC), "VP9") && num(r, META_WIDTH) == 80 &&
          num(r, META_HEIGHT) == 60 && num(r, META_FPS) == 30 &&
          num(r, META_LENGTH) == 3 && !strcmp(txt(r, META_CODEC), "Opus") &&
          num(r, META_CHANNELS) == 1 && num(r, META_SAMPLERATE) == 48000 &&
          !strcmp(txt(r, META_TITLE), "Web Title"),
      "WebM: VP9 and Opus, Info's title and length (%s %lld s)",
      txt(r, META_VCODEC), num(r, META_LENGTH));
  ctui_wm_meta_free(r ? &r->pub : NULL);

  r = read_file("hevc.mkv", "video/matroska", CTUI_WM_META_COVER);
  CTUI_TEST_ASSERT(r && !strcmp(txt(r, META_VCODEC), "HEVC") &&
                       num(r, META_FPS) == 24 && num(r, META_WIDTH) == 96 &&
                       !strcmp(txt(r, META_ARTIST), "Mkv Artist") &&
                       num(r, META_COVER) == 1 && r->pub.cover &&
                       !strcmp(r->pub.cover_mime, "image/png") &&
                       !r->v[META_CODEC].has,
                   "Matroska: HEVC at 23.976, the tags after the clusters "
                   "(through the SeekHead), cover.png attached");
  ctui_wm_meta_free(r ? &r->pub : NULL);

  r = read_file("opus.mka", "audio/matroska", 0);
  CTUI_TEST_ASSERT(r && !strcmp(r->pub.kind, "audio") &&
                       !strcmp(txt(r, META_CODEC), "Opus") &&
                       !strcmp(txt(r, META_ALBUM), "Mka Album") &&
                       num(r, META_LENGTH) == 2 && !r->v[META_VCODEC].has,
                   "Matroska audio: a song (%s, %lld s)", txt(r, META_ALBUM),
                   num(r, META_LENGTH));
  ctui_wm_meta_free(r ? &r->pub : NULL);
  r = read_file("hevc.mkv", "audio/matroska", 0);
  CTUI_TEST_ASSERT(!r, "a video named as audio: no sound, not read");
  ctui_wm_meta_free(r ? &r->pub : NULL);

  r = read_file("mjpeg.avi", "video/vnd.avi", 0);
  CTUI_TEST_ASSERT(
      r && !strcmp(txt(r, META_VCODEC), "MJPEG") && num(r, META_WIDTH) == 32 &&
          num(r, META_HEIGHT) == 24 && num(r, META_FPS) == 4 &&
          num(r, META_LENGTH) == 2 && !strcmp(txt(r, META_CODEC), "PCM") &&
          num(r, META_BITS) == 8 && !strcmp(txt(r, META_TITLE), "Avi Title"),
      "AVI: MJPEG and PCM, INFO's title (%s %lld s)", txt(r, META_VCODEC),
      num(r, META_LENGTH));
  ctui_wm_meta_free(r ? &r->pub : NULL);

  r = read_file("wmv2.wmv", "video/x-ms-wmv", 0);
  CTUI_TEST_ASSERT(
      r && !strcmp(txt(r, META_VCODEC), "WMV8") && num(r, META_WIDTH) == 32 &&
          num(r, META_HEIGHT) == 24 && !strcmp(txt(r, META_CODEC), "WMA") &&
          num(r, META_SAMPLERATE) == 22050 && num(r, META_LENGTH) == 1 &&
          !strcmp(txt(r, META_TITLE), "Wmv Title") &&
          !strcmp(txt(r, META_ALBUM), "Wmv Album"),
      "ASF: WMV and WMA streams, the content descriptions (%s %s)",
      txt(r, META_VCODEC), txt(r, META_ALBUM));
  ctui_wm_meta_free(r ? &r->pub : NULL);
  r = read_file("wmv2.wmv", "audio/x-ms-wma", 0);
  CTUI_TEST_ASSERT(r && !strcmp(r->pub.kind, "audio") &&
                       !strcmp(txt(r, META_ARTIST), "Wmv Artist"),
                   "as WMA: the sound and the tags");
  ctui_wm_meta_free(r ? &r->pub : NULL);

  r = read_file("lc.m4a", "video/mp4", 0);
  CTUI_TEST_ASSERT(r && !strcmp(txt(r, META_CODEC), "AAC") &&
                       !r->v[META_VCODEC].has,
                   "an MP4 with only sound as a video: its sound");
  ctui_wm_meta_free(r ? &r->pub : NULL);
}

static META_REC *read_md(const char *text) {
  return read_mem((const unsigned char *)text, strlen(text), "a.md",
                  "text/markdown", 0);
}

static void test_markdown(void) {
  META_REC *r = read_md("---\n"
                        "title: \"Lemon: Cake\"\n"
                        "author: Ada # the cook\n"
                        "date: 2024-03-01\n"
                        "tags: [recipe, 'baking, sweet']\n"
                        "categories:\n"
                        "  - dessert\n"
                        "- family\n"
                        "description: >\n"
                        "  - not an item\n"
                        "params:\n"
                        "  title: nested\n"
                        "---\n"
                        "# Not the title\n");
  CTUI_TEST_ASSERT(
      r && !strcmp(r->pub.kind, "markdown") &&
          !strcmp(txt(r, META_TITLE), "Lemon: Cake") &&
          !strcmp(txt(r, META_AUTHOR), "Ada") && num(r, META_YEAR) == 2024 &&
          !strcmp(txt(r, META_TAG), "recipe, baking, sweet, dessert, family"),
      "YAML: quotes, a comment, flow and block lists, a block "
      "scalar and a nested map left out (%s | %s)",
      txt(r, META_TITLE), txt(r, META_TAG));
  CTUI_TEST_ASSERT(r && strstr(txt(r, META_FM), "description:\nparams:") &&
                       strstr(txt(r, META_FM), "\ndate: 2024-03-01\n"),
                   "fm: a line per key (%s)", txt(r, META_FM));
  ctui_wm_meta_free(r ? &r->pub : NULL);

  r = read_md("\xEF\xBB\xBF+++\r\ntitle = \"Hugo\"\r\ntags = [\"a\", \"b\"]\r\n"
              "[params]\r\nauthor = \"nope\"\r\n+++\r\nbody\r\n");
  CTUI_TEST_ASSERT(r && !strcmp(txt(r, META_TITLE), "Hugo") &&
                       !strcmp(txt(r, META_TAG), "a, b") &&
                       !r->v[META_AUTHOR].has,
                   "TOML after a BOM, CRLF, a table's keys its own (%s)",
                   txt(r, META_TITLE));
  ctui_wm_meta_free(r ? &r->pub : NULL);

  r = read_md("intro\n\n```\n# code\n```\n\nReal *Title*\n=====\n# Later\n");
  CTUI_TEST_ASSERT(r && !strcmp(txt(r, META_TITLE), "Real *Title*"),
                   "no front matter: the first heading, not in code (%s)",
                   txt(r, META_TITLE));
  ctui_wm_meta_free(r ? &r->pub : NULL);
  r = read_md("  ## Second ##\n");
  CTUI_TEST_ASSERT(r && !strcmp(txt(r, META_TITLE), "Second"),
                   "an ATX heading's closing hashes off (%s)",
                   txt(r, META_TITLE));
  ctui_wm_meta_free(r ? &r->pub : NULL);
  r = read_md("---\ntitle: never closed\n#hashtag\n");
  CTUI_TEST_ASSERT(r && !r->v[META_TITLE].has && !r->v[META_FM].has,
                   "an unclosed fence isn't front matter, #x no heading");
  ctui_wm_meta_free(r ? &r->pub : NULL);
}

/* a PDF made here: objects in order, a classic table, a trailer */
static void pdf_build(BYTES *o, const char *const *objs, int n,
                      const char *trailer) {
  long long off[16];
  put_s(o, "%PDF-1.4\n");
  for (int i = 0; i < n; i++) {
    char h[32];
    off[i] = (long long)o->n;
    snprintf(h, sizeof h, "%d 0 obj\n", i + 1);
    put_s(o, h);
    put_s(o, objs[i]);
    put_s(o, "\nendobj\n");
  }
  long long x = (long long)o->n;
  char line[64];
  snprintf(line, sizeof line, "xref\n0 %d\n0000000000 65535 f \n", n + 1);
  put_s(o, line);
  for (int i = 0; i < n; i++) {
    snprintf(line, sizeof line, "%010lld 00000 n \n", off[i]);
    put_s(o, line);
  }
  put_s(o, "trailer\n");
  put_s(o, trailer);
  snprintf(line, sizeof line, "\nstartxref\n%lld\n%%%%EOF\n", x);
  put_s(o, line);
}

static void test_pdf(void) {
  /* ghostscript's: 1.4 a classic table, 1.7 an xref stream and the Info and
   * page tree inside an object stream; the author UTF-16 with an emoji */
  static const char *const GS[] = {"classic.pdf", "xrefstream.pdf"};
  for (int i = 0; i < 2; i++) {
    META_REC *r = read_file(GS[i], "application/pdf", 0);
    CTUI_TEST_ASSERT(
        r && !strcmp(r->pub.kind, "pdf") &&
            !strcmp(txt(r, META_TITLE), "Fixture (two) Pages") &&
            !strcmp(txt(r, META_AUTHOR), "\xc3\x84"
                                         "da \xf0\x9f\x98\x80") &&
            !strcmp(txt(r, META_DATE), "2024-03-01") &&
            !strcmp(txt(r, META_TAG), "alpha, beta") && num(r, META_PAGES) == 2,
        "%s: Info's strings (escapes, UTF-16), 2 pages (%s | %s "
        "| %lld)",
        GS[i], txt(r, META_TITLE), txt(r, META_AUTHOR), num(r, META_PAGES));
    ctui_wm_meta_free(r ? &r->pub : NULL);
  }
  /* Quartz's indirect strings, PDFDocEncoding's dash, octal escapes, an
   * incremental update whose newer section says where Info went */
  BYTES o = {0};
  pdf_build(&o,
            (const char *const[]){
                "<< /Type /Catalog /Pages 2 0 R >>",
                "<< /Type /Pages /Kids [] /Count 7 >>",
                "<< /Title 4 0 R /Author (M\\374ller \\204 Co) >>",
                "(Indirect \\(title\\))",
            },
            4, "<< /Size 5 /Root 1 0 R /Info 3 0 R >>");
  META_REC *r = read_mem(o.b, o.n, "a.pdf", "application/pdf", 0);
  CTUI_TEST_ASSERT(
      r && !strcmp(txt(r, META_TITLE), "Indirect (title)") &&
          !strcmp(txt(r, META_AUTHOR), "M\xc3\xbcller \xe2\x80\x94 Co") &&
          num(r, META_PAGES) == 7,
      "an indirect title, PDFDocEncoding (%s | %s)", txt(r, META_TITLE),
      txt(r, META_AUTHOR));
  ctui_wm_meta_free(r ? &r->pub : NULL);
  /* the update: object 3 again, later, and a /Prev */
  long long prev = 0;
  const char *sx = memmem(o.b, o.n, "startxref\n", 10);
  prev = sx ? strtoll(sx + 10, NULL, 10) : 0;
  long long at = (long long)o.n;
  put_s(&o, "3 0 obj\n<< /Title (Updated) >>\nendobj\n");
  long long x = (long long)o.n;
  char t[256];
  snprintf(t, sizeof t,
           "xref\n3 1\n%010lld 00000 n \ntrailer\n<< /Size 5 /Root 1 0 R "
           "/Info 3 0 R /Prev %lld >>\nstartxref\n%lld\n%%%%EOF\n",
           at, prev, x);
  put_s(&o, t);
  r = read_mem(o.b, o.n, "a.pdf", "application/pdf", 0);
  CTUI_TEST_ASSERT(r && !strcmp(txt(r, META_TITLE), "Updated") &&
                       num(r, META_PAGES) == 7,
                   "an update: the newest section first, the older ones "
                   "along /Prev (%s %lld)",
                   txt(r, META_TITLE), num(r, META_PAGES));
  ctui_wm_meta_free(r ? &r->pub : NULL);
  free(o.b);

  /* broken: no xref at all (the linearized dict's /N still says), a
   * /Prev pointing at itself, not a PDF */
  static const char LIN[] = "%PDF-1.5\n1 0 obj\n<< /Linearized 1 /L 99 /N 12 "
                            ">>\nendobj\nstartxref\n999999\n%%EOF\n";
  r = read_mem((const unsigned char *)LIN, sizeof LIN - 1, "a.pdf",
               "application/pdf", 0);
  CTUI_TEST_ASSERT(r && num(r, META_PAGES) == 12,
                   "no cross-reference: the linearized count (%lld)",
                   num(r, META_PAGES));
  ctui_wm_meta_free(r ? &r->pub : NULL);
  BYTES loop = {0};
  pdf_build(&loop, (const char *const[]){"<< /Pages 2 0 R >>"}, 1,
            "<< /Root 1 0 R /Prev 9 >>");
  const char *lx = memmem(loop.b, loop.n, "startxref\n", 10);
  char self[32];
  snprintf(self, sizeof self, "/Prev %lld",
           lx ? strtoll(lx + 10, NULL, 10) : 0);
  char *pv = memmem(loop.b, loop.n, "/Prev 9", 7);
  BYTES fixed = {0};
  if (pv) { /* the same length: its own offset in place of 9's */
    put(&fixed, loop.b, (size_t)(pv - (char *)loop.b));
    put_s(&fixed, self);
    put(&fixed, pv + 7, loop.n - (size_t)(pv + 7 - (char *)loop.b));
  }
  r = read_mem(fixed.b, fixed.n, "a.pdf", "application/pdf", 0);
  CTUI_TEST_ASSERT(r != NULL, "a /Prev loop: read, ended");
  ctui_wm_meta_free(r ? &r->pub : NULL);
  free(loop.b);
  free(fixed.b);
  r = read_mem((const unsigned char *)"PK\3\4", 4, "a.pdf", "application/pdf",
               0);
  CTUI_TEST_ASSERT(!r, "not a PDF: not read");
}

/* an sfnt made here: name (a Mac and a Windows family, the typographic
 * ones), OS/2's weight, maxp's glyphs; woff: as WOFF, name zlib'd */
static void font_build(BYTES *o, int woff, int fvar) {
  BYTES name = {0};
  static const struct {
    int plat, enc, lang, id;
    const char *s;
  } N[] = {{1, 0, 0, 1, "Mac Family"},
           {3, 1, 0x409, 1, "Fixture Sans"},
           {3, 1, 0x409, 2, "Bold"},
           {3, 1, 0x407, 4, "Deutsch"},
           {3, 1, 0x409, 4, "Fixture Sans Bold"},
           {3, 1, 0x409, 16, "Fixture"},
           {3, 1, 0x409, 17, "Sans Bold"}};
  int nn = (int)(sizeof N / sizeof *N);
  BYTES strs = {0};
  put(&name, "\0\0", 2);
  unsigned char h[2] = {0, (unsigned char)nn};
  put(&name, h, 2);
  unsigned base = 6 + 12 * (unsigned)nn;
  unsigned char b2[2] = {(unsigned char)(base >> 8), (unsigned char)base};
  put(&name, b2, 2);
  for (int i = 0; i < nn; i++) {
    size_t off = strs.n, len = 0;
    for (const char *c = N[i].s; *c; c++) {
      unsigned char u[2] = {0, (unsigned char)*c};
      put(&strs, N[i].plat == 1 ? u + 1 : u, N[i].plat == 1 ? 1 : 2);
      len += N[i].plat == 1 ? 1 : 2;
    }
    unsigned char rec[12] = {0,
                             (unsigned char)N[i].plat,
                             0,
                             (unsigned char)N[i].enc,
                             (unsigned char)(N[i].lang >> 8),
                             (unsigned char)N[i].lang,
                             0,
                             (unsigned char)N[i].id,
                             0,
                             (unsigned char)len,
                             (unsigned char)(off >> 8),
                             (unsigned char)off};
    put(&name, rec, 12);
  }
  put(&name, strs.b, strs.n);
  free(strs.b);
  unsigned char os2[8] = {0, 4, 0, 0, 0x02, 0xBC, 0, 5}; /* weight 700 */
  unsigned char maxp[6] = {0, 0, 0x50, 0, 0x01, 0x2C};   /* 300 glyphs */
  struct {
    const char *tag;
    const unsigned char *b;
    size_t n;
  } T[4] = {{"OS/2", os2, sizeof os2},
            {"maxp", maxp, sizeof maxp},
            {"name", name.b, name.n},
            {"fvar", maxp, sizeof maxp}};
  int nt = fvar ? 4 : 3;
  unsigned char *z[4] = {NULL};
  uLongf zn[4] = {0};
  for (int i = 0; woff && i < nt; i++) { /* only name shrinks */
    zn[i] = compressBound(T[i].n);
    z[i] = malloc(zn[i]);
    if (compress(z[i], &zn[i], T[i].b, T[i].n) != Z_OK || zn[i] >= T[i].n) {
      free(z[i]);
      z[i] = NULL;
    }
  }
  size_t dir = woff ? 44 + 20 * (size_t)nt : 12 + 16 * (size_t)nt;
  if (woff) {
    put_s(o, "wOFF");
    put_be32(o, 0x00010000);
    put_be32(o, 0); /* length: unread */
    unsigned char nt2[4] = {0, (unsigned char)nt, 0, 0};
    put(o, nt2, 4);
    for (int i = 0; i < 7; i++) {
      put_be32(o, 0);
    }
  } else {
    put_be32(o, 0x00010000);
    unsigned char nt2[8] = {0, (unsigned char)nt, 0, 0, 0, 0, 0, 0};
    put(o, nt2, 8);
  }
  size_t at = dir;
  for (int i = 0; i < nt; i++) {
    size_t len = z[i] ? zn[i] : T[i].n;
    put_s(o, T[i].tag);
    if (woff) {
      put_be32(o, (uint32_t)at);
      put_be32(o, (uint32_t)len);
      put_be32(o, (uint32_t)T[i].n);
      put_be32(o, 0);
    } else {
      put_be32(o, 0);
      put_be32(o, (uint32_t)at);
      put_be32(o, (uint32_t)len);
    }
    at += (len + 3) & ~(size_t)3;
  }
  for (int i = 0; i < nt; i++) {
    size_t len = z[i] ? zn[i] : T[i].n;
    put(o, z[i] ? z[i] : T[i].b, len);
    put(o, "\0\0\0", ((len + 3) & ~(size_t)3) - len);
    free(z[i]);
  }
  free(name.b);
}

static void test_font(void) {
  for (int woff = 0; woff < 2; woff++) {
    BYTES o = {0};
    font_build(&o, woff, woff);
    META_REC *r = read_mem(o.b, o.n, woff ? "a.woff" : "a.ttf",
                           woff ? "font/woff" : "font/ttf", 0);
    CTUI_TEST_ASSERT(
        r && !strcmp(r->pub.kind, "font") &&
            !strcmp(txt(r, META_FAMILY), "Fixture") &&
            !strcmp(txt(r, META_STYLE), "Sans Bold") &&
            !strcmp(txt(r, META_TITLE), "Fixture Sans Bold") &&
            num(r, META_WEIGHT) == 700 && num(r, META_GLYPHS) == 300 &&
            num(r, META_VARIABLE) == woff,
        "%s: the typographic family over the legacy one, US "
        "English over German, weight, glyphs (%s | %s | %s)",
        woff ? "WOFF (name zlib'd)" : "TrueType", txt(r, META_FAMILY),
        txt(r, META_STYLE), txt(r, META_TITLE));
    ctui_wm_meta_free(r ? &r->pub : NULL);
    /* cut anywhere */
    for (size_t k = 0; k < o.n; k++) {
      r = read_mem(o.b, k, "a.ttf", "font/ttf", 0);
      ctui_wm_meta_free(r ? &r->pub : NULL);
    }
    free(o.b);
  }
  /* a collection: its first face */
  BYTES face = {0}, ttc = {0};
  font_build(&face, 0, 0);
  put_s(&ttc, "ttcf");
  put_be32(&ttc, 0x00010000);
  put_be32(&ttc, 1);
  put_be32(&ttc, 16);
  /* the face's offsets are from the file's start: moved by 16 */
  size_t fn = face.n;
  unsigned char *f = face.b;
  for (int i = 0; i < 3; i++) {
    unsigned char *off = f + 12 + 16 * i + 8;
    uint32_t v = meta_be32(off) + 16;
    off[0] = (unsigned char)(v >> 24);
    off[1] = (unsigned char)(v >> 16);
    off[2] = (unsigned char)(v >> 8);
    off[3] = (unsigned char)v;
  }
  put(&ttc, f, fn);
  META_REC *r = read_mem(ttc.b, ttc.n, "a.ttc", "font/collection", 0);
  CTUI_TEST_ASSERT(r && !strcmp(txt(r, META_FAMILY), "Fixture"),
                   "a collection's first face (%s)", txt(r, META_FAMILY));
  ctui_wm_meta_free(r ? &r->pub : NULL);
  free(face.b);
  free(ttc.b);
  r = read_mem((const unsigned char *)"PK\3\4xxxxxxxxxxxx", 16, "a.otf",
               "application/vnd.oasis.opendocument.formula-template", 0);
  CTUI_TEST_ASSERT(!r && !strcmp(ctui_wm_meta_kind("a.otf", "application/"
                                                            "vnd.oasis."
                                                            "opendocument."
                                                            "formula-template"),
                                 "font"),
                   "an .otf is taken as a font, an ODF template isn't read");
}

static void put_le16(BYTES *o, unsigned v) {
  unsigned char b[2] = {(unsigned char)v, (unsigned char)(v >> 8)};
  put(o, b, 2);
}

/* a zip of n members (name, text), deflated or stored */
static void zip_build(BYTES *o, const char *const (*m)[2], int n,
                      int deflated) {
  BYTES cd = {0};
  for (int i = 0; i < n; i++) {
    const char *name = m[i][0], *text = m[i][1];
    size_t len = strlen(text), zl = len;
    unsigned char *z = (unsigned char *)strdup(text);
    if (deflated) {
      z_stream zs;
      memset(&zs, 0, sizeof zs);
      unsigned char *buf = malloc(len + 64);
      deflateInit2(&zs, 9, Z_DEFLATED, -MAX_WBITS, 8, Z_DEFAULT_STRATEGY);
      zs.next_in = (unsigned char *)text;
      zs.avail_in = (uInt)len;
      zs.next_out = buf;
      zs.avail_out = (uInt)len + 64;
      deflate(&zs, Z_FINISH);
      zl = len + 64 - zs.avail_out;
      deflateEnd(&zs);
      free(z);
      z = buf;
    }
    uint32_t local = (uint32_t)o->n,
             crc = (uint32_t)crc32(0, (const unsigned char *)text, (uInt)len);
    put_s(o, "PK\3\4");
    put_le16(o, 20);
    put_le16(o, 0);
    put_le16(o, deflated ? 8 : 0);
    put_le32(o, 0);
    put_le32(o, crc);
    put_le32(o, (uint32_t)zl);
    put_le32(o, (uint32_t)len);
    put_le16(o, (unsigned)strlen(name));
    put_le16(o, 0);
    put_s(o, name);
    put(o, z, zl);
    put_s(&cd, "PK\1\2");
    put_le16(&cd, 20);
    put_le16(&cd, 20);
    put_le16(&cd, 0);
    put_le16(&cd, deflated ? 8 : 0);
    put_le32(&cd, 0);
    put_le32(&cd, crc);
    put_le32(&cd, (uint32_t)zl);
    put_le32(&cd, (uint32_t)len);
    put_le16(&cd, (unsigned)strlen(name));
    put_le16(&cd, 0);
    put_le16(&cd, 0);
    put_le16(&cd, 0);
    put_le16(&cd, 0);
    put_le32(&cd, 0);
    put_le32(&cd, local);
    put_s(&cd, name);
    free(z);
  }
  uint32_t at = (uint32_t)o->n;
  put(o, cd.b, cd.n);
  put_s(o, "PK\5\6");
  put_le16(o, 0);
  put_le16(o, 0);
  put_le16(o, (unsigned)n);
  put_le16(o, (unsigned)n);
  put_le32(o, (uint32_t)cd.n);
  put_le32(o, at);
  put_le16(o, 0);
  free(cd.b);
}

static void test_documents(void) {
  static const char *const DOCX[][2] = {
      {"[Content_Types].xml", "<Types/>"},
      {"docProps/core.xml",
       "<?xml version=\"1.0\"?><cp:coreProperties><dc:title>Q&amp;A "
       "&#x2014; notes</dc:title><dc:creator>Ada</dc:creator><cp:keywords>a, "
       "b</cp:keywords><dcterms:created xsi:type=\"x\">2024-03-01T10:00:00Z"
       "</dcterms:created></cp:coreProperties>"},
      {"docProps/app.xml", "<Properties><Pages>12</Pages></Properties>"}};
  for (int z = 0; z < 2; z++) {
    BYTES o = {0};
    zip_build(&o, DOCX, 3, z);
    META_REC *r = read_mem(o.b, o.n, "a.docx",
                           "application/vnd.openxmlformats-officedocument."
                           "wordprocessingml.document",
                           0);
    CTUI_TEST_ASSERT(
        r && !strcmp(r->pub.kind, "document") &&
            !strcmp(txt(r, META_TITLE), "Q&A \xe2\x80\x94 notes") &&
            !strcmp(txt(r, META_AUTHOR), "Ada") &&
            !strcmp(txt(r, META_DATE), "2024-03-01") &&
            !strcmp(txt(r, META_TAG), "a, b") && num(r, META_PAGES) == 12,
        "docx (%s): core.xml's entities, app.xml's pages (%s)",
        z ? "deflated" : "stored", txt(r, META_TITLE));
    ctui_wm_meta_free(r ? &r->pub : NULL);
    for (size_t k = 0; k < o.n; k++) {
      r = read_mem(o.b, k, "a.docx",
                   "application/vnd.openxmlformats-officedocument."
                   "wordprocessingml.document",
                   0);
      ctui_wm_meta_free(r ? &r->pub : NULL);
    }
    free(o.b);
  }
  static const char *const ODT[][2] = {
      {"mimetype", "application/vnd.oasis.opendocument.text"},
      {"meta.xml",
       "<office:meta><meta:initial-creator>Bea</meta:initial-creator>"
       "<dc:creator>Cid</dc:creator><dc:title>Odt</dc:title>"
       "<meta:creation-date>2023-08-28T09:00:00</meta:creation-date>"
       "<meta:document-statistic meta:table-count=\"0\" "
       "meta:page-count=\"3\"/></office:meta>"}};
  BYTES o = {0};
  zip_build(&o, ODT, 2, 1);
  META_REC *r =
      read_mem(o.b, o.n, "a.odt", "application/vnd.oasis.opendocument.text", 0);
  CTUI_TEST_ASSERT(r && !strcmp(txt(r, META_TITLE), "Odt") &&
                       !strcmp(txt(r, META_AUTHOR), "Bea") &&
                       num(r, META_PAGES) == 3 && num(r, META_YEAR) == 2023,
                   "odt: the initial creator over the last, the page-count "
                   "attribute (%s %lld)",
                   txt(r, META_AUTHOR), num(r, META_PAGES));
  ctui_wm_meta_free(r ? &r->pub : NULL);
  free(o.b);
  static const char *const EPUB[][2] = {
      {"mimetype", "application/epub+zip"},
      {"META-INF/container.xml",
       "<container><rootfiles><rootfile full-path=\"OEBPS/content.opf\"/>"
       "</rootfiles></container>"},
      {"OEBPS/content.opf",
       "<package><metadata><dc:title>Book</dc:title><dc:creator "
       "opf:role=\"aut\">Dee</dc:creator><dc:date>1999</dc:date>"
       "</metadata></package>"}};
  o = (BYTES){0};
  zip_build(&o, EPUB, 3, 1);
  r = read_mem(o.b, o.n, "a.epub", "application/epub+zip", 0);
  CTUI_TEST_ASSERT(r && !strcmp(txt(r, META_TITLE), "Book") &&
                       !strcmp(txt(r, META_AUTHOR), "Dee") &&
                       num(r, META_YEAR) == 1999,
                   "EPUB: container.xml to the package's Dublin Core (%s)",
                   txt(r, META_TITLE));
  ctui_wm_meta_free(r ? &r->pub : NULL);
  free(o.b);
}

static void test_torrent(void) {
  static const char ONE[] =
      "d8:announce34:udp://tracker.example.org:1337/ann4:infod6:lengthi"
      "4294967296e4:name7:big.iso12:piece lengthi262144e6:pieces0:ee";
  META_REC *r = read_mem((const unsigned char *)ONE, sizeof ONE - 1,
                         "a.torrent", "application/x-bittorrent", 0);
  CTUI_TEST_ASSERT(r && !strcmp(r->pub.kind, "torrent") &&
                       !strcmp(txt(r, META_TITLE), "big.iso") &&
                       num(r, META_FILES) == 1 &&
                       num(r, META_TOTAL) == 4294967296LL &&
                       !strcmp(txt(r, META_TRACKER), "tracker.example.org"),
                   "a one-file torrent (%s %lld %s)", txt(r, META_TITLE),
                   num(r, META_TOTAL), txt(r, META_TRACKER));
  ctui_wm_meta_free(r ? &r->pub : NULL);
  static const char MANY[] =
      "d4:infod5:filesld6:lengthi10e4:pathl1:aeed6:lengthi20e4:pathl1:bee"
      "d6:lengthi30e4:pathl1:ceee4:name3:dir10:name.utf-86:D\xc3\xafr!!ee";
  r = read_mem((const unsigned char *)MANY, sizeof MANY - 1, "a.torrent",
               "application/x-bittorrent", 0);
  CTUI_TEST_ASSERT(r && !strcmp(txt(r, META_TITLE), "D\xc3\xafr!!") &&
                       num(r, META_FILES) == 3 && num(r, META_TOTAL) == 60,
                   "files added up, name.utf-8 over name (%s %lld)",
                   txt(r, META_TITLE), num(r, META_TOTAL));
  ctui_wm_meta_free(r ? &r->pub : NULL);
  for (size_t k = 0; k < sizeof MANY - 1; k++) {
    r = read_mem((const unsigned char *)MANY, k, "a.torrent",
                 "application/x-bittorrent", 0);
    ctui_wm_meta_free(r ? &r->pub : NULL);
  }
  static const char DEEP[] = "d4:infollllllllllllllllllllllllllllllllllllllllll"
                             "lllllllllllllllllllllllllllllllllllllllllllll";
  r = read_mem((const unsigned char *)DEEP, sizeof DEEP - 1, "a.torrent",
               "application/x-bittorrent", 0);
  CTUI_TEST_ASSERT(!r, "an info that isn't a dictionary (nested, unclosed): "
                       "not read");
  ctui_wm_meta_free(r ? &r->pub : NULL);
}

/* every fixture cut at every length (up to 4 KB, then by steps): nothing
 * read past what's there (ASan's job under SAN=1) */
static void test_short(void) {
  static const char *const ALL[][2] = {{"tagged.flac", "audio/flac"},
                                       {"tagged.opus", "audio/ogg"},
                                       {"cover.ogg", "audio/ogg"},
                                       {"lc.m4a", "audio/mp4"},
                                       {"frag.m4a", "audio/mp4"},
                                       {"id3.mp3", "audio/mpeg"},
                                       {"info.wav", "audio/vnd.wave"},
                                       {"id3.aiff", "audio/x-aiff"},
                                       {"tagged.ape", "audio/x-ape"},
                                       {"small.jpg", "image/jpeg"},
                                       {"lossless.webp", "image/webp"},
                                       {"h264.mp4", "video/mp4"},
                                       {"av1frag.mp4", "video/mp4"},
                                       {"vp9.webm", "video/webm"},
                                       {"hevc.mkv", "video/matroska"},
                                       {"opus.mka", "audio/matroska"},
                                       {"mjpeg.avi", "video/vnd.avi"},
                                       {"classic.pdf", "application/pdf"},
                                       {"xrefstream.pdf", "application/pdf"},
                                       {"wmv2.wmv", "video/x-ms-wmv"}};
  int ok = 1;
  for (size_t i = 0; i < sizeof ALL / sizeof *ALL; i++) {
    size_t n;
    unsigned char *b = slurp(ALL[i][0], &n);
    for (size_t k = 0; b && k <= n; k += k < 4096 ? 1 : 97) {
      unsigned char *cut = malloc(k ? k : 1);
      memcpy(cut, b, k);
      META_REC *r = read_mem(cut, k, ALL[i][0], ALL[i][1], CTUI_WM_META_COVER);
      ctui_wm_meta_free(r ? &r->pub : NULL);
      free(cut);
    }
    ok &= b != NULL;
    free(b);
  }
  CTUI_TEST_ASSERT(ok, "every file cut short at every length: read safely");
  /* fuzz: esds' descriptors pointing past the bytes read (AAC's config
   * then taken from outside them: UB, under SAN=1) */
  size_t n;
  unsigned char *b = slurp("esds-past.m4a", &n);
  META_REC *r = b ? read_mem(b, n, "a.m4a", "audio/mp4", 0) : NULL;
  CTUI_TEST_ASSERT(b != NULL, "esds pointing past what's read: read safely");
  ctui_wm_meta_free(r ? &r->pub : NULL);
  free(b);
}

int main(void) {
  ctui_log_init(E_ALL);
  test_fixtures();
  test_kinds();
  test_id3();
  test_flac_ogg();
  test_riff();
  test_video();
  test_markdown();
  test_pdf();
  test_font();
  test_documents();
  test_torrent();
  test_short();
  return ctui_test_summary();
}
