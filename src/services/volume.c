/* fork/pipe2/prctl are POSIX + Linux, not C11 */
#define _GNU_SOURCE

#include "services/volume.h"

#include "ctui.h"

#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/prctl.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <unistd.h>

/* events come in bursts (a stream starting changes it, its sink and
 * maybe the card): one fetch for the lot */
#define CTUI_WM_VOLUME_DEBOUNCE_MS 30
/* pactl subscribe respawns after 1s, 2s, 4s ... at most this */
#define CTUI_WM_VOLUME_RESPAWN_MAX_MS 30000
/* 100% in pulse volume units */
#define CTUI_WM_VOLUME_NORM 65536

/* one round: four JSON documents, a line each */
static const char CTUI_WM_VOLUME_FETCH[] =
    "pactl -f json info; echo; pactl -f json list sinks; echo; "
    "pactl -f json list sources; echo; pactl -f json list sink-inputs; echo";

/* --- the store --- */

void ctui_wm_volume_init(CTUI_WM_VOLUME *v) {
  *v = (CTUI_WM_VOLUME){.sub_fd = -1,
                        .fetch_fd = -1,
                        .act_fd = -1,
                        .sub_pidfd = -1,
                        .fetch_pidfd = -1,
                        .act_pidfd = -1};
}

static void items_free(CTUI_WM_AUDIO *items, int count) {
  for (int i = 0; i < count; i++) {
    free(items[i].name);
    free(items[i].label);
    free(items[i].detail);
  }
  free(items);
}

static void notify(CTUI_WM_VOLUME *v) {
  if (v->changed) {
    v->changed(v, v->userdata);
  }
}

/* a pactl "volume" object ({"front-left": {"value": 30000, ...}, ...}, in
 * the channel map's order) into a's channels and percent (the loudest) */
static void volume_of(CTUI_WM_AUDIO *a, const CTUI_WM_JSON *vol) {
  unsigned max = 0;
  a->channels = 0;
  for (int i = 0; vol && vol->type == CTUI_WM_JSON_OBJECT && i < vol->count &&
                  a->channels < CTUI_WM_AUDIO_CHANNELS;
       i++) {
    unsigned x =
        ctui_wm_json_uint(ctui_wm_json_get(&vol->items[i], "value"), 0);
    a->vol[a->channels++] = x;
    max = x > max ? x : max;
  }
  a->percent = (int)(((double)max * 100 + CTUI_WM_VOLUME_NORM / 2) /
                     CTUI_WM_VOLUME_NORM);
}

static const char *prop(const CTUI_WM_JSON *j, const char *key) {
  return ctui_wm_json_str(
      ctui_wm_json_get(ctui_wm_json_get(j, "properties"), key), "");
}

static void add(CTUI_WM_AUDIO **items, int *count, CTUI_WM_AUDIO a) {
  *items = realloc(*items, (size_t)(*count + 1) * sizeof **items);
  (*items)[(*count)++] = a;
}

static void add_devices(CTUI_WM_AUDIO **items, int *count,
                        const CTUI_WM_JSON *list, CTUI_WM_AUDIO_KIND kind,
                        const char *dflt) {
  for (int i = 0; i < list->count; i++) {
    const CTUI_WM_JSON *j = &list->items[i];
    const char *name = ctui_wm_json_str(ctui_wm_json_get(j, "name"), NULL);
    /* every sink has a monitor source: not an input anyone picks */
    if (!name || strcmp(prop(j, "device.class"), "monitor") == 0) {
      continue;
    }
    const char *desc =
        ctui_wm_json_str(ctui_wm_json_get(j, "description"), name);
    CTUI_WM_AUDIO a = {
        .kind = kind,
        .index = ctui_wm_json_uint(ctui_wm_json_get(j, "index"), 0),
        .name = strdup(name),
        .label = strdup(*desc ? desc : name),
        .detail = strdup(""),
        .mute = ctui_wm_json_bool(ctui_wm_json_get(j, "mute"), 0),
        .is_default = dflt && strcmp(name, dflt) == 0,
    };
    volume_of(&a, ctui_wm_json_get(j, "volume"));
    add(items, count, a);
  }
}

