#include "imgdec.h"

#include "look/resample.h"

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
  const unsigned char *bytes = data;
  if (len >= 8 && !memcmp(bytes, "\x89PNG\r\n\x1a\n", 8)) {
    return 'p';
  }

  if (len >= 3 && bytes[0] == 0xff && bytes[1] == 0xd8 && bytes[2] == 0xff) {
    return 'j';
  }

  if (len >= 6 &&
      (!memcmp(bytes, "GIF87a", 6) || !memcmp(bytes, "GIF89a", 6))) {
    return 'g';
  }

  if (len >= 12 && !memcmp(bytes, "RIFF", 4) && !memcmp(bytes + 8, "WEBP", 4)) {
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
  png_image png;
  memset(&png, 0, sizeof png);
  png.version = PNG_IMAGE_VERSION;

  if (!png_image_begin_read_from_memory(&png, data, len)) {
    snprintf(err, cap, "PNG: %s", png.message);
    return NULL;
  }

  if (too_big((int)png.width, (int)png.height, err, cap)) {
    png_image_free(&png);
    return NULL;
  }

  png.format = PNG_FORMAT_RGBA;
  unsigned char *px = malloc(PNG_IMAGE_SIZE(png));

  if (!px) {
    png_image_free(&png);
    snprintf(err, cap, "out of memory");
    return NULL;
  }

  if (!png_image_finish_read(&png, NULL, px, 0, NULL)) {
    snprintf(err, cap, "PNG: %s", png.message);
    free(px);
    png_image_free(&png);

    return NULL;
  }

  *w = (int)png.width;
  *h = (int)png.height;
  return px;
}

/* --- JPEG --- */

/* scaled while decoding to the smallest of turbojpeg's factors that still
 * covers max (the rest is shrink()'s) */
static unsigned char *jpeg_rgba(const void *data, size_t len, int max, int *w,
                                int *h, int *new_w, int *new_h, char *err,
                                size_t cap) {
  tjhandle turbo = tj3Init(TJINIT_DECOMPRESS);
  if (!turbo) {
    snprintf(err, cap, "JPEG: can't start");
    return NULL;
  }

  unsigned char *px = NULL;
  if (tj3DecompressHeader(turbo, data, len) != 0) {
    snprintf(err, cap, "JPEG: %s", tj3GetErrorStr(turbo));
    goto done;
  }

  int jpeg_w = tj3Get(turbo, TJPARAM_JPEGWIDTH);
  int jpeg_h = tj3Get(turbo, TJPARAM_JPEGHEIGHT);

  if (too_big(jpeg_w, jpeg_h, err, cap)) {
    goto done;
  }

  *new_w = jpeg_w;
  *new_h = jpeg_h;
  /* the smallest of 1/2, 1/4, 1/8 still 3/4 of the size wanted: their
   * IDCTs are cheaper than none (3000x2000 at 1/2: 6 ms, at 1/1 9 ms),
   * the odd factors' dearer (5/8: 15 ms); and one under max isn't shrunk
   * after (the boxes it's drawn in are smaller still) */
  tjscalingfactor best = {1, 1};
  int jlong = jpeg_w >= jpeg_h ? jpeg_w : jpeg_h;
  int want = max > 0 && max < jlong ? max : jlong;

  for (int den = 2; den <= 8; den *= 2) {
    tjscalingfactor factor = {1, den};
    if (TJSCALED(jlong, factor) * 4 < want * 3) {
      break;
    }

    best = factor;
  }

  if (tj3SetScalingFactor(turbo, best) != 0) {
    best = (tjscalingfactor){1, 1};
    tj3SetScalingFactor(turbo, best);
  }

  int shown_w = TJSCALED(jpeg_w, best);
  int shown_h = TJSCALED(jpeg_h, best);

  px = malloc((size_t)shown_w * (size_t)shown_h * 4);
  if (!px) {
    snprintf(err, cap, "out of memory");
    goto done;
  }

  if (tj3Decompress8(turbo, data, len, px, 0, TJPF_RGBA) != 0 &&
      tj3GetErrorCode(turbo) == TJERR_FATAL) {
    snprintf(err, cap, "JPEG: %s", tj3GetErrorStr(turbo));
    free(px);
    px = NULL;
    goto done;
  }

  *w = shown_w;
  *h = shown_h;
done:
  tj3Destroy(turbo);

  return px;
}

