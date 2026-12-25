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

void ctui_wm_vpn_init(CTUI_WM_VPN *vpn) {
  *vpn = (CTUI_WM_VPN){.listen_pidfd = -1,
                       .listen_fd = -1,
                       .fetch_pidfd = -1,
                       .fetch_fd = -1,
                       .act_pidfd = -1,
                       .act_fd = -1};
  snprintf(vpn->relay_country, sizeof vpn->relay_country, "any");
}

static const char *str(const char *text) { return text ? text : ""; }

static void set(char **field, const char *value) {
  free(*field);
  *field = strdup(str(value));
}

static void notify(CTUI_WM_VPN *vpn) {
  if (vpn->changed) {
    vpn->changed(vpn, vpn->userdata);
  }
}

/* the message the widget shows: a refusal, a failure ("" clears it) */
static void say(CTUI_WM_VPN *vpn, const char *msg) {
  if (strcmp(str(vpn->message), msg) != 0) {
    set(&vpn->message, msg);
  }

  if (*msg) {
    ctui_logf(E_INF, "[CTUI_WM:VPN] - %s\n", msg);
  }
}

static void countries_free(CTUI_WM_VPN_COUNTRY *country, int count) {
  for (int i = 0; i < count; i++) {
    for (int j = 0; j < country[i].city_count; j++) {
      for (int k = 0; k < country[i].cities[j].relay_count; k++) {
        free(country[i].cities[j].relays[k].hostname);
        free(country[i].cities[j].relays[k].provider);
      }

      free(country[i].cities[j].relays);
      free(country[i].cities[j].code);
      free(country[i].cities[j].name);
    }

    free(country[i].cities);
    free(country[i].code);
    free(country[i].name);
  }

  free(country);
}

/* the tunnel forgotten: the daemon went down (or isn't up yet) */
static void tunnel_clear(CTUI_WM_VPN *vpn) {
  vpn->state[0] = '\0';
  set(&vpn->country, "");
  set(&vpn->city, "");
  set(&vpn->hostname, "");
  set(&vpn->cause, "");
  vpn->locked_down = 0;
}

int ctui_wm_vpn_status(CTUI_WM_VPN *vpn, const char *line) {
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
    snprintf(vpn->state, sizeof vpn->state, "%s", state);
    /* the location of a disconnected tunnel is the machine's own (its
     * ISP's city): not an exit, not shown */
    int exit = strcmp(state, "disconnected") != 0 &&
               ctui_json_bool(ctui_json_get(loc, "mullvad_exit_ip"), 1);

    set(&vpn->country,
        exit ? ctui_json_str(ctui_json_get(loc, "country"), "") : "");
    set(&vpn->city, exit ? ctui_json_str(ctui_json_get(loc, "city"), "") : "");
    set(&vpn->hostname,
        exit ? ctui_json_str(ctui_json_get(loc, "hostname"), "") : "");
    set(&vpn->cause,
        ctui_json_str(ctui_json_get(ctui_json_get(details, "cause"), "reason"),
                      ""));

    if (details && details->type == CTUI_JSON_OBJECT) {
      vpn->locked_down =
          ctui_json_bool(ctui_json_get(details, "locked_down"), 0);
    }
  }

  ctui_json_free(doc);
  return ok ? 0 : -1;
}

/* "Name (code)" at `text` (up to end): the name and code cut out, 0; -1 if it
 * isn't that */
static int named(const char *text, const char *end, char **name, char **code) {
  const char *close = end;
  while (close > text && close[-1] == ' ') {
    close--;
  }

  if (close == text || close[-1] != ')') {
    return -1;
  }

  close--;
  const char *open = close;

  while (open > text && open[-1] != '(') {
    open--;
  }

  /* "Name (", and a code of letters/digits/dashes */
  if (open - text < 3 || open[-2] != ' ' || close == open || close - open > 7) {
    return -1;
  }

  for (const char *c = open; c < close; c++) {
    if (!(*c >= 'a' && *c <= 'z') && !(*c >= '0' && *c <= '9') && *c != '-') {
      return -1;
    }
  }

  *name = strndup(text, (size_t)(open - 2 - text));
  *code = strndup(open, (size_t)(close - open));
  return 0;
}

/* "Location: any | country CC | city CC CTY | hostname CC CTY HOST" */
static void constraint(CTUI_WM_VPN *vpn, const char *text) {
  char kind[16] = "";
  char cc[8] = "";
  char city[8] = "";
  char host[32] = "";
  int count = sscanf(text, "%15s %7s %7s %31s", kind, cc, city, host);

  if (count >= 2 && strcmp(kind, "country") != 0 && strcmp(kind, "city") != 0 &&
      strcmp(kind, "hostname") != 0) {
    count = 0; /* a custom list, ...: shown as any */
  }

  snprintf(vpn->relay_country, sizeof vpn->relay_country, "%s",
           count >= 2 ? cc : "any");
  snprintf(vpn->relay_city, sizeof vpn->relay_city, "%s",
           count >= 3 && strcmp(kind, "country") != 0 ? city : "");
  snprintf(vpn->relay_host, sizeof vpn->relay_host, "%s",
           count >= 4 && strcmp(kind, "hostname") == 0 ? host : "");
}

