#define _GNU_SOURCE
#include "vt.h"
#include "osc22.h"
#include "osc72.h"

#include "look/png.h"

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
};

/* the kitty graphics protocol's PNGs, decoded by ctui's reader into the
 * library's buffer (it frees it) */
static bool decode_png(void *ud, const GhosttyAllocator *a, const uint8_t *data,
                       size_t len, GhosttySysImage *out) {
  (void)ud;
  unsigned char *rgba = NULL;
  int w = 0, h = 0;
  if (ctui_look_png_decode(data, len, &rgba, &w, &h) != 0) {
    ctui_logf(E_WRN, "[CTUI_WM:TERM] - a PNG picture didn't decode\n");
    return false;
  }
  size_t n = (size_t)w * (size_t)h * 4u;
  uint8_t *buf = ghostty_alloc(a, n);
  if (buf) {
    memcpy(buf, rgba, n);
    *out = (GhosttySysImage){.width = (uint32_t)w,
                             .height = (uint32_t)h,
                             .data = buf,
                             .data_len = n};
  }
  free(rgba);
  return buf != NULL;
}

static uint64_t now_ms(void) {
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return (uint64_t)ts.tv_sec * 1000u + (uint64_t)ts.tv_nsec / 1000000u;
}

static void on_hold(GhosttyTerminal t, void *ud, bool held) {
  (void)t;
  CTUI_WM_TERM_VT *vt = ud;
  vt->held = held;
  vt->held_since = held ? now_ms() : 0;
}

static void on_reply(GhosttyTerminal t, void *ud, const uint8_t *data,
                     size_t n) {
  (void)t;
  CTUI_WM_TERM_VT *vt = ud;
  if (vt->hooks.reply) {
    vt->hooks.reply(vt->hooks.ctx, data, n);
  }
}

static void on_title(GhosttyTerminal t, void *ud) {
  CTUI_WM_TERM_VT *vt = ud;
  GhosttyString s = {0};
  if (!vt->hooks.title || ghostty_terminal_get(t, GHOSTTY_TERMINAL_DATA_TITLE,
                                               &s) != GHOSTTY_SUCCESS) {
    return;
  }
  char buf[256];
  size_t n = s.len < sizeof buf - 1 ? s.len : sizeof buf - 1;
  memcpy(buf, s.ptr, n);
  buf[n] = '\0';
  vt->hooks.title(vt->hooks.ctx, buf);
}

/* a program's clipboard write: the standard clipboard's, as one set of
 * representations (the selection and primary ones aren't served) */
static void on_clip(GhosttyTerminal t, void *ud,
                    const GhosttyClipboardWrite *w) {
  (void)t;
  CTUI_WM_TERM_VT *vt = ud;
  GhosttyClipboardWriteReply r = GHOSTTY_INIT_SIZED(GhosttyClipboardWriteReply);
  r.result = GHOSTTY_CLIPBOARD_WRITE_RESULT_UNSUPPORTED;
  CTUI_WM_TERM_VT_CLIP items[8];
  int n = 0;
  char *mimes = NULL; /* the MIME names NUL-ended, side by side */
  if (vt->hooks.clip && w->location == GHOSTTY_CLIPBOARD_LOCATION_STANDARD &&
      w->contents_len <= 8) {
    size_t total = 0;
    for (size_t i = 0; i < w->contents_len; i++) {
      total += w->contents[i].mime.len + 1;
    }
    mimes = malloc(total ? total : 1);
    for (size_t i = 0, at = 0; mimes && i < w->contents_len; i++) {
      const GhosttyClipboardContent *c = &w->contents[i];
      memcpy(mimes + at, c->mime.ptr, c->mime.len);
      mimes[at + c->mime.len] = '\0';
      items[n++] = (CTUI_WM_TERM_VT_CLIP){mimes + at, (const char *)c->data.ptr,
                                          c->data.len};
      at += c->mime.len + 1;
    }
    if (mimes) {
      r.result = vt->hooks.clip(vt->hooks.ctx, items, n) == 0
                     ? GHOSTTY_CLIPBOARD_WRITE_RESULT_SUCCESS
                     : GHOSTTY_CLIPBOARD_WRITE_RESULT_IO_ERROR;
    }
  }
  free(mimes);
  w->reply(w, &r);
}

static GhosttyColorRgb rgb_of(uint32_t c) {
  return (GhosttyColorRgb){(uint8_t)(c >> 16), (uint8_t)(c >> 8), (uint8_t)c};
}

static void set_palette(CTUI_WM_TERM_VT *vt, const uint32_t *pal) {
  GhosttyColorRgb p[256];
  if (ghostty_terminal_get(vt->t, GHOSTTY_TERMINAL_DATA_COLOR_PALETTE_DEFAULT,
                           p) == GHOSTTY_SUCCESS) {
    for (int i = 0; i < 16; i++) {
      p[i] = rgb_of(pal[i]);
    }
    ghostty_terminal_set(vt->t, GHOSTTY_TERMINAL_OPT_COLOR_PALETTE, p);
  }
  GhosttyColorRgb fg = rgb_of(pal[16]), bg = rgb_of(pal[17]);
  ghostty_terminal_set(vt->t, GHOSTTY_TERMINAL_OPT_COLOR_FOREGROUND, &fg);
  ghostty_terminal_set(vt->t, GHOSTTY_TERMINAL_OPT_COLOR_BACKGROUND, &bg);
}

