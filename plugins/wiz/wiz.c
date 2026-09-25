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
    "Ocean",      "Romance",    "Sunset",      "Party",      "Fireplace",
    "Cozy",       "Forest",     "Pastel colors", "Wake up",  "Bedtime",
    "Warm white", "Daylight",   "Cool white",  "Night light", "Focus",
    "Relax",      "True colors", "TV time",    "Plantgrowth", "Spring",
    "Summer",     "Fall",       "Deepdive",    "Jungle",     "Mojito",
    "Club",       "Christmas",  "Halloween",   "Candlelight", "Golden white",
    "Pulse",      "Steampunk"};

const char *ctui_wm_wiz_scene_name(int scene) {
  return scene >= 1 && scene <= (int)(sizeof SCENES / sizeof *SCENES)
             ? SCENES[scene - 1]
             : NULL;
}

/* "a", "b" or ["a", "b"] into up to CTUI_WM_WIZ_MAX_HOSTS names */
static int read_list(const CTUI_WM_JSON *v, char list[][64], int *count,
                     const char *what, char *err, size_t cap) {
  *count = 0;
  if (!v) {
    return 0;
  }
  if (v->type == CTUI_WM_JSON_STRING) {
    snprintf(list[(*count)++], 64, "%s", v->string);
    return 0;
  }
  if (v->type != CTUI_WM_JSON_ARRAY) {
    snprintf(err, cap, "lights: \"%s\" is a list of addresses", what);
    return -1;
  }
  for (int i = 0; i < v->count && *count < CTUI_WM_WIZ_MAX_HOSTS; i++) {
    struct in_addr a;
    const char *s = ctui_wm_json_str(&v->items[i], "");
    if (inet_pton(AF_INET, s, &a) != 1) {
      snprintf(err, cap, "lights: \"%s\": \"%s\" isn't an IPv4 address",
               what, s);
      return -1;
    }
    snprintf(list[(*count)++], 64, "%s", s);
  }
  return 0;
}

int ctui_wm_wiz_init(CTUI_WM_WIZ *w, const CTUI_WM_JSON *settings, char *err,
                     size_t cap) {
  *w = (CTUI_WM_WIZ){.fd = -1,
                     .port = CTUI_WM_WIZ_PORT,
                     .poll_ms = 10000,
                     .temp_min = 2200,
                     .temp_max = 6500};
  if (settings && settings->type != CTUI_WM_JSON_OBJECT) {
    snprintf(err, cap, "lights: must be an object");
    return -1;
  }
  if (read_list(ctui_wm_json_get(settings, "hosts"), w->hosts,
                &w->host_count, "hosts", err, cap) != 0 ||
      read_list(ctui_wm_json_get(settings, "discover"), w->discover,
                &w->discover_count, "discover", err, cap) != 0) {
    return -1;
  }
  if (!ctui_wm_json_get(settings, "discover")) {
    snprintf(w->discover[0], 64, "255.255.255.255");
    w->discover_count = 1;
  }
  const CTUI_WM_JSON *names = ctui_wm_json_get(settings, "names");
  if (names && names->type != CTUI_WM_JSON_OBJECT) {
    snprintf(err, cap, "lights: \"names\" is {\"<mac or ip>\": \"name\"}");
    return -1;
  }
  if (names) {
    /* a copy: the config it came from goes on a reload */
    CTUI_WM_BUF b = {0};
    ctui_wm_json_write(&b, names);
    char perr[64];
    w->names = ctui_wm_json_parse(b.s, perr, sizeof perr);
    free(b.s);
  }
  w->port = (int)ctui_wm_json_num(ctui_wm_json_get(settings, "port"), w->port);
  double poll = ctui_wm_json_num(ctui_wm_json_get(settings, "poll"), 10);
  w->poll_ms = (int)(poll * 1000);
  if (w->poll_ms < 1000) {
    snprintf(err, cap, "lights: \"poll\" is at least 1 (s)");
    ctui_wm_wiz_free(w);
    return -1;
  }
  const CTUI_WM_JSON *temp = ctui_wm_json_get(settings, "temp");
  if (temp) {
    if (temp->type != CTUI_WM_JSON_ARRAY || temp->count != 2 ||
        ctui_wm_json_num(&temp->items[0], 0) < 1000 ||
        ctui_wm_json_num(&temp->items[1], 0) <=
            ctui_wm_json_num(&temp->items[0], 0)) {
      snprintf(err, cap, "lights: \"temp\" is [warmest, coolest] in K");
      ctui_wm_wiz_free(w);
      return -1;
    }
    w->temp_min = (int)ctui_wm_json_num(&temp->items[0], 0);
    w->temp_max = (int)ctui_wm_json_num(&temp->items[1], 0);
  }
  return 0;
}

