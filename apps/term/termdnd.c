/* kitty's drag and drop protocol between ctui-term's panes and the host
 * (termdnd.h). One drag over the window at a time and one of ours, as
 * the compositor has them; a pane each its flags and its output queue. */
#define _GNU_SOURCE /* strdup */

#include "termdnd.h"

#include "ctui.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define MIMES CTUI_LINK_DND_MIMES
#define MAX_TYPES 32
/* a chunk's payload, encoded (kitty's limit), and its bytes */
#define CHUNK 4096
#define CHUNK_RAW (CHUNK / 4 * 3)
/* the data asked for at once (more: EMFILE, the drop ends) */
#define MAX_REQUESTS 16
/* what a drag's program may send ahead, all types together */
#define PRESENT_CAP (64u << 20)
/* a pane's queue past this: the drop's pipe isn't read until it drains */
#define QUEUE_HIGH (256u << 10)

typedef struct {
  char *s;
  size_t len, cap, off; /* off: what's gone out of it */
} BUF;

static int buf_add(BUF *b, const void *p, size_t n) {
  if (b->off && b->off == b->len) {
    b->off = b->len = 0;
  }
  if (b->len + n + 1 > b->cap) {
    size_t cap = b->cap ? b->cap : 256;
    while (cap < b->len + n + 1) {
      cap *= 2;
    }
    char *s = realloc(b->s, cap);
    if (!s) {
      return -1;
    }
    b->s = s;
    b->cap = cap;
  }
  memcpy(b->s + b->len, p, n);
  b->len += n;
  b->s[b->len] = '\0';
  return 0;
}

static void buf_free(BUF *b) {
  free(b->s);
  memset(b, 0, sizeof *b);
}

/* a base64 stream's decoder: chunks cut anywhere */
typedef struct {
  unsigned acc;
  int bits;
} B64;

static int b64_value(char c) {
  if (c >= 'A' && c <= 'Z') {
    return c - 'A';
  }
  if (c >= 'a' && c <= 'z') {
    return c - 'a' + 26;
  }
  if (c >= '0' && c <= '9') {
    return c - '0' + 52;
  }
  return c == '+' ? 62 : c == '/' ? 63 : -1;
}

static int b64_feed(B64 *st, const char *in, size_t n, BUF *out) {
  char tmp[CHUNK];
  size_t o = 0;
  for (size_t i = 0; i < n; i++) {
    int v = b64_value(in[i]);
    if (v < 0) {
      continue; /* padding */
    }
    st->acc = (st->acc << 6) | (unsigned)v;
    st->bits += 6;
    if (st->bits >= 8) {
      st->bits -= 8;
      tmp[o++] = (char)((st->acc >> st->bits) & 0xff);
      if (o == sizeof tmp) {
        if (buf_add(out, tmp, o) != 0) {
          return -1;
        }
        o = 0;
      }
    }
  }
  return o ? buf_add(out, tmp, o) : 0;
}

/* an fd being read (a drop's data) or written (our drag's) */
typedef struct {
  int fd;
  int out;      /* written into: our drag's */
  int idx;      /* the drop's request (x=), our drag's type */
  int complete; /* out: all the data is in buf */
  BUF buf;
  /* in: the bytes read and not sent yet (a whole 3-byte group at a time) */
  unsigned char left[3];
  int nleft;
} XFER;

typedef struct {
  int id;
  int accepts, offers;
  unsigned ia, io; /* their i= keys, echoed */
  BUF queue;       /* bytes waiting for the pty */
  int writable;    /* the UI watches the pty for us */
} PANE;

typedef struct {
  char *mime;
  BUF data;     /* sent ahead, or come since it was asked for */
  int complete; /* all of it */
  int asked;    /* t=e:x=5 sent, the answer not ended */
} TYPE;

struct CTUI_WM_TERM_DND {
  CTUI_WM_TERM_DND_OPS ops;
  int can; /* the host does it */
  PANE *panes;
  int npanes;
  XFER *x;
  int nx;
  /* the drag over the window: the pane it's over and the cell it was
   * last told at, its types and whether the pane has them, the pane's
   * answer (-1: none yet) */
  int over, orow, ocol;
  char offered[MIMES];
  unsigned src_actions;
  int told_types, answer;
  /* dropped on drop_pane: its types; requests queued (their x=), the one
   * being read (req_fd -1: asked of the host, not come) */
  int dropped, drop_pane;
  char dropped_types[MIMES];
  int reqs[MAX_REQUESTS], nreqs, reading;
  /* the gesture: the pane the left button went down on (0: none), where
   * in the window and in the pane (what t=o names: the drag's start) */
  int g_pane, gx, gy;
  CTUI_WM_TERM_DND_AT g_at;
  /* our drag: 0 none, 1 its types being said, 2 being built, 3 START
   * sent, 4 on; the pane, its actions, its types, the chunked code being
   * read (its type's index, -1 a picture; B64 state) */
  int s_state, s_pane;
  unsigned s_actions;
  BUF s_list;
  TYPE types[MAX_TYPES];
  int ntypes;
  int p_idx, p_on;
  B64 p_b64;
  int e_idx;
  B64 e_b64;
};

/* --- the panes --- */

