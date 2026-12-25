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

static unsigned char *slurp(const char *name, size_t *len) {
  char path[256];
  snprintf(path, sizeof path, "tests/data/meta/%s", name);
  FILE *file = fopen(path, "rb");

  if (!file) {
    *len = 0;
    return NULL;
  }

  unsigned char *buf = malloc(1 << 20);
  *len = buf ? fread(buf, 1, 1 << 20, file) : 0;
  fclose(file);

  return buf;
}

/* buf read as name says (mime: its type by name) */
static META_REC *read_mem(const unsigned char *bytes, size_t len,
                          const char *name, const char *mime, int flags) {
  META_SRC source = {-1, bytes, (long long)len};
  META_REC *record = NULL;
  char err[256];

  ctui_wm_meta_read_src(&source, name, mime, flags, &record, err, sizeof err);
  return record;
}

static META_REC *read_file(const char *name, const char *mime, int flags) {
  size_t len;
  unsigned char *text = slurp(name, &len);
  META_REC *record = text ? read_mem(text, len, name, mime, flags) : NULL;

  free(text);
  return record;
}

static const char *txt(const META_REC *record, int field) {
  return record && record->v[field].has && record->v[field].s
             ? record->v[field].s
             : "";
}

static long long num(const META_REC *record, int field) {
  return record && record->v[field].has ? record->v[field].n : -1;
}

static void test_fixtures(void) {
  META_REC *record = read_file("tagged.flac", "audio/flac", 0);
  CTUI_TEST_ASSERT(record && !strcmp(txt(record, META_TITLE), "seed") &&
                       !strcmp(txt(record, META_CODEC), "FLAC") &&
                       num(record, META_SAMPLERATE) == 8000 &&
                       num(record, META_CHANNELS) == 1 &&
                       num(record, META_BITS) == 16,
                   "FLAC: STREAMINFO and the Vorbis comment");
  ctui_wm_meta_free(record ? &record->pub : NULL);

  record = read_file("tagged.opus", "audio/x-opus+ogg", 0);
  CTUI_TEST_ASSERT(record && !strcmp(txt(record, META_TITLE), "Opus Title") &&
                       !strcmp(txt(record, META_ARTIST), "Opus Artist") &&
                       num(record, META_TRACK) == 3 &&
                       !strcmp(txt(record, META_CODEC), "Opus") &&
                       num(record, META_SAMPLERATE) == 48000 &&
                       num(record, META_CHANNELS) == 2 &&
                       num(record, META_LENGTH) == 1,
                   "Opus: OpusHead, OpusTags, the last granule (%s %lld)",
                   txt(record, META_TITLE), num(record, META_LENGTH));
  ctui_wm_meta_free(record ? &record->pub : NULL);

  record = read_file("vorbis.ogg", "audio/x-vorbis+ogg", 0);
  CTUI_TEST_ASSERT(record && !strcmp(txt(record, META_TITLE), "Vorbis Title") &&
                       num(record, META_YEAR) == 2019 &&
                       !strcmp(txt(record, META_CODEC), "Vorbis") &&
                       num(record, META_SAMPLERATE) == 44100,
                   "Vorbis: its id header, comments, the year from DATE");
  ctui_wm_meta_free(record ? &record->pub : NULL);

  record = read_file("cover.ogg", "audio/x-vorbis+ogg", 0);
  CTUI_TEST_ASSERT(record && num(record, META_COVER) == 1 && !record->pub.cover,
                   "a cover not asked for: there, not read");
  ctui_wm_meta_free(record ? &record->pub : NULL);
  record = read_file("cover.ogg", "audio/x-vorbis+ogg", CTUI_WM_META_COVER);
  CTUI_TEST_ASSERT(record && record->pub.cover && record->pub.cover_len == 69 &&
                       !strcmp(record->pub.cover_mime, "image/png") &&
                       !memcmp(record->pub.cover, "\x89PNG", 4),
                   "METADATA_BLOCK_PICTURE's base64 decoded");
  ctui_wm_meta_free(record ? &record->pub : NULL);

  record = read_file("lc.m4a", "audio/mp4", CTUI_WM_META_COVER);
  CTUI_TEST_ASSERT(
      record && !strcmp(txt(record, META_TITLE), "LC Title") &&
          !strcmp(txt(record, META_ALBUMARTIST), "LC Band") &&
          !strcmp(txt(record, META_GENRE), "Electronic") &&
          num(record, META_TRACK) == 4 && num(record, META_DISC) == 2 &&
          num(record, META_YEAR) == 2024 &&
          !strcmp(txt(record, META_CODEC), "AAC") &&
          num(record, META_SAMPLERATE) == 44100 && record->pub.cover &&
          !strcmp(record->pub.cover_mime, "image/png"),
      "MP4: ilst's items, mp4a, covr");
  ctui_wm_meta_free(record ? &record->pub : NULL);

  record = read_file("frag.m4a", "audio/mp4", 0);
  CTUI_TEST_ASSERT(record && num(record, META_LENGTH) == 1 &&
                       !strcmp(txt(record, META_TITLE), "LC Title"),
                   "a fragmented MP4: its length from the trun boxes");
  ctui_wm_meta_free(record ? &record->pub : NULL);

  record = read_file("mp3inmp4.m4a", "audio/mp4", 0);
  CTUI_TEST_ASSERT(record && !strcmp(txt(record, META_CODEC), "MP3"),
                   "mp4a holding MP3: esds' object type says so");
  ctui_wm_meta_free(record ? &record->pub : NULL);

  record = read_file("alac24.m4a", "audio/mp4", 0);
  CTUI_TEST_ASSERT(record && !strcmp(txt(record, META_CODEC), "ALAC") &&
                       num(record, META_BITS) == 24 &&
                       num(record, META_SAMPLERATE) == 48000 &&
                       num(record, META_CHANNELS) == 1,
                   "ALAC: its own config's depth and rate");
  ctui_wm_meta_free(record ? &record->pub : NULL);

  record = read_file("id3.mp3", "audio/mpeg", 0);
  CTUI_TEST_ASSERT(record && !strcmp(txt(record, META_TITLE), "seed") &&
                       !strcmp(txt(record, META_CODEC), "MP3") &&
                       num(record, META_SAMPLERATE) == 8000 &&
                       num(record, META_BITRATE) > 0,
                   "MP3: ID3v2, the first frame");
  ctui_wm_meta_free(record ? &record->pub : NULL);

  record = read_file("info.wav", "audio/vnd.wave", 0);
  CTUI_TEST_ASSERT(record && !strcmp(txt(record, META_TITLE), "T") &&
                       !strcmp(txt(record, META_ARTIST), "A") &&
                       !strcmp(txt(record, META_CODEC), "PCM") &&
                       num(record, META_BITS) == 16,
                   "WAV: fmt and LIST INFO");
  ctui_wm_meta_free(record ? &record->pub : NULL);

  record = read_file("f32.wav", "audio/vnd.wave", 0);
  CTUI_TEST_ASSERT(record && num(record, META_BITS) == 32 &&
                       !strcmp(txt(record, META_CODEC), "PCM"),
                   "WAV: float samples are PCM too");
  ctui_wm_meta_free(record ? &record->pub : NULL);

  record = read_file("id3.aiff", "audio/x-aiff", 0);
  CTUI_TEST_ASSERT(record && !strcmp(txt(record, META_TITLE), "T") &&
                       num(record, META_SAMPLERATE) == 8000 &&
                       num(record, META_BITS) == 16,
                   "AIFF: COMM's 80-bit rate, an ID3 chunk");
  ctui_wm_meta_free(record ? &record->pub : NULL);

  record = read_file("sowt.aifc", "audio/x-aifc", 0);
  CTUI_TEST_ASSERT(record && !strcmp(txt(record, META_CODEC), "PCM"),
                   "AIFC: sowt is PCM");
  ctui_wm_meta_free(record ? &record->pub : NULL);

  record = read_file("tagged.ape", "audio/x-ape", CTUI_WM_META_COVER);
  CTUI_TEST_ASSERT(record && !strcmp(txt(record, META_TITLE), "Tagged Sine") &&
                       !strcmp(txt(record, META_ALBUMARTIST), "Various") &&
                       num(record, META_TRACK) == 3 &&
                       num(record, META_DISC) == 2 &&
                       num(record, META_YEAR) == 2026 &&
                       !strcmp(txt(record, META_CODEC), "APE") &&
                       num(record, META_BITS) == 8 && record->pub.cover,
                   "APE: its header and APEv2's items, a cover");
  ctui_wm_meta_free(record ? &record->pub : NULL);

  record = read_file("float.ape", "audio/x-ape", 0);
  CTUI_TEST_ASSERT(record && num(record, META_BITS) == 32,
                   "APE: MACF, the float one");
  ctui_wm_meta_free(record ? &record->pub : NULL);

  static const char *const PICS[][2] = {{"small.jpg", "image/jpeg"},
                                        {"small.png", "image/png"},
                                        {"small.bmp", "image/bmp"},
                                        {"lossy.webp", "image/webp"},
                                        {"alpha.webp", "image/webp"}};
  for (size_t i = 0; i < sizeof PICS / sizeof *PICS; i++) {
    record = read_file(PICS[i][0], PICS[i][1], 0);
    CTUI_TEST_ASSERT(record && !strcmp(record->pub.kind, "image") &&
                         num(record, META_WIDTH) == 16 &&
                         num(record, META_HEIGHT) == 8,
                     "%s: 16 x 8 (%lld x %lld)", PICS[i][0],
                     num(record, META_WIDTH), num(record, META_HEIGHT));
    ctui_wm_meta_free(record ? &record->pub : NULL);
  }

  record = read_file("lossless.webp", "image/webp", 0);
  CTUI_TEST_ASSERT(record && num(record, META_WIDTH) == 2 &&
                       num(record, META_HEIGHT) == 1,
                   "VP8L's packed size");
  ctui_wm_meta_free(record ? &record->pub : NULL);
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
  META_SRC source = {-1, (const unsigned char *)"hello", 5};
  META_REC *record = NULL;
  char err[128] = "";

  CTUI_TEST_ASSERT(ctui_wm_meta_read_src(&source, "a.txt", "text/plain", 0,
                                         &record, err, sizeof err) == 1 &&
                       !record,
                   "no provider: 1");
  CTUI_TEST_ASSERT(ctui_wm_meta_read_src(&source, "a.flac", "audio/flac", 0,
                                         &record, err, sizeof err) == -1 &&
                       !record && strstr(err, "audio"),
                   "not what its name says: -1 (%s)", err);

  /* through a file, as the plugin reads (pread: the offset untouched) */
  int fd = open("tests/data/meta/lc.m4a", O_RDONLY);
  CTUI_TEST_ASSERT(fd >= 0, "the fixture opens");

  if (fd < 0) {
    return;
  }

  long long size = lseek(fd, 0, SEEK_END);
  lseek(fd, 3, SEEK_SET);
  META_SRC src = {fd, NULL, size};
  int rc = ctui_wm_meta_read_src(&src, "lc.m4a", "audio/mp4", 0, &record, err,
                                 sizeof err);

  CTUI_TEST_ASSERT(rc == 0 && !strcmp(txt(record, META_ARTIST), "LC Artist") &&
                       lseek(fd, 0, SEEK_CUR) == 3,
                   "from a file descriptor, its offset left alone");
  ctui_wm_meta_free(record ? &record->pub : NULL);
  close(fd);
}

