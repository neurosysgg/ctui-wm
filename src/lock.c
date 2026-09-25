/* memfd_create(), explicit_bzero(): not C11 */
#define _GNU_SOURCE

#include "lock.h"

#include "lockauth.h"
#include "raster.h"
#include "widgets/lockview.h"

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
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

static void dirty_all(LOCK *lk) {
  for (SURF *sf = lk->surfaces; sf; sf = sf->next) {
    sf->dirty = 1;
  }
}

/* --- buffers --- */

static void buffer_release(void *data, struct wl_buffer *buffer) {
  (void)buffer;
  ((BUF *)data)->busy = 0;
}

static const struct wl_buffer_listener BUFFER_LISTENER = {
    .release = buffer_release};

static void buf_free(BUF *b) {
  if (b->buffer) {
    wl_buffer_destroy(b->buffer);
  }
  if (b->pixels) {
    munmap(b->pixels, b->size);
  }
  free(b->shown);
  *b = (BUF){0};
}

static int buf_make(LOCK *lk, BUF *b, int width, int height) {
  buf_free(b);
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
  b->pixels = mmap(NULL, size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
  if (b->pixels == MAP_FAILED) {
    b->pixels = NULL;
    close(fd);
    return -1;
  }
  struct wl_shm_pool *pool = wl_shm_create_pool(lk->shm, fd, (int32_t)size);
  b->buffer = wl_shm_pool_create_buffer(pool, 0, width, height, stride,
                                        WL_SHM_FORMAT_XRGB8888);
  wl_shm_pool_destroy(pool);
  close(fd);
  wl_buffer_add_listener(b->buffer, &BUFFER_LISTENER, b);
  b->size = size;
  b->width = width;
  b->height = height;
  return 0;
}

/* --- drawing a surface --- */

static void frame_done(void *data, struct wl_callback *cb, uint32_t time) {
  (void)time;
  ((SURF *)data)->frame_pending = 0;
  wl_callback_destroy(cb);
}

static const struct wl_callback_listener FRAME_LISTENER = {.done =
                                                               frame_done};

/* the font at this scale, and the cell grid that fits: 0, or -1 */
static int surf_layout(SURF *sf, int pw, int ph) {
  LOCK *lk = sf->lk;
  if (!sf->raster || sf->raster_scale120 != sf->scale120) {
    ctui_wm_raster_free(sf->raster);
    sf->raster = ctui_wm_raster_open(
        lk->family[0] ? lk->family : NULL,
        lk->points * 96.0 / 72.0 * sf->scale120 / 120.0);
    sf->raster_scale120 = sf->scale120;
    if (!sf->raster) {
      return -1;
    }
  }
  int cw, ch;
  ctui_wm_raster_cell(sf->raster, &cw, &ch);
  int cols = pw / cw > 0 ? pw / cw : 1, rows = ph / ch > 0 ? ph / ch : 1;
  if (!sf->comp) {
    sf->comp = ctui_compositor_create(rows, cols);
    sf->screen = ctui_screen_create(rows, cols);
  } else if (sf->screen->rows != rows || sf->screen->cols != cols) {
    ctui_compositor_resize(sf->comp, rows, cols);
    ctui_screen_resize(sf->screen, rows, cols);
  }
  sf->widget.w = cols;
  sf->widget.h = rows;
  ctui_widget_init(&sf->widget, sf->comp);
  return 0;
}

static void surf_draw(SURF *sf) {
  LOCK *lk = sf->lk;
  if (!sf->configured || !sf->dirty || sf->frame_pending || !sf->width) {
    return;
  }
  int pw = (sf->width * sf->scale120 + 60) / 120;
  int ph = (sf->height * sf->scale120 + 60) / 120;
  BUF *b = !sf->bufs[0].busy ? &sf->bufs[0]
           : !sf->bufs[1].busy ? &sf->bufs[1]
                               : NULL;
  if (!b || surf_layout(sf, pw, ph) != 0) {
    return;
  }
  if ((b->width != pw || b->height != ph) && buf_make(lk, b, pw, ph) != 0) {
    return;
  }
  int rows = sf->screen->rows, cols = sf->screen->cols;
  int cw, ch;
  ctui_wm_raster_cell(sf->raster, &cw, &ch);
  if (!b->shown || b->rows != rows || b->cols != cols) {
    /* a new grid: margins in the background, every cell drawn */
    free(b->shown);
    b->shown = malloc((size_t)rows * (size_t)cols * sizeof *b->shown);
    if (!b->shown) {
      return;
    }
    memset(b->shown, 0xff, (size_t)rows * (size_t)cols * sizeof *b->shown);
    b->rows = rows;
    b->cols = cols;
    ctui_wm_raster_fill(b->pixels, pw, pw, ph, 0, 0, pw, ph, lk->pal.bg);
  }
  ctui_compositor_clear(sf->comp);
  ctui_widget_dispatch_render(&sf->widget, sf->comp);
  ctui_compositor_blit(sf->comp, sf->screen);
  ctui_wm_raster_draw(sf->raster, sf->screen, b->shown, &lk->pal, b->pixels,
                      pw, pw, ph, (pw - cols * cw) / 2, (ph - rows * ch) / 2);

  wl_surface_attach(sf->surface, b->buffer, 0, 0);
  wl_surface_damage_buffer(sf->surface, 0, 0, pw, ph);
  if (sf->viewport) {
    wp_viewport_set_destination(sf->viewport, sf->width, sf->height);
  } else {
    wl_surface_set_buffer_scale(sf->surface, sf->scale120 / 120);
  }
  struct wl_callback *cb = wl_surface_frame(sf->surface);
  wl_callback_add_listener(cb, &FRAME_LISTENER, sf);
  wl_surface_commit(sf->surface);
  b->busy = 1;
  sf->frame_pending = 1;
  sf->dirty = 0;
}

/* --- scale --- */

static void preferred_scale(void *data, struct wp_fractional_scale_v1 *f,
                            uint32_t scale) {
  (void)f;
  SURF *sf = data;
  if ((int)scale != sf->scale120) {
    sf->scale120 = (int)scale;
    sf->dirty = 1;
  }
}

static const struct wp_fractional_scale_v1_listener FRACTIONAL_LISTENER = {
    .preferred_scale = preferred_scale};

static void surface_enter(void *data, struct wl_surface *s,
                          struct wl_output *o) {
  (void)data, (void)s, (void)o;
}

static void surface_leave(void *data, struct wl_surface *s,
                          struct wl_output *o) {
  (void)data, (void)s, (void)o;
}

/* without fractional-scale: the integer scale (wl_compositor v6) */
static void surface_buffer_scale(void *data, struct wl_surface *s,
                                 int32_t factor) {
  (void)s;
  SURF *sf = data;
  if (!sf->fractional && factor > 0 && factor * 120 != sf->scale120) {
    sf->scale120 = factor * 120;
    sf->dirty = 1;
  }
}

static void surface_transform(void *data, struct wl_surface *s,
                              uint32_t transform) {
  (void)data, (void)s, (void)transform;
}

static const struct wl_surface_listener SURFACE_LISTENER = {
    .enter = surface_enter,
    .leave = surface_leave,
    .preferred_buffer_scale = surface_buffer_scale,
    .preferred_buffer_transform = surface_transform};

/* a surface with its scale objects, not yet its role; it shows the
 * field until set_views() says otherwise */
static SURF *surf_new(LOCK *lk) {
  SURF *sf = calloc(1, sizeof *sf);
  if (!sf) {
    return NULL;
  }
  sf->lk = lk;
  sf->view = &lk->view;
  sf->own = ctui_wm_lockview_make(0);
  sf->own.clock_format = lk->view.clock_format;
  sf->own.date_format = lk->view.date_format;
  ctui_wm_lockview_tick(&sf->own, time(NULL));
  sf->scale120 = 120;
  sf->widget =
      ctui_widget_make(0, 0, 1, 1, sf->view, ctui_wm_lockview_render, NULL);
  sf->surface = wl_compositor_create_surface(lk->compositor);
  wl_surface_add_listener(sf->surface, &SURFACE_LISTENER, sf);
  if (lk->fractional && lk->viewporter) {
    sf->fractional = wp_fractional_scale_manager_v1_get_fractional_scale(
        lk->fractional, sf->surface);
    wp_fractional_scale_v1_add_listener(sf->fractional, &FRACTIONAL_LISTENER,
                                        sf);
    sf->viewport = wp_viewporter_get_viewport(lk->viewporter, sf->surface);
  }
  sf->next = lk->surfaces;
  lk->surfaces = sf;
  return sf;
}

static void surf_free(SURF *sf) {
  buf_free(&sf->bufs[0]);
  buf_free(&sf->bufs[1]);
  if (sf->lock_surface) {
    ext_session_lock_surface_v1_destroy(sf->lock_surface);
  }
  if (sf->toplevel) {
    xdg_toplevel_destroy(sf->toplevel);
  }
  if (sf->xdg) {
    xdg_surface_destroy(sf->xdg);
  }
  if (sf->viewport) {
    wp_viewport_destroy(sf->viewport);
  }
  if (sf->fractional) {
    wp_fractional_scale_v1_destroy(sf->fractional);
  }
  wl_surface_destroy(sf->surface);
  ctui_wm_raster_free(sf->raster);
  if (sf->comp) {
    ctui_compositor_free(sf->comp);
    ctui_screen_free(sf->screen);
  }
  free(sf);
}

/* --- the preview window --- */

static void xdg_configure(void *data, struct xdg_surface *xdg,
                          uint32_t serial) {
  SURF *sf = data;
  xdg_surface_ack_configure(xdg, serial);
  sf->configured = 1;
  sf->dirty = 1;
}

static const struct xdg_surface_listener XDG_SURFACE_LISTENER = {
    .configure = xdg_configure};

static void toplevel_configure(void *data, struct xdg_toplevel *t, int32_t w,
                               int32_t h, struct wl_array *states) {
  (void)t, (void)states;
  SURF *sf = data;
  sf->width = w > 0 ? w : sf->width ? sf->width : 960;
  sf->height = h > 0 ? h : sf->height ? sf->height : 600;
}

static void toplevel_close(void *data, struct xdg_toplevel *t) {
  (void)t;
  ((SURF *)data)->lk->running = 0;
}

static void toplevel_bounds(void *data, struct xdg_toplevel *t, int32_t w,
                            int32_t h) {
  (void)data, (void)t, (void)w, (void)h;
}

static void toplevel_caps(void *data, struct xdg_toplevel *t,
                          struct wl_array *caps) {
  (void)data, (void)t, (void)caps;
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

static int preview_open(LOCK *lk) {
  if (!lk->wm_base) {
    ctui_log(E_ERR, "[CTUI_WM:LOCK] - the compositor has no xdg-shell\n");
    return -1;
  }
  SURF *sf = surf_new(lk);
  if (!sf) {
    return -1;
  }
  sf->xdg = xdg_wm_base_get_xdg_surface(lk->wm_base, sf->surface);
  xdg_surface_add_listener(sf->xdg, &XDG_SURFACE_LISTENER, sf);
  sf->toplevel = xdg_surface_get_toplevel(sf->xdg);
  xdg_toplevel_add_listener(sf->toplevel, &TOPLEVEL_LISTENER, sf);
  xdg_toplevel_set_title(sf->toplevel, "ctui-wm lock (preview)");
  xdg_toplevel_set_app_id(sf->toplevel, "ctui-wm-lock");
  wl_surface_commit(sf->surface);
  return 0;
}

/* --- the lock --- */

/* the field shows on the "screen" output, or everywhere when that's
 * unset or not plugged in (what's typed goes to it either way) */
static void set_views(LOCK *lk) {
  const char *screen = lk->cfg->lock.screen;
  int present = 0;
  for (OUT *o = lk->outputs; o && screen; o = o->next) {
    present |= o->surf && strcmp(o->name, screen) == 0;
  }
  for (SURF *sf = lk->surfaces; sf; sf = sf->next) {
    int field = !sf->out || !present || strcmp(sf->out->name, screen) == 0;
    CTUI_WM_LOCKVIEW *view = field ? &lk->view : &sf->own;
    if (sf->view != view) {
      sf->view = view;
      sf->widget.widget_data = view;
      sf->dirty = 1;
    }
  }
}

static void lock_surface_configure(void *data,
                                   struct ext_session_lock_surface_v1 *ls,
                                   uint32_t serial, uint32_t w, uint32_t h) {
  SURF *sf = data;
  ext_session_lock_surface_v1_ack_configure(ls, serial);
  sf->width = (int)w;
  sf->height = (int)h;
  sf->configured = 1;
  sf->dirty = 1;
}

static const struct ext_session_lock_surface_v1_listener
    LOCK_SURFACE_LISTENER = {.configure = lock_surface_configure};

static void cover(LOCK *lk, OUT *o) {
  if (!lk->lock || o->surf || lk->finished) {
    return;
  }
  SURF *sf = surf_new(lk);
  if (!sf) {
    return;
  }
  sf->out = o;
  sf->scale120 = (o->scale > 0 ? o->scale : 1) * 120;
  sf->lock_surface =
      ext_session_lock_v1_get_lock_surface(lk->lock, sf->surface, o->output);
  ext_session_lock_surface_v1_add_listener(sf->lock_surface,
                                           &LOCK_SURFACE_LISTENER, sf);
  o->surf = sf;
  set_views(lk);
  ctui_logf(E_INF, "[CTUI_WM:LOCK] - covering %s @ tick %d\n",
            o->name[0] ? o->name : "?", ctui_tick_advance());
}

static void uncover(LOCK *lk, OUT *o) {
  if (!o->surf) {
    return;
  }
  for (SURF **p = &lk->surfaces; *p; p = &(*p)->next) {
    if (*p == o->surf) {
      *p = o->surf->next;
      break;
    }
  }
  surf_free(o->surf);
  o->surf = NULL;
  set_views(lk);
}

static void locked(void *data, struct ext_session_lock_v1 *l) {
  (void)l;
  LOCK *lk = data;
  lk->locked = 1;
  ctui_logf(E_INF, "[CTUI_WM:LOCK] - locked @ tick %d\n",
            ctui_tick_advance());
  if (lk->ready_fd >= 0) {
    if (write(lk->ready_fd, "\n", 1) < 0) {
      ctui_logf(E_WRN, "[CTUI_WM:LOCK] - ready fd: %s\n", strerror(errno));
    }
    close(lk->ready_fd);
    lk->ready_fd = -1;
  }
}

static void finished(void *data, struct ext_session_lock_v1 *l) {
  (void)l;
  LOCK *lk = data;
  lk->finished = 1;
  lk->running = 0;
  ctui_logf(E_ERR, "[CTUI_WM:LOCK] - %s @ tick %d\n",
            lk->locked ? "the compositor ended the lock"
                       : "the compositor won't lock (another locker?)",
            ctui_tick_advance());
}

static const struct ext_session_lock_v1_listener LOCK_LISTENER = {
    .locked = locked, .finished = finished};

static void out_geometry(void *data, struct wl_output *o, int32_t x,
                         int32_t y, int32_t pw, int32_t ph, int32_t sub,
                         const char *make, const char *model, int32_t tf) {
  (void)data, (void)o, (void)x, (void)y, (void)pw, (void)ph, (void)sub;
  (void)make, (void)model, (void)tf;
}

static void out_mode(void *data, struct wl_output *o, uint32_t flags,
                     int32_t w, int32_t h, int32_t refresh) {
  (void)data, (void)o, (void)flags, (void)w, (void)h, (void)refresh;
}

static void out_done(void *data, struct wl_output *wo) {
  (void)wo;
  OUT *o = data;
  o->done = 1;
  cover(o->lk, o);
}

static void out_scale(void *data, struct wl_output *wo, int32_t factor) {
  (void)wo;
  ((OUT *)data)->scale = factor;
}

static void out_name(void *data, struct wl_output *wo, const char *name) {
  (void)wo;
  snprintf(((OUT *)data)->name, sizeof ((OUT *)data)->name, "%s", name);
}

static void out_description(void *data, struct wl_output *wo,
                            const char *desc) {
  (void)data, (void)wo, (void)desc;
}

static const struct wl_output_listener OUTPUT_LISTENER = {
    .geometry = out_geometry,
    .mode = out_mode,
    .done = out_done,
    .scale = out_scale,
    .name = out_name,
    .description = out_description};

/* --- the keyboard --- */

static void keys_state_changed(LOCK *lk) {
  int caps = xkb_state_mod_name_is_active(lk->state, XKB_MOD_NAME_CAPS,
                                          XKB_STATE_MODS_LOCKED) > 0;
  xkb_layout_index_t idx =
      xkb_state_serialize_layout(lk->state, XKB_STATE_LAYOUT_EFFECTIVE);
  const char *name = xkb_keymap_layout_get_name(lk->keymap, idx);
  /* one layout only: nothing worth showing */
  if (xkb_keymap_num_layouts(lk->keymap) < 2) {
    name = NULL;
  }
  if (caps != lk->view.caps || strcmp(name ? name : "", lk->view.layout)) {
    lk->view.caps = caps;
    snprintf(lk->view.layout, sizeof lk->view.layout, "%s", name ? name : "");
    dirty_all(lk);
  }
}

/* the checker died: a new one, and this attempt counts as failed */
static void checker_lost(LOCK *lk) {
  ctui_wm_lockauth_stop(&lk->auth);
  ctui_wm_lockauth_start(&lk->auth, lk->service, NULL);
  ctui_wm_lockview_result(&lk->view, 0,
                          "the password check failed, try again");
}

static void submit(LOCK *lk) {
  if (lk->auth.pid < 0) {
    ctui_wm_lockview_result(&lk->view, 0,
                            "preview: nothing is checked without PAM");
  } else if (ctui_wm_lockauth_send(&lk->auth, lk->view.input) != 0) {
    checker_lost(lk);
  }
}

/* the checker answered */
static void answered(LOCK *lk) {
  int ok = 0;
  char msg[256];
  if (ctui_wm_lockauth_read(&lk->auth, &ok, msg, sizeof msg) < 0) {
    checker_lost(lk);
  } else {
    ctui_wm_lockview_result(&lk->view, ok, msg);
    lk->unlocked = ok;
  }
  dirty_all(lk);
}

static void key_press(LOCK *lk, uint32_t key) {
  xkb_keysym_t sym = xkb_state_key_get_one_sym(lk->state, key);
  CTUI_KEYPRESS_EVENT_DATA kp = {.type = CTUI_KEY_CHAR};
  if (sym == XKB_KEY_Return || sym == XKB_KEY_KP_Enter) {
    kp.type = CTUI_KEY_ENTER;
  } else if (sym == XKB_KEY_Escape) {
    kp.type = CTUI_KEY_ESC;
    if (lk->preview && !lk->view.input[0]) {
      lk->running = 0;
      return;
    }
  } else if (sym == XKB_KEY_BackSpace) {
    kp.ch = 0x7f;
  } else if (!(kp.ch = xkb_state_key_get_utf32(lk->state, key))) {
    return;
  }
  if (xkb_state_mod_name_is_active(lk->state, XKB_MOD_NAME_CTRL,
                                   XKB_STATE_MODS_EFFECTIVE) > 0) {
    kp.mods |= CTUI_MOD_CTRL;
  }
  if (xkb_state_mod_name_is_active(lk->state, XKB_MOD_NAME_ALT,
                                   XKB_STATE_MODS_EFFECTIVE) > 0) {
    kp.mods |= CTUI_MOD_ALT;
  }
  int res = ctui_wm_lockview_key(&lk->view, &kp);
  explicit_bzero(&kp, sizeof kp);
  if (res & CTUI_WM_LOCKVIEW_SUBMIT) {
    submit(lk);
  }
  if (res) {
    dirty_all(lk);
  }
}

static void kb_keymap(void *data, struct wl_keyboard *kb, uint32_t format,
                      int32_t fd, uint32_t size) {
  (void)kb;
  LOCK *lk = data;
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
      lk->xkb, map, XKB_KEYMAP_FORMAT_TEXT_V1, XKB_KEYMAP_COMPILE_NO_FLAGS);
  munmap(map, size);
  if (!keymap) {
    ctui_log(E_ERR, "[CTUI_WM:LOCK] - the keymap doesn't compile\n");
    return;
  }
  xkb_state_unref(lk->state);
  xkb_keymap_unref(lk->keymap);
  lk->keymap = keymap;
  lk->state = xkb_state_new(keymap);
  keys_state_changed(lk);
}

static void kb_enter(void *data, struct wl_keyboard *kb, uint32_t serial,
                     struct wl_surface *s, struct wl_array *keys) {
  (void)data, (void)kb, (void)serial, (void)s, (void)keys;
}

static void kb_leave(void *data, struct wl_keyboard *kb, uint32_t serial,
                     struct wl_surface *s) {
  (void)kb, (void)serial, (void)s;
  ((LOCK *)data)->repeat_key = 0;
}

static void kb_key(void *data, struct wl_keyboard *kb, uint32_t serial,
                   uint32_t time, uint32_t key, uint32_t state) {
  (void)kb, (void)serial, (void)time;
  LOCK *lk = data;
  if (!lk->state) {
    return;
  }
  key += 8; /* evdev -> xkb */
  if (state != WL_KEYBOARD_KEY_STATE_PRESSED) {
    if (key == lk->repeat_key) {
      lk->repeat_key = 0;
    }
    return;
  }
  key_press(lk, key);
  if (lk->repeat_rate > 0 && xkb_keymap_key_repeats(lk->keymap, key)) {
    lk->repeat_key = key;
    lk->repeat_at = now_ms() + lk->repeat_delay;
  }
}

static void kb_modifiers(void *data, struct wl_keyboard *kb, uint32_t serial,
                         uint32_t depressed, uint32_t latched,
                         uint32_t locked, uint32_t group) {
  (void)kb, (void)serial;
  LOCK *lk = data;
  if (lk->state) {
    xkb_state_update_mask(lk->state, depressed, latched, locked, 0, 0, group);
    keys_state_changed(lk);
  }
}

static void kb_repeat(void *data, struct wl_keyboard *kb, int32_t rate,
                      int32_t delay) {
  (void)kb;
  LOCK *lk = data;
  lk->repeat_rate = rate;
  lk->repeat_delay = delay;
}

static const struct wl_keyboard_listener KEYBOARD_LISTENER = {
    .keymap = kb_keymap,
    .enter = kb_enter,
    .leave = kb_leave,
    .key = kb_key,
    .modifiers = kb_modifiers,
    .repeat_info = kb_repeat};

static void seat_caps(void *data, struct wl_seat *seat, uint32_t caps) {
  LOCK *lk = data;
  if ((caps & WL_SEAT_CAPABILITY_KEYBOARD) && !lk->keyboard) {
    lk->keyboard = wl_seat_get_keyboard(seat);
    wl_keyboard_add_listener(lk->keyboard, &KEYBOARD_LISTENER, lk);
  } else if (!(caps & WL_SEAT_CAPABILITY_KEYBOARD) && lk->keyboard) {
    wl_keyboard_release(lk->keyboard);
    lk->keyboard = NULL;
    lk->repeat_key = 0;
  }
}

static void seat_name(void *data, struct wl_seat *seat, const char *name) {
  (void)data, (void)seat, (void)name;
}

static const struct wl_seat_listener SEAT_LISTENER = {
    .capabilities = seat_caps, .name = seat_name};

/* --- globals --- */

static void global(void *data, struct wl_registry *reg, uint32_t name,
                   const char *iface, uint32_t version) {
  LOCK *lk = data;
  if (strcmp(iface, wl_compositor_interface.name) == 0) {
    lk->compositor = wl_registry_bind(reg, name, &wl_compositor_interface,
                                      version < 6 ? version : 6);
  } else if (strcmp(iface, wl_shm_interface.name) == 0) {
    lk->shm = wl_registry_bind(reg, name, &wl_shm_interface, 1);
  } else if (strcmp(iface, wl_seat_interface.name) == 0 && !lk->seat) {
    lk->seat = wl_registry_bind(reg, name, &wl_seat_interface,
                                version < 5 ? version : 5);
    wl_seat_add_listener(lk->seat, &SEAT_LISTENER, lk);
  } else if (strcmp(iface, xdg_wm_base_interface.name) == 0) {
    lk->wm_base = wl_registry_bind(reg, name, &xdg_wm_base_interface, 1);
    xdg_wm_base_add_listener(lk->wm_base, &WM_BASE_LISTENER, lk);
  } else if (strcmp(iface, wp_fractional_scale_manager_v1_interface.name) ==
             0) {
    lk->fractional = wl_registry_bind(
        reg, name, &wp_fractional_scale_manager_v1_interface, 1);
  } else if (strcmp(iface, wp_viewporter_interface.name) == 0) {
    lk->viewporter = wl_registry_bind(reg, name, &wp_viewporter_interface, 1);
  } else if (strcmp(iface, ext_session_lock_manager_v1_interface.name) == 0) {
    lk->lock_manager = wl_registry_bind(
        reg, name, &ext_session_lock_manager_v1_interface, 1);
  } else if (strcmp(iface, wl_output_interface.name) == 0 && !lk->preview) {
    OUT *o = calloc(1, sizeof *o);
    if (!o) {
      return;
    }
    o->lk = lk;
    o->global = name;
    o->scale = 1;
    o->output = wl_registry_bind(reg, name, &wl_output_interface,
                                 version < 4 ? version : 4);
    wl_output_add_listener(o->output, &OUTPUT_LISTENER, o);
    o->next = lk->outputs;
    lk->outputs = o;
  }
}

static void global_remove(void *data, struct wl_registry *reg,
                          uint32_t name) {
  (void)reg;
  LOCK *lk = data;
  for (OUT **p = &lk->outputs; *p; p = &(*p)->next) {
    OUT *o = *p;
    if (o->global == name) {
      ctui_logf(E_INF, "[CTUI_WM:LOCK] - %s is gone @ tick %d\n",
                o->name[0] ? o->name : "an output", ctui_tick_advance());
      *p = o->next;
      uncover(lk, o);
      wl_output_release(o->output);
      free(o);
      return;
    }
  }
}

static const struct wl_registry_listener REGISTRY_LISTENER = {
    .global = global, .global_remove = global_remove};

/* --- running --- */

static void tick(LOCK *lk) {
  time_t now = time(NULL);
  int changed = ctui_wm_lockview_tick(&lk->view, now);
  for (SURF *sf = lk->surfaces; sf; sf = sf->next) {
    if (sf->view != &lk->view) {
      changed |= ctui_wm_lockview_tick(sf->view, now);
    }
  }
  if (changed) {
    dirty_all(lk);
  }
}

static int loop(LOCK *lk) {
  struct pollfd pfds[2] = {
      {.fd = wl_display_get_fd(lk->display), .events = POLLIN},
      {.fd = -1, .events = POLLIN}};
  struct pollfd *pfd = &pfds[0];
  /* a lock ends with the right password once the compositor has locked */
  while (lk->running && !(lk->unlocked && (lk->preview || lk->locked))) {
    for (SURF *sf = lk->surfaces; sf; sf = sf->next) {
      surf_draw(sf);
    }
    while (wl_display_prepare_read(lk->display) != 0) {
      wl_display_dispatch_pending(lk->display);
    }
    if (wl_display_flush(lk->display) < 0 && errno != EAGAIN) {
      wl_display_cancel_read(lk->display);
      return -1;
    }
    struct timespec ts;
    clock_gettime(CLOCK_REALTIME, &ts);
    long timeout = 1000 - ts.tv_nsec / 1000000; /* the next second */
    if (lk->repeat_key) {
      long due = lk->repeat_at - now_ms();
      timeout = due < timeout ? (due > 0 ? due : 0) : timeout;
    }
    pfds[1].fd = lk->auth.waiting ? lk->auth.fd : -1;
    pfds[1].revents = 0;
    if (poll(pfds, 2, (int)timeout) < 0 && errno != EINTR) {
      wl_display_cancel_read(lk->display);
      return -1;
    }
    if (pfd->revents & POLLIN) {
      if (wl_display_read_events(lk->display) != 0) {
        return -1;
      }
    } else {
      wl_display_cancel_read(lk->display);
    }
    if (pfd->revents & (POLLERR | POLLHUP) ||
        wl_display_dispatch_pending(lk->display) < 0) {
      return -1;
    }
    if (pfds[1].revents) {
      answered(lk);
    }
    if (lk->repeat_key && now_ms() >= lk->repeat_at) {
      key_press(lk, lk->repeat_key);
      lk->repeat_at = now_ms() + 1000 / lk->repeat_rate;
    }
    tick(lk);
  }
  return 0;
}

int ctui_wm_lock_main(const CTUI_WM_CONFIG *cfg, int preview, int ready_fd,
                      int verbosity) {
  ctui_log_init(verbosity);
  static LOCK lk;
  /* what's typed stays out of swap */
  if (mlock(&lk, sizeof lk) != 0) {
    ctui_logf(E_WRN, "[CTUI_WM:LOCK] - mlock: %s\n", strerror(errno));
  }
  lk.cfg = cfg;
  lk.preview = preview;
  lk.ready_fd = ready_fd;
  lk.running = 1;
  lk.view = ctui_wm_lockview_make(1);
  lk.view.clock_format = cfg->lock.clock;
  lk.view.date_format = cfg->lock.date;
  ctui_wm_palette_default(&lk.pal);
  if (ctui_wm_palette_from_kitty(&lk.pal) != 0) {
    ctui_log(E_WRN, "[CTUI_WM:LOCK] - no widget kitty: default colours\n");
  }
  lk.points = 11;
  ctui_wm_raster_kitty_font(lk.family, sizeof lk.family, &lk.points);
  if (cfg->lock.font) {
    snprintf(lk.family, sizeof lk.family, "%s", cfg->lock.font);
  }
  if (cfg->lock.size > 0) {
    lk.points = cfg->lock.size;
  }
  lk.auth = (CTUI_WM_LOCKAUTH){.pid = -1, .fd = -1};
  lk.service = cfg->lock.pam_service ? cfg->lock.pam_service : "ctui-wm-lock";
  /* without its service PAM would deny every password: never lock then */
  if (!ctui_wm_lockauth_service_ok(lk.service)) {
    ctui_logf(E_ERR,
              "[CTUI_WM:LOCK] - no PAM service %s (sudo make install-pam)\n",
              lk.service);
    if (!preview) {
      fprintf(stderr,
              "ctui-wm lock: no PAM service %s, not locking "
              "(sudo make install-pam)\n",
              lk.service);
      ctui_log_shutdown();
      return 2;
    }
    snprintf(lk.view.message, sizeof lk.view.message,
             "no PAM service %s: sudo make install-pam", lk.service);
  } else if (ctui_wm_lockauth_start(&lk.auth, lk.service, NULL) != 0) {
    /* forked before the Wayland connection, so the checker holds none */
    ctui_log_shutdown();
    return 2;
  }

  int rc = 1;
  lk.xkb = xkb_context_new(XKB_CONTEXT_NO_FLAGS);
  lk.display = wl_display_connect(NULL);
  if (!lk.display || !lk.xkb) {
    ctui_log(E_ERR, "[CTUI_WM:LOCK] - no Wayland display\n");
    fprintf(stderr, "ctui-wm lock: no Wayland display\n");
    goto out;
  }
  lk.registry = wl_display_get_registry(lk.display);
  wl_registry_add_listener(lk.registry, &REGISTRY_LISTENER, &lk);
  wl_display_roundtrip(lk.display);
  if (!lk.compositor || !lk.shm) {
    ctui_log(E_ERR, "[CTUI_WM:LOCK] - no wl_compositor/wl_shm\n");
    goto out;
  }
  if (preview) {
    if (preview_open(&lk) != 0) {
      goto out;
    }
  } else {
    if (!lk.lock_manager) {
      ctui_log(E_ERR, "[CTUI_WM:LOCK] - the compositor has no "
                      "ext-session-lock-v1 (KWin: use its own locker)\n");
      fprintf(stderr, "ctui-wm lock: the compositor can't be locked by a "
                      "client (no ext-session-lock-v1)\n");
      goto out;
    }
    /* the outputs' names first (the field goes on "screen") */
    wl_display_roundtrip(lk.display);
    lk.lock = ext_session_lock_manager_v1_lock(lk.lock_manager);
    ext_session_lock_v1_add_listener(lk.lock, &LOCK_LISTENER, &lk);
    for (OUT *o = lk.outputs; o; o = o->next) {
      if (o->done) {
        cover(&lk, o);
      }
    }
  }
  tick(&lk);
  ctui_logf(E_INF, "[CTUI_WM:LOCK] - %s (%s, %.1f pt) @ tick %d\n",
            preview ? "preview up" : "locking",
            lk.family[0] ? lk.family : "monospace", lk.points,
            ctui_tick_advance());
  int looped = loop(&lk);
  if (lk.unlocked && (preview || lk.locked)) {
    if (lk.lock) {
      /* the one way the lock ends: never on an error path, where the
       * compositor keeps the session locked without us */
      ext_session_lock_v1_unlock_and_destroy(lk.lock);
      lk.lock = NULL;
      wl_display_roundtrip(lk.display);
    }
    ctui_logf(E_INF, "[CTUI_WM:LOCK] - unlocked @ tick %d\n",
              ctui_tick_advance());
    rc = 0;
  } else if (looped == 0 && preview) {
    rc = 0;
  }

out:
  ctui_wm_lockview_wipe(&lk.view);
  ctui_wm_lockauth_stop(&lk.auth);
  if (lk.ready_fd >= 0) {
    close(lk.ready_fd);
  }
  while (lk.surfaces) {
    SURF *next = lk.surfaces->next;
    surf_free(lk.surfaces);
    lk.surfaces = next;
  }
  if (lk.keyboard) {
    wl_keyboard_release(lk.keyboard);
  }
  xkb_state_unref(lk.state);
  xkb_keymap_unref(lk.keymap);
  xkb_context_unref(lk.xkb);
  if (lk.display) {
    wl_display_disconnect(lk.display);
  }
  ctui_log_shutdown();
  return rc;
}
