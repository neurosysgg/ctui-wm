/* strdup() is POSIX, not C11 */
#define _POSIX_C_SOURCE 200809L

#include "dnd.h"

#include "ops.h"

#include "ctui.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

/* the protocol's limit for one escape code's payload, encoded */
#define DND_CHUNK 4096

static const char URI_LIST[] = "text/uri-list";

static void put(CTUI_WM_FILES_DND *d, const char *s, size_t n) {
  /* what goes out, without its ESC ] 72 ; and ESC \ (info level) */
  ctui_logf(E_INF, "[CTUI_WM:FILES] - dnd out: %.*s\n",
            n > 7 && n - 7 < 160 ? (int)(n - 7) : 160, s + (n > 5 ? 5 : 0));
  if (d->write) {
    d->write(s, n, d->ud);
  } else if (write(STDOUT_FILENO, s, n) < 0) {
    ctui_log(E_WRN, "[CTUI_WM:FILES] - can't write a drag and drop code\n");
  }
}

/* one OSC 72 code, payload (if any) as is: ctui's builder, which logs
 * what kitty's parser would refuse instead of sending it */
static void send(CTUI_WM_FILES_DND *d, CTUI_KITTY_DND c, const char *payload) {
  size_t n = payload ? strlen(payload) : 0;
  char out[DND_CHUNK + 128];
  const char *err = NULL;
  size_t len = ctui_kitty_dnd_build(&c, payload, n, out, sizeof out, &err);
  if (len == 0) {
    ctui_logf(E_ERR, "[CTUI_WM:FILES] - dnd code not sent (t=%c): %s\n", c.t,
              err);
    return;
  }
  put(d, out, len);
}

/* data for one MIME type (or image), base64 in chunks: c with m=1 on
 * every chunk, then an empty m=0 one */
static void send_data(CTUI_WM_FILES_DND *d, CTUI_KITTY_DND c, const char *data,
                      size_t len) {
  char b64[DND_CHUNK + 4];
  c.m = 1;
  for (size_t at = 0; at < len; at += DND_CHUNK / 4 * 3) {
    size_t n = len - at < DND_CHUNK / 4 * 3 ? len - at : DND_CHUNK / 4 * 3;
    size_t len = ctui_util_base64_encode((const unsigned char *)data + at, n,
                                         b64, sizeof b64);
    /* no '=' padding: the empty m=0 chunk comes last, and kitty only takes
     * padding at the very end (it's optional; chunks split on whole
     * 3-byte groups, so nothing else needs it) */
    while (len && b64[len - 1] == '=') {
      b64[--len] = '\0';
    }
    send(d, c, b64);
  }
  c.m = 0;
  send(d, c, NULL);
}

int ctui_wm_files_dnd_key(const char *meta, char key, long *out) {
  for (const char *p = meta; *p;) {
    if (p[0] == key && p[1] == '=') {
      if (key == 't') {
        *out = (unsigned char)p[2];
      } else {
        char *end;
        *out = strtol(p + 2, &end, 10);
        if (end == p + 2) {
          return -1;
        }
      }
      return 0;
    }
    const char *colon = strchr(p, ':');
    if (!colon) {
      break;
    }
    p = colon + 1;
  }
  return -1;
}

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

size_t ctui_wm_files_b64_decode(const char *in, size_t len, char *out) {
  size_t o = 0;
  unsigned acc = 0;
  int bits = 0;
  for (size_t i = 0; i < len; i++) {
    int v = b64_value(in[i]);
    if (v < 0) {
      continue; /* padding, line breaks */
    }
    acc = (acc << 6) | (unsigned)v;
    bits += 6;
    if (bits >= 8) {
      bits -= 8;
      out[o++] = (char)((acc >> bits) & 0xff);
    }
  }
  return o;
}

/* the 1-based index of mime in a space separated list, 0 if not there */
static int mime_index(const char *list, const char *mime) {
  int i = 1;
  size_t ml = strlen(mime);
  for (const char *p = list; p && *p; i++) {
    while (*p == ' ') {
      p++;
    }
    size_t n = strcspn(p, " ");
    if (n == ml && !strncmp(p, mime, n)) {
      return i;
    }
    p += n;
  }
  return 0;
}

static void drag_free(CTUI_WM_FILES_DND *d) {
  free(d->out[0]);
  free(d->out[1]);
  d->out[0] = d->out[1] = NULL;
}