/* "\t\tch-zrh-wg-001 (193.32.127.71, ...) - hosted by 31173
 * (Mullvad-owned)": the hostname (letters, digits, dashes up to the space)
 * under the last city, its provider and whether Mullvad owns it */
static void relay_line(CTUI_WM_VPN_COUNTRY *country, const char *text,
                       const char *end) {
  if (!country->city_count) {
    return;
  }

  const char *line_end = text;
  while (line_end < end &&
         ((*line_end >= 'a' && *line_end <= 'z') ||
          (*line_end >= '0' && *line_end <= '9') || *line_end == '-')) {
    line_end++;
  }

  if (line_end == text || line_end - text > 31 ||
      (line_end < end && *line_end != ' ')) {
    return;
  }

  CTUI_WM_VPN_CITY *city = &country->cities[country->city_count - 1];
  CTUI_WM_VPN_RELAY *relay =
      realloc(city->relays, (size_t)(city->relay_count + 1) * sizeof *relay);

  if (!relay) {
    return;
  }

  city->relays = relay;
  relay = &city->relays[city->relay_count++];
  relay->hostname = strndup(text, (size_t)(line_end - text));
  /* "hosted by NAME (ownership)": the name up to " (" */
  static const char HOSTED_BY[] = " - hosted by ";
  const char *by = NULL;

  for (const char *cur = line_end; cur + sizeof HOSTED_BY - 1 <= end && !by;
       cur++) {
    by = strncmp(cur, HOSTED_BY, sizeof HOSTED_BY - 1) == 0
             ? cur + sizeof HOSTED_BY - 1
             : NULL;
  }

  if (!by) {
    relay->provider = strdup("");
    relay->owned = 0;
    return;
  }

  const char *open = by;
  while (open < end && strncmp(open, " (", 2) != 0) {
    open++;
  }

  relay->provider = strndup(by, (size_t)(open - by));
  relay->owned = end - open > 15 && strncmp(open, " (Mullvad-owned)", 16) == 0;
}

int ctui_wm_vpn_relays(CTUI_WM_VPN *vpn, const char *text) {
  CTUI_WM_VPN_COUNTRY *list = NULL;
  int count = 0;
  int cap = 0;
  int located = 0;

  for (const char *input = text; input && *input;) {
    const char *eol = strchr(input, '\n');
    const char *end = eol ? eol : input + strlen(input);
    const char *at = input;

    while (at < end && *at == ' ') {
      at++;
    }

    if (!located && end - at > 9 && strncmp(at, "Location:", 9) == 0) {
      char buf[128];
      snprintf(buf, sizeof buf, "%.*s", (int)(end - at - 9), at + 9);
      constraint(vpn, buf);
      located = 1;
    }

    else if (input < end && *input != '\t' && *input != ' ') {
      char *name;
      char *code;

      if (named(input, end, &name, &code) == 0) {
        if (count == cap) {
          cap = cap ? cap * 2 : 64;
          list = realloc(list, (size_t)cap * sizeof *list);
        }

        list[count++] = (CTUI_WM_VPN_COUNTRY){.code = code, .name = name};
      }
    }

    else if (count && end - input > 2 && input[0] == '\t' && input[1] == '\t') {
      relay_line(&list[count - 1], input + 2, end);
    }

    else if (count && *input == '\t' && end - input > 1 && input[1] != '\t') {
      /* "\tZurich (zrh) @ 47.37°N, ..." */
      const char *pos = strstr(input, " @ ");
      char *name;
      char *code;

      if (pos && pos < end && named(input + 1, pos, &name, &code) == 0) {
        CTUI_WM_VPN_COUNTRY *country = &list[count - 1];
        country->cities =
            realloc(country->cities, (size_t)(country->city_count + 1) *
                                         sizeof *country->cities);
        country->cities[country->city_count++] =
            (CTUI_WM_VPN_CITY){.code = code, .name = name};
      }
    }

    input = eol ? eol + 1 : end;
  }

  if (count) {
    countries_free(vpn->countries, vpn->country_count);
    vpn->countries = list;
    vpn->country_count = count;
  }

  else {
    free(list);
  }

  return count;
}

static const CTUI_WM_VPN_COUNTRY *country_of(const CTUI_WM_VPN *vpn,
                                             const char *code) {
  for (int i = 0; i < vpn->country_count; i++) {
    if (strcmp(vpn->countries[i].code, code) == 0) {
      return &vpn->countries[i];
    }
  }

  return NULL;
}

