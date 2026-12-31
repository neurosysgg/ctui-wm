#define _GNU_SOURCE
#include "vt.h"
#include "osc22.h"
#include "osc72.h"

#include "look/png.h"
#include "look/wire.h"

#include <ghostty/vt.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

struct CTUI_WM_TERM_VT {
  GhosttyTerminal t;
  GhosttyRenderState rs;
  GhosttyRenderStateRowIterator it;
  GhosttyRenderStateRowCells cells;
  GhosttyKeyEncoder keys;
  GhosttyKeyEvent key;
  GhosttyMouseEncoder mouse;
  GhosttyMouseEvent mev;
  CTUI_WM_TERM_VT_HOOKS hooks;
  int rows, cols, cw, ch;
  int mouse_held; /* a button down: motion is a drag */
  /* a fine scroll's rests (CTUI_MOUSE_SCROLL): short of a history line,
   * short of a program's wheel click */
  int scroll_acc, wheel_acc;
  GhosttyColorRgb fg, bg; /* the defaults, for inverse and lone colours */
  /* rows + 1 rows: the screen, then the row below it while the view is
   * scrolled back (libghostty's overscan; below 0: none, blank) */
  CTUI_CELL *grid;
  int below;
  unsigned char *marks; /* CTUI_WM_TERM_MARK_* a cell, over the grid */
  int redraw;           /* every row again (a resize, the marks moved) */
  int held;             /* the program holds its output (mode 2026) */
  uint64_t held_since;  /* ms */
  GhosttySelectionGesture gesture;
  GhosttySelectionGestureEvent gev[3]; /* press, drag, release */
  GhosttySearch search;                /* a find bar's, NULL closed */
  GhosttyRenderStateImageIterator imgs;
  uint64_t place_gen;       /* the placements' generation last listed */
  int images_dirty;         /* a resize, a scroll: list them again */
  long frame_due;           /* ms to an animation's next frame, -1 none */
  CTUI_WM_TERM_OSC22 osc22; /* how far into an OSC 22 the stream is */
  CTUI_WM_TERM_OSC72 osc72; /* an OSC 72 being taken out */
  CTUI_WM_TERM_OSC72 told;  /* a drawn control being taken out */
  CTUI_LOOK look;           /* what they're painted in */
  int has_look;
  uint64_t paint_since; /* ms: the budget's start, the pixels since */
  size_t painted;
};

/* the kitty graphics protocol's PNGs, decoded by ctui's reader into the
 * library's buffer (it frees it) */
static bool decode_png(void *ctx, const GhosttyAllocator *allocator,
                       const uint8_t *data, size_t len, GhosttySysImage *out) {
  (void)ctx;
  unsigned char *rgba = NULL;
  int w = 0;
  int h = 0;

  if (ctui_look_png_decode(data, len, &rgba, &w, &h) != 0) {
    ctui_logf(E_WRN, "[CTUI_WM:TERM] - a PNG picture didn't decode\n");
    return false;
  }

  size_t size = (size_t)w * (size_t)h * 4u;
  uint8_t *buf = ghostty_alloc(allocator, size);

  if (buf) {
    memcpy(buf, rgba, size);
    *out = (GhosttySysImage){.width = (uint32_t)w,
                             .height = (uint32_t)h,
                             .data = buf,
                             .data_len = size};
  }

  free(rgba);
  return buf != NULL;
}

static uint64_t now_ms(void) {
  struct timespec now;
  clock_gettime(CLOCK_MONOTONIC, &now);
  return (uint64_t)now.tv_sec * 1000u + (uint64_t)now.tv_nsec / 1000000u;
}

static void on_hold(GhosttyTerminal terminal, void *ctx, bool held) {
  (void)terminal;
  CTUI_WM_TERM_VT *vt = ctx;

  vt->held = held;
  vt->held_since = held ? now_ms() : 0;
}

static void on_reply(GhosttyTerminal terminal, void *ctx, const uint8_t *data,
                     size_t len) {
  (void)terminal;
  CTUI_WM_TERM_VT *vt = ctx;

  if (vt->hooks.reply) {
    vt->hooks.reply(vt->hooks.ctx, data, len);
  }
}

static void on_title(GhosttyTerminal terminal, void *ctx) {
  CTUI_WM_TERM_VT *vt = ctx;
  GhosttyString title_str = {0};

  if (!vt->hooks.title ||
      ghostty_terminal_get(terminal, GHOSTTY_TERMINAL_DATA_TITLE, &title_str) !=
          GHOSTTY_SUCCESS) {
    return;
  }

  char buf[256];
  size_t size = title_str.len < sizeof buf - 1 ? title_str.len : sizeof buf - 1;

  memcpy(buf, title_str.ptr, size);
  buf[size] = '\0';
  vt->hooks.title(vt->hooks.ctx, buf);
}

/* a program's clipboard write: the standard clipboard's, as one set of
 * representations (the selection and primary ones aren't served) */
static void on_clip(GhosttyTerminal terminal, void *ctx,
                    const GhosttyClipboardWrite *w) {
  (void)terminal;
  CTUI_WM_TERM_VT *vt = ctx;
  GhosttyClipboardWriteReply reply_out =
      GHOSTTY_INIT_SIZED(GhosttyClipboardWriteReply);
  reply_out.result = GHOSTTY_CLIPBOARD_WRITE_RESULT_UNSUPPORTED;
  CTUI_WM_TERM_VT_CLIP items[8];
  int count = 0;
  char *mimes = NULL; /* the MIME names NUL-ended, side by side */

  if (vt->hooks.clip && w->location == GHOSTTY_CLIPBOARD_LOCATION_STANDARD &&
      w->contents_len <= 8) {
    size_t total = 0;
    for (size_t i = 0; i < w->contents_len; i++) {
      total += w->contents[i].mime.len + 1;
    }

    mimes = malloc(total ? total : 1);
    for (size_t i = 0, at = 0; mimes && i < w->contents_len; i++) {
      const GhosttyClipboardContent *content = &w->contents[i];
      memcpy(mimes + at, content->mime.ptr, content->mime.len);
      mimes[at + content->mime.len] = '\0';
      items[count++] = (CTUI_WM_TERM_VT_CLIP){
          mimes + at, (const char *)content->data.ptr, content->data.len};
      at += content->mime.len + 1;
    }

    if (mimes) {
      reply_out.result = vt->hooks.clip(vt->hooks.ctx, items, count) == 0
                             ? GHOSTTY_CLIPBOARD_WRITE_RESULT_SUCCESS
                             : GHOSTTY_CLIPBOARD_WRITE_RESULT_IO_ERROR;
    }
  }

  free(mimes);
  w->reply(w, &reply_out);
}

static GhosttyColorRgb rgb_of(uint32_t packed_rgb) {
  return (GhosttyColorRgb){(uint8_t)(packed_rgb >> 16),
                           (uint8_t)(packed_rgb >> 8), (uint8_t)packed_rgb};
}

static void set_palette(CTUI_WM_TERM_VT *vt, const uint32_t *pal) {
  GhosttyColorRgb palette[256];
  if (ghostty_terminal_get(vt->t, GHOSTTY_TERMINAL_DATA_COLOR_PALETTE_DEFAULT,
                           palette) == GHOSTTY_SUCCESS) {
    for (int i = 0; i < 16; i++) {
      palette[i] = rgb_of(pal[i]);
    }

    ghostty_terminal_set(vt->t, GHOSTTY_TERMINAL_OPT_COLOR_PALETTE, palette);
  }

  GhosttyColorRgb fg = rgb_of(pal[16]);
  GhosttyColorRgb bg = rgb_of(pal[17]);

  ghostty_terminal_set(vt->t, GHOSTTY_TERMINAL_OPT_COLOR_FOREGROUND, &fg);
  ghostty_terminal_set(vt->t, GHOSTTY_TERMINAL_OPT_COLOR_BACKGROUND, &bg);
}

static int alloc_grid(CTUI_WM_TERM_VT *vt, int rows, int cols) {
  size_t len = (size_t)(rows + 1) * (size_t)cols;
  CTUI_CELL *cell = calloc(len, sizeof *cell);

  if (!cell) {
    return -1;
  }

  for (size_t i = 0; i < len; i++) {
    cell[i].ch = ' ';
  }

  unsigned char *buf = calloc(len, 1);
  if (!buf) {
    free(cell);
    return -1;
  }

  free(vt->grid);
  free(vt->marks);
  vt->grid = cell;
  vt->marks = buf;
  vt->rows = rows;
  vt->cols = cols;
  vt->below = 0;
  vt->redraw = 1;

  return 0;
}

