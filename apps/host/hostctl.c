/* ctui-host's surfaces table: hostctl.h */

#include "hostctl.h"

#include "ctui.h"

#include <stdio.h>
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
  if (op == CTUI_WM_HOSTMSG_EXEC) {
    if (fd >= 0) {
      close(fd);
    }
    if (!c->ops.exec) {
      return -1;
    }
    c->ops.exec(c->ctx);
    return 0;
  }
  int make = op == CTUI_WM_HOSTMSG_SURFACE || op == CTUI_WM_HOSTMSG_WINDOW;
  if (!make && fd >= 0) {
    close(fd);
    fd = -1;
  }
  switch (op) {
  case CTUI_WM_HOSTMSG_SURFACE:
  case CTUI_WM_HOSTMSG_WINDOW:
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
  case CTUI_WM_HOSTMSG_ATTACH:
    if (i < 0 || !c->ops.attach) {
      ctui_logf(E_WRN, "[CTUI_WM:HOST] - attach: no surface %s\n", name);
      return -1;
    }
    c->v[i].set = s;
    if (c->ops.attach(c->ctx, c->v[i].surf, &s) != 0) {
      c->ops.close(c->ctx, c->v[i].surf);
      drop(c, i);
      return -1;
    }
    return 0;
  case CTUI_WM_HOSTMSG_PARK:
    if (i < 0 || !c->ops.park) {
      ctui_logf(E_WRN, "[CTUI_WM:HOST] - park: no surface %s\n", name);
      return -1;
    }
    c->ops.park(c->ctx, c->v[i].surf);
    return 0;
  case CTUI_WM_HOSTMSG_EXEC:
    break; /* above */
  }
  return -1;
}

int ctui_wm_hostctl_adopt(CTUI_WM_HOSTCTL *c, const char *name,
                          const CTUI_WM_HOSTSET *s, void *surf) {
  if (c->n == c->cap) {
    int cap = c->cap ? c->cap * 2 : 8;
    ENTRY *v = realloc(c->v, (size_t)cap * sizeof *v);
    if (!v) {
      return -1;
    }
    c->v = v;
    c->cap = cap;
  }
  ENTRY *e = &c->v[c->n++];
  snprintf(e->name, sizeof e->name, "%s", name);
  e->set = *s;
  e->surf = surf;
  return 0;
}

int ctui_wm_hostctl_entry(const CTUI_WM_HOSTCTL *c, int i, const char **name,
                          const CTUI_WM_HOSTSET **s, void **surf) {
  if (i < 0 || i >= c->n) {
    return -1;
  }
  *name = c->v[i].name;
  *s = &c->v[i].set;
  *surf = c->v[i].surf;
  return 0;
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
