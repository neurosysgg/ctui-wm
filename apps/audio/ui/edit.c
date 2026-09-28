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

static CTUI_WM_AUDIO_HISTORY g_hist;
static CTUI_WM_AUDIO_PIECES g_clip;
static size_t g_clip_frames;

/* the gain typed; empty: the last one applied again (the dialog's text
 * says which: an entry in a dialog is focused, so no placeholder shows) */
static char g_gain_buf[32];
static char g_gain_last[32] = "-3";
static CTUI_ENTRY g_gain_entry = {.buf = g_gain_buf, .cap = sizeof g_gain_buf};
static char g_gain_text[160];
static size_t g_gain_a, g_gain_b; /* what the gain dialog applies to */

void ctui_wm_audio_edit_reset(void) {
  ctui_wm_audio_history_free(&g_hist);
  ctui_wm_audio_pieces_free(&g_clip);
  g_clip_frames = 0;
}

/* an edit may start now (else says why): playback stopped for it */
static int editable(void) {
  if (!g_nsrc) {
    return 0;
  }
  if (g_loading || g_recording) {
    ctui_wm_audio_msg(1, g_loading ? "Still reading the file"
                                   : "Recording: stop it first");
    return 0;
  }
  if (g_playing) {
    ctui_wm_audio_play_toggle();
  }
  return 1;
}

static int selected(void) { return g_sel_b > g_sel_a; }

/* the list and selection as they are, kept for undo: 0, or -1 (said) */
int ctui_wm_audio_edit_begin(void) {
  size_t a = selected() ? g_sel_a : g_cursor, b = selected() ? g_sel_b : 0;
  if (ctui_wm_audio_history_push(&g_hist, &g_doc, a, b) != 0) {
    ctui_wm_audio_msg(1, "Out of memory");
    return -1;
  }
  return 0;
}

void ctui_wm_audio_edit_cancel(void) { ctui_wm_audio_history_drop(&g_hist); }

/* after an edit: rc from the doc's edit (0, -1 out of memory); the
 * selection [a, b) (b <= a: the cursor at a, nothing selected) */
static int edit_done(int rc, size_t a, size_t b) {
  if (rc != 0) {
    ctui_wm_audio_msg(1, "Out of memory");
    return -1;
  }
  size_t n = ctui_wm_audio_frames();
  a = a > n ? n : a;
  b = b > n ? n : b;
  if (b > a) {
    g_sel_a = a;
    g_sel_b = b;
  } else {
    g_sel_a = g_sel_b = 0;
  }
  g_cursor = a;
  g_dirty = 1;
  g_lanes_dirty = 1;
  if (g_fitted) {
    ctui_wm_audio_fit();
  }
  ctui_wm_audio_follow(a);
  return 0;
}

static void time_of(size_t frames, char *out, size_t cap) {
  ctui_wm_audio_time(frames, g_rate, out, cap);
}

static int need_selection(void) {
  if (!selected()) {
    ctui_wm_audio_msg(1, "Select something first (shift+arrows, a drag, "
                         "ctrl+a)");
    return 0;
  }
  return 1;
}

static void copy_sel(int cut) {
  if (!editable() || !need_selection()) {
    return;
  }
  size_t a = g_sel_a, b = g_sel_b;
  if (ctui_wm_audio_pieces_slice(&g_doc, a, b, &g_clip) != 0) {
    ctui_wm_audio_msg(1, "Out of memory");
    return;
  }
  g_clip_frames = b - a;
  char t[32];
  time_of(b - a, t, sizeof t);
  if (!cut) {
    ctui_wm_audio_msg(0, "Copied %s", t);
    return;
  }
  if (ctui_wm_audio_edit_begin() != 0 ||
      edit_done(ctui_wm_audio_pieces_delete(&g_doc, a, b), a, a) != 0) {
    return;
  }
  ctui_wm_audio_msg(0, "Cut %s", t);
}

