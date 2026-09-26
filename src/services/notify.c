/* strdup() is POSIX, not C11 */
#define _POSIX_C_SOURCE 200809L

#include "services/notify.h"

#include "ctui.h"

#include <errno.h>
#include <stdlib.h>
#include <string.h>

#define CTUI_WM_NOTIFY_NAME "org.freedesktop.Notifications"
#define CTUI_WM_NOTIFY_PATH "/org/freedesktop/Notifications"

void ctui_wm_notify_init(CTUI_WM_NOTIFY *n) {
  *n = (CTUI_WM_NOTIFY){.next_id = 1, .timeout_ms = 5000, .history = 50};
}

static void note_free(CTUI_WM_NOTE *note) {
  free(note->app);
  free(note->icon);
  free(note->image);
  free(note->desktop);
  free(note->icon_path);
  free(note->pixels);
  free(note->summary);
  free(note->body);
  for (int i = 0; i < note->action_count * 2; i++) {
    free(note->actions[i]);
  }
  free(note->actions);
}

void ctui_wm_notify_free(CTUI_WM_NOTIFY *n) {
  if (n->bus) {
    sd_bus_release_name(n->bus, CTUI_WM_NOTIFY_NAME);
  }
  sd_bus_slot_unref(n->slot);
  for (int i = 0; i < n->count; i++) {
    note_free(&n->notes[i]);
  }
  free(n->notes);
  n->notes = NULL;
  n->count = n->cap = 0;
  n->bus = NULL;
  n->slot = NULL;
}

static CTUI_WM_NOTE *find(CTUI_WM_NOTIFY *n, unsigned id) {
  for (int i = 0; i < n->count; i++) {
    if (n->notes[i].id == id) {
      return &n->notes[i];
    }
  }
  return NULL;
}

static void changed(CTUI_WM_NOTIFY *n) {
  if (n->changed) {
    n->changed(n, n->userdata);
  }
}

static void signal_closed(CTUI_WM_NOTIFY *n, unsigned id, int reason) {
  ctui_logf(E_INF, "[CTUI_WM:NOTIFY] - %u closed, reason %d @ tick %d\n", id,
            reason, ctui_tick_advance());
  if (n->bus) {
    sd_bus_emit_signal(n->bus, CTUI_WM_NOTIFY_PATH, CTUI_WM_NOTIFY_NAME,
                       "NotificationClosed", "uu", id, (unsigned)reason);
  }
}

/* drops notes[i] without telling anyone */
static void remove_at(CTUI_WM_NOTIFY *n, int i) {
  note_free(&n->notes[i]);
  memmove(&n->notes[i], &n->notes[i + 1],
          (size_t)(n->count - i - 1) * sizeof *n->notes);
  n->count--;
}

static char *dup_or_empty(const char *s) { return strdup(s ? s : ""); }

/* a file:// URI as a path (the spec allows both); others as they are */
static char *dup_path(const char *s) {
  if (s && strncmp(s, "file://", 7) == 0) {
    s += 7;
  }
  return dup_or_empty(s);
}

