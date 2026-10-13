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
  size_t k = 0;
  int col = 0;
  *letter = -1;
  for (const char *s = label; *s && k + 1 < cap; s++) {
    if (*s == '&' && s[1] && s[1] != '&' && *letter < 0) {
      *letter = col;
      continue;
    }
    if (*s == '&' && s[1] == '&') {
      s++;
    }
    out[k++] = *s;
    /* a column per character but UTF-8's continuation bytes */
    col += ((unsigned char)*s & 0xc0) != 0x80;
  }
  out[k] = '\0';
}

/* a label's columns without its '&'s */
static int label_cols(const char *label) {
  char buf[256];
  int letter;
  ctui_wm_web_menus_label(label, buf, sizeof buf, &letter);
  int n = 0;
  for (const char *s = buf; *s; s++) {
    n += ((unsigned char)*s & 0xc0) != 0x80;
  }
  return n;
}

int ctui_wm_web_menu_width(int menu) {
  return label_cols(ctui_wm_web_menu_title(menu)) + 2;
}

int ctui_wm_web_menu_col(int menu) {
  int col = 0;
  for (int m = 0; m < menu && m < CTUI_WM_WEB_MENUS; m++) {
    col += ctui_wm_web_menu_width(m);
  }
  return col;
}

int ctui_wm_web_menu_at(int col) {
  for (int m = 0; m < CTUI_WM_WEB_MENUS; m++) {
    int c = ctui_wm_web_menu_col(m);
    if (col >= c && col < c + ctui_wm_web_menu_width(m)) {
      return m;
    }
  }
  return -1;
}

void ctui_wm_web_menus_init(CTUI_WM_WEB_MENUBAR *mb) {
  memset(mb, 0, sizeof *mb);
  mb->open = mb->sel = -1;
}

void ctui_wm_web_menus_close(CTUI_WM_WEB_MENUBAR *mb) {
  mb->open = mb->sel = -1;
  mb->n = mb->nsub = 0;
}

/* an item onto a list of them (items, *n) */
static void add(CTUI_WM_WEB_ITEM *items, int *n, const char *label,
                const char *keys, int act, int arg, int flags) {
  if (*n == CTUI_WM_WEB_ITEMS) {
    return;
  }
  CTUI_WM_WEB_ITEM *it = &items[(*n)++];
  snprintf(it->label, sizeof it->label, "%s", label ? label : "");
  snprintf(it->keys, sizeof it->keys, "%s", keys ? keys : "");
  it->act = act;
  it->arg = arg;
  it->flags = flags;
}

static void item(CTUI_WM_WEB_MENUBAR *mb, const char *label, const char *keys,
                 int act, int arg, int flags) {
  add(mb->items, &mb->n, label, keys, act, arg, flags);
}

static void sep(CTUI_WM_WEB_MENUBAR *mb) {
  item(mb, "", "", CTUI_WM_WEB_ACT_NONE, 0, CTUI_WM_WEB_ITEM_SEP);
}

/* a page's or a bookmark's title as an item's label: '&' doubled, its
 * number's digit its letter (1-9), cut to a menu's width */
static void listed(char *out, size_t cap, int n, const char *title) {
  char t[80];
  size_t k = 0;
  for (const char *s = title ? title : ""; *s && k + 2 < sizeof t; s++) {
    if (*s == '&') {
      t[k++] = '&';
    }
    t[k++] = *s;
  }
  t[k] = '\0';
  if (k > 60) {
    /* cut at a character's start, an ellipsis after */
    size_t c = 60;
    while (c > 0 && ((unsigned char)t[c] & 0xc0) == 0x80) {
      c--;
    }
    snprintf(t + c, sizeof t - c, "\xe2\x80\xa6");
  }
  if (n >= 1 && n <= 9) {
    snprintf(out, cap, "&%d %s", n, t);
  } else {
    snprintf(out, cap, "  %s", t);
  }
}

/* folder's links and folders (-1: the top's) onto items: a folder's
 * item opens its submenu (a "▸" at its right); an empty one says so */
