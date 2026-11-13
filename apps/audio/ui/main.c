/* ctui-audio: a small recorder/editor in the terminal (PLAN.md
 * "ctui-audio"). One take, mono or stereo: opened from a file (decoded
 * once into a spool file, spool.h) or recorded from any PipeWire source,
 * seen as a waveform coloured by its bands, zoomed, scrolled, selected,
 * edited, played through PipeWire, saved as WAV or FLAC. This file: the
 * state, the document's life (open, save, close), the tick that follows
 * the workers, the playback and the recording, the setup; view.c draws,
 * input.c reads keys and the mouse, edit.c edits, record.c records
 * (audio_internal.h). */
#define _GNU_SOURCE

#include "audio_internal.h"

#include <errno.h>
#include <limits.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define TICK_MS 33         /* the playhead's pace: ~30 fps */
#define LOAD_REDRAW_MS 250 /* a file coming in: the lane this often */

static long ms_since(const struct timespec *t) {
  struct timespec n;
  clock_gettime(CLOCK_MONOTONIC, &n);
  return (long)(n.tv_sec - t->tv_sec) * 1000 +
         (n.tv_nsec - t->tv_nsec) / 1000000;
}

void ctui_wm_audio_msg(AUDIO_UI *ui, int error, const char *fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(ui->msg, sizeof ui->msg, fmt, ap);
  va_end(ap);
  ui->msg_error = error;
  if (error) {
    ctui_logf(E_WRN, "[CTUI_WM:AUDIO] - %s\n", ui->msg);
  }
}

size_t ctui_wm_audio_frames(AUDIO_UI *ui) {
  return ctui_wm_audio_pieces_frames(&ui->doc);
}

void ctui_wm_audio_time(size_t frames, int rate, char *out, size_t cap) {
  rate = rate > 0 ? rate : 48000;
  unsigned long long ms = (unsigned long long)frames * 1000ull / (unsigned)rate;
  unsigned long long s = ms / 1000, m = s / 60, h = m / 60;
  if (h) {
    snprintf(out, cap, "%llu:%02llu:%02llu.%03llu", h, m % 60, s % 60,
             ms % 1000);
  } else {
    snprintf(out, cap, "%llu:%02llu.%03llu", m, s % 60, ms % 1000);
  }
}

void ctui_wm_audio_title_set(AUDIO_UI *ui) {
  char t[300];
  const char *slash = strrchr(ui->file, '/');
  if (ui->file[0]) {
    snprintf(t, sizeof t, "Audio \xc2\xb7 %s", slash ? slash + 1 : ui->file);
  } else {
    snprintf(t, sizeof t, "Audio");
  }
  ctui_wm_appshell_title(t);
}

void ctui_wm_audio_fit(AUDIO_UI *ui) {
  size_t n = ctui_wm_audio_frames(ui);
  if (ui->loading && ui->nsrc && ui->jobs[ui->nsrc - 1]->total > n) {
    n = ui->jobs[ui->nsrc - 1]->total; /* the whole file, as it comes in */
  }
  ui->from = 0;
  ui->fitted = 1;
  ui->fpp = (double)(n ? n : (size_t)ui->rate) /
            (double)(ui->lane_px > 0 ? ui->lane_px : 1);
  ui->lanes_dirty = 1;
}

/* --- the document's life --- */

void ctui_wm_audio_doc_close(AUDIO_UI *ui) {
  ctui_wm_audio_record_end(ui, NULL);
  if (ui->play) {
    ctui_wm_audio_play_stop(ui->play);
  }
  ui->playing = 0;
  for (int i = 0; i < ui->nsrc; i++) {
    ctui_wm_audio_decode_join(ui->jobs[i], 1);
    ctui_wm_audio_sums_free(&ui->jobs[i]->sums);
    ctui_wm_audio_source_close(&ui->jobs[i]->src, 1);
    free(ui->jobs[i]);
    ui->jobs[i] = NULL;
    ui->src[i] = NULL;
    ui->sums[i] = NULL;
  }
  ui->nsrc = 0;
  ui->loading = 0;
  ctui_wm_audio_pieces_free(&ui->doc);
  ctui_wm_audio_edit_reset(ui);
  ui->cursor = ui->sel_a = ui->sel_b = 0;
  ui->file[0] = ui->file_format[0] = '\0';
  ui->dirty = 0;
  ui->lanes_dirty = 1;
}

