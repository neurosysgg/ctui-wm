/* ctui-web's menus (apps/web/menus.c): the bar's titles and where they
 * are, each menu made from the browser's state (greyed items, checks, Go's
 * pages newest first with the shown one marked, bookmarks), the keys
 * (F10, Alt + a letter, arrows skipping what can't be chosen, an item's
 * letter, Enter, Esc) -- and the bookmarks file (apps/web/bookmarks.c):
 * Netscape's format read (a Firefox export's folders flattened, entities)
 * and written back. */
#define _GNU_SOURCE

#include "web/bookmarks.h"
#include "web/menus.h"

#include "ctui.h"
#include "ctui_test.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static CTUI_KEYPRESS_EVENT_DATA key(CTUI_KEYTYPE key_type, unsigned mods,
                                    uint32_t ch) {
  return (CTUI_KEYPRESS_EVENT_DATA){.type = key_type, .mods = mods, .ch = ch};
}

static void test_bar(void) {
  char out[64];
  int letter;
  ctui_wm_web_menus_label("&Bookmarks", out, sizeof out, &letter);
  CTUI_TEST_ASSERT(!strcmp(out, "Bookmarks") && letter == 0,
                   "a label without its '&', its letter's column");
  ctui_wm_web_menus_label("Rea&der && more", out, sizeof out, &letter);
  CTUI_TEST_ASSERT(!strcmp(out, "Reader & more") && letter == 3,
                   "'&&' an '&': '%s' %d", out, letter);
  CTUI_TEST_ASSERT(ctui_wm_web_menu_col(CTUI_WM_WEB_MENU_FILE) == 0 &&
                       ctui_wm_web_menu_width(CTUI_WM_WEB_MENU_FILE) == 6 &&
                       ctui_wm_web_menu_col(CTUI_WM_WEB_MENU_EDIT) == 6 &&
                       ctui_wm_web_menu_at(0) == CTUI_WM_WEB_MENU_FILE &&
                       ctui_wm_web_menu_at(6) == CTUI_WM_WEB_MENU_EDIT &&
                       ctui_wm_web_menu_at(23) == CTUI_WM_WEB_MENU_BOOKMARKS &&
                       ctui_wm_web_menu_at(200) == -1,
                   "the titles from column 0, a column either side");
}

static void test_window(void) {
  const char *tabs[] = {"Kitty", "A & B", "Loading…"};
  CTUI_WM_WEB_STATE st = {.tabs = tabs, .ntabs = 3, .tab = 1};
  CTUI_WM_WEB_MENUBAR menubar;
  ctui_wm_web_menus_init(&menubar);

  int act;
  int arg;
  CTUI_KEYPRESS_EVENT_DATA data = key(CTUI_KEY_CHAR, CTUI_MOD_ALT, 'w');

  CTUI_TEST_ASSERT(ctui_wm_web_menus_key(&menubar, &data, &st, &act, &arg) ==
                           1 &&
                       menubar.open == CTUI_WM_WEB_MENU_WINDOW,
                   "Alt+W opens Window");
  /* New, Close, Next, Previous, ---, the three tabs */
  CTUI_TEST_ASSERT(
      menubar.n == 8 && !(menubar.items[1].flags & CTUI_WM_WEB_ITEM_OFF) &&
          menubar.items[2].act == CTUI_WM_WEB_ACT_NEXT_TAB &&
          menubar.items[2].arg == 1 && menubar.items[3].arg == -1 &&
          (menubar.items[4].flags & CTUI_WM_WEB_ITEM_SEP) &&
          !strcmp(menubar.items[5].label, "&1 Kitty") &&
          !strcmp(menubar.items[6].label, "&2 A && B") &&
          (menubar.items[6].flags & CTUI_WM_WEB_ITEM_CHECKED) &&
          !(menubar.items[5].flags & CTUI_WM_WEB_ITEM_CHECKED),
      "the tabs in order, numbered, the shown one marked (%d)", menubar.n);
  data = key(CTUI_KEY_CHAR, 0, '3');
  CTUI_TEST_ASSERT(ctui_wm_web_menus_key(&menubar, &data, &st, &act, &arg) ==
                           2 &&
                       act == CTUI_WM_WEB_ACT_TAB && arg == 2,
                   "a tab's number shows it");
  ctui_wm_web_menus_open(&menubar, CTUI_WM_WEB_MENU_FILE, &st);
  int newtab = -1;

  for (int i = 0; i < menubar.n; i++) {
    newtab = menubar.items[i].act == CTUI_WM_WEB_ACT_NEW_TAB ? i : newtab;
  }

  CTUI_TEST_ASSERT(newtab >= 0 && !strcmp(menubar.items[newtab].keys, "Ctrl+T"),
                   "File: New Tab, Ctrl+T");
}