unsigned char *ctui_wm_notify_scale_rgba(const unsigned char *px, int w, int h,
                                         int stride, int channels, int max,
                                         int *ow, int *oh) {
  if (!px || w <= 0 || h <= 0 || max <= 0 || (channels != 3 && channels != 4) ||
      stride < w * channels) {
    return NULL;
  }
  int nw = w, nh = h;
  if (w > max || h > max) {
    nw = w >= h ? max : (int)((long)w * max / h);
    nh = h > w ? max : (int)((long)h * max / w);
    nw = nw > 0 ? nw : 1;
    nh = nh > 0 ? nh : 1;
  }
  unsigned char *out = malloc((size_t)nw * nh * 4);
  if (!out) {
    return NULL;
  }
  for (int y = 0; y < nh; y++) {
    int y0 = (int)((long)y * h / nh), y1 = (int)((long)(y + 1) * h / nh);
    y1 = y1 > y0 ? y1 : y0 + 1;
    for (int x = 0; x < nw; x++) {
      int x0 = (int)((long)x * w / nw), x1 = (int)((long)(x + 1) * w / nw);
      x1 = x1 > x0 ? x1 : x0 + 1;
      unsigned long sum[4] = {0}, count = 0;
      for (int sy = y0; sy < y1; sy++) {
        const unsigned char *row = px + (size_t)sy * stride;
        for (int sx = x0; sx < x1; sx++) {
          const unsigned char *p = row + (size_t)sx * channels;
          unsigned a = channels == 4 ? p[3] : 255;
          /* colors weighted by alpha, so transparent edges don't darken */
          sum[0] += p[0] * a, sum[1] += p[1] * a, sum[2] += p[2] * a;
          sum[3] += a;
          count++;
        }
      }
      unsigned char *o = out + ((size_t)y * nw + x) * 4;
      for (int c = 0; c < 3; c++) {
        o[c] = sum[3] ? (unsigned char)(sum[c] / sum[3]) : 0;
      }
      o[3] = (unsigned char)(sum[3] / count);
    }
  }
  *ow = nw, *oh = nh;
  return out;
}

unsigned ctui_wm_notify_add(CTUI_WM_NOTIFY *n, const CTUI_WM_NOTE_SPEC *spec,
                            long now_ms) {
  CTUI_WM_NOTE *note = spec->replaces_id ? find(n, spec->replaces_id) : NULL;
  if (note) {
    unsigned id = note->id;
    note_free(note);
    *note = (CTUI_WM_NOTE){.id = id};
  } else {
    if (n->count == n->cap) {
      n->cap = n->cap ? n->cap * 2 : 16;
      n->notes = realloc(n->notes, (size_t)n->cap * sizeof *n->notes);
    }
    note = &n->notes[n->count++];
    *note = (CTUI_WM_NOTE){.id = n->next_id++};
    if (n->next_id == 0) {
      n->next_id = 1; /* 0 means "no id" in the spec */
    }
  }

  note->app = dup_or_empty(spec->app);
  note->icon = dup_path(spec->icon);
  note->image = dup_path(spec->image);
  note->desktop = dup_or_empty(spec->desktop);
  if (spec->data) {
    note->pixels = ctui_wm_notify_scale_rgba(
        spec->data, spec->data_w, spec->data_h, spec->data_stride,
        spec->data_channels, CTUI_WM_NOTE_ICON_PX, &note->pixels_w,
        &note->pixels_h);
  }
  note->summary = dup_or_empty(spec->summary);
  note->body = dup_or_empty(spec->body);
  int pairs = 0;
  while (spec->actions && spec->actions[pairs * 2] &&
         spec->actions[pairs * 2 + 1]) {
    pairs++;
  }
  note->action_count = pairs;
  note->actions = pairs ? malloc((size_t)pairs * 2 * sizeof(char *)) : NULL;
  for (int i = 0; i < pairs * 2; i++) {
    note->actions[i] = strdup(spec->actions[i]);
  }
  note->urgency = spec->urgency < 0 ? 0 : spec->urgency > 2 ? 2 : spec->urgency;
  note->transient = spec->transient;
  note->resident = spec->resident;
  note->time = time(NULL);

  int timeout = spec->timeout_ms;
  if (timeout < 0) {
    timeout = note->urgency == 2 ? 0 : n->timeout_ms;
  }
  note->popup_until = timeout > 0 ? now_ms + timeout : -1;
  unsigned id = note->id;

  ctui_logf(E_INF, "[CTUI_WM:NOTIFY] - %u from \"%s\": \"%s\" @ tick %d\n", id,
            note->app, note->summary, ctui_tick_advance());

  /* too many on screen: the oldest but this one go to the history (a
   * transient one, which skips the history, closes) */
  int shown = ctui_wm_notify_popups(n);
  for (int i = 0; shown > CTUI_WM_NOTIFY_MAX_SHOWN && i < n->count;) {
    CTUI_WM_NOTE *old = &n->notes[i];
    if (old->popup_until == 0 || old->id == id) {
      i++;
      continue;
    }
    shown--;
    if (old->transient) {
      unsigned old_id = old->id;
      remove_at(n, i);
      signal_closed(n, old_id, CTUI_WM_CLOSED_EXPIRED);
    } else {
      old->popup_until = 0;
      i++;
    }
  }
  /* history overflow: the oldest notes that aren't on screen go first */
  for (int i = 0; n->count > n->history && i < n->count;) {
    if (n->notes[i].popup_until == 0) {
      unsigned old = n->notes[i].id;
      remove_at(n, i);
      signal_closed(n, old, CTUI_WM_CLOSED_EXPIRED);
    } else {
      i++;
    }
  }
  changed(n);
  return id;
}