const char *ctui_wm_vpn_shown(const CTUI_WM_VPN *vpn) {
  if (strcmp(vpn->daemon, "missing") == 0) {
    return "missing";
  }

  if (strcmp(vpn->daemon, "activating") == 0 ||
      strcmp(vpn->daemon, "reloading") == 0) {
    return "starting";
  }

  if (strcmp(vpn->daemon, "deactivating") == 0) {
    return "stopping";
  }

  if (strcmp(vpn->daemon, "active") != 0) {
    return "off";
  }

  if (vpn->stop_after) {
    return "stopping";
  }

  return vpn->state[0] ? vpn->state : "waiting";
}

static void json_str(CTUI_BUF *out, const char *key, const char *value) {
  ctui_buf_printf(out, "\"%s\":", key);
  ctui_json_quote(out, str(value));
}

void ctui_wm_vpn_json(const CTUI_WM_VPN *vpn, CTUI_BUF *out) {
  ctui_wm_vpn_json_with(vpn, NULL, out);
}

void ctui_wm_vpn_json_with(const CTUI_WM_VPN *vpn, const char *extra,
                           CTUI_BUF *out) {
  ctui_buf_printf(out, "{\"vpn\":{\"loaded\":%s,",
                  vpn->loaded ? "true" : "false");
  json_str(out, "shown", ctui_wm_vpn_shown(vpn));
  ctui_buf_add(out, ",", 1);
  json_str(out, "daemon", vpn->daemon);
  ctui_buf_add(out, ",", 1);
  json_str(out, "state", vpn->state);
  ctui_buf_add(out, ",\"location\":{", 13);
  json_str(out, "country", vpn->country);
  ctui_buf_add(out, ",", 1);
  json_str(out, "city", vpn->city);
  ctui_buf_add(out, ",", 1);
  json_str(out, "hostname", vpn->hostname);
  ctui_buf_add(out, "},", 2);
  json_str(out, "cause", vpn->cause);
  ctui_buf_printf(out, ",\"locked_down\":%s,\"relay\":{",
                  vpn->locked_down ? "true" : "false");
  json_str(out, "country", vpn->relay_country);
  ctui_buf_add(out, ",", 1);
  json_str(out, "city", vpn->relay_city);
  ctui_buf_add(out, ",", 1);
  json_str(out, "hostname", vpn->relay_host);
  ctui_buf_add(out, "},\"countries\":[", 15);

  for (int i = 0; i < vpn->country_count; i++) {
    const CTUI_WM_VPN_COUNTRY *vpn_country = &vpn->countries[i];
    ctui_buf_add(out, i ? ",{" : "{", i ? 2 : 1);
    json_str(out, "code", vpn_country->code);
    ctui_buf_add(out, ",", 1);
    json_str(out, "name", vpn_country->name);
    ctui_buf_add(out, ",\"cities\":[", 11);

    for (int j = 0; j < vpn_country->city_count; j++) {
      ctui_buf_add(out, j ? ",{" : "{", j ? 2 : 1);
      json_str(out, "code", vpn_country->cities[j].code);
      ctui_buf_add(out, ",", 1);
      json_str(out, "name", vpn_country->cities[j].name);
      ctui_buf_add(out, ",\"relays\":[", 11);

      for (int k = 0; k < vpn_country->cities[j].relay_count; k++) {
        const CTUI_WM_VPN_RELAY *relay = &vpn_country->cities[j].relays[k];
        ctui_buf_add(out, k ? ",{" : "{", k ? 2 : 1);
        json_str(out, "hostname", relay->hostname);
        ctui_buf_add(out, ",", 1);
        json_str(out, "provider", relay->provider);
        ctui_buf_printf(out, ",\"owned\":%s}", relay->owned ? "true" : "false");
      }

      ctui_buf_add(out, "]}", 2);
    }

    ctui_buf_add(out, "]}", 2);
  }

  ctui_buf_add(out, "],", 2);
  json_str(out, "message", vpn->message);

  if (extra && extra[0]) {
    ctui_buf_printf(out, ",%s", extra);
  }

  ctui_buf_add(out, "}}", 2);
}

/* --- the CLI's children --- */

static long now_ms(void) {
  struct timespec now;
  clock_gettime(CLOCK_MONOTONIC, &now);
  return (long)now.tv_sec * 1000 + now.tv_nsec / 1000000;
}

/* argv with stdout (and stderr: err_too) on a non-blocking pipe, in *fd;
 * a pidfd for it, or -1 */
static int run(const char *const argv[], int err_too, int *fd) {
  CTUI_WM_SPAWN spawn = {.argv = argv,
                         .env = (const char *[]){"LC_ALL=C", NULL},
                         .out = CTUI_WM_SPAWN_PIPE,
                         .err =
                             err_too ? CTUI_WM_SPAWN_OUT : CTUI_WM_SPAWN_NULL,
                         .flags = CTUI_WM_SPAWN_TIED | CTUI_WM_SPAWN_PIDFD |
                                  CTUI_WM_SPAWN_NONBLOCK};
  CTUI_WM_PROC proc;

  if (ctui_wm_spawn(&spawn, &proc) != 0) {
    *fd = -1;
    return -1;
  }

  *fd = proc.out;
  return proc.pidfd;
}