/* d (a job under way) as the document, one piece of all of it */
static void doc_take(AUDIO_UI *ui, CTUI_WM_AUDIO_DECODE *d, const char *file) {
  ctui_wm_audio_doc_close(ui);
  ui->jobs[0] = d;
  ui->src[0] = &d->src;
  ui->sums[0] = &d->sums;
  ui->nsrc = 1;
  ui->rate = d->src.rate;
  ui->channels = d->src.channels;
  CTUI_WM_AUDIO_PIECE p = {.source = 0, .gain = 1};
  ctui_wm_audio_pieces_add(&ui->doc, &p);
  ui->loading = 1;
  ui->load_ms = 0;
  clock_gettime(CLOCK_MONOTONIC, &ui->open_t);
  snprintf(ui->file, sizeof ui->file, "%s", file);
  snprintf(ui->file_format, sizeof ui->file_format, "%s", d->format);
  ctui_wm_audio_fit(ui);
  ctui_wm_audio_title_set(ui);
  ctui_wm_audio_tick_update(ui);
}

int ctui_wm_audio_open(AUDIO_UI *ui, const char *path) {
  if (ui->saving || ui->recording) {
    ctui_wm_audio_msg(ui, 1,
                      ui->saving ? "Still saving: open it after"
                                 : "Recording: stop it first");
    return -1;
  }
  char abs[PATH_MAX];
  if (!realpath(path, abs)) {
    ctui_wm_audio_msg(ui, 1, "%s: %s", path, strerror(errno));
    return -1;
  }
  CTUI_WM_AUDIO_DECODE *d = calloc(1, sizeof *d);
  char err[256] = "";
  if (!d ||
      ctui_wm_audio_decode_start(d, abs, ui->spool, err, sizeof err) != 0) {
    const char *slash = strrchr(abs, '/');
    ctui_wm_audio_msg(ui, 1, "Can't open %s: %s", slash ? slash + 1 : abs,
                      d ? err : "out of memory");
    free(d);
    return -1;
  }
  doc_take(ui, d, abs);
  ctui_wm_audio_msg(ui, 0, "Opening\xe2\x80\xa6");
  ctui_logf(E_INF, "[CTUI_WM:AUDIO] - opening %s (%s, %d Hz, %d of %d ch)\n",
            abs, d->format, d->src.rate, d->src.channels, d->file_channels);
  return 0;
}

int ctui_wm_audio_recover(AUDIO_UI *ui, const char *side) {
  CTUI_WM_AUDIO_DECODE *d = calloc(1, sizeof *d);
  char err[256] = "";
  if (!d || ctui_wm_audio_decode_recover(d, side, err, sizeof err) != 0) {
    ctui_wm_audio_msg(ui, 1, "Can't recover the recording: %s",
                      d ? err : "out of memory");
    free(d);
    return -1;
  }
  doc_take(ui, d, "");
  ui->dirty = 1; /* it was never saved */
  ctui_wm_audio_msg(ui, 0, "Recovering\xe2\x80\xa6 (ctrl+s saves it)");
  ctui_logf(E_INF, "[CTUI_WM:AUDIO] - recovering %s as %s (%zu frames)\n", side,
            d->src.path, d->total);
  return 0;
}

void ctui_wm_audio_save_start(AUDIO_UI *ui, const char *path, int format) {
  if (ui->recording) {
    ctui_wm_audio_msg(ui, 1, "Recording: stop it first");
    return;
  }
  if (ctui_wm_audio_export_start(&ui->export, &ui->doc, ui->src, ui->rate,
                                 ui->channels, format, path) != 0) {
    ctui_wm_audio_msg(ui, 1, "Can't save: %s", ui->export.err);
    return;
  }
  ui->saving = 1;
  ctui_wm_audio_msg(ui, 0, "Saving\xe2\x80\xa6");
  ctui_wm_audio_tick_update(ui);
}