CTUI_WM_TERM_VT *ctui_wm_term_vt_new(int rows, int cols, size_t scrollback,
                                     const uint32_t *pal,
                                     const CTUI_WM_TERM_VT_HOOKS *hooks) {
  CTUI_WM_TERM_VT *vt = calloc(1, sizeof *vt);
  if (!vt || rows < 1 || cols < 1 ||
      ghostty_terminal_new(NULL, &vt->t, (uint16_t)cols, (uint16_t)rows) !=
          GHOSTTY_SUCCESS) {
    ctui_logf(E_WRN, "[CTUI_WM:TERM] - can't make a %dx%d terminal\n", cols,
              rows);
    free(vt);
    return NULL;
  }

  if (hooks) {
    vt->hooks = *hooks;
  }

  static int png_set;
  if (!png_set) {
    png_set = 1;
    ghostty_sys_set(GHOSTTY_SYS_OPT_DECODE_PNG, (const void *)decode_png);
  }

  /* pictures by every medium kitty takes: a file, a temporary file, shared
   * memory (ctui's own apps send theirs that way) */
  bool yes = true;
  ghostty_terminal_set(vt->t, GHOSTTY_TERMINAL_OPT_KITTY_IMAGE_MEDIUM_FILE,
                       &yes);
  ghostty_terminal_set(
      vt->t, GHOSTTY_TERMINAL_OPT_KITTY_IMAGE_MEDIUM_SHARED_MEM, &yes);
  const char *tmp = getenv("TMPDIR");
  tmp = tmp && *tmp ? tmp : "/tmp";
  GhosttyString tdir = {.ptr = (const uint8_t *)tmp, .len = strlen(tmp)};
  ghostty_terminal_set(vt->t, GHOSTTY_TERMINAL_OPT_KITTY_IMAGE_MEDIUM_TEMP_FILE,
                       &tdir);
  /* grapheme clustering (mode 2027) on, as Ghostty's own default: an
   * emoji sequence (👍🏽, 🇩🇪, a ZWJ family, ❤️) one cell's cluster at
   * its width, which ctui-host draws whole; a program can still turn it
   * off, and a reset brings it back */
  GhosttyTerminalModeConfig grapheme_mode = {
      .mode = GHOSTTY_MODE_GRAPHEME_CLUSTER, .value = true};
  ghostty_terminal_set(vt->t, GHOSTTY_TERMINAL_OPT_MODE_DEFAULT,
                       &grapheme_mode);
  uint64_t limit = CTUI_WM_TERM_IMAGE_BYTES;

  ghostty_terminal_set(vt->t, GHOSTTY_TERMINAL_OPT_KITTY_IMAGE_STORAGE_LIMIT,
                       &limit);
  vt->frame_due = -1;
  size_t unl = SIZE_MAX;

  ghostty_terminal_set(vt->t, GHOSTTY_TERMINAL_OPT_SCROLLBACK_MAX_BYTES, &unl);
  ghostty_terminal_set(vt->t, GHOSTTY_TERMINAL_OPT_SCROLLBACK_MAX_LINES,
                       &scrollback);
  ghostty_terminal_set(vt->t, GHOSTTY_TERMINAL_OPT_USERDATA, vt);
  ghostty_terminal_set(vt->t, GHOSTTY_TERMINAL_OPT_WRITE_PTY,
                       (const void *)on_reply);
  ghostty_terminal_set(vt->t, GHOSTTY_TERMINAL_OPT_TITLE_CHANGED,
                       (const void *)on_title);
  ghostty_terminal_set(vt->t, GHOSTTY_TERMINAL_OPT_RENDER_HOLD,
                       (const void *)on_hold);

  if (vt->hooks.clip) {
    ghostty_terminal_set(vt->t, GHOSTTY_TERMINAL_OPT_CLIPBOARD_WRITE,
                         (const void *)on_clip);
  }

  /* blinking until a program says otherwise, as in kitty: CSI 0 q's
   * default, and the start's (a reset to it) */
  bool blink = true;
  ghostty_terminal_set(vt->t, GHOSTTY_TERMINAL_OPT_DEFAULT_CURSOR_BLINK,
                       &blink);
  ghostty_terminal_vt_write(vt->t, (const uint8_t *)"\x1b[0 q", 5);

  if (pal) {
    set_palette(vt, pal);
  }

  ghostty_terminal_get(vt->t, GHOSTTY_TERMINAL_DATA_COLOR_FOREGROUND, &vt->fg);
  ghostty_terminal_get(vt->t, GHOSTTY_TERMINAL_DATA_COLOR_BACKGROUND, &vt->bg);

  if (ghostty_render_state_new(NULL, &vt->rs) != GHOSTTY_SUCCESS ||
      ghostty_render_state_row_iterator_new(NULL, &vt->it) != GHOSTTY_SUCCESS ||
      ghostty_render_state_row_cells_new(NULL, &vt->cells) != GHOSTTY_SUCCESS ||
      ghostty_render_state_image_iterator_new(NULL, &vt->imgs) !=
          GHOSTTY_SUCCESS ||
      ghostty_key_encoder_new(NULL, &vt->keys) != GHOSTTY_SUCCESS ||
      ghostty_key_event_new(NULL, &vt->key) != GHOSTTY_SUCCESS ||
      ghostty_mouse_encoder_new(NULL, &vt->mouse) != GHOSTTY_SUCCESS ||
      ghostty_mouse_event_new(NULL, &vt->mev) != GHOSTTY_SUCCESS ||
      ghostty_selection_gesture_new(NULL, &vt->gesture) != GHOSTTY_SUCCESS ||
      ghostty_selection_gesture_event_new(
          NULL, &vt->gev[0], GHOSTTY_SELECTION_GESTURE_EVENT_TYPE_PRESS) !=
          GHOSTTY_SUCCESS ||
      ghostty_selection_gesture_event_new(
          NULL, &vt->gev[1], GHOSTTY_SELECTION_GESTURE_EVENT_TYPE_DRAG) !=
          GHOSTTY_SUCCESS ||
      ghostty_selection_gesture_event_new(
          NULL, &vt->gev[2], GHOSTTY_SELECTION_GESTURE_EVENT_TYPE_RELEASE) !=
          GHOSTTY_SUCCESS ||
      alloc_grid(vt, rows, cols) != 0) {
    ctui_logf(E_WRN, "[CTUI_WM:TERM] - out of memory for a terminal\n");
    ctui_wm_term_vt_free(vt);
    return NULL;
  }

  /* the row below the screen too, for a view drawn between rows (the
   * glide: termglide.h) */
  GhosttyRenderStateOverscan over = {.above = 0, .below = 1};
  ghostty_render_state_set(vt->rs, GHOSTTY_RENDER_STATE_OPT_OVERSCAN, &over);
  /* a double / triple click: within half a second and a few pixels */
  uint64_t interval = CTUI_WM_TERM_CLICK_MS * 1000000ull;
  double dist = 6.0;

  ghostty_selection_gesture_event_set(
      vt->gev[0], GHOSTTY_SELECTION_GESTURE_EVENT_OPT_REPEAT_INTERVAL_NS,
      &interval);
  ghostty_selection_gesture_event_set(
      vt->gev[0], GHOSTTY_SELECTION_GESTURE_EVENT_OPT_REPEAT_DISTANCE, &dist);
  ctui_logf(E_INF, "[CTUI_WM:TERM] - a %dx%d terminal, %zu lines kept\n", cols,
            rows, scrollback);

  return vt;
}

void ctui_wm_term_vt_free(CTUI_WM_TERM_VT *vt) {
  if (!vt) {
    return;
  }

  ghostty_search_free(vt->search);
  for (int i = 0; i < 3; i++) {
    ghostty_selection_gesture_event_free(vt->gev[i]);
  }

  if (vt->gesture) {
    ghostty_selection_gesture_free(vt->gesture, vt->t);
  }

  ghostty_mouse_event_free(vt->mev);
  ghostty_mouse_encoder_free(vt->mouse);
  ghostty_key_event_free(vt->key);
  ghostty_key_encoder_free(vt->keys);
  ghostty_render_state_row_cells_free(vt->cells);

  if (vt->imgs) {
    ghostty_render_state_image_iterator_free(vt->imgs);
  }

  ghostty_render_state_row_iterator_free(vt->it);
  ghostty_render_state_free(vt->rs);
  ghostty_terminal_free(vt->t);
  free(vt->grid);
  free(vt->marks);
  free(vt);
}

/* the filtered stream into the terminal */
static void vt_write(void *ctx, const uint8_t *bytes, size_t len) {
  if (len) {
    ghostty_terminal_vt_write(((CTUI_WM_TERM_VT *)ctx)->t, bytes, len);
  }
}

/* the rest of the stream on: kitty's OSC 22 ("=grab", which ctui's apps
 * send) as the bare name */
static void vt_rest(void *ctx, const uint8_t *bytes, size_t len) {
  CTUI_WM_TERM_VT *vt = ctx;
  if (len) {
    ctui_wm_term_osc22(&vt->osc22, bytes, len, vt_write, vt);
  }
}

void ctui_wm_term_vt_set_look(CTUI_WM_TERM_VT *vt, const CTUI_LOOK *look) {
  vt->has_look = look != NULL;
  if (look) {
    vt->look = *look;
  }
}

/* count more pixels within the budget: 1, or 0 (dropped) */
static int paint_allowed(CTUI_WM_TERM_VT *vt, size_t count) {
  uint64_t now = now_ms();
  size_t pane =
      (size_t)vt->rows * (size_t)vt->ch * (size_t)vt->cols * (size_t)vt->cw;

  if (now - vt->paint_since >= CTUI_WM_TERM_PAINT_MS) {
    vt->paint_since = now;
    vt->painted = 0;
  }

  if (count >
      pane * CTUI_WM_TERM_PAINT_PANES + CTUI_WM_TERM_PAINT_PX - vt->painted) {
    return 0;
  }

  vt->painted += count;
  return 1;
}

/* w x h RGBA to libghostty as the program's own picture id for its
 * placeholder cells: kitty's a=T,U=1, the pixels in the stream */
