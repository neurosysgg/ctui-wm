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

/* member name's bytes inflated (malloc'd, NUL-terminated, *n long), NULL
 * when it isn't there */
static char *member(const META_SRC *s, const char *name, size_t *n) {
  /* the end of central directory record: in the last 64 KB + 22 */
  long long from = s->size > 65557 ? s->size - 65557 : 0;
  size_t tn = (size_t)(s->size - from);
  unsigned char *t = ctui_wm_meta_src_dup(s, from, tn);
  if (!t) {
    return NULL;
  }
  long long eocd = -1;
  for (size_t i = tn >= 22 ? tn - 22 + 1 : 0; i-- > 0;) {
    if (!memcmp(t + i, "PK\5\6", 4)) {
      eocd = (long long)i;
      break;
    }
  }
  if (eocd < 0) {
    free(t);
    return NULL;
  }
  unsigned count = meta_le16(t + eocd + 10);
  uint32_t cd_len = meta_le32(t + eocd + 12), cd_off = meta_le32(t + eocd + 16);
  free(t);
  if (cd_len > 16 << 20) {
    return NULL;
  }
  unsigned char *cd = ctui_wm_meta_src_dup(s, cd_off, cd_len);
  if (!cd) {
    return NULL;
  }
  size_t nl = strlen(name), p = 0;
  char *out = NULL;
  for (unsigned i = 0; i < count && p + 46 <= cd_len; i++) {
    const unsigned char *e = cd + p;
    if (memcmp(e, "PK\1\2", 4)) {
      break;
    }
    unsigned method = meta_le16(e + 10), fl = meta_le16(e + 28),
             xl = meta_le16(e + 30), cl = meta_le16(e + 32);
    uint32_t csize = meta_le32(e + 20), usize = meta_le32(e + 24),
             local = meta_le32(e + 42);
    size_t at = p;
    p += 46 + fl + xl + cl;
    if (fl != nl || at + 46 + fl > cd_len || memcmp(e + 46, name, nl) ||
        usize > MEMBER_MAX || csize > MEMBER_MAX ||
        (method != 0 && method != 8)) {
      continue;
    }
    unsigned char lh[30];
    if (ctui_wm_meta_src_read(s, local, lh, 30) != 30 ||
        memcmp(lh, "PK\3\4", 4)) {
      break;
    }
    long long data =
        (long long)local + 30 + meta_le16(lh + 26) + meta_le16(lh + 28);
    unsigned char *z = ctui_wm_meta_src_dup(s, data, csize ? csize : 1);
    out = z ? malloc((size_t)usize + 1) : NULL;
    if (out && method == 0) {
      memcpy(out, z, usize < csize ? usize : csize);
      *n = usize < csize ? usize : csize;
    } else if (out) {
      z_stream zs;
      memset(&zs, 0, sizeof zs);
      zs.next_in = z;
      zs.avail_in = csize;
      zs.next_out = (unsigned char *)out;
      zs.avail_out = usize;
      if (inflateInit2(&zs, -MAX_WBITS) == Z_OK) {
        inflate(&zs, Z_FINISH);
        *n = usize - zs.avail_out;
        inflateEnd(&zs);
      } else {
        *n = 0;
      }
    }
    if (out) {
      out[*n] = '\0';
    }
    free(z);
    break;
  }
  free(cd);
  return out;
}

/* XML's entities in [s, e) decoded into out */
static void unescape(const char *s, const char *e, char *out, size_t cap) {
  size_t o = 0;
  while (s < e && o + 4 < cap) {
    if (*s != '&') {
      out[o++] = *s++;
      continue;
    }
    const char *semi = memchr(s, ';', (size_t)(e - s));
    if (!semi || semi - s > 10) {
      out[o++] = *s++;
      continue;
    }
    size_t k = (size_t)(semi - s);
    if (k == 4 && !memcmp(s, "&amp", 4)) {
      out[o++] = '&';
    } else if (k == 3 && !memcmp(s, "&lt", 3)) {
      out[o++] = '<';
    } else if (k == 3 && !memcmp(s, "&gt", 3)) {
      out[o++] = '>';
    } else if (k == 5 && !memcmp(s, "&quot", 5)) {
      out[o++] = '"';
    } else if (k == 5 && !memcmp(s, "&apos", 5)) {
      out[o++] = '\'';
    } else if (k >= 3 && s[1] == '#') {
      unsigned long cp = s[2] == 'x' || s[2] == 'X' ? strtoul(s + 3, NULL, 16)
                                                    : strtoul(s + 2, NULL, 10);
      if (cp > 0 && cp < 0x110000 && (cp < 0xD800 || cp > 0xDFFF)) {
        if (cp < 0x80) {
          out[o++] = (char)cp;
        } else if (cp < 0x800) {
          out[o++] = (char)(0xC0 | cp >> 6);
          out[o++] = (char)(0x80 | (cp & 0x3F));
        } else if (cp < 0x10000) {
          out[o++] = (char)(0xE0 | cp >> 12);
          out[o++] = (char)(0x80 | (cp >> 6 & 0x3F));
          out[o++] = (char)(0x80 | (cp & 0x3F));
        } else {
          out[o++] = (char)(0xF0 | cp >> 18);
          out[o++] = (char)(0x80 | (cp >> 12 & 0x3F));
          out[o++] = (char)(0x80 | (cp >> 6 & 0x3F));
          out[o++] = (char)(0x80 | (cp & 0x3F));
        }
      }
    } else { /* not one of XML's: as it is */
      out[o++] = *s++;
      continue;
    }
    s = semi + 1;
  }
  out[o] = '\0';
}

/* the first element whose local name is local (any prefix): its text up to
 * the next tag, into out; 0, or -1 */
