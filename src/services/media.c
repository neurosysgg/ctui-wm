/* strdup() is POSIX, not C11 */
#define _POSIX_C_SOURCE 200809L

#include "services/media.h"

#include "json/json.h"

#include "ctui.h"

#include <math.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define CTUI_WM_MPRIS_PREFIX "org.mpris.MediaPlayer2."
#define CTUI_WM_MPRIS_PATH "/org/mpris/MediaPlayer2"
#define CTUI_WM_MPRIS_ROOT "org.mpris.MediaPlayer2"
#define CTUI_WM_MPRIS_PLAYER "org.mpris.MediaPlayer2.Player"
/* playerctld mirrors whichever player it thinks is current: showing it
 * would list every track twice */
#define CTUI_WM_MPRIS_PROXY "org.mpris.MediaPlayer2.playerctld"

/* --- the store --- */

void ctui_wm_media_init(CTUI_WM_MEDIA *media) { *media = (CTUI_WM_MEDIA){0}; }

static void player_free(CTUI_WM_PLAYER *player) {
  free(player->name);
  free(player->owner);
  free(player->identity);
  free(player->status);
  free(player->title);
  free(player->artist);
  free(player->album);
}

static void changed(CTUI_WM_MEDIA *media) {
  if (media->changed) {
    media->changed(media, media->userdata);
  }
}

static void set_str(char **field, const char *value) {
  free(*field);
  *field = strdup(value ? value : "");
}

CTUI_WM_PLAYER *ctui_wm_media_find(CTUI_WM_MEDIA *media, const char *name) {
  for (int i = 0; name && i < media->count; i++) {
    if (strcmp(media->players[i].name, name) == 0) {
      return &media->players[i];
    }
  }

  return NULL;
}

CTUI_WM_PLAYER *ctui_wm_media_add(CTUI_WM_MEDIA *media, const char *name,
                                  const char *owner, long now_ms) {
  CTUI_WM_PLAYER *player = ctui_wm_media_find(media, name);
  if (player) {
    set_str(&player->owner, owner);
    return player;
  }

  if (media->count == media->cap) {
    media->cap = media->cap ? media->cap * 2 : 4;
    media->players =
        realloc(media->players, (size_t)media->cap * sizeof *media->players);
  }

  player = &media->players[media->count++];
  *player =
      (CTUI_WM_PLAYER){.name = strdup(name), .rate = 1.0, .seen_ms = now_ms};
  set_str(&player->owner, owner);
  set_str(&player->identity, name + strlen(CTUI_WM_MPRIS_PREFIX));
  set_str(&player->status, "Stopped");
  set_str(&player->title, "");
  set_str(&player->artist, "");
  set_str(&player->album, "");

  return player;
}

int ctui_wm_media_remove(CTUI_WM_MEDIA *media, const char *name) {
  CTUI_WM_PLAYER *player = ctui_wm_media_find(media, name);
  if (!player) {
    return -1;
  }

  player_free(player);
  int i = (int)(player - media->players);

  memmove(player, player + 1, (size_t)(media->count - i - 1) * sizeof *player);
  media->count--;
  return 0;
}

long long ctui_wm_media_position(const CTUI_WM_PLAYER *player, long now_ms) {
  long long pos = player->position_us;
  if (strcmp(player->status, "Playing") == 0 && now_ms > player->position_ms) {
    pos += (long long)((double)(now_ms - player->position_ms) * 1000.0 *
                       player->rate);
  }

  if (player->length_us > 0 && pos > player->length_us) {
    pos = player->length_us;
  }

  return pos < 0 ? 0 : pos;
}

void ctui_wm_media_set_status(CTUI_WM_PLAYER *player, const char *status,
                              long now_ms) {
  if (strcmp(player->status, status) == 0) {
    return;
  }

  player->position_us = ctui_wm_media_position(player, now_ms);
  player->position_ms = now_ms;

  if (strcmp(status, "Playing") == 0) {
    player->playing_ms = now_ms;
  }

  set_str(&player->status, status);
}

/* ranks a player for ctui_wm_media_current(): playing beats not, then the
 * most recent start, then the newest */
static int better(const CTUI_WM_PLAYER *a, const CTUI_WM_PLAYER *b) {
  int pa = strcmp(a->status, "Playing") == 0;
  int pb = strcmp(b->status, "Playing") == 0;

  if (pa != pb) {
    return pa;
  }

  if (a->playing_ms != b->playing_ms) {
    return a->playing_ms > b->playing_ms;
  }

  return a->seen_ms > b->seen_ms;
}

