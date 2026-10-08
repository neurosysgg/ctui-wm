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

CTUI_WM_APPSHELL g_sh;
static CTUI_APP g_app; /* static: ctui has a global g_app of its own */

CTUI_WM_AUDIO_DECODE *g_jobs[AUDIO_SOURCES];
CTUI_WM_AUDIO_SOURCE *g_src[AUDIO_SOURCES];
CTUI_WM_AUDIO_SUMS *g_sums[AUDIO_SOURCES];
int g_nsrc;
CTUI_WM_AUDIO_PIECES g_doc;
int g_rate = 48000, g_channels = 2;
int g_loading;
char g_file[4096];
char g_file_format[64];
char g_spool[4096];

double g_from, g_fpp = 1;
size_t g_cursor, g_sel_a, g_sel_b;
int g_lane_px = 1;
int g_cell_w = 10, g_cell_h = 20;
int g_kitty;
int g_lanes_dirty = 1;
int g_fitted = 1;

CTUI_WM_AUDIO_PLAY *g_play;
int g_playing;
size_t g_playhead;

CTUI_WM_AUDIO_EXPORT g_export;
int g_saving;

CTUI_DIALOG g_dlg = {.progress = -1};
int g_dlg_kind;
char g_save_path[4096];

char g_msg[512];
int g_msg_error;

CTUI_WIDGET g_header_w, g_ruler_w, g_lanes_w, g_status_w, g_dlg_w,
    g_pick_title_w, g_pick_w;

#define TICK_MS 33         /* the playhead's pace: ~30 fps */
#define LOAD_REDRAW_MS 250 /* a file coming in: the lane this often */

static CTUI_TIMER *g_tick;
static int g_load_ms;
static struct timespec g_open_t; /* when the file started coming in */

static long ms_since(const struct timespec *t) {
  struct timespec n;
  clock_gettime(CLOCK_MONOTONIC, &n);
  return (long)(n.tv_sec - t->tv_sec) * 1000 +
         (n.tv_nsec - t->tv_nsec) / 1000000;
}

void ctui_wm_audio_msg(int error, const char *fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(g_msg, sizeof g_msg, fmt, ap);
  va_end(ap);
  g_msg_error = error;
  if (error) {
    ctui_logf(E_WRN, "[CTUI_WM:AUDIO] - %s\n", g_msg);
  }
}