static PANE *pane_of(CTUI_WM_TERM_DND *d, int id, int make) {
  for (int i = 0; i < d->npanes; i++) {
    if (d->panes[i].id == id) {
      return &d->panes[i];
    }
  }
  if (!make || id <= 0) {
    return NULL;
  }
  PANE *p = realloc(d->panes, (size_t)(d->npanes + 1) * sizeof *p);
  if (!p) {
    return NULL;
  }
  d->panes = p;
  p = &d->panes[d->npanes++];
  memset(p, 0, sizeof *p);
  p->id = id;
  return p;
}

static const PANE *pane_get(const CTUI_WM_TERM_DND *d, int id) {
  for (int i = 0; i < d->npanes; i++) {
    if (d->panes[i].id == id) {
      return &d->panes[i];
    }
  }
  return NULL;
}

/* the queue into the pty while it takes it */
static void flush(CTUI_WM_TERM_DND *d, PANE *p) {
  while (p->queue.off < p->queue.len) {
    long w = d->ops.to_pane(d->ops.ctx, p->id, p->queue.s + p->queue.off,
                            p->queue.len - p->queue.off);
    if (w < 0) {
      p->queue.off = p->queue.len; /* gone: dropped */
      break;
    }
    if (w == 0) {
      break;
    }
    p->queue.off += (size_t)w;
  }
  int want = p->queue.off < p->queue.len;
  if (want != p->writable && d->ops.pane_writable) {
    d->ops.pane_writable(d->ops.ctx, p->id, want);
  }
  p->writable = want;
  if (!want) {
    p->queue.off = p->queue.len = 0;
  }
}

static void put(CTUI_WM_TERM_DND *d, int pane, const char *b, size_t n) {
  PANE *p = pane_of(d, pane, 1);
  if (!p || !n) {
    return;
  }
  if (p->queue.off < p->queue.len) {
    buf_add(&p->queue, b, n);
    return;
  }
  long w = d->ops.to_pane(d->ops.ctx, pane, b, n);
  if (w >= 0 && (size_t)w < n) {
    buf_add(&p->queue, b + w, n - (size_t)w);
    flush(d, p);
  }
}

/* ESC ] 72 ; keys [:i=] [; payload] ESC \ to pane, whole in one write
 * (a pane's linked app takes it as one OSC) */
static void code(CTUI_WM_TERM_DND *d, int pane, unsigned id, const char *keys,
                 const char *payload, size_t n) {
  char head[160], stack[CHUNK + 200];
  int h = id ? snprintf(head, sizeof head, "\x1b]72;%s:i=%u", keys, id)
             : snprintf(head, sizeof head, "\x1b]72;%s", keys);
  if (h < 0 || (size_t)h >= sizeof head) {
    return;
  }
  size_t len = (size_t)h + (payload ? 1 + n : 0) + 2;
  char *b = len <= sizeof stack ? stack : malloc(len);
  if (!b) {
    return;
  }
  memcpy(b, head, (size_t)h);
  size_t at = (size_t)h;
  if (payload) {
    b[at++] = ';';
    memcpy(b + at, payload, n);
    at += n;
  }
  memcpy(b + at, "\x1b\\", 2);
  put(d, pane, b, len);
  if (b != stack) {
    free(b);
  }
}

static unsigned id_a(const CTUI_WM_TERM_DND *d, int pane) {
  const PANE *p = pane_get(d, pane);
  return p ? p->ia : 0;
}

static unsigned id_o(const CTUI_WM_TERM_DND *d, int pane) {
  const PANE *p = pane_get(d, pane);
  return p ? p->io : 0;
}

/* data in chunks: keys + m=1 on each, its last chunk with no m */
static void data_codes(CTUI_WM_TERM_DND *d, int pane, unsigned id,
                       const char *keys, const unsigned char *p, size_t n,
                       int last) {
  char b64[CHUNK + 8], k[128];
  for (size_t at = 0; at < n; at += CHUNK_RAW) {
    size_t c = n - at < CHUNK_RAW ? n - at : CHUNK_RAW;
    size_t e = ctui_util_base64_encode(p + at, c, b64, sizeof b64);
    snprintf(k, sizeof k, "%s:m=1", keys);
    code(d, pane, id, k, b64, e);
  }
  if (last) {
    code(d, pane, id, keys, NULL, 0);
  }
}

/* --- the keys of a code --- */

typedef struct {
  int t, m;
  long i, o, x, y, X, Y;
  int has_x, has_y, has_bigy;
} KEYS;

static void keys_parse(const char *meta, size_t n, KEYS *k) {
  memset(k, 0, sizeof *k);
  k->t = 'a';
  size_t at = 0;
  while (at < n) {
    size_t end = at;
    while (end < n && meta[end] != ':') {
      end++;
    }
    if (end - at >= 2 && meta[at + 1] == '=') {
      char key = meta[at];
      char val[24];
      size_t vl = end - at - 2;
      vl = vl < sizeof val - 1 ? vl : sizeof val - 1;
      memcpy(val, meta + at + 2, vl);
      val[vl] = '\0';
      long v = strtol(val, NULL, 10);
      switch (key) {
      case 't':
        k->t = (unsigned char)val[0];
        break;
      case 'm':
        k->m = v != 0;
        break;
      case 'i':
        k->i = v;
        break;
      case 'o':
        k->o = v;
        break;
      case 'x':
        k->x = v, k->has_x = 1;
        break;
      case 'y':
        k->y = v, k->has_y = 1;
        break;
      case 'X':
        k->X = v;
        break;
      case 'Y':
        k->Y = v, k->has_bigy = 1;
        break;
      default:
        break;
      }
    }
    at = end + 1;
  }
}