static void picture_feed(CTUI_WM_TERM_VT *vt, const CTUI_LOOK_WIRE_CONTROL *in,
                         const unsigned char *rgba, int w, int h) {
  enum { CHUNK = 4096 };
  size_t len = (size_t)w * (size_t)h * 4;
  size_t b64_cap = ctui_util_base64_len(len) + 1;
  char *b64 = malloc(b64_cap);

  if (!b64) {
    return;
  }

  size_t b64_len = ctui_util_base64_encode(rgba, len, b64, b64_cap);
  CTUI_KITTY_GFX cmd = {.a = 'T',
                        .U = 1,
                        .f = 32,
                        .s = (uint32_t)w,
                        .v = (uint32_t)h,
                        .i = in->id,
                        .c = (uint32_t)in->cols,
                        .r = (uint32_t)in->rows,
                        .q = 2};

  for (size_t sent = 0; sent < b64_len;) {
    size_t chunk = b64_len - sent < CHUNK ? b64_len - sent : CHUNK;
    CTUI_KITTY_GFX cont = {.m = sent + chunk < b64_len, .q = 2};
    char head[160];
    cmd.m = cont.m;

    size_t head_len =
        ctui_kitty_gfx_head(sent == 0 ? &cmd : &cont, 1, head, sizeof head);
    vt_write(vt, (const uint8_t *)head, head_len);
    vt_write(vt, (const uint8_t *)b64 + sent, chunk);
    vt_write(vt, (const uint8_t *)"\x1b\\", 2);
    sent += chunk;
  }

  free(b64);
}

/* one of the program's "ESC _ ctui;" codes: its question, a control */
static void vt_told(void *ctx, const char *body, size_t len) {
  CTUI_WM_TERM_VT *vt = ctx;
  if (!vt->has_look) {
    return;
  }

  if (ctui_look_wire_is_ask(body, len)) {
    char answer[512];
    size_t answer_len = ctui_look_wire_answer(&vt->look, answer, sizeof answer);
    if (vt->hooks.reply && answer_len) {
      vt->hooks.reply(vt->hooks.ctx, answer, answer_len);
    }

    return;
  }

  CTUI_LOOK_WIRE_CONTROL in;
  if (ctui_look_wire_read_control(body, len, &in) != 0 || vt->cw <= 0 ||
      vt->ch <= 0) {
    return;
  }

  int w = in.cols * vt->cw;
  int h = in.rows * vt->ch;

  if (w > (int)CTUI_KITTY_MAX_SIDE || h > (int)CTUI_KITTY_MAX_SIDE ||
      !paint_allowed(vt, (size_t)w * (size_t)h)) {
    ctui_logf(E_INF, "[CTUI_WM:TERM] - a control of %dx%d px not painted\n", w,
              h);
    return;
  }

  unsigned char *rgba = malloc((size_t)w * (size_t)h * 4);
  if (!rgba) {
    return;
  }

  ctui_look_control_paint(&in.control, &vt->look, rgba, w, h);
  picture_feed(vt, &in, rgba, w, h);
  free(rgba);
}

/* what isn't OSC 72 nor a control on */
static void vt_untold(void *ctx, const uint8_t *bytes, size_t len) {
  CTUI_WM_TERM_VT *vt = ctx;
  if (len) {
    ctui_wm_term_controls(&vt->told, bytes, len, vt_rest, vt_told, vt);
  }
}

static void vt_dnd(void *ctx, const char *body, size_t len) {
  CTUI_WM_TERM_VT *vt = ctx;
  if (vt->hooks.dnd) {
    vt->hooks.dnd(vt->hooks.ctx, body, len);
  }
}

void ctui_wm_term_vt_feed(CTUI_WM_TERM_VT *vt, const void *data, size_t len) {
  ctui_wm_term_osc72(&vt->osc72, data, len, vt_untold, vt_dnd, vt);
}

int ctui_wm_term_vt_resize(CTUI_WM_TERM_VT *vt, int rows, int cols, int cell_w,
                           int cell_h) {
  if (rows < 1 || cols < 1) {
    return -1;
  }

  vt->cw = cell_w;
  vt->ch = cell_h;

  if (ghostty_terminal_resize(vt->t, (uint16_t)cols, (uint16_t)rows,
                              (uint32_t)(cell_w > 0 ? cell_w : 0),
                              (uint32_t)(cell_h > 0 ? cell_h : 0)) !=
      GHOSTTY_SUCCESS) {
    return -1;
  }

  if ((rows != vt->rows || cols != vt->cols) && alloc_grid(vt, rows, cols)) {
    return -1;
  }

  vt->images_dirty = 1;
  return 0;
}

/* a colour into the cell: its own or the default (has = 0) */
static void put_colours(CTUI_CELL *cell, int has_fg, GhosttyColorRgb fg,
                        int has_bg, GhosttyColorRgb bg) {
  if (!has_bg) {
    cell->bg = CTUI_COLOR_DEFAULT;
    cell->fg = CTUI_COLOR_DEFAULT;

    if (has_fg) {
      cell->color_mode = CTUI_COLOR_MODE_RGB_FG;
      cell->fg_r = fg.r;
      cell->fg_g = fg.g;
      cell->fg_b = fg.b;
    }

    return;
  }

  cell->color_mode = CTUI_COLOR_MODE_RGB;
  cell->fg_r = fg.r;
  cell->fg_g = fg.g;
  cell->fg_b = fg.b;
  cell->bg_r = bg.r;
  cell->bg_g = bg.g;
  cell->bg_b = bg.b;
}

/* libghostty's underline (4:N) as ctui's: the attr bits, its style */
static unsigned ul_attr(int underline) {
  switch (underline) {
  case GHOSTTY_SGR_UNDERLINE_NONE:
    return 0;
  case GHOSTTY_SGR_UNDERLINE_DOUBLE:
    return CTUI_ATTR_UL(CTUI_UL_DOUBLE);
  case GHOSTTY_SGR_UNDERLINE_CURLY:
    return CTUI_ATTR_UL(CTUI_UL_CURLY);
  case GHOSTTY_SGR_UNDERLINE_DOTTED:
    return CTUI_ATTR_UL(CTUI_UL_DOTTED);
  case GHOSTTY_SGR_UNDERLINE_DASHED:
    return CTUI_ATTR_UL(CTUI_UL_DASHED);
  default:
    return CTUI_ATTR_UNDERLINE;
  }
}

static void draw_cell(CTUI_WM_TERM_VT *vt, CTUI_CELL *cell) {
  GhosttyCell raw = 0;
  GhosttyCellWide wide = GHOSTTY_CELL_WIDE_NARROW;

  ghostty_render_state_row_cells_get(
      vt->cells, GHOSTTY_RENDER_STATE_ROW_CELLS_DATA_RAW, &raw);
  ghostty_cell_get(raw, GHOSTTY_CELL_DATA_WIDE, &wide);
  memset(cell, 0, sizeof *cell);

  if (wide == GHOSTTY_CELL_WIDE_SPACER_TAIL) {
    cell->ch = CTUI_CELL_CONT;
    return;
  }

  uint32_t codepoints[16];
  GhosttyCodepointBuffer glyph_at = {.ptr = codepoints, .cap = 16};

  if (wide == GHOSTTY_CELL_WIDE_SPACER_HEAD ||
      ghostty_render_state_row_cells_get(
          vt->cells, GHOSTTY_RENDER_STATE_ROW_CELLS_DATA_GRAPHEMES_BUF,
          &glyph_at) != GHOSTTY_SUCCESS ||
      glyph_at.len == 0) {
    cell->ch = ' ';
  }

  else if (codepoints[0] == CTUI_WM_TERM_PLACEHOLDER) {
    /* a picture's placeholder: the picture draws there, not the glyph */
    cell->ch = ' ';
  }

  else if (glyph_at.len == 1) {
    cell->ch = codepoints[0];
  }

  else {
    char url[96];
    size_t size = 0;

    for (size_t i = 0; i < glyph_at.len && i < 16 && size + 4 < sizeof url;
         i++) {
      size += (size_t)ctui_utf8_encode(codepoints[i], url + size);
    }

    url[size] = '\0'; /* the cluster reader looks at the byte past the end */
    int w = 0;

    ctui_utf8_cluster(url, size, &cell->ch, &w);
  }

  GhosttyColorRgb fg = vt->fg;
  GhosttyColorRgb bg = vt->bg;
  int has_fg = ghostty_render_state_row_cells_get(
                   vt->cells, GHOSTTY_RENDER_STATE_ROW_CELLS_DATA_FG_COLOR,
                   &fg) == GHOSTTY_SUCCESS;
  int has_bg = ghostty_render_state_row_cells_get(
                   vt->cells, GHOSTTY_RENDER_STATE_ROW_CELLS_DATA_BG_COLOR,
                   &bg) == GHOSTTY_SUCCESS;
  bool styled = false;

  ghostty_render_state_row_cells_get(
      vt->cells, GHOSTTY_RENDER_STATE_ROW_CELLS_DATA_HAS_STYLING, &styled);
  if (styled) {
    GhosttyStyle st;
    memset(&st, 0, sizeof st);
    ghostty_render_state_row_cells_get(
        vt->cells, GHOSTTY_RENDER_STATE_ROW_CELLS_DATA_STYLE, &st);
    cell->attr =
        (unsigned char)(((st.flags & GHOSTTY_STYLE_FLAG_BOLD) ? CTUI_ATTR_BOLD
                                                              : 0) |
                        ((st.flags & GHOSTTY_STYLE_FLAG_FAINT) ? CTUI_ATTR_DIM
                                                               : 0) |
                        ((st.flags & GHOSTTY_STYLE_FLAG_ITALIC)
                             ? CTUI_ATTR_ITALIC
                             : 0) |
                        ((st.flags & GHOSTTY_STYLE_FLAG_STRIKETHROUGH)
                             ? CTUI_ATTR_STRIKE
                             : 0) |
                        ul_attr(GHOSTTY_STYLE_UNDERLINE(st)));

    /* the underline's own colour (58) */
    if (st.underline_color.tag == GHOSTTY_STYLE_COLOR_PALETTE) {
      cell->ul_mode = CTUI_COLOR_MODE_256;
      cell->ul_r = st.underline_color.value.palette;
    }

    else if (st.underline_color.tag == GHOSTTY_STYLE_COLOR_RGB) {
      cell->ul_mode = CTUI_COLOR_MODE_RGB;
      cell->ul_r = st.underline_color.value.rgb.r;
      cell->ul_g = st.underline_color.value.rgb.g;
      cell->ul_b = st.underline_color.value.rgb.b;
    }

    if (st.flags & GHOSTTY_STYLE_FLAG_INVISIBLE) {
      cell->ch = ' ';
    }

    if (st.flags & GHOSTTY_STYLE_FLAG_INVERSE) {
      GhosttyColorRgb swapped = fg;
      fg = bg;
      bg = swapped;
      has_fg = has_bg = 1;
    }
  }

  put_colours(cell, has_fg, fg, has_bg, bg);
}

