/* pidfd_send_signal, waitid(P_PIDFD) are Linux, not C11 */
#define _GNU_SOURCE

#include "services/vpn.h"

#include "base/spawn.h"
#include "json/json.h"

#include "ctui.h"

#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

/* status listen respawns after 0.5 s, 1 s, 2 s ... at most this: the
 * daemon's socket comes up a moment after its unit is "active" */
#define CTUI_WM_VPN_RESPAWN_MS 500
#define CTUI_WM_VPN_RESPAWN_MAX_MS 30000
/* a relay list that failed is tried again after this */
#define CTUI_WM_VPN_FETCH_RETRY_MS 2000

static const char CTUI_WM_VPN_FETCH[] =
    CTUI_WM_VPN_CLI " relay get && " CTUI_WM_VPN_CLI " relay list";

#define SYSTEMD "org.freedesktop.systemd1"
#define SYSTEMD_PATH "/org/freedesktop/systemd1"
#define SYSTEMD_MANAGER SYSTEMD ".Manager"
#define SYSTEMD_UNIT SYSTEMD ".Unit"

/* --- the store --- */

void ctui_wm_vpn_init(CTUI_WM_VPN *v) {
  *v = (CTUI_WM_VPN){.listen_pidfd = -1,
                     .listen_fd = -1,
                     .fetch_pidfd = -1,
                     .fetch_fd = -1,
                     .act_pidfd = -1,
                     .act_fd = -1};
  snprintf(v->relay_country, sizeof v->relay_country, "any");
}

static const char *str(const char *s) { return s ? s : ""; }

static void set(char **field, const char *value) {
  free(*field);
  *field = strdup(str(value));
}

static void notify(CTUI_WM_VPN *v) {
  if (v->changed) {
    v->changed(v, v->userdata);
  }
}

/* the message the widget shows: a refusal, a failure ("" clears it) */
static void say(CTUI_WM_VPN *v, const char *msg) {
  if (strcmp(str(v->message), msg) != 0) {
    set(&v->message, msg);
  }
  if (*msg) {
    ctui_logf(E_INF, "[CTUI_WM:VPN] - %s\n", msg);
  }
}

static void countries_free(CTUI_WM_VPN_COUNTRY *c, int count) {
  for (int i = 0; i < count; i++) {
    for (int j = 0; j < c[i].city_count; j++) {
      for (int k = 0; k < c[i].cities[j].relay_count; k++) {
        free(c[i].cities[j].relays[k].hostname);
        free(c[i].cities[j].relays[k].provider);
      }
      free(c[i].cities[j].relays);
      free(c[i].cities[j].code);
      free(c[i].cities[j].name);
    }
    free(c[i].cities);
    free(c[i].code);
    free(c[i].name);
  }
  free(c);
}

/* the tunnel forgotten: the daemon went down (or isn't up yet) */
static void tunnel_clear(CTUI_WM_VPN *v) {
  v->state[0] = '\0';
  set(&v->country, "");
  set(&v->city, "");
  set(&v->hostname, "");
  set(&v->cause, "");
  v->locked_down = 0;
}

int ctui_wm_vpn_status(CTUI_WM_VPN *v, const char *line) {
  char err[128];
  CTUI_JSON *doc = ctui_json_parse(line, err, sizeof err);
  const char *state = ctui_json_str(ctui_json_get(doc, "state"), NULL);
  static const char *const known[] = {"connected", "connecting", "disconnected",
                                      "disconnecting", "error"};
  int ok = 0;
  for (size_t i = 0; state && i < sizeof known / sizeof *known; i++) {
    ok = ok || strcmp(state, known[i]) == 0;
  }
  if (ok) {
    /* details: an object for most states, a string for disconnecting
     * ("nothing", "reconnect", "block") */
    const CTUI_JSON *details = ctui_json_get(doc, "details");
    const CTUI_JSON *loc = details && details->type == CTUI_JSON_OBJECT
                               ? ctui_json_get(details, "location")
                               : NULL;
    snprintf(v->state, sizeof v->state, "%s", state);
    /* the location of a disconnected tunnel is the machine's own (its
     * ISP's city): not an exit, not shown */
    int exit = strcmp(state, "disconnected") != 0 &&
               ctui_json_bool(ctui_json_get(loc, "mullvad_exit_ip"), 1);
    set(&v->country,
        exit ? ctui_json_str(ctui_json_get(loc, "country"), "") : "");
    set(&v->city, exit ? ctui_json_str(ctui_json_get(loc, "city"), "") : "");
    set(&v->hostname,
        exit ? ctui_json_str(ctui_json_get(loc, "hostname"), "") : "");
    set(&v->cause,
        ctui_json_str(ctui_json_get(ctui_json_get(details, "cause"), "reason"),
                      ""));
    if (details && details->type == CTUI_JSON_OBJECT) {
      v->locked_down = ctui_json_bool(ctui_json_get(details, "locked_down"), 0);
    }
  }
  ctui_json_free(doc);
  return ok ? 0 : -1;
}

