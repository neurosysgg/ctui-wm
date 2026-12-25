#ifndef CTUI_WM_VOLUME_H
#define CTUI_WM_VOLUME_H

#include "json/buf.h"

#include <poll.h>
#include <sys/types.h>

/* Audio volume, followed by the supervisor: the output devices (sinks),
 * input devices (sources, monitors left out), which of them are the
 * defaults, and the applications' playback streams (sink-inputs), each
 * with its volume and mute. Zones get them as JSON from the hub (one
 * client for every "volume" widget) and send volume/mute/default changes
 * back the same way.
 *
 * PipeWire has no DBus volume API, so this talks to pipewire-pulse
 * through pactl child processes (KISS; libpulse would mean a second main
 * loop): `pactl subscribe` runs for good and says when something changed,
 * a `pactl -f json` round (info + list sinks/sources/sink-inputs) reads
 * the new state, and every change the user asks for is one `pactl set-*`
 * run. Changes are applied to the store at once (so a quick second wheel
 * step builds on the first), run one at a time in order, and a queued
 * change of the same thing is replaced rather than repeated. A refetch
 * that raced a change is thrown away and redone.
 *
 * Like media.h, the store is plain data (the tests feed it pactl's JSON
 * directly); ctui_wm_volume_start() runs the pactl side. */

typedef enum {
  CTUI_WM_AUDIO_SINK,
  CTUI_WM_AUDIO_SOURCE,
  CTUI_WM_AUDIO_STREAM,
} CTUI_WM_AUDIO_KIND;

/* pulse's PA_CHANNELS_MAX */
#define CTUI_WM_AUDIO_CHANNELS 32

typedef struct {
  CTUI_WM_AUDIO_KIND kind;
  unsigned index; /* pulse index; what a stream is known by */
  char *name;     /* device name ("" for a stream) */
  char *label;    /* device description / the stream's application */
  char *detail;   /* the stream's media.name ("" for a device) */
  int percent;    /* the loudest channel, in % of 100% (65536) */
  /* each channel's volume in pulse units, in the channel map's order: a
   * change scales them all alike, so a balance set elsewhere stays */
  unsigned vol[CTUI_WM_AUDIO_CHANNELS];
  int channels;
  int mute;
  int is_default; /* the default sink/source */
  unsigned sink;  /* a stream's sink index */
} CTUI_WM_AUDIO;

#define CTUI_WM_VOLUME_QUEUE 16
/* pactl, verb, target, a value per channel, NULL */
#define CTUI_WM_VOLUME_ARGS (3 + CTUI_WM_AUDIO_CHANNELS + 1)

typedef struct CTUI_WM_VOLUME CTUI_WM_VOLUME;
struct CTUI_WM_VOLUME {
  CTUI_WM_AUDIO *items; /* sinks, sources, then streams, pactl's order */
  int count;
  int loaded; /* a fetch has arrived (else there's no pulse server yet) */
  /* called after every change, e.g. to push the new state to the hub */
  void (*changed)(CTUI_WM_VOLUME *volume, void *userdata);
  void *userdata;

  /* the pactl side, ctui_wm_volume_start() on; all fds -1 when idle */
  int started;
  int sub_pidfd; /* pactl subscribe (a pidfd: the supervisor's
                  * waitpid(-1) may reap it, and its pid be reused) */
  int sub_fd;
  CTUI_BUF sub_line;   /* its partial line */
  long sub_restart_ms; /* respawn it at (0 = not scheduled) */
  int sub_fails;
  int fetch_pidfd; /* the pactl -f json round */
  int fetch_fd;
  CTUI_BUF fetch_out;
  unsigned fetch_gen; /* action_gen when it started */
  long fetch_at_ms;   /* start a fetch at (0 = none wanted) */
  int act_pidfd;      /* the pactl set-* running; its stdout EOFs on exit */
  int act_fd;
  unsigned action_gen; /* bumped by every change the user asks for */
  char *queue[CTUI_WM_VOLUME_QUEUE][CTUI_WM_VOLUME_ARGS]; /* pactl args */
  int queued;
};

void ctui_wm_volume_init(CTUI_WM_VOLUME *volume);
/* stops the pactl children (if any) and drops everything, silently */
void ctui_wm_volume_free(CTUI_WM_VOLUME *volume);

/* replaces the store with one pactl round: the texts of `pactl -f json
 * info`, `list sinks`, `list sources` and `list sink-inputs`. Monitor
 * sources and streams without a client (loopbacks, combine sinks: pulse
 * modules' own streams) are left out. -1 (store unchanged) if a text
 * doesn't parse. */
int ctui_wm_volume_parse(CTUI_WM_VOLUME *volume, const char *info,
                         const char *sinks, const char *sources,
                         const char *streams);

/* kind "sink"/"source"/"stream", key = the device name or the stream's
 * index as a string; NULL if there's no such thing */
CTUI_WM_AUDIO *ctui_wm_volume_find(CTUI_WM_VOLUME *volume, const char *kind,
                                   const char *key);

/* the store as one JSON object for the hub: {"volume":{"loaded",
 * "sinks":[{"name","label","percent","mute","default"}],"sources":[...],
 * "streams":[{"index","label","detail","percent","mute","sink"}]}} */
void ctui_wm_volume_json(const CTUI_WM_VOLUME *volume, CTUI_BUF *out);

/* the loudest any "set"/"step" goes, in % (pavucontrol's slider ends at
 * 153) */
#define CTUI_WM_VOLUME_LIMIT 150

/* the user asked to change something (kind/key as for find()):
 *  - "set": volume to value %, at most max %
 *  - "step": volume by value % (snapped to multiples of it), at most max %
 *  (both for the loudest channel, the others scaled with it: pactl gets a
 *  value per channel then, or one "N%" while they're all alike)
 * max is capped at CTUI_WM_VOLUME_LIMIT (0 = that): whoever asks, the
 * speakers never get more
 *  - "mute": toggle mute
 *  - "default": make this device the default
 * Updates the store at once (calling changed) and queues the pactl run
 * (none before start()). -1 if there's no such thing or action. */
int ctui_wm_volume_command(CTUI_WM_VOLUME *volume, const char *action,
                           const char *kind, const char *key, int value,
                           int max);

/* starts pactl subscribe and a first fetch. 0 on success (a missing
 * pactl or pulse server is retried later, logged). */
int ctui_wm_volume_start(CTUI_WM_VOLUME *volume);
/* fills up to cap pollfds (the running children's pipes); returns how
 * many */
int ctui_wm_volume_prepare(CTUI_WM_VOLUME *volume, struct pollfd *pfds,
                           int cap);
/* reads what poll() reported on them */
void ctui_wm_volume_dispatch(CTUI_WM_VOLUME *volume, const struct pollfd *pfds,
                             int count, long now_ms);
/* ms until the next timed step (a debounced fetch, a respawn), -1 none;
 * and taking the steps that are due */
long ctui_wm_volume_next_ms(const CTUI_WM_VOLUME *volume, long now_ms);
void ctui_wm_volume_tick(CTUI_WM_VOLUME *volume, long now_ms);

/* whether a `pactl subscribe` line asks for a refetch: sink, source,
 * sink-input, server and card events do; clients (our own pactl runs are
 * clients), source-outputs and modules don't */
int ctui_wm_volume_event_matters(const char *line);

#endif