/* reads what's there into b (NULL: throw it away); 1 once it's EOF */
static int drain(int fd, CTUI_BUF *out_buf) {
  char buf[4096];
  for (;;) {
    ssize_t got = read(fd, buf, sizeof buf);
    if (got > 0) {
      if (out_buf) {
        ctui_buf_add(out_buf, buf, (size_t)got);
      }

      continue;
    }

    return got == 0 || (errno != EAGAIN && errno != EINTR);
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
      siginfo_t info;
      syscall(SYS_pidfd_send_signal, *pidfd, SIGTERM, NULL, 0);
      waitid(P_PIDFD, (id_t)*pidfd, &info, WEXITED);
    }

    close(*pidfd);
    *pidfd = -1;
  }
}

static void queue_drop(CTUI_WM_VPN *vpn) {
  for (int i = 0; i < vpn->queued; i++) {
    for (int j = 0; j < CTUI_WM_VPN_ARGS; j++) {
      free(vpn->queue[i][j]);
    }
  }

  memset(vpn->queue, 0, sizeof vpn->queue);
  vpn->queued = 0;
}

/* queues `mullvad args...` (NULL-terminated), replacing a queued run of
 * the same first word (connect/disconnect/reconnect are one kind: the
 * last asked wins) */
static int enqueue(CTUI_WM_VPN *vpn, const char *const *args) {
  static const char *const tunnel[] = {"connect", "disconnect", "reconnect"};
  int at = vpn->queued;

  for (int i = 0; i < vpn->queued; i++) {
    int same = strcmp(vpn->queue[i][1], args[0]) == 0;
    for (int tail_at = 0; !same && tail_at < 3; tail_at++) {
      for (int used_at = 0; used_at < 3; used_at++) {
        same = same || (strcmp(vpn->queue[i][1], tunnel[tail_at]) == 0 &&
                        strcmp(args[0], tunnel[used_at]) == 0);
      }
    }

    if (same) {
      at = i;
      for (int j = 0; j < CTUI_WM_VPN_ARGS; j++) {
        free(vpn->queue[i][j]);
        vpn->queue[i][j] = NULL;
      }

      break;
    }
  }

  if (at == CTUI_WM_VPN_QUEUE) {
    ctui_logf(E_WRN, "[CTUI_WM:VPN] - queue full, dropping %s\n", args[0]);
    return -1;
  }

  vpn->queue[at][0] = strdup(CTUI_WM_VPN_CLI);
  for (int count = 0; args[count] && count + 1 < CTUI_WM_VPN_ARGS - 1;
       count++) {
    vpn->queue[at][count + 1] = strdup(args[count]);
  }

  if (at == vpn->queued) {
    vpn->queued++;
  }

  return 0;
}

/* the daemon is up and has told us the tunnel's state: the CLI can work */
static int tunnel_ready(const CTUI_WM_VPN *vpn) {
  return vpn->started && vpn->have_cli && strcmp(vpn->daemon, "active") == 0 &&
         vpn->state[0];
}

static void unit_call(CTUI_WM_VPN *vpn, const char *method);

static void act_next(CTUI_WM_VPN *vpn) {
  if (vpn->act_fd >= 0) {
    return;
  }

  if (!vpn->queued) {
    if (vpn->stop_after &&
        (vpn->state[0] == '\0' || strcmp(vpn->state, "disconnected") == 0)) {
      vpn->stop_after = 0;
      unit_call(vpn, "StopUnit");
    }

    return;
  }

  if (!tunnel_ready(vpn)) {
    return;
  }

  char **args = vpn->queue[0];
  ctui_logf(E_INF, "[CTUI_WM:VPN] - mullvad %s %s %s %s\n", args[1],
            str(args[2]), str(args[3]), str(args[4]));
  vpn->act_relay = strcmp(args[1], "relay") == 0;
  vpn->act_out.len = 0;
  vpn->act_pidfd = run((const char *const *)args, 1, &vpn->act_fd);

  if (vpn->act_pidfd < 0) {
    ctui_logf(E_WRN, "[CTUI_WM:VPN] - can't run mullvad %s\n", args[1]);
  }

  for (int j = 0; j < CTUI_WM_VPN_ARGS; j++) {
    free(args[j]);
  }

  memmove(vpn->queue[0], vpn->queue[1],
          (size_t)(vpn->queued - 1) * sizeof vpn->queue[0]);
  vpn->queued--;
  memset(vpn->queue[vpn->queued], 0, sizeof vpn->queue[0]);
}

/* a run ended: its "Error: ..." line, if it printed one, for the widget */
static void act_done(CTUI_WM_VPN *vpn, long now) {
  stop(&vpn->act_pidfd, &vpn->act_fd, 0);
  ctui_buf_add(&vpn->act_out, "", 1);
  const char *end = strstr(vpn->act_out.s, "Error: ");

  if (end && (end == vpn->act_out.s || end[-1] == '\n')) {
    char line[200];
    snprintf(line, sizeof line, "mullvad: %.*s", (int)strcspn(end + 7, "\n"),
             end + 7);
    say(vpn, line);
    vpn->stop_after = 0; /* the disconnect before a stop failed: stay up */
    notify(vpn);
  }

  if (vpn->act_relay && !vpn->fetch_at_ms) {
    vpn->fetch_at_ms = now; /* the new constraint */
  }
}

