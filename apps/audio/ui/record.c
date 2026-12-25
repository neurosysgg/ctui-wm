/* ctui-audio recording: the take into the document at the cursor, arming
 * (the level with nothing kept), the source picker, the meter, the takes
 * left behind by a crash offered back */
#define _GNU_SOURCE

#include "audio_internal.h"

#include "look/drawn.h"

#include "analysis/ballistics.h"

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

/* what to record from: "" = the default source */

/* the meter, dBFS: the bar, its held peak; a clip latched until the next
 * start */

/* --- the connection --- */

static CTUI_WM_AUDIO_PW *pw_get(AUDIO_UI *ui) {
  if (ui->pw && atomic_load(&ui->pw->gone)) {
    /* PipeWire went away: start over (nothing may be using it now) */
    if (ui->playing || ui->recording || ui->monitoring) {
      return NULL;
    }

    ctui_wm_audio_play_free(ui->play);
    ctui_wm_audio_rec_free(ui->rec.rec);
    ctui_wm_audio_pw_free(ui->pw);
    ui->play = NULL;
    ui->rec.rec = NULL;
    ui->pw = NULL;
  }

  char err[256] = "";
  if (!ui->pw && !(ui->pw = ctui_wm_audio_pw_new(err, sizeof err))) {
    ctui_wm_audio_msg(ui, 1, "No PipeWire: %s", err);
    return NULL;
  }

  if (!ui->rec.rec && !(ui->rec.rec = ctui_wm_audio_rec_new(ui->pw))) {
    ctui_wm_audio_msg(ui, 1, "Out of memory");
    return NULL;
  }

  if (!ui->play && !(ui->play = ctui_wm_audio_play_new(ui->pw))) {
    ctui_wm_audio_msg(ui, 1, "Out of memory");
    return NULL;
  }

  return ui->pw;
}

CTUI_WM_AUDIO_PW *ctui_wm_audio_pw(AUDIO_UI *ui) { return pw_get(ui); }

void ctui_wm_audio_pw_done(AUDIO_UI *ui) {
  ctui_wm_audio_rec_free(ui->rec.rec);
  ctui_wm_audio_play_free(ui->play);
  ctui_wm_audio_pw_free(ui->pw);
  ui->rec.rec = NULL;
  ui->play = NULL;
  ui->pw = NULL;
}

/* the node to capture (rec.node, or the default source), its channels, the
 * graph's rate. 0, or -1 (none there: message set) */
static int resolve(AUDIO_UI *ui, char name[128], int *sink, int *channels,
                   int *rate) {
  CTUI_WM_PW_NODE nodes[CTUI_WM_PW_MAX_NODES];
  char def_sink[128];
  char def_source[128];
  int count = ctui_wm_audio_pw_nodes(ui->pw, nodes, CTUI_WM_PW_MAX_NODES,
                                     def_sink, def_source, rate);
  const char *want = ui->rec.node[0] ? ui->rec.node : def_source;

  *sink = ui->rec.node[0] ? ui->rec.node_sink : 0;
  for (int i = 0; i < count; i++) {
    if (strcmp(nodes[i].name, want) == 0 && nodes[i].sink == *sink) {
      snprintf(name, 128, "%s", nodes[i].name);
      *channels = nodes[i].channels == 1 ? 1 : 2;

      if (!ui->rec.node[0]) {
        snprintf(ui->rec.label, sizeof ui->rec.label, "%s", nodes[i].desc);
      }

      return 0;
    }
  }

  if (!ui->rec.node[0] && !count) {
    ctui_wm_audio_msg(ui, 1, "PipeWire has no sources yet: try again");
  }

  else if (!ui->rec.node[0]) {
    ctui_wm_audio_msg(ui, 1, "No default source to record from: S picks one");
  }

  else {
    ctui_wm_audio_msg(ui, 1, "%s is gone: S picks another source",
                      ui->rec.label);
  }

  return -1;
}

static void meter_reset(AUDIO_UI *ui) {
  for (int c = 0; c < 2; c++) {
    ui->rec.bar[c] = ui->rec.hold[c] = METER_FLOOR;
    ui->rec.hold_age[c] = 0;
  }

  ui->rec.clipped = 0;
}