static void test_menus(void) {
  const char *pages[] = {"First", "Second", "Here", "Ahead"};
  const CTUI_WM_BOOKMARK marks[] = {{"https://k/", "Kitty", 0},
                                    {"https://a/", "A & B", 0}};
  CTUI_WM_WEB_STATE st = {.back = 2,
                          .fwd = 1,
                          .shown = 1,
                          .reader = 1,
                          .pages = pages,
                          .npages = 4,
                          .here = 2,
                          .bookmarks = marks,
                          .nbookmarks = 2};
  CTUI_WM_WEB_MENUBAR menubar;
  ctui_wm_web_menus_init(&menubar);

  int act;
  int arg;
  CTUI_KEYPRESS_EVENT_DATA data = key(CTUI_KEY_CHAR, 0, 'x');

  CTUI_TEST_ASSERT(ctui_wm_web_menus_key(&menubar, &data, &st, &act, &arg) ==
                           0 &&
                       menubar.open == -1,
                   "closed: a plain key isn't theirs");
  data = key(CTUI_KEY_CHAR, CTUI_MOD_ALT, 'g');
  CTUI_TEST_ASSERT(ctui_wm_web_menus_key(&menubar, &data, &st, &act, &arg) ==
                           1 &&
                       menubar.open == CTUI_WM_WEB_MENU_GO && menubar.sel == 0,
                   "Alt+G opens Go, the cursor on Back");
  /* Back, Forward, Home, ---, Ahead, Here (marked), Second, First */
  CTUI_TEST_ASSERT(
      menubar.n == 8 && (menubar.items[3].flags & CTUI_WM_WEB_ITEM_SEP) &&
          !strcmp(menubar.items[4].label, "&1 Ahead") &&
          menubar.items[4].arg == 1 &&
          !strcmp(menubar.items[5].label, "&2 Here") &&
          (menubar.items[5].flags & CTUI_WM_WEB_ITEM_CHECKED) &&
          menubar.items[5].arg == 0 && menubar.items[7].arg == -2 &&
          menubar.items[7].act == CTUI_WM_WEB_ACT_HISTORY,
      "Go's pages newest first, numbered, the shown one marked, "
      "each a step back or forward (%d)",
      menubar.n);
  data = key(CTUI_KEY_UP, 0, 0);
  ctui_wm_web_menus_key(&menubar, &data, &st, &act, &arg);
  CTUI_TEST_ASSERT(menubar.sel == 7, "Up from the first wraps to the last");
  data = key(CTUI_KEY_CHAR, 0, '4');
  CTUI_TEST_ASSERT(
      ctui_wm_web_menus_key(&menubar, &data, &st, &act, &arg) == 2 &&
          act == CTUI_WM_WEB_ACT_HISTORY && arg == -2 && menubar.open == -1,
      "an item's letter chooses it: two pages back, closed");
  data = key(CTUI_KEY_F10, 0, 0);
  ctui_wm_web_menus_key(&menubar, &data, &st, &act, &arg);
  data = key(CTUI_KEY_LEFT, 0, 0);
  ctui_wm_web_menus_key(&menubar, &data, &st, &act, &arg);
  CTUI_TEST_ASSERT(menubar.open == CTUI_WM_WEB_MENU_HELP,
                   "F10 opens File, Left wraps round to Help");
  data = key(CTUI_KEY_LEFT, 0, 0);
  ctui_wm_web_menus_key(&menubar, &data, &st, &act, &arg);
  CTUI_TEST_ASSERT(
      menubar.open == CTUI_WM_WEB_MENU_WINDOW &&
          (menubar.items[1].flags & CTUI_WM_WEB_ITEM_OFF) && menubar.n == 4,
      "Left: Window, Close Tab greyed with no tabs listed (%d)", menubar.n);
  ctui_wm_web_menus_key(&menubar, &data, &st, &act, &arg);
  ctui_wm_web_menus_key(&menubar, &data, &st, &act, &arg);
  CTUI_TEST_ASSERT(menubar.open == CTUI_WM_WEB_MENU_GO,
                   "Left again: Bookmarks, Go");
  data = key(CTUI_KEY_LEFT, 0, 0);
  ctui_wm_web_menus_key(&menubar, &data, &st, &act, &arg);
  /* View: Reload, Stop (off: nothing loading), ---, Reader (checked),
   * Source, Tree */
  CTUI_TEST_ASSERT(menubar.open == CTUI_WM_WEB_MENU_VIEW &&
                       (menubar.items[1].flags & CTUI_WM_WEB_ITEM_OFF) &&
                       (menubar.items[3].flags & CTUI_WM_WEB_ITEM_CHECKED) &&
                       !(menubar.items[4].flags & CTUI_WM_WEB_ITEM_CHECKED),
                   "View: Stop greyed, Reader Mode checked");
  data = key(CTUI_KEY_DOWN, 0, 0);
  ctui_wm_web_menus_key(&menubar, &data, &st, &act, &arg);
  CTUI_TEST_ASSERT(menubar.sel == 3,
                   "Down skips the greyed item and the line (%d)", menubar.sel);
  data = key(CTUI_KEY_CHAR, 0, 's');
  CTUI_TEST_ASSERT(ctui_wm_web_menus_key(&menubar, &data, &st, &act, &arg) ==
                           2 &&
                       act == CTUI_WM_WEB_ACT_SOURCE,
                   "S: Document Source");
  data = key(CTUI_KEY_CHAR, CTUI_MOD_ALT, 'b');
  ctui_wm_web_menus_key(&menubar, &data, &st, &act, &arg);
  CTUI_TEST_ASSERT(
      menubar.n == 4 && !strcmp(menubar.items[3].label, "&2 A && B") &&
          menubar.items[3].act == CTUI_WM_WEB_ACT_BOOKMARK &&
          menubar.items[3].arg == 1 &&
          ctui_wm_web_menus_cols(menubar.items, menubar.n) >= 2 + 2 + 2 + 12,
      "Bookmarks: Add, a line, each title ('&' doubled)");
  CTUI_TEST_ASSERT(
      ctui_wm_web_menus_item_at(menubar.items, menubar.n, 1) == -1 &&
          ctui_wm_web_menus_item_at(menubar.items, menubar.n, 2) == 2 &&
          ctui_wm_web_menus_item_at(menubar.items, menubar.n, 9) == -1,
      "the item at a row: none on the line or past the end");
  data = key(CTUI_KEY_ESC, 0, 0);
  CTUI_TEST_ASSERT(ctui_wm_web_menus_key(&menubar, &data, &st, &act, &arg) ==
                           1 &&
                       menubar.open == -1,
                   "Esc closes");
  st.shown = 0;
  st.npages = 0;
  ctui_wm_web_menus_open(&menubar, CTUI_WM_WEB_MENU_EDIT, &st);
  CTUI_TEST_ASSERT(menubar.n == 8 && menubar.sel == 6 &&
                       menubar.items[2].act == CTUI_WM_WEB_ACT_COOKIES &&
                       (menubar.items[2].flags & CTUI_WM_WEB_ITEM_OFF) &&
                       menubar.items[3].act == CTUI_WM_WEB_ACT_LOGINS &&
                       (menubar.items[3].flags & CTUI_WM_WEB_ITEM_OFF) &&
                       menubar.items[4].act == CTUI_WM_WEB_ACT_TRUST &&
                       (menubar.items[4].flags & CTUI_WM_WEB_ITEM_OFF) &&
                       menubar.items[6].act == CTUI_WM_WEB_ACT_SITES &&
                       !(menubar.items[6].flags & CTUI_WM_WEB_ITEM_OFF) &&
                       menubar.items[7].act == CTUI_WM_WEB_ACT_EDIT_STYLE &&
                       (menubar.items[7].flags & CTUI_WM_WEB_ITEM_OFF),
                   "nothing shown: Edit's Copy, Cookies, Fill Saved Login and "
                   "Filters Off and Style for This Site greyed, the cursor on "
                   "Sites... (still there)");
  st.styles = 1;
  ctui_wm_web_menus_open(&menubar, CTUI_WM_WEB_MENU_VIEW, &st);
  int at = -1;

  for (int i = 0; i < menubar.n; i++) {
    at = menubar.items[i].act == CTUI_WM_WEB_ACT_STYLES ? i : at;
  }

  CTUI_TEST_ASSERT(at >= 0 &&
                       (menubar.items[at].flags & CTUI_WM_WEB_ITEM_CHECKED) &&
                       !(menubar.items[at].flags & CTUI_WM_WEB_ITEM_OFF),
                   "View's Your Styles: checked while on, there with nothing "
                   "shown");
  st.styles = 0;
  st.logins = 2;
  ctui_wm_web_menus_open(&menubar, CTUI_WM_WEB_MENU_EDIT, &st);
  CTUI_TEST_ASSERT(!(menubar.items[3].flags & CTUI_WM_WEB_ITEM_OFF),
                   "a login form with saved logins: Fill Saved Login");
  st.logins = 0;
  ctui_wm_web_menus_open(&menubar, CTUI_WM_WEB_MENU_EDIT, &st);
  data = key(CTUI_KEY_ENTER, 0, 0);
  CTUI_TEST_ASSERT(ctui_wm_web_menus_key(&menubar, &data, &st, &act, &arg) ==
                           2 &&
                       act == CTUI_WM_WEB_ACT_SITES,
                   "Enter: the one item on, Sites...");
}

