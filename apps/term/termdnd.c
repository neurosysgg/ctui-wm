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

static int buf_add(BUF *buf, const void *ptr, size_t text_len) {
  if (buf->off && buf->off == buf->len) {
    buf->off = buf->len = 0;
  }

  if (buf->len + text_len + 1 > buf->cap) {
    size_t cap = buf->cap ? buf->cap : 256;
    while (cap < buf->len + text_len + 1) {
      cap *= 2;
    }

    char *text = realloc(buf->s, cap);
    if (!text) {
      return -1;
    }

    buf->s = text;
    buf->cap = cap;
  }

  memcpy(buf->s + buf->len, ptr, text_len);
  buf->len += text_len;
  buf->s[buf->len] = '\0';

  return 0;
}

static void buf_free(BUF *buf) {
  free(buf->s);
  memset(buf, 0, sizeof *buf);
}

/* a base64 stream's decoder: chunks cut anywhere */
typedef struct {
  unsigned acc;
  int bits;
} B64;

static int b64_value(char ch) {
  if (ch >= 'A' && ch <= 'Z') {
    return ch - 'A';
  }

  if (ch >= 'a' && ch <= 'z') {
    return ch - 'a' + 26;
  }

  if (ch >= '0' && ch <= '9') {
    return ch - '0' + 52;
  }

  return ch == '+' ? 62 : ch == '/' ? 63 : -1;
}

