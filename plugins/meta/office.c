/* office documents and e-books (meta.h): OOXML (docx, xlsx, pptx: their
 * docProps/core.xml and app.xml), OpenDocument (odt, ods, odp, odg: meta.xml)
 * and EPUB (its package file's Dublin Core) -- zip files, of which only the
 * member wanted is found (the central directory) and inflated. The XML is
 * looked through for its elements by local name, not parsed. */
/* memmem() is a GNU/BSD extension */
#define _GNU_SOURCE

#include "meta.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <zlib.h>

#define MEMBER_MAX (4 << 20) /* a metadata member, inflated, at most */

/* member name's bytes inflated (malloc'd, NUL-terminated, *len long), NULL
 * when it isn't there */
static char *member(const META_SRC *source, const char *name, size_t *len) {
  /* the end of central directory record: in the last 64 KB + 22 */
  long long from = source->size > 65557 ? source->size - 65557 : 0;
  size_t type_len = (size_t)(source->size - from);
  unsigned char *trie_at = ctui_wm_meta_src_dup(source, from, type_len);

  if (!trie_at) {
    return NULL;
  }

  long long eocd = -1;
  for (size_t i = type_len >= 22 ? type_len - 22 + 1 : 0; i-- > 0;) {
    if (!memcmp(trie_at + i, "PK\5\6", 4)) {
      eocd = (long long)i;
      break;
    }
  }

  if (eocd < 0) {
    free(trie_at);
    return NULL;
  }

  unsigned count = meta_le16(trie_at + eocd + 10);
  uint32_t cd_len = meta_le32(trie_at + eocd + 12);
  uint32_t cd_off = meta_le32(trie_at + eocd + 16);

  free(trie_at);
  if (cd_len > 16 << 20) {
    return NULL;
  }

  unsigned char *central = ctui_wm_meta_src_dup(source, cd_off, cd_len);
  if (!central) {
    return NULL;
  }

  size_t nl = strlen(name);
  size_t pos = 0;
  char *out = NULL;

  for (unsigned i = 0; i < count && pos + 46 <= cd_len; i++) {
    const unsigned char *stop = central + pos;
    if (memcmp(stop, "PK\1\2", 4)) {
      break;
    }

    unsigned method = meta_le16(stop + 10);
    unsigned flags = meta_le16(stop + 28);
    unsigned extra_len = meta_le16(stop + 30);
    unsigned comment_len = meta_le16(stop + 32);
    uint32_t csize = meta_le32(stop + 20);
    uint32_t usize = meta_le32(stop + 24);
    uint32_t local = meta_le32(stop + 42);
    size_t at = pos;

    pos += 46 + flags + extra_len + comment_len;
    if (flags != nl || at + 46 + flags > cd_len ||
        memcmp(stop + 46, name, nl) || usize > MEMBER_MAX ||
        csize > MEMBER_MAX || (method != 0 && method != 8)) {
      continue;
    }

    unsigned char local_head[30];
    if (ctui_wm_meta_src_read(source, local, local_head, 30) != 30 ||
        memcmp(local_head, "PK\3\4", 4)) {
      break;
    }

    long long data = (long long)local + 30 + meta_le16(local_head + 26) +
                     meta_le16(local_head + 28);
    unsigned char *z = ctui_wm_meta_src_dup(source, data, csize ? csize : 1);

    out = z ? malloc((size_t)usize + 1) : NULL;
    if (out && method == 0) {
      memcpy(out, z, usize < csize ? usize : csize);
      *len = usize < csize ? usize : csize;
    }

    else if (out) {
      z_stream stream;
      memset(&stream, 0, sizeof stream);
      stream.next_in = z;
      stream.avail_in = csize;
      stream.next_out = (unsigned char *)out;
      stream.avail_out = usize;

      if (inflateInit2(&stream, -MAX_WBITS) == Z_OK) {
        inflate(&stream, Z_FINISH);
        *len = usize - stream.avail_out;
        inflateEnd(&stream);
      }

      else {
        *len = 0;
      }
    }

    if (out) {
      out[*len] = '\0';
    }

    free(z);
    break;
  }

  free(central);
  return out;
}