static void test_bookmarks(void) {
  const char *firefox_html =
      "<!DOCTYPE NETSCAPE-Bookmark-file-1>\n<TITLE>Bookmarks</TITLE>\n"
      "<DL><p>\n<DT><H3 ADD_DATE=\"1\">Toolbar</H3>\n<DL><p>\n"
      "<DT><A HREF=\"https://kitty.org/\" ADD_DATE=\"2\" ICON=\"data:x\">"
      "kitty\n  terminal</A>\n</DL><p>\n"
      "<DT><a href='https://a.test/?x=1&amp;y=2'>A &amp; B</a>\n"
      "<DT><A ICON=x HREF=https://bare.test/>bare</A>\n"
      "<DT><A>no href</A>\n</DL>\n";
  CTUI_WM_BOOKMARKS bookmarks = {0};
  int count =
      ctui_wm_bookmarks_parse(&bookmarks, firefox_html, strlen(firefox_html));
  CTUI_TEST_ASSERT(
      count == 4 && !bookmarks.b[0].url &&
          !strcmp(bookmarks.b[0].title, "Toolbar") && !bookmarks.b[0].depth &&
          !strcmp(bookmarks.b[1].url, "https://kitty.org/") &&
          !strcmp(bookmarks.b[1].title, "kitty terminal") &&
          bookmarks.b[1].depth == 1 &&
          !strcmp(bookmarks.b[2].url, "https://a.test/?x=1&y=2") &&
          !strcmp(bookmarks.b[2].title, "A & B") && !bookmarks.b[2].depth &&
          !strcmp(bookmarks.b[3].url, "https://bare.test/"),
      "a Firefox export: its folders and links in order, a "
      "folder's one deeper, entities decoded, blanks collapsed "
      "(%d)",
      count);
  size_t len;
  char *again = ctui_wm_bookmarks_format(&bookmarks, &len);
  CTUI_WM_BOOKMARKS back = {0};

  ctui_wm_bookmarks_parse(&back, again ? again : "", again ? len : 0);
  CTUI_TEST_ASSERT(back.n == 4 && !back.b[0].url && back.b[1].depth == 1 &&
                       !back.b[2].depth && again &&
                       strstr(again, "<DT><H3>Toolbar</H3>"),
                   "written back with the folder (a <DL> of its own) and "
                   "read again the same");
  free(again);
  ctui_wm_bookmarks_free(&back);
  /* found by fuzzing: blanks in a URL (written back, they'd be another),
   * one that is only blanks */
  const char *odd = "<A HREF=\"https://x/\n\ta b \">t\x01it\nle</A>"
                    "<A HREF=\" \n\">gone</A>";

  count = ctui_wm_bookmarks_parse(&bookmarks, odd, strlen(odd));
  CTUI_TEST_ASSERT(count == 1 && !strcmp(bookmarks.b[0].url, "https://x/ab") &&
                       !strcmp(bookmarks.b[0].title, "t it le"),
                   "a URL's blanks dropped, a title's control characters "
                   "blanks; one of only blanks left out (%d '%s')",
                   count, count ? bookmarks.b[0].url : "");
  ctui_wm_bookmarks_free(&bookmarks);
  char dir[] = "/tmp/ctui-bm-XXXXXX";

  if (!mkdtemp(dir)) {
    CTUI_TEST_ASSERT(0, "a scratch dir");
    return;
  }

  char path[128];
  snprintf(path, sizeof path, "%s/sub/bookmarks.html", dir);
  ctui_wm_bookmarks_load(&bookmarks, path);
  CTUI_TEST_ASSERT(
      bookmarks.n == 0 &&
          ctui_wm_bookmarks_add(&bookmarks, "https://x.test/?a<b",
                                "X \"quoted\"") == 1 &&
          ctui_wm_bookmarks_add(&bookmarks, "https://y.test/", "") == 1 &&
          ctui_wm_bookmarks_add(&bookmarks, "https://x.test/?a<b", "z") == 0 &&
          bookmarks.n == 2,
      "added, the folder made; one already there isn't");
  ctui_wm_bookmarks_free(&bookmarks);
  ctui_wm_bookmarks_load(&bookmarks, path);
  CTUI_TEST_ASSERT(bookmarks.n == 2 &&
                       !strcmp(bookmarks.b[0].url, "https://x.test/?a<b") &&
                       !strcmp(bookmarks.b[0].title, "X \"quoted\"") &&
                       !strcmp(bookmarks.b[1].title, "https://y.test/"),
                   "read back from the file written (%d)", bookmarks.n);
  ctui_wm_bookmarks_free(&bookmarks);
  unlink(path);
  snprintf(path, sizeof path, "%s/sub", dir);
  rmdir(path);
  rmdir(dir);
}

