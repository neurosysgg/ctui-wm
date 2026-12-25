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

static size_t clampf(AUDIO_UI *ui, double frac) {
  size_t len = ctui_wm_audio_frames(ui);
  if (frac <= 0) {
    return 0;
  }

  return frac >= (double)len ? len : (size_t)llround(frac);
}

static void view_clamp(AUDIO_UI *ui) {
  double frames = (double)ctui_wm_audio_frames(ui);
  double max_fpp = (frames > 0 ? frames : ui->rate) /
                   (ui->lane_px > 0 ? ui->lane_px : 1) * 4;
  ui->fpp = ui->fpp < MIN_FPP ? MIN_FPP : ui->fpp > max_fpp ? max_fpp : ui->fpp;
  double last =
      frames - ui->lane_px * ui->fpp * 0.5; /* half a view past the end */

  ui->from = ui->from > last ? last : ui->from;
  ui->from = ui->from < 0 ? 0 : ui->from;
  ui->fitted = 0;
  ui->lanes_dirty = 1;
}

/* zoomed by factor, frame `frac` staying at pixel x */
static void zoom_at(AUDIO_UI *ui, double factor, double frac, double x) {
  ui->fpp *= factor;
  ui->from = frac - x * ui->fpp;
  view_clamp(ui);
}

static void zoom_key(AUDIO_UI *ui, double factor) {
  double x = ((double)ui->cursor - ui->from) / ui->fpp;
  if (x < 0 || x >= ui->lane_px) {
    x = ui->lane_px / 2.0; /* the cursor's out of sight: the middle */
  }

  zoom_at(ui, factor, ui->from + x * ui->fpp, x);
}

static void zoom_selection(AUDIO_UI *ui) {
  if (ui->sel_b <= ui->sel_a) {
    ctui_wm_audio_msg(ui, 1, "Select something first");
    return;
  }

  double span = (double)(ui->sel_b - ui->sel_a);
  ui->fpp = span * 1.1 / ui->lane_px;
  ui->from = (double)ui->sel_a - span * 0.05;
  view_clamp(ui);
}

static void scroll(AUDIO_UI *ui, double pixels) {
  ui->from += pixels * ui->fpp;
  view_clamp(ui);
}

/* the document frame under a screen column */
static double frame_at_col(AUDIO_UI *ui, int col) {
  return ui->from +
         ((double)(col - ui->lanes_w.x) + 0.5) * ui->cell_w * ui->fpp;
}

/* the cursor to `frame`; extend: the selection from the anchor to it */
static void cursor_to(AUDIO_UI *ui, size_t frame, int extend) {
  if (extend) {
    if (ui->sel_b <= ui->sel_a) {
      ui->anchor = ui->cursor;
    }

    ui->sel_a = frame < ui->anchor ? frame : ui->anchor;
    ui->sel_b = frame < ui->anchor ? ui->anchor : frame;
  }

  else {
    ui->sel_a = ui->sel_b = 0;
  }

  ui->cursor = frame;
  ui->lanes_dirty |= extend || ui->sel_b > ui->sel_a;
  ctui_wm_audio_follow(ui, frame);
}

/* --- open, save --- */

static void dir_of(const char *path, char *out, size_t cap) {
  const char *slash = strrchr(path, '/');
  if (!path[0] || !slash) {
    snprintf(out, cap, ".");
  }

  else {
    int count = slash > path ? (int)(slash - path) : 1; /* "/x": the root */
    snprintf(out, cap, "%.*s", count, path);
  }
}

static void open_file(AUDIO_UI *ui) {
  if (ui->recording) {
    ctui_wm_audio_msg(ui, 1, "Recording: stop it first");
    return;
  }

  if (ctui_wm_audio_unsaved_ask(ui, AUDIO_AFTER_OPEN)) {
    return;
  }

  char dir[4096];
  char path[4096];

  dir_of(ui->file, dir, sizeof dir);
  ctui_wm_audio_images_hide(ui); /* the chooser draws on this screen */
  int rc = ctui_wm_appshell_choose(&ui->sh, "open", dir, NULL, "Open a sound",
                                   g_filters, path, sizeof path);

  ui->lanes_dirty = 1;
  if (rc < 0) {
    ctui_wm_audio_msg(ui, 1, "Can't run ctui-files to pick a file");
  }

  else if (rc > 0) {
    ctui_wm_audio_open(ui, path);
  }
}

