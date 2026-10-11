/* The media store (media.c) without a bus: which player is current,
 * position extrapolation, its JSON; and the media widget
 * (widgets/mediaview.c) rendering both layouts and hit-testing. The bus
 * side against two tools/mpris_player.py on a private bus
 * (tests/bus_fake.h). */
/* strdup(), mkdtemp(), kill() are POSIX, not C11 */
#define _DEFAULT_SOURCE

#include "services/media.h"
#include "widgets/mediaview.h"

#include "ctui.h"
#include "ctui_test.h"

#include "bus_fake.h"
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
  CTUI_BUF b = {0};
  ctui_wm_media_json(m, now, &b);
  char err[128] = "";
  CTUI_JSON *msg = ctui_json_parse(b.s, err, sizeof err);
  CTUI_TEST_ASSERT(msg && !strchr(b.s, '\n'),
                   "media JSON parses and is one line");
  CTUI_TEST_ASSERT(ctui_wm_mediaview_load(mv, msg, now),
                   "widget takes the snapshot");
  ctui_json_free(msg);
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

/* the widget's click test as hover.h asks it (mediaview.c's own) */
static int click_of(const void *data, int row, int col, char *out, size_t cap) {
  return ctui_wm_mediaview_click(data, row, col, out, cap);
}

/* the hover helper (widgets/hover.h) on the buttons: the hand over one,
 * a redraw only when the pointer moves onto another thing */
static void test_hover(CTUI_WM_MEDIAVIEW *mv, CTUI_SCREEN *screen) {
  int play = -1;
  for (int c = 0; c < screen->cols && play < 0; c++) {
    play = ctui_test_cell(screen, 3, c) == 0x23f8 ? c : play; /* ⏸ */
  }
  CTUI_WIDGET w =
      ctui_widget_make(0, 0, screen->cols, screen->rows, mv, NULL, NULL);
  CTUI_MOUSE_EVENT_DATA m = {
      .action = CTUI_MOUSE_MOTION, .button = -1, .row = 3, .col = play};
  CTUI_TEST_ASSERT(ctui_wm_hover_motion(&m) && play >= 0 &&
                       ctui_wm_hover_click(&mv->hover, &w, &m, mv, click_of) &&
                       mv->hover.key &&
                       strcmp(ctui_pointer_current(), "pointer") == 0 &&
                       ctui_wm_hover_on(&mv->hover, 3, play, play + 1),
                   "onto ⏸: a redraw, the hand, it lit");
  m.col = play + 1 < screen->cols ? play + 1 : play;
  CTUI_TEST_ASSERT(!ctui_wm_hover_click(&mv->hover, &w, &m, mv, click_of),
                   "along the same button: no redraw");
  m.row = 0;
  m.col = 1;
  CTUI_TEST_ASSERT(ctui_wm_hover_click(&mv->hover, &w, &m, mv, click_of) &&
                       !mv->hover.key &&
                       !ctui_wm_hover_on(&mv->hover, 3, play, play + 1),
                   "off it (the title): a redraw, nothing lit");
  m.row = 99;
  CTUI_TEST_ASSERT(!ctui_wm_hover_click(&mv->hover, &w, &m, mv, click_of),
                   "out of the widget, nothing lit before: nothing");
  m.action = CTUI_MOUSE_MOTION;
  m.button = 0;
  CTUI_TEST_ASSERT(!ctui_wm_hover_motion(&m), "a drag isn't hover");
  CTUI_TEST_ASSERT(ctui_wm_hover_key("") == 0 && ctui_wm_hover_key(NULL) == 0 &&
                       ctui_wm_hover_key("a") != ctui_wm_hover_key("b"),
                   "keys: none for no command, apart for two");
}

/* --- the bus side: two tools/mpris_player.py --- */

static char g_json[8192];

static void bus_changed(CTUI_WM_MEDIA *m, void *userdata) {
  (void)userdata;
  CTUI_BUF out = {0};
  ctui_wm_media_json(m, bus_fake_now_ms(), &out);
  snprintf(g_json, sizeof g_json, "%s", out.s);
  free(out.s);
}

static int json_has(void *text) { return strstr(g_json, text) != NULL; }

static int has_not(void *text) { return !strstr(g_json, text); }

static const CTUI_WM_PLAYER *player(CTUI_WM_MEDIA *m, const char *name) {
  return ctui_wm_media_find(m, name);
}