const CTUI_WM_PLAYER *ctui_wm_media_current(const CTUI_WM_MEDIA *media) {
  const CTUI_WM_PLAYER *best = NULL;
  for (int i = 0; i < media->count; i++) {
    const CTUI_WM_PLAYER *player = &media->players[i];
    if (player->loaded && (!best || better(player, best))) {
      best = player;
    }
  }

  return best;
}

static void player_json(const CTUI_WM_PLAYER *player, long now_ms,
                        CTUI_BUF *out) {
  ctui_buf_add(out, "{\"name\":", 8);
  ctui_json_quote(out, player->name);
  ctui_buf_add(out, ",\"identity\":", 12);
  ctui_json_quote(out, player->identity);
  ctui_buf_add(out, ",\"status\":", 10);
  ctui_json_quote(out, player->status);
  ctui_buf_add(out, ",\"title\":", 9);
  ctui_json_quote(out, player->title);
  ctui_buf_add(out, ",\"artist\":", 10);
  ctui_json_quote(out, player->artist);
  ctui_buf_add(out, ",\"album\":", 9);
  ctui_json_quote(out, player->album);
  ctui_buf_printf(
      out,
      ",\"length\":%lld,\"position\":%lld,\"rate\":%g,\"can_next\":%s,"
      "\"can_prev\":%s,\"can_play\":%s,\"can_pause\":%s,\"can_raise\":%s}",
      player->length_us, ctui_wm_media_position(player, now_ms), player->rate,
      player->can_next ? "true" : "false", player->can_prev ? "true" : "false",
      player->can_play ? "true" : "false", player->can_pause ? "true" : "false",
      player->can_raise ? "true" : "false");
}

void ctui_wm_media_json(const CTUI_WM_MEDIA *media, long now_ms,
                        CTUI_BUF *out) {
  ctui_buf_add(out, "{\"media\":[", 10);
  const CTUI_WM_PLAYER *cur = ctui_wm_media_current(media);

  if (cur) {
    player_json(cur, now_ms, out);
  }

  for (int i = 0; i < media->count; i++) {
    const CTUI_WM_PLAYER *player = &media->players[i];
    if (player->loaded && player != cur) {
      ctui_buf_add(out, ",", 1);
      player_json(player, now_ms, out);
    }
  }

  ctui_buf_add(out, "]}", 2);
}

/* --- the bus side --- */

static long mono_ms(void) {
  struct timespec now;
  clock_gettime(CLOCK_MONOTONIC, &now);
  return now.tv_sec * 1000 + now.tv_nsec / 1000000;
}

/* an async call's context: replies are matched to the player by name,
 * and dropped if the store has been freed/re-joined since */
typedef struct {
  CTUI_WM_MEDIA *m;
  unsigned generation;
  int player_iface; /* a GetAll of the player interface */
  char name[];
} CALL;

/* bumped when the calls in flight go stale (the service gone, the state
 * freed); process-wide on purpose: the async calls are floating and point
 * at the state, which a reload frees and inits again in place -- a count
 * kept in it would start over and match a late reply from before */
static unsigned g_generation;

static CALL *call_new(CTUI_WM_MEDIA *media, const char *name) {
  size_t len = strlen(name);
  CALL *call = malloc(sizeof(*call) + len + 1);

  call->m = media;
  call->generation = g_generation;
  call->player_iface = 0;
  memcpy(call->name, name, len + 1);

  return call;
}

/* the player the reply is for, if it's still wanted */
static CTUI_WM_PLAYER *call_player(CALL *call) {
  return call->m->bus && call->generation == g_generation
             ? ctui_wm_media_find(call->m, call->name)
             : NULL;
}

/* reads a number of whatever integer/double type a player chose */
static int read_number(sd_bus_message *msg, const char *type, double *out) {
  union {
    int64_t x;
    uint64_t t;
    int32_t i;
    uint32_t u;
    double d;
  } number;
  int rc = sd_bus_message_read(msg, "v", type, &number);

  if (rc < 0) {
    return rc;
  }

  switch (type[0]) {
  case 'x':
    *out = (double)number.x;
    break;
  case 't':
    *out = (double)number.t;
    break;
  case 'i':
    *out = number.i;
    break;
  case 'u':
    *out = number.u;
    break;
  default:
    *out = number.d;
  }

  /* a player's inf/nan would reach the "media" broadcast as %g (no
     longer JSON) and its huge values a (long long) cast; 1e15 us is 31
     years */
  *out = !isfinite(*out) ? 0 : fmax(-1e15, fmin(1e15, *out));
  return rc;
}

