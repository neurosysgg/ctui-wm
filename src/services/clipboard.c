/* strdup/strndup/fdopen are POSIX, not C11 */
#define _POSIX_C_SOURCE 200809L

#include "services/clipboard.h"

#include "base/fileread.h"
#include "json/json.h"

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

void ctui_wm_clipboard_init(CTUI_WM_CLIPBOARD *clipboard) {
  *clipboard = (CTUI_WM_CLIPBOARD){.history = 50};
}

void ctui_wm_clipboard_free(CTUI_WM_CLIPBOARD *clipboard) {
  for (int i = 0; i < clipboard->count; i++) {
    free(clipboard->items[i].text);
  }

  free(clipboard->items);
  free(clipboard->path);

  if (clipboard->bus) {
    sd_bus_release_name(clipboard->bus, CTUI_WM_CLIPBOARD_NAME);
  }

  sd_bus_slot_unref(clipboard->slot);
  ctui_wm_clipboard_init(clipboard);
}

static void changed(CTUI_WM_CLIPBOARD *clipboard) {
  clipboard->dirty = 1;
  if (clipboard->bus) {
    sd_bus_emit_signal(clipboard->bus, CTUI_WM_CLIPBOARD_PATH,
                       CTUI_WM_CLIPBOARD_IFACE, "clipboardHistoryUpdated", "");
  }

  if (clipboard->changed) {
    clipboard->changed(clipboard, clipboard->userdata);
  }
}

static int index_of(const CTUI_WM_CLIPBOARD *clipboard, unsigned id) {
  for (int i = 0; i < clipboard->count; i++) {
    if (clipboard->items[i].id == id) {
      return i;
    }
  }

  return -1;
}

CTUI_WM_CLIP *ctui_wm_clipboard_find(CTUI_WM_CLIPBOARD *clipboard,
                                     unsigned id) {
  int i = index_of(clipboard, id);
  return i < 0 ? NULL : &clipboard->items[i];
}

/* moves item i to the top */
static void to_top(CTUI_WM_CLIPBOARD *clipboard, int i) {
  CTUI_WM_CLIP item = clipboard->items[i];
  memmove(&clipboard->items[1], &clipboard->items[0],
          (size_t)i * sizeof *clipboard->items);
  clipboard->items[0] = item;
}

static void trim(CTUI_WM_CLIPBOARD *clipboard) {
  while (clipboard->count > clipboard->history) {
    CTUI_WM_CLIP *last = &clipboard->items[--clipboard->count];
    if (last->id == clipboard->current) {
      clipboard->current = 0;
    }

    free(last->text);
  }
}

/* puts text on top as a new entry (no dedup, no notification) */
static unsigned push(CTUI_WM_CLIPBOARD *clipboard, const char *text,
                     size_t len) {
  clipboard->items = realloc(clipboard->items, (size_t)(clipboard->count + 1) *
                                                   sizeof *clipboard->items);
  memmove(&clipboard->items[1], &clipboard->items[0],
          (size_t)clipboard->count * sizeof *clipboard->items);
  clipboard->count++;
  clipboard->items[0] = (CTUI_WM_CLIP){
      .id = ++clipboard->next_id, .text = strndup(text, len), .len = len};
  clipboard->items[0].len = strlen(clipboard->items[0].text);

  return clipboard->items[0].id;
}

unsigned ctui_wm_clipboard_add(CTUI_WM_CLIPBOARD *clipboard, const char *text,
                               size_t len) {
  size_t text_len = strnlen(text, len);
  if (text_len == 0 || text_len > CTUI_WM_CLIPBOARD_MAX_TEXT ||
      clipboard->history < 1) {
    if (text_len > CTUI_WM_CLIPBOARD_MAX_TEXT) {
      ctui_logf(E_INF, "[CTUI_WM:CLIP] - %zu bytes copied: too big to keep\n",
                text_len);
    }

    ctui_wm_clipboard_foreign(clipboard);
    return 0;
  }

  for (int i = 0; i < clipboard->count; i++) {
    CTUI_WM_CLIP *item = &clipboard->items[i];
    if (item->len == text_len && memcmp(item->text, text, text_len) == 0) {
      if (i == 0 && clipboard->current == item->id) {
        return item->id; /* copied again: nothing new */
      }

      to_top(clipboard, i);
      clipboard->current = clipboard->items[0].id;
      changed(clipboard);

      return clipboard->current;
    }
  }

  clipboard->current = push(clipboard, text, text_len);
  trim(clipboard);
  changed(clipboard);

  return clipboard->current;
}