static int alloc_grid(CTUI_WM_TERM_VT *vt, int rows, int cols) {
  size_t n = (size_t)(rows + 1) * (size_t)cols;
  CTUI_CELL *g = calloc(n, sizeof *g);
  if (!g) {
    return -1;
  }
  for (size_t i = 0; i < n; i++) {
    g[i].ch = ' ';
  }
  unsigned char *m = calloc(n, 1);
  if (!m) {
    free(g);
    return -1;
  }
  free(vt->grid);
  free(vt->marks);
  vt->grid = g;
  vt->marks = m;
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
  GhosttyTerminalModeConfig gc = {.mode = GHOSTTY_MODE_GRAPHEME_CLUSTER,
                                  .value = true};
  ghostty_terminal_set(vt->t, GHOSTTY_TERMINAL_OPT_MODE_DEFAULT, &gc);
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
static void vt_write(void *ctx, const uint8_t *p, size_t n) {
  if (n) {
    ghostty_terminal_vt_write(((CTUI_WM_TERM_VT *)ctx)->t, p, n);
  }
}

/* what isn't OSC 72 on: kitty's OSC 22 ("=grab", which ctui's apps send)
 * as the bare name */
static void vt_rest(void *ctx, const uint8_t *p, size_t n) {
  CTUI_WM_TERM_VT *vt = ctx;
  if (n) {
    ctui_wm_term_osc22(&vt->osc22, p, n, vt_write, vt);
  }
}

static void vt_dnd(void *ctx, const char *body, size_t n) {
  CTUI_WM_TERM_VT *vt = ctx;
  if (vt->hooks.dnd) {
    vt->hooks.dnd(vt->hooks.ctx, body, n);
  }
}

void ctui_wm_term_vt_feed(CTUI_WM_TERM_VT *vt, const void *data, size_t n) {
  ctui_wm_term_osc72(&vt->osc72, data, n, vt_rest, vt_dnd, vt);
}

int ctui_wm_term_vt_resize(CTUI_WM_TERM_VT *vt, int rows, int cols, int cw,
                           int ch) {
  if (rows < 1 || cols < 1) {
    return -1;
  }
  vt->cw = cw;
  vt->ch = ch;
  if (ghostty_terminal_resize(vt->t, (uint16_t)cols, (uint16_t)rows,
                              (uint32_t)(cw > 0 ? cw : 0),
                              (uint32_t)(ch > 0 ? ch : 0)) != GHOSTTY_SUCCESS) {
    return -1;
  }
  if ((rows != vt->rows || cols != vt->cols) && alloc_grid(vt, rows, cols)) {
    return -1;
  }
  vt->images_dirty = 1;
  return 0;
}

/* a colour into the cell: its own or the default (has = 0) */
static void put_colours(CTUI_CELL *c, int has_fg, GhosttyColorRgb fg,
                        int has_bg, GhosttyColorRgb bg) {
  if (!has_bg) {
    c->bg = CTUI_COLOR_DEFAULT;
    c->fg = CTUI_COLOR_DEFAULT;
    if (has_fg) {
      c->color_mode = CTUI_COLOR_MODE_RGB_FG;
      c->fg_r = fg.r, c->fg_g = fg.g, c->fg_b = fg.b;
    }
    return;
  }
  c->color_mode = CTUI_COLOR_MODE_RGB;
  c->fg_r = fg.r, c->fg_g = fg.g, c->fg_b = fg.b;
  c->bg_r = bg.r, c->bg_g = bg.g, c->bg_b = bg.b;
}

/* libghostty's underline (4:N) as ctui's: the attr bits, its style */
static unsigned ul_attr(int ul) {
  switch (ul) {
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

static void draw_cell(CTUI_WM_TERM_VT *vt, CTUI_CELL *c) {
  GhosttyCell raw = 0;
  GhosttyCellWide wide = GHOSTTY_CELL_WIDE_NARROW;
  ghostty_render_state_row_cells_get(
      vt->cells, GHOSTTY_RENDER_STATE_ROW_CELLS_DATA_RAW, &raw);
  ghostty_cell_get(raw, GHOSTTY_CELL_DATA_WIDE, &wide);
  memset(c, 0, sizeof *c);
  if (wide == GHOSTTY_CELL_WIDE_SPACER_TAIL) {
    c->ch = CTUI_CELL_CONT;
    return;
  }
  uint32_t cp[16];
  GhosttyCodepointBuffer g = {.ptr = cp, .cap = 16};
  if (wide == GHOSTTY_CELL_WIDE_SPACER_HEAD ||
      ghostty_render_state_row_cells_get(
          vt->cells, GHOSTTY_RENDER_STATE_ROW_CELLS_DATA_GRAPHEMES_BUF, &g) !=
          GHOSTTY_SUCCESS ||
      g.len == 0) {
    c->ch = ' ';
  } else if (cp[0] == CTUI_WM_TERM_PLACEHOLDER) {
    /* a picture's placeholder: the picture draws there, not the glyph */
    c->ch = ' ';
  } else if (g.len == 1) {
    c->ch = cp[0];
  } else {
    char u[96];
    size_t n = 0;
    for (size_t i = 0; i < g.len && i < 16 && n + 4 < sizeof u; i++) {
      n += (size_t)ctui_utf8_encode(cp[i], u + n);
    }
    u[n] = '\0'; /* the cluster reader looks at the byte past the end */
    int w = 0;
    ctui_utf8_cluster(u, n, &c->ch, &w);
  }

  GhosttyColorRgb fg = vt->fg, bg = vt->bg;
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
    c->attr =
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
      c->ul_mode = CTUI_COLOR_MODE_256;
      c->ul_r = st.underline_color.value.palette;
    } else if (st.underline_color.tag == GHOSTTY_STYLE_COLOR_RGB) {
      c->ul_mode = CTUI_COLOR_MODE_RGB;
      c->ul_r = st.underline_color.value.rgb.r;
      c->ul_g = st.underline_color.value.rgb.g;
      c->ul_b = st.underline_color.value.rgb.b;
    }
    if (st.flags & GHOSTTY_STYLE_FLAG_INVISIBLE) {
      c->ch = ' ';
    }
    if (st.flags & GHOSTTY_STYLE_FLAG_INVERSE) {
      GhosttyColorRgb t = fg;
      fg = bg;
      bg = t;
      has_fg = has_bg = 1;
    }
  }
  put_colours(c, has_fg, fg, has_bg, bg);
}

static void mark_matches(CTUI_WM_TERM_VT *vt);

const CTUI_CELL *ctui_wm_term_vt_cells(CTUI_WM_TERM_VT *vt, int *changed,
                                       int *crow, int *ccol) {
  *changed = 0;
  if (vt->held && now_ms() - vt->held_since < CTUI_WM_TERM_HOLD_MS) {
    *crow = *ccol = -1;
    return vt->grid;
  }
  GhosttyKittyGraphics kg = NULL;
  uint64_t next = 0, now = now_ms();
  vt->frame_due = -1;
  if (ghostty_terminal_get(vt->t, GHOSTTY_TERMINAL_DATA_KITTY_GRAPHICS, &kg) ==
          GHOSTTY_SUCCESS &&
      ghostty_kitty_graphics_animation_tick(kg, now, &next) ==
          GHOSTTY_SUCCESS) {
    vt->frame_due = next > now ? (long)(next - now) : 0;
  }
  ghostty_render_state_update(vt->rs, vt->t);
  GhosttyRenderStateDirty d = GHOSTTY_RENDER_STATE_DIRTY_FALSE;
  ghostty_render_state_get(vt->rs, GHOSTTY_RENDER_STATE_DATA_DIRTY, &d);
  if ((d != GHOSTTY_RENDER_STATE_DIRTY_FALSE || vt->redraw) &&
      ghostty_render_state_get(vt->rs, GHOSTTY_RENDER_STATE_DATA_ROW_ITERATOR,
                               &vt->it) == GHOSTTY_SUCCESS) {
    int full = d == GHOSTTY_RENDER_STATE_DIRTY_FULL || vt->redraw;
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
  bool vis = false, has = false;
  uint16_t cx = 0, cy = 0;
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

static GhosttyKey key_of_ascii(uint32_t c, int *shifted) {
  static const char row_shift[] = "~!@#$%^&*()_+{}|:\"<>?";
  static const char row_base[] = "`1234567890-=[]\\;',./";
  *shifted = 0;
  if (c >= 'A' && c <= 'Z') {
    *shifted = 1;
    c += 'a' - 'A';
  }
  const char *s = c ? strchr(row_shift, (int)c) : NULL;
  if (s) {
    *shifted = 1;
    c = (uint32_t)(unsigned char)row_base[s - row_shift];
  }
  if (c >= 'a' && c <= 'z') {
    return (GhosttyKey)(GHOSTTY_KEY_A + (int)(c - 'a'));
  }
  if (c >= '1' && c <= '9') {
    return (GhosttyKey)(GHOSTTY_KEY_DIGIT_1 + (int)(c - '1'));
  }
  switch (c) {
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

static GhosttyKey key_of_type(CTUI_KEYTYPE t) {
  switch (t) {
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
    if (t >= CTUI_KEY_F1 && t <= CTUI_KEY_F12) {
      return (GhosttyKey)(GHOSTTY_KEY_F1 + (int)(t - CTUI_KEY_F1));
    }
    return GHOSTTY_KEY_UNIDENTIFIED;
  }
}

static GhosttyMods mods_of(unsigned m) {
  return (GhosttyMods)(((m & CTUI_MOD_SHIFT) ? GHOSTTY_MODS_SHIFT : 0) |
                       ((m & CTUI_MOD_CTRL) ? GHOSTTY_MODS_CTRL : 0) |
                       ((m & CTUI_MOD_ALT) ? GHOSTTY_MODS_ALT : 0));
}

size_t ctui_wm_term_vt_key(CTUI_WM_TERM_VT *vt,
                           const CTUI_KEYPRESS_EVENT_DATA *k, int release,
                           char *out, size_t cap) {
  unsigned mods = k->mods;
  GhosttyKey key = GHOSTTY_KEY_UNIDENTIFIED;
  uint32_t text = 0, unshifted = 0;
  if (k->type == CTUI_KEY_CHAR) {
    uint32_t c = k->ch;
    if (c == 0x7f) {
      key = GHOSTTY_KEY_BACKSPACE;
    } else if (c < 0x20) {
      /* a legacy terminal's ctrl+letter: the raw control byte */
      switch (c) {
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
        unshifted = c + 0x60;
        int sh = 0;
        key = key_of_ascii(unshifted, &sh);
        mods |= CTUI_MOD_CTRL;
        break;
      }
    } else {
      int sh = 0;
      uint32_t base = k->base ? k->base : c;
      key = base < 0x80 ? key_of_ascii(base, &sh) : GHOSTTY_KEY_UNIDENTIFIED;
      if (sh && !(k->base)) {
        mods |= CTUI_MOD_SHIFT;
      }
      text = c;
      unshifted = base >= 'A' && base <= 'Z' ? base + ('a' - 'A') : base;
      if (sh && base < 0x80 && !(base >= 'A' && base <= 'Z')) {
        unshifted = 0; /* a shifted symbol: the key's own is the digit's */
      }
    }
  } else {
    key = key_of_type(k->type);
    if (k->type == CTUI_KEY_BACKTAB) {
      mods |= CTUI_MOD_SHIFT;
    }
  }
  if (key == GHOSTTY_KEY_UNIDENTIFIED && !text) {
    return 0;
  }

  char u[8];
  int un = text && !(mods & CTUI_MOD_CTRL) ? ctui_utf8_encode(text, u) : 0;
  ghostty_key_event_set_action(vt->key, release     ? GHOSTTY_KEY_ACTION_RELEASE
                                        : k->repeat ? GHOSTTY_KEY_ACTION_REPEAT
                                                    : GHOSTTY_KEY_ACTION_PRESS);
  ghostty_key_event_set_key(vt->key, key);
  ghostty_key_event_set_mods(vt->key, mods_of(mods));
  ghostty_key_event_set_consumed_mods(
      vt->key,
      (GhosttyMods)(un && (mods & CTUI_MOD_SHIFT) ? GHOSTTY_MODS_SHIFT : 0));
  ghostty_key_event_set_utf8(vt->key,
                             (GhosttyString){(const uint8_t *)u, (size_t)un});
  ghostty_key_event_set_unshifted_codepoint(vt->key, unshifted);
  ghostty_key_encoder_set_from_terminal(vt->keys, vt->t);
  size_t n = 0;
  if (ghostty_key_encoder_encode(vt->keys, vt->key, (uint8_t *)out, cap, &n) !=
      GHOSTTY_SUCCESS) {
    return 0;
  }
  if (n && !release) {
    GhosttyTerminalScrollViewport b = {
        .tag = GHOSTTY_TERMINAL_SCROLL_VIEWPORT_BOTTOM};
    ghostty_terminal_scroll_viewport(vt->t, b);
  }
  return n;
}

/* --- the mouse --- */

const CTUI_CELL *ctui_wm_term_vt_below(const CTUI_WM_TERM_VT *vt) {
  return vt->below ? vt->grid + (size_t)vt->rows * (size_t)vt->cols : NULL;
}

int ctui_wm_term_vt_back(CTUI_WM_TERM_VT *vt, int *most) {
  GhosttyTerminalScrollbar sb = {0, 0, 0};
  ghostty_terminal_get(vt->t, GHOSTTY_TERMINAL_DATA_SCROLLBAR, &sb);
  uint64_t end = sb.total > sb.len ? sb.total - sb.len : 0;
  if (most) {
    *most = end > 0x7fffffff ? 0x7fffffff : (int)end;
  }
  return sb.offset < end ? (int)(end - sb.offset) : 0;
}

int ctui_wm_term_vt_tracking(CTUI_WM_TERM_VT *vt) {
  bool tracking = false;
  ghostty_terminal_get(vt->t, GHOSTTY_TERMINAL_DATA_MOUSE_TRACKING, &tracking);
  return tracking;
}

void ctui_wm_term_vt_scroll(CTUI_WM_TERM_VT *vt, int delta) {
  vt->images_dirty = 1;
  GhosttyTerminalScrollViewport b = {
      .tag = GHOSTTY_TERMINAL_SCROLL_VIEWPORT_DELTA, .value = {.delta = delta}};
  ghostty_terminal_scroll_viewport(vt->t, b);
}

size_t ctui_wm_term_vt_mouse(CTUI_WM_TERM_VT *vt,
                             const CTUI_MOUSE_EVENT_DATA *m, int row, int col,
                             int px, int py, int cw, int ch, int *scrolled,
                             char *out, size_t cap) {
  *scrolled = 0;
  bool tracking = false;
  ghostty_terminal_get(vt->t, GHOSTTY_TERMINAL_DATA_MOUSE_TRACKING, &tracking);
  if (!tracking) {
    /* the history: 3 lines a click, one per 40 of a fine scroll */
    int by = ctui_scroll_lines(&vt->scroll_acc, m, 3);
    if (by) {
      ctui_wm_term_vt_scroll(vt, by);
      *scrolled = 1;
    }
    return 0;
  }
  int wheel = m->action == CTUI_MOUSE_SCROLL_UP     ? -1
              : m->action == CTUI_MOUSE_SCROLL_DOWN ? 1
                                                    : 0;
  int wheels = wheel ? 1 : 0;
  if (m->action == CTUI_MOUSE_SCROLL) {
    /* a program only knows wheel clicks: one per click's worth, so it
     * scrolls as fast as with a plain wheel */
    int n = ctui_scroll_clicks(&vt->wheel_acc, m->scroll_y);
    if (!n) {
      return 0;
    }
    wheel = n < 0 ? -1 : 1;
    wheels = n < 0 ? -n : n;
  }
  cw = cw > 0 ? cw : 8;
  ch = ch > 0 ? ch : 16;
  GhosttyMouseEncoderSize sz = GHOSTTY_INIT_SIZED(GhosttyMouseEncoderSize);
  sz.screen_width = (uint32_t)(vt->cols * cw);
  sz.screen_height = (uint32_t)(vt->rows * ch);
  sz.cell_width = (uint32_t)cw;
  sz.cell_height = (uint32_t)ch;
  ghostty_mouse_encoder_set_from_terminal(vt->mouse, vt->t);
  ghostty_mouse_encoder_set(vt->mouse, GHOSTTY_MOUSE_ENCODER_OPT_SIZE, &sz);

  GhosttyMouseButton b = GHOSTTY_MOUSE_BUTTON_UNKNOWN;
  GhosttyMouseAction a = GHOSTTY_MOUSE_ACTION_PRESS;
  if (wheel) {
    b = wheel < 0 ? GHOSTTY_MOUSE_BUTTON_FOUR : GHOSTTY_MOUSE_BUTTON_FIVE;
  } else {
    static const GhosttyMouseButton buttons[] = {
        GHOSTTY_MOUSE_BUTTON_LEFT, GHOSTTY_MOUSE_BUTTON_MIDDLE,
        GHOSTTY_MOUSE_BUTTON_RIGHT, GHOSTTY_MOUSE_BUTTON_EIGHT,
        GHOSTTY_MOUSE_BUTTON_NINE};
    if (m->button >= 0 && m->button < 5) {
      b = buttons[m->button];
    }
    a = m->action == CTUI_MOUSE_RELEASE  ? GHOSTTY_MOUSE_ACTION_RELEASE
        : m->action == CTUI_MOUSE_MOTION ? GHOSTTY_MOUSE_ACTION_MOTION
                                         : GHOSTTY_MOUSE_ACTION_PRESS;
  }
  if (a == GHOSTTY_MOUSE_ACTION_PRESS && !wheel) {
    vt->mouse_held = 1;
  } else if (a == GHOSTTY_MOUSE_ACTION_RELEASE) {
    vt->mouse_held = 0;
  }
  bool held = vt->mouse_held;
  ghostty_mouse_encoder_set(
      vt->mouse, GHOSTTY_MOUSE_ENCODER_OPT_ANY_BUTTON_PRESSED, &held);
  ghostty_mouse_event_set_action(vt->mev, a);
  if (b == GHOSTTY_MOUSE_BUTTON_UNKNOWN) {
    ghostty_mouse_event_clear_button(vt->mev);
  } else {
    ghostty_mouse_event_set_button(vt->mev, b);
  }
  ghostty_mouse_event_set_mods(vt->mev, mods_of(m->mods));
  GhosttyMousePosition pos = {(float)(px >= 0 ? px : col * cw + cw / 2),
                              (float)(py >= 0 ? py : row * ch + ch / 2)};
  ghostty_mouse_event_set_position(vt->mev, pos);
  size_t n = 0;
  for (int i = 0; i < (wheels ? wheels : 1); i++) {
    /* a fine scroll's several clicks: as many reports as fit */
    size_t one = 0;
    if (ghostty_mouse_encoder_encode(vt->mouse, vt->mev, (uint8_t *)out + n,
                                     cap - n, &one) != GHOSTTY_SUCCESS) {
      break;
    }
    n += one;
  }
  return n;
}

size_t ctui_wm_term_vt_text(CTUI_WM_TERM_VT *vt, char *out, size_t cap) {
  int changed, cr, cc;
  const CTUI_CELL *g = ctui_wm_term_vt_cells(vt, &changed, &cr, &cc);
  size_t n = 0;
  for (int y = 0; y < vt->rows; y++) {
    size_t line = n;
    for (int x = 0; x < vt->cols; x++) {
      uint32_t c = g[(size_t)y * (size_t)vt->cols + (size_t)x].ch;
      if (c == CTUI_CELL_CONT) {
        continue;
      }
      int k = 0;
      const uint32_t one[1] = {c};
      const uint32_t *cl = ctui_cell_cluster(c, &k);
      if (!cl) {
        cl = one;
        k = 1;
      }
      for (int i = 0; i < k; i++) {
        if (n + 5 >= cap) {
          return n;
        }
        n += (size_t)ctui_utf8_encode(cl[i], out + n);
      }
    }
    while (n > line && out[n - 1] == ' ') {
      n--;
    }
    if (n + 2 >= cap) {
      break;
    }
    out[n++] = '\n';
  }
  if (n < cap) {
    out[n] = '\0';
  }
  return n;
}

/* --- selecting --- */

static int ref_at(CTUI_WM_TERM_VT *vt, int row, int col, GhosttyGridRef *ref) {
  row = row < 0 ? 0 : row >= vt->rows ? vt->rows - 1 : row;
  col = col < 0 ? 0 : col >= vt->cols ? vt->cols - 1 : col;
  GhosttyPoint p = {
      .tag = GHOSTTY_POINT_TAG_VIEWPORT,
      .value = {.coordinate = {.x = (uint16_t)col, .y = (uint32_t)row}}};
  memset(ref, 0, sizeof *ref);
  return ghostty_terminal_grid_ref(vt->t, p, ref) == GHOSTTY_SUCCESS ? 0 : -1;
}

void ctui_wm_term_vt_select(CTUI_WM_TERM_VT *vt, int what, int row, int col,
                            int px, int py, int cw, int ch, uint64_t t_ns) {
  cw = cw > 0 ? cw : 8;
  ch = ch > 0 ? ch : 16;
  GhosttyGridRef ref;
  if (ref_at(vt, row, col, &ref) != 0) {
    return;
  }
  GhosttySelectionGestureEvent ev = vt->gev[what];
  ghostty_selection_gesture_event_set(
      ev, GHOSTTY_SELECTION_GESTURE_EVENT_OPT_REF, &ref);
  if (what != CTUI_WM_TERM_SEL_RELEASE) {
    GhosttySurfacePosition pos = {px >= 0 ? px : col * cw + cw / 2,
                                  py >= 0 ? py : row * ch + ch / 2};
    ghostty_selection_gesture_event_set(
        ev, GHOSTTY_SELECTION_GESTURE_EVENT_OPT_POSITION, &pos);
  }
  if (what == CTUI_WM_TERM_SEL_PRESS) {
    ghostty_selection_gesture_event_set(
        ev, GHOSTTY_SELECTION_GESTURE_EVENT_OPT_TIME_NS, &t_ns);
  } else if (what == CTUI_WM_TERM_SEL_DRAG) {
    GhosttySelectionGestureGeometry geo = {.columns = (uint32_t)vt->cols,
                                           .cell_width = (uint32_t)cw,
                                           .padding_left = 0,
                                           .screen_height =
                                               (uint32_t)(vt->rows * ch)};
    ghostty_selection_gesture_event_set(
        ev, GHOSTTY_SELECTION_GESTURE_EVENT_OPT_GEOMETRY, &geo);
  }
  GhosttySelection sel;
  memset(&sel, 0, sizeof sel);
  GhosttyResult r =
      ghostty_selection_gesture_event(vt->gesture, vt->t, ev, &sel);
  if (r == GHOSTTY_SUCCESS) {
    ghostty_terminal_set(vt->t, GHOSTTY_TERMINAL_OPT_SELECTION, &sel);
  } else if (what == CTUI_WM_TERM_SEL_PRESS) {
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
  GhosttyFormatter f = NULL;
  if (ghostty_formatter_terminal_new(NULL, &f, vt->t) != GHOSTTY_SUCCESS) {
    return NULL;
  }
  GhosttyFormatterFormat emit = GHOSTTY_FORMATTER_FORMAT_PLAIN;
  bool yes = true;
  ghostty_formatter_set(f, GHOSTTY_FORMATTER_OPT_EMIT, &emit);
  ghostty_formatter_set(f, GHOSTTY_FORMATTER_OPT_TRIM, &yes);
  ghostty_formatter_set(f, GHOSTTY_FORMATTER_OPT_UNWRAP, &yes);
  ghostty_formatter_set(f, GHOSTTY_FORMATTER_OPT_SELECTION, &sel);
  uint8_t *buf = NULL;
  size_t n = 0;
  char *out = NULL;
  if (ghostty_formatter_format_alloc(f, NULL, &buf, &n) == GHOSTTY_SUCCESS &&
      n > 0 && (out = malloc(n + 1))) {
    memcpy(out, buf, n);
    out[n] = '\0';
    *len = n;
  }
  if (buf) {
    ghostty_free(NULL, buf, n);
  }
  ghostty_formatter_free(f);
  return out;
}

/* --- pasting, focus, the pointer --- */

static int mode_on(CTUI_WM_TERM_VT *vt, GhosttyMode m) {
  GhosttyTerminalModeConfig c = {.mode = m, .value = false};
  return ghostty_terminal_get(vt->t, GHOSTTY_TERMINAL_DATA_MODE, &c) ==
             GHOSTTY_SUCCESS &&
         c.value;
}

size_t ctui_wm_term_vt_paste(CTUI_WM_TERM_VT *vt, char *data, size_t n,
                             char **out) {
  *out = NULL;
  bool br = mode_on(vt, GHOSTTY_MODE_BRACKETED_PASTE);
  size_t need = 0;
  GhosttyResult r = ghostty_paste_encode(data, n, br, NULL, 0, &need);
  if (r != GHOSTTY_OUT_OF_SPACE || need == 0) {
    return 0;
  }
  uint8_t *b = malloc(need);
  size_t w = 0;
  if (!b || ghostty_paste_encode(data, n, br, b, need, &w) != GHOSTTY_SUCCESS) {
    free(b);
    return 0;
  }
  *out = (char *)b;
  GhosttyTerminalScrollViewport bottom = {
      .tag = GHOSTTY_TERMINAL_SCROLL_VIEWPORT_BOTTOM};
  ghostty_terminal_scroll_viewport(vt->t, bottom);
  return w;
}

size_t ctui_wm_term_vt_focus(CTUI_WM_TERM_VT *vt, int focused, char *out,
                             size_t cap) {
  size_t n = 0;
  if (!mode_on(vt, GHOSTTY_MODE_FOCUS_EVENT) ||
      ghostty_focus_encode(focused ? GHOSTTY_FOCUS_GAINED : GHOSTTY_FOCUS_LOST,
                           (uint8_t *)out, cap, &n) != GHOSTTY_SUCCESS) {
    return 0;
  }
  return n;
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
  GhosttyMouseShape s = GHOSTTY_MOUSE_SHAPE_DEFAULT;
  ghostty_terminal_get(vt->t, GHOSTTY_TERMINAL_DATA_MOUSE_SHAPE, &s);
  return (size_t)s < sizeof names / sizeof *names ? names[s] : "text";
}

/* --- searching --- */

static void mark_span(CTUI_WM_TERM_VT *vt, const GhosttySelection *m,
                      unsigned char mark) {
  GhosttyPointCoordinate a, b;
  if (ghostty_terminal_point_from_grid_ref(vt->t, &m->start,
                                           GHOSTTY_POINT_TAG_VIEWPORT,
                                           &a) != GHOSTTY_SUCCESS ||
      ghostty_terminal_point_from_grid_ref(
          vt->t, &m->end, GHOSTTY_POINT_TAG_VIEWPORT, &b) != GHOSTTY_SUCCESS) {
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
    GhosttyString n = {(const uint8_t *)needle, strlen(needle)};
    ghostty_search_set(vt->search, GHOSTTY_SEARCH_OPT_NEEDLE, &n);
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
  bool b = false;
  ghostty_render_state_get(vt->rs, GHOSTTY_RENDER_STATE_DATA_CURSOR_BLINKING,
                           &b);
  return b;
}

/* --- pictures --- */

int ctui_wm_term_vt_clip(CTUI_WM_TERM_VT_IMAGE *im, long X0, long Y0, long pw,
                         long ph, int rows, int cols, int cw, int ch) {
  if (pw <= 0 || ph <= 0 || cw <= 0 || ch <= 0 || im->sw <= 0 || im->sh <= 0) {
    return -1;
  }
  long W = (long)cols * cw, H = (long)rows * ch;
  long x0 = X0 > 0 ? X0 : 0, y0 = Y0 > 0 ? Y0 : 0;
  long x1 = X0 + pw < W ? X0 + pw : W, y1 = Y0 + ph < H ? Y0 + ph : H;
  if (x1 <= x0 || y1 <= y0) {
    return -1;
  }
  /* the source part the visible rect shows, at least a pixel */
  double fx = (double)im->sw / (double)pw, fy = (double)im->sh / (double)ph;
  int sx = im->sx + (int)((double)(x0 - X0) * fx);
  int sy = im->sy + (int)((double)(y0 - Y0) * fy);
  int sx1 = im->sx + (int)((double)(x1 - X0) * fx + 0.5);
  int sy1 = im->sy + (int)((double)(y1 - Y0) * fy + 0.5);
  sx1 = sx1 > im->sx + im->sw ? im->sx + im->sw : sx1;
  sy1 = sy1 > im->sy + im->sh ? im->sy + im->sh : sy1;
  im->sx = sx;
  im->sy = sy;
  im->sw = sx1 > sx ? sx1 - sx : 1;
  im->sh = sy1 > sy ? sy1 - sy : 1;
  im->col = (int)(x0 / cw);
  im->row = (int)(y0 / ch);
  im->x = (int)(x0 - (long)im->col * cw);
  im->y = (int)(y0 - (long)im->row * ch);
  im->w = (int)(x1 - x0);
  im->h = (int)(y1 - y0);
  im->cols = (int)((x1 + cw - 1) / cw) - im->col;
  im->rows = (int)((y1 + ch - 1) / ch) - im->row;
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
  int n = 0;
  while (ghostty_render_state_image_iterator_next(vt->imgs)) {
    GhosttyImageProtocol proto = GHOSTTY_IMAGE_PROTOCOL_KITTY;
    uint32_t id = 0, pid = 0, gw = 0, gh = 0, ox = 0, oy = 0, pw = 0, ph = 0,
             sx = 0, sy = 0, sw = 0, sh = 0;
    int32_t z = 0, vcol = 0, vrow = 0;
    uint64_t igen = 0;
    GhosttyRenderStateImageIterator it = vt->imgs;
    ghostty_render_state_image_get(it, GHOSTTY_RENDER_STATE_IMAGE_DATA_PROTOCOL,
                                   &proto);
    if (proto != GHOSTTY_IMAGE_PROTOCOL_KITTY ||
        ghostty_render_state_image_get(it,
                                       GHOSTTY_RENDER_STATE_IMAGE_DATA_IMAGE_ID,
                                       &id) != GHOSTTY_SUCCESS) {
      continue;
    }
    ghostty_render_state_image_get(
        it, GHOSTTY_RENDER_STATE_IMAGE_DATA_IMAGE_GENERATION, &igen);
    ghostty_render_state_image_get(
        it, GHOSTTY_RENDER_STATE_IMAGE_DATA_KITTY_PLACEMENT_ID, &pid);
    ghostty_render_state_image_get(it, GHOSTTY_RENDER_STATE_IMAGE_DATA_Z, &z);
    ghostty_render_state_image_get(
        it, GHOSTTY_RENDER_STATE_IMAGE_DATA_VIEWPORT_COL, &vcol);
    ghostty_render_state_image_get(
        it, GHOSTTY_RENDER_STATE_IMAGE_DATA_VIEWPORT_ROW, &vrow);
    ghostty_render_state_image_get(
        it, GHOSTTY_RENDER_STATE_IMAGE_DATA_GRID_COLS, &gw);
    ghostty_render_state_image_get(
        it, GHOSTTY_RENDER_STATE_IMAGE_DATA_GRID_ROWS, &gh);
    ghostty_render_state_image_get(
        it, GHOSTTY_RENDER_STATE_IMAGE_DATA_CELL_OFFSET_X, &ox);
    ghostty_render_state_image_get(
        it, GHOSTTY_RENDER_STATE_IMAGE_DATA_CELL_OFFSET_Y, &oy);
    ghostty_render_state_image_get(
        it, GHOSTTY_RENDER_STATE_IMAGE_DATA_PIXEL_WIDTH, &pw);
    ghostty_render_state_image_get(
        it, GHOSTTY_RENDER_STATE_IMAGE_DATA_PIXEL_HEIGHT, &ph);
    ghostty_render_state_image_get(it, GHOSTTY_RENDER_STATE_IMAGE_DATA_SOURCE_X,
                                   &sx);
    ghostty_render_state_image_get(it, GHOSTTY_RENDER_STATE_IMAGE_DATA_SOURCE_Y,
                                   &sy);
    ghostty_render_state_image_get(
        it, GHOSTTY_RENDER_STATE_IMAGE_DATA_SOURCE_WIDTH, &sw);
    ghostty_render_state_image_get(
        it, GHOSTTY_RENDER_STATE_IMAGE_DATA_SOURCE_HEIGHT, &sh);
    (void)gw;
    (void)gh;
    CTUI_WM_TERM_VT_IMAGE im = {.id = id,
                                .placement = pid,
                                .gen = igen,
                                .sx = (int)sx,
                                .sy = (int)sy,
                                .sw = (int)sw,
                                .sh = (int)sh,
                                .z = z};
    long X0 = (long)vcol * vt->cw + ox, Y0 = (long)vrow * vt->ch + oy;
    if (ctui_wm_term_vt_clip(&im, X0, Y0, pw, ph, vt->rows, vt->cols, vt->cw,
                             vt->ch) != 0) {
      continue;
    }
    if (n < cap) {
      out[n] = im;
    }
    n++;
  }
  return n;
}

unsigned char *ctui_wm_term_vt_image_rgba(CTUI_WM_TERM_VT *vt,
                                          const CTUI_WM_TERM_VT_IMAGE *im,
                                          int *width, int *height) {
  GhosttyKittyGraphics kg = NULL;
  if (ghostty_terminal_get(vt->t, GHOSTTY_TERMINAL_DATA_KITTY_GRAPHICS, &kg) !=
      GHOSTTY_SUCCESS) {
    return NULL;
  }
  GhosttyKittyGraphicsImage img = ghostty_kitty_graphics_image(kg, im->id);
  uint32_t iw = 0, ih = 0;
  GhosttyKittyImageFormat fmt = GHOSTTY_KITTY_IMAGE_FORMAT_RGBA;
  GhosttyString px = {0};
  if (!img ||
      ghostty_kitty_graphics_image_get(img,
                                       GHOSTTY_KITTY_GRAPHICS_IMAGE_DATA_WIDTH,
                                       &iw) != GHOSTTY_SUCCESS ||
      ghostty_kitty_graphics_image_get(img,
                                       GHOSTTY_KITTY_GRAPHICS_IMAGE_DATA_HEIGHT,
                                       &ih) != GHOSTTY_SUCCESS ||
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
  int x0 = im->sx < 0 ? 0 : im->sx, y0 = im->sy < 0 ? 0 : im->sy;
  int x1 = im->sx + im->sw, y1 = im->sy + im->sh;
  x1 = x1 > (int)iw ? (int)iw : x1;
  y1 = y1 > (int)ih ? (int)ih : y1;
  if (!bpp || x1 <= x0 || y1 <= y0 ||
      px.len < (size_t)iw * (size_t)ih * (size_t)bpp) {
    return NULL;
  }
  int w = x1 - x0, h = y1 - y0;
  unsigned char *out = malloc((size_t)w * (size_t)h * 4u);
  if (!out) {
    return NULL;
  }
  for (int y = 0; y < h; y++) {
    const uint8_t *src =
        px.ptr + ((size_t)(y0 + y) * iw + (size_t)x0) * (size_t)bpp;
    unsigned char *dst = out + (size_t)y * (size_t)w * 4u;
    for (int x = 0; x < w; x++, src += bpp, dst += 4) {
      switch (bpp) {
      case 4:
        memcpy(dst, src, 4);
        break;
      case 3:
        dst[0] = src[0], dst[1] = src[1], dst[2] = src[2], dst[3] = 255;
        break;
      case 2:
        dst[0] = dst[1] = dst[2] = src[0], dst[3] = src[1];
        break;
      default:
        dst[0] = dst[1] = dst[2] = src[0], dst[3] = 255;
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
