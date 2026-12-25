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

static void put(CTUI_WM_FILES_DND *dnd, const char *text, size_t len) {
  /* what goes out, without its ESC ] 72 ; and ESC \ (info level) */
  ctui_logf(E_INF, "[CTUI_WM:FILES] - dnd out: %.*s\n",
            len > 7 && len - 7 < 160 ? (int)(len - 7) : 160,
            text + (len > 5 ? 5 : 0));
  if (dnd->write) {
    dnd->write(text, len, dnd->ud);
  }

  else if (write(STDOUT_FILENO, text, len) < 0) {
    ctui_log(E_WRN, "[CTUI_WM:FILES] - can't write a drag and drop code\n");
  }
}

/* one OSC 72 code, payload (if any) as is: ctui's builder, which logs
 * what kitty's parser would refuse instead of sending it */
static void send(CTUI_WM_FILES_DND *dnd, CTUI_KITTY_DND kitty_dnd,
                 const char *payload) {
  size_t text_len = payload ? strlen(payload) : 0;
  char out[DND_CHUNK + 128];
  const char *err = NULL;
  size_t len = ctui_kitty_dnd_build(&kitty_dnd, payload, text_len, out,
                                    sizeof out, &err);

  if (len == 0) {
    ctui_logf(E_ERR, "[CTUI_WM:FILES] - dnd code not sent (t=%c): %s\n",
              kitty_dnd.t, err);
    return;
  }

  put(dnd, out, len);
}

/* data for one MIME type (or image), base64 in chunks: `kitty_dnd` with m=1 on
 * every chunk, then an empty m=0 one */
static void send_data(CTUI_WM_FILES_DND *dnd, CTUI_KITTY_DND kitty_dnd,
                      const char *data, size_t len) {
  char b64[DND_CHUNK + 4];
  kitty_dnd.m = 1;

  for (size_t at = 0; at < len; at += DND_CHUNK / 4 * 3) {
    size_t size = len - at < DND_CHUNK / 4 * 3 ? len - at : DND_CHUNK / 4 * 3;
    size_t enc = ctui_util_base64_encode((const unsigned char *)data + at, size,
                                         b64, sizeof b64);

    /* no '=' padding: the empty m=0 chunk comes last, and kitty only takes
     * padding at the very end (it's optional; chunks split on whole
     * 3-byte groups, so nothing else needs it) */
    while (enc && b64[enc - 1] == '=') {
      b64[--enc] = '\0';
    }

    send(dnd, kitty_dnd, b64);
  }

  kitty_dnd.m = 0;
  send(dnd, kitty_dnd, NULL);
}

int ctui_wm_files_dnd_key(const char *meta, char key, long *out) {
  for (const char *cur = meta; *cur;) {
    if (cur[0] == key && cur[1] == '=') {
      if (key == 't') {
        *out = (unsigned char)cur[2];
      }

      else {
        char *end;
        *out = strtol(cur + 2, &end, 10);

        if (end == cur + 2) {
          return -1;
        }
      }

      return 0;
    }

    const char *colon = strchr(cur, ':');
    if (!colon) {
      break;
    }

    cur = colon + 1;
  }

  return -1;
}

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

size_t ctui_wm_files_b64_decode(const char *in, size_t len, char *out) {
  size_t off = 0;
  unsigned acc = 0;
  int bits = 0;

  for (size_t i = 0; i < len; i++) {
    int value = b64_value(in[i]);
    if (value < 0) {
      continue; /* padding, line breaks */
    }

    acc = (acc << 6) | (unsigned)value;
    bits += 6;

    if (bits >= 8) {
      bits -= 8;
      out[off++] = (char)((acc >> bits) & 0xff);
    }
  }

  return off;
}

/* the 1-based index of mime in a space separated list, 0 if not there */
static int mime_index(const char *list, const char *mime) {
  int i = 1;
  size_t len = strlen(mime);

  for (const char *cur = list; cur && *cur; i++) {
    while (*cur == ' ') {
      cur++;
    }

    size_t text_len = strcspn(cur, " ");
    if (text_len == len && !strncmp(cur, mime, text_len)) {
      return i;
    }

    cur += text_len;
  }

  return 0;
}

static void drag_free(CTUI_WM_FILES_DND *dnd) {
  free(dnd->out[0]);
  free(dnd->out[1]);
  dnd->out[0] = dnd->out[1] = NULL;
}

static void drop_free(CTUI_WM_FILES_DND *dnd) {
  free(dnd->offered);
  dnd->offered = NULL;
  dnd->answered = -1;
  dnd->wanted = 0;
  free(dnd->b64.s);
  memset(&dnd->b64, 0, sizeof dnd->b64);
}