static int is_number(const char *type) {
  return strlen(type) == 1 && strchr("xtiud", type[0]);
}

/* Metadata: a{sv} inside the variant; the fields we show start empty, so
 * a new track without an album doesn't keep the old one */
static int read_metadata(sd_bus_message *msg, CTUI_WM_PLAYER *player) {
  set_str(&player->title, "");
  set_str(&player->artist, "");
  set_str(&player->album, "");
  player->length_us = 0;
  int rc = sd_bus_message_enter_container(msg, 'v', "a{sv}");

  if (rc < 0 || (rc = sd_bus_message_enter_container(msg, 'a', "{sv}")) < 0) {
    return rc;
  }

  while ((rc = sd_bus_message_enter_container(msg, 'e', "sv")) > 0) {
    const char *key;
    const char *type;
    char type_at;

    if ((rc = sd_bus_message_read(msg, "s", &key)) < 0 ||
        (rc = sd_bus_message_peek_type(msg, &type_at, &type)) < 0) {
      return rc;
    }

    const char *text;
    double num;

    if (strcmp(type, "s") == 0 &&
        (strcmp(key, "xesam:title") == 0 || strcmp(key, "xesam:album") == 0)) {
      if ((rc = sd_bus_message_read(msg, "v", "s", &text)) >= 0) {
        set_str(strcmp(key, "xesam:title") == 0 ? &player->title
                                                : &player->album,
                text);
      }
    }

    else if (strcmp(key, "xesam:artist") == 0 && strcmp(type, "as") == 0) {
      /* several artists: "A, B" */
      CTUI_BUF buf = {0};
      ctui_buf_add(&buf, "", 0);

      if ((rc = sd_bus_message_enter_container(msg, 'v', "as")) >= 0 &&
          (rc = sd_bus_message_enter_container(msg, 'a', "s")) >= 0) {
        while ((rc = sd_bus_message_read(msg, "s", &text)) > 0) {
          if (buf.len) {
            ctui_buf_add(&buf, ", ", 2);
          }

          ctui_buf_add(&buf, text, strlen(text));
        }

        if (rc >= 0 && (rc = sd_bus_message_exit_container(msg)) >= 0) {
          rc = sd_bus_message_exit_container(msg);
        }
      }

      set_str(&player->artist, buf.s ? buf.s : "");
      free(buf.s);
    }

    else if (strcmp(key, "mpris:length") == 0 && is_number(type)) {
      if ((rc = read_number(msg, type, &num)) >= 0) {
        player->length_us = (long long)num;
      }
    }

    else {
      rc = sd_bus_message_skip(msg, "v");
    }

    if (rc < 0 || (rc = sd_bus_message_exit_container(msg)) < 0) {
      return rc;
    }
  }

  if (rc < 0 || (rc = sd_bus_message_exit_container(msg)) < 0) {
    return rc;
  }

  return sd_bus_message_exit_container(msg);
}

/* reads an a{sv} of player/root properties (GetAll's reply or
 * PropertiesChanged's second argument) into player. *track is set if Metadata
 * was in it. */