size_t ctui_wm_audio_frames(void) {
  return ctui_wm_audio_pieces_frames(&g_doc);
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

void ctui_wm_audio_title_set(void) {
  char t[300];
  const char *slash = strrchr(g_file, '/');
  if (g_file[0]) {
    snprintf(t, sizeof t, "Audio \xc2\xb7 %s", slash ? slash + 1 : g_file);
  } else {
    snprintf(t, sizeof t, "Audio");
  }
  ctui_wm_appshell_title(t);
}

void ctui_wm_audio_fit(void) {
  size_t n = ctui_wm_audio_frames();
  if (g_loading && g_nsrc && g_jobs[g_nsrc - 1]->total > n) {
    n = g_jobs[g_nsrc - 1]->total; /* the whole file, as it comes in */
  }
  g_from = 0;
  g_fitted = 1;
  g_fpp = (double)(n ? n : (size_t)g_rate) /
          (double)(g_lane_px > 0 ? g_lane_px : 1);
  g_lanes_dirty = 1;
}

/* --- the document's life --- */

void ctui_wm_audio_doc_close(void) {
  ctui_wm_audio_record_end(NULL);
  if (g_play) {
    ctui_wm_audio_play_stop(g_play);
  }
  g_playing = 0;
  for (int i = 0; i < g_nsrc; i++) {
    ctui_wm_audio_decode_join(g_jobs[i], 1);
    ctui_wm_audio_sums_free(&g_jobs[i]->sums);
    ctui_wm_audio_source_close(&g_jobs[i]->src, 1);
    free(g_jobs[i]);
    g_jobs[i] = NULL;
    g_src[i] = NULL;
    g_sums[i] = NULL;
  }
  g_nsrc = 0;
  g_loading = 0;
  ctui_wm_audio_pieces_free(&g_doc);
  ctui_wm_audio_edit_reset();
  g_cursor = g_sel_a = g_sel_b = 0;
  g_file[0] = g_file_format[0] = '\0';
  g_dirty = 0;
  g_lanes_dirty = 1;
}

/* d (a job under way) as the document, one piece of all of it */
static void doc_take(CTUI_WM_AUDIO_DECODE *d, const char *file) {
  ctui_wm_audio_doc_close();
  g_jobs[0] = d;
  g_src[0] = &d->src;
  g_sums[0] = &d->sums;
  g_nsrc = 1;
  g_rate = d->src.rate;
  g_channels = d->src.channels;
  CTUI_WM_AUDIO_PIECE p = {.source = 0, .gain = 1};
  ctui_wm_audio_pieces_add(&g_doc, &p);
  g_loading = 1;
  g_load_ms = 0;
  clock_gettime(CLOCK_MONOTONIC, &g_open_t);
  snprintf(g_file, sizeof g_file, "%s", file);
  snprintf(g_file_format, sizeof g_file_format, "%s", d->format);
  ctui_wm_audio_fit();
  ctui_wm_audio_title_set();
  ctui_wm_audio_tick_update();
}

int ctui_wm_audio_open(const char *path) {
  if (g_saving || g_recording) {
    ctui_wm_audio_msg(1, g_saving ? "Still saving: open it after"
                                  : "Recording: stop it first");
    return -1;
  }
  char abs[PATH_MAX];
  if (!realpath(path, abs)) {
    ctui_wm_audio_msg(1, "%s: %s", path, strerror(errno));
    return -1;
  }
  CTUI_WM_AUDIO_DECODE *d = calloc(1, sizeof *d);
  char err[256] = "";
  if (!d || ctui_wm_audio_decode_start(d, abs, g_spool, err, sizeof err) != 0) {
    const char *slash = strrchr(abs, '/');
    ctui_wm_audio_msg(1, "Can't open %s: %s", slash ? slash + 1 : abs,
                      d ? err : "out of memory");
    free(d);
    return -1;
  }
  doc_take(d, abs);
  ctui_wm_audio_msg(0, "Opening\xe2\x80\xa6");
  ctui_logf(E_INF, "[CTUI_WM:AUDIO] - opening %s (%s, %d Hz, %d of %d ch)\n",
            abs, d->format, d->src.rate, d->src.channels, d->file_channels);
  return 0;
}

int ctui_wm_audio_recover(const char *side) {
  CTUI_WM_AUDIO_DECODE *d = calloc(1, sizeof *d);
  char err[256] = "";
  if (!d || ctui_wm_audio_decode_recover(d, side, err, sizeof err) != 0) {
    ctui_wm_audio_msg(1, "Can't recover the recording: %s",
                      d ? err : "out of memory");
    free(d);
    return -1;
  }
  doc_take(d, "");
  g_dirty = 1; /* it was never saved */
  ctui_wm_audio_msg(0, "Recovering\xe2\x80\xa6 (ctrl+s saves it)");
  ctui_logf(E_INF, "[CTUI_WM:AUDIO] - recovering %s as %s (%zu frames)\n", side,
            d->src.path, d->total);
  return 0;
}

void ctui_wm_audio_save_start(const char *path, int format) {
  if (g_recording) {
    ctui_wm_audio_msg(1, "Recording: stop it first");
    return;
  }
  if (ctui_wm_audio_export_start(&g_export, &g_doc, g_src, g_rate, g_channels,
                                 format, path) != 0) {
    ctui_wm_audio_msg(1, "Can't save: %s", g_export.err);
    return;
  }
  g_saving = 1;
  ctui_wm_audio_msg(0, "Saving\xe2\x80\xa6");
  ctui_wm_audio_tick_update();
}

void ctui_wm_audio_play_toggle(void) {
  if (g_playing) {
    ctui_wm_audio_play_stop(g_play);
    g_playing = 0;
    ctui_wm_audio_msg(0, "Stopped");
    ctui_wm_audio_tick_update();
    return;
  }
  if (g_recording) {
    ctui_wm_audio_msg(1, "Recording: r stops it");
    return;
  }
  size_t n = ctui_wm_audio_frames();
  size_t from = g_cursor, to = n;
  if (g_sel_b > g_sel_a) {
    from = g_sel_a;
    to = g_sel_b;
  } else if (from >= n) {
    from = 0;
  }
  if (!n || from >= to) {
    ctui_wm_audio_msg(1, "Nothing to play");
    return;
  }
  char err[256] = "";
  if (!ctui_wm_audio_pw()) {
    return;
  }
  if (ctui_wm_audio_play_start(g_play, &g_doc, g_src, g_rate, g_channels, from,
                               to, err, sizeof err) != 0) {
    ctui_wm_audio_msg(1, "Can't play: %s", err);
    return;
  }
  g_playing = 1;
  g_playhead = from;
  g_msg[0] = '\0';
  ctui_wm_audio_tick_update();
}

/* --- the tick: the workers and the playback followed --- */

static void loading_tick(void) {
  CTUI_WM_AUDIO_DECODE *d = g_jobs[g_nsrc - 1];
  int st = ctui_wm_audio_decode_state(d);
  size_t n = ctui_wm_audio_source_frames(&d->src);
  g_doc.p[g_doc.n - 1].len = n;
  g_load_ms += TICK_MS;
  if (g_load_ms >= LOAD_REDRAW_MS) {
    g_load_ms = 0;
    g_lanes_dirty = 1;
  }
  if (st == CTUI_WM_AUDIO_JOB_RUNNING) {
    return;
  }
  ctui_wm_audio_decode_join(d, 0);
  g_loading = 0;
  g_lanes_dirty = 1;
  const char *slash = strrchr(g_file, '/');
  const char *name = slash ? slash + 1 : g_file;
  if (st != CTUI_WM_AUDIO_JOB_DONE) {
    ctui_wm_audio_msg(1, "Can't open %s: %s", g_file[0] ? name : "it", d->err);
    ctui_wm_audio_doc_close();
    ctui_wm_audio_title_set();
    return;
  }
  if (d->total != n) {
    ctui_wm_audio_fit(); /* it said another length */
  }
  char len[32];
  ctui_wm_audio_time(n, g_rate, len, sizeof len);
  ctui_logf(E_INF,
            "[CTUI_WM:AUDIO] - %s read: %zu frames, %zu blocks in %ld ms\n",
            g_file[0] ? name : d->src.path, n,
            ctui_wm_audio_sums_count(&d->sums), ms_since(&g_open_t));
  if (!g_file[0]) {
    ctui_wm_audio_msg(0, "Recovered a recording of %s: ctrl+s saves it", len);
    return;
  }
  ctui_wm_audio_msg(0, "Opened %s: %s%s", name, len,
                    d->file_channels > 2 ? " (its first two channels)" : "");
}

static void saving_tick(void) {
  int st = atomic_load(&g_export.state);
  if (st == CTUI_WM_AUDIO_JOB_RUNNING) {
    return;
  }
  ctui_wm_audio_export_join(&g_export, 0);
  g_saving = 0;
  const char *slash = strrchr(g_export.path, '/');
  const char *name = slash ? slash + 1 : g_export.path;
  if (st == CTUI_WM_AUDIO_JOB_DONE) {
    g_dirty = 0;
    snprintf(g_file, sizeof g_file, "%s", g_export.path);
    snprintf(g_file_format, sizeof g_file_format, "%s",
             ctui_wm_audio_format_names[g_export.format]);
    ctui_wm_audio_msg(0, "Saved %s (%s)", name,
                      ctui_wm_audio_format_names[g_export.format]);
    ctui_wm_audio_title_set();
  } else {
    ctui_wm_audio_msg(1, "Can't save %s: %s", name, g_export.err);
  }
}

static int on_tick(CTUI_WIDGET *self, CTUI_EVENT *ev) {
  (void)self;
  (void)ev;
  if (g_loading) {
    loading_tick();
  }
  if (g_saving) {
    saving_tick();
  }
  if (g_playing) {
    size_t pos = 0;
    g_playing = ctui_wm_audio_play_where(g_play, &pos);
    g_playhead = pos;
    if (g_playing) {
      ctui_wm_audio_follow(pos);
    } else {
      ctui_wm_audio_play_stop(g_play);
    }
  }
  ctui_wm_audio_record_tick(TICK_MS);
  ctui_wm_audio_pick_tick();
  ctui_wm_audio_tick_update();
  return 1;
}

void ctui_wm_audio_tick_update(void) {
  int want = g_loading || g_saving || g_playing || g_recording ||
             g_monitoring || g_pick_open;
  if (want && !g_tick) {
    g_tick = ctui_timer_register(TICK_MS, &g_status_w, on_tick);
  } else if (!want && g_tick) {
    ctui_timer_cancel(g_tick);
    g_tick = NULL;
  }
}

void ctui_wm_audio_quit(void) {
  ctui_wm_audio_record_end(NULL);
  if (!ctui_wm_audio_unsaved_ask(AUDIO_AFTER_QUIT)) {
    ctui_app_quit();
  }
}

/* the recorded sources left in the spool dir (their sidecars synced), out
 * of the document, for the next start's sweep to offer back */
static void keep_takes(void) {
  for (int i = 0; i < g_nsrc; i++) {
    CTUI_WM_AUDIO_SOURCE *src = &g_jobs[i]->src;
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

int main(int argc, char **argv) {
  if (ctui_wm_appshell_init(&g_sh, "audio", &argc, argv) != 0) {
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
  if (ctui_wm_audio_spool_dir(g_spool, sizeof g_spool) != 0) {
    fprintf(stderr, "ctui-audio: can't make the spool dir (XDG_STATE_HOME)\n");
    return 1;
  }
  /* what dead instances left: file copies go, recordings stay for recovery
   * (asked about below) */
  static char kept[4][CTUI_WM_AUDIO_PATH];
  int left = ctui_wm_audio_spool_sweep(g_spool, kept, 4);
  if (left > 0) {
    ctui_logf(E_INF, "[CTUI_WM:AUDIO] - %d recording(s) left in %s\n", left,
              g_spool);
  }

  CTUI_GFX_MODE gfx = CTUI_GFX_KITTY;
  if (ctui_init(E_WRN | E_ERR, &gfx) != 0) {
    fprintf(stderr, "ctui-audio: can't set up the terminal\n");
    return 1;
  }
  int rows, cols;
  ctui_get_termsize(&rows, &cols);
  CTUI_SCREEN *screen = ctui_screen_create(rows, cols);
  g_dlg.style = &g_sh.style;

  g_header_w = ctui_widget_make(0, 0, 0, 0, NULL, ctui_wm_audio_header_render,
                                ctui_wm_audio_header_layout);
  g_ruler_w = ctui_widget_make(0, 0, 0, 0, NULL, ctui_wm_audio_ruler_render,
                               ctui_wm_audio_ruler_layout);
  g_lanes_w = ctui_widget_make(0, 0, 0, 0, NULL, ctui_wm_audio_lanes_render,
                               ctui_wm_audio_lanes_layout);
  g_status_w = ctui_widget_make(0, 0, 0, 0, NULL, ctui_wm_audio_status_render,
                                ctui_wm_audio_status_layout);
  g_pick_title_w =
      ctui_widget_make(0, 0, 0, 0, NULL, ctui_wm_audio_pick_title_render,
                       ctui_wm_audio_pick_title_layout);
  g_pick_w = ctui_widget_make(0, 0, 0, 0, &g_pick, ctui_wm_audio_pick_render,
                              ctui_wm_audio_pick_layout);
  g_dlg_w = ctui_widget_make(0, 0, 0, 0, &g_dlg, ctui_wm_audio_dlg_render,
                             ctui_wm_audio_full_layout);
  /* kitty: the lanes as images; any other terminal: their text render */
  g_kitty = gfx == CTUI_GFX_KITTY;
  if (g_kitty) {
    ctui_widget_set_gfx_renderer(&g_lanes_w, CTUI_GFX_KITTY,
                                 ctui_wm_audio_lanes_gfx);
  }
  /* the source picker's list is drawn by its box (record.c) */
  CTUI_WIDGET *widgets[] = {&g_header_w, &g_ruler_w,      &g_lanes_w,
                            &g_status_w, &g_pick_title_w, &g_dlg_w};
  if (ctui_app_init(&g_app, widgets, 6, rows, cols) != 0) {
    ctui_shutdown();
    fprintf(stderr, "ctui-audio: can't set up the app\n");
    return 1;
  }
  ctui_wm_appshell_setup(&g_sh, &g_app, &g_header_w);
  ctui_event_register("input", CTUI_KEYPRESS_EVENT, &g_header_w,
                      ctui_wm_audio_on_key);
  ctui_event_register("input", CTUI_MOUSE_EVENT, &g_header_w,
                      ctui_wm_audio_on_mouse);
  ctui_wm_audio_cell_px();
  ctui_wm_audio_title_set();
  if (path) {
    ctui_wm_audio_open(path);
  }
  if (left > 0) {
    ctui_wm_audio_leftovers(kept, left);
  }

  ctui_app_run(&g_app, screen, 0);

  if (g_saving) { /* a save under way is let finish: it's the user's file */
    ctui_wm_audio_export_join(&g_export, 0);
  }
  ctui_wm_audio_record_end(NULL);
  if (g_dirty) {
    keep_takes(); /* ended some other way than asked: offered back next time */
  }
  ctui_wm_audio_doc_close();
  ctui_wm_audio_pw_done();
  ctui_wm_audio_images_free();
  ctui_wm_audio_text_free();
  ctui_app_free(&g_app);
  ctui_screen_free(screen);
  ctui_shutdown();
  return 0;
}
