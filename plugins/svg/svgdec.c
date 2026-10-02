#include "svgdec.h"

#include <cairo.h>
#include <librsvg/rsvg.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static GLogWriterOutput quiet_writer(GLogLevelFlags level,
                                     const GLogField *fields, gsize n,
                                     gpointer data) {
  (void)level;
  (void)fields;
  (void)n;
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
static int own_size(RsvgHandle *hd, double *w, double *h) {
  if (rsvg_handle_get_intrinsic_size_in_pixels(hd, w, h) && *w > 0 && *h > 0) {
    return 0;
  }
  gboolean has_w, has_h, has_vb;
  RsvgLength lw, lh;
  RsvgRectangle vb;
  rsvg_handle_get_intrinsic_dimensions(hd, &has_w, &lw, &has_h, &lh, &has_vb,
                                       &vb);
  if (has_vb && vb.width > 0 && vb.height > 0) {
    *w = vb.width;
    *h = vb.height;
  } else {
    *w = 300; /* a replaced element's default */
    *h = 150;
  }
  return 0;
}

int ctui_wm_svgdec_decode(const void *data, size_t len, int max,
                          unsigned char **rgba, int *w, int *h, int *nw,
                          int *nh, char *err, size_t err_cap) {
  *rgba = NULL;
  err[0] = '\0';
  GError *ge = NULL;
  RsvgHandle *hd = rsvg_handle_new_from_data(data, len, &ge);
  if (!hd) {
    snprintf(err, err_cap, "not an SVG this reads: %s", ge ? ge->message : "?");
    g_clear_error(&ge);
    return -1;
  }
  double ow, oh;
  own_size(hd, &ow, &oh);
  if (!(ow < 1e6 && oh < 1e6)) {
    g_object_unref(hd);
    snprintf(err, err_cap, "%g x %g: too big", ow, oh);
    return -1;
  }
  /* drawn at a scale: up for a small one, down to the bounds */
  double big = ow > oh ? ow : oh;
  double s = big < 256 ? 256 / big : 1;
  s = s > 4 ? 4 : s;
  int bound =
      max > 0 && max < CTUI_WM_SVGDEC_MAX_SIDE ? max : CTUI_WM_SVGDEC_MAX_SIDE;
  if (big * s > bound) {
    s = bound / big;
  }
  int pw = (int)lround(ow * s), ph = (int)lround(oh * s);
  pw = pw < 1 ? 1 : pw;
  ph = ph < 1 ? 1 : ph;
  cairo_surface_t *sf = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, pw, ph);
  if (cairo_surface_status(sf) != CAIRO_STATUS_SUCCESS) {
    cairo_surface_destroy(sf);
    g_object_unref(hd);
    snprintf(err, err_cap, "out of memory");
    return -1;
  }
  cairo_t *cr = cairo_create(sf);
  RsvgRectangle vp = {0, 0, pw, ph};
  int ok = rsvg_handle_render_document(hd, cr, &vp, &ge);
  cairo_destroy(cr);
  g_object_unref(hd);
  if (!ok) {
    snprintf(err, err_cap, "can't draw it: %s", ge ? ge->message : "?");
    g_clear_error(&ge);
    cairo_surface_destroy(sf);
    return -1;
  }
  cairo_surface_flush(sf);
  unsigned char *px = malloc((size_t)pw * (size_t)ph * 4);
  if (!px) {
    cairo_surface_destroy(sf);
    snprintf(err, err_cap, "out of memory");
    return -1;
  }
  /* cairo's premultiplied native-endian ARGB words into straight RGBA */
  const unsigned char *src = cairo_image_surface_get_data(sf);
  int stride = cairo_image_surface_get_stride(sf);
  for (int y = 0; y < ph; y++) {
    const uint32_t *row =
        (const uint32_t *)(const void *)(src + (size_t)y * stride);
    unsigned char *o = px + (size_t)y * pw * 4;
    for (int x = 0; x < pw; x++, o += 4) {
      uint32_t v = row[x];
      unsigned a = v >> 24;
      unsigned r = v >> 16 & 0xff, g = v >> 8 & 0xff, b = v & 0xff;
      if (a && a < 255) {
        r = (r * 255 + a / 2) / a;
        g = (g * 255 + a / 2) / a;
        b = (b * 255 + a / 2) / a;
      }
      o[0] = (unsigned char)(r > 255 ? 255 : r);
      o[1] = (unsigned char)(g > 255 ? 255 : g);
      o[2] = (unsigned char)(b > 255 ? 255 : b);
      o[3] = (unsigned char)a;
    }
  }
  cairo_surface_destroy(sf);
  *rgba = px;
  *w = pw;
  *h = ph;
  if (nw) {
    *nw = (int)lround(ow) > 0 ? (int)lround(ow) : 1;
  }
  if (nh) {
    *nh = (int)lround(oh) > 0 ? (int)lround(oh) : 1;
  }
  return 0;
}
