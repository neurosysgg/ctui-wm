/* snprintf's truncation is how items are cut to fit */
#include "menus.h"

#include <stdio.h>
#include <string.h>

static const char *const TITLES[CTUI_WM_WEB_MENUS] = {
    "&File", "&Edit", "&View", "&Go", "&Bookmarks", "&Window", "&Help"};

/* Go's and Bookmarks' lists at most */
#define LIST_MAX 24

const char *ctui_wm_web_menu_title(int menu) {
  return menu >= 0 && menu < CTUI_WM_WEB_MENUS ? TITLES[menu] : "";
}

void ctui_wm_web_menus_label(const char *label, char *out, size_t cap,
                             int *letter) {
  size_t slot = 0;
  int col = 0;

  *letter = -1;
  for (const char *text = label; *text && slot + 1 < cap; text++) {
    if (*text == '&' && text[1] && text[1] != '&' && *letter < 0) {
      *letter = col;
      continue;
    }

    if (*text == '&' && text[1] == '&') {
      text++;
    }

    out[slot++] = *text;
    /* a column per character but UTF-8's continuation bytes */
    col += ((unsigned char)*text & 0xc0) != 0x80;
  }

  out[slot] = '\0';
}

/* a label's columns without its '&'s */
static int label_cols(const char *label) {
  char buf[256];
  int letter;
  ctui_wm_web_menus_label(label, buf, sizeof buf, &letter);

  int count = 0;
  for (const char *text = buf; *text; text++) {
    count += ((unsigned char)*text & 0xc0) != 0x80;
  }

  return count;
}

int ctui_wm_web_menu_width(int menu) {
  return label_cols(ctui_wm_web_menu_title(menu)) + 2;
}

int ctui_wm_web_menu_col(int menu) {
  int col = 0;
  for (int menu_at = 0; menu_at < menu && menu_at < CTUI_WM_WEB_MENUS;
       menu_at++) {
    col += ctui_wm_web_menu_width(menu_at);
  }

  return col;
}

int ctui_wm_web_menu_at(int col) {
  for (int menu_at = 0; menu_at < CTUI_WM_WEB_MENUS; menu_at++) {
    int col_at = ctui_wm_web_menu_col(menu_at);
    if (col >= col_at && col < col_at + ctui_wm_web_menu_width(menu_at)) {
      return menu_at;
    }
  }

  return -1;
}

void ctui_wm_web_menus_init(CTUI_WM_WEB_MENUBAR *menubar) {
  memset(menubar, 0, sizeof *menubar);
  menubar->open = menubar->sel = -1;
}

void ctui_wm_web_menus_close(CTUI_WM_WEB_MENUBAR *menubar) {
  menubar->open = menubar->sel = -1;
  menubar->n = menubar->nsub = 0;
}

/* an item onto a list of them (items, *count) */
static void add(CTUI_WM_WEB_ITEM *items, int *count, const char *label,
                const char *keys, int act, int arg, int flags) {
  if (*count == CTUI_WM_WEB_ITEMS) {
    return;
  }

  CTUI_WM_WEB_ITEM *web_item = &items[(*count)++];
  snprintf(web_item->label, sizeof web_item->label, "%s", label ? label : "");
  snprintf(web_item->keys, sizeof web_item->keys, "%s", keys ? keys : "");
  web_item->act = act;
  web_item->arg = arg;
  web_item->flags = flags;
}

static void item(CTUI_WM_WEB_MENUBAR *menubar, const char *label,
                 const char *keys, int act, int arg, int flags) {
  add(menubar->items, &menubar->n, label, keys, act, arg, flags);
}

static void sep(CTUI_WM_WEB_MENUBAR *menubar) {
  item(menubar, "", "", CTUI_WM_WEB_ACT_NONE, 0, CTUI_WM_WEB_ITEM_SEP);
}

/* a page's or a bookmark's title as an item's label: '&' doubled, its
 * number's digit its letter (1-9), cut to a menu's width */