void ctui_wm_files_dnd_free(CTUI_WM_FILES_DND *dnd) {
  drop_free(dnd);
  drag_free(dnd);
}

void ctui_wm_files_dnd_enable(CTUI_WM_FILES_DND *dnd, int on) {
  if (on == dnd->on) {
    return;
  }

  dnd->on = on;
  if (on) {
    dnd->answered = -1;
    send(dnd, (CTUI_KITTY_DND){.t = 'a'}, URI_LIST);
    send(dnd, (CTUI_KITTY_DND){.t = 'o', .x = 1}, NULL);
  }

  else {
    send(dnd, (CTUI_KITTY_DND){.t = 'A'}, NULL);
    send(dnd, (CTUI_KITTY_DND){.t = 'o', .x = 2}, NULL);
    ctui_wm_files_dnd_free(dnd);
  }
}

/* a drag moving over us (t=m): copy it here, or not */
static void over(CTUI_WM_FILES_DND *dnd, const char *meta,
                 const char *payload) {
  long x = -1;
  long y = -1;
  long ops = 1;

  ctui_wm_files_dnd_key(meta, 'x', &x);
  ctui_wm_files_dnd_key(meta, 'y', &y);
  ctui_wm_files_dnd_key(meta, 'o', &ops);

  if (x < 0 || y < 0) {
    /* it left */
    drop_free(dnd);
    return;
  }

  if (payload && *payload) {
    free(dnd->offered);
    dnd->offered = strdup(payload);
  }

  char dir[PATH_MAX];
  int op = dnd->offered && mime_index(dnd->offered, URI_LIST) && (ops & 1) &&
                   dnd->target &&
                   dnd->target((int)x, (int)y, dir, sizeof dir, dnd->ud) == 0
               ? 1
               : 0;

  if (op != dnd->answered) {
    dnd->answered = op;
    send(dnd, (CTUI_KITTY_DND){.t = 'm', .o = (uint32_t)op},
         op ? URI_LIST : NULL);
  }
}

/* the drop (t=M): ask for its file list */
static void drop_in(CTUI_WM_FILES_DND *dnd, const char *meta,
                    const char *payload) {
  long x = -1;
  long y = -1;

  ctui_wm_files_dnd_key(meta, 'x', &x);
  ctui_wm_files_dnd_key(meta, 'y', &y);
  int idx = payload ? mime_index(payload, URI_LIST) : 0;

  if (!idx || !dnd->target ||
      dnd->target((int)x, (int)y, dnd->dir, sizeof dnd->dir, dnd->ud) != 0) {
    drop_free(dnd);
    send(dnd, (CTUI_KITTY_DND){.t = 'r'}, NULL); /* not taken (o=0) */
    return;
  }

  free(dnd->b64.s);
  memset(&dnd->b64, 0, sizeof dnd->b64);
  dnd->wanted = idx;
  send(dnd, (CTUI_KITTY_DND){.t = 'r', .x = idx}, NULL);
}

/* the file list's data (t=r): collected until the empty m=0 chunk */
static int data(CTUI_WM_FILES_DND *dnd, const char *meta, const char *payload) {
  long idx = 0;
  long more = 0;

  ctui_wm_files_dnd_key(meta, 'x', &idx);
  ctui_wm_files_dnd_key(meta, 'm', &more);

  if (!dnd->wanted || idx != dnd->wanted) {
    return 0;
  }

  if (payload && *payload) {
    ctui_buf_add(&dnd->b64, payload, strlen(payload));
    return 0;
  }

  if (more) {
    return 0;
  }

  char *text = malloc(dnd->b64.len + 1);
  size_t size = ctui_wm_files_b64_decode(dnd->b64.s ? dnd->b64.s : "",
                                         dnd->b64.len, text);
  text[size] = '\0';
  CTUI_WM_FILES_CLIP clip = {.op = CTUI_WM_FILES_COPY};
  int ok = ctui_wm_files_clip_parse(&clip, text, 0) == 0;

  free(text);
  send(dnd, (CTUI_KITTY_DND){.t = 'r', .o = ok ? 1 : 0}, NULL); /* done */
  char dir[PATH_MAX];

  snprintf(dir, sizeof dir, "%s", dnd->dir);
  drop_free(dnd);

  if (ok && dnd->dropped) {
    dnd->dropped(clip.paths, clip.count, dir, dnd->ud);
  }

  ctui_wm_files_clip_free(&clip);
  return ok;
}