/* --- arming --- */

static void monitor_stop(AUDIO_UI *ui) {
  if (ui->monitoring) {
    ctui_wm_audio_rec_stop(ui->rec.rec);
    ui->monitoring = 0;
  }
}

static int monitor_start(AUDIO_UI *ui) {
  if (!pw_get(ui)) {
    return -1;
  }

  char name[128];
  int sink;
  int ch;
  int rate;

  if (resolve(ui, name, &sink, &ch, &rate) != 0) {
    return -1;
  }

  rate = ui->nsrc ? ui->rate : rate > 0 ? rate : 48000;
  ctui_wm_audio_take_init(&ui->rec.take, NULL, ui->nsrc ? ui->channels : ch);
  char err[256];

  if (ctui_wm_audio_rec_start(ui->rec.rec, name, sink, rate, &ui->rec.take, err,
                              sizeof err) != 0) {
    ctui_wm_audio_msg(ui, 1, "Can't listen to %s: %s", ui->rec.label, err);
    return -1;
  }

  meter_reset(ui);
  ui->monitoring = 1;
  return 0;
}

void ctui_wm_audio_monitor_toggle(AUDIO_UI *ui) {
  if (ui->recording) {
    ctui_wm_audio_msg(ui, 0, "Recording: the level shows already");
    return;
  }

  if (ui->monitoring) {
    monitor_stop(ui);
    ctui_wm_audio_msg(ui, 0, "Disarmed");
  }

  else if (monitor_start(ui) == 0) {
    ctui_wm_audio_msg(ui, 0, "Armed: %s's level, nothing kept (r records)",
                      ui->rec.label);
  }

  ctui_wm_audio_tick_update(ui);
}

/* --- recording --- */

static size_t take_frames(AUDIO_UI *ui) {
  return ctui_wm_audio_source_frames(ui->src[ui->doc.p[ui->rec.piece].source]);
}

static void dropouts(AUDIO_UI *ui, char *out, size_t cap) {
  unsigned drops = atomic_load(&ui->rec.take.drops);
  size_t lost = atomic_load(&ui->rec.take.dropped);

  if (!drops) {
    out[0] = '\0';
    return;
  }

  char text[32];
  ctui_wm_audio_time(lost, ui->rate, text, sizeof text);
  snprintf(out, cap, " \xc2\xb7 %u dropout%s, %s lost", drops,
           drops == 1 ? "" : "s", text);
}

void ctui_wm_audio_record_end(AUDIO_UI *ui, const char *why) {
  if (!ui->recording) {
    return;
  }

  ctui_wm_audio_rec_stop(ui->rec.rec);
  ui->recording = 0;
  int slot = ui->doc.p[ui->rec.piece].source;
  CTUI_WM_AUDIO_DECODE *job = ui->jobs[slot];
  size_t size = ctui_wm_audio_source_frames(&job->src);

  ctui_wm_audio_sums_feed(&job->sums, &job->src);
  ctui_wm_audio_sums_finish(&job->sums, &job->src);
  ctui_wm_audio_source_finish(&job->src);
  ui->doc.p[ui->rec.piece].len = size;
  ui->lanes_dirty = 1;
  char drop[96];

  dropouts(ui, drop, sizeof drop);
  if (size == 0) {
    /* nothing came: no piece, no source (it's the last one) */
    memmove(&ui->doc.p[ui->rec.piece], &ui->doc.p[ui->rec.piece + 1],
            (size_t)(ui->doc.n - ui->rec.piece - 1) * sizeof *ui->doc.p);
    ui->doc.n--;
    ctui_wm_audio_sums_free(&job->sums);
    ctui_wm_audio_source_close(&job->src, 1);
    free(job);
    ui->jobs[slot] = NULL;
    ui->src[slot] = NULL;
    ui->sums[slot] = NULL;
    ui->nsrc--;

    if (ui->rec.undo) {
      ctui_wm_audio_edit_cancel(ui);
    }

    ctui_wm_audio_msg(ui, 1, "Nothing recorded%s%s", why ? ": " : "",
                      why ? why : "");
  }

  else {
    char len[32];
    ctui_wm_audio_time(size, ui->rate, len, sizeof len);
    ctui_wm_audio_msg(ui, why || drop[0], "Recorded %s%s%s%s", len, drop,
                      why ? " \xc2\xb7 " : "", why ? why : "");
    ui->cursor = ui->rec.at + size;
  }

  ctui_logf(E_INF,
            "[CTUI_WM:AUDIO] - take ended: %zu frames, %u dropouts%s%s\n", size,
            atomic_load(&ui->rec.take.drops), why ? ": " : "", why ? why : "");
  if (!ui->nsrc && !ui->doc.n) {
    ctui_wm_audio_doc_close(ui);
  }

  if (ui->rec.monitor_after) {
    ui->rec.monitor_after = 0;
    monitor_start(ui);
  }

  ctui_wm_audio_title_set(ui);
  ctui_wm_audio_tick_update(ui);
}

