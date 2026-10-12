/* pictures (meta.h): the size read plainly from PNG, JPEG, GIF, WebP and
 * BMP headers, and a photo's camera, lens, time and ISO from its EXIF
 * through pix's meta_json, when plugin.c was handed pix (built with
 * ctui-rs). */
/* timegm() is a GNU/BSD extension; mktime's local time is what we want */
#define _GNU_SOURCE

#include "meta.h"

#include "json/json.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>

/* what pix reads of a big file: EXIF sits at the start of every format it
 * knows, a RAW's IFDs within its first megabytes */
#define PIX_MAX (8 << 20)

static void size(META_REC *r, long long w, long long h) {
  if (w > 0 && h > 0) {
    ctui_wm_meta_num(r, META_WIDTH, w);
    ctui_wm_meta_num(r, META_HEIGHT, h);
  }
}

/* JPEG: the markers up to a SOFn (not DHT, JPG, DAC) */
static int jpeg_size(META_REC *r, const META_SRC *s) {
  long long p = 2;
  unsigned char m[9];
  for (int i = 0; i < 512; i++) {
    if (ctui_wm_meta_src_read(s, p, m, 4) != 4 || m[0] != 0xFF) {
      return -1;
    }
    if (m[1] == 0xFF) { /* fill */
      p++;
      continue;
    }
    if (m[1] == 0xD8 || (m[1] >= 0xD0 && m[1] <= 0xD7) || m[1] == 0x01) {
      p += 2;
      continue;
    }
    if (m[1] >= 0xC0 && m[1] <= 0xCF && m[1] != 0xC4 && m[1] != 0xC8 &&
        m[1] != 0xCC) {
      if (ctui_wm_meta_src_read(s, p, m, 9) != 9) {
        return -1;
      }
      size(r, meta_be16(m + 7), meta_be16(m + 5));
      return 0;
    }
    if (m[1] == 0xDA || m[1] == 0xD9) {
      return -1;
    }
    p += 2 + meta_be16(m + 2);
  }
  return -1;
}

/* TIFF: IFD0's ImageWidth (256) and ImageLength (257), unless
 * NewSubfileType (254) says it's a reduced one (a RAW's preview) */
static int tiff_size(META_REC *r, const META_SRC *s, int le) {
  unsigned char b[12];
#define U16(p) (le ? meta_le16(p) : meta_be16(p))
#define U32(p) (le ? meta_le32(p) : meta_be32(p))
  if (ctui_wm_meta_src_read(s, 4, b, 4) != 4) {
    return -1;
  }
  long long ifd = U32(b);
  if (ctui_wm_meta_src_read(s, ifd, b, 2) != 2) {
    return -1;
  }
  unsigned count = U16(b);
  long long w = 0, h = 0;
  int reduced = 0;
  for (unsigned i = 0; i < count && i < 512; i++) {
    if (ctui_wm_meta_src_read(s, ifd + 2 + 12LL * i, b, 12) != 12) {
      break;
    }
    unsigned tag = U16(b), type = U16(b + 2);
    long long v = type == 3 ? U16(b + 8) : U32(b + 8);
    if (tag == 254) {
      reduced = (int)(v & 1);
    } else if (tag == 256) {
      w = v;
    } else if (tag == 257) {
      h = v;
    }
  }
#undef U16
#undef U32
  if (reduced) {
    return -1;
  }
  size(r, w, h);
  return w > 0 && h > 0 ? 0 : -1;
}

/* the numbers in a text header after its magic: PNM's "P6 640 480", a
 * Radiance header's "-Y 480 +X 640" line */
static int header_text(const META_SRC *s, char *t, size_t cap) {
  size_t n = ctui_wm_meta_src_read(s, 0, t, cap - 1);
  t[n] = '\0';
  return (int)n;
}