static void listed(char *out, size_t cap, int count, const char *title) {
  char title_text[80];
  size_t slot = 0;

  for (const char *text = title ? title : "";
       *text && slot + 2 < sizeof title_text; text++) {
    if (*text == '&') {
      title_text[slot++] = '&';
    }

    title_text[slot++] = *text;
  }

  title_text[slot] = '\0';
  if (slot > 60) {
    /* cut at a character's start, an ellipsis after */
    size_t cut_at = 60;
    while (cut_at > 0 && ((unsigned char)title_text[cut_at] & 0xc0) == 0x80) {
      cut_at--;
    }

    snprintf(title_text + cut_at, sizeof title_text - cut_at, "\xe2\x80\xa6");
  }

  if (count >= 1 && count <= 9) {
    snprintf(out, cap, "&%d %s", count, title_text);
  }

  else {
    snprintf(out, cap, "  %s", title_text);
  }
}

/* folder's links and folders (-1: the top's) onto items: a folder's
 * item opens its submenu (a "▸" at its right); an empty one says so */
static void folder_list(CTUI_WM_WEB_ITEM *items, int *count, int folder,
                        const CTUI_WM_WEB_STATE *st) {
  int depth = folder >= 0 ? st->bookmarks[folder].depth + 1 : 0;
  int shown = 0;

  for (int i = folder + 1; i < st->nbookmarks && shown < LIST_MAX; i++) {
    const CTUI_WM_BOOKMARK *bookmark = &st->bookmarks[i];
    if (bookmark->depth < depth) {
      break; /* the folder's end */
    }

    if (bookmark->depth > depth) {
      continue; /* inside a folder in it */
    }

    char label[160];
    listed(label, sizeof label, ++shown, bookmark->title);
    add(items, count, label, bookmark->url ? "" : "\xe2\x96\xb8",
        bookmark->url ? CTUI_WM_WEB_ACT_BOOKMARK : CTUI_WM_WEB_ACT_FOLDER, i,
        0);
  }

  if (!shown && folder >= 0) {
    add(items, count, "(Empty)", "", CTUI_WM_WEB_ACT_NONE, 0,
        CTUI_WM_WEB_ITEM_OFF);
  }
}

/* Bookmarks' own list: the top's links and folders, after a line */
static void bookmarks(CTUI_WM_WEB_MENUBAR *menubar,
                      const CTUI_WM_WEB_STATE *st) {
  if (st->nbookmarks > 0) {
    sep(menubar);
  }

  folder_list(menubar->items, &menubar->n, -1, st);
}