/* --- built here --- */

typedef struct {
  unsigned char *b;
  size_t n, cap;
} BYTES;

static void put(BYTES *bytes, const void *pane_at, size_t len) {
  if (bytes->n + len > bytes->cap) {
    bytes->cap = (bytes->n + len) * 2 + 64;
    bytes->b = realloc(bytes->b, bytes->cap);
  }

  memcpy(bytes->b + bytes->n, pane_at, len);
  bytes->n += len;
}

static void put_s(BYTES *bytes, const char *text) {
  put(bytes, text, strlen(text));
}

static void put_be32(BYTES *bytes, uint32_t value) {
  unsigned char buf[4] = {(unsigned char)(value >> 24),
                          (unsigned char)(value >> 16),
                          (unsigned char)(value >> 8), (unsigned char)value};
  put(bytes, buf, 4);
}

static void put_le32(BYTES *bytes, uint32_t value) {
  unsigned char buf[4] = {(unsigned char)value, (unsigned char)(value >> 8),
                          (unsigned char)(value >> 16),
                          (unsigned char)(value >> 24)};
  put(bytes, buf, 4);
}

static void put_synchsafe(BYTES *bytes, uint32_t value) {
  unsigned char buf[4] = {(unsigned char)((value >> 21) & 0x7F),
                          (unsigned char)((value >> 14) & 0x7F),
                          (unsigned char)((value >> 7) & 0x7F),
                          (unsigned char)(value & 0x7F)};
  put(bytes, buf, 4);
}

/* an ID3v2 frame: id, body (encoding byte included) */
static void frame(BYTES *bytes, int major, const char *id, const void *body,
                  size_t len) {
  if (major == 2) {
    put(bytes, id, 3);
    unsigned char size_bytes[3] = {(unsigned char)(len >> 16),
                                   (unsigned char)(len >> 8),
                                   (unsigned char)len};

    put(bytes, size_bytes, 3);
  }

  else {
    put(bytes, id, 4);
    if (major == 4) {
      put_synchsafe(bytes, (uint32_t)len);
    }

    else {
      put_be32(bytes, (uint32_t)len);
    }

    put(bytes, "\0\0", 2);
  }

  put(bytes, body, len);
}

static void id3_header(BYTES *bytes, int major, int flags, size_t size) {
  put_s(bytes, "ID3");
  unsigned char h[3] = {(unsigned char)major, 0, (unsigned char)flags};

  put(bytes, h, 3);
  put_synchsafe(bytes, (uint32_t)size);
}

/* an MPEG-1 layer III frame of 128 kbit/s at 44.1 kHz, stereo: 417 bytes;
 * xing: a Xing header in it counting frames */
static void mp3_frame(BYTES *bytes, long xing) {
  unsigned char frame_bytes[417] = {0xFF, 0xFB, 0x90, 0x00};
  if (xing >= 0) {
    memcpy(frame_bytes + 4 + 32, "Xing\0\0\0\x01", 8);
    frame_bytes[4 + 32 + 8] = (unsigned char)(xing >> 24);
    frame_bytes[4 + 32 + 9] = (unsigned char)(xing >> 16);
    frame_bytes[4 + 32 + 10] = (unsigned char)(xing >> 8);
    frame_bytes[4 + 32 + 11] = (unsigned char)xing;
  }

  put(bytes, frame_bytes, sizeof frame_bytes);
}