static void listen_stop(CTUI_WM_VPN *vpn) {
  stop(&vpn->listen_pidfd, &vpn->listen_fd, 1);
  vpn->listen_line.len = 0;
}

static void listen_spawn(CTUI_WM_VPN *vpn) {
  static const char *const argv[] = {CTUI_WM_VPN_CLI, "status", "-j", "listen",
                                     NULL};
  vpn->listen_at_ms = 0;
  vpn->listen_line.len = 0;
  vpn->listen_pidfd = run(argv, 0, &vpn->listen_fd);
}

static void listen_read(CTUI_WM_VPN *vpn, long now) {
  int eof = drain(vpn->listen_fd, &vpn->listen_line);
  char *text = vpn->listen_line.s;
  size_t used = 0;
  int changed = 0;

  for (char *newline; text && (newline = memchr(text + used, '\n',
                                                vpn->listen_line.len - used));
       used = (size_t)(newline - text) + 1) {
    *newline = '\0';
    if (ctui_wm_vpn_status(vpn, text + used) == 0) {
      vpn->listen_fails = 0;
      changed = 1;
    }
  }

  if (used) {
    memmove(text, text + used, vpn->listen_line.len - used);
    vpn->listen_line.len -= used;
    text[vpn->listen_line.len] = '\0';
  }

  if (eof) {
    /* the daemon isn't listening yet, or restarted, or went */
    stop(&vpn->listen_pidfd, &vpn->listen_fd, 0);
    long delay = (long)CTUI_WM_VPN_RESPAWN_MS
                 << (vpn->listen_fails < 6 ? vpn->listen_fails : 6);

    if (delay > CTUI_WM_VPN_RESPAWN_MAX_MS) {
      delay = CTUI_WM_VPN_RESPAWN_MAX_MS;
    }

    vpn->listen_fails++;
    if (strcmp(vpn->daemon, "active") == 0) {
      vpn->listen_at_ms = now + delay;
      ctui_logf(vpn->listen_fails > 2 ? E_WRN : E_DBG,
                "[CTUI_WM:VPN] - mullvad status listen ended; again in "
                "%ldms\n",
                delay);
    }

    if (vpn->state[0]) {
      tunnel_clear(vpn);
      changed = 1;
    }
  }

  if (changed) {
    notify(vpn);
  }
}

static void fetch_done(CTUI_WM_VPN *vpn, long now) {
  stop(&vpn->fetch_pidfd, &vpn->fetch_fd, 0);
  ctui_buf_add(&vpn->fetch_out, "", 1);

  if (ctui_wm_vpn_relays(vpn, vpn->fetch_out.s) > 0) {
    notify(vpn);
  }

  else if (strcmp(vpn->daemon, "active") == 0) {
    vpn->fetch_at_ms = now + CTUI_WM_VPN_FETCH_RETRY_MS;
  }
}

/* --- the daemon (systemd) --- */

void ctui_wm_vpn_daemon(CTUI_WM_VPN *vpn, const char *state, long now) {
  int was = strcmp(vpn->daemon, "active") == 0;
  int first = !vpn->loaded;

  vpn->loaded = 1;
  if (strcmp(vpn->daemon, "missing") == 0 || strcmp(state, vpn->daemon) == 0) {
    if (first) {
      notify(vpn);
    }

    return;
  }

  ctui_logf(E_INF, "[CTUI_WM:VPN] - %s is %s\n", CTUI_WM_VPN_UNIT, state);
  snprintf(vpn->daemon, sizeof vpn->daemon, "%s", state);
  int up = strcmp(state, "active") == 0;

  if (up && !was) {
    vpn->listen_fails = 0;
    vpn->listen_at_ms = now;
    vpn->fetch_at_ms = now;
    say(vpn, "");
  }

  else if (!up && was) {
    listen_stop(vpn);
    stop(&vpn->fetch_pidfd, &vpn->fetch_fd, 1);
    vpn->listen_at_ms = vpn->fetch_at_ms = 0;
    queue_drop(vpn);
    vpn->stop_after = 0;
    tunnel_clear(vpn);
  }

  notify(vpn);
}

static int unit_reply_done(sd_bus_message *msg, void *userdata,
                           sd_bus_error *err) {
  (void)err;
  CTUI_WM_VPN *vpn = userdata;
  const sd_bus_error *bus_err = sd_bus_message_get_error(msg);

  vpn->slots[3] = sd_bus_slot_unref(vpn->slots[3]);
  if (bus_err) {
    char line[200];
    int denied =
        sd_bus_error_has_name(bus_err,
                              "org.freedesktop.DBus.Error.AccessDenied") ||
        sd_bus_error_has_name(
            bus_err,
            "org.freedesktop.DBus.Error.InteractiveAuthorizationRequired");

    snprintf(line, sizeof line, "%s",
             denied ? "not authorized" : bus_err->message);
    say(vpn, line);
    notify(vpn);
  }

  return 0;
}

