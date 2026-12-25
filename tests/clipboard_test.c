/* The clipboard history (clipboard.c) without Wayland or DBus: adding,
 * dedup, the size cap, picking/removing entries, its JSON and the save
 * file; wlclip.c's choice of MIME type; and the clipboard widget
 * (widgets/clipview.c) as a list and as the Meta+V popup; klipper's DBus
 * interface on a private bus (tests/bus_fake.h). The Wayland side runs
 * live against a headless KWin (see HISTORY.md). */
/* strdup/mkdtemp/kill are POSIX, not C11 */
#define _DEFAULT_SOURCE

#include "compositor/wlclip.h"
#include "services/clipboard.h"
#include "widgets/clipview.h"

#include "ctui.h"
#include "ctui_test.h"

#include "bus_fake.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static void fill_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  self->w = comp->cols;
  self->h = comp->rows;
}

static int changes;
static void count_change(CTUI_WM_CLIPBOARD *clipboard, void *userdata) {
  (void)clipboard;
  (void)userdata;
  changes++;
}

static char owned[64];
static void record_own(CTUI_WM_CLIPBOARD *clipboard, const char *text,
                       size_t len, void *userdata) {
  (void)clipboard;
  (void)userdata;
  snprintf(owned, sizeof owned, "%.*s", (int)len, text ? text : "(null)");
}

static void load(const CTUI_WM_CLIPBOARD *clipboard, CTUI_WM_CLIPVIEW *view) {
  CTUI_BUF buf = {0};
  ctui_wm_clipboard_json(clipboard, &buf);
  char err[128] = "";
  CTUI_JSON *msg = ctui_json_parse(buf.s, err, sizeof err);

  CTUI_TEST_ASSERT(msg && !strchr(buf.s, '\n'),
                   "clipboard JSON parses and is one line");
  CTUI_TEST_ASSERT(ctui_wm_clipview_load(view, msg),
                   "widget takes the snapshot");
  ctui_json_free(msg);
  free(buf.s);
}

static CTUI_SCREEN *render(CTUI_WM_CLIPVIEW *view, int rows, int cols) {
  CTUI_SCREEN *screen = ctui_screen_create(rows, cols);
  CTUI_WIDGET widget =
      ctui_widget_make(0, 0, 0, 0, view, ctui_wm_clipview_render, fill_layout);
  CTUI_WIDGET *widgets[] = {&widget};
  CTUI_APP app;
  ctui_app_init(&app, widgets, 1, rows, cols);
  ctui_app_render(&app, screen);
  ctui_app_free(&app);

  return screen;
}

static int key(CTUI_WM_CLIPVIEW *view, CTUI_KEYTYPE type, uint32_t ch,
               char *out, size_t cap) {
  CTUI_KEYPRESS_EVENT_DATA keypress = {.type = type, .ch = ch};
  out[0] = '\0';
  return ctui_wm_clipview_key(view, &keypress, out, cap);
}

/* scripts calling klipper (org.kde.klipper /klipper) on a private bus */
static int g_owned, g_popups;

static void bus_own(CTUI_WM_CLIPBOARD *clipboard, const char *text, size_t len,
                    void *userdata) {
  (void)clipboard, (void)text, (void)len, (void)userdata;
  g_owned++;
}

static void bus_popup(CTUI_WM_CLIPBOARD *clipboard, void *userdata) {
  (void)clipboard, (void)userdata;
  g_popups++;
}

static sd_bus_message *klipper(BUS_FAKE *fake, const char *member) {
  sd_bus_message *msg = NULL;
  sd_bus_message_new_method_call(fake->client, &msg, "org.kde.klipper",
                                 "/klipper", "org.kde.klipper.klipper", member);
  return msg;
}

/* member's string reply, "?" if none */
static const char *klipper_str(BUS_FAKE *fake, sd_bus_message *msg) {
  static char out[256];
  sd_bus_message *reply = bus_fake_call(fake, msg, 3000);
  const char *text = "?";

  if (!reply || sd_bus_message_read(reply, "s", &text) < 0) {
    text = "?";
  }

  snprintf(out, sizeof out, "%s", text);
  sd_bus_message_unref(reply);
  return out;
}