static void folder_list(CTUI_WM_WEB_ITEM *items, int *n, int folder,
                        const CTUI_WM_WEB_STATE *st) {
  int depth = folder >= 0 ? st->bookmarks[folder].depth + 1 : 0;
  int shown = 0;
  for (int i = folder + 1; i < st->nbookmarks && shown < LIST_MAX; i++) {
    const CTUI_WM_BOOKMARK *b = &st->bookmarks[i];
    if (b->depth < depth) {
      break; /* the folder's end */
    }
    if (b->depth > depth) {
      continue; /* inside a folder in it */
    }
    char label[160];
    listed(label, sizeof label, ++shown, b->title);
    add(items, n, label, b->url ? "" : "\xe2\x96\xb8",
        b->url ? CTUI_WM_WEB_ACT_BOOKMARK : CTUI_WM_WEB_ACT_FOLDER, i, 0);
  }
  if (!shown && folder >= 0) {
    add(items, n, "(Empty)", "", CTUI_WM_WEB_ACT_NONE, 0, CTUI_WM_WEB_ITEM_OFF);
  }
}

/* Bookmarks' own list: the top's links and folders, after a line */
static void bookmarks(CTUI_WM_WEB_MENUBAR *mb, const CTUI_WM_WEB_STATE *st) {
  if (st->nbookmarks > 0) {
    sep(mb);
  }
  folder_list(mb->items, &mb->n, -1, st);
}

