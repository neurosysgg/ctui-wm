/* getaddrinfo()-free inet_pton() and strdup() are POSIX, not C11 */
#define _DEFAULT_SOURCE

#include "wiz.h"

#include "ctui.h"

#include <arpa/inet.h>
#include <errno.h>
#include <math.h>
#include <netinet/in.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/socket.h>
#include <unistd.h>

static const char *const SCENES[] = {
    "Ocean",      "Romance",     "Sunset",        "Party",       "Fireplace",
    "Cozy",       "Forest",      "Pastel colors", "Wake up",     "Bedtime",
    "Warm white", "Daylight",    "Cool white",    "Night light", "Focus",
    "Relax",      "True colors", "TV time",       "Plantgrowth", "Spring",
    "Summer",     "Fall",        "Deepdive",      "Jungle",      "Mojito",
    "Club",       "Christmas",   "Halloween",     "Candlelight", "Golden white",
    "Pulse",      "Steampunk"};

const char *ctui_wm_wiz_scene_name(int scene) {
  return scene >= 1 && scene <= (int)(sizeof SCENES / sizeof *SCENES)
             ? SCENES[scene - 1]
             : NULL;
}

/* "a", "b" or ["a", "b"] into up to CTUI_WM_WIZ_MAX_HOSTS names */
static int read_list(const CTUI_JSON *value, char list[][64], int *count,
                     const char *what, char *err, size_t cap) {
  *count = 0;
  if (!value) {
    return 0;
  }

  if (value->type == CTUI_JSON_STRING) {
    snprintf(list[(*count)++], 64, "%s", value->string);
    return 0;
  }

  if (value->type != CTUI_JSON_ARRAY) {
    snprintf(err, cap, "lights: \"%s\" is a list of addresses", what);
    return -1;
  }

  for (int i = 0; i < value->count && *count < CTUI_WM_WIZ_MAX_HOSTS; i++) {
    struct in_addr ip_addr;
    const char *text = ctui_json_str(&value->items[i], "");

    if (inet_pton(AF_INET, text, &ip_addr) != 1) {
      snprintf(err, cap, "lights: \"%s\": \"%s\" isn't an IPv4 address", what,
               text);
      return -1;
    }

    snprintf(list[(*count)++], 64, "%s", text);
  }

  return 0;
}

int ctui_wm_wiz_init(CTUI_WM_WIZ *wiz, const CTUI_JSON *settings, char *err,
                     size_t cap) {
  *wiz = (CTUI_WM_WIZ){.fd = -1,
                       .port = CTUI_WM_WIZ_PORT,
                       .poll_ms = 10000,
                       .temp_min = 2200,
                       .temp_max = 6500};
  if (settings && settings->type != CTUI_JSON_OBJECT) {
    snprintf(err, cap, "lights: must be an object");
    return -1;
  }

  if (read_list(ctui_json_get(settings, "hosts"), wiz->hosts, &wiz->host_count,
                "hosts", err, cap) != 0 ||
      read_list(ctui_json_get(settings, "discover"), wiz->discover,
                &wiz->discover_count, "discover", err, cap) != 0) {
    return -1;
  }

  if (!ctui_json_get(settings, "discover")) {
    snprintf(wiz->discover[0], 64, "255.255.255.255");
    wiz->discover_count = 1;
  }

  const CTUI_JSON *names = ctui_json_get(settings, "names");
  if (names && names->type != CTUI_JSON_OBJECT) {
    snprintf(err, cap, "lights: \"names\" is {\"<mac or ip>\": \"name\"}");
    return -1;
  }

  if (names) {
    /* a copy: the config it came from goes on a reload */
    CTUI_BUF buf = {0};
    ctui_json_write(&buf, names);
    char perr[64];

    wiz->names = ctui_json_parse(buf.s, perr, sizeof perr);
    free(buf.s);
  }

  wiz->port = ctui_json_int(ctui_json_get(settings, "port"), wiz->port);
  double poll = ctui_json_num(ctui_json_get(settings, "poll"), 10);

  wiz->poll_ms = (int)(poll * 1000);
  if (wiz->poll_ms < 1000) {
    snprintf(err, cap, "lights: \"poll\" is at least 1 (s)");
    ctui_wm_wiz_free(wiz);
    return -1;
  }

  const CTUI_JSON *temp = ctui_json_get(settings, "temp");
  if (temp) {
    if (temp->type != CTUI_JSON_ARRAY || temp->count != 2 ||
        ctui_json_num(&temp->items[0], 0) < 1000 ||
        ctui_json_num(&temp->items[1], 0) <=
            ctui_json_num(&temp->items[0], 0)) {
      snprintf(err, cap, "lights: \"temp\" is [warmest, coolest] in K");
      ctui_wm_wiz_free(wiz);
      return -1;
    }

    wiz->temp_min = ctui_json_int(&temp->items[0], 0);
    wiz->temp_max = ctui_json_int(&temp->items[1], 0);
  }

  return 0;
}