static int pnm_size(META_REC *r, const META_SRC *s) {
  char t[512];
  int n = header_text(s, t, sizeof t), i = 2;
  long long v[2] = {0, 0};
  for (int k = 0; k < 2 && i < n; k++) {
    while (i < n && (t[i] == ' ' || t[i] == '\t' || t[i] == '\r' ||
                     t[i] == '\n' || t[i] == '#')) {
      if (t[i] == '#') {
        while (i < n && t[i] != '\n') {
          i++;
        }
      } else {
        i++;
      }
    }
    while (i < n && t[i] >= '0' && t[i] <= '9' && v[k] < 1000000) {
      v[k] = v[k] * 10 + t[i++] - '0';
    }
  }
  size(r, v[0], v[1]);
  return v[0] > 0 && v[1] > 0 ? 0 : -1;
}

static int hdr_size(META_REC *r, const META_SRC *s) {
  char t[2048];
  header_text(s, t, sizeof t);
  char *y = strstr(t, "\n\n");
  long w = 0, h = 0;
  char a, b;
  if (y && sscanf(y + 2, "%cY %ld %cX %ld", &a, &h, &b, &w) == 4) {
    size(r, w, h);
    return 0;
  }
  return -1;
}

static int plain_size(META_REC *r, const META_SRC *s) {
  unsigned char h[32] = {0};
  size_t n = ctui_wm_meta_src_read(s, 0, h, sizeof h);
  if (n >= 24 && !memcmp(h, "\x89PNG\r\n\x1a\n", 8) &&
      !memcmp(h + 12, "IHDR", 4)) {
    size(r, meta_be32(h + 16), meta_be32(h + 20));
    return 0;
  }
  if (n >= 4 && h[0] == 0xFF && h[1] == 0xD8 && h[2] == 0xFF) {
    return jpeg_size(r, s);
  }
  if (n >= 10 && !memcmp(h, "GIF8", 4)) {
    size(r, meta_le16(h + 6), meta_le16(h + 8));
    return 0;
  }
  if (n >= 30 && !memcmp(h, "RIFF", 4) && !memcmp(h + 8, "WEBP", 4)) {
    if (!memcmp(h + 12, "VP8X", 4)) {
      size(r, 1 + (h[24] | h[25] << 8 | h[26] << 16),
           1 + (h[27] | h[28] << 8 | h[29] << 16));
    } else if (!memcmp(h + 12, "VP8L", 4) && h[20] == 0x2F) {
      uint32_t b = meta_le32(h + 21);
      size(r, 1 + (b & 0x3FFF), 1 + ((b >> 14) & 0x3FFF));
    } else if (!memcmp(h + 12, "VP8 ", 4)) {
      size(r, meta_le16(h + 26) & 0x3FFF, meta_le16(h + 28) & 0x3FFF);
    }
    return 0;
  }
  if (n >= 26 && (!memcmp(h, "II*\0", 4) || !memcmp(h, "MM\0*", 4))) {
    return tiff_size(r, s, h[0] == 'I');
  }
  if (n >= 26 && !memcmp(h, "8BPS", 4)) {
    size(r, meta_be32(h + 18), meta_be32(h + 14));
    return 0;
  }
  if (n >= 20 && !memcmp(h, "DDS ", 4)) {
    size(r, meta_le32(h + 16), meta_le32(h + 12));
    return 0;
  }
  if (n >= 22 && !h[0] && !h[1] && (h[2] == 1 || h[2] == 2) &&
      meta_le16(h + 4) &&
      h[9] == 0) { /* ICO / CUR: the first image's (0 = 256) */
    size(r, h[6] ? h[6] : 256, h[7] ? h[7] : 256);
    return 0;
  }
  if (n >= 3 && h[0] == 'P' && h[1] >= '1' && h[1] <= '7') {
    return pnm_size(r, s);
  }
  if (n >= 10 && (!memcmp(h, "#?RADIANCE", 10) || !memcmp(h, "#?RGBE", 6))) {
    return hdr_size(r, s);
  }
  if (n >= 18 && h[1] <= 1 &&
      (h[2] == 2 || h[2] == 3 || h[2] == 10 || h[2] == 11 || h[2] == 1 ||
       h[2] == 9) &&
      (h[16] == 8 || h[16] == 16 || h[16] == 24 || h[16] == 32)) {
    size(r, meta_le16(h + 12), meta_le16(h + 14)); /* TGA: no magic */
    return 0;
  }
  if (n >= 26 && h[0] == 'B' && h[1] == 'M') {
    int32_t hh = (int32_t)meta_le32(h + 22);
    size(r, (int32_t)meta_le32(h + 18), hh < 0 ? -(long long)hh : hh);
    return 0;
  }
  return -1;
}

