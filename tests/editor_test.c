/* src/widgets/editor: the drawn rows (words wrapped after their blanks,
 * a long word cut, line breaks), moving by glyph, word, row and page,
 * selecting, typing over a selection, deleting, undo in runs, what text
 * comes in cleaned as, the byte limit, then drawing (the cursor, the
 * selection, scrolled to the cursor) and the mouse (a click, a drag, the
 * wheel). */
#include "widgets/editor.h"

#include "ctui.h"
#include "ctui_test.h"

#include <stdlib.h>
#include <string.h>

static CTUI_WM_EDITOR g_e;

static int key(int type, uint32_t ch, unsigned mods) {
  CTUI_KEYPRESS_EVENT_DATA kp = {.type = type, .ch = ch, .mods = mods};
  return ctui_wm_editor_key(&g_e, &kp);
}

static void type(const char *s) {
  for (const char *p = s; *p;) {
    uint32_t cp;
    p += ctui_utf8_decode(p, &cp);
    if (cp == '\n') {
      key(CTUI_KEY_ENTER, 0, 0);
    } else {
      key(CTUI_KEY_CHAR, cp, 0);
    }
  }
}

static int at(int row, int col) {
  int r, c;
  ctui_wm_editor_where(&g_e, &r, &c);
  return r == row && c == col;
}

static const char *text(void) { return ctui_wm_editor_text(&g_e); }

static void fresh(const char *s, size_t cursor, int width) {
  ctui_wm_editor_free(&g_e);
  ctui_wm_editor_init(&g_e, NULL);
  g_e.width = width;
  ctui_wm_editor_set(&g_e, s, cursor);
  g_e.changed = 0;
}

static void test_rows(void) {
  fresh("hello world foo", 0, 10);
  key(CTUI_KEY_END, 0, 0);
  CTUI_TEST_ASSERT(at(0, 5), "end on a wrapped row: before its hanging "
                             "blank");
  key(CTUI_KEY_DOWN, 0, 0);
  CTUI_TEST_ASSERT(at(1, 5) && g_e.cursor == 11,
                   "\"hello world foo\" at 10: \"hello \" | \"world foo\"");
  fresh("abcdefghijklmnop", 0, 5);
  key(CTUI_KEY_END, 0, CTUI_MOD_CTRL);
  CTUI_TEST_ASSERT(at(3, 1), "a word longer than a row is cut by columns");
  fresh("one\n\ntwo\n", 0, 20);
  key(CTUI_KEY_END, 0, CTUI_MOD_CTRL);
  CTUI_TEST_ASSERT(at(3, 0), "line breaks: an empty line, a last empty row");
  key(CTUI_KEY_UP, 0, 0);
  key(CTUI_KEY_UP, 0, 0);
  CTUI_TEST_ASSERT(at(1, 0), "up onto an empty line");
  fresh("日本語のテキスト", 0, 7);
  key(CTUI_KEY_END, 0, 0);
  CTUI_TEST_ASSERT(at(0, 4), "wide glyphs wrap by their width (%s)",
                   at(0, 4) ? "" : "moved elsewhere");
  key(CTUI_KEY_RIGHT, 0, 0);
  key(CTUI_KEY_RIGHT, 0, 0);
  CTUI_TEST_ASSERT(at(1, 2), "right past a wrap: on the next row");
}

static void test_moves(void) {
  fresh("a long first line\nshort\nanother long line", 7, 40);
  key(CTUI_KEY_DOWN, 0, 0);
  CTUI_TEST_ASSERT(at(1, 5), "down onto a short line: its end");
  key(CTUI_KEY_DOWN, 0, 0);
  CTUI_TEST_ASSERT(at(2, 7), "down again: the column aimed for comes back");
  key(CTUI_KEY_LEFT, 0, CTUI_MOD_CTRL);
  CTUI_TEST_ASSERT(at(2, 0), "ctrl+left: the word's start");
  key(CTUI_KEY_RIGHT, 0, CTUI_MOD_CTRL);
  key(CTUI_KEY_RIGHT, 0, CTUI_MOD_CTRL);
  CTUI_TEST_ASSERT(at(2, 12), "ctrl+right twice: after \"long\"");
  key(CTUI_KEY_HOME, 0, CTUI_MOD_CTRL);
  CTUI_TEST_ASSERT(g_e.cursor == 0, "ctrl+home: the text's start");
  key(CTUI_KEY_UP, 0, 0);
  CTUI_TEST_ASSERT(g_e.cursor == 0, "up from the first row: stays");
  fresh("é\xcc\x81x", 0, 10); /* e-acute + a combining acute */
  key(CTUI_KEY_RIGHT, 0, 0);
  CTUI_TEST_ASSERT(g_e.cursor == 4, "right: one grapheme cluster at a time");
  key(CTUI_KEY_CHAR, 0x7f, 0);
  CTUI_TEST_ASSERT(!strcmp(text(), "x"), "backspace: the whole cluster");
  char many[400] = "";
  for (int i = 0; i < 30; i++) {
    strcat(many, "line\n");
  }
  fresh(many, 0, 20);
  g_e.page = 10;
  key(CTUI_KEY_PGDN, 0, 0);
  CTUI_TEST_ASSERT(at(9, 0), "pgdn: a page less one");
}