void ctui_wm_wiz_free(CTUI_WM_WIZ *wiz) {
  for (int i = 0; i < wiz->count; i++) {
    free(wiz->lights[i].label);
  }

  if (wiz->fd >= 0) {
    close(wiz->fd);
  }

  ctui_json_free(wiz->names);
  wiz->names = NULL;
  wiz->count = 0;
  wiz->fd = -1;
}

CTUI_WM_WIZ_LIGHT *ctui_wm_wiz_find(CTUI_WM_WIZ *wiz, const char *id) {
  if (strncmp(id, "wiz:", 4) == 0) {
    id += 4;
  }

  for (int i = 0; i < wiz->count; i++) {
    if (strcasecmp(wiz->lights[i].mac, id) == 0) {
      return &wiz->lights[i];
    }
  }

  return NULL;
}

static char *label_for(const CTUI_WM_WIZ *wiz, const char *mac,
                       const char *host) {
  const char *name = ctui_json_str(ctui_json_get(wiz->names, mac), NULL);
  if (!name) {
    name = ctui_json_str(ctui_json_get(wiz->names, host), NULL);
  }

  if (name) {
    return strdup(name);
  }

  size_t len = strlen(mac);
  char buf[32];

  snprintf(buf, sizeof buf, "WiZ %s", mac + (len > 4 ? len - 4 : 0));
  return strdup(buf);
}

static int clamp(int value, int lo, int hi) {
  return value < lo ? lo : value > hi ? hi : value;
}

int ctui_wm_wiz_reply(CTUI_WM_WIZ *wiz, const char *host, const char *text) {
  char err[128];
  CTUI_JSON *msg = ctui_json_parse(text, err, sizeof err);
  const CTUI_JSON *res = ctui_json_get(msg, "result");
  const char *method = ctui_json_str(ctui_json_get(msg, "method"), "");
  const char *mac = ctui_json_str(ctui_json_get(res, "mac"), "");

  /* a MAC is 12 hex digits: anything else (anyone on the network can
   * answer) would go into the hub's JSON as it came */
  if (strcmp(method, "getPilot") != 0 || strlen(mac) != 12 ||
      strspn(mac, "0123456789abcdefABCDEF") != 12) {
    ctui_json_free(msg);
    return 0;
  }

  CTUI_WM_WIZ_LIGHT *light = ctui_wm_wiz_find(wiz, mac);
  int changed = 0;

  if (!light) {
    if (wiz->count == CTUI_WM_WIZ_MAX_LIGHTS) {
      ctui_json_free(msg);
      return 0;
    }

    light = &wiz->lights[wiz->count++];
    *light = (CTUI_WM_WIZ_LIGHT){0};
    snprintf(light->mac, sizeof light->mac, "%s", mac);
    light->label = label_for(wiz, mac, host);
    ctui_logf(E_INF, "[CTUI_WM:WIZ] - found %s (%s) at %s\n", light->label, mac,
              host);
    changed = 1;
  }

  if (strcmp(light->host, host) != 0) {
    snprintf(light->host, sizeof light->host, "%s", host);
  }

  CTUI_WM_WIZ_LIGHT old = *light;
  light->on = ctui_json_bool(ctui_json_get(res, "state"), light->on);
  light->dimming = clamp(
      ctui_json_int(ctui_json_get(res, "dimming"), light->dimming), 0, 100);
  light->scene = ctui_json_int(ctui_json_get(res, "sceneId"), 0);
  const CTUI_JSON *temp = ctui_json_get(res, "temp");

  if (temp) {
    light->temp = ctui_json_int(temp, 0);
  }

  else if (ctui_json_get(res, "r")) {
    light->temp = 0;
    light->r = clamp(ctui_json_int(ctui_json_get(res, "r"), 0), 0, 255);
    light->g = clamp(ctui_json_int(ctui_json_get(res, "g"), 0), 0, 255);
    light->b = clamp(ctui_json_int(ctui_json_get(res, "b"), 0), 0, 255);
  }

  changed |= old.missed >= CTUI_WM_WIZ_MISSES;
  light->missed = 0;
  changed |= old.on != light->on || old.dimming != light->dimming ||
             old.scene != light->scene || old.temp != light->temp ||
             old.r != light->r || old.g != light->g || old.b != light->b;
  ctui_json_free(msg);

  return changed;
}

