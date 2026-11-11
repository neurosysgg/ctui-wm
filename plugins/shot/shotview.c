/* strdup(), mkdir() and write() are POSIX, not C11 */
#define _DEFAULT_SOURCE

#include "shotview.h"

#include "base/kittyctl.h"
#include "base/spawn.h"
#include "look/png.h"
#include "widgets/runtime.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

/* the capture's kitty image id */
#define SHOT_IMAGE_ID 0x53b0e1u
/* the frame's five pieces (top, left, right, the shadow over the bottom,
 * the bottom) */
#define SHOT_FRAME_ID 0x53b0e3u
/* under the text, and the frame and strip over the capture */
#define SHOT_IMAGE_Z -2
/* the largest capture shown on ctui-host (decoded here): 64 M px, a 256
 * MB file (an 8K screen's is 33 M px) */
#define SHOT_MAX_AREA (64ll << 20)
#define SHOT_MAX_FILE ((size_t)256 << 20)
#define SHOT_BAR_Z -1

static const char *const LABELS[CTUI_WM_SHOT_BUTTONS] = {
    "Copy", "Save", "Delete", "Save as…", "Folder", "✕"};

int ctui_wm_shot_png_size(const char *file, int *w, int *h) {
  FILE *f = fopen(file, "rb");
  unsigned char b[24];
  size_t n = f ? fread(b, 1, sizeof b, f) : 0;
  if (f) {
    fclose(f);
  }
  static const unsigned char SIG[8] = {0x89, 'P',  'N',  'G',
                                       '\r', '\n', 0x1a, '\n'};
  if (n < sizeof b || memcmp(b, SIG, 8) != 0 || memcmp(b + 12, "IHDR", 4)) {
    return -1;
  }
  *w = (int)((unsigned)b[16] << 24 | (unsigned)b[17] << 16 |
             (unsigned)b[18] << 8 | b[19]);
  *h = (int)((unsigned)b[20] << 24 | (unsigned)b[21] << 16 |
             (unsigned)b[22] << 8 | b[23]);
  return 0;
}

static void mkdir_parents(const char *path) {
  char buf[4096];
  snprintf(buf, sizeof buf, "%s", path);
  for (char *p = buf + 1; *p; p++) {
    if (*p == '/') {
      *p = '\0';
      mkdir(buf, 0755);
      *p = '/';
    }
  }
}

int ctui_wm_shot_copy_file(const char *src, const char *dst) {
  mkdir_parents(dst);
  FILE *in = fopen(src, "rb");
  if (!in) {
    return -1;
  }
  FILE *out = fopen(dst, "wb");
  if (!out) {
    int e = errno;
    fclose(in);
    errno = e;
    return -1;
  }
  char buf[65536];
  int rc = 0;
  for (;;) {
    size_t n = fread(buf, 1, sizeof buf, in);
    if (n && fwrite(buf, 1, n, out) != n) {
      rc = -1;
      break;
    }
    if (n < sizeof buf) { /* the end, or a read error: no read after */
      rc = ferror(in) ? -1 : 0;
      break;
    }
  }
  fclose(in);
  if (fclose(out) != 0) {
    rc = -1;
  }
  return rc;
}

/* "~/Pictures/x.png" for the status line, into buf (PRETTY_CAP) */
#define PRETTY_CAP 4096
static const char *pretty(const char *path, char *buf) {
  const char *home = getenv("HOME");
  size_t n = home ? strlen(home) : 0;
  if (n && strncmp(path, home, n) == 0 && path[n] == '/') {
    snprintf(buf, PRETTY_CAP, "~%s", path + n);
    return buf;
  }
  return path;
}

static const char *base(const char *path) {
  const char *s = strrchr(path, '/');
  return s ? s + 1 : path;
}

static int save_to(CTUI_WM_SHOTVIEW *v, const char *path) {
  if (ctui_wm_shot_copy_file(v->file, path) != 0) {
    char pb[PRETTY_CAP];
    snprintf(v->status, sizeof v->status, "can't save %s: %s", pretty(path, pb),
             strerror(errno));
    return -1;
  }
  snprintf(v->saved, sizeof v->saved, "%s", path);
  snprintf(v->status, sizeof v->status, "saved %s", base(path));
  return 0;
}

