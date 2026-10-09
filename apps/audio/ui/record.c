/* ctui-audio recording: the take into the document at the cursor, arming
 * (the level with nothing kept), the source picker, the meter, the takes
 * left behind by a crash offered back */
#define _GNU_SOURCE

#include "audio_internal.h"

#include "look/drawn.h"

#include "ballistics.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>

/* frames kept ready ahead of the realtime thread: the UI may stall this
 * long (a redraw, a busy terminal) before a dropout */
#define AHEAD_S 10
#define REC_REDRAW_MS 500 /* the growing lane this often */
#define METER_FLOOR (-60.0f)

CTUI_WM_AUDIO_PW *g_pw;
static CTUI_WM_AUDIO_REC *g_rec;
static CTUI_WM_AUDIO_TAKE g_take;
int g_recording, g_monitoring;
int g_dirty;
static int g_rec_piece;     /* the take's piece in g_doc */
static int g_rec_undo;      /* the take's undo snapshot was taken */
static size_t g_rec_at;     /* the document frame it went in at */
static int g_monitor_after; /* armed before the take: armed again after */
static int g_rec_redraw_ms;

/* what to record from: "" = the default source */
static char g_node[128];
static int g_node_sink;
char g_rec_label[160] = "the default source";

/* the meter, dBFS: the bar, its held peak; a clip latched until the next
 * start */
static float g_bar[2] = {METER_FLOOR, METER_FLOOR},
             g_hold[2] = {METER_FLOOR, METER_FLOOR}, g_hold_age[2];
static int g_clipped;

/* --- the connection --- */

static CTUI_WM_AUDIO_PW *pw_get(void) {
  if (g_pw && atomic_load(&g_pw->gone)) {
    /* PipeWire went away: start over (nothing may be using it now) */
    if (g_playing || g_recording || g_monitoring) {
      return NULL;
    }
    ctui_wm_audio_play_free(g_play);
    ctui_wm_audio_rec_free(g_rec);
    ctui_wm_audio_pw_free(g_pw);
    g_play = NULL;
    g_rec = NULL;
    g_pw = NULL;
  }
  char err[256] = "";
  if (!g_pw && !(g_pw = ctui_wm_audio_pw_new(err, sizeof err))) {
    ctui_wm_audio_msg(1, "No PipeWire: %s", err);
    return NULL;
  }
  if (!g_rec && !(g_rec = ctui_wm_audio_rec_new(g_pw))) {
    ctui_wm_audio_msg(1, "Out of memory");
    return NULL;
  }
  if (!g_play && !(g_play = ctui_wm_audio_play_new(g_pw))) {
    ctui_wm_audio_msg(1, "Out of memory");
    return NULL;
  }
  return g_pw;
}

CTUI_WM_AUDIO_PW *ctui_wm_audio_pw(void) { return pw_get(); }

void ctui_wm_audio_pw_done(void) {
  ctui_wm_audio_rec_free(g_rec);
  ctui_wm_audio_play_free(g_play);
  ctui_wm_audio_pw_free(g_pw);
  g_rec = NULL;
  g_play = NULL;
  g_pw = NULL;
}

/* the node to capture (g_node, or the default source), its channels, the
 * graph's rate. 0, or -1 (none there: message set) */
static int resolve(char name[128], int *sink, int *channels, int *rate) {
  CTUI_WM_PW_NODE nodes[CTUI_WM_PW_MAX_NODES];
  char def_sink[128], def_source[128];
  int n = ctui_wm_audio_pw_nodes(g_pw, nodes, CTUI_WM_PW_MAX_NODES, def_sink,
                                 def_source, rate);
  const char *want = g_node[0] ? g_node : def_source;
  *sink = g_node[0] ? g_node_sink : 0;
  for (int i = 0; i < n; i++) {
    if (strcmp(nodes[i].name, want) == 0 && nodes[i].sink == *sink) {
      snprintf(name, 128, "%s", nodes[i].name);
      *channels = nodes[i].channels == 1 ? 1 : 2;
      if (!g_node[0]) {
        snprintf(g_rec_label, sizeof g_rec_label, "%s", nodes[i].desc);
      }
      return 0;
    }
  }
  if (!g_node[0] && !n) {
    ctui_wm_audio_msg(1, "PipeWire has no sources yet: try again");
  } else if (!g_node[0]) {
    ctui_wm_audio_msg(1, "No default source to record from: S picks one");
  } else {
    ctui_wm_audio_msg(1, "%s is gone: S picks another source", g_rec_label);
  }
  return -1;
}

