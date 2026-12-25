/* plugins/meta's readers (ctui-files' fields): a file's tags, format and
 * picture size, a video's tracks, a note's front matter, a PDF's Info and
 * pages, a font's names, a document's properties, a torrent's info. The first
 * byte picks the name and type it's read as (its high bit: covers too), the
 * rest is the file. What comes back is checked: text is UTF-8, numbers aren't
 * negative, a cover has bytes and a type. */
#include "fuzz.h"

#include "meta.h"
#include "tagtext.h"

static const char *const KINDS[][2] = {
    {"a.mp3", "audio/mpeg"},
    {"a.flac", "audio/flac"},
    {"a.ogg", "audio/ogg"},
    {"a.opus", "audio/x-opus+ogg"},
    {"a.m4a", "audio/mp4"},
    {"a.wav", "audio/vnd.wave"},
    {"a.aiff", "audio/x-aiff"},
    {"a.ape", "audio/x-ape"},
    {"a.wv", "audio/x-wavpack"},
    {"a.jpg", "image/jpeg"},
    {"a.png", "image/png"},
    {"a.webp", "image/webp"},
    {"a.gif", "image/gif"},
    {"a.bmp", "image/bmp"},
    {"a.mp2", "audio/mpeg"},
    {"a", "audio/x-unknown"},
    {"a.mp4", "video/mp4"},
    {"a.mkv", "video/matroska"},
    {"a.webm", "video/webm"},
    {"a.mka", "audio/matroska"},
    {"a.avi", "video/vnd.avi"},
    {"a.md", "text/markdown"},
    {"a.pdf", "application/pdf"},
    {"a.ttf", "font/ttf"},
    {"a.woff", "font/woff"},
    {"a.torrent", "application/x-bittorrent"},
    {"a.docx", "application/vnd.openxmlformats-officedocument."
               "wordprocessingml.document"},
    {"a.odt", "application/vnd.oasis.opendocument.text"},
    {"a.epub", "application/epub+zip"},
    {"a.wmv", "video/x-ms-wmv"}};

static int utf8(const char *text) {
  size_t len = strlen(text);
  size_t w;

  for (size_t i = 0; i < len; i += w) {
    if ((w = meta_utf8_len((const unsigned char *)text + i, len - i)) == 0) {
      return 0;
    }
  }

  return len > 0;
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
  if (size < 1) {
    return 0;
  }

  const char *const *as_names =
      KINDS[(data[0] & 0x7F) % (sizeof KINDS / sizeof *KINDS)];
  int flags = data[0] & 0x80 ? CTUI_WM_META_COVER : 0;
  META_SRC source = {-1, data + 1, (long long)size - 1};
  META_REC *record = NULL;
  char err[256];
  int rc = ctui_wm_meta_read_src(&source, as_names[0], as_names[1], flags,
                                 &record, err, sizeof err);

  FUZZ_CHECK((rc == 0) == (record != NULL), "rc %d but a record %p", rc,
             (void *)record);
  for (int i = 0; record && i < META_NFIELDS; i++) {
    const CTUI_QUERY_VALUE *value = &record->v[i];
    if (!value->has) {
      continue;
    }

    if (ctui_wm_meta_fields[i].kind == CTUI_QUERY_TEXT) {
      FUZZ_CHECK(value->s && utf8(value->s), "%s isn't UTF-8 text",
                 ctui_wm_meta_fields[i].name);
    }

    else if (ctui_wm_meta_fields[i].kind != CTUI_QUERY_DATE) {
      FUZZ_CHECK(value->n >= 0, "%s is %lld", ctui_wm_meta_fields[i].name,
                 value->n);
    }
  }

  if (record && record->pub.cover) {
    FUZZ_CHECK(flags && record->pub.cover_len > 0 && record->pub.cover_mime &&
                   strchr(record->pub.cover_mime, '/'),
               "a cover of %zu bytes", record->pub.cover_len);
    unsigned sum = 0;

    for (size_t i = 0; i < record->pub.cover_len; i++) {
      sum += record->pub.cover[i];
    }

    (void)sum;
  }

  ctui_wm_meta_free(record ? &record->pub : NULL);
  return 0;
}
