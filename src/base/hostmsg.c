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

void ctui_wm_hostset_init(CTUI_WM_HOSTSET *hosts) {
  memset(hosts, 0, sizeof *hosts);
  hosts->layer = 1;
  hosts->focus = 2;
  hosts->excl = -1; /* kitten panel's --exclusive-zone default */
  hosts->alpha = 255;
}

/* "0", "1", "0.55", "1.000": 0 to 1, up to 3 decimals, into 0 .. 255
 * rounded (no strtod: its locale) */
static int opacity(const char *value, int *alpha) {
  if ((value[0] != '0' && value[0] != '1') || (value[1] && value[1] != '.') ||
      (value[1] == '.' && !value[2])) {
    return -1;
  }

  int milli = (value[0] - '0') * 1000;
  int scale = 100;

  for (const char *cur = value[1] ? value + 2 : value + 1; *cur;
       cur++, scale /= 10) {
    if (*cur < '0' || *cur > '9' || scale == 0) {
      return -1;
    }

    milli += (*cur - '0') * scale;
  }

  if (milli > 1000) {
    return -1;
  }

  *alpha = (milli * 255 + 500) / 1000;
  return 0;
}

static int word_of(const char *value, const char *const *words, int count) {
  for (int i = 0; i < count; i++) {
    if (strcmp(value, words[i]) == 0) {
      return i;
    }
  }

  return -1;
}

/* `value` as a whole number in [lo, hi], an optional "px" after it (px != 0);
 * -1 for anything else */