int ctui_wm_notify_close(CTUI_WM_NOTIFY *n, unsigned id, int reason) {
  for (int i = 0; i < n->count; i++) {
    if (n->notes[i].id == id) {
      remove_at(n, i);
      signal_closed(n, id, reason);
      changed(n);
      return 0;
    }
  }
  return -1;
}

int ctui_wm_notify_invoke(CTUI_WM_NOTIFY *n, unsigned id, const char *key) {
  CTUI_WM_NOTE *note = find(n, id);
  if (!note) {
    return -1;
  }
  int found = 0;
  for (int i = 0; i < note->action_count; i++) {
    found |= strcmp(note->actions[i * 2], key) == 0;
  }
  if (!found) {
    return -1;
  }
  ctui_logf(E_INF, "[CTUI_WM:NOTIFY] - %u action \"%s\" @ tick %d\n", id, key,
            ctui_tick_advance());
  if (n->bus) {
    sd_bus_emit_signal(n->bus, CTUI_WM_NOTIFY_PATH, CTUI_WM_NOTIFY_NAME,
                       "ActionInvoked", "us", id, key);
  }
  if (note->resident) {
    note->popup_until = 0;
    changed(n);
    return 0;
  }
  return ctui_wm_notify_close(n, id, CTUI_WM_CLOSED_DISMISSED);
}

int ctui_wm_notify_hide(CTUI_WM_NOTIFY *n, unsigned id) {
  CTUI_WM_NOTE *note = find(n, id);
  if (!note) {
    return -1;
  }
  if (note->transient) {
    return ctui_wm_notify_close(n, id, CTUI_WM_CLOSED_DISMISSED);
  }
  note->popup_until = 0;
  changed(n);
  return 0;
}

const CTUI_WM_NOTE *ctui_wm_notify_get(const CTUI_WM_NOTIFY *n, unsigned id) {
  return find((CTUI_WM_NOTIFY *)n, id);
}

void ctui_wm_notify_clear(CTUI_WM_NOTIFY *n) {
  if (!n->count) {
    return;
  }
  while (n->count) {
    unsigned id = n->notes[n->count - 1].id;
    remove_at(n, n->count - 1);
    signal_closed(n, id, CTUI_WM_CLOSED_DISMISSED);
  }
  changed(n);
}

int ctui_wm_notify_tick(CTUI_WM_NOTIFY *n, long now_ms) {
  int any = 0;
  for (int i = 0; i < n->count;) {
    CTUI_WM_NOTE *note = &n->notes[i];
    if (note->popup_until > 0 && now_ms >= note->popup_until) {
      any = 1;
      if (note->transient) {
        unsigned id = note->id;
        remove_at(n, i);
        signal_closed(n, id, CTUI_WM_CLOSED_EXPIRED);
        continue;
      }
      note->popup_until = 0;
    }
    i++;
  }
  if (any) {
    changed(n);
  }
  return any;
}

long ctui_wm_notify_next_ms(const CTUI_WM_NOTIFY *n, long now_ms) {
  long next = -1;
  for (int i = 0; i < n->count; i++) {
    long at = n->notes[i].popup_until;
    if (at > 0) {
      long in = at > now_ms ? at - now_ms : 0;
      if (next < 0 || in < next) {
        next = in;
      }
    }
  }
  return next;
}