static int xml_text(const char *x, size_t n, const char *local, char *out,
                    size_t cap) {
  size_t ll = strlen(local);
  const char *e = x + n;
  for (const char *p = x; (p = memchr(p, '<', (size_t)(e - p))) != NULL; p++) {
    const char *a = p + 1, *b = a;
    while (b < e && *b != '>' && *b != ' ' && *b != '/' && *b != '\t' &&
           *b != '\n' && *b != '\r') {
      b++;
    }
    const char *colon = memchr(a, ':', (size_t)(b - a));
    const char *ln = colon ? colon + 1 : a;
    if ((size_t)(b - ln) != ll || memcmp(ln, local, ll) || *a == '/') {
      continue;
    }
    const char *gt = memchr(b, '>', (size_t)(e - b));
    if (!gt || gt[-1] == '/') {
      continue; /* empty */
    }
    const char *lt = memchr(gt + 1, '<', (size_t)(e - gt - 1));
    unescape(gt + 1, lt ? lt : e, out, cap);
    return out[0] ? 0 : -1;
  }
  return -1;
}

/* the first attribute whose local name is local (on any element) */
static int xml_attr(const char *x, size_t n, const char *local, char *out,
                    size_t cap) {
  size_t ll = strlen(local);
  const char *e = x + n;
  for (const char *p = x;
       p + ll + 2 < e && (p = memmem(p, (size_t)(e - p), local, ll)) != NULL;
       p += ll) {
    if ((p > x && p[-1] != ':' && p[-1] != ' ') || p + ll + 1 >= e ||
        p[ll] != '=' || (p[ll + 1] != '"' && p[ll + 1] != '\'')) {
      continue;
    }
    const char *q = memchr(p + ll + 2, p[ll + 1], (size_t)(e - p - ll - 2));
    if (q) {
      unescape(p + ll + 2, q, out, cap);
      return 0;
    }
  }
  return -1;
}

static void text_field(META_REC *r, int f, const char *x, size_t n,
                       const char *local) {
  char t[1024];
  if (!r->v[f].has && xml_text(x, n, local, t, sizeof t) == 0) {
    ctui_wm_meta_text(r, f, t, strlen(t));
  }
}

/* a date-time ("2024-03-01T12:00:00Z") as its day */
static void date_field(META_REC *r, const char *x, size_t n,
                       const char *local) {
  char t[64];
  if (!r->v[META_DATE].has && xml_text(x, n, local, t, sizeof t) == 0) {
    t[strcspn(t, "T ")] = '\0';
    ctui_wm_meta_text(r, META_DATE, t, strlen(t));
  }
}

static void pages_field(META_REC *r, const char *t) {
  long v = strtol(t, NULL, 10);
  if (v > 0 && v < 1 << 24) {
    ctui_wm_meta_num(r, META_PAGES, v);
  }
}

/* OOXML's core properties and app.xml's page or slide count */
static int ooxml(META_REC *r, const META_SRC *s) {
  size_t n;
  char *x = member(s, "docProps/core.xml", &n);
  if (!x) { /* one without core properties: still OOXML? */
    x = member(s, "[Content_Types].xml", &n);
    free(x);
    if (!x) {
      return -1;
    }
  } else {
    text_field(r, META_TITLE, x, n, "title");
    text_field(r, META_AUTHOR, x, n, "creator");
    text_field(r, META_TAG, x, n, "keywords");
    date_field(r, x, n, "created");
    free(x);
  }
  if ((x = member(s, "docProps/app.xml", &n)) != NULL) {
    char t[32];
    if (xml_text(x, n, "Pages", t, sizeof t) == 0 ||
        xml_text(x, n, "Slides", t, sizeof t) == 0) {
      pages_field(r, t);
    }
    free(x);
  }
  return 0;
}

/* OpenDocument's meta.xml */
static int odf(META_REC *r, const META_SRC *s) {
  size_t n;
  char *x = member(s, "meta.xml", &n);
  if (!x) {
    char *m = member(s, "mimetype", &n);
    free(m);
    return m ? 0 : -1; /* one without metadata */
  }
  text_field(r, META_TITLE, x, n, "title");
  text_field(r, META_AUTHOR, x, n, "initial-creator");
  text_field(r, META_AUTHOR, x, n, "creator");
  text_field(r, META_TAG, x, n, "keyword");
  date_field(r, x, n, "creation-date");
  char t[32];
  if (xml_attr(x, n, "page-count", t, sizeof t) == 0) {
    pages_field(r, t);
  }
  free(x);
  return 0;
}

/* EPUB: META-INF/container.xml names the package file, whose metadata is
 * Dublin Core */
static int epub(META_REC *r, const META_SRC *s) {
  size_t n;
  char *c = member(s, "META-INF/container.xml", &n);
  char opf[512];
  if (!c || xml_attr(c, n, "full-path", opf, sizeof opf) != 0) {
    free(c);
    return -1;
  }
  free(c);
  char *x = member(s, opf, &n);
  if (!x) {
    return -1;
  }
  text_field(r, META_TITLE, x, n, "title");
  text_field(r, META_AUTHOR, x, n, "creator");
  text_field(r, META_TAG, x, n, "subject");
  date_field(r, x, n, "date");
  free(x);
  return 0;
}

int ctui_wm_meta_office(META_REC *r, const META_SRC *s, const char *mime) {
  unsigned char h[4];
  if (ctui_wm_meta_src_read(s, 0, h, 4) != 4 || memcmp(h, "PK\3\4", 4)) {
    return -1;
  }
  if (mime && !strcmp(mime, "application/epub+zip")) {
    return epub(r, s);
  }
  if (mime && !strncmp(mime, "application/vnd.oasis.opendocument.", 35)) {
    return odf(r, s);
  }
  return ooxml(r, s);
}