static void record_start(AUDIO_UI *ui) {
  if (ui->loading || ui->saving) {
    ctui_wm_audio_msg(ui, 1,
                      ui->loading ? "Still reading the file"
                                  : "Still saving: record after");
    return;
  }

  if (ui->nsrc >= AUDIO_SOURCES) {
    ctui_wm_audio_msg(ui, 1, "No room for another take in this document");
    return;
  }

  if (ui->playing) {
    ctui_wm_audio_play_toggle(ui);
  }

  if (!pw_get(ui)) {
    return;
  }

  char name[128];
  int sink;
  int ch;
  int rate;

  if (resolve(ui, name, &sink, &ch, &rate) != 0) {
    return;
  }

  int fresh = !ui->nsrc;
  if (fresh) {
    rate = rate > 0 ? rate : 48000;
  }

  else {
    rate = ui->rate;
    ch = ui->channels;
  }

  CTUI_WM_AUDIO_DECODE *job = calloc(1, sizeof *job);
  if (!job ||
      ctui_wm_audio_source_create(&job->src, ui->spool, rate, ch, "", 0) != 0) {
    ctui_wm_audio_msg(ui, 1, "Can't make a spool file in %s", ui->spool);
    free(job);
    return;
  }

  if (ctui_wm_audio_sums_init(&job->sums, rate, ch) != 0) {
    ctui_wm_audio_msg(ui, 1, "Out of memory");
    ctui_wm_audio_source_close(&job->src, 1);
    free(job);

    return;
  }

  atomic_store(&job->state, CTUI_WM_AUDIO_JOB_DONE);
  snprintf(job->format, sizeof job->format, "recording");
  /* the arming stream writes into ui->rec.take too: gone before it's reset */
  ui->rec.monitor_after = ui->monitoring;
  monitor_stop(ui);
  ctui_wm_audio_take_init(&ui->rec.take, &job->src, ch);
  char err[256] = "";

  if (ctui_wm_audio_take_prepare(&ui->rec.take, (size_t)rate * AHEAD_S) != 0 ||
      ctui_wm_audio_rec_start(ui->rec.rec, name, sink, rate, &ui->rec.take, err,
                              sizeof err) != 0) {
    ctui_wm_audio_msg(ui, 1, "Can't record: %s",
                      err[0] ? err : "out of disk space");
    ctui_wm_audio_sums_free(&job->sums);
    ctui_wm_audio_source_close(&job->src, 1);
    free(job);

    if (ui->rec.monitor_after) {
      ui->rec.monitor_after = 0;
      monitor_start(ui);
    }

    return;
  }

  size_t at = ui->cursor < ctui_wm_audio_frames(ui) ? ui->cursor
                                                    : ctui_wm_audio_frames(ui);
  CTUI_WM_AUDIO_PIECE audio_piece = {.source = ui->nsrc, .gain = 1};
  /* a take into a document is an edit (undo takes it out again) */
  ui->rec.undo = ui->doc.n > 0;
  int idx = !ui->rec.undo || ctui_wm_audio_edit_begin(ui) == 0
                ? ctui_wm_audio_pieces_insert(&ui->doc, at, &audio_piece)
                : -1;

  if (idx < 0) {
    if (ui->rec.undo) {
      ctui_wm_audio_edit_cancel(ui);
    }

    ctui_wm_audio_rec_stop(ui->rec.rec);
    ctui_wm_audio_msg(ui, 1, "Out of memory");
    ctui_wm_audio_sums_free(&job->sums);
    ctui_wm_audio_source_close(&job->src, 1);
    free(job);

    return;
  }

  ui->jobs[ui->nsrc] = job;
  ui->src[ui->nsrc] = &job->src;
  ui->sums[ui->nsrc] = &job->sums;
  ui->nsrc++;
  ui->rec.piece = idx;
  ui->rec.at = at;
  ui->recording = 1;
  ui->dirty = 1;
  ui->rec.redraw_ms = 0;
  ui->sel_a = ui->sel_b = 0;
  meter_reset(ui);

  if (fresh) {
    ui->rate = rate;
    ui->channels = ch;
    snprintf(ui->file_format, sizeof ui->file_format, "recording");
    /* half a minute across, then it pages on */
    ui->from = 0;
    ui->fitted = 0;
    ui->fpp = (double)rate * 30 / (ui->lane_px > 0 ? ui->lane_px : 1);
  }

  ui->lanes_dirty = 1;
  ctui_wm_audio_msg(ui, 0, "Recording\xe2\x80\xa6 (r stops)");
  ctui_wm_audio_title_set(ui);
  ctui_wm_audio_tick_update(ui);
}

