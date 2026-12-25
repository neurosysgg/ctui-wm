/* The volume store (volume.c) without pactl: parsing pactl's JSON (trimmed
 * from a real PipeWire 1.6 session), changes and their queue, the
 * subscribe filter, its JSON; and the volume widget (widgets/volview.c)
 * rendering both layouts and turning mouse actions into commands. The
 * pactl side -- subscribe, the fetch round, changes run in order -- against
 * tools/pactl_fake.py as `pactl` (never the real PipeWire). */
/* strdup(), mkdtemp(), setenv() are POSIX, not C11 */
#define _DEFAULT_SOURCE

#include "services/volume.h"
#include "widgets/volview.h"

#include "ctui.h"
#include "ctui_test.h"

#include "drawn_fixture.h"
#include <limits.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

static const char INFO[] =
    "{\"server_name\":\"PulseAudio (on PipeWire 1.6.8)\","
    "\"default_sink_name\":\"alsa_output.scarlett\","
    "\"default_source_name\":\"alsa_input.scarlett\"}";

#define VOL(left_value, right_value)                                           \
  "\"volume\":{\"front-left\":{\"value\":" #left_value                         \
  ",\"value_percent\":\"x\"},"                                                 \
  "\"front-right\":{\"value\":" #right_value ",\"value_percent\":\"x\"}}"

static const char SINKS[] =
    "[{\"index\":34,\"name\":\"openwave_personal_mix\",\"description\":"
    "\"OpenWave Personal Mix\",\"mute\":false," VOL(
        65536,
        65536) ","
               "\"properties\":{\"media.class\":\"Audio/Sink\"}},"
               "{\"index\":2990,\"name\":\"alsa_output.scarlett\",\"description\":"
               "\"Scarlett 2i2\",\"mute\":false," VOL(
                   29491,
                   30000) ","
                          "\"properties\":{\"device.class\":\"sound\"}}]";

static const char SOURCES[] =
    "[{\"index\":35,\"name\":\"openwave_personal_mix.monitor\","
    "\"description\":\"Monitor of OpenWave Personal Mix\",\"mute\":false," VOL(
        65536,
        65536) ",\"properties\":{\"device.class\":\"monitor\"}},"
               "{\"index\":2991,\"name\":\"alsa_input.scarlett\",\"description\":"
               "\"Scarlett 2i2 In\",\"mute\":true," VOL(
                   19661,
                   19661) ","
                          "\"properties\":{\"device.class\":\"sound\"}}]";

static const char STREAMS[] =
    "[{\"index\":44,\"client\":null,\"sink\":2990,\"mute\":false," VOL(
        65536,
        65536) ",\"properties\":{\"media.name\":\"Audacity Loopback "
               "Sink output\",\"node.virtual\":\"true\"}},"
               "{\"index\":3066,\"client\":\"1154\",\"sink\":2990,\"mute\":"
               "false," VOL(
                   52429,
                   52429) ",\"properties\":{\"application.name\":\"Zen\","
                          "\"media.name\":\"Time \\u2013 YouTube\"}},"
                          "{\"index\":3100,\"client\":\"1200\",\"sink\":34,"
                          "\"mute\":true," VOL(
                              65536,
                              65536) ",\"properties\":{\"application.process."
                                     "binary\":"
                                     "\"pw-cat\",\"media.name\":\"beep.wav\"}},"
                                     "{\"index\":3200,\"client\":\"1154\","
                                     "\"sink\":2990,\"mute\":false," VOL(
                                         65536,
                                         65536) ",\"properties\":{"
                                                "\"application.name\":\"Zen\","
                                                "\"media.name\":\"(null)\"}}]";

static void fill_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  self->w = comp->cols;
  self->h = comp->rows;
}

static int changes;
static void count_change(CTUI_WM_VOLUME *volume, void *userdata) {
  (void)volume;
  (void)userdata;
  changes++;
}

static void load(const CTUI_WM_VOLUME *volume, CTUI_WM_VOLVIEW *view) {
  CTUI_BUF buf = {0};
  ctui_wm_volume_json(volume, &buf);
  char err[128] = "";
  CTUI_JSON *msg = ctui_json_parse(buf.s, err, sizeof err);

  CTUI_TEST_ASSERT(msg && !strchr(buf.s, '\n'),
                   "volume JSON parses and is one line");
  CTUI_TEST_ASSERT(ctui_wm_volview_load(view, msg),
                   "widget takes the snapshot");
  ctui_json_free(msg);
  free(buf.s);
}

