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

static void size(META_REC *record, long long w, long long h) {
  if (w > 0 && h > 0) {
    ctui_wm_meta_num(record, META_WIDTH, w);
    ctui_wm_meta_num(record, META_HEIGHT, h);
  }
}

/* JPEG: the markers up to a SOFn (not DHT, JPG, DAC) */
static int jpeg_size(META_REC *record, const META_SRC *source) {
  long long pos = 2;
  unsigned char mask[9];

  for (int i = 0; i < 512; i++) {
    if (ctui_wm_meta_src_read(source, pos, mask, 4) != 4 || mask[0] != 0xFF) {
      return -1;
    }

    if (mask[1] == 0xFF) {
      /* fill */
      pos++;
      continue;
    }

    if (mask[1] == 0xD8 || (mask[1] >= 0xD0 && mask[1] <= 0xD7) ||
        mask[1] == 0x01) {
      pos += 2;
      continue;
    }

    if (mask[1] >= 0xC0 && mask[1] <= 0xCF && mask[1] != 0xC4 &&
        mask[1] != 0xC8 && mask[1] != 0xCC) {
      if (ctui_wm_meta_src_read(source, pos, mask, 9) != 9) {
        return -1;
      }

      size(record, meta_be16(mask + 7), meta_be16(mask + 5));
      return 0;
    }

    if (mask[1] == 0xDA || mask[1] == 0xD9) {
      return -1;
    }

    pos += 2 + meta_be16(mask + 2);
  }

  return -1;
}

/* TIFF: IFD0's ImageWidth (256) and ImageLength (257), unless
 * NewSubfileType (254) says it's a reduced one (a RAW's preview) */
static int tiff_size(META_REC *record, const META_SRC *source, int is_little) {
  unsigned char bytes[12];
#define U16(at) (is_little ? meta_le16(at) : meta_be16(at))
#define U32(at) (is_little ? meta_le32(at) : meta_be32(at))
  if (ctui_wm_meta_src_read(source, 4, bytes, 4) != 4) {
    return -1;
  }

  long long ifd = U32(bytes);
  if (ctui_wm_meta_src_read(source, ifd, bytes, 2) != 2) {
    return -1;
  }

  unsigned count = U16(bytes);
  long long w = 0;
  long long h = 0;
  int reduced = 0;

  for (unsigned i = 0; i < count && i < 512; i++) {
    if (ctui_wm_meta_src_read(source, ifd + 2 + 12LL * i, bytes, 12) != 12) {
      break;
    }

    unsigned tag = U16(bytes);
    unsigned type = U16(bytes + 2);
    long long value = type == 3 ? U16(bytes + 8) : U32(bytes + 8);

    if (tag == 254) {
      reduced = (int)(value & 1);
    }

    else if (tag == 256) {
      w = value;
    }

    else if (tag == 257) {
      h = value;
    }
  }
#undef U16
#undef U32
  if (reduced) {
    return -1;
  }

  size(record, w, h);
  return w > 0 && h > 0 ? 0 : -1;
}

/* the numbers in a text header after its magic: PNM's "P6 640 480", a
 * Radiance header's "-Y 480 +X 640" line */
static int header_text(const META_SRC *source, char *title, size_t cap) {
  size_t got = ctui_wm_meta_src_read(source, 0, title, cap - 1);
  title[got] = '\0';
  return (int)got;
}

static int pnm_size(META_REC *record, const META_SRC *source) {
  char title[512];
  int count = header_text(source, title, sizeof title);
  int i = 2;
  long long sizes[2] = {0, 0};

  for (int k = 0; k < 2 && i < count; k++) {
    while (i < count &&
           (title[i] == ' ' || title[i] == '\t' || title[i] == '\r' ||
            title[i] == '\n' || title[i] == '#')) {
      if (title[i] == '#') {
        while (i < count && title[i] != '\n') {
          i++;
        }
      }

      else {
        i++;
      }
    }

    while (i < count && title[i] >= '0' && title[i] <= '9' &&
           sizes[k] < 1000000) {
      sizes[k] = sizes[k] * 10 + title[i++] - '0';
    }
  }

  size(record, sizes[0], sizes[1]);
  return sizes[0] > 0 && sizes[1] > 0 ? 0 : -1;
}

static int hdr_size(META_REC *record, const META_SRC *source) {
  char title[2048];
  header_text(source, title, sizeof title);
  char *y = strstr(title, "\n\n");
  long w = 0;
  long h = 0;
  char y_sign;
  char x_sign;

  if (y && sscanf(y + 2, "%cY %ld %cX %ld", &y_sign, &h, &x_sign, &w) == 4) {
    size(record, w, h);
    return 0;
  }

  return -1;
}