static void delete_sel(void) {
  if (!editable() || !need_selection()) {
    return;
  }
  size_t a = g_sel_a, b = g_sel_b;
  char t[32];
  time_of(b - a, t, sizeof t);
  if (ctui_wm_audio_edit_begin() != 0 ||
      edit_done(ctui_wm_audio_pieces_delete(&g_doc, a, b), a, a) != 0) {
    return;
  }
  ctui_wm_audio_msg(0, "Deleted %s", t);
}

/* at the cursor, or in place of the selection; the pasted stretch
 * selected after */
static void paste(void) {
  if (!editable()) {
    return;
  }
  if (!g_clip.n) {
    ctui_wm_audio_msg(1, "Nothing to paste: cut or copy first");
    return;
  }
  size_t at = selected() ? g_sel_a : g_cursor;
  if (ctui_wm_audio_edit_begin() != 0) {
    return;
  }
  int rc = selected() ? ctui_wm_audio_pieces_delete(&g_doc, g_sel_a, g_sel_b)
                      : 0;
  rc = rc == 0 ? ctui_wm_audio_pieces_paste(&g_doc, at, &g_clip) : rc;
  if (edit_done(rc, at, at + g_clip_frames) != 0) {
    return;
  }
  char t[32];
  time_of(g_clip_frames, t, sizeof t);
  ctui_wm_audio_msg(0, "Pasted %s", t);
}

/* the selection, or all of it when nothing is: [*a, *b) */
static void sel_or_all(size_t *a, size_t *b) {
  *a = selected() ? g_sel_a : 0;
  *b = selected() ? g_sel_b : ctui_wm_audio_frames();
}

/* gain g over [a, b), the selection kept (or none, if there was none) */
static int gain(size_t a, size_t b, float g) {
  int had = selected();
  if (ctui_wm_audio_edit_begin() != 0) {
    return -1;
  }
  return edit_done(ctui_wm_audio_pieces_gain(&g_doc, a, b, g),
                   had ? a : g_cursor, had ? b : 0);
}

static void silence(void) {
  if (!editable() || !need_selection()) {
    return;
  }
  if (gain(g_sel_a, g_sel_b, 0) == 0) {
    ctui_wm_audio_msg(0, "Silenced");
  }
}

static void fade(int in) {
  if (!editable() || !need_selection()) {
    return;
  }
  size_t a = g_sel_a, b = g_sel_b;
  if (ctui_wm_audio_edit_begin() != 0) {
    return;
  }
  int rc = ctui_wm_audio_pieces_fade(&g_doc, a, b, in ? 0.0f : 1.0f,
                                     in ? 1.0f : 0.0f, CTUI_WM_AUDIO_LINEAR);
  if (rc == -2) {
    ctui_wm_audio_edit_cancel();
    ctui_wm_audio_msg(1, "Already %d fades there: that's the most",
                      CTUI_WM_AUDIO_RAMPS);
    return;
  }
  if (edit_done(rc, a, b) == 0) {
    ctui_wm_audio_msg(0, "Faded %s", in ? "in" : "out");
  }
}

static void normalize(void) {
  if (!editable()) {
    return;
  }
  size_t a, b;
  sel_or_all(&a, &b);
  float peak = ctui_wm_audio_pieces_peak(&g_doc, g_src, g_sums, a, b);
  if (!(peak > 1e-9f)) {
    ctui_wm_audio_msg(1, "Nothing but silence there");
    return;
  }
  double g = pow(10.0, NORMALIZE_DB / 20.0) / peak;
  if (gain(a, b, (float)g) == 0) {
    ctui_wm_audio_msg(0, "Normalized %s to %g dBFS: %+.1f dB",
                      selected() ? "the selection" : "all of it",
                      NORMALIZE_DB, 20.0 * log10(g));
  }
}

