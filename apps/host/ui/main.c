/* ctui-host: the panel host (notes/kittyless.md z5). The zones whose
 * config says "renderer": "ctui" are drawn here instead of in a shared
 * kitty: a layer surface each, painted by ctui's Vulkan backend on one
 * device for them all, each linked to its zone process by ctui's
 * src/link/ (the zone's frames, images and default colours in, its input
 * out). The supervisor asks for the surfaces over a control socket
 * (base/hostmsg.h, apps/host/hostctl.h); what the built-in font lacks
 * comes from fontconfig + freetype (the lock's raster.c, kitty.conf's
 * family first); the 16 colours from kitty's theme, the padding from the
 * zone's config, as a kitty would draw them. An app may ask for a
 * window of its own the same way (z8: "window app/..."), its frames over
 * the link as a zone's: an xdg toplevel beside the layers, on the same
 * device, so the app keeps none (app/hostwin.h).
 *
 *   ctui-host --socket=PATH [-v]
 *
 * One process, its own binary: Vulkan and freetype stay out of the
 * ctui-wm binary every zone runs. Signals, epoll, timerfd: POSIX + Linux */
#define _GNU_SOURCE

#define CELL_OUTPUTS 8 /* the outputs a cell is kept for */

#include "base/kittyconf.h"
#include "hostctl.h"

#include "link/link.h"
#include "raster.h"
#include "vk/present.h"
#include "wl/layer.h"

#include "ctui.h"

#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/epoll.h>
#include <sys/mman.h>
#include <sys/signalfd.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/timerfd.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

/* what an epoll entry is */
enum { W_LISTEN, W_CTL, W_DPY, W_REPEAT, W_ANIM, W_SIGNAL, W_LINK };

typedef struct {
  int kind;
  int fd;
  void *p; /* W_LINK: its SURF */
} WATCH;

typedef struct HOST HOST;

typedef struct {
  HOST *host;
  char name[CTUI_WM_HOSTMSG_NAME];
  char output[64], ns[96];
  CTUI_WL *wl;
  CTUI_VK_WIN *win;
  CTUI_LINK_HOST *link;
  int pad[4]; /* the inset asked, logical px */
  int window; /* an app's xdg toplevel, not a layer */
  char title[256];
  WATCH watch;
  int dead; /* gone: closed after the loop's round */
  /* nothing presented until its app's first frame came (drawn) or
   * FIRST_WAIT_NS went by since it was made (made_ns): a popup shows
   * drawn from its first frame, not blank for one first */
  int drawn;
  uint64_t made_ns;
  /* its app's own settings ("lines=12\n..."; a popup fitting itself, as
   * it would `kitten @ resize-os-window`), applied after the round */
  char *app_set;
} SURF;

/* the longest a new surface waits for its app's first frame before it
 * shows what it has (a zone stuck starting still shows) */
#define FIRST_WAIT_NS 100000000u

static uint64_t now_ns(void);

/* a fallback font at one size: the provider's, per em */
typedef struct {
  float em;
  CTUI_WM_RASTER *r;
} FONT;

struct HOST {
  int ep;
  CTUI_WL_DPY *dpy;
  CTUI_VK_GPU *gpu;
  CTUI_WM_HOSTCTL *ctl;
  WATCH listen, dpy_w, repeat_w, anim_w, sig_w;
  WATCH *ctls[16];
  char family[256];
  /* the family's bold, italic and bold italic faces (ctui_vk_set_face(),
   * by CTUI_ATTR_BOLD | ITALIC - 1), mapped once for every surface */
  struct {
    void *data;
    size_t size;
  } faces[3];
  FONT fonts[4];
  int nfonts;
  /* kitty's theme's colours, its foreground and background, when has_pal */
  uint32_t pal[CTUI_WM_KITTY_COLOURS];
  int has_pal;
  /* a cell per output, in device px at its scale, from the last surface
   * made there; what a size in cells (a popup's columns / lines) is.
   * cells[0] the last learned anywhere, for an output not seen yet */
  struct {
    char output[64];
    int w, h, s120;
  } cells[CELL_OUTPUTS + 1];
  int ncells;
  int quit;
};

