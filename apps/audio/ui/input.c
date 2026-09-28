/* ctui-audio's keys and mouse: the cursor, selecting, zooming and
 * scrolling, play/stop, recording, opening and saving (ctui-files'
 * chooser, then the format), the dialogs' answers, the keys listed (?);
 * the editing keys are edit.c's */
#define _GNU_SOURCE

#include "audio_internal.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>

#define MIN_FPP (1.0 / 16) /* zoomed in: 16 px per frame */

static size_t g_anchor; /* where a shift+move or a drag started */
static int g_dragging;

static const char *const g_filters[] = {
    "Sound files\tglob:*.wav\tglob:*.flac\tglob:*.mp3\tglob:*.ogg\t"
    "glob:*.oga\tglob:*.opus\tglob:*.aiff\tglob:*.aif\tglob:*.w64\t"
    "glob:*.caf\tglob:*.au",
    "All files\tglob:*", NULL};

/* the keys box: one row per binding; "" as the key = a blank line; NULL
 * ends the first column (side by side on a wide terminal, else one above
 * the other). docs/audio.md has the same list: change both. */
static const struct {
  const char *key, *does;
} g_keys[] = {
    {"Space", "play / stop: the selection or from the cursor"},
    {"r", "record / stop: the take goes in at the cursor"},
    {"R", "arm / disarm: the input's level, nothing kept"},
    {"S", "pick what to record from"},
    {"", ""},
    {"\xe2\x86\x90 \xe2\x86\x92", "move the cursor a column (ctrl: ten)"},
    {"shift+\xe2\x86\x90 \xe2\x86\x92", "select from the cursor"},
    {"Home End", "cursor to the start / end (shift: select)"},
    {"PgUp PgDn", "scroll a screen"},
    {"+ -", "zoom in / out around the cursor"},
    {"f", "fit the whole take"},
    {"z", "zoom to the selection"},
    {"s", "waveform / spectrogram"},
    {"Esc", "clear the selection"},
    {"", ""},
    {"ctrl+o", "open a file"},
    {"ctrl+s", "save as"},
    {"q", "quit (asks if something isn't saved)"},
    {"? F1", "these keys"},
    {NULL, NULL},
    {"ctrl+x c v", "cut / copy / paste (in place of the selection)"},
    {"Del", "delete the selection"},
    {"g", "gain in dB (the selection, or all)"},
    {"n", "normalize to -1 dBFS (the selection, or all)"},
    {"i o", "fade in / out over the selection"},
    {"0", "silence the selection"},
    {"ctrl+a", "select all"},
    {"ctrl+z", "undo (ctrl+shift+z, ctrl+y: redo)"},
    {"", ""},
    {"click", "the cursor there; drag selects"},
    {"shift+click", "select from the cursor"},
    {"wheel", "scroll; ctrl+wheel zooms at the pointer"},
};

#define NKEYS (int)(sizeof g_keys / sizeof g_keys[0])

/* --- the view --- */

static size_t clampf(double f) {
  size_t n = ctui_wm_audio_frames();
  if (f <= 0) {
    return 0;
  }
  return f >= (double)n ? n : (size_t)llround(f);
}

static void view_clamp(void) {
  double n = (double)ctui_wm_audio_frames();
  double max_fpp = (n > 0 ? n : g_rate) / (g_lane_px > 0 ? g_lane_px : 1) * 4;
  g_fpp = g_fpp < MIN_FPP ? MIN_FPP : g_fpp > max_fpp ? max_fpp : g_fpp;
  double last = n - g_lane_px * g_fpp * 0.5; /* half a view past the end */
  g_from = g_from > last ? last : g_from;
  g_from = g_from < 0 ? 0 : g_from;
  g_fitted = 0;
  g_lanes_dirty = 1;
}

/* zoomed by factor, frame f staying at pixel x */
static void zoom_at(double factor, double f, double x) {
  g_fpp *= factor;
  g_from = f - x * g_fpp;
  view_clamp();
}

static void zoom_key(double factor) {
  double x = ((double)g_cursor - g_from) / g_fpp;
  if (x < 0 || x >= g_lane_px) {
    x = g_lane_px / 2.0; /* the cursor's out of sight: the middle */
  }
  zoom_at(factor, g_from + x * g_fpp, x);
}