/* --- a recording not saved --- */

int ctui_wm_audio_unsaved_ask(AUDIO_UI *ui, int what) {
  if (!ui->dirty || ui->discard_ok) {
    ui->discard_ok = 0;
    return 0;
  }

  char len[32];
  ctui_wm_audio_time(ctui_wm_audio_frames(ui), ui->rate, len, sizeof len);
  int recorded = 0; /* a source with no file behind it */

  for (int i = 0; i < ui->nsrc; i++) {
    recorded |= !ui->src[i]->origin[0];
  }

  const char *slash = strrchr(ui->file, '/');
  char what_s[160];

  if (recorded) {
    snprintf(what_s, sizeof what_s, "This recording (%s) isn't saved", len);
  }

  else {
    snprintf(what_s, sizeof what_s, "The changes to %s aren't saved",
             slash ? slash + 1 : ui->file);
  }

  snprintf(ui->unsaved_text, sizeof ui->unsaved_text, "%s. %s drops %s.",
           what_s,
           what == AUDIO_AFTER_QUIT ? "Quitting" : "Opening another file",
           recorded ? "it" : "them");
  ui->after = what;
  ui->dlg_kind = AUDIO_DLG_UNSAVED;
  ui->dlg.title = "Not saved";
  ui->dlg.text = ui->unsaved_text;
  ui->dlg.buttons[0] = "Save\xe2\x80\xa6";
  ui->dlg.buttons[1] = "Discard";
  ui->dlg.buttons[2] = "Cancel";
  ui->dlg.button_count = 3;
  ui->dlg.focus = 0;
  ui->dlg.width = 56;
  ui->dlg.open = 1;

  return 1;
}

static void save_file(AUDIO_UI *ui) {
  if (!ui->nsrc || ui->loading || ui->recording) {
    ctui_wm_audio_msg(ui, 1,
                      ui->loading     ? "Still reading the file"
                      : ui->recording ? "Recording: stop it first"
                                      : "Nothing to save");
    return;
  }

  if (ui->saving) {
    ctui_wm_audio_msg(ui, 1, "Already saving");
    return;
  }

  char dir[4096];
  char name[1024];
  char path[4096];
  dir_of(ui->file, dir, sizeof dir);
  const char *slash = strrchr(ui->file, '/');

  snprintf(name, sizeof name, "%s", slash ? slash + 1 : "take.flac");
  ctui_wm_audio_images_hide(ui);
  int rc = ctui_wm_appshell_choose(&ui->sh, "save", dir, name, "Save the take",
                                   g_filters, path, sizeof path);

  ui->lanes_dirty = 1;
  if (rc < 0) {
    ctui_wm_audio_msg(ui, 1, "Can't run ctui-files to pick a name");
    return;
  }

  if (rc == 0) {
    return;
  }

  snprintf(ui->save_path, sizeof ui->save_path, "%s", path);
  ui->dlg_kind = AUDIO_DLG_FORMAT;
  ui->dlg.title = "Save as";
  ui->dlg.text = ui->save_path;

  for (int i = 0; i < CTUI_WM_AUDIO_FORMATS; i++) {
    ui->dlg.buttons[i] = ctui_wm_audio_format_names[i];
  }

  ui->dlg.buttons[CTUI_WM_AUDIO_FORMATS] = "Cancel";
  ui->dlg.button_count = CTUI_WM_AUDIO_FORMATS + 1;
  ui->dlg.focus = ctui_wm_audio_format_for(path);
  ui->dlg.width = 72;
  ui->dlg.open = 1;
}

