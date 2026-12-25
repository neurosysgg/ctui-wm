/* memfd_create(), explicit_bzero(): not C11 */
#define _GNU_SOURCE

#include "lock.h"

#include "lockauth.h"
#include "lockview.h"
#include "raster.h"

#include "ext-session-lock-v1-client-protocol.h"
#include "fractional-scale-v1-client-protocol.h"
#include "viewporter-client-protocol.h"
#include "xdg-shell-client-protocol.h"

#include "ctui.h"

#include <errno.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <time.h>
#include <unistd.h>
#include <wayland-client.h>
#include <xkbcommon/xkbcommon.h>

typedef struct {
  struct wl_buffer *buffer;
  uint32_t *pixels;
  size_t size;
  int width, height; /* pixels */
  int busy;          /* the compositor holds it */
  CTUI_CELL *shown;  /* the frame its pixels hold, rows x cols */
  int rows, cols;
} BUF;

typedef struct LOCK LOCK;
typedef struct SURF SURF;

typedef struct OUT {
  LOCK *lk;
  struct wl_output *output;
  uint32_t global;
  char name[64];
  int scale; /* wl_output's integer scale */
  int done;  /* its first burst of properties is in */
  SURF *surf;
  struct OUT *next;
} OUT;

struct SURF {
  LOCK *lk;
  OUT *out; /* a lock surface's output; NULL for the preview */
  struct wl_surface *surface;
  struct xdg_surface *xdg;
  struct xdg_toplevel *toplevel;
  struct ext_session_lock_surface_v1 *lock_surface;
  struct wp_viewport *viewport;
  struct wp_fractional_scale_v1 *fractional;
  int width, height; /* logical, from the last configure */
  int scale120;      /* the output's scale x 120 */
  int configured, frame_pending, dirty;
  BUF bufs[2];
  CTUI_WM_RASTER *raster;
  int raster_scale120;
  CTUI_COMPOSITOR *comp;
  CTUI_SCREEN *screen;
  CTUI_WIDGET widget;
  CTUI_WM_LOCKVIEW *view; /* the shared one with the field, or own */
  CTUI_WM_LOCKVIEW own;
  SURF *next;
};

struct LOCK {
  const CTUI_WM_CONFIG *cfg;
  int preview, running;
  struct wl_display *display;
  struct wl_registry *registry;
  struct wl_compositor *compositor;
  struct wl_shm *shm;
  struct wl_seat *seat;
  struct wl_keyboard *keyboard;
  struct xdg_wm_base *wm_base;
  struct wp_fractional_scale_manager_v1 *fractional;
  struct wp_viewporter *viewporter;
  struct ext_session_lock_manager_v1 *lock_manager;
  struct ext_session_lock_v1 *lock;
  int locked;   /* the compositor said so */
  int finished; /* the compositor ended the lock (or refused it) */
  int ready_fd; /* written to and closed once locked; -1 = none */
  OUT *outputs;
  struct xkb_context *xkb;
  struct xkb_keymap *keymap;
  struct xkb_state *state;
  int repeat_rate, repeat_delay; /* keys/s, ms */
  uint32_t repeat_key;           /* 0 = none */
  long repeat_at;
  CTUI_WM_PALETTE pal;
  char family[256];
  double points;
  CTUI_WM_LOCKVIEW view; /* the primary's: what's typed lives here */
  SURF *surfaces;
  const char *service;
  CTUI_WM_LOCKAUTH auth; /* pid -1: nothing checks (a preview without PAM) */
  int unlocked;
};

static long now_ms(void) {
  struct timespec now;
  clock_gettime(CLOCK_MONOTONIC, &now);
  return now.tv_sec * 1000 + now.tv_nsec / 1000000;
}

static void dirty_all(LOCK *lock) {
  for (SURF *surface = lock->surfaces; surface; surface = surface->next) {
    surface->dirty = 1;
  }
}

/* --- buffers --- */

static void buffer_release(void *data, struct wl_buffer *buffer) {
  (void)buffer;
  ((BUF *)data)->busy = 0;
}

static const struct wl_buffer_listener BUFFER_LISTENER = {.release =
                                                              buffer_release};

static void buf_free(BUF *buf) {
  if (buf->buffer) {
    wl_buffer_destroy(buf->buffer);
  }

  if (buf->pixels) {
    munmap(buf->pixels, buf->size);
  }

  free(buf->shown);
  *buf = (BUF){0};
}