static int copy_cmd(const CTUI_WM_SHOTVIEW *v, char *out, size_t cap) {
  CTUI_BUF b = {0};
  ctui_buf_printf(&b, "{\"cmd\":\"screenshot\",\"action\":\"copy\","
                      "\"file\":");
  ctui_json_quote(&b, v->saved[0] ? v->saved : v->file);
  ctui_buf_add(&b, "}", 1);
  return ctui_buf_move(&b, out, cap);
}

int ctui_wm_shotview_press(CTUI_WM_SHOTVIEW *v, CTUI_WM_SHOT_BUTTON b,
                           char *out, size_t cap) {
  char path[4096];
  switch (b) {
  case CTUI_WM_SHOT_COPY:
    v->quit = 1;
    return copy_cmd(v, out, cap);
  case CTUI_WM_SHOT_SAVE:
    if (!v->saved[0]) {
      ctui_wm_shot_path(&v->cfg, time(NULL), path, sizeof path);
      save_to(v, path);
    }
    return 0;
  case CTUI_WM_SHOT_DELETE:
    if (v->saved[0]) {
      if (unlink(v->saved) == 0) {
        snprintf(v->status, sizeof v->status, "deleted %s", base(v->saved));
        v->saved[0] = '\0';
      } else {
        snprintf(v->status, sizeof v->status, "can't delete: %s",
                 strerror(errno));
      }
    }
    return 0;
  case CTUI_WM_SHOT_SAVE_AS:
    v->editing = 1;
    if (v->saved[0]) {
      snprintf(v->edit, sizeof v->edit, "%s", v->saved);
    } else {
      ctui_wm_shot_path(&v->cfg, time(NULL), v->edit, sizeof v->edit);
    }
    v->edit_len = strlen(v->edit);
    return 0;
  case CTUI_WM_SHOT_FOLDER: {
    /* our xdg-open (`ctui-wm open`), detached */
    char self[4096];
    ssize_t n = readlink("/proc/self/exe", self, sizeof self - 1);
    if (n > 0) {
      self[n] = '\0';
      mkdir_parents(v->cfg.dir);
      mkdir(v->cfg.dir, 0755);
      CTUI_WM_SPAWN s = {.argv =
                             (const char *[]){self, "open", v->cfg.dir, NULL},
                         .flags = CTUI_WM_SPAWN_DETACH};
      CTUI_WM_PROC p;
      ctui_wm_spawn(&s, &p);
    }
    return 0;
  }
  case CTUI_WM_SHOT_CLOSE:
  default:
    v->quit = 1;
    return 0;
  }
}

/* the path being edited: printable keys, backspace, Enter, Esc */
static int edit_key(CTUI_WM_SHOTVIEW *v, int type, uint32_t ch) {
  if (type == CTUI_KEY_ESC) {
    v->editing = 0;
  } else if (type == CTUI_KEY_ENTER) {
    v->edit[v->edit_len] = '\0';
    char path[4096];
    const char *home = getenv("HOME");
    if (v->edit[0] == '~' && home) {
      snprintf(path, sizeof path, "%s%s", home, v->edit + 1);
    } else {
      snprintf(path, sizeof path, "%s", v->edit);
    }
    const char *old = v->saved[0] && strcmp(v->saved, path) ? v->saved : NULL;
    char was[4096] = "";
    if (old) {
      snprintf(was, sizeof was, "%s", old);
    }
    if (save_to(v, path) == 0) {
      v->editing = 0;
      /* "Save as" moves an autosaved shot rather than keeping two */
      if (was[0]) {
        unlink(was);
      }
    }
  } else if (type == CTUI_KEY_CHAR && (ch == 0x7f || ch == 0x08)) {
    /* backspace: drop a whole UTF-8 character */
    while (v->edit_len > 0 &&
           ((unsigned char)v->edit[--v->edit_len] & 0xc0) == 0x80) {
    }
  } else if (type == CTUI_KEY_CHAR && ch >= 0x20) {
    char u[4];
    int n = ch < 0x80    ? (u[0] = (char)ch, 1)
            : ch < 0x800 ? (u[0] = (char)(0xc0 | ch >> 6),
                            u[1] = (char)(0x80 | (ch & 0x3f)), 2)
                         : (u[0] = (char)(0xe0 | ch >> 12),
                            u[1] = (char)(0x80 | ((ch >> 6) & 0x3f)),
                            u[2] = (char)(0x80 | (ch & 0x3f)), 3);
    if (v->edit_len + (size_t)n < sizeof v->edit - 1) {
      memcpy(v->edit + v->edit_len, u, (size_t)n);
      v->edit_len += (size_t)n;
    }
  }
  return 0;
}