void ctui_wm_audio_record_toggle(AUDIO_UI *ui) {
  if (ui->recording) {
    ctui_wm_audio_record_end(ui, NULL);
  }

  else {
    record_start(ui);
  }
}

/* --- the tick --- */

static float to_db(float value) {
  float decibels = value > 1e-6f ? 20.0f * log10f(value) : METER_FLOOR;
  return decibels < METER_FLOOR ? METER_FLOOR : decibels;
}

void ctui_wm_audio_record_tick(AUDIO_UI *ui, int ms) {
  if (!ui->recording && !ui->monitoring) {
    return;
  }

  float peak[2];
  float rms[2];
  float db[2];

  ctui_wm_audio_take_meter(&ui->rec.take, peak, rms);
  for (int c = 0; c < 2; c++) {
    db[c] = to_db(peak[c]);
    ui->rec.clipped |= peak[c] >= 1.0f;
  }

  float dt = (float)ms / 1000.0f;
  /* up at once, down over ~0.3 s; the peak held 1.5 s, then 20 dB/s */
  udsp_ballistics(ui->rec.bar, db, 2, dt, 0, 0.3f);
  udsp_peak_hold(ui->rec.hold, ui->rec.hold_age, ui->rec.bar, 2, dt, 1.5f,
                 20.0f);

  if (!ctui_wm_audio_rec_ok(ui->rec.rec)) {
    if (ui->recording) {
      ctui_wm_audio_record_end(ui, "the source went away");
    }

    else {
      monitor_stop(ui);
      ctui_wm_audio_msg(ui, 1, "%s went away: disarmed", ui->rec.label);
    }

    return;
  }

  if (!ui->recording) {
    return;
  }

  int slot = ui->doc.p[ui->rec.piece].source;
  if (ctui_wm_audio_take_prepare(&ui->rec.take, (size_t)ui->rate * AHEAD_S) !=
          0 &&
      atomic_load(&ui->rec.take.ready) <= take_frames(ui)) {
    ctui_wm_audio_record_end(ui, "out of disk space for the spool");
    return;
  }

  size_t size = take_frames(ui);
  ui->doc.p[ui->rec.piece].len = size;
  ctui_wm_audio_sums_feed(ui->sums[slot], ui->src[slot]);
  ui->cursor = ui->rec.at + size;
  ctui_wm_audio_follow(ui, ui->cursor);
  ui->rec.redraw_ms += ms;

  if (ui->rec.redraw_ms >= REC_REDRAW_MS) {
    ui->rec.redraw_ms = 0;
    ui->lanes_dirty = 1;
    ctui_wm_audio_source_sync(
        ui->src[slot]); /* the sidecar: what a crash keeps */
  }

  char drop[96];
  dropouts(ui, drop, sizeof drop);
  ctui_wm_audio_msg(ui, drop[0] != 0, "Recording\xe2\x80\xa6 (r stops)%s",
                    drop);
}