static void drop_free(CTUI_WM_FILES_DND *d) {
  free(d->offered);
  d->offered = NULL;
  d->answered = -1;
  d->wanted = 0;
  free(d->b64.s);
  memset(&d->b64, 0, sizeof d->b64);
}

void ctui_wm_files_dnd_free(CTUI_WM_FILES_DND *d) {
  drop_free(d);
  drag_free(d);
}

void ctui_wm_files_dnd_enable(CTUI_WM_FILES_DND *d, int on) {
  if (on == d->on) {
    return;
  }
  d->on = on;
  if (on) {
    d->answered = -1;
    send(d, (CTUI_KITTY_DND){.t = 'a'}, URI_LIST);
    send(d, (CTUI_KITTY_DND){.t = 'o', .x = 1}, NULL);
  } else {
    send(d, (CTUI_KITTY_DND){.t = 'A'}, NULL);
    send(d, (CTUI_KITTY_DND){.t = 'o', .x = 2}, NULL);
    ctui_wm_files_dnd_free(d);
  }
}

/* a drag moving over us (t=m): copy it here, or not */
static void over(CTUI_WM_FILES_DND *d, const char *meta, const char *payload) {
  long x = -1, y = -1, ops = 1;
  ctui_wm_files_dnd_key(meta, 'x', &x);
  ctui_wm_files_dnd_key(meta, 'y', &y);
  ctui_wm_files_dnd_key(meta, 'o', &ops);
  if (x < 0 || y < 0) { /* it left */
    drop_free(d);
    return;
  }
  if (payload && *payload) {
    free(d->offered);
    d->offered = strdup(payload);
  }
  char dir[PATH_MAX];
  int op = d->offered && mime_index(d->offered, URI_LIST) && (ops & 1) &&
                   d->target &&
                   d->target((int)x, (int)y, dir, sizeof dir, d->ud) == 0
               ? 1
               : 0;
  if (op != d->answered) {
    d->answered = op;
    send(d, (CTUI_KITTY_DND){.t = 'm', .o = (uint32_t)op},
         op ? URI_LIST : NULL);
  }
}

/* the drop (t=M): ask for its file list */
static void drop_in(CTUI_WM_FILES_DND *d, const char *meta,
                    const char *payload) {
  long x = -1, y = -1;
  ctui_wm_files_dnd_key(meta, 'x', &x);
  ctui_wm_files_dnd_key(meta, 'y', &y);
  int idx = payload ? mime_index(payload, URI_LIST) : 0;
  if (!idx || !d->target ||
      d->target((int)x, (int)y, d->dir, sizeof d->dir, d->ud) != 0) {
    drop_free(d);
    send(d, (CTUI_KITTY_DND){.t = 'r'}, NULL); /* not taken (o=0) */
    return;
  }
  free(d->b64.s);
  memset(&d->b64, 0, sizeof d->b64);
  d->wanted = idx;
  send(d, (CTUI_KITTY_DND){.t = 'r', .x = idx}, NULL);
}

/* the file list's data (t=r): collected until the empty m=0 chunk */
static int data(CTUI_WM_FILES_DND *d, const char *meta, const char *payload) {
  long idx = 0, more = 0;
  ctui_wm_files_dnd_key(meta, 'x', &idx);
  ctui_wm_files_dnd_key(meta, 'm', &more);
  if (!d->wanted || idx != d->wanted) {
    return 0;
  }
  if (payload && *payload) {
    ctui_wm_buf_add(&d->b64, payload, strlen(payload));
    return 0;
  }
  if (more) {
    return 0;
  }
  char *text = malloc(d->b64.len + 1);
  size_t n =
      ctui_wm_files_b64_decode(d->b64.s ? d->b64.s : "", d->b64.len, text);
  text[n] = '\0';
  CTUI_WM_FILES_CLIP c = {.op = CTUI_WM_FILES_COPY};
  int ok = ctui_wm_files_clip_parse(&c, text, 0) == 0;
  free(text);
  send(d, (CTUI_KITTY_DND){.t = 'r', .o = ok ? 1 : 0}, NULL); /* done */
  char dir[PATH_MAX];
  snprintf(dir, sizeof dir, "%s", d->dir);
  drop_free(d);
  if (ok && d->dropped) {
    d->dropped(c.paths, c.count, dir, d->ud);
  }
  ctui_wm_files_clip_free(&c);
  return ok;
}

