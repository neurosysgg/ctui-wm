/* ctui-host's control messages: hostmsg.h. recvmsg / SCM_RIGHTS are
 * POSIX + Linux, not C11 */
#define _GNU_SOURCE

#include "base/hostmsg.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

void ctui_wm_hostset_init(CTUI_WM_HOSTSET *s) {
  memset(s, 0, sizeof *s);
  s->layer = 1;
  s->focus = 2;
  s->excl = -1; /* kitten panel's --exclusive-zone default */
  s->alpha = 255;
}

/* "0", "1", "0.55", "1.000": 0 to 1, up to 3 decimals, into 0 .. 255
 * rounded (no strtod: its locale) */
static int opacity(const char *v, int *alpha) {
  if ((v[0] != '0' && v[0] != '1') || (v[1] && v[1] != '.') ||
      (v[1] == '.' && !v[2])) {
    return -1;
  }
  int milli = (v[0] - '0') * 1000, scale = 100;
  for (const char *p = v[1] ? v + 2 : v + 1; *p; p++, scale /= 10) {
    if (*p < '0' || *p > '9' || scale == 0) {
      return -1;
    }
    milli += (*p - '0') * scale;
  }
  if (milli > 1000) {
    return -1;
  }
  *alpha = (milli * 255 + 500) / 1000;
  return 0;
}

static int word_of(const char *v, const char *const *words, int n) {
  for (int i = 0; i < n; i++) {
    if (strcmp(v, words[i]) == 0) {
      return i;
    }
  }
  return -1;
}

/* v as a whole number in [lo, hi], an optional "px" after it (px != 0);
 * -1 for anything else */
static int number(const char *v, int px, long lo, long hi, int *out) {
  char *end;
  if (!*v || (*v != '-' && (*v < '0' || *v > '9'))) {
    return -1;
  }
  long x = strtol(v, &end, 10);
  if (px && strcmp(end, "px") == 0) {
    end += 2;
  }
  if (*end || x < lo || x > hi) {
    return -1;
  }
  *out = (int)x;
  return 0;
}

/* a size: N px ("Npx"), or N cells (cells set) -- kitten panel's */
static int dim(const char *v, int *out, int *cells) {
  size_t len = strlen(v);
  int px = len > 2 && strcmp(v + len - 2, "px") == 0;
  if (number(v, 1, 1, 65535, out) != 0) {
    return -1;
  }
  *cells = !px;
  return 0;
}

/* "T,R,B,L", each a whole number of px in [0, 4096]: 0, or -1 */
static int padding(const char *v, int pad[4]) {
  int p[4];
  char part[16];
  for (int i = 0; i < 4; i++) {
    const char *end = strchr(v, ',');
    size_t len = end ? (size_t)(end - v) : strlen(v);
    if ((i < 3) != (end != NULL) || len >= sizeof part) {
      return -1;
    }
    memcpy(part, v, len);
    part[len] = '\0';
    if (number(part, 0, 0, 4096, &p[i]) != 0) {
      return -1;
    }
    v += len + (end ? 1 : 0);
  }
  memcpy(pad, p, sizeof p);
  return 0;
}

static int copy_to(char *dst, size_t cap, const char *v) {
  size_t len = strlen(v);
  if (len >= cap) {
    return -1;
  }
  memcpy(dst, v, len + 1);
  return 0;
}