void ctui_wm_wiz_free(CTUI_WM_WIZ *w) {
  for (int i = 0; i < w->count; i++) {
    free(w->lights[i].label);
  }
  if (w->fd >= 0) {
    close(w->fd);
  }
  ctui_wm_json_free(w->names);
  w->names = NULL;
  w->count = 0;
  w->fd = -1;
}

CTUI_WM_WIZ_LIGHT *ctui_wm_wiz_find(CTUI_WM_WIZ *w, const char *id) {
  if (strncmp(id, "wiz:", 4) == 0) {
    id += 4;
  }
  for (int i = 0; i < w->count; i++) {
    if (strcasecmp(w->lights[i].mac, id) == 0) {
      return &w->lights[i];
    }
  }
  return NULL;
}

static char *label_for(const CTUI_WM_WIZ *w, const char *mac,
                       const char *host) {
  const char *name = ctui_wm_json_str(ctui_wm_json_get(w->names, mac), NULL);
  if (!name) {
    name = ctui_wm_json_str(ctui_wm_json_get(w->names, host), NULL);
  }
  if (name) {
    return strdup(name);
  }
  size_t n = strlen(mac);
  char buf[32];
  snprintf(buf, sizeof buf, "WiZ %s", mac + (n > 4 ? n - 4 : 0));
  return strdup(buf);
}

static int clamp(int v, int lo, int hi) {
  return v < lo ? lo : v > hi ? hi : v;
}

int ctui_wm_wiz_reply(CTUI_WM_WIZ *w, const char *host, const char *text) {
  char err[128];
  CTUI_WM_JSON *msg = ctui_wm_json_parse(text, err, sizeof err);
  const CTUI_WM_JSON *res = ctui_wm_json_get(msg, "result");
  const char *method =
      ctui_wm_json_str(ctui_wm_json_get(msg, "method"), "");
  const char *mac = ctui_wm_json_str(ctui_wm_json_get(res, "mac"), "");
  if (strcmp(method, "getPilot") != 0 || !*mac || strlen(mac) >= 16) {
    ctui_wm_json_free(msg);
    return 0;
  }
  CTUI_WM_WIZ_LIGHT *l = ctui_wm_wiz_find(w, mac);
  int changed = 0;
  if (!l) {
    if (w->count == CTUI_WM_WIZ_MAX_LIGHTS) {
      ctui_wm_json_free(msg);
      return 0;
    }
    l = &w->lights[w->count++];
    *l = (CTUI_WM_WIZ_LIGHT){0};
    snprintf(l->mac, sizeof l->mac, "%s", mac);
    l->label = label_for(w, mac, host);
    ctui_logf(E_INF, "[CTUI_WM:WIZ] - found %s (%s) at %s\n", l->label, mac,
              host);
    changed = 1;
  }
  if (strcmp(l->host, host) != 0) {
    snprintf(l->host, sizeof l->host, "%s", host);
  }
  CTUI_WM_WIZ_LIGHT old = *l;
  l->on = ctui_wm_json_bool(ctui_wm_json_get(res, "state"), l->on);
  l->dimming = clamp(
      (int)ctui_wm_json_num(ctui_wm_json_get(res, "dimming"), l->dimming), 0,
      100);
  l->scene = (int)ctui_wm_json_num(ctui_wm_json_get(res, "sceneId"), 0);
  const CTUI_WM_JSON *temp = ctui_wm_json_get(res, "temp");
  if (temp) {
    l->temp = (int)ctui_wm_json_num(temp, 0);
  } else if (ctui_wm_json_get(res, "r")) {
    l->temp = 0;
    l->r = clamp((int)ctui_wm_json_num(ctui_wm_json_get(res, "r"), 0), 0, 255);
    l->g = clamp((int)ctui_wm_json_num(ctui_wm_json_get(res, "g"), 0), 0, 255);
    l->b = clamp((int)ctui_wm_json_num(ctui_wm_json_get(res, "b"), 0), 0, 255);
  }
  changed |= old.missed >= CTUI_WM_WIZ_MISSES;
  l->missed = 0;
  changed |= old.on != l->on || old.dimming != l->dimming ||
             old.scene != l->scene || old.temp != l->temp || old.r != l->r ||
             old.g != l->g || old.b != l->b;
  ctui_wm_json_free(msg);
  return changed;
}