static void test_bus(void) {
  BUS_FAKE f;
  if (bus_fake_open(&f) != 0) {
    return;
  }
  CTUI_WM_MEDIA m;
  ctui_wm_media_init(&m);
  m.changed = bus_changed;
  CTUI_TEST_ASSERT(bus_fake_run(&f, "mpris_player",
                                "org.mpris.MediaPlayer2.fake", NULL) == 0,
                   "a fake player is up");
  CTUI_TEST_ASSERT(ctui_wm_media_bus(&m, f.bus) == 0, "followed on the bus");
  CTUI_TEST_ASSERT(
      bus_fake_until(&f, json_has, "\"identity\":\"Fake Player\"", 3000) &&
          strstr(g_json, "\"status\":\"Playing\",\"title\":\"Time\","
                         "\"artist\":\"Hans Zimmer\",\"album\":\"Inception\","
                         "\"length\":275000000"),
      "a player there before: read (%s)", g_json);
  CTUI_TEST_ASSERT(
      bus_fake_run(&f, "mpris_player:other", "org.mpris.MediaPlayer2.other",
                   "--name", "other", "--identity", "Other", "--paused",
                   NULL) == 0 &&
          bus_fake_until(&f, json_has, "\"identity\":\"Other\"", 3000),
      "one coming later: found");
  const CTUI_WM_PLAYER *cur = ctui_wm_media_current(&m);
  CTUI_TEST_ASSERT(cur && strcmp(cur->identity, "Fake Player") == 0,
                   "the playing one is current");

  const char *fake = "org.mpris.MediaPlayer2.fake";
  CTUI_TEST_ASSERT(
      ctui_wm_media_action(&m, fake, "play-pause") == 0 &&
          bus_fake_logged(&f, "mpris_player", "PlayPause", 3000) &&
          bus_fake_until(&f, has_not, "\"status\":\"Playing\"", 3000),
      "play/pause: paused (%s)", g_json);
  CTUI_TEST_ASSERT(
      ctui_wm_media_action(&m, fake, "next") == 0 &&
          bus_fake_until(&f, json_has, "\"title\":\"Cornfield Chase\"", 3000),
      "next: the next track");
  CTUI_TEST_ASSERT(
      ctui_wm_media_action(&m, fake, "previous") == 0 &&
          bus_fake_until(&f, has_not, "Cornfield", 3000) &&
          ctui_wm_media_action(&m, fake, "play") == 0 &&
          bus_fake_until(&f, json_has, "\"status\":\"Playing\"", 3000),
      "previous, play");
  CTUI_TEST_ASSERT(ctui_wm_media_action(&m, fake, "raise") == 0 &&
                       bus_fake_logged(&f, "mpris_player", "Raise", 3000),
                   "raised");
  bus_fake_signal(&f, "mpris_player", SIGUSR1);
  CTUI_TEST_ASSERT(bus_fake_logged(&f, "mpris_player", "seek 30", 3000),
                   "the player seeks");
  bus_fake_settle(&f, 100);
  const CTUI_WM_PLAYER *p = player(&m, fake);
  long long pos = p ? ctui_wm_media_position(p, bus_fake_now_ms()) : 0;
  CTUI_TEST_ASSERT(pos >= 30000000 && pos < 40000000,
                   "Seeked moves the position (%lld)", pos);
  bus_fake_signal(&f, "mpris_player", SIGUSR2);
  CTUI_TEST_ASSERT(bus_fake_until(&f, json_has, "\"can_prev\":false", 3000),
                   "a flag's change read");
  CTUI_TEST_ASSERT(
      ctui_wm_media_action(&m, fake, "stop") == 0 &&
          bus_fake_until(&f, json_has, "\"status\":\"Stopped\"", 3000) &&
          ctui_wm_media_action(&m, fake, "dance") == -1 &&
          ctui_wm_media_action(&m, "org.mpris.MediaPlayer2.nope", "play") == -1,
      "stopped; an unknown action or player refused");

  bus_fake_signal(&f, "mpris_player", SIGTERM);
  CTUI_TEST_ASSERT(bus_fake_until(&f, has_not, "Fake Player", 3000) &&
                       strstr(g_json, "\"identity\":\"Other\""),
                   "a player gone: dropped, the other stays");
  ctui_wm_media_free(&m);
  bus_fake_close(&f);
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

  CTUI_BUF b = {0};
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
  test_hover(&mv, screen);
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
  test_bus();
  return ctui_test_summary();
}
