/* strdup/strndup/fdopen are POSIX, not C11 */
#define _POSIX_C_SOURCE 200809L

#include "services/clipboard.h"

#include "ctui.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define CTUI_WM_CLIPBOARD_NAME "org.kde.klipper"
#define CTUI_WM_CLIPBOARD_PATH "/klipper"
#define CTUI_WM_CLIPBOARD_IFACE "org.kde.klipper.klipper"

void ctui_wm_clipboard_init(CTUI_WM_CLIPBOARD *c) {
  *c = (CTUI_WM_CLIPBOARD){.history = 50};
}

void ctui_wm_clipboard_free(CTUI_WM_CLIPBOARD *c) {
  for (int i = 0; i < c->count; i++) {
    free(c->items[i].text);
  }
  free(c->items);
  free(c->path);
  if (c->bus) {
    sd_bus_release_name(c->bus, CTUI_WM_CLIPBOARD_NAME);
  }
  sd_bus_slot_unref(c->slot);
  ctui_wm_clipboard_init(c);
}

static void changed(CTUI_WM_CLIPBOARD *c) {
  c->dirty = 1;
  if (c->bus) {
    sd_bus_emit_signal(c->bus, CTUI_WM_CLIPBOARD_PATH,
                       CTUI_WM_CLIPBOARD_IFACE, "clipboardHistoryUpdated",
                       "");
  }
  if (c->changed) {
    c->changed(c, c->userdata);
  }
}

static int index_of(const CTUI_WM_CLIPBOARD *c, unsigned id) {
  for (int i = 0; i < c->count; i++) {
    if (c->items[i].id == id) {
      return i;
    }
  }
  return -1;
}

CTUI_WM_CLIP *ctui_wm_clipboard_find(CTUI_WM_CLIPBOARD *c, unsigned id) {
  int i = index_of(c, id);
  return i < 0 ? NULL : &c->items[i];
}

/* moves item i to the top */
static void to_top(CTUI_WM_CLIPBOARD *c, int i) {
  CTUI_WM_CLIP item = c->items[i];
  memmove(&c->items[1], &c->items[0], (size_t)i * sizeof *c->items);
  c->items[0] = item;
}

static void trim(CTUI_WM_CLIPBOARD *c) {
  while (c->count > c->history) {
    CTUI_WM_CLIP *last = &c->items[--c->count];
    if (last->id == c->current) {
      c->current = 0;
    }
    free(last->text);
  }
}

/* puts text on top as a new entry (no dedup, no notification) */
static unsigned push(CTUI_WM_CLIPBOARD *c, const char *text, size_t len) {
  c->items = realloc(c->items, (size_t)(c->count + 1) * sizeof *c->items);
  memmove(&c->items[1], &c->items[0], (size_t)c->count * sizeof *c->items);
  c->count++;
  c->items[0] = (CTUI_WM_CLIP){.id = ++c->next_id,
                               .text = strndup(text, len),
                               .len = len};
  c->items[0].len = strlen(c->items[0].text);
  return c->items[0].id;
}

unsigned ctui_wm_clipboard_add(CTUI_WM_CLIPBOARD *c, const char *text,
                               size_t len) {
  size_t n = strnlen(text, len);
  if (n == 0 || n > CTUI_WM_CLIPBOARD_MAX_TEXT || c->history < 1) {
    if (n > CTUI_WM_CLIPBOARD_MAX_TEXT) {
      ctui_logf(E_INF, "[CTUI_WM:CLIP] - %zu bytes copied: too big to keep\n",
                n);
    }
    ctui_wm_clipboard_foreign(c);
    return 0;
  }
  for (int i = 0; i < c->count; i++) {
    CTUI_WM_CLIP *item = &c->items[i];
    if (item->len == n && memcmp(item->text, text, n) == 0) {
      if (i == 0 && c->current == item->id) {
        return item->id; /* copied again: nothing new */
      }
      to_top(c, i);
      c->current = c->items[0].id;
      changed(c);
      return c->current;
    }
  }
  c->current = push(c, text, n);
  trim(c);
  changed(c);
  return c->current;
}