/* the n-th (1-based) of space-separated types into out; 0, or -1 */
static int type_nth(const char *list, int nth, char *out, size_t cap) {
  int i = 1;
  for (const char *p = list; *p;) {
    p += strspn(p, " ");
    size_t n = strcspn(p, " ");
    if (!n) {
      break;
    }
    if (i++ == nth) {
      if (n >= cap) {
        return -1;
      }
      memcpy(out, p, n);
      out[n] = '\0';
      return 0;
    }
    p += n;
  }
  return -1;
}

/* --- the fds --- */

static XFER *xfer_new(CTUI_WM_TERM_DND *d, int fd, int out, int idx) {
  XFER *x = realloc(d->x, (size_t)(d->nx + 1) * sizeof *x);
  if (!x) {
    close(fd);
    return NULL;
  }
  d->x = x;
  x = &d->x[d->nx++];
  memset(x, 0, sizeof *x);
  x->fd = fd;
  x->out = out;
  x->idx = idx;
  return x;
}

static void xfer_end(CTUI_WM_TERM_DND *d, XFER *x) {
  int i = (int)(x - d->x);
  if (d->ops.watch) {
    d->ops.watch(d->ops.ctx, x->fd, 0);
  }
  close(x->fd);
  buf_free(&x->buf);
  d->x[i] = d->x[--d->nx];
}

/* --- drops in --- */

static void drop_reset(CTUI_WM_TERM_DND *d) {
  for (int i = d->nx - 1; i >= 0; i--) {
    if (!d->x[i].out) {
      xfer_end(d, &d->x[i]);
    }
  }
  d->dropped = d->drop_pane = 0;
  d->dropped_types[0] = '\0';
  d->nreqs = 0;
  d->reading = 0;
}

static void over_reset(CTUI_WM_TERM_DND *d) {
  d->over = 0;
  d->offered[0] = '\0';
  d->told_types = 0;
  d->answer = -1;
}

static void accept_none(CTUI_WM_TERM_DND *d) {
  CTUI_LINK_DND m = {.kind = CTUI_LINK_DND_ACCEPT};
  d->ops.host(d->ops.ctx, &m, "");
}

/* the drag at the window's place: the pane under it told, the one it left
 * told it went */
static void drag_over(CTUI_WM_TERM_DND *d, const CTUI_LINK_DND *m) {
  CTUI_WM_TERM_DND_AT at = {0};
  if (d->ops.locate(d->ops.ctx, m->row, m->col, m->px, m->py, &at) != 0) {
    at.pane = 0;
  }
  const PANE *p = at.pane ? pane_get(d, at.pane) : NULL;
  int pane = p && p->accepts ? at.pane : 0;
  if (pane != d->over) {
    if (d->over) {
      code(d, d->over, id_a(d, d->over), "t=m:x=-1:y=-1", NULL, 0);
    }
    if (d->answer != 0) {
      accept_none(d); /* until the new pane says */
    }
    d->over = pane;
    d->told_types = 0;
    d->answer = -1;
  }
  if (!pane) {
    d->answer = 0;
    return;
  }
  if (d->told_types && at.row == d->orow && at.col == d->ocol) {
    return;
  }
  char k[128];
  snprintf(k, sizeof k, "t=m:x=%d:y=%d:X=%d:Y=%d:o=%u", at.col, at.row, at.px,
           at.py, d->src_actions & 3u);
  d->orow = at.row;
  d->ocol = at.col;
  if (d->told_types) {
    code(d, pane, id_a(d, pane), k, NULL, 0);
  } else {
    code(d, pane, id_a(d, pane), k, d->offered, strlen(d->offered));
    d->told_types = 1;
  }
}

/* the pane's answer to the drag over it: its first type taken, or none */
static void drop_answer(CTUI_WM_TERM_DND *d, int pane, const KEYS *k,
                        const char *payload) {
  if (pane != d->over || d->dropped) {
    return;
  }
  char first[256] = "";
  if (payload && *payload) {
    type_nth(payload, 1, first, sizeof first);
  }
  int op = (int)(k->o == 1 || k->o == 2 ? k->o : 0);
  if (op && !first[0]) {
    /* the types as before: the first offered */
    type_nth(d->offered, 1, first, sizeof first);
  }
  d->answer = op;
  CTUI_LINK_DND m = {.kind = CTUI_LINK_DND_ACCEPT, .action = (uint32_t)op};
  d->ops.host(d->ops.ctx, &m, op ? first : "");
}

