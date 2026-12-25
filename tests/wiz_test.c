/* The wiz plugin without real bulbs: its store and messages (wiz.c), a
 * round trip over loopback against a fake bulb (a UDP socket in this
 * process), the popup widget (wizview.c), and the light rows in the
 * battery widget (widgets/batview.c). */
/* strdup() is POSIX, not C11 */
#define _DEFAULT_SOURCE

#include "widgets/batview.h"
#include "wiz.h"
#include "wizview.h"

#include "ctui.h"
#include "ctui_test.h"

#include <arpa/inet.h>
#include <netinet/in.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

static CTUI_JSON *parse(const char *text) {
  char err[128] = "";
  return ctui_json_parse(text, err, sizeof err);
}

static int init_with(CTUI_WM_WIZ *wiz, const char *json) {
  char err[256] = "";
  CTUI_JSON *section = parse(json);
  int rc = ctui_wm_wiz_init(wiz, section, err, sizeof err);

  ctui_json_free(section);
  return rc;
}

static const char PILOT[] =
    "{\"method\":\"getPilot\",\"env\":\"pro\",\"result\":{\"mac\":"
    "\"a8bb50aabbcc\",\"rssi\":-60,\"state\":true,\"sceneId\":0,"
    "\"temp\":2700,\"dimming\":80}}";