static void zoom_selection(void) {
  if (g_sel_b <= g_sel_a) {
    ctui_wm_audio_msg(1, "Select something first");
    return;
  }
  double span = (double)(g_sel_b - g_sel_a);
  g_fpp = span * 1.1 / g_lane_px;
  g_from = (double)g_sel_a - span * 0.05;
  view_clamp();
}

static void scroll(double pixels) {
  g_from += pixels * g_fpp;
  view_clamp();
}

/* the document frame under a screen column */
static double frame_at_col(int col) {
  return g_from + ((double)(col - g_lanes_w.x) + 0.5) * g_cell_w * g_fpp;
}

/* the cursor to f; extend: the selection from the anchor to it */
static void cursor_to(size_t f, int extend) {
  if (extend) {
    if (g_sel_b <= g_sel_a) {
      g_anchor = g_cursor;
    }
    g_sel_a = f < g_anchor ? f : g_anchor;
    g_sel_b = f < g_anchor ? g_anchor : f;
  } else {
    g_sel_a = g_sel_b = 0;
  }
  g_cursor = f;
  g_lanes_dirty |= extend || g_sel_b > g_sel_a;
  ctui_wm_audio_follow(f);
}

/* --- open, save --- */

static void dir_of(const char *path, char *out, size_t cap) {
  const char *slash = strrchr(path, '/');
  if (!path[0] || !slash) {
    snprintf(out, cap, ".");
  } else {
    int n = slash > path ? (int)(slash - path) : 1; /* "/x": the root */
    snprintf(out, cap, "%.*s", n, path);
  }
}

static void open_file(void) {
  if (g_recording) {
    ctui_wm_audio_msg(1, "Recording: stop it first");
    return;
  }
  if (ctui_wm_audio_unsaved_ask(AUDIO_AFTER_OPEN)) {
    return;
  }
  char dir[4096], path[4096];
  dir_of(g_file, dir, sizeof dir);
  ctui_wm_audio_images_hide(); /* the chooser draws on this screen */
  int rc = ctui_wm_appshell_choose(&g_sh, "open", dir, NULL, "Open a sound",
                                   g_filters, path, sizeof path);
  g_lanes_dirty = 1;
  if (rc < 0) {
    ctui_wm_audio_msg(1, "Can't run ctui-files to pick a file");
  } else if (rc > 0) {
    ctui_wm_audio_open(path);
  }
}

/* --- a recording not saved --- */

static int g_after;      /* what the question was asked before */
static int g_discard_ok; /* answered Discard: the next open/quit goes on */
static char g_unsaved_text[256];

int ctui_wm_audio_unsaved_ask(int what) {
  if (!g_dirty || g_discard_ok) {
    g_discard_ok = 0;
    return 0;
  }
  char len[32];
  ctui_wm_audio_time(ctui_wm_audio_frames(), g_rate, len, sizeof len);
  int recorded = 0; /* a source with no file behind it */
  for (int i = 0; i < g_nsrc; i++) {
    recorded |= !g_src[i]->origin[0];
  }
  const char *slash = strrchr(g_file, '/');
  char what_s[160];
  if (recorded) {
    snprintf(what_s, sizeof what_s, "This recording (%s) isn't saved", len);
  } else {
    snprintf(what_s, sizeof what_s, "The changes to %s aren't saved",
             slash ? slash + 1 : g_file);
  }
  snprintf(g_unsaved_text, sizeof g_unsaved_text, "%s. %s drops %s.", what_s,
           what == AUDIO_AFTER_QUIT ? "Quitting" : "Opening another file",
           recorded ? "it" : "them");
  g_after = what;
  g_dlg_kind = AUDIO_DLG_UNSAVED;
  g_dlg.title = "Not saved";
  g_dlg.text = g_unsaved_text;
  g_dlg.buttons[0] = "Save\xe2\x80\xa6";
  g_dlg.buttons[1] = "Discard";
  g_dlg.buttons[2] = "Cancel";
  g_dlg.button_count = 3;
  g_dlg.focus = 0;
  g_dlg.width = 56;
  g_dlg.open = 1;
  return 1;
}