/* Tanner Helland's fit of blackbody colours, good enough for a dot */
static void kelvin_rgb(int k, int *r, int *g, int *b) {
  double t = k / 100.0;
  double rr, gg, bb;
  if (t <= 66) {
    rr = 255;
    gg = 99.4708025861 * log(t) - 161.1195681661;
    bb = t <= 19 ? 0 : 138.5177312231 * log(t - 10) - 305.0447927307;
  } else {
    rr = 329.698727446 * pow(t - 60, -0.1332047592);
    gg = 288.1221695283 * pow(t - 60, -0.0755148492);
    bb = 255;
  }
  *r = clamp((int)rr, 0, 255);
  *g = clamp((int)gg, 0, 255);
  *b = clamp((int)bb, 0, 255);
}

void ctui_wm_wiz_kelvin_rgb(int kelvin, unsigned char rgb[3]) {
  int r, g, b;
  kelvin_rgb(kelvin, &r, &g, &b);
  rgb[0] = (unsigned char)r;
  rgb[1] = (unsigned char)g;
  rgb[2] = (unsigned char)b;
}

void ctui_wm_wiz_rgb(const CTUI_WM_WIZ_LIGHT *l, char out[8]) {
  int r = 0x44, g = 0x44, b = 0x44;
  if (l->on && l->temp) {
    kelvin_rgb(l->temp, &r, &g, &b);
  } else if (l->on && !l->scene) {
    r = l->r;
    g = l->g;
    b = l->b;
  } else if (l->on) {
    r = 0xff, g = 0xc0, b = 0x80; /* a scene: some warm light */
  }
  snprintf(out, 8, "#%02x%02x%02x", r, g, b);
}

void ctui_wm_wiz_displays(const CTUI_WM_WIZ *w, CTUI_WM_BUF *out, int *n) {
  for (int i = 0; i < w->count; i++) {
    const CTUI_WM_WIZ_LIGHT *l = &w->lights[i];
    char rgb[8];
    ctui_wm_wiz_rgb(l, rgb);
    ctui_wm_buf_printf(out, "%s{\"name\":\"wiz:%s\",\"label\":",
                       (*n)++ ? "," : "", l->mac);
    ctui_wm_json_quote(out, l->label);
    const char *scene = ctui_wm_wiz_scene_name(l->scene);
    ctui_wm_buf_printf(out,
                       ",\"percent\":%d,\"kind\":\"light\",\"on\":%s,"
                       "\"online\":%s,\"rgb\":\"%s\",\"temp\":%d,"
                       "\"temp_min\":%d,\"temp_max\":%d,\"scene\":",
                       l->dimming, l->on ? "true" : "false",
                       l->missed < CTUI_WM_WIZ_MISSES ? "true" : "false", rgb,
                       l->temp, w->temp_min, w->temp_max);
    ctui_wm_json_quote(out, scene ? scene : "");
    ctui_wm_buf_add(out, "}", 1);
  }
}

/* "#rrggbb" -> r, g, b; -1 if it isn't one */
static int parse_rgb(const char *s, int *r, int *g, int *b) {
  unsigned v;
  if (strlen(s) != 7 || s[0] != '#' || sscanf(s + 1, "%6x", &v) != 1) {
    return -1;
  }
  *r = (int)(v >> 16) & 0xff;
  *g = (int)(v >> 8) & 0xff;
  *b = (int)v & 0xff;
  return 0;
}