static void test_id3(void) {
  /* v2.3: UTF-16 with a BOM (an astral character, a surrogate pair),
   * TCON as "(17)", TYER, TRCK "3/12", an extended header */
  BYTES bytes = {0};
  static const unsigned char TITLE16[] = {1,    0xFF, 0xFE, 'H',  0, 'i', 0,
                                          0x3D, 0xD8, 0x00, 0xDE, 0, 0};

  frame(&bytes, 3, "TIT2", TITLE16, sizeof TITLE16);
  frame(&bytes, 3, "TCON", "\0(17)", 5);
  frame(&bytes, 3, "TYER",
        "\0"
        "1999",
        5);
  frame(&bytes, 3, "TRCK",
        "\0"
        "3/12",
        5);
  frame(&bytes, 3, "TPE2", "\0Band", 5);
  BYTES file_bytes = {0};

  id3_header(&file_bytes, 3, 0x40, 10 + bytes.n);
  put_be32(&file_bytes, 6);
  put(&file_bytes, "\0\0\0\0\0\0", 6);
  put(&file_bytes, bytes.b, bytes.n);
  mp3_frame(&file_bytes, -1);
  mp3_frame(&file_bytes, -1);
  META_REC *record =
      read_mem(file_bytes.b, file_bytes.n, "a.mp3", "audio/mpeg", 0);

  CTUI_TEST_ASSERT(record &&
                       !strcmp(txt(record, META_TITLE), "Hi\xF0\x9F\x98\x80") &&
                       !strcmp(txt(record, META_GENRE), "Rock") &&
                       !strcmp(txt(record, META_DATE), "1999") &&
                       num(record, META_TRACK) == 3 &&
                       !strcmp(txt(record, META_ALBUMARTIST), "Band") &&
                       num(record, META_BITRATE) == 128 &&
                       num(record, META_SAMPLERATE) == 44100,
                   "v2.3: UTF-16 (%s), (17), TYER, 3/12, an extended header",
                   txt(record, META_TITLE));
  ctui_wm_meta_free(record ? &record->pub : NULL);

  /* v2.4: UTF-8, TDRC over TYER whichever comes first, genre "17" and
   * "(17)Custom", a frame with a data length indicator; a Xing header */
  free(bytes.b);
  bytes = (BYTES){0};
  frame(&bytes, 4, "TYER",
        "\0"
        "1990",
        5);
  frame(&bytes, 4, "TDRC",
        "\x03"
        "2001-05-06",
        11);
  frame(&bytes, 4, "TCON",
        "\x03"
        "(17)Custom",
        11);
  frame(&bytes, 4, "TALB",
        "\x03"
        "Caf\xC3\xA9",
        6);
  frame(&bytes, 4, "TPE1", "\x02\0A\0B", 5); /* UTF-16BE, no BOM */
  free(file_bytes.b);
  file_bytes = (BYTES){0};
  id3_header(&file_bytes, 4, 0, bytes.n + 20);
  put(&file_bytes, bytes.b, bytes.n);
  put(&file_bytes, "\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0",
      20); /* padding */
  mp3_frame(&file_bytes, 1000);
  mp3_frame(&file_bytes, -1);
  record = read_mem(file_bytes.b, file_bytes.n, "a.mp3", "audio/mpeg", 0);
  CTUI_TEST_ASSERT(record && !strcmp(txt(record, META_DATE), "2001-05-06") &&
                       num(record, META_YEAR) == 2001 &&
                       !strcmp(txt(record, META_GENRE), "Custom") &&
                       !strcmp(txt(record, META_ALBUM), "Caf\xC3\xA9") &&
                       !strcmp(txt(record, META_ARTIST), "AB"),
                   "v2.4: UTF-8, UTF-16BE, TDRC over TYER, (17)Custom");
  /* 1000 frames of 1152 samples at 44.1 kHz: 26.1 s */
  CTUI_TEST_ASSERT(record && num(record, META_LENGTH) == 26,
                   "the Xing header's frame count: %lld s",
                   num(record, META_LENGTH));
  ctui_wm_meta_free(record ? &record->pub : NULL);

  /* v2.2: three-letter frames, PIC */
  free(bytes.b);
  bytes = (BYTES){0};
  frame(&bytes, 2, "TT2", "\0Old", 4);
  frame(&bytes, 2, "TCO",
        "\0"
        "8",
        2);
  static const unsigned char PIC[] = {0, 'P',  'N', 'G', 3,  'd',
                                      0, 0x89, 'P', 'N', 'G'};

  frame(&bytes, 2, "PIC", PIC, sizeof PIC);
  free(file_bytes.b);
  file_bytes = (BYTES){0};
  id3_header(&file_bytes, 2, 0, bytes.n);
  put(&file_bytes, bytes.b, bytes.n);
  mp3_frame(&file_bytes, -1);
  mp3_frame(&file_bytes, -1);
  record = read_mem(file_bytes.b, file_bytes.n, "a.mp3", "audio/mpeg",
                    CTUI_WM_META_COVER);
  CTUI_TEST_ASSERT(record && !strcmp(txt(record, META_TITLE), "Old") &&
                       !strcmp(txt(record, META_GENRE), "Jazz") &&
                       record->pub.cover && record->pub.cover_len == 4 &&
                       !strcmp(record->pub.cover_mime, "image/png"),
                   "v2.2: TT2, TCO's \"8\", PIC");
  ctui_wm_meta_free(record ? &record->pub : NULL);

  /* the whole tag unsynchronised (v2.3): FF 00 back to FF */
  free(bytes.b);
  bytes = (BYTES){0};
  frame(&bytes, 3, "TIT2", "\0\xFF\0x", 4); /* "ÿx" once undone: 3 bytes */
  /* the frame's size counts the undone body: 3 */
  bytes.b[7] = 3;
  free(file_bytes.b);
  file_bytes = (BYTES){0};
  id3_header(&file_bytes, 3, 0x80, bytes.n);
  put(&file_bytes, bytes.b, bytes.n);
  mp3_frame(&file_bytes, -1);
  mp3_frame(&file_bytes, -1);
  record = read_mem(file_bytes.b, file_bytes.n, "a.mp3", "audio/mpeg", 0);
  CTUI_TEST_ASSERT(record && !strcmp(txt(record, META_TITLE), "\xC3\xBFx"),
                   "unsynchronisation undone (%s)", txt(record, META_TITLE));
  ctui_wm_meta_free(record ? &record->pub : NULL);

  /* ID3v1.1 alone: a track, Windows-1252 (0x92 a ’), a genre; APEv2
   * before it wins where both say */
  free(file_bytes.b);
  file_bytes = (BYTES){0};
  mp3_frame(&file_bytes, -1);
  mp3_frame(&file_bytes, -1);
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
  put(&file_bytes, ape.b, ape.n);
  put(&file_bytes, tag.b, tag.n);
  unsigned char v1_tag[128] = "TAG";

  memcpy(v1_tag + 3, "V1 Title", 8);
  memcpy(v1_tag + 33, "It\x92s", 4);
  memcpy(v1_tag + 93, "1987", 4);
  v1_tag[126] = 7;
  v1_tag[127] = 17;
  put(&file_bytes, v1_tag, sizeof v1_tag);
  record = read_mem(file_bytes.b, file_bytes.n, "a.mp3", "audio/mpeg", 0);
  CTUI_TEST_ASSERT(
      record && !strcmp(txt(record, META_TITLE), "Ape Title") &&
          !strcmp(txt(record, META_ARTIST), "It\xE2\x80\x99s") &&
          num(record, META_TRACK) == 7 && num(record, META_YEAR) == 1987 &&
          !strcmp(txt(record, META_GENRE), "Rock"),
      "APEv2 over ID3v1.1; 1252's quote (%s)", txt(record, META_ARTIST));
  ctui_wm_meta_free(record ? &record->pub : NULL);
  free(ape.b);
  free(tag.b);
  free(bytes.b);
  free(file_bytes.b);
}

/* a FLAC PICTURE block's body: type, MIME, no description, the bytes */
static void flac_picture(BYTES *bytes, uint32_t type, const char *data) {
  BYTES picture_bytes = {0};
  put_be32(&picture_bytes, type);
  put_be32(&picture_bytes, 9);
  put_s(&picture_bytes, "image/png");
  put_be32(&picture_bytes, 0);
  put(&picture_bytes, "\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0", 16);
  put_be32(&picture_bytes, (uint32_t)strlen(data));
  put_s(&picture_bytes, data);
  unsigned char h[4] = {6, (unsigned char)(picture_bytes.n >> 16),
                        (unsigned char)(picture_bytes.n >> 8),
                        (unsigned char)picture_bytes.n};

  put(bytes, h, 4);
  put(bytes, picture_bytes.b, picture_bytes.n);
  free(picture_bytes.b);
}