static int read_props(sd_bus_message *msg, CTUI_WM_PLAYER *player, long now,
                      int *track) {
  static const struct {
    const char *name;
    size_t offset;
  } flags[] = {
      {"CanGoNext", offsetof(CTUI_WM_PLAYER, can_next)},
      {"CanGoPrevious", offsetof(CTUI_WM_PLAYER, can_prev)},
      {"CanPlay", offsetof(CTUI_WM_PLAYER, can_play)},
      {"CanPause", offsetof(CTUI_WM_PLAYER, can_pause)},
      {"CanRaise", offsetof(CTUI_WM_PLAYER, can_raise)},
  };
  int rc = sd_bus_message_enter_container(msg, 'a', "{sv}");

  if (rc < 0) {
    return rc;
  }

  while ((rc = sd_bus_message_enter_container(msg, 'e', "sv")) > 0) {
    const char *key;
    const char *type;
    char type_at;

    if ((rc = sd_bus_message_read(msg, "s", &key)) < 0 ||
        (rc = sd_bus_message_peek_type(msg, &type_at, &type)) < 0) {
      return rc;
    }

    const char *text;
    double num;
    int handled = 0;

    if (strcmp(type, "s") == 0 &&
        (strcmp(key, "PlaybackStatus") == 0 || strcmp(key, "Identity") == 0)) {
      handled = 1;
      if ((rc = sd_bus_message_read(msg, "v", "s", &text)) >= 0) {
        if (key[0] == 'P') {
          ctui_wm_media_set_status(player, text, now);
        }

        else {
          set_str(&player->identity, text);
        }
      }
    }

    else if (strcmp(key, "Metadata") == 0 && strcmp(type, "a{sv}") == 0) {
      handled = 1;
      *track = 1;
      rc = read_metadata(msg, player);
    }

    else if (strcmp(key, "Position") == 0 && is_number(type)) {
      handled = 1;
      if ((rc = read_number(msg, type, &num)) >= 0) {
        player->position_us = (long long)num;
        player->position_ms = now;
      }
    }

    else if (strcmp(key, "Rate") == 0 && is_number(type)) {
      handled = 1;
      if ((rc = read_number(msg, type, &num)) >= 0) {
        player->position_us = ctui_wm_media_position(player, now);
        player->position_ms = now;
        player->rate = fmax(-100, fmin(100, num));
      }
    }

    else if (strcmp(type, "b") == 0) {
      for (size_t i = 0; i < sizeof flags / sizeof *flags; i++) {
        if (strcmp(key, flags[i].name) == 0) {
          handled = 1;
          rc = sd_bus_message_read(msg, "v", "b",
                                   (int *)((char *)player + flags[i].offset));
        }
      }
    }

    if (!handled) {
      rc = sd_bus_message_skip(msg, "v");
    }

    if (rc < 0 || (rc = sd_bus_message_exit_container(msg)) < 0) {
      return rc;
    }
  }

  return rc < 0 ? rc : sd_bus_message_exit_container(msg);
}

static int props_reply(sd_bus_message *msg, void *userdata, sd_bus_error *err) {
  (void)err;
  CALL *call = userdata;
  CTUI_WM_PLAYER *player = call_player(call);
  const sd_bus_error *bus_err = sd_bus_message_get_error(msg);
  int track = 0;

  if (player && bus_err) {
    ctui_logf(E_WRN, "[CTUI_WM:MEDIA] - can't read %s: %s\n", call->name,
              bus_err->message);
  }

  else if (player && read_props(msg, player, mono_ms(), &track) < 0) {
    ctui_logf(E_WRN, "[CTUI_WM:MEDIA] - %s sent malformed properties\n",
              call->name);
  }

  else if (player) {
    /* the root interface's reply (Identity) may come first: only the
     * player interface's makes it showable */
    if (!player->loaded && call->player_iface) {
      ctui_logf(E_INF, "[CTUI_WM:MEDIA] - player %s (%s) @ tick %d\n",
                player->name, player->status, ctui_tick_advance());
    }

    player->loaded |= call->player_iface;
    if (player->loaded) {
      changed(call->m);
    }
  }

  free(call);
  return 0;
}

static void get_all(CTUI_WM_MEDIA *media, CTUI_WM_PLAYER *player,
                    const char *iface) {
  CALL *call = call_new(media, player->name);
  call->player_iface = strcmp(iface, CTUI_WM_MPRIS_PLAYER) == 0;

  if (sd_bus_call_method_async(media->bus, NULL, player->owner,
                               CTUI_WM_MPRIS_PATH,
                               "org.freedesktop.DBus.Properties", "GetAll",
                               props_reply, call, "s", iface) < 0) {
    free(call);
  }
}

static void player_appeared(CTUI_WM_MEDIA *media, const char *name,
                            const char *owner) {
  if (strncmp(name, CTUI_WM_MPRIS_PREFIX, strlen(CTUI_WM_MPRIS_PREFIX)) != 0 ||
      strcmp(name, CTUI_WM_MPRIS_PROXY) == 0) {
    return;
  }

  CTUI_WM_PLAYER *player = ctui_wm_media_add(media, name, owner, mono_ms());
  get_all(media, player, CTUI_WM_MPRIS_ROOT);
  get_all(media, player, CTUI_WM_MPRIS_PLAYER);
}