int ctui_wm_shotview_key(CTUI_WM_SHOTVIEW *v, int type, uint32_t ch,
                         unsigned mods, char *out, size_t cap) {
  (void)mods;
  if (v->editing) {
    return edit_key(v, type, ch);
  }
  if (type == CTUI_KEY_ESC) {
    return ctui_wm_shotview_press(v, CTUI_WM_SHOT_CLOSE, out, cap);
  }
  if (type == CTUI_KEY_ENTER) {
    return ctui_wm_shotview_press(v, CTUI_WM_SHOT_COPY, out, cap);
  }
  if (type != CTUI_KEY_CHAR) {
    return 0;
  }
  switch (ch) {
  case 'c':
  case 3: /* ctrl+c */
    return ctui_wm_shotview_press(v, CTUI_WM_SHOT_COPY, out, cap);
  case 's':
  case 19: /* ctrl+s */
    return ctui_wm_shotview_press(v, CTUI_WM_SHOT_SAVE, out, cap);
  case 'a':
    return ctui_wm_shotview_press(v, CTUI_WM_SHOT_SAVE_AS, out, cap);
  case 'd':
    return ctui_wm_shotview_press(v, CTUI_WM_SHOT_DELETE, out, cap);
  case 'o':
    return ctui_wm_shotview_press(v, CTUI_WM_SHOT_FOLDER, out, cap);
  case 'q':
    return ctui_wm_shotview_press(v, CTUI_WM_SHOT_CLOSE, out, cap);
  default:
    return 0;
  }
}

int ctui_wm_shotview_hit(const CTUI_WM_SHOTVIEW *v, int row, int col) {
  if (v->editing || row != v->bar_row) {
    return -1;
  }
  for (int b = 0; b < CTUI_WM_SHOT_BUTTONS; b++) {
    if (col >= v->hits[b].col0 && col < v->hits[b].col1) {
      return b;
    }
  }
  return -1;
}

static void place(CTUI_WIDGET *self);

/* str in an RGB ink over the default background, cut to width ("…" if
 * it was); the columns written */
static int ink(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp, int row, int col,
               const char *str, int width, const unsigned char rgb[3]) {
  if (width <= 0) {
    return 0;
  }
  int w;
  size_t n = ctui_utf8_prefix(str, width, &w);
  int cut = str[n] != '\0';
  if (cut) {
    n = ctui_utf8_prefix(str, width - 1, &w);
  }
  int c = col;
  for (const char *p = str; p < str + n;) {
    uint32_t ch;
    int cw;
    p += ctui_utf8_cluster(p, (size_t)(str + n - p), &ch, &cw);
    ctui_widget_putc_rgb_fg(self, comp, row, c, ch, rgb[0], rgb[1], rgb[2],
                            CTUI_COLOR_DEFAULT);
    c += cw;
  }
  if (cut) {
    ctui_widget_putc_rgb_fg(self, comp, row, c++, 0x2026, rgb[0], rgb[1],
                            rgb[2], CTUI_COLOR_DEFAULT);
  }
  return c - col;
}

/* the toolbar, right to left: ✕, Folder, Save as…, Delete or Save, Copy;
 * the status on the left in what's left */