/* StartUnit/StopUnit, polkit asking through our agent */
static void unit_call(CTUI_WM_VPN *vpn, const char *method) {
  sd_bus_message *msg = NULL;
  int rc = vpn->bus ? sd_bus_message_new_method_call(vpn->bus, &msg, SYSTEMD,
                                                     SYSTEMD_PATH,
                                                     SYSTEMD_MANAGER, method)
                    : -ENOTCONN;

  if (rc >= 0) {
    sd_bus_message_set_allow_interactive_authorization(msg, 1);
    rc = sd_bus_message_append(msg, "ss", CTUI_WM_VPN_UNIT, "replace");
  }

  if (rc >= 0) {
    vpn->slots[3] = sd_bus_slot_unref(vpn->slots[3]);
    /* the password prompt waits for the user: give it time */
    rc = sd_bus_call_async(vpn->bus, &vpn->slots[3], msg, unit_reply_done, vpn,
                           120 * 1000000ULL);
  }

  sd_bus_message_unref(msg);
  if (rc < 0) {
    ctui_logf(E_WRN, "[CTUI_WM:VPN] - can't send %s: %s\n", method,
              strerror(-rc));
    return;
  }

  ctui_logf(E_INF, "[CTUI_WM:VPN] - %s %s\n", method, CTUI_WM_VPN_UNIT);
}

/* a{sv} of the Unit interface: LoadState, ActiveState */
static void unit_props(CTUI_WM_VPN *vpn, sd_bus_message *msg) {
  if (sd_bus_message_enter_container(msg, 'a', "{sv}") < 0) {
    return;
  }

  char active[16] = "";
  int missing = 0;

  while (sd_bus_message_enter_container(msg, 'e', "sv") > 0) {
    const char *key;
    const char *value;

    if (sd_bus_message_read(msg, "s", &key) < 0) {
      return;
    }

    int load = strcmp(key, "LoadState") == 0;
    if ((load || strcmp(key, "ActiveState") == 0) &&
        sd_bus_message_read(msg, "v", "s", &value) >= 0) {
      if (load) {
        missing =
            strcmp(value, "not-found") == 0 || strcmp(value, "masked") == 0 ||
            strcmp(value, "bad-setting") == 0 || strcmp(value, "error") == 0;
      }

      else {
        snprintf(active, sizeof active, "%s", value);
      }
    }

    else if (sd_bus_message_skip(msg, "v") < 0) {
      return;
    }

    sd_bus_message_exit_container(msg);
  }

  if (missing) {
    ctui_logf(E_INF, "[CTUI_WM:VPN] - no %s here\n", CTUI_WM_VPN_UNIT);
    ctui_wm_vpn_daemon(vpn, "missing", now_ms());
  }

  else if (active[0]) {
    ctui_wm_vpn_daemon(vpn, active, now_ms());
  }
}

static int on_unit_changed(sd_bus_message *msg, void *userdata,
                           sd_bus_error *err) {
  (void)err;
  const char *iface;

  if (sd_bus_message_read(msg, "s", &iface) >= 0 &&
      strcmp(iface, SYSTEMD_UNIT) == 0) {
    unit_props(userdata, msg);
  }

  return 0;
}

static int props_reply(sd_bus_message *msg, void *userdata, sd_bus_error *err) {
  (void)err;
  CTUI_WM_VPN *vpn = userdata;

  vpn->slots[2] = sd_bus_slot_unref(vpn->slots[2]);
  if (!sd_bus_message_is_method_error(msg, NULL)) {
    unit_props(vpn, msg);
  }

  return 0;
}

static int load_reply(sd_bus_message *msg, void *userdata, sd_bus_error *err) {
  (void)err;
  CTUI_WM_VPN *vpn = userdata;
  vpn->slots[0] = sd_bus_slot_unref(vpn->slots[0]);
  const sd_bus_error *bus_err = sd_bus_message_get_error(msg);
  const char *path;

  if (bus_err || sd_bus_message_read(msg, "o", &path) < 0) {
    ctui_logf(E_INF, "[CTUI_WM:VPN] - no systemd to ask (%s)\n",
              bus_err ? bus_err->message : "bad reply");
    ctui_wm_vpn_daemon(vpn, "missing", now_ms());
    return 0;
  }

  snprintf(vpn->unit_path, sizeof vpn->unit_path, "%s", path);
  /* unit PropertiesChanged only go to subscribers */
  sd_bus_call_method_async(vpn->bus, NULL, SYSTEMD, SYSTEMD_PATH,
                           SYSTEMD_MANAGER, "Subscribe", NULL, NULL, "");
  sd_bus_match_signal(vpn->bus, &vpn->slots[1], SYSTEMD, vpn->unit_path,
                      "org.freedesktop.DBus.Properties", "PropertiesChanged",
                      on_unit_changed, vpn);
  sd_bus_call_method_async(vpn->bus, &vpn->slots[2], SYSTEMD, vpn->unit_path,
                           "org.freedesktop.DBus.Properties", "GetAll",
                           props_reply, vpn, "s", SYSTEMD_UNIT);

  return 0;
}