void ctui_wm_audio_play_toggle(AUDIO_UI *ui) {
  if (ui->playing) {
    ctui_wm_audio_play_stop(ui->play);
    ui->playing = 0;
    ctui_wm_audio_msg(ui, 0, "Stopped");
    ctui_wm_audio_tick_update(ui);
    return;
  }
  if (ui->recording) {
    ctui_wm_audio_msg(ui, 1, "Recording: r stops it");
    return;
  }
  size_t n = ctui_wm_audio_frames(ui);
  size_t from = ui->cursor, to = n;
  if (ui->sel_b > ui->sel_a) {
    from = ui->sel_a;
    to = ui->sel_b;
  } else if (from >= n) {
    from = 0;
  }
  if (!n || from >= to) {
    ctui_wm_audio_msg(ui, 1, "Nothing to play");
    return;
  }
  char err[256] = "";
  if (!ctui_wm_audio_pw(ui)) {
    return;
  }
  if (ctui_wm_audio_play_start(ui->play, &ui->doc, ui->src, ui->rate,
                               ui->channels, from, to, err, sizeof err) != 0) {
    ctui_wm_audio_msg(ui, 1, "Can't play: %s", err);
    return;
  }
  ui->playing = 1;
  ui->playhead = from;
  ui->msg[0] = '\0';
  ctui_wm_audio_tick_update(ui);
}

/* --- the tick: the workers and the playback followed --- */

static void loading_tick(AUDIO_UI *ui) {
  CTUI_WM_AUDIO_DECODE *d = ui->jobs[ui->nsrc - 1];
  int st = ctui_wm_audio_decode_state(d);
  size_t n = ctui_wm_audio_source_frames(&d->src);
  ui->doc.p[ui->doc.n - 1].len = n;
  ui->load_ms += TICK_MS;
  if (ui->load_ms >= LOAD_REDRAW_MS) {
    ui->load_ms = 0;
    ui->lanes_dirty = 1;
  }
  if (st == CTUI_WM_AUDIO_JOB_RUNNING) {
    return;
  }
  ctui_wm_audio_decode_join(d, 0);
  ui->loading = 0;
  ui->lanes_dirty = 1;
  const char *slash = strrchr(ui->file, '/');
  const char *name = slash ? slash + 1 : ui->file;
  if (st != CTUI_WM_AUDIO_JOB_DONE) {
    ctui_wm_audio_msg(ui, 1, "Can't open %s: %s", ui->file[0] ? name : "it",
                      d->err);
    ctui_wm_audio_doc_close(ui);
    ctui_wm_audio_title_set(ui);
    return;
  }
  if (d->total != n) {
    ctui_wm_audio_fit(ui); /* it said another length */
  }
  char len[32];
  ctui_wm_audio_time(n, ui->rate, len, sizeof len);
  ctui_logf(E_INF,
            "[CTUI_WM:AUDIO] - %s read: %zu frames, %zu blocks in %ld ms\n",
            ui->file[0] ? name : d->src.path, n,
            ctui_wm_audio_sums_count(&d->sums), ms_since(&ui->open_t));
  if (!ui->file[0]) {
    ctui_wm_audio_msg(ui, 0, "Recovered a recording of %s: ctrl+s saves it",
                      len);
    return;
  }
  ctui_wm_audio_msg(ui, 0, "Opened %s: %s%s", name, len,
                    d->file_channels > 2 ? " (its first two channels)" : "");
}

static void saving_tick(AUDIO_UI *ui) {
  int st = atomic_load(&ui->export.state);
  if (st == CTUI_WM_AUDIO_JOB_RUNNING) {
    return;
  }
  ctui_wm_audio_export_join(&ui->export, 0);
  ui->saving = 0;
  const char *slash = strrchr(ui->export.path, '/');
  const char *name = slash ? slash + 1 : ui->export.path;
  if (st == CTUI_WM_AUDIO_JOB_DONE) {
    ui->dirty = 0;
    snprintf(ui->file, sizeof ui->file, "%s", ui->export.path);
    snprintf(ui->file_format, sizeof ui->file_format, "%s",
             ctui_wm_audio_format_names[ui->export.format]);
    ctui_wm_audio_msg(ui, 0, "Saved %s (%s)", name,
                      ctui_wm_audio_format_names[ui->export.format]);
    ctui_wm_audio_title_set(ui);
  } else {
    ctui_wm_audio_msg(ui, 1, "Can't save %s: %s", name, ui->export.err);
  }
}