/* renders `view` into a fresh rows x cols screen (and so lays out its hits) */
static CTUI_SCREEN *render(CTUI_WM_VOLVIEW *view, int rows, int cols) {
  CTUI_SCREEN *screen = ctui_screen_create(rows, cols);
  CTUI_WIDGET widget =
      ctui_widget_make(0, 0, 0, 0, view, ctui_wm_volview_render, fill_layout);
  CTUI_WIDGET *widgets[] = {&widget};
  CTUI_APP app;
  ctui_app_init(&app, widgets, 1, rows, cols);
  ctui_app_render(&app, screen);
  ctui_app_free(&app);

  return screen;
}

/* --- the pactl side against tools/pactl_fake.py --- */

static char g_pa_dir[] = "/tmp/ctui-wm-pactl-XXXXXX";

static long pa_now(void) {
  struct timespec now;
  clock_gettime(CLOCK_MONOTONIC, &now);
  return (long)now.tv_sec * 1000 + now.tv_nsec / 1000000;
}

/* the children's pipes and timers served for up to ms, until cond */
static int pa_until(CTUI_WM_VOLUME *volume, int (*cond)(CTUI_WM_VOLUME *),
                    int ms) {
  for (long end = pa_now() + ms;;) {
    if (cond && cond(volume)) {
      return 1;
    }

    long now = pa_now();
    if (now >= end) {
      return 0;
    }

    struct pollfd pfds[4];
    int count = ctui_wm_volume_prepare(volume, pfds, 4);
    long next = ctui_wm_volume_next_ms(volume, now);
    int wait = next >= 0 && next < 20 ? (int)next : 20;

    if (poll(pfds, (nfds_t)count, wait) > 0) {
      ctui_wm_volume_dispatch(volume, pfds, count, pa_now());
    }

    ctui_wm_volume_tick(volume, pa_now());
  }
}

static int pa_loaded(CTUI_WM_VOLUME *volume) { return volume->loaded; }

static int pa_idle(CTUI_WM_VOLUME *volume) {
  return !volume->queued && volume->act_fd < 0 && volume->fetch_fd < 0 &&
         !volume->fetch_at_ms;
}

static const char *pa_log(void) {
  static char buf[4096];
  char path[64];

  snprintf(path, sizeof path, "%s/state.log", g_pa_dir);
  buf[0] = '\0';
  FILE *file = fopen(path, "r");

  if (file) {
    size_t got = fread(buf, 1, sizeof buf - 1, file);
    buf[got] = '\0';
    fclose(file);
  }

  return buf;
}

static int g_percent;
static int speakers_at(CTUI_WM_VOLUME *volume) {
  CTUI_WM_AUDIO *audio =
      ctui_wm_volume_find(volume, "sink", "alsa_output.speakers");
  return audio && audio->percent == g_percent && pa_idle(volume);
}