int ctui_wm_notify_popups(const CTUI_WM_NOTIFY *n) {
  int count = 0;
  for (int i = 0; i < n->count; i++) {
    count += n->notes[i].popup_until != 0;
  }
  return count;
}

void ctui_wm_notify_json(const CTUI_WM_NOTIFY *n, CTUI_WM_BUF *out) {
  ctui_wm_buf_add(out, "{\"notifications\":[", 18);
  for (int i = n->count - 1; i >= 0; i--) {
    const CTUI_WM_NOTE *note = &n->notes[i];
    ctui_wm_buf_printf(out, "%s{\"id\":%u,\"app\":", i == n->count - 1 ? "" : ",",
                       note->id);
    ctui_wm_json_quote(out, note->app);
    ctui_wm_buf_add(out, ",\"summary\":", 11);
    ctui_wm_json_quote(out, note->summary);
    if (note->icon_path && *note->icon_path) {
      ctui_wm_buf_add(out, ",\"icon_path\":", 13);
      ctui_wm_json_quote(out, note->icon_path);
    }
    ctui_wm_buf_add(out, ",\"body\":", 8);
    ctui_wm_json_quote(out, note->body);
    ctui_wm_buf_printf(out,
                       ",\"urgency\":%d,\"time\":%lld,\"popup\":%s,"
                       "\"actions\":[",
                       note->urgency, (long long)note->time,
                       note->popup_until ? "true" : "false");
    for (int a = 0; a < note->action_count; a++) {
      ctui_wm_buf_add(out, a ? ",[" : "[", a ? 2 : 1);
      ctui_wm_json_quote(out, note->actions[a * 2]);
      ctui_wm_buf_add(out, ",", 1);
      ctui_wm_json_quote(out, note->actions[a * 2 + 1]);
      ctui_wm_buf_add(out, "]", 1);
    }
    ctui_wm_buf_add(out, "]}", 2);
  }
  ctui_wm_buf_add(out, "]}", 2);
}

/* --- DBus --- */