static void watch_add(HOST *h, WATCH *w) {
  struct epoll_event e = {.events = EPOLLIN, .data.ptr = w};
  if (epoll_ctl(h->ep, EPOLL_CTL_ADD, w->fd, &e) != 0) {
    ctui_logf(E_ERR, "[CTUI_WM:HOST] - epoll for fd %d: %s\n", w->fd,
              strerror(errno));
  }
}

static void watch_del(HOST *h, WATCH *w) {
  epoll_ctl(h->ep, EPOLL_CTL_DEL, w->fd, NULL);
}

/* --- the styled faces --- */

/* the family's bold / italic files mapped, where it has them as fonts of
 * their own (else bold stays the painter's smear, italic upright) */
static void faces_load(HOST *h) {
  static const char *const what[3] = {"bold", "italic", "bold italic"};
  for (int i = 0; i < 3; i++) {
    char path[4096];
    int bold = (i + 1) & 1, italic = (i + 1) & 2;
    if (ctui_wm_raster_face_file(h->family, bold, italic, path, sizeof path) !=
        0) {
      ctui_logf(E_INF, "[CTUI_WM:HOST] - \"%s\" has no %s face of its own\n",
                h->family, what[i]);
      continue;
    }
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    struct stat st;
    void *m = MAP_FAILED;
    if (fd >= 0 && fstat(fd, &st) == 0 && st.st_size > 0) {
      m = mmap(NULL, (size_t)st.st_size, PROT_READ, MAP_PRIVATE, fd, 0);
    }
    if (fd >= 0) {
      close(fd);
    }
    if (m == MAP_FAILED) {
      ctui_logf(E_WRN, "[CTUI_WM:HOST] - %s face %s unreadable\n", what[i],
                path);
      continue;
    }
    h->faces[i].data = m;
    h->faces[i].size = (size_t)st.st_size;
    ctui_logf(E_INF, "[CTUI_WM:HOST] - %s face %s\n", what[i], path);
  }
}

static void faces_set(const HOST *h, CTUI_VK *vk) {
  static const unsigned attrs[3] = {CTUI_ATTR_BOLD, CTUI_ATTR_ITALIC,
                                    CTUI_ATTR_BOLD | CTUI_ATTR_ITALIC};
  for (int i = 0; i < 3; i++) {
    if (h->faces[i].data) {
      ctui_vk_set_face(vk, attrs[i], h->faces[i].data, h->faces[i].size);
    }
  }
}

static void faces_free(HOST *h) {
  for (int i = 0; i < 3; i++) {
    if (h->faces[i].data) {
      munmap(h->faces[i].data, h->faces[i].size);
    }
  }
}

/* --- what the font lacks --- */

static CTUI_WM_RASTER *font_at(HOST *h, float em) {
  for (int i = 0; i < h->nfonts; i++) {
    if (fabsf(h->fonts[i].em - em) < 0.01f) {
      return h->fonts[i].r;
    }
  }
  /* a handful of scales at most (one an output); the oldest goes */
  if (h->nfonts == (int)(sizeof h->fonts / sizeof *h->fonts)) {
    ctui_wm_raster_free(h->fonts[0].r);
    memmove(h->fonts, h->fonts + 1, (size_t)(h->nfonts - 1) * sizeof *h->fonts);
    h->nfonts--;
  }
  CTUI_WM_RASTER *r = ctui_wm_raster_open(h->family, em);
  h->fonts[h->nfonts++] = (FONT){em, r};
  return r;
}

static int provide(void *ctx, uint32_t cp, int cells, int gw, int gh, int base,
                   float em, uint8_t *cov) {
  CTUI_WM_RASTER *r = font_at(ctx, em);
  return r ? ctui_wm_raster_coverage(r, cp, cov, cells * gw, gh, base) : -1;
}

/* --- a surface --- */