static void test_pactl(void) {
  if (!mkdtemp(g_pa_dir)) {
    return;
  }

  char cmd[8192];
  char path[64];
  char cwd[4096];

  if (!getcwd(cwd, sizeof cwd)) {
    return;
  }

  snprintf(cmd, sizeof cmd, "ln -s '%s/tools/pactl_fake.py' '%s/pactl'", cwd,
           g_pa_dir);
  snprintf(path, sizeof path, "%s/state", g_pa_dir);
  const char *old = getenv("PATH");
  char *was = strdup(old ? old : "/usr/bin:/bin");
  char newpath[8192];

  snprintf(newpath, sizeof newpath, "%s:%s", g_pa_dir, was);
  setenv("PATH", newpath, 1);
  setenv("PACTL_FAKE_STATE", path, 1);
  /* never the real one: the fake must be the pactl found */
  snprintf(cmd + strlen(cmd), sizeof cmd - strlen(cmd),
           " && [ \"$(command -v pactl)\" = '%s/pactl' ] && pactl -f json "
           "info >/dev/null",
           g_pa_dir);

  if (system(cmd) != 0) {
    printf("  -- the fake pactl isn't the one found: skipped\n");
    setenv("PATH", was, 1);
    free(was);

    return;
  }

  CTUI_WM_VOLUME volume;
  ctui_wm_volume_init(&volume);
  CTUI_TEST_ASSERT(ctui_wm_volume_start(&volume) == 0 &&
                       pa_until(&volume, pa_loaded, 5000),
                   "subscribed, the first round read");
  CTUI_WM_AUDIO *spk =
      ctui_wm_volume_find(&volume, "sink", "alsa_output.speakers");

  CTUI_TEST_ASSERT(
      spk && spk->is_default && spk->percent == 50 &&
          ctui_wm_volume_find(&volume, "stream", "50") &&
          ctui_wm_volume_find(&volume, "source", "alsa_input.mic") &&
          !ctui_wm_volume_find(&volume, "source",
                               "alsa_output.speakers.monitor"),
      "the sinks, the mic (not the monitor), the stream");

  /* a wheel: three steps, the store ahead of them, the queued ones
   * collapsed into the latest */
  for (int i = 0; i < 3; i++) {
    ctui_wm_volume_command(&volume, "step", "sink", "alsa_output.speakers", 5,
                           0);
  }

  g_percent = 65;
  CTUI_TEST_ASSERT(pa_until(&volume, speakers_at, 5000),
                   "stepped to 65 %%, still 65 once the fetch is back");
  CTUI_TEST_ASSERT(strstr(pa_log(), "set-sink-volume alsa_output.speakers "
                                    "65%\n") &&
                       !strstr(pa_log(), "60%"),
                   "the queued steps collapsed into one pactl run (%s)",
                   pa_log());
  ctui_wm_volume_command(&volume, "mute", "source", "alsa_input.mic", 0, 0);
  ctui_wm_volume_command(&volume, "default", "sink", "alsa_output.headset", 0,
                         0);
  pa_until(&volume, pa_idle, 5000);
  CTUI_WM_AUDIO *mic = ctui_wm_volume_find(&volume, "source", "alsa_input.mic");
  CTUI_WM_AUDIO *headset =
      ctui_wm_volume_find(&volume, "sink", "alsa_output.headset");

  CTUI_TEST_ASSERT(mic && mic->mute && headset && headset->is_default &&
                       strstr(pa_log(), "set-source-mute alsa_input.mic 1") &&
                       strstr(pa_log(), "set-default-sink alsa_output.headset"),
                   "muted, a new default");

  /* someone else changes it: subscribe says so, a fetch reads it */
  if (system("pactl set-sink-volume 40 20%") != 0) {
    printf("  -- pactl set-sink-volume failed\n");
  }

  g_percent = 20;
  CTUI_TEST_ASSERT(pa_until(&volume, speakers_at, 5000),
                   "changed elsewhere: followed");
  ctui_wm_volume_free(&volume);
  setenv("PATH", was, 1);
  free(was);
  unsetenv("PACTL_FAKE_STATE");
  snprintf(cmd, sizeof cmd, "rm -rf '%s'", g_pa_dir);

  if (system(cmd) != 0) {
    printf("  -- couldn't remove %s\n", g_pa_dir);
  }
}

