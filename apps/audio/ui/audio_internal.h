#ifndef CTUI_WM_AUDIO_INTERNAL_H
#define CTUI_WM_AUDIO_INTERNAL_H

/* ctui-audio's screen, split by concern: main.c (the state, the document's
 * life: open, save, close, the tick), view.c (drawing: header, ruler, the
 * lanes as kitty images or text, status), input.c (keys, mouse, the
 * dialogs), edit.c (the edits, the clipboard, undo), record.c (recording,
 * arming, the source picker, the meter, takes left behind). */

#include "decode.h"
#include "doc.h"
#include "export.h"
#include "lane.h"
#include "play.h"
#include "pw.h"
#include "rec.h"
#include "summary.h"
#include "take.h"

#include "app/appshell.h"

#include "ctui.h"
#include "widgets/dialog.h"
#include "widgets/table.h"

#include <stddef.h>
#include <time.h>

#define AUDIO_SOURCES 64

/* the source picker's rows (record.c) */
typedef struct {
  char name[128];
  char desc[128];
  int sink;
  int is_default;
} AUDIO_PICK_ROW;

/* a thin image on screen (the cursor's, the playhead's): its cell, pixel */
typedef struct {
  int shown, col, off, y, h;
} AUDIO_MARK;

/* the screen's whole state: one, made in main(), handed to every function
 * here as `ui` (callbacks find it in their widget's userdata, the picker
 * table's ctx) */
typedef struct {
  CTUI_WM_APPSHELL sh;
  CTUI_APP app;
  CTUI_TIMER *tick;
  int load_ms;
  struct timespec open_t; /* when the file started coming in */
  /* the document: its sources (each a decode job's source and summaries),
   * its pieces, its format */
  CTUI_WM_AUDIO_DECODE *jobs[AUDIO_SOURCES];
  CTUI_WM_AUDIO_SOURCE *src[AUDIO_SOURCES];
  CTUI_WM_AUDIO_SUMS *sums[AUDIO_SOURCES];
  int nsrc;
  CTUI_WM_AUDIO_PIECES doc;
  int rate, channels;
  int loading;     /* the last source is still being decoded */
  char file[4096]; /* where the document came from / was saved */
  char file_format[64];
  char spool[4096];
  /* the view: document frame at the lanes' left edge, frames per pixel;
   * the cursor; the selection [sel_a, sel_b) when sel_b > sel_a */
  double from, fpp;
  size_t cursor, sel_a, sel_b;
  int lane_px; /* the lanes' width in pixels, the last layout's */
  int cell_w, cell_h;
  int kitty;       /* kitty graphics negotiated: the lanes are images */
  int lanes_dirty; /* the lane image wants repainting */
  int fitted;      /* the view is "the whole take": kept on resize */
  int spectro;     /* the lanes show the spectrogram (s) */
  /* playback */
  CTUI_WM_AUDIO_PLAY *play;
  int playing;
  size_t playhead;
  /* saving */
  CTUI_WM_AUDIO_EXPORT export;
  int saving;
  /* the dialog, and what it's asking */
  CTUI_DIALOG dlg;
  int dlg_kind;
  char save_path[4096];
  char keys_text[4096]; /* the keys' dialog's */
  char msg[512];
  int msg_error;
  CTUI_WIDGET header_w, ruler_w, lanes_w, status_w, dlg_w, pick_title_w, pick_w;
  /* the lanes drawn (view.c): the columns' summaries, which are in */
  struct {
    CTUI_WM_AUDIO_SUM *cols;
    unsigned char *have;
    unsigned char *spec, *spec_tmp;
    int cols_cap;
    CTUI_GFX_KITTY_IMAGE *img, *cur_img, *ph_img;
    CTUI_TIMER *retry;
    /* what's on screen: the lane's placement, the thin images' */
    int lane_shown, lx, ly, lw, lh;
    AUDIO_MARK cur_mark, ph_mark;
    unsigned char *text_px; /* the text lanes' raster */
    size_t text_cap;
  } view;
  /* keys and the mouse (input.c) */
  size_t anchor; /* where a shift+move or a drag started */
  int dragging;
  int after;      /* what the unsaved question was asked before */
  int discard_ok; /* answered Discard: the next open/quit goes on */
  char unsaved_text[256];
  /* the edits (edit.c) */
  struct {
    CTUI_WM_AUDIO_HISTORY hist;
    CTUI_WM_AUDIO_PIECES clip;
    size_t clip_frames;
    char gain_buf[32];
    char gain_last[32];
    CTUI_ENTRY gain_entry;
    char gain_text[160];
    size_t gain_a, gain_b; /* what the gain dialog applies to */
  } edit;
  /* recording (record.c): PipeWire (connected on first use: the player
   * and recorder come with it), recording and arming */
  CTUI_WM_AUDIO_PW *pw;
  int recording, monitoring;
  int dirty; /* a recording or an edit not saved yet */
  struct {
    CTUI_WM_AUDIO_REC *rec;
    CTUI_WM_AUDIO_TAKE take;
    int piece;         /* the take's piece in doc */
    int undo;          /* the take's undo snapshot was taken */
    size_t at;         /* the document frame it went in at */
    int monitor_after; /* armed before the take: armed again after */
    int redraw_ms;
    /* what to record from: "" = the default source */
    char node[128];
    int node_sink;
    char label[160];
    /* the meter, dBFS: the bar, its held peak; a clip latched until the
     * next start */
    float bar[2], hold[2], hold_age[2];
    int clipped;
    /* the takes left behind, asked about one by one */
    char left[4][CTUI_WM_AUDIO_PATH];
    int left_n, left_at;
    char left_text[512];
  } rec;
  /* the source picker */
  int pick_open;
  CTUI_TABLE pick;
  AUDIO_PICK_ROW pick_rows[CTUI_WM_PW_MAX_NODES + 1];
  unsigned pick_serial;
} AUDIO_UI;