static void mark_matches(CTUI_WM_TERM_VT *vt);

const CTUI_CELL *ctui_wm_term_vt_cells(CTUI_WM_TERM_VT *vt, int *changed,
                                       int *crow, int *ccol) {
  *changed = 0;
  if (vt->held && now_ms() - vt->held_since < CTUI_WM_TERM_HOLD_MS) {
    *crow = *ccol = -1;
    return vt->grid;
  }

  GhosttyKittyGraphics graphics = NULL;
  uint64_t next = 0;
  uint64_t now = now_ms();

  vt->frame_due = -1;
  if (ghostty_terminal_get(vt->t, GHOSTTY_TERMINAL_DATA_KITTY_GRAPHICS,
                           &graphics) == GHOSTTY_SUCCESS &&
      ghostty_kitty_graphics_animation_tick(graphics, now, &next) ==
          GHOSTTY_SUCCESS) {
    vt->frame_due = next > now ? (long)(next - now) : 0;
  }

  ghostty_render_state_update(vt->rs, vt->t);
  GhosttyRenderStateDirty dirty_state = GHOSTTY_RENDER_STATE_DIRTY_FALSE;

  ghostty_render_state_get(vt->rs, GHOSTTY_RENDER_STATE_DATA_DIRTY,
                           &dirty_state);
  if ((dirty_state != GHOSTTY_RENDER_STATE_DIRTY_FALSE || vt->redraw) &&
      ghostty_render_state_get(vt->rs, GHOSTTY_RENDER_STATE_DATA_ROW_ITERATOR,
                               &vt->it) == GHOSTTY_SUCCESS) {
    int full = dirty_state == GHOSTTY_RENDER_STATE_DIRTY_FULL || vt->redraw;
    GhosttyRenderStateOverscan over = {0, 0};
    ghostty_render_state_get(vt->rs, GHOSTTY_RENDER_STATE_DATA_OVERSCAN, &over);
    int below = over.below ? 1 : 0;

    if (!below && vt->below) {
      CTUI_CELL *row = vt->grid + (size_t)vt->rows * (size_t)vt->cols;
      memset(row, 0, (size_t)vt->cols * sizeof *row);

      for (int x = 0; x < vt->cols; x++) {
        row[x].ch = ' ';
      }
    }

    vt->below = below;
    memset(vt->marks, 0, (size_t)(vt->rows + 1) * (size_t)vt->cols);

    /* every row: a dirty one's cells again, each its selection */
    for (int y = 0;
         y < vt->rows + below && ghostty_render_state_row_iterator_next(vt->it);
         y++) {
      GhosttyRenderStateRowSelection sel =
          GHOSTTY_INIT_SIZED(GhosttyRenderStateRowSelection);
      if (ghostty_render_state_row_get(vt->it,
                                       GHOSTTY_RENDER_STATE_ROW_DATA_SELECTION,
                                       &sel) == GHOSTTY_SUCCESS) {
        for (int x = sel.start_x; x <= sel.end_x && x < vt->cols; x++) {
          vt->marks[(size_t)y * (size_t)vt->cols + (size_t)x] =
              CTUI_WM_TERM_MARK_SELECTED;
        }
      }

      bool dirty = full;
      if (!dirty) {
        ghostty_render_state_row_get(
            vt->it, GHOSTTY_RENDER_STATE_ROW_DATA_DIRTY, &dirty);
      }

      if (!dirty || ghostty_render_state_row_get(
                        vt->it, GHOSTTY_RENDER_STATE_ROW_DATA_CELLS,
                        &vt->cells) != GHOSTTY_SUCCESS) {
        continue;
      }

      CTUI_CELL *row = vt->grid + (size_t)y * (size_t)vt->cols;
      int x = 0;

      for (; x < vt->cols && ghostty_render_state_row_cells_next(vt->cells);
           x++) {
        draw_cell(vt, row + x);
      }

      for (; x < vt->cols; x++) {
        memset(row + x, 0, sizeof *row);
        row[x].ch = ' ';
      }

      bool clean = false;
      ghostty_render_state_row_set(vt->it, GHOSTTY_RENDER_STATE_ROW_OPT_DIRTY,
                                   &clean);
    }

    if (vt->search) {
      mark_matches(vt);
    }

    GhosttyRenderStateDirty none = GHOSTTY_RENDER_STATE_DIRTY_FALSE;
    ghostty_render_state_set(vt->rs, GHOSTTY_RENDER_STATE_OPT_DIRTY, &none);
    vt->redraw = 0;
    *changed = 1;
  }

  *crow = *ccol = -1;
  bool vis = false;
  bool has = false;
  uint16_t cx = 0;
  uint16_t cy = 0;

  ghostty_render_state_get(vt->rs, GHOSTTY_RENDER_STATE_DATA_CURSOR_VISIBLE,
                           &vis);
  ghostty_render_state_get(
      vt->rs, GHOSTTY_RENDER_STATE_DATA_CURSOR_VIEWPORT_HAS_VALUE, &has);

  if (vis && has &&
      ghostty_render_state_get(vt->rs,
                               GHOSTTY_RENDER_STATE_DATA_CURSOR_VIEWPORT_X,
                               &cx) == GHOSTTY_SUCCESS &&
      ghostty_render_state_get(vt->rs,
                               GHOSTTY_RENDER_STATE_DATA_CURSOR_VIEWPORT_Y,
                               &cy) == GHOSTTY_SUCCESS &&
      cy < vt->rows && cx < vt->cols) {
    *crow = cy;
    *ccol = cx;
  }

  return vt->grid;
}

/* --- keys --- */

static GhosttyKey key_of_ascii(uint32_t ch, int *shifted) {
  static const char row_shift[] = "~!@#$%^&*()_+{}|:\"<>?";
  static const char row_base[] = "`1234567890-=[]\\;',./";

  *shifted = 0;
  if (ch >= 'A' && ch <= 'Z') {
    *shifted = 1;
    ch += 'a' - 'A';
  }

  const char *text = ch ? strchr(row_shift, (int)ch) : NULL;
  if (text) {
    *shifted = 1;
    ch = (uint32_t)(unsigned char)row_base[text - row_shift];
  }

  if (ch >= 'a' && ch <= 'z') {
    return (GhosttyKey)(GHOSTTY_KEY_A + (int)(ch - 'a'));
  }

  if (ch >= '1' && ch <= '9') {
    return (GhosttyKey)(GHOSTTY_KEY_DIGIT_1 + (int)(ch - '1'));
  }

  switch (ch) {
  case '0':
    return GHOSTTY_KEY_DIGIT_0;
  case '`':
    return GHOSTTY_KEY_BACKQUOTE;
  case '-':
    return GHOSTTY_KEY_MINUS;
  case '=':
    return GHOSTTY_KEY_EQUAL;
  case '[':
    return GHOSTTY_KEY_BRACKET_LEFT;
  case ']':
    return GHOSTTY_KEY_BRACKET_RIGHT;
  case '\\':
    return GHOSTTY_KEY_BACKSLASH;
  case ';':
    return GHOSTTY_KEY_SEMICOLON;
  case '\'':
    return GHOSTTY_KEY_QUOTE;
  case ',':
    return GHOSTTY_KEY_COMMA;
  case '.':
    return GHOSTTY_KEY_PERIOD;
  case '/':
    return GHOSTTY_KEY_SLASH;
  case ' ':
    return GHOSTTY_KEY_SPACE;
  default:
    return GHOSTTY_KEY_UNIDENTIFIED;
  }
}