static void make(CTUI_WM_WEB_MENUBAR *mb, int menu,
                 const CTUI_WM_WEB_STATE *st) {
  const int off = CTUI_WM_WEB_ITEM_OFF, chk = CTUI_WM_WEB_ITEM_CHECK;
  mb->n = 0;
  switch (menu) {
  case CTUI_WM_WEB_MENU_FILE:
    item(mb, "&Open Location...", "Ctrl+L", CTUI_WM_WEB_ACT_OPEN, 0, 0);
    item(mb, "Open &File...", "Ctrl+O", CTUI_WM_WEB_ACT_OPEN_FILE, 0, 0);
    item(mb, "Open in &Browser", "o", CTUI_WM_WEB_ACT_OUTSIDE, 0,
         st->shown ? 0 : off);
    sep(mb);
    item(mb, "New &Tab", "Ctrl+T", CTUI_WM_WEB_ACT_NEW_TAB, 0, 0);
    item(mb, "&Close Tab", "Ctrl+W", CTUI_WM_WEB_ACT_CLOSE_TAB, 0,
         st->ntabs > 1 ? 0 : off);
    sep(mb);
    item(mb, "&Quit", "q", CTUI_WM_WEB_ACT_QUIT, 0, 0);
    break;
  case CTUI_WM_WEB_MENU_EDIT:
    item(mb, "&Copy Address", "y", CTUI_WM_WEB_ACT_COPY, 0,
         st->shown ? 0 : off);
    sep(mb);
    item(mb, "Coo&kies for This Site...", "K", CTUI_WM_WEB_ACT_COOKIES, 0,
         st->shown ? 0 : off);
    item(mb, "Fill Saved &Login", "p", CTUI_WM_WEB_ACT_LOGINS, 0,
         st->logins ? 0 : off);
    item(mb, "&Filters Off for This Site", "F", CTUI_WM_WEB_ACT_TRUST, 0,
         chk | (st->trusted ? CTUI_WM_WEB_ITEM_CHECKED : 0) |
             (st->shown ? 0 : off));
    sep(mb);
    item(mb, "&Sites...", "S", CTUI_WM_WEB_ACT_SITES, 0, 0);
    item(mb, "St&yle for This Site...", "U", CTUI_WM_WEB_ACT_EDIT_STYLE, 0,
         st->shown ? 0 : off);
    break;
  case CTUI_WM_WEB_MENU_VIEW:
    item(mb, "&Reload", "Ctrl+R", CTUI_WM_WEB_ACT_RELOAD, 0,
         st->shown ? 0 : off);
    item(mb, "&Stop Loading", "Esc", CTUI_WM_WEB_ACT_STOP, 0,
         st->loading ? 0 : off);
    sep(mb);
    item(mb, "Rea&der Mode", "r", CTUI_WM_WEB_ACT_READER, 0,
         chk | (st->reader ? CTUI_WM_WEB_ITEM_CHECKED : 0) |
             (st->source ? off : 0));
    item(mb, "Document &Source", "", CTUI_WM_WEB_ACT_SOURCE, 0,
         chk | (st->source ? CTUI_WM_WEB_ITEM_CHECKED : 0) |
             (st->shown ? 0 : off));
    item(mb, "Dev &Console", "F12", CTUI_WM_WEB_ACT_TREE, 0,
         chk | (st->tree ? CTUI_WM_WEB_ITEM_CHECKED : 0) |
             (st->shown ? 0 : off));
    item(mb, "Your St&yles", "u", CTUI_WM_WEB_ACT_STYLES, 0,
         chk | (st->styles ? CTUI_WM_WEB_ITEM_CHECKED : 0));
    break;
  case CTUI_WM_WEB_MENU_GO: {
    item(mb, "&Back", "Alt+Left", CTUI_WM_WEB_ACT_BACK, 0, st->back ? 0 : off);
    item(mb, "&Forward", "Alt+Right", CTUI_WM_WEB_ACT_FORWARD, 0,
         st->fwd ? 0 : off);
    item(mb, "&Home", "", CTUI_WM_WEB_ACT_HOME, 0, 0);
    if (st->npages > 0) {
      sep(mb);
    }
    /* the newest first, numbered from the top, as Netscape's */
    int shown = 0;
    for (int i = st->npages - 1; i >= 0 && shown < LIST_MAX; i--, shown++) {
      char label[160];
      listed(label, sizeof label, shown + 1, st->pages[i]);
      item(mb, label, "", CTUI_WM_WEB_ACT_HISTORY, i - st->here,
           chk | (i == st->here ? CTUI_WM_WEB_ITEM_CHECKED : 0));
    }
    break;
  }
  case CTUI_WM_WEB_MENU_BOOKMARKS:
    item(mb, "&Add Bookmark", "Ctrl+D", CTUI_WM_WEB_ACT_ADD_BOOKMARK, 0,
         st->shown ? 0 : off);
    bookmarks(mb, st);
    break;
  case CTUI_WM_WEB_MENU_WINDOW: {
    int more = st->ntabs > 1 ? 0 : off;
    item(mb, "&New Tab", "Ctrl+T", CTUI_WM_WEB_ACT_NEW_TAB, 0, 0);
    item(mb, "&Close Tab", "Ctrl+W", CTUI_WM_WEB_ACT_CLOSE_TAB, 0, more);
    item(mb, "Ne&xt Tab", "Ctrl+PgDn", CTUI_WM_WEB_ACT_NEXT_TAB, 1, more);
    item(mb, "&Previous Tab", "Ctrl+PgUp", CTUI_WM_WEB_ACT_NEXT_TAB, -1, more);
    if (st->ntabs > 0) {
      sep(mb);
    }
    /* the tabs in their order, numbered (Alt+1..9 too), the shown one's dot */
    for (int i = 0; i < st->ntabs && i < LIST_MAX; i++) {
      char label[160];
      listed(label, sizeof label, i + 1, st->tabs[i]);
      item(mb, label, "", CTUI_WM_WEB_ACT_TAB, i,
           chk | (i == st->tab ? CTUI_WM_WEB_ITEM_CHECKED : 0));
    }
    break;
  }
  case CTUI_WM_WEB_MENU_HELP:
    item(mb, "&Keys", "", CTUI_WM_WEB_ACT_KEYS, 0, 0);
    item(mb, "&About ctui-web", "", CTUI_WM_WEB_ACT_ABOUT, 0, 0);
    break;
  default:
    break;
  }
}

static int choosable(const CTUI_WM_WEB_ITEM *it) {
  return !(it->flags & (CTUI_WM_WEB_ITEM_SEP | CTUI_WM_WEB_ITEM_OFF));
}

/* the cursor (*sel) on n items moved to the next choosable one dir from
 * it (wrapping), -1 when there's none */