static void save_file(void) {
  if (!g_nsrc || g_loading || g_recording) {
    ctui_wm_audio_msg(1, g_loading     ? "Still reading the file"
                         : g_recording ? "Recording: stop it first"
                                       : "Nothing to save");
    return;
  }
  if (g_saving) {
    ctui_wm_audio_msg(1, "Already saving");
    return;
  }
  char dir[4096], name[1024], path[4096];
  dir_of(g_file, dir, sizeof dir);
  const char *slash = strrchr(g_file, '/');
  snprintf(name, sizeof name, "%s", slash ? slash + 1 : "take.flac");
  ctui_wm_audio_images_hide();
  int rc = ctui_wm_appshell_choose(&g_sh, "save", dir, name, "Save the take",
                                   g_filters, path, sizeof path);
  g_lanes_dirty = 1;
  if (rc < 0) {
    ctui_wm_audio_msg(1, "Can't run ctui-files to pick a name");
    return;
  }
  if (rc == 0) {
    return;
  }
  snprintf(g_save_path, sizeof g_save_path, "%s", path);
  g_dlg_kind = AUDIO_DLG_FORMAT;
  g_dlg.title = "Save as";
  g_dlg.text = g_save_path;
  for (int i = 0; i < CTUI_WM_AUDIO_FORMATS; i++) {
    g_dlg.buttons[i] = ctui_wm_audio_format_names[i];
  }
  g_dlg.buttons[CTUI_WM_AUDIO_FORMATS] = "Cancel";
  g_dlg.button_count = CTUI_WM_AUDIO_FORMATS + 1;
  g_dlg.focus = ctui_wm_audio_format_for(path);
  g_dlg.width = 72;
  g_dlg.open = 1;
}

/* the format dialog answered: button i, or -1 */
static void save_format(int i) {
  if (i < 0 || i >= CTUI_WM_AUDIO_FORMATS) {
    return;
  }
  /* the format's extension: added when there's none, in place of the
   * other one (a FLAC named .wav would mislead every other program) */
  const char *ext = i >= CTUI_WM_AUDIO_FLAC_24 ? ".flac" : ".wav";
  char *base = strrchr(g_save_path, '/');
  base = base ? base + 1 : g_save_path;
  char *dot = strrchr(base, '.');
  int known = dot && (!strcasecmp(dot, ".wav") || !strcasecmp(dot, ".flac"));
  if (known || !dot) {
    char picked[sizeof g_save_path];
    snprintf(picked, sizeof picked, "%s", g_save_path);
    if (known) {
      *dot = '\0';
    }
    size_t n = strlen(g_save_path);
    snprintf(g_save_path + n, sizeof g_save_path - n, "%s", ext);
    /* the chooser asked about the name picked, not this one */
    if (strcmp(picked, g_save_path) && access(g_save_path, F_OK) == 0) {
      const char *b = strrchr(g_save_path, '/');
      ctui_wm_audio_msg(1, "%s exists: not replaced, save under another name",
                        b ? b + 1 : g_save_path);
      return;
    }
  }
  ctui_wm_audio_save_start(g_save_path, i);
}

/* row i of the keys box, kw columns for the key, cut to w: its width */
static int key_row(char *out, size_t cap, int i, int kw) {
  if (!g_keys[i].key || !g_keys[i].does[0]) {
    snprintf(out, cap, "%s", "");
    return 0;
  }
  int pad = kw + 2 - ctui_utf8_width(g_keys[i].key);
  snprintf(out, cap, "%s%*s%s", g_keys[i].key, pad, "", g_keys[i].does);
  return ctui_utf8_width(out);
}

/* the keys, in the dialog: an aligned column of keys, then what each does;
 * the two groups side by side when the terminal is wide enough */