static int buf_make(LOCK *lock, BUF *buf, int width, int height) {
  buf_free(buf);
  int stride = width * 4;
  size_t size = (size_t)stride * (size_t)height;
  int fd = memfd_create("ctui-wm-lock", MFD_CLOEXEC);

  if (fd < 0 || ftruncate(fd, (off_t)size) != 0) {
    ctui_logf(E_ERR, "[CTUI_WM:LOCK] - no buffer: %s\n", strerror(errno));
    if (fd >= 0) {
      close(fd);
    }

    return -1;
  }

  buf->pixels = mmap(NULL, size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
  if (buf->pixels == MAP_FAILED) {
    buf->pixels = NULL;
    close(fd);
    return -1;
  }

  struct wl_shm_pool *pool = wl_shm_create_pool(lock->shm, fd, (int32_t)size);
  buf->buffer = wl_shm_pool_create_buffer(pool, 0, width, height, stride,
                                          WL_SHM_FORMAT_XRGB8888);
  wl_shm_pool_destroy(pool);
  close(fd);
  wl_buffer_add_listener(buf->buffer, &BUFFER_LISTENER, buf);
  buf->size = size;
  buf->width = width;
  buf->height = height;

  return 0;
}

/* --- drawing a surface --- */

static void frame_done(void *data, struct wl_callback *callback,
                       uint32_t time) {
  (void)time;
  ((SURF *)data)->frame_pending = 0;
  wl_callback_destroy(callback);
}

static const struct wl_callback_listener FRAME_LISTENER = {.done = frame_done};

/* the font at this scale, and the cell grid that fits: 0, or -1 */
static int surf_layout(SURF *surface, int px_w, int px_h) {
  LOCK *lock = surface->lk;
  if (!surface->raster || surface->raster_scale120 != surface->scale120) {
    ctui_wm_raster_free(surface->raster);
    surface->raster = ctui_wm_raster_open(lock->family[0] ? lock->family : NULL,
                                          lock->points * 96.0 / 72.0 *
                                              surface->scale120 / 120.0);
    surface->raster_scale120 = surface->scale120;

    if (!surface->raster) {
      return -1;
    }
  }

  int cell_w;
  int cell_h;
  ctui_wm_raster_cell(surface->raster, &cell_w, &cell_h);

  int cols = px_w / cell_w > 0 ? px_w / cell_w : 1;
  int rows = px_h / cell_h > 0 ? px_h / cell_h : 1;

  if (!surface->comp) {
    surface->comp = ctui_compositor_create(rows, cols);
    surface->screen = ctui_screen_create(rows, cols);
  }

  else if (surface->screen->rows != rows || surface->screen->cols != cols) {
    ctui_compositor_resize(surface->comp, rows, cols);
    ctui_screen_resize(surface->screen, rows, cols);
  }

  surface->widget.w = cols;
  surface->widget.h = rows;
  ctui_widget_init(&surface->widget, surface->comp);

  return 0;
}

static void surf_draw(SURF *surface) {
  LOCK *lock = surface->lk;
  if (!surface->configured || !surface->dirty || surface->frame_pending ||
      !surface->width) {
    return;
  }

  int px_w = (surface->width * surface->scale120 + 60) / 120;
  int px_h = (surface->height * surface->scale120 + 60) / 120;
  BUF *buf = !surface->bufs[0].busy   ? &surface->bufs[0]
             : !surface->bufs[1].busy ? &surface->bufs[1]
                                      : NULL;

  if (!buf || surf_layout(surface, px_w, px_h) != 0) {
    return;
  }

  if ((buf->width != px_w || buf->height != px_h) &&
      buf_make(lock, buf, px_w, px_h) != 0) {
    return;
  }

  int rows = surface->screen->rows;
  int cols = surface->screen->cols;
  int cell_w;
  int cell_h;
  ctui_wm_raster_cell(surface->raster, &cell_w, &cell_h);

  if (!buf->shown || buf->rows != rows || buf->cols != cols) {
    /* a new grid: margins in the background, every cell drawn */
    free(buf->shown);
    buf->shown = malloc((size_t)rows * (size_t)cols * sizeof *buf->shown);

    if (!buf->shown) {
      return;
    }

    memset(buf->shown, 0xff, (size_t)rows * (size_t)cols * sizeof *buf->shown);
    buf->rows = rows;
    buf->cols = cols;
    ctui_wm_raster_fill(buf->pixels, px_w, px_w, px_h, 0, 0, px_w, px_h,
                        lock->pal.bg);
  }

  ctui_compositor_clear(surface->comp);
  ctui_widget_dispatch_render(&surface->widget, surface->comp);
  ctui_compositor_blit(surface->comp, surface->screen);
  ctui_wm_raster_draw(surface->raster, surface->screen, buf->shown, &lock->pal,
                      buf->pixels, px_w, px_w, px_h, (px_w - cols * cell_w) / 2,
                      (px_h - rows * cell_h) / 2);

  wl_surface_attach(surface->surface, buf->buffer, 0, 0);
  wl_surface_damage_buffer(surface->surface, 0, 0, px_w, px_h);

  if (surface->viewport) {
    wp_viewport_set_destination(surface->viewport, surface->width,
                                surface->height);
  }

  else {
    wl_surface_set_buffer_scale(surface->surface, surface->scale120 / 120);
  }

  struct wl_callback *callback = wl_surface_frame(surface->surface);
  wl_callback_add_listener(callback, &FRAME_LISTENER, surface);
  wl_surface_commit(surface->surface);
  buf->busy = 1;
  surface->frame_pending = 1;
  surface->dirty = 0;
}

/* --- scale --- */

static void preferred_scale(void *data,
                            struct wp_fractional_scale_v1 *fractional_scale,
                            uint32_t scale) {
  (void)fractional_scale;
  SURF *surface = data;

  if ((int)scale != surface->scale120) {
    surface->scale120 = (int)scale;
    surface->dirty = 1;
  }
}

static const struct wp_fractional_scale_v1_listener FRACTIONAL_LISTENER = {
    .preferred_scale = preferred_scale};

static void surface_enter(void *data, struct wl_surface *surface,
                          struct wl_output *output) {
  (void)data, (void)surface, (void)output;
}

static void surface_leave(void *data, struct wl_surface *surface,
                          struct wl_output *output) {
  (void)data, (void)surface, (void)output;
}

/* without fractional-scale: the integer scale (wl_compositor v6) */
static void surface_buffer_scale(void *data, struct wl_surface *wl_surf,
                                 int32_t factor) {
  (void)wl_surf;
  SURF *surface = data;

  if (!surface->fractional && factor > 0 && factor * 120 != surface->scale120) {
    surface->scale120 = factor * 120;
    surface->dirty = 1;
  }
}

static void surface_transform(void *data, struct wl_surface *surface,
                              uint32_t transform) {
  (void)data, (void)surface, (void)transform;
}

static const struct wl_surface_listener SURFACE_LISTENER = {
    .enter = surface_enter,
    .leave = surface_leave,
    .preferred_buffer_scale = surface_buffer_scale,
    .preferred_buffer_transform = surface_transform};

/* a surface with its scale objects, not yet its role; it shows the
 * field until set_views() says otherwise */
static SURF *surf_new(LOCK *lock) {
  SURF *surface = calloc(1, sizeof *surface);
  if (!surface) {
    return NULL;
  }

  surface->lk = lock;
  surface->view = &lock->view;
  surface->own = ctui_wm_lockview_make(0);
  surface->own.clock_format = lock->view.clock_format;
  surface->own.date_format = lock->view.date_format;
  ctui_wm_lockview_tick(&surface->own, time(NULL));
  surface->scale120 = 120;
  surface->widget = ctui_widget_make(0, 0, 1, 1, surface->view,
                                     ctui_wm_lockview_render, NULL);
  surface->surface = wl_compositor_create_surface(lock->compositor);
  wl_surface_add_listener(surface->surface, &SURFACE_LISTENER, surface);

  if (lock->fractional && lock->viewporter) {
    surface->fractional = wp_fractional_scale_manager_v1_get_fractional_scale(
        lock->fractional, surface->surface);
    wp_fractional_scale_v1_add_listener(surface->fractional,
                                        &FRACTIONAL_LISTENER, surface);
    surface->viewport =
        wp_viewporter_get_viewport(lock->viewporter, surface->surface);
  }

  surface->next = lock->surfaces;
  lock->surfaces = surface;
  return surface;
}

static void surf_free(SURF *surface) {
  buf_free(&surface->bufs[0]);
  buf_free(&surface->bufs[1]);

  if (surface->lock_surface) {
    ext_session_lock_surface_v1_destroy(surface->lock_surface);
  }

  if (surface->toplevel) {
    xdg_toplevel_destroy(surface->toplevel);
  }

  if (surface->xdg) {
    xdg_surface_destroy(surface->xdg);
  }

  if (surface->viewport) {
    wp_viewport_destroy(surface->viewport);
  }

  if (surface->fractional) {
    wp_fractional_scale_v1_destroy(surface->fractional);
  }

  wl_surface_destroy(surface->surface);
  ctui_wm_raster_free(surface->raster);

  if (surface->comp) {
    ctui_compositor_free(surface->comp);
    ctui_screen_free(surface->screen);
  }

  free(surface);
}

/* --- the preview window --- */

static void xdg_configure(void *data, struct xdg_surface *xdg,
                          uint32_t serial) {
  SURF *surface = data;
  xdg_surface_ack_configure(xdg, serial);
  surface->configured = 1;
  surface->dirty = 1;
}

static const struct xdg_surface_listener XDG_SURFACE_LISTENER = {
    .configure = xdg_configure};

static void toplevel_configure(void *data, struct xdg_toplevel *xdg_top,
                               int32_t w, int32_t h, struct wl_array *states) {
  (void)xdg_top, (void)states;
  SURF *surface = data;

  surface->width = w > 0 ? w : surface->width ? surface->width : 960;
  surface->height = h > 0 ? h : surface->height ? surface->height : 600;
}

static void toplevel_close(void *data, struct xdg_toplevel *xdg_top) {
  (void)xdg_top;
  ((SURF *)data)->lk->running = 0;
}

static void toplevel_bounds(void *data, struct xdg_toplevel *xdg_top, int32_t w,
                            int32_t h) {
  (void)data, (void)xdg_top, (void)w, (void)h;
}

static void toplevel_caps(void *data, struct xdg_toplevel *xdg_top,
                          struct wl_array *caps) {
  (void)data, (void)xdg_top, (void)caps;
}

static const struct xdg_toplevel_listener TOPLEVEL_LISTENER = {
    .configure = toplevel_configure,
    .close = toplevel_close,
    .configure_bounds = toplevel_bounds,
    .wm_capabilities = toplevel_caps};

static void wm_ping(void *data, struct xdg_wm_base *base, uint32_t serial) {
  (void)data;
  xdg_wm_base_pong(base, serial);
}

static const struct xdg_wm_base_listener WM_BASE_LISTENER = {.ping = wm_ping};

static int preview_open(LOCK *lock) {
  if (!lock->wm_base) {
    ctui_log(E_ERR, "[CTUI_WM:LOCK] - the compositor has no xdg-shell\n");
    return -1;
  }

  SURF *surface = surf_new(lock);
  if (!surface) {
    return -1;
  }

  surface->xdg = xdg_wm_base_get_xdg_surface(lock->wm_base, surface->surface);
  xdg_surface_add_listener(surface->xdg, &XDG_SURFACE_LISTENER, surface);
  surface->toplevel = xdg_surface_get_toplevel(surface->xdg);
  xdg_toplevel_add_listener(surface->toplevel, &TOPLEVEL_LISTENER, surface);
  xdg_toplevel_set_title(surface->toplevel, "ctui-wm lock (preview)");
  xdg_toplevel_set_app_id(surface->toplevel, "ctui-wm-lock");
  wl_surface_commit(surface->surface);

  return 0;
}

/* --- the lock --- */

/* the field shows on the "screen" output, or everywhere when that's
 * unset or not plugged in (what's typed goes to it either way) */
static void set_views(LOCK *lock) {
  const char *screen = lock->cfg->lock.screen;
  int present = 0;

  for (OUT *out = lock->outputs; out && screen; out = out->next) {
    present |= out->surf && strcmp(out->name, screen) == 0;
  }

  for (SURF *surface = lock->surfaces; surface; surface = surface->next) {
    int field =
        !surface->out || !present || strcmp(surface->out->name, screen) == 0;
    CTUI_WM_LOCKVIEW *view = field ? &lock->view : &surface->own;

    if (surface->view != view) {
      surface->view = view;
      surface->widget.widget_data = view;
      surface->dirty = 1;
    }
  }
}

static void
lock_surface_configure(void *data,
                       struct ext_session_lock_surface_v1 *lock_surf,
                       uint32_t serial, uint32_t w, uint32_t h) {
  SURF *surface = data;
  ext_session_lock_surface_v1_ack_configure(lock_surf, serial);
  surface->width = (int)w;
  surface->height = (int)h;
  surface->configured = 1;
  surface->dirty = 1;
}

static const struct ext_session_lock_surface_v1_listener LOCK_SURFACE_LISTENER =
    {.configure = lock_surface_configure};

static void cover(LOCK *lock, OUT *out) {
  if (!lock->lock || out->surf || lock->finished) {
    return;
  }

  SURF *surface = surf_new(lock);
  if (!surface) {
    return;
  }

  surface->out = out;
  surface->scale120 = (out->scale > 0 ? out->scale : 1) * 120;
  surface->lock_surface = ext_session_lock_v1_get_lock_surface(
      lock->lock, surface->surface, out->output);
  ext_session_lock_surface_v1_add_listener(surface->lock_surface,
                                           &LOCK_SURFACE_LISTENER, surface);
  out->surf = surface;
  set_views(lock);
  ctui_logf(E_INF, "[CTUI_WM:LOCK] - covering %s @ tick %d\n",
            out->name[0] ? out->name : "?", ctui_tick_advance());
}

static void uncover(LOCK *lock, OUT *out) {
  if (!out->surf) {
    return;
  }

  for (SURF **link = &lock->surfaces; *link; link = &(*link)->next) {
    if (*link == out->surf) {
      *link = out->surf->next;
      break;
    }
  }

  surf_free(out->surf);
  out->surf = NULL;
  set_views(lock);
}

static void locked(void *data, struct ext_session_lock_v1 *session_lock) {
  (void)session_lock;
  LOCK *lock = data;

  lock->locked = 1;
  ctui_logf(E_INF, "[CTUI_WM:LOCK] - locked @ tick %d\n", ctui_tick_advance());

  if (lock->ready_fd >= 0) {
    if (write(lock->ready_fd, "\n", 1) < 0) {
      ctui_logf(E_WRN, "[CTUI_WM:LOCK] - ready fd: %s\n", strerror(errno));
    }

    close(lock->ready_fd);
    lock->ready_fd = -1;
  }
}

static void finished(void *data, struct ext_session_lock_v1 *session_lock) {
  (void)session_lock;
  LOCK *lock = data;

  lock->finished = 1;
  lock->running = 0;
  ctui_logf(E_ERR, "[CTUI_WM:LOCK] - %s @ tick %d\n",
            lock->locked ? "the compositor ended the lock"
                         : "the compositor won't lock (another locker?)",
            ctui_tick_advance());
}

static const struct ext_session_lock_v1_listener LOCK_LISTENER = {
    .locked = locked, .finished = finished};

static void out_geometry(void *data, struct wl_output *output, int32_t x,
                         int32_t y, int32_t phys_w, int32_t phys_h, int32_t sub,
                         const char *make, const char *model,
                         int32_t transform) {
  (void)data, (void)output, (void)x, (void)y, (void)phys_w, (void)phys_h,
      (void)sub;
  (void)make, (void)model, (void)transform;
}

static void out_mode(void *data, struct wl_output *output, uint32_t flags,
                     int32_t w, int32_t h, int32_t refresh) {
  (void)data, (void)output, (void)flags, (void)w, (void)h, (void)refresh;
}

static void out_done(void *data, struct wl_output *wl_output) {
  (void)wl_output;
  OUT *out = data;

  out->done = 1;
  cover(out->lk, out);
}

static void out_scale(void *data, struct wl_output *wl_output, int32_t factor) {
  (void)wl_output;
  ((OUT *)data)->scale = factor;
}

static void out_name(void *data, struct wl_output *wl_output,
                     const char *name) {
  (void)wl_output;
  snprintf(((OUT *)data)->name, sizeof((OUT *)data)->name, "%s", name);
}

static void out_description(void *data, struct wl_output *wl_output,
                            const char *desc) {
  (void)data, (void)wl_output, (void)desc;
}

static const struct wl_output_listener OUTPUT_LISTENER = {
    .geometry = out_geometry,
    .mode = out_mode,
    .done = out_done,
    .scale = out_scale,
    .name = out_name,
    .description = out_description};

/* --- the keyboard --- */

static void keys_state_changed(LOCK *lock) {
  int caps = xkb_state_mod_name_is_active(lock->state, XKB_MOD_NAME_CAPS,
                                          XKB_STATE_MODS_LOCKED) > 0;
  xkb_layout_index_t idx =
      xkb_state_serialize_layout(lock->state, XKB_STATE_LAYOUT_EFFECTIVE);
  const char *name = xkb_keymap_layout_get_name(lock->keymap, idx);

  /* one layout only: nothing worth showing */
  if (xkb_keymap_num_layouts(lock->keymap) < 2) {
    name = NULL;
  }

  if (caps != lock->view.caps || strcmp(name ? name : "", lock->view.layout)) {
    lock->view.caps = caps;
    snprintf(lock->view.layout, sizeof lock->view.layout, "%s",
             name ? name : "");
    dirty_all(lock);
  }
}

/* the checker died: a new one, and this attempt counts as failed */
static void checker_lost(LOCK *lock) {
  ctui_wm_lockauth_stop(&lock->auth);
  ctui_wm_lockauth_start(&lock->auth, lock->service, NULL);
  ctui_wm_lockview_result(&lock->view, 0,
                          "the password check failed, try again");
}

static void submit(LOCK *lock) {
  if (lock->auth.pid < 0) {
    ctui_wm_lockview_result(&lock->view, 0,
                            "preview: nothing is checked without PAM");
  }

  else if (ctui_wm_lockauth_send(&lock->auth, lock->view.input) != 0) {
    checker_lost(lock);
  }
}

/* the checker answered */
static void answered(LOCK *lock) {
  int ok = 0;
  char msg[256];

  if (ctui_wm_lockauth_read(&lock->auth, &ok, msg, sizeof msg) < 0) {
    checker_lost(lock);
  }

  else {
    ctui_wm_lockview_result(&lock->view, ok, msg);
    lock->unlocked = ok;
  }

  dirty_all(lock);
}

static void key_press(LOCK *lock, uint32_t key) {
  xkb_keysym_t sym = xkb_state_key_get_one_sym(lock->state, key);
  CTUI_KEYPRESS_EVENT_DATA keypress = {.type = CTUI_KEY_CHAR};

  if (sym == XKB_KEY_Return || sym == XKB_KEY_KP_Enter) {
    keypress.type = CTUI_KEY_ENTER;
  }

  else if (sym == XKB_KEY_Escape) {
    keypress.type = CTUI_KEY_ESC;
    if (lock->preview && !lock->view.input[0]) {
      lock->running = 0;
      return;
    }
  }

  else if (sym == XKB_KEY_BackSpace) {
    keypress.ch = 0x7f;
  }

  else if (!(keypress.ch = xkb_state_key_get_utf32(lock->state, key))) {
    return;
  }

  if (xkb_state_mod_name_is_active(lock->state, XKB_MOD_NAME_CTRL,
                                   XKB_STATE_MODS_EFFECTIVE) > 0) {
    keypress.mods |= CTUI_MOD_CTRL;
  }

  if (xkb_state_mod_name_is_active(lock->state, XKB_MOD_NAME_ALT,
                                   XKB_STATE_MODS_EFFECTIVE) > 0) {
    keypress.mods |= CTUI_MOD_ALT;
  }

  int res = ctui_wm_lockview_key(&lock->view, &keypress);
  explicit_bzero(&keypress, sizeof keypress);

  if (res & CTUI_WM_LOCKVIEW_SUBMIT) {
    submit(lock);
  }

  if (res) {
    dirty_all(lock);
  }
}

static void kb_keymap(void *data, struct wl_keyboard *kb, uint32_t format,
                      int32_t fd, uint32_t size) {
  (void)kb;
  LOCK *lock = data;

  if (format != WL_KEYBOARD_KEYMAP_FORMAT_XKB_V1) {
    close(fd);
    return;
  }

  char *map = mmap(NULL, size, PROT_READ, MAP_PRIVATE, fd, 0);
  close(fd);

  if (map == MAP_FAILED) {
    return;
  }

  struct xkb_keymap *keymap = xkb_keymap_new_from_string(
      lock->xkb, map, XKB_KEYMAP_FORMAT_TEXT_V1, XKB_KEYMAP_COMPILE_NO_FLAGS);
  munmap(map, size);

  if (!keymap) {
    ctui_log(E_ERR, "[CTUI_WM:LOCK] - the keymap doesn't compile\n");
    return;
  }

  xkb_state_unref(lock->state);
  xkb_keymap_unref(lock->keymap);
  lock->keymap = keymap;
  lock->state = xkb_state_new(keymap);
  keys_state_changed(lock);
}

static void kb_enter(void *data, struct wl_keyboard *kb, uint32_t serial,
                     struct wl_surface *surface, struct wl_array *keys) {
  (void)data, (void)kb, (void)serial, (void)surface, (void)keys;
}

static void kb_leave(void *data, struct wl_keyboard *kb, uint32_t serial,
                     struct wl_surface *surface) {
  (void)kb, (void)serial, (void)surface;
  ((LOCK *)data)->repeat_key = 0;
}

static void kb_key(void *data, struct wl_keyboard *kb, uint32_t serial,
                   uint32_t time, uint32_t key, uint32_t state) {
  (void)kb, (void)serial, (void)time;
  LOCK *lock = data;

  if (!lock->state) {
    return;
  }

  key += 8; /* evdev -> xkb */
  if (state != WL_KEYBOARD_KEY_STATE_PRESSED) {
    if (key == lock->repeat_key) {
      lock->repeat_key = 0;
    }

    return;
  }

  key_press(lock, key);
  if (lock->repeat_rate > 0 && xkb_keymap_key_repeats(lock->keymap, key)) {
    lock->repeat_key = key;
    lock->repeat_at = now_ms() + lock->repeat_delay;
  }
}

static void kb_modifiers(void *data, struct wl_keyboard *kb, uint32_t serial,
                         uint32_t depressed, uint32_t latched, uint32_t locked,
                         uint32_t group) {
  (void)kb, (void)serial;
  LOCK *lock = data;

  if (lock->state) {
    xkb_state_update_mask(lock->state, depressed, latched, locked, 0, 0, group);
    keys_state_changed(lock);
  }
}

static void kb_repeat(void *data, struct wl_keyboard *kb, int32_t rate,
                      int32_t delay) {
  (void)kb;
  LOCK *lock = data;

  lock->repeat_rate = rate;
  lock->repeat_delay = delay;
}

static const struct wl_keyboard_listener KEYBOARD_LISTENER = {
    .keymap = kb_keymap,
    .enter = kb_enter,
    .leave = kb_leave,
    .key = kb_key,
    .modifiers = kb_modifiers,
    .repeat_info = kb_repeat};

static void seat_caps(void *data, struct wl_seat *seat, uint32_t caps) {
  LOCK *lock = data;
  if ((caps & WL_SEAT_CAPABILITY_KEYBOARD) && !lock->keyboard) {
    lock->keyboard = wl_seat_get_keyboard(seat);
    wl_keyboard_add_listener(lock->keyboard, &KEYBOARD_LISTENER, lock);
  }

  else if (!(caps & WL_SEAT_CAPABILITY_KEYBOARD) && lock->keyboard) {
    wl_keyboard_release(lock->keyboard);
    lock->keyboard = NULL;
    lock->repeat_key = 0;
  }
}

static void seat_name(void *data, struct wl_seat *seat, const char *name) {
  (void)data, (void)seat, (void)name;
}

static const struct wl_seat_listener SEAT_LISTENER = {.capabilities = seat_caps,
                                                      .name = seat_name};

/* --- globals --- */

static void global(void *data, struct wl_registry *registry, uint32_t name,
                   const char *iface, uint32_t version) {
  LOCK *lock = data;
  if (strcmp(iface, wl_compositor_interface.name) == 0) {
    lock->compositor = wl_registry_bind(
        registry, name, &wl_compositor_interface, version < 6 ? version : 6);
  }

  else if (strcmp(iface, wl_shm_interface.name) == 0) {
    lock->shm = wl_registry_bind(registry, name, &wl_shm_interface, 1);
  }

  else if (strcmp(iface, wl_seat_interface.name) == 0 && !lock->seat) {
    lock->seat = wl_registry_bind(registry, name, &wl_seat_interface,
                                  version < 5 ? version : 5);
    wl_seat_add_listener(lock->seat, &SEAT_LISTENER, lock);
  }

  else if (strcmp(iface, xdg_wm_base_interface.name) == 0) {
    lock->wm_base = wl_registry_bind(registry, name, &xdg_wm_base_interface, 1);
    xdg_wm_base_add_listener(lock->wm_base, &WM_BASE_LISTENER, lock);
  }

  else if (strcmp(iface, wp_fractional_scale_manager_v1_interface.name) == 0) {
    lock->fractional = wl_registry_bind(
        registry, name, &wp_fractional_scale_manager_v1_interface, 1);
  }

  else if (strcmp(iface, wp_viewporter_interface.name) == 0) {
    lock->viewporter =
        wl_registry_bind(registry, name, &wp_viewporter_interface, 1);
  }

  else if (strcmp(iface, ext_session_lock_manager_v1_interface.name) == 0) {
    lock->lock_manager = wl_registry_bind(
        registry, name, &ext_session_lock_manager_v1_interface, 1);
  }

  else if (strcmp(iface, wl_output_interface.name) == 0 && !lock->preview) {
    OUT *out = calloc(1, sizeof *out);
    if (!out) {
      return;
    }

    out->lk = lock;
    out->global = name;
    out->scale = 1;
    out->output = wl_registry_bind(registry, name, &wl_output_interface,
                                   version < 4 ? version : 4);
    wl_output_add_listener(out->output, &OUTPUT_LISTENER, out);
    out->next = lock->outputs;
    lock->outputs = out;
  }
}

static void global_remove(void *data, struct wl_registry *registry,
                          uint32_t name) {
  (void)registry;
  LOCK *lock = data;

  for (OUT **link = &lock->outputs; *link; link = &(*link)->next) {
    OUT *out = *link;
    if (out->global == name) {
      ctui_logf(E_INF, "[CTUI_WM:LOCK] - %s is gone @ tick %d\n",
                out->name[0] ? out->name : "an output", ctui_tick_advance());
      *link = out->next;
      uncover(lock, out);
      wl_output_release(out->output);
      free(out);

      return;
    }
  }
}

static const struct wl_registry_listener REGISTRY_LISTENER = {
    .global = global, .global_remove = global_remove};

/* --- running --- */

static void tick(LOCK *lock) {
  time_t now = time(NULL);
  int changed = ctui_wm_lockview_tick(&lock->view, now);

  for (SURF *surface = lock->surfaces; surface; surface = surface->next) {
    if (surface->view != &lock->view) {
      changed |= ctui_wm_lockview_tick(surface->view, now);
    }
  }

  if (changed) {
    dirty_all(lock);
  }
}

static int loop(LOCK *lock) {
  struct pollfd pfds[2] = {
      {.fd = wl_display_get_fd(lock->display), .events = POLLIN},
      {.fd = -1, .events = POLLIN}};
  struct pollfd *poll_fds = &pfds[0];

  /* a lock ends with the right password once the compositor has locked */
  while (lock->running &&
         !(lock->unlocked && (lock->preview || lock->locked))) {
    for (SURF *surface = lock->surfaces; surface; surface = surface->next) {
      surf_draw(surface);
    }

    while (wl_display_prepare_read(lock->display) != 0) {
      wl_display_dispatch_pending(lock->display);
    }

    if (wl_display_flush(lock->display) < 0 && errno != EAGAIN) {
      wl_display_cancel_read(lock->display);
      return -1;
    }

    struct timespec now;
    clock_gettime(CLOCK_REALTIME, &now);

    long timeout = 1000 - now.tv_nsec / 1000000; /* the next second */
    if (lock->repeat_key) {
      long due = lock->repeat_at - now_ms();
      timeout = due < timeout ? (due > 0 ? due : 0) : timeout;
    }

    pfds[1].fd = lock->auth.waiting ? lock->auth.fd : -1;
    pfds[1].revents = 0;

    if (poll(pfds, 2, (int)timeout) < 0 && errno != EINTR) {
      wl_display_cancel_read(lock->display);
      return -1;
    }

    if (poll_fds->revents & POLLIN) {
      if (wl_display_read_events(lock->display) != 0) {
        return -1;
      }
    }

    else {
      wl_display_cancel_read(lock->display);
    }

    if (poll_fds->revents & (POLLERR | POLLHUP) ||
        wl_display_dispatch_pending(lock->display) < 0) {
      return -1;
    }

    if (pfds[1].revents) {
      answered(lock);
    }

    if (lock->repeat_key && now_ms() >= lock->repeat_at) {
      key_press(lock, lock->repeat_key);
      lock->repeat_at = now_ms() + 1000 / lock->repeat_rate;
    }

    tick(lock);
  }

  return 0;
}

int ctui_wm_lock_main(const CTUI_WM_CONFIG *config, int preview, int ready_fd) {
  static LOCK lock; /* the lock's state, one a process, at a fixed place */
  /* what's typed stays out of swap */
  if (mlock(&lock, sizeof lock) != 0) {
    ctui_logf(E_WRN, "[CTUI_WM:LOCK] - mlock: %s\n", strerror(errno));
  }

  lock.cfg = config;
  lock.preview = preview;
  lock.ready_fd = ready_fd;
  lock.running = 1;
  lock.view = ctui_wm_lockview_make(1);
  lock.view.clock_format = config->lock.clock;
  lock.view.date_format = config->lock.date;
  ctui_wm_palette_default(&lock.pal);

  if (ctui_wm_palette_from_kitty(&lock.pal) != 0) {
    ctui_log(E_WRN, "[CTUI_WM:LOCK] - no widget kitty: default colours\n");
  }

  lock.points = 11;
  ctui_wm_raster_kitty_font(lock.family, sizeof lock.family, &lock.points);

  if (config->lock.font) {
    snprintf(lock.family, sizeof lock.family, "%s", config->lock.font);
  }

  if (config->lock.size > 0) {
    lock.points = config->lock.size;
  }

  lock.auth = (CTUI_WM_LOCKAUTH){.pid = -1, .fd = -1};
  lock.service =
      config->lock.pam_service ? config->lock.pam_service : "ctui-wm-lock";

  /* without its service PAM would deny every password: never lock then */
  if (!ctui_wm_lockauth_service_ok(lock.service)) {
    ctui_logf(E_ERR,
              "[CTUI_WM:LOCK] - no PAM service %s (sudo make install-pam)\n",
              lock.service);
    if (!preview) {
      fprintf(stderr,
              "ctui-wm lock: no PAM service %s, not locking "
              "(sudo make install-pam)\n",
              lock.service);
      return 2;
    }

    snprintf(lock.view.message, sizeof lock.view.message,
             "no PAM service %s: sudo make install-pam", lock.service);
  }

  else if (ctui_wm_lockauth_start(&lock.auth, lock.service, NULL) != 0) {
    /* forked before the Wayland connection, so the checker holds none */
    return 2;
  }

  int rc = 1;
  lock.xkb = xkb_context_new(XKB_CONTEXT_NO_FLAGS);
  lock.display = wl_display_connect(NULL);

  if (!lock.display || !lock.xkb) {
    ctui_log(E_ERR, "[CTUI_WM:LOCK] - no Wayland display\n");
    fprintf(stderr, "ctui-wm lock: no Wayland display\n");
    goto out;
  }

  lock.registry = wl_display_get_registry(lock.display);
  wl_registry_add_listener(lock.registry, &REGISTRY_LISTENER, &lock);
  wl_display_roundtrip(lock.display);

  if (!lock.compositor || !lock.shm) {
    ctui_log(E_ERR, "[CTUI_WM:LOCK] - no wl_compositor/wl_shm\n");
    goto out;
  }

  if (preview) {
    if (preview_open(&lock) != 0) {
      goto out;
    }
  }

  else {
    if (!lock.lock_manager) {
      ctui_log(E_ERR, "[CTUI_WM:LOCK] - the compositor has no "
                      "ext-session-lock-v1 (KWin: use its own locker)\n");
      fprintf(stderr, "ctui-wm lock: the compositor can't be locked by a "
                      "client (no ext-session-lock-v1)\n");
      goto out;
    }

    /* the outputs' names first (the field goes on "screen") */
    wl_display_roundtrip(lock.display);
    lock.lock = ext_session_lock_manager_v1_lock(lock.lock_manager);
    ext_session_lock_v1_add_listener(lock.lock, &LOCK_LISTENER, &lock);

    for (OUT *out = lock.outputs; out; out = out->next) {
      if (out->done) {
        cover(&lock, out);
      }
    }
  }

  tick(&lock);
  ctui_logf(E_INF, "[CTUI_WM:LOCK] - %s (%s, %.1f pt) @ tick %d\n",
            preview ? "preview up" : "locking",
            lock.family[0] ? lock.family : "monospace", lock.points,
            ctui_tick_advance());
  int looped = loop(&lock);

  if (lock.unlocked && (preview || lock.locked)) {
    if (lock.lock) {
      /* the one way the lock ends: never on an error path, where the
       * compositor keeps the session locked without us */
      ext_session_lock_v1_unlock_and_destroy(lock.lock);
      lock.lock = NULL;
      wl_display_roundtrip(lock.display);
    }

    ctui_logf(E_INF, "[CTUI_WM:LOCK] - unlocked @ tick %d\n",
              ctui_tick_advance());
    rc = 0;
  }

  else if (looped == 0 && preview) {
    rc = 0;
  }

out:
  ctui_wm_lockview_wipe(&lock.view);
  ctui_wm_lockauth_stop(&lock.auth);

  if (lock.ready_fd >= 0) {
    close(lock.ready_fd);
  }

  while (lock.surfaces) {
    SURF *next = lock.surfaces->next;
    surf_free(lock.surfaces);
    lock.surfaces = next;
  }

  if (lock.keyboard) {
    wl_keyboard_release(lock.keyboard);
  }

  xkb_state_unref(lock.state);
  xkb_keymap_unref(lock.keymap);
  xkb_context_unref(lock.xkb);

  if (lock.display) {
    wl_display_disconnect(lock.display);
  }

  return rc;
}
