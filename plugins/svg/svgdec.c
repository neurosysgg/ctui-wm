#include "svgdec.h"

#include <cairo.h>
#include <librsvg/rsvg.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static GLogWriterOutput quiet_writer(GLogLevelFlags level,
                                     const GLogField *fields, gsize field_count,
                                     gpointer data) {
  (void)level;
  (void)fields;
  (void)field_count;
  (void)data;

  return G_LOG_WRITER_HANDLED;
}

static void quiet_handler(const gchar *domain, GLogLevelFlags level,
                          const gchar *msg, gpointer data) {
  (void)domain;
  (void)level;
  (void)msg;
  (void)data;
}

void ctui_wm_svgdec_quiet(void) {
  g_log_set_writer_func(quiet_writer, NULL, NULL);
  g_log_set_default_handler(quiet_handler, NULL);
}

/* its own size in CSS px: 0, or -1 when it says none that's usable */
static int own_size(RsvgHandle *svg, double *w, double *h) {
  if (rsvg_handle_get_intrinsic_size_in_pixels(svg, w, h) && *w > 0 && *h > 0) {
    return 0;
  }

  gboolean has_w;
  gboolean has_h;
  gboolean has_vb;
  RsvgLength len_w;
  RsvgLength len_h;
  RsvgRectangle viewbox;
  rsvg_handle_get_intrinsic_dimensions(svg, &has_w, &len_w, &has_h, &len_h,
                                       &has_vb, &viewbox);

  if (has_vb && viewbox.width > 0 && viewbox.height > 0) {
    *w = viewbox.width;
    *h = viewbox.height;
  }

  else {
    *w = 300; /* a replaced element's default */
    *h = 150;
  }

  return 0;
}

int ctui_wm_svgdec_decode(const void *data, size_t len, int max,
                          unsigned char **rgba, int *w, int *h, int *new_w,
                          int *new_h, char *err, size_t err_cap) {
  *rgba = NULL;
  err[0] = '\0';
  GError *svg_err = NULL;
  RsvgHandle *svg = rsvg_handle_new_from_data(data, len, &svg_err);

  if (!svg) {
    snprintf(err, err_cap, "not an SVG this reads: %s",
             svg_err ? svg_err->message : "?");
    g_clear_error(&svg_err);
    return -1;
  }

  double own_w;
  double own_h;
  own_size(svg, &own_w, &own_h);

  if (!(own_w < 1e6 && own_h < 1e6)) {
    g_object_unref(svg);
    snprintf(err, err_cap, "%g x %g: too big", own_w, own_h);
    return -1;
  }

  /* drawn at a scale: up for a small one, down to the bounds */
  double big = own_w > own_h ? own_w : own_h;
  double scale = big < 256 ? 256 / big : 1;
  scale = scale > 4 ? 4 : scale;
  int bound =
      max > 0 && max < CTUI_WM_SVGDEC_MAX_SIDE ? max : CTUI_WM_SVGDEC_MAX_SIDE;

  if (big * scale > bound) {
    scale = bound / big;
  }

  int px_w = (int)lround(own_w * scale);
  int px_h = (int)lround(own_h * scale);

  px_w = px_w < 1 ? 1 : px_w;
  px_h = px_h < 1 ? 1 : px_h;
  cairo_surface_t *surface =
      cairo_image_surface_create(CAIRO_FORMAT_ARGB32, px_w, px_h);

  if (cairo_surface_status(surface) != CAIRO_STATUS_SUCCESS) {
    cairo_surface_destroy(surface);
    g_object_unref(svg);
    snprintf(err, err_cap, "out of memory");

    return -1;
  }

  cairo_t *cairo = cairo_create(surface);
  RsvgRectangle viewport = {0, 0, px_w, px_h};
  int ok = rsvg_handle_render_document(svg, cairo, &viewport, &svg_err);

  cairo_destroy(cairo);
  g_object_unref(svg);

  if (!ok) {
    snprintf(err, err_cap, "can't draw it: %s",
             svg_err ? svg_err->message : "?");
    g_clear_error(&svg_err);
    cairo_surface_destroy(surface);

    return -1;
  }

  cairo_surface_flush(surface);
  unsigned char *px = malloc((size_t)px_w * (size_t)px_h * 4);

  if (!px) {
    cairo_surface_destroy(surface);
    snprintf(err, err_cap, "out of memory");
    return -1;
  }

  /* cairo's premultiplied native-endian ARGB words into straight RGBA */
  const unsigned char *src = cairo_image_surface_get_data(surface);
  int stride = cairo_image_surface_get_stride(surface);

  for (int y = 0; y < px_h; y++) {
    const uint32_t *row =
        (const uint32_t *)(const void *)(src + (size_t)y * stride);
    unsigned char *out = px + (size_t)y * px_w * 4;

    for (int x = 0; x < px_w; x++, out += 4) {
      uint32_t value = row[x];
      unsigned a = value >> 24;
      unsigned r = value >> 16 & 0xff;
      unsigned g = value >> 8 & 0xff;
      unsigned b = value & 0xff;

      if (a && a < 255) {
        r = (r * 255 + a / 2) / a;
        g = (g * 255 + a / 2) / a;
        b = (b * 255 + a / 2) / a;
      }

      out[0] = (unsigned char)(r > 255 ? 255 : r);
      out[1] = (unsigned char)(g > 255 ? 255 : g);
      out[2] = (unsigned char)(b > 255 ? 255 : b);
      out[3] = (unsigned char)a;
    }
  }

  cairo_surface_destroy(surface);
  *rgba = px;
  *w = px_w;
  *h = px_h;

  if (new_w) {
    *new_w = (int)lround(own_w) > 0 ? (int)lround(own_w) : 1;
  }

  if (new_h) {
    *new_h = (int)lround(own_h) > 0 ? (int)lround(own_h) : 1;
  }

  return 0;
}