static int number(const char *value, int px, long lo, long hi, int *out) {
  char *end;
  if (!*value || (*value != '-' && (*value < '0' || *value > '9'))) {
    return -1;
  }

  long x = strtol(value, &end, 10);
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
static int dim(const char *value, int *out, int *cells) {
  size_t len = strlen(value);
  int px = len > 2 && strcmp(value + len - 2, "px") == 0;

  if (number(value, 1, 1, 65535, out) != 0) {
    return -1;
  }

  *cells = !px;
  return 0;
}

/* "T,R,B,L", each a whole number of px in [0, 4096]: 0, or -1 */
static int padding(const char *value, int pad[4]) {
  int pads[4];
  char part[16];

  for (int i = 0; i < 4; i++) {
    const char *end = strchr(value, ',');
    size_t len = end ? (size_t)(end - value) : strlen(value);

    if ((i < 3) != (end != NULL) || len >= sizeof part) {
      return -1;
    }

    memcpy(part, value, len);
    part[len] = '\0';

    if (number(part, 0, 0, 4096, &pads[i]) != 0) {
      return -1;
    }

    value += len + (end ? 1 : 0);
  }

  memcpy(pad, pads, sizeof pads);
  return 0;
}

static int copy_to(char *dst, size_t cap, const char *value) {
  size_t len = strlen(value);
  if (len >= cap) {
    return -1;
  }

  memcpy(dst, value, len + 1);
  return 0;
}

/* one "key=value" (key, `value` split already) onto `hosts`: 0, or -1 */
static int apply(CTUI_WM_HOSTSET *hosts, const char *key, const char *value) {
  static const char *const layers[] = {"background", "bottom", "top",
                                       "overlay"};
  static const char *const edges[] = {"none", "top", "bottom", "left", "right"};
  static const char *const focus[] = {"not-allowed", "exclusive", "on-demand"};
  static const char *const margins[] = {"margin-top", "margin-right",
                                        "margin-bottom", "margin-left"};
  int slot;

  if (strcmp(key, "output-name") == 0) {
    return copy_to(hosts->output, sizeof hosts->output, value);
  }

  if (strcmp(key, "namespace") == 0) {
    return copy_to(hosts->ns, sizeof hosts->ns, value);
  }

  if (strcmp(key, "layer") == 0) {
    return (hosts->layer = word_of(value, layers, 4)) < 0 ? -1 : 0;
  }

  if (strcmp(key, "edge") == 0) {
    return (hosts->edge = word_of(value, edges, 5)) < 0 ? -1 : 0;
  }

  if (strcmp(key, "focus-policy") == 0) {
    return (hosts->focus = word_of(value, focus, 3)) < 0 ? -1 : 0;
  }

  if (strcmp(key, "lines") == 0) {
    return dim(value, &hosts->lines, &hosts->lines_cells);
  }

  if (strcmp(key, "columns") == 0) {
    return dim(value, &hosts->columns, &hosts->columns_cells);
  }

  if ((slot = word_of(key, margins, 4)) >= 0) {
    return number(value, 0, -65535, 65535, &hosts->margin[slot]);
  }

  if (strcmp(key, "override-exclusive-zone") == 0) {
    hosts->override_excl = strcmp(value, "yes") == 0;
    return hosts->override_excl || strcmp(value, "no") == 0 ? 0 : -1;
  }

  if (strcmp(key, "exclusive-zone") == 0) {
    return number(value, 0, -1, 65535, &hosts->excl);
  }

  if (strcmp(key, "padding") == 0) {
    return padding(value, hosts->pad);
  }

  if (strcmp(key, "opacity") == 0) {
    return opacity(value, &hosts->alpha);
  }

  if (strcmp(key, "title") == 0) {
    return copy_to(hosts->title, sizeof hosts->title, value);
  }

  if (strcmp(key, "app-id") == 0) {
    return copy_to(hosts->app_id, sizeof hosts->app_id, value);
  }

  return -1;
}

int ctui_wm_hostmsg_parse(const char *msg, size_t len, CTUI_WM_HOSTMSG_OP *op,
                          char name[CTUI_WM_HOSTMSG_NAME],
                          CTUI_WM_HOSTSET *hosts, char *err, size_t cap) {
  if (len == 0 || len > CTUI_WM_HOSTMSG_MAX) {
    snprintf(err, cap, "a message of %zu bytes", len);
    return -1;
  }

  if (memchr(msg, '\0', len)) {
    snprintf(err, cap, "a NUL in the message");
    return -1;
  }

  char buf[CTUI_WM_HOSTMSG_MAX + 1];
  memcpy(buf, msg, len);
  buf[len] = '\0';
  char *line = buf;
  char *next = strchr(line, '\n');

  if (next) {
    *next++ = '\0';
  }

  char *space = strchr(line, ' ');
  static const char *const ops[] = {"surface", "set",  "close", "window",
                                    "attach",  "park", "exec"};
  int op_at = -1;

  if (space) {
    *space = '\0';
    op_at = word_of(line, ops, (int)(sizeof ops / sizeof *ops));
  }

  if (op_at < 0 || !space[1] || strchr(space + 1, ' ') ||
      copy_to(name, CTUI_WM_HOSTMSG_NAME, space + 1) != 0) {
    snprintf(err, cap,
             "not \"surface|set|close|window|attach|park|exec NAME\"");
    return -1;
  }

  /* an app's window never takes a zone's surface's name, nor the other
   * way round */
  int app =
      strncmp(name, CTUI_WM_HOSTMSG_APP, strlen(CTUI_WM_HOSTMSG_APP)) == 0;
  if ((op_at == CTUI_WM_HOSTMSG_WINDOW && !app) ||
      (op_at == CTUI_WM_HOSTMSG_SURFACE && app)) {
    snprintf(err, cap, "a %s named \"%.40s\"",
             op_at == CTUI_WM_HOSTMSG_WINDOW ? "window" : "surface", name);
    return -1;
  }

  CTUI_WM_HOSTSET hostset = *hosts;
  for (line = next; line && *line; line = next) {
    next = strchr(line, '\n');
    if (next) {
      *next++ = '\0';
    }

    char *equals = strchr(line, '=');
    if (!equals) {
      snprintf(err, cap, "a setting without \"=\"");
      return -1;
    }

    *equals = '\0';
    if (apply(&hostset, line, equals + 1) != 0) {
      snprintf(err, cap, "the setting \"%.40s\" refused", line);
      return -1;
    }
  }

  if (op_at == CTUI_WM_HOSTMSG_WINDOW) {
    hostset.window = 1;
  }

  *op = (CTUI_WM_HOSTMSG_OP)op_at;
  *hosts = hostset;
  return 0;
}

int ctui_wm_hostset_lines(const CTUI_WM_HOSTSET *hosts, char *out, size_t cap) {
  static const char *const layers[] = {"background", "bottom", "top",
                                       "overlay"};
  static const char *const edges[] = {"none", "top", "bottom", "left", "right"};
  static const char *const focus[] = {"not-allowed", "exclusive", "on-demand"};
  static const char *const margins[] = {"margin-top", "margin-right",
                                        "margin-bottom", "margin-left"};

  if (hosts->layer < 0 || hosts->layer > 3 || hosts->edge < 0 ||
      hosts->edge > 4 || hosts->focus < 0 || hosts->focus > 2) {
    return -1;
  }

  /* the opacity as the 3 decimals that parse back to the same 0 .. 255 */
  int milli = (hosts->alpha * 1000 + 127) / 255;
  int written = snprintf(
      out, cap,
      "layer=%s\nedge=%s\nfocus-policy=%s\n"
      "override-exclusive-zone=%s\nexclusive-zone=%d\n"
      "padding=%d,%d,%d,%d\nopacity=%d.%03d\n",
      layers[hosts->layer], edges[hosts->edge], focus[hosts->focus],
      hosts->override_excl ? "yes" : "no", hosts->excl, hosts->pad[0],
      hosts->pad[1], hosts->pad[2], hosts->pad[3], milli / 1000, milli % 1000);

  for (int i = 0; i < 4 && written >= 0 && (size_t)written < cap; i++) {
    written += snprintf(out + written, cap - (size_t)written, "%s=%d\n",
                        margins[i], hosts->margin[i]);
  }

  if (written >= 0 && (size_t)written < cap && hosts->lines) {
    written += snprintf(out + written, cap - (size_t)written, "lines=%d%s\n",
                        hosts->lines, hosts->lines_cells ? "" : "px");
  }

  if (written >= 0 && (size_t)written < cap && hosts->columns) {
    written += snprintf(out + written, cap - (size_t)written, "columns=%d%s\n",
                        hosts->columns, hosts->columns_cells ? "" : "px");
  }

  const char *const texts[][2] = {{"output-name", hosts->output},
                                  {"namespace", hosts->ns},
                                  {"title", hosts->title},
                                  {"app-id", hosts->app_id}};
  for (int i = 0; i < 4 && written >= 0 && (size_t)written < cap; i++) {
    if (texts[i][1][0]) {
      if (strchr(texts[i][1], '\n')) {
        return -1;
      }

      written += snprintf(out + written, cap - (size_t)written, "%s=%s\n",
                          texts[i][0], texts[i][1]);
    }
  }

  return written >= 0 && (size_t)written < cap ? written : -1;
}

/* `count` cells of cell device px at scale120, in logical px (rounded up) */
static int cells_px(int count, int cell, int s120) {
  long long dev = (long long)count * cell * 120;
  return (int)((dev + s120 - 1) / s120);
}

void ctui_wm_hostset_layer(const CTUI_WM_HOSTSET *hosts, int cell_w, int cell_h,
                           int s120, CTUI_WM_HOSTLAYER *hostlayer) {
  memset(hostlayer, 0, sizeof *hostlayer);
  memcpy(hostlayer->margin, hosts->margin, sizeof hostlayer->margin);

  /* a size in cells as the cells and the padding around them */
  if (cell_w <= 0 || cell_h <= 0 || s120 <= 0) {
    cell_w = 8;
    cell_h = 16;
    s120 = 120;
  }

  int columns = hosts->columns_cells && hosts->columns
                    ? cells_px(hosts->columns, cell_w, s120) + hosts->pad[1] +
                          hosts->pad[3]
                    : hosts->columns;
  int lines =
      hosts->lines_cells && hosts->lines
          ? cells_px(hosts->lines, cell_h, s120) + hosts->pad[0] + hosts->pad[2]
          : hosts->lines;

  if (hosts->layer == 0) {
    /* kitty's background panel, whatever its edge: every edge anchored,
     * stretched between its margins, over what others reserve */
    hostlayer->anchor = 1u | 2u | 4u | 8u;
    hostlayer->exclusive = -1;
    return;
  }

  int reserve = 0;
  switch (hosts->edge) {
  case 1:
  case 2:
    hostlayer->anchor = (hosts->edge == 1 ? 1u : 2u) | 4u | 8u;
    hostlayer->h = lines;
    reserve = lines;
    break;
  case 3:
  case 4:
    hostlayer->anchor = (hosts->edge == 3 ? 4u : 8u) | 1u | 2u;
    hostlayer->w = columns;
    reserve = columns;
    break;
  default:
    /* as kitty asks for a free panel: anchored top-left, its size, the
     * margins placing it, the exclusive zone as said (-1: placed against
     * the whole output). Anchored to all four with a size, a compositor
     * centres it and may ignore the margins (river does) */
    hostlayer->anchor = 1u | 4u;
    hostlayer->w = columns;
    hostlayer->h = lines;
    hostlayer->exclusive = hosts->excl;

    return;
  }

  hostlayer->exclusive = hosts->override_excl ? hosts->excl : reserve;
}

int ctui_wm_hostmsg_build(char *out, size_t cap, const char *op,
                          const char *name, const char *const *settings,
                          int count) {
  int len = snprintf(out, cap, "%s %s\n", op, name);
  if (len < 0 || (size_t)len >= cap) {
    return -1;
  }

  for (int i = 0; i < count; i++) {
    int written = snprintf(out + len, cap - (size_t)len, "%s\n", settings[i]);
    if (written < 0 || (size_t)written >= cap - (size_t)len) {
      return -1;
    }

    len += written;
  }

  return len;
}

long ctui_wm_hostmsg_recv(int sock, char *buf, size_t cap, int *fd) {
  *fd = -1;
  union {
    char b[CMSG_SPACE(sizeof(int))];
    struct cmsghdr align;
  } control;
  struct iovec iov = {.iov_base = buf, .iov_len = cap};
  struct msghdr msg_head = {.msg_iov = &iov,
                            .msg_iovlen = 1,
                            .msg_control = control.b,
                            .msg_controllen = sizeof control.b};
  ssize_t received;

  do {
    received = recvmsg(sock, &msg_head, MSG_CMSG_CLOEXEC);
  } while (received < 0 && errno == EINTR);

  for (struct cmsghdr *control_msg = received >= 0 ? CMSG_FIRSTHDR(&msg_head)
                                                   : NULL;
       control_msg; control_msg = CMSG_NXTHDR(&msg_head, control_msg)) {
    if (control_msg->cmsg_level == SOL_SOCKET &&
        control_msg->cmsg_type == SCM_RIGHTS &&
        control_msg->cmsg_len >= CMSG_LEN(sizeof(int))) {
      int got;
      memcpy(&got, CMSG_DATA(control_msg), sizeof got);

      if (*fd < 0) {
        *fd = got;
      }

      else {
        close(got);
      }
    }
  }

  if (received < 0 || (msg_head.msg_flags & (MSG_TRUNC | MSG_CTRUNC))) {
    if (*fd >= 0) {
      close(*fd);
      *fd = -1;
    }

    return -1;
  }

  return (long)received;
}

int ctui_wm_hostmsg_send(int sock, const char *msg, size_t len, int fd) {
  union {
    char b[CMSG_SPACE(sizeof(int))];
    struct cmsghdr align;
  } control;
  memset(&control, 0, sizeof control);
  struct iovec iov = {.iov_base = (void *)msg, .iov_len = len};
  struct msghdr msg_head = {.msg_iov = &iov, .msg_iovlen = 1};

  if (fd >= 0) {
    msg_head.msg_control = control.b;
    msg_head.msg_controllen = sizeof control.b;
    struct cmsghdr *control_msg = CMSG_FIRSTHDR(&msg_head);

    control_msg->cmsg_level = SOL_SOCKET;
    control_msg->cmsg_type = SCM_RIGHTS;
    control_msg->cmsg_len = CMSG_LEN(sizeof(int));
    memcpy(CMSG_DATA(control_msg), &fd, sizeof fd);
  }

  ssize_t sent;
  do {
    sent = sendmsg(sock, &msg_head, MSG_NOSIGNAL);
  } while (sent < 0 && errno == EINTR);

  return sent == (ssize_t)len ? 0 : -1;
}