static void request_next(CTUI_WM_TERM_DND *d) {
  while (!d->reading && d->nreqs > 0) {
    int idx = d->reqs[0];
    memmove(d->reqs, d->reqs + 1, (size_t)--d->nreqs * sizeof *d->reqs);
    char mime[256];
    if (type_nth(d->dropped_types, idx, mime, sizeof mime) != 0) {
      char k[48];
      snprintf(k, sizeof k, "t=R:x=%d", idx);
      code(d, d->drop_pane, id_a(d, d->drop_pane), k, "ENOENT", 6);
      continue;
    }
    CTUI_LINK_DND m = {.kind = CTUI_LINK_DND_RECEIVE, .tag = (uint32_t)idx};
    if (d->ops.host(d->ops.ctx, &m, mime) != 0) {
      char k[48];
      snprintf(k, sizeof k, "t=R:x=%d", idx);
      code(d, d->drop_pane, id_a(d, d->drop_pane), k, "EIO", 3);
      continue;
    }
    d->reading = idx;
  }
}

/* the pane's t=r: data asked for, or the drop done */
static void drop_request(CTUI_WM_TERM_DND *d, int pane, const KEYS *k) {
  unsigned id = id_a(d, pane);
  char kk[64];
  if (!k->has_x && !k->has_bigy) {
    if (d->dropped && pane == d->drop_pane) {
      CTUI_LINK_DND m = {.kind = CTUI_LINK_DND_FINISH,
                         .action =
                             (uint32_t)(k->o == 1 || k->o == 2 ? k->o : 0)};
      d->ops.host(d->ops.ctx, &m, "");
      drop_reset(d);
    }
    return;
  }
  if (k->has_bigy || k->has_y) {
    /* a remote file's or a directory's: not here (local only) */
    snprintf(kk, sizeof kk, k->has_bigy ? "t=R:Y=%ld:x=%ld" : "t=R:x=%ld:y=%ld",
             k->has_bigy ? k->Y : k->x, k->has_bigy ? k->x : k->y);
    code(d, pane, id, kk, "EINVAL", 6);
    return;
  }
  snprintf(kk, sizeof kk, "t=R:x=%ld", k->x);
  if (!d->dropped || pane != d->drop_pane) {
    code(d, pane, id, kk, "EPERM", 5);
    return;
  }
  if (d->nreqs >= MAX_REQUESTS) {
    code(d, pane, id, kk, "EMFILE", 6);
    CTUI_LINK_DND m = {.kind = CTUI_LINK_DND_FINISH};
    d->ops.host(d->ops.ctx, &m, "");
    drop_reset(d);
    return;
  }
  d->reqs[d->nreqs++] = (int)k->x;
  request_next(d);
}

/* the host's pipe for the data being read */
static void drop_data(CTUI_WM_TERM_DND *d, const CTUI_LINK_DND *m, int fd) {
  int idx = (int)m->tag;
  if (!d->dropped || idx != d->reading) {
    if (fd >= 0) {
      close(fd);
    }
    return;
  }
  if (fd < 0) {
    char k[48];
    snprintf(k, sizeof k, "t=R:x=%d", idx);
    code(d, d->drop_pane, id_a(d, d->drop_pane), k, "EIO", 3);
    d->reading = 0;
    request_next(d);
    return;
  }
  if (xfer_new(d, fd, 0, idx) && d->ops.watch) {
    d->ops.watch(d->ops.ctx, fd, CTUI_IO_READ);
  }
}

/* a drop's pipe readable: what came sent on, its end the last chunk */
static void drop_read(CTUI_WM_TERM_DND *d, XFER *x) {
  PANE *p = pane_of(d, d->drop_pane, 0);
  if (p && p->queue.len - p->queue.off > QUEUE_HIGH) {
    return; /* the pane catches up first (the queue's writable wakes us) */
  }
  unsigned char buf[CHUNK_RAW * 16 + 3];
  memcpy(buf, x->left, (size_t)x->nleft);
  ssize_t r = read(x->fd, buf + x->nleft, sizeof buf - 3 - (size_t)x->nleft);
  if (r < 0 && (errno == EAGAIN || errno == EINTR)) {
    return;
  }
  char k[48];
  snprintf(k, sizeof k, "t=r:x=%d", x->idx);
  unsigned id = id_a(d, d->drop_pane);
  if (r <= 0) {
    if (r < 0) {
      snprintf(k, sizeof k, "t=R:x=%d", x->idx);
      code(d, d->drop_pane, id, k, "EIO", 3);
    } else {
      data_codes(d, d->drop_pane, id, k, buf, (size_t)x->nleft, 1);
    }
    xfer_end(d, x);
    d->reading = 0;
    request_next(d);
    return;
  }
  size_t have = (size_t)x->nleft + (size_t)r;
  size_t whole = have / 3 * 3; /* no padding before the end */
  data_codes(d, d->drop_pane, id, k, buf, whole, 0);
  x->nleft = (int)(have - whole);
  memcpy(x->left, buf + whole, (size_t)x->nleft);
}

/* --- drags out --- */

static void drag_clear(CTUI_WM_TERM_DND *d) {
  for (int i = 0; i < d->ntypes; i++) {
    free(d->types[i].mime);
    buf_free(&d->types[i].data);
  }
  d->ntypes = 0;
  buf_free(&d->s_list);
  d->s_state = d->s_pane = 0;
  d->s_actions = 0;
  d->p_on = 0;
  d->e_idx = -1;
}

/* the drag's end: its pipes still being written finish on their own,
 * those waiting for the program's data end now */