static int owner_reply(sd_bus_message *msg, void *userdata, sd_bus_error *err) {
  (void)err;
  CALL *call = userdata;
  const char *owner;

  if (call->m->bus && call->generation == g_generation &&
      !sd_bus_message_is_method_error(msg, NULL) &&
      sd_bus_message_read(msg, "s", &owner) >= 0) {
    player_appeared(call->m, call->name, owner);
  }

  free(call);
  return 0;
}

static int names_reply(sd_bus_message *msg, void *userdata, sd_bus_error *err) {
  (void)err;
  CALL *call = userdata;
  CTUI_WM_MEDIA *media = call->m;
  const char *name;

  if (media->bus && call->generation == g_generation &&
      !sd_bus_message_is_method_error(msg, NULL) &&
      sd_bus_message_enter_container(msg, 'a', "s") >= 0) {
    while (sd_bus_message_read(msg, "s", &name) > 0) {
      if (strncmp(name, CTUI_WM_MPRIS_PREFIX, strlen(CTUI_WM_MPRIS_PREFIX)) !=
          0) {
        continue;
      }

      CALL *owner_call = call_new(media, name);
      if (sd_bus_call_method_async(media->bus, NULL, "org.freedesktop.DBus",
                                   "/org/freedesktop/DBus",
                                   "org.freedesktop.DBus", "GetNameOwner",
                                   owner_reply, owner_call, "s", name) < 0) {
        free(owner_call);
      }
    }
  }

  free(call);
  return 0;
}

static int on_owner_changed(sd_bus_message *msg, void *userdata,
                            sd_bus_error *err) {
  (void)err;
  CTUI_WM_MEDIA *media = userdata;
  const char *name;
  const char *old;
  const char *owner;

  if (sd_bus_message_read(msg, "sss", &name, &old, &owner) < 0 ||
      strncmp(name, CTUI_WM_MPRIS_PREFIX, strlen(CTUI_WM_MPRIS_PREFIX)) != 0) {
    return 0;
  }

  if (owner[0]) {
    player_appeared(media, name, owner);
  }

  else if (ctui_wm_media_remove(media, name) == 0) {
    ctui_logf(E_INF, "[CTUI_WM:MEDIA] - player %s gone @ tick %d\n", name,
              ctui_tick_advance());
    changed(media);
  }

  return 0;
}

static void props_changed(CTUI_WM_MEDIA *media, CTUI_WM_PLAYER *player,
                          sd_bus_message *msg) {
  const char *iface;
  if (sd_bus_message_read(msg, "s", &iface) < 0 ||
      (strcmp(iface, CTUI_WM_MPRIS_PLAYER) != 0 &&
       strcmp(iface, CTUI_WM_MPRIS_ROOT) != 0)) {
    return;
  }

  int track = 0;
  if (read_props(msg, player, mono_ms(), &track) < 0) {
    return;
  }

  /* properties that changed without saying to what: read them again */
  const char *gone;
  int invalidated = 0;

  if (sd_bus_message_enter_container(msg, 'a', "s") >= 0) {
    while (sd_bus_message_read(msg, "s", &gone) > 0) {
      invalidated = 1;
    }
  }

  if (invalidated) {
    get_all(media, player, iface);
  }

  else if (track) {
    /* a new track usually starts over, but only a few players say so */
    get_all(media, player, CTUI_WM_MPRIS_PLAYER);
  }

  if (player->loaded) {
    changed(media);
  }
}

/* a signal names its sender's connection, not which of its MPRIS names
 * it's about (one process may hold several, on the same object path): it
 * goes to each of them */
static int on_props_changed(sd_bus_message *msg, void *userdata,
                            sd_bus_error *err) {
  (void)err;
  CTUI_WM_MEDIA *media = userdata;
  const char *sender = sd_bus_message_get_sender(msg);

  for (int i = 0; sender && i < media->count; i++) {
    if (strcmp(media->players[i].owner, sender) == 0 &&
        sd_bus_message_rewind(msg, 1) >= 0) {
      props_changed(media, &media->players[i], msg);
    }
  }

  return 0;
}