int ctui_wm_wiz_command(CTUI_WM_WIZ *w, const CTUI_WM_JSON *msg,
                        const char **host, char *out, size_t cap) {
  const char *cmd = ctui_wm_json_str(ctui_wm_json_get(msg, "cmd"), "");
  const char *action = ctui_wm_json_str(ctui_wm_json_get(msg, "action"), "");
  const char *id = ctui_wm_json_str(
      ctui_wm_json_get(msg, strcmp(cmd, "lights") == 0 ? "id" : "display"),
      "");
  if (!(strcmp(cmd, "lights") == 0 ||
        (strcmp(cmd, "battery") == 0 && strcmp(action, "brightness") == 0)) ||
      strncmp(id, "wiz:", 4) != 0) {
    return 0;
  }
  CTUI_WM_WIZ_LIGHT *l = ctui_wm_wiz_find(w, id);
  if (!l || !l->host[0]) {
    return 0;
  }
  CTUI_WM_BUF p = {0};
  const CTUI_WM_JSON *value = ctui_wm_json_get(msg, "value");
  const CTUI_WM_JSON *delta = ctui_wm_json_get(msg, "delta");
  const CTUI_WM_JSON *dim = ctui_wm_json_get(msg, "dimming");
  if (strcmp(cmd, "battery") == 0 && (value || delta)) {
    /* a brightness row: 0 % turns it off, anything else on at that level
     * (the bulbs' own floor is 10 %) */
    int v = value ? (int)ctui_wm_json_num(value, 0)
                  : (l->on ? l->dimming : 0) + (int)ctui_wm_json_num(delta, 0);
    v = clamp(v, 0, 100);
    if (v == 0) {
      l->on = 0;
      ctui_wm_buf_printf(&p, "\"state\":false");
    } else {
      l->on = 1;
      l->dimming = clamp(v, 10, 100);
      ctui_wm_buf_printf(&p, "\"state\":true,\"dimming\":%d", l->dimming);
    }
  } else if (strcmp(action, "toggle") == 0 || strcmp(action, "on") == 0 ||
             strcmp(action, "off") == 0) {
    l->on = strcmp(action, "toggle") == 0 ? !l->on : strcmp(action, "on") == 0;
    ctui_wm_buf_printf(&p, "\"state\":%s", l->on ? "true" : "false");
  } else if (strcmp(action, "set") == 0) {
    int r, g, b;
    const CTUI_WM_JSON *temp = ctui_wm_json_get(msg, "temp");
    const CTUI_WM_JSON *scene = ctui_wm_json_get(msg, "scene");
    const char *rgb = ctui_wm_json_str(ctui_wm_json_get(msg, "rgb"), NULL);
    l->on = 1;
    ctui_wm_buf_printf(&p, "\"state\":true");
    if (dim) {
      l->dimming = clamp((int)ctui_wm_json_num(dim, 100), 10, 100);
      ctui_wm_buf_printf(&p, ",\"dimming\":%d", l->dimming);
    }
    if (temp) {
      l->temp = clamp((int)ctui_wm_json_num(temp, 0), w->temp_min, w->temp_max);
      l->scene = 0;
      ctui_wm_buf_printf(&p, ",\"temp\":%d", l->temp);
    } else if (rgb && parse_rgb(rgb, &r, &g, &b) == 0) {
      l->temp = l->scene = 0;
      l->r = r, l->g = g, l->b = b;
      ctui_wm_buf_printf(&p, ",\"r\":%d,\"g\":%d,\"b\":%d", r, g, b);
    } else if (scene && ctui_wm_wiz_scene_name((int)ctui_wm_json_num(scene, 0))) {
      l->scene = (int)ctui_wm_json_num(scene, 0);
      ctui_wm_buf_printf(&p, ",\"sceneId\":%d", l->scene);
    }
  } else {
    return 0;
  }
  snprintf(out, cap, "{\"id\":1,\"method\":\"setPilot\",\"params\":{%s}}",
           p.s);
  free(p.s);
  *host = l->host;
  return 1;
}

/* --- the socket --- */

