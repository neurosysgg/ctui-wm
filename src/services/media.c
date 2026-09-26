/* strdup() is POSIX, not C11 */
#define _POSIX_C_SOURCE 200809L

#include "services/media.h"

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

void ctui_wm_media_init(CTUI_WM_MEDIA *m) { *m = (CTUI_WM_MEDIA){0}; }

static void player_free(CTUI_WM_PLAYER *p) {
  free(p->name);
  free(p->owner);
  free(p->identity);
  free(p->status);
  free(p->title);
  free(p->artist);
  free(p->album);
}

static void changed(CTUI_WM_MEDIA *m) {
  if (m->changed) {
    m->changed(m, m->userdata);
  }
}

static void set_str(char **field, const char *value) {
  free(*field);
  *field = strdup(value ? value : "");
}

CTUI_WM_PLAYER *ctui_wm_media_find(CTUI_WM_MEDIA *m, const char *name) {
  for (int i = 0; name && i < m->count; i++) {
    if (strcmp(m->players[i].name, name) == 0) {
      return &m->players[i];
    }
  }
  return NULL;
}

CTUI_WM_PLAYER *ctui_wm_media_add(CTUI_WM_MEDIA *m, const char *name,
                                  const char *owner, long now_ms) {
  CTUI_WM_PLAYER *p = ctui_wm_media_find(m, name);
  if (p) {
    set_str(&p->owner, owner);
    return p;
  }
  if (m->count == m->cap) {
    m->cap = m->cap ? m->cap * 2 : 4;
    m->players = realloc(m->players, (size_t)m->cap * sizeof *m->players);
  }
  p = &m->players[m->count++];
  *p = (CTUI_WM_PLAYER){.name = strdup(name), .rate = 1.0, .seen_ms = now_ms};
  set_str(&p->owner, owner);
  set_str(&p->identity, name + strlen(CTUI_WM_MPRIS_PREFIX));
  set_str(&p->status, "Stopped");
  set_str(&p->title, "");
  set_str(&p->artist, "");
  set_str(&p->album, "");
  return p;
}

int ctui_wm_media_remove(CTUI_WM_MEDIA *m, const char *name) {
  CTUI_WM_PLAYER *p = ctui_wm_media_find(m, name);
  if (!p) {
    return -1;
  }
  player_free(p);
  int i = (int)(p - m->players);
  memmove(p, p + 1, (size_t)(m->count - i - 1) * sizeof *p);
  m->count--;
  return 0;
}

long long ctui_wm_media_position(const CTUI_WM_PLAYER *p, long now_ms) {
  long long pos = p->position_us;
  if (strcmp(p->status, "Playing") == 0 && now_ms > p->position_ms) {
    pos += (long long)((double)(now_ms - p->position_ms) * 1000.0 * p->rate);
  }
  if (p->length_us > 0 && pos > p->length_us) {
    pos = p->length_us;
  }
  return pos < 0 ? 0 : pos;
}