static void text(META_REC *r, int f, const char *s) {
  if (s && *s) {
    ctui_wm_meta_text(r, f, s, strlen(s));
  }
}

/* pix's summary: {make, model, lens_model, iso, capture_time: {year, ...},
 * orientation, width?, height?} */
static int exif(META_REC *r, const META_SRC *s) {
  if (!ctui_wm_meta_pix || !ctui_wm_meta_pix->meta_json) {
    return -1;
  }
  size_t n = s->size > PIX_MAX ? PIX_MAX : (size_t)s->size;
  unsigned char *b = ctui_wm_meta_src_dup(s, 0, n);
  if (!b) {
    return -1;
  }
  char err[256];
  char *json = ctui_wm_meta_pix->meta_json(b, n, err, sizeof err);
  free(b);
  CTUI_JSON *root = json ? ctui_json_parse(json, err, sizeof err) : NULL;
  free(json);
  const CTUI_JSON *m = ctui_json_get(root, "summary");
  if (!m) {
    ctui_json_free(root);
    return -1;
  }
  const char *make = ctui_json_str(ctui_json_get(m, "make"), NULL);
  const char *model = ctui_json_str(ctui_json_get(m, "model"), NULL);
  char cam[256];
  if (model) {
    /* "Canon" + "Canon EOS R5": once; "NIKON CORPORATION" + "NIKON Z 6" */
    size_t w = make ? strcspn(make, " ") : 0;
    if (make && w && strncasecmp(model, make, w) != 0) {
      snprintf(cam, sizeof cam, "%.*s %s", (int)w, make, model);
    } else {
      snprintf(cam, sizeof cam, "%s", model);
    }
    text(r, META_CAMERA, cam);
  } else {
    text(r, META_CAMERA, make);
  }
  text(r, META_LENS, ctui_json_str(ctui_json_get(m, "lens_model"), NULL));
  double iso = ctui_json_num(ctui_json_get(m, "iso"), 0);
  if (iso > 0) {
    ctui_wm_meta_num(r, META_ISO, (long long)iso);
  }
  const CTUI_JSON *dt = ctui_json_get(m, "capture_time");
  int y = (int)ctui_json_num(ctui_json_get(dt, "year"), 0);
  if (y > 1800 && y < 3000) {
    /* a camera's clock has no zone: local time */
    struct tm tm = {
        .tm_year = y - 1900,
        .tm_mon = (int)ctui_json_num(ctui_json_get(dt, "month"), 1) - 1,
        .tm_mday = (int)ctui_json_num(ctui_json_get(dt, "day"), 1),
        .tm_hour = (int)ctui_json_num(ctui_json_get(dt, "hour"), 0),
        .tm_min = (int)ctui_json_num(ctui_json_get(dt, "minute"), 0),
        .tm_sec = (int)ctui_json_num(ctui_json_get(dt, "second"), 0),
        .tm_isdst = -1};
    time_t t = mktime(&tm);
    if (t != (time_t)-1) {
      ctui_wm_meta_num(r, META_TAKEN, (long long)t);
    }
  }
  /* turned a quarter: the size as it's seen */
  int orient = (int)ctui_json_num(ctui_json_get(m, "orientation"), 1);
  if (orient >= 5 && orient <= 8 && r->v[META_WIDTH].has) {
    long long w = r->v[META_WIDTH].n;
    r->v[META_WIDTH].n = r->v[META_HEIGHT].n;
    r->v[META_HEIGHT].n = w;
  }
  ctui_json_free(root);
  return 0;
}

int ctui_wm_meta_image(META_REC *r, const META_SRC *s) {
  plain_size(r, s);
  exif(r, s);
  for (int i = 0; i < META_NFIELDS; i++) {
    if (r->v[i].has) {
      return 0;
    }
  }
  return -1; /* nothing a picture says: not one we can read */
}