/* --- the meter (the header's right end) --- */

static void zone_rgb(float db, uint8_t rgb[3]) {
  static const uint8_t green[3] = {80, 200, 110};
  static const uint8_t amber[3] = {235, 190, 60};
  static const uint8_t red[3] = {235, 80, 70};

  memcpy(rgb, db >= -3 ? red : db >= -18 ? amber : green, 3);
}

int ctui_wm_audio_meter_render(AUDIO_UI *ui, CTUI_WIDGET *self,
                               CTUI_COMPOSITOR *comp, int right) {
  const CTUI_STYLE *style = &ui->sh.style;
  enum { BAR = 12 };
  int nch = ui->rec.take.channels > 1 ? 2 : 1;
  /* "L ▕bar▏ R ▕bar▏ CLIP" */
  int w = nch * (BAR + 4) + (ui->rec.clipped ? 5 : 0);
  int x = right - w;

  if (x < 0) {
    return 0;
  }

  for (int c = 0; c < nch; c++) {
    ctui_widget_putc(self, comp, 0, x,
                     nch == 1 ? 'M'
                     : c      ? 'R'
                              : 'L',
                     style->dim_fg, style->bg);
    x += 2;
    /* in a look: the LEDs (their zones the same: -18 and -3 dB are 70 and
     * 95 % of the 60 dB shown) */
    CTUI_LOOK_CONTROL control = {
        .kind = CTUI_LOOK_CTL_METER,
        .value = (int)((ui->rec.bar[c] - METER_FLOOR) / -METER_FLOOR * 1000),
        .max = 1000,
        .span =
            ui->rec.hold[c] > METER_FLOOR
                ? (int)((ui->rec.hold[c] - METER_FLOOR) / -METER_FLOOR * 1000)
                : 0,
        .flags =
            CTUI_LOOK_CTL_BARE | (ui->rec.clipped ? CTUI_LOOK_CTL_CHECKED : 0)};

    if (ctui_drawn_on() &&
        ctui_drawn_or_text(self, comp, 0, x, &control, BAR, NULL, BAR,
                           style->fg, style->bg) == BAR) {
      x += BAR + 2;
      continue;
    }

    float fill = (ui->rec.bar[c] - METER_FLOOR) / -METER_FLOOR * BAR;
    int hold = (int)((ui->rec.hold[c] - METER_FLOOR) / -METER_FLOOR * BAR);

    hold = hold >= BAR ? BAR - 1 : hold;
    for (int i = 0; i < BAR; i++, x++) {
      float part = fill - (float)i;
      uint8_t rgb[3];
      zone_rgb(METER_FLOOR * (1.0f - (float)(i + 1) / BAR), rgb);
      int eighths = part > 0 ? (int)(part * 8) : 0;

      if (part >= 1) {
        ctui_widget_putc_rgb_fg(self, comp, 0, x, 0x2588, rgb[0], rgb[1],
                                rgb[2], style->bg);
      }

      else if (eighths > 0) {
        /* ▏..▉: eighths */
        ctui_widget_putc_rgb_fg(self, comp, 0, x, 0x2590 - (uint32_t)eighths,
                                rgb[0], rgb[1], rgb[2], style->bg);
      }

      else if (i == hold && ui->rec.hold[c] > METER_FLOOR) {
        ctui_widget_putc_rgb_fg(self, comp, 0, x, 0x258F, rgb[0], rgb[1],
                                rgb[2], style->bg);
      }

      else {
        ctui_widget_putc(self, comp, 0, x, 0x00B7, style->dim_fg, style->bg);
      }
    }

    x += 2;
  }

  if (ui->rec.clipped) {
    ctui_widget_puts(self, comp, 0, x, "CLIP", style->error_fg, style->bg);
  }

  return w;
}