static void send_to(CTUI_WM_WIZ *w, const char *host, const char *text) {
  struct sockaddr_in sa = {.sin_family = AF_INET,
                           .sin_port = htons((unsigned short)w->port)};
  if (w->fd < 0 || inet_pton(AF_INET, host, &sa.sin_addr) != 1) {
    return;
  }
  if (sendto(w->fd, text, strlen(text), 0, (struct sockaddr *)&sa,
             sizeof sa) < 0 &&
      errno != EAGAIN) {
    ctui_logf(E_DBG, "[CTUI_WM:WIZ] - can't send to %s: %s\n", host,
              strerror(errno));
  }
}

static const char GET_PILOT[] = "{\"method\":\"getPilot\",\"params\":{}}";

static void poll_round(CTUI_WM_WIZ *w) {
  int changed = 0;
  for (int i = 0; i < w->count; i++) {
    CTUI_WM_WIZ_LIGHT *l = &w->lights[i];
    /* a reply clears it; this many rounds without one is offline */
    changed |= ++l->missed == CTUI_WM_WIZ_MISSES;
    send_to(w, l->host, GET_PILOT);
  }
  for (int i = 0; i < w->host_count; i++) {
    int known = 0;
    for (int k = 0; k < w->count; k++) {
      known |= strcmp(w->lights[k].host, w->hosts[i]) == 0;
    }
    if (!known) {
      send_to(w, w->hosts[i], GET_PILOT);
    }
  }
  if (changed && w->changed) {
    w->changed(w, w->userdata);
  }
}

int ctui_wm_wiz_open(CTUI_WM_WIZ *w, long now_ms) {
  w->fd = socket(AF_INET, SOCK_DGRAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
  if (w->fd < 0) {
    ctui_logf(E_WRN, "[CTUI_WM:WIZ] - no socket: %s\n", strerror(errno));
    return -1;
  }
  int on = 1;
  setsockopt(w->fd, SOL_SOCKET, SO_BROADCAST, &on, sizeof on);
  w->poll_at = now_ms;
  w->discover_at = now_ms;
  ctui_wm_wiz_tick(w, now_ms);
  return 0;
}

int ctui_wm_wiz_prepare(CTUI_WM_WIZ *w, struct pollfd *pfd) {
  if (w->fd < 0) {
    return 0;
  }
  *pfd = (struct pollfd){.fd = w->fd, .events = POLLIN};
  return 1;
}

void ctui_wm_wiz_dispatch(CTUI_WM_WIZ *w, const struct pollfd *pfd,
                          long now_ms) {
  (void)now_ms;
  if (!(pfd->revents & POLLIN)) {
    return;
  }
  int changed = 0;
  for (int k = 0; k < 64; k++) {
    char buf[2048];
    struct sockaddr_in from;
    socklen_t len = sizeof from;
    ssize_t n = recvfrom(w->fd, buf, sizeof buf - 1, 0,
                         (struct sockaddr *)&from, &len);
    if (n <= 0) {
      break;
    }
    buf[n] = '\0';
    char host[64];
    inet_ntop(AF_INET, &from.sin_addr, host, sizeof host);
    changed |= ctui_wm_wiz_reply(w, host, buf);
  }
  if (changed && w->changed) {
    w->changed(w, w->userdata);
  }
}

long ctui_wm_wiz_next_ms(const CTUI_WM_WIZ *w, long now_ms) {
  if (w->fd < 0) {
    return -1;
  }
  long at = w->poll_at < w->discover_at ? w->poll_at : w->discover_at;
  return at > now_ms ? at - now_ms : 0;
}

void ctui_wm_wiz_tick(CTUI_WM_WIZ *w, long now_ms) {
  if (w->fd < 0) {
    return;
  }
  if (now_ms >= w->discover_at) {
    for (int i = 0; i < w->discover_count; i++) {
      send_to(w, w->discover[i], GET_PILOT);
    }
    w->discover_at = now_ms + CTUI_WM_WIZ_DISCOVER_MS;
  }
  if (now_ms >= w->poll_at) {
    poll_round(w);
    w->poll_at = now_ms + w->poll_ms;
  }
}

int ctui_wm_wiz_send_command(CTUI_WM_WIZ *w, const CTUI_WM_JSON *msg) {
  char text[512];
  const char *host = NULL;
  if (!ctui_wm_wiz_command(w, msg, &host, text, sizeof text)) {
    return 0;
  }
  send_to(w, host, text);
  if (w->changed) {
    w->changed(w, w->userdata);
  }
  return 1;
}