void ctui_wm_shotview_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  CTUI_WM_SHOTVIEW *v = self->widget_data;
  memset(v->hits, 0, sizeof v->hits);
  if (self->w <= 0 || self->h <= 0) {
    return;
  }
  v->bar_row = self->h - 1;
  if (v->kitty) {
    place(self);
  }
  int row = v->bar_row;
  if (v->editing) {
    int col = ink(self, comp, row, 1, "save as ", self->w, v->dim_fg) + 1;
    /* the path's end stays in view */
    v->edit[v->edit_len] = '\0';
    const char *show = v->edit;
    int room = self->w - col - 2;
    while (room > 0 && ctui_utf8_width(show) > room) {
      show++;
      while ((*show & 0xc0) == 0x80) {
        show++;
      }
    }
    col += ink(self, comp, row, col, show, room, v->fg);
    ink(self, comp, row, col, "▏", 1, v->sel_fg);
    return;
  }
  int col = self->w - 1;
  static const CTUI_WM_SHOT_BUTTON ORDER[] = {
      CTUI_WM_SHOT_CLOSE, CTUI_WM_SHOT_FOLDER, CTUI_WM_SHOT_SAVE_AS,
      CTUI_WM_SHOT_DELETE, CTUI_WM_SHOT_COPY};
  for (size_t i = 0; i < sizeof ORDER / sizeof *ORDER; i++) {
    CTUI_WM_SHOT_BUTTON b = ORDER[i];
    if (b == CTUI_WM_SHOT_DELETE && !v->saved[0]) {
      b = CTUI_WM_SHOT_SAVE;
    }
    int w = ctui_utf8_width(LABELS[b]);
    if (col - w < 1) {
      break;
    }
    col -= w;
    ink(self, comp, row, col, LABELS[b], w,
        b == CTUI_WM_SHOT_COPY ? v->sel_fg : v->fg);
    v->hits[b].col0 = col - 1;
    v->hits[b].col1 = col + w + 1;
    col -= 2;
  }
  char info[320];
  if (v->status[0]) {
    snprintf(info, sizeof info, "%s", v->status);
  } else {
    snprintf(info, sizeof info, "%d×%d", v->img_w, v->img_h);
  }
  ink(self, comp, row, 1, info, col - 1, v->dim_fg);
}

/* kitty: the capture at its own pixel size from the top-left cell (sent
 * once, placed again every frame: a resize or a clear may have dropped
 * the placement), and the strip under the toolbar's row. Written from
 * the text render: placements written before the text flush stay (a gfx
 * renderer would replace the text render, toolbar and all) */
/* one kitty command (ctui's builder: what kitty would refuse is logged,
 * not sent) */
static void gfx(CTUI_BUF *b, const CTUI_KITTY_GFX *g, const void *p, size_t n) {
  size_t cap = ctui_util_base64_len(n) + 128;
  char *out = malloc(cap);
  const char *err = NULL;
  size_t len = out ? ctui_kitty_gfx_build(g, p, n, out, cap, &err) : 0;
  if (len) {
    ctui_buf_add(b, out, len);
  } else {
    ctui_logf(E_ERR, "[CTUI_WM:SHOT] - kitty command not sent: %s\n",
              err ? err : "out of memory");
  }
  free(out);
}

/* an RGBA image as id, sent in the protocol's 4096-byte chunks */
static void send_rgba(CTUI_BUF *b, unsigned id, const unsigned char *rgba,
                      int w, int h) {
  size_t n = (size_t)w * (size_t)h * 4;
  CTUI_KITTY_GFX g = {
      .a = 't', .f = 32, .s = (uint32_t)w, .v = (uint32_t)h, .i = id, .q = 1};
  const char *err = ctui_kitty_gfx_check(&g, rgba, n);
  size_t cap = ctui_util_base64_len(n) + 1;
  char *b64 = err ? NULL : malloc(cap);
  if (b64 == NULL) {
    ctui_logf(E_ERR, "[CTUI_WM:SHOT] - frame piece not sent: %s\n",
              err ? err : "out of memory");
    return;
  }
  size_t len = ctui_util_base64_encode(rgba, n, b64, cap);
  for (size_t off = 0; off < len; off += 4096) {
    size_t chunk = len - off < 4096 ? len - off : 4096;
    CTUI_KITTY_GFX cont = {.m = off + chunk < len};
    g.m = cont.m;
    char head[128];
    size_t hn = ctui_kitty_gfx_head(off ? &cont : &g, 1, head, sizeof head);
    ctui_buf_add(b, head, hn);
    ctui_buf_add(b, b64 + off, chunk);
    ctui_buf_add(b, "\x1b\\", 2);
  }
  free(b64);
}

/* a w x h piece of the frame: `frame` px of its colour along the edge
 * `edge` faces (0 top, 1 left, 2 right, 3 bottom: shadow only), then
 * `shadow` px of a soft dark line on the capture side -- the inset */