static int on_tick(CTUI_WIDGET *self, CTUI_EVENT *ev) {
  AUDIO_UI *ui = self->widget_data;
  (void)ev;
  if (ui->loading) {
    loading_tick(ui);
  }
  if (ui->saving) {
    saving_tick(ui);
  }
  if (ui->playing) {
    size_t pos = 0;
    ui->playing = ctui_wm_audio_play_where(ui->play, &pos);
    ui->playhead = pos;
    if (ui->playing) {
      ctui_wm_audio_follow(ui, pos);
    } else {
      ctui_wm_audio_play_stop(ui->play);
    }
  }
  ctui_wm_audio_record_tick(ui, TICK_MS);
  ctui_wm_audio_pick_tick(ui);
  ctui_wm_audio_tick_update(ui);
  return 1;
}

void ctui_wm_audio_tick_update(AUDIO_UI *ui) {
  int want = ui->loading || ui->saving || ui->playing || ui->recording ||
             ui->monitoring || ui->pick_open;
  if (want && !ui->tick) {
    ui->tick = ctui_timer_register(TICK_MS, &ui->status_w, on_tick);
  } else if (!want && ui->tick) {
    ctui_timer_cancel(ui->tick);
    ui->tick = NULL;
  }
}

void ctui_wm_audio_quit(AUDIO_UI *ui) {
  ctui_wm_audio_record_end(ui, NULL);
  if (!ctui_wm_audio_unsaved_ask(ui, AUDIO_AFTER_QUIT)) {
    ctui_app_quit();
  }
}

/* the recorded sources left in the spool dir (their sidecars synced), out
 * of the document, for the next start's sweep to offer back */
static void keep_takes(AUDIO_UI *ui) {
  for (int i = 0; i < ui->nsrc; i++) {
    CTUI_WM_AUDIO_SOURCE *src = &ui->jobs[i]->src;
    if (!src->origin[0] && ctui_wm_audio_source_frames(src) > 0) {
      ctui_wm_audio_source_finish(src);
      ctui_wm_audio_source_close(src, 0);
      ctui_logf(E_INF, "[CTUI_WM:AUDIO] - unsaved take kept: %s\n", src->side);
    }
  }
}

/* --- setup --- */

static void usage(FILE *f) {
  fprintf(f, "usage: ctui-audio [--config=PATH] [FILE]\n"
             "A small audio recorder/editor: a take opened from FILE (WAV, "
             "FLAC, mp3, ogg,\n...) or recorded from any PipeWire source, as "
             "a waveform coloured by its\nbands; zoom, select, play, save as "
             "WAV or FLAC. See docs/audio.md.\n");
}

/* the state's starting values: what isn't zero, and what points into it */
static void ui_init(AUDIO_UI *ui) {
  ui->rate = 48000;
  ui->channels = 2;
  ui->fpp = 1;
  ui->lane_px = 1;
  ui->cell_w = 10;
  ui->cell_h = 20;
  ui->lanes_dirty = 1;
  ui->fitted = 1;
  ui->dlg = (CTUI_DIALOG){.progress = -1};
  ctui_wm_audio_edit_init(ui);
  ctui_wm_audio_record_init(ui);
}