static void meter_reset(void) {
  for (int c = 0; c < 2; c++) {
    g_bar[c] = g_hold[c] = METER_FLOOR;
    g_hold_age[c] = 0;
  }
  g_clipped = 0;
}

/* --- arming --- */

static void monitor_stop(void) {
  if (g_monitoring) {
    ctui_wm_audio_rec_stop(g_rec);
    g_monitoring = 0;
  }
}

static int monitor_start(void) {
  if (!pw_get()) {
    return -1;
  }
  char name[128];
  int sink, ch, rate;
  if (resolve(name, &sink, &ch, &rate) != 0) {
    return -1;
  }
  rate = g_nsrc ? g_rate : rate > 0 ? rate : 48000;
  ctui_wm_audio_take_init(&g_take, NULL, g_nsrc ? g_channels : ch);
  char err[256];
  if (ctui_wm_audio_rec_start(g_rec, name, sink, rate, &g_take, err,
                              sizeof err) != 0) {
    ctui_wm_audio_msg(1, "Can't listen to %s: %s", g_rec_label, err);
    return -1;
  }
  meter_reset();
  g_monitoring = 1;
  return 0;
}

void ctui_wm_audio_monitor_toggle(void) {
  if (g_recording) {
    ctui_wm_audio_msg(0, "Recording: the level shows already");
    return;
  }
  if (g_monitoring) {
    monitor_stop();
    ctui_wm_audio_msg(0, "Disarmed");
  } else if (monitor_start() == 0) {
    ctui_wm_audio_msg(0, "Armed: %s's level, nothing kept (r records)",
                      g_rec_label);
  }
  ctui_wm_audio_tick_update();
}

/* --- recording --- */

static size_t take_frames(void) {
  return ctui_wm_audio_source_frames(g_src[g_doc.p[g_rec_piece].source]);
}

static void dropouts(char *out, size_t cap) {
  unsigned drops = atomic_load(&g_take.drops);
  size_t lost = atomic_load(&g_take.dropped);
  if (!drops) {
    out[0] = '\0';
    return;
  }
  char t[32];
  ctui_wm_audio_time(lost, g_rate, t, sizeof t);
  snprintf(out, cap, " \xc2\xb7 %u dropout%s, %s lost", drops,
           drops == 1 ? "" : "s", t);
}

void ctui_wm_audio_record_end(const char *why) {
  if (!g_recording) {
    return;
  }
  ctui_wm_audio_rec_stop(g_rec);
  g_recording = 0;
  int k = g_doc.p[g_rec_piece].source;
  CTUI_WM_AUDIO_DECODE *job = g_jobs[k];
  size_t n = ctui_wm_audio_source_frames(&job->src);
  ctui_wm_audio_sums_feed(&job->sums, &job->src);
  ctui_wm_audio_sums_finish(&job->sums, &job->src);
  ctui_wm_audio_source_finish(&job->src);
  g_doc.p[g_rec_piece].len = n;
  g_lanes_dirty = 1;
  char drop[96];
  dropouts(drop, sizeof drop);
  if (n == 0) {
    /* nothing came: no piece, no source (it's the last one) */
    memmove(&g_doc.p[g_rec_piece], &g_doc.p[g_rec_piece + 1],
            (size_t)(g_doc.n - g_rec_piece - 1) * sizeof *g_doc.p);
    g_doc.n--;
    ctui_wm_audio_sums_free(&job->sums);
    ctui_wm_audio_source_close(&job->src, 1);
    free(job);
    g_jobs[k] = NULL;
    g_src[k] = NULL;
    g_sums[k] = NULL;
    g_nsrc--;
    if (g_rec_undo) {
      ctui_wm_audio_edit_cancel();
    }
    ctui_wm_audio_msg(1, "Nothing recorded%s%s", why ? ": " : "",
                      why ? why : "");
  } else {
    char len[32];
    ctui_wm_audio_time(n, g_rate, len, sizeof len);
    ctui_wm_audio_msg(why || drop[0], "Recorded %s%s%s%s", len, drop,
                      why ? " \xc2\xb7 " : "", why ? why : "");
    g_cursor = g_rec_at + n;
  }
  ctui_logf(E_INF,
            "[CTUI_WM:AUDIO] - take ended: %zu frames, %u dropouts%s%s\n", n,
            atomic_load(&g_take.drops), why ? ": " : "", why ? why : "");
  if (!g_nsrc && !g_doc.n) {
    ctui_wm_audio_doc_close();
  }
  if (g_monitor_after) {
    g_monitor_after = 0;
    monitor_start();
  }
  ctui_wm_audio_title_set();
  ctui_wm_audio_tick_update();
}

