#define _GNU_SOURCE
#include "vt.h"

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
  int mouse_held;         /* a button down: motion is a drag */
  GhosttyColorRgb fg, bg; /* the defaults, for inverse and lone colours */
  CTUI_CELL *grid;
  unsigned char *marks; /* CTUI_WM_TERM_MARK_* a cell, over the grid */
  int redraw;           /* every row again (a resize, the marks moved) */
  int held;             /* the program holds its output (mode 2026) */
  uint64_t held_since;  /* ms */
  GhosttySelectionGesture gesture;
  GhosttySelectionGestureEvent gev[3]; /* press, drag, release */
  GhosttySearch search;                /* a find bar's, NULL closed */
};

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
  CTUI_CELL *g = calloc((size_t)rows * (size_t)cols, sizeof *g);
  if (!g) {
    return -1;
  }
  for (int i = 0; i < rows * cols; i++) {
    g[i].ch = ' ';
  }
  unsigned char *m = calloc((size_t)rows * (size_t)cols, 1);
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
  ghostty_render_state_row_iterator_free(vt->it);
  ghostty_render_state_free(vt->rs);
  ghostty_terminal_free(vt->t);
  free(vt->grid);
  free(vt->marks);
  free(vt);
}

void ctui_wm_term_vt_feed(CTUI_WM_TERM_VT *vt, const void *data, size_t n) {
  ghostty_terminal_vt_write(vt->t, data, n);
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
                        (GHOSTTY_STYLE_UNDERLINE(st) !=
                                 GHOSTTY_SGR_UNDERLINE_NONE
                             ? CTUI_ATTR_UNDERLINE
                             : 0));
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
  ghostty_render_state_update(vt->rs, vt->t);
  GhosttyRenderStateDirty d = GHOSTTY_RENDER_STATE_DIRTY_FALSE;
  ghostty_render_state_get(vt->rs, GHOSTTY_RENDER_STATE_DATA_DIRTY, &d);
  if ((d != GHOSTTY_RENDER_STATE_DIRTY_FALSE || vt->redraw) &&
      ghostty_render_state_get(vt->rs, GHOSTTY_RENDER_STATE_DATA_ROW_ITERATOR,
                               &vt->it) == GHOSTTY_SUCCESS) {
    int full = d == GHOSTTY_RENDER_STATE_DIRTY_FULL || vt->redraw;
    memset(vt->marks, 0, (size_t)vt->rows * (size_t)vt->cols);
    /* every row: a dirty one's cells again, each its selection */
    for (int y = 0;
         y < vt->rows && ghostty_render_state_row_iterator_next(vt->it); y++) {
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

void ctui_wm_term_vt_scroll(CTUI_WM_TERM_VT *vt, int delta) {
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
  int wheel = m->action == CTUI_MOUSE_SCROLL_UP     ? -1
              : m->action == CTUI_MOUSE_SCROLL_DOWN ? 1
                                                    : 0;
  if (!tracking) {
    if (wheel) {
      ctui_wm_term_vt_scroll(vt, wheel * 3);
      *scrolled = 1;
    }
    return 0;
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
  if (ghostty_mouse_encoder_encode(vt->mouse, vt->mev, (uint8_t *)out, cap,
                                   &n) != GHOSTTY_SUCCESS) {
    return 0;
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
