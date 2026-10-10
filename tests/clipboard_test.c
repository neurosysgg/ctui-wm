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
static void count_change(CTUI_WM_CLIPBOARD *c, void *userdata) {
  (void)c;
  (void)userdata;
  changes++;
}

static char owned[64];
static void record_own(CTUI_WM_CLIPBOARD *c, const char *text, size_t len,
                       void *userdata) {
  (void)c;
  (void)userdata;
  snprintf(owned, sizeof owned, "%.*s", (int)len, text ? text : "(null)");
}

static void load(const CTUI_WM_CLIPBOARD *c, CTUI_WM_CLIPVIEW *cv) {
  CTUI_BUF b = {0};
  ctui_wm_clipboard_json(c, &b);
  char err[128] = "";
  CTUI_JSON *msg = ctui_json_parse(b.s, err, sizeof err);
  CTUI_TEST_ASSERT(msg && !strchr(b.s, '\n'),
                   "clipboard JSON parses and is one line");
  CTUI_TEST_ASSERT(ctui_wm_clipview_load(cv, msg), "widget takes the snapshot");
  ctui_json_free(msg);
  free(b.s);
}

static CTUI_SCREEN *render(CTUI_WM_CLIPVIEW *cv, int rows, int cols) {
  CTUI_SCREEN *screen = ctui_screen_create(rows, cols);
  CTUI_WIDGET w =
      ctui_widget_make(0, 0, 0, 0, cv, ctui_wm_clipview_render, fill_layout);
  CTUI_WIDGET *widgets[] = {&w};
  CTUI_APP app;
  ctui_app_init(&app, widgets, 1, rows, cols);
  ctui_app_render(&app, screen);
  ctui_app_free(&app);
  return screen;
}

static int key(CTUI_WM_CLIPVIEW *cv, CTUI_KEYTYPE type, uint32_t ch, char *out,
               size_t cap) {
  CTUI_KEYPRESS_EVENT_DATA kp = {.type = type, .ch = ch};
  out[0] = '\0';
  return ctui_wm_clipview_key(cv, &kp, out, cap);
}

/* scripts calling klipper (org.kde.klipper /klipper) on a private bus */
static int g_owned, g_popups;

static void bus_own(CTUI_WM_CLIPBOARD *c, const char *text, size_t len,
                    void *userdata) {
  (void)c, (void)text, (void)len, (void)userdata;
  g_owned++;
}

static void bus_popup(CTUI_WM_CLIPBOARD *c, void *userdata) {
  (void)c, (void)userdata;
  g_popups++;
}

static sd_bus_message *klipper(BUS_FAKE *f, const char *member) {
  sd_bus_message *m = NULL;
  sd_bus_message_new_method_call(f->client, &m, "org.kde.klipper", "/klipper",
                                 "org.kde.klipper.klipper", member);
  return m;
}

/* member's string reply, "?" if none */
static const char *klipper_str(BUS_FAKE *f, sd_bus_message *m) {
  static char out[256];
  sd_bus_message *r = bus_fake_call(f, m, 3000);
  const char *s = "?";
  if (!r || sd_bus_message_read(r, "s", &s) < 0) {
    s = "?";
  }
  snprintf(out, sizeof out, "%s", s);
  sd_bus_message_unref(r);
  return out;
}

