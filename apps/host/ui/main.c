/* ctui-host: the panel host (notes/kittyless.md z5). The zones whose
 * config says "renderer": "ctui" are drawn here instead of in a shared
 * kitty: a layer surface each, painted by ctui's Vulkan backend on one
 * device for them all, each linked to its zone process by ctui's
 * src/link/ (the zone's frames, images and default colours in, its input
 * out). The supervisor asks for the surfaces over a control socket
 * (base/hostmsg.h, apps/host/hostctl.h); what the built-in font lacks
 * comes from fontconfig + freetype (the lock's raster.c, kitty.conf's
 * family first), emoji in colour -- sequences shaped by HarfBuzz -- from
 * the colour emoji font (the lock's emoji.c); the 16 colours from kitty's
 * theme, the padding from the zone's config, as a kitty would draw them. An app
 * may ask for a window of its own the same way (z8: "window app/..."), its
 * frames over the link as a zone's: an xdg toplevel beside the layers, on the
 * same device, so the app keeps none (ctui's link/hostwin.h).
 *
 *   ctui-host --socket=PATH [-v]
 *
 * One process, its own binary: Vulkan and freetype stay out of the
 * ctui-wm binary every zone runs. Signals, epoll, timerfd: POSIX + Linux */
#define _GNU_SOURCE

#define CELL_OUTPUTS 8 /* the outputs a cell is kept for */

#include "base/kittyconf.h"
#include "hostctl.h"

#include "emoji.h"
#include "link/link.h"
#include "link/wire.h" /* CTUI_LINK_VERSION: a handoff's links' format */
#include "raster.h"
#include "vk/present.h"
#include "wl/layer.h"
#include "json/buf.h"

#include "ctui.h"

#include <dirent.h>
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
  /* no surface for now (win and wl NULL), the link kept: parked by the
   * supervisor (its monitor gone) until an attach, else closed at
   * gone_ns -- the compositor closed it and the supervisor hasn't said */
  int parked;
  uint64_t gone_ns;
} SURF;

/* the longest a new surface waits for its app's first frame before it
 * shows what it has (a zone stuck starting still shows) */
#define FIRST_WAIT_NS 100000000u
/* how long a surface the compositor closed keeps its link for the
 * supervisor's park (its monitor unplugged), else it closes */
#define GONE_WAIT_NS 4000000000u

static uint64_t now_ns(void);

/* a fallback font at one size: the provider's, per em */
typedef struct {
  float em;
  CTUI_WM_RASTER *r;
} FONT;