static void make(CTUI_WM_WEB_MENUBAR *menubar, int menu,
                 const CTUI_WM_WEB_STATE *st) {
  const int off = CTUI_WM_WEB_ITEM_OFF;
  const int chk = CTUI_WM_WEB_ITEM_CHECK;

  menubar->n = 0;
  switch (menu) {
  case CTUI_WM_WEB_MENU_FILE:
    item(menubar, "&Open Location...", "Ctrl+L", CTUI_WM_WEB_ACT_OPEN, 0, 0);
    item(menubar, "Open &File...", "Ctrl+O", CTUI_WM_WEB_ACT_OPEN_FILE, 0, 0);
    item(menubar, "Open in &Browser", "o", CTUI_WM_WEB_ACT_OUTSIDE, 0,
         st->shown ? 0 : off);
    sep(menubar);
    item(menubar, "New &Tab", "Ctrl+T", CTUI_WM_WEB_ACT_NEW_TAB, 0, 0);
    item(menubar, "&Close Tab", "Ctrl+W", CTUI_WM_WEB_ACT_CLOSE_TAB, 0,
         st->ntabs > 1 ? 0 : off);
    sep(menubar);
    item(menubar, "&Quit", "q", CTUI_WM_WEB_ACT_QUIT, 0, 0);
    break;
  case CTUI_WM_WEB_MENU_EDIT:
    item(menubar, "&Copy Address", "y", CTUI_WM_WEB_ACT_COPY, 0,
         st->shown ? 0 : off);
    sep(menubar);
    item(menubar, "Coo&kies for This Site...", "K", CTUI_WM_WEB_ACT_COOKIES, 0,
         st->shown ? 0 : off);
    item(menubar, "Fill Saved &Login", "p", CTUI_WM_WEB_ACT_LOGINS, 0,
         st->logins ? 0 : off);
    item(menubar, "&Filters Off for This Site", "F", CTUI_WM_WEB_ACT_TRUST, 0,
         chk | (st->trusted ? CTUI_WM_WEB_ITEM_CHECKED : 0) |
             (st->shown ? 0 : off));
    sep(menubar);
    item(menubar, "&Sites...", "S", CTUI_WM_WEB_ACT_SITES, 0, 0);
    item(menubar, "St&yle for This Site...", "U", CTUI_WM_WEB_ACT_EDIT_STYLE, 0,
         st->shown ? 0 : off);
    break;
  case CTUI_WM_WEB_MENU_VIEW:
    item(menubar, "&Reload", "Ctrl+R", CTUI_WM_WEB_ACT_RELOAD, 0,
         st->shown ? 0 : off);
    item(menubar, "&Stop Loading", "Esc", CTUI_WM_WEB_ACT_STOP, 0,
         st->loading ? 0 : off);
    sep(menubar);
    item(menubar, "Rea&der Mode", "r", CTUI_WM_WEB_ACT_READER, 0,
         chk | (st->reader ? CTUI_WM_WEB_ITEM_CHECKED : 0) |
             (st->source ? off : 0));
    item(menubar, "Document &Source", "", CTUI_WM_WEB_ACT_SOURCE, 0,
         chk | (st->source ? CTUI_WM_WEB_ITEM_CHECKED : 0) |
             (st->shown ? 0 : off));
    item(menubar, "Dev &Console", "F12", CTUI_WM_WEB_ACT_TREE, 0,
         chk | (st->tree ? CTUI_WM_WEB_ITEM_CHECKED : 0) |
             (st->shown ? 0 : off));
    item(menubar, "Your St&yles", "u", CTUI_WM_WEB_ACT_STYLES, 0,
         chk | (st->styles ? CTUI_WM_WEB_ITEM_CHECKED : 0));
    break;
  case CTUI_WM_WEB_MENU_GO: {
    item(menubar, "&Back", "Alt+Left", CTUI_WM_WEB_ACT_BACK, 0,
         st->back ? 0 : off);
    item(menubar, "&Forward", "Alt+Right", CTUI_WM_WEB_ACT_FORWARD, 0,
         st->fwd ? 0 : off);
    item(menubar, "&Home", "", CTUI_WM_WEB_ACT_HOME, 0, 0);

    if (st->npages > 0) {
      sep(menubar);
    }

    /* the newest first, numbered from the top, as Netscape's */
    int shown = 0;
    for (int i = st->npages - 1; i >= 0 && shown < LIST_MAX; i--, shown++) {
      char label[160];
      listed(label, sizeof label, shown + 1, st->pages[i]);
      item(menubar, label, "", CTUI_WM_WEB_ACT_HISTORY, i - st->here,
           chk | (i == st->here ? CTUI_WM_WEB_ITEM_CHECKED : 0));
    }

    break;
  }

  case CTUI_WM_WEB_MENU_BOOKMARKS:
    item(menubar, "&Add Bookmark", "Ctrl+D", CTUI_WM_WEB_ACT_ADD_BOOKMARK, 0,
         st->shown ? 0 : off);
    bookmarks(menubar, st);
    break;
  case CTUI_WM_WEB_MENU_WINDOW: {
    int more = st->ntabs > 1 ? 0 : off;
    item(menubar, "&New Tab", "Ctrl+T", CTUI_WM_WEB_ACT_NEW_TAB, 0, 0);
    item(menubar, "&Close Tab", "Ctrl+W", CTUI_WM_WEB_ACT_CLOSE_TAB, 0, more);
    item(menubar, "Ne&xt Tab", "Ctrl+PgDn", CTUI_WM_WEB_ACT_NEXT_TAB, 1, more);
    item(menubar, "&Previous Tab", "Ctrl+PgUp", CTUI_WM_WEB_ACT_NEXT_TAB, -1,
         more);

    if (st->ntabs > 0) {
      sep(menubar);
    }

    /* the tabs in their order, numbered (Alt+1..9 too), the shown one's dot */
    for (int i = 0; i < st->ntabs && i < LIST_MAX; i++) {
      char label[160];
      listed(label, sizeof label, i + 1, st->tabs[i]);
      item(menubar, label, "", CTUI_WM_WEB_ACT_TAB, i,
           chk | (i == st->tab ? CTUI_WM_WEB_ITEM_CHECKED : 0));
    }

    break;
  }

  case CTUI_WM_WEB_MENU_HELP:
    item(menubar, "&Keys", "", CTUI_WM_WEB_ACT_KEYS, 0, 0);
    item(menubar, "&About ctui-web", "", CTUI_WM_WEB_ACT_ABOUT, 0, 0);
    break;
  default:
    break;
  }
}

