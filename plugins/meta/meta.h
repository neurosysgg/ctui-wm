#ifndef CTUI_WM_META_H
#define CTUI_WM_META_H

#include "base/plugin.h"

#include <stddef.h>
#include <stdint.h>

/* plugins/meta: what a file says about itself (plugin.h's `meta` slot).
 * Each provider (the audio containers, image.c, the videos in mp4.c,
 * mkv.c, riff.c and asf.c, markdown.c, pdf.c, font.c, office.c, torrent.c)
 * reads a META_SRC -- a file through pread() or bytes in memory (the fuzzers,
 * the tests) -- into a META_REC through the setters below, which own every
 * string. Nothing trusts a length it read: every block has a cap, and a read
 * past the end is short, never an error. */

/* the fields: one table for every kind (meta.c's FIELDS) */
enum {
  META_TITLE,
  META_ARTIST,
  META_ALBUM,
  META_ALBUMARTIST,
  META_COMPOSER,
  META_GENRE,
  META_DATE, /* as tagged: "2019", "2019-03-14" */
  META_YEAR,
  META_TRACK,
  META_DISC,
  META_LENGTH, /* seconds */
  META_CODEC,
  META_BITRATE, /* kbit/s */
  META_SAMPLERATE,
  META_CHANNELS,
  META_BITS,
  META_COVER, /* an embedded picture */
  META_WIDTH,
  META_HEIGHT,
  META_CAMERA,
  META_LENS,
  META_TAKEN,
  META_TAKEN_AGE,
  META_ISO,
  META_VCODEC, /* a video's */
  META_FPS,    /* frames a second, rounded */
  META_AUTHOR, /* a document's */
  META_TAG,    /* a document's tags, ", " between them */
  META_FM,     /* markdown's front matter, a "key: value" line each */
  META_PAGES,  /* a PDF's */
  META_FAMILY, /* a font's */
  META_STYLE,
  META_WEIGHT, /* OS/2's class: 400 regular, 700 bold */
  META_GLYPHS,
  META_VARIABLE, /* a variable font */
  META_FILES,    /* a torrent's */
  META_TOTAL,    /* what a torrent downloads, bytes */
  META_TRACKER,  /* its tracker's host */
  META_NFIELDS
};

extern const CTUI_QUERY_FIELD ctui_wm_meta_fields[META_NFIELDS];
extern const char *const ctui_wm_meta_help[META_NFIELDS];

/* the readers' version (plugin.h's): bumped when one reads a field
 * differently, so ctui-files' cache of their records is read again */
#define META_VERSION 1

/* the most a text block (a tag, a comment header) may be, and a cover */
#define META_BLOCK_MAX (1 << 20)
#define META_COVER_MAX (16 << 20)

typedef struct {
  int fd;                   /* -1: mem */
  const unsigned char *mem; /* fd -1: the bytes */
  long long size;
} META_SRC;

/* up to `len` bytes at off into buf: how many (short at the end; 0 on an
 * error) */
size_t ctui_wm_meta_src_read(const META_SRC *source, long long off, void *buf,
                             size_t len);
/* `count` bytes at off malloc'd (count <= META_COVER_MAX): NULL if short */
unsigned char *ctui_wm_meta_src_dup(const META_SRC *source, long long off,
                                    size_t count);

typedef struct {
  CTUI_WM_META_REC pub;
  CTUI_QUERY_VALUE v[META_NFIELDS];
  int flags;      /* CTUI_WM_META_COVER */
  int cover_rank; /* the cover kept: 2 a front one, 1 another */
  unsigned char *cover;
  char cover_mime[32];
  /* every field's text, owned */
  char *text[META_NFIELDS];
} META_REC;

/* field f's text (len bytes, or up to a NUL; any encoding: as UTF-8 if it
 * is, else as Windows-1252), the first value of a NUL-separated list;
 * replaces what it had. Empty text is no value. */
void ctui_wm_meta_text(META_REC *record, int field, const void *raw,
                       size_t len);
/* only if `field` has no value yet */
void ctui_wm_meta_text_once(META_REC *record, int field, const void *raw,
                            size_t len);
void ctui_wm_meta_num(META_REC *record, int field, long long count);
/* a tag by its name, the Vorbis comment's (TITLE, ALBUMARTIST, DATE,
 * TRACKNUMBER, ...; any case) or APEv2's ("Album Artist", "Year",
 * "Track"): the fields it means; others ignored */
void ctui_wm_meta_tag(META_REC *record, const char *key, size_t key_len,
                      const void *val, size_t len);
/* a picture (rank 2 a front cover, 1 another): kept if wanted and better
 * than the one there; data taken (freed when not kept). mime NULL: by its
 * bytes */
void ctui_wm_meta_picture(META_REC *record, int rank, unsigned char *data,
                          size_t len, const char *mime);
/* the format's: length from samples at a rate, the bitrate from the file's
 * size when there's none */