int main(int argc, char **argv) {
  static AUDIO_UI state;
  AUDIO_UI *ui = &state;
  ui_init(ui);
  if (ctui_wm_appshell_init(&ui->sh, "audio", &argc, argv) != 0) {
    return 2;
  }
  const char *path = NULL;
  for (int i = 1; i < argc; i++) {
    const char *a = argv[i];
    if (!strcmp(a, "-h") || !strcmp(a, "--help")) {
      usage(stdout);
      return 0;
    }
    if ((a[0] == '-' && a[1]) || path) {
      usage(stderr);
      return 2;
    }
    path = a;
  }
  if (ctui_wm_audio_spool_dir(ui->spool, sizeof ui->spool) != 0) {
    fprintf(stderr, "ctui-audio: can't make the spool dir (XDG_STATE_HOME)\n");
    return 1;
  }
  /* what dead instances left: file copies go, recordings stay for recovery
   * (asked about below) */
  char kept[4][CTUI_WM_AUDIO_PATH];
  int left = ctui_wm_audio_spool_sweep(ui->spool, kept, 4);
  if (left > 0) {
    ctui_logf(E_INF, "[CTUI_WM:AUDIO] - %d recording(s) left in %s\n", left,
              ui->spool);
  }

  CTUI_GFX_MODE gfx = CTUI_GFX_KITTY;
  int rows, cols;
  /* a ctui-term pane's link when there's one, else the terminal */
  if (ctui_wm_appshell_start(&ui->sh, E_WRN | E_ERR, &gfx, &rows, &cols) != 0) {
    fprintf(stderr, "ctui-audio: can't set up the terminal\n");
    return 1;
  }
  CTUI_SCREEN *screen = ctui_screen_create(rows, cols);
  ui->dlg.style = &ui->sh.style;

  ui->header_w = ctui_widget_make(0, 0, 0, 0, ui, ctui_wm_audio_header_render,
                                  ctui_wm_audio_header_layout);
  ui->ruler_w = ctui_widget_make(0, 0, 0, 0, ui, ctui_wm_audio_ruler_render,
                                 ctui_wm_audio_ruler_layout);
  ui->lanes_w = ctui_widget_make(0, 0, 0, 0, ui, ctui_wm_audio_lanes_render,
                                 ctui_wm_audio_lanes_layout);
  ui->status_w = ctui_widget_make(0, 0, 0, 0, ui, ctui_wm_audio_status_render,
                                  ctui_wm_audio_status_layout);
  ui->pick_title_w =
      ctui_widget_make(0, 0, 0, 0, ui, ctui_wm_audio_pick_title_render,
                       ctui_wm_audio_pick_title_layout);
  ui->pick_w =
      ctui_widget_make(0, 0, 0, 0, &ui->pick, ctui_wm_audio_pick_render,
                       ctui_wm_audio_pick_layout);
  ui->dlg_w = ctui_widget_make(0, 0, 0, 0, &ui->dlg, ctui_wm_audio_dlg_render,
                               ctui_wm_audio_full_layout);
  /* kitty: the lanes as images; any other terminal: their text render */
  ui->kitty = gfx == CTUI_GFX_KITTY;
  if (ui->kitty) {
    ctui_widget_set_gfx_renderer(&ui->lanes_w, CTUI_GFX_KITTY,
                                 ctui_wm_audio_lanes_gfx);
  }
  /* the source picker's list is drawn by its box (record.c) */
  CTUI_WIDGET *widgets[] = {&ui->header_w, &ui->ruler_w,      &ui->lanes_w,
                            &ui->status_w, &ui->pick_title_w, &ui->dlg_w};
  if (ctui_app_init(&ui->app, widgets, 6, rows, cols) != 0) {
    ctui_shutdown();
    fprintf(stderr, "ctui-audio: can't set up the app\n");
    return 1;
  }
  ctui_wm_appshell_setup(&ui->sh, &ui->app, &ui->header_w);
  /* the selectors a test reads (node/ui.h; nothing without ui/) */
  ctui_ui_name(ui->sh.ui, &ui->dlg, "dialog", CTUI_UI_RDONLY, NULL, NULL);
  ctui_ui_name(ui->sh.ui, &ui->edit.gain_entry, "gain", CTUI_UI_RDONLY, NULL,
               NULL);
  ctui_ui_name(ui->sh.ui, &ui->pick, "sources", CTUI_UI_RDONLY, NULL, NULL);
  ctui_event_register("input", CTUI_KEYPRESS_EVENT, &ui->header_w,
                      ctui_wm_audio_on_key);
  ctui_event_register("input", CTUI_MOUSE_EVENT, &ui->header_w,
                      ctui_wm_audio_on_mouse);
  ctui_wm_audio_cell_px(ui);
  ctui_wm_audio_title_set(ui);
  if (path) {
    ctui_wm_audio_open(ui, path);
  }
  if (left > 0) {
    ctui_wm_audio_leftovers(ui, kept, left);
  }

  ctui_wm_appshell_attach(&ui->sh, screen);
  ctui_app_run(&ui->app, screen, 0);

  ctui_wm_appshell_done(&ui->sh);

  if (ui->saving) { /* a save under way is let finish: it's the user's file */
    ctui_wm_audio_export_join(&ui->export, 0);
  }
  ctui_wm_audio_record_end(ui, NULL);
  if (ui->dirty) {
    keep_takes(
        ui); /* ended some other way than asked: offered back next time */
  }
  ctui_wm_audio_doc_close(ui);
  ctui_wm_audio_pw_done(ui);
  ctui_wm_audio_images_free(ui);
  ctui_wm_audio_text_free(ui);
  ctui_app_free(&ui->app);
  ctui_wm_appshell_stop(&ui->sh); /* the link gives the screen its sink back */
  ctui_screen_free(screen);
  ctui_shutdown();
  return 0;
}
