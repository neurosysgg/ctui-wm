/* ctui-audio's editing: cut/copy/paste/delete, gain, fades, normalize,
 * silence, select all, undo/redo -- each one an edit of the piece list
 * (doc.h), the list snapshotted before it. The clipboard is a piece list
 * of this document's sources (in the app only), gone with the document. */
#define _GNU_SOURCE

#include "audio_internal.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#define NORMALIZE_DB -1.0 /* normalize's peak, dBFS */

/* the gain typed; empty: the last one applied again (the dialog's text
 * says which: an entry in a dialog is focused, so no placeholder shows) */
void ctui_wm_audio_edit_init(AUDIO_UI *ui) {
  snprintf(ui->edit.gain_last, sizeof ui->edit.gain_last, "-3");
  ui->edit.gain_entry =
      (CTUI_ENTRY){.buf = ui->edit.gain_buf, .cap = sizeof ui->edit.gain_buf};
}

void ctui_wm_audio_edit_reset(AUDIO_UI *ui) {
  ctui_wm_audio_history_free(&ui->edit.hist);
  ctui_wm_audio_pieces_free(&ui->edit.clip);
  ui->edit.clip_frames = 0;
}

/* an edit may start now (else says why): playback stopped for it */
static int editable(AUDIO_UI *ui) {
  if (!ui->nsrc) {
    return 0;
  }

  if (ui->loading || ui->recording) {
    ctui_wm_audio_msg(ui, 1,
                      ui->loading ? "Still reading the file"
                                  : "Recording: stop it first");
    return 0;
  }

  if (ui->playing) {
    ctui_wm_audio_play_toggle(ui);
  }

  return 1;
}

static int selected(AUDIO_UI *ui) { return ui->sel_b > ui->sel_a; }

/* the list and selection as they are, kept for undo: 0, or -1 (said) */
int ctui_wm_audio_edit_begin(AUDIO_UI *ui) {
  size_t a = selected(ui) ? ui->sel_a : ui->cursor;
  size_t b = selected(ui) ? ui->sel_b : 0;

  if (ctui_wm_audio_history_push(&ui->edit.hist, &ui->doc, a, b) != 0) {
    ctui_wm_audio_msg(ui, 1, "Out of memory");
    return -1;
  }

  return 0;
}

void ctui_wm_audio_edit_cancel(AUDIO_UI *ui) {
  ctui_wm_audio_history_drop(&ui->edit.hist);
}

/* after an edit: rc from the doc's edit (0, -1 out of memory); the
 * selection [a, b) (b <= a: the cursor at a, nothing selected) */
static int edit_done(AUDIO_UI *ui, int rc, size_t a, size_t b) {
  if (rc != 0) {
    ctui_wm_audio_msg(ui, 1, "Out of memory");
    return -1;
  }

  size_t len = ctui_wm_audio_frames(ui);
  a = a > len ? len : a;
  b = b > len ? len : b;

  if (b > a) {
    ui->sel_a = a;
    ui->sel_b = b;
  }

  else {
    ui->sel_a = ui->sel_b = 0;
  }

  ui->cursor = a;
  ui->dirty = 1;
  ui->lanes_dirty = 1;

  if (ui->fitted) {
    ctui_wm_audio_fit(ui);
  }

  ctui_wm_audio_follow(ui, a);
  return 0;
}

static void time_of(AUDIO_UI *ui, size_t frames, char *out, size_t cap) {
  ctui_wm_audio_time(frames, ui->rate, out, cap);
}

static int need_selection(AUDIO_UI *ui) {
  if (!selected(ui)) {
    ctui_wm_audio_msg(ui, 1,
                      "Select something first (shift+arrows, a drag, "
                      "ctrl+a)");
    return 0;
  }

  return 1;
}

static void copy_sel(AUDIO_UI *ui, int cut) {
  if (!editable(ui) || !need_selection(ui)) {
    return;
  }

  size_t a = ui->sel_a;
  size_t b = ui->sel_b;

  if (ctui_wm_audio_pieces_slice(&ui->doc, a, b, &ui->edit.clip) != 0) {
    ctui_wm_audio_msg(ui, 1, "Out of memory");
    return;
  }

  ui->edit.clip_frames = b - a;
  char text[32];

  time_of(ui, b - a, text, sizeof text);
  if (!cut) {
    ctui_wm_audio_msg(ui, 0, "Copied %s", text);
    return;
  }

  if (ctui_wm_audio_edit_begin(ui) != 0 ||
      edit_done(ui, ctui_wm_audio_pieces_delete(&ui->doc, a, b), a, a) != 0) {
    return;
  }

  ctui_wm_audio_msg(ui, 0, "Cut %s", text);
}