static void add_streams(CTUI_WM_AUDIO **items, int *count,
                        const CTUI_WM_JSON *list) {
  for (int i = 0; i < list->count; i++) {
    const CTUI_WM_JSON *j = &list->items[i];
    /* no client: a module's own stream (loopback, combine sink). pactl
     * writes the client's index as a string. */
    const CTUI_WM_JSON *client = ctui_wm_json_get(j, "client");
    if (!client || client->type == CTUI_WM_JSON_NULL) {
      continue;
    }
    const char *app = prop(j, "application.name");
    if (!*app) {
      app = prop(j, "application.process.binary");
    }
    const char *media = prop(j, "media.name");
    if (strcmp(media, "(null)") == 0) {
      media = ""; /* Firefox-based browsers' unnamed streams */
    }
    CTUI_WM_AUDIO a = {
        .kind = CTUI_WM_AUDIO_STREAM,
        .index = ctui_wm_json_uint(ctui_wm_json_get(j, "index"), 0),
        .name = strdup(""),
        .label = strdup(*app ? app : media),
        .detail = strdup(*app ? media : ""),
        .mute = ctui_wm_json_bool(ctui_wm_json_get(j, "mute"), 0),
        .sink = ctui_wm_json_uint(ctui_wm_json_get(j, "sink"), 0),
    };
    volume_of(&a, ctui_wm_json_get(j, "volume"));
    add(items, count, a);
  }
}

int ctui_wm_volume_parse(CTUI_WM_VOLUME *v, const char *info,
                         const char *sinks, const char *sources,
                         const char *streams) {
  const char *texts[4] = {info, sinks, sources, streams};
  CTUI_WM_JSON *docs[4] = {0};
  int ok = 1;
  for (int i = 0; i < 4; i++) {
    char err[128];
    docs[i] = texts[i] ? ctui_wm_json_parse(texts[i], err, sizeof err) : NULL;
    CTUI_WM_JSON_TYPE want = i ? CTUI_WM_JSON_ARRAY : CTUI_WM_JSON_OBJECT;
    ok = ok && docs[i] && docs[i]->type == want;
  }
  if (ok) {
    CTUI_WM_AUDIO *items = NULL;
    int count = 0;
    add_devices(&items, &count, docs[1], CTUI_WM_AUDIO_SINK,
                ctui_wm_json_str(
                    ctui_wm_json_get(docs[0], "default_sink_name"), NULL));
    add_devices(&items, &count, docs[2], CTUI_WM_AUDIO_SOURCE,
                ctui_wm_json_str(
                    ctui_wm_json_get(docs[0], "default_source_name"), NULL));
    add_streams(&items, &count, docs[3]);
    items_free(v->items, v->count);
    v->items = items;
    v->count = count;
    v->loaded = 1;
  }
  for (int i = 0; i < 4; i++) {
    ctui_wm_json_free(docs[i]);
  }
  return ok ? 0 : -1;
}

static int kind_of(const char *kind) {
  if (strcmp(kind, "sink") == 0) {
    return CTUI_WM_AUDIO_SINK;
  }
  if (strcmp(kind, "source") == 0) {
    return CTUI_WM_AUDIO_SOURCE;
  }
  if (strcmp(kind, "stream") == 0) {
    return CTUI_WM_AUDIO_STREAM;
  }
  return -1;
}

CTUI_WM_AUDIO *ctui_wm_volume_find(CTUI_WM_VOLUME *v, const char *kind,
                                   const char *key) {
  int k = kind_of(kind);
  char *end;
  unsigned long index = strtoul(key, &end, 10);
  int numeric = *key && !*end;
  for (int i = 0; k >= 0 && i < v->count; i++) {
    CTUI_WM_AUDIO *a = &v->items[i];
    if ((int)a->kind != k) {
      continue;
    }
    if (k == CTUI_WM_AUDIO_STREAM ? numeric && a->index == index
                                  : strcmp(a->name, key) == 0) {
      return a;
    }
  }
  return NULL;
}