/* the state a widget of its own belongs to: for those whose data is their
 * dialog or table (the others' data is ui itself) */
#define AUDIO_UI_OF(self, member)                                              \
  ((AUDIO_UI *)((char *)(self) - offsetof(AUDIO_UI, member)))

/* the dialog: what it's asking */
enum {
  AUDIO_DLG_FORMAT,  /* the save format */
  AUDIO_DLG_UNSAVED, /* a recording not saved: before quitting/opening */
  AUDIO_DLG_RECOVER, /* a take left behind */
  AUDIO_DLG_KEYS,    /* the keys (? or F1): nothing to answer */
  AUDIO_DLG_GAIN,    /* the gain, in dB */
};

/* main.c */
void ctui_wm_audio_msg(AUDIO_UI *ui, int error, const char *fmt, ...)
    __attribute__((format(printf, 3, 4)));
size_t ctui_wm_audio_frames(AUDIO_UI *ui);
int ctui_wm_audio_open(AUDIO_UI *ui, const char *path);
/* a take left behind (its sidecar) as the document: 0, or -1 */
int ctui_wm_audio_recover(AUDIO_UI *ui, const char *side);
void ctui_wm_audio_doc_close(AUDIO_UI *ui);
void ctui_wm_audio_save_start(AUDIO_UI *ui, const char *path, int format);
void ctui_wm_audio_play_toggle(AUDIO_UI *ui);
void ctui_wm_audio_tick_update(AUDIO_UI *ui);
void ctui_wm_audio_title_set(AUDIO_UI *ui);
void ctui_wm_audio_fit(AUDIO_UI *ui);
/* quits, or asks first about a recording not saved */
void ctui_wm_audio_quit(AUDIO_UI *ui);
/* frames -> "1:23.456" (h:mm:ss.fff past an hour) */
void ctui_wm_audio_time(size_t frames, int rate, char *out, size_t cap);