static void open_keys(void) {
  static char text[4096];
  int kw = 0, split = 0, w[2] = {0, 0};
  char row[160];
  for (int i = 0; i < NKEYS; i++) {
    if (!g_keys[i].key) {
      split = i;
      continue;
    }
    int k = ctui_utf8_width(g_keys[i].key);
    kw = k > kw ? k : kw;
  }
  for (int i = 0; i < NKEYS; i++) {
    int rw = key_row(row, sizeof row, i, kw);
    w[i > split] = rw > w[i > split] ? rw : w[i > split];
  }
  int two = g_dlg_w.w >= w[0] + 3 + w[1] + 6; /* the box's borders, padding */
  size_t n = 0;
  text[0] = '\0';
  if (two) {
    int left = split, right = NKEYS - split - 1;
    for (int r = 0; r < (left > right ? left : right) && n < sizeof text; r++) {
      char b[160] = "";
      int lw = r < left ? key_row(row, sizeof row, r, kw) : 0;
      if (r >= left) {
        row[0] = '\0';
      }
      if (r < right) {
        key_row(b, sizeof b, split + 1 + r, kw);
      }
      n +=
          (size_t)snprintf(text + n, sizeof text - n, "%s%s%*s%s",
                           r ? "\n" : "", row, b[0] ? w[0] - lw + 3 : 0, "", b);
    }
  } else {
    for (int i = 0; i < NKEYS && n < sizeof text; i++) {
      key_row(row, sizeof row, i, kw);
      n += (size_t)snprintf(text + n, sizeof text - n, "%s%s", i ? "\n" : "",
                            row);
    }
  }
  g_dlg_kind = AUDIO_DLG_KEYS;
  g_dlg.title = "Keys";
  g_dlg.text = text;
  g_dlg.buttons[0] = "Close";
  g_dlg.button_count = 1;
  g_dlg.focus = 0;
  g_dlg.width = two ? w[0] + 3 + w[1] : w[0] > w[1] ? w[0] : w[1];
  g_dlg.progress = -1;
  g_dlg.entry = NULL;
  g_dlg.open = 1;
  g_lanes_dirty = 1;
}

/* the dialog answered: button i, or -1 */
static void dlg_answer(int i) {
  switch (g_dlg_kind) {
  case AUDIO_DLG_FORMAT:
    save_format(i);
    break;
  case AUDIO_DLG_UNSAVED:
    if (i == 0) {
      save_file();
    } else if (i == 1) {
      g_discard_ok = 1;
      if (g_after == AUDIO_AFTER_QUIT) {
        g_dirty = 0; /* dropped: not kept for recovery either */
        ctui_wm_audio_quit();
      } else {
        open_file();
      }
      g_discard_ok = 0;
    }
    break;
  case AUDIO_DLG_GAIN:
    ctui_wm_audio_edit_gain_answer(i);
    break;
  case AUDIO_DLG_RECOVER:
    ctui_wm_audio_leftover_answer(i < 0 ? 2 : i); /* Esc: later */
    break;
  default:
    break;
  }
}

/* --- keys --- */

int ctui_wm_audio_on_key(CTUI_WIDGET *self, CTUI_EVENT *ev) {
  (void)self;
  const CTUI_KEYPRESS_EVENT_DATA *kp = ev->event_data;
  if (g_dlg.open) {
    int what = ctui_dialog_key(&g_dlg, kp);
    if (what == CTUI_DIALOG_CHOSEN || what == CTUI_DIALOG_CANCEL) {
      dlg_answer(what == CTUI_DIALOG_CHOSEN ? g_dlg.focus : -1);
    }
    return 1;
  }
  if (g_pick_open) {
    return ctui_wm_audio_pick_key(kp);
  }
  int shift = (kp->mods & CTUI_MOD_SHIFT) != 0;
  int ctrl = (kp->mods & CTUI_MOD_CTRL) != 0;
  uint32_t ch = kp->type == CTUI_KEY_CHAR ? kp->ch : 0;
  /* ctrl+c (copies with a selection: edit.c), q, ctrl+q */
  if ((ch == 0x03 && g_sel_b <= g_sel_a) || ch == 'q' || ch == 0x11) {
    ctui_wm_audio_quit();
    return 1;
  }
  if (kp->type == CTUI_KEY_ESC) {
    if (g_sel_b > g_sel_a) {
      g_sel_a = g_sel_b = 0;
      g_lanes_dirty = 1;
    } else if (ctui_wm_appshell_esc_quits(&g_sh)) {
      ctui_wm_audio_quit();
    }
    return 1;
  }
  if (ch == 0x0f) { /* ctrl+o */
    open_file();
    return 1;
  }
  if (ch == 0x13) { /* ctrl+s */
    save_file();
    return 1;
  }
  switch (ch) {
  case 'r':
    ctui_wm_audio_record_toggle();
    return 1;
  case 'R':
    ctui_wm_audio_monitor_toggle();
    return 1;
  case 'S':
    ctui_wm_audio_pick_open();
    return 1;
  case '?':
    open_keys();
    return 1;
  default:
    break;
  }
  if (kp->type == CTUI_KEY_F1) {
    open_keys();
    return 1;
  }
  if (!g_nsrc) {
    return 0;
  }
  if (ctui_wm_audio_edit_key(kp)) {
    return 1;
  }
  size_t n = ctui_wm_audio_frames();
  double cell = g_fpp * g_cell_w; /* a column's frames */
  switch (kp->type) {
  case CTUI_KEY_LEFT:
  case CTUI_KEY_RIGHT: {
    double step =
        (ctrl ? cell * 10 : cell) * (kp->type == CTUI_KEY_LEFT ? -1 : 1);
    step = fabs(step) < 1 ? (step < 0 ? -1 : 1) : step;
    cursor_to(clampf((double)g_cursor + step), shift);
    return 1;
  }
  case CTUI_KEY_HOME:
    cursor_to(0, shift);
    return 1;
  case CTUI_KEY_END:
    cursor_to(n, shift);
    return 1;
  case CTUI_KEY_PGUP:
  case CTUI_KEY_PGDN:
    scroll((kp->type == CTUI_KEY_PGUP ? -0.9 : 0.9) * g_lane_px);
    return 1;
  default:
    break;
  }
  switch (ch) {
  case ' ':
    ctui_wm_audio_play_toggle();
    return 1;
  case '+':
  case '=':
    zoom_key(0.5);
    return 1;
  case '-':
    zoom_key(2);
    return 1;
  case 'f':
    ctui_wm_audio_fit();
    return 1;
  case 'z':
    zoom_selection();
    return 1;
  case 's':
    g_spectro = !g_spectro;
    g_lanes_dirty = 1;
    ctui_wm_audio_msg(0, "%s", g_spectro ? "spectrogram" : "waveform");
    return 1;
  default:
    return 0;
  }
}