static void move_in(const CTUI_WM_WEB_ITEM *items, int n, int *sel, int dir) {
  for (int k = 1; k <= n; k++) {
    int i = ((*sel < 0 ? (dir > 0 ? -1 : 0) : *sel) + dir * k + n * 2) % n;
    if (choosable(&items[i])) {
      *sel = i;
      return;
    }
  }
  *sel = -1;
}

static void move(CTUI_WM_WEB_MENUBAR *mb, int dir) {
  move_in(mb->items, mb->n, &mb->sel, dir);
}

void ctui_wm_web_menus_open(CTUI_WM_WEB_MENUBAR *mb, int menu,
                            const CTUI_WM_WEB_STATE *st) {
  if (menu < 0 || menu >= CTUI_WM_WEB_MENUS) {
    ctui_wm_web_menus_close(mb);
    return;
  }
  mb->open = menu;
  mb->nsub = 0;
  make(mb, menu, st);
  mb->sel = -1;
  move(mb, 1);
}

void ctui_wm_web_menus_open_page(CTUI_WM_WEB_MENUBAR *mb,
                                 const char *const *labels, int n) {
  mb->n = 0;
  for (int i = 0; i < n && mb->n < CTUI_WM_WEB_ITEMS; i++) {
    CTUI_WM_WEB_ITEM *it = &mb->items[mb->n++];
    *it = (CTUI_WM_WEB_ITEM){.act = CTUI_WM_WEB_ACT_PAGE_ITEM, .arg = i};
    if (!labels[i]) {
      it->flags = CTUI_WM_WEB_ITEM_SEP;
      continue;
    }
    /* its '&'s doubled: no letter marked (cut at 60 characters) */
    size_t k = 0;
    int cols = 0;
    for (const char *c = labels[i]; *c; c++) {
      int lead = ((unsigned char)*c & 0xc0) != 0x80;
      if (lead && (cols == 60 || k + 8 >= sizeof it->label)) {
        memcpy(it->label + k, "\xe2\x80\xa6", 3); /* … */
        k += 3;
        break;
      }
      cols += lead;
      if (*c == '&') {
        it->label[k++] = '&';
      }
      it->label[k++] = *c;
    }
    it->label[k] = '\0';
  }
  mb->open = mb->n ? CTUI_WM_WEB_MENU_PAGE : -1;
  mb->nsub = 0;
  mb->sel = -1;
  move(mb, 1);
}

void ctui_wm_web_menus_open_context(CTUI_WM_WEB_MENUBAR *mb, int link,
                                    const CTUI_WM_WEB_STATE *st) {
  const int off = CTUI_WM_WEB_ITEM_OFF, chk = CTUI_WM_WEB_ITEM_CHECK;
  mb->n = 0;
  if (link) {
    /* Netscape 3's link menu, its new window a tab */
    item(mb, "&Open Link", "Enter", CTUI_WM_WEB_ACT_LINK_OPEN, 0, 0);
    item(mb, "Open in New &Tab", "", CTUI_WM_WEB_ACT_LINK_TAB, 1, 0);
    item(mb, "Open in Bac&kground Tab", "Ctrl+click", CTUI_WM_WEB_ACT_LINK_TAB,
         0, 0);
    sep(mb);
    item(mb, "&Copy Link Address", "y", CTUI_WM_WEB_ACT_COPY, 0, 0);
    item(mb, "Book&mark This Link", "", CTUI_WM_WEB_ACT_LINK_BOOKMARK, 0, 0);
  } else {
    item(mb, "&Back", "Alt+Left", CTUI_WM_WEB_ACT_BACK, 0, st->back ? 0 : off);
    item(mb, "&Forward", "Alt+Right", CTUI_WM_WEB_ACT_FORWARD, 0,
         st->fwd ? 0 : off);
    item(mb, "&Reload", "Ctrl+R", CTUI_WM_WEB_ACT_RELOAD, 0,
         st->shown ? 0 : off);
    sep(mb);
    item(mb, "View &Source", "", CTUI_WM_WEB_ACT_SOURCE, 0,
         chk | (st->source ? CTUI_WM_WEB_ITEM_CHECKED : 0) |
             (st->shown ? 0 : off));
  }
  mb->open = CTUI_WM_WEB_MENU_PAGE;
  mb->nsub = 0;
  mb->sel = -1;
  move(mb, 1);
}