static int choosable(const CTUI_WM_WEB_ITEM *web_item) {
  return !(web_item->flags & (CTUI_WM_WEB_ITEM_SEP | CTUI_WM_WEB_ITEM_OFF));
}

/* the cursor (*sel) on `count` items moved to the next choosable one dir from
 * it (wrapping), -1 when there's none */
static void move_in(const CTUI_WM_WEB_ITEM *items, int count, int *sel,
                    int dir) {
  for (int k = 1; k <= count; k++) {
    int i =
        ((*sel < 0 ? (dir > 0 ? -1 : 0) : *sel) + dir * k + count * 2) % count;
    if (choosable(&items[i])) {
      *sel = i;
      return;
    }
  }

  *sel = -1;
}

static void move(CTUI_WM_WEB_MENUBAR *menubar, int dir) {
  move_in(menubar->items, menubar->n, &menubar->sel, dir);
}

void ctui_wm_web_menus_open(CTUI_WM_WEB_MENUBAR *menubar, int menu,
                            const CTUI_WM_WEB_STATE *st) {
  if (menu < 0 || menu >= CTUI_WM_WEB_MENUS) {
    ctui_wm_web_menus_close(menubar);
    return;
  }

  menubar->open = menu;
  menubar->nsub = 0;
  make(menubar, menu, st);
  menubar->sel = -1;
  move(menubar, 1);
}

void ctui_wm_web_menus_open_page(CTUI_WM_WEB_MENUBAR *menubar,
                                 const char *const *labels, int count) {
  menubar->n = 0;
  for (int i = 0; i < count && menubar->n < CTUI_WM_WEB_ITEMS; i++) {
    CTUI_WM_WEB_ITEM *web_item = &menubar->items[menubar->n++];
    *web_item = (CTUI_WM_WEB_ITEM){.act = CTUI_WM_WEB_ACT_PAGE_ITEM, .arg = i};

    if (!labels[i]) {
      web_item->flags = CTUI_WM_WEB_ITEM_SEP;
      continue;
    }

    /* its '&'s doubled: no letter marked (cut at 60 characters) */
    size_t slot = 0;
    int cols = 0;

    for (const char *c = labels[i]; *c; c++) {
      int lead = ((unsigned char)*c & 0xc0) != 0x80;
      if (lead && (cols == 60 || slot + 8 >= sizeof web_item->label)) {
        memcpy(web_item->label + slot, "\xe2\x80\xa6", 3); /* … */
        slot += 3;
        break;
      }

      cols += lead;
      if (*c == '&') {
        web_item->label[slot++] = '&';
      }

      web_item->label[slot++] = *c;
    }

    web_item->label[slot] = '\0';
  }

  menubar->open = menubar->n ? CTUI_WM_WEB_MENU_PAGE : -1;
  menubar->nsub = 0;
  menubar->sel = -1;
  move(menubar, 1);
}

void ctui_wm_web_menus_open_context(CTUI_WM_WEB_MENUBAR *menubar, int link,
                                    const CTUI_WM_WEB_STATE *st) {
  const int off = CTUI_WM_WEB_ITEM_OFF;
  const int chk = CTUI_WM_WEB_ITEM_CHECK;

  menubar->n = 0;
  if (link) {
    /* Netscape 3's link menu, its new window a tab */
    item(menubar, "&Open Link", "Enter", CTUI_WM_WEB_ACT_LINK_OPEN, 0, 0);
    item(menubar, "Open in New &Tab", "", CTUI_WM_WEB_ACT_LINK_TAB, 1, 0);
    item(menubar, "Open in Bac&kground Tab", "Ctrl+click",
         CTUI_WM_WEB_ACT_LINK_TAB, 0, 0);
    sep(menubar);
    item(menubar, "&Copy Link Address", "y", CTUI_WM_WEB_ACT_COPY, 0, 0);
    item(menubar, "Book&mark This Link", "", CTUI_WM_WEB_ACT_LINK_BOOKMARK, 0,
         0);
  }

  else {
    item(menubar, "&Back", "Alt+Left", CTUI_WM_WEB_ACT_BACK, 0,
         st->back ? 0 : off);
    item(menubar, "&Forward", "Alt+Right", CTUI_WM_WEB_ACT_FORWARD, 0,
         st->fwd ? 0 : off);
    item(menubar, "&Reload", "Ctrl+R", CTUI_WM_WEB_ACT_RELOAD, 0,
         st->shown ? 0 : off);
    sep(menubar);
    item(menubar, "View &Source", "", CTUI_WM_WEB_ACT_SOURCE, 0,
         chk | (st->source ? CTUI_WM_WEB_ITEM_CHECKED : 0) |
             (st->shown ? 0 : off));
  }

  menubar->open = CTUI_WM_WEB_MENU_PAGE;
  menubar->nsub = 0;
  menubar->sel = -1;
  move(menubar, 1);
}