static void test_store(void) {
  CTUI_WM_WIZ wiz;
  CTUI_TEST_ASSERT(init_with(&wiz, "{}") == 0 && wiz.discover_count == 1 &&
                       strcmp(wiz.discover[0], "255.255.255.255") == 0 &&
                       wiz.poll_ms == 10000 && wiz.port == CTUI_WM_WIZ_PORT,
                   "defaults: the broadcast, a 10 s poll, port 38899");
  ctui_wm_wiz_free(&wiz);
  CTUI_TEST_ASSERT(init_with(&wiz, "{\"hosts\":[\"nope\"]}") == -1 &&
                       init_with(&wiz, "{\"poll\":0.5}") == -1 &&
                       init_with(&wiz, "{\"temp\":[6500,2200]}") == -1 &&
                       init_with(&wiz, "{\"names\":[]}") == -1,
                   "bad hosts, poll, temp and names are refused");

  CTUI_TEST_ASSERT(
      init_with(&wiz, "{\"hosts\":[\"192.168.3.20\"],\"discover\":"
                      "\"192.168.3.255\",\"names\":{\"a8bb50aabbcc\":\"Desk\","
                      "\"192.168.3.21\":\"Shelf\"}}") == 0 &&
          wiz.host_count == 1 && wiz.discover_count == 1 &&
          strcmp(wiz.discover[0], "192.168.3.255") == 0,
      "hosts, one discover address as a string, names");
  CTUI_TEST_ASSERT(
      ctui_wm_wiz_reply(&wiz, "192.168.3.20", PILOT) == 1 && wiz.count == 1 &&
          strcmp(wiz.lights[0].label, "Desk") == 0 && wiz.lights[0].on &&
          wiz.lights[0].dimming == 80 && wiz.lights[0].temp == 2700 &&
          strcmp(wiz.lights[0].host, "192.168.3.20") == 0,
      "a getPilot reply adds the light, named by its MAC");
  CTUI_TEST_ASSERT(ctui_wm_wiz_reply(&wiz, "192.168.3.20", PILOT) == 0,
                   "the same state again changes nothing");
  CTUI_TEST_ASSERT(
      ctui_wm_wiz_reply(&wiz, "192.168.3.21",
                        "{\"method\":\"getPilot\",\"result\":{\"mac\":"
                        "\"a8bb50001234\",\"state\":false,\"dimming\":40,"
                        "\"r\":255,\"g\":0,\"b\":64}}") == 1 &&
          wiz.count == 2 && strcmp(wiz.lights[1].label, "Shelf") == 0 &&
          !wiz.lights[1].on && wiz.lights[1].temp == 0 && wiz.lights[1].b == 64,
      "a second one, named by its IP, showing a colour");
  CTUI_TEST_ASSERT(
      ctui_wm_wiz_reply(&wiz, "192.168.3.9",
                        "{\"method\":\"getPilot\",\"result\":{\"mac\":"
                        "\"a8bb50ffee99\",\"state\":true,\"dimming\":50,"
                        "\"sceneId\":5}}") == 1 &&
          strcmp(wiz.lights[2].label, "WiZ ee99") == 0 &&
          wiz.lights[2].scene == 5,
      "an unnamed one is \"WiZ\" + the MAC's end");
  CTUI_TEST_ASSERT(ctui_wm_wiz_reply(&wiz, "192.168.3.20",
                                     "{\"method\":\"setPilot\",\"result\":"
                                     "{\"success\":true}}") == 0 &&
                       ctui_wm_wiz_reply(&wiz, "192.168.3.20", "garbage") ==
                           0 &&
                       wiz.count == 3,
                   "setPilot replies and garbage are ignored");
  CTUI_TEST_ASSERT(
      ctui_wm_wiz_reply(&wiz, "192.168.3.30",
                        "{\"method\":\"getPilot\",\"result\":{\"mac\":"
                        "\"a\\\",\\\"on\\\":1\",\"state\":true}}") == 0 &&
          ctui_wm_wiz_reply(&wiz, "192.168.3.30",
                            "{\"method\":\"getPilot\",\"result\":{\"mac\":"
                            "\"a8bb50\\u00e9bcc\",\"state\":true}}") == 0 &&
          wiz.count == 3,
      "a MAC that isn't 12 hex digits is refused (it'd go into the hub's "
      "JSON as it came)");
  unsigned char lo[3];
  unsigned char cold[3];
  unsigned char hot[3];
  unsigned char top[3];

  ctui_wm_wiz_kelvin_rgb(-60, lo);
  ctui_wm_wiz_kelvin_rgb(1000, cold);
  ctui_wm_wiz_kelvin_rgb(2000000000, hot);
  ctui_wm_wiz_kelvin_rgb(40000, top);
  CTUI_TEST_ASSERT(!memcmp(lo, cold, 3) && !memcmp(hot, top, 3),
                   "a temperature out of range is the range's end (no NaN "
                   "from log())");

  CTUI_BUF buf = {0};
  int total = 0;

  ctui_wm_wiz_displays(&wiz, &buf, &total);
  CTUI_TEST_ASSERT(
      total == 3 && buf.s[0] == '{' &&
          strstr(buf.s, "\"name\":\"wiz:a8bb50aabbcc\",\"label\":\"Desk\","
                        "\"percent\":80,\"kind\":\"light\",\"on\":true,"
                        "\"online\":true") &&
          strstr(buf.s, "\"rgb\":\"#443") == NULL &&
          strstr(buf.s, "\"scene\":\"Fireplace\""),
      "the rows: id, label, level, state, a scene by name");
  free(buf.s);
  char rgb[8];

  ctui_wm_wiz_rgb(&wiz.lights[1], rgb);
  CTUI_TEST_ASSERT(strcmp(rgb, "#444444") == 0, "off: grey");
  wiz.lights[1].on = 1;
  ctui_wm_wiz_rgb(&wiz.lights[1], rgb);
  CTUI_TEST_ASSERT(strcmp(rgb, "#ff0040") == 0, "on: its colour");
  ctui_wm_wiz_rgb(&wiz.lights[0], rgb);
  CTUI_TEST_ASSERT(rgb[1] == 'f' && rgb[2] == 'f' && strcmp(rgb + 5, "ff"),
                   "a warm white: full red, less blue");

  /* commands */
  char out[512];
  const char *host = NULL;
  CTUI_JSON *member = parse("{\"cmd\":\"battery\",\"action\":\"brightness\","
                            "\"display\":\"wiz:a8bb50aabbcc\",\"value\":55}");

  CTUI_TEST_ASSERT(ctui_wm_wiz_command(&wiz, member, &host, out, sizeof out) &&
                       strcmp(host, "192.168.3.20") == 0 &&
                       strcmp(out, "{\"id\":1,\"method\":\"setPilot\","
                                   "\"params\":{\"state\":true,"
                                   "\"dimming\":55}}") == 0 &&
                       wiz.lights[0].dimming == 55,
                   "a brightness row's value: setPilot, applied at once");
  ctui_json_free(member);
  member = parse("{\"cmd\":\"battery\",\"action\":\"brightness\","
                 "\"display\":\"wiz:a8bb50aabbcc\",\"delta\":-60}");
  CTUI_TEST_ASSERT(ctui_wm_wiz_command(&wiz, member, &host, out, sizeof out) &&
                       strstr(out, "{\"state\":false}") && !wiz.lights[0].on,
                   "down to 0: off");
  ctui_json_free(member);
  member = parse("{\"cmd\":\"battery\",\"action\":\"brightness\","
                 "\"display\":\"wiz:a8bb50aabbcc\",\"delta\":5}");
  CTUI_TEST_ASSERT(ctui_wm_wiz_command(&wiz, member, &host, out, sizeof out) &&
                       strstr(out, "\"state\":true,\"dimming\":10") &&
                       wiz.lights[0].on,
                   "a step up from off: on at the bulbs' floor");
  ctui_json_free(member);
  member = parse("{\"cmd\":\"lights\",\"action\":\"toggle\","
                 "\"id\":\"wiz:a8bb50aabbcc\"}");
  CTUI_TEST_ASSERT(ctui_wm_wiz_command(&wiz, member, &host, out, sizeof out) &&
                       strstr(out, "{\"state\":false}"),
                   "toggle");
  ctui_json_free(member);
  member = parse(
      "{\"cmd\":\"lights\",\"action\":\"set\",\"id\":\"wiz:a8bb50aabbcc\","
      "\"temp\":9000}");
  CTUI_TEST_ASSERT(ctui_wm_wiz_command(&wiz, member, &host, out, sizeof out) &&
                       strstr(out, "\"state\":true,\"temp\":6500") &&
                       wiz.lights[0].temp == 6500,
                   "a white, clamped to what the bulbs take");
  ctui_json_free(member);
  member = parse(
      "{\"cmd\":\"lights\",\"action\":\"set\",\"id\":\"wiz:a8bb50aabbcc\","
      "\"rgb\":\"#00ff80\",\"dimming\":3}");
  CTUI_TEST_ASSERT(ctui_wm_wiz_command(&wiz, member, &host, out, sizeof out) &&
                       strstr(out, "\"dimming\":10,\"r\":0,\"g\":255,"
                                   "\"b\":128") &&
                       wiz.lights[0].temp == 0,
                   "a colour (and a level, floored at 10)");
  ctui_json_free(member);
  member = parse(
      "{\"cmd\":\"lights\",\"action\":\"set\",\"id\":\"wiz:a8bb50aabbcc\","
      "\"scene\":6}");
  CTUI_TEST_ASSERT(ctui_wm_wiz_command(&wiz, member, &host, out, sizeof out) &&
                       strstr(out, "\"sceneId\":6") && wiz.lights[0].scene == 6,
                   "a scene");
  ctui_json_free(member);
  member = parse("{\"cmd\":\"battery\",\"action\":\"brightness\","
                 "\"display\":\"DP-1\",\"value\":5}");
  CTUI_JSON *other_msg = parse("{\"cmd\":\"lights\",\"action\":\"toggle\","
                               "\"id\":\"wiz:000000000000\"}");

  CTUI_TEST_ASSERT(
      !ctui_wm_wiz_command(&wiz, member, &host, out, sizeof out) &&
          !ctui_wm_wiz_command(&wiz, other_msg, &host, out, sizeof out),
      "a monitor's row and an unknown light aren't ours");
  ctui_json_free(member);
  ctui_json_free(other_msg);
  ctui_wm_wiz_free(&wiz);
}

