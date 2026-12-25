/* A screenshot over ext-image-copy-capture-v1, for looking at headless and
 * nested compositors (sway, river) where grim isn't around. KWin doesn't
 * offer the protocol. `make tools/wlshot`.
 *
 *   wlshot OUT.ppm [OUTPUT]   the named output (default: the first) as a
 *                             binary PPM; `magick OUT.ppm OUT.png` */
#define _GNU_SOURCE

#include "ext-image-capture-source-v1-client-protocol.h"
#include "ext-image-copy-capture-v1-client-protocol.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>
#include <wayland-client.h>

#define MAX_OUTPUTS 8

static struct wl_shm *shm;
static struct ext_output_image_capture_source_manager_v1 *sources;
static struct ext_image_copy_capture_manager_v1 *copier;
static struct {
  struct wl_output *o;
  char name[64];
} outs[MAX_OUTPUTS];
static int out_count;
static uint32_t width, height, format = UINT32_MAX;
static int session_done, frame_state; /* 1 ready, -1 failed */

static void o_geometry(void *ctx, struct wl_output *output, int32_t x,
                       int32_t y, int32_t phys_w, int32_t phys_h,
                       int32_t subpixel, const char *make, const char *model,
                       int32_t transform) {
  (void)ctx, (void)output, (void)x, (void)y, (void)phys_w, (void)phys_h,
      (void)subpixel;
  (void)make, (void)model, (void)transform;
}
static void o_mode(void *ctx, struct wl_output *output, uint32_t flags,
                   int32_t w, int32_t h, int32_t refresh) {
  (void)ctx, (void)output, (void)flags, (void)w, (void)h, (void)refresh;
}
static void o_done(void *ctx, struct wl_output *output) {
  (void)ctx, (void)output;
}
static void o_scale(void *ctx, struct wl_output *output, int32_t scale) {
  (void)ctx, (void)output, (void)scale;
}
static void o_name(void *ctx, struct wl_output *output, const char *name) {
  (void)output;
  snprintf(outs[(intptr_t)ctx].name, sizeof outs[0].name, "%s", name);
}
static void o_description(void *ctx, struct wl_output *output,
                          const char *text) {
  (void)ctx, (void)output, (void)text;
}
static const struct wl_output_listener OUTPUT = {
    o_geometry, o_mode, o_done, o_scale, o_name, o_description};

static void global(void *ctx, struct wl_registry *registry, uint32_t name,
                   const char *iface, uint32_t version) {
  (void)ctx;
  if (strcmp(iface, wl_shm_interface.name) == 0) {
    shm = wl_registry_bind(registry, name, &wl_shm_interface, 1);
  }

  else if (strcmp(iface, wl_output_interface.name) == 0 && version >= 4 &&
           out_count < MAX_OUTPUTS) {
    outs[out_count].o =
        wl_registry_bind(registry, name, &wl_output_interface, 4);
    wl_output_add_listener(outs[out_count].o, &OUTPUT,
                           (void *)(intptr_t)out_count);
    out_count++;
  }

  else if (strcmp(iface,
                  ext_output_image_capture_source_manager_v1_interface.name) ==
           0) {
    sources = wl_registry_bind(
        registry, name, &ext_output_image_capture_source_manager_v1_interface,
        1);
  }

  else if (strcmp(iface, ext_image_copy_capture_manager_v1_interface.name) ==
           0) {
    copier = wl_registry_bind(registry, name,
                              &ext_image_copy_capture_manager_v1_interface, 1);
  }
}
static void global_remove(void *ctx, struct wl_registry *registry,
                          uint32_t name) {
  (void)ctx, (void)registry, (void)name;
}
static const struct wl_registry_listener REGISTRY = {global, global_remove};

static void s_size(void *ctx, struct ext_image_copy_capture_session_v1 *session,
                   uint32_t w, uint32_t h) {
  (void)ctx, (void)session;
  width = w;
  height = h;
}
static void s_shm(void *ctx, struct ext_image_copy_capture_session_v1 *session,
                  uint32_t flags) {
  (void)ctx, (void)session;
  if (getenv("WLSHOT_DEBUG")) {
    fprintf(stderr, "wlshot: shm format 0x%08x\n", flags);
  }

  if (flags == WL_SHM_FORMAT_XRGB8888 || flags == WL_SHM_FORMAT_ARGB8888 ||
      ((flags == WL_SHM_FORMAT_XBGR8888 || flags == WL_SHM_FORMAT_ABGR8888 ||
        flags == WL_SHM_FORMAT_BGR888) &&
       format == UINT32_MAX)) {
    format = flags;
  }
}
static void s_dev(void *ctx, struct ext_image_copy_capture_session_v1 *session,
                  struct wl_array *array) {
  (void)ctx, (void)session, (void)array;
}
static void s_dmabuf(void *ctx,
                     struct ext_image_copy_capture_session_v1 *session,
                     uint32_t flags, struct wl_array *array) {
  (void)ctx, (void)session, (void)flags, (void)array;
}
static void s_done(void *ctx,
                   struct ext_image_copy_capture_session_v1 *session) {
  (void)ctx, (void)session;
  session_done = 1;
}
static void s_stopped(void *ctx,
                      struct ext_image_copy_capture_session_v1 *session) {
  (void)ctx, (void)session;
  frame_state = -1;
}
static const struct ext_image_copy_capture_session_v1_listener SESSION = {
    s_size, s_shm, s_dev, s_dmabuf, s_done, s_stopped};