/* --- mouse --- */

int ctui_wm_audio_on_mouse(CTUI_WIDGET *self, CTUI_EVENT *ev) {
  (void)self;
  const CTUI_MOUSE_EVENT_DATA *m = ev->event_data;
  if (g_dlg.open) {
    int what = ctui_dialog_mouse(&g_dlg, m);
    if (what == CTUI_DIALOG_CHOSEN || what == CTUI_DIALOG_CANCEL) {
      dlg_answer(what == CTUI_DIALOG_CHOSEN ? g_dlg.focus : -1);
    }
    return 1;
  }
  if (g_pick_open) {
    return ctui_wm_audio_pick_mouse(m);
  }
  if (!g_nsrc) {
    return 0;
  }
  int in_lanes = ctui_widget_contains(&g_lanes_w, m->row, m->col) ||
                 ctui_widget_contains(&g_ruler_w, m->row, m->col);
  if (m->action == CTUI_MOUSE_SCROLL_UP ||
      m->action == CTUI_MOUSE_SCROLL_DOWN) {
    if (!in_lanes) {
      return 0;
    }
    int up = m->action == CTUI_MOUSE_SCROLL_UP;
    if (m->mods & CTUI_MOD_CTRL) {
      double x = ((double)(m->col - g_lanes_w.x) + 0.5) * g_cell_w;
      zoom_at(up ? 0.8 : 1.25, g_from + x * g_fpp, x);
    } else {
      scroll((up ? -0.125 : 0.125) * g_lane_px);
    }
    return 1;
  }
  size_t f = clampf(frame_at_col(m->col));
  if (m->action == CTUI_MOUSE_PRESS && m->button == 0 && in_lanes) {
    if (m->mods & CTUI_MOD_SHIFT) {
      cursor_to(f, 1); /* shift+click: the selection to here */
      return 1;
    }
    g_dragging = 1;
    g_anchor = f;
    g_cursor = f;
    g_sel_a = g_sel_b = 0;
    g_lanes_dirty = 1;
    return 1;
  }
  if (m->action == CTUI_MOUSE_MOTION && g_dragging) {
    g_sel_a = f < g_anchor ? f : g_anchor;
    g_sel_b = f < g_anchor ? g_anchor : f;
    g_cursor = f;
    g_lanes_dirty = 1;
    return 1;
  }
  if (m->action == CTUI_MOUSE_RELEASE && g_dragging) {
    g_dragging = 0;
    return 1;
  }
  return 0;
}