/* the store against a fake bulb on loopback: discovery by "hosts",
 * polling, going offline, commands */
static void test_socket(void) {
  int bulb = socket(AF_INET, SOCK_DGRAM, 0);
  struct sockaddr_in addr = {.sin_family = AF_INET};
  inet_pton(AF_INET, "127.0.0.1", &addr.sin_addr);
  socklen_t len = sizeof addr;

  if (bulb < 0 || bind(bulb, (struct sockaddr *)&addr, sizeof addr) != 0 ||
      getsockname(bulb, (struct sockaddr *)&addr, &len) != 0) {
    CTUI_TEST_ASSERT(0, "a loopback socket for the fake bulb");
    return;
  }

  char json[256];
  snprintf(json, sizeof json,
           "{\"hosts\":[\"127.0.0.1\"],\"discover\":[],\"port\":%d,"
           "\"poll\":1}",
           ntohs(addr.sin_port));
  CTUI_WM_WIZ wiz;
  CTUI_TEST_ASSERT(init_with(&wiz, json) == 0 && ctui_wm_wiz_open(&wiz, 0) == 0,
                   "the socket opens");

  char buf[1024];
  struct sockaddr_in from;
  socklen_t flen = sizeof from;
  struct pollfd poll_fd = {.fd = bulb, .events = POLLIN};
  ssize_t got = poll(&poll_fd, 1, 1000) > 0
                    ? recvfrom(bulb, buf, sizeof buf - 1, 0,
                               (struct sockaddr *)&from, &flen)
                    : -1;

  buf[got > 0 ? got : 0] = '\0';
  CTUI_TEST_ASSERT(got > 0 && strstr(buf, "\"getPilot\""),
                   "the first round asks the configured host");
  sendto(bulb, PILOT, strlen(PILOT), 0, (struct sockaddr *)&from, flen);
  struct pollfd wiz_fd;
  CTUI_TEST_ASSERT(ctui_wm_wiz_prepare(&wiz, &wiz_fd) == 1,
                   "a pollfd to watch");
  poll(&wiz_fd, 1, 1000);
  ctui_wm_wiz_dispatch(&wiz, &wiz_fd, 0);
  CTUI_TEST_ASSERT(wiz.count == 1 &&
                       strcmp(wiz.lights[0].host, "127.0.0.1") == 0,
                   "its reply adds the light");
  CTUI_TEST_ASSERT(ctui_wm_wiz_next_ms(&wiz, 0) == 1000,
                   "the next poll is due in \"poll\" s");

  CTUI_JSON *member = parse("{\"cmd\":\"lights\",\"action\":\"toggle\","
                            "\"id\":\"wiz:a8bb50aabbcc\"}");
  CTUI_TEST_ASSERT(ctui_wm_wiz_send_command(&wiz, member) == 1,
                   "a toggle is sent");
  ctui_json_free(member);
  got = poll(&poll_fd, 1, 1000) > 0 ? recv(bulb, buf, sizeof buf - 1, 0) : -1;
  buf[got > 0 ? got : 0] = '\0';
  CTUI_TEST_ASSERT(strstr(buf, "\"setPilot\"") &&
                       strstr(buf, "\"state\":false"),
                   "the bulb gets its setPilot");

  /* no replies: offline after CTUI_WM_WIZ_MISSES rounds */
  for (int i = 1; i <= CTUI_WM_WIZ_MISSES; i++) {
    ctui_wm_wiz_tick(&wiz, i * 1000);
    while (poll(&poll_fd, 1, 50) > 0) {
      recv(bulb, buf, sizeof buf, 0);
    }
  }

  CTUI_BUF out_buf = {0};
  int got_at = 0;

  ctui_wm_wiz_displays(&wiz, &out_buf, &got_at);
  CTUI_TEST_ASSERT(strstr(out_buf.s, "\"online\":false"),
                   "unanswered polls: offline");
  free(out_buf.s);
  ctui_wm_wiz_free(&wiz);
  close(bulb);
}

