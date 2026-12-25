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

static void watch_add(HOST *host, WATCH *watch) {
  struct epoll_event event = {.events = EPOLLIN, .data.ptr = watch};
  if (epoll_ctl(host->ep, EPOLL_CTL_ADD, watch->fd, &event) != 0) {
    ctui_logf(E_ERR, "[CTUI_WM:HOST] - epoll for fd %d: %s\n", watch->fd,
              strerror(errno));
  }
}

static void watch_del(HOST *host, WATCH *watch) {
  epoll_ctl(host->ep, EPOLL_CTL_DEL, watch->fd, NULL);
}

/* --- the styled faces --- */

/* the family's bold / italic files mapped, where it has them as fonts of
 * their own (else bold stays the painter's smear, italic upright) */
static void faces_load(HOST *host) {
  static const char *const what[3] = {"bold", "italic", "bold italic"};
  for (int i = 0; i < 3; i++) {
    char path[4096];
    int bold = (i + 1) & 1;
    int italic = (i + 1) & 2;

    if (ctui_wm_raster_face_file(host->family, bold, italic, path,
                                 sizeof path) != 0) {
      ctui_logf(E_INF, "[CTUI_WM:HOST] - \"%s\" has no %s face of its own\n",
                host->family, what[i]);
      continue;
    }

    int fd = open(path, O_RDONLY | O_CLOEXEC);
    struct stat file_info;
    void *mapped = MAP_FAILED;

    if (fd >= 0 && fstat(fd, &file_info) == 0 && file_info.st_size > 0) {
      mapped =
          mmap(NULL, (size_t)file_info.st_size, PROT_READ, MAP_PRIVATE, fd, 0);
    }

    if (fd >= 0) {
      close(fd);
    }

    if (mapped == MAP_FAILED) {
      ctui_logf(E_WRN, "[CTUI_WM:HOST] - %s face %s unreadable\n", what[i],
                path);
      continue;
    }

    host->faces[i].data = mapped;
    host->faces[i].size = (size_t)file_info.st_size;
    ctui_logf(E_INF, "[CTUI_WM:HOST] - %s face %s\n", what[i], path);
  }
}

static void faces_set(const HOST *host, CTUI_VK *vulkan) {
  static const unsigned attrs[3] = {CTUI_ATTR_BOLD, CTUI_ATTR_ITALIC,
                                    CTUI_ATTR_BOLD | CTUI_ATTR_ITALIC};
  for (int i = 0; i < 3; i++) {
    if (host->faces[i].data) {
      ctui_vk_set_face(vulkan, attrs[i], host->faces[i].data,
                       host->faces[i].size);
    }
  }
}

static void faces_free(HOST *host) {
  for (int i = 0; i < 3; i++) {
    if (host->faces[i].data) {
      munmap(host->faces[i].data, host->faces[i].size);
    }
  }
}

/* --- what the font lacks --- */

static CTUI_WM_RASTER *font_at(HOST *host, float em_px) {
  for (int i = 0; i < host->nfonts; i++) {
    if (fabsf(host->fonts[i].em - em_px) < 0.01f) {
      return host->fonts[i].r;
    }
  }

  /* a handful of scales at most (one an output); the oldest goes */
  if (host->nfonts == (int)(sizeof host->fonts / sizeof *host->fonts)) {
    ctui_wm_raster_free(host->fonts[0].r);
    memmove(host->fonts, host->fonts + 1,
            (size_t)(host->nfonts - 1) * sizeof *host->fonts);
    host->nfonts--;
  }

  CTUI_WM_RASTER *raster = ctui_wm_raster_open(host->family, em_px);
  host->fonts[host->nfonts++] = (FONT){em_px, raster};
  return raster;
}

/* a width-2 glyph or a sequence in colour where the emoji font has it
 * (中 it lacks: the family's, then its fallbacks'); a sequence not had
 * whole goes back (ctui then asks for its first codepoint), anything
 * else as coverage */
static int provide(void *ctx, const CTUI_VK_GLYPH_ASK *ask) {
  HOST *host = ctx;
  int w = ask->cells * ask->gw;

  if (ask->cells == 2 || ask->n > 1) {
    if (!host->emoji_tried) {
      host->emoji_tried = 1;
      host->emoji = ctui_wm_emoji_open();
    }

    if (host->emoji &&
        ctui_wm_emoji_draw(host->emoji, ask->cps, ask->n, ask->rgba, w, ask->gh,
                           ask->base) == 0) {
      return CTUI_VK_GLYPH_COLOR;
    }
  }

  if (ask->n > 1) {
    return -1;
  }

  CTUI_WM_RASTER *raster = font_at(host, ask->em);
  return raster && ctui_wm_raster_coverage(raster, ask->cps[0], ask->cov, w,
                                           ask->gh, ask->base) == 0
             ? CTUI_VK_GLYPH_COV
             : -1;
}

/* --- a surface --- */

/* the cell learned on output (the last learned anywhere, else none) */
static int cell_on(const HOST *host, const char *output) {
  for (int i = 1; i <= host->ncells; i++) {
    if (strcmp(host->cells[i].output, output) == 0) {
      return i;
    }
  }

  return 0;
}

static void layer_of(const HOST *host, const CTUI_WM_HOSTSET *hosts,
                     CTUI_WL_LAYER *wl_layer) {
  CTUI_WM_HOSTLAYER hostlayer;
  int cell_at = cell_on(host, hosts->output);

  ctui_wm_hostset_layer(hosts, host->cells[cell_at].w, host->cells[cell_at].h,
                        host->cells[cell_at].s120, &hostlayer);
  *wl_layer = (CTUI_WL_LAYER){.output = hosts->output[0] ? hosts->output : NULL,
                              .ns = hosts->ns[0] ? hosts->ns : "ctui-wm",
                              .layer = hosts->layer,
                              .anchor = hostlayer.anchor,
                              .w = hostlayer.w,
                              .h = hostlayer.h,
                              .margin_top = hostlayer.margin[0],
                              .margin_right = hostlayer.margin[1],
                              .margin_bottom = hostlayer.margin[2],
                              .margin_left = hostlayer.margin[3],
                              .exclusive = hostlayer.exclusive,
                              .keyboard = hosts->focus};
}