static void record_start(void) {
  if (g_loading || g_saving) {
    ctui_wm_audio_msg(1, g_loading ? "Still reading the file"
                                   : "Still saving: record after");
    return;
  }
  if (g_nsrc >= AUDIO_SOURCES) {
    ctui_wm_audio_msg(1, "No room for another take in this document");
    return;
  }
  if (g_playing) {
    ctui_wm_audio_play_toggle();
  }
  if (!pw_get()) {
    return;
  }
  char name[128];
  int sink, ch, rate;
  if (resolve(name, &sink, &ch, &rate) != 0) {
    return;
  }
  int fresh = !g_nsrc;
  if (fresh) {
    rate = rate > 0 ? rate : 48000;
  } else {
    rate = g_rate;
    ch = g_channels;
  }
  CTUI_WM_AUDIO_DECODE *job = calloc(1, sizeof *job);
  if (!job ||
      ctui_wm_audio_source_create(&job->src, g_spool, rate, ch, "", 0) != 0) {
    ctui_wm_audio_msg(1, "Can't make a spool file in %s", g_spool);
    free(job);
    return;
  }
  if (ctui_wm_audio_sums_init(&job->sums, rate, ch) != 0) {
    ctui_wm_audio_msg(1, "Out of memory");
    ctui_wm_audio_source_close(&job->src, 1);
    free(job);
    return;
  }
  atomic_store(&job->state, CTUI_WM_AUDIO_JOB_DONE);
  snprintf(job->format, sizeof job->format, "recording");
  /* the arming stream writes into g_take too: gone before it's reset */
  g_monitor_after = g_monitoring;
  monitor_stop();
  ctui_wm_audio_take_init(&g_take, &job->src, ch);
  char err[256] = "";
  if (ctui_wm_audio_take_prepare(&g_take, (size_t)rate * AHEAD_S) != 0 ||
      ctui_wm_audio_rec_start(g_rec, name, sink, rate, &g_take, err,
                              sizeof err) != 0) {
    ctui_wm_audio_msg(1, "Can't record: %s",
                      err[0] ? err : "out of disk space");
    ctui_wm_audio_sums_free(&job->sums);
    ctui_wm_audio_source_close(&job->src, 1);
    free(job);
    if (g_monitor_after) {
      g_monitor_after = 0;
      monitor_start();
    }
    return;
  }
  size_t at =
      g_cursor < ctui_wm_audio_frames() ? g_cursor : ctui_wm_audio_frames();
  CTUI_WM_AUDIO_PIECE p = {.source = g_nsrc, .gain = 1};
  /* a take into a document is an edit (undo takes it out again) */
  g_rec_undo = g_doc.n > 0;
  int idx = !g_rec_undo || ctui_wm_audio_edit_begin() == 0
                ? ctui_wm_audio_pieces_insert(&g_doc, at, &p)
                : -1;
  if (idx < 0) {
    if (g_rec_undo) {
      ctui_wm_audio_edit_cancel();
    }
    ctui_wm_audio_rec_stop(g_rec);
    ctui_wm_audio_msg(1, "Out of memory");
    ctui_wm_audio_sums_free(&job->sums);
    ctui_wm_audio_source_close(&job->src, 1);
    free(job);
    return;
  }
  g_jobs[g_nsrc] = job;
  g_src[g_nsrc] = &job->src;
  g_sums[g_nsrc] = &job->sums;
  g_nsrc++;
  g_rec_piece = idx;
  g_rec_at = at;
  g_recording = 1;
  g_dirty = 1;
  g_rec_redraw_ms = 0;
  g_sel_a = g_sel_b = 0;
  meter_reset();
  if (fresh) {
    g_rate = rate;
    g_channels = ch;
    snprintf(g_file_format, sizeof g_file_format, "recording");
    /* half a minute across, then it pages on */
    g_from = 0;
    g_fitted = 0;
    g_fpp = (double)rate * 30 / (g_lane_px > 0 ? g_lane_px : 1);
  }
  g_lanes_dirty = 1;
  ctui_wm_audio_msg(0, "Recording\xe2\x80\xa6 (r stops)");
  ctui_wm_audio_title_set();
  ctui_wm_audio_tick_update();
}

