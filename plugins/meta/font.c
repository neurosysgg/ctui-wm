/* fonts (meta.h): TrueType / OpenType (a collection's first face) and
 * WOFF -- the name table's family, style and full name, OS/2's weight
 * class, maxp's glyph count, whether it's variable (fvar). WOFF's tables
 * are zlib'd one by one; WOFF2's are brotli'd as one stream: not read. */
#include "meta.h"

#include "tagtext.h"

#include <stdlib.h>
#include <string.h>
#include <zlib.h>

/* the most a name table may be (a CJK font's carry many languages) */
#define NAME_MAX_LEN (256 * 1024)

typedef struct {
  const META_SRC *s;
  long long dir; /* the table directory */
  int n, woff;   /* its tables; WOFF's records */
} SFNT;

/* table tag's bytes (at most cap; WOFF's inflated) malloc'd into *out:
 * how many, 0 when it's not there */
static size_t table(const SFNT *sfnt, const char *tag, size_t cap,
                    unsigned char **out) {
  unsigned char rec[20];
  size_t rest_len = sfnt->woff ? 20 : 16;

  *out = NULL;
  for (int i = 0; i < sfnt->n; i++) {
    if (ctui_wm_meta_src_read(sfnt->s,
                              sfnt->dir + (long long)i * (long long)rest_len,
                              rec, rest_len) != rest_len ||
        memcmp(rec, tag, 4)) {
      continue;
    }

    uint32_t off = meta_be32(rec + (sfnt->woff ? 4 : 8));
    uint32_t len = meta_be32(rec + (sfnt->woff ? 8 : 12));
    uint32_t orig = sfnt->woff ? meta_be32(rec + 12) : len;

    if (!len || orig > cap || len > cap) {
      return 0;
    }

    unsigned char *bytes = ctui_wm_meta_src_dup(sfnt->s, off, len);
    if (!bytes || !sfnt->woff || len == orig) {
      *out = bytes;
      return bytes ? len : 0;
    }

    unsigned char *z = malloc(orig);
    uLongf out_len = orig;

    if (z && uncompress(z, &out_len, bytes, len) == Z_OK) {
      free(bytes);
      *out = z;
      return out_len;
    }

    free(z);
    free(bytes);
    return 0;
  }

  return 0;
}

/* how good a name record's platform, encoding and language are for us:
 * Windows' Unicode in US English best, then any of its languages, then
 * Unicode's, then Mac Roman English; 0 not usable */
static int name_rank(unsigned plat, unsigned enc, unsigned lang) {
  if (plat == 3 && (enc == 1 || enc == 10)) {
    return lang == 0x409 ? 5 : 4;
  }

  if (plat == 0) {
    return 3;
  }

  if (plat == 1 && enc == 0) {
    return lang == 0 ? 2 : 1;
  }

  return 0;
}

static void names(META_REC *record, const unsigned char *trie_at,
                  size_t text_len) {
  if (text_len < 6) {
    return;
  }

  unsigned count = meta_be16(trie_at + 2);
  unsigned base = meta_be16(trie_at + 4);
  /* name IDs 1 family, 2 style, 4 full, 16/17 their typographic ones
   * (over 1 and 2: "Noto Sans" over "Noto Sans SemiBold") */
  static const int IDS[] = {1, 2, 4, 16, 17};
  int best[5] = {0};
  char text[5][512] = {"", "", "", "", ""};

  for (unsigned i = 0; i < count && 6 + (size_t)i * 12 + 12 <= text_len; i++) {
    const unsigned char *rec = trie_at + 6 + (size_t)i * 12;
    unsigned id = meta_be16(rec + 6);
    unsigned len = meta_be16(rec + 8);
    size_t off = (size_t)base + meta_be16(rec + 10);
    int rank =
        name_rank(meta_be16(rec), meta_be16(rec + 2), meta_be16(rec + 4));

    for (int k = 0; k < 5; k++) {
      if ((unsigned)IDS[k] != id || rank <= best[k] || off + len > text_len) {
        continue;
      }

      if (meta_be16(rec) == 1) {
        /* Mac Roman: ASCII near enough */
        meta_tag_text(text[k], sizeof text[k], trie_at + off, len);
      }

      else {
        meta_utf16_text(text[k], sizeof text[k], trie_at + off, len, 0, 0);
      }

      best[k] = text[k][0] ? rank : best[k];
    }
  }

  const char *family = text[3][0] ? text[3] : text[0];
  const char *style = text[3][0] && text[4][0] ? text[4] : text[1];

  ctui_wm_meta_text(record, META_FAMILY, family, strlen(family));
  ctui_wm_meta_text(record, META_STYLE, style, strlen(style));
  ctui_wm_meta_text(record, META_TITLE, text[2], strlen(text[2]));
}

int ctui_wm_meta_font(META_REC *record, const META_SRC *source) {
  unsigned char h[44];
  if (ctui_wm_meta_src_read(source, 0, h, 12) != 12) {
    return -1;
  }

  SFNT sfnt = {source, 12, 0, 0};
  long long at = 0;

  if (!memcmp(h, "ttcf", 4)) {
    /* a collection: its first face */
    if (ctui_wm_meta_src_read(source, 12, h, 4) != 4) {
      return -1;
    }

    at = meta_be32(h);
    if (ctui_wm_meta_src_read(source, at, h, 12) != 12) {
      return -1;
    }

    sfnt.dir = at + 12;
  }

  if (!memcmp(h, "wOFF", 4)) {
    if (ctui_wm_meta_src_read(source, 0, h, 44) != 44) {
      return -1;
    }

    sfnt.woff = 1;
    sfnt.dir = 44;
    sfnt.n = (int)meta_be16(h + 12);
  }

  else if (!memcmp(h, "\0\1\0\0", 4) || !memcmp(h, "OTTO", 4) ||
           !memcmp(h, "true", 4)) {
    sfnt.n = (int)meta_be16(h + 4);
  }

  else {
    return -1;
  }

  if (sfnt.n <= 0 || sfnt.n > 1024) {
    return -1;
  }

  unsigned char *trie_at;
  size_t len = table(&sfnt, "name", NAME_MAX_LEN, &trie_at);

  if (!len) {
    free(trie_at); /* one that inflated to nothing */
    return -1;
  }

  names(record, trie_at, len);
  free(trie_at);

  if (table(&sfnt, "OS/2", 1024, &trie_at) >= 6) {
    ctui_wm_meta_num(record, META_WEIGHT, meta_be16(trie_at + 4));
  }

  free(trie_at);
  if (table(&sfnt, "maxp", 64, &trie_at) >= 6) {
    ctui_wm_meta_num(record, META_GLYPHS, meta_be16(trie_at + 4));
  }

  free(trie_at);
  ctui_wm_meta_num(record, META_VARIABLE,
                   table(&sfnt, "fvar", 1 << 16, &trie_at) > 0);
  free(trie_at);

  return 0;
}