static int plain_size(META_REC *record, const META_SRC *source) {
  unsigned char h[32] = {0};
  size_t got = ctui_wm_meta_src_read(source, 0, h, sizeof h);

  if (got >= 24 && !memcmp(h, "\x89PNG\r\n\x1a\n", 8) &&
      !memcmp(h + 12, "IHDR", 4)) {
    size(record, meta_be32(h + 16), meta_be32(h + 20));
    return 0;
  }

  if (got >= 4 && h[0] == 0xFF && h[1] == 0xD8 && h[2] == 0xFF) {
    return jpeg_size(record, source);
  }

  if (got >= 10 && !memcmp(h, "GIF8", 4)) {
    size(record, meta_le16(h + 6), meta_le16(h + 8));
    return 0;
  }

  if (got >= 30 && !memcmp(h, "RIFF", 4) && !memcmp(h + 8, "WEBP", 4)) {
    if (!memcmp(h + 12, "VP8X", 4)) {
      size(record, 1 + (h[24] | h[25] << 8 | h[26] << 16),
           1 + (h[27] | h[28] << 8 | h[29] << 16));
    }

    else if (!memcmp(h + 12, "VP8L", 4) && h[20] == 0x2F) {
      uint32_t vp8l_bits = meta_le32(h + 21);
      size(record, 1 + (vp8l_bits & 0x3FFF), 1 + ((vp8l_bits >> 14) & 0x3FFF));
    }

    else if (!memcmp(h + 12, "VP8 ", 4)) {
      size(record, meta_le16(h + 26) & 0x3FFF, meta_le16(h + 28) & 0x3FFF);
    }

    return 0;
  }

  if (got >= 26 && (!memcmp(h, "II*\0", 4) || !memcmp(h, "MM\0*", 4))) {
    return tiff_size(record, source, h[0] == 'I');
  }

  if (got >= 26 && !memcmp(h, "8BPS", 4)) {
    size(record, meta_be32(h + 18), meta_be32(h + 14));
    return 0;
  }

  if (got >= 20 && !memcmp(h, "DDS ", 4)) {
    size(record, meta_le32(h + 16), meta_le32(h + 12));
    return 0;
  }

  if (got >= 22 && !h[0] && !h[1] && (h[2] == 1 || h[2] == 2) &&
      meta_le16(h + 4) && h[9] == 0) {
    /* ICO / CUR: the first image's (0 = 256) */
    size(record, h[6] ? h[6] : 256, h[7] ? h[7] : 256);
    return 0;
  }

  if (got >= 3 && h[0] == 'P' && h[1] >= '1' && h[1] <= '7') {
    return pnm_size(record, source);
  }

  if (got >= 10 && (!memcmp(h, "#?RADIANCE", 10) || !memcmp(h, "#?RGBE", 6))) {
    return hdr_size(record, source);
  }

  if (got >= 18 && h[1] <= 1 &&
      (h[2] == 2 || h[2] == 3 || h[2] == 10 || h[2] == 11 || h[2] == 1 ||
       h[2] == 9) &&
      (h[16] == 8 || h[16] == 16 || h[16] == 24 || h[16] == 32)) {
    size(record, meta_le16(h + 12), meta_le16(h + 14)); /* TGA: no magic */
    return 0;
  }

  if (got >= 26 && h[0] == 'B' && h[1] == 'M') {
    int32_t hh = (int32_t)meta_le32(h + 22);
    size(record, (int32_t)meta_le32(h + 18), hh < 0 ? -(long long)hh : hh);
    return 0;
  }

  return -1;
}

static void text(META_REC *record, int field, const char *text) {
  if (text && *text) {
    ctui_wm_meta_text(record, field, text, strlen(text));
  }
}

/* pix's summary: {make, model, lens_model, iso, capture_time: {year, ...},
 * orientation, width?, height?} */
static int exif(META_REC *record, const META_SRC *source) {
  if (!ctui_wm_meta_pix || !ctui_wm_meta_pix->meta_json) {
    return -1;
  }

  size_t len = source->size > PIX_MAX ? PIX_MAX : (size_t)source->size;
  unsigned char *bytes = ctui_wm_meta_src_dup(source, 0, len);

  if (!bytes) {
    return -1;
  }

  char err[256];
  char *json = ctui_wm_meta_pix->meta_json(bytes, len, err, sizeof err);
  free(bytes);
  CTUI_JSON *root = json ? ctui_json_parse(json, err, sizeof err) : NULL;
  free(json);
  const CTUI_JSON *member = ctui_json_get(root, "summary");

  if (!member) {
    ctui_json_free(root);
    return -1;
  }

  const char *make = ctui_json_str(ctui_json_get(member, "make"), NULL);
  const char *model = ctui_json_str(ctui_json_get(member, "model"), NULL);
  char cam[256];

  if (model) {
    /* "Canon" + "Canon EOS R5": once; "NIKON CORPORATION" + "NIKON Z 6" */
    size_t w = make ? strcspn(make, " ") : 0;
    if (make && w && strncasecmp(model, make, w) != 0) {
      snprintf(cam, sizeof cam, "%.*s %s", (int)w, make, model);
    }

    else {
      snprintf(cam, sizeof cam, "%s", model);
    }

    text(record, META_CAMERA, cam);
  }

  else {
    text(record, META_CAMERA, make);
  }

  text(record, META_LENS,
       ctui_json_str(ctui_json_get(member, "lens_model"), NULL));
  double iso = ctui_json_num(ctui_json_get(member, "iso"), 0);

  if (iso > 0) {
    ctui_wm_meta_num(record, META_ISO, (long long)iso);
  }

  const CTUI_JSON *dt = ctui_json_get(member, "capture_time");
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
    time_t when = mktime(&tm);

    if (when != (time_t)-1) {
      ctui_wm_meta_num(record, META_TAKEN, (long long)when);
    }
  }

  /* turned a quarter: the size as it's seen */
  int orient = (int)ctui_json_num(ctui_json_get(member, "orientation"), 1);
  if (orient >= 5 && orient <= 8 && record->v[META_WIDTH].has) {
    long long w = record->v[META_WIDTH].n;
    record->v[META_WIDTH].n = record->v[META_HEIGHT].n;
    record->v[META_HEIGHT].n = w;
  }

  ctui_json_free(root);
  return 0;
}

int ctui_wm_meta_image(META_REC *record, const META_SRC *source) {
  plain_size(record, source);
  exif(record, source);

  for (int i = 0; i < META_NFIELDS; i++) {
    if (record->v[i].has) {
      return 0;
    }
  }

  return -1; /* nothing a picture says: not one we can read */
}
