#include "imgdec.h"

#include <gif_lib.h>
#include <png.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <turbojpeg.h>
#include <webp/decode.h>
#include <webp/demux.h>

int ctui_wm_imgdec_kind(const void *data, size_t len) {
  const unsigned char *b = data;
  if (len >= 8 && !memcmp(b, "\x89PNG\r\n\x1a\n", 8)) {
    return 'p';
  }
  if (len >= 3 && b[0] == 0xff && b[1] == 0xd8 && b[2] == 0xff) {
    return 'j';
  }
  if (len >= 6 && (!memcmp(b, "GIF87a", 6) || !memcmp(b, "GIF89a", 6))) {
    return 'g';
  }
  if (len >= 12 && !memcmp(b, "RIFF", 4) && !memcmp(b + 8, "WEBP", 4)) {
    return 'w';
  }
  return 0;
}

static int too_big(int w, int h, char *err, size_t cap) {
  if (w <= 0 || h <= 0 || w > CTUI_WM_IMGDEC_MAX_SIDE ||
      h > CTUI_WM_IMGDEC_MAX_SIDE ||
      (long long)w * h > CTUI_WM_IMGDEC_MAX_AREA) {
    snprintf(err, cap, "%d x %d: too big", w, h);
    return 1;
  }
  return 0;
}

/* --- PNG --- */

static unsigned char *png_rgba(const void *data, size_t len, int *w, int *h,
                               char *err, size_t cap) {
  png_image im;
  memset(&im, 0, sizeof im);
  im.version = PNG_IMAGE_VERSION;
  if (!png_image_begin_read_from_memory(&im, data, len)) {
    snprintf(err, cap, "PNG: %s", im.message);
    return NULL;
  }
  if (too_big((int)im.width, (int)im.height, err, cap)) {
    png_image_free(&im);
    return NULL;
  }
  im.format = PNG_FORMAT_RGBA;
  unsigned char *px = malloc(PNG_IMAGE_SIZE(im));
  if (!px) {
    png_image_free(&im);
    snprintf(err, cap, "out of memory");
    return NULL;
  }
  if (!png_image_finish_read(&im, NULL, px, 0, NULL)) {
    snprintf(err, cap, "PNG: %s", im.message);
    free(px);
    png_image_free(&im);
    return NULL;
  }
  *w = (int)im.width;
  *h = (int)im.height;
  return px;
}

/* --- JPEG --- */

/* scaled while decoding to the smallest of turbojpeg's factors that still
 * covers max (the rest is shrink()'s) */
static unsigned char *jpeg_rgba(const void *data, size_t len, int max, int *w,
                                int *h, int *nw, int *nh, char *err,
                                size_t cap) {
  tjhandle tj = tj3Init(TJINIT_DECOMPRESS);
  if (!tj) {
    snprintf(err, cap, "JPEG: can't start");
    return NULL;
  }
  unsigned char *px = NULL;
  if (tj3DecompressHeader(tj, data, len) != 0) {
    snprintf(err, cap, "JPEG: %s", tj3GetErrorStr(tj));
    goto done;
  }
  int jw = tj3Get(tj, TJPARAM_JPEGWIDTH), jh = tj3Get(tj, TJPARAM_JPEGHEIGHT);
  if (too_big(jw, jh, err, cap)) {
    goto done;
  }
  *nw = jw;
  *nh = jh;
  int n = 0;
  tjscalingfactor *sf = tj3GetScalingFactors(&n);
  tjscalingfactor best = {1, 1};
  int jlong = jw >= jh ? jw : jh;
  int want = max > 0 && max < jlong ? max : jlong;
  int best_long = jlong;
  for (int i = 0; sf && i < n; i++) {
    int sl = TJSCALED(jlong, sf[i]);
    if (sf[i].num <= sf[i].denom && sl >= want && sl < best_long) {
      best = sf[i];
      best_long = sl;
    }
  }
  if (tj3SetScalingFactor(tj, best) != 0) {
    best = (tjscalingfactor){1, 1};
    tj3SetScalingFactor(tj, best);
  }
  int sw = TJSCALED(jw, best), sh = TJSCALED(jh, best);
  px = malloc((size_t)sw * (size_t)sh * 4);
  if (!px) {
    snprintf(err, cap, "out of memory");
    goto done;
  }
  if (tj3Decompress8(tj, data, len, px, 0, TJPF_RGBA) != 0 &&
      tj3GetErrorCode(tj) == TJERR_FATAL) {
    snprintf(err, cap, "JPEG: %s", tj3GetErrorStr(tj));
    free(px);
    px = NULL;
    goto done;
  }
  *w = sw;
  *h = sh;
done:
  tj3Destroy(tj);
  return px;
}