static GhosttyKey key_of_type(CTUI_KEYTYPE key_type) {
  switch (key_type) {
  case CTUI_KEY_UP:
    return GHOSTTY_KEY_ARROW_UP;
  case CTUI_KEY_DOWN:
    return GHOSTTY_KEY_ARROW_DOWN;
  case CTUI_KEY_LEFT:
    return GHOSTTY_KEY_ARROW_LEFT;
  case CTUI_KEY_RIGHT:
    return GHOSTTY_KEY_ARROW_RIGHT;
  case CTUI_KEY_ENTER:
    return GHOSTTY_KEY_ENTER;
  case CTUI_KEY_ESC:
    return GHOSTTY_KEY_ESCAPE;
  case CTUI_KEY_TAB:
  case CTUI_KEY_BACKTAB:
    return GHOSTTY_KEY_TAB;
  case CTUI_KEY_HOME:
    return GHOSTTY_KEY_HOME;
  case CTUI_KEY_END:
    return GHOSTTY_KEY_END;
  case CTUI_KEY_PGUP:
    return GHOSTTY_KEY_PAGE_UP;
  case CTUI_KEY_PGDN:
    return GHOSTTY_KEY_PAGE_DOWN;
  case CTUI_KEY_INSERT:
    return GHOSTTY_KEY_INSERT;
  case CTUI_KEY_DELETE:
    return GHOSTTY_KEY_DELETE;
  default:
    if (key_type >= CTUI_KEY_F1 && key_type <= CTUI_KEY_F12) {
      return (GhosttyKey)(GHOSTTY_KEY_F1 + (int)(key_type - CTUI_KEY_F1));
    }

    return GHOSTTY_KEY_UNIDENTIFIED;
  }
}

static GhosttyMods mods_of(unsigned count) {
  return (GhosttyMods)(((count & CTUI_MOD_SHIFT) ? GHOSTTY_MODS_SHIFT : 0) |
                       ((count & CTUI_MOD_CTRL) ? GHOSTTY_MODS_CTRL : 0) |
                       ((count & CTUI_MOD_ALT) ? GHOSTTY_MODS_ALT : 0));
}

size_t ctui_wm_term_vt_key(CTUI_WM_TERM_VT *vt,
                           const CTUI_KEYPRESS_EVENT_DATA *data, int release,
                           char *out, size_t cap) {
  unsigned mods = data->mods;
  GhosttyKey key = GHOSTTY_KEY_UNIDENTIFIED;
  uint32_t text = 0;
  uint32_t unshifted = 0;

  if (data->type == CTUI_KEY_CHAR) {
    uint32_t key_ch = data->ch;
    if (key_ch == 0x7f) {
      key = GHOSTTY_KEY_BACKSPACE;
    }

    else if (key_ch < 0x20) {
      /* a legacy terminal's ctrl+letter: the raw control byte */
      switch (key_ch) {
      case '\t':
        key = GHOSTTY_KEY_TAB;
        break;
      case '\r':
      case '\n':
        key = GHOSTTY_KEY_ENTER;
        break;
      case 0x1b:
        key = GHOSTTY_KEY_ESCAPE;
        break;
      case 0x08:
        key = GHOSTTY_KEY_BACKSPACE;
        mods |= CTUI_MOD_CTRL;
        break;
      case 0:
        key = GHOSTTY_KEY_SPACE;
        unshifted = ' ';
        mods |= CTUI_MOD_CTRL;
        break;
      default:
        unshifted = key_ch + 0x60;
        int shown_h = 0;

        key = key_of_ascii(unshifted, &shown_h);
        mods |= CTUI_MOD_CTRL;
        break;
      }
    }

    else {
      int shown_h = 0;
      uint32_t base = data->base ? data->base : key_ch;

      key =
          base < 0x80 ? key_of_ascii(base, &shown_h) : GHOSTTY_KEY_UNIDENTIFIED;
      if (shown_h && !(data->base)) {
        mods |= CTUI_MOD_SHIFT;
      }

      text = key_ch;
      unshifted = base >= 'A' && base <= 'Z' ? base + ('a' - 'A') : base;

      if (shown_h && base < 0x80 && !(base >= 'A' && base <= 'Z')) {
        unshifted = 0; /* a shifted symbol: the key's own is the digit's */
      }
    }
  }

  else {
    key = key_of_type(data->type);
    if (data->type == CTUI_KEY_BACKTAB) {
      mods |= CTUI_MOD_SHIFT;
    }
  }

  if (key == GHOSTTY_KEY_UNIDENTIFIED && !text) {
    return 0;
  }

  char url[8];
  int char_len =
      text && !(mods & CTUI_MOD_CTRL) ? ctui_utf8_encode(text, url) : 0;

  ghostty_key_event_set_action(vt->key, release ? GHOSTTY_KEY_ACTION_RELEASE
                                        : data->repeat
                                            ? GHOSTTY_KEY_ACTION_REPEAT
                                            : GHOSTTY_KEY_ACTION_PRESS);
  ghostty_key_event_set_key(vt->key, key);
  ghostty_key_event_set_mods(vt->key, mods_of(mods));
  ghostty_key_event_set_consumed_mods(
      vt->key,
      (GhosttyMods)(char_len && (mods & CTUI_MOD_SHIFT) ? GHOSTTY_MODS_SHIFT
                                                        : 0));
  ghostty_key_event_set_utf8(
      vt->key, (GhosttyString){(const uint8_t *)url, (size_t)char_len});
  ghostty_key_event_set_unshifted_codepoint(vt->key, unshifted);
  ghostty_key_encoder_set_from_terminal(vt->keys, vt->t);
  size_t len = 0;

  if (ghostty_key_encoder_encode(vt->keys, vt->key, (uint8_t *)out, cap,
                                 &len) != GHOSTTY_SUCCESS) {
    return 0;
  }

  if (len && !release) {
    GhosttyTerminalScrollViewport to_bottom = {
        .tag = GHOSTTY_TERMINAL_SCROLL_VIEWPORT_BOTTOM};
    ghostty_terminal_scroll_viewport(vt->t, to_bottom);
  }

  return len;
}

/* --- the mouse --- */

const CTUI_CELL *ctui_wm_term_vt_below(const CTUI_WM_TERM_VT *vt) {
  return vt->below ? vt->grid + (size_t)vt->rows * (size_t)vt->cols : NULL;
}

int ctui_wm_term_vt_back(CTUI_WM_TERM_VT *vt, int *most) {
  GhosttyTerminalScrollbar scrollbar = {0, 0, 0};
  ghostty_terminal_get(vt->t, GHOSTTY_TERMINAL_DATA_SCROLLBAR, &scrollbar);
  uint64_t end =
      scrollbar.total > scrollbar.len ? scrollbar.total - scrollbar.len : 0;

  if (most) {
    *most = end > 0x7fffffff ? 0x7fffffff : (int)end;
  }

  return scrollbar.offset < end ? (int)(end - scrollbar.offset) : 0;
}

int ctui_wm_term_vt_tracking(CTUI_WM_TERM_VT *vt) {
  bool tracking = false;
  ghostty_terminal_get(vt->t, GHOSTTY_TERMINAL_DATA_MOUSE_TRACKING, &tracking);
  return tracking;
}

void ctui_wm_term_vt_scroll(CTUI_WM_TERM_VT *vt, int delta) {
  vt->images_dirty = 1;
  GhosttyTerminalScrollViewport by_delta = {
      .tag = GHOSTTY_TERMINAL_SCROLL_VIEWPORT_DELTA, .value = {.delta = delta}};

  ghostty_terminal_scroll_viewport(vt->t, by_delta);
}