static void delete_sel(AUDIO_UI *ui) {
  if (!editable(ui) || !need_selection(ui)) {
    return;
  }

  size_t a = ui->sel_a;
  size_t b = ui->sel_b;
  char text[32];

  time_of(ui, b - a, text, sizeof text);
  if (ctui_wm_audio_edit_begin(ui) != 0 ||
      edit_done(ui, ctui_wm_audio_pieces_delete(&ui->doc, a, b), a, a) != 0) {
    return;
  }

  ctui_wm_audio_msg(ui, 0, "Deleted %s", text);
}

/* at the cursor, or in place of the selection; the pasted stretch
 * selected after */
static void paste(AUDIO_UI *ui) {
  if (!editable(ui)) {
    return;
  }

  if (!ui->edit.clip.n) {
    ctui_wm_audio_msg(ui, 1, "Nothing to paste: cut or copy first");
    return;
  }

  size_t at = selected(ui) ? ui->sel_a : ui->cursor;
  if (ctui_wm_audio_edit_begin(ui) != 0) {
    return;
  }

  int rc = selected(ui)
               ? ctui_wm_audio_pieces_delete(&ui->doc, ui->sel_a, ui->sel_b)
               : 0;
  rc = rc == 0 ? ctui_wm_audio_pieces_paste(&ui->doc, at, &ui->edit.clip) : rc;

  if (edit_done(ui, rc, at, at + ui->edit.clip_frames) != 0) {
    return;
  }

  char text[32];
  time_of(ui, ui->edit.clip_frames, text, sizeof text);
  ctui_wm_audio_msg(ui, 0, "Pasted %s", text);
}

/* the selection, or all of it when nothing is: [*a, *b) */
static void sel_or_all(AUDIO_UI *ui, size_t *a, size_t *b) {
  *a = selected(ui) ? ui->sel_a : 0;
  *b = selected(ui) ? ui->sel_b : ctui_wm_audio_frames(ui);
}

/* `gain` over [a, b), the selection kept (or none, if there was none) */
static int gain(AUDIO_UI *ui, size_t a, size_t b, float gain) {
  int had = selected(ui);
  if (ctui_wm_audio_edit_begin(ui) != 0) {
    return -1;
  }

  return edit_done(ui, ctui_wm_audio_pieces_gain(&ui->doc, a, b, gain),
                   had ? a : ui->cursor, had ? b : 0);
}

static void silence(AUDIO_UI *ui) {
  if (!editable(ui) || !need_selection(ui)) {
    return;
  }

  if (gain(ui, ui->sel_a, ui->sel_b, 0) == 0) {
    ctui_wm_audio_msg(ui, 0, "Silenced");
  }
}

static void fade(AUDIO_UI *ui, int in) {
  if (!editable(ui) || !need_selection(ui)) {
    return;
  }

  size_t a = ui->sel_a;
  size_t b = ui->sel_b;

  if (ctui_wm_audio_edit_begin(ui) != 0) {
    return;
  }

  int rc = ctui_wm_audio_pieces_fade(&ui->doc, a, b, in ? 0.0f : 1.0f,
                                     in ? 1.0f : 0.0f, CTUI_WM_AUDIO_LINEAR);
  if (rc == -2) {
    ctui_wm_audio_edit_cancel(ui);
    ctui_wm_audio_msg(ui, 1, "Already %d fades there: that's the most",
                      CTUI_WM_AUDIO_RAMPS);
    return;
  }

  if (edit_done(ui, rc, a, b) == 0) {
    ctui_wm_audio_msg(ui, 0, "Faded %s", in ? "in" : "out");
  }
}

static void normalize(AUDIO_UI *ui) {
  if (!editable(ui)) {
    return;
  }

  size_t a;
  size_t b;
  sel_or_all(ui, &a, &b);

  float peak = ctui_wm_audio_pieces_peak(&ui->doc, ui->src, ui->sums, a, b);
  if (!(peak > 1e-9f)) {
    ctui_wm_audio_msg(ui, 1, "Nothing but silence there");
    return;
  }

  double factor = pow(10.0, NORMALIZE_DB / 20.0) / peak;
  if (gain(ui, a, b, (float)factor) == 0) {
    ctui_wm_audio_msg(ui, 0, "Normalized %s to %g dBFS: %+.1f dB",
                      selected(ui) ? "the selection" : "all of it",
                      NORMALIZE_DB, 20.0 * log10(factor));
  }
}

