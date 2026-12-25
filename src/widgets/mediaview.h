#ifndef CTUI_WM_MEDIAVIEW_H
#define CTUI_WM_MEDIAVIEW_H

#include "base/hubconn.h"
#include "widgets/hover.h"
#include "json/json.h"

#include "ctui.h"

/* "widget": "media" -- the media players the supervisor follows (media.h),
 * fed by its hub. Shows one player: the supervisor's current one (the one
 * that last started playing), or another one picked with the wheel when
 * there are several ("1/2" says so).
 *  - 3+ rows: title, artist (else the player's name), a progress row with
 *    elapsed/length if there are 4+ rows (blank when the player reports
 *    no length), then the buttons ⏮ ⏯ ⏭.
 *  - 1-2 rows: one line, the buttons then "title – artist" (a top bar).
 * Mouse: the buttons do what they show (dimmed = the player can't), a
 * click on the title/artist raises the player, the wheel picks the player.
 * The progress runs on locally between snapshots while playing. */

typedef struct {
  char *name, *identity, *status, *title, *artist;
  long long length, position; /* us; position as of received_ms */
  double rate;
  int can_next, can_prev, can_play, can_pause, can_raise;
} CTUI_WM_MEDIAVIEW_PLAYER;

/* a clickable span (widget-relative, col1 exclusive) and the hub action
 * it sends */
typedef struct {
  int row, col0, col1;
  const char *action;
} CTUI_WM_MEDIAVIEW_HIT;

#define CTUI_WM_MEDIAVIEW_MAX_HITS 8

typedef struct {
  unsigned char fg, bg, dim_fg, bar_fg, button_fg;
  const char *empty; /* shown with no player ("" = nothing) */

  CTUI_WM_MEDIAVIEW_PLAYER *players; /* as the hub sent them: current first */
  int count;
  char *pick;       /* the player the wheel chose; NULL = the first */
  long received_ms; /* monotonic ms the snapshot arrived */
  long now_ms;      /* for render: 0 = the clock (tests set it) */

  CTUI_WM_MEDIAVIEW_HIT hits[CTUI_WM_MEDIAVIEW_MAX_HITS];
  int hit_count;
  CTUI_WM_HOVER hover; /* what the pointer is on (hover.h) */
  CTUI_WM_HUBCONN conn;
} CTUI_WM_MEDIAVIEW;

CTUI_WM_MEDIAVIEW ctui_wm_mediaview_make(void);

/* replaces the players with a {"media": [...]} snapshot that arrived at
 * now_ms; returns 1 if it was one */
int ctui_wm_mediaview_load(CTUI_WM_MEDIAVIEW *view, const CTUI_JSON *msg,
                           long now_ms);
void ctui_wm_mediaview_clear(CTUI_WM_MEDIAVIEW *view);

/* the player shown: the picked one if it's still there, else the first;
 * NULL if there's none */
const CTUI_WM_MEDIAVIEW_PLAYER *
ctui_wm_mediaview_shown(const CTUI_WM_MEDIAVIEW *view);
/* "m:ss" / "h:mm:ss" of a time in us, into out */
void ctui_wm_mediaview_time(long long us, char *out, size_t cap);

void ctui_wm_mediaview_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp);

/* the hub command a left click at widget-relative (row, col) asks for,
 * written into out; 0 if it hit nothing. Uses the last render's layout. */
int ctui_wm_mediaview_click(const CTUI_WM_MEDIAVIEW *view, int row, int col,
                            char *out, size_t cap);
/* the wheel: shows the player delta places on (wrapping); 1 if that
 * changed the shown player */
int ctui_wm_mediaview_cycle(CTUI_WM_MEDIAVIEW *view, int delta);

/* registers the hub connection, mouse handling and the progress timer;
 * run after ctui_app_init() (ctui_wm_after_init()) */
void ctui_wm_mediaview_setup(CTUI_WIDGET *self);

#endif
