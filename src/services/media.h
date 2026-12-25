#ifndef CTUI_WM_MEDIA_H
#define CTUI_WM_MEDIA_H

#include "base/bus.h"
#include "json/buf.h"

/* Media players (MPRIS), followed by the supervisor: every
 * org.mpris.MediaPlayer2.* name on the bus, its identity, playback status,
 * track and position. Zones get them as JSON from the hub (one client for
 * every "media" widget) and send play/pause/next/... back the same way.
 *
 * Properties arrive with GetAll when a player shows up, then from its
 * PropertiesChanged signals, which carry the new values (the same a{sv}
 * GetAll returns). Position never signals while it just runs: it's read
 * with the rest, moved by Seeked, and extrapolated (position + elapsed *
 * rate while Playing): here for every snapshot, and in the widget
 * between snapshots.
 *
 * Like tray.h, the store is plain data (the tests drive it directly);
 * ctui_wm_media_bus() follows the players on a bus. */

typedef struct {
  char *name;  /* org.mpris.MediaPlayer2.<x> */
  char *owner; /* its unique name, what signals come from */
  char *identity, *status, *title, *artist, *album;
  long long length_us, position_us;
  long position_ms; /* monotonic ms position_us was true at */
  double rate;
  int can_next, can_prev, can_play, can_pause, can_raise;
  int loaded;      /* the player interface's GetAll has arrived */
  long playing_ms; /* monotonic ms it last started playing (0 = never) */
  long seen_ms;    /* ... it was added: the tie-break for never-played */
} CTUI_WM_PLAYER;

#define CTUI_WM_MEDIA_SLOTS 4

typedef struct CTUI_WM_MEDIA CTUI_WM_MEDIA;
struct CTUI_WM_MEDIA {
  CTUI_WM_PLAYER *players; /* in the order they appeared */
  int count, cap;
  /* called after every change, e.g. to push the new state to the hub */
  void (*changed)(CTUI_WM_MEDIA *media, void *userdata);
  void *userdata;
  /* set by ctui_wm_media_bus() */
  sd_bus *bus;
  sd_bus_slot *slots[CTUI_WM_MEDIA_SLOTS];
};

void ctui_wm_media_init(CTUI_WM_MEDIA *media);
/* drops the matches (if any) and every player, silently */
void ctui_wm_media_free(CTUI_WM_MEDIA *media);

CTUI_WM_PLAYER *ctui_wm_media_find(CTUI_WM_MEDIA *media, const char *name);
/* adds a player (no-op returning the existing one if it's there; a new
 * owner replaces the old one). It stays out of the JSON until loaded. */
CTUI_WM_PLAYER *ctui_wm_media_add(CTUI_WM_MEDIA *media, const char *name,
                                  const char *owner, long now_ms);
/* -1 if there's no such player */
int ctui_wm_media_remove(CTUI_WM_MEDIA *media, const char *name);
/* where the track is at now_ms, extrapolated while Playing and capped at
 * the length */
long long ctui_wm_media_position(const CTUI_WM_PLAYER *player, long now_ms);
/* a new PlaybackStatus; stamps playing_ms when it turns "Playing", and
 * pins the position there so extrapolation starts/stops at the switch */
void ctui_wm_media_set_status(CTUI_WM_PLAYER *player, const char *status,
                              long now_ms);

/* the player to show and control by default: the one that most recently
 * started playing among those playing now, else among all, else the
 * newest; NULL if none is loaded */
const CTUI_WM_PLAYER *ctui_wm_media_current(const CTUI_WM_MEDIA *media);

/* the loaded players as one JSON object for the hub, the current one
 * first: {"media":[{"name","identity","status","title","artist","album",
 * "length","position","rate","can_next","can_prev","can_play",
 * "can_pause","can_raise"},...]}; length/position in microseconds,
 * position as of now_ms */
void ctui_wm_media_json(const CTUI_WM_MEDIA *media, long now_ms, CTUI_BUF *out);

/* follows the players on bus. 0 on success. */
int ctui_wm_media_bus(CTUI_WM_MEDIA *media, sd_bus *bus);

/* the user asked player name ("" = the current one) to "play-pause",
 * "play", "pause", "stop", "next", "previous" or "raise". Async; -1 if
 * there's no such player/action or no bus. */
int ctui_wm_media_action(CTUI_WM_MEDIA *media, const char *name,
                         const char *action);

#endif