/* --- GIF --- */

typedef struct {
  const unsigned char *p;
  size_t n, at;
} READER;

static int gif_read(GifFileType *gif, GifByteType *buf, int count) {
  READER *reader = gif->UserData;
  size_t take = reader->n - reader->at < (size_t)count ? reader->n - reader->at
                                                       : (size_t)count;

  memcpy(buf, reader->p + reader->at, take);
  reader->at += take;
  return (int)take;
}

/* the first frame, on the logical screen (clear around and under it) */
static unsigned char *gif_rgba(const void *data, size_t len, int *w, int *h,
                               char *err, size_t cap) {
  READER reader = {data, len, 0};
  int gif_err = 0;
  GifFileType *gif = DGifOpen(&reader, gif_read, &gif_err);

  if (!gif) {
    snprintf(err, cap, "GIF: %s", GifErrorString(gif_err));
    return NULL;
  }

  unsigned char *px = NULL;
  /* DGifSlurp would read every frame; the first is enough */
  int trans = -1;
  GifRecordType record_type;
  SavedImage *saved = NULL;

  while (!saved && DGifGetRecordType(gif, &record_type) == GIF_OK &&
         record_type != TERMINATE_RECORD_TYPE) {
    if (record_type == EXTENSION_RECORD_TYPE) {
      int code;
      GifByteType *ext;

      if (DGifGetExtension(gif, &code, &ext) != GIF_OK) {
        break;
      }

      while (ext) {
        if (code == GRAPHICS_EXT_FUNC_CODE && ext[0] >= 4 && (ext[1] & 1)) {
          trans = ext[4];
        }

        if (DGifGetExtensionNext(gif, &ext) != GIF_OK) {
          ext = NULL;
        }
      }
    }

    else if (record_type == IMAGE_DESC_RECORD_TYPE) {
      if (DGifGetImageDesc(gif) != GIF_OK) {
        break;
      }

      saved = &gif->SavedImages[gif->ImageCount - 1];
      const GifImageDesc *desc = &saved->ImageDesc;

      if (desc->Width <= 0 || desc->Height <= 0 ||
          too_big(desc->Width, desc->Height, err, cap)) {
        saved = NULL;
        break;
      }

      size_t area = (size_t)desc->Width * (size_t)desc->Height;
      saved->RasterBits = malloc(area);

      if (!saved->RasterBits) {
        saved = NULL;
        break;
      }

      if (desc->Interlace) {
        static const int start[4] = {0, 4, 2, 1};
        static const int step[4] = {8, 8, 4, 2};

        for (int pass = 0; pass < 4 && saved; pass++) {
          for (int y = start[pass]; y < desc->Height; y += step[pass]) {
            if (DGifGetLine(gif,
                            saved->RasterBits + (size_t)y * (size_t)desc->Width,
                            desc->Width) != GIF_OK) {
              saved = NULL;
              break;
            }
          }
        }
      }

      else if (DGifGetLine(gif, saved->RasterBits, (int)area) != GIF_OK) {
        saved = NULL;
      }
    }
  }

  if (!saved) {
    if (!err[0]) {
      snprintf(err, cap, "GIF: no picture in it");
    }

    goto done;
  }

  const GifImageDesc *desc = &saved->ImageDesc;
  int shown_w = gif->SWidth > 0 ? gif->SWidth : desc->Width;
  int shown_h = gif->SHeight > 0 ? gif->SHeight : desc->Height;

  if (too_big(shown_w, shown_h, err, cap)) {
    goto done;
  }

  const ColorMapObject *colour_map =
      desc->ColorMap ? desc->ColorMap : gif->SColorMap;
  if (!colour_map) {
    snprintf(err, cap, "GIF: no colours");
    goto done;
  }

  px = calloc((size_t)shown_w * (size_t)shown_h, 4);
  if (!px) {
    snprintf(err, cap, "out of memory");
    goto done;
  }

  for (int y = 0; y < desc->Height; y++) {
    int sy = desc->Top + y;
    if (sy < 0 || sy >= shown_h) {
      continue;
    }

    for (int x = 0; x < desc->Width; x++) {
      int sx = desc->Left + x;
      int RasterBit =
          saved->RasterBits[(size_t)y * (size_t)desc->Width + (size_t)x];

      if (sx < 0 || sx >= shown_w || RasterBit == trans ||
          RasterBit >= colour_map->ColorCount) {
        continue;
      }

      unsigned char *out = px + ((size_t)sy * (size_t)shown_w + (size_t)sx) * 4;
      out[0] = colour_map->Colors[RasterBit].Red;
      out[1] = colour_map->Colors[RasterBit].Green;
      out[2] = colour_map->Colors[RasterBit].Blue;
      out[3] = 255;
    }
  }

  *w = shown_w;
  *h = shown_h;
done:
  DGifCloseFile(gif, &gif_err);

  return px;
}