static void json_list(const CTUI_WM_VOLUME *v, CTUI_WM_AUDIO_KIND kind,
                      CTUI_WM_BUF *out) {
  int first = 1;
  ctui_wm_buf_add(out, "[", 1);
  for (int i = 0; i < v->count; i++) {
    const CTUI_WM_AUDIO *a = &v->items[i];
    if (a->kind != kind) {
      continue;
    }
    ctui_wm_buf_add(out, first ? "{" : ",{", first ? 1 : 2);
    first = 0;
    if (kind == CTUI_WM_AUDIO_STREAM) {
      ctui_wm_buf_printf(out, "\"index\":%u,\"sink\":%u,\"detail\":",
                         a->index, a->sink);
      ctui_wm_json_quote(out, a->detail);
    } else {
      ctui_wm_buf_printf(out, "\"default\":%s,\"name\":",
                         a->is_default ? "true" : "false");
      ctui_wm_json_quote(out, a->name);
    }
    ctui_wm_buf_add(out, ",\"label\":", 9);
    ctui_wm_json_quote(out, a->label);
    ctui_wm_buf_printf(out, ",\"percent\":%d,\"mute\":%s}", a->percent,
                       a->mute ? "true" : "false");
  }
  ctui_wm_buf_add(out, "]", 1);
}

void ctui_wm_volume_json(const CTUI_WM_VOLUME *v, CTUI_WM_BUF *out) {
  ctui_wm_buf_printf(out, "{\"volume\":{\"loaded\":%s,\"sinks\":",
                     v->loaded ? "true" : "false");
  json_list(v, CTUI_WM_AUDIO_SINK, out);
  ctui_wm_buf_add(out, ",\"sources\":", 11);
  json_list(v, CTUI_WM_AUDIO_SOURCE, out);
  ctui_wm_buf_add(out, ",\"streams\":", 11);
  json_list(v, CTUI_WM_AUDIO_STREAM, out);
  ctui_wm_buf_add(out, "}}", 2);
}

/* --- changes the user asks for --- */

static void queue_free(char **args) {
  for (int i = 0; i < CTUI_WM_VOLUME_ARGS; i++) {
    free(args[i]);
    args[i] = NULL;
  }
}

/* queues `pactl verb target [value...]` (value: words split on spaces),
 * replacing a queued run of the same verb on the same target (the newer
 * value wins, the order stays) */
static void enqueue(CTUI_WM_VOLUME *v, const char *verb, const char *target,
                    const char *value) {
  v->action_gen++;
  int at = v->queued;
  for (int i = 0; i < v->queued; i++) {
    if (strcmp(v->queue[i][1], verb) == 0 &&
        strcmp(v->queue[i][2], target) == 0) {
      at = i;
      queue_free(v->queue[i]);
      break;
    }
  }
  if (at == CTUI_WM_VOLUME_QUEUE) {
    ctui_logf(E_WRN, "[CTUI_WM:VOLUME] - queue full, dropping %s %s\n", verb,
              target);
    return;
  }
  char **args = v->queue[at];
  args[0] = strdup("pactl");
  args[1] = strdup(verb);
  args[2] = strdup(target);
  for (int n = 3; value && *value && n < CTUI_WM_VOLUME_ARGS - 1; n++) {
    size_t len = strcspn(value, " ");
    args[n] = strndup(value, len);
    value += len + (value[len] == ' ');
  }
  if (at == v->queued) {
    v->queued++;
  }
}

/* a's channels brought to a->percent for the loudest, the others kept in
 * proportion, and pactl's value(s) for that into num: one "N%" while the
 * channels are alike (or all silent: no balance left to keep), else each
 * channel's pulse units */
static void rescale(CTUI_WM_AUDIO *a, char *num, size_t cap) {
  unsigned loudest = 0, quietest = UINT_MAX;
  for (int i = 0; i < a->channels; i++) {
    loudest = a->vol[i] > loudest ? a->vol[i] : loudest;
    quietest = a->vol[i] < quietest ? a->vol[i] : quietest;
  }
  double target = (double)a->percent * CTUI_WM_VOLUME_NORM / 100;
  if (a->channels < 2 || loudest == quietest || loudest == 0) {
    for (int i = 0; i < a->channels; i++) {
      a->vol[i] = (unsigned)(target + 0.5);
    }
    snprintf(num, cap, "%d%%", a->percent);
    return;
  }
  size_t used = 0;
  num[0] = '\0';
  for (int i = 0; i < a->channels && used < cap; i++) {
    a->vol[i] = (unsigned)((double)a->vol[i] * target / loudest + 0.5);
    used += (size_t)snprintf(num + used, cap - used, "%s%u", i ? " " : "",
                             a->vol[i]);
  }
}