static void test_bus(void) {
  BUS_FAKE f;
  if (bus_fake_open(&f) != 0 || !bus_fake_client(&f)) {
    bus_fake_close(&f);
    return;
  }
  CTUI_WM_CLIPBOARD c;
  ctui_wm_clipboard_init(&c);
  c.own = bus_own;
  c.popup = bus_popup;
  CTUI_TEST_ASSERT(ctui_wm_clipboard_bus(&c, f.bus) == 0, "exported");
  bus_fake_settle(&f, 50);
  CTUI_TEST_ASSERT(
      strcmp(klipper_str(&f, klipper(&f, "getClipboardContents")), "") == 0,
      "empty: an empty clipboard");
  sd_bus_message *m = klipper(&f, "setClipboardContents");
  sd_bus_message_append(m, "s", "first");
  sd_bus_message_unref(bus_fake_call(&f, m, 3000));
  m = klipper(&f, "setClipboardContents");
  sd_bus_message_append(m, "s", "second");
  sd_bus_message_unref(bus_fake_call(&f, m, 3000));
  CTUI_TEST_ASSERT(
      strcmp(klipper_str(&f, klipper(&f, "getClipboardContents")), "second") ==
              0 &&
          g_owned == 2 && c.count == 2,
      "set twice: the newest is the content, both kept, ours to own");
  sd_bus_message *r =
      bus_fake_call(&f, klipper(&f, "getClipboardHistoryMenu"), 3000);
  char **menu = NULL;
  CTUI_TEST_ASSERT(r && sd_bus_message_read_strv(r, &menu) >= 0 && menu &&
                       strcmp(menu[0], "second") == 0 &&
                       strcmp(menu[1], "first") == 0 && !menu[2],
                   "the history, newest first");
  for (char **s = menu; s && *s; s++) {
    free(*s);
  }
  free(menu);
  sd_bus_message_unref(r);
  m = klipper(&f, "getClipboardHistoryItem");
  sd_bus_message_append(m, "i", 1);
  sd_bus_message *m2 = klipper(&f, "getClipboardHistoryItem");
  sd_bus_message_append(m2, "i", 9);
  CTUI_TEST_ASSERT(strcmp(klipper_str(&f, m), "first") == 0 &&
                       strcmp(klipper_str(&f, m2), "") == 0,
                   "an item by index; past the end: empty");
  sd_bus_message_unref(
      bus_fake_call(&f, klipper(&f, "showKlipperPopupMenu"), 3000));
  sd_bus_message_unref(bus_fake_call(&f, klipper(&f, "reloadConfig"), 3000));
  CTUI_TEST_ASSERT(g_popups == 1, "the popup asked for");
  sd_bus_message_unref(
      bus_fake_call(&f, klipper(&f, "clearClipboardContents"), 3000));
  CTUI_TEST_ASSERT(c.count == 1 && g_owned == 3,
                   "cleared: the top entry gone, the clipboard emptied");
  sd_bus_message_unref(
      bus_fake_call(&f, klipper(&f, "clearClipboardHistory"), 3000));
  CTUI_TEST_ASSERT(c.count == 0, "the history cleared");
  ctui_wm_clipboard_free(&c);
  bus_fake_close(&f);
}