/* --- WebP --- */

static unsigned char *webp_rgba(const void *data, size_t len, int *w, int *h,
                                char *err, size_t cap) {
  int webp_w;
  int webp_h;

  if (!WebPGetInfo(data, len, &webp_w, &webp_h)) {
    snprintf(err, cap, "WebP: not one this reads (animated?)");
    return NULL;
  }

  if (too_big(webp_w, webp_h, err, cap)) {
    return NULL;
  }

  unsigned char *px = malloc((size_t)webp_w * (size_t)webp_h * 4);
  if (!px) {
    snprintf(err, cap, "out of memory");
    return NULL;
  }

  if (!WebPDecodeRGBAInto(data, len, px, (size_t)webp_w * (size_t)webp_h * 4,
                          webp_w * 4)) {
    snprintf(err, cap, "WebP: can't decode it");
    free(px);
    return NULL;
  }

  *w = webp_w;
  *h = webp_h;
  return px;
}

/* --- scaling --- */

void ctui_wm_imgdec_shrink(const unsigned char *src, int shown_w, int shown_h,
                           unsigned char *dst, int dw, int dh) {
  /* what nothing opaque covers stays clear (and all of it without memory) */
  memset(dst, 0, (size_t)dw * (size_t)dh * 4);
  ctui_look_resample_area(src, shown_w, shown_h, dst, dw, dw, dh);
}

/* --- animations --- */

/* the size a picture `shown_w` x `shown_h` is scaled down to, to fit max x
 * max */