int ctui_wm_vpn_bus(CTUI_WM_VPN *vpn, sd_bus *bus) {
  vpn->bus = bus;
  if (strcmp(vpn->daemon, "missing") == 0) {
    return 0; /* no CLI: nothing to start */
  }

  /* LoadUnit rather than GetUnit: it answers for a unit that isn't
   * loaded right now, too */
  int rc = sd_bus_call_method_async(bus, &vpn->slots[0], SYSTEMD, SYSTEMD_PATH,
                                    SYSTEMD_MANAGER, "LoadUnit", load_reply,
                                    vpn, "s", CTUI_WM_VPN_UNIT);
  if (rc < 0) {
    ctui_logf(E_ERR, "[CTUI_WM:VPN] - can't ask systemd: %s\n", strerror(-rc));
    vpn->bus = NULL;
    return -1;
  }

  return 0;
}

/* --- the user's commands --- */

static int valid_code(const char *text, size_t max) {
  size_t len = strlen(text);
  for (size_t i = 0; i < len; i++) {
    if (!(text[i] >= 'a' && text[i] <= 'z') &&
        !(text[i] >= '0' && text[i] <= '9')) {
      return 0;
    }
  }

  return len > 0 && len <= max;
}

static int location(CTUI_WM_VPN *vpn, const char *country, const char *city,
                    const char *host) {
  if (strcmp(country, "any") == 0) {
    city = host = "";
  }

  else {
    const CTUI_WM_VPN_COUNTRY *vpn_country =
        valid_code(country, 3) ? country_of(vpn, country) : NULL;
    int found = vpn_country && !*city && !*host;

    for (int i = 0; vpn_country && *city && i < vpn_country->city_count; i++) {
      const CTUI_WM_VPN_CITY *vpn_city = &vpn_country->cities[i];
      if (strcmp(vpn_city->code, city) != 0) {
        continue;
      }

      found = found || !*host;
      for (int k = 0; *host && k < vpn_city->relay_count; k++) {
        found = found || strcmp(vpn_city->relays[k].hostname, host) == 0;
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
  if (enqueue(vpn, args) != 0) {
    return -1;
  }

  /* shown at once; the fetch after the run says what Mullvad made of it */
  snprintf(vpn->relay_country, sizeof vpn->relay_country, "%s", country);
  snprintf(vpn->relay_city, sizeof vpn->relay_city, "%s", city);
  snprintf(vpn->relay_host, sizeof vpn->relay_host, "%s", host);

  return 0;
}

int ctui_wm_vpn_command(CTUI_WM_VPN *vpn, const char *action,
                        const char *country, const char *city,
                        const char *host) {
  int active = strcmp(vpn->daemon, "active") == 0;
  /* a connect while it starts waits for it (act_next) */
  int up = active || strcmp(vpn->daemon, "activating") == 0;
  int result = -1;

  say(vpn, "");
  if (strcmp(vpn->daemon, "missing") == 0 || !vpn->loaded) {
    result = -1;
  }

  else if (strcmp(action, "on") == 0) {
    if (!active && strcmp(vpn->daemon, "activating") != 0) {
      unit_call(vpn, "StartUnit");
      result = 0;
    }
  }

  else if (strcmp(action, "off") == 0) {
    if (vpn->locked_down) {
      say(vpn, "lockdown mode is on: the daemon stays up (its firewall "
               "rules would outlive it)");
    }

    else if (active && vpn->state[0] &&
             strcmp(vpn->state, "disconnected") != 0) {
      /* as Mullvad's own shutdown does: the tunnel down first */
      static const char *const args[] = {"disconnect", NULL};
      result = enqueue(vpn, args);
      vpn->stop_after = result == 0;
    }

    else if (active || strcmp(vpn->daemon, "activating") == 0) {
      queue_drop(vpn);
      unit_call(vpn, "StopUnit");
      result = 0;
    }
  }

  else if (strcmp(action, "connect") == 0 ||
           strcmp(action, "disconnect") == 0 ||
           strcmp(action, "reconnect") == 0) {
    const char *args[] = {action, NULL};
    result = up && !vpn->stop_after ? enqueue(vpn, args) : -1;
  }

  else if (strcmp(action, "location") == 0) {
    result = up && !vpn->stop_after ? location(vpn, country, city, host) : -1;
  }

  if (result == 0) {
    act_next(vpn);
  }

  notify(vpn);
  return result;
}

/* --- the loop --- */

/* whether CTUI_WM_VPN_CLI is an executable on $PATH */
static int have_cli(void) {
  const char *path = getenv("PATH");
  for (const char *cur = path ? path : "/usr/bin:/bin"; *cur;) {
    size_t len = strcspn(cur, ":");
    char file[4200];

    snprintf(file, sizeof file, "%.*s/%s", (int)len, cur, CTUI_WM_VPN_CLI);
    if (len && access(file, X_OK) == 0) {
      return 1;
    }

    cur += len + (cur[len] == ':');
  }

  return 0;
}

int ctui_wm_vpn_start(CTUI_WM_VPN *vpn) {
  vpn->started = 1;
  vpn->have_cli = have_cli();

  if (!vpn->have_cli) {
    ctui_logf(E_INF, "[CTUI_WM:VPN] - no %s on PATH: the VPN stays off\n",
              CTUI_WM_VPN_CLI);
    ctui_wm_vpn_daemon(vpn, "missing", 0);
    return -1;
  }

  return 0;
}

void ctui_wm_vpn_free(CTUI_WM_VPN *vpn) {
  for (size_t i = 0; i < sizeof vpn->slots / sizeof *vpn->slots; i++) {
    vpn->slots[i] = sd_bus_slot_unref(vpn->slots[i]);
  }

  listen_stop(vpn);
  stop(&vpn->fetch_pidfd, &vpn->fetch_fd, 1);
  stop(&vpn->act_pidfd, &vpn->act_fd, 1);
  free(vpn->listen_line.s);
  free(vpn->fetch_out.s);
  free(vpn->act_out.s);
  queue_drop(vpn);
  countries_free(vpn->countries, vpn->country_count);
  free(vpn->country);
  free(vpn->city);
  free(vpn->hostname);
  free(vpn->cause);
  free(vpn->message);
  ctui_wm_vpn_init(vpn);
}

int ctui_wm_vpn_prepare(CTUI_WM_VPN *vpn, struct pollfd *pfds, int cap) {
  int count = 0;
  int fds[] = {vpn->listen_fd, vpn->fetch_fd, vpn->act_fd};

  for (int i = 0; i < 3 && count < cap; i++) {
    if (fds[i] >= 0) {
      pfds[count++] = (struct pollfd){.fd = fds[i], .events = POLLIN};
    }
  }

  return count;
}

void ctui_wm_vpn_dispatch(CTUI_WM_VPN *vpn, const struct pollfd *pfds,
                          int count, long now) {
  for (int i = 0; i < count; i++) {
    if (!pfds[i].revents) {
      continue;
    }

    if (pfds[i].fd == vpn->listen_fd) {
      listen_read(vpn, now);
    }

    else if (pfds[i].fd == vpn->fetch_fd) {
      if (drain(vpn->fetch_fd, &vpn->fetch_out)) {
        fetch_done(vpn, now);
      }
    }

    else if (pfds[i].fd == vpn->act_fd && drain(vpn->act_fd, &vpn->act_out)) {
      act_done(vpn, now);
    }
  }

  act_next(vpn);
}

/* the timers tick() would act on now, as the loop must see them */
long ctui_wm_vpn_next_ms(const CTUI_WM_VPN *vpn, long now) {
  long next = -1;
  if (!vpn->started || !vpn->have_cli || strcmp(vpn->daemon, "active") != 0) {
    return -1;
  }

  long at[] = {vpn->listen_fd < 0 ? vpn->listen_at_ms : 0,
               vpn->fetch_fd < 0 && vpn->state[0] ? vpn->fetch_at_ms : 0};
  for (int i = 0; i < 2; i++) {
    if (at[i]) {
      long in = at[i] > now ? at[i] - now : 0;
      next = next < 0 || in < next ? in : next;
    }
  }

  return next;
}

void ctui_wm_vpn_tick(CTUI_WM_VPN *vpn, long now) {
  if (!vpn->started || !vpn->have_cli || strcmp(vpn->daemon, "active") != 0) {
    return;
  }

  if (vpn->listen_fd < 0 && vpn->listen_at_ms && now >= vpn->listen_at_ms) {
    listen_spawn(vpn);
    if (vpn->listen_pidfd < 0) {
      vpn->listen_at_ms = now + CTUI_WM_VPN_RESPAWN_MAX_MS;
    }
  }

  /* the list waits for the socket: the listener having said something */
  if (vpn->fetch_fd < 0 && vpn->fetch_at_ms && now >= vpn->fetch_at_ms &&
      vpn->state[0]) {
    static const char *const argv[] = {"/bin/sh", "-c", CTUI_WM_VPN_FETCH,
                                       NULL};
    vpn->fetch_at_ms = 0;
    vpn->fetch_out.len = 0;
    vpn->fetch_pidfd = run(argv, 0, &vpn->fetch_fd);

    if (vpn->fetch_pidfd < 0) {
      vpn->fetch_at_ms = now + CTUI_WM_VPN_FETCH_RETRY_MS;
    }
  }

  act_next(vpn);
}