/* the cell learned on output (the last learned anywhere, else none) */
static int cell_on(const HOST *h, const char *output) {
  for (int i = 1; i <= h->ncells; i++) {
    if (strcmp(h->cells[i].output, output) == 0) {
      return i;
    }
  }
  return 0;
}

static void layer_of(const HOST *h, const CTUI_WM_HOSTSET *s,
                     CTUI_WL_LAYER *l) {
  CTUI_WM_HOSTLAYER hl;
  int c = cell_on(h, s->output);
  ctui_wm_hostset_layer(s, h->cells[c].w, h->cells[c].h, h->cells[c].s120, &hl);
  *l = (CTUI_WL_LAYER){.output = s->output[0] ? s->output : NULL,
                       .ns = s->ns[0] ? s->ns : "ctui-wm",
                       .layer = s->layer,
                       .anchor = hl.anchor,
                       .w = hl.w,
                       .h = hl.h,
                       .margin_top = hl.margin[0],
                       .margin_right = hl.margin[1],
                       .margin_bottom = hl.margin[2],
                       .margin_left = hl.margin[3],
                       .exclusive = hl.exclusive,
                       .keyboard = s->focus};
}

static void set_default(void *ctx, uint32_t fg, uint32_t bg) {
  SURF *sf = ctx;
  ctui_vk_set_default(ctui_vk_win_vk(sf->win), fg, bg);
}

/* the surface's inset s->pad, when it's another: the painter resized to
 * it (the grid follows). 0, or -1 */
static int surf_pad(SURF *sf, const CTUI_WM_HOSTSET *s, int *rows, int *cols) {
  if (!memcmp(sf->pad, s->pad, sizeof sf->pad)) {
    return 0;
  }
  memcpy(sf->pad, s->pad, sizeof sf->pad);
  unsigned p[4];
  for (int i = 0; i < 4; i++) {
    p[i] = (unsigned)s->pad[i];
  }
  ctui_vk_set_pad(ctui_vk_win_vk(sf->win), p);
  return ctui_vk_win_resize(sf->win, rows, cols);
}

/* the zone's grid at the surface's size now */
static int surf_grid(SURF *sf, int rows, int cols) {
  unsigned gw, gh, sw;
  const uint32_t *slots;
  ctui_vk_glyphs(ctui_vk_win_vk(sf->win), &gw, &gh, &slots, &sw);
  return ctui_link_host_grid(sf->link, rows, cols, (int)gw, (int)gh);
}

static void surf_free(SURF *sf) {
  if (sf->link) {
    watch_del(sf->host, &sf->watch);
    ctui_link_host_free(sf->link);
  }
  ctui_vk_win_free(sf->win);
  if (sf->wl) {
    ctui_wl_close(sf->wl);
  }
  free(sf->app_set);
  free(sf);
}

/* the cell sf's painter has, in logical px, as the host's: 1 if it
 * changed */
static int cell_learn(HOST *h, SURF *sf) {
  unsigned gw, gh, sw;
  const uint32_t *slots;
  ctui_vk_glyphs(ctui_vk_win_vk(sf->win), &gw, &gh, &slots, &sw);
  int s120 = ctui_wl_scale120(sf->wl);
  s120 = s120 > 0 ? s120 : 120;
  if (gw == 0 || gh == 0) {
    return 0;
  }
  int c = cell_on(h, sf->output);
  int changed = h->cells[c].w != (int)gw || h->cells[c].h != (int)gh ||
                h->cells[c].s120 != s120;
  if (!c && sf->output[0]) {
    /* a new output: its own slot (the oldest goes when they're full) */
    if (h->ncells == CELL_OUTPUTS) {
      memmove(&h->cells[1], &h->cells[2],
              (CELL_OUTPUTS - 1) * sizeof h->cells[0]);
      h->ncells--;
    }
    c = ++h->ncells;
    snprintf(h->cells[c].output, sizeof h->cells[c].output, "%s", sf->output);
  }
  h->cells[c].w = h->cells[0].w = (int)gw;
  h->cells[c].h = h->cells[0].h = (int)gh;
  h->cells[c].s120 = h->cells[0].s120 = s120;
  return changed;
}