/* "Name (code)" at s (up to end): the name and code cut out, 0; -1 if it
 * isn't that */
static int named(const char *s, const char *end, char **name, char **code) {
  const char *close = end;
  while (close > s && close[-1] == ' ') {
    close--;
  }
  if (close == s || close[-1] != ')') {
    return -1;
  }
  close--;
  const char *open = close;
  while (open > s && open[-1] != '(') {
    open--;
  }
  /* "Name (", and a code of letters/digits/dashes */
  if (open - s < 3 || open[-2] != ' ' || close == open || close - open > 7) {
    return -1;
  }
  for (const char *c = open; c < close; c++) {
    if (!(*c >= 'a' && *c <= 'z') && !(*c >= '0' && *c <= '9') && *c != '-') {
      return -1;
    }
  }
  *name = strndup(s, (size_t)(open - 2 - s));
  *code = strndup(open, (size_t)(close - open));
  return 0;
}

/* "Location: any | country CC | city CC CTY | hostname CC CTY HOST" */
static void constraint(CTUI_WM_VPN *v, const char *s) {
  char kind[16] = "", cc[8] = "", city[8] = "", host[32] = "";
  int n = sscanf(s, "%15s %7s %7s %31s", kind, cc, city, host);
  if (n >= 2 && strcmp(kind, "country") != 0 && strcmp(kind, "city") != 0 &&
      strcmp(kind, "hostname") != 0) {
    n = 0; /* a custom list, ...: shown as any */
  }
  snprintf(v->relay_country, sizeof v->relay_country, "%s",
           n >= 2 ? cc : "any");
  snprintf(v->relay_city, sizeof v->relay_city, "%s",
           n >= 3 && strcmp(kind, "country") != 0 ? city : "");
  snprintf(v->relay_host, sizeof v->relay_host, "%s",
           n >= 4 && strcmp(kind, "hostname") == 0 ? host : "");
}

/* "\t\tch-zrh-wg-001 (193.32.127.71, ...) - hosted by 31173
 * (Mullvad-owned)": the hostname (letters, digits, dashes up to the space)
 * under the last city, its provider and whether Mullvad owns it */
static void relay_line(CTUI_WM_VPN_COUNTRY *c, const char *s, const char *end) {
  if (!c->city_count) {
    return;
  }
  const char *e = s;
  while (e < end &&
         ((*e >= 'a' && *e <= 'z') || (*e >= '0' && *e <= '9') || *e == '-')) {
    e++;
  }
  if (e == s || e - s > 31 || (e < end && *e != ' ')) {
    return;
  }
  CTUI_WM_VPN_CITY *city = &c->cities[c->city_count - 1];
  CTUI_WM_VPN_RELAY *r =
      realloc(city->relays, (size_t)(city->relay_count + 1) * sizeof *r);
  if (!r) {
    return;
  }
  city->relays = r;
  r = &city->relays[city->relay_count++];
  r->hostname = strndup(s, (size_t)(e - s));
  /* "hosted by NAME (ownership)": the name up to " (" */
  static const char BY[] = " - hosted by ";
  const char *by = NULL;
  for (const char *p = e; p + sizeof BY - 1 <= end && !by; p++) {
    by = strncmp(p, BY, sizeof BY - 1) == 0 ? p + sizeof BY - 1 : NULL;
  }
  if (!by) {
    r->provider = strdup("");
    r->owned = 0;
    return;
  }
  const char *open = by;
  while (open < end && strncmp(open, " (", 2) != 0) {
    open++;
  }
  r->provider = strndup(by, (size_t)(open - by));
  r->owned = end - open > 15 && strncmp(open, " (Mullvad-owned)", 16) == 0;
}

int ctui_wm_vpn_relays(CTUI_WM_VPN *v, const char *text) {
  CTUI_WM_VPN_COUNTRY *list = NULL;
  int count = 0, cap = 0, located = 0;
  for (const char *s = text; s && *s;) {
    const char *eol = strchr(s, '\n');
    const char *end = eol ? eol : s + strlen(s);
    const char *at = s;
    while (at < end && *at == ' ') {
      at++;
    }
    if (!located && end - at > 9 && strncmp(at, "Location:", 9) == 0) {
      char buf[128];
      snprintf(buf, sizeof buf, "%.*s", (int)(end - at - 9), at + 9);
      constraint(v, buf);
      located = 1;
    } else if (s < end && *s != '\t' && *s != ' ') {
      char *name, *code;
      if (named(s, end, &name, &code) == 0) {
        if (count == cap) {
          cap = cap ? cap * 2 : 64;
          list = realloc(list, (size_t)cap * sizeof *list);
        }
        list[count++] = (CTUI_WM_VPN_COUNTRY){.code = code, .name = name};
      }
    } else if (count && end - s > 2 && s[0] == '\t' && s[1] == '\t') {
      relay_line(&list[count - 1], s + 2, end);
    } else if (count && *s == '\t' && end - s > 1 && s[1] != '\t') {
      /* "\tZurich (zrh) @ 47.37°N, ..." */
      const char *pos = strstr(s, " @ ");
      char *name, *code;
      if (pos && pos < end && named(s + 1, pos, &name, &code) == 0) {
        CTUI_WM_VPN_COUNTRY *c = &list[count - 1];
        c->cities =
            realloc(c->cities, (size_t)(c->city_count + 1) * sizeof *c->cities);
        c->cities[c->city_count++] =
            (CTUI_WM_VPN_CITY){.code = code, .name = name};
      }
    }
    s = eol ? eol + 1 : end;
  }
  if (count) {
    countries_free(v->countries, v->country_count);
    v->countries = list;
    v->country_count = count;
  } else {
    free(list);
  }
  return count;
}