static void test_edits(void) {
  fresh("", 0, 40);
  type("Hello wrld");
  CTUI_TEST_ASSERT(!strcmp(text(), "Hello wrld") && g_e.changed,
                   "typed, changed");
  key(CTUI_KEY_LEFT, 0, 0);
  key(CTUI_KEY_LEFT, 0, 0);
  key(CTUI_KEY_LEFT, 0, 0);
  type("o");
  CTUI_TEST_ASSERT(!strcmp(text(), "Hello world"), "typed in the middle");
  ctui_wm_editor_undo(&g_e);
  CTUI_TEST_ASSERT(!strcmp(text(), "Hello wrld"), "undo: the last edit");
  ctui_wm_editor_undo(&g_e);
  CTUI_TEST_ASSERT(!strcmp(text(), "Hello "), "undo: a typed word at once");
  ctui_wm_editor_undo(&g_e);
  ctui_wm_editor_undo(&g_e);
  CTUI_TEST_ASSERT(!strcmp(text(), ""), "undo back to empty");
  CTUI_TEST_ASSERT(!ctui_wm_editor_undo(&g_e), "nothing more to undo");
  key(CTUI_KEY_CHAR, 0x19, CTUI_MOD_CTRL);
  key(CTUI_KEY_CHAR, 0x1a, CTUI_MOD_CTRL | CTUI_MOD_SHIFT);
  CTUI_TEST_ASSERT(!strcmp(text(), "Hello "), "ctrl+y, ctrl+shift+z redo");
  type("x");
  CTUI_TEST_ASSERT(!ctui_wm_editor_redo(&g_e), "an edit drops the redos");

  fresh("one two three", 4, 40);
  key(CTUI_KEY_RIGHT, 0, CTUI_MOD_SHIFT);
  key(CTUI_KEY_RIGHT, 0, CTUI_MOD_SHIFT | CTUI_MOD_CTRL);
  size_t n = 0;
  char *s = ctui_wm_editor_selection(&g_e, &n);
  CTUI_TEST_ASSERT(s && !strcmp(s, "two") && n == 3, "shift selects: \"%s\"",
                   s ? s : "(none)");
  free(s);
  type("2");
  CTUI_TEST_ASSERT(!strcmp(text(), "one 2 three"), "typing replaces it");
  ctui_wm_editor_undo(&g_e);
  CTUI_TEST_ASSERT(!strcmp(text(), "one two three"), "one undo brings it "
                                                     "back");
  key(CTUI_KEY_CHAR, 0x01, CTUI_MOD_CTRL);
  s = ctui_wm_editor_selection(&g_e, &n);
  CTUI_TEST_ASSERT(s && n == 13, "ctrl+a selects everything");
  free(s);
  CTUI_TEST_ASSERT(ctui_wm_editor_delete_selection(&g_e) && !*text(),
                   "a cut deletes it");

  fresh("alpha beta\ngamma", 6, 40);
  key(CTUI_KEY_CHAR, 0x0b, CTUI_MOD_CTRL);
  CTUI_TEST_ASSERT(!strcmp(text(), "alpha \ngamma"), "ctrl+k: to the line's "
                                                     "end");
  key(CTUI_KEY_CHAR, 0x0b, CTUI_MOD_CTRL);
  CTUI_TEST_ASSERT(!strcmp(text(), "alpha gamma"), "ctrl+k at its end: the "
                                                   "break");
  key(CTUI_KEY_CHAR, 0x17, CTUI_MOD_CTRL);
  CTUI_TEST_ASSERT(!strcmp(text(), "gamma"), "ctrl+w: the word before");
  key(CTUI_KEY_DELETE, 0, CTUI_MOD_CTRL);
  CTUI_TEST_ASSERT(!strcmp(text(), ""), "ctrl+delete: the word after");

  fresh("", 0, 40);
  ctui_wm_editor_insert(&g_e, "a\tb\r\nc\x01", 7);
  CTUI_TEST_ASSERT(!strcmp(text(), "a    b\nc") && g_e.cursor == 8,
                   "inserted text cleaned: tab, CR, a control byte");
  CTUI_TEST_ASSERT(!key(CTUI_KEY_TAB, 0, 0) && !key(CTUI_KEY_ENTER, 0,
                                                     CTUI_MOD_CTRL) &&
                       !key(CTUI_KEY_CHAR, 0x03, CTUI_MOD_CTRL),
                   "Tab, ctrl+Enter, ctrl+c left to the caller");
  g_e.max = 10;
  type("xyz");
  CTUI_TEST_ASSERT(!strcmp(text(), "a    b\ncxy"), "the byte limit holds");
}