static void drag_end(CTUI_WM_TERM_DND *d) {
  for (int i = d->nx - 1; i >= 0; i--) {
    if (d->x[i].out && !d->x[i].complete) {
      xfer_end(d, &d->x[i]);
    }
  }
  drag_clear(d);
}

static void drag_error(CTUI_WM_TERM_DND *d, int pane, const char *err) {
  code(d, pane, id_o(d, pane), "t=E", err, strlen(err));
  if (d->s_state >= 3) {
    CTUI_LINK_DND m = {.kind = CTUI_LINK_DND_CANCEL};
    d->ops.host(d->ops.ctx, &m, "");
  }
  drag_end(d);
}

static int type_index(const CTUI_WM_TERM_DND *d, const char *mime) {
  for (int i = 0; i < d->ntypes; i++) {
    if (strcmp(d->types[i].mime, mime) == 0) {
      return i;
    }
  }
  return -1;
}

/* the program's types for its drag (t=o:o=;types, chunked) */
static void drag_types(CTUI_WM_TERM_DND *d, int pane, const KEYS *k,
                       const char *payload) {
  if (d->s_state > 2 || (d->s_state && d->s_pane != pane)) {
    code(d, pane, id_o(d, pane), "t=E", "EINVAL", 6);
    return;
  }
  if (!d->s_state) {
    drag_clear(d);
    d->s_pane = pane;
    d->s_actions = (unsigned)(k->o & 3);
    d->s_state = 1;
  }
  if (payload && buf_add(&d->s_list, payload, strlen(payload)) != 0) {
    drag_error(d, pane, "ENOMEM");
    return;
  }
  if (d->s_list.len > MIMES - 1) {
    drag_error(d, pane, "EFBIG");
    return;
  }
  if (k->m) {
    return;
  }
  for (const char *p = d->s_list.s ? d->s_list.s : ""; *p;) {
    p += strspn(p, " ");
    size_t n = strcspn(p, " ");
    if (!n) {
      break;
    }
    if (d->ntypes == MAX_TYPES) {
      drag_error(d, pane, "EFBIG");
      return;
    }
    TYPE *t = &d->types[d->ntypes];
    memset(t, 0, sizeof *t);
    t->mime = strndup(p, n);
    if (!t->mime) {
      drag_error(d, pane, "ENOMEM");
      return;
    }
    d->ntypes++;
    p += n;
  }
  d->s_state = d->ntypes ? 2 : 0;
  if (!d->ntypes) {
    drag_clear(d);
  }
}

static size_t present_total(const CTUI_WM_TERM_DND *d) {
  size_t n = 0;
  for (int i = 0; i < d->ntypes; i++) {
    n += d->types[i].data.len;
  }
  return n;
}

/* data sent ahead (t=p:x=idx; x < 0 a picture: read, not used) */
static void drag_present(CTUI_WM_TERM_DND *d, int pane, const KEYS *k,
                         const char *payload) {
  if (d->s_state != 2 || pane != d->s_pane) {
    code(d, pane, id_o(d, pane), "t=E", "EINVAL", 6);
    return;
  }
  if (!d->p_on) {
    /* a chunked code's first: its keys are the ones that count */
    d->p_on = 1;
    d->p_idx = k->x < 0 ? -1 : (int)k->x;
    memset(&d->p_b64, 0, sizeof d->p_b64);
    if (d->p_idx >= d->ntypes) {
      d->p_on = 0;
      drag_error(d, pane, "EINVAL");
      return;
    }
    if (d->p_idx >= 0) {
      d->types[d->p_idx].data.len = 0;
      d->types[d->p_idx].complete = 0;
    }
  }
  if (d->p_idx >= 0 && payload && *payload) {
    if (b64_feed(&d->p_b64, payload, strlen(payload),
                 &d->types[d->p_idx].data) != 0) {
      drag_error(d, pane, "ENOMEM");
      return;
    }
    if (present_total(d) > PRESENT_CAP) {
      drag_error(d, pane, "EFBIG");
      return;
    }
  }
  if (!k->m) {
    if (d->p_idx >= 0) {
      d->types[d->p_idx].complete = 1;
    }
    d->p_on = 0;
  }
}

/* t=P: x=-1 starts it; another index (its picture) changes nothing here */
static void drag_start(CTUI_WM_TERM_DND *d, int pane, const KEYS *k) {
  if (k->x != -1) {
    return;
  }
  if (d->s_state != 2 || pane != d->s_pane) {
    code(d, pane, id_o(d, pane), "t=E", "EINVAL", 6);
    return;
  }
  char list[MIMES];
  size_t at = 0;
  for (int i = 0; i < d->ntypes; i++) {
    int w = snprintf(list + at, sizeof list - at, "%s%s", at ? " " : "",
                     d->types[i].mime);
    if (w < 0 || (size_t)w >= sizeof list - at) {
      drag_error(d, pane, "EFBIG");
      return;
    }
    at += (size_t)w;
  }
  CTUI_LINK_DND m = {.kind = CTUI_LINK_DND_START,
                     .actions = d->s_actions ? d->s_actions : 1};
  if (!d->can || d->ops.host(d->ops.ctx, &m, list) != 0) {
    drag_error(d, pane, "EPERM");
    return;
  }
  d->s_state = 3;
}