void ctui_wm_audio_record_toggle(void) {
  if (g_recording) {
    ctui_wm_audio_record_end(NULL);
  } else {
    record_start();
  }
}

/* --- the tick --- */

static float to_db(float v) {
  float d = v > 1e-6f ? 20.0f * log10f(v) : METER_FLOOR;
  return d < METER_FLOOR ? METER_FLOOR : d;
}

void ctui_wm_audio_record_tick(int ms) {
  if (!g_recording && !g_monitoring) {
    return;
  }
  float pk[2], rms[2], db[2];
  ctui_wm_audio_take_meter(&g_take, pk, rms);
  for (int c = 0; c < 2; c++) {
    db[c] = to_db(pk[c]);
    g_clipped |= pk[c] >= 1.0f;
  }
  float dt = (float)ms / 1000.0f;
  /* up at once, down over ~0.3 s; the peak held 1.5 s, then 20 dB/s */
  udsp_ballistics(g_bar, db, 2, dt, 0, 0.3f);
  udsp_peak_hold(g_hold, g_hold_age, g_bar, 2, dt, 1.5f, 20.0f);
  if (!ctui_wm_audio_rec_ok(g_rec)) {
    if (g_recording) {
      ctui_wm_audio_record_end("the source went away");
    } else {
      monitor_stop();
      ctui_wm_audio_msg(1, "%s went away: disarmed", g_rec_label);
    }
    return;
  }
  if (!g_recording) {
    return;
  }
  int k = g_doc.p[g_rec_piece].source;
  if (ctui_wm_audio_take_prepare(&g_take, (size_t)g_rate * AHEAD_S) != 0 &&
      atomic_load(&g_take.ready) <= take_frames()) {
    ctui_wm_audio_record_end("out of disk space for the spool");
    return;
  }
  size_t n = take_frames();
  g_doc.p[g_rec_piece].len = n;
  ctui_wm_audio_sums_feed(g_sums[k], g_src[k]);
  g_cursor = g_rec_at + n;
  ctui_wm_audio_follow(g_cursor);
  g_rec_redraw_ms += ms;
  if (g_rec_redraw_ms >= REC_REDRAW_MS) {
    g_rec_redraw_ms = 0;
    g_lanes_dirty = 1;
    ctui_wm_audio_source_sync(g_src[k]); /* the sidecar: what a crash keeps */
  }
  char drop[96];
  dropouts(drop, sizeof drop);
  ctui_wm_audio_msg(drop[0] != 0, "Recording\xe2\x80\xa6 (r stops)%s", drop);
}

/* --- the meter (the header's right end) --- */

static void zone_rgb(float db, uint8_t rgb[3]) {
  static const uint8_t green[3] = {80, 200, 110}, amber[3] = {235, 190, 60},
                       red[3] = {235, 80, 70};
  memcpy(rgb, db >= -3 ? red : db >= -18 ? amber : green, 3);
}