CTUI_WM_WEB_ITEM *ctui_wm_web_menus_level(CTUI_WM_WEB_MENUBAR *menubar,
                                          int level, int *count, int **sel) {
  if (menubar->open < 0 || level < 0 || level > menubar->nsub) {
    return NULL;
  }

  if (level == 0) {
    *count = menubar->n;
    *sel = &menubar->sel;
    return menubar->items;
  }

  CTUI_WM_WEB_SUBMENU *submenu = &menubar->sub[level - 1];
  *count = submenu->n;
  *sel = &submenu->sel;

  return submenu->items;
}

void ctui_wm_web_menus_sub_close(CTUI_WM_WEB_MENUBAR *menubar, int level) {
  menubar->nsub = level < 0 ? 0 : level < menubar->nsub ? level : menubar->nsub;
}

int ctui_wm_web_menus_sub(CTUI_WM_WEB_MENUBAR *menubar, int level, int row,
                          int folder, const CTUI_WM_WEB_STATE *st) {
  if (menubar->open < 0 || level < 0 || level > menubar->nsub ||
      level >= CTUI_WM_WEB_SUBMENUS || folder < 0 || folder >= st->nbookmarks ||
      st->bookmarks[folder].url) {
    return -1;
  }

  CTUI_WM_WEB_SUBMENU *submenu = &menubar->sub[level];
  menubar->nsub = level + 1;
  submenu->folder = folder;
  submenu->row = row;
  submenu->n = 0;
  folder_list(submenu->items, &submenu->n, folder, st);
  submenu->sel = -1;
  move_in(submenu->items, submenu->n, &submenu->sel, 1);

  return 0;
}

/* a key's character, lower case, 0 for none */
static int letter_of(const CTUI_KEYPRESS_EVENT_DATA *keypress) {
  if (keypress->type != CTUI_KEY_CHAR || keypress->ch >= 0x80 ||
      (keypress->mods & CTUI_MOD_CTRL)) {
    return 0;
  }

  int byte = (int)keypress->ch;
  return byte >= 'A' && byte <= 'Z' ? byte + 32 : byte;
}

/* the letter '&' marks in label, lower case, 0 none */
static int mnemonic(const char *label) {
  for (const char *text = label; *text; text++) {
    if (*text == '&' && text[1] == '&') {
      text++;
    }

    else if (*text == '&' && text[1]) {
      int ch = (unsigned char)text[1];
      return ch >= 'A' && ch <= 'Z' ? ch + 32 : ch;
    }
  }

  return 0;
}

/* item i of the menu with the keys (level menubar->nsub) chosen: a folder
 * opens its submenu (taken: 1); else the item's act (2, the menus
 * closed), 1 if it can't be chosen */
static int choose(CTUI_WM_WEB_MENUBAR *menubar, int i, int *act, int *arg,
                  const CTUI_WM_WEB_STATE *st) {
  int count = 0;
  int *sel = NULL;
  int level = menubar->nsub;
  CTUI_WM_WEB_ITEM *items =
      ctui_wm_web_menus_level(menubar, level, &count, &sel);

  if (!items || !sel || i < 0 || i >= count || !choosable(&items[i])) {
    return 1;
  }

  if (items[i].act == CTUI_WM_WEB_ACT_FOLDER) {
    *sel = i;
    ctui_wm_web_menus_sub(menubar, level, i, items[i].arg, st);
    return 1;
  }

  *act = items[i].act;
  *arg = items[i].arg;
  ctui_wm_web_menus_close(menubar);

  return 2;
}