static void test_flac_ogg(void) {
  BYTES bytes = {0};
  put_s(&bytes, "fLaC");
  unsigned char stream_info[4 + 34] = {0, 0, 0, 34};

  /* 44100 Hz (0x0AC44), 2 channels, 16 bits, 441000 samples */
  stream_info[4 + 10] = 0x0A;
  stream_info[4 + 11] = 0xC4;
  stream_info[4 + 12] = 0x40 | (1 << 1) | 0;
  stream_info[4 + 13] = 0xF0;
  stream_info[4 + 14] = 0x00;
  stream_info[4 + 15] = 0x06;
  stream_info[4 + 16] = 0xBA;
  stream_info[4 + 17] = 0xA8;
  put(&bytes, stream_info, sizeof stream_info);
  flac_picture(&bytes, 4, "back");
  flac_picture(&bytes, 3, "front");
  size_t last = bytes.n;

  flac_picture(&bytes, 5, "leaflet");
  bytes.b[last] |= 0x80; /* the last block */
  META_REC *record =
      read_mem(bytes.b, bytes.n, "a.flac", "audio/flac", CTUI_WM_META_COVER);

  CTUI_TEST_ASSERT(
      record && num(record, META_SAMPLERATE) == 44100 &&
          num(record, META_CHANNELS) == 2 && num(record, META_BITS) == 16 &&
          num(record, META_LENGTH) == 10 && record->pub.cover &&
          record->pub.cover_len == 5 && !memcmp(record->pub.cover, "front", 5),
      "FLAC: STREAMINFO's bits, the front cover over others");
  CTUI_TEST_ASSERT(record && num(record, META_BITRATE) == 0 &&
                       record->v[META_BITRATE].has,
                   "the average bitrate from the size (0 kbit/s here)");
  ctui_wm_meta_free(record ? &record->pub : NULL);
  free(bytes.b);

  /* an Ogg Vorbis stream whose comment packet runs over three pages */
  BYTES comments = {0};
  put_s(&comments, "\x03vorbis");
  put_le32(&comments, 3);
  put_s(&comments, "fix");
  put_le32(&comments, 2);
  char big[600];

  memset(big, 'x', sizeof big);
  memcpy(big, "COMMENT=", 8);
  put_le32(&comments, sizeof big);
  put(&comments, big, sizeof big);
  put_le32(&comments, 13);
  put_s(&comments, "ARTIST=Pages");
  put(&comments, "\x01", 1);
  unsigned char id[30] = "\x01vorbis";

  id[11] = 2;
  id[12] = 0x44;
  id[13] = 0xAC; /* 44100 */
  BYTES ogg_bytes = {0};

  for (int page = 0; page < 5; page++) {
    const unsigned char *body = page == 0 ? id : comments.b + (page - 1) * 255;
    size_t len = page == 0  ? sizeof id
                 : page < 4 ? (comments.n - (size_t)(page - 1) * 255 > 255
                                   ? 255
                                   : comments.n - (size_t)(page - 1) * 255)
                            : 0;
    unsigned char h[28] = "OggS";
    long long granule = page == 4 ? 441000 : 0;

    for (int k = 0; k < 8; k++) {
      h[6 + k] = (unsigned char)(granule >> (8 * k));
    }

    h[14] = 7; /* the serial */
    h[26] = 1;
    h[27] = (unsigned char)(page == 4 ? 0 : len);
    put(&ogg_bytes, h, sizeof h);

    if (page < 4) {
      put(&ogg_bytes, body, len);
    }
  }

  record = read_mem(ogg_bytes.b, ogg_bytes.n, "a.ogg", "audio/x-vorbis+ogg", 0);
  CTUI_TEST_ASSERT(record && !strcmp(txt(record, META_ARTIST), "Pages") &&
                       num(record, META_CHANNELS) == 2 &&
                       num(record, META_LENGTH) == 10,
                   "Ogg: a comment over three pages, the length (%s %lld)",
                   txt(record, META_ARTIST), num(record, META_LENGTH));
  ctui_wm_meta_free(record ? &record->pub : NULL);
  free(comments.b);
  free(ogg_bytes.b);
}

static void test_riff(void) {
  BYTES w = {0};
  BYTES list = {0};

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
  META_REC *record = read_mem(w.b, w.n, "a.wav", "audio/vnd.wave", 0);

  CTUI_TEST_ASSERT(record &&
                       !strcmp(txt(record, META_TITLE), "Ca\xC3\xAF"
                                                        "d\xC3\xA9s") &&
                       num(record, META_YEAR) == 1975 &&
                       num(record, META_LENGTH) == 1 &&
                       num(record, META_BITS) == 16,
                   "WAV: INFO in Latin-1, a cut-short file's length what it "
                   "holds (%s)",
                   txt(record, META_TITLE));
  ctui_wm_meta_free(record ? &record->pub : NULL);
  free(w.b);
  free(list.b);
}