/* --- the source picker --- */

typedef AUDIO_PICK_ROW ROW;

static const CTUI_TABLE_COLUMN PICK_COLUMNS[] = {
    {"", 2, 0}, {"Record from", 0, 0}, {"What", 20, 0}};

void ctui_wm_audio_record_init(AUDIO_UI *ui) {
  snprintf(ui->rec.label, sizeof ui->rec.label, "the default source");
  meter_reset(ui);
  ui->pick = (CTUI_TABLE){.columns = PICK_COLUMNS,
                          .column_count = 3,
                          .header = 1,
                          .sort_col = -1,
                          .ctx = ui};
}

static const char *pick_cell(void *ctx, int row, int col, char *scratch,
                             size_t cap) {
  AUDIO_UI *ui = ctx;
  const ROW *pick_row = &ui->pick_rows[row];
  int current = row == 0
                    ? !ui->rec.node[0]
                    : ui->rec.node[0] && pick_row->sink == ui->rec.node_sink &&
                          strcmp(pick_row->name, ui->rec.node) == 0;

  switch (col) {
  case 0:
    return current ? "\xe2\x97\x8f" : ""; /* ● */
  case 1:
    if (row == 0) {
      snprintf(scratch, cap, "The default source%s%s",
               pick_row->desc[0] ? ": " : "", pick_row->desc);
      return scratch;
    }

    snprintf(scratch, cap, "%s%s", pick_row->desc,
             pick_row->is_default ? " (default)" : "");
    return scratch;
  default:
    return row == 0         ? "follows the default"
           : pick_row->sink ? "what it plays"
                            : "input";
  }
}

static void pick_fill(AUDIO_UI *ui) {
  CTUI_WM_PW_NODE nodes[CTUI_WM_PW_MAX_NODES];
  char def_sink[128];
  char def_source[128];
  int rate;
  ui->pick_serial = atomic_load(&ui->pw->serial);
  int total = ctui_wm_audio_pw_nodes(ui->pw, nodes, CTUI_WM_PW_MAX_NODES,
                                     def_sink, def_source, &rate);
  int count = 1;

  memset(&ui->pick_rows[0], 0, sizeof ui->pick_rows[0]);
  /* the inputs first, then what the outputs play */
  for (int pass = 0; pass < 2; pass++) {
    for (int i = 0; i < total; i++) {
      if (nodes[i].sink != pass) {
        continue;
      }

      ROW *pick_row = &ui->pick_rows[count++];
      snprintf(pick_row->name, sizeof pick_row->name, "%s", nodes[i].name);
      snprintf(pick_row->desc, sizeof pick_row->desc, "%s", nodes[i].desc);
      pick_row->sink = nodes[i].sink;
      pick_row->is_default =
          strcmp(nodes[i].name, nodes[i].sink ? def_sink : def_source) == 0;

      if (!pick_row->sink && pick_row->is_default) {
        snprintf(ui->pick_rows[0].desc, sizeof ui->pick_rows[0].desc, "%s",
                 pick_row->desc);
      }
    }
  }

  ui->pick.count = count;
  ui->pick.cell = pick_cell;
  ui->pick.style = &ui->sh.style;
  ctui_table_select(&ui->pick, ui->pick.selected);
}

void ctui_wm_audio_pick_open(AUDIO_UI *ui) {
  if (ui->recording) {
    ctui_wm_audio_msg(ui, 1, "Recording: stop it first to pick another source");
    return;
  }

  if (!pw_get(ui)) {
    return;
  }

  ui->pick.selected = 0;
  ui->pick.scroll = 0;
  pick_fill(ui);

  for (int i = 1; i < ui->pick.count; i++) {
    if (ui->rec.node[0] && ui->pick_rows[i].sink == ui->rec.node_sink &&
        strcmp(ui->pick_rows[i].name, ui->rec.node) == 0) {
      ctui_table_select(&ui->pick, i);
    }
  }

  ui->pick_open = 1;
  ctui_wm_audio_images_hide(ui);
  ctui_wm_audio_tick_update(ui); /* the list follows the graph while open */
}