static void fill_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  self->w = comp->cols;
  self->h = comp->rows;
}

static const char SNAPSHOT[] =
    "{\"battery\":{\"loaded\":true,\"devices\":[],\"displays\":["
    "{\"name\":\"DP-1\",\"label\":\"MSI\",\"percent\":40},"
    "{\"name\":\"wiz:aa\",\"label\":\"Desk\",\"percent\":70,\"kind\":"
    "\"light\",\"on\":true,\"online\":true,\"rgb\":\"#ffb46b\",\"temp\":2700,"
    "\"temp_min\":2200,\"temp_max\":6500,\"scene\":\"\"},"
    "{\"name\":\"wiz:bb\",\"label\":\"Shelf\",\"percent\":30,\"kind\":"
    "\"light\",\"on\":false,\"online\":true,\"rgb\":\"#444444\",\"temp\":0,"
    "\"temp_min\":2200,\"temp_max\":6500,\"scene\":\"\"},"
    "{\"name\":\"wiz:cc\",\"label\":\"Hall\",\"percent\":50,\"kind\":"
    "\"light\",\"on\":true,\"online\":false,\"rgb\":\"#444444\",\"temp\":0,"
    "\"temp_min\":2200,\"temp_max\":6500,\"scene\":\"\"}]}}";