/* --- GIF --- */

typedef struct {
  const unsigned char *p;
  size_t n, at;
} READER;

static int gif_read(GifFileType *g, GifByteType *buf, int n) {
  READER *r = g->UserData;
  size_t k = r->n - r->at < (size_t)n ? r->n - r->at : (size_t)n;
  memcpy(buf, r->p + r->at, k);
  r->at += k;
  return (int)k;
}

/* the first frame, on the logical screen (clear around and under it) */
static unsigned char *gif_rgba(const void *data, size_t len, int *w, int *h,
                               char *err, size_t cap) {
  READER r = {data, len, 0};
  int e = 0;
  GifFileType *g = DGifOpen(&r, gif_read, &e);
  if (!g) {
    snprintf(err, cap, "GIF: %s", GifErrorString(e));
    return NULL;
  }
  unsigned char *px = NULL;
  /* DGifSlurp would read every frame; the first is enough */
  int trans = -1;
  GifRecordType rt;
  SavedImage *im = NULL;
  while (!im && DGifGetRecordType(g, &rt) == GIF_OK &&
         rt != TERMINATE_RECORD_TYPE) {
    if (rt == EXTENSION_RECORD_TYPE) {
      int code;
      GifByteType *ext;
      if (DGifGetExtension(g, &code, &ext) != GIF_OK) {
        break;
      }
      while (ext) {
        if (code == GRAPHICS_EXT_FUNC_CODE && ext[0] >= 4 && (ext[1] & 1)) {
          trans = ext[4];
        }
        if (DGifGetExtensionNext(g, &ext) != GIF_OK) {
          ext = NULL;
        }
      }
    } else if (rt == IMAGE_DESC_RECORD_TYPE) {
      if (DGifGetImageDesc(g) != GIF_OK) {
        break;
      }
      im = &g->SavedImages[g->ImageCount - 1];
      const GifImageDesc *d = &im->ImageDesc;
      if (d->Width <= 0 || d->Height <= 0 ||
          too_big(d->Width, d->Height, err, cap)) {
        im = NULL;
        break;
      }
      size_t area = (size_t)d->Width * (size_t)d->Height;
      im->RasterBits = malloc(area);
      if (!im->RasterBits) {
        im = NULL;
        break;
      }
      if (d->Interlace) {
        static const int start[4] = {0, 4, 2, 1}, step[4] = {8, 8, 4, 2};
        for (int pass = 0; pass < 4 && im; pass++) {
          for (int y = start[pass]; y < d->Height; y += step[pass]) {
            if (DGifGetLine(g, im->RasterBits + (size_t)y * (size_t)d->Width,
                            d->Width) != GIF_OK) {
              im = NULL;
              break;
            }
          }
        }
      } else if (DGifGetLine(g, im->RasterBits, (int)area) != GIF_OK) {
        im = NULL;
      }
    }
  }
  if (!im) {
    if (!err[0]) {
      snprintf(err, cap, "GIF: no picture in it");
    }
    goto done;
  }
  const GifImageDesc *d = &im->ImageDesc;
  int sw = g->SWidth > 0 ? g->SWidth : d->Width;
  int sh = g->SHeight > 0 ? g->SHeight : d->Height;
  if (too_big(sw, sh, err, cap)) {
    goto done;
  }
  const ColorMapObject *cm = d->ColorMap ? d->ColorMap : g->SColorMap;
  if (!cm) {
    snprintf(err, cap, "GIF: no colours");
    goto done;
  }
  px = calloc((size_t)sw * (size_t)sh, 4);
  if (!px) {
    snprintf(err, cap, "out of memory");
    goto done;
  }
  for (int y = 0; y < d->Height; y++) {
    int sy = d->Top + y;
    if (sy < 0 || sy >= sh) {
      continue;
    }
    for (int x = 0; x < d->Width; x++) {
      int sx = d->Left + x;
      int c = im->RasterBits[(size_t)y * (size_t)d->Width + (size_t)x];
      if (sx < 0 || sx >= sw || c == trans || c >= cm->ColorCount) {
        continue;
      }
      unsigned char *o = px + ((size_t)sy * (size_t)sw + (size_t)sx) * 4;
      o[0] = cm->Colors[c].Red;
      o[1] = cm->Colors[c].Green;
      o[2] = cm->Colors[c].Blue;
      o[3] = 255;
    }
  }
  *w = sw;
  *h = sh;
done:
  DGifCloseFile(g, &e);
  return px;
}