static int b64_feed(B64 *st, const char *in, size_t len, BUF *out) {
  char tmp[CHUNK];
  size_t off = 0;

  for (size_t i = 0; i < len; i++) {
    int value = b64_value(in[i]);
    if (value < 0) {
      continue; /* padding */
    }

    st->acc = (st->acc << 6) | (unsigned)value;
    st->bits += 6;

    if (st->bits >= 8) {
      st->bits -= 8;
      tmp[off++] = (char)((st->acc >> st->bits) & 0xff);

      if (off == sizeof tmp) {
        if (buf_add(out, tmp, off) != 0) {
          return -1;
        }

        off = 0;
      }
    }
  }

  return off ? buf_add(out, tmp, off) : 0;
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

static PANE *pane_of(CTUI_WM_TERM_DND *dnd, int id, int make) {
  for (int i = 0; i < dnd->npanes; i++) {
    if (dnd->panes[i].id == id) {
      return &dnd->panes[i];
    }
  }

  if (!make || id <= 0) {
    return NULL;
  }

  PANE *pane = realloc(dnd->panes, (size_t)(dnd->npanes + 1) * sizeof *pane);
  if (!pane) {
    return NULL;
  }

  dnd->panes = pane;
  pane = &dnd->panes[dnd->npanes++];
  memset(pane, 0, sizeof *pane);
  pane->id = id;

  return pane;
}

static const PANE *pane_get(const CTUI_WM_TERM_DND *dnd, int id) {
  for (int i = 0; i < dnd->npanes; i++) {
    if (dnd->panes[i].id == id) {
      return &dnd->panes[i];
    }
  }

  return NULL;
}

/* the queue into the pty while it takes it */
static void flush(CTUI_WM_TERM_DND *dnd, PANE *pane) {
  while (pane->queue.off < pane->queue.len) {
    long w = dnd->ops.to_pane(dnd->ops.ctx, pane->id,
                              pane->queue.s + pane->queue.off,
                              pane->queue.len - pane->queue.off);
    if (w < 0) {
      pane->queue.off = pane->queue.len; /* gone: dropped */
      break;
    }

    if (w == 0) {
      break;
    }

    pane->queue.off += (size_t)w;
  }

  int want = pane->queue.off < pane->queue.len;
  if (want != pane->writable && dnd->ops.pane_writable) {
    dnd->ops.pane_writable(dnd->ops.ctx, pane->id, want);
  }

  pane->writable = want;
  if (!want) {
    pane->queue.off = pane->queue.len = 0;
  }
}

static void put(CTUI_WM_TERM_DND *dnd, int pane, const char *buf,
                size_t text_len) {
  PANE *pane_at = pane_of(dnd, pane, 1);
  if (!pane_at || !text_len) {
    return;
  }

  if (pane_at->queue.off < pane_at->queue.len) {
    buf_add(&pane_at->queue, buf, text_len);
    return;
  }

  long w = dnd->ops.to_pane(dnd->ops.ctx, pane, buf, text_len);
  if (w >= 0 && (size_t)w < text_len) {
    buf_add(&pane_at->queue, buf + w, text_len - (size_t)w);
    flush(dnd, pane_at);
  }
}

/* ESC ] 72 ; keys [:i=] [; payload] ESC \ to pane, whole in one write
 * (a pane's linked app takes it as one OSC) */
static void code(CTUI_WM_TERM_DND *dnd, int pane, unsigned id, const char *keys,
                 const char *payload, size_t text_len) {
  char head[160];
  char stack[CHUNK + 200];
  int h = id ? snprintf(head, sizeof head, "\x1b]72;%s:i=%u", keys, id)
             : snprintf(head, sizeof head, "\x1b]72;%s", keys);

  if (h < 0 || (size_t)h >= sizeof head) {
    return;
  }

  size_t len = (size_t)h + (payload ? 1 + text_len : 0) + 2;
  char *buf = len <= sizeof stack ? stack : malloc(len);

  if (!buf) {
    return;
  }

  memcpy(buf, head, (size_t)h);
  size_t at = (size_t)h;

  if (payload) {
    buf[at++] = ';';
    memcpy(buf + at, payload, text_len);
    at += text_len;
  }

  memcpy(buf + at, "\x1b\\", 2);
  put(dnd, pane, buf, len);

  if (buf != stack) {
    free(buf);
  }
}

static unsigned id_a(const CTUI_WM_TERM_DND *dnd, int pane) {
  const PANE *pane_at = pane_get(dnd, pane);
  return pane_at ? pane_at->ia : 0;
}

static unsigned id_o(const CTUI_WM_TERM_DND *dnd, int pane) {
  const PANE *pane_at = pane_get(dnd, pane);
  return pane_at ? pane_at->io : 0;
}

/* data in chunks: keys + m=1 on each, its last chunk with no m */
static void data_codes(CTUI_WM_TERM_DND *dnd, int pane, unsigned id,
                       const char *keys, const unsigned char *bytes, size_t len,
                       int last) {
  char b64[CHUNK + 8];
  char key[128];

  for (size_t at = 0; at < len; at += CHUNK_RAW) {
    size_t chunk_len = len - at < CHUNK_RAW ? len - at : CHUNK_RAW;
    size_t end =
        ctui_util_base64_encode(bytes + at, chunk_len, b64, sizeof b64);

    snprintf(key, sizeof key, "%s:m=1", keys);
    code(dnd, pane, id, key, b64, end);
  }

  if (last) {
    code(dnd, pane, id, keys, NULL, 0);
  }
}

/* --- the keys of a code --- */

typedef struct {
  int t, m;
  long i, o, x, y, X, Y;
  int has_x, has_y, has_bigy;
} KEYS;

static void keys_parse(const char *meta, size_t len, KEYS *keys) {
  memset(keys, 0, sizeof *keys);
  keys->t = 'a';
  size_t at = 0;

  while (at < len) {
    size_t end = at;
    while (end < len && meta[end] != ':') {
      end++;
    }

    if (end - at >= 2 && meta[at + 1] == '=') {
      char key = meta[at];
      char val[24];
      size_t value_len = end - at - 2;

      value_len = value_len < sizeof val - 1 ? value_len : sizeof val - 1;
      memcpy(val, meta + at + 2, value_len);
      val[value_len] = '\0';
      long number = strtol(val, NULL, 10);

      switch (key) {
      case 't':
        keys->t = (unsigned char)val[0];
        break;
      case 'm':
        keys->m = number != 0;
        break;
      case 'i':
        keys->i = number;
        break;
      case 'o':
        keys->o = number;
        break;
      case 'x':
        keys->x = number;
        keys->has_x = 1;
        break;
      case 'y':
        keys->y = number;
        keys->has_y = 1;
        break;
      case 'X':
        keys->X = number;
        break;
      case 'Y':
        keys->Y = number;
        keys->has_bigy = 1;
        break;
      default:
        break;
      }
    }

    at = end + 1;
  }
}

/* the `nth` (1-based) of space-separated types into out; 0, or -1 */
static int type_nth(const char *list, int nth, char *out, size_t cap) {
  int i = 1;
  for (const char *cur = list; *cur;) {
    cur += strspn(cur, " ");
    size_t len = strcspn(cur, " ");

    if (!len) {
      break;
    }

    if (i++ == nth) {
      if (len >= cap) {
        return -1;
      }

      memcpy(out, cur, len);
      out[len] = '\0';
      return 0;
    }

    cur += len;
  }

  return -1;
}

/* --- the fds --- */

static XFER *xfer_new(CTUI_WM_TERM_DND *dnd, int fd, int out, int idx) {
  XFER *x = realloc(dnd->x, (size_t)(dnd->nx + 1) * sizeof *x);
  if (!x) {
    close(fd);
    return NULL;
  }

  dnd->x = x;
  x = &dnd->x[dnd->nx++];
  memset(x, 0, sizeof *x);
  x->fd = fd;
  x->out = out;
  x->idx = idx;

  return x;
}

static void xfer_end(CTUI_WM_TERM_DND *dnd, XFER *x) {
  int i = (int)(x - dnd->x);
  if (dnd->ops.watch) {
    dnd->ops.watch(dnd->ops.ctx, x->fd, 0);
  }

  close(x->fd);
  buf_free(&x->buf);
  dnd->x[i] = dnd->x[--dnd->nx];
}

/* --- drops in --- */

static void drop_reset(CTUI_WM_TERM_DND *dnd) {
  for (int i = dnd->nx - 1; i >= 0; i--) {
    if (!dnd->x[i].out) {
      xfer_end(dnd, &dnd->x[i]);
    }
  }

  dnd->dropped = dnd->drop_pane = 0;
  dnd->dropped_types[0] = '\0';
  dnd->nreqs = 0;
  dnd->reading = 0;
}

static void over_reset(CTUI_WM_TERM_DND *dnd) {
  dnd->over = 0;
  dnd->offered[0] = '\0';
  dnd->told_types = 0;
  dnd->answer = -1;
}

static void accept_none(CTUI_WM_TERM_DND *dnd) {
  CTUI_LINK_DND link_dnd = {.kind = CTUI_LINK_DND_ACCEPT};
  dnd->ops.host(dnd->ops.ctx, &link_dnd, "");
}

/* the drag at the window's place: the pane under it told, the one it left
 * told it went */
static void drag_over(CTUI_WM_TERM_DND *dnd, const CTUI_LINK_DND *link_dnd) {
  CTUI_WM_TERM_DND_AT at = {0};
  if (dnd->ops.locate(dnd->ops.ctx, link_dnd->row, link_dnd->col, link_dnd->px,
                      link_dnd->py, &at) != 0) {
    at.pane = 0;
  }

  const PANE *pane_at = at.pane ? pane_get(dnd, at.pane) : NULL;
  int pane = pane_at && pane_at->accepts ? at.pane : 0;

  if (pane != dnd->over) {
    if (dnd->over) {
      code(dnd, dnd->over, id_a(dnd, dnd->over), "t=m:x=-1:y=-1", NULL, 0);
    }

    if (dnd->answer != 0) {
      accept_none(dnd); /* until the new pane says */
    }

    dnd->over = pane;
    dnd->told_types = 0;
    dnd->answer = -1;
  }

  if (!pane) {
    dnd->answer = 0;
    return;
  }

  if (dnd->told_types && at.row == dnd->orow && at.col == dnd->ocol) {
    return;
  }

  char key[128];
  snprintf(key, sizeof key, "t=m:x=%d:y=%d:X=%d:Y=%d:o=%u", at.col, at.row,
           at.px, at.py, dnd->src_actions & 3u);
  dnd->orow = at.row;
  dnd->ocol = at.col;

  if (dnd->told_types) {
    code(dnd, pane, id_a(dnd, pane), key, NULL, 0);
  }

  else {
    code(dnd, pane, id_a(dnd, pane), key, dnd->offered, strlen(dnd->offered));
    dnd->told_types = 1;
  }
}

/* the pane's answer to the drag over it: its first type taken, or none */
static void drop_answer(CTUI_WM_TERM_DND *dnd, int pane, const KEYS *keys,
                        const char *payload) {
  if (pane != dnd->over || dnd->dropped) {
    return;
  }

  char first[256] = "";
  if (payload && *payload) {
    type_nth(payload, 1, first, sizeof first);
  }

  int op = (int)(keys->o == 1 || keys->o == 2 ? keys->o : 0);
  if (op && !first[0]) {
    /* the types as before: the first offered */
    type_nth(dnd->offered, 1, first, sizeof first);
  }

  dnd->answer = op;
  CTUI_LINK_DND link_dnd = {.kind = CTUI_LINK_DND_ACCEPT,
                            .action = (uint32_t)op};

  dnd->ops.host(dnd->ops.ctx, &link_dnd, op ? first : "");
}

static void request_next(CTUI_WM_TERM_DND *dnd) {
  while (!dnd->reading && dnd->nreqs > 0) {
    int idx = dnd->reqs[0];
    memmove(dnd->reqs, dnd->reqs + 1, (size_t)--dnd->nreqs * sizeof *dnd->reqs);
    char mime[256];

    if (type_nth(dnd->dropped_types, idx, mime, sizeof mime) != 0) {
      char key[48];
      snprintf(key, sizeof key, "t=R:x=%d", idx);
      code(dnd, dnd->drop_pane, id_a(dnd, dnd->drop_pane), key, "ENOENT", 6);
      continue;
    }

    CTUI_LINK_DND link_dnd = {.kind = CTUI_LINK_DND_RECEIVE,
                              .tag = (uint32_t)idx};
    if (dnd->ops.host(dnd->ops.ctx, &link_dnd, mime) != 0) {
      char keys_text[48];
      snprintf(keys_text, sizeof keys_text, "t=R:x=%d", idx);
      code(dnd, dnd->drop_pane, id_a(dnd, dnd->drop_pane), keys_text, "EIO", 3);
      continue;
    }

    dnd->reading = idx;
  }
}

/* the pane's t=r: data asked for, or the drop done */
static void drop_request(CTUI_WM_TERM_DND *dnd, int pane, const KEYS *keys) {
  unsigned id = id_a(dnd, pane);
  char keys_text[64];

  if (!keys->has_x && !keys->has_bigy) {
    if (dnd->dropped && pane == dnd->drop_pane) {
      CTUI_LINK_DND message = {
          .kind = CTUI_LINK_DND_FINISH,
          .action = (uint32_t)(keys->o == 1 || keys->o == 2 ? keys->o : 0)};
      dnd->ops.host(dnd->ops.ctx, &message, "");
      drop_reset(dnd);
    }

    return;
  }

  if (keys->has_bigy || keys->has_y) {
    /* a remote file's or a directory's: not here (local only) */
    snprintf(keys_text, sizeof keys_text,
             keys->has_bigy ? "t=R:Y=%ld:x=%ld" : "t=R:x=%ld:y=%ld",
             keys->has_bigy ? keys->Y : keys->x,
             keys->has_bigy ? keys->x : keys->y);
    code(dnd, pane, id, keys_text, "EINVAL", 6);
    return;
  }

  snprintf(keys_text, sizeof keys_text, "t=R:x=%ld", keys->x);
  if (!dnd->dropped || pane != dnd->drop_pane) {
    code(dnd, pane, id, keys_text, "EPERM", 5);
    return;
  }

  if (dnd->nreqs >= MAX_REQUESTS) {
    code(dnd, pane, id, keys_text, "EMFILE", 6);
    CTUI_LINK_DND message = {.kind = CTUI_LINK_DND_FINISH};

    dnd->ops.host(dnd->ops.ctx, &message, "");
    drop_reset(dnd);
    return;
  }

  dnd->reqs[dnd->nreqs++] = (int)keys->x;
  request_next(dnd);
}

/* the host's pipe for the data being read */
static void drop_data(CTUI_WM_TERM_DND *dnd, const CTUI_LINK_DND *link_dnd,
                      int fd) {
  int idx = (int)link_dnd->tag;
  if (!dnd->dropped || idx != dnd->reading) {
    if (fd >= 0) {
      close(fd);
    }

    return;
  }

  if (fd < 0) {
    char key[48];
    snprintf(key, sizeof key, "t=R:x=%d", idx);
    code(dnd, dnd->drop_pane, id_a(dnd, dnd->drop_pane), key, "EIO", 3);
    dnd->reading = 0;
    request_next(dnd);

    return;
  }

  if (xfer_new(dnd, fd, 0, idx) && dnd->ops.watch) {
    dnd->ops.watch(dnd->ops.ctx, fd, CTUI_IO_READ);
  }
}

/* a drop's pipe readable: what came sent on, its end the last chunk */
static void drop_read(CTUI_WM_TERM_DND *dnd, XFER *x) {
  PANE *pane = pane_of(dnd, dnd->drop_pane, 0);
  if (pane && pane->queue.len - pane->queue.off > QUEUE_HIGH) {
    return; /* the pane catches up first (the queue's writable wakes us) */
  }

  unsigned char buf[CHUNK_RAW * 16 + 3];
  memcpy(buf, x->left, (size_t)x->nleft);
  ssize_t got = read(x->fd, buf + x->nleft, sizeof buf - 3 - (size_t)x->nleft);

  if (got < 0 && (errno == EAGAIN || errno == EINTR)) {
    return;
  }

  char key[48];
  snprintf(key, sizeof key, "t=r:x=%d", x->idx);
  unsigned id = id_a(dnd, dnd->drop_pane);

  if (got <= 0) {
    if (got < 0) {
      snprintf(key, sizeof key, "t=R:x=%d", x->idx);
      code(dnd, dnd->drop_pane, id, key, "EIO", 3);
    }

    else {
      data_codes(dnd, dnd->drop_pane, id, key, buf, (size_t)x->nleft, 1);
    }

    xfer_end(dnd, x);
    dnd->reading = 0;
    request_next(dnd);

    return;
  }

  size_t have = (size_t)x->nleft + (size_t)got;
  size_t whole = have / 3 * 3; /* no padding before the end */

  data_codes(dnd, dnd->drop_pane, id, key, buf, whole, 0);
  x->nleft = (int)(have - whole);
  memcpy(x->left, buf + whole, (size_t)x->nleft);
}

/* --- drags out --- */

static void drag_clear(CTUI_WM_TERM_DND *dnd) {
  for (int i = 0; i < dnd->ntypes; i++) {
    free(dnd->types[i].mime);
    buf_free(&dnd->types[i].data);
  }

  dnd->ntypes = 0;
  buf_free(&dnd->s_list);
  dnd->s_state = dnd->s_pane = 0;
  dnd->s_actions = 0;
  dnd->p_on = 0;
  dnd->e_idx = -1;
}

/* the drag's end: its pipes still being written finish on their own,
 * those waiting for the program's data end now */
static void drag_end(CTUI_WM_TERM_DND *dnd) {
  for (int i = dnd->nx - 1; i >= 0; i--) {
    if (dnd->x[i].out && !dnd->x[i].complete) {
      xfer_end(dnd, &dnd->x[i]);
    }
  }

  drag_clear(dnd);
}

static void drag_error(CTUI_WM_TERM_DND *dnd, int pane, const char *err) {
  code(dnd, pane, id_o(dnd, pane), "t=E", err, strlen(err));
  if (dnd->s_state >= 3) {
    CTUI_LINK_DND link_dnd = {.kind = CTUI_LINK_DND_CANCEL};
    dnd->ops.host(dnd->ops.ctx, &link_dnd, "");
  }

  drag_end(dnd);
}

static int type_index(const CTUI_WM_TERM_DND *dnd, const char *mime) {
  for (int i = 0; i < dnd->ntypes; i++) {
    if (strcmp(dnd->types[i].mime, mime) == 0) {
      return i;
    }
  }

  return -1;
}

/* the program's types for its drag (t=o:o=;types, chunked) */
static void drag_types(CTUI_WM_TERM_DND *dnd, int pane, const KEYS *keys,
                       const char *payload) {
  if (dnd->s_state > 2 || (dnd->s_state && dnd->s_pane != pane)) {
    code(dnd, pane, id_o(dnd, pane), "t=E", "EINVAL", 6);
    return;
  }

  if (!dnd->s_state) {
    drag_clear(dnd);
    dnd->s_pane = pane;
    dnd->s_actions = (unsigned)(keys->o & 3);
    dnd->s_state = 1;
  }

  if (payload && buf_add(&dnd->s_list, payload, strlen(payload)) != 0) {
    drag_error(dnd, pane, "ENOMEM");
    return;
  }

  if (dnd->s_list.len > MIMES - 1) {
    drag_error(dnd, pane, "EFBIG");
    return;
  }

  if (keys->m) {
    return;
  }

  for (const char *cur = dnd->s_list.s ? dnd->s_list.s : ""; *cur;) {
    cur += strspn(cur, " ");
    size_t text_len = strcspn(cur, " ");

    if (!text_len) {
      break;
    }

    if (dnd->ntypes == MAX_TYPES) {
      drag_error(dnd, pane, "EFBIG");
      return;
    }

    TYPE *type = &dnd->types[dnd->ntypes];
    memset(type, 0, sizeof *type);
    type->mime = strndup(cur, text_len);

    if (!type->mime) {
      drag_error(dnd, pane, "ENOMEM");
      return;
    }

    dnd->ntypes++;
    cur += text_len;
  }

  dnd->s_state = dnd->ntypes ? 2 : 0;
  if (!dnd->ntypes) {
    drag_clear(dnd);
  }
}

static size_t present_total(const CTUI_WM_TERM_DND *dnd) {
  size_t size = 0;
  for (int i = 0; i < dnd->ntypes; i++) {
    size += dnd->types[i].data.len;
  }

  return size;
}

/* data sent ahead (t=p:x=idx; x < 0 a picture: read, not used) */
static void drag_present(CTUI_WM_TERM_DND *dnd, int pane, const KEYS *keys,
                         const char *payload) {
  if (dnd->s_state != 2 || pane != dnd->s_pane) {
    code(dnd, pane, id_o(dnd, pane), "t=E", "EINVAL", 6);
    return;
  }

  if (!dnd->p_on) {
    /* a chunked code's first: its keys are the ones that count */
    dnd->p_on = 1;
    dnd->p_idx = keys->x < 0 ? -1 : (int)keys->x;
    memset(&dnd->p_b64, 0, sizeof dnd->p_b64);

    if (dnd->p_idx >= dnd->ntypes) {
      dnd->p_on = 0;
      drag_error(dnd, pane, "EINVAL");
      return;
    }

    if (dnd->p_idx >= 0) {
      dnd->types[dnd->p_idx].data.len = 0;
      dnd->types[dnd->p_idx].complete = 0;
    }
  }

  if (dnd->p_idx >= 0 && payload && *payload) {
    if (b64_feed(&dnd->p_b64, payload, strlen(payload),
                 &dnd->types[dnd->p_idx].data) != 0) {
      drag_error(dnd, pane, "ENOMEM");
      return;
    }

    if (present_total(dnd) > PRESENT_CAP) {
      drag_error(dnd, pane, "EFBIG");
      return;
    }
  }

  if (!keys->m) {
    if (dnd->p_idx >= 0) {
      dnd->types[dnd->p_idx].complete = 1;
    }

    dnd->p_on = 0;
  }
}

/* t=P: x=-1 starts it; another index (its picture) changes nothing here */
static void drag_start(CTUI_WM_TERM_DND *dnd, int pane, const KEYS *keys) {
  if (keys->x != -1) {
    return;
  }

  if (dnd->s_state != 2 || pane != dnd->s_pane) {
    code(dnd, pane, id_o(dnd, pane), "t=E", "EINVAL", 6);
    return;
  }

  char list[MIMES];
  size_t at = 0;

  for (int i = 0; i < dnd->ntypes; i++) {
    int w = snprintf(list + at, sizeof list - at, "%s%s", at ? " " : "",
                     dnd->types[i].mime);
    if (w < 0 || (size_t)w >= sizeof list - at) {
      drag_error(dnd, pane, "EFBIG");
      return;
    }

    at += (size_t)w;
  }

  CTUI_LINK_DND link_dnd = {.kind = CTUI_LINK_DND_START,
                            .actions = dnd->s_actions ? dnd->s_actions : 1};
  if (!dnd->can || dnd->ops.host(dnd->ops.ctx, &link_dnd, list) != 0) {
    drag_error(dnd, pane, "EPERM");
    return;
  }

  dnd->s_state = 3;
}

/* the type's data for the pipes waiting on it */
static void drag_feed(CTUI_WM_TERM_DND *dnd, int idx) {
  TYPE *type = &dnd->types[idx];
  for (int i = 0; i < dnd->nx; i++) {
    XFER *x = &dnd->x[i];
    if (!x->out || x->complete || x->idx != idx) {
      continue;
    }

    if (type->complete) {
      buf_add(&x->buf, type->data.s ? type->data.s : "", type->data.len);
      x->complete = 1;

      if (dnd->ops.watch) {
        dnd->ops.watch(dnd->ops.ctx, x->fd, CTUI_IO_WRITE);
      }
    }
  }
}

/* the program's answer to a t=e:x=5 (t=e:y=idx, chunked), or its error */
static void drag_data(CTUI_WM_TERM_DND *dnd, int pane, const KEYS *keys,
                      const char *payload, int err) {
  if (pane != dnd->s_pane || dnd->s_state < 3) {
    /* before the drag started: kitty's EINVAL; after it ended, late
     * chunks: nothing */
    if (!err && pane == dnd->s_pane && dnd->s_state) {
      code(dnd, pane, id_o(dnd, pane), "t=E", "EINVAL", 6);
    }

    return;
  }

  if (err && keys->has_y && keys->y == -1) {
    CTUI_LINK_DND message = {.kind = CTUI_LINK_DND_CANCEL};
    dnd->ops.host(dnd->ops.ctx, &message, "");
    drag_end(dnd);

    return;
  }

  if (err && !keys->has_y) {
    /* the whole drag's (a remote one's): it ends */
    CTUI_LINK_DND message = {.kind = CTUI_LINK_DND_CANCEL};
    dnd->ops.host(dnd->ops.ctx, &message, "");
    drag_end(dnd);

    return;
  }

  int idx = dnd->e_idx >= 0 ? dnd->e_idx : (int)keys->y;
  if (idx < 0 || idx >= dnd->ntypes) {
    return;
  }

  TYPE *type = &dnd->types[idx];
  if (err) {
    type->asked = 0;
    for (int i = dnd->nx - 1; i >= 0; i--) {
      if (dnd->x[i].out && !dnd->x[i].complete && dnd->x[i].idx == idx) {
        xfer_end(dnd, &dnd->x[i]);
      }
    }

    return;
  }

  if (dnd->e_idx < 0) {
    dnd->e_idx = idx;
    memset(&dnd->e_b64, 0, sizeof dnd->e_b64);
    type->data.len = 0;
  }

  if (payload && *payload) {
    if (b64_feed(&dnd->e_b64, payload, strlen(payload), &type->data) != 0 ||
        type->data.len > PRESENT_CAP) {
      drag_error(dnd, pane, "EFBIG");
      return;
    }
  }

  if (!keys->m) {
    dnd->e_idx = -1;
    type->asked = 0;
    type->complete = 1;
    drag_feed(dnd, idx);
  }
}

/* the host wants the drag's data as mime into fd */
static void drag_send(CTUI_WM_TERM_DND *dnd, const char *mime, int fd) {
  int idx = dnd->s_state >= 3 ? type_index(dnd, mime) : -1;
  if (idx < 0 || fd < 0) {
    if (fd >= 0) {
      close(fd);
    }

    return;
  }

  if (!xfer_new(dnd, fd, 1, idx)) {
    return;
  }

  TYPE *type = &dnd->types[idx];
  if (type->complete) {
    drag_feed(dnd, idx);
  }

  else if (!type->asked && dnd->e_idx < 0) {
    type->asked = 1;
    char key[48];

    snprintf(key, sizeof key, "t=e:x=5:y=%d", idx);
    code(dnd, dnd->s_pane, id_o(dnd, dnd->s_pane), key, NULL, 0);
  }
}

/* a drag pipe writable: what's in its buffer */
static void drag_write(CTUI_WM_TERM_DND *dnd, XFER *x) {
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

  xfer_end(dnd, x);
}

/* the host's word on our drag */
static void drag_event(CTUI_WM_TERM_DND *dnd, const CTUI_LINK_DND *link_dnd,
                       const char *mimes) {
  int pane = dnd->s_pane;
  if (!pane || dnd->s_state < 3) {
    return;
  }

  unsigned id = id_o(dnd, pane);
  char key[64];

  switch (link_dnd->kind) {
  case CTUI_LINK_DND_S_STARTED:
    dnd->s_state = 4;
    code(dnd, pane, id, "t=E", "OK", 2);

    if (dnd->ops.grab_lost) {
      dnd->ops.grab_lost(dnd->ops.ctx);
    }

    break;
  case CTUI_LINK_DND_S_CANCELLED:
    if (dnd->s_state == 3) {
      code(dnd, pane, id, "t=E", "EPERM", 5);
    }

    else {
      code(dnd, pane, id, "t=e:x=4:y=1", NULL, 0);
    }

    drag_end(dnd);
    break;
  case CTUI_LINK_DND_S_TARGET: {
    int idx = mimes && *mimes ? type_index(dnd, mimes) : -1;
    if (idx >= 0) {
      snprintf(key, sizeof key, "t=e:x=1:y=%d", idx);
      code(dnd, pane, id, key, NULL, 0);
    }

    break;
  }

  case CTUI_LINK_DND_S_ACTION:
    snprintf(key, sizeof key, "t=e:x=2:o=%u", link_dnd->actions & 3u);
    code(dnd, pane, id, key, NULL, 0);
    break;
  case CTUI_LINK_DND_S_DROPPED:
    code(dnd, pane, id, "t=e:x=3", NULL, 0);
    break;
  case CTUI_LINK_DND_S_FINISHED:
    code(dnd, pane, id, "t=e:x=4:y=0", NULL, 0);
    drag_end(dnd); /* the taker's done: pipes still waiting on data end */
    break;
  default:
    break;
  }
}

/* --- in --- */

void ctui_wm_term_dnd_code(CTUI_WM_TERM_DND *dnd, int pane, const char *body,
                           size_t len) {
  const char *semi = memchr(body, ';', len);
  size_t mlen = semi ? (size_t)(semi - body) : len;
  const char *payload = semi ? semi + 1 : NULL;
  KEYS keys;
  keys_parse(body, mlen, &keys);
  ctui_logf(E_INF, "[CTUI_WM:TERM] - dnd pane %d: %.*s\n", pane,
            (int)(len < 120 ? len : 120), body);
  PANE *pane_at = pane_of(dnd, pane, 1);

  if (!pane_at) {
    return;
  }

  switch (keys.t) {
  case 'q':
    code(dnd, pane, (unsigned)keys.i, "t=q", NULL, 0);
    break;
  case 'a':
    if (keys.x != 1) {
      /* x=1: its machine id, nothing more */
      pane_at->accepts = 1;
      pane_at->ia = (unsigned)keys.i;
    }

    break;
  case 'A':
    pane_at->accepts = 0;
    if (dnd->over == pane) {
      accept_none(dnd);
      dnd->over = 0;
      dnd->answer = 0;
    }

    break;
  case 'm':
    drop_answer(dnd, pane, &keys, payload);
    break;
  case 'r':
    drop_request(dnd, pane, &keys);
    break;
  case 'o':
    if (keys.x == 1) {
      pane_at->offers = 1;
      pane_at->io = (unsigned)keys.i;
    }

    else if (keys.x == 2) {
      pane_at->offers = 0;
      if (dnd->s_pane == pane) {
        if (dnd->s_state >= 3) {
          CTUI_LINK_DND link_dnd = {.kind = CTUI_LINK_DND_CANCEL};
          dnd->ops.host(dnd->ops.ctx, &link_dnd, "");
        }

        drag_end(dnd);
      }
    }

    else {
      drag_types(dnd, pane, &keys, payload);
    }

    break;
  case 'p':
    drag_present(dnd, pane, &keys, payload);
    break;
  case 'P':
    drag_start(dnd, pane, &keys);
    break;
  case 'e':
    drag_data(dnd, pane, &keys, payload, 0);
    break;
  case 'E':
    drag_data(dnd, pane, &keys, payload, 1);
    break;
  default:
    break;
  }
}

void ctui_wm_term_dnd_host(CTUI_WM_TERM_DND *dnd, const CTUI_LINK_DND *link_dnd,
                           const char *mimes, int fd) {
  ctui_logf(E_INF, "[CTUI_WM:TERM] - dnd host %u (%s)%s\n", link_dnd->kind,
            mimes ? mimes : "", fd >= 0 ? " + fd" : "");
  switch (link_dnd->kind) {
  case CTUI_LINK_DND_CAN:
    dnd->can = 1;
    break;
  case CTUI_LINK_DND_ENTER:
    over_reset(dnd);
    snprintf(dnd->offered, sizeof dnd->offered, "%s", mimes);
    dnd->src_actions = link_dnd->actions;
    drag_over(dnd, link_dnd);
    break;
  case CTUI_LINK_DND_MOTION:
    dnd->src_actions = link_dnd->actions ? link_dnd->actions : dnd->src_actions;
    drag_over(dnd, link_dnd);
    break;
  case CTUI_LINK_DND_LEAVE:
    if (dnd->over) {
      code(dnd, dnd->over, id_a(dnd, dnd->over), "t=m:x=-1:y=-1", NULL, 0);
    }

    over_reset(dnd);
    break;
  case CTUI_LINK_DND_DROP: {
    drag_over(dnd, link_dnd);
    int pane = dnd->over;

    if (!pane || dnd->answer <= 0) {
      CTUI_LINK_DND finish_msg = {.kind = CTUI_LINK_DND_FINISH};
      dnd->ops.host(dnd->ops.ctx, &finish_msg, "");

      if (pane) {
        code(dnd, pane, id_a(dnd, pane), "t=m:x=-1:y=-1", NULL, 0);
      }

      over_reset(dnd);
      break;
    }

    drop_reset(dnd);
    dnd->dropped = 1;
    dnd->drop_pane = pane;
    snprintf(dnd->dropped_types, sizeof dnd->dropped_types, "%s", mimes);
    CTUI_WM_TERM_DND_AT at = {0};
    dnd->ops.locate(dnd->ops.ctx, link_dnd->row, link_dnd->col, link_dnd->px,
                    link_dnd->py, &at);
    char key[128];

    snprintf(key, sizeof key, "t=M:x=%d:y=%d:X=%d:Y=%d:o=%u", at.col, at.row,
             at.px, at.py, dnd->src_actions & 3u);
    code(dnd, pane, id_a(dnd, pane), key, mimes, strlen(mimes));
    over_reset(dnd);
    break;
  }

  case CTUI_LINK_DND_DATA:
    drop_data(dnd, link_dnd, fd);
    fd = -1;
    break;
  case CTUI_LINK_DND_SEND:
    drag_send(dnd, mimes, fd);
    fd = -1;
    break;
  default:
    drag_event(dnd, link_dnd, mimes);
    break;
  }

  if (fd >= 0) {
    close(fd);
  }
}

void ctui_wm_term_dnd_ready(CTUI_WM_TERM_DND *dnd, int fd) {
  for (int i = 0; i < dnd->nx; i++) {
    if (dnd->x[i].fd == fd) {
      if (dnd->x[i].out) {
        drag_write(dnd, &dnd->x[i]);
      }

      else {
        drop_read(dnd, &dnd->x[i]);
      }

      return;
    }
  }
}

int ctui_wm_term_dnd_mouse(CTUI_WM_TERM_DND *dnd, int action,
                           const CTUI_WM_TERM_DND_AT *at, int wpx, int wpy) {
  if (action == CTUI_MOUSE_PRESS) {
    const PANE *pane = at->pane ? pane_get(dnd, at->pane) : NULL;
    dnd->g_pane = pane && pane->offers && dnd->can ? at->pane : 0;
    dnd->gx = wpx;
    dnd->gy = wpy;
    dnd->g_at = *at;

    return 0;
  }

  if (action == CTUI_MOUSE_RELEASE || !dnd->g_pane) {
    dnd->g_pane = 0;
    return 0;
  }

  long dx = wpx - dnd->gx;
  long dy = wpy - dnd->gy;

  if (dx * dx + dy * dy <=
      (long)CTUI_WM_TERM_DND_THRESHOLD * CTUI_WM_TERM_DND_THRESHOLD) {
    return 0;
  }

  int pane = dnd->g_pane;
  dnd->g_pane = 0;

  if (dnd->s_state >= 3) {
    return 0; /* one of ours already going */
  }

  drag_clear(dnd);
  char key[128];

  /* where it started: what's dragged is what the press was on */
  snprintf(key, sizeof key, "t=o:x=%d:y=%d:X=%d:Y=%d", dnd->g_at.col,
           dnd->g_at.row, dnd->g_at.px, dnd->g_at.py);
  code(dnd, pane, id_o(dnd, pane), key, NULL, 0);
  return 1;
}

/* --- the queue, the panes --- */

size_t ctui_wm_term_dnd_pending(const CTUI_WM_TERM_DND *dnd, int pane) {
  const PANE *pane_at = pane_get(dnd, pane);
  return pane_at ? pane_at->queue.len - pane_at->queue.off : 0;
}

int ctui_wm_term_dnd_write(CTUI_WM_TERM_DND *dnd, int pane, const char *buf,
                           size_t text_len) {
  PANE *pane_at = pane_of(dnd, pane, 0);
  if (!pane_at || pane_at->queue.off >= pane_at->queue.len) {
    return 0;
  }

  buf_add(&pane_at->queue, buf, text_len);
  return 1;
}

void ctui_wm_term_dnd_pane_writable(CTUI_WM_TERM_DND *dnd, int pane) {
  PANE *pane_at = pane_of(dnd, pane, 0);
  if (!pane_at) {
    return;
  }

  flush(dnd, pane_at);
  /* the drop's pipe, held while the queue was full */
  if (dnd->drop_pane == pane &&
      pane_at->queue.len - pane_at->queue.off <= QUEUE_HIGH) {
    for (int i = 0; i < dnd->nx; i++) {
      if (!dnd->x[i].out) {
        drop_read(dnd, &dnd->x[i]);
        break;
      }
    }
  }
}

void ctui_wm_term_dnd_pane_gone(CTUI_WM_TERM_DND *dnd, int pane) {
  if (dnd->over == pane) {
    accept_none(dnd);
    over_reset(dnd);
  }

  if (dnd->dropped && dnd->drop_pane == pane) {
    CTUI_LINK_DND message = {.kind = CTUI_LINK_DND_FINISH};
    dnd->ops.host(dnd->ops.ctx, &message, "");
    drop_reset(dnd);
  }

  if (dnd->s_pane == pane) {
    if (dnd->s_state >= 3) {
      CTUI_LINK_DND message = {.kind = CTUI_LINK_DND_CANCEL};
      dnd->ops.host(dnd->ops.ctx, &message, "");
    }

    drag_end(dnd);
  }

  if (dnd->g_pane == pane) {
    dnd->g_pane = 0;
  }

  for (int i = 0; i < dnd->npanes; i++) {
    if (dnd->panes[i].id == pane) {
      buf_free(&dnd->panes[i].queue);
      dnd->panes[i] = dnd->panes[--dnd->npanes];
      break;
    }
  }
}

int ctui_wm_term_dnd_accepts(const CTUI_WM_TERM_DND *dnd, int pane) {
  const PANE *pane_at = pane_get(dnd, pane);
  return pane_at && pane_at->accepts;
}

int ctui_wm_term_dnd_offers(const CTUI_WM_TERM_DND *dnd, int pane) {
  const PANE *pane_at = pane_get(dnd, pane);
  return pane_at && pane_at->offers;
}

/* --- its life --- */

CTUI_WM_TERM_DND *ctui_wm_term_dnd_new(const CTUI_WM_TERM_DND_OPS *ops) {
  CTUI_WM_TERM_DND *dnd = calloc(1, sizeof *dnd);
  if (dnd) {
    dnd->ops = *ops;
    dnd->answer = -1;
    dnd->e_idx = -1;
  }

  return dnd;
}

void ctui_wm_term_dnd_free(CTUI_WM_TERM_DND *dnd) {
  if (!dnd) {
    return;
  }

  while (dnd->nx) {
    xfer_end(dnd, &dnd->x[dnd->nx - 1]);
  }

  free(dnd->x);
  drag_clear(dnd);

  for (int i = 0; i < dnd->npanes; i++) {
    buf_free(&dnd->panes[i].queue);
  }

  free(dnd->panes);
  free(dnd);
}