static void f_transform(void *ctx,
                        struct ext_image_copy_capture_frame_v1 *frame,
                        uint32_t transform) {
  (void)ctx, (void)frame, (void)transform;
}
static void f_damage(void *ctx, struct ext_image_copy_capture_frame_v1 *frame,
                     int32_t x, int32_t y, int32_t w, int32_t h) {
  (void)ctx, (void)frame, (void)x, (void)y, (void)w, (void)h;
}
static void f_time(void *ctx, struct ext_image_copy_capture_frame_v1 *frame,
                   uint32_t hi, uint32_t lo, uint32_t ns) {
  (void)ctx, (void)frame, (void)hi, (void)lo, (void)ns;
}
static void f_ready(void *ctx, struct ext_image_copy_capture_frame_v1 *frame) {
  (void)ctx, (void)frame;
  frame_state = 1;
}
static void f_failed(void *ctx, struct ext_image_copy_capture_frame_v1 *frame,
                     uint32_t reason) {
  (void)ctx, (void)frame;
  fprintf(stderr, "wlshot: capture failed (%u)\n", reason);
  frame_state = -1;
}
static const struct ext_image_copy_capture_frame_v1_listener FRAME = {
    f_transform, f_damage, f_time, f_ready, f_failed};

int main(int argc, char **argv) {
  if (argc < 2) {
    fprintf(stderr, "usage: wlshot OUT.ppm [OUTPUT]\n");
    return 2;
  }

  struct wl_display *dpy = wl_display_connect(NULL);
  if (!dpy) {
    fprintf(stderr, "wlshot: no Wayland compositor\n");
    return 1;
  }

  struct wl_registry *registry = wl_display_get_registry(dpy);
  wl_registry_add_listener(registry, &REGISTRY, NULL);
  wl_display_roundtrip(dpy);
  wl_display_roundtrip(dpy);

  if (!shm || !sources || !copier || !out_count) {
    fprintf(stderr, "wlshot: no ext-image-copy-capture here\n");
    return 1;
  }

  struct wl_output *out = outs[0].o;
  for (int i = 0; argc > 2 && i < out_count; i++) {
    if (strcmp(outs[i].name, argv[2]) == 0) {
      out = outs[i].o;
    }
  }

  struct ext_image_capture_source_v1 *src =
      ext_output_image_capture_source_manager_v1_create_source(sources, out);
  struct ext_image_copy_capture_session_v1 *session =
      ext_image_copy_capture_manager_v1_create_session(copier, src, 0);

  ext_image_copy_capture_session_v1_add_listener(session, &SESSION, NULL);
  while (!session_done && frame_state == 0 && wl_display_dispatch(dpy) >= 0) {
  }

  if (format == UINT32_MAX || !width) {
    fprintf(stderr, "wlshot: no 8-bit RGB shm format offered\n");
    return 1;
  }

  /* BGR888 is R, G, B bytes in memory (river offers only that) */
  size_t bpp = format == WL_SHM_FORMAT_BGR888 ? 3 : 4;
  size_t stride = width * bpp;
  size_t size = stride * height;
  int fd = memfd_create("wlshot", MFD_CLOEXEC);

  if (fd < 0 || ftruncate(fd, (off_t)size) != 0) {
    return 1;
  }

  uint8_t *px = mmap(NULL, size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
  struct wl_shm_pool *pool = wl_shm_create_pool(shm, fd, (int32_t)size);
  struct wl_buffer *buf = wl_shm_pool_create_buffer(
      pool, 0, (int32_t)width, (int32_t)height, (int32_t)stride, format);
  struct ext_image_copy_capture_frame_v1 *frame =
      ext_image_copy_capture_session_v1_create_frame(session);

  ext_image_copy_capture_frame_v1_add_listener(frame, &FRAME, NULL);
  ext_image_copy_capture_frame_v1_attach_buffer(frame, buf);
  ext_image_copy_capture_frame_v1_damage_buffer(frame, 0, 0, (int32_t)width,
                                                (int32_t)height);
  ext_image_copy_capture_frame_v1_capture(frame);

  while (frame_state == 0 && wl_display_dispatch(dpy) >= 0) {
  }

  if (frame_state != 1) {
    return 1;
  }

  FILE *file = fopen(argv[1], "wb");
  if (!file) {
    perror(argv[1]);
    return 1;
  }

  fprintf(file, "P6\n%u %u\n255\n", width, height);
  if (bpp == 3) {
    fwrite(px, 1, size, file);
  }

  for (size_t i = 0; bpp == 4 && i < (size_t)width * height; i++) {
    uint32_t pixel = ((uint32_t *)px)[i]; /* little-endian xRGB (or xBGR) */
    int bgr =
        format == WL_SHM_FORMAT_XBGR8888 || format == WL_SHM_FORMAT_ABGR8888;
    unsigned char rgb[3] = {(unsigned char)(bgr ? pixel : pixel >> 16),
                            (unsigned char)(pixel >> 8),
                            (unsigned char)(bgr ? pixel >> 16 : pixel)};

    fwrite(rgb, 1, 3, file);
  }

  fclose(file);
  return 0;
}