/* one "key=value" (key, v split already) onto s: 0, or -1 */
static int apply(CTUI_WM_HOSTSET *s, const char *key, const char *v) {
  static const char *const layers[] = {"background", "bottom", "top",
                                       "overlay"};
  static const char *const edges[] = {"none", "top", "bottom", "left", "right"};
  static const char *const focus[] = {"not-allowed", "exclusive", "on-demand"};
  static const char *const margins[] = {"margin-top", "margin-right",
                                        "margin-bottom", "margin-left"};
  int k;
  if (strcmp(key, "output-name") == 0) {
    return copy_to(s->output, sizeof s->output, v);
  }
  if (strcmp(key, "namespace") == 0) {
    return copy_to(s->ns, sizeof s->ns, v);
  }
  if (strcmp(key, "layer") == 0) {
    return (s->layer = word_of(v, layers, 4)) < 0 ? -1 : 0;
  }
  if (strcmp(key, "edge") == 0) {
    return (s->edge = word_of(v, edges, 5)) < 0 ? -1 : 0;
  }
  if (strcmp(key, "focus-policy") == 0) {
    return (s->focus = word_of(v, focus, 3)) < 0 ? -1 : 0;
  }
  if (strcmp(key, "lines") == 0) {
    return dim(v, &s->lines, &s->lines_cells);
  }
  if (strcmp(key, "columns") == 0) {
    return dim(v, &s->columns, &s->columns_cells);
  }
  if ((k = word_of(key, margins, 4)) >= 0) {
    return number(v, 0, -65535, 65535, &s->margin[k]);
  }
  if (strcmp(key, "override-exclusive-zone") == 0) {
    s->override_excl = strcmp(v, "yes") == 0;
    return s->override_excl || strcmp(v, "no") == 0 ? 0 : -1;
  }
  if (strcmp(key, "exclusive-zone") == 0) {
    return number(v, 0, -1, 65535, &s->excl);
  }
  if (strcmp(key, "padding") == 0) {
    return padding(v, s->pad);
  }
  if (strcmp(key, "opacity") == 0) {
    return opacity(v, &s->alpha);
  }
  if (strcmp(key, "title") == 0) {
    return copy_to(s->title, sizeof s->title, v);
  }
  if (strcmp(key, "app-id") == 0) {
    return copy_to(s->app_id, sizeof s->app_id, v);
  }
  return -1;
}

int ctui_wm_hostmsg_parse(const char *msg, size_t n, CTUI_WM_HOSTMSG_OP *op,
                          char name[CTUI_WM_HOSTMSG_NAME], CTUI_WM_HOSTSET *s,
                          char *err, size_t cap) {
  if (n == 0 || n > CTUI_WM_HOSTMSG_MAX) {
    snprintf(err, cap, "a message of %zu bytes", n);
    return -1;
  }
  if (memchr(msg, '\0', n)) {
    snprintf(err, cap, "a NUL in the message");
    return -1;
  }
  char buf[CTUI_WM_HOSTMSG_MAX + 1];
  memcpy(buf, msg, n);
  buf[n] = '\0';
  char *line = buf, *next = strchr(line, '\n');
  if (next) {
    *next++ = '\0';
  }
  char *sp = strchr(line, ' ');
  static const char *const ops[] = {"surface", "set",  "close", "window",
                                    "attach",  "park", "exec"};
  int o = -1;
  if (sp) {
    *sp = '\0';
    o = word_of(line, ops, (int)(sizeof ops / sizeof *ops));
  }
  if (o < 0 || !sp[1] || strchr(sp + 1, ' ') ||
      copy_to(name, CTUI_WM_HOSTMSG_NAME, sp + 1) != 0) {
    snprintf(err, cap,
             "not \"surface|set|close|window|attach|park|exec NAME\"");
    return -1;
  }
  /* an app's window never takes a zone's surface's name, nor the other
   * way round */
  int app =
      strncmp(name, CTUI_WM_HOSTMSG_APP, strlen(CTUI_WM_HOSTMSG_APP)) == 0;
  if ((o == CTUI_WM_HOSTMSG_WINDOW && !app) ||
      (o == CTUI_WM_HOSTMSG_SURFACE && app)) {
    snprintf(err, cap, "a %s named \"%.40s\"",
             o == CTUI_WM_HOSTMSG_WINDOW ? "window" : "surface", name);
    return -1;
  }
  CTUI_WM_HOSTSET t = *s;
  for (line = next; line && *line; line = next) {
    next = strchr(line, '\n');
    if (next) {
      *next++ = '\0';
    }
    char *eq = strchr(line, '=');
    if (!eq) {
      snprintf(err, cap, "a setting without \"=\"");
      return -1;
    }
    *eq = '\0';
    if (apply(&t, line, eq + 1) != 0) {
      snprintf(err, cap, "the setting \"%.40s\" refused", line);
      return -1;
    }
  }
  if (o == CTUI_WM_HOSTMSG_WINDOW) {
    t.window = 1;
  }
  *op = (CTUI_WM_HOSTMSG_OP)o;
  *s = t;
  return 0;
}