static void gain_ask(void) {
  if (!editable()) {
    return;
  }
  sel_or_all(&g_gain_a, &g_gain_b);
  if (g_gain_b <= g_gain_a) {
    ctui_wm_audio_msg(1, "Nothing there");
    return;
  }
  char t[32];
  time_of(g_gain_b - g_gain_a, t, sizeof t);
  snprintf(g_gain_text, sizeof g_gain_text,
           "Louder or quieter by how many dB (-6 halves it, +6 doubles "
           "it; empty: %s): %s (%s).",
           g_gain_last,
           selected() ? "the selection" : "all of it", t);
  g_gain_entry.style = &g_sh.style;
  ctui_entry_clear(&g_gain_entry);
  g_dlg_kind = AUDIO_DLG_GAIN;
  g_dlg.title = "Gain";
  g_dlg.text = g_gain_text;
  g_dlg.buttons[0] = "Apply";
  g_dlg.buttons[1] = "Cancel";
  g_dlg.button_count = 2;
  g_dlg.focus = 0;
  g_dlg.width = 56;
  g_dlg.progress = -1;
  g_dlg.entry = &g_gain_entry;
  g_dlg.open = 1;
  g_lanes_dirty = 1;
}

void ctui_wm_audio_edit_gain_answer(int button) {
  g_dlg.entry = NULL;
  if (button != 0) {
    return;
  }
  const char *text = g_gain_buf[0] ? g_gain_buf : g_gain_last;
  char *end;
  double db = strtod(text, &end);
  while (*end == ' ') {
    end++;
  }
  if (end == text || (*end && strcasecmp(end, "db") != 0) || !isfinite(db) ||
      db < -100 || db > 40) {
    ctui_wm_audio_msg(1, "\"%s\": a number of dB between -100 and 40, please",
                      text);
    return;
  }
  snprintf(g_gain_last, sizeof g_gain_last, "%g", db);
  size_t n = ctui_wm_audio_frames();
  if (!editable() || g_gain_a >= n) {
    return;
  }
  size_t b = g_gain_b > n ? n : g_gain_b;
  if (gain(g_gain_a, b, (float)pow(10.0, db / 20.0)) == 0) {
    ctui_wm_audio_msg(0, "Gain %+g dB", db);
  }
}

static void select_all(void) {
  size_t n = ctui_wm_audio_frames();
  if (!n) {
    return;
  }
  g_sel_a = 0;
  g_sel_b = n;
  g_cursor = 0;
  g_lanes_dirty = 1;
}

static void undo(int redo) {
  if (!editable()) {
    return;
  }
  size_t a = selected() ? g_sel_a : g_cursor, b = selected() ? g_sel_b : 0;
  int rc = redo ? ctui_wm_audio_history_redo(&g_hist, &g_doc, &a, &b)
                : ctui_wm_audio_history_undo(&g_hist, &g_doc, &a, &b);
  if (rc <= 0) {
    ctui_wm_audio_msg(1, redo ? "Nothing to redo" : "Nothing to undo");
    return;
  }
  edit_done(0, a, b);
  ctui_wm_audio_msg(0, redo ? "Redone" : "Undone");
}

int ctui_wm_audio_edit_key(const CTUI_KEYPRESS_EVENT_DATA *kp) {
  if (kp->type == CTUI_KEY_DELETE ||
      (kp->type == CTUI_KEY_CHAR && (kp->ch == 0x7f || kp->ch == 0x08))) {
    delete_sel();
    return 1;
  }
  if (kp->type != CTUI_KEY_CHAR) {
    return 0;
  }
  switch (kp->ch) {
  case 0x18: /* ctrl+x */
    copy_sel(1);
    return 1;
  case 0x03: /* ctrl+c: with a selection (else it quits: input.c) */
    copy_sel(0);
    return 1;
  case 0x16: /* ctrl+v */
    paste();
    return 1;
  case 0x01: /* ctrl+a */
    select_all();
    return 1;
  case 0x1a: /* ctrl+z; ctrl+shift+z redoes (kitty's keyboard protocol) */
    undo((kp->mods & CTUI_MOD_SHIFT) != 0);
    return 1;
  case 0x19: /* ctrl+y */
    undo(1);
    return 1;
  case 'g':
    gain_ask();
    return 1;
  case 'i':
  case 'o':
    fade(kp->ch == 'i');
    return 1;
  case 'n':
    normalize();
    return 1;
  case '0':
    silence();
    return 1;
  default:
    return 0;
  }
}