static void test_bus(void) {
  BUS_FAKE fake;
  if (bus_fake_open(&fake) != 0 || !bus_fake_client(&fake)) {
    bus_fake_close(&fake);
    return;
  }

  CTUI_WM_CLIPBOARD clipboard;
  ctui_wm_clipboard_init(&clipboard);
  clipboard.own = bus_own;
  clipboard.popup = bus_popup;
  CTUI_TEST_ASSERT(ctui_wm_clipboard_bus(&clipboard, fake.bus) == 0,
                   "exported");
  bus_fake_settle(&fake, 50);
  CTUI_TEST_ASSERT(
      strcmp(klipper_str(&fake, klipper(&fake, "getClipboardContents")), "") ==
          0,
      "empty: an empty clipboard");
  sd_bus_message *msg = klipper(&fake, "setClipboardContents");

  sd_bus_message_append(msg, "s", "first");
  sd_bus_message_unref(bus_fake_call(&fake, msg, 3000));
  msg = klipper(&fake, "setClipboardContents");
  sd_bus_message_append(msg, "s", "second");
  sd_bus_message_unref(bus_fake_call(&fake, msg, 3000));
  CTUI_TEST_ASSERT(
      strcmp(klipper_str(&fake, klipper(&fake, "getClipboardContents")),
             "second") == 0 &&
          g_owned == 2 && clipboard.count == 2,
      "set twice: the newest is the content, both kept, ours to own");
  sd_bus_message *reply =
      bus_fake_call(&fake, klipper(&fake, "getClipboardHistoryMenu"), 3000);
  char **menu = NULL;

  CTUI_TEST_ASSERT(reply && sd_bus_message_read_strv(reply, &menu) >= 0 &&
                       menu && strcmp(menu[0], "second") == 0 &&
                       strcmp(menu[1], "first") == 0 && !menu[2],
                   "the history, newest first");
  for (char **text_at = menu; text_at && *text_at; text_at++) {
    free(*text_at);
  }

  free(menu);
  sd_bus_message_unref(reply);
  msg = klipper(&fake, "getClipboardHistoryItem");
  sd_bus_message_append(msg, "i", 1);
  sd_bus_message *second_reply = klipper(&fake, "getClipboardHistoryItem");

  sd_bus_message_append(second_reply, "i", 9);
  CTUI_TEST_ASSERT(strcmp(klipper_str(&fake, msg), "first") == 0 &&
                       strcmp(klipper_str(&fake, second_reply), "") == 0,
                   "an item by index; past the end: empty");
  sd_bus_message_unref(
      bus_fake_call(&fake, klipper(&fake, "showKlipperPopupMenu"), 3000));
  sd_bus_message_unref(
      bus_fake_call(&fake, klipper(&fake, "reloadConfig"), 3000));
  CTUI_TEST_ASSERT(g_popups == 1, "the popup asked for");
  sd_bus_message_unref(
      bus_fake_call(&fake, klipper(&fake, "clearClipboardContents"), 3000));
  CTUI_TEST_ASSERT(clipboard.count == 1 && g_owned == 3,
                   "cleared: the top entry gone, the clipboard emptied");
  sd_bus_message_unref(
      bus_fake_call(&fake, klipper(&fake, "clearClipboardHistory"), 3000));
  CTUI_TEST_ASSERT(clipboard.count == 0, "the history cleared");
  ctui_wm_clipboard_free(&clipboard);
  bus_fake_close(&fake);
}