int ctui_wm_hostset_lines(const CTUI_WM_HOSTSET *s, char *out, size_t cap) {
  static const char *const layers[] = {"background", "bottom", "top",
                                       "overlay"};
  static const char *const edges[] = {"none", "top", "bottom", "left", "right"};
  static const char *const focus[] = {"not-allowed", "exclusive", "on-demand"};
  static const char *const margins[] = {"margin-top", "margin-right",
                                        "margin-bottom", "margin-left"};
  if (s->layer < 0 || s->layer > 3 || s->edge < 0 || s->edge > 4 ||
      s->focus < 0 || s->focus > 2) {
    return -1;
  }
  /* the opacity as the 3 decimals that parse back to the same 0 .. 255 */
  int milli = (s->alpha * 1000 + 127) / 255;
  int n = snprintf(out, cap,
                   "layer=%s\nedge=%s\nfocus-policy=%s\n"
                   "override-exclusive-zone=%s\nexclusive-zone=%d\n"
                   "padding=%d,%d,%d,%d\nopacity=%d.%03d\n",
                   layers[s->layer], edges[s->edge], focus[s->focus],
                   s->override_excl ? "yes" : "no", s->excl, s->pad[0],
                   s->pad[1], s->pad[2], s->pad[3], milli / 1000, milli % 1000);
  for (int i = 0; i < 4 && n >= 0 && (size_t)n < cap; i++) {
    n +=
        snprintf(out + n, cap - (size_t)n, "%s=%d\n", margins[i], s->margin[i]);
  }
  if (n >= 0 && (size_t)n < cap && s->lines) {
    n += snprintf(out + n, cap - (size_t)n, "lines=%d%s\n", s->lines,
                  s->lines_cells ? "" : "px");
  }
  if (n >= 0 && (size_t)n < cap && s->columns) {
    n += snprintf(out + n, cap - (size_t)n, "columns=%d%s\n", s->columns,
                  s->columns_cells ? "" : "px");
  }
  const char *const texts[][2] = {{"output-name", s->output},
                                  {"namespace", s->ns},
                                  {"title", s->title},
                                  {"app-id", s->app_id}};
  for (int i = 0; i < 4 && n >= 0 && (size_t)n < cap; i++) {
    if (texts[i][1][0]) {
      if (strchr(texts[i][1], '\n')) {
        return -1;
      }
      n += snprintf(out + n, cap - (size_t)n, "%s=%s\n", texts[i][0],
                    texts[i][1]);
    }
  }
  return n >= 0 && (size_t)n < cap ? n : -1;
}

/* n cells of cell device px at scale120, in logical px (rounded up) */
static int cells_px(int n, int cell, int s120) {
  long long dev = (long long)n * cell * 120;
  return (int)((dev + s120 - 1) / s120);
}