/* the type's data for the pipes waiting on it */
static void drag_feed(CTUI_WM_TERM_DND *d, int idx) {
  TYPE *t = &d->types[idx];
  for (int i = 0; i < d->nx; i++) {
    XFER *x = &d->x[i];
    if (!x->out || x->complete || x->idx != idx) {
      continue;
    }
    if (t->complete) {
      buf_add(&x->buf, t->data.s ? t->data.s : "", t->data.len);
      x->complete = 1;
      if (d->ops.watch) {
        d->ops.watch(d->ops.ctx, x->fd, CTUI_IO_WRITE);
      }
    }
  }
}

/* the program's answer to a t=e:x=5 (t=e:y=idx, chunked), or its error */
static void drag_data(CTUI_WM_TERM_DND *d, int pane, const KEYS *k,
                      const char *payload, int err) {
  if (pane != d->s_pane || d->s_state < 3) {
    /* before the drag started: kitty's EINVAL; after it ended, late
     * chunks: nothing */
    if (!err && pane == d->s_pane && d->s_state) {
      code(d, pane, id_o(d, pane), "t=E", "EINVAL", 6);
    }
    return;
  }
  if (err && k->has_y && k->y == -1) {
    CTUI_LINK_DND m = {.kind = CTUI_LINK_DND_CANCEL};
    d->ops.host(d->ops.ctx, &m, "");
    drag_end(d);
    return;
  }
  if (err && !k->has_y) {
    /* the whole drag's (a remote one's): it ends */
    CTUI_LINK_DND m = {.kind = CTUI_LINK_DND_CANCEL};
    d->ops.host(d->ops.ctx, &m, "");
    drag_end(d);
    return;
  }
  int idx = d->e_idx >= 0 ? d->e_idx : (int)k->y;
  if (idx < 0 || idx >= d->ntypes) {
    return;
  }
  TYPE *t = &d->types[idx];
  if (err) {
    t->asked = 0;
    for (int i = d->nx - 1; i >= 0; i--) {
      if (d->x[i].out && !d->x[i].complete && d->x[i].idx == idx) {
        xfer_end(d, &d->x[i]);
      }
    }
    return;
  }
  if (d->e_idx < 0) {
    d->e_idx = idx;
    memset(&d->e_b64, 0, sizeof d->e_b64);
    t->data.len = 0;
  }
  if (payload && *payload) {
    if (b64_feed(&d->e_b64, payload, strlen(payload), &t->data) != 0 ||
        t->data.len > PRESENT_CAP) {
      drag_error(d, pane, "EFBIG");
      return;
    }
  }
  if (!k->m) {
    d->e_idx = -1;
    t->asked = 0;
    t->complete = 1;
    drag_feed(d, idx);
  }
}

/* the host wants the drag's data as mime into fd */
static void drag_send(CTUI_WM_TERM_DND *d, const char *mime, int fd) {
  int idx = d->s_state >= 3 ? type_index(d, mime) : -1;
  if (idx < 0 || fd < 0) {
    if (fd >= 0) {
      close(fd);
    }
    return;
  }
  if (!xfer_new(d, fd, 1, idx)) {
    return;
  }
  TYPE *t = &d->types[idx];
  if (t->complete) {
    drag_feed(d, idx);
  } else if (!t->asked && d->e_idx < 0) {
    t->asked = 1;
    char k[48];
    snprintf(k, sizeof k, "t=e:x=5:y=%d", idx);
    code(d, d->s_pane, id_o(d, d->s_pane), k, NULL, 0);
  }
}

/* a drag pipe writable: what's in its buffer */
static void drag_write(CTUI_WM_TERM_DND *d, XFER *x) {
  while (x->buf.off < x->buf.len) {
    ssize_t w = write(x->fd, x->buf.s + x->buf.off, x->buf.len - x->buf.off);
    if (w > 0) {
      x->buf.off += (size_t)w;
      continue;
    }
    if (w < 0 && errno == EINTR) {
      continue;
    }
    if (w < 0 && errno == EAGAIN) {
      return;
    }
    break; /* the reader went */
  }
  xfer_end(d, x);
}

/* the host's word on our drag */
static void drag_event(CTUI_WM_TERM_DND *d, const CTUI_LINK_DND *m,
                       const char *mimes) {
  int pane = d->s_pane;
  if (!pane || d->s_state < 3) {
    return;
  }
  unsigned id = id_o(d, pane);
  char k[64];
  switch (m->kind) {
  case CTUI_LINK_DND_S_STARTED:
    d->s_state = 4;
    code(d, pane, id, "t=E", "OK", 2);
    if (d->ops.grab_lost) {
      d->ops.grab_lost(d->ops.ctx);
    }
    break;
  case CTUI_LINK_DND_S_CANCELLED:
    if (d->s_state == 3) {
      code(d, pane, id, "t=E", "EPERM", 5);
    } else {
      code(d, pane, id, "t=e:x=4:y=1", NULL, 0);
    }
    drag_end(d);
    break;
  case CTUI_LINK_DND_S_TARGET: {
    int idx = mimes && *mimes ? type_index(d, mimes) : -1;
    if (idx >= 0) {
      snprintf(k, sizeof k, "t=e:x=1:y=%d", idx);
      code(d, pane, id, k, NULL, 0);
    }
    break;
  }
  case CTUI_LINK_DND_S_ACTION:
    snprintf(k, sizeof k, "t=e:x=2:o=%u", m->actions & 3u);
    code(d, pane, id, k, NULL, 0);
    break;
  case CTUI_LINK_DND_S_DROPPED:
    code(d, pane, id, "t=e:x=3", NULL, 0);
    break;
  case CTUI_LINK_DND_S_FINISHED:
    code(d, pane, id, "t=e:x=4:y=0", NULL, 0);
    drag_end(d); /* the taker's done: pipes still waiting on data end */
    break;
  default:
    break;
  }
}