/* the format dialog answered: button i, or -1 */
static void save_format(AUDIO_UI *ui, int i) {
  if (i < 0 || i >= CTUI_WM_AUDIO_FORMATS) {
    return;
  }

  /* the format's extension: added when there's none, in place of the
   * other one (a FLAC named .wav would mislead every other program) */
  const char *ext = i >= CTUI_WM_AUDIO_FLAC_24 ? ".flac" : ".wav";
  char *base = strrchr(ui->save_path, '/');
  base = base ? base + 1 : ui->save_path;
  char *dot = strrchr(base, '.');
  int known = dot && (!strcasecmp(dot, ".wav") || !strcasecmp(dot, ".flac"));

  if (known || !dot) {
    char picked[sizeof ui->save_path];
    snprintf(picked, sizeof picked, "%s", ui->save_path);

    if (known) {
      *dot = '\0';
    }

    size_t len = strlen(ui->save_path);
    snprintf(ui->save_path + len, sizeof ui->save_path - len, "%s", ext);

    /* the chooser asked about the name picked, not this one */
    if (strcmp(picked, ui->save_path) && access(ui->save_path, F_OK) == 0) {
      const char *buf = strrchr(ui->save_path, '/');
      ctui_wm_audio_msg(ui, 1,
                        "%s exists: not replaced, save under another name",
                        buf ? buf + 1 : ui->save_path);
      return;
    }
  }

  ctui_wm_audio_save_start(ui, ui->save_path, i);
}

/* row i of the keys box, `key_w` columns for the key, cut to w: its width */
static int key_row(char *out, size_t cap, int i, int key_w) {
  if (!g_keys[i].key || !g_keys[i].does[0]) {
    snprintf(out, cap, "%s", "");
    return 0;
  }

  int pad = key_w + 2 - ctui_utf8_width(g_keys[i].key);
  snprintf(out, cap, "%s%*s%s", g_keys[i].key, pad, "", g_keys[i].does);
  return ctui_utf8_width(out);
}

/* the keys, in the dialog: an aligned column of keys, then what each does;
 * the two groups side by side when the terminal is wide enough */
static void open_keys(AUDIO_UI *ui) {
  char *text = ui->keys_text;
  const size_t cap = sizeof ui->keys_text;
  int key_w = 0;
  int split = 0;
  int w[2] = {0, 0};
  char row[160];

  for (int i = 0; i < NKEYS; i++) {
    if (!g_keys[i].key) {
      split = i;
      continue;
    }

    int cols = ctui_utf8_width(g_keys[i].key);
    key_w = cols > key_w ? cols : key_w;
  }

  for (int i = 0; i < NKEYS; i++) {
    int right_w = key_row(row, sizeof row, i, key_w);
    w[i > split] = right_w > w[i > split] ? right_w : w[i > split];
  }

  int two = ui->dlg_w.w >= w[0] + 3 + w[1] + 6; /* the box's borders, padding */
  size_t len = 0;

  text[0] = '\0';
  if (two) {
    int left = split;
    int right = NKEYS - split - 1;

    for (int r = 0; r < (left > right ? left : right) && len < cap; r++) {
      char buf[160] = "";
      int left_w = r < left ? key_row(row, sizeof row, r, key_w) : 0;

      if (r >= left) {
        row[0] = '\0';
      }

      if (r < right) {
        key_row(buf, sizeof buf, split + 1 + r, key_w);
      }

      len += (size_t)snprintf(text + len, cap - len, "%s%s%*s%s", r ? "\n" : "",
                              row, buf[0] ? w[0] - left_w + 3 : 0, "", buf);
    }
  }

  else {
    for (int i = 0; i < NKEYS && len < cap; i++) {
      key_row(row, sizeof row, i, key_w);
      len +=
          (size_t)snprintf(text + len, cap - len, "%s%s", i ? "\n" : "", row);
    }
  }

  ui->dlg_kind = AUDIO_DLG_KEYS;
  ui->dlg.title = "Keys";
  ui->dlg.text = text;
  ui->dlg.buttons[0] = "Close";
  ui->dlg.button_count = 1;
  ui->dlg.focus = 0;
  ui->dlg.width = two ? w[0] + 3 + w[1] : w[0] > w[1] ? w[0] : w[1];
  ui->dlg.progress = -1;
  ui->dlg.entry = NULL;
  ui->dlg.open = 1;
  ui->lanes_dirty = 1;
}