static const CTUI_WM_VPN_COUNTRY *country_of(const CTUI_WM_VPN *v,
                                             const char *code) {
  for (int i = 0; i < v->country_count; i++) {
    if (strcmp(v->countries[i].code, code) == 0) {
      return &v->countries[i];
    }
  }
  return NULL;
}

const char *ctui_wm_vpn_shown(const CTUI_WM_VPN *v) {
  if (strcmp(v->daemon, "missing") == 0) {
    return "missing";
  }
  if (strcmp(v->daemon, "activating") == 0 ||
      strcmp(v->daemon, "reloading") == 0) {
    return "starting";
  }
  if (strcmp(v->daemon, "deactivating") == 0) {
    return "stopping";
  }
  if (strcmp(v->daemon, "active") != 0) {
    return "off";
  }
  if (v->stop_after) {
    return "stopping";
  }
  return v->state[0] ? v->state : "waiting";
}

static void json_str(CTUI_BUF *out, const char *key, const char *value) {
  ctui_buf_printf(out, "\"%s\":", key);
  ctui_json_quote(out, str(value));
}

void ctui_wm_vpn_json(const CTUI_WM_VPN *v, CTUI_BUF *out) {
  ctui_wm_vpn_json_with(v, NULL, out);
}

void ctui_wm_vpn_json_with(const CTUI_WM_VPN *v, const char *extra,
                           CTUI_BUF *out) {
  ctui_buf_printf(out, "{\"vpn\":{\"loaded\":%s,",
                  v->loaded ? "true" : "false");
  json_str(out, "shown", ctui_wm_vpn_shown(v));
  ctui_buf_add(out, ",", 1);
  json_str(out, "daemon", v->daemon);
  ctui_buf_add(out, ",", 1);
  json_str(out, "state", v->state);
  ctui_buf_add(out, ",\"location\":{", 13);
  json_str(out, "country", v->country);
  ctui_buf_add(out, ",", 1);
  json_str(out, "city", v->city);
  ctui_buf_add(out, ",", 1);
  json_str(out, "hostname", v->hostname);
  ctui_buf_add(out, "},", 2);
  json_str(out, "cause", v->cause);
  ctui_buf_printf(out, ",\"locked_down\":%s,\"relay\":{",
                  v->locked_down ? "true" : "false");
  json_str(out, "country", v->relay_country);
  ctui_buf_add(out, ",", 1);
  json_str(out, "city", v->relay_city);
  ctui_buf_add(out, ",", 1);
  json_str(out, "hostname", v->relay_host);
  ctui_buf_add(out, "},\"countries\":[", 15);
  for (int i = 0; i < v->country_count; i++) {
    const CTUI_WM_VPN_COUNTRY *c = &v->countries[i];
    ctui_buf_add(out, i ? ",{" : "{", i ? 2 : 1);
    json_str(out, "code", c->code);
    ctui_buf_add(out, ",", 1);
    json_str(out, "name", c->name);
    ctui_buf_add(out, ",\"cities\":[", 11);
    for (int j = 0; j < c->city_count; j++) {
      ctui_buf_add(out, j ? ",{" : "{", j ? 2 : 1);
      json_str(out, "code", c->cities[j].code);
      ctui_buf_add(out, ",", 1);
      json_str(out, "name", c->cities[j].name);
      ctui_buf_add(out, ",\"relays\":[", 11);
      for (int k = 0; k < c->cities[j].relay_count; k++) {
        const CTUI_WM_VPN_RELAY *r = &c->cities[j].relays[k];
        ctui_buf_add(out, k ? ",{" : "{", k ? 2 : 1);
        json_str(out, "hostname", r->hostname);
        ctui_buf_add(out, ",", 1);
        json_str(out, "provider", r->provider);
        ctui_buf_printf(out, ",\"owned\":%s}", r->owned ? "true" : "false");
      }
      ctui_buf_add(out, "]}", 2);
    }
    ctui_buf_add(out, "]}", 2);
  }
  ctui_buf_add(out, "],", 2);
  json_str(out, "message", v->message);
  if (extra && extra[0]) {
    ctui_buf_printf(out, ",%s", extra);
  }
  ctui_buf_add(out, "}}", 2);
}