/* --- WebP --- */

static unsigned char *webp_rgba(const void *data, size_t len, int *w, int *h,
                                char *err, size_t cap) {
  int ww, wh;
  if (!WebPGetInfo(data, len, &ww, &wh)) {
    snprintf(err, cap, "WebP: not one this reads (animated?)");
    return NULL;
  }
  if (too_big(ww, wh, err, cap)) {
    return NULL;
  }
  unsigned char *px = malloc((size_t)ww * (size_t)wh * 4);
  if (!px) {
    snprintf(err, cap, "out of memory");
    return NULL;
  }
  if (!WebPDecodeRGBAInto(data, len, px, (size_t)ww * (size_t)wh * 4, ww * 4)) {
    snprintf(err, cap, "WebP: can't decode it");
    free(px);
    return NULL;
  }
  *w = ww;
  *h = wh;
  return px;
}

/* --- scaling --- */

void ctui_wm_imgdec_shrink(const unsigned char *src, int sw, int sh,
                           unsigned char *dst, int dw, int dh) {
  /* each output pixel: the sum over the source rectangle it covers, in
   * fixed point (16 bits of fraction), premultiplied */
  double fx = (double)sw / dw, fy = (double)sh / dh;
  for (int y = 0; y < dh; y++) {
    double y0 = y * fy, y1 = y0 + fy;
    for (int x = 0; x < dw; x++) {
      double x0 = x * fx, x1 = x0 + fx;
      double acc[4] = {0, 0, 0, 0}, area = 0;
      for (int j = (int)y0; j < sh && j < y1; j++) {
        double wy = (j + 1 < y1 ? j + 1 : y1) - (j > y0 ? j : y0);
        const unsigned char *row = src + (size_t)j * (size_t)sw * 4;
        for (int i = (int)x0; i < sw && i < x1; i++) {
          double wx = (i + 1 < x1 ? i + 1 : x1) - (i > x0 ? i : x0);
          const unsigned char *s = row + (size_t)i * 4;
          double a = s[3] * wx * wy;
          acc[0] += s[0] * a;
          acc[1] += s[1] * a;
          acc[2] += s[2] * a;
          acc[3] += a;
          area += wx * wy;
        }
      }
      unsigned char *o = dst + ((size_t)y * (size_t)dw + (size_t)x) * 4;
      if (acc[3] > 0 && area > 0) {
        for (int c = 0; c < 3; c++) {
          double v = acc[c] / acc[3] + 0.5;
          o[c] = (unsigned char)(v > 255 ? 255 : v);
        }
        double a = acc[3] / area + 0.5;
        o[3] = (unsigned char)(a > 255 ? 255 : a);
      } else {
        memset(o, 0, 4);
      }
    }
  }
}

/* --- animations --- */

/* the size a picture sw x sh is scaled down to, to fit max x max */
static void fit(int sw, int sh, int max, int *dw, int *dh) {
  *dw = sw;
  *dh = sh;
  if (max > 0 && (sw > max || sh > max)) {
    *dw = sw >= sh ? max : (int)((long long)sw * max / sh);
    *dh = sw >= sh ? (int)((long long)sh * max / sw) : max;
    *dw = *dw < 1 ? 1 : *dw;
    *dh = *dh < 1 ? 1 : *dh;
  }
}

typedef struct {
  CTUI_WM_IMAGE_FRAME *f;
  int n, cap, max_frames;
  size_t bytes, budget;
  int dw, dh;
} FRAMES;