int main(void) {
  ctui_log_init(E_ALL);

  /* --- the store --- */
  CTUI_WM_CLIPBOARD clipboard;
  ctui_wm_clipboard_init(&clipboard);
  clipboard.changed = count_change;
  clipboard.own = record_own;
  clipboard.history = 3;
  unsigned a = ctui_wm_clipboard_add(&clipboard, "alpha", 5);
  unsigned b = ctui_wm_clipboard_add(&clipboard, "beta\nsecond line\n", 18);

  CTUI_TEST_ASSERT(a && b && clipboard.count == 2 &&
                       clipboard.items[0].id == b && clipboard.current == b &&
                       changes == 2,
                   "new texts go on top and become current");
  CTUI_TEST_ASSERT(
      ctui_wm_clipboard_add(&clipboard, "beta\nsecond line\n", 18) == b &&
          changes == 2,
      "the same text again: nothing new");
  CTUI_TEST_ASSERT(ctui_wm_clipboard_add(&clipboard, "alpha", 5) == a &&
                       clipboard.items[0].id == a && clipboard.count == 2 &&
                       clipboard.current == a,
                   "a text already in the history moves to the top, same id");
  ctui_wm_clipboard_add(&clipboard, "gamma", 5);
  unsigned delta_id = ctui_wm_clipboard_add(&clipboard, "delta", 5);

  CTUI_TEST_ASSERT(clipboard.count == 3 &&
                       !ctui_wm_clipboard_find(&clipboard, b) &&
                       clipboard.items[0].id == delta_id,
                   "over the history size the oldest goes");
  CTUI_TEST_ASSERT(ctui_wm_clipboard_add(&clipboard, "", 0) == 0 &&
                       clipboard.current == 0 && clipboard.count == 3,
                   "an empty text isn't kept, and isn't current");
  CTUI_TEST_ASSERT(ctui_wm_clipboard_add(&clipboard, "x\0hidden", 8) != 0 &&
                       clipboard.items[0].len == 1,
                   "a text ends at its first NUL");
  ctui_wm_clipboard_remove(&clipboard, clipboard.items[0].id);
  char *big = malloc(CTUI_WM_CLIPBOARD_MAX_TEXT + 2);

  memset(big, 'z', CTUI_WM_CLIPBOARD_MAX_TEXT + 1);
  big[CTUI_WM_CLIPBOARD_MAX_TEXT + 1] = '\0';
  CTUI_TEST_ASSERT(ctui_wm_clipboard_add(&clipboard, big, strlen(big)) == 0 &&
                       clipboard.count == 2,
                   "a text over the size cap isn't kept");
  free(big);

  /* history is now delta, gamma */
  CTUI_TEST_ASSERT(
      ctui_wm_clipboard_select(&clipboard, clipboard.items[1].id) == 0 &&
          strcmp(clipboard.items[0].text, "gamma") == 0 &&
          clipboard.current == clipboard.items[0].id &&
          strcmp(owned, "gamma") == 0,
      "picking an entry moves it up and hands it to own()");
  CTUI_TEST_ASSERT(ctui_wm_clipboard_select(&clipboard, 999) == -1 &&
                       ctui_wm_clipboard_remove(&clipboard, 999) == -1,
                   "unknown ids are refused");
  unsigned gamma = clipboard.items[0].id;

  ctui_wm_clipboard_foreign(&clipboard);
  CTUI_TEST_ASSERT(clipboard.current == 0 && clipboard.count == 2,
                   "something that isn't text: no current entry, history kept");
  ctui_wm_clipboard_add(&clipboard, "gamma", 5);
  CTUI_TEST_ASSERT(clipboard.current == gamma,
                   "copying it again makes it current");
  ctui_wm_clipboard_remove(&clipboard, gamma);
  CTUI_TEST_ASSERT(clipboard.count == 1 && clipboard.current == 0,
                   "removing the current entry leaves none current");
  ctui_wm_clipboard_set_history(&clipboard, 50);

  /* --- JSON --- */
  ctui_wm_clipboard_add(&clipboard, "l1\nl2\nl3\n", 9);
  char longtext[600];

  memset(longtext, 'a', sizeof longtext);
  memcpy(longtext + CTUI_WM_CLIPBOARD_PREVIEW - 1, "\xc3\xa4", 2); /* ä */
  longtext[sizeof longtext - 1] = '\0';
  ctui_wm_clipboard_add(&clipboard, longtext, strlen(longtext));
  CTUI_BUF j = {0};
  ctui_wm_clipboard_json(&clipboard, &j);
  char err[128] = "";
  CTUI_JSON *doc = ctui_json_parse(j.s, err, sizeof err);
  const CTUI_JSON *items =
      ctui_json_get(ctui_json_get(doc, "clipboard"), "items");
  CTUI_TEST_ASSERT(items && items->count == 3, "every entry in the JSON");
  const char *preview =
      ctui_json_str(ctui_json_get(&items->items[0], "text"), "");

  CTUI_TEST_ASSERT(
      strlen(preview) == CTUI_WM_CLIPBOARD_PREVIEW - 1 &&
          ctui_json_num(ctui_json_get(&items->items[0], "size"), 0) == 599,
      "the preview is cut before a split UTF-8 character; size "
      "is the whole");
  CTUI_TEST_ASSERT(ctui_json_num(ctui_json_get(&items->items[1], "lines"), 0) ==
                       3,
                   "lines: a trailing newline doesn't count");
  ctui_json_free(doc);
  free(j.s);

  /* --- the save file --- */
  char dir[] = "/tmp/ctui-wm-clip-XXXXXX";
  CTUI_TEST_ASSERT(mkdtemp(dir) != NULL, "a scratch dir");
  char path[64];

  snprintf(path, sizeof path, "%s/clipboard.json", dir);
  clipboard.path = strdup(path);
  ctui_wm_clipboard_add(&clipboard, "tab\there \"quoted\" \xe2\x82\xac", 21);
  CTUI_TEST_ASSERT(clipboard.dirty && ctui_wm_clipboard_save(&clipboard) == 0 &&
                       !clipboard.dirty,
                   "a change makes it dirty; saving cleans it");
  struct stat file_info;
  CTUI_TEST_ASSERT(stat(path, &file_info) == 0 &&
                       (file_info.st_mode & 0777) == 0600,
                   "the file is only the user's");

  CTUI_WM_CLIPBOARD empty_board;
  ctui_wm_clipboard_init(&empty_board);
  empty_board.path = strdup(path);
  CTUI_TEST_ASSERT(
      ctui_wm_clipboard_load(&empty_board) == 0 &&
          empty_board.count == clipboard.count &&
          strcmp(empty_board.items[0].text, clipboard.items[0].text) == 0 &&
          strcmp(empty_board.items[empty_board.count - 1].text,
                 clipboard.items[clipboard.count - 1].text) == 0 &&
          empty_board.current == 0,
      "loading gives back the same entries in the same order");
  empty_board.history = 2;
  CTUI_TEST_ASSERT(
      ctui_wm_clipboard_load(&empty_board) == 0 && empty_board.count == 2 &&
          strcmp(empty_board.items[0].text, clipboard.items[0].text) == 0,
      "... cut to the history size, newest kept");
  ctui_wm_clipboard_free(&empty_board);
  unlink(path);
  rmdir(dir);
  ctui_wm_clipboard_init(&empty_board);
  empty_board.path = strdup(path);
  CTUI_TEST_ASSERT(ctui_wm_clipboard_load(&empty_board) == 0 &&
                       empty_board.count == 0,
                   "no file: an empty history");
  ctui_wm_clipboard_free(&empty_board);

  /* --- MIME choice --- */
  const char *image_mimes[] = {"image/png", "text/plain",
                               "text/plain;charset=utf-8"};
  const char *text_mimes[] = {"TEXT", "UTF8_STRING"};
  const char *file_mimes[] = {"image/png", "text/uri-list"};
  const char *latin_mimes[] = {"text/plain;charset=iso-8859-1"};

  CTUI_TEST_ASSERT(ctui_wm_wlclip_text_mime(image_mimes, 3) == 2 &&
                       ctui_wm_wlclip_text_mime(text_mimes, 2) == 1 &&
                       ctui_wm_wlclip_text_mime(file_mimes, 2) == -1 &&
                       ctui_wm_wlclip_text_mime(latin_mimes, 1) == 0,
                   "UTF-8 text first, X11 names, no text, other charsets");

  /* --- the widget as a list --- */
  ctui_wm_clipboard_clear(&clipboard);
  unsigned first_id = ctui_wm_clipboard_add(&clipboard, "  first\tentry  ", 15);
  unsigned second_id =
      ctui_wm_clipboard_add(&clipboard, "echo one\necho two\necho three", 28);
  char want[32];
  ctui_wm_clipboard_add(&clipboard, "a rather long entry that won't fit", 34);
  CTUI_WM_CLIPVIEW view = ctui_wm_clipview_make();
  load(&clipboard, &view);
  CTUI_SCREEN *screen = render(&view, 4, 24);

  CTUI_TEST_ASSERT(ctui_test_row_contains(screen, 0, "Clipboard (3)") &&
                       ctui_test_row_contains(screen, 0, "clear"),
                   "header: the count and \"clear\"");
  CTUI_TEST_ASSERT(
      ctui_test_row_contains(screen, 1, "● a rather long entry t…"),
      "newest first, marked current, cut with an ellipsis");
  CTUI_TEST_ASSERT(ctui_test_row_contains(screen, 2, "  echo one") &&
                       ctui_test_row_contains(screen, 2, "+2"),
                   "a multi-line entry: its first line and how many more");
  CTUI_TEST_ASSERT(ctui_test_row_contains(screen, 3, "  first entry"),
                   "blanks trimmed and collapsed");
  ctui_screen_free(screen);

  char cmd[256];
  CTUI_TEST_ASSERT(
      ctui_wm_clipview_mouse(&view, 3, 5, 0, 0, 0, cmd, sizeof cmd) ==
              CTUI_WM_CLIPVIEW_SEND &&
          strstr(cmd, "\"action\":\"select\"") &&
          strstr(cmd,
                 (snprintf(want, sizeof want, "\"id\":%u}", first_id), want)),
      "a click picks the entry");
  CTUI_TEST_ASSERT(
      ctui_wm_clipview_mouse(&view, 2, 5, 1, 0, 0, cmd, sizeof cmd) &&
          strstr(cmd, "\"action\":\"remove\""),
      "a middle click drops it");
  CTUI_TEST_ASSERT(
      ctui_wm_clipview_mouse(&view, 0, 21, 0, 0, 0, cmd, sizeof cmd) &&
          strstr(cmd, "\"action\":\"clear\""),
      "\"clear\" clears");
  CTUI_TEST_ASSERT(
      !ctui_wm_clipview_mouse(&view, 0, 3, 0, 0, 0, cmd, sizeof cmd),
      "the title does nothing");
  screen = render(&view, 2, 24);
  CTUI_TEST_ASSERT(ctui_test_row_contains(screen, 0, "a rather") &&
                       ctui_test_row_contains(screen, 1, "echo one"),
                   "2 rows: no header");
  ctui_screen_free(screen);
  ctui_wm_clipview_mouse(&view, 0, 0, 0, -1, 0, cmd, sizeof cmd);
  screen = render(&view, 2, 24);
  CTUI_TEST_ASSERT(ctui_test_row_contains(screen, 0, "echo one") &&
                       ctui_test_row_contains(screen, 1, "first entry"),
                   "the wheel scrolls");
  ctui_screen_free(screen);
  ctui_wm_clipview_mouse(&view, 0, 0, 0, -1, 0, cmd, sizeof cmd);
  screen = render(&view, 2, 24);
  CTUI_TEST_ASSERT(ctui_test_row_contains(screen, 0, "echo one"),
                   "... not past the end");
  ctui_screen_free(screen);

  /* --- the popup --- */
  CTUI_WM_CLIPVIEW clip_view = ctui_wm_clipview_make();
  clip_view.popup = 1;
  load(&clipboard, &clip_view);
  screen = render(&clip_view, 4, 30);
  CTUI_TEST_ASSERT(ctui_test_row_contains(screen, 0, "› ") &&
                       ctui_test_row_contains(screen, 0, "3/3") &&
                       ctui_test_row_contains(screen, 1, "a rather long"),
                   "popup: the filter row, the count, entries below");
  ctui_screen_free(screen);
  CTUI_TEST_ASSERT(clip_view.sel == 0, "the newest is selected");
  key(&clip_view, CTUI_KEY_DOWN, 0, cmd, sizeof cmd);
  CTUI_TEST_ASSERT(key(&clip_view, CTUI_KEY_ENTER, 0, cmd, sizeof cmd) ==
                           (CTUI_WM_CLIPVIEW_SEND | CTUI_WM_CLIPVIEW_CLOSE) &&
                       strstr(cmd, (snprintf(want, sizeof want,
                                             "\"select\",\"id\":%u", second_id),
                                    want)),
                   "down + enter picks the second entry and closes");
  key(&clip_view, CTUI_KEY_CHAR, 'E', cmd, sizeof cmd);
  key(&clip_view, CTUI_KEY_CHAR, 'n', cmd, sizeof cmd);
  key(&clip_view, CTUI_KEY_CHAR, 't', cmd, sizeof cmd);
  screen = render(&clip_view, 4, 30);
  CTUI_TEST_ASSERT(ctui_test_row_contains(screen, 0, "› Ent") &&
                       ctui_test_row_contains(screen, 0, "2/3") &&
                       clip_view.sel == 0,
                   "typing filters, case-insensitively");
  ctui_screen_free(screen);
  key(&clip_view, CTUI_KEY_CHAR, 'x', cmd, sizeof cmd);
  screen = render(&clip_view, 4, 30);
  CTUI_TEST_ASSERT(ctui_test_row_contains(screen, 1, "no match") &&
                       key(&clip_view, CTUI_KEY_ENTER, 0, cmd, sizeof cmd) == 0,
                   "nothing matches: nothing to pick");
  ctui_screen_free(screen);
  key(&clip_view, CTUI_KEY_CHAR, 0x7f, cmd, sizeof cmd);
  key(&clip_view, CTUI_KEY_END, 0, cmd, sizeof cmd);
  CTUI_TEST_ASSERT(key(&clip_view, CTUI_KEY_DELETE, 0, cmd, sizeof cmd) ==
                           CTUI_WM_CLIPVIEW_SEND &&
                       strstr(cmd, (snprintf(want, sizeof want,
                                             "\"remove\",\"id\":%u", first_id),
                                    want)),
                   "backspace, end, delete: drops the last match");
  key(&clip_view, CTUI_KEY_CHAR, 0x15, cmd, sizeof cmd);
  CTUI_TEST_ASSERT(clip_view.filter[0] == '\0' && clip_view.nshown == 3,
                   "ctrl+u clears the filter");
  screen = render(&clip_view, 4, 30);
  CTUI_TEST_ASSERT(
      ctui_wm_clipview_mouse(&clip_view, 3, 4, 0, 0, 1, cmd, sizeof cmd) ==
              CTUI_WM_CLIPVIEW_REDRAW &&
          clip_view.sel == 2,
      "hovering selects");
  ctui_screen_free(screen);
  CTUI_TEST_ASSERT(
      ctui_wm_clipview_mouse(&clip_view, 2, 4, 0, 0, 0, cmd, sizeof cmd) ==
          (CTUI_WM_CLIPVIEW_SEND | CTUI_WM_CLIPVIEW_CLOSE),
      "a click picks and closes");
  CTUI_TEST_ASSERT(key(&clip_view, CTUI_KEY_ESC, 0, cmd, sizeof cmd) ==
                       CTUI_WM_CLIPVIEW_CLOSE,
                   "esc closes");

  /* the selection stays on its entry across an update */
  key(&clip_view, CTUI_KEY_DOWN, 0, cmd, sizeof cmd);
  unsigned was = clip_view.items[clip_view.shown[clip_view.sel]].id;

  ctui_wm_clipboard_add(&clipboard, "brand new", 9);
  load(&clipboard, &clip_view);
  CTUI_TEST_ASSERT(clip_view.items[clip_view.shown[clip_view.sel]].id == was,
                   "an update keeps the selected entry selected");

  ctui_wm_clipview_clear(&view);
  ctui_wm_clipview_clear(&clip_view);
  ctui_wm_clipboard_free(&clipboard);
  test_bus();

  return ctui_test_summary();
}