int ctui_wm_volume_command(CTUI_WM_VOLUME *v, const char *action,
                           const char *kind, const char *key, int value,
                           int max) {
  CTUI_WM_AUDIO *a = ctui_wm_volume_find(v, kind, key);
  if (!a) {
    return -1;
  }
  static const char *const noun[] = {"sink", "source", "sink-input"};
  char verb[32], num[CTUI_WM_AUDIO_CHANNELS * 12];
  if (strcmp(action, "set") == 0 || strcmp(action, "step") == 0) {
    /* from a hub message: bounded before any arithmetic */
    if (max <= 0 || max > CTUI_WM_VOLUME_LIMIT) {
      max = CTUI_WM_VOLUME_LIMIT;
    }
    value = value < -max ? -max : value > max ? max : value;
    int target = value;
    if (strcmp(action, "step") == 0) {
      int step = value < 0 ? -value : value;
      target = a->percent + value;
      if (step) {
        target = (target + step / 2) / step * step;
      }
    }
    a->percent = target < 0 ? 0 : target > max ? max : target;
    snprintf(verb, sizeof verb, "set-%s-volume", noun[a->kind]);
    rescale(a, num, sizeof num);
  } else if (strcmp(action, "mute") == 0) {
    a->mute = !a->mute;
    snprintf(verb, sizeof verb, "set-%s-mute", noun[a->kind]);
    snprintf(num, sizeof num, "%d", a->mute);
  } else if (strcmp(action, "default") == 0 &&
             a->kind != CTUI_WM_AUDIO_STREAM) {
    for (int i = 0; i < v->count; i++) {
      if (v->items[i].kind == a->kind) {
        v->items[i].is_default = &v->items[i] == a;
      }
    }
    snprintf(verb, sizeof verb, "set-default-%s", noun[a->kind]);
    num[0] = '\0';
  } else {
    return -1;
  }
  char target[16];
  snprintf(target, sizeof target, "%u", a->index);
  enqueue(v, verb, a->kind == CTUI_WM_AUDIO_STREAM ? target : a->name,
          num[0] ? num : NULL);
  notify(v);
  return 0;
}

int ctui_wm_volume_event_matters(const char *line) {
  char facility[32];
  if (sscanf(line, "Event '%*[^']' on %31[a-z-]", facility) != 1) {
    return 0;
  }
  static const char *const wanted[] = {"sink", "source", "sink-input",
                                       "server", "card"};
  for (size_t i = 0; i < sizeof wanted / sizeof *wanted; i++) {
    if (strcmp(facility, wanted[i]) == 0) {
      return 1;
    }
  }
  return 0;
}

/* --- the pactl children --- */

/* runs argv with its stdout on a pipe (returned in *fd, non-blocking) and
 * stdin/stderr on /dev/null; the pipe EOFs when it exits. Returns a pidfd
 * for it, or -1. */
static int run(char *const argv[], int *fd) {
  int p[2];
  if (pipe2(p, O_CLOEXEC) != 0) {
    return -1;
  }
  pid_t pid = fork();
  if (pid < 0) {
    close(p[0]);
    close(p[1]);
    return -1;
  }
  if (pid == 0) {
    /* the supervisor blocks these for signalfd */
    sigset_t none;
    sigemptyset(&none);
    sigprocmask(SIG_SETMASK, &none, NULL);
    prctl(PR_SET_PDEATHSIG, SIGTERM);
    int null = open("/dev/null", O_RDWR);
    dup2(null, 0);
    dup2(p[1], 1);
    dup2(null, 2);
    /* subscribe's "Event 'change' on sink" is translated otherwise */
    setenv("LC_ALL", "C", 1);
    execvp(argv[0], argv);
    _exit(127);
  }
  close(p[1]);
  /* not reaped yet: nothing between the fork and here waits */
  int pidfd = (int)syscall(SYS_pidfd_open, pid, 0);
  if (pidfd < 0) {
    kill(pid, SIGKILL);
    waitpid(pid, NULL, 0);
    close(p[0]);
    return -1;
  }
  fcntl(p[0], F_SETFL, fcntl(p[0], F_GETFL) | O_NONBLOCK);
  *fd = p[0];
  return pidfd;
}