/* Tanner Helland's fit of blackbody colours, good enough for a dot */
static void kelvin_rgb(int kelvin, int *r, int *g, int *b) {
  /* the fit's range (a light saying -60 would make log() a NaN) */
  double frac = clamp(kelvin, 1000, 40000) / 100.0;
  double rr;
  double gg;
  double bb;

  if (frac <= 66) {
    rr = 255;
    gg = 99.4708025861 * log(frac) - 161.1195681661;
    bb = frac <= 19 ? 0 : 138.5177312231 * log(frac - 10) - 305.0447927307;
  }

  else {
    rr = 329.698727446 * pow(frac - 60, -0.1332047592);
    gg = 288.1221695283 * pow(frac - 60, -0.0755148492);
    bb = 255;
  }

  *r = clamp((int)rr, 0, 255);
  *g = clamp((int)gg, 0, 255);
  *b = clamp((int)bb, 0, 255);
}

void ctui_wm_wiz_kelvin_rgb(int kelvin, unsigned char rgb[3]) {
  int r;
  int g;
  int b;
  kelvin_rgb(kelvin, &r, &g, &b);
  rgb[0] = (unsigned char)r;
  rgb[1] = (unsigned char)g;
  rgb[2] = (unsigned char)b;
}

void ctui_wm_wiz_rgb(const CTUI_WM_WIZ_LIGHT *light, char out[8]) {
  int r = 0x44;
  int g = 0x44;
  int b = 0x44;

  if (light->on && light->temp) {
    kelvin_rgb(light->temp, &r, &g, &b);
  }

  else if (light->on && !light->scene) {
    r = light->r;
    g = light->g;
    b = light->b;
  }

  else if (light->on) {
    /* a scene: some warm light */
    r = 0xff;
    g = 0xc0;
    b = 0x80;
  }

  snprintf(out, 8, "#%02x%02x%02x", r, g, b);
}

void ctui_wm_wiz_displays(const CTUI_WM_WIZ *wiz, CTUI_BUF *out, int *total) {
  for (int i = 0; i < wiz->count; i++) {
    const CTUI_WM_WIZ_LIGHT *light = &wiz->lights[i];
    char rgb[8];

    ctui_wm_wiz_rgb(light, rgb);
    ctui_buf_printf(out,
                    "%s{\"name\":\"wiz:%s\",\"label\":", (*total)++ ? "," : "",
                    light->mac);
    ctui_json_quote(out, light->label);
    const char *scene = ctui_wm_wiz_scene_name(light->scene);

    ctui_buf_printf(out,
                    ",\"percent\":%d,\"kind\":\"light\",\"on\":%s,"
                    "\"online\":%s,\"rgb\":\"%s\",\"temp\":%d,"
                    "\"temp_min\":%d,\"temp_max\":%d,\"scene\":",
                    light->dimming, light->on ? "true" : "false",
                    light->missed < CTUI_WM_WIZ_MISSES ? "true" : "false", rgb,
                    light->temp, wiz->temp_min, wiz->temp_max);
    ctui_json_quote(out, scene ? scene : "");
    ctui_buf_add(out, "}", 1);
  }
}

/* "#rrggbb" -> r, g, b; -1 if it isn't one */
static int parse_rgb(const char *text, int *r, int *g, int *b) {
  unsigned value;
  if (strlen(text) != 7 || text[0] != '#' ||
      sscanf(text + 1, "%6x", &value) != 1) {
    return -1;
  }

  *r = (int)(value >> 16) & 0xff;
  *g = (int)(value >> 8) & 0xff;
  *b = (int)value & 0xff;

  return 0;
}