static long mono_ms(void) {
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return (long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

/* an image-data hint's (iiibiiay) into spec (pointing into m) */
static int read_image(sd_bus_message *m, CTUI_WM_NOTE_SPEC *spec) {
  int r = sd_bus_message_enter_container(m, 'v', "(iiibiiay)");
  if (r < 0) {
    return r;
  }
  int32_t w, h, stride, alpha, bits, channels;
  const void *data;
  size_t size;
  if ((r = sd_bus_message_enter_container(m, 'r', "iiibiiay")) < 0 ||
      (r = sd_bus_message_read(m, "iiibii", &w, &h, &stride, &alpha, &bits,
                               &channels)) < 0 ||
      (r = sd_bus_message_read_array(m, 'y', &data, &size)) < 0 ||
      (r = sd_bus_message_exit_container(m)) < 0) {
    return r;
  }
  /* 8 bits, 3 or 4 channels, and as many bytes as it says (the last row
   * may be short of its stride) */
  if (bits == 8 && (channels == 3 || channels == 4) && w > 0 && h > 0 &&
      stride >= w * channels &&
      size >= (size_t)stride * (size_t)(h - 1) + (size_t)w * channels) {
    spec->data = data;
    spec->data_w = w, spec->data_h = h;
    spec->data_stride = stride, spec->data_channels = channels;
  }
  return sd_bus_message_exit_container(m);
}

/* reads the a{sv} hints we use and skips the rest */
static int read_hints(sd_bus_message *m, CTUI_WM_NOTE_SPEC *spec) {
  int r = sd_bus_message_enter_container(m, 'a', "{sv}");
  if (r < 0) {
    return r;
  }
  while ((r = sd_bus_message_enter_container(m, 'e', "sv")) > 0) {
    const char *key;
    if ((r = sd_bus_message_read(m, "s", &key)) < 0) {
      return r;
    }
    const char *contents;
    char type;
    if ((r = sd_bus_message_peek_type(m, &type, &contents)) < 0) {
      return r;
    }
    /* the spec says byte; KNotification (kded6, ...) sends int32 */
    if (strcmp(key, "urgency") == 0 && strcmp(contents, "y") == 0) {
      unsigned char u;
      r = sd_bus_message_read(m, "v", "y", &u);
      spec->urgency = u;
    } else if (strcmp(key, "urgency") == 0 &&
               (strcmp(contents, "i") == 0 || strcmp(contents, "u") == 0)) {
      int32_t u;
      r = sd_bus_message_read(m, "v", contents, &u);
      spec->urgency = u;
    } else if (strcmp(key, "transient") == 0 && strcmp(contents, "b") == 0) {
      r = sd_bus_message_read(m, "v", "b", &spec->transient);
    } else if (strcmp(key, "resident") == 0 && strcmp(contents, "b") == 0) {
      r = sd_bus_message_read(m, "v", "b", &spec->resident);
    } else if ((strcmp(key, "image-path") == 0 ||
                strcmp(key, "image_path") == 0) &&
               strcmp(contents, "s") == 0) {
      r = sd_bus_message_read(m, "v", "s", &spec->image);
    } else if (strcmp(key, "desktop-entry") == 0 &&
               strcmp(contents, "s") == 0) {
      r = sd_bus_message_read(m, "v", "s", &spec->desktop);
    } else if ((strcmp(key, "image-data") == 0 ||
                strcmp(key, "image_data") == 0 ||
                (strcmp(key, "icon_data") == 0 && !spec->data)) &&
               strcmp(contents, "(iiibiiay)") == 0) {
      r = read_image(m, spec);
    } else {
      r = sd_bus_message_skip(m, "v");
    }
    if (r < 0 || (r = sd_bus_message_exit_container(m)) < 0) {
      return r;
    }
  }
  if (r < 0) {
    return r;
  }
  return sd_bus_message_exit_container(m);
}

static int method_notify(sd_bus_message *m, void *userdata,
                         sd_bus_error *err) {
  (void)err;
  CTUI_WM_NOTIFY *n = userdata;
  CTUI_WM_NOTE_SPEC spec = {.urgency = 1};
  char **actions = NULL;
  int r = sd_bus_message_read(m, "susss", &spec.app, &spec.replaces_id,
                              &spec.icon, &spec.summary, &spec.body);
  if (r >= 0) {
    r = sd_bus_message_read_strv(m, &actions);
  }
  if (r >= 0) {
    r = read_hints(m, &spec);
  }
  if (r >= 0) {
    r = sd_bus_message_read(m, "i", &spec.timeout_ms);
  }
  if (r < 0) {
    ctui_logf(E_WRN, "[CTUI_WM:NOTIFY] - malformed Notify(): %s\n",
              strerror(-r));
    for (char **a = actions; a && *a; a++) {
      free(*a);
    }
    free(actions);
    return r;
  }
  spec.actions = (const char *const *)actions;
  unsigned id = ctui_wm_notify_add(n, &spec, mono_ms());
  for (char **a = actions; a && *a; a++) {
    free(*a);
  }
  free(actions);
  return sd_bus_reply_method_return(m, "u", id);
}

static int method_close(sd_bus_message *m, void *userdata,
                        sd_bus_error *err) {
  (void)err;
  unsigned id;
  int r = sd_bus_message_read(m, "u", &id);
  if (r < 0) {
    return r;
  }
  ctui_wm_notify_close(userdata, id, CTUI_WM_CLOSED_BY_CALL);
  return sd_bus_reply_method_return(m, "");
}

static int method_capabilities(sd_bus_message *m, void *userdata,
                               sd_bus_error *err) {
  (void)userdata;
  (void)err;
  /* no "body-markup": clients then send plain text, which is all a cell
   * grid shows anyway */
  static const char *caps[] = {"body", "actions", "persistence",
                               "icon-static", NULL};
  sd_bus_message *reply;
  int r = sd_bus_message_new_method_return(m, &reply);
  if (r >= 0) {
    r = sd_bus_message_append_strv(reply, (char **)caps);
  }
  if (r >= 0) {
    r = sd_bus_send(NULL, reply, NULL);
  }
  sd_bus_message_unref(reply);
  return r;
}

static int method_server_info(sd_bus_message *m, void *userdata,
                              sd_bus_error *err) {
  (void)userdata;
  (void)err;
  return sd_bus_reply_method_return(m, "ssss", "ctui-wm", "ctui", "0.1",
                                    "1.2");
}

static const sd_bus_vtable NOTIFY_VTABLE[] = {
    SD_BUS_VTABLE_START(0),
    SD_BUS_METHOD("Notify", "susssasa{sv}i", "u", method_notify,
                  SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("CloseNotification", "u", "", method_close,
                  SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("GetCapabilities", "", "as", method_capabilities,
                  SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("GetServerInformation", "", "ssss", method_server_info,
                  SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_SIGNAL("NotificationClosed", "uu", 0),
    SD_BUS_SIGNAL("ActionInvoked", "us", 0),
    SD_BUS_VTABLE_END};

static int name_acquired(sd_bus_message *m, void *userdata,
                         sd_bus_error *err) {
  (void)userdata;
  (void)err;
  const sd_bus_error *e = sd_bus_message_get_error(m);
  if (e) {
    ctui_logf(E_WRN, "[CTUI_WM:NOTIFY] - can't own %s: %s\n",
              CTUI_WM_NOTIFY_NAME, e->message);
    return 0;
  }
  unsigned result = 0;
  sd_bus_message_read(m, "u", &result);
  /* 1 = primary owner, 2 = queued behind whoever has it now */
  ctui_logf(E_INF, "[CTUI_WM:NOTIFY] - %s: %s @ tick %d\n",
            CTUI_WM_NOTIFY_NAME,
            result == 1 ? "owned" : "queued (another server has it)",
            ctui_tick_advance());
  return 0;
}

/* NameAcquired/NameLost: the queued hand-over from/to another server */
static int name_changed(sd_bus_message *m, void *userdata, sd_bus_error *err) {
  (void)userdata;
  (void)err;
  const char *name;
  if (sd_bus_message_read(m, "s", &name) >= 0 &&
      strcmp(name, CTUI_WM_NOTIFY_NAME) == 0) {
    ctui_logf(E_INF, "[CTUI_WM:NOTIFY] - %s %s @ tick %d\n", name,
              strcmp(sd_bus_message_get_member(m), "NameAcquired") == 0
                  ? "acquired"
                  : "lost",
              ctui_tick_advance());
  }
  return 0;
}

int ctui_wm_notify_bus(CTUI_WM_NOTIFY *n, sd_bus *bus) {
  int r = sd_bus_add_object_vtable(bus, &n->slot, CTUI_WM_NOTIFY_PATH,
                                   CTUI_WM_NOTIFY_NAME, NOTIFY_VTABLE, n);
  if (r < 0) {
    ctui_logf(E_ERR, "[CTUI_WM:NOTIFY] - can't export %s: %s\n",
              CTUI_WM_NOTIFY_PATH, strerror(-r));
    return -1;
  }
  n->bus = bus;
  sd_bus_match_signal(bus, NULL, "org.freedesktop.DBus", "/org/freedesktop/DBus",
                      "org.freedesktop.DBus", "NameAcquired", name_changed, n);
  sd_bus_match_signal(bus, NULL, "org.freedesktop.DBus", "/org/freedesktop/DBus",
                      "org.freedesktop.DBus", "NameLost", name_changed, n);
  /* async so a busy bus never stalls the supervisor; the reply only gets
   * logged. Queueing is what makes the plasmashell hand-over seamless. */
  r = sd_bus_request_name_async(bus, NULL, CTUI_WM_NOTIFY_NAME,
                                SD_BUS_NAME_QUEUE |
                                    SD_BUS_NAME_ALLOW_REPLACEMENT,
                                name_acquired, n);
  if (r < 0) {
    ctui_logf(E_ERR, "[CTUI_WM:NOTIFY] - can't request %s: %s\n",
              CTUI_WM_NOTIFY_NAME, strerror(-r));
    return -1;
  }
  return 0;
}