/* XML's entities in [`text`, `end`) decoded into out */
static void unescape(const char *text, const char *end, char *out, size_t cap) {
  size_t off = 0;
  while (text < end && off + 4 < cap) {
    if (*text != '&') {
      out[off++] = *text++;
      continue;
    }

    const char *semi = memchr(text, ';', (size_t)(end - text));
    if (!semi || semi - text > 10) {
      out[off++] = *text++;
      continue;
    }

    size_t entity_len = (size_t)(semi - text);
    if (entity_len == 4 && !memcmp(text, "&amp", 4)) {
      out[off++] = '&';
    }

    else if (entity_len == 3 && !memcmp(text, "&lt", 3)) {
      out[off++] = '<';
    }

    else if (entity_len == 3 && !memcmp(text, "&gt", 3)) {
      out[off++] = '>';
    }

    else if (entity_len == 5 && !memcmp(text, "&quot", 5)) {
      out[off++] = '"';
    }

    else if (entity_len == 5 && !memcmp(text, "&apos", 5)) {
      out[off++] = '\'';
    }

    else if (entity_len >= 3 && text[1] == '#') {
      unsigned long number = text[2] == 'x' || text[2] == 'X'
                                 ? strtoul(text + 3, NULL, 16)
                                 : strtoul(text + 2, NULL, 10);
      if (number > 0 && number < 0x110000 &&
          (number < 0xD800 || number > 0xDFFF)) {
        if (number < 0x80) {
          out[off++] = (char)number;
        }

        else if (number < 0x800) {
          out[off++] = (char)(0xC0 | number >> 6);
          out[off++] = (char)(0x80 | (number & 0x3F));
        }

        else if (number < 0x10000) {
          out[off++] = (char)(0xE0 | number >> 12);
          out[off++] = (char)(0x80 | (number >> 6 & 0x3F));
          out[off++] = (char)(0x80 | (number & 0x3F));
        }

        else {
          out[off++] = (char)(0xF0 | number >> 18);
          out[off++] = (char)(0x80 | (number >> 12 & 0x3F));
          out[off++] = (char)(0x80 | (number >> 6 & 0x3F));
          out[off++] = (char)(0x80 | (number & 0x3F));
        }
      }
    }

    else {
      /* not one of XML's: as it is */
      out[off++] = *text++;
      continue;
    }

    text = semi + 1;
  }

  out[off] = '\0';
}

/* the first element whose local name is local (any prefix): its text up to
 * the next tag, into out; 0, or -1 */
static int xml_text(const char *x, size_t len, const char *local, char *out,
                    size_t cap) {
  size_t text_len = strlen(local);
  const char *end = x + len;

  for (const char *cur = x;
       (cur = memchr(cur, '<', (size_t)(end - cur))) != NULL; cur++) {
    const char *name = cur + 1;
    const char *name_end = name;

    while (name_end < end && *name_end != '>' && *name_end != ' ' &&
           *name_end != '/' && *name_end != '\t' && *name_end != '\n' &&
           *name_end != '\r') {
      name_end++;
    }

    const char *colon = memchr(name, ':', (size_t)(name_end - name));
    const char *local_name = colon ? colon + 1 : name;

    if ((size_t)(name_end - local_name) != text_len ||
        memcmp(local_name, local, text_len) || *name == '/') {
      continue;
    }

    const char *greater = memchr(name_end, '>', (size_t)(end - name_end));
    if (!greater || greater[-1] == '/') {
      continue; /* empty */
    }

    const char *less_at = memchr(greater + 1, '<', (size_t)(end - greater - 1));
    unescape(greater + 1, less_at ? less_at : end, out, cap);
    return out[0] ? 0 : -1;
  }

  return -1;
}

/* the first attribute whose local name is local (on any element) */
static int xml_attr(const char *x, size_t len, const char *local, char *out,
                    size_t cap) {
  size_t text_len = strlen(local);
  const char *end = x + len;

  for (const char *cur = x;
       cur + text_len + 2 < end &&
       (cur = memmem(cur, (size_t)(end - cur), local, text_len)) != NULL;
       cur += text_len) {
    if ((cur > x && cur[-1] != ':' && cur[-1] != ' ') ||
        cur + text_len + 1 >= end || cur[text_len] != '=' ||
        (cur[text_len + 1] != '"' && cur[text_len + 1] != '\'')) {
      continue;
    }

    const char *query = memchr(cur + text_len + 2, cur[text_len + 1],
                               (size_t)(end - cur - text_len - 2));
    if (query) {
      unescape(cur + text_len + 2, query, out, cap);
      return 0;
    }
  }

  return -1;
}