/* view.c */
void ctui_wm_audio_cell_px(AUDIO_UI *ui);
void ctui_wm_audio_header_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp);
void ctui_wm_audio_ruler_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp);
void ctui_wm_audio_lanes_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp);
void ctui_wm_audio_lanes_gfx(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp);
void ctui_wm_audio_status_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp);
void ctui_wm_audio_dlg_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp);
void ctui_wm_audio_header_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp);
void ctui_wm_audio_ruler_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp);
void ctui_wm_audio_lanes_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp);
void ctui_wm_audio_status_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp);
void ctui_wm_audio_full_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp);
/* the kitty images taken down (a dialog over them, a program run in the
 * terminal); the next frame puts them back */
void ctui_wm_audio_images_hide(AUDIO_UI *ui);
void ctui_wm_audio_images_free(AUDIO_UI *ui);
void ctui_wm_audio_text_free(AUDIO_UI *ui);
/* the view keeps the frame in sight (scrolls if it isn't) */
void ctui_wm_audio_follow(AUDIO_UI *ui, size_t frame);

/* record.c: PipeWire (connected on first use: the player and recorder
 * come with it), recording and arming */
/* the connection, the player and the recorder: NULL (message set) */
CTUI_WM_AUDIO_PW *ctui_wm_audio_pw(AUDIO_UI *ui);
void ctui_wm_audio_pw_done(AUDIO_UI *ui);
void ctui_wm_audio_record_toggle(AUDIO_UI *ui);
/* the take stopped (why: NULL, or what stopped it) */
void ctui_wm_audio_record_end(AUDIO_UI *ui, const char *why);
void ctui_wm_audio_monitor_toggle(AUDIO_UI *ui);
void ctui_wm_audio_record_tick(AUDIO_UI *ui, int ms);
/* the meter drawn to end at column right: its width */
int ctui_wm_audio_meter_render(AUDIO_UI *ui, CTUI_WIDGET *self,
                               CTUI_COMPOSITOR *comp, int right);
void ctui_wm_audio_pick_open(AUDIO_UI *ui);
void ctui_wm_audio_pick_tick(AUDIO_UI *ui);
int ctui_wm_audio_pick_key(AUDIO_UI *ui,
                           const CTUI_KEYPRESS_EVENT_DATA *keypress);
int ctui_wm_audio_pick_mouse(AUDIO_UI *ui, const CTUI_MOUSE_EVENT_DATA *mouse);
void ctui_wm_audio_pick_title_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp);
void ctui_wm_audio_pick_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp);
void ctui_wm_audio_pick_title_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp);
void ctui_wm_audio_pick_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp);
/* the sweep's recordings: asked about one by one */
void ctui_wm_audio_leftovers(AUDIO_UI *ui, char kept[][CTUI_WM_AUDIO_PATH],
                             int count);
void ctui_wm_audio_leftover_answer(AUDIO_UI *ui, int button);

/* the state's starting values: edit.c's, record.c's */
void ctui_wm_audio_edit_init(AUDIO_UI *ui);
void ctui_wm_audio_record_init(AUDIO_UI *ui);
/* edit.c: the editing keys (1: handled), the gain dialog answered; the
 * history and clipboard dropped with the document; an edit's undo snapshot
 * taken (0, or -1: said) or taken back (a recording that brought nothing) */
int ctui_wm_audio_edit_key(AUDIO_UI *ui,
                           const CTUI_KEYPRESS_EVENT_DATA *keypress);
void ctui_wm_audio_edit_gain_answer(AUDIO_UI *ui, int button);
void ctui_wm_audio_edit_reset(AUDIO_UI *ui);
int ctui_wm_audio_edit_begin(AUDIO_UI *ui);
void ctui_wm_audio_edit_cancel(AUDIO_UI *ui);

/* input.c */
int ctui_wm_audio_on_key(CTUI_WIDGET *self, CTUI_EVENT *event);
int ctui_wm_audio_on_mouse(CTUI_WIDGET *self, CTUI_EVENT *event);
/* asks before a recording not saved is dropped: 1 if it asked (then does
 * what (AUDIO_AFTER_*) once answered) */
enum { AUDIO_AFTER_QUIT, AUDIO_AFTER_OPEN };
int ctui_wm_audio_unsaved_ask(AUDIO_UI *ui, int what);

#endif