/* --- in --- */

void ctui_wm_term_dnd_code(CTUI_WM_TERM_DND *d, int pane, const char *body,
                           size_t n) {
  const char *semi = memchr(body, ';', n);
  size_t mlen = semi ? (size_t)(semi - body) : n;
  const char *payload = semi ? semi + 1 : NULL;
  KEYS k;
  keys_parse(body, mlen, &k);
  ctui_logf(E_INF, "[CTUI_WM:TERM] - dnd pane %d: %.*s\n", pane,
            (int)(n < 120 ? n : 120), body);
  PANE *p = pane_of(d, pane, 1);
  if (!p) {
    return;
  }
  switch (k.t) {
  case 'q':
    code(d, pane, (unsigned)k.i, "t=q", NULL, 0);
    break;
  case 'a':
    if (k.x != 1) { /* x=1: its machine id, nothing more */
      p->accepts = 1;
      p->ia = (unsigned)k.i;
    }
    break;
  case 'A':
    p->accepts = 0;
    if (d->over == pane) {
      accept_none(d);
      d->over = 0;
      d->answer = 0;
    }
    break;
  case 'm':
    drop_answer(d, pane, &k, payload);
    break;
  case 'r':
    drop_request(d, pane, &k);
    break;
  case 'o':
    if (k.x == 1) {
      p->offers = 1;
      p->io = (unsigned)k.i;
    } else if (k.x == 2) {
      p->offers = 0;
      if (d->s_pane == pane) {
        if (d->s_state >= 3) {
          CTUI_LINK_DND m = {.kind = CTUI_LINK_DND_CANCEL};
          d->ops.host(d->ops.ctx, &m, "");
        }
        drag_end(d);
      }
    } else {
      drag_types(d, pane, &k, payload);
    }
    break;
  case 'p':
    drag_present(d, pane, &k, payload);
    break;
  case 'P':
    drag_start(d, pane, &k);
    break;
  case 'e':
    drag_data(d, pane, &k, payload, 0);
    break;
  case 'E':
    drag_data(d, pane, &k, payload, 1);
    break;
  default:
    break;
  }
}

void ctui_wm_term_dnd_host(CTUI_WM_TERM_DND *d, const CTUI_LINK_DND *m,
                           const char *mimes, int fd) {
  ctui_logf(E_INF, "[CTUI_WM:TERM] - dnd host %u (%s)%s\n", m->kind,
            mimes ? mimes : "", fd >= 0 ? " + fd" : "");
  switch (m->kind) {
  case CTUI_LINK_DND_CAN:
    d->can = 1;
    break;
  case CTUI_LINK_DND_ENTER:
    over_reset(d);
    snprintf(d->offered, sizeof d->offered, "%s", mimes);
    d->src_actions = m->actions;
    drag_over(d, m);
    break;
  case CTUI_LINK_DND_MOTION:
    d->src_actions = m->actions ? m->actions : d->src_actions;
    drag_over(d, m);
    break;
  case CTUI_LINK_DND_LEAVE:
    if (d->over) {
      code(d, d->over, id_a(d, d->over), "t=m:x=-1:y=-1", NULL, 0);
    }
    over_reset(d);
    break;
  case CTUI_LINK_DND_DROP: {
    drag_over(d, m);
    int pane = d->over;
    if (!pane || d->answer <= 0) {
      CTUI_LINK_DND f = {.kind = CTUI_LINK_DND_FINISH};
      d->ops.host(d->ops.ctx, &f, "");
      if (pane) {
        code(d, pane, id_a(d, pane), "t=m:x=-1:y=-1", NULL, 0);
      }
      over_reset(d);
      break;
    }
    drop_reset(d);
    d->dropped = 1;
    d->drop_pane = pane;
    snprintf(d->dropped_types, sizeof d->dropped_types, "%s", mimes);
    CTUI_WM_TERM_DND_AT at = {0};
    d->ops.locate(d->ops.ctx, m->row, m->col, m->px, m->py, &at);
    char k[128];
    snprintf(k, sizeof k, "t=M:x=%d:y=%d:X=%d:Y=%d:o=%u", at.col, at.row, at.px,
             at.py, d->src_actions & 3u);
    code(d, pane, id_a(d, pane), k, mimes, strlen(mimes));
    over_reset(d);
    break;
  }
  case CTUI_LINK_DND_DATA:
    drop_data(d, m, fd);
    fd = -1;
    break;
  case CTUI_LINK_DND_SEND:
    drag_send(d, mimes, fd);
    fd = -1;
    break;
  default:
    drag_event(d, m, mimes);
    break;
  }
  if (fd >= 0) {
    close(fd);
  }
}