/* reads what's there into b (NULL: throw it away); 1 once it's EOF */
static int drain(int fd, CTUI_WM_BUF *b) {
  char buf[4096];
  for (;;) {
    ssize_t n = read(fd, buf, sizeof buf);
    if (n > 0) {
      if (b) {
        ctui_wm_buf_add(b, buf, (size_t)n);
      }
      continue;
    }
    return n == 0 || (errno != EAGAIN && errno != EINTR);
  }
}

static void release(int *pidfd) {
  if (*pidfd >= 0) {
    close(*pidfd);
    *pidfd = -1;
  }
}

/* through the pidfd: the process itself, reaped already or not */
static void stop(int *pidfd, int *fd) {
  if (*fd >= 0) {
    close(*fd);
    *fd = -1;
    if (*pidfd >= 0) {
      siginfo_t si;
      syscall(SYS_pidfd_send_signal, *pidfd, SIGTERM, NULL, 0);
      waitid(P_PIDFD, (id_t)*pidfd, &si, WEXITED);
    }
  }
  release(pidfd);
}

static void want_fetch(CTUI_WM_VOLUME *v, long now_ms) {
  if (!v->fetch_at_ms) {
    v->fetch_at_ms = now_ms + CTUI_WM_VOLUME_DEBOUNCE_MS;
  }
}

static void sub_spawn(CTUI_WM_VOLUME *v, long now_ms) {
  char *argv[] = {"pactl", "subscribe", NULL};
  v->sub_restart_ms = 0;
  v->sub_line.len = 0;
  v->sub_pidfd = run(argv, &v->sub_fd);
  if (v->sub_pidfd < 0) {
    v->sub_fd = -1;
    v->sub_restart_ms = now_ms + 1000;
    return;
  }
  /* whatever happened while nobody listened */
  want_fetch(v, now_ms);
}

int ctui_wm_volume_start(CTUI_WM_VOLUME *v) {
  v->started = 1;
  sub_spawn(v, 0); /* and a fetch, due at once */
  return v->sub_fd >= 0 ? 0 : -1;
}

void ctui_wm_volume_free(CTUI_WM_VOLUME *v) {
  stop(&v->sub_pidfd, &v->sub_fd);
  stop(&v->fetch_pidfd, &v->fetch_fd);
  stop(&v->act_pidfd, &v->act_fd);
  free(v->sub_line.s);
  free(v->fetch_out.s);
  for (int i = 0; i < v->queued; i++) {
    queue_free(v->queue[i]);
  }
  items_free(v->items, v->count);
  ctui_wm_volume_init(v);
}

int ctui_wm_volume_prepare(CTUI_WM_VOLUME *v, struct pollfd *pfds, int cap) {
  int n = 0;
  int fds[] = {v->sub_fd, v->fetch_fd, v->act_fd};
  for (int i = 0; i < 3 && n < cap; i++) {
    if (fds[i] >= 0) {
      pfds[n++] = (struct pollfd){.fd = fds[i], .events = POLLIN};
    }
  }
  return n;
}

static void sub_read(CTUI_WM_VOLUME *v, long now_ms) {
  int eof = drain(v->sub_fd, &v->sub_line);
  char *s = v->sub_line.s;
  size_t used = 0;
  for (char *nl; s && (nl = memchr(s + used, '\n', v->sub_line.len - used));
       used = (size_t)(nl - s) + 1) {
    *nl = '\0';
    v->sub_fails = 0;
    if (ctui_wm_volume_event_matters(s + used)) {
      want_fetch(v, now_ms);
    }
  }
  if (used) {
    memmove(s, s + used, v->sub_line.len - used);
    v->sub_line.len -= used;
    s[v->sub_line.len] = '\0';
  }
  if (eof) {
    /* pipewire-pulse restarted, or there's no pactl/server at all */
    close(v->sub_fd);
    v->sub_fd = -1;
    release(&v->sub_pidfd);
    long delay = 1000L << (v->sub_fails < 5 ? v->sub_fails : 5);
    if (delay > CTUI_WM_VOLUME_RESPAWN_MAX_MS) {
      delay = CTUI_WM_VOLUME_RESPAWN_MAX_MS;
    }
    v->sub_fails++;
    v->sub_restart_ms = now_ms + delay;
    ctui_logf(E_WRN,
              "[CTUI_WM:VOLUME] - pactl subscribe ended; restarting in "
              "%ldms\n",
              delay);
  }
}