static void test_video(void) {
  META_REC *record = read_file("h264.mp4", "video/mp4", 0);
  CTUI_TEST_ASSERT(
      record && !strcmp(record->pub.kind, "video") &&
          !strcmp(txt(record, META_VCODEC), "H264") &&
          num(record, META_WIDTH) == 64 && num(record, META_HEIGHT) == 48 &&
          num(record, META_FPS) == 25 && num(record, META_LENGTH) == 2 &&
          !strcmp(txt(record, META_CODEC), "AAC") &&
          num(record, META_SAMPLERATE) == 44100 &&
          !strcmp(txt(record, META_TITLE), "Clip Title") &&
          num(record, META_YEAR) == 2024 && num(record, META_BITRATE) > 0,
      "MP4: H.264 and AAC, its tags (%s %lldx%lld %lld fps)",
      txt(record, META_VCODEC), num(record, META_WIDTH),
      num(record, META_HEIGHT), num(record, META_FPS));
  ctui_wm_meta_free(record ? &record->pub : NULL);

  record = read_file("av1frag.mp4", "video/mp4", 0);
  CTUI_TEST_ASSERT(record && !strcmp(txt(record, META_VCODEC), "AV1") &&
                       num(record, META_FPS) == 10 &&
                       num(record, META_LENGTH) == 1 &&
                       num(record, META_WIDTH) == 64,
                   "fragmented MP4: frames and length from its fragments "
                   "(%lld fps, %lld s)",
                   num(record, META_FPS), num(record, META_LENGTH));
  ctui_wm_meta_free(record ? &record->pub : NULL);

  record = read_file("vp9.webm", "video/webm", 0);
  CTUI_TEST_ASSERT(
      record && !strcmp(txt(record, META_VCODEC), "VP9") &&
          num(record, META_WIDTH) == 80 && num(record, META_HEIGHT) == 60 &&
          num(record, META_FPS) == 30 && num(record, META_LENGTH) == 3 &&
          !strcmp(txt(record, META_CODEC), "Opus") &&
          num(record, META_CHANNELS) == 1 &&
          num(record, META_SAMPLERATE) == 48000 &&
          !strcmp(txt(record, META_TITLE), "Web Title"),
      "WebM: VP9 and Opus, Info's title and length (%s %lld s)",
      txt(record, META_VCODEC), num(record, META_LENGTH));
  ctui_wm_meta_free(record ? &record->pub : NULL);

  record = read_file("hevc.mkv", "video/matroska", CTUI_WM_META_COVER);
  CTUI_TEST_ASSERT(record && !strcmp(txt(record, META_VCODEC), "HEVC") &&
                       num(record, META_FPS) == 24 &&
                       num(record, META_WIDTH) == 96 &&
                       !strcmp(txt(record, META_ARTIST), "Mkv Artist") &&
                       num(record, META_COVER) == 1 && record->pub.cover &&
                       !strcmp(record->pub.cover_mime, "image/png") &&
                       !record->v[META_CODEC].has,
                   "Matroska: HEVC at 23.976, the tags after the clusters "
                   "(through the SeekHead), cover.png attached");
  ctui_wm_meta_free(record ? &record->pub : NULL);

  record = read_file("opus.mka", "audio/matroska", 0);
  CTUI_TEST_ASSERT(record && !strcmp(record->pub.kind, "audio") &&
                       !strcmp(txt(record, META_CODEC), "Opus") &&
                       !strcmp(txt(record, META_ALBUM), "Mka Album") &&
                       num(record, META_LENGTH) == 2 &&
                       !record->v[META_VCODEC].has,
                   "Matroska audio: a song (%s, %lld s)",
                   txt(record, META_ALBUM), num(record, META_LENGTH));
  ctui_wm_meta_free(record ? &record->pub : NULL);
  record = read_file("hevc.mkv", "audio/matroska", 0);
  CTUI_TEST_ASSERT(!record, "a video named as audio: no sound, not read");
  ctui_wm_meta_free(record ? &record->pub : NULL);

  record = read_file("mjpeg.avi", "video/vnd.avi", 0);
  CTUI_TEST_ASSERT(
      record && !strcmp(txt(record, META_VCODEC), "MJPEG") &&
          num(record, META_WIDTH) == 32 && num(record, META_HEIGHT) == 24 &&
          num(record, META_FPS) == 4 && num(record, META_LENGTH) == 2 &&
          !strcmp(txt(record, META_CODEC), "PCM") &&
          num(record, META_BITS) == 8 &&
          !strcmp(txt(record, META_TITLE), "Avi Title"),
      "AVI: MJPEG and PCM, INFO's title (%s %lld s)", txt(record, META_VCODEC),
      num(record, META_LENGTH));
  ctui_wm_meta_free(record ? &record->pub : NULL);

  record = read_file("wmv2.wmv", "video/x-ms-wmv", 0);
  CTUI_TEST_ASSERT(record && !strcmp(txt(record, META_VCODEC), "WMV8") &&
                       num(record, META_WIDTH) == 32 &&
                       num(record, META_HEIGHT) == 24 &&
                       !strcmp(txt(record, META_CODEC), "WMA") &&
                       num(record, META_SAMPLERATE) == 22050 &&
                       num(record, META_LENGTH) == 1 &&
                       !strcmp(txt(record, META_TITLE), "Wmv Title") &&
                       !strcmp(txt(record, META_ALBUM), "Wmv Album"),
                   "ASF: WMV and WMA streams, the content descriptions (%s %s)",
                   txt(record, META_VCODEC), txt(record, META_ALBUM));
  ctui_wm_meta_free(record ? &record->pub : NULL);
  record = read_file("wmv2.wmv", "audio/x-ms-wma", 0);
  CTUI_TEST_ASSERT(record && !strcmp(record->pub.kind, "audio") &&
                       !strcmp(txt(record, META_ARTIST), "Wmv Artist"),
                   "as WMA: the sound and the tags");
  ctui_wm_meta_free(record ? &record->pub : NULL);

  record = read_file("lc.m4a", "video/mp4", 0);
  CTUI_TEST_ASSERT(record && !strcmp(txt(record, META_CODEC), "AAC") &&
                       !record->v[META_VCODEC].has,
                   "an MP4 with only sound as a video: its sound");
  ctui_wm_meta_free(record ? &record->pub : NULL);
}

static META_REC *read_md(const char *text) {
  return read_mem((const unsigned char *)text, strlen(text), "a.md",
                  "text/markdown", 0);
}

