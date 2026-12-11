/* ctui-host's inputs (apps/host/, notes/kittyless.md z5): the first byte
 * picks which.
 *   0  the supervisor's control messages (base/hostmsg.h) through the
 *      surfaces table (apps/host/hostctl.c) on a fake backend: the input
 *      split at NULs, each a message; one of an odd length carries an fd
 *      (a pipe's end), which must be passed on or closed. Then the
 *      settings' layer values, and their lines (a handoff's) parsing back
 *      to the same settings.
 *   1  a zone's link messages (ctui's src/link/) into the host's end:
 *      the input as [u16 length][bytes] messages written into a
 *      socketpair, an image call's carrying a memfd of the bytes after it
 *      (its pixels), then read as the host reads them, into sinks that
 *      touch every cell and every pixel they're handed. */
#define _GNU_SOURCE

#include "fuzz.h"

#include "base/hostmsg.h"
#include "ctui.h"
#include "host/hostctl.h"
#include "link/link.h"
#include "link/wire.h"

#include <fcntl.h>
#include <stddef.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <unistd.h>

/* --- 0: control messages --- */

typedef struct {
  int fd;
  CTUI_WM_HOSTSET set;
} FAKE_SURF;

static int g_open;

static void *fake_make(void *ctx, const char *name, const CTUI_WM_HOSTSET *s,
                       int fd) {
  (void)ctx;
  FUZZ_CHECK(fd >= 0 && name[0], "make: a link and a name");
  if (fcntl(fd, F_GETFD) == -1) {
    FUZZ_CHECK(0, "make: an fd that's open");
  }
  /* every third one refused: the backend closes the fd itself */
  if (strlen(name) % 3 == 0) {
    close(fd);
    return NULL;
  }
  FAKE_SURF *f = malloc(sizeof *f);
  if (!f) {
    close(fd);
    return NULL;
  }
  f->fd = fd;
  f->set = *s;
  g_open++;
  return f;
}

static int fake_set(void *ctx, void *surf, const CTUI_WM_HOSTSET *s) {
  (void)ctx;
  FAKE_SURF *f = surf;
  f->set = *s;
  return s->layer == 3 && s->edge == 0 ? -1 : 0;
}

static void fake_close(void *ctx, void *surf) {
  (void)ctx;
  FAKE_SURF *f = surf;
  close(f->fd);
  free(f);
  g_open--;
}

static int fake_attach(void *ctx, void *surf, const CTUI_WM_HOSTSET *s) {
  return fake_set(ctx, surf, s);
}

static void fake_park(void *ctx, void *surf) {
  (void)ctx;
  FUZZ_CHECK(fcntl(((FAKE_SURF *)surf)->fd, F_GETFD) != -1,
             "park: a surface still open");
}

static void fake_exec(void *ctx) { (void)ctx; }

/* the settings two surfaces have the same, field by field (a set that
 * shortened a string leaves bytes past its NUL) */
static int same_set(const CTUI_WM_HOSTSET *a, const CTUI_WM_HOSTSET *b) {
  return !strcmp(a->output, b->output) && !strcmp(a->ns, b->ns) &&
         a->layer == b->layer && a->edge == b->edge && a->focus == b->focus &&
         a->lines == b->lines && a->columns == b->columns &&
         a->lines_cells == b->lines_cells &&
         a->columns_cells == b->columns_cells &&
         !memcmp(a->margin, b->margin, sizeof a->margin) &&
         a->override_excl == b->override_excl && a->excl == b->excl &&
         !memcmp(a->pad, b->pad, sizeof a->pad) && a->alpha == b->alpha &&
         a->window == b->window && !strcmp(a->title, b->title) &&
         !strcmp(a->app_id, b->app_id);
}

/* a surface's settings as lines parse back to the same (a handoff's) */
static void round_trip(const CTUI_WM_HOSTSET *s) {
  char lines[CTUI_WM_HOSTMSG_MAX], msg[CTUI_WM_HOSTMSG_MAX + 200], err[160];
  int n = ctui_wm_hostset_lines(s, lines, sizeof lines);
  FUZZ_CHECK(n >= 0, "a surface's settings write as lines");
  int m = snprintf(msg, sizeof msg, "%s\n%s",
                   s->window ? "window app/x" : "surface x", lines);
  CTUI_WM_HOSTSET t;
  ctui_wm_hostset_init(&t);
  CTUI_WM_HOSTMSG_OP op;
  char name[CTUI_WM_HOSTMSG_NAME];
  FUZZ_CHECK(m > 0 && (size_t)m < sizeof msg &&
                 ctui_wm_hostmsg_parse(msg, (size_t)m, &op, name, &t, err,
                                       sizeof err) == 0 &&
                 same_set(&t, s),
             "its lines parse back to the same settings");
}

