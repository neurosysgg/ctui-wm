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

static void set(char **field, const char *value) {
  free(*field);
  *field = strdup(value);
}

static void load(const CTUI_WM_MEDIA *media, long now,
                 CTUI_WM_MEDIAVIEW *view) {
  CTUI_BUF buf = {0};
  ctui_wm_media_json(media, now, &buf);
  char err[128] = "";
  CTUI_JSON *msg = ctui_json_parse(buf.s, err, sizeof err);

  CTUI_TEST_ASSERT(msg && !strchr(buf.s, '\n'),
                   "media JSON parses and is one line");
  CTUI_TEST_ASSERT(ctui_wm_mediaview_load(view, msg, now),
                   "widget takes the snapshot");
  ctui_json_free(msg);
  free(buf.s);
}

static CTUI_SCREEN *render(CTUI_WM_MEDIAVIEW *view, int rows, int cols) {
  CTUI_SCREEN *screen = ctui_screen_create(rows, cols);
  CTUI_WIDGET widget =
      ctui_widget_make(0, 0, 0, 0, view, ctui_wm_mediaview_render, fill_layout);
  CTUI_WIDGET *widgets[] = {&widget};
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
static void test_hover(CTUI_WM_MEDIAVIEW *view, CTUI_SCREEN *screen) {
  int play = -1;
  for (int c = 0; c < screen->cols && play < 0; c++) {
    play = ctui_test_cell(screen, 3, c) == 0x23f8 ? c : play; /* ⏸ */
  }

  CTUI_WIDGET widget =
      ctui_widget_make(0, 0, screen->cols, screen->rows, view, NULL, NULL);
  CTUI_MOUSE_EVENT_DATA mouse = {
      .action = CTUI_MOUSE_MOTION, .button = -1, .row = 3, .col = play};

  CTUI_TEST_ASSERT(
      ctui_wm_hover_motion(&mouse) && play >= 0 &&
          ctui_wm_hover_click(&view->hover, &widget, &mouse, view, click_of) &&
          view->hover.key && strcmp(ctui_pointer_current(), "pointer") == 0 &&
          ctui_wm_hover_on(&view->hover, 3, play, play + 1),
      "onto ⏸: a redraw, the hand, it lit");
  mouse.col = play + 1 < screen->cols ? play + 1 : play;
  CTUI_TEST_ASSERT(
      !ctui_wm_hover_click(&view->hover, &widget, &mouse, view, click_of),
      "along the same button: no redraw");
  mouse.row = 0;
  mouse.col = 1;
  CTUI_TEST_ASSERT(
      ctui_wm_hover_click(&view->hover, &widget, &mouse, view, click_of) &&
          !view->hover.key &&
          !ctui_wm_hover_on(&view->hover, 3, play, play + 1),
      "off it (the title): a redraw, nothing lit");
  mouse.row = 99;
  CTUI_TEST_ASSERT(
      !ctui_wm_hover_click(&view->hover, &widget, &mouse, view, click_of),
      "out of the widget, nothing lit before: nothing");
  mouse.action = CTUI_MOUSE_MOTION;
  mouse.button = 0;
  CTUI_TEST_ASSERT(!ctui_wm_hover_motion(&mouse), "a drag isn't hover");
  CTUI_TEST_ASSERT(ctui_wm_hover_key("") == 0 && ctui_wm_hover_key(NULL) == 0 &&
                       ctui_wm_hover_key("a") != ctui_wm_hover_key("b"),
                   "keys: none for no command, apart for two");
}

/* --- the bus side: two tools/mpris_player.py --- */

static char g_json[8192];

static void bus_changed(CTUI_WM_MEDIA *media, void *userdata) {
  (void)userdata;
  CTUI_BUF out = {0};

  ctui_wm_media_json(media, bus_fake_now_ms(), &out);
  snprintf(g_json, sizeof g_json, "%s", out.s);
  free(out.s);
}

static int json_has(void *text) { return strstr(g_json, text) != NULL; }

static int has_not(void *text) { return !strstr(g_json, text); }

static const CTUI_WM_PLAYER *player(CTUI_WM_MEDIA *media, const char *name) {
  return ctui_wm_media_find(media, name);
}

static void test_bus(void) {
  BUS_FAKE bus_fake;
  if (bus_fake_open(&bus_fake) != 0) {
    return;
  }

  CTUI_WM_MEDIA media;
  ctui_wm_media_init(&media);
  media.changed = bus_changed;
  CTUI_TEST_ASSERT(bus_fake_run(&bus_fake, "mpris_player",
                                "org.mpris.MediaPlayer2.fake", NULL) == 0,
                   "a fake player is up");
  CTUI_TEST_ASSERT(ctui_wm_media_bus(&media, bus_fake.bus) == 0,
                   "followed on the bus");
  CTUI_TEST_ASSERT(
      bus_fake_until(&bus_fake, json_has, "\"identity\":\"Fake Player\"",
                     3000) &&
          strstr(g_json, "\"status\":\"Playing\",\"title\":\"Time\","
                         "\"artist\":\"Hans Zimmer\",\"album\":\"Inception\","
                         "\"length\":275000000"),
      "a player there before: read (%s)", g_json);
  CTUI_TEST_ASSERT(
      bus_fake_run(&bus_fake, "mpris_player:other",
                   "org.mpris.MediaPlayer2.other", "--name", "other",
                   "--identity", "Other", "--paused", NULL) == 0 &&
          bus_fake_until(&bus_fake, json_has, "\"identity\":\"Other\"", 3000),
      "one coming later: found");
  const CTUI_WM_PLAYER *cur = ctui_wm_media_current(&media);
  CTUI_TEST_ASSERT(cur && strcmp(cur->identity, "Fake Player") == 0,
                   "the playing one is current");

  const char *fake = "org.mpris.MediaPlayer2.fake";
  CTUI_TEST_ASSERT(
      ctui_wm_media_action(&media, fake, "play-pause") == 0 &&
          bus_fake_logged(&bus_fake, "mpris_player", "PlayPause", 3000) &&
          bus_fake_until(&bus_fake, has_not, "\"status\":\"Playing\"", 3000),
      "play/pause: paused (%s)", g_json);
  CTUI_TEST_ASSERT(ctui_wm_media_action(&media, fake, "next") == 0 &&
                       bus_fake_until(&bus_fake, json_has,
                                      "\"title\":\"Cornfield Chase\"", 3000),
                   "next: the next track");
  CTUI_TEST_ASSERT(
      ctui_wm_media_action(&media, fake, "previous") == 0 &&
          bus_fake_until(&bus_fake, has_not, "Cornfield", 3000) &&
          ctui_wm_media_action(&media, fake, "play") == 0 &&
          bus_fake_until(&bus_fake, json_has, "\"status\":\"Playing\"", 3000),
      "previous, play");
  CTUI_TEST_ASSERT(
      ctui_wm_media_action(&media, fake, "raise") == 0 &&
          bus_fake_logged(&bus_fake, "mpris_player", "Raise", 3000),
      "raised");
  bus_fake_signal(&bus_fake, "mpris_player", SIGUSR1);
  CTUI_TEST_ASSERT(bus_fake_logged(&bus_fake, "mpris_player", "seek 30", 3000),
                   "the player seeks");
  bus_fake_settle(&bus_fake, 100);
  const CTUI_WM_PLAYER *player_at = player(&media, fake);
  long long pos =
      player_at ? ctui_wm_media_position(player_at, bus_fake_now_ms()) : 0;

  CTUI_TEST_ASSERT(pos >= 30000000 && pos < 40000000,
                   "Seeked moves the position (%lld)", pos);
  bus_fake_signal(&bus_fake, "mpris_player", SIGUSR2);
  CTUI_TEST_ASSERT(
      bus_fake_until(&bus_fake, json_has, "\"can_prev\":false", 3000),
      "a flag's change read");
  CTUI_TEST_ASSERT(
      ctui_wm_media_action(&media, fake, "stop") == 0 &&
          bus_fake_until(&bus_fake, json_has, "\"status\":\"Stopped\"", 3000) &&
          ctui_wm_media_action(&media, fake, "dance") == -1 &&
          ctui_wm_media_action(&media, "org.mpris.MediaPlayer2.nope", "play") ==
              -1,
      "stopped; an unknown action or player refused");

  bus_fake_signal(&bus_fake, "mpris_player", SIGTERM);
  CTUI_TEST_ASSERT(bus_fake_until(&bus_fake, has_not, "Fake Player", 3000) &&
                       strstr(g_json, "\"identity\":\"Other\""),
                   "a player gone: dropped, the other stays");
  ctui_wm_media_free(&media);
  bus_fake_close(&bus_fake);
}

int main(void) {
  ctui_log_init(E_ALL);

  /* --- the store --- */
  CTUI_WM_MEDIA media;
  ctui_wm_media_init(&media);

  CTUI_WM_PLAYER *zen = ctui_wm_media_add(
      &media, "org.mpris.MediaPlayer2.firefox.instance_1_232", ":1.232", 100);
  CTUI_WM_PLAYER *mpv =
      ctui_wm_media_add(&media, "org.mpris.MediaPlayer2.mpv", ":1.50", 200);

  CTUI_TEST_ASSERT(media.count == 2 && strcmp(mpv->identity, "mpv") == 0 &&
                       strcmp(mpv->status, "Stopped") == 0,
                   "a new player: named after its bus name, stopped");
  CTUI_TEST_ASSERT(ctui_wm_media_current(&media) == NULL,
                   "nothing is current before it's loaded");
  zen->loaded = mpv->loaded = 1;
  CTUI_TEST_ASSERT(ctui_wm_media_current(&media) == mpv,
                   "none ever played: the newest");

  set(&zen->title, "Time");
  set(&zen->artist, "Hans Zimmer");
  set(&zen->identity, "Zen");
  zen->length_us = 275000000;
  zen->position_us = 10000000;
  zen->position_ms = 1000;
  zen->can_pause = zen->can_next = 1;
  ctui_wm_media_set_status(zen, "Playing", 1000);
  CTUI_TEST_ASSERT(ctui_wm_media_current(&media) == zen &&
                       zen->playing_ms == 1000,
                   "the playing one is current");
  CTUI_TEST_ASSERT(ctui_wm_media_position(zen, 3500) == 12500000,
                   "position runs while playing");
  ctui_wm_media_set_status(zen, "Paused", 5000);
  CTUI_TEST_ASSERT(zen->position_us == 14000000 &&
                       ctui_wm_media_position(zen, 9000) == 14000000,
                   "pausing pins the position");
  ctui_wm_media_set_status(mpv, "Playing", 6000);
  ctui_wm_media_set_status(mpv, "Paused", 7000);
  CTUI_TEST_ASSERT(ctui_wm_media_current(&media) == mpv,
                   "nothing playing: the one that played last");
  ctui_wm_media_set_status(zen, "Playing", 8000);
  zen->rate = 2.0;
  CTUI_TEST_ASSERT(ctui_wm_media_current(&media) == zen &&
                       ctui_wm_media_position(zen, 9000) == 16000000,
                   "playing again wins back; rate scales the clock");
  zen->rate = 1.0;
  CTUI_TEST_ASSERT(ctui_wm_media_position(zen, 900000) == 275000000,
                   "position stops at the length");

  CTUI_BUF buf = {0};
  ctui_wm_media_json(&media, 8000, &buf);
  CTUI_TEST_ASSERT(strncmp(buf.s,
                           "{\"media\":[{\"name\":\"org.mpris."
                           "MediaPlayer2.firefox",
                           42) == 0 &&
                       strstr(buf.s, "\"position\":14000000") &&
                       strstr(buf.s, "\"can_next\":true,\"can_prev\":false"),
                   "JSON: current first, position as of now, flags");
  free(buf.s);
  CTUI_TEST_ASSERT(ctui_wm_media_action(&media, "", "play-pause") == -1,
                   "no bus, no action");

  /* --- the widget, full layout --- */
  CTUI_WM_MEDIAVIEW view = ctui_wm_mediaview_make();
  load(&media, 8000, &view);
  view.now_ms = 8000 + 61000;
  CTUI_TEST_ASSERT(view.count == 2 &&
                       strcmp(ctui_wm_mediaview_shown(&view)->title, "Time") ==
                           0,
                   "shows the current player");
  char text[16];

  ctui_wm_mediaview_time(75000000, text, sizeof text);
  CTUI_TEST_ASSERT(strcmp(text, "1:15") == 0, "m:ss");
  ctui_wm_mediaview_time(3725000000LL, text, sizeof text);
  CTUI_TEST_ASSERT(strcmp(text, "1:02:05") == 0, "h:mm:ss");

  int rows = 5;
  int cols = 24;
  CTUI_SCREEN *screen = render(&view, rows, cols);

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
  test_hover(&view, screen);
  ctui_screen_free(screen);
  drawn_begin();
  screen = render(&view, rows, cols);
  CTUI_TEST_ASSERT(drawn_at(screen, 2, 5, 14) &&
                       ctui_test_row_contains(screen, 2, "1:15 ") &&
                       ctui_test_row_contains(screen, 2, " 4:35") &&
                       !ctui_test_row_contains(screen, 2, "━"),
                   "in a look: the progress bar drawn between the times");
  ctui_screen_free(screen);
  drawn_end();

  char cmd[256];
  /* buttons at cols 7, 11, 15 of 24 */
  CTUI_TEST_ASSERT(ctui_wm_mediaview_click(&view, 3, 11, cmd, sizeof cmd) &&
                       strstr(cmd, "\"cmd\":\"media\",\"action\":"
                                   "\"play-pause\"") &&
                       strstr(cmd, "firefox"),
                   "the middle button plays/pauses that player");
  CTUI_TEST_ASSERT(ctui_wm_mediaview_click(&view, 3, 16, cmd, sizeof cmd) &&
                       strstr(cmd, "\"next\""),
                   "the gap beside a button counts");
  CTUI_TEST_ASSERT(!ctui_wm_mediaview_click(&view, 3, 7, cmd, sizeof cmd),
                   "a disabled button isn't clickable");
  CTUI_TEST_ASSERT(!ctui_wm_mediaview_click(&view, 0, 1, cmd, sizeof cmd),
                   "no raise without CanRaise");

  CTUI_TEST_ASSERT(ctui_wm_mediaview_cycle(&view, 1) &&
                       strcmp(ctui_wm_mediaview_shown(&view)->name,
                              "org.mpris.MediaPlayer2.mpv") == 0,
                   "the wheel picks the next player");
  screen = render(&view, rows, cols);
  CTUI_TEST_ASSERT(ctui_test_row_contains(screen, 0, "mpv") &&
                       ctui_test_row_contains(screen, 0, "2/2") &&
                       !ctui_test_row_contains(screen, 2, ":") &&
                       ctui_test_row_contains(screen, 3, "▶"),
                   "no title: its name; no length: no progress; paused: "
                   "play button");
  ctui_screen_free(screen);
  load(&media, 8000, &view);
  CTUI_TEST_ASSERT(strstr(ctui_wm_mediaview_shown(&view)->name, "mpv"),
                   "the pick survives a new snapshot");

  /* --- compact --- */
  free(view.pick);
  view.pick = NULL;
  zen->can_raise = 1;
  load(&media, 8000, &view);
  screen = render(&view, 1, 40);
  CTUI_TEST_ASSERT(
      ctui_test_row_contains(screen, 0, "⏮ ⏸ ⏭ Time – Hans Zimmer"),
      "one row: buttons, title – artist");
  ctui_screen_free(screen);
  CTUI_TEST_ASSERT(ctui_wm_mediaview_click(&view, 0, 7, cmd, sizeof cmd) &&
                       strstr(cmd, "\"raise\""),
                   "clicking the title raises the player");
  drawn_begin();
  screen = render(&view, 1, 40);
  CTUI_TEST_ASSERT(drawn_at(screen, 0, 0, 2) && drawn_at(screen, 0, 3, 2) &&
                       drawn_at(screen, 0, 6, 2) &&
                       ctui_test_row_contains(screen, 0, " Time – Hans Zimmer"),
                   "in a look: three chips, 2 cells each, 1 apart");
  ctui_screen_free(screen);
  CTUI_TEST_ASSERT(ctui_wm_mediaview_click(&view, 0, 4, cmd, sizeof cmd) &&
                       strstr(cmd, "\"play-pause\"") &&
                       ctui_wm_mediaview_click(&view, 0, 10, cmd, sizeof cmd) &&
                       strstr(cmd, "\"raise\""),
                   "... the clicks follow them");
  drawn_end();

  /* --- empty --- */
  ctui_wm_media_remove(&media, zen->name);
  ctui_wm_media_remove(&media, "org.mpris.MediaPlayer2.mpv");
  CTUI_TEST_ASSERT(media.count == 0 &&
                       ctui_wm_media_remove(&media, "nope") == -1,
                   "players go away");
  load(&media, 8000, &view);
  screen = render(&view, 3, 20);
  CTUI_TEST_ASSERT(ctui_test_row_contains(screen, 0, "no media") &&
                       !ctui_wm_mediaview_cycle(&view, 1),
                   "no players: the empty text");
  ctui_screen_free(screen);

  ctui_wm_mediaview_clear(&view);
  free(view.pick);
  ctui_wm_media_free(&media);
  test_bus();

  return ctui_test_summary();
}