int ctui_wm_wiz_command(CTUI_WM_WIZ *wiz, const CTUI_JSON *msg,
                        const char **host, char *out, size_t cap) {
  const char *cmd = ctui_json_str(ctui_json_get(msg, "cmd"), "");
  const char *action = ctui_json_str(ctui_json_get(msg, "action"), "");
  const char *id = ctui_json_str(
      ctui_json_get(msg, strcmp(cmd, "lights") == 0 ? "id" : "display"), "");

  if (!(strcmp(cmd, "lights") == 0 ||
        (strcmp(cmd, "battery") == 0 && strcmp(action, "brightness") == 0)) ||
      strncmp(id, "wiz:", 4) != 0) {
    return 0;
  }

  CTUI_WM_WIZ_LIGHT *light = ctui_wm_wiz_find(wiz, id);
  if (!light || !light->host[0]) {
    return 0;
  }

  CTUI_BUF buf = {0};
  const CTUI_JSON *value = ctui_json_get(msg, "value");
  const CTUI_JSON *delta = ctui_json_get(msg, "delta");
  const CTUI_JSON *dim = ctui_json_get(msg, "dimming");

  if (strcmp(cmd, "battery") == 0 && (value || delta)) {
    /* a brightness row: 0 % turns it off, anything else on at that level
     * (the bulbs' own floor is 10 %) */
    int number =
        value ? ctui_json_int(value, 0)
              : (light->on ? light->dimming : 0) + ctui_json_int(delta, 0);
    number = clamp(number, 0, 100);

    if (number == 0) {
      light->on = 0;
      ctui_buf_printf(&buf, "\"state\":false");
    }

    else {
      light->on = 1;
      light->dimming = clamp(number, 10, 100);
      ctui_buf_printf(&buf, "\"state\":true,\"dimming\":%d", light->dimming);
    }
  }

  else if (strcmp(action, "toggle") == 0 || strcmp(action, "on") == 0 ||
           strcmp(action, "off") == 0) {
    light->on =
        strcmp(action, "toggle") == 0 ? !light->on : strcmp(action, "on") == 0;
    ctui_buf_printf(&buf, "\"state\":%s", light->on ? "true" : "false");
  }

  else if (strcmp(action, "set") == 0) {
    int r;
    int g;
    int b;
    const CTUI_JSON *temp = ctui_json_get(msg, "temp");
    const CTUI_JSON *scene = ctui_json_get(msg, "scene");
    const char *rgb = ctui_json_str(ctui_json_get(msg, "rgb"), NULL);

    light->on = 1;
    ctui_buf_printf(&buf, "\"state\":true");

    if (dim) {
      light->dimming = clamp(ctui_json_int(dim, 100), 10, 100);
      ctui_buf_printf(&buf, ",\"dimming\":%d", light->dimming);
    }

    if (temp) {
      light->temp = clamp(ctui_json_int(temp, 0), wiz->temp_min, wiz->temp_max);
      light->scene = 0;
      ctui_buf_printf(&buf, ",\"temp\":%d", light->temp);
    }

    else if (rgb && parse_rgb(rgb, &r, &g, &b) == 0) {
      light->temp = light->scene = 0;
      light->r = r;
      light->g = g;
      light->b = b;
      ctui_buf_printf(&buf, ",\"r\":%d,\"g\":%d,\"b\":%d", r, g, b);
    }

    else if (scene && ctui_wm_wiz_scene_name(ctui_json_int(scene, 0))) {
      light->scene = ctui_json_int(scene, 0);
      ctui_buf_printf(&buf, ",\"sceneId\":%d", light->scene);
    }
  }

  else {
    return 0;
  }

  snprintf(out, cap, "{\"id\":1,\"method\":\"setPilot\",\"params\":{%s}}",
           buf.s);
  free(buf.s);
  *host = light->host;

  return 1;
}

/* --- the socket --- */

static void send_to(CTUI_WM_WIZ *wiz, const char *host, const char *text) {
  struct sockaddr_in addr = {.sin_family = AF_INET,
                             .sin_port = htons((unsigned short)wiz->port)};
  if (wiz->fd < 0 || inet_pton(AF_INET, host, &addr.sin_addr) != 1) {
    return;
  }

  if (sendto(wiz->fd, text, strlen(text), 0, (struct sockaddr *)&addr,
             sizeof addr) < 0 &&
      errno != EAGAIN) {
    ctui_logf(E_DBG, "[CTUI_WM:WIZ] - can't send to %s: %s\n", host,
              strerror(errno));
  }
}