static void test_batview(void) {
  CTUI_WM_BATVIEW view = ctui_wm_batview_make();
  view.zone = "DP-1/widgets";
  CTUI_JSON *msg = parse(SNAPSHOT);

  CTUI_TEST_ASSERT(ctui_wm_batview_load(&view, msg) &&
                       view.display_count == 4 && view.displays[1].light &&
                       !view.displays[2].on && !view.displays[3].online,
                   "light rows load with the monitors'");
  ctui_json_free(msg);
  int rows = 6;
  int cols = 36;
  CTUI_SCREEN *screen = ctui_screen_create(rows, cols);
  CTUI_WIDGET widget =
      ctui_widget_make(0, 0, 0, 0, &view, ctui_wm_batview_render, fill_layout);
  CTUI_WIDGET *widgets[] = {&widget};
  CTUI_APP app;
  ctui_app_init(&app, widgets, 1, rows, cols);
  ctui_app_render(&app, screen);
  /* rows: profiles (none), then the displays from row 0 */
  int result = -1;

  for (int i = 0; i < rows; i++) {
    if (ctui_test_row_contains(screen, i, "Desk")) {
      result = i;
    }
  }

  CTUI_TEST_ASSERT(result >= 0 && screen->cells[result * cols].ch == 0x25cf &&
                       screen->cells[result * cols].fg_r == 0xff &&
                       ctui_test_row_contains(screen, result, "70%"),
                   "a lit light: ● in its colour, its level");
  CTUI_TEST_ASSERT(ctui_test_row_contains(screen, result + 1, "○ Shelf") &&
                       ctui_test_row_contains(screen, result + 1, "off") &&
                       ctui_test_row_contains(screen, result + 2, "offline") &&
                       !ctui_test_row_contains(screen, result + 2, "─"),
                   "off: ○ and \"off\"; offline: no bar");
  char cmd[512];

  CTUI_TEST_ASSERT(ctui_wm_batview_click(&view, result, 0, cmd, sizeof cmd) &&
                       strstr(cmd, "\"cmd\":\"lights\",\"action\":\"toggle\","
                                   "\"id\":\"wiz:aa\""),
                   "a click on ● switches it");
  CTUI_TEST_ASSERT(ctui_wm_batview_click(&view, result, 3, cmd, sizeof cmd) &&
                       strstr(cmd, "\"cmd\":\"widget_popup\",\"widget\":"
                                   "\"wiz\",\"arg\":\"wiz:aa\",\"zone\":"
                                   "\"DP-1/widgets\""),
                   "a click on its name opens its popup");
  CTUI_TEST_ASSERT(
      ctui_wm_batview_mouse(&view, result, 3, 1, cmd, sizeof cmd) &&
          strstr(cmd, "\"display\":\"wiz:aa\",\"delta\":5"),
      "the wheel on its name still steps the level");
  CTUI_TEST_ASSERT(
      !ctui_wm_batview_mouse(&view, result + 2, 3, 1, cmd, sizeof cmd) &&
          !ctui_wm_batview_click(&view, result + 2, 0, cmd, sizeof cmd),
      "an offline light takes neither the wheel nor a switch");
  ctui_app_free(&app);
  ctui_screen_free(screen);
  ctui_wm_batview_clear(&view);
}