static void pick_close(AUDIO_UI *ui, int row) {
  ui->pick_open = 0;
  ui->lanes_dirty = 1;
  ctui_wm_audio_tick_update(ui);

  if (row < 0 || row >= ui->pick.count) {
    return;
  }

  if (row == 0) {
    ui->rec.node[0] = '\0';
    ui->rec.node_sink = 0;
    snprintf(ui->rec.label, sizeof ui->rec.label, "%s",
             ui->pick_rows[0].desc[0] ? ui->pick_rows[0].desc
                                      : "the default source");
  }

  else {
    snprintf(ui->rec.node, sizeof ui->rec.node, "%s", ui->pick_rows[row].name);
    ui->rec.node_sink = ui->pick_rows[row].sink;
    snprintf(ui->rec.label, sizeof ui->rec.label, "%s%s",
             ui->pick_rows[row].desc,
             ui->rec.node_sink ? " (what it plays)" : "");
  }

  ctui_logf(E_INF, "[CTUI_WM:AUDIO] - records from %s%s\n",
            ui->rec.node[0] ? ui->rec.node : "the default source",
            ui->rec.node_sink ? " (monitor)" : "");
  ctui_wm_audio_msg(ui, 0, "Records from %s", ui->rec.label);

  if (ui->monitoring) {
    monitor_stop(ui);
    monitor_start(ui);
  }
}

void ctui_wm_audio_pick_tick(AUDIO_UI *ui) {
  if (ui->pick_open && ui->pw &&
      atomic_load(&ui->pw->serial) != ui->pick_serial) {
    pick_fill(ui);
  }
}

int ctui_wm_audio_pick_key(AUDIO_UI *ui,
                           const CTUI_KEYPRESS_EVENT_DATA *keypress) {
  if (keypress->type == CTUI_KEY_ESC ||
      (keypress->type == CTUI_KEY_CHAR &&
       (keypress->ch == 'q' || keypress->ch == 'S'))) {
    pick_close(ui, -1);
    return 1;
  }

  if (ctui_table_key(&ui->pick, keypress) == CTUI_TABLE_ACTIVATE) {
    pick_close(ui, ui->pick.selected);
  }

  return 1;
}

int ctui_wm_audio_pick_mouse(AUDIO_UI *ui, const CTUI_MOUSE_EVENT_DATA *mouse) {
  if (mouse->action == CTUI_MOUSE_PRESS &&
      !ctui_widget_contains(&ui->pick_w, mouse->row, mouse->col) &&
      !ctui_widget_contains(&ui->pick_title_w, mouse->row, mouse->col)) {
    pick_close(ui, -1); /* a click outside */
    return 1;
  }

  if (ctui_table_mouse(&ui->pick, &ui->pick_w, mouse) == CTUI_TABLE_ACTIVATE) {
    pick_close(ui, ui->pick.selected);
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
  int x;
  int y;
  int w;
  int h;
  pick_box(comp, &x, &y, &w, &h);
  self->x = x;
  self->y = y;
  self->w = w;
  self->h = h;
}

void ctui_wm_audio_pick_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  int x;
  int y;
  int w;
  int h;
  pick_box(comp, &x, &y, &w, &h);
  /* inside the box's frame, above its keys (a list box's edges round it in
   * the look) */
  self->x = x + 2;
  self->y = y + 1;
  self->w = w - 4 > 1 ? w - 4 : 1;
  self->h = h - 3 > 1 ? h - 3 : 1;
}

static void fill(AUDIO_UI *ui, CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  const CTUI_STYLE *style = &ui->sh.style;
  for (int r = 0; r < self->h; r++) {
    for (int c = 0; c < self->w; c++) {
      ctui_widget_putc(self, comp, r, c, ' ', style->fg, style->bg);
    }
  }
}