/* canvas (sw x sh) as the next frame: 1 taken, 0 no more wanted (the
 * frames or bytes allowed are used up), -1 without memory */
static int frame_put(FRAMES *fs, const unsigned char *canvas, int sw, int sh,
                     int gap) {
  size_t one = (size_t)fs->dw * (size_t)fs->dh * 4;
  if (fs->n >= fs->max_frames || (fs->n && fs->bytes + one > fs->budget)) {
    return 0;
  }
  if (fs->n == fs->cap) {
    int c = fs->cap ? fs->cap * 2 : 8;
    CTUI_WM_IMAGE_FRAME *g = realloc(fs->f, (size_t)c * sizeof *g);
    if (!g) {
      return -1;
    }
    fs->f = g;
    fs->cap = c;
  }
  unsigned char *px = malloc(one);
  if (!px) {
    return -1;
  }
  if (fs->dw == sw && fs->dh == sh) {
    memcpy(px, canvas, one);
  } else {
    ctui_wm_imgdec_shrink(canvas, sw, sh, px, fs->dw, fs->dh);
  }
  fs->f[fs->n++] = (CTUI_WM_IMAGE_FRAME){.rgba = px, .gap_ms = gap};
  fs->bytes += one;
  return 1;
}

void ctui_wm_imgdec_frames_free(CTUI_WM_IMAGE_FRAME *frames, int n) {
  for (int i = 0; frames && i < n; i++) {
    free(frames[i].rgba);
  }
  free(frames);
}

/* one image's raster read into im->RasterBits (interlaced too): 0, -1 */
static int gif_raster(GifFileType *g, SavedImage *im) {
  const GifImageDesc *d = &im->ImageDesc;
  size_t area = (size_t)d->Width * (size_t)d->Height;
  im->RasterBits = malloc(area);
  if (!im->RasterBits) {
    return -1;
  }
  if (d->Interlace) {
    static const int start[4] = {0, 4, 2, 1}, step[4] = {8, 8, 4, 2};
    for (int pass = 0; pass < 4; pass++) {
      for (int y = start[pass]; y < d->Height; y += step[pass]) {
        if (DGifGetLine(g, im->RasterBits + (size_t)y * (size_t)d->Width,
                        d->Width) != GIF_OK) {
          return -1;
        }
      }
    }
    return 0;
  }
  return DGifGetLine(g, im->RasterBits, (int)area) == GIF_OK ? 0 : -1;
}

/* a GIF's frames composed on its logical screen: each image drawn over
 * what the last one left (its disposal: 2 its rectangle cleared, 3 the
 * screen as before it) */