/* --- the CLI's children --- */

static long now_ms(void) {
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return (long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

/* argv with stdout (and stderr: err_too) on a non-blocking pipe, in *fd;
 * a pidfd for it, or -1 */
static int run(const char *const argv[], int err_too, int *fd) {
  CTUI_WM_SPAWN s = {.argv = argv,
                     .env = (const char *[]){"LC_ALL=C", NULL},
                     .out = CTUI_WM_SPAWN_PIPE,
                     .err = err_too ? CTUI_WM_SPAWN_OUT : CTUI_WM_SPAWN_NULL,
                     .flags = CTUI_WM_SPAWN_TIED | CTUI_WM_SPAWN_PIDFD |
                              CTUI_WM_SPAWN_NONBLOCK};
  CTUI_WM_PROC p;
  if (ctui_wm_spawn(&s, &p) != 0) {
    *fd = -1;
    return -1;
  }
  *fd = p.out;
  return p.pidfd;
}

/* reads what's there into b (NULL: throw it away); 1 once it's EOF */
static int drain(int fd, CTUI_BUF *b) {
  char buf[4096];
  for (;;) {
    ssize_t n = read(fd, buf, sizeof buf);
    if (n > 0) {
      if (b) {
        ctui_buf_add(b, buf, (size_t)n);
      }
      continue;
    }
    return n == 0 || (errno != EAGAIN && errno != EINTR);
  }
}

/* the child's pipe closed; the child itself stopped and waited for
 * (term) or just let go of (it ended on its own) */
static void stop(int *pidfd, int *fd, int term) {
  if (*fd >= 0) {
    close(*fd);
    *fd = -1;
  }
  if (*pidfd >= 0) {
    if (term) {
      siginfo_t si;
      syscall(SYS_pidfd_send_signal, *pidfd, SIGTERM, NULL, 0);
      waitid(P_PIDFD, (id_t)*pidfd, &si, WEXITED);
    }
    close(*pidfd);
    *pidfd = -1;
  }
}

static void queue_drop(CTUI_WM_VPN *v) {
  for (int i = 0; i < v->queued; i++) {
    for (int j = 0; j < CTUI_WM_VPN_ARGS; j++) {
      free(v->queue[i][j]);
    }
  }
  memset(v->queue, 0, sizeof v->queue);
  v->queued = 0;
}

/* queues `mullvad args...` (NULL-terminated), replacing a queued run of
 * the same first word (connect/disconnect/reconnect are one kind: the
 * last asked wins) */
static int enqueue(CTUI_WM_VPN *v, const char *const *args) {
  static const char *const tunnel[] = {"connect", "disconnect", "reconnect"};
  int at = v->queued;
  for (int i = 0; i < v->queued; i++) {
    int same = strcmp(v->queue[i][1], args[0]) == 0;
    for (int t = 0; !same && t < 3; t++) {
      for (int u = 0; u < 3; u++) {
        same = same || (strcmp(v->queue[i][1], tunnel[t]) == 0 &&
                        strcmp(args[0], tunnel[u]) == 0);
      }
    }
    if (same) {
      at = i;
      for (int j = 0; j < CTUI_WM_VPN_ARGS; j++) {
        free(v->queue[i][j]);
        v->queue[i][j] = NULL;
      }
      break;
    }
  }
  if (at == CTUI_WM_VPN_QUEUE) {
    ctui_logf(E_WRN, "[CTUI_WM:VPN] - queue full, dropping %s\n", args[0]);
    return -1;
  }
  v->queue[at][0] = strdup(CTUI_WM_VPN_CLI);
  for (int n = 0; args[n] && n + 1 < CTUI_WM_VPN_ARGS - 1; n++) {
    v->queue[at][n + 1] = strdup(args[n]);
  }
  if (at == v->queued) {
    v->queued++;
  }
  return 0;
}

/* the daemon is up and has told us the tunnel's state: the CLI can work */
static int tunnel_ready(const CTUI_WM_VPN *v) {
  return v->started && v->have_cli && strcmp(v->daemon, "active") == 0 &&
         v->state[0];
}

static void unit_call(CTUI_WM_VPN *v, const char *method);

static void act_next(CTUI_WM_VPN *v) {
  if (v->act_fd >= 0) {
    return;
  }
  if (!v->queued) {
    if (v->stop_after &&
        (v->state[0] == '\0' || strcmp(v->state, "disconnected") == 0)) {
      v->stop_after = 0;
      unit_call(v, "StopUnit");
    }
    return;
  }
  if (!tunnel_ready(v)) {
    return;
  }
  char **args = v->queue[0];
  ctui_logf(E_INF, "[CTUI_WM:VPN] - mullvad %s %s %s %s\n", args[1],
            str(args[2]), str(args[3]), str(args[4]));
  v->act_relay = strcmp(args[1], "relay") == 0;
  v->act_out.len = 0;
  v->act_pidfd = run((const char *const *)args, 1, &v->act_fd);
  if (v->act_pidfd < 0) {
    ctui_logf(E_WRN, "[CTUI_WM:VPN] - can't run mullvad %s\n", args[1]);
  }
  for (int j = 0; j < CTUI_WM_VPN_ARGS; j++) {
    free(args[j]);
  }
  memmove(v->queue[0], v->queue[1],
          (size_t)(v->queued - 1) * sizeof v->queue[0]);
  v->queued--;
  memset(v->queue[v->queued], 0, sizeof v->queue[0]);
}

/* a run ended: its "Error: ..." line, if it printed one, for the widget */
static void act_done(CTUI_WM_VPN *v, long now) {
  stop(&v->act_pidfd, &v->act_fd, 0);
  ctui_buf_add(&v->act_out, "", 1);
  const char *e = strstr(v->act_out.s, "Error: ");
  if (e && (e == v->act_out.s || e[-1] == '\n')) {
    char line[200];
    snprintf(line, sizeof line, "mullvad: %.*s", (int)strcspn(e + 7, "\n"),
             e + 7);
    say(v, line);
    v->stop_after = 0; /* the disconnect before a stop failed: stay up */
    notify(v);
  }
  if (v->act_relay && !v->fetch_at_ms) {
    v->fetch_at_ms = now; /* the new constraint */
  }
}

static void listen_stop(CTUI_WM_VPN *v) {
  stop(&v->listen_pidfd, &v->listen_fd, 1);
  v->listen_line.len = 0;
}

static void listen_spawn(CTUI_WM_VPN *v) {
  static const char *const argv[] = {CTUI_WM_VPN_CLI, "status", "-j", "listen",
                                     NULL};
  v->listen_at_ms = 0;
  v->listen_line.len = 0;
  v->listen_pidfd = run(argv, 0, &v->listen_fd);
}

static void listen_read(CTUI_WM_VPN *v, long now) {
  int eof = drain(v->listen_fd, &v->listen_line);
  char *s = v->listen_line.s;
  size_t used = 0;
  int changed = 0;
  for (char *nl; s && (nl = memchr(s + used, '\n', v->listen_line.len - used));
       used = (size_t)(nl - s) + 1) {
    *nl = '\0';
    if (ctui_wm_vpn_status(v, s + used) == 0) {
      v->listen_fails = 0;
      changed = 1;
    }
  }
  if (used) {
    memmove(s, s + used, v->listen_line.len - used);
    v->listen_line.len -= used;
    s[v->listen_line.len] = '\0';
  }
  if (eof) {
    /* the daemon isn't listening yet, or restarted, or went */
    stop(&v->listen_pidfd, &v->listen_fd, 0);
    long delay = (long)CTUI_WM_VPN_RESPAWN_MS
                 << (v->listen_fails < 6 ? v->listen_fails : 6);
    if (delay > CTUI_WM_VPN_RESPAWN_MAX_MS) {
      delay = CTUI_WM_VPN_RESPAWN_MAX_MS;
    }
    v->listen_fails++;
    if (strcmp(v->daemon, "active") == 0) {
      v->listen_at_ms = now + delay;
      ctui_logf(v->listen_fails > 2 ? E_WRN : E_DBG,
                "[CTUI_WM:VPN] - mullvad status listen ended; again in "
                "%ldms\n",
                delay);
    }
    if (v->state[0]) {
      tunnel_clear(v);
      changed = 1;
    }
  }
  if (changed) {
    notify(v);
  }
}

static void fetch_done(CTUI_WM_VPN *v, long now) {
  stop(&v->fetch_pidfd, &v->fetch_fd, 0);
  ctui_buf_add(&v->fetch_out, "", 1);
  if (ctui_wm_vpn_relays(v, v->fetch_out.s) > 0) {
    notify(v);
  } else if (strcmp(v->daemon, "active") == 0) {
    v->fetch_at_ms = now + CTUI_WM_VPN_FETCH_RETRY_MS;
  }
}

/* --- the daemon (systemd) --- */

void ctui_wm_vpn_daemon(CTUI_WM_VPN *v, const char *state, long now) {
  int was = strcmp(v->daemon, "active") == 0;
  int first = !v->loaded;
  v->loaded = 1;
  if (strcmp(v->daemon, "missing") == 0 || strcmp(state, v->daemon) == 0) {
    if (first) {
      notify(v);
    }
    return;
  }
  ctui_logf(E_INF, "[CTUI_WM:VPN] - %s is %s\n", CTUI_WM_VPN_UNIT, state);
  snprintf(v->daemon, sizeof v->daemon, "%s", state);
  int up = strcmp(state, "active") == 0;
  if (up && !was) {
    v->listen_fails = 0;
    v->listen_at_ms = now;
    v->fetch_at_ms = now;
    say(v, "");
  } else if (!up && was) {
    listen_stop(v);
    stop(&v->fetch_pidfd, &v->fetch_fd, 1);
    v->listen_at_ms = v->fetch_at_ms = 0;
    queue_drop(v);
    v->stop_after = 0;
    tunnel_clear(v);
  }
  notify(v);
}

static int unit_reply_done(sd_bus_message *m, void *userdata,
                           sd_bus_error *err) {
  (void)err;
  CTUI_WM_VPN *v = userdata;
  const sd_bus_error *e = sd_bus_message_get_error(m);
  v->slots[3] = sd_bus_slot_unref(v->slots[3]);
  if (e) {
    char line[200];
    int denied =
        sd_bus_error_has_name(e, "org.freedesktop.DBus.Error.AccessDenied") ||
        sd_bus_error_has_name(
            e, "org.freedesktop.DBus.Error.InteractiveAuthorizationRequired");
    snprintf(line, sizeof line, "%s", denied ? "not authorized" : e->message);
    say(v, line);
    notify(v);
  }
  return 0;
}

/* StartUnit/StopUnit, polkit asking through our agent */
static void unit_call(CTUI_WM_VPN *v, const char *method) {
  sd_bus_message *m = NULL;
  int r =
      v->bus ? sd_bus_message_new_method_call(v->bus, &m, SYSTEMD, SYSTEMD_PATH,
                                              SYSTEMD_MANAGER, method)
             : -ENOTCONN;
  if (r >= 0) {
    sd_bus_message_set_allow_interactive_authorization(m, 1);
    r = sd_bus_message_append(m, "ss", CTUI_WM_VPN_UNIT, "replace");
  }
  if (r >= 0) {
    v->slots[3] = sd_bus_slot_unref(v->slots[3]);
    /* the password prompt waits for the user: give it time */
    r = sd_bus_call_async(v->bus, &v->slots[3], m, unit_reply_done, v,
                          120 * 1000000ULL);
  }
  sd_bus_message_unref(m);
  if (r < 0) {
    ctui_logf(E_WRN, "[CTUI_WM:VPN] - can't send %s: %s\n", method,
              strerror(-r));
    return;
  }
  ctui_logf(E_INF, "[CTUI_WM:VPN] - %s %s\n", method, CTUI_WM_VPN_UNIT);
}

/* a{sv} of the Unit interface: LoadState, ActiveState */
static void unit_props(CTUI_WM_VPN *v, sd_bus_message *m) {
  if (sd_bus_message_enter_container(m, 'a', "{sv}") < 0) {
    return;
  }
  char active[16] = "";
  int missing = 0;
  while (sd_bus_message_enter_container(m, 'e', "sv") > 0) {
    const char *key, *value;
    if (sd_bus_message_read(m, "s", &key) < 0) {
      return;
    }
    int load = strcmp(key, "LoadState") == 0;
    if ((load || strcmp(key, "ActiveState") == 0) &&
        sd_bus_message_read(m, "v", "s", &value) >= 0) {
      if (load) {
        missing =
            strcmp(value, "not-found") == 0 || strcmp(value, "masked") == 0 ||
            strcmp(value, "bad-setting") == 0 || strcmp(value, "error") == 0;
      } else {
        snprintf(active, sizeof active, "%s", value);
      }
    } else if (sd_bus_message_skip(m, "v") < 0) {
      return;
    }
    sd_bus_message_exit_container(m);
  }
  if (missing) {
    ctui_logf(E_INF, "[CTUI_WM:VPN] - no %s here\n", CTUI_WM_VPN_UNIT);
    ctui_wm_vpn_daemon(v, "missing", now_ms());
  } else if (active[0]) {
    ctui_wm_vpn_daemon(v, active, now_ms());
  }
}

static int on_unit_changed(sd_bus_message *m, void *userdata,
                           sd_bus_error *err) {
  (void)err;
  const char *iface;
  if (sd_bus_message_read(m, "s", &iface) >= 0 &&
      strcmp(iface, SYSTEMD_UNIT) == 0) {
    unit_props(userdata, m);
  }
  return 0;
}

static int props_reply(sd_bus_message *m, void *userdata, sd_bus_error *err) {
  (void)err;
  CTUI_WM_VPN *v = userdata;
  v->slots[2] = sd_bus_slot_unref(v->slots[2]);
  if (!sd_bus_message_is_method_error(m, NULL)) {
    unit_props(v, m);
  }
  return 0;
}

static int load_reply(sd_bus_message *m, void *userdata, sd_bus_error *err) {
  (void)err;
  CTUI_WM_VPN *v = userdata;
  v->slots[0] = sd_bus_slot_unref(v->slots[0]);
  const sd_bus_error *e = sd_bus_message_get_error(m);
  const char *path;
  if (e || sd_bus_message_read(m, "o", &path) < 0) {
    ctui_logf(E_INF, "[CTUI_WM:VPN] - no systemd to ask (%s)\n",
              e ? e->message : "bad reply");
    ctui_wm_vpn_daemon(v, "missing", now_ms());
    return 0;
  }
  snprintf(v->unit_path, sizeof v->unit_path, "%s", path);
  /* unit PropertiesChanged only go to subscribers */
  sd_bus_call_method_async(v->bus, NULL, SYSTEMD, SYSTEMD_PATH, SYSTEMD_MANAGER,
                           "Subscribe", NULL, NULL, "");
  sd_bus_match_signal(v->bus, &v->slots[1], SYSTEMD, v->unit_path,
                      "org.freedesktop.DBus.Properties", "PropertiesChanged",
                      on_unit_changed, v);
  sd_bus_call_method_async(v->bus, &v->slots[2], SYSTEMD, v->unit_path,
                           "org.freedesktop.DBus.Properties", "GetAll",
                           props_reply, v, "s", SYSTEMD_UNIT);
  return 0;
}

int ctui_wm_vpn_bus(CTUI_WM_VPN *v, sd_bus *bus) {
  v->bus = bus;
  if (strcmp(v->daemon, "missing") == 0) {
    return 0; /* no CLI: nothing to start */
  }
  /* LoadUnit rather than GetUnit: it answers for a unit that isn't
   * loaded right now, too */
  int r = sd_bus_call_method_async(bus, &v->slots[0], SYSTEMD, SYSTEMD_PATH,
                                   SYSTEMD_MANAGER, "LoadUnit", load_reply, v,
                                   "s", CTUI_WM_VPN_UNIT);
  if (r < 0) {
    ctui_logf(E_ERR, "[CTUI_WM:VPN] - can't ask systemd: %s\n", strerror(-r));
    v->bus = NULL;
    return -1;
  }
  return 0;
}

/* --- the user's commands --- */

static int valid_code(const char *s, size_t max) {
  size_t n = strlen(s);
  for (size_t i = 0; i < n; i++) {
    if (!(s[i] >= 'a' && s[i] <= 'z') && !(s[i] >= '0' && s[i] <= '9')) {
      return 0;
    }
  }
  return n > 0 && n <= max;
}

static int location(CTUI_WM_VPN *v, const char *country, const char *city,
                    const char *host) {
  if (strcmp(country, "any") == 0) {
    city = host = "";
  } else {
    const CTUI_WM_VPN_COUNTRY *c =
        valid_code(country, 3) ? country_of(v, country) : NULL;
    int found = c && !*city && !*host;
    for (int i = 0; c && *city && i < c->city_count; i++) {
      const CTUI_WM_VPN_CITY *t = &c->cities[i];
      if (strcmp(t->code, city) != 0) {
        continue;
      }
      found = found || !*host;
      for (int k = 0; *host && k < t->relay_count; k++) {
        found = found || strcmp(t->relays[k].hostname, host) == 0;
      }
    }
    if (!found) {
      return -1;
    }
  }
  const char *args[] = {"relay",
                        "set",
                        "location",
                        country,
                        *city ? city : NULL,
                        *city && *host ? host : NULL,
                        NULL};
  if (enqueue(v, args) != 0) {
    return -1;
  }
  /* shown at once; the fetch after the run says what Mullvad made of it */
  snprintf(v->relay_country, sizeof v->relay_country, "%s", country);
  snprintf(v->relay_city, sizeof v->relay_city, "%s", city);
  snprintf(v->relay_host, sizeof v->relay_host, "%s", host);
  return 0;
}

int ctui_wm_vpn_command(CTUI_WM_VPN *v, const char *action, const char *country,
                        const char *city, const char *host) {
  int active = strcmp(v->daemon, "active") == 0;
  /* a connect while it starts waits for it (act_next) */
  int up = active || strcmp(v->daemon, "activating") == 0;
  int r = -1;
  say(v, "");
  if (strcmp(v->daemon, "missing") == 0 || !v->loaded) {
    r = -1;
  } else if (strcmp(action, "on") == 0) {
    if (!active && strcmp(v->daemon, "activating") != 0) {
      unit_call(v, "StartUnit");
      r = 0;
    }
  } else if (strcmp(action, "off") == 0) {
    if (v->locked_down) {
      say(v, "lockdown mode is on: the daemon stays up (its firewall "
             "rules would outlive it)");
    } else if (active && v->state[0] && strcmp(v->state, "disconnected") != 0) {
      /* as Mullvad's own shutdown does: the tunnel down first */
      static const char *const args[] = {"disconnect", NULL};
      r = enqueue(v, args);
      v->stop_after = r == 0;
    } else if (active || strcmp(v->daemon, "activating") == 0) {
      queue_drop(v);
      unit_call(v, "StopUnit");
      r = 0;
    }
  } else if (strcmp(action, "connect") == 0 ||
             strcmp(action, "disconnect") == 0 ||
             strcmp(action, "reconnect") == 0) {
    const char *args[] = {action, NULL};
    r = up && !v->stop_after ? enqueue(v, args) : -1;
  } else if (strcmp(action, "location") == 0) {
    r = up && !v->stop_after ? location(v, country, city, host) : -1;
  }
  if (r == 0) {
    act_next(v);
  }
  notify(v);
  return r;
}

/* --- the loop --- */

/* whether CTUI_WM_VPN_CLI is an executable on $PATH */
static int have_cli(void) {
  const char *path = getenv("PATH");
  for (const char *p = path ? path : "/usr/bin:/bin"; *p;) {
    size_t len = strcspn(p, ":");
    char file[4200];
    snprintf(file, sizeof file, "%.*s/%s", (int)len, p, CTUI_WM_VPN_CLI);
    if (len && access(file, X_OK) == 0) {
      return 1;
    }
    p += len + (p[len] == ':');
  }
  return 0;
}

int ctui_wm_vpn_start(CTUI_WM_VPN *v) {
  v->started = 1;
  v->have_cli = have_cli();
  if (!v->have_cli) {
    ctui_logf(E_INF, "[CTUI_WM:VPN] - no %s on PATH: the VPN stays off\n",
              CTUI_WM_VPN_CLI);
    ctui_wm_vpn_daemon(v, "missing", 0);
    return -1;
  }
  return 0;
}

void ctui_wm_vpn_free(CTUI_WM_VPN *v) {
  for (size_t i = 0; i < sizeof v->slots / sizeof *v->slots; i++) {
    v->slots[i] = sd_bus_slot_unref(v->slots[i]);
  }
  listen_stop(v);
  stop(&v->fetch_pidfd, &v->fetch_fd, 1);
  stop(&v->act_pidfd, &v->act_fd, 1);
  free(v->listen_line.s);
  free(v->fetch_out.s);
  free(v->act_out.s);
  queue_drop(v);
  countries_free(v->countries, v->country_count);
  free(v->country);
  free(v->city);
  free(v->hostname);
  free(v->cause);
  free(v->message);
  ctui_wm_vpn_init(v);
}

int ctui_wm_vpn_prepare(CTUI_WM_VPN *v, struct pollfd *pfds, int cap) {
  int n = 0;
  int fds[] = {v->listen_fd, v->fetch_fd, v->act_fd};
  for (int i = 0; i < 3 && n < cap; i++) {
    if (fds[i] >= 0) {
      pfds[n++] = (struct pollfd){.fd = fds[i], .events = POLLIN};
    }
  }
  return n;
}

void ctui_wm_vpn_dispatch(CTUI_WM_VPN *v, const struct pollfd *pfds, int n,
                          long now) {
  for (int i = 0; i < n; i++) {
    if (!pfds[i].revents) {
      continue;
    }
    if (pfds[i].fd == v->listen_fd) {
      listen_read(v, now);
    } else if (pfds[i].fd == v->fetch_fd) {
      if (drain(v->fetch_fd, &v->fetch_out)) {
        fetch_done(v, now);
      }
    } else if (pfds[i].fd == v->act_fd && drain(v->act_fd, &v->act_out)) {
      act_done(v, now);
    }
  }
  act_next(v);
}

/* the timers tick() would act on now, as the loop must see them */
long ctui_wm_vpn_next_ms(const CTUI_WM_VPN *v, long now) {
  long next = -1;
  if (!v->started || !v->have_cli || strcmp(v->daemon, "active") != 0) {
    return -1;
  }
  long at[] = {v->listen_fd < 0 ? v->listen_at_ms : 0,
               v->fetch_fd < 0 && v->state[0] ? v->fetch_at_ms : 0};
  for (int i = 0; i < 2; i++) {
    if (at[i]) {
      long in = at[i] > now ? at[i] - now : 0;
      next = next < 0 || in < next ? in : next;
    }
  }
  return next;
}

void ctui_wm_vpn_tick(CTUI_WM_VPN *v, long now) {
  if (!v->started || !v->have_cli || strcmp(v->daemon, "active") != 0) {
    return;
  }
  if (v->listen_fd < 0 && v->listen_at_ms && now >= v->listen_at_ms) {
    listen_spawn(v);
    if (v->listen_pidfd < 0) {
      v->listen_at_ms = now + CTUI_WM_VPN_RESPAWN_MAX_MS;
    }
  }
  /* the list waits for the socket: the listener having said something */
  if (v->fetch_fd < 0 && v->fetch_at_ms && now >= v->fetch_at_ms &&
      v->state[0]) {
    static const char *const argv[] = {"/bin/sh", "-c", CTUI_WM_VPN_FETCH,
                                       NULL};
    v->fetch_at_ms = 0;
    v->fetch_out.len = 0;
    v->fetch_pidfd = run(argv, 0, &v->fetch_fd);
    if (v->fetch_pidfd < 0) {
      v->fetch_at_ms = now + CTUI_WM_VPN_FETCH_RETRY_MS;
    }
  }
  act_next(v);
}