void ctui_wm_hostset_layer(const CTUI_WM_HOSTSET *s, int cw, int ch, int s120,
                           CTUI_WM_HOSTLAYER *l) {
  memset(l, 0, sizeof *l);
  memcpy(l->margin, s->margin, sizeof l->margin);
  /* a size in cells as the cells and the padding around them */
  if (cw <= 0 || ch <= 0 || s120 <= 0) {
    cw = 8;
    ch = 16;
    s120 = 120;
  }
  int columns = s->columns_cells && s->columns
                    ? cells_px(s->columns, cw, s120) + s->pad[1] + s->pad[3]
                    : s->columns;
  int lines = s->lines_cells && s->lines
                  ? cells_px(s->lines, ch, s120) + s->pad[0] + s->pad[2]
                  : s->lines;
  if (s->layer == 0) {
    /* kitty's background panel, whatever its edge: every edge anchored,
     * stretched between its margins, over what others reserve */
    l->anchor = 1u | 2u | 4u | 8u;
    l->exclusive = -1;
    return;
  }
  int reserve = 0;
  switch (s->edge) {
  case 1:
  case 2:
    l->anchor = (s->edge == 1 ? 1u : 2u) | 4u | 8u;
    l->h = lines;
    reserve = lines;
    break;
  case 3:
  case 4:
    l->anchor = (s->edge == 3 ? 4u : 8u) | 1u | 2u;
    l->w = columns;
    reserve = columns;
    break;
  default:
    /* as kitty asks for a free panel: anchored top-left, its size, the
     * margins placing it, the exclusive zone as said (-1: placed against
     * the whole output). Anchored to all four with a size, a compositor
     * centres it and may ignore the margins (river does) */
    l->anchor = 1u | 4u;
    l->w = columns;
    l->h = lines;
    l->exclusive = s->excl;
    return;
  }
  l->exclusive = s->override_excl ? s->excl : reserve;
}

int ctui_wm_hostmsg_build(char *out, size_t cap, const char *op,
                          const char *name, const char *const *settings,
                          int n) {
  int len = snprintf(out, cap, "%s %s\n", op, name);
  if (len < 0 || (size_t)len >= cap) {
    return -1;
  }
  for (int i = 0; i < n; i++) {
    int k = snprintf(out + len, cap - (size_t)len, "%s\n", settings[i]);
    if (k < 0 || (size_t)k >= cap - (size_t)len) {
      return -1;
    }
    len += k;
  }
  return len;
}

long ctui_wm_hostmsg_recv(int sock, char *buf, size_t cap, int *fd) {
  *fd = -1;
  union {
    char b[CMSG_SPACE(sizeof(int))];
    struct cmsghdr align;
  } u;
  struct iovec iov = {.iov_base = buf, .iov_len = cap};
  struct msghdr mh = {.msg_iov = &iov,
                      .msg_iovlen = 1,
                      .msg_control = u.b,
                      .msg_controllen = sizeof u.b};
  ssize_t n;
  do {
    n = recvmsg(sock, &mh, MSG_CMSG_CLOEXEC);
  } while (n < 0 && errno == EINTR);
  for (struct cmsghdr *cm = n >= 0 ? CMSG_FIRSTHDR(&mh) : NULL; cm;
       cm = CMSG_NXTHDR(&mh, cm)) {
    if (cm->cmsg_level == SOL_SOCKET && cm->cmsg_type == SCM_RIGHTS &&
        cm->cmsg_len >= CMSG_LEN(sizeof(int))) {
      int got;
      memcpy(&got, CMSG_DATA(cm), sizeof got);
      if (*fd < 0) {
        *fd = got;
      } else {
        close(got);
      }
    }
  }
  if (n < 0 || (mh.msg_flags & (MSG_TRUNC | MSG_CTRUNC))) {
    if (*fd >= 0) {
      close(*fd);
      *fd = -1;
    }
    return -1;
  }
  return (long)n;
}

int ctui_wm_hostmsg_send(int sock, const char *msg, size_t n, int fd) {
  union {
    char b[CMSG_SPACE(sizeof(int))];
    struct cmsghdr align;
  } u;
  memset(&u, 0, sizeof u);
  struct iovec iov = {.iov_base = (void *)msg, .iov_len = n};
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
  ssize_t sent;
  do {
    sent = sendmsg(sock, &mh, MSG_NOSIGNAL);
  } while (sent < 0 && errno == EINTR);
  return sent == (ssize_t)n ? 0 : -1;
}