void ctui_wm_clipboard_foreign(CTUI_WM_CLIPBOARD *c) {
  if (c->current) {
    c->current = 0;
    if (c->changed) {
      c->changed(c, c->userdata);
    }
  }
}

int ctui_wm_clipboard_select(CTUI_WM_CLIPBOARD *c, unsigned id) {
  int i = index_of(c, id);
  if (i < 0) {
    return -1;
  }
  to_top(c, i);
  c->current = id;
  if (c->own) {
    c->own(c, c->items[0].text, c->items[0].len, c->userdata);
  }
  changed(c);
  return 0;
}

int ctui_wm_clipboard_remove(CTUI_WM_CLIPBOARD *c, unsigned id) {
  int i = index_of(c, id);
  if (i < 0) {
    return -1;
  }
  free(c->items[i].text);
  memmove(&c->items[i], &c->items[i + 1],
          (size_t)(c->count - i - 1) * sizeof *c->items);
  c->count--;
  if (c->current == id) {
    c->current = 0;
  }
  changed(c);
  return 0;
}

void ctui_wm_clipboard_clear(CTUI_WM_CLIPBOARD *c) {
  for (int i = 0; i < c->count; i++) {
    free(c->items[i].text);
  }
  c->count = 0;
  c->current = 0;
  changed(c);
}

void ctui_wm_clipboard_set_history(CTUI_WM_CLIPBOARD *c, int history) {
  c->history = history > 0 ? history : 1;
  if (c->count > c->history) {
    trim(c);
    changed(c);
  }
}

/* the first max bytes of s, not ending inside a UTF-8 sequence */
static size_t utf8_cut(const char *s, size_t len, size_t max) {
  if (len <= max) {
    return len;
  }
  size_t n = max;
  while (n > 0 && ((unsigned char)s[n] & 0xc0) == 0x80) {
    n--;
  }
  return n;
}

void ctui_wm_clipboard_json(const CTUI_WM_CLIPBOARD *c, CTUI_WM_BUF *out) {
  ctui_wm_buf_printf(out, "{\"clipboard\":{\"current\":%u,\"items\":[",
                     c->current);
  for (int i = 0; i < c->count; i++) {
    const CTUI_WM_CLIP *item = &c->items[i];
    int lines = 1;
    for (size_t k = 0; k < item->len; k++) {
      /* a trailing newline doesn't start another line */
      lines += item->text[k] == '\n' && k + 1 < item->len;
    }
    size_t n = utf8_cut(item->text, item->len, CTUI_WM_CLIPBOARD_PREVIEW);
    char *preview = strndup(item->text, n);
    ctui_wm_buf_printf(out, "%s{\"id\":%u,\"lines\":%d,\"size\":%zu,\"text\":",
                       i ? "," : "", item->id, lines, item->len);
    ctui_wm_json_quote(out, preview);
    ctui_wm_buf_add(out, "}", 1);
    free(preview);
  }
  ctui_wm_buf_add(out, "]}}", 3);
}

/* --- the save file --- */

int ctui_wm_clipboard_save(CTUI_WM_CLIPBOARD *c) {
  c->dirty = 0;
  if (!c->path) {
    return 0;
  }
  CTUI_WM_BUF b = {0};
  ctui_wm_buf_add(&b, "{\"items\":[", 10);
  for (int i = 0; i < c->count; i++) {
    ctui_wm_buf_add(&b, i ? ",\n" : "\n", i ? 2 : 1);
    ctui_wm_json_quote(&b, c->items[i].text);
  }
  ctui_wm_buf_add(&b, "\n]}\n", 4);

  size_t plen = strlen(c->path);
  char tmp[plen + 5];
  snprintf(tmp, sizeof tmp, "%s.tmp", c->path);
  int fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
  int ok = fd >= 0;
  for (size_t off = 0; ok && off < b.len;) {
    ssize_t n = write(fd, b.s + off, b.len - off);
    if (n < 0 && errno == EINTR) {
      continue;
    }
    ok = n > 0;
    off += n > 0 ? (size_t)n : 0;
  }
  if (fd >= 0 && close(fd) != 0) {
    ok = 0;
  }
  if (ok && rename(tmp, c->path) != 0) {
    ok = 0;
  }
  free(b.s);
  if (!ok) {
    ctui_logf(E_WRN, "[CTUI_WM:CLIP] - can't save %s: %s\n", c->path,
              strerror(errno));
    unlink(tmp);
    return -1;
  }
  return 0;
}