/* a page's own menu: its labels as they are, Enter its item, Left / Right
 * close it */
static void test_page_menu(void) {
  CTUI_WM_WEB_MENUBAR menubar;
  ctui_wm_web_menus_init(&menubar);

  const char *labels[] = {"Weekly & more", NULL, "Archives"};
  ctui_wm_web_menus_open_page(&menubar, labels, 3);
  char out[64];
  int letter;
  ctui_wm_web_menus_label(menubar.items[0].label, out, sizeof out, &letter);
  CTUI_TEST_ASSERT(menubar.open == CTUI_WM_WEB_MENU_PAGE && menubar.n == 3 &&
                       menubar.sel == 0 && !strcmp(out, "Weekly & more") &&
                       letter == -1 &&
                       (menubar.items[1].flags & CTUI_WM_WEB_ITEM_SEP),
                   "open: '&' kept, no letter, a line ('%s')", out);
  CTUI_WM_WEB_STATE st = {0};
  int act;
  int arg;
  CTUI_KEYPRESS_EVENT_DATA data = key(CTUI_KEY_DOWN, 0, 0);

  ctui_wm_web_menus_key(&menubar, &data, &st, &act, &arg);
  data = key(CTUI_KEY_ENTER, 0, 0);
  int rc = ctui_wm_web_menus_key(&menubar, &data, &st, &act, &arg);

  CTUI_TEST_ASSERT(rc == 2 && act == CTUI_WM_WEB_ACT_PAGE_ITEM && arg == 2 &&
                       menubar.open < 0,
                   "Down skips the line, Enter chooses item 2");
  ctui_wm_web_menus_open_page(&menubar, labels, 3);
  data = key(CTUI_KEY_RIGHT, 0, 0);
  ctui_wm_web_menus_key(&menubar, &data, &st, &act, &arg);
  CTUI_TEST_ASSERT(menubar.open < 0, "Right closes it (no menu beside it)");
  const char *lone[] = {"x"};

  ctui_wm_web_menus_open_page(&menubar, lone, 0);
  CTUI_TEST_ASSERT(menubar.open < 0, "no items: nothing opens");
}