static int on_seeked(sd_bus_message *msg, void *userdata, sd_bus_error *err) {
  (void)err;
  CTUI_WM_MEDIA *media = userdata;
  const char *sender = sd_bus_message_get_sender(msg);
  int64_t pos;

  if (!sender || sd_bus_message_read(msg, "x", &pos) < 0) {
    return 0;
  }

  for (int i = 0; i < media->count; i++) {
    CTUI_WM_PLAYER *player = &media->players[i];
    if (strcmp(player->owner, sender) == 0) {
      player->position_us = pos;
      player->position_ms = mono_ms();

      if (player->loaded) {
        changed(media);
      }
    }
  }

  return 0;
}

int ctui_wm_media_bus(CTUI_WM_MEDIA *media, sd_bus *bus) {
  media->bus = bus;
  g_generation++;
  int result = 0;
  int slot = 0;

  if (result >= 0) {
    result = sd_bus_add_match(bus, &media->slots[slot++],
                              "type='signal',sender='org.freedesktop.DBus',"
                              "interface='org.freedesktop.DBus',"
                              "member='NameOwnerChanged',"
                              "arg0namespace='org.mpris.MediaPlayer2'",
                              on_owner_changed, media);
  }

  if (result >= 0) {
    result = sd_bus_match_signal(bus, &media->slots[slot++], NULL,
                                 CTUI_WM_MPRIS_PATH,
                                 "org.freedesktop.DBus.Properties",
                                 "PropertiesChanged", on_props_changed, media);
  }

  if (result >= 0) {
    result = sd_bus_match_signal(bus, &media->slots[slot++], NULL,
                                 CTUI_WM_MPRIS_PATH, CTUI_WM_MPRIS_PLAYER,
                                 "Seeked", on_seeked, media);
  }

  CALL *call = call_new(media, "");
  if (result >= 0) {
    result = sd_bus_call_method_async(
        bus, NULL, "org.freedesktop.DBus", "/org/freedesktop/DBus",
        "org.freedesktop.DBus", "ListNames", names_reply, call, "");
  }

  if (result < 0) {
    free(call);
    ctui_logf(E_ERR, "[CTUI_WM:MEDIA] - can't join the bus: %s\n",
              strerror(-result));
    ctui_wm_media_free(media);

    return -1;
  }

  return 0;
}

void ctui_wm_media_free(CTUI_WM_MEDIA *media) {
  for (int i = 0; i < CTUI_WM_MEDIA_SLOTS; i++) {
    media->slots[i] = sd_bus_slot_unref(media->slots[i]);
  }

  for (int i = 0; i < media->count; i++) {
    player_free(&media->players[i]);
  }

  free(media->players);
  *media = (CTUI_WM_MEDIA){0};
  g_generation++;
}

static int action_reply(sd_bus_message *msg, void *userdata,
                        sd_bus_error *err) {
  (void)err;
  CALL *call = userdata;
  const sd_bus_error *bus_err = sd_bus_message_get_error(msg);

  if (bus_err) {
    ctui_logf(E_WRN, "[CTUI_WM:MEDIA] - %s refused: %s\n", call->name,
              bus_err->message);
  }

  free(call);
  return 0;
}

int ctui_wm_media_action(CTUI_WM_MEDIA *media, const char *name,
                         const char *action) {
  static const struct {
    const char *action, *method;
  } methods[] = {{"play-pause", "PlayPause"},
                 {"play", "Play"},
                 {"pause", "Pause"},
                 {"stop", "Stop"},
                 {"next", "Next"},
                 {"previous", "Previous"},
                 {"raise", "Raise"}};
  const CTUI_WM_PLAYER *player = name && name[0]
                                     ? ctui_wm_media_find(media, name)
                                     : ctui_wm_media_current(media);
  const char *method = NULL;

  for (size_t i = 0; i < sizeof methods / sizeof *methods; i++) {
    if (strcmp(action, methods[i].action) == 0) {
      method = methods[i].method;
    }
  }

  if (!media->bus || !player || !method) {
    return -1;
  }

  ctui_logf(E_INF, "[CTUI_WM:MEDIA] - %s %s @ tick %d\n", action, player->name,
            ctui_tick_advance());
  CALL *call = call_new(media, player->name);
  int rc = sd_bus_call_method_async(
      media->bus, NULL, player->owner, CTUI_WM_MPRIS_PATH,
      strcmp(method, "Raise") == 0 ? CTUI_WM_MPRIS_ROOT : CTUI_WM_MPRIS_PLAYER,
      method, action_reply, call, "");

  if (rc < 0) {
    free(call);
    return -1;
  }

  return 0;
}
