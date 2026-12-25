/* strdup() is POSIX, not C11 */
#define _POSIX_C_SOURCE 200809L

#include "services/notify.h"

#include "json/json.h"

#include "ctui.h"

#include <errno.h>
#include <stdlib.h>
#include <string.h>

#define CTUI_WM_NOTIFY_NAME "org.freedesktop.Notifications"
#define CTUI_WM_NOTIFY_PATH "/org/freedesktop/Notifications"

void ctui_wm_notify_init(CTUI_WM_NOTIFY *notify) {
  *notify = (CTUI_WM_NOTIFY){.next_id = 1, .timeout_ms = 5000, .history = 50};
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

void ctui_wm_notify_free(CTUI_WM_NOTIFY *notify) {
  if (notify->bus) {
    sd_bus_release_name(notify->bus, CTUI_WM_NOTIFY_NAME);
  }

  sd_bus_slot_unref(notify->slot);
  for (int i = 0; i < notify->count; i++) {
    note_free(&notify->notes[i]);
  }

  free(notify->notes);
  notify->notes = NULL;
  notify->count = notify->cap = 0;
  notify->bus = NULL;
  notify->slot = NULL;
}

static CTUI_WM_NOTE *find(CTUI_WM_NOTIFY *notify, unsigned id) {
  for (int i = 0; i < notify->count; i++) {
    if (notify->notes[i].id == id) {
      return &notify->notes[i];
    }
  }

  return NULL;
}

static void changed(CTUI_WM_NOTIFY *notify) {
  if (notify->changed) {
    notify->changed(notify, notify->userdata);
  }
}

static void signal_closed(CTUI_WM_NOTIFY *notify, unsigned id, int reason) {
  ctui_logf(E_INF, "[CTUI_WM:NOTIFY] - %u closed, reason %d @ tick %d\n", id,
            reason, ctui_tick_advance());
  if (notify->bus) {
    sd_bus_emit_signal(notify->bus, CTUI_WM_NOTIFY_PATH, CTUI_WM_NOTIFY_NAME,
                       "NotificationClosed", "uu", id, (unsigned)reason);
  }
}

/* drops notes[i] without telling anyone */
static void remove_at(CTUI_WM_NOTIFY *notify, int i) {
  note_free(&notify->notes[i]);
  memmove(&notify->notes[i], &notify->notes[i + 1],
          (size_t)(notify->count - i - 1) * sizeof *notify->notes);
  notify->count--;
}

static char *dup_or_empty(const char *text) { return strdup(text ? text : ""); }

/* a file:// URI as a path (the spec allows both); others as they are */
static char *dup_path(const char *text) {
  if (text && strncmp(text, "file://", 7) == 0) {
    text += 7;
  }

  return dup_or_empty(text);
}

unsigned char *ctui_wm_notify_scale_rgba(const unsigned char *px, int w, int h,
                                         int stride, int channels, int max,
                                         int *old_w, int *old_h) {
  if (!px || w <= 0 || h <= 0 || max <= 0 || (channels != 3 && channels != 4) ||
      stride < w * channels) {
    return NULL;
  }

  int new_w = w;
  int new_h = h;

  if (w > max || h > max) {
    new_w = w >= h ? max : (int)((long)w * max / h);
    new_h = h > w ? max : (int)((long)h * max / w);
    new_w = new_w > 0 ? new_w : 1;
    new_h = new_h > 0 ? new_h : 1;
  }

  unsigned char *out = malloc((size_t)new_w * new_h * 4);
  if (!out) {
    return NULL;
  }

  for (int y = 0; y < new_h; y++) {
    int y0 = (int)((long)y * h / new_h);
    int y1 = (int)((long)(y + 1) * h / new_h);

    y1 = y1 > y0 ? y1 : y0 + 1;
    for (int x = 0; x < new_w; x++) {
      int x0 = (int)((long)x * w / new_w);
      int x1 = (int)((long)(x + 1) * w / new_w);
      x1 = x1 > x0 ? x1 : x0 + 1;
      unsigned long sum[4] = {0};
      unsigned long count = 0;

      for (int sy = y0; sy < y1; sy++) {
        const unsigned char *row = px + (size_t)sy * stride;
        for (int sx = x0; sx < x1; sx++) {
          const unsigned char *bytes = row + (size_t)sx * channels;
          unsigned alpha = channels == 4 ? bytes[3] : 255;

          /* colors weighted by alpha, so transparent edges don't darken */
          sum[0] += bytes[0] * alpha;
          sum[1] += bytes[1] * alpha;
          sum[2] += bytes[2] * alpha;
          sum[3] += alpha;
          count++;
        }
      }

      unsigned char *out_px = out + ((size_t)y * new_w + x) * 4;
      for (int c = 0; c < 3; c++) {
        out_px[c] = sum[3] ? (unsigned char)(sum[c] / sum[3]) : 0;
      }

      out_px[3] = (unsigned char)(sum[3] / count);
    }
  }

  *old_w = new_w;
  *old_h = new_h;
  return out;
}

unsigned ctui_wm_notify_add(CTUI_WM_NOTIFY *notify,
                            const CTUI_WM_NOTE_SPEC *spec, long now_ms) {
  CTUI_WM_NOTE *note =
      spec->replaces_id ? find(notify, spec->replaces_id) : NULL;
  if (note) {
    unsigned id = note->id;
    note_free(note);
    *note = (CTUI_WM_NOTE){.id = id};
  }

  else {
    if (notify->count == notify->cap) {
      notify->cap = notify->cap ? notify->cap * 2 : 16;
      notify->notes =
          realloc(notify->notes, (size_t)notify->cap * sizeof *notify->notes);
    }

    note = &notify->notes[notify->count++];
    *note = (CTUI_WM_NOTE){.id = notify->next_id++};

    if (notify->next_id == 0) {
      notify->next_id = 1; /* 0 means "no id" in the spec */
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
    timeout = note->urgency == 2 ? 0 : notify->timeout_ms;
  }

  note->popup_until = timeout > 0 ? now_ms + timeout : -1;
  unsigned id = note->id;

  ctui_logf(E_INF, "[CTUI_WM:NOTIFY] - %u from \"%s\": \"%s\" @ tick %d\n", id,
            note->app, note->summary, ctui_tick_advance());

  /* too many on screen: the oldest but this one go to the history (a
   * transient one, which skips the history, closes) */
  int shown = ctui_wm_notify_popups(notify);
  for (int i = 0; shown > CTUI_WM_NOTIFY_MAX_SHOWN && i < notify->count;) {
    CTUI_WM_NOTE *old = &notify->notes[i];
    if (old->popup_until == 0 || old->id == id) {
      i++;
      continue;
    }

    shown--;
    if (old->transient) {
      unsigned old_id = old->id;
      remove_at(notify, i);
      signal_closed(notify, old_id, CTUI_WM_CLOSED_EXPIRED);
    }

    else {
      old->popup_until = 0;
      i++;
    }
  }

  /* history overflow: the oldest notes that aren't on screen go first */
  for (int i = 0; notify->count > notify->history && i < notify->count;) {
    if (notify->notes[i].popup_until == 0) {
      unsigned old = notify->notes[i].id;
      remove_at(notify, i);
      signal_closed(notify, old, CTUI_WM_CLOSED_EXPIRED);
    }

    else {
      i++;
    }
  }

  changed(notify);
  return id;
}

int ctui_wm_notify_close(CTUI_WM_NOTIFY *notify, unsigned id, int reason) {
  for (int i = 0; i < notify->count; i++) {
    if (notify->notes[i].id == id) {
      remove_at(notify, i);
      signal_closed(notify, id, reason);
      changed(notify);

      return 0;
    }
  }

  return -1;
}

int ctui_wm_notify_invoke(CTUI_WM_NOTIFY *notify, unsigned id,
                          const char *key) {
  CTUI_WM_NOTE *note = find(notify, id);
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
  if (notify->bus) {
    sd_bus_emit_signal(notify->bus, CTUI_WM_NOTIFY_PATH, CTUI_WM_NOTIFY_NAME,
                       "ActionInvoked", "us", id, key);
  }

  if (note->resident) {
    note->popup_until = 0;
    changed(notify);
    return 0;
  }

  return ctui_wm_notify_close(notify, id, CTUI_WM_CLOSED_DISMISSED);
}

int ctui_wm_notify_hide(CTUI_WM_NOTIFY *notify, unsigned id) {
  CTUI_WM_NOTE *note = find(notify, id);
  if (!note) {
    return -1;
  }

  if (note->transient) {
    return ctui_wm_notify_close(notify, id, CTUI_WM_CLOSED_DISMISSED);
  }

  note->popup_until = 0;
  changed(notify);
  return 0;
}

const CTUI_WM_NOTE *ctui_wm_notify_get(const CTUI_WM_NOTIFY *notify,
                                       unsigned id) {
  return find((CTUI_WM_NOTIFY *)notify, id);
}

void ctui_wm_notify_clear(CTUI_WM_NOTIFY *notify) {
  if (!notify->count) {
    return;
  }

  while (notify->count) {
    unsigned id = notify->notes[notify->count - 1].id;
    remove_at(notify, notify->count - 1);
    signal_closed(notify, id, CTUI_WM_CLOSED_DISMISSED);
  }

  changed(notify);
}

int ctui_wm_notify_tick(CTUI_WM_NOTIFY *notify, long now_ms) {
  int any = 0;
  for (int i = 0; i < notify->count;) {
    CTUI_WM_NOTE *note = &notify->notes[i];
    if (note->popup_until > 0 && now_ms >= note->popup_until) {
      any = 1;
      if (note->transient) {
        unsigned id = note->id;
        remove_at(notify, i);
        signal_closed(notify, id, CTUI_WM_CLOSED_EXPIRED);
        continue;
      }

      note->popup_until = 0;
    }

    i++;
  }

  if (any) {
    changed(notify);
  }

  return any;
}

long ctui_wm_notify_next_ms(const CTUI_WM_NOTIFY *notify, long now_ms) {
  long next = -1;
  for (int i = 0; i < notify->count; i++) {
    long at = notify->notes[i].popup_until;
    if (at > 0) {
      long in = at > now_ms ? at - now_ms : 0;
      if (next < 0 || in < next) {
        next = in;
      }
    }
  }

  return next;
}

int ctui_wm_notify_popups(const CTUI_WM_NOTIFY *notify) {
  int count = 0;
  for (int i = 0; i < notify->count; i++) {
    count += notify->notes[i].popup_until != 0;
  }

  return count;
}

void ctui_wm_notify_json(const CTUI_WM_NOTIFY *notify, CTUI_BUF *out) {
  ctui_buf_add(out, "{\"notifications\":[", 18);
  for (int i = notify->count - 1; i >= 0; i--) {
    const CTUI_WM_NOTE *note = &notify->notes[i];
    ctui_buf_printf(out,
                    "%s{\"id\":%u,\"app\":", i == notify->count - 1 ? "" : ",",
                    note->id);
    ctui_json_quote(out, note->app);
    ctui_buf_add(out, ",\"summary\":", 11);
    ctui_json_quote(out, note->summary);

    if (note->icon_path && *note->icon_path) {
      ctui_buf_add(out, ",\"icon_path\":", 13);
      ctui_json_quote(out, note->icon_path);
    }

    ctui_buf_add(out, ",\"body\":", 8);
    ctui_json_quote(out, note->body);
    ctui_buf_printf(out,
                    ",\"urgency\":%d,\"time\":%lld,\"popup\":%s,"
                    "\"actions\":[",
                    note->urgency, (long long)note->time,
                    note->popup_until ? "true" : "false");

    for (int action_at = 0; action_at < note->action_count; action_at++) {
      ctui_buf_add(out, action_at ? ",[" : "[", action_at ? 2 : 1);
      ctui_json_quote(out, note->actions[action_at * 2]);
      ctui_buf_add(out, ",", 1);
      ctui_json_quote(out, note->actions[action_at * 2 + 1]);
      ctui_buf_add(out, "]", 1);
    }

    ctui_buf_add(out, "]}", 2);
  }

  ctui_buf_add(out, "]}", 2);
}

/* --- DBus --- */

static long mono_ms(void) {
  struct timespec now;
  clock_gettime(CLOCK_MONOTONIC, &now);
  return (long)now.tv_sec * 1000 + now.tv_nsec / 1000000;
}

/* an image-data hint's (iiibiiay) into spec (pointing into `msg`) */
static int read_image(sd_bus_message *msg, CTUI_WM_NOTE_SPEC *spec) {
  int rc = sd_bus_message_enter_container(msg, 'v', "(iiibiiay)");
  if (rc < 0) {
    return rc;
  }

  int32_t w;
  int32_t h;
  int32_t stride;
  int32_t alpha;
  int32_t bits;
  int32_t channels;
  const void *data;
  size_t size;

  if ((rc = sd_bus_message_enter_container(msg, 'r', "iiibiiay")) < 0 ||
      (rc = sd_bus_message_read(msg, "iiibii", &w, &h, &stride, &alpha, &bits,
                                &channels)) < 0 ||
      (rc = sd_bus_message_read_array(msg, 'y', &data, &size)) < 0 ||
      (rc = sd_bus_message_exit_container(msg)) < 0) {
    return rc;
  }

  /* 8 bits, 3 or 4 channels, and as many bytes as it says (the last row
   * may be short of its stride) */
  if (bits == 8 && (channels == 3 || channels == 4) && w > 0 && h > 0 &&
      stride >= w * channels &&
      size >= (size_t)stride * (size_t)(h - 1) + (size_t)w * channels) {
    spec->data = data;
    spec->data_w = w;
    spec->data_h = h;
    spec->data_stride = stride;
    spec->data_channels = channels;
  }

  return sd_bus_message_exit_container(msg);
}

/* reads the a{sv} hints we use and skips the rest */
static int read_hints(sd_bus_message *msg, CTUI_WM_NOTE_SPEC *spec) {
  int rc = sd_bus_message_enter_container(msg, 'a', "{sv}");
  if (rc < 0) {
    return rc;
  }

  while ((rc = sd_bus_message_enter_container(msg, 'e', "sv")) > 0) {
    const char *key;
    if ((rc = sd_bus_message_read(msg, "s", &key)) < 0) {
      return rc;
    }

    const char *contents;
    char type;

    if ((rc = sd_bus_message_peek_type(msg, &type, &contents)) < 0) {
      return rc;
    }

    /* the spec says byte; KNotification (kded6, ...) sends int32 */
    if (strcmp(key, "urgency") == 0 && strcmp(contents, "y") == 0) {
      unsigned char byte_value;
      rc = sd_bus_message_read(msg, "v", "y", &byte_value);
      spec->urgency = byte_value;
    }

    else if (strcmp(key, "urgency") == 0 &&
             (strcmp(contents, "i") == 0 || strcmp(contents, "u") == 0)) {
      int32_t signed_value;
      rc = sd_bus_message_read(msg, "v", contents, &signed_value);
      spec->urgency = signed_value;
    }

    else if (strcmp(key, "transient") == 0 && strcmp(contents, "b") == 0) {
      rc = sd_bus_message_read(msg, "v", "b", &spec->transient);
    }

    else if (strcmp(key, "resident") == 0 && strcmp(contents, "b") == 0) {
      rc = sd_bus_message_read(msg, "v", "b", &spec->resident);
    }

    else if ((strcmp(key, "image-path") == 0 ||
              strcmp(key, "image_path") == 0) &&
             strcmp(contents, "s") == 0) {
      rc = sd_bus_message_read(msg, "v", "s", &spec->image);
    }

    else if (strcmp(key, "desktop-entry") == 0 && strcmp(contents, "s") == 0) {
      rc = sd_bus_message_read(msg, "v", "s", &spec->desktop);
    }

    else if ((strcmp(key, "image-data") == 0 ||
              strcmp(key, "image_data") == 0 ||
              (strcmp(key, "icon_data") == 0 && !spec->data)) &&
             strcmp(contents, "(iiibiiay)") == 0) {
      rc = read_image(msg, spec);
    }

    else {
      rc = sd_bus_message_skip(msg, "v");
    }

    if (rc < 0 || (rc = sd_bus_message_exit_container(msg)) < 0) {
      return rc;
    }
  }

  if (rc < 0) {
    return rc;
  }

  return sd_bus_message_exit_container(msg);
}

static int method_notify(sd_bus_message *msg, void *userdata,
                         sd_bus_error *err) {
  (void)err;
  CTUI_WM_NOTIFY *notify = userdata;
  CTUI_WM_NOTE_SPEC spec = {.urgency = 1};
  char **actions = NULL;
  int rc = sd_bus_message_read(msg, "susss", &spec.app, &spec.replaces_id,
                               &spec.icon, &spec.summary, &spec.body);

  if (rc >= 0) {
    rc = sd_bus_message_read_strv(msg, &actions);
  }

  if (rc >= 0) {
    rc = read_hints(msg, &spec);
  }

  if (rc >= 0) {
    rc = sd_bus_message_read(msg, "i", &spec.timeout_ms);
  }

  if (rc < 0) {
    ctui_logf(E_WRN, "[CTUI_WM:NOTIFY] - malformed Notify(): %s\n",
              strerror(-rc));
    for (char **action = actions; action && *action; action++) {
      free(*action);
    }

    free(actions);
    return rc;
  }

  spec.actions = (const char *const *)actions;
  unsigned id = ctui_wm_notify_add(notify, &spec, mono_ms());

  for (char **action = actions; action && *action; action++) {
    free(*action);
  }

  free(actions);
  return sd_bus_reply_method_return(msg, "u", id);
}

static int method_close(sd_bus_message *msg, void *userdata,
                        sd_bus_error *err) {
  (void)err;
  unsigned id;
  int rc = sd_bus_message_read(msg, "u", &id);

  if (rc < 0) {
    return rc;
  }

  ctui_wm_notify_close(userdata, id, CTUI_WM_CLOSED_BY_CALL);
  return sd_bus_reply_method_return(msg, "");
}

static int method_capabilities(sd_bus_message *msg, void *userdata,
                               sd_bus_error *err) {
  (void)userdata;
  (void)err;
  /* no "body-markup": clients then send plain text, which is all a cell
   * grid shows anyway */
  static const char *const caps[] = {"body", "actions", "persistence",
                                     "icon-static", NULL};
  sd_bus_message *reply;
  int rc = sd_bus_message_new_method_return(msg, &reply);

  if (rc >= 0) {
    rc = sd_bus_message_append_strv(reply, (char **)caps);
  }

  if (rc >= 0) {
    rc = sd_bus_send(NULL, reply, NULL);
  }

  sd_bus_message_unref(reply);
  return rc;
}

static int method_server_info(sd_bus_message *msg, void *userdata,
                              sd_bus_error *err) {
  (void)userdata;
  (void)err;
  return sd_bus_reply_method_return(msg, "ssss", "ctui-wm", "ctui", "0.1",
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

static int name_acquired(sd_bus_message *msg, void *userdata,
                         sd_bus_error *err) {
  (void)userdata;
  (void)err;
  const sd_bus_error *bus_err = sd_bus_message_get_error(msg);

  if (bus_err) {
    ctui_logf(E_WRN, "[CTUI_WM:NOTIFY] - can't own %s: %s\n",
              CTUI_WM_NOTIFY_NAME, bus_err->message);
    return 0;
  }

  unsigned result = 0;
  sd_bus_message_read(msg, "u", &result);
  /* 1 = primary owner, 2 = queued behind whoever has it now */
  ctui_logf(E_INF, "[CTUI_WM:NOTIFY] - %s: %s @ tick %d\n", CTUI_WM_NOTIFY_NAME,
            result == 1 ? "owned" : "queued (another server has it)",
            ctui_tick_advance());

  return 0;
}

/* NameAcquired/NameLost: the queued hand-over from/to another server */
static int name_changed(sd_bus_message *msg, void *userdata,
                        sd_bus_error *err) {
  (void)userdata;
  (void)err;
  const char *name;

  if (sd_bus_message_read(msg, "s", &name) >= 0 &&
      strcmp(name, CTUI_WM_NOTIFY_NAME) == 0) {
    ctui_logf(E_INF, "[CTUI_WM:NOTIFY] - %s %s @ tick %d\n", name,
              strcmp(sd_bus_message_get_member(msg), "NameAcquired") == 0
                  ? "acquired"
                  : "lost",
              ctui_tick_advance());
  }

  return 0;
}

int ctui_wm_notify_bus(CTUI_WM_NOTIFY *notify, sd_bus *bus) {
  int rc = sd_bus_add_object_vtable(bus, &notify->slot, CTUI_WM_NOTIFY_PATH,
                                    CTUI_WM_NOTIFY_NAME, NOTIFY_VTABLE, notify);
  if (rc < 0) {
    ctui_logf(E_ERR, "[CTUI_WM:NOTIFY] - can't export %s: %s\n",
              CTUI_WM_NOTIFY_PATH, strerror(-rc));
    return -1;
  }

  notify->bus = bus;
  sd_bus_match_signal(bus, NULL, "org.freedesktop.DBus",
                      "/org/freedesktop/DBus", "org.freedesktop.DBus",
                      "NameAcquired", name_changed, notify);
  sd_bus_match_signal(bus, NULL, "org.freedesktop.DBus",
                      "/org/freedesktop/DBus", "org.freedesktop.DBus",
                      "NameLost", name_changed, notify);
  /* async so a busy bus never stalls the supervisor; the reply only gets
   * logged. Queueing is what makes the plasmashell hand-over seamless. */
  rc = sd_bus_request_name_async(
      bus, NULL, CTUI_WM_NOTIFY_NAME,
      SD_BUS_NAME_QUEUE | SD_BUS_NAME_ALLOW_REPLACEMENT, name_acquired, notify);

  if (rc < 0) {
    ctui_logf(E_ERR, "[CTUI_WM:NOTIFY] - can't request %s: %s\n",
              CTUI_WM_NOTIFY_NAME, strerror(-rc));
    return -1;
  }

  return 0;
}