size_t ctui_wm_term_vt_mouse(CTUI_WM_TERM_VT *vt,
                             const CTUI_MOUSE_EVENT_DATA *mouse, int row,
                             int col, int px, int py, int cell_w, int cell_h,
                             int *scrolled, char *out, size_t cap) {
  *scrolled = 0;
  bool tracking = false;

  ghostty_terminal_get(vt->t, GHOSTTY_TERMINAL_DATA_MOUSE_TRACKING, &tracking);
  if (!tracking) {
    /* the history: 3 lines a click, one per 40 of a fine scroll */
    int by = ctui_scroll_lines(&vt->scroll_acc, mouse, 3);
    if (by) {
      ctui_wm_term_vt_scroll(vt, by);
      *scrolled = 1;
    }

    return 0;
  }

  int wheel = mouse->action == CTUI_MOUSE_SCROLL_UP     ? -1
              : mouse->action == CTUI_MOUSE_SCROLL_DOWN ? 1
                                                        : 0;
  int wheels = wheel ? 1 : 0;

  if (mouse->action == CTUI_MOUSE_SCROLL) {
    /* a program only knows wheel clicks: one per click's worth, so it
     * scrolls as fast as with a plain wheel */
    int count = ctui_scroll_clicks(&vt->wheel_acc, mouse->scroll_y);
    if (!count) {
      return 0;
    }

    wheel = count < 0 ? -1 : 1;
    wheels = count < 0 ? -count : count;
  }

  cell_w = cell_w > 0 ? cell_w : 8;
  cell_h = cell_h > 0 ? cell_h : 16;
  GhosttyMouseEncoderSize enc_size =
      GHOSTTY_INIT_SIZED(GhosttyMouseEncoderSize);

  enc_size.screen_width = (uint32_t)(vt->cols * cell_w);
  enc_size.screen_height = (uint32_t)(vt->rows * cell_h);
  enc_size.cell_width = (uint32_t)cell_w;
  enc_size.cell_height = (uint32_t)cell_h;
  ghostty_mouse_encoder_set_from_terminal(vt->mouse, vt->t);
  ghostty_mouse_encoder_set(vt->mouse, GHOSTTY_MOUSE_ENCODER_OPT_SIZE,
                            &enc_size);

  GhosttyMouseButton button = GHOSTTY_MOUSE_BUTTON_UNKNOWN;
  GhosttyMouseAction action = GHOSTTY_MOUSE_ACTION_PRESS;

  if (wheel) {
    button = wheel < 0 ? GHOSTTY_MOUSE_BUTTON_FOUR : GHOSTTY_MOUSE_BUTTON_FIVE;
  }

  else {
    static const GhosttyMouseButton buttons[] = {
        GHOSTTY_MOUSE_BUTTON_LEFT, GHOSTTY_MOUSE_BUTTON_MIDDLE,
        GHOSTTY_MOUSE_BUTTON_RIGHT, GHOSTTY_MOUSE_BUTTON_EIGHT,
        GHOSTTY_MOUSE_BUTTON_NINE};
    if (mouse->button >= 0 && mouse->button < 5) {
      button = buttons[mouse->button];
    }

    action = mouse->action == CTUI_MOUSE_RELEASE  ? GHOSTTY_MOUSE_ACTION_RELEASE
             : mouse->action == CTUI_MOUSE_MOTION ? GHOSTTY_MOUSE_ACTION_MOTION
                                                  : GHOSTTY_MOUSE_ACTION_PRESS;
  }

  if (action == GHOSTTY_MOUSE_ACTION_PRESS && !wheel) {
    vt->mouse_held = 1;
  }

  else if (action == GHOSTTY_MOUSE_ACTION_RELEASE) {
    vt->mouse_held = 0;
  }

  bool held = vt->mouse_held;
  ghostty_mouse_encoder_set(
      vt->mouse, GHOSTTY_MOUSE_ENCODER_OPT_ANY_BUTTON_PRESSED, &held);
  ghostty_mouse_event_set_action(vt->mev, action);

  if (button == GHOSTTY_MOUSE_BUTTON_UNKNOWN) {
    ghostty_mouse_event_clear_button(vt->mev);
  }

  else {
    ghostty_mouse_event_set_button(vt->mev, button);
  }

  ghostty_mouse_event_set_mods(vt->mev, mods_of(mouse->mods));
  GhosttyMousePosition pos = {
      (float)(px >= 0 ? px : col * cell_w + cell_w / 2),
      (float)(py >= 0 ? py : row * cell_h + cell_h / 2)};
  ghostty_mouse_event_set_position(vt->mev, pos);
  size_t len = 0;

  for (int i = 0; i < (wheels ? wheels : 1); i++) {
    /* a fine scroll's several clicks: as many reports as fit */
    size_t one = 0;
    if (ghostty_mouse_encoder_encode(vt->mouse, vt->mev, (uint8_t *)out + len,
                                     cap - len, &one) != GHOSTTY_SUCCESS) {
      break;
    }

    len += one;
  }

  return len;
}

size_t ctui_wm_term_vt_text(CTUI_WM_TERM_VT *vt, char *out, size_t cap) {
  int changed;
  int corner;
  int cc;
  const CTUI_CELL *cell = ctui_wm_term_vt_cells(vt, &changed, &corner, &cc);
  size_t count = 0;

  for (int y = 0; y < vt->rows; y++) {
    size_t line = count;
    for (int x = 0; x < vt->cols; x++) {
      uint32_t codepoint = cell[(size_t)y * (size_t)vt->cols + (size_t)x].ch;
      if (codepoint == CTUI_CELL_CONT) {
        continue;
      }

      int last_col = 0;
      const uint32_t one[1] = {codepoint};
      const uint32_t *clusters = ctui_cell_cluster(codepoint, &last_col);

      if (!clusters) {
        clusters = one;
        last_col = 1;
      }

      for (int i = 0; i < last_col; i++) {
        if (count + 5 >= cap) {
          return count;
        }

        count += (size_t)ctui_utf8_encode(clusters[i], out + count);
      }
    }

    while (count > line && out[count - 1] == ' ') {
      count--;
    }

    if (count + 2 >= cap) {
      break;
    }

    out[count++] = '\n';
  }

  if (count < cap) {
    out[count] = '\0';
  }

  return count;
}

/* --- selecting --- */

static int ref_at(CTUI_WM_TERM_VT *vt, int row, int col, GhosttyGridRef *ref) {
  row = row < 0 ? 0 : row >= vt->rows ? vt->rows - 1 : row;
  col = col < 0 ? 0 : col >= vt->cols ? vt->cols - 1 : col;
  GhosttyPoint vt_point = {
      .tag = GHOSTTY_POINT_TAG_VIEWPORT,
      .value = {.coordinate = {.x = (uint16_t)col, .y = (uint32_t)row}}};

  memset(ref, 0, sizeof *ref);
  return ghostty_terminal_grid_ref(vt->t, vt_point, ref) == GHOSTTY_SUCCESS
             ? 0
             : -1;
}

void ctui_wm_term_vt_select(CTUI_WM_TERM_VT *vt, int what, int row, int col,
                            int px, int py, int cell_w, int cell_h,
                            uint64_t t_ns) {
  cell_w = cell_w > 0 ? cell_w : 8;
  cell_h = cell_h > 0 ? cell_h : 16;
  GhosttyGridRef ref;

  if (ref_at(vt, row, col, &ref) != 0) {
    return;
  }

  GhosttySelectionGestureEvent gesture = vt->gev[what];
  ghostty_selection_gesture_event_set(
      gesture, GHOSTTY_SELECTION_GESTURE_EVENT_OPT_REF, &ref);

  if (what != CTUI_WM_TERM_SEL_RELEASE) {
    GhosttySurfacePosition pos = {px >= 0 ? px : col * cell_w + cell_w / 2,
                                  py >= 0 ? py : row * cell_h + cell_h / 2};
    ghostty_selection_gesture_event_set(
        gesture, GHOSTTY_SELECTION_GESTURE_EVENT_OPT_POSITION, &pos);
  }

  if (what == CTUI_WM_TERM_SEL_PRESS) {
    ghostty_selection_gesture_event_set(
        gesture, GHOSTTY_SELECTION_GESTURE_EVENT_OPT_TIME_NS, &t_ns);
  }

  else if (what == CTUI_WM_TERM_SEL_DRAG) {
    GhosttySelectionGestureGeometry geo = {.columns = (uint32_t)vt->cols,
                                           .cell_width = (uint32_t)cell_w,
                                           .padding_left = 0,
                                           .screen_height =
                                               (uint32_t)(vt->rows * cell_h)};
    ghostty_selection_gesture_event_set(
        gesture, GHOSTTY_SELECTION_GESTURE_EVENT_OPT_GEOMETRY, &geo);
  }

  GhosttySelection sel;
  memset(&sel, 0, sizeof sel);

  GhosttyResult result =
      ghostty_selection_gesture_event(vt->gesture, vt->t, gesture, &sel);
  if (result == GHOSTTY_SUCCESS) {
    ghostty_terminal_set(vt->t, GHOSTTY_TERMINAL_OPT_SELECTION, &sel);
  }

  else if (what == CTUI_WM_TERM_SEL_PRESS) {
    /* a single press selects nothing yet: the old selection goes */
    ghostty_terminal_set(vt->t, GHOSTTY_TERMINAL_OPT_SELECTION, NULL);
  }

  vt->redraw = 1;
}

void ctui_wm_term_vt_select_clear(CTUI_WM_TERM_VT *vt) {
  ghostty_terminal_set(vt->t, GHOSTTY_TERMINAL_OPT_SELECTION, NULL);
  vt->redraw = 1;
}

char *ctui_wm_term_vt_selection(CTUI_WM_TERM_VT *vt, size_t *len) {
  GhosttySelection sel;
  memset(&sel, 0, sizeof sel);

  if (ghostty_terminal_get(vt->t, GHOSTTY_TERMINAL_DATA_SELECTION, &sel) !=
      GHOSTTY_SUCCESS) {
    return NULL;
  }

  GhosttyFormatter formatter = NULL;
  if (ghostty_formatter_terminal_new(NULL, &formatter, vt->t) !=
      GHOSTTY_SUCCESS) {
    return NULL;
  }

  GhosttyFormatterFormat emit = GHOSTTY_FORMATTER_FORMAT_PLAIN;
  bool yes = true;

  ghostty_formatter_set(formatter, GHOSTTY_FORMATTER_OPT_EMIT, &emit);
  ghostty_formatter_set(formatter, GHOSTTY_FORMATTER_OPT_TRIM, &yes);
  ghostty_formatter_set(formatter, GHOSTTY_FORMATTER_OPT_UNWRAP, &yes);
  ghostty_formatter_set(formatter, GHOSTTY_FORMATTER_OPT_SELECTION, &sel);
  uint8_t *buf = NULL;
  size_t size = 0;
  char *out = NULL;

  if (ghostty_formatter_format_alloc(formatter, NULL, &buf, &size) ==
          GHOSTTY_SUCCESS &&
      size > 0 && (out = malloc(size + 1))) {
    memcpy(out, buf, size);
    out[size] = '\0';
    *len = size;
  }

  if (buf) {
    ghostty_free(NULL, buf, size);
  }

  ghostty_formatter_free(formatter);
  return out;
}

/* --- pasting, focus, the pointer --- */