/* a right click's menu: a link's (open it here or in a tab, copy, bookmark;
 * chosen by its letter), else the page's (back greyed with nothing before,
 * its source checked); Left closes it as a page's menu */
static void test_context(void) {
  CTUI_WM_WEB_MENUBAR menubar;
  ctui_wm_web_menus_init(&menubar);

  CTUI_WM_WEB_STATE st = {.shown = 1, .fwd = 1, .source = 1};
  ctui_wm_web_menus_open_context(&menubar, 1, &st);
  CTUI_TEST_ASSERT(menubar.open == CTUI_WM_WEB_MENU_PAGE && menubar.n == 6 &&
                       menubar.sel == 0 &&
                       menubar.items[0].act == CTUI_WM_WEB_ACT_LINK_OPEN &&
                       menubar.items[4].act == CTUI_WM_WEB_ACT_COPY &&
                       menubar.items[5].act == CTUI_WM_WEB_ACT_LINK_BOOKMARK,
                   "a link's menu (%d items)", menubar.n);
  int act;
  int arg;
  CTUI_KEYPRESS_EVENT_DATA data = key(CTUI_KEY_CHAR, 0, 'k');
  int rc = ctui_wm_web_menus_key(&menubar, &data, &st, &act, &arg);

  CTUI_TEST_ASSERT(rc == 2 && act == CTUI_WM_WEB_ACT_LINK_TAB && arg == 0 &&
                       menubar.open < 0,
                   "k: in a background tab");
  ctui_wm_web_menus_open_context(&menubar, 1, &st);
  data = key(CTUI_KEY_CHAR, 0, 't');
  rc = ctui_wm_web_menus_key(&menubar, &data, &st, &act, &arg);
  CTUI_TEST_ASSERT(rc == 2 && act == CTUI_WM_WEB_ACT_LINK_TAB && arg == 1,
                   "t: in a new tab, shown");
  ctui_wm_web_menus_open_context(&menubar, 0, &st);
  CTUI_TEST_ASSERT(
      menubar.n == 5 && menubar.items[0].act == CTUI_WM_WEB_ACT_BACK &&
          (menubar.items[0].flags & CTUI_WM_WEB_ITEM_OFF) && menubar.sel == 1 &&
          (menubar.items[4].flags & CTUI_WM_WEB_ITEM_CHECKED),
      "the page's: back greyed, the cursor on forward, the "
      "source checked");
  data = key(CTUI_KEY_LEFT, 0, 0);
  ctui_wm_web_menus_key(&menubar, &data, &st, &act, &arg);
  CTUI_TEST_ASSERT(menubar.open < 0, "Left closes it");
}