static void control(const uint8_t *data, size_t size) {
  static const CTUI_WM_HOSTCTL_OPS ops = {.make = fake_make,
                                          .set = fake_set,
                                          .close = fake_close,
                                          .attach = fake_attach,
                                          .park = fake_park,
                                          .exec = fake_exec};
  CTUI_WM_HOSTCTL *c = ctui_wm_hostctl_new(&ops, NULL);
  g_open = 0;
  size_t at = 0;
  while (at < size) {
    const uint8_t *end = memchr(data + at, '\0', size - at);
    size_t n = end ? (size_t)(end - (data + at)) : size - at;
    int fd = -1;
    if (n & 1) {
      int p[2];
      if (pipe2(p, O_CLOEXEC) == 0) {
        close(p[1]);
        fd = p[0];
      }
    }
    ctui_wm_hostctl_msg(c, (const char *)data + at, n, fd);
    FUZZ_CHECK(g_open == ctui_wm_hostctl_count(c),
               "the table holds what the backend has open");
    at += n + 1;
  }
  void *surfs[64];
  int k = ctui_wm_hostctl_surfaces(c, surfs, 64);
  for (int i = 0; i < k; i++) {
    CTUI_WM_HOSTLAYER l;
    ctui_wm_hostset_layer(&((FAKE_SURF *)surfs[i])->set, 9, 18, 120, &l);
    FUZZ_CHECK(l.anchor && l.anchor < 16 && l.exclusive >= -1,
               "a surface's layer: anchored, a sane exclusive zone");
  }
  const char *name;
  const CTUI_WM_HOSTSET *set;
  void *surf;
  for (int i = 0; ctui_wm_hostctl_entry(c, i, &name, &set, &surf) == 0; i++) {
    round_trip(set);
  }
  ctui_wm_hostctl_free(c);
  FUZZ_CHECK(g_open == 0, "every surface closed with the table");
}

/* --- 1: a zone's link --- */

static volatile unsigned g_sum; /* what the sinks touched: kept */

static int sink_frame(void *ctx, const CTUI_SCREEN *s) {
  (void)ctx;
  for (int i = 0; i < s->rows * s->cols; i++) {
    g_sum += s->cells[i].ch;
  }
  return 0;
}

static void touch(const unsigned char *px, int w, int h) {
  if (px && w > 0 && h > 0) {
    for (size_t i = 0; i < (size_t)w * (size_t)h * 4; i += 61) {
      g_sum += px[i];
    }
    g_sum += px[(size_t)w * (size_t)h * 4 - 1];
  }
}

static void g_display(void *c, int row, int col, int cc, int cr,
                      const unsigned char *rgba, int w, int h, unsigned id,
                      int z) {
  (void)c, (void)row, (void)col, (void)cc, (void)cr, (void)id, (void)z;
  touch(rgba, w, h);
}
static unsigned char g_scratch[64 * 64 * 4];
static unsigned char *g_begin(void *c, unsigned id, int w, int h, int keep) {
  (void)c, (void)id, (void)keep;
  return w > 0 && h > 0 && (size_t)w * (size_t)h * 4 <= sizeof g_scratch
             ? g_scratch
             : NULL;
}
static void g_commit(void *c, unsigned id, int row, int col, int cc, int cr,
                     int z) {
  (void)c, (void)id, (void)row, (void)col, (void)cc, (void)cr, (void)z;
}
static void g_id(void *c, unsigned id) { (void)c, (void)id; }
static void g_file(void *c, unsigned id, const char *path, int cols, int rows) {
  (void)c, (void)id, (void)cols, (void)rows;
  g_sum += (unsigned)strlen(path);
}
static void g_rgba(void *c, unsigned id, const unsigned char *rgba, int w,
                   int h, int cols, int rows) {
  (void)c, (void)id, (void)cols, (void)rows;
  touch(rgba, w, h);
}
static void g_px(void *c, int row, int col, int cc, int cr, int x, int y, int w,
                 int h, const unsigned char *rgba, int width, int height,
                 unsigned id, int z) {
  (void)c, (void)row, (void)col, (void)cc, (void)cr, (void)x, (void)y, (void)w,
      (void)h, (void)id, (void)z;
  touch(rgba, width, height);
}
static void g_wipe(void *c, unsigned id, unsigned left, unsigned marker,
                   double x, double v, double end) {
  (void)c, (void)id, (void)left, (void)marker, (void)x, (void)v, (void)end;
}
static void g_put(void *c, unsigned id, unsigned pid, int row, int col,
                  int cols, int rows, int z) {
  (void)c, (void)id, (void)pid, (void)row, (void)col, (void)cols, (void)rows,
      (void)z;
}
static void g_unput(void *c, unsigned id, unsigned pid) {
  (void)c, (void)id, (void)pid;
}
static void g_flush(void *c) { (void)c; }