static int mode_on(CTUI_WM_TERM_VT *vt, GhosttyMode mode) {
  GhosttyTerminalModeConfig mode_config = {.mode = mode, .value = false};
  return ghostty_terminal_get(vt->t, GHOSTTY_TERMINAL_DATA_MODE,
                              &mode_config) == GHOSTTY_SUCCESS &&
         mode_config.value;
}

size_t ctui_wm_term_vt_paste(CTUI_WM_TERM_VT *vt, char *data, size_t len,
                             char **out) {
  *out = NULL;
  bool is_bracketed = mode_on(vt, GHOSTTY_MODE_BRACKETED_PASTE);
  size_t need = 0;
  GhosttyResult result =
      ghostty_paste_encode(data, len, is_bracketed, NULL, 0, &need);

  if (result != GHOSTTY_OUT_OF_SPACE || need == 0) {
    return 0;
  }

  uint8_t *buf = malloc(need);
  size_t w = 0;

  if (!buf || ghostty_paste_encode(data, len, is_bracketed, buf, need, &w) !=
                  GHOSTTY_SUCCESS) {
    free(buf);
    return 0;
  }

  *out = (char *)buf;
  GhosttyTerminalScrollViewport bottom = {
      .tag = GHOSTTY_TERMINAL_SCROLL_VIEWPORT_BOTTOM};

  ghostty_terminal_scroll_viewport(vt->t, bottom);
  return w;
}

size_t ctui_wm_term_vt_focus(CTUI_WM_TERM_VT *vt, int focused, char *out,
                             size_t cap) {
  size_t len = 0;
  if (!mode_on(vt, GHOSTTY_MODE_FOCUS_EVENT) ||
      ghostty_focus_encode(focused ? GHOSTTY_FOCUS_GAINED : GHOSTTY_FOCUS_LOST,
                           (uint8_t *)out, cap, &len) != GHOSTTY_SUCCESS) {
    return 0;
  }

  return len;
}

const char *ctui_wm_term_vt_pointer(CTUI_WM_TERM_VT *vt) {
  /* GhosttyMouseShape's order, as CSS names (ctui_pointer_shape()'s) */
  static const char *const names[] = {
      "text",      "context-menu",  "help",        "pointer",
      "progress",  "wait",          "cell",        "crosshair",
      "text",      "vertical-text", "alias",       "copy",
      "move",      "no-drop",       "not-allowed", "grab",
      "grabbing",  "all-scroll",    "col-resize",  "row-resize",
      "n-resize",  "e-resize",      "s-resize",    "w-resize",
      "ne-resize", "nw-resize",     "se-resize",   "sw-resize",
      "ew-resize", "ns-resize",     "nesw-resize", "nwse-resize",
      "zoom-in",   "zoom-out"};
  GhosttyMouseShape shape = GHOSTTY_MOUSE_SHAPE_DEFAULT;

  ghostty_terminal_get(vt->t, GHOSTTY_TERMINAL_DATA_MOUSE_SHAPE, &shape);
  return (size_t)shape < sizeof names / sizeof *names ? names[shape] : "text";
}

/* --- searching --- */

static void mark_span(CTUI_WM_TERM_VT *vt, const GhosttySelection *span,
                      unsigned char mark) {
  GhosttyPointCoordinate a;
  GhosttyPointCoordinate b;

  if (ghostty_terminal_point_from_grid_ref(vt->t, &span->start,
                                           GHOSTTY_POINT_TAG_VIEWPORT,
                                           &a) != GHOSTTY_SUCCESS ||
      ghostty_terminal_point_from_grid_ref(vt->t, &span->end,
                                           GHOSTTY_POINT_TAG_VIEWPORT,
                                           &b) != GHOSTTY_SUCCESS) {
    return;
  }

  size_t from = (size_t)a.y * (size_t)vt->cols + a.x;
  size_t to = (size_t)b.y * (size_t)vt->cols + b.x;
  size_t all = (size_t)vt->rows * (size_t)vt->cols;

  for (size_t i = from; i <= to && i < all; i++) {
    vt->marks[i] = mark;
  }
}

static void mark_matches(CTUI_WM_TERM_VT *vt) {
  if (ghostty_search_feed(vt->search) != GHOSTTY_SUCCESS) {
    return;
  }

  GhosttySelection on[128];
  GhosttySelectionBuffer buf = {.ptr = on, .cap = 128};

  if (ghostty_search_get(vt->search, GHOSTTY_SEARCH_DATA_VIEWPORT_MATCHES,
                         &buf) == GHOSTTY_SUCCESS) {
    for (size_t i = 0; i < buf.len && i < buf.cap; i++) {
      mark_span(vt, &on[i], CTUI_WM_TERM_MARK_MATCH);
    }
  }

  GhosttySelection cur;
  memset(&cur, 0, sizeof cur);

  if (ghostty_search_get(vt->search, GHOSTTY_SEARCH_DATA_SELECTED_MATCH,
                         &cur) == GHOSTTY_SUCCESS) {
    mark_span(vt, &cur, CTUI_WM_TERM_MARK_CURRENT);
  }
}

int ctui_wm_term_vt_search(CTUI_WM_TERM_VT *vt, const char *needle, int dir,
                           size_t *index, size_t *total) {
  *index = 0;
  *total = 0;

  if (!vt->search) {
    if (ghostty_search_new(NULL, &vt->search, vt->t) != GHOSTTY_SUCCESS) {
      vt->search = NULL;
      return -1;
    }
    /* select_next / prev scroll to their match: the default policy
     * (GHOSTTY_SEARCH_SCROLL_IF_NEEDED) */
  }

  vt->redraw = 1;
  if (dir == 0) {
    GhosttyString needle_str = {(const uint8_t *)needle, strlen(needle)};
    ghostty_search_set(vt->search, GHOSTTY_SEARCH_OPT_NEEDLE, &needle_str);
  }

  if (!*needle || ghostty_search_run(vt->search) != GHOSTTY_SUCCESS ||
      ghostty_search_get(vt->search, GHOSTTY_SEARCH_DATA_TOTAL_MATCHES,
                         total) != GHOSTTY_SUCCESS ||
      *total == 0) {
    return -1;
  }

  if ((dir < 0 ? ghostty_search_select_prev(vt->search)
               : ghostty_search_select_next(vt->search)) != GHOSTTY_SUCCESS ||
      ghostty_search_get(vt->search, GHOSTTY_SEARCH_DATA_SELECTED_INDEX,
                         index) != GHOSTTY_SUCCESS) {
    return -1;
  }

  return 0;
}

void ctui_wm_term_vt_search_end(CTUI_WM_TERM_VT *vt) {
  ghostty_search_free(vt->search);
  vt->search = NULL;
  vt->redraw = 1;
  GhosttyTerminalScrollViewport bottom = {
      .tag = GHOSTTY_TERMINAL_SCROLL_VIEWPORT_BOTTOM};

  ghostty_terminal_scroll_viewport(vt->t, bottom);
}

const unsigned char *ctui_wm_term_vt_marks(const CTUI_WM_TERM_VT *vt) {
  return vt->marks;
}

int ctui_wm_term_vt_cursor_blinks(CTUI_WM_TERM_VT *vt) {
  bool is_blinking = false;
  ghostty_render_state_get(vt->rs, GHOSTTY_RENDER_STATE_DATA_CURSOR_BLINKING,
                           &is_blinking);
  return is_blinking;
}

/* --- pictures --- */

int ctui_wm_term_vt_clip(CTUI_WM_TERM_VT_IMAGE *image, long left_px,
                         long top_px, long px_w, long px_h, int rows, int cols,
                         int cell_w, int cell_h) {
  if (px_w <= 0 || px_h <= 0 || cell_w <= 0 || cell_h <= 0 || image->sw <= 0 ||
      image->sh <= 0) {
    return -1;
  }

  long all_w = (long)cols * cell_w;
  long all_h = (long)rows * cell_h;
  long x0 = left_px > 0 ? left_px : 0;
  long y0 = top_px > 0 ? top_px : 0;
  long x1 = left_px + px_w < all_w ? left_px + px_w : all_w;
  long y1 = top_px + px_h < all_h ? top_px + px_h : all_h;

  if (x1 <= x0 || y1 <= y0) {
    return -1;
  }

  /* the source part the visible rect shows, at least a pixel */
  double scale_x = (double)image->sw / (double)px_w;
  double scale_y = (double)image->sh / (double)px_h;
  int sx = image->sx + (int)((double)(x0 - left_px) * scale_x);
  int sy = image->sy + (int)((double)(y0 - top_px) * scale_y);
  int sx1 = image->sx + (int)((double)(x1 - left_px) * scale_x + 0.5);
  int sy1 = image->sy + (int)((double)(y1 - top_px) * scale_y + 0.5);

  sx1 = sx1 > image->sx + image->sw ? image->sx + image->sw : sx1;
  sy1 = sy1 > image->sy + image->sh ? image->sy + image->sh : sy1;
  image->sx = sx;
  image->sy = sy;
  image->sw = sx1 > sx ? sx1 - sx : 1;
  image->sh = sy1 > sy ? sy1 - sy : 1;
  image->col = (int)(x0 / cell_w);
  image->row = (int)(y0 / cell_h);
  image->x = (int)(x0 - (long)image->col * cell_w);
  image->y = (int)(y0 - (long)image->row * cell_h);
  image->w = (int)(x1 - x0);
  image->h = (int)(y1 - y0);
  image->cols = (int)((x1 + cell_w - 1) / cell_w) - image->col;
  image->rows = (int)((y1 + cell_h - 1) / cell_h) - image->row;

  return 0;
}