static void gain_ask(AUDIO_UI *ui) {
  if (!editable(ui)) {
    return;
  }

  sel_or_all(ui, &ui->edit.gain_a, &ui->edit.gain_b);
  if (ui->edit.gain_b <= ui->edit.gain_a) {
    ctui_wm_audio_msg(ui, 1, "Nothing there");
    return;
  }

  char time_text[32];
  time_of(ui, ui->edit.gain_b - ui->edit.gain_a, time_text, sizeof time_text);
  snprintf(ui->edit.gain_text, sizeof ui->edit.gain_text,
           "Louder or quieter by how many dB (-6 halves it, +6 doubles "
           "it; empty: %s): %s (%s).",
           ui->edit.gain_last, selected(ui) ? "the selection" : "all of it",
           time_text);
  ui->edit.gain_entry.style = &ui->sh.style;
  ctui_entry_clear(&ui->edit.gain_entry);
  ui->dlg_kind = AUDIO_DLG_GAIN;
  ui->dlg.title = "Gain";
  ui->dlg.text = ui->edit.gain_text;
  ui->dlg.buttons[0] = "Apply";
  ui->dlg.buttons[1] = "Cancel";
  ui->dlg.button_count = 2;
  ui->dlg.focus = 0;
  ui->dlg.width = 56;
  ui->dlg.progress = -1;
  ui->dlg.entry = &ui->edit.gain_entry;
  ui->dlg.open = 1;
  ui->lanes_dirty = 1;
}

void ctui_wm_audio_edit_gain_answer(AUDIO_UI *ui, int button) {
  ui->dlg.entry = NULL;
  if (button != 0) {
    return;
  }

  const char *text =
      ui->edit.gain_buf[0] ? ui->edit.gain_buf : ui->edit.gain_last;
  char *end;
  double db = strtod(text, &end);

  while (*end == ' ') {
    end++;
  }

  if (end == text || (*end && strcasecmp(end, "db") != 0) || !isfinite(db) ||
      db < -100 || db > 40) {
    ctui_wm_audio_msg(
        ui, 1, "\"%s\": a number of dB between -100 and 40, please", text);
    return;
  }

  snprintf(ui->edit.gain_last, sizeof ui->edit.gain_last, "%g", db);
  size_t len = ctui_wm_audio_frames(ui);

  if (!editable(ui) || ui->edit.gain_a >= len) {
    return;
  }

  size_t gain_end = ui->edit.gain_b > len ? len : ui->edit.gain_b;
  if (gain(ui, ui->edit.gain_a, gain_end, (float)pow(10.0, db / 20.0)) == 0) {
    ctui_wm_audio_msg(ui, 0, "Gain %+g dB", db);
  }
}

static void select_all(AUDIO_UI *ui) {
  size_t len = ctui_wm_audio_frames(ui);
  if (!len) {
    return;
  }

  ui->sel_a = 0;
  ui->sel_b = len;
  ui->cursor = 0;
  ui->lanes_dirty = 1;
}

static void undo(AUDIO_UI *ui, int redo) {
  if (!editable(ui)) {
    return;
  }

  size_t a = selected(ui) ? ui->sel_a : ui->cursor;
  size_t b = selected(ui) ? ui->sel_b : 0;
  int rc = redo ? ctui_wm_audio_history_redo(&ui->edit.hist, &ui->doc, &a, &b)
                : ctui_wm_audio_history_undo(&ui->edit.hist, &ui->doc, &a, &b);

  if (rc <= 0) {
    ctui_wm_audio_msg(ui, 1, redo ? "Nothing to redo" : "Nothing to undo");
    return;
  }

  edit_done(ui, 0, a, b);
  ctui_wm_audio_msg(ui, 0, redo ? "Redone" : "Undone");
}

int ctui_wm_audio_edit_key(AUDIO_UI *ui,
                           const CTUI_KEYPRESS_EVENT_DATA *keypress) {
  if (keypress->type == CTUI_KEY_DELETE ||
      (keypress->type == CTUI_KEY_CHAR &&
       (keypress->ch == 0x7f || keypress->ch == 0x08))) {
    delete_sel(ui);
    return 1;
  }

  if (keypress->type != CTUI_KEY_CHAR) {
    return 0;
  }

  switch (keypress->ch) {
  case 0x18: /* ctrl+x */
    copy_sel(ui, 1);
    return 1;
  case 0x03: /* ctrl+c: with a selection (else it quits: input.c) */
    copy_sel(ui, 0);
    return 1;
  case 0x16: /* ctrl+v */
    paste(ui);
    return 1;
  case 0x01: /* ctrl+a */
    select_all(ui);
    return 1;
  case 0x1a: /* ctrl+z; ctrl+shift+z redoes (kitty's keyboard protocol) */
    undo(ui, (keypress->mods & CTUI_MOD_SHIFT) != 0);
    return 1;
  case 0x19: /* ctrl+y */
    undo(ui, 1);
    return 1;
  case 'g':
    gain_ask(ui);
    return 1;
  case 'i':
  case 'o':
    fade(ui, keypress->ch == 'i');
    return 1;
  case 'n':
    normalize(ui);
    return 1;
  case '0':
    silence(ui);
    return 1;
  default:
    return 0;
  }
}