int main(void) {
  ctui_log_init(E_ALL);

  /* --- the store --- */
  CTUI_WM_CLIPBOARD c;
  ctui_wm_clipboard_init(&c);
  c.changed = count_change;
  c.own = record_own;
  c.history = 3;
  unsigned a = ctui_wm_clipboard_add(&c, "alpha", 5);
  unsigned b = ctui_wm_clipboard_add(&c, "beta\nsecond line\n", 18);
  CTUI_TEST_ASSERT(a && b && c.count == 2 && c.items[0].id == b &&
                       c.current == b && changes == 2,
                   "new texts go on top and become current");
  CTUI_TEST_ASSERT(ctui_wm_clipboard_add(&c, "beta\nsecond line\n", 18) == b &&
                       changes == 2,
                   "the same text again: nothing new");
  CTUI_TEST_ASSERT(ctui_wm_clipboard_add(&c, "alpha", 5) == a &&
                       c.items[0].id == a && c.count == 2 && c.current == a,
                   "a text already in the history moves to the top, same id");
  ctui_wm_clipboard_add(&c, "gamma", 5);
  unsigned d = ctui_wm_clipboard_add(&c, "delta", 5);
  CTUI_TEST_ASSERT(c.count == 3 && !ctui_wm_clipboard_find(&c, b) &&
                       c.items[0].id == d,
                   "over the history size the oldest goes");
  CTUI_TEST_ASSERT(ctui_wm_clipboard_add(&c, "", 0) == 0 && c.current == 0 &&
                       c.count == 3,
                   "an empty text isn't kept, and isn't current");
  CTUI_TEST_ASSERT(ctui_wm_clipboard_add(&c, "x\0hidden", 8) != 0 &&
                       c.items[0].len == 1,
                   "a text ends at its first NUL");
  ctui_wm_clipboard_remove(&c, c.items[0].id);
  char *big = malloc(CTUI_WM_CLIPBOARD_MAX_TEXT + 2);
  memset(big, 'z', CTUI_WM_CLIPBOARD_MAX_TEXT + 1);
  big[CTUI_WM_CLIPBOARD_MAX_TEXT + 1] = '\0';
  CTUI_TEST_ASSERT(ctui_wm_clipboard_add(&c, big, strlen(big)) == 0 &&
                       c.count == 2,
                   "a text over the size cap isn't kept");
  free(big);

  /* history is now delta, gamma */
  CTUI_TEST_ASSERT(ctui_wm_clipboard_select(&c, c.items[1].id) == 0 &&
                       strcmp(c.items[0].text, "gamma") == 0 &&
                       c.current == c.items[0].id &&
                       strcmp(owned, "gamma") == 0,
                   "picking an entry moves it up and hands it to own()");
  CTUI_TEST_ASSERT(ctui_wm_clipboard_select(&c, 999) == -1 &&
                       ctui_wm_clipboard_remove(&c, 999) == -1,
                   "unknown ids are refused");
  unsigned gamma = c.items[0].id;
  ctui_wm_clipboard_foreign(&c);
  CTUI_TEST_ASSERT(c.current == 0 && c.count == 2,
                   "something that isn't text: no current entry, history kept");
  ctui_wm_clipboard_add(&c, "gamma", 5);
  CTUI_TEST_ASSERT(c.current == gamma, "copying it again makes it current");
  ctui_wm_clipboard_remove(&c, gamma);
  CTUI_TEST_ASSERT(c.count == 1 && c.current == 0,
                   "removing the current entry leaves none current");
  ctui_wm_clipboard_set_history(&c, 50);

  /* --- JSON --- */
  ctui_wm_clipboard_add(&c, "l1\nl2\nl3\n", 9);
  char longtext[600];
  memset(longtext, 'a', sizeof longtext);
  memcpy(longtext + CTUI_WM_CLIPBOARD_PREVIEW - 1, "\xc3\xa4", 2); /* ä */
  longtext[sizeof longtext - 1] = '\0';
  ctui_wm_clipboard_add(&c, longtext, strlen(longtext));
  CTUI_BUF j = {0};
  ctui_wm_clipboard_json(&c, &j);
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
  c.path = strdup(path);
  ctui_wm_clipboard_add(&c, "tab\there \"quoted\" \xe2\x82\xac", 21);
  CTUI_TEST_ASSERT(c.dirty && ctui_wm_clipboard_save(&c) == 0 && !c.dirty,
                   "a change makes it dirty; saving cleans it");
  struct stat st;
  CTUI_TEST_ASSERT(stat(path, &st) == 0 && (st.st_mode & 0777) == 0600,
                   "the file is only the user's");
  CTUI_WM_CLIPBOARD c2;
  ctui_wm_clipboard_init(&c2);
  c2.path = strdup(path);
  CTUI_TEST_ASSERT(
      ctui_wm_clipboard_load(&c2) == 0 && c2.count == c.count &&
          strcmp(c2.items[0].text, c.items[0].text) == 0 &&
          strcmp(c2.items[c2.count - 1].text, c.items[c.count - 1].text) == 0 &&
          c2.current == 0,
      "loading gives back the same entries in the same order");
  c2.history = 2;
  CTUI_TEST_ASSERT(ctui_wm_clipboard_load(&c2) == 0 && c2.count == 2 &&
                       strcmp(c2.items[0].text, c.items[0].text) == 0,
                   "... cut to the history size, newest kept");
  ctui_wm_clipboard_free(&c2);
  unlink(path);
  rmdir(dir);
  ctui_wm_clipboard_init(&c2);
  c2.path = strdup(path);
  CTUI_TEST_ASSERT(ctui_wm_clipboard_load(&c2) == 0 && c2.count == 0,
                   "no file: an empty history");
  ctui_wm_clipboard_free(&c2);

  /* --- MIME choice --- */
  const char *m1[] = {"image/png", "text/plain", "text/plain;charset=utf-8"};
  const char *m2[] = {"TEXT", "UTF8_STRING"};
  const char *m3[] = {"image/png", "text/uri-list"};
  const char *m4[] = {"text/plain;charset=iso-8859-1"};
  CTUI_TEST_ASSERT(ctui_wm_wlclip_text_mime(m1, 3) == 2 &&
                       ctui_wm_wlclip_text_mime(m2, 2) == 1 &&
                       ctui_wm_wlclip_text_mime(m3, 2) == -1 &&
                       ctui_wm_wlclip_text_mime(m4, 1) == 0,
                   "UTF-8 text first, X11 names, no text, other charsets");

  /* --- the widget as a list --- */
  ctui_wm_clipboard_clear(&c);
  unsigned e1 = ctui_wm_clipboard_add(&c, "  first\tentry  ", 15);
  unsigned e2 = ctui_wm_clipboard_add(&c, "echo one\necho two\necho three", 28);
  char want[32];
  ctui_wm_clipboard_add(&c, "a rather long entry that won't fit", 34);
  CTUI_WM_CLIPVIEW cv = ctui_wm_clipview_make();
  load(&c, &cv);
  CTUI_SCREEN *screen = render(&cv, 4, 24);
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
      ctui_wm_clipview_mouse(&cv, 3, 5, 0, 0, 0, cmd, sizeof cmd) ==
              CTUI_WM_CLIPVIEW_SEND &&
          strstr(cmd, "\"action\":\"select\"") &&
          strstr(cmd, (snprintf(want, sizeof want, "\"id\":%u}", e1), want)),
      "a click picks the entry");
  CTUI_TEST_ASSERT(
      ctui_wm_clipview_mouse(&cv, 2, 5, 1, 0, 0, cmd, sizeof cmd) &&
          strstr(cmd, "\"action\":\"remove\""),
      "a middle click drops it");
  CTUI_TEST_ASSERT(
      ctui_wm_clipview_mouse(&cv, 0, 21, 0, 0, 0, cmd, sizeof cmd) &&
          strstr(cmd, "\"action\":\"clear\""),
      "\"clear\" clears");
  CTUI_TEST_ASSERT(!ctui_wm_clipview_mouse(&cv, 0, 3, 0, 0, 0, cmd, sizeof cmd),
                   "the title does nothing");
  screen = render(&cv, 2, 24);
  CTUI_TEST_ASSERT(ctui_test_row_contains(screen, 0, "a rather") &&
                       ctui_test_row_contains(screen, 1, "echo one"),
                   "2 rows: no header");
  ctui_screen_free(screen);
  ctui_wm_clipview_mouse(&cv, 0, 0, 0, -1, 0, cmd, sizeof cmd);
  screen = render(&cv, 2, 24);
  CTUI_TEST_ASSERT(ctui_test_row_contains(screen, 0, "echo one") &&
                       ctui_test_row_contains(screen, 1, "first entry"),
                   "the wheel scrolls");
  ctui_screen_free(screen);
  ctui_wm_clipview_mouse(&cv, 0, 0, 0, -1, 0, cmd, sizeof cmd);
  screen = render(&cv, 2, 24);
  CTUI_TEST_ASSERT(ctui_test_row_contains(screen, 0, "echo one"),
                   "... not past the end");
  ctui_screen_free(screen);

  /* --- the popup --- */
  CTUI_WM_CLIPVIEW pv = ctui_wm_clipview_make();
  pv.popup = 1;
  load(&c, &pv);
  screen = render(&pv, 4, 30);
  CTUI_TEST_ASSERT(ctui_test_row_contains(screen, 0, "› ") &&
                       ctui_test_row_contains(screen, 0, "3/3") &&
                       ctui_test_row_contains(screen, 1, "a rather long"),
                   "popup: the filter row, the count, entries below");
  ctui_screen_free(screen);
  CTUI_TEST_ASSERT(pv.sel == 0, "the newest is selected");
  key(&pv, CTUI_KEY_DOWN, 0, cmd, sizeof cmd);
  CTUI_TEST_ASSERT(
      key(&pv, CTUI_KEY_ENTER, 0, cmd, sizeof cmd) ==
              (CTUI_WM_CLIPVIEW_SEND | CTUI_WM_CLIPVIEW_CLOSE) &&
          strstr(cmd, (snprintf(want, sizeof want, "\"select\",\"id\":%u", e2),
                       want)),
      "down + enter picks the second entry and closes");
  key(&pv, CTUI_KEY_CHAR, 'E', cmd, sizeof cmd);
  key(&pv, CTUI_KEY_CHAR, 'n', cmd, sizeof cmd);
  key(&pv, CTUI_KEY_CHAR, 't', cmd, sizeof cmd);
  screen = render(&pv, 4, 30);
  CTUI_TEST_ASSERT(ctui_test_row_contains(screen, 0, "› Ent") &&
                       ctui_test_row_contains(screen, 0, "2/3") && pv.sel == 0,
                   "typing filters, case-insensitively");
  ctui_screen_free(screen);
  key(&pv, CTUI_KEY_CHAR, 'x', cmd, sizeof cmd);
  screen = render(&pv, 4, 30);
  CTUI_TEST_ASSERT(ctui_test_row_contains(screen, 1, "no match") &&
                       key(&pv, CTUI_KEY_ENTER, 0, cmd, sizeof cmd) == 0,
                   "nothing matches: nothing to pick");
  ctui_screen_free(screen);
  key(&pv, CTUI_KEY_CHAR, 0x7f, cmd, sizeof cmd);
  key(&pv, CTUI_KEY_END, 0, cmd, sizeof cmd);
  CTUI_TEST_ASSERT(
      key(&pv, CTUI_KEY_DELETE, 0, cmd, sizeof cmd) == CTUI_WM_CLIPVIEW_SEND &&
          strstr(cmd, (snprintf(want, sizeof want, "\"remove\",\"id\":%u", e1),
                       want)),
      "backspace, end, delete: drops the last match");
  key(&pv, CTUI_KEY_CHAR, 0x15, cmd, sizeof cmd);
  CTUI_TEST_ASSERT(pv.filter[0] == '\0' && pv.nshown == 3,
                   "ctrl+u clears the filter");
  screen = render(&pv, 4, 30);
  CTUI_TEST_ASSERT(
      ctui_wm_clipview_mouse(&pv, 3, 4, 0, 0, 1, cmd, sizeof cmd) ==
              CTUI_WM_CLIPVIEW_REDRAW &&
          pv.sel == 2,
      "hovering selects");
  ctui_screen_free(screen);
  CTUI_TEST_ASSERT(
      ctui_wm_clipview_mouse(&pv, 2, 4, 0, 0, 0, cmd, sizeof cmd) ==
          (CTUI_WM_CLIPVIEW_SEND | CTUI_WM_CLIPVIEW_CLOSE),
      "a click picks and closes");
  CTUI_TEST_ASSERT(key(&pv, CTUI_KEY_ESC, 0, cmd, sizeof cmd) ==
                       CTUI_WM_CLIPVIEW_CLOSE,
                   "esc closes");

  /* the selection stays on its entry across an update */
  key(&pv, CTUI_KEY_DOWN, 0, cmd, sizeof cmd);
  unsigned was = pv.items[pv.shown[pv.sel]].id;
  ctui_wm_clipboard_add(&c, "brand new", 9);
  load(&c, &pv);
  CTUI_TEST_ASSERT(pv.items[pv.shown[pv.sel]].id == was,
                   "an update keeps the selected entry selected");

  ctui_wm_clipview_clear(&cv);
  ctui_wm_clipview_clear(&pv);
  ctui_wm_clipboard_free(&c);
  test_bus();
  return ctui_test_summary();
}