int ctui_wm_term_vt_images(CTUI_WM_TERM_VT *vt, CTUI_WM_TERM_VT_IMAGE *out,
                           int cap, int *changed) {
  uint64_t gen = 0;
  ghostty_render_state_get(
      vt->rs, GHOSTTY_RENDER_STATE_DATA_IMAGE_PLACEMENTS_GENERATION, &gen);
  /* an animation's frame changes an image's generation, not the list's */
  *changed = gen != vt->place_gen || vt->images_dirty || vt->frame_due >= 0;
  vt->place_gen = gen;
  vt->images_dirty = 0;

  if (ghostty_render_state_get(vt->rs, GHOSTTY_RENDER_STATE_DATA_IMAGE_ITERATOR,
                               &vt->imgs) != GHOSTTY_SUCCESS) {
    return 0;
  }

  int count = 0;
  while (ghostty_render_state_image_iterator_next(vt->imgs)) {
    GhosttyImageProtocol proto = GHOSTTY_IMAGE_PROTOCOL_KITTY;
    uint32_t id = 0;
    uint32_t pid = 0;
    uint32_t gw = 0;
    uint32_t gh = 0;
    uint32_t ox = 0;
    uint32_t oy = 0;
    uint32_t px_w = 0;
    uint32_t px_h = 0;
    uint32_t sx = 0;
    uint32_t sy = 0;
    uint32_t src_w = 0;
    uint32_t src_h = 0;
    int32_t z = 0;
    int32_t vcol = 0;
    int32_t vrow = 0;
    uint64_t igen = 0;
    GhosttyRenderStateImageIterator image_iter = vt->imgs;

    ghostty_render_state_image_get(
        image_iter, GHOSTTY_RENDER_STATE_IMAGE_DATA_PROTOCOL, &proto);
    if (proto != GHOSTTY_IMAGE_PROTOCOL_KITTY ||
        ghostty_render_state_image_get(image_iter,
                                       GHOSTTY_RENDER_STATE_IMAGE_DATA_IMAGE_ID,
                                       &id) != GHOSTTY_SUCCESS) {
      continue;
    }

    ghostty_render_state_image_get(
        image_iter, GHOSTTY_RENDER_STATE_IMAGE_DATA_IMAGE_GENERATION, &igen);
    ghostty_render_state_image_get(
        image_iter, GHOSTTY_RENDER_STATE_IMAGE_DATA_KITTY_PLACEMENT_ID, &pid);
    ghostty_render_state_image_get(image_iter,
                                   GHOSTTY_RENDER_STATE_IMAGE_DATA_Z, &z);
    ghostty_render_state_image_get(
        image_iter, GHOSTTY_RENDER_STATE_IMAGE_DATA_VIEWPORT_COL, &vcol);
    ghostty_render_state_image_get(
        image_iter, GHOSTTY_RENDER_STATE_IMAGE_DATA_VIEWPORT_ROW, &vrow);
    ghostty_render_state_image_get(
        image_iter, GHOSTTY_RENDER_STATE_IMAGE_DATA_GRID_COLS, &gw);
    ghostty_render_state_image_get(
        image_iter, GHOSTTY_RENDER_STATE_IMAGE_DATA_GRID_ROWS, &gh);
    ghostty_render_state_image_get(
        image_iter, GHOSTTY_RENDER_STATE_IMAGE_DATA_CELL_OFFSET_X, &ox);
    ghostty_render_state_image_get(
        image_iter, GHOSTTY_RENDER_STATE_IMAGE_DATA_CELL_OFFSET_Y, &oy);
    ghostty_render_state_image_get(
        image_iter, GHOSTTY_RENDER_STATE_IMAGE_DATA_PIXEL_WIDTH, &px_w);
    ghostty_render_state_image_get(
        image_iter, GHOSTTY_RENDER_STATE_IMAGE_DATA_PIXEL_HEIGHT, &px_h);
    ghostty_render_state_image_get(
        image_iter, GHOSTTY_RENDER_STATE_IMAGE_DATA_SOURCE_X, &sx);
    ghostty_render_state_image_get(
        image_iter, GHOSTTY_RENDER_STATE_IMAGE_DATA_SOURCE_Y, &sy);
    ghostty_render_state_image_get(
        image_iter, GHOSTTY_RENDER_STATE_IMAGE_DATA_SOURCE_WIDTH, &src_w);
    ghostty_render_state_image_get(
        image_iter, GHOSTTY_RENDER_STATE_IMAGE_DATA_SOURCE_HEIGHT, &src_h);
    (void)gw;
    (void)gh;
    CTUI_WM_TERM_VT_IMAGE image = {.id = id,
                                   .placement = pid,
                                   .gen = igen,
                                   .sx = (int)sx,
                                   .sy = (int)sy,
                                   .sw = (int)src_w,
                                   .sh = (int)src_h,
                                   .z = z};
    long left_px = (long)vcol * vt->cw + ox;
    long top_px = (long)vrow * vt->ch + oy;

    if (ctui_wm_term_vt_clip(&image, left_px, top_px, px_w, px_h, vt->rows,
                             vt->cols, vt->cw, vt->ch) != 0) {
      continue;
    }

    if (count < cap) {
      out[count] = image;
    }

    count++;
  }

  return count;
}

unsigned char *ctui_wm_term_vt_image_rgba(CTUI_WM_TERM_VT *vt,
                                          const CTUI_WM_TERM_VT_IMAGE *image,
                                          int *width, int *height) {
  GhosttyKittyGraphics graphics = NULL;
  if (ghostty_terminal_get(vt->t, GHOSTTY_TERMINAL_DATA_KITTY_GRAPHICS,
                           &graphics) != GHOSTTY_SUCCESS) {
    return NULL;
  }

  GhosttyKittyGraphicsImage img =
      ghostty_kitty_graphics_image(graphics, image->id);
  uint32_t image_w = 0;
  uint32_t image_h = 0;
  GhosttyKittyImageFormat fmt = GHOSTTY_KITTY_IMAGE_FORMAT_RGBA;
  GhosttyString px = {0};

  if (!img ||
      ghostty_kitty_graphics_image_get(img,
                                       GHOSTTY_KITTY_GRAPHICS_IMAGE_DATA_WIDTH,
                                       &image_w) != GHOSTTY_SUCCESS ||
      ghostty_kitty_graphics_image_get(img,
                                       GHOSTTY_KITTY_GRAPHICS_IMAGE_DATA_HEIGHT,
                                       &image_h) != GHOSTTY_SUCCESS ||
      ghostty_kitty_graphics_image_get(img,
                                       GHOSTTY_KITTY_GRAPHICS_IMAGE_DATA_FORMAT,
                                       &fmt) != GHOSTTY_SUCCESS ||
      ghostty_kitty_graphics_image_get(img,
                                       GHOSTTY_KITTY_GRAPHICS_IMAGE_DATA_PIXELS,
                                       &px) != GHOSTTY_SUCCESS) {
    return NULL;
  }

  int bpp = fmt == GHOSTTY_KITTY_IMAGE_FORMAT_RGBA         ? 4
            : fmt == GHOSTTY_KITTY_IMAGE_FORMAT_RGB        ? 3
            : fmt == GHOSTTY_KITTY_IMAGE_FORMAT_GRAY_ALPHA ? 2
            : fmt == GHOSTTY_KITTY_IMAGE_FORMAT_GRAY       ? 1
                                                           : 0;
  /* the part, inside the image */
  int x0 = image->sx < 0 ? 0 : image->sx;
  int y0 = image->sy < 0 ? 0 : image->sy;
  int x1 = image->sx + image->sw;
  int y1 = image->sy + image->sh;

  x1 = x1 > (int)image_w ? (int)image_w : x1;
  y1 = y1 > (int)image_h ? (int)image_h : y1;

  if (!bpp || x1 <= x0 || y1 <= y0 ||
      px.len < (size_t)image_w * (size_t)image_h * (size_t)bpp) {
    return NULL;
  }

  int w = x1 - x0;
  int h = y1 - y0;
  unsigned char *out = malloc((size_t)w * (size_t)h * 4u);

  if (!out) {
    return NULL;
  }

  for (int y = 0; y < h; y++) {
    const uint8_t *src =
        px.ptr + ((size_t)(y0 + y) * image_w + (size_t)x0) * (size_t)bpp;
    unsigned char *dst = out + (size_t)y * (size_t)w * 4u;

    for (int x = 0; x < w; x++, src += bpp, dst += 4) {
      switch (bpp) {
      case 4:
        memcpy(dst, src, 4);
        break;
      case 3:
        dst[0] = src[0];
        dst[1] = src[1];
        dst[2] = src[2];
        dst[3] = 255;
        break;
      case 2:
        dst[0] = dst[1] = dst[2] = src[0];
        dst[3] = src[1];
        break;
      default:
        dst[0] = dst[1] = dst[2] = src[0];
        dst[3] = 255;
        break;
      }
    }
  }

  *width = w;
  *height = h;
  return out;
}

long ctui_wm_term_vt_frame_due(const CTUI_WM_TERM_VT *vt) {
  return vt->frame_due;
}