static void set_default(void *ctx, uint32_t fg, uint32_t bg) {
  SURF *surface = ctx;
  ctui_vk_set_default(ctui_vk_win_vk(surface->win), fg, bg);
}

/* the surface's inset hosts->pad, when it's another: the painter resized to
 * it (the grid follows). 0, or -1 */
static int surf_pad(SURF *surface, const CTUI_WM_HOSTSET *hosts, int *rows,
                    int *cols) {
  if (!memcmp(surface->pad, hosts->pad, sizeof surface->pad)) {
    return 0;
  }

  memcpy(surface->pad, hosts->pad, sizeof surface->pad);
  unsigned pad[4];

  for (int i = 0; i < 4; i++) {
    pad[i] = (unsigned)hosts->pad[i];
  }

  ctui_vk_set_pad(ctui_vk_win_vk(surface->win), pad);
  return ctui_vk_win_resize(surface->win, rows, cols);
}

/* the zone's grid at the surface's size now */
static int surf_grid(SURF *surface, int rows, int cols) {
  unsigned gw;
  unsigned gh;
  unsigned swash;
  const uint32_t *slots;
  ctui_vk_glyphs(ctui_vk_win_vk(surface->win), &gw, &gh, &slots, &swash);

  return ctui_link_host_grid(surface->link, rows, cols, (int)gw, (int)gh);
}

/* the Wayland surface and its painter gone, the link kept */
static void surf_unmake(SURF *surface) {
  ctui_vk_win_free(surface->win);
  if (surface->wl) {
    ctui_wl_close(surface->wl);
  }

  surface->win = NULL;
  surface->wl = NULL;
  surface->drawn = 0;
}

static void surf_free(SURF *surface) {
  if (surface->host->dnd_over == surface) {
    surface->host->dnd_over = NULL;
    ctui_wl_dnd_finish(surface->host->dpy, 0);
  }

  if (surface->host->dnd_from == surface) {
    surface->host->dnd_from = NULL;
    ctui_wl_dnd_cancel(surface->host->dpy);
  }

  if (surface->link) {
    watch_del(surface->host, &surface->watch);
    ctui_link_host_free(surface->link);
  }

  surf_unmake(surface);
  free(surface->app_set);
  free(surface);
}

/* the cell `surface`'s painter has, in logical px, as the host's: 1 if it
 * changed */
static int cell_learn(HOST *host, SURF *surface) {
  unsigned gw;
  unsigned gh;
  unsigned swash;
  const uint32_t *slots;
  ctui_vk_glyphs(ctui_vk_win_vk(surface->win), &gw, &gh, &slots, &swash);

  int s120 = ctui_wl_scale120(surface->wl);
  s120 = s120 > 0 ? s120 : 120;

  if (gw == 0 || gh == 0) {
    return 0;
  }

  int cell_at = cell_on(host, surface->output);
  int changed = host->cells[cell_at].w != (int)gw ||
                host->cells[cell_at].h != (int)gh ||
                host->cells[cell_at].s120 != s120;

  if (!cell_at && surface->output[0]) {
    /* a new output: its own slot (the oldest goes when they're full) */
    if (host->ncells == CELL_OUTPUTS) {
      memmove(&host->cells[1], &host->cells[2],
              (CELL_OUTPUTS - 1) * sizeof host->cells[0]);
      host->ncells--;
    }

    cell_at = ++host->ncells;
    snprintf(host->cells[cell_at].output, sizeof host->cells[cell_at].output,
             "%s", surface->output);
  }

  host->cells[cell_at].w = host->cells[0].w = (int)gw;
  host->cells[cell_at].h = host->cells[0].h = (int)gh;
  host->cells[cell_at].s120 = host->cells[0].s120 = s120;

  return changed;
}

/* the app's settings for its own surface, kept for after the round (a
 * set may close the surface, whose link is being read): the last wins */
/* the zone's pointer shape (its widgets' hover: a hand on a button, an
 * I-beam on text) on its surface, as a kitty shows its OSC 22 */
static void surf_pointer(void *ctx, const char *name) {
  SURF *surface = ctx;
  ctui_wl_pointer_shape(surface->wl, name);
}

static void surf_app(void *ctx, const void *msg, size_t len) {
  SURF *surface = ctx;
  if (len == 0 || len >= CTUI_WM_HOSTMSG_MAX - CTUI_WM_HOSTMSG_NAME - 8 ||
      memchr(msg, '\0', len)) {
    return;
  }

  free(surface->app_set);
  surface->app_set = malloc(len + 1);

  if (surface->app_set) {
    memcpy(surface->app_set, msg, len);
    surface->app_set[len] = '\0';
  }
}

/* the app's frames into the painter, the first one noted */
static int surf_frame(void *ctx, const CTUI_SCREEN *screen) {
  SURF *surface = ctx;
  surface->drawn = 1;
  return ctui_vk_screen_sink()->frame(ctui_vk_win_vk(surface->win), screen);
}

static const CTUI_SCREEN_SINK SURF_SINK = {.frame = surf_frame};

/* `surface`'s Wayland surface and painter at `hosts`, its grid's size into
 * rows x cols: 0, or -1 with why in err */