static void fit(int shown_w, int shown_h, int max, int *dw, int *dh) {
  *dw = shown_w;
  *dh = shown_h;

  if (max > 0 && (shown_w > max || shown_h > max)) {
    *dw = shown_w >= shown_h ? max : (int)((long long)shown_w * max / shown_h);
    *dh = shown_w >= shown_h ? (int)((long long)shown_h * max / shown_w) : max;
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

/* canvas (`shown_w` x `shown_h`) as the next frame: 1 taken, 0 no more wanted
 * (the frames or bytes allowed are used up), -1 without memory */
static int frame_put(FRAMES *frames, const unsigned char *canvas, int shown_w,
                     int shown_h, int gap) {
  size_t one = (size_t)frames->dw * (size_t)frames->dh * 4;
  if (frames->n >= frames->max_frames ||
      (frames->n && frames->bytes + one > frames->budget)) {
    return 0;
  }

  if (frames->n == frames->cap) {
    int new_cap = frames->cap ? frames->cap * 2 : 8;
    CTUI_WM_IMAGE_FRAME *frame =
        realloc(frames->f, (size_t)new_cap * sizeof *frame);

    if (!frame) {
      return -1;
    }

    frames->f = frame;
    frames->cap = new_cap;
  }

  unsigned char *px = malloc(one);
  if (!px) {
    return -1;
  }

  if (frames->dw == shown_w && frames->dh == shown_h) {
    memcpy(px, canvas, one);
  }

  else {
    ctui_wm_imgdec_shrink(canvas, shown_w, shown_h, px, frames->dw, frames->dh);
  }

  frames->f[frames->n++] = (CTUI_WM_IMAGE_FRAME){.rgba = px, .gap_ms = gap};
  frames->bytes += one;
  return 1;
}

void ctui_wm_imgdec_frames_free(CTUI_WM_IMAGE_FRAME *frames, int count) {
  for (int i = 0; frames && i < count; i++) {
    free(frames[i].rgba);
  }

  free(frames);
}

/* one image's raster read into saved->RasterBits (interlaced too): 0, -1 */
static int gif_raster(GifFileType *gif, SavedImage *saved) {
  const GifImageDesc *desc = &saved->ImageDesc;
  size_t area = (size_t)desc->Width * (size_t)desc->Height;

  saved->RasterBits = malloc(area);
  if (!saved->RasterBits) {
    return -1;
  }

  if (desc->Interlace) {
    static const int start[4] = {0, 4, 2, 1};
    static const int step[4] = {8, 8, 4, 2};

    for (int pass = 0; pass < 4; pass++) {
      for (int y = start[pass]; y < desc->Height; y += step[pass]) {
        if (DGifGetLine(gif,
                        saved->RasterBits + (size_t)y * (size_t)desc->Width,
                        desc->Width) != GIF_OK) {
          return -1;
        }
      }
    }

    return 0;
  }

  return DGifGetLine(gif, saved->RasterBits, (int)area) == GIF_OK ? 0 : -1;
}

/* a GIF's frames composed on its logical screen: each image drawn over
 * what the last one left (its disposal: 2 its rectangle cleared, 3 the
 * screen as before it) */
static int gif_frames(const void *data, size_t len, FRAMES *frames, int *sw_out,
                      int *sh_out, char *err, size_t cap) {
  READER reader = {data, len, 0};
  int gif_err = 0;
  GifFileType *gif = DGifOpen(&reader, gif_read, &gif_err);

  if (!gif) {
    snprintf(err, cap, "GIF: %s", GifErrorString(gif_err));
    return -1;
  }

  int shown_w = gif->SWidth;
  int shown_h = gif->SHeight;
  int rc = -1;
  unsigned char *canvas = NULL;
  unsigned char *saved = NULL;

  if (shown_w <= 0 || shown_h <= 0 || too_big(shown_w, shown_h, err, cap)) {
    if (!err[0]) {
      snprintf(err, cap, "GIF: no screen size");
    }

    goto done;
  }

  fit(shown_w, shown_h, frames->dw, &frames->dw, &frames->dh);
  canvas = calloc((size_t)shown_w * (size_t)shown_h, 4);
  saved = malloc((size_t)shown_w * (size_t)shown_h * 4);

  if (!canvas || !saved) {
    snprintf(err, cap, "out of memory");
    goto done;
  }

  int trans = -1;
  int delay = 0;
  int disposal = 0;
  int more = 1;
  GifRecordType record_type;

  while (more && DGifGetRecordType(gif, &record_type) == GIF_OK &&
         record_type != TERMINATE_RECORD_TYPE) {
    if (record_type == EXTENSION_RECORD_TYPE) {
      int code;
      GifByteType *ext;

      if (DGifGetExtension(gif, &code, &ext) != GIF_OK) {
        break;
      }

      while (ext) {
        if (code == GRAPHICS_EXT_FUNC_CODE && ext[0] >= 4) {
          disposal = ext[1] >> 2 & 7;
          delay = ext[2] | ext[3] << 8;
          trans = ext[1] & 1 ? ext[4] : -1;
        }

        if (DGifGetExtensionNext(gif, &ext) != GIF_OK) {
          ext = NULL;
        }
      }

      continue;
    }

    if (record_type != IMAGE_DESC_RECORD_TYPE ||
        DGifGetImageDesc(gif) != GIF_OK) {
      break;
    }

    SavedImage *saved_at = &gif->SavedImages[gif->ImageCount - 1];
    const GifImageDesc *desc = &saved_at->ImageDesc;

    if (desc->Width <= 0 || desc->Height <= 0 ||
        too_big(desc->Width, desc->Height, err, cap) ||
        gif_raster(gif, saved_at) != 0) {
      break;
    }

    const ColorMapObject *colour_map =
        desc->ColorMap ? desc->ColorMap : gif->SColorMap;
    if (disposal == 3) {
      memcpy(saved, canvas, (size_t)shown_w * (size_t)shown_h * 4);
    }

    for (int y = 0; colour_map && y < desc->Height; y++) {
      int sy = desc->Top + y;
      for (int x = 0; sy >= 0 && sy < shown_h && x < desc->Width; x++) {
        int sx = desc->Left + x;
        int RasterBit =
            saved_at->RasterBits[(size_t)y * (size_t)desc->Width + (size_t)x];

        if (sx < 0 || sx >= shown_w || RasterBit == trans ||
            RasterBit >= colour_map->ColorCount) {
          continue;
        }

        unsigned char *out =
            canvas + ((size_t)sy * (size_t)shown_w + (size_t)sx) * 4;
        out[0] = colour_map->Colors[RasterBit].Red;
        out[1] = colour_map->Colors[RasterBit].Green;
        out[2] = colour_map->Colors[RasterBit].Blue;
        out[3] = 255;
      }
    }

    free(saved_at->RasterBits);
    saved_at->RasterBits = NULL;
    /* 0 and 1 hundredths are shown as browsers do: 100 ms */
    int put_result = frame_put(frames, canvas, shown_w, shown_h,
                               delay <= 1 ? 100 : delay * 10);

    if (put_result < 0) {
      snprintf(err, cap, "out of memory");
      goto done;
    }

    more = put_result > 0;
    if (disposal == 2) {
      for (int y = desc->Top; y < desc->Top + desc->Height && y < shown_h;
           y++) {
        for (int x = desc->Left;
             y >= 0 && x < desc->Left + desc->Width && x < shown_w; x++) {
          if (x >= 0) {
            memset(canvas + ((size_t)y * (size_t)shown_w + (size_t)x) * 4, 0,
                   4);
          }
        }
      }
    }

    else if (disposal == 3) {
      memcpy(canvas, saved, (size_t)shown_w * (size_t)shown_h * 4);
    }

    trans = -1;
    delay = disposal = 0;
  }

  if (!frames->n) {
    if (!err[0]) {
      snprintf(err, cap, "GIF: no picture in it");
    }

    goto done;
  }

  *sw_out = shown_w;
  *sh_out = shown_h;
  rc = 0;
done:
  free(canvas);
  free(saved);
  DGifCloseFile(gif, &gif_err);

  return rc;
}

/* an animated WebP's frames, composed by libwebp's demuxer */
static int webp_frames(const void *data, size_t len, FRAMES *frames,
                       int *sw_out, int *sh_out, char *err, size_t cap) {
  WebPBitstreamFeatures features;
  if (WebPGetFeatures(data, len, &features) != VP8_STATUS_OK) {
    snprintf(err, cap, "WebP: can't read it");
    return -1;
  }

  if (!features.has_animation) {
    snprintf(err, cap, "WebP: a still one");
    return -1;
  }

  WebPAnimDecoderOptions dec_opts;
  if (!WebPAnimDecoderOptionsInit(&dec_opts)) {
    snprintf(err, cap, "WebP: libwebp too old");
    return -1;
  }

  dec_opts.color_mode = MODE_RGBA;
  dec_opts.use_threads = 0;
  WebPData webp_data = {data, len};
  WebPAnimDecoder *dec = WebPAnimDecoderNew(&webp_data, &dec_opts);
  WebPAnimInfo info;

  if (!dec || !WebPAnimDecoderGetInfo(dec, &info)) {
    WebPAnimDecoderDelete(dec);
    snprintf(err, cap, "WebP: can't decode it");
    return -1;
  }

  int shown_w = (int)info.canvas_width;
  int shown_h = (int)info.canvas_height;

  if (too_big(shown_w, shown_h, err, cap)) {
    WebPAnimDecoderDelete(dec);
    return -1;
  }

  fit(shown_w, shown_h, frames->dw, &frames->dw, &frames->dh);
  int last = 0;
  int more = 1;

  while (more && WebPAnimDecoderHasMoreFrames(dec)) {
    uint8_t *buf;
    int stamp_ms;

    if (!WebPAnimDecoderGetNext(dec, &buf, &stamp_ms)) {
      break;
    }

    int put_result = frame_put(frames, buf, shown_w, shown_h,
                               stamp_ms - last > 0 ? stamp_ms - last : 100);
    last = stamp_ms;

    if (put_result < 0) {
      WebPAnimDecoderDelete(dec);
      snprintf(err, cap, "out of memory");
      return -1;
    }

    more = put_result > 0;
  }

  WebPAnimDecoderDelete(dec);
  if (!frames->n) {
    snprintf(err, cap, "WebP: no frame in it");
    return -1;
  }

  *sw_out = shown_w;
  *sh_out = shown_h;
  return 0;
}

int ctui_wm_imgdec_frames(const void *data, size_t len, int max, int max_frames,
                          size_t budget, CTUI_WM_IMAGE_FRAME **frames,
                          int *count, int *w, int *h, int *new_w, int *new_h,
                          char *err, size_t err_cap) {
  *frames = NULL;
  *count = 0;
  err[0] = '\0';
  int kind = ctui_wm_imgdec_kind(data, len);
  /* the size to fit, until the picture's own is known */
  FRAMES collected = {.max_frames = max_frames > 0 ? max_frames : 1,
                      .budget = budget,
                      .dw = max};
  int shown_w = 0;
  int shown_h = 0;
  int rc;

  if (kind == 'g') {
    rc = gif_frames(data, len, &collected, &shown_w, &shown_h, err, err_cap);
  }

  else if (kind == 'w') {
    rc = webp_frames(data, len, &collected, &shown_w, &shown_h, err, err_cap);
  }

  else {
    snprintf(err, err_cap, "not an animation (GIF, WebP)");
    return -1;
  }

  if (rc != 0) {
    ctui_wm_imgdec_frames_free(collected.f, collected.n);
    return -1;
  }

  *frames = collected.f;
  *count = collected.n;
  *w = collected.dw;
  *h = collected.dh;

  if (new_w) {
    *new_w = shown_w;
  }

  if (new_h) {
    *new_h = shown_h;
  }

  return 0;
}

int ctui_wm_imgdec_decode(const void *data, size_t len, int max,
                          unsigned char **rgba, int *w, int *h, int *new_w,
                          int *new_h, char *err, size_t err_cap) {
  *rgba = NULL;
  err[0] = '\0';
  int kind = ctui_wm_imgdec_kind(data, len);
  int px_w = 0;
  int px_h = 0;
  int old_w = 0;
  int old_h = 0;
  unsigned char *px = NULL;

  switch (kind) {
  case 'p':
    px = png_rgba(data, len, &px_w, &px_h, err, err_cap);
    break;
  case 'j':
    px = jpeg_rgba(data, len, max, &px_w, &px_h, &old_w, &old_h, err, err_cap);
    break;
  case 'g':
    px = gif_rgba(data, len, &px_w, &px_h, err, err_cap);
    break;
  case 'w':
    px = webp_rgba(data, len, &px_w, &px_h, err, err_cap);
    break;
  default:
    snprintf(err, err_cap, "not a picture this reads (PNG, JPEG, GIF, WebP)");
    return -1;
  }

  if (!px) {
    return -1;
  }

  if (!old_w) {
    old_w = px_w;
    old_h = px_h;
  }

  if (max > 0 && (px_w > max || px_h > max)) {
    int dw = px_w >= px_h ? max : (int)((long long)px_w * max / px_h);
    int dh = px_w >= px_h ? (int)((long long)px_h * max / px_w) : max;

    dw = dw < 1 ? 1 : dw;
    dh = dh < 1 ? 1 : dh;
    unsigned char *small = malloc((size_t)dw * (size_t)dh * 4);

    if (!small) {
      free(px);
      snprintf(err, err_cap, "out of memory");
      return -1;
    }

    ctui_wm_imgdec_shrink(px, px_w, px_h, small, dw, dh);
    free(px);
    px = small;
    px_w = dw;
    px_h = dh;
  }

  *rgba = px;
  *w = px_w;
  *h = px_h;

  if (new_w) {
    *new_w = old_w;
  }

  if (new_h) {
    *new_h = old_h;
  }

  return 0;
}