CTUI_WM_WEB_ITEM *ctui_wm_web_menus_level(CTUI_WM_WEB_MENUBAR *mb, int level,
                                          int *n, int **sel) {
  if (mb->open < 0 || level < 0 || level > mb->nsub) {
    return NULL;
  }
  if (level == 0) {
    *n = mb->n;
    *sel = &mb->sel;
    return mb->items;
  }
  CTUI_WM_WEB_SUBMENU *u = &mb->sub[level - 1];
  *n = u->n;
  *sel = &u->sel;
  return u->items;
}

void ctui_wm_web_menus_sub_close(CTUI_WM_WEB_MENUBAR *mb, int level) {
  mb->nsub = level < 0 ? 0 : level < mb->nsub ? level : mb->nsub;
}

int ctui_wm_web_menus_sub(CTUI_WM_WEB_MENUBAR *mb, int level, int row,
                          int folder, const CTUI_WM_WEB_STATE *st) {
  if (mb->open < 0 || level < 0 || level > mb->nsub ||
      level >= CTUI_WM_WEB_SUBMENUS || folder < 0 || folder >= st->nbookmarks ||
      st->bookmarks[folder].url) {
    return -1;
  }
  CTUI_WM_WEB_SUBMENU *u = &mb->sub[level];
  mb->nsub = level + 1;
  u->folder = folder;
  u->row = row;
  u->n = 0;
  folder_list(u->items, &u->n, folder, st);
  u->sel = -1;
  move_in(u->items, u->n, &u->sel, 1);
  return 0;
}

/* a key's character, lower case, 0 for none */
static int letter_of(const CTUI_KEYPRESS_EVENT_DATA *kp) {
  if (kp->type != CTUI_KEY_CHAR || kp->ch >= 0x80 ||
      (kp->mods & CTUI_MOD_CTRL)) {
    return 0;
  }
  int c = (int)kp->ch;
  return c >= 'A' && c <= 'Z' ? c + 32 : c;
}

/* the letter '&' marks in label, lower case, 0 none */
static int mnemonic(const char *label) {
  for (const char *s = label; *s; s++) {
    if (*s == '&' && s[1] == '&') {
      s++;
    } else if (*s == '&' && s[1]) {
      int c = (unsigned char)s[1];
      return c >= 'A' && c <= 'Z' ? c + 32 : c;
    }
  }
  return 0;
}

/* item i of the menu with the keys (level mb->nsub) chosen: a folder
 * opens its submenu (taken: 1); else the item's act (2, the menus
 * closed), 1 if it can't be chosen */
static int choose(CTUI_WM_WEB_MENUBAR *mb, int i, int *act, int *arg,
                  const CTUI_WM_WEB_STATE *st) {
  int n = 0, *sel = NULL, level = mb->nsub;
  CTUI_WM_WEB_ITEM *items = ctui_wm_web_menus_level(mb, level, &n, &sel);
  if (!items || !sel || i < 0 || i >= n || !choosable(&items[i])) {
    return 1;
  }
  if (items[i].act == CTUI_WM_WEB_ACT_FOLDER) {
    *sel = i;
    ctui_wm_web_menus_sub(mb, level, i, items[i].arg, st);
    return 1;
  }
  *act = items[i].act;
  *arg = items[i].arg;
  ctui_wm_web_menus_close(mb);
  return 2;
}