static void test_wizview(void) {
  CTUI_WM_WIZVIEW view = ctui_wm_wizview_make();
  view.want = strdup("wiz:bb");
  CTUI_JSON *msg = parse(SNAPSHOT);
  CTUI_TEST_ASSERT(ctui_wm_wizview_load(&view, msg) && view.count == 3 &&
                       view.at == 1 && !view.want,
                   "only the lights; \"arg\" picks the one shown");
  int rows = 7;
  int cols = 44;
  CTUI_SCREEN *screen = ctui_screen_create(rows, cols);
  CTUI_WIDGET widget =
      ctui_widget_make(0, 0, 0, 0, &view, ctui_wm_wizview_render, fill_layout);
  CTUI_WIDGET *widgets[] = {&widget};
  CTUI_APP app;
  ctui_app_init(&app, widgets, 1, rows, cols);
  ctui_app_render(&app, screen);
  CTUI_TEST_ASSERT(ctui_test_row_contains(screen, 0, "‹ Shelf 2/3 ›") &&
                       ctui_test_row_contains(screen, 0, "○ off") &&
                       ctui_test_row_contains(screen, 2, "brightness") &&
                       ctui_test_row_contains(screen, 4, "colour") &&
                       ctui_test_row_contains(screen, 5, "scene      ‹ Cozy ›"),
                   "the light, its switch, then the four rows");
  char cmd[512];

  CTUI_TEST_ASSERT(!ctui_wm_wizview_mouse(&view, CTUI_MOUSE_PRESS, 0, 0, 0, cmd,
                                          sizeof cmd) &&
                       view.at == 0,
                   "‹ shows the previous light");
  ctui_app_render(&app, screen);
  CTUI_TEST_ASSERT(ctui_test_row_contains(screen, 0, "Desk 1/3") &&
                       ctui_test_row_contains(screen, 0, "● on") &&
                       ctui_test_row_contains(screen, 3, "2700K"),
                   "Desk: on, its white");
  CTUI_TEST_ASSERT(ctui_wm_wizview_mouse(&view, CTUI_MOUSE_PRESS, 0, cols - 2,
                                         0, cmd, sizeof cmd) &&
                       strstr(cmd, "\"action\":\"toggle\",\"id\":\"wiz:aa\""),
                   "a click on \"on\" switches it");
  int bar0 = 11;
  int bar = cols - 6 - bar0;

  CTUI_TEST_ASSERT(
      ctui_wm_wizview_mouse(&view, CTUI_MOUSE_PRESS, 2, bar0 + bar - 1, 0, cmd,
                            sizeof cmd) &&
          strstr(cmd, "\"dimming\":100") && view.dragging,
      "a click on the brightness bar's end: 100 %%, a drag starts");
  CTUI_TEST_ASSERT(ctui_wm_wizview_mouse(&view, CTUI_MOUSE_MOTION, 5, 0, 0, cmd,
                                         sizeof cmd) &&
                       strstr(cmd, "\"dimming\":10") &&
                       !ctui_wm_wizview_mouse(&view, CTUI_MOUSE_RELEASE, 5, 0,
                                              0, cmd, sizeof cmd) &&
                       !view.dragging,
                   "dragged left of the bar: its floor; released: done");
  CTUI_TEST_ASSERT(ctui_wm_wizview_mouse(&view, CTUI_MOUSE_PRESS, 3, bar0, 0,
                                         cmd, sizeof cmd) &&
                       strstr(cmd, "\"temp\":2200"),
                   "the white bar's start: the warmest");
  ctui_wm_wizview_mouse(&view, CTUI_MOUSE_RELEASE, 3, bar0, 0, cmd, sizeof cmd);
  CTUI_TEST_ASSERT(ctui_wm_wizview_mouse(&view, CTUI_MOUSE_PRESS, 4, bar0 + 3,
                                         0, cmd, sizeof cmd) &&
                       strstr(cmd, "\"rgb\":\"#ff6e00\""),
                   "the second swatch: orange");
  ctui_wm_wizview_mouse(&view, CTUI_MOUSE_PRESS, 5, bar0 + 7, 0, cmd,
                        sizeof cmd);
  CTUI_TEST_ASSERT(view.scene == 7, "the scene's › offers the next one");
  CTUI_TEST_ASSERT(
      ctui_wm_wizview_key(&view, CTUI_KEY_ENTER, 0, cmd, sizeof cmd) &&
          strstr(cmd, "\"scene\":7"),
      "enter on the scene row applies it");
  ctui_wm_wizview_key(&view, CTUI_KEY_UP, 0, cmd, sizeof cmd);
  ctui_wm_wizview_key(&view, CTUI_KEY_UP, 0, cmd, sizeof cmd);
  ctui_wm_wizview_key(&view, CTUI_KEY_UP, 0, cmd, sizeof cmd);
  CTUI_TEST_ASSERT(
      view.row == 0 &&
          ctui_wm_wizview_key(&view, CTUI_KEY_RIGHT, 0, cmd, sizeof cmd) &&
          strstr(cmd, "\"dimming\":75"),
      "keys: up to brightness, right steps it 5 %%");
  ctui_wm_wizview_key(&view, CTUI_KEY_TAB, 0, cmd, sizeof cmd);
  CTUI_TEST_ASSERT(view.at == 1, "tab: the next light");
  ctui_app_free(&app);
  ctui_screen_free(screen);
  ctui_json_free(msg);
  ctui_wm_wizview_clear(&view);
}

int main(void) {
  ctui_log_init(E_WRN | E_ERR);
  test_store();
  test_socket();
  test_batview();
  test_wizview();
  ctui_log_shutdown();

  return ctui_test_summary();
}