void ctui_wm_meta_audio(META_REC *record, const char *codec, int rate,
                        int channels, int bits, double seconds);

/* the readers: 0 read (as much as there was), -1 not that format.
 * ID3v2 at off (end: where its chunk ends, a WAV's or AIFF's; the file's
 * size otherwise): *after where the tag ends */
int ctui_wm_meta_id3v2(META_REC *record, const META_SRC *source, long long off,
                       long long end, long long *after);
int ctui_wm_meta_id3v1(META_REC *record, const META_SRC *source, long long end);
int ctui_wm_meta_mp3(META_REC *record, const META_SRC *source);
int ctui_wm_meta_flac(META_REC *record, const META_SRC *source);
int ctui_wm_meta_ogg(META_REC *record, const META_SRC *source);
/* a Vorbis comment block (after its packet type, if any) */
int ctui_wm_meta_vorbis_comment(META_REC *record, const unsigned char *bytes,
                                size_t len);
int ctui_wm_meta_mp4(META_REC *record, const META_SRC *source);
int ctui_wm_meta_wav(META_REC *record, const META_SRC *source);
int ctui_wm_meta_aiff(META_REC *record, const META_SRC *source);
int ctui_wm_meta_ape(META_REC *record, const META_SRC *source);
int ctui_wm_meta_wavpack(META_REC *record, const META_SRC *source);
/* where the ID3v2 tags at the start (stacked ones too) end: 0 for none */
long long ctui_wm_meta_id3_skip(const META_SRC *source);
/* an APEv2 tag ending at end (before an ID3v1 one, if any) */
int ctui_wm_meta_apetag(META_REC *record, const META_SRC *source,
                        long long end);
/* the tags at a file's end: APEv2, then ID3v1 (what's left); *end (NULL:
 * not wanted) before them both */
int ctui_wm_meta_tail_tags(META_REC *record, const META_SRC *source,
                           long long *end);
int ctui_wm_meta_image(META_REC *record, const META_SRC *source);
/* Matroska / WebM (audio or video: kind says which it must have) */
int ctui_wm_meta_mkv(META_REC *record, const META_SRC *source);
/* MPEG-4 / QuickTime as a video: its first video and sound tracks */
int ctui_wm_meta_mp4_video(META_REC *record, const META_SRC *source);
/* AVI: its first video and sound streams, its INFO */
int ctui_wm_meta_avi(META_REC *record, const META_SRC *source);
/* ASF (WMA, WMV): its header object's streams and tags */
int ctui_wm_meta_asf(META_REC *record, const META_SRC *source);
/* markdown: its front matter (YAML or TOML), else its first heading */
int ctui_wm_meta_markdown(META_REC *record, const META_SRC *source);
/* PDF: its Info dictionary and page count */
int ctui_wm_meta_pdf(META_REC *record, const META_SRC *source);
/* TrueType / OpenType / WOFF: names, weight, glyphs */
int ctui_wm_meta_font(META_REC *record, const META_SRC *source);
/* OOXML / OpenDocument / EPUB (by mime): title, author, date, pages */
int ctui_wm_meta_office(META_REC *record, const META_SRC *source,
                        const char *mime);
/* BitTorrent metainfo */
int ctui_wm_meta_torrent(META_REC *record, const META_SRC *source);
/* a video track's: the codec, the coded size, frames a second */
void ctui_wm_meta_video(META_REC *record, const char *codec, long long w,
                        long long h, double fps);

/* the whole read: by the name's suffix and MIME type, then the bytes'
 * magic. 0 read, 1 no provider for it, -1 not what it says (err) */
int ctui_wm_meta_read_src(const META_SRC *source, const char *name,
                          const char *mime, int flags, META_REC **out,
                          char *err, size_t err_cap);
const char *ctui_wm_meta_kind(const char *name, const char *mime);
void ctui_wm_meta_free(CTUI_WM_META_REC *pub);

/* ID3v1's genres (id3.c), which ID3v2's TCON and MP4's gnre refer to */
extern const char *const ctui_wm_meta_genres[];
extern const int ctui_wm_meta_ngenres;

/* pix's meta_json, when it's there: what plugin.c's bind() was handed
 * (process-wide like the plugin itself) */
extern const CTUI_WM_PIX_OPS *ctui_wm_meta_pix;

static inline uint32_t meta_be32(const unsigned char *p) {
  return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 |
         p[3];
}
static inline uint32_t meta_le32(const unsigned char *p) {
  return (uint32_t)p[3] << 24 | (uint32_t)p[2] << 16 | (uint32_t)p[1] << 8 |
         p[0];
}
static inline uint32_t meta_be16(const unsigned char *p) {
  return (uint32_t)p[0] << 8 | p[1];
}
static inline uint32_t meta_le16(const unsigned char *p) {
  return (uint32_t)p[1] << 8 | p[0];
}

#endif