static unsigned char *frame_piece(const CTUI_WM_SHOTVIEW *v, int w, int h,
                                  int edge, int frame, int shadow) {
  unsigned char *p = calloc((size_t)w * (size_t)h, 4);
  for (int y = 0; y < h; y++) {
    for (int x = 0; x < w; x++) {
      /* distance from the outer edge */
      int d = edge == 0 ? y : edge == 1 ? x : edge == 2 ? w - 1 - x : h - 1 - y;
      unsigned char *px = p + ((size_t)y * (size_t)w + (size_t)x) * 4;
      if (d < frame) {
        memcpy(px, v->bar, 4);
      } else if (d < frame + shadow) {
        /* darkest next to the frame, fading into the capture */
        int k = d - frame;
        px[3] = (unsigned char)(110 - 80 * k / (shadow > 1 ? shadow - 1 : 1));
      }
    }
  }
  return p;
}

/* the cell's device px: the terminal's (kitty), or the host's grid's
 * (ctui-host: no tty). 0, or -1 */
static int cell_px(int *cw, int *ch) {
  if (ctui_gfx_sunk()) {
    ctui_cell_px(cw, ch);
    return *cw > 0 && *ch > 0 ? 0 : -1;
  }
  struct winsize ws;
  if (ioctl(STDOUT_FILENO, TIOCGWINSZ, &ws) != 0 || !ws.ws_col || !ws.ws_row ||
      !ws.ws_xpixel || !ws.ws_ypixel) {
    return -1;
  }
  *cw = ws.ws_xpixel / ws.ws_col;
  *ch = ws.ws_ypixel / ws.ws_row;
  return 0;
}

/* the polaroid frame: light edges around the capture, the toolbar's row
 * its wide bottom, a soft shadow inside -- so a shot of a still screen
 * still reads as a picture lying on it. Pixel-exact: each piece is placed
 * at a cell plus a pixel offset (kitty: b's commands), or at its pixels
 * through ctui's graphics sink (ctui-host: b unused; a placement stays,
 * so only a new size sends anything). Sent once per grid size. */
static void frame(CTUI_WIDGET *self, CTUI_BUF *b) {
  CTUI_WM_SHOTVIEW *v = self->widget_data;
  int cw, ch, sunk = ctui_gfx_sunk();
  if (cell_px(&cw, &ch) != 0) {
    return;
  }
  int gw = self->w * cw, gh = (self->h - 1) * ch; /* above the toolbar */
  int t = ch / 4 > 3 ? ch / 4 : 3, sh = t / 2 > 2 ? t / 2 : 2;
  if (gw < 4 * (t + sh) || gh < 2 * (t + sh)) {
    return;
  }
  /* top, left, right, the shadow along the toolbar, and the toolbar's
   * row itself: the wide bottom (a real image the row's size -- one pixel
   * stretched gets filtered into a vignette) */
  struct {
    int x, y, w, h, edge, frame;
  } piece[5] = {{0, 0, gw, t + sh, 0, t},
                {0, t, t + sh, gh - t, 1, t},
                {gw - t - sh, t, t + sh, gh - t, 2, t},
                {t + sh, gh - sh, gw - 2 * (t + sh), sh, 3, 0},
                {0, gh, gw, ch, 3, ch}};
  int resend = v->frame_w != gw || v->frame_h != gh;
  for (int i = 0; i < 5 && sunk && resend; i++) {
    unsigned char *px = frame_piece(v, piece[i].w, piece[i].h, piece[i].edge,
                                    piece[i].frame, sh);
    if (px) {
      ctui_gfx_display_px(self->y + 1, self->x + 1, self->w, self->h,
                          piece[i].x, piece[i].y, piece[i].w, piece[i].h, px,
                          piece[i].w, piece[i].h, SHOT_FRAME_ID + (unsigned)i,
                          SHOT_BAR_Z);
    }
    free(px);
  }
  for (int i = 0; i < 5 && !sunk; i++) {
    unsigned id = SHOT_FRAME_ID + (unsigned)i;
    if (resend) {
      unsigned char *px = frame_piece(v, piece[i].w, piece[i].h, piece[i].edge,
                                      piece[i].frame, sh);
      send_rgba(b, id, px, piece[i].w, piece[i].h);
      free(px);
    }
    ctui_buf_printf(b, "\x1b[%d;%dH", self->y + 1 + piece[i].y / ch,
                    self->x + 1 + piece[i].x / cw);
    CTUI_KITTY_GFX put = {.a = 'p',
                          .i = id,
                          .p = 1,
                          .X = (uint32_t)(piece[i].x % cw),
                          .Y = (uint32_t)(piece[i].y % ch),
                          .C = 1,
                          .z = SHOT_BAR_Z,
                          .q = 1};
    gfx(b, &put, NULL, 0);
  }
  v->frame_w = gw;
  v->frame_h = gh;
}