/* the app's settings for its own surface, kept for after the round (a
 * set may close the surface, whose link is being read): the last wins */
/* the zone's pointer shape (its widgets' hover: a hand on a button, an
 * I-beam on text) on its surface, as a kitty shows its OSC 22 */
static void surf_pointer(void *ctx, const char *name) {
  SURF *sf = ctx;
  ctui_wl_pointer_shape(sf->wl, name);
}

static void surf_app(void *ctx, const void *msg, size_t n) {
  SURF *sf = ctx;
  if (n == 0 || n >= CTUI_WM_HOSTMSG_MAX - CTUI_WM_HOSTMSG_NAME - 8 ||
      memchr(msg, '\0', n)) {
    return;
  }
  free(sf->app_set);
  sf->app_set = malloc(n + 1);
  if (sf->app_set) {
    memcpy(sf->app_set, msg, n);
    sf->app_set[n] = '\0';
  }
}

/* the app's frames into the painter, the first one noted */
static int surf_frame(void *ctx, const CTUI_SCREEN *s) {
  SURF *sf = ctx;
  sf->drawn = 1;
  return ctui_vk_screen_sink()->frame(ctui_vk_win_vk(sf->win), s);
}

static const CTUI_SCREEN_SINK SURF_SINK = {surf_frame};

static void *surf_make(void *ctx, const char *name, const CTUI_WM_HOSTSET *s,
                       int fd) {
  HOST *h = ctx;
  SURF *sf = calloc(1, sizeof *sf);
  if (!sf) {
    close(fd);
    return NULL;
  }
  sf->host = h;
  sf->made_ns = now_ns();
  snprintf(sf->name, sizeof sf->name, "%s", name);
  snprintf(sf->output, sizeof sf->output, "%s", s->output);
  snprintf(sf->ns, sizeof sf->ns, "%s", s->ns);
  char err[256] = "";
  CTUI_WL_LAYER l;
  layer_of(h, s, &l);
  int rows = 0, cols = 0;
  sf->window = s->window;
  if (s->window) {
    /* its size as a free panel's would be (px, or cells of the last cell
     * learned and the padding), 1024 x 640 when not said */
    snprintf(sf->title, sizeof sf->title, "%s", s->title);
    sf->wl = ctui_wl_window(h->dpy, s->title[0] ? s->title : name,
                            s->app_id[0] ? s->app_id : "ctui-wm",
                            l.w > 0 ? l.w : 1024, l.h > 0 ? l.h : 640, err,
                            sizeof err);
  } else {
    sf->wl = ctui_wl_layer(h->dpy, &l, err, sizeof err);
  }
  if (sf->wl) {
    ctui_wl_set_user(sf->wl, sf);
    sf->win = ctui_vk_win_new(h->gpu, sf->wl, &rows, &cols, err, sizeof err);
  }
  CTUI_LINK_HOST_SINKS sinks = {0};
  if (sf->win) {
    CTUI_VK *vk = ctui_vk_win_vk(sf->win);
    ctui_vk_set_glyph_fn(vk, provide, h);
    faces_set(h, vk);
    if (h->has_pal) {
      ctui_vk_set_palette(vk, h->pal);
      /* the default cell's, as in a kitty, until the zone says its own */
      ctui_vk_set_default(vk, h->pal[CTUI_WM_KITTY_FG],
                          h->pal[CTUI_WM_KITTY_BG]);
    }
    ctui_vk_set_opacity(vk, (unsigned)s->alpha);
    if (surf_pad(sf, s, &rows, &cols) != 0) {
      snprintf(err, sizeof err, "no painter at its padding");
      ctui_vk_win_free(sf->win);
      sf->win = NULL;
    } else if (cell_learn(h, sf) && !s->window &&
               (s->columns_cells || s->lines_cells)) {
      /* asked at a guessed cell: again at the real one */
      layer_of(h, s, &l);
      ctui_wl_layer_set(sf->wl, &l);
    }
  }
  if (sf->win) {
    CTUI_VK *vk = ctui_vk_win_vk(sf->win);
    sinks = (CTUI_LINK_HOST_SINKS){.screen = &SURF_SINK,
                                   .screen_ctx = sf,
                                   .gfx = ctui_vk_gfx_sink(),
                                   .gfx_ctx = vk,
                                   .set_default = set_default,
                                   .app = surf_app,
                                   .pointer = surf_pointer,
                                   .ctx = sf};
    sf->link = ctui_link_host_new(fd, &sinks);
    fd = -1;
  }
  if (fd >= 0) {
    close(fd);
  }
  if (!sf->link || surf_grid(sf, rows, cols) != 0) {
    ctui_logf(E_ERR, "[CTUI_WM:HOST] - %s: no surface: %s\n", name,
              err[0] ? err : "its link didn't start");
    surf_free(sf);
    return NULL;
  }
  sf->watch =
      (WATCH){.kind = W_LINK, .fd = ctui_link_host_fd(sf->link), .p = sf};
  watch_add(h, &sf->watch);
  ctui_logf(E_INF, "[CTUI_WM:HOST] - %s: a %s on %s, %dx%d cells @ tick %d\n",
            name, s->window ? "window" : "surface",
            s->output[0] ? s->output : "?", cols, rows, ctui_tick_advance());
  return sf;
}