static const char GET_PILOT[] = "{\"method\":\"getPilot\",\"params\":{}}";

static void poll_round(CTUI_WM_WIZ *wiz) {
  int changed = 0;
  for (int i = 0; i < wiz->count; i++) {
    CTUI_WM_WIZ_LIGHT *light = &wiz->lights[i];
    /* a reply clears it; this many rounds without one is offline */
    changed |= ++light->missed == CTUI_WM_WIZ_MISSES;
    send_to(wiz, light->host, GET_PILOT);
  }

  for (int i = 0; i < wiz->host_count; i++) {
    int known = 0;
    for (int k = 0; k < wiz->count; k++) {
      known |= strcmp(wiz->lights[k].host, wiz->hosts[i]) == 0;
    }

    if (!known) {
      send_to(wiz, wiz->hosts[i], GET_PILOT);
    }
  }

  if (changed && wiz->changed) {
    wiz->changed(wiz, wiz->userdata);
  }
}

int ctui_wm_wiz_open(CTUI_WM_WIZ *wiz, long now_ms) {
  wiz->fd = socket(AF_INET, SOCK_DGRAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
  if (wiz->fd < 0) {
    ctui_logf(E_WRN, "[CTUI_WM:WIZ] - no socket: %s\n", strerror(errno));
    return -1;
  }

  int on = 1;
  setsockopt(wiz->fd, SOL_SOCKET, SO_BROADCAST, &on, sizeof on);
  wiz->poll_at = now_ms;
  wiz->discover_at = now_ms;
  ctui_wm_wiz_tick(wiz, now_ms);

  return 0;
}

int ctui_wm_wiz_prepare(CTUI_WM_WIZ *wiz, struct pollfd *poll_fds) {
  if (wiz->fd < 0) {
    return 0;
  }

  *poll_fds = (struct pollfd){.fd = wiz->fd, .events = POLLIN};
  return 1;
}

void ctui_wm_wiz_dispatch(CTUI_WM_WIZ *wiz, const struct pollfd *poll_fds,
                          long now_ms) {
  (void)now_ms;
  if (!(poll_fds->revents & POLLIN)) {
    return;
  }

  int changed = 0;
  for (int k = 0; k < 64; k++) {
    char buf[2048];
    struct sockaddr_in from;
    socklen_t len = sizeof from;
    ssize_t got = recvfrom(wiz->fd, buf, sizeof buf - 1, 0,
                           (struct sockaddr *)&from, &len);

    if (got <= 0) {
      break;
    }

    buf[got] = '\0';
    char host[64];

    inet_ntop(AF_INET, &from.sin_addr, host, sizeof host);
    changed |= ctui_wm_wiz_reply(wiz, host, buf);
  }

  if (changed && wiz->changed) {
    wiz->changed(wiz, wiz->userdata);
  }
}

long ctui_wm_wiz_next_ms(const CTUI_WM_WIZ *wiz, long now_ms) {
  if (wiz->fd < 0) {
    return -1;
  }

  long at = wiz->poll_at < wiz->discover_at ? wiz->poll_at : wiz->discover_at;
  return at > now_ms ? at - now_ms : 0;
}

void ctui_wm_wiz_tick(CTUI_WM_WIZ *wiz, long now_ms) {
  if (wiz->fd < 0) {
    return;
  }

  if (now_ms >= wiz->discover_at) {
    for (int i = 0; i < wiz->discover_count; i++) {
      send_to(wiz, wiz->discover[i], GET_PILOT);
    }

    wiz->discover_at = now_ms + CTUI_WM_WIZ_DISCOVER_MS;
  }

  if (now_ms >= wiz->poll_at) {
    poll_round(wiz);
    wiz->poll_at = now_ms + wiz->poll_ms;
  }
}

int ctui_wm_wiz_send_command(CTUI_WM_WIZ *wiz, const CTUI_JSON *msg) {
  char text[512];
  const char *host = NULL;

  if (!ctui_wm_wiz_command(wiz, msg, &host, text, sizeof text)) {
    return 0;
  }

  send_to(wiz, host, text);
  if (wiz->changed) {
    wiz->changed(wiz, wiz->userdata);
  }

  return 1;
}