void ctui_wm_term_dnd_ready(CTUI_WM_TERM_DND *d, int fd) {
  for (int i = 0; i < d->nx; i++) {
    if (d->x[i].fd == fd) {
      if (d->x[i].out) {
        drag_write(d, &d->x[i]);
      } else {
        drop_read(d, &d->x[i]);
      }
      return;
    }
  }
}

int ctui_wm_term_dnd_mouse(CTUI_WM_TERM_DND *d, int action,
                           const CTUI_WM_TERM_DND_AT *at, int wpx, int wpy) {
  if (action == CTUI_MOUSE_PRESS) {
    const PANE *p = at->pane ? pane_get(d, at->pane) : NULL;
    d->g_pane = p && p->offers && d->can ? at->pane : 0;
    d->gx = wpx;
    d->gy = wpy;
    d->g_at = *at;
    return 0;
  }
  if (action == CTUI_MOUSE_RELEASE || !d->g_pane) {
    d->g_pane = 0;
    return 0;
  }
  long dx = wpx - d->gx, dy = wpy - d->gy;
  if (dx * dx + dy * dy <=
      (long)CTUI_WM_TERM_DND_THRESHOLD * CTUI_WM_TERM_DND_THRESHOLD) {
    return 0;
  }
  int pane = d->g_pane;
  d->g_pane = 0;
  if (d->s_state >= 3) {
    return 0; /* one of ours already going */
  }
  drag_clear(d);
  char k[128];
  /* where it started: what's dragged is what the press was on */
  snprintf(k, sizeof k, "t=o:x=%d:y=%d:X=%d:Y=%d", d->g_at.col, d->g_at.row,
           d->g_at.px, d->g_at.py);
  code(d, pane, id_o(d, pane), k, NULL, 0);
  return 1;
}

/* --- the queue, the panes --- */

size_t ctui_wm_term_dnd_pending(const CTUI_WM_TERM_DND *d, int pane) {
  const PANE *p = pane_get(d, pane);
  return p ? p->queue.len - p->queue.off : 0;
}

int ctui_wm_term_dnd_write(CTUI_WM_TERM_DND *d, int pane, const char *b,
                           size_t n) {
  PANE *p = pane_of(d, pane, 0);
  if (!p || p->queue.off >= p->queue.len) {
    return 0;
  }
  buf_add(&p->queue, b, n);
  return 1;
}

void ctui_wm_term_dnd_pane_writable(CTUI_WM_TERM_DND *d, int pane) {
  PANE *p = pane_of(d, pane, 0);
  if (!p) {
    return;
  }
  flush(d, p);
  /* the drop's pipe, held while the queue was full */
  if (d->drop_pane == pane && p->queue.len - p->queue.off <= QUEUE_HIGH) {
    for (int i = 0; i < d->nx; i++) {
      if (!d->x[i].out) {
        drop_read(d, &d->x[i]);
        break;
      }
    }
  }
}

void ctui_wm_term_dnd_pane_gone(CTUI_WM_TERM_DND *d, int pane) {
  if (d->over == pane) {
    accept_none(d);
    over_reset(d);
  }
  if (d->dropped && d->drop_pane == pane) {
    CTUI_LINK_DND m = {.kind = CTUI_LINK_DND_FINISH};
    d->ops.host(d->ops.ctx, &m, "");
    drop_reset(d);
  }
  if (d->s_pane == pane) {
    if (d->s_state >= 3) {
      CTUI_LINK_DND m = {.kind = CTUI_LINK_DND_CANCEL};
      d->ops.host(d->ops.ctx, &m, "");
    }
    drag_end(d);
  }
  if (d->g_pane == pane) {
    d->g_pane = 0;
  }
  for (int i = 0; i < d->npanes; i++) {
    if (d->panes[i].id == pane) {
      buf_free(&d->panes[i].queue);
      d->panes[i] = d->panes[--d->npanes];
      break;
    }
  }
}

int ctui_wm_term_dnd_accepts(const CTUI_WM_TERM_DND *d, int pane) {
  const PANE *p = pane_get(d, pane);
  return p && p->accepts;
}

int ctui_wm_term_dnd_offers(const CTUI_WM_TERM_DND *d, int pane) {
  const PANE *p = pane_get(d, pane);
  return p && p->offers;
}

/* --- its life --- */

CTUI_WM_TERM_DND *ctui_wm_term_dnd_new(const CTUI_WM_TERM_DND_OPS *ops) {
  CTUI_WM_TERM_DND *d = calloc(1, sizeof *d);
  if (d) {
    d->ops = *ops;
    d->answer = -1;
    d->e_idx = -1;
  }
  return d;
}

void ctui_wm_term_dnd_free(CTUI_WM_TERM_DND *d) {
  if (!d) {
    return;
  }
  while (d->nx) {
    xfer_end(d, &d->x[d->nx - 1]);
  }
  free(d->x);
  drag_clear(d);
  for (int i = 0; i < d->npanes; i++) {
    buf_free(&d->panes[i].queue);
  }
  free(d->panes);
  free(d);
}