static int surf_set(void *ctx, void *p, const CTUI_WM_HOSTSET *s) {
  (void)ctx;
  SURF *sf = p;
  if (sf->window) {
    /* a window takes only its title (the app's own); the compositor
     * places and sizes it */
    if (strcmp(sf->title, s->title) != 0) {
      snprintf(sf->title, sizeof sf->title, "%s", s->title);
      ctui_wl_title(sf->wl, sf->title);
    }
    return 0;
  }
  if (strcmp(sf->output, s->output) != 0 || strcmp(sf->ns, s->ns) != 0) {
    /* a layer surface can't change those: the zone starts again */
    ctui_logf(E_INF,
              "[CTUI_WM:HOST] - %s: another output or namespace: "
              "closed\n",
              sf->name);
    return -1;
  }
  CTUI_WL_LAYER l;
  layer_of(sf->host, s, &l);
  /* see-through or not: repainted, the swapchain made again at the next
   * present when it crosses opaque */
  ctui_vk_set_opacity(ctui_vk_win_vk(sf->win), (unsigned)s->alpha);
  int rows = 0, cols = 0;
  int had = memcmp(sf->pad, s->pad, sizeof sf->pad) != 0;
  if (had &&
      (surf_pad(sf, s, &rows, &cols) != 0 || surf_grid(sf, rows, cols) != 0)) {
    return -1;
  }
  return ctui_wl_layer_set(sf->wl, &l);
}

static void surf_close(void *ctx, void *p) {
  (void)ctx;
  SURF *sf = p;
  ctui_logf(E_INF, "[CTUI_WM:HOST] - %s: closed @ tick %d\n", sf->name,
            ctui_tick_advance());
  surf_free(sf);
}

static const CTUI_WM_HOSTCTL_OPS OPS = {surf_make, surf_set, surf_close};

/* --- the loop --- */

static uint64_t now_ns(void) {
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return (uint64_t)ts.tv_sec * 1000000000u + (uint64_t)ts.tv_nsec;
}

static void ctl_accept(HOST *h) {
  int fd = accept4(h->listen.fd, NULL, NULL, SOCK_CLOEXEC | SOCK_NONBLOCK);
  if (fd < 0) {
    return;
  }
  for (size_t i = 0; i < sizeof h->ctls / sizeof *h->ctls; i++) {
    if (!h->ctls[i]) {
      WATCH *w = calloc(1, sizeof *w);
      if (!w) {
        break;
      }
      *w = (WATCH){.kind = W_CTL, .fd = fd};
      h->ctls[i] = w;
      watch_add(h, w);
      return;
    }
  }
  close(fd);
}

