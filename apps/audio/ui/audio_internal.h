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

#include "app/appshell.h"

#include "ctui.h"
#include "widgets/dialog.h"
#include "widgets/table.h"

#define AUDIO_SOURCES 64

extern CTUI_WM_APPSHELL g_sh;

/* the document: its sources (each a decode job's source and summaries),
 * its pieces, its format */
extern CTUI_WM_AUDIO_DECODE *g_jobs[AUDIO_SOURCES];
extern CTUI_WM_AUDIO_SOURCE *g_src[AUDIO_SOURCES];
extern CTUI_WM_AUDIO_SUMS *g_sums[AUDIO_SOURCES];
extern int g_nsrc;
extern CTUI_WM_AUDIO_PIECES g_doc;
extern int g_rate, g_channels;
extern int g_loading;     /* the last source is still being decoded */
extern char g_file[4096]; /* where the document came from / was saved */
extern char g_file_format[64];
extern char g_spool[4096];

/* the view: document frame at the lanes' left edge, frames per pixel;
 * the cursor; the selection [g_sel_a, g_sel_b) when g_sel_b > g_sel_a */
extern double g_from, g_fpp;
extern size_t g_cursor, g_sel_a, g_sel_b;
extern int g_lane_px; /* the lanes' width in pixels, the last layout's */
extern int g_cell_w, g_cell_h;
extern int g_kitty;       /* kitty graphics negotiated: the lanes are images */
extern int g_lanes_dirty; /* the lane image wants repainting */
extern int g_fitted;      /* the view is "the whole take": kept on resize */
extern int g_spectro;     /* the lanes show the spectrogram (s) */

/* playback */
extern CTUI_WM_AUDIO_PLAY *g_play;
extern int g_playing;
extern size_t g_playhead;

/* saving */
extern CTUI_WM_AUDIO_EXPORT g_export;
extern int g_saving;

/* the dialog, and what it's asking */
enum {
  AUDIO_DLG_FORMAT,  /* the save format */
  AUDIO_DLG_UNSAVED, /* a recording not saved: before quitting/opening */
  AUDIO_DLG_RECOVER, /* a take left behind */
  AUDIO_DLG_KEYS,    /* the keys (? or F1): nothing to answer */
  AUDIO_DLG_GAIN,    /* the gain, in dB */
};
extern CTUI_DIALOG g_dlg;
extern int g_dlg_kind;
extern char g_save_path[4096];

extern CTUI_WIDGET g_header_w, g_ruler_w, g_lanes_w, g_status_w, g_dlg_w,
    g_pick_title_w, g_pick_w;

/* main.c */
void ctui_wm_audio_msg(int error, const char *fmt, ...)
    __attribute__((format(printf, 2, 3)));
extern char g_msg[512];
extern int g_msg_error;
size_t ctui_wm_audio_frames(void);
int ctui_wm_audio_open(const char *path);
/* a take left behind (its sidecar) as the document: 0, or -1 */
int ctui_wm_audio_recover(const char *side);
void ctui_wm_audio_doc_close(void);
void ctui_wm_audio_save_start(const char *path, int format);
void ctui_wm_audio_play_toggle(void);
void ctui_wm_audio_tick_update(void);
void ctui_wm_audio_title_set(void);
void ctui_wm_audio_fit(void);
/* quits, or asks first about a recording not saved */
void ctui_wm_audio_quit(void);
/* frames -> "1:23.456" (h:mm:ss.fff past an hour) */
void ctui_wm_audio_time(size_t frames, int rate, char *out, size_t cap);

/* view.c */
void ctui_wm_audio_cell_px(void);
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
void ctui_wm_audio_images_hide(void);
void ctui_wm_audio_images_free(void);
void ctui_wm_audio_text_free(void);
/* the view keeps the frame in sight (scrolls if it isn't) */
void ctui_wm_audio_follow(size_t frame);

/* record.c: PipeWire (connected on first use: the player and recorder
 * come with it), recording and arming */
extern CTUI_WM_AUDIO_PW *g_pw;
extern int g_recording, g_monitoring;
extern int g_dirty; /* a recording or an edit not saved yet */
extern char g_rec_label[160];
extern int g_pick_open;
extern CTUI_TABLE g_pick;
/* the connection, the player and the recorder: NULL (message set) */
CTUI_WM_AUDIO_PW *ctui_wm_audio_pw(void);
void ctui_wm_audio_pw_done(void);
void ctui_wm_audio_record_toggle(void);
/* the take stopped (why: NULL, or what stopped it) */
void ctui_wm_audio_record_end(const char *why);
void ctui_wm_audio_monitor_toggle(void);
void ctui_wm_audio_record_tick(int ms);
/* the meter drawn to end at column right: its width */
int ctui_wm_audio_meter_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp,
                               int right);
void ctui_wm_audio_pick_open(void);
void ctui_wm_audio_pick_tick(void);
int ctui_wm_audio_pick_key(const CTUI_KEYPRESS_EVENT_DATA *kp);
int ctui_wm_audio_pick_mouse(const CTUI_MOUSE_EVENT_DATA *m);
void ctui_wm_audio_pick_title_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp);
void ctui_wm_audio_pick_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp);
void ctui_wm_audio_pick_title_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp);
void ctui_wm_audio_pick_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp);
/* the sweep's recordings: asked about one by one */
void ctui_wm_audio_leftovers(char kept[][CTUI_WM_AUDIO_PATH], int n);
void ctui_wm_audio_leftover_answer(int button);

/* edit.c: the editing keys (1: handled), the gain dialog answered; the
 * history and clipboard dropped with the document; an edit's undo snapshot
 * taken (0, or -1: said) or taken back (a recording that brought nothing) */
int ctui_wm_audio_edit_key(const CTUI_KEYPRESS_EVENT_DATA *kp);
void ctui_wm_audio_edit_gain_answer(int button);
void ctui_wm_audio_edit_reset(void);
int ctui_wm_audio_edit_begin(void);
void ctui_wm_audio_edit_cancel(void);

/* input.c */
int ctui_wm_audio_on_key(CTUI_WIDGET *self, CTUI_EVENT *ev);
int ctui_wm_audio_on_mouse(CTUI_WIDGET *self, CTUI_EVENT *ev);
/* asks before a recording not saved is dropped: 1 if it asked (then does
 * what (AUDIO_AFTER_*) once answered) */
enum { AUDIO_AFTER_QUIT, AUDIO_AFTER_OPEN };
int ctui_wm_audio_unsaved_ask(int what);

#endif