int ctui_wm_web_menus_key(CTUI_WM_WEB_MENUBAR *menubar,
                          const CTUI_KEYPRESS_EVENT_DATA *keypress,
                          const CTUI_WM_WEB_STATE *st, int *act, int *arg) {
  *act = CTUI_WM_WEB_ACT_NONE;
  *arg = 0;
  int ch = letter_of(keypress);

  if (menubar->open < 0) {
    if (keypress->type == CTUI_KEY_F10 && !keypress->mods) {
      ctui_wm_web_menus_open(menubar, CTUI_WM_WEB_MENU_FILE, st);
      return 1;
    }

    if (ch && (keypress->mods & CTUI_MOD_ALT)) {
      for (int menu_at = 0; menu_at < CTUI_WM_WEB_MENUS; menu_at++) {
        if (mnemonic(TITLES[menu_at]) == ch) {
          ctui_wm_web_menus_open(menubar, menu_at, st);
          return 1;
        }
      }
    }

    return 0;
  }

  /* the menu with the keys: the last submenu open, else the drop-down */
  int count = 0;
  int *sel = NULL;
  CTUI_WM_WEB_ITEM *items =
      ctui_wm_web_menus_level(menubar, menubar->nsub, &count, &sel);

  if (!items || !sel) {
    ctui_wm_web_menus_close(menubar);
    return 1;
  }

  switch (keypress->type) {
  case CTUI_KEY_ESC:
    if (menubar->nsub > 0) {
      menubar->nsub--; /* one level back */
    }

    else {
      ctui_wm_web_menus_close(menubar);
    }

    return 1;
  case CTUI_KEY_F10:
    ctui_wm_web_menus_close(menubar);
    return 1;
  case CTUI_KEY_LEFT:
  case CTUI_KEY_RIGHT: {
    if (menubar->open == CTUI_WM_WEB_MENU_PAGE) {
      ctui_wm_web_menus_close(menubar);
      return 1;
    }

    /* into the folder under the cursor, out of the submenu shown */
    const CTUI_WM_WEB_ITEM *web_item = *sel >= 0 ? &items[*sel] : NULL;
    if (keypress->type == CTUI_KEY_RIGHT && web_item &&
        web_item->act == CTUI_WM_WEB_ACT_FOLDER) {
      return choose(menubar, *sel, act, arg, st);
    }

    if (keypress->type == CTUI_KEY_LEFT && menubar->nsub > 0) {
      menubar->nsub--;
      return 1;
    }

    int dir = keypress->type == CTUI_KEY_LEFT ? -1 : 1;
    ctui_wm_web_menus_open(
        menubar, (menubar->open + dir + CTUI_WM_WEB_MENUS) % CTUI_WM_WEB_MENUS,
        st);
    return 1;
  }

  case CTUI_KEY_UP:
  case CTUI_KEY_DOWN:
    move_in(items, count, sel, keypress->type == CTUI_KEY_UP ? -1 : 1);
    return 1;
  case CTUI_KEY_HOME:
    *sel = -1;
    move_in(items, count, sel, 1);
    return 1;
  case CTUI_KEY_END:
    *sel = 0;
    move_in(items, count, sel, -1);
    return 1;
  case CTUI_KEY_ENTER:
    return choose(menubar, *sel, act, arg, st);
  default:
    break;
  }

  if (ch && (keypress->mods & CTUI_MOD_ALT)) {
    for (int menu_at = 0; menu_at < CTUI_WM_WEB_MENUS; menu_at++) {
      if (mnemonic(TITLES[menu_at]) == ch) {
        ctui_wm_web_menus_open(menubar, menu_at, st);
        return 1;
      }
    }
  }

  for (int i = 0; ch && i < count; i++) {
    if (choosable(&items[i]) && mnemonic(items[i].label) == ch) {
      return choose(menubar, i, act, arg, st);
    }
  }

  return 1; /* an open menu takes every key */
}

int ctui_wm_web_menus_cols(const CTUI_WM_WEB_ITEM *items, int count) {
  int w = 0;
  for (int i = 0; i < count; i++) {
    const CTUI_WM_WEB_ITEM *web_item = &items[i];
    int keys_w = label_cols(web_item->keys);
    int item_w = label_cols(web_item->label) + (keys_w ? keys_w + 3 : 0);

    w = item_w > w ? item_w : w;
  }

  /* an edge, the check's room, the item, a column, an edge */
  return w + 2 + 2 + 2;
}

int ctui_wm_web_menus_item_at(const CTUI_WM_WEB_ITEM *items, int count,
                              int row) {
  return row >= 0 && row < count && !(items[row].flags & CTUI_WM_WEB_ITEM_SEP)
             ? row
             : -1;
}
