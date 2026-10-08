/* The photo plugin's vtable (plugin.h's `photo` slot): ctui-rs's
 * libctuirs_photo.a (lightcraft's develop pipeline, photocraft's filters
 * and tools; ../ctui-rs, notes/rust-bridge.md) behind the C side's table.
 * Built only when ctui-rs is there (the Makefile's CTUI_RS_DIR); only
 * ctui-photo loads it. */

#include "base/plugin.h"

#include "ctuirs/photo.h"

/* the session is ctuirs' opaque one under our name */
#define DEV(d) ((CTUIRS_PHOTO_DEV *)(void *)(d))

static int photo_init(const CTUI_WM_CONFIG *cfg) {
  (void)cfg;
  return 0;
}

static CTUI_WM_PHOTO_DEV *dev_open(const void *data, size_t len, int max_edge,
                                   char *err, size_t err_cap) {
  return (CTUI_WM_PHOTO_DEV *)(void *)ctuirs_photo_dev_open(data, len, max_edge,
                                                            err, err_cap);
}

static CTUI_WM_PHOTO_DEV *dev_open_rgba(const unsigned char *rgba, int w, int h,
                                        int max_edge, char *err,
                                        size_t err_cap) {
  return (CTUI_WM_PHOTO_DEV *)(void *)ctuirs_photo_dev_open_rgba(
      rgba, w, h, max_edge, err, err_cap);
}

static int dev_size(const CTUI_WM_PHOTO_DEV *d, int *w, int *h, int *nw,
                    int *nh, int *raw) {
  return ctuirs_photo_dev_size((const CTUIRS_PHOTO_DEV *)(const void *)d, w, h,
                               nw, nh, raw);
}

static int dev_get(const CTUI_WM_PHOTO_DEV *d, const char *id, double *v) {
  return ctuirs_photo_dev_get((const CTUIRS_PHOTO_DEV *)(const void *)d, id, v);
}

static int dev_set(CTUI_WM_PHOTO_DEV *d, const char *id, double v) {
  return ctuirs_photo_dev_set(DEV(d), id, v);
}

static char *dev_settings(const CTUI_WM_PHOTO_DEV *d) {
  return ctuirs_photo_dev_settings((const CTUIRS_PHOTO_DEV *)(const void *)d);
}

static int dev_merge(CTUI_WM_PHOTO_DEV *d, const char *json, char *err,
                     size_t err_cap) {
  return ctuirs_photo_dev_merge(DEV(d), json, err, err_cap);
}

static int dev_reset(CTUI_WM_PHOTO_DEV *d, int auto_tone) {
  return ctuirs_photo_dev_reset(DEV(d), auto_tone);
}

static int dev_render(CTUI_WM_PHOTO_DEV *d, int max_w, int max_h, int draft,
                      unsigned char **rgba, int *w, int *h, unsigned int *hist,
                      char *err, size_t err_cap) {
  return ctuirs_photo_dev_render(DEV(d), max_w, max_h, draft, rgba, w, h, hist,
                                 err, err_cap);
}

static void dev_free(CTUI_WM_PHOTO_DEV *d) { ctuirs_photo_dev_free(DEV(d)); }

static int stroke(unsigned char *rgba, int w, int h,
                  const CTUI_WM_PHOTO_BRUSH *b, const double *xy, int n,
                  const unsigned char *mask, int *box) {
  if (!b) {
    return ctuirs_photo_stroke(rgba, w, h, NULL, xy, n, mask, box);
  }
  CTUIRS_PHOTO_BRUSH rb = {
      .size = b->size,
      .hardness = b->hardness,
      .opacity = b->opacity,
      .flow = b->flow,
      .spacing = b->spacing,
      .color = {b->color[0], b->color[1], b->color[2], b->color[3]},
      .aliased = b->aliased};
  return ctuirs_photo_stroke(rgba, w, h, &rb, xy, n, mask, box);
}

static const CTUI_WM_PHOTO_OPS PHOTO = {
    .version = ctuirs_photo_version,
    .kind = ctuirs_photo_kind,
    .decode = ctuirs_photo_decode,
    .encode = ctuirs_photo_encode,
    .catalog = ctuirs_photo_catalog,
    .apply = ctuirs_photo_apply,
    .dev_controls = ctuirs_photo_dev_controls,
    .dev_open = dev_open,
    .dev_open_rgba = dev_open_rgba,
    .dev_size = dev_size,
    .dev_get = dev_get,
    .dev_set = dev_set,
    .dev_settings = dev_settings,
    .dev_merge = dev_merge,
    .dev_reset = dev_reset,
    .dev_render = dev_render,
    .dev_free = dev_free,
    .wand = ctuirs_photo_wand,
    .polygon = ctuirs_photo_polygon,
    .modify = ctuirs_photo_modify,
    .select = ctuirs_photo_select,
    .stroke = stroke,
    .bucket = ctuirs_photo_bucket,
    .gradient = ctuirs_photo_gradient,
    .fill_aware = ctuirs_photo_fill_aware,
    .retouch = ctuirs_photo_retouch,
};

const CTUI_WM_PLUGIN ctui_wm_plugin = {
    CTUI_WM_PLUGIN_HEADER("photo"),
    .init = photo_init,
    .photo = &PHOTO,
};