void ctui_wm_clipboard_foreign(CTUI_WM_CLIPBOARD *clipboard) {
  if (clipboard->current) {
    clipboard->current = 0;
    if (clipboard->changed) {
      clipboard->changed(clipboard, clipboard->userdata);
    }
  }
}

int ctui_wm_clipboard_select(CTUI_WM_CLIPBOARD *clipboard, unsigned id) {
  int i = index_of(clipboard, id);
  if (i < 0) {
    return -1;
  }

  to_top(clipboard, i);
  clipboard->current = id;

  if (clipboard->own) {
    clipboard->own(clipboard, clipboard->items[0].text, clipboard->items[0].len,
                   clipboard->userdata);
  }

  changed(clipboard);
  return 0;
}

int ctui_wm_clipboard_remove(CTUI_WM_CLIPBOARD *clipboard, unsigned id) {
  int i = index_of(clipboard, id);
  if (i < 0) {
    return -1;
  }

  free(clipboard->items[i].text);
  memmove(&clipboard->items[i], &clipboard->items[i + 1],
          (size_t)(clipboard->count - i - 1) * sizeof *clipboard->items);
  clipboard->count--;

  if (clipboard->current == id) {
    clipboard->current = 0;
  }

  changed(clipboard);
  return 0;
}

void ctui_wm_clipboard_clear(CTUI_WM_CLIPBOARD *clipboard) {
  for (int i = 0; i < clipboard->count; i++) {
    free(clipboard->items[i].text);
  }

  clipboard->count = 0;
  clipboard->current = 0;
  changed(clipboard);
}

void ctui_wm_clipboard_set_history(CTUI_WM_CLIPBOARD *clipboard, int history) {
  clipboard->history = history > 0 ? history : 1;
  if (clipboard->count > clipboard->history) {
    trim(clipboard);
    changed(clipboard);
  }
}

/* the first max bytes of `text`, not ending inside a UTF-8 sequence */
static size_t utf8_cut(const char *text, size_t len, size_t max) {
  if (len <= max) {
    return len;
  }

  size_t size = max;
  while (size > 0 && ((unsigned char)text[size] & 0xc0) == 0x80) {
    size--;
  }

  return size;
}

void ctui_wm_clipboard_json(const CTUI_WM_CLIPBOARD *clipboard, CTUI_BUF *out) {
  ctui_buf_printf(out, "{\"clipboard\":{\"current\":%u,\"items\":[",
                  clipboard->current);
  for (int i = 0; i < clipboard->count; i++) {
    const CTUI_WM_CLIP *item = &clipboard->items[i];
    int lines = 1;

    for (size_t k = 0; k < item->len; k++) {
      /* a trailing newline doesn't start another line */
      lines += item->text[k] == '\n' && k + 1 < item->len;
    }

    size_t size = utf8_cut(item->text, item->len, CTUI_WM_CLIPBOARD_PREVIEW);
    char *preview = strndup(item->text, size);

    ctui_buf_printf(out, "%s{\"id\":%u,\"lines\":%d,\"size\":%zu,\"text\":",
                    i ? "," : "", item->id, lines, item->len);
    ctui_json_quote(out, preview);
    ctui_buf_add(out, "}", 1);
    free(preview);
  }

  ctui_buf_add(out, "]}}", 3);
}

/* --- the save file --- */