/* the dialog answered: button i, or -1 */
static void dlg_answer(AUDIO_UI *ui, int i) {
  switch (ui->dlg_kind) {
  case AUDIO_DLG_FORMAT:
    save_format(ui, i);
    break;
  case AUDIO_DLG_UNSAVED:
    if (i == 0) {
      save_file(ui);
    }

    else if (i == 1) {
      ui->discard_ok = 1;
      if (ui->after == AUDIO_AFTER_QUIT) {
        ui->dirty = 0; /* dropped: not kept for recovery either */
        ctui_wm_audio_quit(ui);
      }

      else {
        open_file(ui);
      }

      ui->discard_ok = 0;
    }

    break;
  case AUDIO_DLG_GAIN:
    ctui_wm_audio_edit_gain_answer(ui, i);
    break;
  case AUDIO_DLG_RECOVER:
    ctui_wm_audio_leftover_answer(ui, i < 0 ? 2 : i); /* Esc: later */
    break;
  default:
    break;
  }
}

/* --- keys --- */

int ctui_wm_audio_on_key(CTUI_WIDGET *self, CTUI_EVENT *event) {
  AUDIO_UI *ui = self->widget_data;
  const CTUI_KEYPRESS_EVENT_DATA *keypress = event->event_data;

  if (ui->dlg.open) {
    int what = ctui_dialog_key(&ui->dlg, keypress);
    if (what == CTUI_DIALOG_CHOSEN || what == CTUI_DIALOG_CANCEL) {
      dlg_answer(ui, what == CTUI_DIALOG_CHOSEN ? ui->dlg.focus : -1);
    }

    return 1;
  }

  if (ui->pick_open) {
    return ctui_wm_audio_pick_key(ui, keypress);
  }

  int shift = (keypress->mods & CTUI_MOD_SHIFT) != 0;
  int ctrl = (keypress->mods & CTUI_MOD_CTRL) != 0;
  uint32_t ch = keypress->type == CTUI_KEY_CHAR ? keypress->ch : 0;

  /* ctrl+c (copies with a selection: edit.c), q, ctrl+q */
  if ((ch == 0x03 && ui->sel_b <= ui->sel_a) || ch == 'q' || ch == 0x11) {
    ctui_wm_audio_quit(ui);
    return 1;
  }

  if (keypress->type == CTUI_KEY_ESC) {
    if (ui->sel_b > ui->sel_a) {
      ui->sel_a = ui->sel_b = 0;
      ui->lanes_dirty = 1;
    }

    else if (ctui_wm_appshell_esc_quits(&ui->sh)) {
      ctui_wm_audio_quit(ui);
    }

    return 1;
  }

  if (ch == 0x0f) {
    /* ctrl+o */
    open_file(ui);
    return 1;
  }

  if (ch == 0x13) {
    /* ctrl+s */
    save_file(ui);
    return 1;
  }

  switch (ch) {
  case 'r':
    ctui_wm_audio_record_toggle(ui);
    return 1;
  case 'R':
    ctui_wm_audio_monitor_toggle(ui);
    return 1;
  case 'S':
    ctui_wm_audio_pick_open(ui);
    return 1;
  case '?':
    open_keys(ui);
    return 1;
  default:
    break;
  }

  if (keypress->type == CTUI_KEY_F1) {
    open_keys(ui);
    return 1;
  }

  if (!ui->nsrc) {
    return 0;
  }

  if (ctui_wm_audio_edit_key(ui, keypress)) {
    return 1;
  }

  size_t len = ctui_wm_audio_frames(ui);
  double cell = ui->fpp * ui->cell_w; /* a column's frames */

  switch (keypress->type) {
  case CTUI_KEY_LEFT:
  case CTUI_KEY_RIGHT: {
    double step =
        (ctrl ? cell * 10 : cell) * (keypress->type == CTUI_KEY_LEFT ? -1 : 1);
    step = fabs(step) < 1 ? (step < 0 ? -1 : 1) : step;
    cursor_to(ui, clampf(ui, (double)ui->cursor + step), shift);

    return 1;
  }

  case CTUI_KEY_HOME:
    cursor_to(ui, 0, shift);
    return 1;
  case CTUI_KEY_END:
    cursor_to(ui, len, shift);
    return 1;
  case CTUI_KEY_PGUP:
  case CTUI_KEY_PGDN:
    scroll(ui, (keypress->type == CTUI_KEY_PGUP ? -0.9 : 0.9) * ui->lane_px);
    return 1;
  default:
    break;
  }

  switch (ch) {
  case ' ':
    ctui_wm_audio_play_toggle(ui);
    return 1;
  case '+':
  case '=':
    zoom_key(ui, 0.5);
    return 1;
  case '-':
    zoom_key(ui, 2);
    return 1;
  case 'f':
    ctui_wm_audio_fit(ui);
    return 1;
  case 'z':
    zoom_selection(ui);
    return 1;
  case 's':
    ui->spectro = !ui->spectro;
    ui->lanes_dirty = 1;
    ctui_wm_audio_msg(ui, 0, "%s", ui->spectro ? "spectrogram" : "waveform");
    return 1;
  default:
    return 0;
  }
}