/* Bookmarks' folders cascaded: Right / Enter / a letter on one opens
 * its submenu beside it (the keys go there), a folder in it one more,
 * Left or Esc closes one level; an empty one says so */
static void test_folders(void) {
  const CTUI_WM_BOOKMARK marks[] = {
      {NULL, "Toolbar", 0},   {"https://k/", "kitty", 1},
      {NULL, "Deeper", 1},    {"https://d/", "deep", 2},
      {"https://t/", "t", 1}, {"https://a/", "after", 0},
      {NULL, "Empty", 0}};
  CTUI_WM_WEB_STATE st = {.shown = 1, .bookmarks = marks, .nbookmarks = 7};
  CTUI_WM_WEB_MENUBAR menubar;
  ctui_wm_web_menus_init(&menubar);
  ctui_wm_web_menus_open(&menubar, CTUI_WM_WEB_MENU_BOOKMARKS, &st);
  CTUI_TEST_ASSERT(menubar.n == 5 &&
                       strstr(menubar.items[2].label, "Toolbar") &&
                       !strcmp(menubar.items[2].keys, "\xe2\x96\xb8") &&
                       menubar.items[2].act == CTUI_WM_WEB_ACT_FOLDER &&
                       menubar.items[3].act == CTUI_WM_WEB_ACT_BOOKMARK &&
                       menubar.items[3].arg == 5 && menubar.nsub == 0,
                   "the top: Add, a line, the folder (▸ at its right), the "
                   "link, the empty folder (%d items)",
                   menubar.n);
  int act;
  int arg;
  CTUI_KEYPRESS_EVENT_DATA data = key(CTUI_KEY_DOWN, 0, 0);

  ctui_wm_web_menus_key(&menubar, &data, &st, &act, &arg);
  data = key(CTUI_KEY_RIGHT, 0, 0);
  ctui_wm_web_menus_key(&menubar, &data, &st, &act, &arg);
  const CTUI_WM_WEB_SUBMENU *submenu = &menubar.sub[0];

  CTUI_TEST_ASSERT(
      menubar.nsub == 1 && submenu->folder == 0 && submenu->row == 2 &&
          submenu->n == 3 && submenu->items[0].arg == 1 &&
          submenu->items[1].arg == 2 && submenu->items[2].arg == 4 &&
          submenu->sel == 0 && menubar.n == 5 && menubar.sel == 2,
      "Right on it: its submenu beside its row (kitty, Deeper, "
      "t), the cursor in it, the drop-down as it was (%d items)",
      submenu->n);
  data = key(CTUI_KEY_DOWN, 0, 0);
  ctui_wm_web_menus_key(&menubar, &data, &st, &act, &arg);
  data = key(CTUI_KEY_ENTER, 0, 0);
  int rc = ctui_wm_web_menus_key(&menubar, &data, &st, &act, &arg);

  CTUI_TEST_ASSERT(rc == 1 && menubar.nsub == 2 && menubar.sub[1].folder == 2 &&
                       menubar.sub[1].row == 1 && menubar.sub[1].n == 1 &&
                       menubar.sub[1].items[0].arg == 3,
                   "Enter on Deeper: a third level (deep)");
  rc = ctui_wm_web_menus_key(&menubar, &data, &st, &act, &arg);
  CTUI_TEST_ASSERT(rc == 2 && act == CTUI_WM_WEB_ACT_BOOKMARK && arg == 3 &&
                       menubar.open < 0 && menubar.nsub == 0,
                   "Enter on deep: chosen, every menu closed");
  ctui_wm_web_menus_open(&menubar, CTUI_WM_WEB_MENU_BOOKMARKS, &st);
  ctui_wm_web_menus_sub(&menubar, 0, 2, 0, &st);
  ctui_wm_web_menus_sub(&menubar, 1, 1, 2, &st);
  data = key(CTUI_KEY_LEFT, 0, 0);
  ctui_wm_web_menus_key(&menubar, &data, &st, &act, &arg);
  CTUI_TEST_ASSERT(menubar.nsub == 1, "Left: one level closed (%d)",
                   menubar.nsub);
  data = key(CTUI_KEY_ESC, 0, 0);
  ctui_wm_web_menus_key(&menubar, &data, &st, &act, &arg);
  CTUI_TEST_ASSERT(menubar.nsub == 0 &&
                       menubar.open == CTUI_WM_WEB_MENU_BOOKMARKS,
                   "Esc: the next, the drop-down still open");
  data = key(CTUI_KEY_LEFT, 0, 0);
  ctui_wm_web_menus_key(&menubar, &data, &st, &act, &arg);
  CTUI_TEST_ASSERT(menubar.open == CTUI_WM_WEB_MENU_GO,
                   "at the drop-down Left goes to the menu before");
  ctui_wm_web_menus_open(&menubar, CTUI_WM_WEB_MENU_BOOKMARKS, &st);
  CTUI_TEST_ASSERT(ctui_wm_web_menus_sub(&menubar, 0, 4, 6, &st) == 0 &&
                       menubar.sub[0].n == 1 &&
                       (menubar.sub[0].items[0].flags & CTUI_WM_WEB_ITEM_OFF) &&
                       menubar.sub[0].sel == -1,
                   "an empty folder: (Empty), greyed, no cursor");
  CTUI_TEST_ASSERT(ctui_wm_web_menus_sub(&menubar, 0, 3, 5, &st) == -1 &&
                       ctui_wm_web_menus_sub(&menubar, 3, 0, 0, &st) == -1,
                   "a link, a level not open: no submenu");
  int count;
  int *sel;
  CTUI_TEST_ASSERT(ctui_wm_web_menus_level(&menubar, 1, &count, &sel) ==
                           menubar.sub[0].items &&
                       count == 1 &&
                       !ctui_wm_web_menus_level(&menubar, 2, &count, &sel),
                   "the levels: the drop-down, then each submenu open");
}

int main(void) {
  test_folders();
  test_page_menu();
  test_context();
  ctui_log_init(E_ALL);
  test_bar();
  test_menus();
  test_window();
  test_bookmarks();

  return ctui_test_summary();
}