static int gif_frames(const void *data, size_t len, FRAMES *fs, int *sw_out,
                      int *sh_out, char *err, size_t cap) {
  READER r = {data, len, 0};
  int e = 0;
  GifFileType *g = DGifOpen(&r, gif_read, &e);
  if (!g) {
    snprintf(err, cap, "GIF: %s", GifErrorString(e));
    return -1;
  }
  int sw = g->SWidth, sh = g->SHeight, rc = -1;
  unsigned char *canvas = NULL, *saved = NULL;
  if (sw <= 0 || sh <= 0 || too_big(sw, sh, err, cap)) {
    if (!err[0]) {
      snprintf(err, cap, "GIF: no screen size");
    }
    goto done;
  }
  fit(sw, sh, fs->dw, &fs->dw, &fs->dh);
  canvas = calloc((size_t)sw * (size_t)sh, 4);
  saved = malloc((size_t)sw * (size_t)sh * 4);
  if (!canvas || !saved) {
    snprintf(err, cap, "out of memory");
    goto done;
  }
  int trans = -1, delay = 0, disposal = 0, more = 1;
  GifRecordType rt;
  while (more && DGifGetRecordType(g, &rt) == GIF_OK &&
         rt != TERMINATE_RECORD_TYPE) {
    if (rt == EXTENSION_RECORD_TYPE) {
      int code;
      GifByteType *ext;
      if (DGifGetExtension(g, &code, &ext) != GIF_OK) {
        break;
      }
      while (ext) {
        if (code == GRAPHICS_EXT_FUNC_CODE && ext[0] >= 4) {
          disposal = ext[1] >> 2 & 7;
          delay = ext[2] | ext[3] << 8;
          trans = ext[1] & 1 ? ext[4] : -1;
        }
        if (DGifGetExtensionNext(g, &ext) != GIF_OK) {
          ext = NULL;
        }
      }
      continue;
    }
    if (rt != IMAGE_DESC_RECORD_TYPE || DGifGetImageDesc(g) != GIF_OK) {
      break;
    }
    SavedImage *im = &g->SavedImages[g->ImageCount - 1];
    const GifImageDesc *d = &im->ImageDesc;
    if (d->Width <= 0 || d->Height <= 0 ||
        too_big(d->Width, d->Height, err, cap) || gif_raster(g, im) != 0) {
      break;
    }
    const ColorMapObject *cm = d->ColorMap ? d->ColorMap : g->SColorMap;
    if (disposal == 3) {
      memcpy(saved, canvas, (size_t)sw * (size_t)sh * 4);
    }
    for (int y = 0; cm && y < d->Height; y++) {
      int sy = d->Top + y;
      for (int x = 0; sy >= 0 && sy < sh && x < d->Width; x++) {
        int sx = d->Left + x;
        int c = im->RasterBits[(size_t)y * (size_t)d->Width + (size_t)x];
        if (sx < 0 || sx >= sw || c == trans || c >= cm->ColorCount) {
          continue;
        }
        unsigned char *o = canvas + ((size_t)sy * (size_t)sw + (size_t)sx) * 4;
        o[0] = cm->Colors[c].Red;
        o[1] = cm->Colors[c].Green;
        o[2] = cm->Colors[c].Blue;
        o[3] = 255;
      }
    }
    free(im->RasterBits);
    im->RasterBits = NULL;
    /* 0 and 1 hundredths are shown as browsers do: 100 ms */
    int k = frame_put(fs, canvas, sw, sh, delay <= 1 ? 100 : delay * 10);
    if (k < 0) {
      snprintf(err, cap, "out of memory");
      goto done;
    }
    more = k > 0;
    if (disposal == 2) {
      for (int y = d->Top; y < d->Top + d->Height && y < sh; y++) {
        for (int x = d->Left; y >= 0 && x < d->Left + d->Width && x < sw; x++) {
          if (x >= 0) {
            memset(canvas + ((size_t)y * (size_t)sw + (size_t)x) * 4, 0, 4);
          }
        }
      }
    } else if (disposal == 3) {
      memcpy(canvas, saved, (size_t)sw * (size_t)sh * 4);
    }
    trans = -1;
    delay = disposal = 0;
  }
  if (!fs->n) {
    if (!err[0]) {
      snprintf(err, cap, "GIF: no picture in it");
    }
    goto done;
  }
  *sw_out = sw;
  *sh_out = sh;
  rc = 0;
done:
  free(canvas);
  free(saved);
  DGifCloseFile(g, &e);
  return rc;
}

/* an animated WebP's frames, composed by libwebp's demuxer */
static int webp_frames(const void *data, size_t len, FRAMES *fs, int *sw_out,
                       int *sh_out, char *err, size_t cap) {
  WebPBitstreamFeatures ft;
  if (WebPGetFeatures(data, len, &ft) != VP8_STATUS_OK) {
    snprintf(err, cap, "WebP: can't read it");
    return -1;
  }
  if (!ft.has_animation) {
    snprintf(err, cap, "WebP: a still one");
    return -1;
  }
  WebPAnimDecoderOptions o;
  if (!WebPAnimDecoderOptionsInit(&o)) {
    snprintf(err, cap, "WebP: libwebp too old");
    return -1;
  }
  o.color_mode = MODE_RGBA;
  o.use_threads = 0;
  WebPData wd = {data, len};
  WebPAnimDecoder *dec = WebPAnimDecoderNew(&wd, &o);
  WebPAnimInfo info;
  if (!dec || !WebPAnimDecoderGetInfo(dec, &info)) {
    WebPAnimDecoderDelete(dec);
    snprintf(err, cap, "WebP: can't decode it");
    return -1;
  }
  int sw = (int)info.canvas_width, sh = (int)info.canvas_height;
  if (too_big(sw, sh, err, cap)) {
    WebPAnimDecoderDelete(dec);
    return -1;
  }
  fit(sw, sh, fs->dw, &fs->dw, &fs->dh);
  int last = 0, more = 1;
  while (more && WebPAnimDecoderHasMoreFrames(dec)) {
    uint8_t *buf;
    int ts;
    if (!WebPAnimDecoderGetNext(dec, &buf, &ts)) {
      break;
    }
    int k = frame_put(fs, buf, sw, sh, ts - last > 0 ? ts - last : 100);
    last = ts;
    if (k < 0) {
      WebPAnimDecoderDelete(dec);
      snprintf(err, cap, "out of memory");
      return -1;
    }
    more = k > 0;
  }
  WebPAnimDecoderDelete(dec);
  if (!fs->n) {
    snprintf(err, cap, "WebP: no frame in it");
    return -1;
  }
  *sw_out = sw;
  *sh_out = sh;
  return 0;
}