void ctui_wm_audio_pick_title_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  AUDIO_UI *ui = self->widget_data;
  if (!ui->pick_open) {
    return;
  }

  ctui_wm_appshell_box(&ui->sh, self, comp, 0, 0, self->w, self->h,
                       "Record from", "enter picks \xc2\xb7 esc closes");
  /* the list drawn from here, so the box's frame stays under it (a later
   * widget drawing over it would take it away) */
  ctui_widget_init(&ui->pick_w, comp);
  ctui_wm_appshell_listbox(self, 1, 1, self->w - 2, self->h - 3);
  ctui_widget_dispatch_render(&ui->pick_w, comp);
}

void ctui_wm_audio_pick_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  AUDIO_UI *ui = AUDIO_UI_OF(self, pick_w);
  if (!ui->pick_open) {
    return;
  }

  fill(ui, self, comp);
  ctui_table_render(self, comp);
}

/* --- takes left behind --- */

/* the next leftover's question, or nothing: 1 if asked */
static int left_ask(AUDIO_UI *ui) {
  while (ui->rec.left_at < ui->rec.left_n) {
    CTUI_WM_AUDIO_SOURCE source;
    const char *side = ui->rec.left[ui->rec.left_at];

    if (ctui_wm_audio_source_open(&source, side) != 0) {
      ui->rec.left_at++;
      continue;
    }

    char len[32];
    char when[64] = "";
    ctui_wm_audio_time(ctui_wm_audio_source_frames(&source), source.rate, len,
                       sizeof len);
    struct stat stt;

    if (stat(side, &stt) == 0) {
      struct tm tm;
      localtime_r(&stt.st_mtime, &tm);
      strftime(when, sizeof when, ", last written %Y-%m-%d %H:%M", &tm);
    }

    char more[32] = "";
    if (ui->rec.left_n > 1) {
      snprintf(more, sizeof more, " (%d of %d)", ui->rec.left_at + 1,
               ui->rec.left_n);
    }

    snprintf(ui->rec.left_text, sizeof ui->rec.left_text,
             "A recording was left behind by a ctui-audio that didn't close%s: "
             "%s, %g kHz %s%s. Recover it? Later keeps it for next time.",
             more, len, source.rate / 1000.0,
             source.channels == 1 ? "mono" : "stereo", when);
    ctui_wm_audio_source_close(&source, 0);
    ui->dlg_kind = AUDIO_DLG_RECOVER;
    ui->dlg.title = "Recover a recording";
    ui->dlg.text = ui->rec.left_text;
    ui->dlg.buttons[0] = "Recover";
    ui->dlg.buttons[1] = "Discard";
    ui->dlg.buttons[2] = "Later";
    ui->dlg.button_count = 3;
    ui->dlg.focus = 0;
    ui->dlg.width = 64;
    ui->dlg.open = 1;

    return 1;
  }

  return 0;
}

void ctui_wm_audio_leftovers(AUDIO_UI *ui, char kept[][CTUI_WM_AUDIO_PATH],
                             int count) {
  ui->rec.left_n = count < 4 ? count : 4;
  for (int i = 0; i < ui->rec.left_n; i++) {
    memcpy(ui->rec.left[i], kept[i], sizeof ui->rec.left[i]);
  }

  ui->rec.left_at = 0;
  left_ask(ui);
}

void ctui_wm_audio_leftover_answer(AUDIO_UI *ui, int button) {
  if (ui->rec.left_at >= ui->rec.left_n) {
    return;
  }

  const char *side = ui->rec.left[ui->rec.left_at];
  if (button == 0) {
    ctui_wm_audio_recover(ui, side);
    return; /* one take per document: the rest wait for next time */
  }

  if (button == 1) {
    CTUI_WM_AUDIO_SOURCE source;
    if (ctui_wm_audio_source_open(&source, side) == 0) {
      ctui_wm_audio_source_close(&source, 1);
      ctui_logf(E_INF, "[CTUI_WM:AUDIO] - discarded %s\n", side);
    }

    ui->rec.left_at++;
    left_ask(ui);
    return;
  }

  ui->rec.left_at = ui->rec.left_n; /* later: all of them */
}