/* --- mouse --- */

/* the pointer moved, no button held: what's under it lit and its shape
 * said (the lanes an I-beam: a click places the cursor, a drag selects,
 * as in text); 1 if something lit changed */
static int hover(AUDIO_UI *ui, const CTUI_MOUSE_EVENT_DATA *mouse) {
  ui->dragging = 0; /* its release went somewhere else */
  if (ui->dlg.open) {
    return ctui_dialog_mouse(&ui->dlg, mouse) != CTUI_DIALOG_NONE;
  }

  if (ui->pick_open) {
    return ctui_table_mouse(&ui->pick, &ui->pick_w, mouse) == CTUI_TABLE_HOVER;
  }

  if (ui->nsrc && ctui_widget_contains(&ui->lanes_w, mouse->row, mouse->col)) {
    ctui_pointer_shape("text");
  }

  return 0;
}

int ctui_wm_audio_on_mouse(CTUI_WIDGET *self, CTUI_EVENT *event) {
  AUDIO_UI *ui = self->widget_data;
  const CTUI_MOUSE_EVENT_DATA *mouse = event->event_data;

  if (ctui_wm_appshell_hovering(mouse)) {
    return hover(ui, mouse);
  }

  if (ui->nsrc && (ui->dragging || ctui_widget_contains(
                                       &ui->lanes_w, mouse->row, mouse->col))) {
    ctui_pointer_shape("text");
  }

  if (ui->dlg.open) {
    int what = ctui_dialog_mouse(&ui->dlg, mouse);
    if (what == CTUI_DIALOG_CHOSEN || what == CTUI_DIALOG_CANCEL) {
      dlg_answer(ui, what == CTUI_DIALOG_CHOSEN ? ui->dlg.focus : -1);
    }

    return 1;
  }

  if (ui->pick_open) {
    return ctui_wm_audio_pick_mouse(ui, mouse);
  }

  if (!ui->nsrc) {
    return 0;
  }

  int in_lanes = ctui_widget_contains(&ui->lanes_w, mouse->row, mouse->col) ||
                 ctui_widget_contains(&ui->ruler_w, mouse->row, mouse->col);
  if (mouse->action == CTUI_MOUSE_SCROLL_UP ||
      mouse->action == CTUI_MOUSE_SCROLL_DOWN) {
    if (!in_lanes) {
      return 0;
    }

    int up = mouse->action == CTUI_MOUSE_SCROLL_UP;
    if (mouse->mods & CTUI_MOD_CTRL) {
      double x = ((double)(mouse->col - ui->lanes_w.x) + 0.5) * ui->cell_w;
      zoom_at(ui, up ? 0.8 : 1.25, ui->from + x * ui->fpp, x);
    }

    else {
      scroll(ui, (up ? -0.125 : 0.125) * ui->lane_px);
    }

    return 1;
  }

  size_t frame = clampf(ui, frame_at_col(ui, mouse->col));
  if (mouse->action == CTUI_MOUSE_PRESS && mouse->button == 0 && in_lanes) {
    if (mouse->mods & CTUI_MOD_SHIFT) {
      cursor_to(ui, frame, 1); /* shift+click: the selection to here */
      return 1;
    }

    ui->dragging = 1;
    ui->anchor = frame;
    ui->cursor = frame;
    ui->sel_a = ui->sel_b = 0;
    ui->lanes_dirty = 1;

    return 1;
  }

  if (mouse->action == CTUI_MOUSE_MOTION && ui->dragging) {
    ui->sel_a = frame < ui->anchor ? frame : ui->anchor;
    ui->sel_b = frame < ui->anchor ? ui->anchor : frame;
    ui->cursor = frame;
    ui->lanes_dirty = 1;

    return 1;
  }

  if (mouse->action == CTUI_MOUSE_RELEASE && ui->dragging) {
    ui->dragging = 0;
    return 1;
  }

  return 0;
}
