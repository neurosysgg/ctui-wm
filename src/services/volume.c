/* fork/pipe2/prctl are POSIX + Linux, not C11 */
#define _GNU_SOURCE

#include "services/volume.h"

#include "base/spawn.h"
#include "json/json.h"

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

void ctui_wm_volume_init(CTUI_WM_VOLUME *volume) {
  *volume = (CTUI_WM_VOLUME){.sub_fd = -1,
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

static void notify(CTUI_WM_VOLUME *volume) {
  if (volume->changed) {
    volume->changed(volume, volume->userdata);
  }
}

/* a pactl "volume" object ({"front-left": {"value": 30000, ...}, ...}, in
 * the channel map's order) into a's channels and percent (the loudest) */
static void volume_of(CTUI_WM_AUDIO *audio, const CTUI_JSON *vol) {
  unsigned max = 0;
  audio->channels = 0;

  for (int i = 0; vol && vol->type == CTUI_JSON_OBJECT && i < vol->count &&
                  audio->channels < CTUI_WM_AUDIO_CHANNELS;
       i++) {
    unsigned x = ctui_json_uint(ctui_json_get(&vol->items[i], "value"), 0);
    audio->vol[audio->channels++] = x;
    max = x > max ? x : max;
  }

  audio->percent = (int)(((double)max * 100 + CTUI_WM_VOLUME_NORM / 2.0) /
                         CTUI_WM_VOLUME_NORM);
}

static const char *prop(const CTUI_JSON *json, const char *key) {
  return ctui_json_str(ctui_json_get(ctui_json_get(json, "properties"), key),
                       "");
}

static void add(CTUI_WM_AUDIO **items, int *count, CTUI_WM_AUDIO audio) {
  *items = realloc(*items, (size_t)(*count + 1) * sizeof **items);
  (*items)[(*count)++] = audio;
}

static void add_devices(CTUI_WM_AUDIO **items, int *count,
                        const CTUI_JSON *list, CTUI_WM_AUDIO_KIND kind,
                        const char *dflt) {
  for (int i = 0; i < list->count; i++) {
    const CTUI_JSON *json = &list->items[i];
    const char *name = ctui_json_str(ctui_json_get(json, "name"), NULL);

    /* every sink has a monitor source: not an input anyone picks */
    if (!name || strcmp(prop(json, "device.class"), "monitor") == 0) {
      continue;
    }

    const char *desc = ctui_json_str(ctui_json_get(json, "description"), name);
    CTUI_WM_AUDIO audio = {
        .kind = kind,
        .index = ctui_json_uint(ctui_json_get(json, "index"), 0),
        .name = strdup(name),
        .label = strdup(*desc ? desc : name),
        .detail = strdup(""),
        .mute = ctui_json_bool(ctui_json_get(json, "mute"), 0),
        .is_default = dflt && strcmp(name, dflt) == 0,
    };

    volume_of(&audio, ctui_json_get(json, "volume"));
    add(items, count, audio);
  }
}

static void add_streams(CTUI_WM_AUDIO **items, int *count,
                        const CTUI_JSON *list) {
  for (int i = 0; i < list->count; i++) {
    const CTUI_JSON *json = &list->items[i];
    /* no client: a module's own stream (loopback, combine sink). pactl
     * writes the client's index as a string. */
    const CTUI_JSON *client = ctui_json_get(json, "client");

    if (!client || client->type == CTUI_JSON_NULL) {
      continue;
    }

    const char *app = prop(json, "application.name");
    if (!*app) {
      app = prop(json, "application.process.binary");
    }

    const char *media = prop(json, "media.name");
    if (strcmp(media, "(null)") == 0) {
      media = ""; /* Firefox-based browsers' unnamed streams */
    }

    CTUI_WM_AUDIO audio = {
        .kind = CTUI_WM_AUDIO_STREAM,
        .index = ctui_json_uint(ctui_json_get(json, "index"), 0),
        .name = strdup(""),
        .label = strdup(*app ? app : media),
        .detail = strdup(*app ? media : ""),
        .mute = ctui_json_bool(ctui_json_get(json, "mute"), 0),
        .sink = ctui_json_uint(ctui_json_get(json, "sink"), 0),
    };
    volume_of(&audio, ctui_json_get(json, "volume"));
    add(items, count, audio);
  }
}

int ctui_wm_volume_parse(CTUI_WM_VOLUME *volume, const char *info,
                         const char *sinks, const char *sources,
                         const char *streams) {
  const char *texts[4] = {info, sinks, sources, streams};
  CTUI_JSON *docs[4] = {0};
  int ok = 1;

  for (int i = 0; i < 4; i++) {
    char err[128];
    docs[i] = texts[i] ? ctui_json_parse(texts[i], err, sizeof err) : NULL;
    CTUI_JSON_TYPE want = i ? CTUI_JSON_ARRAY : CTUI_JSON_OBJECT;

    ok = ok && docs[i] && docs[i]->type == want;
  }

  if (ok) {
    CTUI_WM_AUDIO *items = NULL;
    int count = 0;

    add_devices(
        &items, &count, docs[1], CTUI_WM_AUDIO_SINK,
        ctui_json_str(ctui_json_get(docs[0], "default_sink_name"), NULL));
    add_devices(
        &items, &count, docs[2], CTUI_WM_AUDIO_SOURCE,
        ctui_json_str(ctui_json_get(docs[0], "default_source_name"), NULL));
    add_streams(&items, &count, docs[3]);
    items_free(volume->items, volume->count);
    volume->items = items;
    volume->count = count;
    volume->loaded = 1;
  }

  for (int i = 0; i < 4; i++) {
    ctui_json_free(docs[i]);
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

CTUI_WM_AUDIO *ctui_wm_volume_find(CTUI_WM_VOLUME *volume, const char *kind,
                                   const char *key) {
  int kind_at = kind_of(kind);
  char *end;
  unsigned long index = strtoul(key, &end, 10);
  int numeric = *key && !*end;

  for (int i = 0; kind_at >= 0 && i < volume->count; i++) {
    CTUI_WM_AUDIO *item = &volume->items[i];
    if ((int)item->kind != kind_at) {
      continue;
    }

    if (kind_at == CTUI_WM_AUDIO_STREAM ? numeric && item->index == index
                                        : strcmp(item->name, key) == 0) {
      return item;
    }
  }

  return NULL;
}

static void json_list(const CTUI_WM_VOLUME *volume, CTUI_WM_AUDIO_KIND kind,
                      CTUI_BUF *out) {
  int first = 1;
  ctui_buf_add(out, "[", 1);

  for (int i = 0; i < volume->count; i++) {
    const CTUI_WM_AUDIO *item = &volume->items[i];
    if (item->kind != kind) {
      continue;
    }

    ctui_buf_add(out, first ? "{" : ",{", first ? 1 : 2);
    first = 0;

    if (kind == CTUI_WM_AUDIO_STREAM) {
      ctui_buf_printf(out, "\"index\":%u,\"sink\":%u,\"detail\":", item->index,
                      item->sink);
      ctui_json_quote(out, item->detail);
    }

    else {
      ctui_buf_printf(
          out, "\"default\":%s,\"name\":", item->is_default ? "true" : "false");
      ctui_json_quote(out, item->name);
    }

    ctui_buf_add(out, ",\"label\":", 9);
    ctui_json_quote(out, item->label);
    ctui_buf_printf(out, ",\"percent\":%d,\"mute\":%s}", item->percent,
                    item->mute ? "true" : "false");
  }

  ctui_buf_add(out, "]", 1);
}

void ctui_wm_volume_json(const CTUI_WM_VOLUME *volume, CTUI_BUF *out) {
  ctui_buf_printf(out, "{\"volume\":{\"loaded\":%s,\"sinks\":",
                  volume->loaded ? "true" : "false");
  json_list(volume, CTUI_WM_AUDIO_SINK, out);
  ctui_buf_add(out, ",\"sources\":", 11);
  json_list(volume, CTUI_WM_AUDIO_SOURCE, out);
  ctui_buf_add(out, ",\"streams\":", 11);
  json_list(volume, CTUI_WM_AUDIO_STREAM, out);
  ctui_buf_add(out, "}}", 2);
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
static void enqueue(CTUI_WM_VOLUME *volume, const char *verb,
                    const char *target, const char *value) {
  volume->action_gen++;
  int at = volume->queued;

  for (int i = 0; i < volume->queued; i++) {
    if (strcmp(volume->queue[i][1], verb) == 0 &&
        strcmp(volume->queue[i][2], target) == 0) {
      at = i;
      queue_free(volume->queue[i]);
      break;
    }
  }

  if (at == CTUI_WM_VOLUME_QUEUE) {
    ctui_logf(E_WRN, "[CTUI_WM:VOLUME] - queue full, dropping %s %s\n", verb,
              target);
    return;
  }

  char **args = volume->queue[at];
  args[0] = strdup("pactl");
  args[1] = strdup(verb);
  args[2] = strdup(target);

  for (int count = 3; value && *value && count < CTUI_WM_VOLUME_ARGS - 1;
       count++) {
    size_t len = strcspn(value, " ");
    args[count] = strndup(value, len);
    value += len + (value[len] == ' ');
  }

  if (at == volume->queued) {
    volume->queued++;
  }
}

/* a's channels brought to a->percent for the loudest, the others kept in
 * proportion, and pactl's value(s) for that into num: one "N%" while the
 * channels are alike (or all silent: no balance left to keep), else each
 * channel's pulse units */
static void rescale(CTUI_WM_AUDIO *audio, char *num, size_t cap) {
  unsigned loudest = 0;
  unsigned quietest = UINT_MAX;

  for (int i = 0; i < audio->channels; i++) {
    loudest = audio->vol[i] > loudest ? audio->vol[i] : loudest;
    quietest = audio->vol[i] < quietest ? audio->vol[i] : quietest;
  }

  double target = (double)audio->percent * CTUI_WM_VOLUME_NORM / 100;
  if (audio->channels < 2 || loudest == quietest || loudest == 0) {
    for (int i = 0; i < audio->channels; i++) {
      audio->vol[i] = (unsigned)(target + 0.5);
    }

    snprintf(num, cap, "%d%%", audio->percent);
    return;
  }

  size_t used = 0;
  num[0] = '\0';

  for (int i = 0; i < audio->channels && used < cap; i++) {
    audio->vol[i] = (unsigned)((double)audio->vol[i] * target / loudest + 0.5);
    used += (size_t)snprintf(num + used, cap - used, "%s%u", i ? " " : "",
                             audio->vol[i]);
  }
}

int ctui_wm_volume_command(CTUI_WM_VOLUME *volume, const char *action,
                           const char *kind, const char *key, int value,
                           int max) {
  CTUI_WM_AUDIO *audio = ctui_wm_volume_find(volume, kind, key);
  if (!audio) {
    return -1;
  }

  static const char *const noun[] = {"sink", "source", "sink-input"};
  char verb[32];
  char num[CTUI_WM_AUDIO_CHANNELS * 12];

  if (strcmp(action, "set") == 0 || strcmp(action, "step") == 0) {
    /* from a hub message: bounded before any arithmetic */
    if (max <= 0 || max > CTUI_WM_VOLUME_LIMIT) {
      max = CTUI_WM_VOLUME_LIMIT;
    }

    value = value < -max ? -max : value > max ? max : value;
    int target = value;

    if (strcmp(action, "step") == 0) {
      int step = value < 0 ? -value : value;
      target = audio->percent + value;

      if (step) {
        target = (target + step / 2) / step * step;
      }
    }

    audio->percent = target < 0 ? 0 : target > max ? max : target;
    snprintf(verb, sizeof verb, "set-%s-volume", noun[audio->kind]);
    rescale(audio, num, sizeof num);
  }

  else if (strcmp(action, "mute") == 0) {
    audio->mute = !audio->mute;
    snprintf(verb, sizeof verb, "set-%s-mute", noun[audio->kind]);
    snprintf(num, sizeof num, "%d", audio->mute);
  }

  else if (strcmp(action, "default") == 0 &&
           audio->kind != CTUI_WM_AUDIO_STREAM) {
    for (int i = 0; i < volume->count; i++) {
      if (volume->items[i].kind == audio->kind) {
        volume->items[i].is_default = &volume->items[i] == audio;
      }
    }

    snprintf(verb, sizeof verb, "set-default-%s", noun[audio->kind]);
    num[0] = '\0';
  }

  else {
    return -1;
  }

  char target[16];
  snprintf(target, sizeof target, "%u", audio->index);
  enqueue(volume, verb,
          audio->kind == CTUI_WM_AUDIO_STREAM ? target : audio->name,
          num[0] ? num : NULL);
  notify(volume);

  return 0;
}

int ctui_wm_volume_event_matters(const char *line) {
  char facility[32];
  if (sscanf(line, "Event '%*[^']' on %31[a-z-]", facility) != 1) {
    return 0;
  }

  static const char *const wanted[] = {"sink", "source", "sink-input", "server",
                                       "card"};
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
  /* subscribe's "Event 'change' on sink" is translated otherwise */
  CTUI_WM_SPAWN spawn = {.argv = (const char *const *)argv,
                         .env = (const char *[]){"LC_ALL=C", NULL},
                         .out = CTUI_WM_SPAWN_PIPE,
                         .flags = CTUI_WM_SPAWN_TIED | CTUI_WM_SPAWN_PIDFD |
                                  CTUI_WM_SPAWN_NONBLOCK};
  CTUI_WM_PROC proc;

  if (ctui_wm_spawn(&spawn, &proc) != 0) {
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
      siginfo_t info;
      syscall(SYS_pidfd_send_signal, *pidfd, SIGTERM, NULL, 0);
      waitid(P_PIDFD, (id_t)*pidfd, &info, WEXITED);
    }
  }

  release(pidfd);
}

static void want_fetch(CTUI_WM_VOLUME *volume, long now_ms) {
  if (!volume->fetch_at_ms) {
    volume->fetch_at_ms = now_ms + CTUI_WM_VOLUME_DEBOUNCE_MS;
  }
}

static void sub_spawn(CTUI_WM_VOLUME *volume, long now_ms) {
  char *argv[] = {"pactl", "subscribe", NULL};
  volume->sub_restart_ms = 0;
  volume->sub_line.len = 0;
  volume->sub_pidfd = run(argv, &volume->sub_fd);

  if (volume->sub_pidfd < 0) {
    volume->sub_fd = -1;
    volume->sub_restart_ms = now_ms + 1000;
    return;
  }

  /* whatever happened while nobody listened */
  want_fetch(volume, now_ms);
}

int ctui_wm_volume_start(CTUI_WM_VOLUME *volume) {
  volume->started = 1;
  sub_spawn(volume, 0); /* and a fetch, due at once */
  return volume->sub_fd >= 0 ? 0 : -1;
}

void ctui_wm_volume_free(CTUI_WM_VOLUME *volume) {
  stop(&volume->sub_pidfd, &volume->sub_fd);
  stop(&volume->fetch_pidfd, &volume->fetch_fd);
  stop(&volume->act_pidfd, &volume->act_fd);
  free(volume->sub_line.s);
  free(volume->fetch_out.s);

  for (int i = 0; i < volume->queued; i++) {
    queue_free(volume->queue[i]);
  }

  items_free(volume->items, volume->count);
  ctui_wm_volume_init(volume);
}

int ctui_wm_volume_prepare(CTUI_WM_VOLUME *volume, struct pollfd *pfds,
                           int cap) {
  int count = 0;
  int fds[] = {volume->sub_fd, volume->fetch_fd, volume->act_fd};

  for (int i = 0; i < 3 && count < cap; i++) {
    if (fds[i] >= 0) {
      pfds[count++] = (struct pollfd){.fd = fds[i], .events = POLLIN};
    }
  }

  return count;
}

static void sub_read(CTUI_WM_VOLUME *volume, long now_ms) {
  int eof = drain(volume->sub_fd, &volume->sub_line);
  char *text = volume->sub_line.s;
  size_t used = 0;

  for (char *newline; text && (newline = memchr(text + used, '\n',
                                                volume->sub_line.len - used));
       used = (size_t)(newline - text) + 1) {
    *newline = '\0';
    volume->sub_fails = 0;

    if (ctui_wm_volume_event_matters(text + used)) {
      want_fetch(volume, now_ms);
    }
  }

  if (used) {
    memmove(text, text + used, volume->sub_line.len - used);
    volume->sub_line.len -= used;
    text[volume->sub_line.len] = '\0';
  }

  if (eof) {
    /* pipewire-pulse restarted, or there's no pactl/server at all */
    close(volume->sub_fd);
    volume->sub_fd = -1;
    release(&volume->sub_pidfd);
    long delay = 1000L << (volume->sub_fails < 5 ? volume->sub_fails : 5);

    if (delay > CTUI_WM_VOLUME_RESPAWN_MAX_MS) {
      delay = CTUI_WM_VOLUME_RESPAWN_MAX_MS;
    }

    volume->sub_fails++;
    volume->sub_restart_ms = now_ms + delay;
    ctui_logf(E_WRN,
              "[CTUI_WM:VOLUME] - pactl subscribe ended; restarting in "
              "%ldms\n",
              delay);
  }
}

static void fetch_done(CTUI_WM_VOLUME *volume, long now_ms) {
  close(volume->fetch_fd);
  volume->fetch_fd = -1;
  release(&volume->fetch_pidfd);

  if (volume->fetch_gen != volume->action_gen || volume->queued ||
      volume->act_fd >= 0) {
    /* a change went out meanwhile: this may predate it */
    want_fetch(volume, now_ms);
    return;
  }

  char *lines[4] = {0};
  char *text = volume->fetch_out.s;

  for (int i = 0; text && i < 4; i++) {
    lines[i] = text;
    text = strchr(text, '\n');

    if (text) {
      *text++ = '\0';
    }
  }

  if (ctui_wm_volume_parse(volume, lines[0], lines[1], lines[2], lines[3]) ==
      0) {
    notify(volume);
  }

  else if (volume->loaded) {
    ctui_log(E_WRN, "[CTUI_WM:VOLUME] - pactl gave no state; is "
                    "pipewire-pulse running?\n");
    items_free(volume->items, volume->count);
    volume->items = NULL;
    volume->count = 0;
    volume->loaded = 0;
    notify(volume);
  }
}

static void act_next(CTUI_WM_VOLUME *volume) {
  if (!volume->started || volume->act_fd >= 0 || !volume->queued) {
    return;
  }

  char **args = volume->queue[0];
  ctui_logf(E_DBG, "[CTUI_WM:VOLUME] - pactl %s %s %s\n", args[1], args[2],
            args[3] ? args[3] : "");
  volume->act_pidfd = run(args, &volume->act_fd);

  if (volume->act_pidfd < 0) {
    volume->act_fd = -1;
    ctui_logf(E_WRN, "[CTUI_WM:VOLUME] - can't run pactl %s\n", args[1]);
  }

  queue_free(args);
  memmove(volume->queue[0], volume->queue[1],
          (size_t)(volume->queued - 1) * sizeof volume->queue[0]);
  volume->queued--;
  memset(volume->queue[volume->queued], 0, sizeof volume->queue[0]);
}

void ctui_wm_volume_dispatch(CTUI_WM_VOLUME *volume, const struct pollfd *pfds,
                             int count, long now_ms) {
  for (int i = 0; i < count; i++) {
    if (!pfds[i].revents) {
      continue;
    }

    if (pfds[i].fd == volume->sub_fd) {
      sub_read(volume, now_ms);
    }

    else if (pfds[i].fd == volume->fetch_fd) {
      if (drain(volume->fetch_fd, &volume->fetch_out)) {
        fetch_done(volume, now_ms);
      }
    }

    else if (pfds[i].fd == volume->act_fd && drain(volume->act_fd, NULL)) {
      close(volume->act_fd);
      volume->act_fd = -1;
      release(&volume->act_pidfd);
      act_next(volume);
    }
  }

  act_next(volume);
}

long ctui_wm_volume_next_ms(const CTUI_WM_VOLUME *volume, long now_ms) {
  long next = -1;
  long at[] = {volume->sub_fd < 0 ? volume->sub_restart_ms : 0,
               /* a fetch waits for the changes in flight */
               volume->fetch_fd < 0 && !volume->queued && volume->act_fd < 0
                   ? volume->fetch_at_ms
                   : 0};

  for (int i = 0; i < 2; i++) {
    if (at[i]) {
      long in = at[i] > now_ms ? at[i] - now_ms : 0;
      next = next < 0 || in < next ? in : next;
    }
  }

  return next;
}

void ctui_wm_volume_tick(CTUI_WM_VOLUME *volume, long now_ms) {
  if (!volume->started) {
    return;
  }

  if (volume->sub_fd < 0 && volume->sub_restart_ms &&
      now_ms >= volume->sub_restart_ms) {
    sub_spawn(volume, now_ms);
  }

  if (volume->fetch_at_ms && now_ms >= volume->fetch_at_ms &&
      volume->fetch_fd < 0 && !volume->queued && volume->act_fd < 0) {
    char *argv[] = {"/bin/sh", "-c", (char *)CTUI_WM_VOLUME_FETCH, NULL};
    volume->fetch_at_ms = 0;
    volume->fetch_out.len = 0;

    if (volume->fetch_out.s) {
      volume->fetch_out.s[0] = '\0';
    }

    volume->fetch_gen = volume->action_gen;
    volume->fetch_pidfd = run(argv, &volume->fetch_fd);

    if (volume->fetch_pidfd < 0) {
      volume->fetch_fd = -1;
      volume->fetch_at_ms = now_ms + 1000;
    }
  }

  act_next(volume);
}