/* ctui-host: the capture decoded and shown at its own pixel size from the
 * top-left cell through ctui's graphics sink, once (the host keeps it),
 * then the frame */
static void place_sunk(CTUI_WIDGET *self) {
  CTUI_WM_SHOTVIEW *v = self->widget_data;
  if (!v->placed) {
    unsigned char *rgba = NULL;
    int w = 0, h = 0;
    /* a capture, not an icon: the size its header said, within reason */
    long long area = (long long)v->img_w * v->img_h;
    if (area > 0 && area <= SHOT_MAX_AREA &&
        ctui_look_png_load_max(v->file, area, SHOT_MAX_FILE, &rgba, &w, &h) ==
            0) {
      ctui_gfx_display_px(self->y + 1, self->x + 1, self->w, self->h, 0, 0, w,
                          h, rgba, w, h, SHOT_IMAGE_ID, SHOT_IMAGE_Z);
    } else {
      ctui_logf(E_ERR, "[CTUI_WM:SHOT] - can't read %s\n", v->file);
    }
    free(rgba);
    v->placed = 1;
  }
  frame(self, NULL);
}

static void place(CTUI_WIDGET *self) {
  CTUI_WM_SHOTVIEW *v = self->widget_data;
  if (ctui_gfx_sunk()) {
    place_sunk(self);
    return;
  }
  CTUI_BUF b = {0};
  if (!v->placed) {
    CTUI_KITTY_GFX load = {
        .a = 't', .t = 'f', .f = 100, .i = SHOT_IMAGE_ID, .q = 1};
    gfx(&b, &load, v->file, strlen(v->file));
    v->placed = 1;
  }
  ctui_buf_printf(&b, "\x1b[%d;%dH", self->y + 1, self->x + 1);
  CTUI_KITTY_GFX put = {
      .a = 'p', .i = SHOT_IMAGE_ID, .p = 1, .C = 1, .z = SHOT_IMAGE_Z, .q = 1};
  gfx(&b, &put, NULL, 0);
  frame(self, &b);
  for (size_t off = 0; off < b.len;) {
    ssize_t w = write(STDOUT_FILENO, b.s + off, b.len - off);
    if (w <= 0 && errno != EINTR) {
      break;
    }
    off += w > 0 ? (size_t)w : 0;
  }
  free(b.s);
}

static int handle_mouse(CTUI_WIDGET *self, CTUI_EVENT *ev) {
  CTUI_WM_SHOTVIEW *v = self->widget_data;
  CTUI_MOUSE_EVENT_DATA *m = ev->event_data;
  if (ctui_widget_contains(self, m->row, m->col) &&
      ctui_wm_shotview_hit(v, m->row - self->y, m->col - self->x) >= 0) {
    ctui_pointer_shape("pointer"); /* a button */
  }
  if (m->action != CTUI_MOUSE_PRESS || m->button != 0 ||
      !ctui_widget_contains(self, m->row, m->col)) {
    return 0;
  }
  int b = ctui_wm_shotview_hit(v, m->row - self->y, m->col - self->x);
  char cmd[4400];
  if (b >= 0 &&
      ctui_wm_shotview_press(v, (CTUI_WM_SHOT_BUTTON)b, cmd, sizeof cmd)) {
    ctui_wm_hubconn_send(&v->conn, cmd);
  }
  if (v->quit) {
    ctui_app_quit();
  }
  return 1;
}

static int handle_key(CTUI_WIDGET *self, CTUI_EVENT *ev) {
  CTUI_WM_SHOTVIEW *v = self->widget_data;
  CTUI_KEYPRESS_EVENT_DATA *kp = ev->event_data;
  char cmd[4400];
  if (ctui_wm_shotview_key(v, kp->type, kp->ch, kp->mods, cmd, sizeof cmd)) {
    ctui_wm_hubconn_send(&v->conn, cmd);
  }
  if (v->quit) {
    ctui_app_quit();
  }
  return 1;
}