int ctui_wm_clipboard_load(CTUI_WM_CLIPBOARD *c) {
  if (!c->path) {
    return 0;
  }
  FILE *f = fopen(c->path, "re");
  if (!f) {
    return errno == ENOENT ? 0 : -1;
  }
  CTUI_WM_BUF b = {0};
  char chunk[65536];
  size_t n;
  while ((n = fread(chunk, 1, sizeof chunk, f)) > 0) {
    ctui_wm_buf_add(&b, chunk, n);
  }
  fclose(f);
  char err[256];
  CTUI_WM_JSON *doc = b.s ? ctui_wm_json_parse(b.s, err, sizeof err) : NULL;
  free(b.s);
  const CTUI_WM_JSON *items = ctui_wm_json_get(doc, "items");
  if (!items || items->type != CTUI_WM_JSON_ARRAY) {
    ctui_logf(E_WRN, "[CTUI_WM:CLIP] - %s: not a saved history, ignored\n",
              c->path);
    ctui_wm_json_free(doc);
    return -1;
  }
  for (int i = 0; i < c->count; i++) {
    free(c->items[i].text);
  }
  c->count = 0;
  c->current = 0;
  /* oldest first, so the newest ends up on top */
  for (int i = items->count - 1; i >= 0; i--) {
    const char *text = ctui_wm_json_str(&items->items[i], "");
    if (*text) {
      push(c, text, strlen(text));
    }
  }
  trim(c);
  ctui_wm_json_free(doc);
  c->dirty = 0;
  return 0;
}

/* --- klipper's DBus interface --- */

static int method_get_contents(sd_bus_message *m, void *userdata,
                               sd_bus_error *err) {
  (void)err;
  CTUI_WM_CLIPBOARD *c = userdata;
  CTUI_WM_CLIP *cur = ctui_wm_clipboard_find(c, c->current);
  return sd_bus_reply_method_return(m, "s", cur ? cur->text : "");
}

static int method_set_contents(sd_bus_message *m, void *userdata,
                               sd_bus_error *err) {
  (void)err;
  CTUI_WM_CLIPBOARD *c = userdata;
  const char *text;
  int r = sd_bus_message_read(m, "s", &text);
  if (r < 0) {
    return r;
  }
  unsigned id = ctui_wm_clipboard_add(c, text, strlen(text));
  if (id) {
    ctui_wm_clipboard_select(c, id);
  }
  return sd_bus_reply_method_return(m, "");
}

static int method_history_menu(sd_bus_message *m, void *userdata,
                               sd_bus_error *err) {
  (void)err;
  CTUI_WM_CLIPBOARD *c = userdata;
  sd_bus_message *reply;
  int r = sd_bus_message_new_method_return(m, &reply);
  if (r >= 0) {
    r = sd_bus_message_open_container(reply, 'a', "s");
  }
  for (int i = 0; r >= 0 && i < c->count; i++) {
    r = sd_bus_message_append(reply, "s", c->items[i].text);
  }
  if (r >= 0) {
    r = sd_bus_message_close_container(reply);
  }
  if (r >= 0) {
    r = sd_bus_send(NULL, reply, NULL);
  }
  sd_bus_message_unref(reply);
  return r;
}

static int method_history_item(sd_bus_message *m, void *userdata,
                               sd_bus_error *err) {
  (void)err;
  CTUI_WM_CLIPBOARD *c = userdata;
  int i;
  int r = sd_bus_message_read(m, "i", &i);
  if (r < 0) {
    return r;
  }
  return sd_bus_reply_method_return(
      m, "s", i >= 0 && i < c->count ? c->items[i].text : "");
}