static void ctl_read(HOST *h, WATCH *w) {
  char buf[CTUI_WM_HOSTMSG_MAX + 1];
  for (;;) {
    int fd;
    long n = ctui_wm_hostmsg_recv(w->fd, buf, sizeof buf, &fd);
    if (n > 0) {
      ctui_wm_hostctl_msg(h->ctl, buf, (size_t)n, fd);
      continue;
    }
    if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) {
      return;
    }
    /* the supervisor went (a re-exec reconnects): its surfaces stay */
    watch_del(h, w);
    close(w->fd);
    for (size_t i = 0; i < sizeof h->ctls / sizeof *h->ctls; i++) {
      if (h->ctls[i] == w) {
        h->ctls[i] = NULL;
      }
    }
    free(w);
    return;
  }
}

/* the input queued, to its surfaces' zones */
static void input(HOST *h) {
  CTUI_EVENT ev;
  CTUI_WL *on;
  while (ctui_wl_dpy_next(h->dpy, &ev, &on)) {
    SURF *sf = on ? ctui_wl_user(on) : NULL;
    if (sf && sf->link && !sf->dead) {
      ctui_link_host_event(sf->link, &ev);
    }
  }
}

/* every surface presented, then closed by the compositor or resized.
 * The moving wipes' next column into *next (0: none); 1 when another
 * round is due at once (a resize to paint, input the present queued) */
static int frame(void **surfs, int n, uint64_t *next) {
  uint64_t now = now_ns();
  int again = 0;
  *next = 0;
  for (int i = 0; i < n; i++) {
    SURF *sf = surfs[i];
    if (sf->dead) {
      continue;
    }
    uint64_t at = 0;
    if (!sf->drawn && now < sf->made_ns + FIRST_WAIT_NS) {
      at = sf->made_ns + FIRST_WAIT_NS; /* shown then at the latest */
    } else {
      ctui_vk_win_present(sf->win, now, &at);
    }
    if (at && (!*next || at < *next)) {
      *next = at;
    }
    /* after the present: Vulkan's may have read a configure */
    if (ctui_wl_closed(sf->wl)) {
      ctui_logf(E_INF, "[CTUI_WM:HOST] - %s: closed by the compositor\n",
                sf->name);
      sf->dead = 1;
      continue;
    }
    int pw, ph, rows, cols;
    if (ctui_wl_size(sf->wl, &pw, &ph)) {
      if (ctui_vk_win_resize(sf->win, &rows, &cols) != 0 ||
          surf_grid(sf, rows, cols) != 0) {
        sf->dead = 1;
        continue;
      }
      cell_learn(sf->host, sf); /* its scale may have come since */
      again = 1;
    }
    again |= ctui_wl_queued(sf->wl) > 0;
  }
  return again;
}

/* the apps' own settings, each as the supervisor's "set" of its surface
 * (on top of what it had; one closing it is reaped next round) */
static void app_sets(HOST *h, void **surfs, int n) {
  char msg[CTUI_WM_HOSTMSG_MAX];
  for (int i = 0; i < n; i++) {
    SURF *sf = surfs[i];
    if (!sf->app_set) {
      continue;
    }
    int len = snprintf(msg, sizeof msg, "set %s\n%s", sf->name, sf->app_set);
    free(sf->app_set);
    sf->app_set = NULL;
    if (!sf->dead && len > 0 && (size_t)len < sizeof msg) {
      ctui_wm_hostctl_msg(h->ctl, msg, (size_t)len, -1);
    }
  }
}

static void reap(HOST *h, void **surfs, int n) {
  for (int i = 0; i < n; i++) {
    SURF *sf = surfs[i];
    if (sf->dead) {
      ctui_wm_hostctl_gone(h->ctl, sf);
      surf_close(h, sf);
    }
  }
}

#define MAX_SURFS 256