int ctui_wm_clipboard_save(CTUI_WM_CLIPBOARD *clipboard) {
  clipboard->dirty = 0;
  if (!clipboard->path) {
    return 0;
  }

  CTUI_BUF buf = {0};
  ctui_buf_add(&buf, "{\"items\":[", 10);

  for (int i = 0; i < clipboard->count; i++) {
    ctui_buf_add(&buf, i ? ",\n" : "\n", i ? 2 : 1);
    ctui_json_quote(&buf, clipboard->items[i].text);
  }

  ctui_buf_add(&buf, "\n]}\n", 4);

  size_t plen = strlen(clipboard->path);
  char tmp[plen + 5];
  snprintf(tmp, sizeof tmp, "%s.tmp", clipboard->path);
  int fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
  int ok = fd >= 0;

  for (size_t off = 0; ok && off < buf.len;) {
    ssize_t sent = write(fd, buf.s + off, buf.len - off);
    if (sent < 0 && errno == EINTR) {
      continue;
    }

    ok = sent > 0;
    off += sent > 0 ? (size_t)sent : 0;
  }

  if (fd >= 0 && close(fd) != 0) {
    ok = 0;
  }

  if (ok && rename(tmp, clipboard->path) != 0) {
    ok = 0;
  }

  free(buf.s);
  if (!ok) {
    ctui_logf(E_WRN, "[CTUI_WM:CLIP] - can't save %s: %s\n", clipboard->path,
              strerror(errno));
    unlink(tmp);
    return -1;
  }

  return 0;
}

int ctui_wm_clipboard_load(CTUI_WM_CLIPBOARD *clipboard) {
  if (!clipboard->path) {
    return 0;
  }

  char *text = ctui_wm_file_read(clipboard->path, NULL);
  if (!text) {
    return errno == ENOENT ? 0 : -1;
  }

  char err[256];
  CTUI_JSON *doc = text[0] ? ctui_json_parse(text, err, sizeof err) : NULL;
  free(text);
  const CTUI_JSON *items = ctui_json_get(doc, "items");

  if (!items || items->type != CTUI_JSON_ARRAY) {
    ctui_logf(E_WRN, "[CTUI_WM:CLIP] - %s: not a saved history, ignored\n",
              clipboard->path);
    ctui_json_free(doc);
    return -1;
  }

  for (int i = 0; i < clipboard->count; i++) {
    free(clipboard->items[i].text);
  }

  clipboard->count = 0;
  clipboard->current = 0;

  /* oldest first, so the newest ends up on top */
  for (int i = items->count - 1; i >= 0; i--) {
    const char *str = ctui_json_str(&items->items[i], "");
    if (*str) {
      push(clipboard, str, strlen(str));
    }
  }

  trim(clipboard);
  ctui_json_free(doc);
  clipboard->dirty = 0;

  return 0;
}

/* --- klipper's DBus interface --- */

static int method_get_contents(sd_bus_message *msg, void *userdata,
                               sd_bus_error *err) {
  (void)err;
  CTUI_WM_CLIPBOARD *clipboard = userdata;
  CTUI_WM_CLIP *cur = ctui_wm_clipboard_find(clipboard, clipboard->current);

  return sd_bus_reply_method_return(msg, "s", cur ? cur->text : "");
}

static int method_set_contents(sd_bus_message *msg, void *userdata,
                               sd_bus_error *err) {
  (void)err;
  CTUI_WM_CLIPBOARD *clipboard = userdata;
  const char *text;
  int rc = sd_bus_message_read(msg, "s", &text);

  if (rc < 0) {
    return rc;
  }

  unsigned id = ctui_wm_clipboard_add(clipboard, text, strlen(text));
  if (id) {
    ctui_wm_clipboard_select(clipboard, id);
  }

  return sd_bus_reply_method_return(msg, "");
}

static int method_history_menu(sd_bus_message *msg, void *userdata,
                               sd_bus_error *err) {
  (void)err;
  CTUI_WM_CLIPBOARD *clipboard = userdata;
  sd_bus_message *reply;
  int rc = sd_bus_message_new_method_return(msg, &reply);

  if (rc >= 0) {
    rc = sd_bus_message_open_container(reply, 'a', "s");
  }

  for (int i = 0; rc >= 0 && i < clipboard->count; i++) {
    rc = sd_bus_message_append(reply, "s", clipboard->items[i].text);
  }

  if (rc >= 0) {
    rc = sd_bus_message_close_container(reply);
  }

  if (rc >= 0) {
    rc = sd_bus_send(NULL, reply, NULL);
  }

  sd_bus_message_unref(reply);
  return rc;
}