static int surf_surface(SURF *surface, const CTUI_WM_HOSTSET *hosts, int *rows,
                        int *cols, char *err, size_t cap) {
  HOST *host = surface->host;
  snprintf(surface->output, sizeof surface->output, "%s", hosts->output);
  snprintf(surface->ns, sizeof surface->ns, "%s", hosts->ns);
  memset(surface->pad, 0, sizeof surface->pad);
  CTUI_WL_LAYER layer;
  layer_of(host, hosts, &layer);
  surface->window = hosts->window;

  if (hosts->window) {
    /* its size as a free panel's would be (px, or cells of the last cell
     * learned and the padding), 1024 x 640 when not said */
    snprintf(surface->title, sizeof surface->title, "%s", hosts->title);
    surface->wl = ctui_wl_window(
        host->dpy, hosts->title[0] ? hosts->title : surface->name,
        hosts->app_id[0] ? hosts->app_id : "ctui-wm",
        layer.w > 0 ? layer.w : 1024, layer.h > 0 ? layer.h : 640, err, cap);
  }

  else {
    surface->wl = ctui_wl_layer(host->dpy, &layer, err, cap);
  }

  if (surface->wl) {
    ctui_wl_set_user(surface->wl, surface);
    surface->win =
        ctui_vk_win_new(host->gpu, surface->wl, rows, cols, err, cap);
  }

  if (!surface->win) {
    surf_unmake(surface);
    return -1;
  }

  CTUI_VK *vulkan = ctui_vk_win_vk(surface->win);
  ctui_vk_set_glyph_fn(vulkan, provide, host);
  faces_set(host, vulkan);

  if (host->has_pal) {
    ctui_vk_set_palette(vulkan, host->pal);
    /* the default cell's, as in a kitty, until the zone says its own */
    ctui_vk_set_default(vulkan, host->pal[CTUI_WM_KITTY_FG],
                        host->pal[CTUI_WM_KITTY_BG]);
  }

  ctui_vk_set_opacity(vulkan, (unsigned)hosts->alpha);
  if (surf_pad(surface, hosts, rows, cols) != 0) {
    snprintf(err, cap, "no painter at its padding");
    surf_unmake(surface);
    return -1;
  }

  if (cell_learn(host, surface) && !hosts->window &&
      (hosts->columns_cells || hosts->lines_cells)) {
    /* asked at a guessed cell: again at the real one */
    layer_of(host, hosts, &layer);
    ctui_wl_layer_set(surface->wl, &layer);
  }

  surface->made_ns = now_ns();
  return 0;
}

/* --- drag and drop: the compositor's over a surface, to its app (kitty
 * would tell its programs with OSC 72: ctui-term does, from these) --- */

static void surf_dnd_tell(SURF *surface, uint32_t kind, const char *mimes,
                          int fd) {
  CTUI_LINK_DND dnd = {.kind = kind};
  if (surface->link) {
    ctui_link_host_dnd(surface->link, &dnd, mimes, fd);
  }
}

/* the app's: what it takes of the drag over it, the drop's data, a drag of
 * its own */
static void surf_dnd(void *ctx, const CTUI_LINK_DND *dnd, const char *mimes) {
  SURF *surface = ctx;
  HOST *host = surface->host;

  if (!surface->wl) {
    return;
  }

  switch (dnd->kind) {
  case CTUI_LINK_DND_ACCEPT:
    if (host->dnd_over == surface) {
      ctui_wl_dnd_accept(host->dpy, mimes, dnd->action);
    }

    break;
  case CTUI_LINK_DND_RECEIVE: {
    int fd =
        host->dnd_over == surface ? ctui_wl_dnd_receive(host->dpy, mimes) : -1;
    CTUI_LINK_DND link_dnd = {.kind = CTUI_LINK_DND_DATA, .tag = dnd->tag};

    ctui_link_host_dnd(surface->link, &link_dnd, mimes, fd);
    if (fd >= 0) {
      close(fd);
    }

    break;
  }

  case CTUI_LINK_DND_FINISH:
    if (host->dnd_over == surface) {
      ctui_wl_dnd_finish(host->dpy, dnd->action);
      host->dnd_over = NULL;
    }

    break;
  case CTUI_LINK_DND_START:
    if (ctui_wl_dnd_start(surface->wl, mimes, dnd->actions) == 0) {
      host->dnd_from = surface;
      surf_dnd_tell(surface, CTUI_LINK_DND_S_STARTED, NULL, -1);
    }

    else {
      surf_dnd_tell(surface, CTUI_LINK_DND_S_CANCELLED, NULL, -1);
    }

    break;
  case CTUI_LINK_DND_CANCEL:
    if (host->dnd_from == surface) {
      ctui_wl_dnd_cancel(host->dpy);
      host->dnd_from = NULL;
    }

    break;
  default:
    break;
  }
}