struct HOST {
  const char *path; /* the control socket's */
  int verbose;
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
  /* the colour emoji font, opened the first time one is asked */
  CTUI_WM_EMOJI *emoji;
  int emoji_tried;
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
  /* drag and drop (ctui's wl dnd): the compositor has it; the surface a
   * drag is over, the one a drag of ours came from */
  int dnd;
  SURF *dnd_over, *dnd_from;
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

/* a width-2 glyph or a sequence in colour where the emoji font has it
 * (中 it lacks: the family's, then its fallbacks'); a sequence not had
 * whole goes back (ctui then asks for its first codepoint), anything
 * else as coverage */
static int provide(void *ctx, const CTUI_VK_GLYPH_ASK *a) {
  HOST *h = ctx;
  int w = a->cells * a->gw;
  if (a->cells == 2 || a->n > 1) {
    if (!h->emoji_tried) {
      h->emoji_tried = 1;
      h->emoji = ctui_wm_emoji_open();
    }
    if (h->emoji && ctui_wm_emoji_draw(h->emoji, a->cps, a->n, a->rgba, w,
                                       a->gh, a->base) == 0) {
      return CTUI_VK_GLYPH_COLOR;
    }
  }
  if (a->n > 1) {
    return -1;
  }
  CTUI_WM_RASTER *r = font_at(h, a->em);
  return r && ctui_wm_raster_coverage(r, a->cps[0], a->cov, w, a->gh,
                                      a->base) == 0
             ? CTUI_VK_GLYPH_COV
             : -1;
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

/* the Wayland surface and its painter gone, the link kept */
static void surf_unmake(SURF *sf) {
  ctui_vk_win_free(sf->win);
  if (sf->wl) {
    ctui_wl_close(sf->wl);
  }
  sf->win = NULL;
  sf->wl = NULL;
  sf->drawn = 0;
}

static void surf_free(SURF *sf) {
  if (sf->host->dnd_over == sf) {
    sf->host->dnd_over = NULL;
    ctui_wl_dnd_finish(sf->host->dpy, 0);
  }
  if (sf->host->dnd_from == sf) {
    sf->host->dnd_from = NULL;
    ctui_wl_dnd_cancel(sf->host->dpy);
  }
  if (sf->link) {
    watch_del(sf->host, &sf->watch);
    ctui_link_host_free(sf->link);
  }
  surf_unmake(sf);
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

static const CTUI_SCREEN_SINK SURF_SINK = {.frame = surf_frame};

/* sf's Wayland surface and painter at s, its grid's size into rows x
 * cols: 0, or -1 with why in err */
static int surf_surface(SURF *sf, const CTUI_WM_HOSTSET *s, int *rows,
                        int *cols, char *err, size_t cap) {
  HOST *h = sf->host;
  snprintf(sf->output, sizeof sf->output, "%s", s->output);
  snprintf(sf->ns, sizeof sf->ns, "%s", s->ns);
  memset(sf->pad, 0, sizeof sf->pad);
  CTUI_WL_LAYER l;
  layer_of(h, s, &l);
  sf->window = s->window;
  if (s->window) {
    /* its size as a free panel's would be (px, or cells of the last cell
     * learned and the padding), 1024 x 640 when not said */
    snprintf(sf->title, sizeof sf->title, "%s", s->title);
    sf->wl =
        ctui_wl_window(h->dpy, s->title[0] ? s->title : sf->name,
                       s->app_id[0] ? s->app_id : "ctui-wm",
                       l.w > 0 ? l.w : 1024, l.h > 0 ? l.h : 640, err, cap);
  } else {
    sf->wl = ctui_wl_layer(h->dpy, &l, err, cap);
  }
  if (sf->wl) {
    ctui_wl_set_user(sf->wl, sf);
    sf->win = ctui_vk_win_new(h->gpu, sf->wl, rows, cols, err, cap);
  }
  if (!sf->win) {
    surf_unmake(sf);
    return -1;
  }
  CTUI_VK *vk = ctui_vk_win_vk(sf->win);
  ctui_vk_set_glyph_fn(vk, provide, h);
  faces_set(h, vk);
  if (h->has_pal) {
    ctui_vk_set_palette(vk, h->pal);
    /* the default cell's, as in a kitty, until the zone says its own */
    ctui_vk_set_default(vk, h->pal[CTUI_WM_KITTY_FG], h->pal[CTUI_WM_KITTY_BG]);
  }
  ctui_vk_set_opacity(vk, (unsigned)s->alpha);
  if (surf_pad(sf, s, rows, cols) != 0) {
    snprintf(err, cap, "no painter at its padding");
    surf_unmake(sf);
    return -1;
  }
  if (cell_learn(h, sf) && !s->window && (s->columns_cells || s->lines_cells)) {
    /* asked at a guessed cell: again at the real one */
    layer_of(h, s, &l);
    ctui_wl_layer_set(sf->wl, &l);
  }
  sf->made_ns = now_ns();
  return 0;
}

/* --- drag and drop: the compositor's over a surface, to its app (kitty
 * would tell its programs with OSC 72: ctui-term does, from these) --- */

static void surf_dnd_tell(SURF *sf, uint32_t kind, const char *mimes, int fd) {
  CTUI_LINK_DND m = {.kind = kind};
  if (sf->link) {
    ctui_link_host_dnd(sf->link, &m, mimes, fd);
  }
}

/* the app's: what it takes of the drag over it, the drop's data, a drag of
 * its own */
static void surf_dnd(void *ctx, const CTUI_LINK_DND *m, const char *mimes) {
  SURF *sf = ctx;
  HOST *h = sf->host;
  if (!sf->wl) {
    return;
  }
  switch (m->kind) {
  case CTUI_LINK_DND_ACCEPT:
    if (h->dnd_over == sf) {
      ctui_wl_dnd_accept(h->dpy, mimes, m->action);
    }
    break;
  case CTUI_LINK_DND_RECEIVE: {
    int fd = h->dnd_over == sf ? ctui_wl_dnd_receive(h->dpy, mimes) : -1;
    CTUI_LINK_DND a = {.kind = CTUI_LINK_DND_DATA, .tag = m->tag};
    ctui_link_host_dnd(sf->link, &a, mimes, fd);
    if (fd >= 0) {
      close(fd);
    }
    break;
  }
  case CTUI_LINK_DND_FINISH:
    if (h->dnd_over == sf) {
      ctui_wl_dnd_finish(h->dpy, m->action);
      h->dnd_over = NULL;
    }
    break;
  case CTUI_LINK_DND_START:
    if (ctui_wl_dnd_start(sf->wl, mimes, m->actions) == 0) {
      h->dnd_from = sf;
      surf_dnd_tell(sf, CTUI_LINK_DND_S_STARTED, NULL, -1);
    } else {
      surf_dnd_tell(sf, CTUI_LINK_DND_S_CANCELLED, NULL, -1);
    }
    break;
  case CTUI_LINK_DND_CANCEL:
    if (h->dnd_from == sf) {
      ctui_wl_dnd_cancel(h->dpy);
      h->dnd_from = NULL;
    }
    break;
  default:
    break;
  }
}

static void dnd_event(void *ctx, const CTUI_WL_DND_EVENT *e) {
  HOST *h = ctx;
  SURF *sf = e->on ? ctui_wl_user(e->on) : NULL;
  if (sf && (sf->dead || !sf->link)) {
    sf = NULL;
  }
  uint32_t kind = 0;
  switch (e->kind) {
  case CTUI_WL_DND_ENTER:
    h->dnd_over = sf;
    kind = CTUI_LINK_DND_ENTER;
    break;
  case CTUI_WL_DND_MOTION:
    kind = CTUI_LINK_DND_MOTION;
    break;
  case CTUI_WL_DND_LEAVE:
    if (h->dnd_over == sf) {
      h->dnd_over = NULL;
    }
    kind = CTUI_LINK_DND_LEAVE;
    break;
  case CTUI_WL_DND_DROP:
    if (!sf) {
      ctui_wl_dnd_finish(h->dpy, 0); /* its app's gone: refused */
      return;
    }
    kind = CTUI_LINK_DND_DROP;
    break;
  case CTUI_WL_DND_S_TARGET:
    kind = CTUI_LINK_DND_S_TARGET;
    break;
  case CTUI_WL_DND_S_ACTION:
    kind = CTUI_LINK_DND_S_ACTION;
    break;
  case CTUI_WL_DND_S_DROPPED:
    kind = CTUI_LINK_DND_S_DROPPED;
    break;
  case CTUI_WL_DND_S_FINISHED:
  case CTUI_WL_DND_S_CANCELLED:
    if (h->dnd_from == sf) {
      h->dnd_from = NULL;
    }
    kind = e->kind == CTUI_WL_DND_S_FINISHED ? CTUI_LINK_DND_S_FINISHED
                                             : CTUI_LINK_DND_S_CANCELLED;
    break;
  default:
    return;
  }
  if (!sf) {
    return;
  }
  CTUI_LINK_DND m = {.kind = kind,
                     .actions = e->actions,
                     .row = e->row,
                     .col = e->col,
                     .px = (int32_t)e->px,
                     .py = (int32_t)e->py};
  ctui_link_host_dnd(sf->link, &m, e->mimes, -1);
}

/* the compositor wants our drag's data: the app writes it into fd */
static void dnd_send(void *ctx, CTUI_WL *on, const char *mime, int fd) {
  (void)ctx;
  SURF *sf = on ? ctui_wl_user(on) : NULL;
  if (sf && !sf->dead) {
    surf_dnd_tell(sf, CTUI_LINK_DND_SEND, mime, fd);
  }
  close(fd);
}

static const CTUI_WL_DND_OPS DND_OPS = {.event = dnd_event, .send = dnd_send};

/* the app told the host does drag and drop, after a grid */
static void surf_dnd_can(SURF *sf) {
  if (sf->host->dnd) {
    surf_dnd_tell(sf, CTUI_LINK_DND_CAN, NULL, -1);
  }
}

/* where the link's calls go: the painter while sf has one, else only its
 * app's own messages (frames acked into nothing, images dropped: its app
 * sends them again at the attach) */
static void surf_sinks(SURF *sf, CTUI_LINK_HOST_SINKS *k) {
  *k = (CTUI_LINK_HOST_SINKS){.app = surf_app, .dnd = surf_dnd, .ctx = sf};
  if (sf->win) {
    CTUI_VK *vk = ctui_vk_win_vk(sf->win);
    k->screen = &SURF_SINK;
    k->screen_ctx = sf;
    k->gfx = ctui_vk_gfx_sink();
    k->gfx_ctx = vk;
    k->set_default = set_default;
    k->pointer = surf_pointer;
  }
}

static void surf_watch(SURF *sf) {
  sf->watch =
      (WATCH){.kind = W_LINK, .fd = ctui_link_host_fd(sf->link), .p = sf};
  watch_add(sf->host, &sf->watch);
}

static void *surf_make(void *ctx, const char *name, const CTUI_WM_HOSTSET *s,
                       int fd) {
  HOST *h = ctx;
  SURF *sf = calloc(1, sizeof *sf);
  if (!sf) {
    close(fd);
    return NULL;
  }
  sf->host = h;
  snprintf(sf->name, sizeof sf->name, "%s", name);
  char err[256] = "";
  int rows = 0, cols = 0;
  if (surf_surface(sf, s, &rows, &cols, err, sizeof err) == 0) {
    CTUI_LINK_HOST_SINKS sinks;
    surf_sinks(sf, &sinks);
    sf->link = ctui_link_host_new(fd, &sinks);
    fd = -1;
  }
  if (fd >= 0) {
    close(fd);
  }
  if (sf->link) {
    surf_dnd_can(sf); /* before the grid: the app takes it while it starts */
  }
  if (!sf->link || surf_grid(sf, rows, cols) != 0) {
    ctui_logf(E_ERR, "[CTUI_WM:HOST] - %s: no surface: %s\n", name,
              err[0] ? err : "its link didn't start");
    surf_free(sf);
    return NULL;
  }
  surf_watch(sf);
  ctui_logf(E_INF, "[CTUI_WM:HOST] - %s: a %s on %s, %dx%d cells @ tick %d\n",
            name, s->window ? "window" : "surface",
            s->output[0] ? s->output : "?", cols, rows, ctui_tick_advance());
  return sf;
}

/* no surface for now, the link kept (its frames into nothing) */
static void surf_detach(SURF *sf) {
  if (!sf->win) {
    return;
  }
  surf_unmake(sf);
  CTUI_LINK_HOST_SINKS sinks;
  surf_sinks(sf, &sinks);
  ctui_link_host_set_sinks(sf->link, &sinks);
  ctui_logf(E_INF, "[CTUI_WM:HOST] - %s: no surface for now @ tick %d\n",
            sf->name, ctui_tick_advance());
}

/* the surface made again at s for the link kept: the app told to send it
 * all again, a grid at the new size. 0, or -1 (the surface closes) */
static int surf_attach(SURF *sf, const CTUI_WM_HOSTSET *s) {
  char err[256] = "";
  int rows = 0, cols = 0;
  if (surf_surface(sf, s, &rows, &cols, err, sizeof err) != 0) {
    ctui_logf(E_ERR, "[CTUI_WM:HOST] - %s: no surface again: %s\n", sf->name,
              err);
    return -1;
  }
  CTUI_LINK_HOST_SINKS sinks;
  surf_sinks(sf, &sinks);
  ctui_link_host_set_sinks(sf->link, &sinks);
  sf->parked = 0;
  sf->gone_ns = 0;
  if (ctui_link_host_reset(sf->link) != 0) {
    return -1;
  }
  surf_dnd_can(sf); /* after the reset (which forgets it), before the grid */
  if (surf_grid(sf, rows, cols) != 0) {
    return -1;
  }
  ctui_logf(E_INF,
            "[CTUI_WM:HOST] - %s: its %s again on %s, %dx%d cells @ tick %d\n",
            sf->name, s->window ? "window" : "surface",
            s->output[0] ? s->output : "?", cols, rows, ctui_tick_advance());
  return 0;
}

static int surf_set(void *ctx, void *p, const CTUI_WM_HOSTSET *s) {
  (void)ctx;
  SURF *sf = p;
  if (!sf->win) {
    return 0; /* kept in the table, for the attach */
  }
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

static int surf_reattach(void *ctx, void *p, const CTUI_WM_HOSTSET *s) {
  SURF *sf = p;
  if (sf->win) {
    /* never lost: the settings as a set's */
    return surf_set(ctx, sf, s);
  }
  return surf_attach(sf, s);
}

static void surf_park(void *ctx, void *p) {
  (void)ctx;
  SURF *sf = p;
  surf_detach(sf);
  sf->parked = 1;
  sf->gone_ns = 0;
  ctui_logf(E_INF, "[CTUI_WM:HOST] - %s: parked @ tick %d\n", sf->name,
            ctui_tick_advance());
}

static void host_exec(void *ctx);

static const CTUI_WM_HOSTCTL_OPS OPS = {.make = surf_make,
                                        .set = surf_set,
                                        .close = surf_close,
                                        .attach = surf_reattach,
                                        .park = surf_park,
                                        .exec = host_exec};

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
    if (!sf->win) {
      /* detached: closed once the supervisor didn't park it in time */
      if (!sf->parked && sf->gone_ns && now >= sf->gone_ns) {
        ctui_logf(E_INF, "[CTUI_WM:HOST] - %s: not parked: closed\n", sf->name);
        sf->dead = 1;
      } else if (!sf->parked && sf->gone_ns &&
                 (!*next || sf->gone_ns < *next)) {
        *next = sf->gone_ns;
      }
      continue;
    }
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
      if (sf->window) {
        sf->dead = 1; /* its user closed it */
      } else {
        /* its monitor gone, likely: the supervisor parks it or not */
        surf_detach(sf);
        sf->gone_ns = now + GONE_WAIT_NS;
        again = 1;
      }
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

/* --- the handoff: the next binary in this process --- */

static void fd_inherit(int fd, int yes) {
  int fl = fcntl(fd, F_GETFD);
  if (fd >= 0 && fl >= 0) {
    fcntl(fd, F_SETFD, yes ? fl & ~FD_CLOEXEC : fl | FD_CLOEXEC);
  }
}

/* every fd from 3 up close-on-exec: the libraries' that aren't (the
 * driver's pipe) would pile up an exec at a time */
static void cloexec_all(void) {
  DIR *d = opendir("/proc/self/fd");
  if (!d) {
    return;
  }
  int own = dirfd(d);
  for (struct dirent *e; (e = readdir(d));) {
    int fd = atoi(e->d_name);
    if (fd > 2 && fd != own) {
      fd_inherit(fd, 0);
    }
  }
  closedir(d);
}

/* every fd a handoff passes on: inherited by the exec or not */
static void handoff_fds(HOST *h, int yes) {
  fd_inherit(h->listen.fd, yes);
  for (size_t i = 0; i < sizeof h->ctls / sizeof *h->ctls; i++) {
    if (h->ctls[i]) {
      fd_inherit(h->ctls[i]->fd, yes);
    }
  }
  const char *name;
  const CTUI_WM_HOSTSET *set;
  void *p;
  for (int i = 0; ctui_wm_hostctl_entry(h->ctl, i, &name, &set, &p) == 0; i++) {
    fd_inherit(ctui_link_host_fd(((SURF *)p)->link), yes);
  }
}

/* the handoff's text into fd: the links' format, the sockets, then each
 * surface: "surf FD KIND STATE NAME", its settings' lines, "." */
static int handoff_write(HOST *h, int fd) {
  CTUI_BUF b = {0};
  char line[CTUI_WM_HOSTMSG_MAX + 256];
  int n = snprintf(line, sizeof line, "ctui-host-handoff 1 %u %zu\nlisten %d\n",
                   CTUI_LINK_VERSION, sizeof(CTUI_CELL), h->listen.fd);
  ctui_buf_add(&b, line, (size_t)n);
  for (size_t i = 0; i < sizeof h->ctls / sizeof *h->ctls; i++) {
    if (h->ctls[i]) {
      n = snprintf(line, sizeof line, "ctl %d\n", h->ctls[i]->fd);
      ctui_buf_add(&b, line, (size_t)n);
    }
  }
  const char *name;
  const CTUI_WM_HOSTSET *set;
  void *p;
  for (int i = 0; ctui_wm_hostctl_entry(h->ctl, i, &name, &set, &p) == 0; i++) {
    SURF *sf = p;
    char lines[CTUI_WM_HOSTMSG_MAX];
    if (sf->dead || ctui_wm_hostset_lines(set, lines, sizeof lines) < 0) {
      continue; /* its zone starts again */
    }
    const char *state = sf->win ? "attached" : sf->parked ? "parked" : "gone";
    n = snprintf(line, sizeof line, "surf %d %s %s %s\n%s.\n",
                 ctui_link_host_fd(sf->link),
                 set->window ? "window" : "surface", state, name, lines);
    if (n < 0 || (size_t)n >= sizeof line) {
      continue;
    }
    ctui_buf_add(&b, line, (size_t)n);
  }
  int ok = b.s && write(fd, b.s, b.len) == (ssize_t)b.len &&
           lseek(fd, 0, SEEK_SET) == 0;
  free(b.s);
  return ok ? 0 : -1;
}

/* the binary this process runs, as it's named on disk now (a new build
 * installed over it: the new one) */
static int exe_path(char *out, size_t cap) {
  ssize_t n = readlink("/proc/self/exe", out, cap - 1);
  if (n <= 0) {
    return -1;
  }
  out[n] = '\0';
  static const char gone[] = " (deleted)";
  size_t len = (size_t)n, g = sizeof gone - 1;
  if (len > g && strcmp(out + len - g, gone) == 0) {
    out[len - g] = '\0';
  }
  return access(out, X_OK);
}

static void host_exec(void *ctx) {
  HOST *h = ctx;
  char exe[4096], arg_sock[4200], arg_hand[64];
  int fd = -1;
  if (exe_path(exe, sizeof exe) != 0 ||
      (fd = memfd_create("ctui-host-handoff", 0)) < 0 ||
      handoff_write(h, fd) != 0) {
    ctui_logf(E_ERR, "[CTUI_WM:HOST] - exec: no handoff (%s)\n",
              strerror(errno));
    if (fd >= 0) {
      close(fd);
    }
    return;
  }
  snprintf(arg_sock, sizeof arg_sock, "--socket=%s", h->path);
  snprintf(arg_hand, sizeof arg_hand, "--handoff=%d", fd);
  char *argv[] = {exe, arg_sock, arg_hand, h->verbose ? "-v" : NULL, NULL};
  ctui_logf(E_INF,
            "[CTUI_WM:HOST] - exec %s, %d surface(s) handed on @ tick %d\n",
            exe, ctui_wm_hostctl_count(h->ctl), ctui_tick_advance());
  cloexec_all();
  handoff_fds(h, 1);
  fd_inherit(fd, 1);
  /* the signals blocked for signalfd stay blocked across the exec, as the
   * new image's main() wants them */
  execv(exe, argv);
  int e = errno;
  handoff_fds(h, 0);
  close(fd);
  ctui_logf(E_ERR, "[CTUI_WM:HOST] - exec %s: %s: going on as before\n", exe,
            strerror(e));
}

/* a handoff's surface: its link adopted (the HELLO said to the host
 * before), its surface made again unless it had none */
static void handoff_surf(HOST *h, int fd, const char *kind, const char *state,
                         const char *name, const char *lines, int compat) {
  char msg[CTUI_WM_HOSTMSG_MAX + 256], err[160];
  CTUI_WM_HOSTMSG_OP op;
  char nm[CTUI_WM_HOSTMSG_NAME];
  CTUI_WM_HOSTSET set;
  ctui_wm_hostset_init(&set);
  int n = snprintf(msg, sizeof msg, "%s %s\n%s", kind, name, lines);
  if (!compat || n < 0 || (size_t)n >= sizeof msg ||
      ctui_wm_hostmsg_parse(msg, (size_t)n, &op, nm, &set, err, sizeof err) !=
          0) {
    ctui_logf(E_WRN,
              "[CTUI_WM:HOST] - %s: not taken over (%s): its zone "
              "starts again\n",
              name, compat ? err : "another link format");
    close(fd);
    return;
  }
  SURF *sf = calloc(1, sizeof *sf);
  if (!sf) {
    close(fd);
    return;
  }
  sf->host = h;
  snprintf(sf->name, sizeof sf->name, "%s", nm);
  fd_inherit(fd, 0);
  CTUI_LINK_HOST_SINKS sinks;
  surf_sinks(sf, &sinks);
  sf->link = ctui_link_host_adopt(fd, &sinks);
  if (!sf->link) {
    free(sf);
    return;
  }
  surf_watch(sf);
  if (strcmp(state, "attached") == 0) {
    if (surf_attach(sf, &set) != 0) {
      surf_free(sf);
      return;
    }
  } else if (strcmp(state, "parked") == 0) {
    sf->parked = 1;
  } else {
    sf->gone_ns = now_ns() + GONE_WAIT_NS;
  }
  if (ctui_wm_hostctl_adopt(h->ctl, nm, &set, sf) != 0) {
    surf_free(sf);
  }
}

/* the handoff in fd (the last image's) taken: its sockets and surfaces.
 * 0, or -1 (nothing usable: the host starts as new) */
static int handoff_take(HOST *h, int fd) {
  struct stat st;
  char *buf = NULL;
  if (fstat(fd, &st) != 0 || st.st_size <= 0 || st.st_size > (1 << 24) ||
      !(buf = malloc((size_t)st.st_size + 1)) ||
      pread(fd, buf, (size_t)st.st_size, 0) != st.st_size) {
    free(buf);
    close(fd);
    return -1;
  }
  close(fd);
  buf[st.st_size] = '\0';
  unsigned ver = 0;
  size_t cell = 0;
  int listen = -1;
  if (sscanf(buf, "ctui-host-handoff 1 %u %zu\nlisten %d", &ver, &cell,
             &listen) != 3 ||
      listen < 0) {
    free(buf);
    return -1;
  }
  int compat = ver == CTUI_LINK_VERSION && cell == sizeof(CTUI_CELL);
  h->listen.fd = listen;
  fd_inherit(listen, 0);
  int surfs = 0;
  for (char *line = strchr(buf, '\n') + 1; line && *line;) {
    char *next = strchr(line, '\n');
    if (next) {
      *next++ = '\0';
    }
    int cfd;
    char kind[16], state[16], name[CTUI_WM_HOSTMSG_NAME];
    if (sscanf(line, "ctl %d", &cfd) == 1) {
      fd_inherit(cfd, 0);
      for (size_t i = 0; i < sizeof h->ctls / sizeof *h->ctls; i++) {
        if (!h->ctls[i] && (h->ctls[i] = calloc(1, sizeof(WATCH)))) {
          *h->ctls[i] = (WATCH){.kind = W_CTL, .fd = cfd};
          watch_add(h, h->ctls[i]);
          cfd = -1;
          break;
        }
      }
      if (cfd >= 0) {
        close(cfd);
      }
    } else if (sscanf(line, "surf %d %15s %15s %159s", &cfd, kind, state,
                      name) == 4) {
      /* its settings up to the "." */
      char *lines = next, *end = next;
      while (end && *end && strncmp(end, ".\n", 2) != 0 &&
             strcmp(end, ".") != 0) {
        char *nl = strchr(end, '\n');
        end = nl ? nl + 1 : NULL;
      }
      if (!end || !*end) {
        close(cfd);
        break;
      }
      *end = '\0';
      next = end[1] == '\n' ? end + 2 : NULL;
      handoff_surf(h, cfd, kind, state, name, lines ? lines : "", compat);
      surfs++;
    }
    line = next;
  }
  ctui_logf(E_INF,
            "[CTUI_WM:HOST] - taken over: %d surface(s), %d held @ tick %d\n",
            surfs, ctui_wm_hostctl_count(h->ctl), ctui_tick_advance());
  free(buf);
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
  fprintf(stderr, "usage: ctui-host --socket=PATH [--handoff=FD] [-v]\n");
  return 2;
}

int main(int argc, char **argv) {
  const char *path = NULL;
  int verbosity = E_WRN | E_ERR, handoff = -1;
  for (int i = 1; i < argc; i++) {
    if (strncmp(argv[i], "--socket=", 9) == 0 && argv[i][9]) {
      path = argv[i] + 9;
    } else if (strncmp(argv[i], "--handoff=", 10) == 0) {
      handoff = atoi(argv[i] + 10);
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
  HOST h = {.ep = -1, .path = path, .verbose = verbosity == E_ALL};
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
  /* fine scroll from the compositor; each link hands it on to an app
   * that asks (CTUI_LINK_SCROLL_WANT), whole clicks to every other */
  ctui_mouse_scroll_fine();
  if (h.dpy) {
    ctui_wl_dpy_focus_events(h.dpy, 1);
    h.dnd = ctui_wl_dnd_init(h.dpy, &DND_OPS, &h) == 0;
    h.gpu = ctui_vk_gpu_open(h.dpy, err, sizeof err);
  }
  h.ctl = ctui_wm_hostctl_new(&OPS, &h);
  h.listen = (WATCH){.kind = W_LISTEN, .fd = -1};
  /* the last image's sockets and surfaces (a re-exec), else a new socket */
  if (handoff < 0 || !h.dpy || !h.gpu || h.ep < 0 || !h.ctl ||
      handoff_take(&h, handoff) != 0) {
    if (handoff >= 0) {
      ctui_logf(E_WRN, "[CTUI_WM:HOST] - the handoff unusable: as new\n");
    }
    h.listen.fd = listen_at(path);
  }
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
  ctui_wm_emoji_free(h.emoji);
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
