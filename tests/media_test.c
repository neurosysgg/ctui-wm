/* The media store (media.c) without a bus: which player is current,
 * position extrapolation, its JSON; and the media widget
 * (widgets/mediaview.c) rendering both layouts and hit-testing. The bus
 * side runs against tools/mpris_player.py on a private bus (see
 * HISTORY.md). */
/* strdup() is POSIX, not C11 */
#define _POSIX_C_SOURCE 200809L

#include "services/media.h"
#include "widgets/mediaview.h"

#include "ctui.h"
#include "ctui_test.h"

#include "drawn_fixture.h"
#include <stdlib.h>
#include <string.h>

static void fill_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  self->w = comp->cols;
  self->h = comp->rows;
}

static void set(char **field, const char *v) {
  free(*field);
  *field = strdup(v);
}

static void load(const CTUI_WM_MEDIA *m, long now, CTUI_WM_MEDIAVIEW *mv) {
  CTUI_WM_BUF b = {0};
  ctui_wm_media_json(m, now, &b);
  char err[128] = "";
  CTUI_WM_JSON *msg = ctui_wm_json_parse(b.s, err, sizeof err);
  CTUI_TEST_ASSERT(msg && !strchr(b.s, '\n'),
                   "media JSON parses and is one line");
  CTUI_TEST_ASSERT(ctui_wm_mediaview_load(mv, msg, now),
                   "widget takes the snapshot");
  ctui_wm_json_free(msg);
  free(b.s);
}

static CTUI_SCREEN *render(CTUI_WM_MEDIAVIEW *mv, int rows, int cols) {
  CTUI_SCREEN *screen = ctui_screen_create(rows, cols);
  CTUI_WIDGET w =
      ctui_widget_make(0, 0, 0, 0, mv, ctui_wm_mediaview_render, fill_layout);
  CTUI_WIDGET *widgets[] = {&w};
  CTUI_APP app;
  ctui_app_init(&app, widgets, 1, rows, cols);
  ctui_app_render(&app, screen);
  ctui_app_free(&app);
  return screen;
}