static void dnd_event(void *ctx, const CTUI_WL_DND_EVENT *event) {
  HOST *host = ctx;
  SURF *surface = event->on ? ctui_wl_user(event->on) : NULL;

  if (surface && (surface->dead || !surface->link)) {
    surface = NULL;
  }

  uint32_t kind = 0;
  switch (event->kind) {
  case CTUI_WL_DND_ENTER:
    host->dnd_over = surface;
    kind = CTUI_LINK_DND_ENTER;
    break;
  case CTUI_WL_DND_MOTION:
    kind = CTUI_LINK_DND_MOTION;
    break;
  case CTUI_WL_DND_LEAVE:
    if (host->dnd_over == surface) {
      host->dnd_over = NULL;
    }

    kind = CTUI_LINK_DND_LEAVE;
    break;
  case CTUI_WL_DND_DROP:
    if (!surface) {
      ctui_wl_dnd_finish(host->dpy, 0); /* its app's gone: refused */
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
    if (host->dnd_from == surface) {
      host->dnd_from = NULL;
    }

    kind = event->kind == CTUI_WL_DND_S_FINISHED ? CTUI_LINK_DND_S_FINISHED
                                                 : CTUI_LINK_DND_S_CANCELLED;
    break;
  default:
    return;
  }

  if (!surface) {
    return;
  }

  CTUI_LINK_DND dnd = {.kind = kind,
                       .actions = event->actions,
                       .row = event->row,
                       .col = event->col,
                       .px = (int32_t)event->px,
                       .py = (int32_t)event->py};
  ctui_link_host_dnd(surface->link, &dnd, event->mimes, -1);
}

/* the compositor wants our drag's data: the app writes it into fd */
static void dnd_send(void *ctx, CTUI_WL *on, const char *mime, int fd) {
  (void)ctx;
  SURF *surface = on ? ctui_wl_user(on) : NULL;

  if (surface && !surface->dead) {
    surf_dnd_tell(surface, CTUI_LINK_DND_SEND, mime, fd);
  }

  close(fd);
}

static const CTUI_WL_DND_OPS DND_OPS = {.event = dnd_event, .send = dnd_send};

/* the app told the host does drag and drop, after a grid */
static void surf_dnd_can(SURF *surface) {
  if (surface->host->dnd) {
    surf_dnd_tell(surface, CTUI_LINK_DND_CAN, NULL, -1);
  }
}

/* where the link's calls go: the painter while `surface` has one, else only its
 * app's own messages (frames acked into nothing, images dropped: its app
 * sends them again at the attach) */
static void surf_sinks(SURF *surface, CTUI_LINK_HOST_SINKS *sinks) {
  *sinks =
      (CTUI_LINK_HOST_SINKS){.app = surf_app, .dnd = surf_dnd, .ctx = surface};
  if (surface->win) {
    CTUI_VK *vulkan = ctui_vk_win_vk(surface->win);
    sinks->screen = &SURF_SINK;
    sinks->screen_ctx = surface;
    sinks->gfx = ctui_vk_gfx_sink();
    sinks->gfx_ctx = vulkan;
    sinks->set_default = set_default;
    sinks->pointer = surf_pointer;
  }
}

static void surf_watch(SURF *surface) {
  surface->watch = (WATCH){
      .kind = W_LINK, .fd = ctui_link_host_fd(surface->link), .p = surface};
  watch_add(surface->host, &surface->watch);
}

static void *surf_make(void *ctx, const char *name,
                       const CTUI_WM_HOSTSET *hosts, int fd) {
  HOST *host = ctx;
  SURF *surface = calloc(1, sizeof *surface);

  if (!surface) {
    close(fd);
    return NULL;
  }

  surface->host = host;
  snprintf(surface->name, sizeof surface->name, "%s", name);
  char err[256] = "";
  int rows = 0;
  int cols = 0;

  if (surf_surface(surface, hosts, &rows, &cols, err, sizeof err) == 0) {
    CTUI_LINK_HOST_SINKS sinks;
    surf_sinks(surface, &sinks);
    surface->link = ctui_link_host_new(fd, &sinks);
    fd = -1;
  }

  if (fd >= 0) {
    close(fd);
  }

  if (surface->link) {
    surf_dnd_can(
        surface); /* before the grid: the app takes it while it starts */
  }

  if (!surface->link || surf_grid(surface, rows, cols) != 0) {
    ctui_logf(E_ERR, "[CTUI_WM:HOST] - %s: no surface: %s\n", name,
              err[0] ? err : "its link didn't start");
    surf_free(surface);
    return NULL;
  }

  surf_watch(surface);
  ctui_logf(E_INF, "[CTUI_WM:HOST] - %s: a %s on %s, %dx%d cells @ tick %d\n",
            name, hosts->window ? "window" : "surface",
            hosts->output[0] ? hosts->output : "?", cols, rows,
            ctui_tick_advance());
  return surface;
}

/* no surface for now, the link kept (its frames into nothing) */
static void surf_detach(SURF *surface) {
  if (!surface->win) {
    return;
  }

  surf_unmake(surface);
  CTUI_LINK_HOST_SINKS sinks;
  surf_sinks(surface, &sinks);
  ctui_link_host_set_sinks(surface->link, &sinks);
  ctui_logf(E_INF, "[CTUI_WM:HOST] - %s: no surface for now @ tick %d\n",
            surface->name, ctui_tick_advance());
}

/* the surface made again at `hosts` for the link kept: the app told to send it
 * all again, a grid at the new size. 0, or -1 (the surface closes) */
static int surf_attach(SURF *surface, const CTUI_WM_HOSTSET *hosts) {
  char err[256] = "";
  int rows = 0;
  int cols = 0;

  if (surf_surface(surface, hosts, &rows, &cols, err, sizeof err) != 0) {
    ctui_logf(E_ERR, "[CTUI_WM:HOST] - %s: no surface again: %s\n",
              surface->name, err);
    return -1;
  }

  CTUI_LINK_HOST_SINKS sinks;
  surf_sinks(surface, &sinks);
  ctui_link_host_set_sinks(surface->link, &sinks);
  surface->parked = 0;
  surface->gone_ns = 0;

  if (ctui_link_host_reset(surface->link) != 0) {
    return -1;
  }

  surf_dnd_can(
      surface); /* after the reset (which forgets it), before the grid */
  if (surf_grid(surface, rows, cols) != 0) {
    return -1;
  }

  ctui_logf(
      E_INF, "[CTUI_WM:HOST] - %s: its %s again on %s, %dx%d cells @ tick %d\n",
      surface->name, hosts->window ? "window" : "surface",
      hosts->output[0] ? hosts->output : "?", cols, rows, ctui_tick_advance());
  return 0;
}

static int surf_set(void *ctx, void *ptr, const CTUI_WM_HOSTSET *hosts) {
  (void)ctx;
  SURF *surface = ptr;

  if (!surface->win) {
    return 0; /* kept in the table, for the attach */
  }

  if (surface->window) {
    /* a window takes only its title (the app's own); the compositor
     * places and sizes it */
    if (strcmp(surface->title, hosts->title) != 0) {
      snprintf(surface->title, sizeof surface->title, "%s", hosts->title);
      ctui_wl_title(surface->wl, surface->title);
    }

    return 0;
  }

  if (strcmp(surface->output, hosts->output) != 0 ||
      strcmp(surface->ns, hosts->ns) != 0) {
    /* a layer surface can't change those: the zone starts again */
    ctui_logf(E_INF,
              "[CTUI_WM:HOST] - %s: another output or namespace: "
              "closed\n",
              surface->name);
    return -1;
  }

  CTUI_WL_LAYER layer;
  layer_of(surface->host, hosts, &layer);
  /* see-through or not: repainted, the swapchain made again at the next
   * present when it crosses opaque */
  ctui_vk_set_opacity(ctui_vk_win_vk(surface->win), (unsigned)hosts->alpha);
  int rows = 0;
  int cols = 0;
  int had = memcmp(surface->pad, hosts->pad, sizeof surface->pad) != 0;

  if (had && (surf_pad(surface, hosts, &rows, &cols) != 0 ||
              surf_grid(surface, rows, cols) != 0)) {
    return -1;
  }

  return ctui_wl_layer_set(surface->wl, &layer);
}

static void surf_close(void *ctx, void *ptr) {
  (void)ctx;
  SURF *surface = ptr;

  ctui_logf(E_INF, "[CTUI_WM:HOST] - %s: closed @ tick %d\n", surface->name,
            ctui_tick_advance());
  surf_free(surface);
}

static int surf_reattach(void *ctx, void *ptr, const CTUI_WM_HOSTSET *hosts) {
  SURF *surface = ptr;
  if (surface->win) {
    /* never lost: the settings as a set's */
    return surf_set(ctx, surface, hosts);
  }

  return surf_attach(surface, hosts);
}

static void surf_park(void *ctx, void *ptr) {
  (void)ctx;
  SURF *surface = ptr;

  surf_detach(surface);
  surface->parked = 1;
  surface->gone_ns = 0;
  ctui_logf(E_INF, "[CTUI_WM:HOST] - %s: parked @ tick %d\n", surface->name,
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
  struct timespec now;
  clock_gettime(CLOCK_MONOTONIC, &now);
  return (uint64_t)now.tv_sec * 1000000000u + (uint64_t)now.tv_nsec;
}

static void ctl_accept(HOST *host) {
  int fd = accept4(host->listen.fd, NULL, NULL, SOCK_CLOEXEC | SOCK_NONBLOCK);
  if (fd < 0) {
    return;
  }

  for (size_t i = 0; i < sizeof host->ctls / sizeof *host->ctls; i++) {
    if (!host->ctls[i]) {
      WATCH *watch = calloc(1, sizeof *watch);
      if (!watch) {
        break;
      }

      *watch = (WATCH){.kind = W_CTL, .fd = fd};
      host->ctls[i] = watch;
      watch_add(host, watch);

      return;
    }
  }

  close(fd);
}

static void ctl_read(HOST *host, WATCH *watch) {
  char buf[CTUI_WM_HOSTMSG_MAX + 1];
  for (;;) {
    int fd;
    long number = ctui_wm_hostmsg_recv(watch->fd, buf, sizeof buf, &fd);

    if (number > 0) {
      ctui_wm_hostctl_msg(host->ctl, buf, (size_t)number, fd);
      continue;
    }

    if (number < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) {
      return;
    }

    /* the supervisor went (a re-exec reconnects): its surfaces stay */
    watch_del(host, watch);
    close(watch->fd);

    for (size_t i = 0; i < sizeof host->ctls / sizeof *host->ctls; i++) {
      if (host->ctls[i] == watch) {
        host->ctls[i] = NULL;
      }
    }

    free(watch);
    return;
  }
}

/* the input queued, to its surfaces' zones */
static void input(HOST *host) {
  CTUI_EVENT event;
  CTUI_WL *on;

  while (ctui_wl_dpy_next(host->dpy, &event, &on)) {
    SURF *surface = on ? ctui_wl_user(on) : NULL;
    if (surface && surface->link && !surface->dead) {
      ctui_link_host_event(surface->link, &event);
    }
  }
}

/* every surface presented, then closed by the compositor or resized.
 * The moving wipes' next column into *next (0: none); 1 when another
 * round is due at once (a resize to paint, input the present queued) */
static int frame(void **surfs, int count, uint64_t *next) {
  uint64_t now = now_ns();
  int again = 0;

  *next = 0;
  for (int i = 0; i < count; i++) {
    SURF *surface = surfs[i];
    if (surface->dead) {
      continue;
    }

    uint64_t at = 0;
    if (!surface->win) {
      /* detached: closed once the supervisor didn't park it in time */
      if (!surface->parked && surface->gone_ns && now >= surface->gone_ns) {
        ctui_logf(E_INF, "[CTUI_WM:HOST] - %s: not parked: closed\n",
                  surface->name);
        surface->dead = 1;
      }

      else if (!surface->parked && surface->gone_ns &&
               (!*next || surface->gone_ns < *next)) {
        *next = surface->gone_ns;
      }

      continue;
    }

    if (!surface->drawn && now < surface->made_ns + FIRST_WAIT_NS) {
      at = surface->made_ns + FIRST_WAIT_NS; /* shown then at the latest */
    }

    else {
      ctui_vk_win_present(surface->win, now, &at);
    }

    if (at && (!*next || at < *next)) {
      *next = at;
    }

    /* after the present: Vulkan's may have read a configure */
    if (ctui_wl_closed(surface->wl)) {
      ctui_logf(E_INF, "[CTUI_WM:HOST] - %s: closed by the compositor\n",
                surface->name);
      if (surface->window) {
        surface->dead = 1; /* its user closed it */
      }

      else {
        /* its monitor gone, likely: the supervisor parks it or not */
        surf_detach(surface);
        surface->gone_ns = now + GONE_WAIT_NS;
        again = 1;
      }

      continue;
    }

    int px_w;
    int px_h;
    int rows;
    int cols;

    if (ctui_wl_size(surface->wl, &px_w, &px_h)) {
      if (ctui_vk_win_resize(surface->win, &rows, &cols) != 0 ||
          surf_grid(surface, rows, cols) != 0) {
        surface->dead = 1;
        continue;
      }

      cell_learn(surface->host, surface); /* its scale may have come since */
      again = 1;
    }

    again |= ctui_wl_queued(surface->wl) > 0;
  }

  return again;
}

/* the apps' own settings, each as the supervisor's "set" of its surface
 * (on top of what it had; one closing it is reaped next round) */
static void app_sets(HOST *host, void **surfs, int count) {
  char msg[CTUI_WM_HOSTMSG_MAX];
  for (int i = 0; i < count; i++) {
    SURF *surface = surfs[i];
    if (!surface->app_set) {
      continue;
    }

    int len = snprintf(msg, sizeof msg, "set %s\n%s", surface->name,
                       surface->app_set);
    free(surface->app_set);
    surface->app_set = NULL;

    if (!surface->dead && len > 0 && (size_t)len < sizeof msg) {
      ctui_wm_hostctl_msg(host->ctl, msg, (size_t)len, -1);
    }
  }
}

static void reap(HOST *host, void **surfs, int count) {
  for (int i = 0; i < count; i++) {
    SURF *surface = surfs[i];
    if (surface->dead) {
      ctui_wm_hostctl_gone(host->ctl, surface);
      surf_close(host, surface);
    }
  }
}

#define MAX_SURFS 256

static int run(HOST *host) {
  struct epoll_event events[32];
  void *surfs[MAX_SURFS];

  while (!host->quit) {
    input(host);
    int count = ctui_wm_hostctl_surfaces(host->ctl, surfs, MAX_SURFS);

    app_sets(host, surfs, count);
    count = ctui_wm_hostctl_surfaces(host->ctl, surfs, MAX_SURFS);
    uint64_t next;
    int again = frame(surfs, count, &next);
    reap(host, surfs, count);
    struct itimerspec timer_spec = {0};

    timer_spec.it_value.tv_sec = (time_t)(next / 1000000000u);
    timer_spec.it_value.tv_nsec = (long)(next % 1000000000u);
    timerfd_settime(host->anim_w.fd, TFD_TIMER_ABSTIME, &timer_spec, NULL);
    /* a held frame's callback come in (a present read the connection):
     * presented next round, not after the next wake */
    again |= ctui_wl_dpy_flush(host->dpy);
    int ready = epoll_wait(host->ep, events, 32, again ? 0 : -1);

    if (ready < 0 && errno != EINTR) {
      ctui_logf(E_ERR, "[CTUI_WM:HOST] - epoll: %s\n", strerror(errno));
      return 1;
    }

    /* the control messages last: one may close a surface whose link has
     * an event in this batch */
    for (int pass = 0; pass < 2; pass++) {
      for (int i = 0; i < ready; i++) {
        WATCH *watch = events[i].data.ptr;
        int ctl = watch->kind == W_LISTEN || watch->kind == W_CTL;

        if (ctl != pass) {
          continue;
        }

        switch (watch->kind) {
        case W_LISTEN:
          ctl_accept(host);
          break;
        case W_CTL:
          ctl_read(host, watch);
          break;
        case W_DPY:
          if (ctui_wl_dpy_dispatch(host->dpy) < 0) {
            ctui_logf(E_ERR, "[CTUI_WM:HOST] - the compositor's gone\n");
            return 1;
          }

          break;
        case W_REPEAT:
          ctui_wl_dpy_repeat(host->dpy);
          break;
        case W_ANIM: {
          uint64_t x;
          (void)!read(watch->fd, &x, sizeof x);
          break;
        }

        case W_SIGNAL: {
          struct signalfd_siginfo info;
          (void)!read(watch->fd, &info, sizeof info);
          host->quit = 1;
          break;
        }

        case W_LINK: {
          SURF *surface = watch->p;
          if (!surface->dead && ctui_link_host_read(surface->link) < 0) {
            ctui_logf(E_INF, "[CTUI_WM:HOST] - %s: its zone went\n",
                      surface->name);
            surface->dead = 1;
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
  int fd_flags = fcntl(fd, F_GETFD);
  if (fd >= 0 && fd_flags >= 0) {
    fcntl(fd, F_SETFD, yes ? fd_flags & ~FD_CLOEXEC : fd_flags | FD_CLOEXEC);
  }
}

/* every fd from 3 up close-on-exec: the libraries' that aren't (the
 * driver's pipe) would pile up an exec at a time */
static void cloexec_all(void) {
  DIR *folder = opendir("/proc/self/fd");
  if (!folder) {
    return;
  }

  int own = dirfd(folder);
  for (struct dirent *entry; (entry = readdir(folder));) {
    int fd = atoi(entry->d_name);
    if (fd > 2 && fd != own) {
      fd_inherit(fd, 0);
    }
  }

  closedir(folder);
}

/* every fd a handoff passes on: inherited by the exec or not */
static void handoff_fds(HOST *host, int yes) {
  fd_inherit(host->listen.fd, yes);
  for (size_t i = 0; i < sizeof host->ctls / sizeof *host->ctls; i++) {
    if (host->ctls[i]) {
      fd_inherit(host->ctls[i]->fd, yes);
    }
  }

  const char *name;
  const CTUI_WM_HOSTSET *set;
  void *ptr;

  for (int i = 0; ctui_wm_hostctl_entry(host->ctl, i, &name, &set, &ptr) == 0;
       i++) {
    fd_inherit(ctui_link_host_fd(((SURF *)ptr)->link), yes);
  }
}

/* the handoff's text into fd: the links' format, the sockets, then each
 * surface: "surf FD KIND STATE NAME", its settings' lines, "." */
static int handoff_write(HOST *host, int fd) {
  CTUI_BUF buf = {0};
  char line[CTUI_WM_HOSTMSG_MAX + 256];
  int written =
      snprintf(line, sizeof line, "ctui-host-handoff 1 %u %zu\nlisten %d\n",
               CTUI_LINK_VERSION, sizeof(CTUI_CELL), host->listen.fd);

  ctui_buf_add(&buf, line, (size_t)written);
  for (size_t i = 0; i < sizeof host->ctls / sizeof *host->ctls; i++) {
    if (host->ctls[i]) {
      written = snprintf(line, sizeof line, "ctl %d\n", host->ctls[i]->fd);
      ctui_buf_add(&buf, line, (size_t)written);
    }
  }

  const char *name;
  const CTUI_WM_HOSTSET *set;
  void *ptr;

  for (int i = 0; ctui_wm_hostctl_entry(host->ctl, i, &name, &set, &ptr) == 0;
       i++) {
    SURF *surface = ptr;
    char lines[CTUI_WM_HOSTMSG_MAX];

    if (surface->dead || ctui_wm_hostset_lines(set, lines, sizeof lines) < 0) {
      continue; /* its zone starts again */
    }

    const char *state = surface->win      ? "attached"
                        : surface->parked ? "parked"
                                          : "gone";
    written = snprintf(line, sizeof line, "surf %d %s %s %s\n%s.\n",
                       ctui_link_host_fd(surface->link),
                       set->window ? "window" : "surface", state, name, lines);

    if (written < 0 || (size_t)written >= sizeof line) {
      continue;
    }

    ctui_buf_add(&buf, line, (size_t)written);
  }

  int ok = buf.s && write(fd, buf.s, buf.len) == (ssize_t)buf.len &&
           lseek(fd, 0, SEEK_SET) == 0;
  free(buf.s);
  return ok ? 0 : -1;
}

/* the binary this process runs, as it's named on disk now (a new build
 * installed over it: the new one) */
static int exe_path(char *out, size_t cap) {
  ssize_t got = readlink("/proc/self/exe", out, cap - 1);
  if (got <= 0) {
    return -1;
  }

  out[got] = '\0';
  static const char gone[] = " (deleted)";
  size_t len = (size_t)got;
  size_t gone_len = sizeof gone - 1;

  if (len > gone_len && strcmp(out + len - gone_len, gone) == 0) {
    out[len - gone_len] = '\0';
  }

  return access(out, X_OK);
}

static void host_exec(void *ctx) {
  HOST *host = ctx;
  char program[4096];
  char arg_sock[4200];
  char arg_hand[64];
  int fd = -1;

  if (exe_path(program, sizeof program) != 0 ||
      (fd = memfd_create("ctui-host-handoff", 0)) < 0 ||
      handoff_write(host, fd) != 0) {
    ctui_logf(E_ERR, "[CTUI_WM:HOST] - exec: no handoff (%s)\n",
              strerror(errno));
    if (fd >= 0) {
      close(fd);
    }

    return;
  }

  snprintf(arg_sock, sizeof arg_sock, "--socket=%s", host->path);
  snprintf(arg_hand, sizeof arg_hand, "--handoff=%d", fd);
  char *argv[] = {program, arg_sock, arg_hand, host->verbose ? "-v" : NULL,
                  NULL};

  ctui_logf(E_INF,
            "[CTUI_WM:HOST] - exec %s, %d surface(s) handed on @ tick %d\n",
            program, ctui_wm_hostctl_count(host->ctl), ctui_tick_advance());
  cloexec_all();
  handoff_fds(host, 1);
  fd_inherit(fd, 1);
  /* the signals blocked for signalfd stay blocked across the exec, as the
   * new image's main() wants them */
  execv(program, argv);
  int saved_errno = errno;

  handoff_fds(host, 0);
  close(fd);
  ctui_logf(E_ERR, "[CTUI_WM:HOST] - exec %s: %s: going on as before\n",
            program, strerror(saved_errno));
}

/* a handoff's surface: its link adopted (the HELLO said to the host
 * before), its surface made again unless it had none */
static void handoff_surf(HOST *host, int fd, const char *kind,
                         const char *state, const char *name, const char *lines,
                         int compat) {
  char msg[CTUI_WM_HOSTMSG_MAX + 256];
  char err[160];
  CTUI_WM_HOSTMSG_OP op;
  char surf_name[CTUI_WM_HOSTMSG_NAME];
  CTUI_WM_HOSTSET set;
  ctui_wm_hostset_init(&set);

  int written = snprintf(msg, sizeof msg, "%s %s\n%s", kind, name, lines);
  if (!compat || written < 0 || (size_t)written >= sizeof msg ||
      ctui_wm_hostmsg_parse(msg, (size_t)written, &op, surf_name, &set, err,
                            sizeof err) != 0) {
    ctui_logf(E_WRN,
              "[CTUI_WM:HOST] - %s: not taken over (%s): its zone "
              "starts again\n",
              name, compat ? err : "another link format");
    close(fd);
    return;
  }

  SURF *surface = calloc(1, sizeof *surface);
  if (!surface) {
    close(fd);
    return;
  }

  surface->host = host;
  snprintf(surface->name, sizeof surface->name, "%s", surf_name);
  fd_inherit(fd, 0);
  CTUI_LINK_HOST_SINKS sinks;
  surf_sinks(surface, &sinks);
  surface->link = ctui_link_host_adopt(fd, &sinks);

  if (!surface->link) {
    free(surface);
    return;
  }

  surf_watch(surface);
  if (strcmp(state, "attached") == 0) {
    if (surf_attach(surface, &set) != 0) {
      surf_free(surface);
      return;
    }
  }

  else if (strcmp(state, "parked") == 0) {
    surface->parked = 1;
  }

  else {
    surface->gone_ns = now_ns() + GONE_WAIT_NS;
  }

  if (ctui_wm_hostctl_adopt(host->ctl, surf_name, &set, surface) != 0) {
    surf_free(surface);
  }
}

/* the handoff in fd (the last image's) taken: its sockets and surfaces.
 * 0, or -1 (nothing usable: the host starts as new) */
static int handoff_take(HOST *host, int fd) {
  struct stat file_info;
  char *buf = NULL;

  if (fstat(fd, &file_info) != 0 || file_info.st_size <= 0 ||
      file_info.st_size > (1 << 24) ||
      !(buf = malloc((size_t)file_info.st_size + 1)) ||
      pread(fd, buf, (size_t)file_info.st_size, 0) != file_info.st_size) {
    free(buf);
    close(fd);
    return -1;
  }

  close(fd);
  buf[file_info.st_size] = '\0';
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
  host->listen.fd = listen;
  fd_inherit(listen, 0);
  int surfs = 0;

  for (char *line = strchr(buf, '\n') + 1; line && *line;) {
    char *next = strchr(line, '\n');
    if (next) {
      *next++ = '\0';
    }

    int cfd;
    char kind[16];
    char state[16];
    char name[CTUI_WM_HOSTMSG_NAME];

    if (sscanf(line, "ctl %d", &cfd) == 1) {
      fd_inherit(cfd, 0);
      for (size_t i = 0; i < sizeof host->ctls / sizeof *host->ctls; i++) {
        if (!host->ctls[i] && (host->ctls[i] = calloc(1, sizeof(WATCH)))) {
          *host->ctls[i] = (WATCH){.kind = W_CTL, .fd = cfd};
          watch_add(host, host->ctls[i]);
          cfd = -1;
          break;
        }
      }

      if (cfd >= 0) {
        close(cfd);
      }
    }

    else if (sscanf(line, "surf %d %15s %15s %159s", &cfd, kind, state, name) ==
             4) {
      /* its settings up to the "." */
      char *lines = next;
      char *end = next;

      while (end && *end && strncmp(end, ".\n", 2) != 0 &&
             strcmp(end, ".") != 0) {
        char *newline = strchr(end, '\n');
        end = newline ? newline + 1 : NULL;
      }

      if (!end || !*end) {
        close(cfd);
        break;
      }

      *end = '\0';
      next = end[1] == '\n' ? end + 2 : NULL;
      handoff_surf(host, cfd, kind, state, name, lines ? lines : "", compat);
      surfs++;
    }

    line = next;
  }

  ctui_logf(E_INF,
            "[CTUI_WM:HOST] - taken over: %d surface(s), %d held @ tick %d\n",
            surfs, ctui_wm_hostctl_count(host->ctl), ctui_tick_advance());
  free(buf);
  return 0;
}

/* the control socket at path: bound fresh, listening */
static int listen_at(const char *path) {
  struct sockaddr_un addr = {.sun_family = AF_UNIX};
  if (strlen(path) >= sizeof addr.sun_path) {
    return -1;
  }

  memcpy(addr.sun_path, path, strlen(path) + 1);
  int fd = socket(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);

  unlink(path);
  if (fd < 0 || bind(fd, (struct sockaddr *)&addr, sizeof addr) != 0 ||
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
  int verbosity = E_WRN | E_ERR;
  int handoff = -1;

  for (int i = 1; i < argc; i++) {
    if (strncmp(argv[i], "--socket=", 9) == 0 && argv[i][9]) {
      path = argv[i] + 9;
    }

    else if (strncmp(argv[i], "--handoff=", 10) == 0) {
      handoff = atoi(argv[i] + 10);
    }

    else if (strcmp(argv[i], "-v") == 0) {
      verbosity = E_ALL;
    }

    else {
      return usage();
    }
  }

  if (!path) {
    return usage();
  }

  ctui_log_init(verbosity);
  HOST host = {.ep = -1, .path = path, .verbose = verbosity == E_ALL};
  snprintf(host.family, sizeof host.family, "monospace");
  double size = 11;

  ctui_wm_raster_kitty_font(host.family, sizeof host.family, &size);
  faces_load(&host);
  host.has_pal = ctui_wm_kitty_palette(host.pal) == 0;
  ctui_logf(host.has_pal ? E_INF : E_WRN, "[CTUI_WM:HOST] - %s @ tick %d\n",
            host.has_pal ? "kitty's 16 colours"
                         : "no colours from kitty: xterm's",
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
  host.ep = epoll_create1(EPOLL_CLOEXEC);
  host.dpy = ctui_wl_connect(err, sizeof err);
  /* fine scroll from the compositor; each link hands it on to an app
   * that asks (CTUI_LINK_SCROLL_WANT), whole clicks to every other */
  ctui_mouse_scroll_fine();

  if (host.dpy) {
    ctui_wl_dpy_focus_events(host.dpy, 1);
    host.dnd = ctui_wl_dnd_init(host.dpy, &DND_OPS, &host) == 0;
    host.gpu = ctui_vk_gpu_open(host.dpy, err, sizeof err);
  }

  host.ctl = ctui_wm_hostctl_new(&OPS, &host);
  host.listen = (WATCH){.kind = W_LISTEN, .fd = -1};

  /* the last image's sockets and surfaces (a re-exec), else a new socket */
  if (handoff < 0 || !host.dpy || !host.gpu || host.ep < 0 || !host.ctl ||
      handoff_take(&host, handoff) != 0) {
    if (handoff >= 0) {
      ctui_logf(E_WRN, "[CTUI_WM:HOST] - the handoff unusable: as new\n");
    }

    host.listen.fd = listen_at(path);
  }

  host.dpy_w =
      (WATCH){.kind = W_DPY, .fd = host.dpy ? ctui_wl_dpy_fd(host.dpy) : -1};
  host.repeat_w = (WATCH){
      .kind = W_REPEAT, .fd = host.dpy ? ctui_wl_dpy_repeat_fd(host.dpy) : -1};
  host.anim_w = (WATCH){
      .kind = W_ANIM,
      .fd = timerfd_create(CLOCK_MONOTONIC, TFD_NONBLOCK | TFD_CLOEXEC)};
  host.sig_w = (WATCH){.kind = W_SIGNAL,
                       .fd = signalfd(-1, &sigs, SFD_NONBLOCK | SFD_CLOEXEC)};

  if (!host.dpy || !host.gpu) {
    ctui_logf(E_ERR, "[CTUI_WM:HOST] - %s\n", err);
    fprintf(stderr, "ctui-host: %s\n", err);
  }

  else if (host.ep < 0 || !host.ctl || host.listen.fd < 0 ||
           host.anim_w.fd < 0 || host.sig_w.fd < 0) {
    ctui_logf(E_ERR, "[CTUI_WM:HOST] - can't listen at %s\n", path);
    fprintf(stderr, "ctui-host: can't listen at %s\n", path);
  }

  else {
    WATCH *watches[] = {&host.listen, &host.dpy_w, &host.repeat_w, &host.anim_w,
                        &host.sig_w};
    for (size_t i = 0; i < sizeof watches / sizeof *watches; i++) {
      watch_add(&host, watches[i]);
    }

    ctui_logf(E_INF,
              "[CTUI_WM:HOST] - listening at %s, fallback font \"%s\" "
              "@ tick %d\n",
              path, host.family, ctui_tick_advance());
    rc = run(&host);
  }

  ctui_wm_hostctl_free(host.ctl);
  for (size_t i = 0; i < sizeof host.ctls / sizeof *host.ctls; i++) {
    if (host.ctls[i]) {
      close(host.ctls[i]->fd);
      free(host.ctls[i]);
    }
  }

  for (int i = 0; i < host.nfonts; i++) {
    ctui_wm_raster_free(host.fonts[i].r);
  }

  ctui_wm_emoji_free(host.emoji);
  faces_free(&host);

  if (host.listen.fd >= 0) {
    close(host.listen.fd);
    unlink(path);
  }

  ctui_vk_gpu_close(host.gpu);
  if (host.dpy) {
    ctui_wl_disconnect(host.dpy);
  }

  ctui_logf(E_INF, "[CTUI_WM:HOST] - done @ tick %d\n", ctui_tick_advance());
  ctui_log_shutdown();
  return rc;
}