static void fetch_done(CTUI_WM_VOLUME *v, long now_ms) {
  close(v->fetch_fd);
  v->fetch_fd = -1;
  release(&v->fetch_pidfd);
  if (v->fetch_gen != v->action_gen || v->queued || v->act_fd >= 0) {
    /* a change went out meanwhile: this may predate it */
    want_fetch(v, now_ms);
    return;
  }
  char *lines[4] = {0};
  char *s = v->fetch_out.s;
  for (int i = 0; s && i < 4; i++) {
    lines[i] = s;
    s = strchr(s, '\n');
    if (s) {
      *s++ = '\0';
    }
  }
  if (ctui_wm_volume_parse(v, lines[0], lines[1], lines[2], lines[3]) == 0) {
    notify(v);
  } else if (v->loaded) {
    ctui_log(E_WRN, "[CTUI_WM:VOLUME] - pactl gave no state; is "
                    "pipewire-pulse running?\n");
    items_free(v->items, v->count);
    v->items = NULL;
    v->count = 0;
    v->loaded = 0;
    notify(v);
  }
}

static void act_next(CTUI_WM_VOLUME *v) {
  if (!v->started || v->act_fd >= 0 || !v->queued) {
    return;
  }
  char **args = v->queue[0];
  ctui_logf(E_DBG, "[CTUI_WM:VOLUME] - pactl %s %s %s\n", args[1], args[2],
            args[3] ? args[3] : "");
  v->act_pidfd = run(args, &v->act_fd);
  if (v->act_pidfd < 0) {
    v->act_fd = -1;
    ctui_logf(E_WRN, "[CTUI_WM:VOLUME] - can't run pactl %s\n", args[1]);
  }
  queue_free(args);
  memmove(v->queue[0], v->queue[1],
          (size_t)(v->queued - 1) * sizeof v->queue[0]);
  v->queued--;
  memset(v->queue[v->queued], 0, sizeof v->queue[0]);
}

void ctui_wm_volume_dispatch(CTUI_WM_VOLUME *v, const struct pollfd *pfds,
                             int n, long now_ms) {
  for (int i = 0; i < n; i++) {
    if (!pfds[i].revents) {
      continue;
    }
    if (pfds[i].fd == v->sub_fd) {
      sub_read(v, now_ms);
    } else if (pfds[i].fd == v->fetch_fd) {
      if (drain(v->fetch_fd, &v->fetch_out)) {
        fetch_done(v, now_ms);
      }
    } else if (pfds[i].fd == v->act_fd && drain(v->act_fd, NULL)) {
      close(v->act_fd);
      v->act_fd = -1;
      release(&v->act_pidfd);
      act_next(v);
    }
  }
  act_next(v);
}

long ctui_wm_volume_next_ms(const CTUI_WM_VOLUME *v, long now_ms) {
  long next = -1;
  long at[] = {v->sub_fd < 0 ? v->sub_restart_ms : 0,
               /* a fetch waits for the changes in flight */
               v->fetch_fd < 0 && !v->queued && v->act_fd < 0 ? v->fetch_at_ms
                                                               : 0};
  for (int i = 0; i < 2; i++) {
    if (at[i]) {
      long in = at[i] > now_ms ? at[i] - now_ms : 0;
      next = next < 0 || in < next ? in : next;
    }
  }
  return next;
}

void ctui_wm_volume_tick(CTUI_WM_VOLUME *v, long now_ms) {
  if (!v->started) {
    return;
  }
  if (v->sub_fd < 0 && v->sub_restart_ms && now_ms >= v->sub_restart_ms) {
    sub_spawn(v, now_ms);
  }
  if (v->fetch_at_ms && now_ms >= v->fetch_at_ms && v->fetch_fd < 0 &&
      !v->queued && v->act_fd < 0) {
    char *argv[] = {"/bin/sh", "-c", (char *)CTUI_WM_VOLUME_FETCH, NULL};
    v->fetch_at_ms = 0;
    v->fetch_out.len = 0;
    if (v->fetch_out.s) {
      v->fetch_out.s[0] = '\0';
    }
    v->fetch_gen = v->action_gen;
    v->fetch_pidfd = run(argv, &v->fetch_fd);
    if (v->fetch_pidfd < 0) {
      v->fetch_fd = -1;
      v->fetch_at_ms = now_ms + 1000;
    }
  }
  act_next(v);
}
