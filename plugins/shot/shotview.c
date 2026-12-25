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
  FILE *stream = fopen(file, "rb");
  unsigned char bytes[24];
  size_t got = stream ? fread(bytes, 1, sizeof bytes, stream) : 0;

  if (stream) {
    fclose(stream);
  }

  static const unsigned char SIG[8] = {0x89, 'P',  'N',  'G',
                                       '\r', '\n', 0x1a, '\n'};
  if (got < sizeof bytes || memcmp(bytes, SIG, 8) != 0 ||
      memcmp(bytes + 12, "IHDR", 4)) {
    return -1;
  }

  *w = (int)((unsigned)bytes[16] << 24 | (unsigned)bytes[17] << 16 |
             (unsigned)bytes[18] << 8 | bytes[19]);
  *h = (int)((unsigned)bytes[20] << 24 | (unsigned)bytes[21] << 16 |
             (unsigned)bytes[22] << 8 | bytes[23]);
  return 0;
}

static void mkdir_parents(const char *path) {
  char buf[4096];
  snprintf(buf, sizeof buf, "%s", path);

  for (char *cur = buf + 1; *cur; cur++) {
    if (*cur == '/') {
      *cur = '\0';
      mkdir(buf, 0755);
      *cur = '/';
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
    int saved_errno = errno;
    fclose(in);
    errno = saved_errno;

    return -1;
  }

  char buf[65536];
  int rc = 0;

  for (;;) {
    size_t got = fread(buf, 1, sizeof buf, in);
    if (got && fwrite(buf, 1, got, out) != got) {
      rc = -1;
      break;
    }

    if (got < sizeof buf) {
      /* the end, or a read error: no read after */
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
  size_t len = home ? strlen(home) : 0;

  if (len && strncmp(path, home, len) == 0 && path[len] == '/') {
    snprintf(buf, PRETTY_CAP, "~%s", path + len);
    return buf;
  }

  return path;
}

static const char *base(const char *path) {
  const char *text = strrchr(path, '/');
  return text ? text + 1 : path;
}

static int save_to(CTUI_WM_SHOTVIEW *view, const char *path) {
  if (ctui_wm_shot_copy_file(view->file, path) != 0) {
    char pb[PRETTY_CAP];
    snprintf(view->status, sizeof view->status, "can't save %s: %s",
             pretty(path, pb), strerror(errno));
    return -1;
  }

  snprintf(view->saved, sizeof view->saved, "%s", path);
  snprintf(view->status, sizeof view->status, "saved %s", base(path));
  return 0;
}

static int copy_cmd(const CTUI_WM_SHOTVIEW *view, char *out, size_t cap) {
  CTUI_BUF buf = {0};
  ctui_buf_printf(&buf, "{\"cmd\":\"screenshot\",\"action\":\"copy\","
                        "\"file\":");
  ctui_json_quote(&buf, view->saved[0] ? view->saved : view->file);
  ctui_buf_add(&buf, "}", 1);

  return ctui_buf_move(&buf, out, cap);
}

int ctui_wm_shotview_press(CTUI_WM_SHOTVIEW *view, CTUI_WM_SHOT_BUTTON button,
                           char *out, size_t cap) {
  char path[4096];
  switch (button) {
  case CTUI_WM_SHOT_COPY:
    view->quit = 1;
    return copy_cmd(view, out, cap);
  case CTUI_WM_SHOT_SAVE:
    if (!view->saved[0]) {
      ctui_wm_shot_path(&view->cfg, time(NULL), path, sizeof path);
      save_to(view, path);
    }

    return 0;
  case CTUI_WM_SHOT_DELETE:
    if (view->saved[0]) {
      if (unlink(view->saved) == 0) {
        snprintf(view->status, sizeof view->status, "deleted %s",
                 base(view->saved));
        view->saved[0] = '\0';
      }

      else {
        snprintf(view->status, sizeof view->status, "can't delete: %s",
                 strerror(errno));
      }
    }

    return 0;
  case CTUI_WM_SHOT_SAVE_AS:
    view->editing = 1;
    if (view->saved[0]) {
      snprintf(view->edit, sizeof view->edit, "%s", view->saved);
    }

    else {
      ctui_wm_shot_path(&view->cfg, time(NULL), view->edit, sizeof view->edit);
    }

    view->edit_len = strlen(view->edit);
    return 0;
  case CTUI_WM_SHOT_FOLDER: {
    /* our xdg-open (`ctui-wm open`), detached */
    char self[4096];
    ssize_t got = readlink("/proc/self/exe", self, sizeof self - 1);

    if (got > 0) {
      self[got] = '\0';
      mkdir_parents(view->cfg.dir);
      mkdir(view->cfg.dir, 0755);
      CTUI_WM_SPAWN spawn = {
          .argv = (const char *[]){self, "open", view->cfg.dir, NULL},
          .flags = CTUI_WM_SPAWN_DETACH};
      CTUI_WM_PROC proc;
      ctui_wm_spawn(&spawn, &proc);
    }

    return 0;
  }

  case CTUI_WM_SHOT_CLOSE:
  default:
    view->quit = 1;
    return 0;
  }
}

/* the path being edited: printable keys, backspace, Enter, Esc */
static int edit_key(CTUI_WM_SHOTVIEW *view, int type, uint32_t ch) {
  if (type == CTUI_KEY_ESC) {
    view->editing = 0;
  }

  else if (type == CTUI_KEY_ENTER) {
    view->edit[view->edit_len] = '\0';
    char path[4096];
    const char *home = getenv("HOME");

    if (view->edit[0] == '~' && home) {
      snprintf(path, sizeof path, "%s%s", home, view->edit + 1);
    }

    else {
      snprintf(path, sizeof path, "%s", view->edit);
    }

    const char *old =
        view->saved[0] && strcmp(view->saved, path) ? view->saved : NULL;
    char was[4096] = "";

    if (old) {
      snprintf(was, sizeof was, "%s", old);
    }

    if (save_to(view, path) == 0) {
      view->editing = 0;
      /* "Save as" moves an autosaved shot rather than keeping two */
      if (was[0]) {
        unlink(was);
      }
    }
  }

  else if (type == CTUI_KEY_CHAR && (ch == 0x7f || ch == 0x08)) {
    /* backspace: drop a whole UTF-8 character */
    while (view->edit_len > 0 &&
           ((unsigned char)view->edit[--view->edit_len] & 0xc0) == 0x80) {
    }
  }

  else if (type == CTUI_KEY_CHAR && ch >= 0x20) {
    char url[4];
    int count = ch < 0x80    ? (url[0] = (char)ch, 1)
                : ch < 0x800 ? (url[0] = (char)(0xc0 | ch >> 6),
                                url[1] = (char)(0x80 | (ch & 0x3f)), 2)
                             : (url[0] = (char)(0xe0 | ch >> 12),
                                url[1] = (char)(0x80 | ((ch >> 6) & 0x3f)),
                                url[2] = (char)(0x80 | (ch & 0x3f)), 3);

    if (view->edit_len + (size_t)count < sizeof view->edit - 1) {
      memcpy(view->edit + view->edit_len, url, (size_t)count);
      view->edit_len += (size_t)count;
    }
  }

  return 0;
}

int ctui_wm_shotview_key(CTUI_WM_SHOTVIEW *view, int type, uint32_t ch,
                         unsigned mods, char *out, size_t cap) {
  (void)mods;
  if (view->editing) {
    return edit_key(view, type, ch);
  }

  if (type == CTUI_KEY_ESC) {
    return ctui_wm_shotview_press(view, CTUI_WM_SHOT_CLOSE, out, cap);
  }

  if (type == CTUI_KEY_ENTER) {
    return ctui_wm_shotview_press(view, CTUI_WM_SHOT_COPY, out, cap);
  }

  if (type != CTUI_KEY_CHAR) {
    return 0;
  }

  switch (ch) {
  case 'c':
  case 3: /* ctrl+c */
    return ctui_wm_shotview_press(view, CTUI_WM_SHOT_COPY, out, cap);
  case 's':
  case 19: /* ctrl+s */
    return ctui_wm_shotview_press(view, CTUI_WM_SHOT_SAVE, out, cap);
  case 'a':
    return ctui_wm_shotview_press(view, CTUI_WM_SHOT_SAVE_AS, out, cap);
  case 'd':
    return ctui_wm_shotview_press(view, CTUI_WM_SHOT_DELETE, out, cap);
  case 'o':
    return ctui_wm_shotview_press(view, CTUI_WM_SHOT_FOLDER, out, cap);
  case 'q':
    return ctui_wm_shotview_press(view, CTUI_WM_SHOT_CLOSE, out, cap);
  default:
    return 0;
  }
}

int ctui_wm_shotview_hit(const CTUI_WM_SHOTVIEW *view, int row, int col) {
  if (view->editing || row != view->bar_row) {
    return -1;
  }

  for (int button = 0; button < CTUI_WM_SHOT_BUTTONS; button++) {
    if (col >= view->hits[button].col0 && col < view->hits[button].col1) {
      return button;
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
  size_t len = ctui_utf8_prefix(str, width, &w);
  int cut = str[len] != '\0';

  if (cut) {
    len = ctui_utf8_prefix(str, width - 1, &w);
  }

  int col_at = col;
  for (const char *cur = str; cur < str + len;) {
    uint32_t cell_h;
    int cell_w;
    cur += ctui_utf8_cluster(cur, (size_t)(str + len - cur), &cell_h, &cell_w);
    ctui_widget_putc_rgb_fg(self, comp, row, col_at, cell_h, rgb[0], rgb[1],
                            rgb[2], CTUI_COLOR_DEFAULT);
    col_at += cell_w;
  }

  if (cut) {
    ctui_widget_putc_rgb_fg(self, comp, row, col_at++, 0x2026, rgb[0], rgb[1],
                            rgb[2], CTUI_COLOR_DEFAULT);
  }

  return col_at - col;
}

/* the toolbar, right to left: ✕, Folder, Save as…, Delete or Save, Copy;
 * the status on the left in what's left */
void ctui_wm_shotview_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  CTUI_WM_SHOTVIEW *view = self->widget_data;
  memset(view->hits, 0, sizeof view->hits);

  if (self->w <= 0 || self->h <= 0) {
    return;
  }

  view->bar_row = self->h - 1;
  if (view->kitty) {
    place(self);
  }

  int row = view->bar_row;
  if (view->editing) {
    int col = ink(self, comp, row, 1, "save as ", self->w, view->dim_fg) + 1;
    /* the path's end stays in view */
    view->edit[view->edit_len] = '\0';
    const char *show = view->edit;
    int room = self->w - col - 2;

    while (room > 0 && ctui_utf8_width(show) > room) {
      show++;
      while ((*show & 0xc0) == 0x80) {
        show++;
      }
    }

    col += ink(self, comp, row, col, show, room, view->fg);
    ink(self, comp, row, col, "▏", 1, view->sel_fg);
    return;
  }

  int col = self->w - 1;
  static const CTUI_WM_SHOT_BUTTON ORDER[] = {
      CTUI_WM_SHOT_CLOSE, CTUI_WM_SHOT_FOLDER, CTUI_WM_SHOT_SAVE_AS,
      CTUI_WM_SHOT_DELETE, CTUI_WM_SHOT_COPY};

  for (size_t i = 0; i < sizeof ORDER / sizeof *ORDER; i++) {
    CTUI_WM_SHOT_BUTTON button = ORDER[i];
    if (button == CTUI_WM_SHOT_DELETE && !view->saved[0]) {
      button = CTUI_WM_SHOT_SAVE;
    }

    int w = ctui_utf8_width(LABELS[button]);
    if (col - w < 1) {
      break;
    }

    col -= w;
    ink(self, comp, row, col, LABELS[button], w,
        button == CTUI_WM_SHOT_COPY ? view->sel_fg : view->fg);
    view->hits[button].col0 = col - 1;
    view->hits[button].col1 = col + w + 1;
    col -= 2;
  }

  char info[320];
  if (view->status[0]) {
    snprintf(info, sizeof info, "%s", view->status);
  }

  else {
    snprintf(info, sizeof info, "%d×%d", view->img_w, view->img_h);
  }

  ink(self, comp, row, 1, info, col - 1, view->dim_fg);
}

/* kitty: the capture at its own pixel size from the top-left cell (sent
 * once, placed again every frame: a resize or a clear may have dropped
 * the placement), and the strip under the toolbar's row. Written from
 * the text render: placements written before the text flush stay (a gfx
 * renderer would replace the text render, toolbar and all) */
/* one kitty command (ctui's builder: what kitty would refuse is logged,
 * not sent) */
static void gfx(CTUI_BUF *buf, const CTUI_KITTY_GFX *kitty_gfx, const void *ptr,
                size_t text_len) {
  size_t cap = ctui_util_base64_len(text_len) + 128;
  char *out = malloc(cap);
  const char *err = NULL;
  size_t len =
      out ? ctui_kitty_gfx_build(kitty_gfx, ptr, text_len, out, cap, &err) : 0;

  if (len) {
    ctui_buf_add(buf, out, len);
  }

  else {
    ctui_logf(E_ERR, "[CTUI_WM:SHOT] - kitty command not sent: %s\n",
              err ? err : "out of memory");
  }

  free(out);
}

/* an RGBA image as id, sent in the protocol's 4096-byte chunks */
static void send_rgba(CTUI_BUF *buf, unsigned id, const unsigned char *rgba,
                      int w, int h) {
  size_t size = (size_t)w * (size_t)h * 4;
  CTUI_KITTY_GFX kitty_gfx = {
      .a = 't', .f = 32, .s = (uint32_t)w, .v = (uint32_t)h, .i = id, .q = 1};
  const char *err = ctui_kitty_gfx_check(&kitty_gfx, rgba, size);
  size_t cap = ctui_util_base64_len(size) + 1;
  char *b64 = err ? NULL : malloc(cap);

  if (b64 == NULL) {
    ctui_logf(E_ERR, "[CTUI_WM:SHOT] - frame piece not sent: %s\n",
              err ? err : "out of memory");
    return;
  }

  size_t len = ctui_util_base64_encode(rgba, size, b64, cap);
  for (size_t off = 0; off < len; off += 4096) {
    size_t chunk = len - off < 4096 ? len - off : 4096;
    CTUI_KITTY_GFX cont = {.m = off + chunk < len};
    kitty_gfx.m = cont.m;
    char head[128];
    size_t head_len =
        ctui_kitty_gfx_head(off ? &cont : &kitty_gfx, 1, head, sizeof head);

    ctui_buf_add(buf, head, head_len);
    ctui_buf_add(buf, b64 + off, chunk);
    ctui_buf_add(buf, "\x1b\\", 2);
  }

  free(b64);
}

/* a w x h piece of the frame: `frame` px of its colour along the edge
 * `edge` faces (0 top, 1 left, 2 right, 3 bottom: shadow only), then
 * `shadow` px of a soft dark line on the capture side -- the inset */
static unsigned char *frame_piece(const CTUI_WM_SHOTVIEW *view, int w, int h,
                                  int edge, int frame, int shadow) {
  unsigned char *buf = calloc((size_t)w * (size_t)h, 4);
  for (int y = 0; y < h; y++) {
    for (int x = 0; x < w; x++) {
      /* distance from the outer edge */
      int depth = edge == 0   ? y
                  : edge == 1 ? x
                  : edge == 2 ? w - 1 - x
                              : h - 1 - y;
      unsigned char *px = buf + ((size_t)y * (size_t)w + (size_t)x) * 4;

      if (depth < frame) {
        memcpy(px, view->bar, 4);
      }

      else if (depth < frame + shadow) {
        /* darkest next to the frame, fading into the capture */
        int inner_depth = depth - frame;
        px[3] = (unsigned char)(110 - 80 * inner_depth /
                                          (shadow > 1 ? shadow - 1 : 1));
      }
    }
  }

  return buf;
}

/* the cell's device px: the terminal's (kitty), or the host's grid's
 * (ctui-host: no tty). 0, or -1 */
static int cell_px(int *cell_w, int *cell_h) {
  if (ctui_gfx_sunk()) {
    ctui_cell_px(cell_w, cell_h);
    return *cell_w > 0 && *cell_h > 0 ? 0 : -1;
  }

  struct winsize size;
  if (ioctl(STDOUT_FILENO, TIOCGWINSZ, &size) != 0 || !size.ws_col ||
      !size.ws_row || !size.ws_xpixel || !size.ws_ypixel) {
    return -1;
  }

  *cell_w = size.ws_xpixel / size.ws_col;
  *cell_h = size.ws_ypixel / size.ws_row;
  return 0;
}

/* the polaroid frame: light edges around the capture, the toolbar's row
 * its wide bottom, a soft shadow inside -- so a shot of a still screen
 * still reads as a picture lying on it. Pixel-exact: each piece is placed
 * at a cell plus a pixel offset (kitty: b's commands), or at its pixels
 * through ctui's graphics sink (ctui-host: b unused; a placement stays,
 * so only a new size sends anything). Sent once per grid size. */
static void frame(CTUI_WIDGET *self, CTUI_BUF *buf) {
  CTUI_WM_SHOTVIEW *view = self->widget_data;
  int cell_w;
  int cell_h;
  int sunk = ctui_gfx_sunk();

  if (cell_px(&cell_w, &cell_h) != 0) {
    return;
  }

  /* above the toolbar */
  int gw = self->w * cell_w;
  int gh = (self->h - 1) * cell_h;
  int thickness = cell_h / 4 > 3 ? cell_h / 4 : 3;
  int shown_h = thickness / 2 > 2 ? thickness / 2 : 2;

  if (gw < 4 * (thickness + shown_h) || gh < 2 * (thickness + shown_h)) {
    return;
  }

  /* top, left, right, the shadow along the toolbar, and the toolbar's
   * row itself: the wide bottom (a real image the row's size -- one pixel
   * stretched gets filtered into a vignette) */
  struct {
    int x, y, w, h, edge, frame;
  } piece[5] = {
      {0, 0, gw, thickness + shown_h, 0, thickness},
      {0, thickness, thickness + shown_h, gh - thickness, 1, thickness},
      {gw - thickness - shown_h, thickness, thickness + shown_h, gh - thickness,
       2, thickness},
      {thickness + shown_h, gh - shown_h, gw - 2 * (thickness + shown_h),
       shown_h, 3, 0},
      {0, gh, gw, cell_h, 3, cell_h}};
  int resend = view->frame_w != gw || view->frame_h != gh;

  for (int i = 0; i < 5 && sunk && resend; i++) {
    unsigned char *px = frame_piece(view, piece[i].w, piece[i].h, piece[i].edge,
                                    piece[i].frame, shown_h);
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
      unsigned char *px = frame_piece(view, piece[i].w, piece[i].h,
                                      piece[i].edge, piece[i].frame, shown_h);
      send_rgba(buf, id, px, piece[i].w, piece[i].h);
      free(px);
    }

    ctui_buf_printf(buf, "\x1b[%d;%dH", self->y + 1 + piece[i].y / cell_h,
                    self->x + 1 + piece[i].x / cell_w);
    CTUI_KITTY_GFX put = {.a = 'p',
                          .i = id,
                          .p = 1,
                          .X = (uint32_t)(piece[i].x % cell_w),
                          .Y = (uint32_t)(piece[i].y % cell_h),
                          .C = 1,
                          .z = SHOT_BAR_Z,
                          .q = 1};

    gfx(buf, &put, NULL, 0);
  }

  view->frame_w = gw;
  view->frame_h = gh;
}

/* ctui-host: the capture decoded and shown at its own pixel size from the
 * top-left cell through ctui's graphics sink, once (the host keeps it),
 * then the frame */
static void place_sunk(CTUI_WIDGET *self) {
  CTUI_WM_SHOTVIEW *view = self->widget_data;
  if (!view->placed) {
    unsigned char *rgba = NULL;
    int w = 0;
    int h = 0;
    /* a capture, not an icon: the size its header said, within reason */
    long long area = (long long)view->img_w * view->img_h;

    if (area > 0 && area <= SHOT_MAX_AREA &&
        ctui_look_png_load_max(view->file, area, SHOT_MAX_FILE, &rgba, &w,
                               &h) == 0) {
      ctui_gfx_display_px(self->y + 1, self->x + 1, self->w, self->h, 0, 0, w,
                          h, rgba, w, h, SHOT_IMAGE_ID, SHOT_IMAGE_Z);
    }

    else {
      ctui_logf(E_ERR, "[CTUI_WM:SHOT] - can't read %s\n", view->file);
    }

    free(rgba);
    view->placed = 1;
  }

  frame(self, NULL);
}

static void place(CTUI_WIDGET *self) {
  CTUI_WM_SHOTVIEW *view = self->widget_data;
  if (ctui_gfx_sunk()) {
    place_sunk(self);
    return;
  }

  CTUI_BUF buf = {0};
  if (!view->placed) {
    CTUI_KITTY_GFX load = {
        .a = 't', .t = 'f', .f = 100, .i = SHOT_IMAGE_ID, .q = 1};
    gfx(&buf, &load, view->file, strlen(view->file));
    view->placed = 1;
  }

  ctui_buf_printf(&buf, "\x1b[%d;%dH", self->y + 1, self->x + 1);
  CTUI_KITTY_GFX put = {
      .a = 'p', .i = SHOT_IMAGE_ID, .p = 1, .C = 1, .z = SHOT_IMAGE_Z, .q = 1};

  gfx(&buf, &put, NULL, 0);
  frame(self, &buf);

  for (size_t off = 0; off < buf.len;) {
    ssize_t w = write(STDOUT_FILENO, buf.s + off, buf.len - off);
    if (w <= 0 && errno != EINTR) {
      break;
    }

    off += w > 0 ? (size_t)w : 0;
  }

  free(buf.s);
}

static int handle_mouse(CTUI_WIDGET *self, CTUI_EVENT *event) {
  CTUI_WM_SHOTVIEW *view = self->widget_data;
  CTUI_MOUSE_EVENT_DATA *mouse = event->event_data;

  if (ctui_widget_contains(self, mouse->row, mouse->col) &&
      ctui_wm_shotview_hit(view, mouse->row - self->y, mouse->col - self->x) >=
          0) {
    ctui_pointer_shape("pointer"); /* a button */
  }

  if (mouse->action != CTUI_MOUSE_PRESS || mouse->button != 0 ||
      !ctui_widget_contains(self, mouse->row, mouse->col)) {
    return 0;
  }

  int button =
      ctui_wm_shotview_hit(view, mouse->row - self->y, mouse->col - self->x);
  char cmd[4400];

  if (button >= 0 && ctui_wm_shotview_press(view, (CTUI_WM_SHOT_BUTTON)button,
                                            cmd, sizeof cmd)) {
    ctui_wm_hubconn_send(&view->conn, cmd);
  }

  if (view->quit) {
    ctui_app_quit();
  }

  return 1;
}

static int handle_key(CTUI_WIDGET *self, CTUI_EVENT *event) {
  CTUI_WM_SHOTVIEW *view = self->widget_data;
  CTUI_KEYPRESS_EVENT_DATA *keypress = event->event_data;
  char cmd[4400];

  if (ctui_wm_shotview_key(view, keypress->type, keypress->ch, keypress->mods,
                           cmd, sizeof cmd)) {
    ctui_wm_hubconn_send(&view->conn, cmd);
  }

  if (view->quit) {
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

  CTUI_WM_KITTY kitty;
  if (ctui_wm_kitty_from_env(&kitty) != 0 || !kitty.self_id) {
    return;
  }

  char match[32];
  snprintf(match, sizeof match, "id:%d", kitty.self_id);
  CTUI_WM_KITTY_FIELD fields[] = {CTUI_WM_KF_FLOAT("opacity", 0),
                                  CTUI_WM_KF_STR("match_window", match)};

  ctui_wm_kitty_send(&kitty, "set-background-opacity", fields, 2, NULL);
}

static void setup(CTUI_WIDGET *self) {
  CTUI_WM_SHOTVIEW *view = self->widget_data;
  if (view->kitty) {
    see_through();
  }

  view->conn = (CTUI_WM_HUBCONN){
      .role = "shot", .widget = self, .on_message = on_message};
  ctui_mouse_enable(CTUI_MOUSE_TRACK_ANY); /* the hand */
  ctui_focus_enable();
  ctui_event_register("input", CTUI_MOUSE_EVENT, self, handle_mouse);
  ctui_event_register("input", CTUI_KEYPRESS_EVENT, self, handle_key);
  ctui_wm_hubconn_start(&view->conn);

  if (view->cfg.autosave) {
    char path[4096];
    ctui_wm_shot_path(&view->cfg, time(NULL), path, sizeof path);
    save_to(view, path);
  }
}

/* "#rrggbb" (or fallback's) into rgb */
static void hex(const CTUI_JSON *value, const char *fallback,
                unsigned char rgb[3]) {
  unsigned x = 0;
  if (sscanf(ctui_json_str(value, fallback), "#%6x", &x) != 1) {
    sscanf(fallback, "#%6x", &x);
  }

  rgb[0] = (unsigned char)(x >> 16);
  rgb[1] = (unsigned char)(x >> 8);
  rgb[2] = (unsigned char)x;
}

CTUI_WIDGET *ctui_wm_shotview_build(const CTUI_JSON *section,
                                    const CTUI_WM_CONFIG *config, char *err,
                                    size_t cap) {
  const char *file = ctui_json_str(ctui_json_get(section, "file"), "");
  CTUI_WM_SHOTVIEW *view = calloc(1, sizeof *view);
  const CTUI_JSON *screen = config ? config->screenshot : NULL;

  ctui_wm_shot_settings(screen, &view->cfg);
  snprintf(view->file, sizeof view->file, "%s", file);

  if (ctui_wm_shot_png_size(view->file, &view->img_w, &view->img_h) != 0) {
    snprintf(err, cap, "shot: %s isn't a PNG", *file ? file : "(no file)");
    free(view);
    return NULL;
  }

  /* dark text on the light frame */
  hex(ctui_json_get(screen, "fg"), "#2b2b2b", view->fg);
  hex(ctui_json_get(screen, "dim_fg"), "#6e6a64", view->dim_fg);
  hex(ctui_json_get(screen, "sel_fg"), "#1d5bd6", view->sel_fg);
  hex(ctui_json_get(screen, "frame"), "#f1efe9", view->bar);
  view->bar[3] = 255;
  view->conn.fd = -1;
  CTUI_WIDGET *widget = malloc(sizeof *widget);

  *widget = ctui_widget_make(0, 0, 0, 0, view, ctui_wm_shotview_render, NULL);
  view->kitty = ctui_wm_zone_kitty();
  ctui_wm_after_init(widget, setup);

  return widget;
}
