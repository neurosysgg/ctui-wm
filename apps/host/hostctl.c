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
  CTUI_WM_HOSTCTL *ctl = calloc(1, sizeof *ctl);
  if (ctl) {
    ctl->ops = *ops;
    ctl->ctx = ctx;
  }

  return ctl;
}

void ctui_wm_hostctl_free(CTUI_WM_HOSTCTL *ctl) {
  if (!ctl) {
    return;
  }

  for (int i = 0; i < ctl->n; i++) {
    ctl->ops.close(ctl->ctx, ctl->v[i].surf);
  }

  free(ctl->v);
  free(ctl);
}

static int find(const CTUI_WM_HOSTCTL *ctl, const char *name) {
  for (int i = 0; i < ctl->n; i++) {
    if (strcmp(ctl->v[i].name, name) == 0) {
      return i;
    }
  }

  return -1;
}

static void drop(CTUI_WM_HOSTCTL *ctl, int i) { ctl->v[i] = ctl->v[--ctl->n]; }

int ctui_wm_hostctl_msg(CTUI_WM_HOSTCTL *ctl, const char *msg, size_t len,
                        int fd) {
  CTUI_WM_HOSTMSG_OP op;
  char name[CTUI_WM_HOSTMSG_NAME];
  char err[160];
  CTUI_WM_HOSTSET hosts;
  ctui_wm_hostset_init(&hosts);

  /* the name first, so a "set" applies on top of what NAME has */
  if (ctui_wm_hostmsg_parse(msg, len, &op, name, &hosts, err, sizeof err) !=
      0) {
    ctui_logf(E_WRN, "[CTUI_WM:HOST] - a control message refused: %s\n", err);
    if (fd >= 0) {
      close(fd);
    }

    return -1;
  }

  int i = find(ctl, name);
  if (op == CTUI_WM_HOSTMSG_SET && i >= 0) {
    hosts = ctl->v[i].set;
    ctui_wm_hostmsg_parse(msg, len, &op, name, &hosts, err, sizeof err);
  }

  if (op == CTUI_WM_HOSTMSG_EXEC) {
    if (fd >= 0) {
      close(fd);
    }

    if (!ctl->ops.exec) {
      return -1;
    }

    ctl->ops.exec(ctl->ctx);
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
      ctl->ops.close(ctl->ctx, ctl->v[i].surf);
      drop(ctl, i);
    }

    if (ctl->n == ctl->cap) {
      int cap = ctl->cap ? ctl->cap * 2 : 8;
      ENTRY *entry = realloc(ctl->v, (size_t)cap * sizeof *entry);

      if (!entry) {
        close(fd);
        return -1;
      }

      ctl->v = entry;
      ctl->cap = cap;
    }

    void *surf = ctl->ops.make(ctl->ctx, name, &hosts, fd);
    if (!surf) {
      return -1;
    }

    ENTRY *entry = &ctl->v[ctl->n++];
    memcpy(entry->name, name, sizeof entry->name);
    entry->set = hosts;
    entry->surf = surf;
    return 0;
  case CTUI_WM_HOSTMSG_SET:
    if (i < 0) {
      ctui_logf(E_WRN, "[CTUI_WM:HOST] - set: no surface %s\n", name);
      return -1;
    }

    ctl->v[i].set = hosts;
    if (ctl->ops.set(ctl->ctx, ctl->v[i].surf, &hosts) != 0) {
      ctl->ops.close(ctl->ctx, ctl->v[i].surf);
      drop(ctl, i);
      return -1;
    }

    return 0;
  case CTUI_WM_HOSTMSG_CLOSE:
    if (i < 0) {
      return -1;
    }

    ctl->ops.close(ctl->ctx, ctl->v[i].surf);
    drop(ctl, i);
    return 0;
  case CTUI_WM_HOSTMSG_ATTACH:
    if (i < 0 || !ctl->ops.attach) {
      ctui_logf(E_WRN, "[CTUI_WM:HOST] - attach: no surface %s\n", name);
      return -1;
    }

    ctl->v[i].set = hosts;
    if (ctl->ops.attach(ctl->ctx, ctl->v[i].surf, &hosts) != 0) {
      ctl->ops.close(ctl->ctx, ctl->v[i].surf);
      drop(ctl, i);
      return -1;
    }

    return 0;
  case CTUI_WM_HOSTMSG_PARK:
    if (i < 0 || !ctl->ops.park) {
      ctui_logf(E_WRN, "[CTUI_WM:HOST] - park: no surface %s\n", name);
      return -1;
    }

    ctl->ops.park(ctl->ctx, ctl->v[i].surf);
    return 0;
  case CTUI_WM_HOSTMSG_EXEC:
    break; /* above */
  }

  return -1;
}

int ctui_wm_hostctl_adopt(CTUI_WM_HOSTCTL *ctl, const char *name,
                          const CTUI_WM_HOSTSET *hosts, void *surf) {
  if (ctl->n == ctl->cap) {
    int cap = ctl->cap ? ctl->cap * 2 : 8;
    ENTRY *entry = realloc(ctl->v, (size_t)cap * sizeof *entry);

    if (!entry) {
      return -1;
    }

    ctl->v = entry;
    ctl->cap = cap;
  }

  ENTRY *entry = &ctl->v[ctl->n++];
  snprintf(entry->name, sizeof entry->name, "%s", name);
  entry->set = *hosts;
  entry->surf = surf;

  return 0;
}

int ctui_wm_hostctl_entry(const CTUI_WM_HOSTCTL *ctl, int i, const char **name,
                          const CTUI_WM_HOSTSET **hostset, void **surf) {
  if (i < 0 || i >= ctl->n) {
    return -1;
  }

  *name = ctl->v[i].name;
  *hostset = &ctl->v[i].set;
  *surf = ctl->v[i].surf;

  return 0;
}

void ctui_wm_hostctl_gone(CTUI_WM_HOSTCTL *ctl, void *surf) {
  for (int i = 0; i < ctl->n; i++) {
    if (ctl->v[i].surf == surf) {
      drop(ctl, i);
      return;
    }
  }
}

int ctui_wm_hostctl_count(const CTUI_WM_HOSTCTL *ctl) { return ctl->n; }

int ctui_wm_hostctl_surfaces(const CTUI_WM_HOSTCTL *ctl, void **out, int max) {
  int count = ctl->n < max ? ctl->n : max;
  for (int i = 0; i < count; i++) {
    out[i] = ctl->v[i].surf;
  }

  return count;
}