static int run(HOST *h) {
  struct epoll_event ev[32];
  void *surfs[MAX_SURFS];
  while (!h->quit) {
    input(h);
    int n = ctui_wm_hostctl_surfaces(h->ctl, surfs, MAX_SURFS);
    app_sets(h, surfs, n);
    n = ctui_wm_hostctl_surfaces(h->ctl, surfs, MAX_SURFS);
    uint64_t next;
    int again = frame(surfs, n, &next);
    reap(h, surfs, n);
    struct itimerspec it = {0};
    it.it_value.tv_sec = (time_t)(next / 1000000000u);
    it.it_value.tv_nsec = (long)(next % 1000000000u);
    timerfd_settime(h->anim_w.fd, TFD_TIMER_ABSTIME, &it, NULL);
    /* a held frame's callback come in (a present read the connection):
     * presented next round, not after the next wake */
    again |= ctui_wl_dpy_flush(h->dpy);
    int k = epoll_wait(h->ep, ev, 32, again ? 0 : -1);
    if (k < 0 && errno != EINTR) {
      ctui_logf(E_ERR, "[CTUI_WM:HOST] - epoll: %s\n", strerror(errno));
      return 1;
    }
    /* the control messages last: one may close a surface whose link has
     * an event in this batch */
    for (int pass = 0; pass < 2; pass++) {
      for (int i = 0; i < k; i++) {
        WATCH *w = ev[i].data.ptr;
        int ctl = w->kind == W_LISTEN || w->kind == W_CTL;
        if (ctl != pass) {
          continue;
        }
        switch (w->kind) {
        case W_LISTEN:
          ctl_accept(h);
          break;
        case W_CTL:
          ctl_read(h, w);
          break;
        case W_DPY:
          if (ctui_wl_dpy_dispatch(h->dpy) < 0) {
            ctui_logf(E_ERR, "[CTUI_WM:HOST] - the compositor's gone\n");
            return 1;
          }
          break;
        case W_REPEAT:
          ctui_wl_dpy_repeat(h->dpy);
          break;
        case W_ANIM: {
          uint64_t x;
          (void)!read(w->fd, &x, sizeof x);
          break;
        }
        case W_SIGNAL: {
          struct signalfd_siginfo si;
          (void)!read(w->fd, &si, sizeof si);
          h->quit = 1;
          break;
        }
        case W_LINK: {
          SURF *sf = w->p;
          if (!sf->dead && ctui_link_host_read(sf->link) < 0) {
            ctui_logf(E_INF, "[CTUI_WM:HOST] - %s: its zone went\n", sf->name);
            sf->dead = 1;
          }
          break;
        }
        }
      }
    }
  }
  return 0;
}