static int on_message(CTUI_WM_HUBCONN *conn, const CTUI_JSON *msg) {
  (void)conn;
  if (!msg || ctui_json_get(msg, "shot_close")) {
    ctui_app_quit(); /* a new shot, or the supervisor is gone */
  }
  return 0;
}

/* our window's background see-through: the grid holds whole cells only,
 * and the few pixels it leaves at the right and bottom edges would show
 * as a bar beside the capture; seen through, they show the screen (which
 * still looks like the capture). On ctui-host our surface's own setting,
 * over the link; in a kitty, its window's through remote control */
static void see_through(void) {
  if (ctui_gfx_sunk()) {
    const char *const clear[] = {"opacity=0", NULL};
    ctui_wm_panel_set(NULL, clear);
    return;
  }
  CTUI_WM_KITTY k;
  if (ctui_wm_kitty_from_env(&k) != 0 || !k.self_id) {
    return;
  }
  char match[32];
  snprintf(match, sizeof match, "id:%d", k.self_id);
  CTUI_WM_KITTY_FIELD f[] = {CTUI_WM_KF_FLOAT("opacity", 0),
                             CTUI_WM_KF_STR("match_window", match)};
  ctui_wm_kitty_send(&k, "set-background-opacity", f, 2, NULL);
}

static void setup(CTUI_WIDGET *self) {
  CTUI_WM_SHOTVIEW *v = self->widget_data;
  if (v->kitty) {
    see_through();
  }
  v->conn = (CTUI_WM_HUBCONN){
      .role = "shot", .widget = self, .on_message = on_message};
  ctui_mouse_enable(CTUI_MOUSE_TRACK_ANY); /* the hand */
  ctui_focus_enable();
  ctui_event_register("input", CTUI_MOUSE_EVENT, self, handle_mouse);
  ctui_event_register("input", CTUI_KEYPRESS_EVENT, self, handle_key);
  ctui_wm_hubconn_start(&v->conn);
  if (v->cfg.autosave) {
    char path[4096];
    ctui_wm_shot_path(&v->cfg, time(NULL), path, sizeof path);
    save_to(v, path);
  }
}

/* "#rrggbb" (or fallback's) into rgb */
static void hex(const CTUI_JSON *v, const char *fallback,
                unsigned char rgb[3]) {
  unsigned x = 0;
  if (sscanf(ctui_json_str(v, fallback), "#%6x", &x) != 1) {
    sscanf(fallback, "#%6x", &x);
  }
  rgb[0] = (unsigned char)(x >> 16);
  rgb[1] = (unsigned char)(x >> 8);
  rgb[2] = (unsigned char)x;
}

CTUI_WIDGET *ctui_wm_shotview_build(const CTUI_JSON *s,
                                    const CTUI_WM_CONFIG *cfg, char *err,
                                    size_t cap) {
  const char *file = ctui_json_str(ctui_json_get(s, "file"), "");
  CTUI_WM_SHOTVIEW *v = calloc(1, sizeof *v);
  const CTUI_JSON *sc = cfg ? cfg->screenshot : NULL;
  ctui_wm_shot_settings(sc, &v->cfg);
  snprintf(v->file, sizeof v->file, "%s", file);
  if (ctui_wm_shot_png_size(v->file, &v->img_w, &v->img_h) != 0) {
    snprintf(err, cap, "shot: %s isn't a PNG", *file ? file : "(no file)");
    free(v);
    return NULL;
  }
  /* dark text on the light frame */
  hex(ctui_json_get(sc, "fg"), "#2b2b2b", v->fg);
  hex(ctui_json_get(sc, "dim_fg"), "#6e6a64", v->dim_fg);
  hex(ctui_json_get(sc, "sel_fg"), "#1d5bd6", v->sel_fg);
  hex(ctui_json_get(sc, "frame"), "#f1efe9", v->bar);
  v->bar[3] = 255;
  v->conn.fd = -1;
  CTUI_WIDGET *w = malloc(sizeof *w);
  *w = ctui_widget_make(0, 0, 0, 0, v, ctui_wm_shotview_render, NULL);
  v->kitty = ctui_wm_zone_kitty();
  ctui_wm_after_init(w, setup);
  return w;
}