static const CTUI_GFX_SINK GFX = {g_display, g_begin, g_commit, g_id,   g_id,
                                  g_file,    g_rgba,  g_px,     g_wipe, g_put,
                                  g_unput,   g_flush, NULL,     NULL};

static void sink_default(void *ctx, uint32_t fg, uint32_t bg) {
  (void)ctx;
  g_sum += fg ^ bg;
}

/* a pointer shape: every byte to its NUL read */
static void sink_pointer(void *ctx, const char *name) {
  (void)ctx;
  g_sum += strlen(name);
}

static void sink_app(void *ctx, const void *msg, size_t n) {
  (void)ctx;
  if (n) {
    g_sum += ((const unsigned char *)msg)[n - 1];
  }
}

static void link_msgs(const uint8_t *data, size_t size) {
  int sp[2];
  if (socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC | SOCK_NONBLOCK, 0,
                 sp) != 0) {
    return;
  }
  CTUI_LINK_HOST_SINKS sinks = {.screen =
                                    &(CTUI_SCREEN_SINK){.frame = sink_frame},
                                .gfx = &GFX,
                                .set_default = sink_default,
                                .app = sink_app,
                                .pointer = sink_pointer};
  CTUI_LINK_HOST *h = ctui_link_host_new(sp[0], &sinks);
  if (!h || ctui_link_host_grid(h, 3, 7, 9, 20) != 0) {
    ctui_link_host_free(h);
    close(sp[1]);
    return;
  }
  size_t at = 0;
  int alive = 1;
  for (int k = 0; alive && at + 2 <= size && k < 64; k++) {
    size_t n = (size_t)data[at] | (size_t)data[at + 1] << 8;
    at += 2;
    n = n < size - at ? n : size - at;
    /* an image call's pixels: what follows it, in a memfd */
    uint32_t type = 0;
    if (n >= 4) {
      memcpy(&type, data + at, 4);
    }
    int fd = -1;
    if (type >= 4 && type <= 10 && type != 6 && type != 7 && type != 8) {
      fd = memfd_create("fuzz-px", MFD_CLOEXEC);
      if (fd >= 0 &&
          (size - at - n == 0 || write(fd, data + at + n, size - at - n) < 0)) {
        /* an empty memfd: a size the message claims it can't have */
      }
    }
    union {
      char b[CMSG_SPACE(sizeof(int))];
      struct cmsghdr align;
    } u;
    memset(&u, 0, sizeof u);
    /* a HELLO's version the build's own: a link version bump mustn't
     * turn the corpus into inputs refused at their first message */
    static char msg[CTUI_LINK_MAX];
    size_t vat = sizeof(CTUI_LINK_HDR) + offsetof(CTUI_LINK_M_HELLO, version);
    const void *body = data + at;
    if (type == CTUI_LINK_HELLO && n >= vat + 4 && n <= sizeof msg) {
      memcpy(msg, data + at, n);
      uint32_t v = CTUI_LINK_VERSION;
      memcpy(msg + vat, &v, 4);
      body = msg;
    }
    struct iovec iov = {.iov_base = (void *)body, .iov_len = n};
    struct msghdr mh = {.msg_iov = &iov, .msg_iovlen = 1};
    if (fd >= 0) {
      mh.msg_control = u.b;
      mh.msg_controllen = sizeof u.b;
      struct cmsghdr *cm = CMSG_FIRSTHDR(&mh);
      cm->cmsg_level = SOL_SOCKET;
      cm->cmsg_type = SCM_RIGHTS;
      cm->cmsg_len = CMSG_LEN(sizeof(int));
      memcpy(CMSG_DATA(cm), &fd, sizeof fd);
    }
    (void)!sendmsg(sp[1], &mh, MSG_NOSIGNAL);
    if (fd >= 0) {
      close(fd);
    }
    at += n;
    alive = ctui_link_host_read(h) == 0;
  }
  ctui_link_host_free(h);
  close(sp[1]);
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
  static int once;
  if (!once) {
    ctui_log_init(0);
    once = 1;
  }
  if (size < 1) {
    return 0;
  }
  if (data[0] % 2 == 0) {
    control(data + 1, size - 1);
  } else {
    link_msgs(data + 1, size - 1);
  }
  return 0;
}