static int method_clear_history(sd_bus_message *m, void *userdata,
                                sd_bus_error *err) {
  (void)err;
  ctui_wm_clipboard_clear(userdata);
  return sd_bus_reply_method_return(m, "");
}

/* klipper empties the clipboard and drops its top entry */
static int method_clear_contents(sd_bus_message *m, void *userdata,
                                 sd_bus_error *err) {
  (void)err;
  CTUI_WM_CLIPBOARD *c = userdata;
  if (c->count > 0) {
    ctui_wm_clipboard_remove(c, c->items[0].id);
  }
  if (c->own) {
    c->own(c, NULL, 0, c->userdata);
  }
  return sd_bus_reply_method_return(m, "");
}

static int method_popup(sd_bus_message *m, void *userdata,
                        sd_bus_error *err) {
  (void)err;
  CTUI_WM_CLIPBOARD *c = userdata;
  if (c->popup) {
    c->popup(c, c->userdata);
  }
  return sd_bus_reply_method_return(m, "");
}

static int method_nothing(sd_bus_message *m, void *userdata,
                          sd_bus_error *err) {
  (void)userdata;
  (void)err;
  return sd_bus_reply_method_return(m, "");
}

static const sd_bus_vtable CLIPBOARD_VTABLE[] = {
    SD_BUS_VTABLE_START(0),
    SD_BUS_METHOD("getClipboardContents", "", "s", method_get_contents,
                  SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("setClipboardContents", "s", "", method_set_contents,
                  SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("getClipboardHistoryMenu", "", "as", method_history_menu,
                  SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("getClipboardHistoryItem", "i", "s", method_history_item,
                  SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("clearClipboardHistory", "", "", method_clear_history,
                  SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("clearClipboardContents", "", "", method_clear_contents,
                  SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("showKlipperPopupMenu", "", "", method_popup,
                  SD_BUS_VTABLE_UNPRIVILEGED),
    /* klipper's, with nothing to do here */
    SD_BUS_METHOD("saveClipboardHistory", "", "", method_nothing,
                  SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("reloadConfig", "", "", method_nothing,
                  SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_SIGNAL("clipboardHistoryUpdated", "", 0),
    SD_BUS_VTABLE_END};

static int name_acquired(sd_bus_message *m, void *userdata,
                         sd_bus_error *err) {
  (void)userdata;
  (void)err;
  const sd_bus_error *e = sd_bus_message_get_error(m);
  if (e) {
    ctui_logf(E_WRN, "[CTUI_WM:CLIP] - can't own %s: %s\n",
              CTUI_WM_CLIPBOARD_NAME, e->message);
    return 0;
  }
  unsigned result = 0;
  sd_bus_message_read(m, "u", &result);
  ctui_logf(E_INF, "[CTUI_WM:CLIP] - %s: %s @ tick %d\n",
            CTUI_WM_CLIPBOARD_NAME,
            result == 1 ? "owned" : "queued (klipper has it)",
            ctui_tick_advance());
  return 0;
}

int ctui_wm_clipboard_bus(CTUI_WM_CLIPBOARD *c, sd_bus *bus) {
  int r = sd_bus_add_object_vtable(bus, &c->slot, CTUI_WM_CLIPBOARD_PATH,
                                   CTUI_WM_CLIPBOARD_IFACE, CLIPBOARD_VTABLE,
                                   c);
  if (r < 0) {
    ctui_logf(E_ERR, "[CTUI_WM:CLIP] - can't export %s: %s\n",
              CTUI_WM_CLIPBOARD_PATH, strerror(-r));
    return -1;
  }
  c->bus = bus;
  r = sd_bus_request_name_async(bus, NULL, CTUI_WM_CLIPBOARD_NAME,
                                SD_BUS_NAME_QUEUE |
                                    SD_BUS_NAME_ALLOW_REPLACEMENT,
                                name_acquired, c);
  if (r < 0) {
    ctui_logf(E_ERR, "[CTUI_WM:CLIP] - can't request %s: %s\n",
              CTUI_WM_CLIPBOARD_NAME, strerror(-r));
    return -1;
  }
  return 0;
}