int main(void) {
  ctui_log_init(E_ALL);

  /* --- the store --- */
  CTUI_WM_VOLUME volume;
  ctui_wm_volume_init(&volume);
  volume.changed = count_change;
  CTUI_TEST_ASSERT(ctui_wm_volume_parse(&volume, INFO, SINKS, SOURCES, "") ==
                           -1 &&
                       !volume.loaded && volume.count == 0,
                   "a missing document leaves the store alone");
  CTUI_TEST_ASSERT(
      ctui_wm_volume_parse(&volume, INFO, SINKS, SOURCES, STREAMS) == 0 &&
          volume.loaded,
      "a pactl round parses");
  CTUI_TEST_ASSERT(volume.count == 6,
                   "2 sinks, 1 source (no monitor), 3 streams "
                   "(no loopback)");
  CTUI_WM_AUDIO *out =
      ctui_wm_volume_find(&volume, "sink", "alsa_output.scarlett");
  CTUI_TEST_ASSERT(out && out->is_default && out->percent == 46 &&
                       strcmp(out->label, "Scarlett 2i2") == 0,
                   "the default sink: loudest channel in percent, description");
  CTUI_WM_AUDIO *in =
      ctui_wm_volume_find(&volume, "source", "alsa_input.scarlett");

  CTUI_TEST_ASSERT(in && in->is_default && in->mute && in->percent == 30,
                   "the default source, muted");
  CTUI_TEST_ASSERT(
      !ctui_wm_volume_find(&volume, "source", "openwave_personal_mix.monitor"),
      "monitors aren't inputs");
  CTUI_WM_AUDIO *zen = ctui_wm_volume_find(&volume, "stream", "3066");

  CTUI_TEST_ASSERT(zen && strcmp(zen->label, "Zen") == 0 &&
                       strcmp(zen->detail, "Time – YouTube") == 0 &&
                       zen->percent == 80 && zen->sink == 2990,
                   "a stream: application, media name, its sink");
  if (!out || !in || !zen) {
    ctui_wm_volume_free(&volume);
    return ctui_test_summary();
  }

  CTUI_WM_AUDIO *cat = ctui_wm_volume_find(&volume, "stream", "3100");
  CTUI_TEST_ASSERT(cat && strcmp(cat->label, "pw-cat") == 0,
                   "no application.name: the binary");
  CTUI_WM_AUDIO *unnamed = ctui_wm_volume_find(&volume, "stream", "3200");

  CTUI_TEST_ASSERT(unnamed && strcmp(unnamed->detail, "") == 0,
                   "a media name of \"(null)\" (Zen's) is no media name");
  CTUI_TEST_ASSERT(!ctui_wm_volume_find(&volume, "stream", "44") &&
                       !ctui_wm_volume_find(&volume, "stream", "") &&
                       !ctui_wm_volume_find(&volume, "speaker", "3066"),
                   "no client, no key, no such kind: nothing");

  CTUI_BUF buf = {0};
  ctui_wm_volume_json(&volume, &buf);
  CTUI_TEST_ASSERT(
      strncmp(buf.s, "{\"volume\":{\"loaded\":true,\"sinks\":[{", 35) == 0 &&
          strstr(buf.s, "\"default\":true,\"name\":\"alsa_output."
                        "scarlett\",\"label\":\"Scarlett 2i2\","
                        "\"percent\":46,\"mute\":false}") &&
          strstr(buf.s, "\"index\":3066,\"sink\":2990"),
      "JSON: devices by name, streams by index");
  free(buf.s);

  /* --- changes --- */
  changes = 0;
  CTUI_TEST_ASSERT(ctui_wm_volume_command(&volume, "step", "sink",
                                          "alsa_output.scarlett", 5,
                                          100) == 0 &&
                       out->percent == 50 && changes == 1,
                   "a step snaps to its multiples (46 + 5 -> 50), at once");
  ctui_wm_volume_command(&volume, "step", "sink", "alsa_output.scarlett", 5,
                         100);
  CTUI_TEST_ASSERT(
      out->percent == 55 && volume.queued == 1 &&
          strcmp(volume.queue[0][1], "set-sink-volume") == 0 &&
          strcmp(volume.queue[0][2], "alsa_output.scarlett") == 0 &&
          strcmp(volume.queue[0][3], "35433") == 0 &&
          strcmp(volume.queue[0][4], "36045") == 0 && !volume.queue[0][5],
      "a second step builds on the first; one queued run");
  CTUI_TEST_ASSERT(out->channels == 2 && out->vol[1] == 36045 &&
                       out->vol[0] == 35433,
                   "the loudest channel goes to 55%%, the other keeps its "
                   "share: the balance stays");
  ctui_wm_volume_command(&volume, "mute", "stream", "3066", 0, 0);
  ctui_wm_volume_command(&volume, "set", "stream", "3066", 120, 130);
  CTUI_TEST_ASSERT(zen->mute && zen->percent == 120 && volume.queued == 3 &&
                       strcmp(volume.queue[1][1], "set-sink-input-mute") == 0 &&
                       strcmp(volume.queue[1][2], "3066") == 0 &&
                       strcmp(volume.queue[1][3], "1") == 0 &&
                       strcmp(volume.queue[2][3], "120%") == 0,
                   "streams by index");
  ctui_wm_volume_command(&volume, "set", "stream", "3066", 120, 100);
  CTUI_TEST_ASSERT(zen->percent == 100 &&
                       strcmp(volume.queue[2][3], "100%") == 0,
                   "set is capped by max too");
  ctui_wm_volume_command(&volume, "set", "stream", "3066", 1000, 0);
  CTUI_TEST_ASSERT(zen->percent == CTUI_WM_VOLUME_LIMIT,
                   "no max, or a huge one: never past %d%%",
                   CTUI_WM_VOLUME_LIMIT);
  ctui_wm_volume_command(&volume, "step", "stream", "3066", INT_MIN, 1000);
  CTUI_TEST_ASSERT(zen->percent == 0, "a step of INT_MIN: silence, no UB");
  ctui_wm_volume_command(&volume, "set", "stream", "3066", 120, 130);
  ctui_wm_volume_command(&volume, "mute", "stream", "3066", 0, 0);
  CTUI_TEST_ASSERT(!zen->mute && volume.queued == 3 &&
                       strcmp(volume.queue[1][3], "0") == 0,
                   "muting twice replaces the queued run in place");
  ctui_wm_volume_command(&volume, "step", "sink", "alsa_output.scarlett", 50,
                         100);
  ctui_wm_volume_command(&volume, "step", "source", "alsa_input.scarlett", -40,
                         100);
  CTUI_TEST_ASSERT(out->percent == 100 && in->percent == 0,
                   "steps stop at max and at 0");
  CTUI_WM_AUDIO *mix =
      ctui_wm_volume_find(&volume, "sink", "openwave_personal_mix");
  ctui_wm_volume_command(&volume, "set", "sink", "openwave_personal_mix", 40,
                         100);
  char **last = volume.queue[volume.queued - 1];

  CTUI_TEST_ASSERT(mix->percent == 40 && strcmp(last[3], "40%") == 0 &&
                       !last[4] && mix->vol[0] == 26214 && mix->vol[1] == 26214,
                   "channels alike: one value in %%, as before");
  ctui_wm_volume_command(&volume, "default", "sink", "openwave_personal_mix", 0,
                         0);
  CTUI_TEST_ASSERT(
      !out->is_default &&
          ctui_wm_volume_find(&volume, "sink", "openwave_personal_mix")
              ->is_default &&
          in->is_default && volume.queued == 6 &&
          strcmp(volume.queue[5][1], "set-default-sink") == 0 &&
          !volume.queue[5][3],
      "a new default sink; the source's default stays");
  CTUI_TEST_ASSERT(
      ctui_wm_volume_command(&volume, "default", "stream", "3066", 0, 0) ==
              -1 &&
          ctui_wm_volume_command(&volume, "louder", "sink",
                                 "alsa_output.scarlett", 0, 0) == -1 &&
          ctui_wm_volume_command(&volume, "mute", "sink", "gone", 0, 0) == -1,
      "no default stream, no such action or device");
  unsigned gen = volume.action_gen;

  CTUI_TEST_ASSERT(gen == 13, "every change counts toward the refetch check");

  /* --- pactl subscribe lines --- */
  CTUI_TEST_ASSERT(
      ctui_wm_volume_event_matters("Event 'change' on sink #34") &&
          ctui_wm_volume_event_matters("Event 'new' on sink-input #3066") &&
          ctui_wm_volume_event_matters("Event 'change' on server #-1") &&
          ctui_wm_volume_event_matters("Event 'remove' on source #2991"),
      "device, stream and server events refetch");
  CTUI_TEST_ASSERT(
      !ctui_wm_volume_event_matters("Event 'new' on client #3083") &&
          !ctui_wm_volume_event_matters(
              "Event 'change' on source-output #40") &&
          !ctui_wm_volume_event_matters("garbage"),
      "clients (our own pactl runs), recordings don't");

  /* --- the widget, full layout --- */
  ctui_wm_volume_parse(&volume, INFO, SINKS, SOURCES, STREAMS);
  CTUI_WM_VOLVIEW view = ctui_wm_volview_make();
  load(&volume, &view);
  int rows = 7;
  int cols = 30;
  CTUI_SCREEN *screen = render(&view, rows, cols);

  CTUI_TEST_ASSERT(ctui_test_row_contains(screen, 0, "Scarlett 2i2") &&
                       ctui_test_row_contains(screen, 1, "🔊 ━━━━━━━━━━──") &&
                       ctui_test_row_contains(screen, 1, "─  46%"),
                   "output: name, then glyph, bar, level in a 4-wide field");
  CTUI_TEST_ASSERT(ctui_test_row_contains(screen, 2, "Scarlett 2i2 In") &&
                       ctui_test_row_contains(screen, 3, "🎤 ━━━━━━━───") &&
                       ctui_test_row_contains(screen, 3, " mute"),
                   "input: muted, so a dimmed bar and \"mute\"");
  CTUI_TEST_ASSERT(ctui_test_row_contains(screen, 4, "Zen · Time – YouTube") &&
                       ctui_test_row_contains(screen, 5, "♪ ") &&
                       ctui_test_row_contains(screen, 5, "80%") &&
                       !ctui_test_row_contains(screen, 6, "pw-cat"),
                   "streams while two rows fit");
  ctui_screen_free(screen);
  drawn_begin();
  screen = render(&view, rows, cols);
  CTUI_TEST_ASSERT(
      drawn_at(screen, 1, 0, 2) && drawn_at(screen, 1, 3, 22) &&
          drawn_at(screen, 3, 0, 2) && drawn_at(screen, 3, 3, 22) &&
          drawn_at(screen, 5, 0, 2) && drawn_at(screen, 5, 3, 22) &&
          ctui_test_row_contains(screen, 1, "46%") &&
          ctui_test_row_contains(screen, 3, "mute") &&
          !ctui_test_row_contains(screen, 1, "━") &&
          drawn_cells(screen, 0) == 0,
      "in a look: speaker, mic, note and sliders drawn, the "
      "names and levels text");
  ctui_screen_free(screen);
  drawn_end();

  char cmd[512];
  CTUI_TEST_ASSERT(ctui_wm_volview_mouse(&view, 0, 20, 0, 1, cmd, sizeof cmd) &&
                       strstr(cmd, "\"action\":\"step\",\"kind\":\"sink\","
                                   "\"value\":5,\"max\":100,\"key\":"
                                   "\"alsa_output.scarlett\""),
                   "the wheel anywhere on an entry steps it");
  CTUI_TEST_ASSERT(
      ctui_wm_volview_mouse(&view, 5, 10, 0, -1, cmd, sizeof cmd) &&
          strstr(cmd, "\"value\":-5") && strstr(cmd, "\"kind\":\"stream\"") &&
          strstr(cmd, "\"key\":\"3066\""),
      "down steps down; streams by index");
  CTUI_TEST_ASSERT(ctui_wm_volview_mouse(&view, 1, 0, 0, 0, cmd, sizeof cmd) &&
                       strstr(cmd, "\"action\":\"mute\""),
                   "a click on the glyph mutes");
  CTUI_TEST_ASSERT(ctui_wm_volview_mouse(&view, 3, 29, 1, 0, cmd, sizeof cmd) &&
                       strstr(cmd, "\"action\":\"mute\",\"kind\":\"source\""),
                   "a middle click anywhere mutes");
  /* the bar: cols 3..24 (30 - 3 - 4 - 1 = 22 cells) */
  CTUI_TEST_ASSERT(ctui_wm_volview_mouse(&view, 1, 3, 0, 0, cmd, sizeof cmd) &&
                       strstr(cmd, "\"action\":\"set\"") &&
                       strstr(cmd, "\"value\":0,"),
                   "the bar's first cell sets 0");
  CTUI_TEST_ASSERT(ctui_wm_volview_mouse(&view, 1, 24, 0, 0, cmd, sizeof cmd) &&
                       strstr(cmd, "\"value\":100,"),
                   "... its last one max");
  /* a drag on the output's bar (cols 3..24, 22 cells) */
  ctui_wm_volview_drag(&view, CTUI_MOUSE_PRESS, 1, 3, cmd, sizeof cmd);
  CTUI_TEST_ASSERT(
      ctui_wm_volview_drag(&view, CTUI_MOUSE_MOTION, 0, 14, cmd, sizeof cmd) &&
          strstr(cmd, "\"action\":\"set\",\"kind\":\"sink\","
                      "\"value\":52,") &&
          strstr(cmd, "\"key\":\"alsa_output.scarlett\""),
      "a drag sets the level under the pointer, off the row "
      "too (%s)",
      cmd);
  CTUI_TEST_ASSERT(
      ctui_wm_volview_drag(&view, CTUI_MOUSE_MOTION, 1, 99, cmd, sizeof cmd) &&
          strstr(cmd, "\"value\":100,") &&
          !ctui_wm_volview_drag(&view, CTUI_MOUSE_MOTION, 1, 40, cmd,
                                sizeof cmd),
      "clamped to the bar's end, sent once");
  ctui_wm_volview_drag(&view, CTUI_MOUSE_RELEASE, 1, 40, cmd, sizeof cmd);
  CTUI_TEST_ASSERT(
      !ctui_wm_volview_drag(&view, CTUI_MOUSE_MOTION, 1, 5, cmd, sizeof cmd),
      "released: nothing");
  CTUI_TEST_ASSERT(ctui_wm_volview_mouse(&view, 0, 2, 0, 0, cmd, sizeof cmd) &&
                       strstr(cmd, "\"action\":\"default\"") &&
                       strstr(cmd, "\"key\":\"openwave_personal_mix\""),
                   "a click on the output's name switches to the next sink");
  view.zone = "DP-1/widgets";
  view.x = 4;
  view.y = 10;
  view.cols = 80;
  view.lines = 40;
  CTUI_TEST_ASSERT(ctui_wm_volview_mouse(&view, 0, 2, 0, 0, cmd, sizeof cmd) &&
                       strstr(cmd, "\"action\":\"menu\",\"kind\":\"sink\","
                                   "\"zone\":\"DP-1/widgets\",\"col\":4,"
                                   "\"row\":10,\"cols\":80,\"rows\":40"),
                   "in a zone: the device list instead, opened under the "
                   "name (%s)",
                   cmd);
  view.zone = NULL;
  CTUI_TEST_ASSERT(
      !ctui_wm_volview_mouse(&view, 2, 2, 0, 0, cmd, sizeof cmd) &&
          !ctui_wm_volview_mouse(&view, 0, 25, 0, 0, cmd, sizeof cmd) &&
          !ctui_wm_volview_mouse(&view, 4, 1, 2, 0, cmd, sizeof cmd),
      "one input to switch to: no cycling; past the name, a "
      "right click: nothing");

  /* --- compact and options --- */
  screen = render(&view, 1, 30);
  CTUI_TEST_ASSERT(ctui_test_row_contains(screen, 0, "🔊 46%  🎤 mute") &&
                       !ctui_test_row_contains(screen, 0, "80"),
                   "one row: the devices, no streams");
  ctui_screen_free(screen);
  drawn_begin();
  screen = render(&view, 1, 30);
  CTUI_TEST_ASSERT(drawn_at(screen, 0, 0, 2) && drawn_at(screen, 0, 8, 2) &&
                       drawn_cells(screen, 0) == 4 &&
                       ctui_test_row_contains(screen, 0, "46%") &&
                       ctui_test_row_contains(screen, 0, "mute") &&
                       !ctui_test_row_contains(screen, 0, "🔊"),
                   "in a look: speaker and mic drawn where their glyphs were");
  ctui_screen_free(screen);
  drawn_end();
  CTUI_TEST_ASSERT(ctui_wm_volview_mouse(&view, 0, 8, 0, -1, cmd, sizeof cmd) &&
                       strstr(cmd, "\"kind\":\"source\""),
                   "... each its own wheel target");
  view.show[0] = "streams";
  view.show_count = 1;
  view.max = 1000;
  screen = render(&view, 4, 30);
  CTUI_TEST_ASSERT(ctui_test_row_contains(screen, 0, "Zen") &&
                       ctui_test_row_contains(screen, 1, "─   80%") &&
                       ctui_test_row_contains(screen, 2, "pw-cat · beep.wav") &&
                       ctui_test_row_contains(screen, 3, " mute"),
                   "\"show\" picks the rows; a wider max widens the level");
  ctui_screen_free(screen);

  volume.loaded = 0;
  load(&volume, &view);
  screen = render(&view, 2, 20);
  CTUI_TEST_ASSERT(ctui_test_row_contains(screen, 0, "no audio"),
                   "no server: the empty text");
  ctui_screen_free(screen);

  ctui_wm_volview_clear(&view);
  ctui_wm_volume_free(&volume);
  test_pactl();

  return ctui_test_summary();
}
