/* ctui-host's surfaces table: hostctl.h */

#include "hostctl.h"

#include "ctui.h"

#include <stdlib.h>
#include <string.h>
#include <unistd.h>

typedef struct {
  char name[CTUI_WM_HOSTMSG_NAME];
  CTUI_WM_HOSTSET set;
  void *surf;
} ENTRY;

struct CTUI_WM_HOSTCTL {
  CTUI_WM_HOSTCTL_OPS ops;
  void *ctx;
  ENTRY *v;
  int n, cap;
};

CTUI_WM_HOSTCTL *ctui_wm_hostctl_new(const CTUI_WM_HOSTCTL_OPS *ops,
                                     void *ctx) {
  CTUI_WM_HOSTCTL *c = calloc(1, sizeof *c);
  if (c) {
    c->ops = *ops;
    c->ctx = ctx;
  }
  return c;
}

void ctui_wm_hostctl_free(CTUI_WM_HOSTCTL *c) {
  if (!c) {
    return;
  }
  for (int i = 0; i < c->n; i++) {
    c->ops.close(c->ctx, c->v[i].surf);
  }
  free(c->v);
  free(c);
}

static int find(const CTUI_WM_HOSTCTL *c, const char *name) {
  for (int i = 0; i < c->n; i++) {
    if (strcmp(c->v[i].name, name) == 0) {
      return i;
    }
  }
  return -1;
}

static void drop(CTUI_WM_HOSTCTL *c, int i) { c->v[i] = c->v[--c->n]; }

int ctui_wm_hostctl_msg(CTUI_WM_HOSTCTL *c, const char *msg, size_t n, int fd) {
  CTUI_WM_HOSTMSG_OP op;
  char name[CTUI_WM_HOSTMSG_NAME], err[160];
  CTUI_WM_HOSTSET s;
  ctui_wm_hostset_init(&s);
  /* the name first, so a "set" applies on top of what NAME has */
  if (ctui_wm_hostmsg_parse(msg, n, &op, name, &s, err, sizeof err) != 0) {
    ctui_logf(E_WRN, "[CTUI_WM:HOST] - a control message refused: %s\n", err);
    if (fd >= 0) {
      close(fd);
    }
    return -1;
  }
  int i = find(c, name);
  if (op == CTUI_WM_HOSTMSG_SET && i >= 0) {
    s = c->v[i].set;
    ctui_wm_hostmsg_parse(msg, n, &op, name, &s, err, sizeof err);
  }
  if (op != CTUI_WM_HOSTMSG_SURFACE && fd >= 0) {
    close(fd);
    fd = -1;
  }
  switch (op) {
  case CTUI_WM_HOSTMSG_SURFACE:
    if (fd < 0) {
      ctui_logf(E_WRN, "[CTUI_WM:HOST] - %s: a surface without its link\n",
                name);
      return -1;
    }
    if (i >= 0) {
      c->ops.close(c->ctx, c->v[i].surf);
      drop(c, i);
    }
    if (c->n == c->cap) {
      int cap = c->cap ? c->cap * 2 : 8;
      ENTRY *v = realloc(c->v, (size_t)cap * sizeof *v);
      if (!v) {
        close(fd);
        return -1;
      }
      c->v = v;
      c->cap = cap;
    }
    void *surf = c->ops.make(c->ctx, name, &s, fd);
    if (!surf) {
      return -1;
    }
    ENTRY *e = &c->v[c->n++];
    memcpy(e->name, name, sizeof e->name);
    e->set = s;
    e->surf = surf;
    return 0;
  case CTUI_WM_HOSTMSG_SET:
    if (i < 0) {
      ctui_logf(E_WRN, "[CTUI_WM:HOST] - set: no surface %s\n", name);
      return -1;
    }
    c->v[i].set = s;
    if (c->ops.set(c->ctx, c->v[i].surf, &s) != 0) {
      c->ops.close(c->ctx, c->v[i].surf);
      drop(c, i);
      return -1;
    }
    return 0;
  case CTUI_WM_HOSTMSG_CLOSE:
    if (i < 0) {
      return -1;
    }
    c->ops.close(c->ctx, c->v[i].surf);
    drop(c, i);
    return 0;
  }
  return -1;
}

void ctui_wm_hostctl_gone(CTUI_WM_HOSTCTL *c, void *surf) {
  for (int i = 0; i < c->n; i++) {
    if (c->v[i].surf == surf) {
      drop(c, i);
      return;
    }
  }
}

int ctui_wm_hostctl_count(const CTUI_WM_HOSTCTL *c) { return c->n; }

int ctui_wm_hostctl_surfaces(const CTUI_WM_HOSTCTL *c, void **out, int max) {
  int n = c->n < max ? c->n : max;
  for (int i = 0; i < n; i++) {
    out[i] = c->v[i].surf;
  }
  return n;
}

const char CTUI_WM_HOSTCTL_PALETTE_PY[] =
    "from kitty.cli import create_default_opts\n"
    "o = create_default_opts()\n"
    "for n in ['color%d' % i for i in range(16)] + ['foreground', "
    "'background']:\n"
    "    c = getattr(o, n)\n"
    "    print('#%02x%02x%02x' % (c.red, c.green, c.blue))\n";

static int hex(char c) {
  return c >= '0' && c <= '9'   ? c - '0'
         : c >= 'a' && c <= 'f' ? c - 'a' + 10
         : c >= 'A' && c <= 'F' ? c - 'A' + 10
                                : -1;
}

int ctui_wm_hostctl_palette(const char *out, size_t n,
                            uint32_t pal[CTUI_WM_HOSTCTL_COLOURS]) {
  uint32_t p[CTUI_WM_HOSTCTL_COLOURS];
  size_t at = 0;
  for (int i = 0; i < CTUI_WM_HOSTCTL_COLOURS; i++) {
    if (n - at < 8 || out[at] != '#' || out[at + 7] != '\n') {
      return -1;
    }
    uint32_t v = 0;
    for (int k = 1; k <= 6; k++) {
      int d = hex(out[at + k]);
      if (d < 0) {
        return -1;
      }
      v = v << 4 | (uint32_t)d;
    }
    p[i] = v;
    at += 8;
  }
  if (at != n) {
    return -1;
  }
  memcpy(pal, p, sizeof p);
  return 0;
}