/* the control socket at path: bound fresh, listening */
static int listen_at(const char *path) {
  struct sockaddr_un sa = {.sun_family = AF_UNIX};
  if (strlen(path) >= sizeof sa.sun_path) {
    return -1;
  }
  memcpy(sa.sun_path, path, strlen(path) + 1);
  int fd = socket(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
  unlink(path);
  if (fd < 0 || bind(fd, (struct sockaddr *)&sa, sizeof sa) != 0 ||
      listen(fd, 4) != 0) {
    if (fd >= 0) {
      close(fd);
    }
    return -1;
  }
  return fd;
}

static int usage(void) {
  fprintf(stderr, "usage: ctui-host --socket=PATH [-v]\n");
  return 2;
}

int main(int argc, char **argv) {
  const char *path = NULL;
  int verbosity = E_WRN | E_ERR;
  for (int i = 1; i < argc; i++) {
    if (strncmp(argv[i], "--socket=", 9) == 0 && argv[i][9]) {
      path = argv[i] + 9;
    } else if (strcmp(argv[i], "-v") == 0) {
      verbosity = E_ALL;
    } else {
      return usage();
    }
  }
  if (!path) {
    return usage();
  }
  ctui_log_init(verbosity);
  HOST h = {.ep = -1};
  snprintf(h.family, sizeof h.family, "monospace");
  double size = 11;
  ctui_wm_raster_kitty_font(h.family, sizeof h.family, &size);
  faces_load(&h);
  h.has_pal = ctui_wm_kitty_palette(h.pal) == 0;
  ctui_logf(h.has_pal ? E_INF : E_WRN, "[CTUI_WM:HOST] - %s @ tick %d\n",
            h.has_pal ? "kitty's 16 colours" : "no colours from kitty: xterm's",
            ctui_tick_advance());
  char err[256] = "";
  int rc = 1;
  sigset_t sigs;
  sigemptyset(&sigs);
  sigaddset(&sigs, SIGTERM);
  sigaddset(&sigs, SIGINT);
  sigaddset(&sigs, SIGHUP);
  sigprocmask(SIG_BLOCK, &sigs, NULL);
  signal(SIGPIPE, SIG_IGN);
  h.ep = epoll_create1(EPOLL_CLOEXEC);
  h.dpy = ctui_wl_connect(err, sizeof err);
  if (h.dpy) {
    ctui_wl_dpy_focus_events(h.dpy, 1);
    h.gpu = ctui_vk_gpu_open(h.dpy, err, sizeof err);
  }
  h.ctl = ctui_wm_hostctl_new(&OPS, &h);
  h.listen = (WATCH){.kind = W_LISTEN, .fd = listen_at(path)};
  h.dpy_w = (WATCH){.kind = W_DPY, .fd = h.dpy ? ctui_wl_dpy_fd(h.dpy) : -1};
  h.repeat_w = (WATCH){.kind = W_REPEAT,
                       .fd = h.dpy ? ctui_wl_dpy_repeat_fd(h.dpy) : -1};
  h.anim_w = (WATCH){
      .kind = W_ANIM,
      .fd = timerfd_create(CLOCK_MONOTONIC, TFD_NONBLOCK | TFD_CLOEXEC)};
  h.sig_w = (WATCH){.kind = W_SIGNAL,
                    .fd = signalfd(-1, &sigs, SFD_NONBLOCK | SFD_CLOEXEC)};
  if (!h.dpy || !h.gpu) {
    ctui_logf(E_ERR, "[CTUI_WM:HOST] - %s\n", err);
    fprintf(stderr, "ctui-host: %s\n", err);
  } else if (h.ep < 0 || !h.ctl || h.listen.fd < 0 || h.anim_w.fd < 0 ||
             h.sig_w.fd < 0) {
    ctui_logf(E_ERR, "[CTUI_WM:HOST] - can't listen at %s\n", path);
    fprintf(stderr, "ctui-host: can't listen at %s\n", path);
  } else {
    WATCH *ws[] = {&h.listen, &h.dpy_w, &h.repeat_w, &h.anim_w, &h.sig_w};
    for (size_t i = 0; i < sizeof ws / sizeof *ws; i++) {
      watch_add(&h, ws[i]);
    }
    ctui_logf(E_INF,
              "[CTUI_WM:HOST] - listening at %s, fallback font \"%s\" "
              "@ tick %d\n",
              path, h.family, ctui_tick_advance());
    rc = run(&h);
  }
  ctui_wm_hostctl_free(h.ctl);
  for (size_t i = 0; i < sizeof h.ctls / sizeof *h.ctls; i++) {
    if (h.ctls[i]) {
      close(h.ctls[i]->fd);
      free(h.ctls[i]);
    }
  }
  for (int i = 0; i < h.nfonts; i++) {
    ctui_wm_raster_free(h.fonts[i].r);
  }
  faces_free(&h);
  if (h.listen.fd >= 0) {
    close(h.listen.fd);
    unlink(path);
  }
  ctui_vk_gpu_close(h.gpu);
  if (h.dpy) {
    ctui_wl_disconnect(h.dpy);
  }
  ctui_logf(E_INF, "[CTUI_WM:HOST] - done @ tick %d\n", ctui_tick_advance());
  ctui_log_shutdown();
  return rc;
}