static void test_markdown(void) {
  META_REC *record = read_md("---\n"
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
  CTUI_TEST_ASSERT(record && !strcmp(record->pub.kind, "markdown") &&
                       !strcmp(txt(record, META_TITLE), "Lemon: Cake") &&
                       !strcmp(txt(record, META_AUTHOR), "Ada") &&
                       num(record, META_YEAR) == 2024 &&
                       !strcmp(txt(record, META_TAG),
                               "recipe, baking, sweet, dessert, family"),
                   "YAML: quotes, a comment, flow and block lists, a block "
                   "scalar and a nested map left out (%s | %s)",
                   txt(record, META_TITLE), txt(record, META_TAG));
  CTUI_TEST_ASSERT(record &&
                       strstr(txt(record, META_FM), "description:\nparams:") &&
                       strstr(txt(record, META_FM), "\ndate: 2024-03-01\n"),
                   "fm: a line per key (%s)", txt(record, META_FM));
  ctui_wm_meta_free(record ? &record->pub : NULL);

  record =
      read_md("\xEF\xBB\xBF+++\r\ntitle = \"Hugo\"\r\ntags = [\"a\", \"b\"]\r\n"
              "[params]\r\nauthor = \"nope\"\r\n+++\r\nbody\r\n");
  CTUI_TEST_ASSERT(record && !strcmp(txt(record, META_TITLE), "Hugo") &&
                       !strcmp(txt(record, META_TAG), "a, b") &&
                       !record->v[META_AUTHOR].has,
                   "TOML after a BOM, CRLF, a table's keys its own (%s)",
                   txt(record, META_TITLE));
  ctui_wm_meta_free(record ? &record->pub : NULL);

  record =
      read_md("intro\n\n```\n# code\n```\n\nReal *Title*\n=====\n# Later\n");
  CTUI_TEST_ASSERT(record && !strcmp(txt(record, META_TITLE), "Real *Title*"),
                   "no front matter: the first heading, not in code (%s)",
                   txt(record, META_TITLE));
  ctui_wm_meta_free(record ? &record->pub : NULL);
  record = read_md("  ## Second ##\n");
  CTUI_TEST_ASSERT(record && !strcmp(txt(record, META_TITLE), "Second"),
                   "an ATX heading's closing hashes off (%s)",
                   txt(record, META_TITLE));
  ctui_wm_meta_free(record ? &record->pub : NULL);
  record = read_md("---\ntitle: never closed\n#hashtag\n");
  CTUI_TEST_ASSERT(record && !record->v[META_TITLE].has &&
                       !record->v[META_FM].has,
                   "an unclosed fence isn't front matter, #x no heading");
  ctui_wm_meta_free(record ? &record->pub : NULL);
}

/* a PDF made here: objects in order, a classic table, a trailer */
static void pdf_build(BYTES *bytes, const char *const *objs, int count,
                      const char *trailer) {
  long long off[16];
  put_s(bytes, "%PDF-1.4\n");

  for (int i = 0; i < count; i++) {
    char h[32];
    off[i] = (long long)bytes->n;
    snprintf(h, sizeof h, "%d 0 obj\n", i + 1);
    put_s(bytes, h);
    put_s(bytes, objs[i]);
    put_s(bytes, "\nendobj\n");
  }

  long long x = (long long)bytes->n;
  char line[64];

  snprintf(line, sizeof line, "xref\n0 %d\n0000000000 65535 f \n", count + 1);
  put_s(bytes, line);

  for (int i = 0; i < count; i++) {
    snprintf(line, sizeof line, "%010lld 00000 n \n", off[i]);
    put_s(bytes, line);
  }

  put_s(bytes, "trailer\n");
  put_s(bytes, trailer);
  snprintf(line, sizeof line, "\nstartxref\n%lld\n%%%%EOF\n", x);
  put_s(bytes, line);
}

static void test_pdf(void) {
  /* ghostscript's: 1.4 a classic table, 1.7 an xref stream and the Info and
   * page tree inside an object stream; the author UTF-16 with an emoji */
  static const char *const SAMPLES[] = {"classic.pdf", "xrefstream.pdf"};
  for (int i = 0; i < 2; i++) {
    META_REC *record = read_file(SAMPLES[i], "application/pdf", 0);
    CTUI_TEST_ASSERT(
        record && !strcmp(record->pub.kind, "pdf") &&
            !strcmp(txt(record, META_TITLE), "Fixture (two) Pages") &&
            !strcmp(txt(record, META_AUTHOR), "\xc3\x84"
                                              "da \xf0\x9f\x98\x80") &&
            !strcmp(txt(record, META_DATE), "2024-03-01") &&
            !strcmp(txt(record, META_TAG), "alpha, beta") &&
            num(record, META_PAGES) == 2,
        "%s: Info's strings (escapes, UTF-16), 2 pages (%s | %s "
        "| %lld)",
        SAMPLES[i], txt(record, META_TITLE), txt(record, META_AUTHOR),
        num(record, META_PAGES));
    ctui_wm_meta_free(record ? &record->pub : NULL);
  }

  /* Quartz's indirect strings, PDFDocEncoding's dash, octal escapes, an
   * incremental update whose newer section says where Info went */
  BYTES bytes = {0};
  pdf_build(&bytes,
            (const char *const[]){
                "<< /Type /Catalog /Pages 2 0 R >>",
                "<< /Type /Pages /Kids [] /Count 7 >>",
                "<< /Title 4 0 R /Author (M\\374ller \\204 Co) >>",
                "(Indirect \\(title\\))",
            },
            4, "<< /Size 5 /Root 1 0 R /Info 3 0 R >>");
  META_REC *record = read_mem(bytes.b, bytes.n, "a.pdf", "application/pdf", 0);

  CTUI_TEST_ASSERT(
      record && !strcmp(txt(record, META_TITLE), "Indirect (title)") &&
          !strcmp(txt(record, META_AUTHOR), "M\xc3\xbcller \xe2\x80\x94 Co") &&
          num(record, META_PAGES) == 7,
      "an indirect title, PDFDocEncoding (%s | %s)", txt(record, META_TITLE),
      txt(record, META_AUTHOR));
  ctui_wm_meta_free(record ? &record->pub : NULL);
  /* the update: object 3 again, later, and a /Prev */
  long long prev = 0;
  const char *sx = memmem(bytes.b, bytes.n, "startxref\n", 10);
  prev = sx ? strtoll(sx + 10, NULL, 10) : 0;
  long long at = (long long)bytes.n;
  put_s(&bytes, "3 0 obj\n<< /Title (Updated) >>\nendobj\n");
  long long x = (long long)bytes.n;
  char text[256];

  snprintf(text, sizeof text,
           "xref\n3 1\n%010lld 00000 n \ntrailer\n<< /Size 5 /Root 1 0 R "
           "/Info 3 0 R /Prev %lld >>\nstartxref\n%lld\n%%%%EOF\n",
           at, prev, x);
  put_s(&bytes, text);
  record = read_mem(bytes.b, bytes.n, "a.pdf", "application/pdf", 0);
  CTUI_TEST_ASSERT(record && !strcmp(txt(record, META_TITLE), "Updated") &&
                       num(record, META_PAGES) == 7,
                   "an update: the newest section first, the older ones "
                   "along /Prev (%s %lld)",
                   txt(record, META_TITLE), num(record, META_PAGES));
  ctui_wm_meta_free(record ? &record->pub : NULL);
  free(bytes.b);

  /* broken: no xref at all (the linearized dict's /N still says), a
   * /Prev pointing at itself, not a PDF */
  static const char LIN[] = "%PDF-1.5\n1 0 obj\n<< /Linearized 1 /L 99 /N 12 "
                            ">>\nendobj\nstartxref\n999999\n%%EOF\n";
  record = read_mem((const unsigned char *)LIN, sizeof LIN - 1, "a.pdf",
                    "application/pdf", 0);
  CTUI_TEST_ASSERT(record && num(record, META_PAGES) == 12,
                   "no cross-reference: the linearized count (%lld)",
                   num(record, META_PAGES));
  ctui_wm_meta_free(record ? &record->pub : NULL);
  BYTES loop = {0};
  pdf_build(&loop, (const char *const[]){"<< /Pages 2 0 R >>"}, 1,
            "<< /Root 1 0 R /Prev 9 >>");
  const char *xref_at = memmem(loop.b, loop.n, "startxref\n", 10);
  char self[32];
  snprintf(self, sizeof self, "/Prev %lld",
           xref_at ? strtoll(xref_at + 10, NULL, 10) : 0);
  char *prev_at = memmem(loop.b, loop.n, "/Prev 9", 7);
  BYTES fixed = {0};

  if (prev_at) {
    /* the same length: its own offset in place of 9's */
    put(&fixed, loop.b, (size_t)(prev_at - (char *)loop.b));
    put_s(&fixed, self);
    put(&fixed, prev_at + 7, loop.n - (size_t)(prev_at + 7 - (char *)loop.b));
  }

  record = read_mem(fixed.b, fixed.n, "a.pdf", "application/pdf", 0);
  CTUI_TEST_ASSERT(record != NULL, "a /Prev loop: read, ended");
  ctui_wm_meta_free(record ? &record->pub : NULL);
  free(loop.b);
  free(fixed.b);
  record = read_mem((const unsigned char *)"PK\3\4", 4, "a.pdf",
                    "application/pdf", 0);
  CTUI_TEST_ASSERT(!record, "not a PDF: not read");
}

/* an sfnt made here: name (a Mac and a Windows family, the typographic
 * ones), OS/2's weight, maxp's glyphs; woff: as WOFF, name zlib'd */
static void font_build(BYTES *bytes, int woff, int fvar) {
  BYTES name = {0};
  static const struct {
    int plat, enc, lang, id;
    const char *s;
  } NAMES[] = {{1, 0, 0, 1, "Mac Family"},
               {3, 1, 0x409, 1, "Fixture Sans"},
               {3, 1, 0x409, 2, "Bold"},
               {3, 1, 0x407, 4, "Deutsch"},
               {3, 1, 0x409, 4, "Fixture Sans Bold"},
               {3, 1, 0x409, 16, "Fixture"},
               {3, 1, 0x409, 17, "Sans Bold"}};
  int name_count = (int)(sizeof NAMES / sizeof *NAMES);
  BYTES strs = {0};
  put(&name, "\0\0", 2);
  unsigned char h[2] = {0, (unsigned char)name_count};
  put(&name, h, 2);
  unsigned base = 6 + 12 * (unsigned)name_count;
  unsigned char be_bytes[2] = {(unsigned char)(base >> 8), (unsigned char)base};

  put(&name, be_bytes, 2);
  for (int i = 0; i < name_count; i++) {
    size_t off = strs.n;
    size_t len = 0;

    for (const char *c = NAMES[i].s; *c; c++) {
      unsigned char utf16_unit[2] = {0, (unsigned char)*c};
      put(&strs, NAMES[i].plat == 1 ? utf16_unit + 1 : utf16_unit,
          NAMES[i].plat == 1 ? 1 : 2);
      len += NAMES[i].plat == 1 ? 1 : 2;
    }

    unsigned char rec[12] = {0,
                             (unsigned char)NAMES[i].plat,
                             0,
                             (unsigned char)NAMES[i].enc,
                             (unsigned char)(NAMES[i].lang >> 8),
                             (unsigned char)NAMES[i].lang,
                             0,
                             (unsigned char)NAMES[i].id,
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
  } TABLES[4] = {{"OS/2", os2, sizeof os2},
                 {"maxp", maxp, sizeof maxp},
                 {"name", name.b, name.n},
                 {"fvar", maxp, sizeof maxp}};
  int table_count = fvar ? 4 : 3;
  unsigned char *z[4] = {NULL};
  uLongf packed_lens[4] = {0};

  for (int i = 0; woff && i < table_count; i++) {
    /* only name shrinks */
    packed_lens[i] = compressBound(TABLES[i].n);
    z[i] = malloc(packed_lens[i]);

    if (compress(z[i], &packed_lens[i], TABLES[i].b, TABLES[i].n) != Z_OK ||
        packed_lens[i] >= TABLES[i].n) {
      free(z[i]);
      z[i] = NULL;
    }
  }

  size_t dir =
      woff ? 44 + 20 * (size_t)table_count : 12 + 16 * (size_t)table_count;
  if (woff) {
    put_s(bytes, "wOFF");
    put_be32(bytes, 0x00010000);
    put_be32(bytes, 0); /* length: unread */
    unsigned char nt2[4] = {0, (unsigned char)table_count, 0, 0};

    put(bytes, nt2, 4);
    for (int i = 0; i < 7; i++) {
      put_be32(bytes, 0);
    }
  }

  else {
    put_be32(bytes, 0x00010000);
    unsigned char nt2[8] = {0, (unsigned char)table_count, 0, 0, 0, 0, 0, 0};

    put(bytes, nt2, 8);
  }

  size_t at = dir;
  for (int i = 0; i < table_count; i++) {
    size_t len = z[i] ? packed_lens[i] : TABLES[i].n;
    put_s(bytes, TABLES[i].tag);

    if (woff) {
      put_be32(bytes, (uint32_t)at);
      put_be32(bytes, (uint32_t)len);
      put_be32(bytes, (uint32_t)TABLES[i].n);
      put_be32(bytes, 0);
    }

    else {
      put_be32(bytes, 0);
      put_be32(bytes, (uint32_t)at);
      put_be32(bytes, (uint32_t)len);
    }

    at += (len + 3) & ~(size_t)3;
  }

  for (int i = 0; i < table_count; i++) {
    size_t len = z[i] ? packed_lens[i] : TABLES[i].n;
    put(bytes, z[i] ? z[i] : TABLES[i].b, len);
    put(bytes, "\0\0\0", ((len + 3) & ~(size_t)3) - len);
    free(z[i]);
  }

  free(name.b);
}

static void test_font(void) {
  for (int woff = 0; woff < 2; woff++) {
    BYTES bytes = {0};
    font_build(&bytes, woff, woff);
    META_REC *record = read_mem(bytes.b, bytes.n, woff ? "a.woff" : "a.ttf",
                                woff ? "font/woff" : "font/ttf", 0);

    CTUI_TEST_ASSERT(
        record && !strcmp(record->pub.kind, "font") &&
            !strcmp(txt(record, META_FAMILY), "Fixture") &&
            !strcmp(txt(record, META_STYLE), "Sans Bold") &&
            !strcmp(txt(record, META_TITLE), "Fixture Sans Bold") &&
            num(record, META_WEIGHT) == 700 &&
            num(record, META_GLYPHS) == 300 &&
            num(record, META_VARIABLE) == woff,
        "%s: the typographic family over the legacy one, US "
        "English over German, weight, glyphs (%s | %s | %s)",
        woff ? "WOFF (name zlib'd)" : "TrueType", txt(record, META_FAMILY),
        txt(record, META_STYLE), txt(record, META_TITLE));
    ctui_wm_meta_free(record ? &record->pub : NULL);

    /* cut anywhere */
    for (size_t k = 0; k < bytes.n; k++) {
      record = read_mem(bytes.b, k, "a.ttf", "font/ttf", 0);
      ctui_wm_meta_free(record ? &record->pub : NULL);
    }

    free(bytes.b);
  }

  /* a collection: its first face */
  BYTES face = {0};
  BYTES ttc = {0};

  font_build(&face, 0, 0);
  put_s(&ttc, "ttcf");
  put_be32(&ttc, 0x00010000);
  put_be32(&ttc, 1);
  put_be32(&ttc, 16);
  /* the face's offsets are from the file's start: moved by 16 */
  size_t fn = face.n;
  unsigned char *font_bytes = face.b;

  for (int i = 0; i < 3; i++) {
    unsigned char *off = font_bytes + 12 + 16 * i + 8;
    uint32_t value = meta_be32(off) + 16;

    off[0] = (unsigned char)(value >> 24);
    off[1] = (unsigned char)(value >> 16);
    off[2] = (unsigned char)(value >> 8);
    off[3] = (unsigned char)value;
  }

  put(&ttc, font_bytes, fn);
  META_REC *record = read_mem(ttc.b, ttc.n, "a.ttc", "font/collection", 0);

  CTUI_TEST_ASSERT(record && !strcmp(txt(record, META_FAMILY), "Fixture"),
                   "a collection's first face (%s)", txt(record, META_FAMILY));
  ctui_wm_meta_free(record ? &record->pub : NULL);
  free(face.b);
  free(ttc.b);
  record = read_mem((const unsigned char *)"PK\3\4xxxxxxxxxxxx", 16, "a.otf",
                    "application/vnd.oasis.opendocument.formula-template", 0);
  CTUI_TEST_ASSERT(!record &&
                       !strcmp(ctui_wm_meta_kind("a.otf", "application/"
                                                          "vnd.oasis."
                                                          "opendocument."
                                                          "formula-template"),
                               "font"),
                   "an .otf is taken as a font, an ODF template isn't read");
}

static void put_le16(BYTES *bytes, unsigned value) {
  unsigned char buf[2] = {(unsigned char)value, (unsigned char)(value >> 8)};
  put(bytes, buf, 2);
}

/* a zip of `count` members (name, text), deflated or stored */
static void zip_build(BYTES *bytes, const char *const (*members)[2], int count,
                      int deflated) {
  BYTES central = {0};
  for (int i = 0; i < count; i++) {
    const char *name = members[i][0];
    const char *text = members[i][1];
    size_t len = strlen(text);
    size_t packed_len = len;
    unsigned char *z = (unsigned char *)strdup(text);

    if (deflated) {
      z_stream stream;
      memset(&stream, 0, sizeof stream);

      unsigned char *buf = malloc(len + 64);
      deflateInit2(&stream, 9, Z_DEFLATED, -MAX_WBITS, 8, Z_DEFAULT_STRATEGY);
      stream.next_in = (unsigned char *)text;
      stream.avail_in = (uInt)len;
      stream.next_out = buf;
      stream.avail_out = (uInt)len + 64;
      deflate(&stream, Z_FINISH);
      packed_len = len + 64 - stream.avail_out;
      deflateEnd(&stream);
      free(z);
      z = buf;
    }

    uint32_t local = (uint32_t)bytes->n;
    uint32_t crc = (uint32_t)crc32(0, (const unsigned char *)text, (uInt)len);

    put_s(bytes, "PK\3\4");
    put_le16(bytes, 20);
    put_le16(bytes, 0);
    put_le16(bytes, deflated ? 8 : 0);
    put_le32(bytes, 0);
    put_le32(bytes, crc);
    put_le32(bytes, (uint32_t)packed_len);
    put_le32(bytes, (uint32_t)len);
    put_le16(bytes, (unsigned)strlen(name));
    put_le16(bytes, 0);
    put_s(bytes, name);
    put(bytes, z, packed_len);
    put_s(&central, "PK\1\2");
    put_le16(&central, 20);
    put_le16(&central, 20);
    put_le16(&central, 0);
    put_le16(&central, deflated ? 8 : 0);
    put_le32(&central, 0);
    put_le32(&central, crc);
    put_le32(&central, (uint32_t)packed_len);
    put_le32(&central, (uint32_t)len);
    put_le16(&central, (unsigned)strlen(name));
    put_le16(&central, 0);
    put_le16(&central, 0);
    put_le16(&central, 0);
    put_le16(&central, 0);
    put_le32(&central, 0);
    put_le32(&central, local);
    put_s(&central, name);
    free(z);
  }

  uint32_t at = (uint32_t)bytes->n;
  put(bytes, central.b, central.n);
  put_s(bytes, "PK\5\6");
  put_le16(bytes, 0);
  put_le16(bytes, 0);
  put_le16(bytes, (unsigned)count);
  put_le16(bytes, (unsigned)count);
  put_le32(bytes, (uint32_t)central.n);
  put_le32(bytes, at);
  put_le16(bytes, 0);
  free(central.b);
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
    BYTES bytes = {0};
    zip_build(&bytes, DOCX, 3, z);
    META_REC *record = read_mem(bytes.b, bytes.n, "a.docx",
                                "application/vnd.openxmlformats-officedocument."
                                "wordprocessingml.document",
                                0);

    CTUI_TEST_ASSERT(
        record && !strcmp(record->pub.kind, "document") &&
            !strcmp(txt(record, META_TITLE), "Q&A \xe2\x80\x94 notes") &&
            !strcmp(txt(record, META_AUTHOR), "Ada") &&
            !strcmp(txt(record, META_DATE), "2024-03-01") &&
            !strcmp(txt(record, META_TAG), "a, b") &&
            num(record, META_PAGES) == 12,
        "docx (%s): core.xml's entities, app.xml's pages (%s)",
        z ? "deflated" : "stored", txt(record, META_TITLE));
    ctui_wm_meta_free(record ? &record->pub : NULL);

    for (size_t k = 0; k < bytes.n; k++) {
      record = read_mem(bytes.b, k, "a.docx",
                        "application/vnd.openxmlformats-officedocument."
                        "wordprocessingml.document",
                        0);
      ctui_wm_meta_free(record ? &record->pub : NULL);
    }

    free(bytes.b);
  }

  static const char *const ODT[][2] = {
      {"mimetype", "application/vnd.oasis.opendocument.text"},
      {"meta.xml",
       "<office:meta><meta:initial-creator>Bea</meta:initial-creator>"
       "<dc:creator>Cid</dc:creator><dc:title>Odt</dc:title>"
       "<meta:creation-date>2023-08-28T09:00:00</meta:creation-date>"
       "<meta:document-statistic meta:table-count=\"0\" "
       "meta:page-count=\"3\"/></office:meta>"}};
  BYTES office_bytes = {0};
  zip_build(&office_bytes, ODT, 2, 1);
  META_REC *record = read_mem(office_bytes.b, office_bytes.n, "a.odt",
                              "application/vnd.oasis.opendocument.text", 0);

  CTUI_TEST_ASSERT(record && !strcmp(txt(record, META_TITLE), "Odt") &&
                       !strcmp(txt(record, META_AUTHOR), "Bea") &&
                       num(record, META_PAGES) == 3 &&
                       num(record, META_YEAR) == 2023,
                   "odt: the initial creator over the last, the page-count "
                   "attribute (%s %lld)",
                   txt(record, META_AUTHOR), num(record, META_PAGES));
  ctui_wm_meta_free(record ? &record->pub : NULL);
  free(office_bytes.b);
  static const char *const EPUB[][2] = {
      {"mimetype", "application/epub+zip"},
      {"META-INF/container.xml",
       "<container><rootfiles><rootfile full-path=\"OEBPS/content.opf\"/>"
       "</rootfiles></container>"},
      {"OEBPS/content.opf",
       "<package><metadata><dc:title>Book</dc:title><dc:creator "
       "opf:role=\"aut\">Dee</dc:creator><dc:date>1999</dc:date>"
       "</metadata></package>"}};

  office_bytes = (BYTES){0};
  zip_build(&office_bytes, EPUB, 3, 1);
  record = read_mem(office_bytes.b, office_bytes.n, "a.epub",
                    "application/epub+zip", 0);
  CTUI_TEST_ASSERT(record && !strcmp(txt(record, META_TITLE), "Book") &&
                       !strcmp(txt(record, META_AUTHOR), "Dee") &&
                       num(record, META_YEAR) == 1999,
                   "EPUB: container.xml to the package's Dublin Core (%s)",
                   txt(record, META_TITLE));
  ctui_wm_meta_free(record ? &record->pub : NULL);
  free(office_bytes.b);
}

static void test_torrent(void) {
  static const char ONE[] =
      "d8:announce34:udp://tracker.example.org:1337/ann4:infod6:lengthi"
      "4294967296e4:name7:big.iso12:piece lengthi262144e6:pieces0:ee";
  META_REC *record = read_mem((const unsigned char *)ONE, sizeof ONE - 1,
                              "a.torrent", "application/x-bittorrent", 0);

  CTUI_TEST_ASSERT(
      record && !strcmp(record->pub.kind, "torrent") &&
          !strcmp(txt(record, META_TITLE), "big.iso") &&
          num(record, META_FILES) == 1 &&
          num(record, META_TOTAL) == 4294967296LL &&
          !strcmp(txt(record, META_TRACKER), "tracker.example.org"),
      "a one-file torrent (%s %lld %s)", txt(record, META_TITLE),
      num(record, META_TOTAL), txt(record, META_TRACKER));
  ctui_wm_meta_free(record ? &record->pub : NULL);
  static const char MANY[] =
      "d4:infod5:filesld6:lengthi10e4:pathl1:aeed6:lengthi20e4:pathl1:bee"
      "d6:lengthi30e4:pathl1:ceee4:name3:dir10:name.utf-86:D\xc3\xafr!!ee";

  record = read_mem((const unsigned char *)MANY, sizeof MANY - 1, "a.torrent",
                    "application/x-bittorrent", 0);
  CTUI_TEST_ASSERT(record && !strcmp(txt(record, META_TITLE), "D\xc3\xafr!!") &&
                       num(record, META_FILES) == 3 &&
                       num(record, META_TOTAL) == 60,
                   "files added up, name.utf-8 over name (%s %lld)",
                   txt(record, META_TITLE), num(record, META_TOTAL));
  ctui_wm_meta_free(record ? &record->pub : NULL);

  for (size_t k = 0; k < sizeof MANY - 1; k++) {
    record = read_mem((const unsigned char *)MANY, k, "a.torrent",
                      "application/x-bittorrent", 0);
    ctui_wm_meta_free(record ? &record->pub : NULL);
  }

  static const char DEEP[] = "d4:infollllllllllllllllllllllllllllllllllllllllll"
                             "lllllllllllllllllllllllllllllllllllllllllllll";
  record = read_mem((const unsigned char *)DEEP, sizeof DEEP - 1, "a.torrent",
                    "application/x-bittorrent", 0);
  CTUI_TEST_ASSERT(!record,
                   "an info that isn't a dictionary (nested, unclosed): "
                   "not read");
  ctui_wm_meta_free(record ? &record->pub : NULL);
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
    size_t len;
    unsigned char *text = slurp(ALL[i][0], &len);

    for (size_t k = 0; text && k <= len; k += k < 4096 ? 1 : 97) {
      unsigned char *cut = malloc(k ? k : 1);
      memcpy(cut, text, k);
      META_REC *record =
          read_mem(cut, k, ALL[i][0], ALL[i][1], CTUI_WM_META_COVER);

      ctui_wm_meta_free(record ? &record->pub : NULL);
      free(cut);
    }

    ok &= text != NULL;
    free(text);
  }

  CTUI_TEST_ASSERT(ok, "every file cut short at every length: read safely");
  /* fuzz: esds' descriptors pointing past the bytes read (AAC's config
   * then taken from outside them: UB, under SAN=1) */
  size_t size;
  unsigned char *bytes = slurp("esds-past.m4a", &size);
  META_REC *record =
      bytes ? read_mem(bytes, size, "a.m4a", "audio/mp4", 0) : NULL;

  CTUI_TEST_ASSERT(bytes != NULL,
                   "esds pointing past what's read: read safely");
  ctui_wm_meta_free(record ? &record->pub : NULL);
  free(bytes);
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