static void text_field(META_REC *record, int field, const char *x, size_t len,
                       const char *local) {
  char text[1024];
  if (!record->v[field].has &&
      xml_text(x, len, local, text, sizeof text) == 0) {
    ctui_wm_meta_text(record, field, text, strlen(text));
  }
}

/* a date-time ("2024-03-01T12:00:00Z") as its day */
static void date_field(META_REC *record, const char *x, size_t len,
                       const char *local) {
  char text[64];
  if (!record->v[META_DATE].has &&
      xml_text(x, len, local, text, sizeof text) == 0) {
    text[strcspn(text, "T ")] = '\0';
    ctui_wm_meta_text(record, META_DATE, text, strlen(text));
  }
}

static void pages_field(META_REC *record, const char *text) {
  long number = strtol(text, NULL, 10);
  if (number > 0 && number < 1 << 24) {
    ctui_wm_meta_num(record, META_PAGES, number);
  }
}

/* OOXML's core properties and app.xml's page or slide count */
static int ooxml(META_REC *record, const META_SRC *source) {
  size_t len;
  char *x = member(source, "docProps/core.xml", &len);

  if (!x) {
    /* one without core properties: still OOXML? */
    x = member(source, "[Content_Types].xml", &len);
    free(x);

    if (!x) {
      return -1;
    }
  }

  else {
    text_field(record, META_TITLE, x, len, "title");
    text_field(record, META_AUTHOR, x, len, "creator");
    text_field(record, META_TAG, x, len, "keywords");
    date_field(record, x, len, "created");
    free(x);
  }

  if ((x = member(source, "docProps/app.xml", &len)) != NULL) {
    char text[32];
    if (xml_text(x, len, "Pages", text, sizeof text) == 0 ||
        xml_text(x, len, "Slides", text, sizeof text) == 0) {
      pages_field(record, text);
    }

    free(x);
  }

  return 0;
}

/* OpenDocument's meta.xml */
static int odf(META_REC *record, const META_SRC *source) {
  size_t len;
  char *x = member(source, "meta.xml", &len);

  if (!x) {
    char *msg = member(source, "mimetype", &len);
    free(msg);
    return msg ? 0 : -1; /* one without metadata */
  }

  text_field(record, META_TITLE, x, len, "title");
  text_field(record, META_AUTHOR, x, len, "initial-creator");
  text_field(record, META_AUTHOR, x, len, "creator");
  text_field(record, META_TAG, x, len, "keyword");
  date_field(record, x, len, "creation-date");
  char text[32];

  if (xml_attr(x, len, "page-count", text, sizeof text) == 0) {
    pages_field(record, text);
  }

  free(x);
  return 0;
}

/* EPUB: META-INF/container.xml names the package file, whose metadata is
 * Dublin Core */
static int epub(META_REC *record, const META_SRC *source) {
  size_t len;
  char *cur = member(source, "META-INF/container.xml", &len);
  char opf[512];

  if (!cur || xml_attr(cur, len, "full-path", opf, sizeof opf) != 0) {
    free(cur);
    return -1;
  }

  free(cur);
  char *x = member(source, opf, &len);

  if (!x) {
    return -1;
  }

  text_field(record, META_TITLE, x, len, "title");
  text_field(record, META_AUTHOR, x, len, "creator");
  text_field(record, META_TAG, x, len, "subject");
  date_field(record, x, len, "date");
  free(x);

  return 0;
}

int ctui_wm_meta_office(META_REC *record, const META_SRC *source,
                        const char *mime) {
  unsigned char h[4];
  if (ctui_wm_meta_src_read(source, 0, h, 4) != 4 || memcmp(h, "PK\3\4", 4)) {
    return -1;
  }

  if (mime && !strcmp(mime, "application/epub+zip")) {
    return epub(record, source);
  }

  if (mime && !strncmp(mime, "application/vnd.oasis.opendocument.", 35)) {
    return odf(record, source);
  }

  return ooxml(record, source);
}