int ctui_wm_audio_meter_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp,
                               int right) {
  const CTUI_STYLE *st = &g_sh.style;
  enum { BAR = 12 };
  int nch = g_take.channels > 1 ? 2 : 1;
  /* "L ▕bar▏ R ▕bar▏ CLIP" */
  int w = nch * (BAR + 4) + (g_clipped ? 5 : 0);
  int x = right - w;
  if (x < 0) {
    return 0;
  }
  for (int c = 0; c < nch; c++) {
    ctui_widget_putc(self, comp, 0, x,
                     nch == 1 ? 'M'
                     : c      ? 'R'
                              : 'L',
                     st->dim_fg, st->bg);
    x += 2;
    /* in a look: the LEDs (their zones the same: -18 and -3 dB are 70 and
     * 95 % of the 60 dB shown) */
    CTUI_LOOK_CONTROL mc = {
        .kind = CTUI_LOOK_CTL_METER,
        .value = (int)((g_bar[c] - METER_FLOOR) / -METER_FLOOR * 1000),
        .max = 1000,
        .span = g_hold[c] > METER_FLOOR
                    ? (int)((g_hold[c] - METER_FLOOR) / -METER_FLOOR * 1000)
                    : 0,
        .flags = CTUI_LOOK_CTL_BARE | (g_clipped ? CTUI_LOOK_CTL_CHECKED : 0)};
    if (ctui_drawn_on() && ctui_drawn_or_text(self, comp, 0, x, &mc, BAR, NULL,
                                              BAR, st->fg, st->bg) == BAR) {
      x += BAR + 2;
      continue;
    }
    float fill = (g_bar[c] - METER_FLOOR) / -METER_FLOOR * BAR;
    int hold = (int)((g_hold[c] - METER_FLOOR) / -METER_FLOOR * BAR);
    hold = hold >= BAR ? BAR - 1 : hold;
    for (int i = 0; i < BAR; i++, x++) {
      float part = fill - (float)i;
      uint8_t rgb[3];
      zone_rgb(METER_FLOOR * (1.0f - (float)(i + 1) / BAR), rgb);
      int e = part > 0 ? (int)(part * 8) : 0;
      if (part >= 1) {
        ctui_widget_putc_rgb_fg(self, comp, 0, x, 0x2588, rgb[0], rgb[1],
                                rgb[2], st->bg);
      } else if (e > 0) { /* ▏..▉: eighths */
        ctui_widget_putc_rgb_fg(self, comp, 0, x, 0x2590 - (uint32_t)e, rgb[0],
                                rgb[1], rgb[2], st->bg);
      } else if (i == hold && g_hold[c] > METER_FLOOR) {
        ctui_widget_putc_rgb_fg(self, comp, 0, x, 0x258F, rgb[0], rgb[1],
                                rgb[2], st->bg);
      } else {
        ctui_widget_putc(self, comp, 0, x, 0x00B7, st->dim_fg, st->bg);
      }
    }
    x += 2;
  }
  if (g_clipped) {
    ctui_widget_puts(self, comp, 0, x, "CLIP", st->error_fg, st->bg);
  }
  return w;
}

/* --- the source picker --- */

typedef struct {
  char name[128];
  char desc[128];
  int sink;
  int is_default;
} ROW;

int g_pick_open;
static ROW g_rows[CTUI_WM_PW_MAX_NODES + 1];
static unsigned g_pick_serial;
static const CTUI_TABLE_COLUMN g_cols_def[] = {
    {"", 2, 0}, {"Record from", 0, 0}, {"What", 20, 0}};
CTUI_TABLE g_pick = {
    .columns = g_cols_def, .column_count = 3, .header = 1, .sort_col = -1};

static const char *pick_cell(void *ctx, int row, int col, char *scratch,
                             size_t cap) {
  (void)ctx;
  const ROW *r = &g_rows[row];
  int current = row == 0 ? !g_node[0]
                         : g_node[0] && r->sink == g_node_sink &&
                               strcmp(r->name, g_node) == 0;
  switch (col) {
  case 0:
    return current ? "\xe2\x97\x8f" : ""; /* ● */
  case 1:
    if (row == 0) {
      snprintf(scratch, cap, "The default source%s%s", r->desc[0] ? ": " : "",
               r->desc);
      return scratch;
    }
    snprintf(scratch, cap, "%s%s", r->desc, r->is_default ? " (default)" : "");
    return scratch;
  default:
    return row == 0  ? "follows the default"
           : r->sink ? "what it plays"
                     : "input";
  }
}

static void pick_fill(void) {
  CTUI_WM_PW_NODE nodes[CTUI_WM_PW_MAX_NODES];
  char def_sink[128], def_source[128];
  int rate;
  g_pick_serial = atomic_load(&g_pw->serial);
  int n = ctui_wm_audio_pw_nodes(g_pw, nodes, CTUI_WM_PW_MAX_NODES, def_sink,
                                 def_source, &rate);
  int count = 1;
  memset(&g_rows[0], 0, sizeof g_rows[0]);
  /* the inputs first, then what the outputs play */
  for (int pass = 0; pass < 2; pass++) {
    for (int i = 0; i < n; i++) {
      if (nodes[i].sink != pass) {
        continue;
      }
      ROW *r = &g_rows[count++];
      snprintf(r->name, sizeof r->name, "%s", nodes[i].name);
      snprintf(r->desc, sizeof r->desc, "%s", nodes[i].desc);
      r->sink = nodes[i].sink;
      r->is_default =
          strcmp(nodes[i].name, nodes[i].sink ? def_sink : def_source) == 0;
      if (!r->sink && r->is_default) {
        snprintf(g_rows[0].desc, sizeof g_rows[0].desc, "%s", r->desc);
      }
    }
  }
  g_pick.count = count;
  g_pick.cell = pick_cell;
  g_pick.style = &g_sh.style;
  ctui_table_select(&g_pick, g_pick.selected);
}