/* the drag gesture on us (t=o): offer the files under it */
static void gesture(CTUI_WM_FILES_DND *dnd, const char *meta) {
  long x = -1;
  long y = -1;

  ctui_wm_files_dnd_key(meta, 'x', &x);
  ctui_wm_files_dnd_key(meta, 'y', &y);
  char **paths = NULL;
  int total = dnd->source && x >= 0 && y >= 0
                  ? dnd->source((int)x, (int)y, &paths, dnd->ud)
                  : 0;

  if (total <= 0) {
    free(paths);
    return;
  }

  drag_free(dnd);
  CTUI_WM_FILES_CLIP clip = {
      .op = CTUI_WM_FILES_COPY, .paths = paths, .count = total};

  dnd->out[0] = ctui_wm_files_clip_uris(&clip);
  dnd->out[1] = ctui_wm_files_clip_text(&clip);
  char label[160];

  if (total == 1) {
    const char *base = strrchr(paths[0], '/');
    snprintf(label, sizeof label, "\xf0\x9f\x93\x84 %.120s",
             base && base[1] ? base + 1 : paths[0]);
  }

  else {
    snprintf(label, sizeof label, "\xf0\x9f\x93\x84 %d files", total);
  }

  ctui_wm_files_clip_free(&clip);
  send(dnd, (CTUI_KITTY_DND){.t = 'o', .o = 1}, "text/uri-list text/plain");
  send_data(dnd, (CTUI_KITTY_DND){.t = 'p'}, dnd->out[0], strlen(dnd->out[0]));
  send_data(dnd, (CTUI_KITTY_DND){.t = 'p', .x = 1}, dnd->out[1],
            strlen(dnd->out[1]));
  /* the drag's thumbnail: format 0 (text), 1x1 cells, opacity 1024 */
  send_data(dnd, (CTUI_KITTY_DND){.t = 'p', .x = -1, .X = 1, .Y = 1, .o = 1024},
            label, strlen(label));
  send(dnd, (CTUI_KITTY_DND){.t = 'P', .x = -1}, NULL); /* start it */
}

/* our drag's events (t=e) and answers (t=E) */
static void drag_event(CTUI_WM_FILES_DND *dnd, long when, const char *meta,
                       const char *payload) {
  long x = 0;
  long y = -1;

  ctui_wm_files_dnd_key(meta, 'x', &x);
  ctui_wm_files_dnd_key(meta, 'y', &y);

  if (when == 'E') {
    if (!payload || strncmp(payload, "OK", 2) != 0) {
      ctui_logf(E_INF, "[CTUI_WM:FILES] - drag not started: %s\n",
                payload ? payload : "?");
      drag_free(dnd);
    }

    return;
  }

  if (x == 5 && y >= 0 && y < 2 && dnd->out[y]) {
    /* data wanted again */
    send_data(dnd, (CTUI_KITTY_DND){.t = 'e', .y = (int32_t)y}, dnd->out[y],
              strlen(dnd->out[y]));
  }

  else if (x == 5) {
    send(dnd, (CTUI_KITTY_DND){.t = 'E', .y = (int32_t)y}, "ENOENT");
  }

  else if (x == 4) {
    /* finished (or cancelled) */
    drag_free(dnd);
  }
}

int ctui_wm_files_dnd_osc(CTUI_WM_FILES_DND *dnd, const char *body) {
  ctui_logf(E_INF, "[CTUI_WM:FILES] - dnd in: %.160s%s\n", body,
            dnd->on ? "" : " (off)");
  if (!dnd->on) {
    return 0;
  }

  const char *semi = strchr(body, ';');
  char meta[256];
  snprintf(meta, sizeof meta, "%.*s",
           (int)(semi ? (size_t)(semi - body) : strlen(body)), body);
  const char *payload = semi ? semi + 1 : NULL;
  long when = 0;

  if (ctui_wm_files_dnd_key(meta, 't', &when) != 0) {
    return 0;
  }

  switch (when) {
  case 'm':
    over(dnd, meta, payload);
    return 0;
  case 'M':
    drop_in(dnd, meta, payload);
    return 0;
  case 'r':
    return data(dnd, meta, payload);
  case 'R':
    ctui_logf(E_WRN, "[CTUI_WM:FILES] - drop failed: %s\n",
              payload ? payload : "?");
    drop_free(dnd);
    return 0;
  case 'o':
    gesture(dnd, meta);
    return 0;
  case 'e':
  case 'E':
    drag_event(dnd, when, meta, payload);
    return 0;
  default:
    return 0;
  }
}
