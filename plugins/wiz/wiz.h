#ifndef CTUI_WM_WIZ_H
#define CTUI_WM_WIZ_H

#include "json/json.h"

#include <poll.h>

/* WiZ lights (Philips' Wi-Fi bulbs) over their local UDP API: JSON
 * datagrams to port 38899, a reply to each from the same port.
 *   {"method":"getPilot","params":{}} ->
 *     {"method":"getPilot","result":{"mac","state","dimming","temp"|
 *      "r","g","b","sceneId",...}}
 *   {"method":"setPilot","params":{"state","dimming","temp"|"r","g","b"|
 *      "sceneId"}} -> {"result":{"success":true}}
 * Lights are found by broadcasting getPilot (every "discover" address,
 * default 255.255.255.255, again every CTUI_WM_WIZ_DISCOVER_MS) and by
 * their "hosts" (a subnet broadcasts don't reach); each is then asked
 * again every "poll" s. A light that misses CTUI_WM_WIZ_MISSES polls in a
 * row is shown offline. Keyed by MAC; named by "names" (by MAC or IP),
 * else "WiZ <last 4 of the MAC>" -- the bulbs don't know their app names.
 *
 * The supervisor side of the wiz plugin: its lights become brightness
 * rows (brightness.h's "displays", "kind": "light") and take the rows'
 * commands. The store and the messages are plain data (the tests drive
 * them); ctui_wm_wiz_open() adds the socket. */

#define CTUI_WM_WIZ_PORT 38899
#define CTUI_WM_WIZ_DISCOVER_MS 60000
#define CTUI_WM_WIZ_MISSES 3
#define CTUI_WM_WIZ_MAX_LIGHTS 32
#define CTUI_WM_WIZ_MAX_HOSTS 16

typedef struct {
  char mac[16];  /* "a8bb50aabbcc": the id ("wiz:<mac>" outside) */
  char host[64]; /* its IPv4 address, from the last reply */
  char *label;
  int on;
  int dimming; /* 10-100 % */
  int temp;    /* K; 0 = showing a colour (r, g, b) */
  int r, g, b;
  int scene;  /* 0 = none */
  int missed; /* polls in a row without a reply */
} CTUI_WM_WIZ_LIGHT;

typedef struct CTUI_WM_WIZ CTUI_WM_WIZ;
struct CTUI_WM_WIZ {
  CTUI_WM_WIZ_LIGHT lights[CTUI_WM_WIZ_MAX_LIGHTS];
  int count;

  /* the config ("lights" object) */
  char hosts[CTUI_WM_WIZ_MAX_HOSTS][64];
  int host_count;
  char discover[CTUI_WM_WIZ_MAX_HOSTS][64];
  int discover_count;
  CTUI_JSON *names; /* {"<mac or ip>": "Desk"}, a copy (owned) */
  int port;         /* 38899; another for tests */
  int poll_ms;
  int temp_min, temp_max; /* K, what the bulbs take: 2200-6500 */

  void (*changed)(CTUI_WM_WIZ *wiz, void *userdata);
  void *userdata;

  /* the socket (-1: none) and when to poll / discover next */
  int fd;
  long poll_at, discover_at;
};

/* the store from a "lights" config object; -1 with why in err */
int ctui_wm_wiz_init(CTUI_WM_WIZ *wiz, const CTUI_JSON *settings, char *err,
                     size_t cap);
void ctui_wm_wiz_free(CTUI_WM_WIZ *wiz);

/* the light with this id ("wiz:<mac>" or the bare MAC), or NULL */
CTUI_WM_WIZ_LIGHT *ctui_wm_wiz_find(CTUI_WM_WIZ *wiz, const char *id);

/* a datagram from host: a getPilot reply adds or updates its light (1 if
 * anything shown changed), anything else is ignored (0) */
int ctui_wm_wiz_reply(CTUI_WM_WIZ *wiz, const char *host, const char *text);

/* the light's colour as "#rrggbb": its r/g/b, or its white's temperature
 * as an approximate RGB, or dark grey when off */
void ctui_wm_wiz_rgb(const CTUI_WM_WIZ_LIGHT *light, char out[8]);

/* a white's temperature (K) as an approximate RGB */
void ctui_wm_wiz_kelvin_rgb(int kelvin, unsigned char rgb[3]);

/* the brightness rows: {"name":"wiz:<mac>","label","percent","kind":
 * "light","on","online","rgb","temp","scene"} per light, each after a ','
 * when *total is non-zero (counted up) */
void ctui_wm_wiz_displays(const CTUI_WM_WIZ *wiz, CTUI_BUF *out, int *total);

/* a widget's command about a light: {"cmd":"battery","action":
 * "brightness","display","value"|"delta"} (a brightness row's) or
 * {"cmd":"lights","id","action":"toggle"|"on"|"off"|"set", "dimming"?,
 * "temp"?, "rgb"? "#rrggbb", "scene"?}. Applied to the store at once and
 * the setPilot for it written into out (cap bytes), with the light's
 * host in *host; 1 if it was one of ours (and 0 if not, or a no-op). */
int ctui_wm_wiz_command(CTUI_WM_WIZ *wiz, const CTUI_JSON *msg,
                        const char **host, char *out, size_t cap);

/* the scene's name (1-32), or NULL */
const char *ctui_wm_wiz_scene_name(int scene);

/* --- the socket --- */

/* opens the UDP socket and sends the first round; 0, or -1 */
int ctui_wm_wiz_open(CTUI_WM_WIZ *wiz, long now_ms);
int ctui_wm_wiz_prepare(CTUI_WM_WIZ *wiz, struct pollfd *poll_fds);
void ctui_wm_wiz_dispatch(CTUI_WM_WIZ *wiz, const struct pollfd *poll_fds,
                          long now_ms);
long ctui_wm_wiz_next_ms(const CTUI_WM_WIZ *wiz, long now_ms);
void ctui_wm_wiz_tick(CTUI_WM_WIZ *wiz, long now_ms);
/* a command (as ctui_wm_wiz_command) sent right away; 1 if ours */
int ctui_wm_wiz_send_command(CTUI_WM_WIZ *wiz, const CTUI_JSON *msg);

#endif