static void fill(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  self->x = 1;
  self->y = 1;
  self->w = comp->cols - 2;
  self->h = comp->rows - 2;
}

static void test_draw(void) {
  fresh("first row here\nsecond\nthird\nfourth\nfifth\nsixth", 0, 40);
  g_e.focused = 1;
  CTUI_WIDGET w =
      ctui_widget_make(0, 0, 0, 0, &g_e, ctui_wm_editor_render, fill);
  CTUI_WIDGET *widgets[] = {&w};
  CTUI_APP app;
  CTUI_SCREEN *screen = ctui_screen_create(6, 12);
  ctui_app_init(&app, widgets, 1, 6, 12);
  ctui_app_render(&app, screen);
  const CTUI_STYLE *st = ctui_style_of(NULL);
  CTUI_TEST_ASSERT(ctui_test_row_contains(screen, 1, " first row") &&
                       ctui_test_row_contains(screen, 2, " here") &&
                       ctui_test_row_contains(screen, 3, " second"),
                   "drawn wrapped at its width");
  CTUI_TEST_ASSERT(screen->cells[1 * 12 + 1].bg == st->fg,
                   "the cursor: the glyph under it inverted");
  key(CTUI_KEY_END, 0, CTUI_MOD_CTRL);
  ctui_app_render(&app, screen);
  CTUI_TEST_ASSERT(ctui_test_row_contains(screen, 4, " sixth") &&
                       screen->cells[4 * 12 + 6].bg == st->fg,
                   "scrolled to the cursor at the end");
  CTUI_MOUSE_EVENT_DATA m = {.action = CTUI_MOUSE_SCROLL_UP, .row = 2,
                             .col = 2};
  ctui_wm_editor_mouse(&g_e, &w, &m);
  ctui_app_render(&app, screen);
  CTUI_TEST_ASSERT(ctui_test_row_contains(screen, 1, " first"),
                   "the wheel scrolls away from the cursor");
  m = (CTUI_MOUSE_EVENT_DATA){.action = CTUI_MOUSE_PRESS, .row = 3, .col = 3};
  ctui_wm_editor_mouse(&g_e, &w, &m);
  m = (CTUI_MOUSE_EVENT_DATA){.action = CTUI_MOUSE_MOTION, .row = 4, .col = 4};
  ctui_wm_editor_mouse(&g_e, &w, &m);
  m.action = CTUI_MOUSE_RELEASE;
  ctui_wm_editor_mouse(&g_e, &w, &m);
  size_t n = 0;
  char *s = ctui_wm_editor_selection(&g_e, &n);
  CTUI_TEST_ASSERT(s && !strcmp(s, "cond\nthi"), "a drag selects: \"%s\"",
                   s ? s : "(none)");
  free(s);
  ctui_app_render(&app, screen);
  CTUI_TEST_ASSERT(screen->cells[3 * 12 + 3].bg == st->sel_bg &&
                       screen->cells[3 * 12 + 7].bg == st->sel_bg,
                   "the selection drawn, its line break a cell");
  g_e.focused = 0;
  ctui_wm_editor_set(&g_e, "", 0);
  g_e.placeholder = "Write…";
  ctui_app_render(&app, screen);
  CTUI_TEST_ASSERT(ctui_test_row_contains(screen, 1, "Write…"),
                   "empty and unfocused: the placeholder");
  ctui_app_free(&app);
  ctui_screen_free(screen);
}

int main(void) {
  ctui_log_init(E_ERR);
  test_rows();
  test_moves();
  test_edits();
  test_draw();
  ctui_wm_editor_free(&g_e);
  return ctui_test_summary();
}