int main(void) {
  ctui_log_init(E_ALL);

  /* --- the store --- */
  CTUI_WM_MEDIA m;
  ctui_wm_media_init(&m);
  CTUI_WM_PLAYER *zen = ctui_wm_media_add(
      &m, "org.mpris.MediaPlayer2.firefox.instance_1_232", ":1.232", 100);
  CTUI_WM_PLAYER *mpv =
      ctui_wm_media_add(&m, "org.mpris.MediaPlayer2.mpv", ":1.50", 200);
  CTUI_TEST_ASSERT(m.count == 2 && strcmp(mpv->identity, "mpv") == 0 &&
                       strcmp(mpv->status, "Stopped") == 0,
                   "a new player: named after its bus name, stopped");
  CTUI_TEST_ASSERT(ctui_wm_media_current(&m) == NULL,
                   "nothing is current before it's loaded");
  zen->loaded = mpv->loaded = 1;
  CTUI_TEST_ASSERT(ctui_wm_media_current(&m) == mpv,
                   "none ever played: the newest");

  set(&zen->title, "Time");
  set(&zen->artist, "Hans Zimmer");
  set(&zen->identity, "Zen");
  zen->length_us = 275000000;
  zen->position_us = 10000000;
  zen->position_ms = 1000;
  zen->can_pause = zen->can_next = 1;
  ctui_wm_media_set_status(zen, "Playing", 1000);
  CTUI_TEST_ASSERT(ctui_wm_media_current(&m) == zen && zen->playing_ms == 1000,
                   "the playing one is current");
  CTUI_TEST_ASSERT(ctui_wm_media_position(zen, 3500) == 12500000,
                   "position runs while playing");
  ctui_wm_media_set_status(zen, "Paused", 5000);
  CTUI_TEST_ASSERT(zen->position_us == 14000000 &&
                       ctui_wm_media_position(zen, 9000) == 14000000,
                   "pausing pins the position");
  ctui_wm_media_set_status(mpv, "Playing", 6000);
  ctui_wm_media_set_status(mpv, "Paused", 7000);
  CTUI_TEST_ASSERT(ctui_wm_media_current(&m) == mpv,
                   "nothing playing: the one that played last");
  ctui_wm_media_set_status(zen, "Playing", 8000);
  zen->rate = 2.0;
  CTUI_TEST_ASSERT(ctui_wm_media_current(&m) == zen &&
                       ctui_wm_media_position(zen, 9000) == 16000000,
                   "playing again wins back; rate scales the clock");
  zen->rate = 1.0;
  CTUI_TEST_ASSERT(ctui_wm_media_position(zen, 900000) == 275000000,
                   "position stops at the length");

  CTUI_WM_BUF b = {0};
  ctui_wm_media_json(&m, 8000, &b);
  CTUI_TEST_ASSERT(strncmp(b.s,
                           "{\"media\":[{\"name\":\"org.mpris."
                           "MediaPlayer2.firefox",
                           42) == 0 &&
                       strstr(b.s, "\"position\":14000000") &&
                       strstr(b.s, "\"can_next\":true,\"can_prev\":false"),
                   "JSON: current first, position as of now, flags");
  free(b.s);
  CTUI_TEST_ASSERT(ctui_wm_media_action(&m, "", "play-pause") == -1,
                   "no bus, no action");

  /* --- the widget, full layout --- */
  CTUI_WM_MEDIAVIEW mv = ctui_wm_mediaview_make();
  load(&m, 8000, &mv);
  mv.now_ms = 8000 + 61000;
  CTUI_TEST_ASSERT(mv.count == 2 &&
                       strcmp(ctui_wm_mediaview_shown(&mv)->title, "Time") == 0,
                   "shows the current player");
  char t[16];
  ctui_wm_mediaview_time(75000000, t, sizeof t);
  CTUI_TEST_ASSERT(strcmp(t, "1:15") == 0, "m:ss");
  ctui_wm_mediaview_time(3725000000LL, t, sizeof t);
  CTUI_TEST_ASSERT(strcmp(t, "1:02:05") == 0, "h:mm:ss");

  int rows = 5, cols = 24;
  CTUI_SCREEN *screen = render(&mv, rows, cols);
  CTUI_TEST_ASSERT(ctui_test_row_contains(screen, 0, "Time") &&
                       ctui_test_row_contains(screen, 0, " 1/2") &&
                       ctui_test_row_contains(screen, 1, "Hans Zimmer"),
                   "title with 1/2, artist below");
  CTUI_TEST_ASSERT(ctui_test_row_contains(screen, 2, "1:15 ") &&
                       ctui_test_row_contains(screen, 2, " 4:35") &&
                       ctui_test_row_contains(screen, 2, "━") &&
                       ctui_test_row_contains(screen, 2, "─"),
                   "progress runs on locally: elapsed, bar, length");
  CTUI_TEST_ASSERT(ctui_test_row_contains(screen, 3, "⏮   ⏸   ⏭"),
                   "buttons centered, pause while playing");
  ctui_screen_free(screen);
  drawn_begin();
  screen = render(&mv, rows, cols);
  CTUI_TEST_ASSERT(drawn_at(screen, 2, 5, 14) &&
                       ctui_test_row_contains(screen, 2, "1:15 ") &&
                       ctui_test_row_contains(screen, 2, " 4:35") &&
                       !ctui_test_row_contains(screen, 2, "━"),
                   "in a look: the progress bar drawn between the times");
  ctui_screen_free(screen);
  drawn_end();

  char cmd[256];
  /* buttons at cols 7, 11, 15 of 24 */
  CTUI_TEST_ASSERT(ctui_wm_mediaview_click(&mv, 3, 11, cmd, sizeof cmd) &&
                       strstr(cmd, "\"cmd\":\"media\",\"action\":"
                                   "\"play-pause\"") &&
                       strstr(cmd, "firefox"),
                   "the middle button plays/pauses that player");
  CTUI_TEST_ASSERT(ctui_wm_mediaview_click(&mv, 3, 16, cmd, sizeof cmd) &&
                       strstr(cmd, "\"next\""),
                   "the gap beside a button counts");
  CTUI_TEST_ASSERT(!ctui_wm_mediaview_click(&mv, 3, 7, cmd, sizeof cmd),
                   "a disabled button isn't clickable");
  CTUI_TEST_ASSERT(!ctui_wm_mediaview_click(&mv, 0, 1, cmd, sizeof cmd),
                   "no raise without CanRaise");

  CTUI_TEST_ASSERT(ctui_wm_mediaview_cycle(&mv, 1) &&
                       strcmp(ctui_wm_mediaview_shown(&mv)->name,
                              "org.mpris.MediaPlayer2.mpv") == 0,
                   "the wheel picks the next player");
  screen = render(&mv, rows, cols);
  CTUI_TEST_ASSERT(ctui_test_row_contains(screen, 0, "mpv") &&
                       ctui_test_row_contains(screen, 0, "2/2") &&
                       !ctui_test_row_contains(screen, 2, ":") &&
                       ctui_test_row_contains(screen, 3, "▶"),
                   "no title: its name; no length: no progress; paused: "
                   "play button");
  ctui_screen_free(screen);
  load(&m, 8000, &mv);
  CTUI_TEST_ASSERT(strstr(ctui_wm_mediaview_shown(&mv)->name, "mpv"),
                   "the pick survives a new snapshot");

  /* --- compact --- */
  free(mv.pick);
  mv.pick = NULL;
  zen->can_raise = 1;
  load(&m, 8000, &mv);
  screen = render(&mv, 1, 40);
  CTUI_TEST_ASSERT(
      ctui_test_row_contains(screen, 0, "⏮ ⏸ ⏭ Time – Hans Zimmer"),
      "one row: buttons, title – artist");
  ctui_screen_free(screen);
  CTUI_TEST_ASSERT(ctui_wm_mediaview_click(&mv, 0, 7, cmd, sizeof cmd) &&
                       strstr(cmd, "\"raise\""),
                   "clicking the title raises the player");
  drawn_begin();
  screen = render(&mv, 1, 40);
  CTUI_TEST_ASSERT(drawn_at(screen, 0, 0, 2) && drawn_at(screen, 0, 3, 2) &&
                       drawn_at(screen, 0, 6, 2) &&
                       ctui_test_row_contains(screen, 0, " Time – Hans Zimmer"),
                   "in a look: three chips, 2 cells each, 1 apart");
  ctui_screen_free(screen);
  CTUI_TEST_ASSERT(ctui_wm_mediaview_click(&mv, 0, 4, cmd, sizeof cmd) &&
                       strstr(cmd, "\"play-pause\"") &&
                       ctui_wm_mediaview_click(&mv, 0, 10, cmd, sizeof cmd) &&
                       strstr(cmd, "\"raise\""),
                   "... the clicks follow them");
  drawn_end();

  /* --- empty --- */
  ctui_wm_media_remove(&m, zen->name);
  ctui_wm_media_remove(&m, "org.mpris.MediaPlayer2.mpv");
  CTUI_TEST_ASSERT(m.count == 0 && ctui_wm_media_remove(&m, "nope") == -1,
                   "players go away");
  load(&m, 8000, &mv);
  screen = render(&mv, 3, 20);
  CTUI_TEST_ASSERT(ctui_test_row_contains(screen, 0, "no media") &&
                       !ctui_wm_mediaview_cycle(&mv, 1),
                   "no players: the empty text");
  ctui_screen_free(screen);

  ctui_wm_mediaview_clear(&mv);
  free(mv.pick);
  ctui_wm_media_free(&m);
  return ctui_test_summary();
}
