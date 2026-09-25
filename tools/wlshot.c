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

static void o_geometry(void *d, struct wl_output *o, int32_t x, int32_t y,
                       int32_t pw, int32_t ph, int32_t sp, const char *make,
                       const char *model, int32_t tr) {
  (void)d, (void)o, (void)x, (void)y, (void)pw, (void)ph, (void)sp;
  (void)make, (void)model, (void)tr;
}
static void o_mode(void *d, struct wl_output *o, uint32_t f, int32_t w,
                   int32_t h, int32_t r) {
  (void)d, (void)o, (void)f, (void)w, (void)h, (void)r;
}
static void o_done(void *d, struct wl_output *o) { (void)d, (void)o; }
static void o_scale(void *d, struct wl_output *o, int32_t s) {
  (void)d, (void)o, (void)s;
}
static void o_name(void *d, struct wl_output *o, const char *name) {
  (void)o;
  snprintf(outs[(intptr_t)d].name, sizeof outs[0].name, "%s", name);
}
static void o_description(void *d, struct wl_output *o, const char *s) {
  (void)d, (void)o, (void)s;
}
static const struct wl_output_listener OUTPUT = {
    o_geometry, o_mode, o_done, o_scale, o_name, o_description};

static void global(void *d, struct wl_registry *r, uint32_t name,
                   const char *iface, uint32_t version) {
  (void)d;
  if (strcmp(iface, wl_shm_interface.name) == 0) {
    shm = wl_registry_bind(r, name, &wl_shm_interface, 1);
  } else if (strcmp(iface, wl_output_interface.name) == 0 && version >= 4 &&
             out_count < MAX_OUTPUTS) {
    outs[out_count].o = wl_registry_bind(r, name, &wl_output_interface, 4);
    wl_output_add_listener(outs[out_count].o, &OUTPUT,
                           (void *)(intptr_t)out_count);
    out_count++;
  } else if (strcmp(iface,
                    ext_output_image_capture_source_manager_v1_interface.name) ==
             0) {
    sources = wl_registry_bind(
        r, name, &ext_output_image_capture_source_manager_v1_interface, 1);
  } else if (strcmp(iface, ext_image_copy_capture_manager_v1_interface.name) ==
             0) {
    copier = wl_registry_bind(r, name,
                              &ext_image_copy_capture_manager_v1_interface, 1);
  }
}
static void global_remove(void *d, struct wl_registry *r, uint32_t name) {
  (void)d, (void)r, (void)name;
}
static const struct wl_registry_listener REGISTRY = {global, global_remove};

static void s_size(void *d, struct ext_image_copy_capture_session_v1 *s,
                   uint32_t w, uint32_t h) {
  (void)d, (void)s;
  width = w, height = h;
}
static void s_shm(void *d, struct ext_image_copy_capture_session_v1 *s,
                  uint32_t f) {
  (void)d, (void)s;
  if (getenv("WLSHOT_DEBUG")) {
    fprintf(stderr, "wlshot: shm format 0x%08x\n", f);
  }
  if (f == WL_SHM_FORMAT_XRGB8888 || f == WL_SHM_FORMAT_ARGB8888 ||
      ((f == WL_SHM_FORMAT_XBGR8888 || f == WL_SHM_FORMAT_ABGR8888 ||
        f == WL_SHM_FORMAT_BGR888) &&
       format == UINT32_MAX)) {
    format = f;
  }
}
static void s_dev(void *d, struct ext_image_copy_capture_session_v1 *s,
                  struct wl_array *a) {
  (void)d, (void)s, (void)a;
}
static void s_dmabuf(void *d, struct ext_image_copy_capture_session_v1 *s,
                     uint32_t f, struct wl_array *a) {
  (void)d, (void)s, (void)f, (void)a;
}
static void s_done(void *d, struct ext_image_copy_capture_session_v1 *s) {
  (void)d, (void)s;
  session_done = 1;
}
static void s_stopped(void *d, struct ext_image_copy_capture_session_v1 *s) {
  (void)d, (void)s;
  frame_state = -1;
}
static const struct ext_image_copy_capture_session_v1_listener SESSION = {
    s_size, s_shm, s_dev, s_dmabuf, s_done, s_stopped};

static void f_transform(void *d, struct ext_image_copy_capture_frame_v1 *f,
                        uint32_t t) {
  (void)d, (void)f, (void)t;
}
static void f_damage(void *d, struct ext_image_copy_capture_frame_v1 *f,
                     int32_t x, int32_t y, int32_t w, int32_t h) {
  (void)d, (void)f, (void)x, (void)y, (void)w, (void)h;
}
static void f_time(void *d, struct ext_image_copy_capture_frame_v1 *f,
                   uint32_t hi, uint32_t lo, uint32_t ns) {
  (void)d, (void)f, (void)hi, (void)lo, (void)ns;
}
static void f_ready(void *d, struct ext_image_copy_capture_frame_v1 *f) {
  (void)d, (void)f;
  frame_state = 1;
}
static void f_failed(void *d, struct ext_image_copy_capture_frame_v1 *f,
                     uint32_t reason) {
  (void)d, (void)f;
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
  struct wl_registry *reg = wl_display_get_registry(dpy);
  wl_registry_add_listener(reg, &REGISTRY, NULL);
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
  size_t stride = width * bpp, size = stride * height;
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
  FILE *f = fopen(argv[1], "wb");
  if (!f) {
    perror(argv[1]);
    return 1;
  }
  fprintf(f, "P6\n%u %u\n255\n", width, height);
  if (bpp == 3) {
    fwrite(px, 1, size, f);
  }
  for (size_t i = 0; bpp == 4 && i < (size_t)width * height; i++) {
    uint32_t p = ((uint32_t *)px)[i]; /* little-endian xRGB (or xBGR) */
    int bgr = format == WL_SHM_FORMAT_XBGR8888 ||
              format == WL_SHM_FORMAT_ABGR8888;
    unsigned char rgb[3] = {(unsigned char)(bgr ? p : p >> 16),
                            (unsigned char)(p >> 8),
                            (unsigned char)(bgr ? p >> 16 : p)};
    fwrite(rgb, 1, 3, f);
  }
  fclose(f);
  return 0;
}