void ctui_wm_media_set_status(CTUI_WM_PLAYER *p, const char *status,
                              long now_ms) {
  if (strcmp(p->status, status) == 0) {
    return;
  }
  p->position_us = ctui_wm_media_position(p, now_ms);
  p->position_ms = now_ms;
  if (strcmp(status, "Playing") == 0) {
    p->playing_ms = now_ms;
  }
  set_str(&p->status, status);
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

const CTUI_WM_PLAYER *ctui_wm_media_current(const CTUI_WM_MEDIA *m) {
  const CTUI_WM_PLAYER *best = NULL;
  for (int i = 0; i < m->count; i++) {
    const CTUI_WM_PLAYER *p = &m->players[i];
    if (p->loaded && (!best || better(p, best))) {
      best = p;
    }
  }
  return best;
}

static void player_json(const CTUI_WM_PLAYER *p, long now_ms,
                        CTUI_WM_BUF *out) {
  ctui_wm_buf_add(out, "{\"name\":", 8);
  ctui_wm_json_quote(out, p->name);
  ctui_wm_buf_add(out, ",\"identity\":", 12);
  ctui_wm_json_quote(out, p->identity);
  ctui_wm_buf_add(out, ",\"status\":", 10);
  ctui_wm_json_quote(out, p->status);
  ctui_wm_buf_add(out, ",\"title\":", 9);
  ctui_wm_json_quote(out, p->title);
  ctui_wm_buf_add(out, ",\"artist\":", 10);
  ctui_wm_json_quote(out, p->artist);
  ctui_wm_buf_add(out, ",\"album\":", 9);
  ctui_wm_json_quote(out, p->album);
  ctui_wm_buf_printf(
      out,
      ",\"length\":%lld,\"position\":%lld,\"rate\":%g,\"can_next\":%s,"
      "\"can_prev\":%s,\"can_play\":%s,\"can_pause\":%s,\"can_raise\":%s}",
      p->length_us, ctui_wm_media_position(p, now_ms), p->rate,
      p->can_next ? "true" : "false", p->can_prev ? "true" : "false",
      p->can_play ? "true" : "false", p->can_pause ? "true" : "false",
      p->can_raise ? "true" : "false");
}

void ctui_wm_media_json(const CTUI_WM_MEDIA *m, long now_ms,
                        CTUI_WM_BUF *out) {
  ctui_wm_buf_add(out, "{\"media\":[", 10);
  const CTUI_WM_PLAYER *cur = ctui_wm_media_current(m);
  if (cur) {
    player_json(cur, now_ms, out);
  }
  for (int i = 0; i < m->count; i++) {
    const CTUI_WM_PLAYER *p = &m->players[i];
    if (p->loaded && p != cur) {
      ctui_wm_buf_add(out, ",", 1);
      player_json(p, now_ms, out);
    }
  }
  ctui_wm_buf_add(out, "]}", 2);
}

/* --- the bus side --- */

static long mono_ms(void) {
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

/* an async call's context: replies are matched to the player by name,
 * and dropped if the store has been freed/re-joined since */
typedef struct {
  CTUI_WM_MEDIA *m;
  unsigned generation;
  int player_iface; /* a GetAll of the player interface */
  char name[];
} CALL;

static unsigned g_generation;

static CALL *call_new(CTUI_WM_MEDIA *m, const char *name) {
  size_t len = strlen(name);
  CALL *c = malloc(sizeof(*c) + len + 1);
  c->m = m;
  c->generation = g_generation;
  c->player_iface = 0;
  memcpy(c->name, name, len + 1);
  return c;
}

/* the player the reply is for, if it's still wanted */
static CTUI_WM_PLAYER *call_player(CALL *c) {
  return c->m->bus && c->generation == g_generation
             ? ctui_wm_media_find(c->m, c->name)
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
  } v;
  int r = sd_bus_message_read(msg, "v", type, &v);
  if (r < 0) {
    return r;
  }
  switch (type[0]) {
  case 'x':
    *out = (double)v.x;
    break;
  case 't':
    *out = (double)v.t;
    break;
  case 'i':
    *out = v.i;
    break;
  case 'u':
    *out = v.u;
    break;
  default:
    *out = v.d;
  }
  /* a player's inf/nan would reach the "media" broadcast as %g (no
     longer JSON) and its huge values a (long long) cast; 1e15 us is 31
     years */
  *out = !isfinite(*out) ? 0 : fmax(-1e15, fmin(1e15, *out));
  return r;
}

static int is_number(const char *type) {
  return strlen(type) == 1 && strchr("xtiud", type[0]);
}

/* Metadata: a{sv} inside the variant; the fields we show start empty, so
 * a new track without an album doesn't keep the old one */
static int read_metadata(sd_bus_message *msg, CTUI_WM_PLAYER *p) {
  set_str(&p->title, "");
  set_str(&p->artist, "");
  set_str(&p->album, "");
  p->length_us = 0;
  int r = sd_bus_message_enter_container(msg, 'v', "a{sv}");
  if (r < 0 || (r = sd_bus_message_enter_container(msg, 'a', "{sv}")) < 0) {
    return r;
  }
  while ((r = sd_bus_message_enter_container(msg, 'e', "sv")) > 0) {
    const char *key, *type;
    char t;
    if ((r = sd_bus_message_read(msg, "s", &key)) < 0 ||
        (r = sd_bus_message_peek_type(msg, &t, &type)) < 0) {
      return r;
    }
    const char *s;
    double num;
    if (strcmp(type, "s") == 0 && (strcmp(key, "xesam:title") == 0 ||
                                   strcmp(key, "xesam:album") == 0)) {
      if ((r = sd_bus_message_read(msg, "v", "s", &s)) >= 0) {
        set_str(strcmp(key, "xesam:title") == 0 ? &p->title : &p->album, s);
      }
    } else if (strcmp(key, "xesam:artist") == 0 && strcmp(type, "as") == 0) {
      /* several artists: "A, B" */
      CTUI_WM_BUF b = {0};
      ctui_wm_buf_add(&b, "", 0);
      if ((r = sd_bus_message_enter_container(msg, 'v', "as")) >= 0 &&
          (r = sd_bus_message_enter_container(msg, 'a', "s")) >= 0) {
        while ((r = sd_bus_message_read(msg, "s", &s)) > 0) {
          if (b.len) {
            ctui_wm_buf_add(&b, ", ", 2);
          }
          ctui_wm_buf_add(&b, s, strlen(s));
        }
        if (r >= 0 && (r = sd_bus_message_exit_container(msg)) >= 0) {
          r = sd_bus_message_exit_container(msg);
        }
      }
      set_str(&p->artist, b.s ? b.s : "");
      free(b.s);
    } else if (strcmp(key, "mpris:length") == 0 && is_number(type)) {
      if ((r = read_number(msg, type, &num)) >= 0) {
        p->length_us = (long long)num;
      }
    } else {
      r = sd_bus_message_skip(msg, "v");
    }
    if (r < 0 || (r = sd_bus_message_exit_container(msg)) < 0) {
      return r;
    }
  }
  if (r < 0 || (r = sd_bus_message_exit_container(msg)) < 0) {
    return r;
  }
  return sd_bus_message_exit_container(msg);
}

/* reads an a{sv} of player/root properties (GetAll's reply or
 * PropertiesChanged's second argument) into p. *track is set if Metadata
 * was in it. */
static int read_props(sd_bus_message *msg, CTUI_WM_PLAYER *p, long now,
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
  int r = sd_bus_message_enter_container(msg, 'a', "{sv}");
  if (r < 0) {
    return r;
  }
  while ((r = sd_bus_message_enter_container(msg, 'e', "sv")) > 0) {
    const char *key, *type;
    char t;
    if ((r = sd_bus_message_read(msg, "s", &key)) < 0 ||
        (r = sd_bus_message_peek_type(msg, &t, &type)) < 0) {
      return r;
    }
    const char *s;
    double num;
    int handled = 0;
    if (strcmp(type, "s") == 0 && (strcmp(key, "PlaybackStatus") == 0 ||
                                   strcmp(key, "Identity") == 0)) {
      handled = 1;
      if ((r = sd_bus_message_read(msg, "v", "s", &s)) >= 0) {
        if (key[0] == 'P') {
          ctui_wm_media_set_status(p, s, now);
        } else {
          set_str(&p->identity, s);
        }
      }
    } else if (strcmp(key, "Metadata") == 0 && strcmp(type, "a{sv}") == 0) {
      handled = 1;
      *track = 1;
      r = read_metadata(msg, p);
    } else if (strcmp(key, "Position") == 0 && is_number(type)) {
      handled = 1;
      if ((r = read_number(msg, type, &num)) >= 0) {
        p->position_us = (long long)num;
        p->position_ms = now;
      }
    } else if (strcmp(key, "Rate") == 0 && is_number(type)) {
      handled = 1;
      if ((r = read_number(msg, type, &num)) >= 0) {
        p->position_us = ctui_wm_media_position(p, now);
        p->position_ms = now;
        p->rate = fmax(-100, fmin(100, num));
      }
    } else if (strcmp(type, "b") == 0) {
      for (size_t i = 0; i < sizeof flags / sizeof *flags; i++) {
        if (strcmp(key, flags[i].name) == 0) {
          handled = 1;
          r = sd_bus_message_read(msg, "v", "b",
                                  (int *)((char *)p + flags[i].offset));
        }
      }
    }
    if (!handled) {
      r = sd_bus_message_skip(msg, "v");
    }
    if (r < 0 || (r = sd_bus_message_exit_container(msg)) < 0) {
      return r;
    }
  }
  return r < 0 ? r : sd_bus_message_exit_container(msg);
}

static int props_reply(sd_bus_message *msg, void *userdata,
                       sd_bus_error *err) {
  (void)err;
  CALL *c = userdata;
  CTUI_WM_PLAYER *p = call_player(c);
  const sd_bus_error *e = sd_bus_message_get_error(msg);
  int track = 0;
  if (p && e) {
    ctui_logf(E_WRN, "[CTUI_WM:MEDIA] - can't read %s: %s\n", c->name,
              e->message);
  } else if (p && read_props(msg, p, mono_ms(), &track) < 0) {
    ctui_logf(E_WRN, "[CTUI_WM:MEDIA] - %s sent malformed properties\n",
              c->name);
  } else if (p) {
    /* the root interface's reply (Identity) may come first: only the
     * player interface's makes it showable */
    if (!p->loaded && c->player_iface) {
      ctui_logf(E_INF, "[CTUI_WM:MEDIA] - player %s (%s) @ tick %d\n",
                p->name, p->status, ctui_tick_advance());
    }
    p->loaded |= c->player_iface;
    if (p->loaded) {
      changed(c->m);
    }
  }
  free(c);
  return 0;
}

static void get_all(CTUI_WM_MEDIA *m, CTUI_WM_PLAYER *p, const char *iface) {
  CALL *c = call_new(m, p->name);
  c->player_iface = strcmp(iface, CTUI_WM_MPRIS_PLAYER) == 0;
  if (sd_bus_call_method_async(m->bus, NULL, p->owner, CTUI_WM_MPRIS_PATH,
                               "org.freedesktop.DBus.Properties", "GetAll",
                               props_reply, c, "s", iface) < 0) {
    free(c);
  }
}

static void player_appeared(CTUI_WM_MEDIA *m, const char *name,
                            const char *owner) {
  if (strncmp(name, CTUI_WM_MPRIS_PREFIX, strlen(CTUI_WM_MPRIS_PREFIX)) !=
          0 ||
      strcmp(name, CTUI_WM_MPRIS_PROXY) == 0) {
    return;
  }
  CTUI_WM_PLAYER *p = ctui_wm_media_add(m, name, owner, mono_ms());
  get_all(m, p, CTUI_WM_MPRIS_ROOT);
  get_all(m, p, CTUI_WM_MPRIS_PLAYER);
}

static int owner_reply(sd_bus_message *msg, void *userdata,
                       sd_bus_error *err) {
  (void)err;
  CALL *c = userdata;
  const char *owner;
  if (c->m->bus && c->generation == g_generation &&
      !sd_bus_message_is_method_error(msg, NULL) &&
      sd_bus_message_read(msg, "s", &owner) >= 0) {
    player_appeared(c->m, c->name, owner);
  }
  free(c);
  return 0;
}

static int names_reply(sd_bus_message *msg, void *userdata,
                       sd_bus_error *err) {
  (void)err;
  CALL *c = userdata;
  CTUI_WM_MEDIA *m = c->m;
  const char *name;
  if (m->bus && c->generation == g_generation &&
      !sd_bus_message_is_method_error(msg, NULL) &&
      sd_bus_message_enter_container(msg, 'a', "s") >= 0) {
    while (sd_bus_message_read(msg, "s", &name) > 0) {
      if (strncmp(name, CTUI_WM_MPRIS_PREFIX,
                  strlen(CTUI_WM_MPRIS_PREFIX)) != 0) {
        continue;
      }
      CALL *oc = call_new(m, name);
      if (sd_bus_call_method_async(m->bus, NULL, "org.freedesktop.DBus",
                                   "/org/freedesktop/DBus",
                                   "org.freedesktop.DBus", "GetNameOwner",
                                   owner_reply, oc, "s", name) < 0) {
        free(oc);
      }
    }
  }
  free(c);
  return 0;
}

static int on_owner_changed(sd_bus_message *msg, void *userdata,
                            sd_bus_error *err) {
  (void)err;
  CTUI_WM_MEDIA *m = userdata;
  const char *name, *old, *owner;
  if (sd_bus_message_read(msg, "sss", &name, &old, &owner) < 0 ||
      strncmp(name, CTUI_WM_MPRIS_PREFIX, strlen(CTUI_WM_MPRIS_PREFIX)) !=
          0) {
    return 0;
  }
  if (owner[0]) {
    player_appeared(m, name, owner);
  } else if (ctui_wm_media_remove(m, name) == 0) {
    ctui_logf(E_INF, "[CTUI_WM:MEDIA] - player %s gone @ tick %d\n", name,
              ctui_tick_advance());
    changed(m);
  }
  return 0;
}

static void props_changed(CTUI_WM_MEDIA *m, CTUI_WM_PLAYER *p,
                          sd_bus_message *msg) {
  const char *iface;
  if (sd_bus_message_read(msg, "s", &iface) < 0 ||
      (strcmp(iface, CTUI_WM_MPRIS_PLAYER) != 0 &&
       strcmp(iface, CTUI_WM_MPRIS_ROOT) != 0)) {
    return;
  }
  int track = 0;
  if (read_props(msg, p, mono_ms(), &track) < 0) {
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
    get_all(m, p, iface);
  } else if (track) {
    /* a new track usually starts over, but only a few players say so */
    get_all(m, p, CTUI_WM_MPRIS_PLAYER);
  }
  if (p->loaded) {
    changed(m);
  }
}

/* a signal names its sender's connection, not which of its MPRIS names
 * it's about (one process may hold several, on the same object path): it
 * goes to each of them */
static int on_props_changed(sd_bus_message *msg, void *userdata,
                            sd_bus_error *err) {
  (void)err;
  CTUI_WM_MEDIA *m = userdata;
  const char *sender = sd_bus_message_get_sender(msg);
  for (int i = 0; sender && i < m->count; i++) {
    if (strcmp(m->players[i].owner, sender) == 0 &&
        sd_bus_message_rewind(msg, 1) >= 0) {
      props_changed(m, &m->players[i], msg);
    }
  }
  return 0;
}

static int on_seeked(sd_bus_message *msg, void *userdata, sd_bus_error *err) {
  (void)err;
  CTUI_WM_MEDIA *m = userdata;
  const char *sender = sd_bus_message_get_sender(msg);
  int64_t pos;
  if (!sender || sd_bus_message_read(msg, "x", &pos) < 0) {
    return 0;
  }
  for (int i = 0; i < m->count; i++) {
    CTUI_WM_PLAYER *p = &m->players[i];
    if (strcmp(p->owner, sender) == 0) {
      p->position_us = pos;
      p->position_ms = mono_ms();
      if (p->loaded) {
        changed(m);
      }
    }
  }
  return 0;
}

int ctui_wm_media_bus(CTUI_WM_MEDIA *m, sd_bus *bus) {
  m->bus = bus;
  g_generation++;
  int r = 0, s = 0;
  if (r >= 0) {
    r = sd_bus_add_match(bus, &m->slots[s++],
                         "type='signal',sender='org.freedesktop.DBus',"
                         "interface='org.freedesktop.DBus',"
                         "member='NameOwnerChanged',"
                         "arg0namespace='org.mpris.MediaPlayer2'",
                         on_owner_changed, m);
  }
  if (r >= 0) {
    r = sd_bus_match_signal(bus, &m->slots[s++], NULL, CTUI_WM_MPRIS_PATH,
                            "org.freedesktop.DBus.Properties",
                            "PropertiesChanged", on_props_changed, m);
  }
  if (r >= 0) {
    r = sd_bus_match_signal(bus, &m->slots[s++], NULL, CTUI_WM_MPRIS_PATH,
                            CTUI_WM_MPRIS_PLAYER, "Seeked", on_seeked, m);
  }
  CALL *c = call_new(m, "");
  if (r >= 0) {
    r = sd_bus_call_method_async(bus, NULL, "org.freedesktop.DBus",
                                 "/org/freedesktop/DBus",
                                 "org.freedesktop.DBus", "ListNames",
                                 names_reply, c, "");
  }
  if (r < 0) {
    free(c);
    ctui_logf(E_ERR, "[CTUI_WM:MEDIA] - can't join the bus: %s\n",
              strerror(-r));
    ctui_wm_media_free(m);
    return -1;
  }
  return 0;
}

void ctui_wm_media_free(CTUI_WM_MEDIA *m) {
  for (int i = 0; i < CTUI_WM_MEDIA_SLOTS; i++) {
    m->slots[i] = sd_bus_slot_unref(m->slots[i]);
  }
  for (int i = 0; i < m->count; i++) {
    player_free(&m->players[i]);
  }
  free(m->players);
  *m = (CTUI_WM_MEDIA){0};
  g_generation++;
}

static int action_reply(sd_bus_message *msg, void *userdata,
                        sd_bus_error *err) {
  (void)err;
  CALL *c = userdata;
  const sd_bus_error *e = sd_bus_message_get_error(msg);
  if (e) {
    ctui_logf(E_WRN, "[CTUI_WM:MEDIA] - %s refused: %s\n", c->name,
              e->message);
  }
  free(c);
  return 0;
}

int ctui_wm_media_action(CTUI_WM_MEDIA *m, const char *name,
                         const char *action) {
  static const struct {
    const char *action, *method;
  } methods[] = {{"play-pause", "PlayPause"}, {"play", "Play"},
                 {"pause", "Pause"},          {"stop", "Stop"},
                 {"next", "Next"},            {"previous", "Previous"},
                 {"raise", "Raise"}};
  const CTUI_WM_PLAYER *p = name && name[0] ? ctui_wm_media_find(m, name)
                                            : ctui_wm_media_current(m);
  const char *method = NULL;
  for (size_t i = 0; i < sizeof methods / sizeof *methods; i++) {
    if (strcmp(action, methods[i].action) == 0) {
      method = methods[i].method;
    }
  }
  if (!m->bus || !p || !method) {
    return -1;
  }
  ctui_logf(E_INF, "[CTUI_WM:MEDIA] - %s %s @ tick %d\n", action, p->name,
            ctui_tick_advance());
  CALL *c = call_new(m, p->name);
  int r = sd_bus_call_method_async(
      m->bus, NULL, p->owner, CTUI_WM_MPRIS_PATH,
      strcmp(method, "Raise") == 0 ? CTUI_WM_MPRIS_ROOT : CTUI_WM_MPRIS_PLAYER,
      method, action_reply, c, "");
  if (r < 0) {
    free(c);
    return -1;
  }
  return 0;
}