static int method_history_item(sd_bus_message *msg, void *userdata,
                               sd_bus_error *err) {
  (void)err;
  CTUI_WM_CLIPBOARD *clipboard = userdata;
  int i;
  int rc = sd_bus_message_read(msg, "i", &i);

  if (rc < 0) {
    return rc;
  }

  return sd_bus_reply_method_return(
      msg, "s", i >= 0 && i < clipboard->count ? clipboard->items[i].text : "");
}

static int method_clear_history(sd_bus_message *msg, void *userdata,
                                sd_bus_error *err) {
  (void)err;
  ctui_wm_clipboard_clear(userdata);
  return sd_bus_reply_method_return(msg, "");
}

/* klipper empties the clipboard and drops its top entry */
static int method_clear_contents(sd_bus_message *msg, void *userdata,
                                 sd_bus_error *err) {
  (void)err;
  CTUI_WM_CLIPBOARD *clipboard = userdata;

  if (clipboard->count > 0) {
    ctui_wm_clipboard_remove(clipboard, clipboard->items[0].id);
  }

  if (clipboard->own) {
    clipboard->own(clipboard, NULL, 0, clipboard->userdata);
  }

  return sd_bus_reply_method_return(msg, "");
}

static int method_popup(sd_bus_message *msg, void *userdata,
                        sd_bus_error *err) {
  (void)err;
  CTUI_WM_CLIPBOARD *clipboard = userdata;

  if (clipboard->popup) {
    clipboard->popup(clipboard, clipboard->userdata);
  }

  return sd_bus_reply_method_return(msg, "");
}

static int method_nothing(sd_bus_message *msg, void *userdata,
                          sd_bus_error *err) {
  (void)userdata;
  (void)err;
  return sd_bus_reply_method_return(msg, "");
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
    SD_BUS_SIGNAL("clipboardHistoryUpdated", "", 0), SD_BUS_VTABLE_END};

static int name_acquired(sd_bus_message *msg, void *userdata,
                         sd_bus_error *err) {
  (void)userdata;
  (void)err;
  const sd_bus_error *bus_err = sd_bus_message_get_error(msg);

  if (bus_err) {
    ctui_logf(E_WRN, "[CTUI_WM:CLIP] - can't own %s: %s\n",
              CTUI_WM_CLIPBOARD_NAME, bus_err->message);
    return 0;
  }

  unsigned result = 0;
  sd_bus_message_read(msg, "u", &result);
  ctui_logf(
      E_INF, "[CTUI_WM:CLIP] - %s: %s @ tick %d\n", CTUI_WM_CLIPBOARD_NAME,
      result == 1 ? "owned" : "queued (klipper has it)", ctui_tick_advance());

  return 0;
}

int ctui_wm_clipboard_bus(CTUI_WM_CLIPBOARD *clipboard, sd_bus *bus) {
  int rc = sd_bus_add_object_vtable(
      bus, &clipboard->slot, CTUI_WM_CLIPBOARD_PATH, CTUI_WM_CLIPBOARD_IFACE,
      CLIPBOARD_VTABLE, clipboard);
  if (rc < 0) {
    ctui_logf(E_ERR, "[CTUI_WM:CLIP] - can't export %s: %s\n",
              CTUI_WM_CLIPBOARD_PATH, strerror(-rc));
    return -1;
  }

  clipboard->bus = bus;
  rc = sd_bus_request_name_async(bus, NULL, CTUI_WM_CLIPBOARD_NAME,
                                 SD_BUS_NAME_QUEUE |
                                     SD_BUS_NAME_ALLOW_REPLACEMENT,
                                 name_acquired, clipboard);

  if (rc < 0) {
    ctui_logf(E_ERR, "[CTUI_WM:CLIP] - can't request %s: %s\n",
              CTUI_WM_CLIPBOARD_NAME, strerror(-rc));
    return -1;
  }

  return 0;
}