int ctui_wm_web_menus_key(CTUI_WM_WEB_MENUBAR *mb,
                          const CTUI_KEYPRESS_EVENT_DATA *kp,
                          const CTUI_WM_WEB_STATE *st, int *act, int *arg) {
  *act = CTUI_WM_WEB_ACT_NONE;
  *arg = 0;
  int ch = letter_of(kp);
  if (mb->open < 0) {
    if (kp->type == CTUI_KEY_F10 && !kp->mods) {
      ctui_wm_web_menus_open(mb, CTUI_WM_WEB_MENU_FILE, st);
      return 1;
    }
    if (ch && (kp->mods & CTUI_MOD_ALT)) {
      for (int m = 0; m < CTUI_WM_WEB_MENUS; m++) {
        if (mnemonic(TITLES[m]) == ch) {
          ctui_wm_web_menus_open(mb, m, st);
          return 1;
        }
      }
    }
    return 0;
  }
  /* the menu with the keys: the last submenu open, else the drop-down */
  int n = 0, *sel = NULL;
  CTUI_WM_WEB_ITEM *items = ctui_wm_web_menus_level(mb, mb->nsub, &n, &sel);
  if (!items || !sel) {
    ctui_wm_web_menus_close(mb);
    return 1;
  }
  switch (kp->type) {
  case CTUI_KEY_ESC:
    if (mb->nsub > 0) {
      mb->nsub--; /* one level back */
    } else {
      ctui_wm_web_menus_close(mb);
    }
    return 1;
  case CTUI_KEY_F10:
    ctui_wm_web_menus_close(mb);
    return 1;
  case CTUI_KEY_LEFT:
  case CTUI_KEY_RIGHT: {
    if (mb->open == CTUI_WM_WEB_MENU_PAGE) {
      ctui_wm_web_menus_close(mb);
      return 1;
    }
    /* into the folder under the cursor, out of the submenu shown */
    const CTUI_WM_WEB_ITEM *it = *sel >= 0 ? &items[*sel] : NULL;
    if (kp->type == CTUI_KEY_RIGHT && it && it->act == CTUI_WM_WEB_ACT_FOLDER) {
      return choose(mb, *sel, act, arg, st);
    }
    if (kp->type == CTUI_KEY_LEFT && mb->nsub > 0) {
      mb->nsub--;
      return 1;
    }
    int dir = kp->type == CTUI_KEY_LEFT ? -1 : 1;
    ctui_wm_web_menus_open(
        mb, (mb->open + dir + CTUI_WM_WEB_MENUS) % CTUI_WM_WEB_MENUS, st);
    return 1;
  }
  case CTUI_KEY_UP:
  case CTUI_KEY_DOWN:
    move_in(items, n, sel, kp->type == CTUI_KEY_UP ? -1 : 1);
    return 1;
  case CTUI_KEY_HOME:
    *sel = -1;
    move_in(items, n, sel, 1);
    return 1;
  case CTUI_KEY_END:
    *sel = 0;
    move_in(items, n, sel, -1);
    return 1;
  case CTUI_KEY_ENTER:
    return choose(mb, *sel, act, arg, st);
  default:
    break;
  }
  if (ch && (kp->mods & CTUI_MOD_ALT)) {
    for (int m = 0; m < CTUI_WM_WEB_MENUS; m++) {
      if (mnemonic(TITLES[m]) == ch) {
        ctui_wm_web_menus_open(mb, m, st);
        return 1;
      }
    }
  }
  for (int i = 0; ch && i < n; i++) {
    if (choosable(&items[i]) && mnemonic(items[i].label) == ch) {
      return choose(mb, i, act, arg, st);
    }
  }
  return 1; /* an open menu takes every key */
}

int ctui_wm_web_menus_cols(const CTUI_WM_WEB_ITEM *items, int n) {
  int w = 0;
  for (int i = 0; i < n; i++) {
    const CTUI_WM_WEB_ITEM *it = &items[i];
    int k = label_cols(it->keys);
    int c = label_cols(it->label) + (k ? k + 3 : 0);
    w = c > w ? c : w;
  }
  /* an edge, the check's room, the item, a column, an edge */
  return w + 2 + 2 + 2;
}

int ctui_wm_web_menus_item_at(const CTUI_WM_WEB_ITEM *items, int n, int row) {
  return row >= 0 && row < n && !(items[row].flags & CTUI_WM_WEB_ITEM_SEP) ? row
                                                                           : -1;
}