int ctui_wm_imgdec_frames(const void *data, size_t len, int max, int max_frames,
                          size_t budget, CTUI_WM_IMAGE_FRAME **frames, int *n,
                          int *w, int *h, int *nw, int *nh, char *err,
                          size_t err_cap) {
  *frames = NULL;
  *n = 0;
  err[0] = '\0';
  int kind = ctui_wm_imgdec_kind(data, len);
  /* the size to fit, until the picture's own is known */
  FRAMES fs = {.max_frames = max_frames > 0 ? max_frames : 1,
               .budget = budget,
               .dw = max};
  int sw = 0, sh = 0, rc;
  if (kind == 'g') {
    rc = gif_frames(data, len, &fs, &sw, &sh, err, err_cap);
  } else if (kind == 'w') {
    rc = webp_frames(data, len, &fs, &sw, &sh, err, err_cap);
  } else {
    snprintf(err, err_cap, "not an animation (GIF, WebP)");
    return -1;
  }
  if (rc != 0) {
    ctui_wm_imgdec_frames_free(fs.f, fs.n);
    return -1;
  }
  *frames = fs.f;
  *n = fs.n;
  *w = fs.dw;
  *h = fs.dh;
  if (nw) {
    *nw = sw;
  }
  if (nh) {
    *nh = sh;
  }
  return 0;
}

int ctui_wm_imgdec_decode(const void *data, size_t len, int max,
                          unsigned char **rgba, int *w, int *h, int *nw,
                          int *nh, char *err, size_t err_cap) {
  *rgba = NULL;
  err[0] = '\0';
  int kind = ctui_wm_imgdec_kind(data, len);
  int pw = 0, ph = 0, ow = 0, oh = 0;
  unsigned char *px = NULL;
  switch (kind) {
  case 'p':
    px = png_rgba(data, len, &pw, &ph, err, err_cap);
    break;
  case 'j':
    px = jpeg_rgba(data, len, max, &pw, &ph, &ow, &oh, err, err_cap);
    break;
  case 'g':
    px = gif_rgba(data, len, &pw, &ph, err, err_cap);
    break;
  case 'w':
    px = webp_rgba(data, len, &pw, &ph, err, err_cap);
    break;
  default:
    snprintf(err, err_cap, "not a picture this reads (PNG, JPEG, GIF, WebP)");
    return -1;
  }
  if (!px) {
    return -1;
  }
  if (!ow) {
    ow = pw;
    oh = ph;
  }
  if (max > 0 && (pw > max || ph > max)) {
    int dw = pw >= ph ? max : (int)((long long)pw * max / ph);
    int dh = pw >= ph ? (int)((long long)ph * max / pw) : max;
    dw = dw < 1 ? 1 : dw;
    dh = dh < 1 ? 1 : dh;
    unsigned char *small = malloc((size_t)dw * (size_t)dh * 4);
    if (!small) {
      free(px);
      snprintf(err, err_cap, "out of memory");
      return -1;
    }
    ctui_wm_imgdec_shrink(px, pw, ph, small, dw, dh);
    free(px);
    px = small;
    pw = dw;
    ph = dh;
  }
  *rgba = px;
  *w = pw;
  *h = ph;
  if (nw) {
    *nw = ow;
  }
  if (nh) {
    *nh = oh;
  }
  return 0;
}
