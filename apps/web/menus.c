/* snprintf's truncation is how items are cut to fit */
#include "menus.h"

#include <stdio.h>
#include <string.h>

static const char *const TITLES[CTUI_WM_WEB_MENUS] = {
    "&File", "&Edit", "&View", "&Go", "&Bookmarks", "&Help"};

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
  mb->n = 0;
}

static void item(CTUI_WM_WEB_MENUBAR *mb, const char *label, const char *keys,
                 int act, int arg, int flags) {
  if (mb->n == CTUI_WM_WEB_ITEMS) {
    return;
  }
  CTUI_WM_WEB_ITEM *it = &mb->items[mb->n++];
  snprintf(it->label, sizeof it->label, "%s", label ? label : "");
  snprintf(it->keys, sizeof it->keys, "%s", keys ? keys : "");
  it->act = act;
  it->arg = arg;
  it->flags = flags;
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

/* Bookmarks' list: the folder shown's links and folders ("Title ▸"),
 * "Back" first inside one */
static void bookmarks(CTUI_WM_WEB_MENUBAR *mb, const CTUI_WM_WEB_STATE *st) {
  int f = mb->folder >= 0 && mb->folder < st->nbookmarks &&
                  !st->bookmarks[mb->folder].url
              ? mb->folder
              : -1;
  mb->folder = f;
  int depth = f >= 0 ? st->bookmarks[f].depth + 1 : 0;
  int any = f >= 0;
  for (int i = f + 1; i < st->nbookmarks && !any; i++) {
    any = st->bookmarks[i].depth == depth;
    if (st->bookmarks[i].depth < depth) {
      break;
    }
  }
  if (any) {
    sep(mb);
  }
  if (f >= 0) {
    /* the folder's parent: the last folder one up before it */
    int up = -1;
    for (int i = f - 1; i >= 0 && up < 0; i--) {
      up =
          !st->bookmarks[i].url && st->bookmarks[i].depth == depth - 2 ? i : -1;
    }
    item(mb, "\xe2\x97\x82 Back", "Left", CTUI_WM_WEB_ACT_FOLDER, up, 0);
  }
  int shown = 0;
  for (int i = f + 1; i < st->nbookmarks && shown < LIST_MAX; i++) {
    const CTUI_WM_BOOKMARK *b = &st->bookmarks[i];
    if (b->depth < depth) {
      break; /* the folder's end */
    }
    if (b->depth > depth) {
      continue; /* inside a folder in it */
    }
    char label[160];
    listed(label, sizeof label, ++shown, b->title);
    if (!b->url) {
      size_t k = strlen(label);
      snprintf(label + k, sizeof label - k, " \xe2\x96\xb8");
    }
    item(mb, label, "",
         b->url ? CTUI_WM_WEB_ACT_BOOKMARK : CTUI_WM_WEB_ACT_FOLDER, i, 0);
  }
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
    item(mb, "&Quit", "q", CTUI_WM_WEB_ACT_QUIT, 0, 0);
    break;
  case CTUI_WM_WEB_MENU_EDIT:
    item(mb, "&Copy Address", "y", CTUI_WM_WEB_ACT_COPY, 0,
         st->shown ? 0 : off);
    sep(mb);
    item(mb, "Coo&kies for This Site...", "K", CTUI_WM_WEB_ACT_COOKIES, 0,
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

/* the cursor moved to the next choosable item dir from it (wrapping),
 * -1 when there's none */
static void move(CTUI_WM_WEB_MENUBAR *mb, int dir) {
  for (int k = 1; k <= mb->n; k++) {
    int i =
        ((mb->sel < 0 ? (dir > 0 ? -1 : 0) : mb->sel) + dir * k + mb->n * 2) %
        mb->n;
    if (choosable(&mb->items[i])) {
      mb->sel = i;
      return;
    }
  }
  mb->sel = -1;
}

void ctui_wm_web_menus_open(CTUI_WM_WEB_MENUBAR *mb, int menu,
                            const CTUI_WM_WEB_STATE *st) {
  if (menu < 0 || menu >= CTUI_WM_WEB_MENUS) {
    ctui_wm_web_menus_close(mb);
    return;
  }
  mb->open = menu;
  mb->folder = -1;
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
  mb->sel = -1;
  move(mb, 1);
}

void ctui_wm_web_menus_folder(CTUI_WM_WEB_MENUBAR *mb, int folder,
                              const CTUI_WM_WEB_STATE *st) {
  mb->folder = folder;
  mb->open = CTUI_WM_WEB_MENU_BOOKMARKS;
  make(mb, CTUI_WM_WEB_MENU_BOOKMARKS, st);
  mb->sel = -1;
  /* the cursor on its first entry (past Add and Back), else the first */
  for (int i = 0; i < mb->n && mb->sel < 0; i++) {
    int a = mb->items[i].act;
    if ((a == CTUI_WM_WEB_ACT_BOOKMARK || a == CTUI_WM_WEB_ACT_FOLDER) &&
        mb->items[i].arg > mb->folder) {
      mb->sel = i;
    }
  }
  if (mb->sel < 0) {
    move(mb, 1);
  }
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

static int choose(CTUI_WM_WEB_MENUBAR *mb, int i, int *act, int *arg) {
  if (i < 0 || i >= mb->n || !choosable(&mb->items[i])) {
    return 1;
  }
  *act = mb->items[i].act;
  *arg = mb->items[i].arg;
  ctui_wm_web_menus_close(mb);
  return 2;
}

/* a folder chosen opens in the menu (taken: 1); anything else as rc */
static int folder_or(CTUI_WM_WEB_MENUBAR *mb, int rc, int *act, int *arg,
                     const CTUI_WM_WEB_STATE *st) {
  if (rc == 2 && *act == CTUI_WM_WEB_ACT_FOLDER) {
    ctui_wm_web_menus_folder(mb, *arg, st);
    *act = CTUI_WM_WEB_ACT_NONE;
    return 1;
  }
  return rc;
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
  switch (kp->type) {
  case CTUI_KEY_ESC:
  case CTUI_KEY_F10:
    ctui_wm_web_menus_close(mb);
    return 1;
  case CTUI_KEY_LEFT:
  case CTUI_KEY_RIGHT: {
    if (mb->open == CTUI_WM_WEB_MENU_PAGE) {
      ctui_wm_web_menus_close(mb);
      return 1;
    }
    /* into the folder under the cursor, out of the one shown */
    const CTUI_WM_WEB_ITEM *it = mb->sel >= 0 ? &mb->items[mb->sel] : NULL;
    if (kp->type == CTUI_KEY_RIGHT && it && it->act == CTUI_WM_WEB_ACT_FOLDER &&
        it->arg > mb->folder) {
      ctui_wm_web_menus_folder(mb, it->arg, st);
      return 1;
    }
    if (kp->type == CTUI_KEY_LEFT && mb->open == CTUI_WM_WEB_MENU_BOOKMARKS &&
        mb->folder >= 0) {
      for (int i = 0; i < mb->n; i++) {
        if (mb->items[i].act == CTUI_WM_WEB_ACT_FOLDER &&
            mb->items[i].arg < mb->folder) {
          ctui_wm_web_menus_folder(mb, mb->items[i].arg, st);
          return 1;
        }
      }
    }
    int dir = kp->type == CTUI_KEY_LEFT ? -1 : 1;
    ctui_wm_web_menus_open(
        mb, (mb->open + dir + CTUI_WM_WEB_MENUS) % CTUI_WM_WEB_MENUS, st);
    return 1;
  }
  case CTUI_KEY_UP:
  case CTUI_KEY_DOWN:
    move(mb, kp->type == CTUI_KEY_UP ? -1 : 1);
    return 1;
  case CTUI_KEY_HOME:
    mb->sel = -1;
    move(mb, 1);
    return 1;
  case CTUI_KEY_END:
    mb->sel = 0;
    move(mb, -1);
    return 1;
  case CTUI_KEY_ENTER:
    return folder_or(mb, choose(mb, mb->sel, act, arg), act, arg, st);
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
  for (int i = 0; ch && i < mb->n; i++) {
    if (choosable(&mb->items[i]) && mnemonic(mb->items[i].label) == ch) {
      return folder_or(mb, choose(mb, i, act, arg), act, arg, st);
    }
  }
  return 1; /* an open menu takes every key */
}

int ctui_wm_web_menus_cols(const CTUI_WM_WEB_MENUBAR *mb) {
  int w = 0;
  for (int i = 0; i < mb->n; i++) {
    const CTUI_WM_WEB_ITEM *it = &mb->items[i];
    int k = label_cols(it->keys);
    int c = label_cols(it->label) + (k ? k + 3 : 0);
    w = c > w ? c : w;
  }
  /* an edge, the check's room, the item, a column, an edge */
  return w + 2 + 2 + 2;
}

int ctui_wm_web_menus_item_at(const CTUI_WM_WEB_MENUBAR *mb, int row) {
  return row >= 0 && row < mb->n &&
                 !(mb->items[row].flags & CTUI_WM_WEB_ITEM_SEP)
             ? row
             : -1;
}