/* the drag gesture on us (t=o): offer the files under it */
static void gesture(CTUI_WM_FILES_DND *d, const char *meta) {
  long x = -1, y = -1;
  ctui_wm_files_dnd_key(meta, 'x', &x);
  ctui_wm_files_dnd_key(meta, 'y', &y);
  char **paths = NULL;
  int n = d->source && x >= 0 && y >= 0
              ? d->source((int)x, (int)y, &paths, d->ud)
              : 0;
  if (n <= 0) {
    free(paths);
    return;
  }
  drag_free(d);
  CTUI_WM_FILES_CLIP c = {.op = CTUI_WM_FILES_COPY, .paths = paths, .count = n};
  d->out[0] = ctui_wm_files_clip_uris(&c);
  d->out[1] = ctui_wm_files_clip_text(&c);
  char label[160];
  if (n == 1) {
    const char *base = strrchr(paths[0], '/');
    snprintf(label, sizeof label, "\xf0\x9f\x93\x84 %.120s",
             base && base[1] ? base + 1 : paths[0]);
  } else {
    snprintf(label, sizeof label, "\xf0\x9f\x93\x84 %d files", n);
  }
  ctui_wm_files_clip_free(&c);
  send(d, (CTUI_KITTY_DND){.t = 'o', .o = 1}, "text/uri-list text/plain");
  send_data(d, (CTUI_KITTY_DND){.t = 'p'}, d->out[0], strlen(d->out[0]));
  send_data(d, (CTUI_KITTY_DND){.t = 'p', .x = 1}, d->out[1],
            strlen(d->out[1]));
  /* the drag's thumbnail: format 0 (text), 1x1 cells, opacity 1024 */
  send_data(d, (CTUI_KITTY_DND){.t = 'p', .x = -1, .X = 1, .Y = 1, .o = 1024},
            label, strlen(label));
  send(d, (CTUI_KITTY_DND){.t = 'P', .x = -1}, NULL); /* start it */
}

/* our drag's events (t=e) and answers (t=E) */
static void drag_event(CTUI_WM_FILES_DND *d, long t, const char *meta,
                       const char *payload) {
  long x = 0, y = -1;
  ctui_wm_files_dnd_key(meta, 'x', &x);
  ctui_wm_files_dnd_key(meta, 'y', &y);
  if (t == 'E') {
    if (!payload || strncmp(payload, "OK", 2) != 0) {
      ctui_logf(E_INF, "[CTUI_WM:FILES] - drag not started: %s\n",
                payload ? payload : "?");
      drag_free(d);
    }
    return;
  }
  if (x == 5 && y >= 0 && y < 2 && d->out[y]) { /* data wanted again */
    send_data(d, (CTUI_KITTY_DND){.t = 'e', .y = (int32_t)y}, d->out[y],
              strlen(d->out[y]));
  } else if (x == 5) {
    send(d, (CTUI_KITTY_DND){.t = 'E', .y = (int32_t)y}, "ENOENT");
  } else if (x == 4) { /* finished (or cancelled) */
    drag_free(d);
  }
}

int ctui_wm_files_dnd_osc(CTUI_WM_FILES_DND *d, const char *body) {
  ctui_logf(E_INF, "[CTUI_WM:FILES] - dnd in: %.160s%s\n", body,
            d->on ? "" : " (off)");
  if (!d->on) {
    return 0;
  }
  const char *semi = strchr(body, ';');
  char meta[256];
  snprintf(meta, sizeof meta, "%.*s",
           (int)(semi ? (size_t)(semi - body) : strlen(body)), body);
  const char *payload = semi ? semi + 1 : NULL;
  long t = 0;
  if (ctui_wm_files_dnd_key(meta, 't', &t) != 0) {
    return 0;
  }
  switch (t) {
  case 'm':
    over(d, meta, payload);
    return 0;
  case 'M':
    drop_in(d, meta, payload);
    return 0;
  case 'r':
    return data(d, meta, payload);
  case 'R':
    ctui_logf(E_WRN, "[CTUI_WM:FILES] - drop failed: %s\n",
              payload ? payload : "?");
    drop_free(d);
    return 0;
  case 'o':
    gesture(d, meta);
    return 0;
  case 'e':
  case 'E':
    drag_event(d, t, meta, payload);
    return 0;
  default:
    return 0;
  }
}