void ctui_wm_audio_pick_open(void) {
  if (g_recording) {
    ctui_wm_audio_msg(1, "Recording: stop it first to pick another source");
    return;
  }
  if (!pw_get()) {
    return;
  }
  g_pick.selected = 0;
  g_pick.scroll = 0;
  pick_fill();
  for (int i = 1; i < g_pick.count; i++) {
    if (g_node[0] && g_rows[i].sink == g_node_sink &&
        strcmp(g_rows[i].name, g_node) == 0) {
      ctui_table_select(&g_pick, i);
    }
  }
  g_pick_open = 1;
  ctui_wm_audio_images_hide();
  ctui_wm_audio_tick_update(); /* the list follows the graph while open */
}

static void pick_close(int row) {
  g_pick_open = 0;
  g_lanes_dirty = 1;
  ctui_wm_audio_tick_update();
  if (row < 0 || row >= g_pick.count) {
    return;
  }
  if (row == 0) {
    g_node[0] = '\0';
    g_node_sink = 0;
    snprintf(g_rec_label, sizeof g_rec_label, "%s",
             g_rows[0].desc[0] ? g_rows[0].desc : "the default source");
  } else {
    snprintf(g_node, sizeof g_node, "%s", g_rows[row].name);
    g_node_sink = g_rows[row].sink;
    snprintf(g_rec_label, sizeof g_rec_label, "%s%s", g_rows[row].desc,
             g_node_sink ? " (what it plays)" : "");
  }
  ctui_logf(E_INF, "[CTUI_WM:AUDIO] - records from %s%s\n",
            g_node[0] ? g_node : "the default source",
            g_node_sink ? " (monitor)" : "");
  ctui_wm_audio_msg(0, "Records from %s", g_rec_label);
  if (g_monitoring) {
    monitor_stop();
    monitor_start();
  }
}

void ctui_wm_audio_pick_tick(void) {
  if (g_pick_open && g_pw && atomic_load(&g_pw->serial) != g_pick_serial) {
    pick_fill();
  }
}

int ctui_wm_audio_pick_key(const CTUI_KEYPRESS_EVENT_DATA *kp) {
  if (kp->type == CTUI_KEY_ESC ||
      (kp->type == CTUI_KEY_CHAR && (kp->ch == 'q' || kp->ch == 'S'))) {
    pick_close(-1);
    return 1;
  }
  if (ctui_table_key(&g_pick, kp) == CTUI_TABLE_ACTIVATE) {
    pick_close(g_pick.selected);
  }
  return 1;
}

int ctui_wm_audio_pick_mouse(const CTUI_MOUSE_EVENT_DATA *m) {
  if (m->action == CTUI_MOUSE_PRESS &&
      !ctui_widget_contains(&g_pick_w, m->row, m->col) &&
      !ctui_widget_contains(&g_pick_title_w, m->row, m->col)) {
    pick_close(-1); /* a click outside */
    return 1;
  }
  if (ctui_table_mouse(&g_pick, &g_pick_w, m) == CTUI_TABLE_ACTIVATE) {
    pick_close(g_pick.selected);
  }
  return 1;
}

/* the box: centred, as wide as reads well */
static void pick_box(CTUI_COMPOSITOR *comp, int *x, int *y, int *w, int *h) {
  *w = comp->cols - 4 < 96 ? comp->cols - 4 : 96;
  *w = *w < 1 ? 1 : *w;
  *h = comp->rows - 4 < 18 ? comp->rows - 4 : 18;
  *h = *h < 3 ? 3 : *h;
  *x = (comp->cols - *w) / 2;
  *y = (comp->rows - *h) / 2;
}

void ctui_wm_audio_pick_title_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  int x, y, w, h;
  pick_box(comp, &x, &y, &w, &h);
  self->x = x;
  self->y = y;
  self->w = w;
  self->h = h;
}

void ctui_wm_audio_pick_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  int x, y, w, h;
  pick_box(comp, &x, &y, &w, &h);
  /* inside the box's frame, above its keys (a list box's edges round it in
   * the look) */
  self->x = x + 2;
  self->y = y + 1;
  self->w = w - 4 > 1 ? w - 4 : 1;
  self->h = h - 3 > 1 ? h - 3 : 1;
}

static void fill(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  const CTUI_STYLE *st = &g_sh.style;
  for (int r = 0; r < self->h; r++) {
    for (int c = 0; c < self->w; c++) {
      ctui_widget_putc(self, comp, r, c, ' ', st->fg, st->bg);
    }
  }
}

void ctui_wm_audio_pick_title_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  if (!g_pick_open) {
    return;
  }
  ctui_wm_appshell_box(&g_sh, self, comp, 0, 0, self->w, self->h, "Record from",
                       "enter picks \xc2\xb7 esc closes");
  /* the list drawn from here, so the box's frame stays under it (a later
   * widget drawing over it would take it away) */
  ctui_widget_init(&g_pick_w, comp);
  ctui_wm_appshell_listbox(self, 1, 1, self->w - 2, self->h - 3);
  ctui_widget_dispatch_render(&g_pick_w, comp);
}

void ctui_wm_audio_pick_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  if (!g_pick_open) {
    return;
  }
  fill(self, comp);
  ctui_table_render(self, comp);
}

/* --- takes left behind --- */

static char g_left[4][CTUI_WM_AUDIO_PATH];
static int g_left_n, g_left_at;
static char g_left_text[512];

/* the next leftover's question, or nothing: 1 if asked */
static int left_ask(void) {
  while (g_left_at < g_left_n) {
    CTUI_WM_AUDIO_SOURCE s;
    const char *side = g_left[g_left_at];
    if (ctui_wm_audio_source_open(&s, side) != 0) {
      g_left_at++;
      continue;
    }
    char len[32], when[64] = "";
    ctui_wm_audio_time(ctui_wm_audio_source_frames(&s), s.rate, len,
                       sizeof len);
    struct stat stt;
    if (stat(side, &stt) == 0) {
      struct tm tm;
      localtime_r(&stt.st_mtime, &tm);
      strftime(when, sizeof when, ", last written %Y-%m-%d %H:%M", &tm);
    }
    char more[32] = "";
    if (g_left_n > 1) {
      snprintf(more, sizeof more, " (%d of %d)", g_left_at + 1, g_left_n);
    }
    snprintf(g_left_text, sizeof g_left_text,
             "A recording was left behind by a ctui-audio that didn't close%s: "
             "%s, %g kHz %s%s. Recover it? Later keeps it for next time.",
             more, len, s.rate / 1000.0, s.channels == 1 ? "mono" : "stereo",
             when);
    ctui_wm_audio_source_close(&s, 0);
    g_dlg_kind = AUDIO_DLG_RECOVER;
    g_dlg.title = "Recover a recording";
    g_dlg.text = g_left_text;
    g_dlg.buttons[0] = "Recover";
    g_dlg.buttons[1] = "Discard";
    g_dlg.buttons[2] = "Later";
    g_dlg.button_count = 3;
    g_dlg.focus = 0;
    g_dlg.width = 64;
    g_dlg.open = 1;
    return 1;
  }
  return 0;
}

void ctui_wm_audio_leftovers(char kept[][CTUI_WM_AUDIO_PATH], int n) {
  g_left_n = n < 4 ? n : 4;
  for (int i = 0; i < g_left_n; i++) {
    memcpy(g_left[i], kept[i], sizeof g_left[i]);
  }
  g_left_at = 0;
  left_ask();
}

void ctui_wm_audio_leftover_answer(int button) {
  if (g_left_at >= g_left_n) {
    return;
  }
  const char *side = g_left[g_left_at];
  if (button == 0) {
    ctui_wm_audio_recover(side);
    return; /* one take per document: the rest wait for next time */
  }
  if (button == 1) {
    CTUI_WM_AUDIO_SOURCE s;
    if (ctui_wm_audio_source_open(&s, side) == 0) {
      ctui_wm_audio_source_close(&s, 1);
      ctui_logf(E_INF, "[CTUI_WM:AUDIO] - discarded %s\n", side);
    }
    g_left_at++;
    left_ask();
    return;
  }
  g_left_at = g_left_n; /* later: all of them */
}
