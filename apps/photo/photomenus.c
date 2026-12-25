/* ctui-photo's menu bar model (photomenus.h) */

#include "photomenus.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char *const TITLES[CTUI_WM_PHOTO_MENUS] = {
    "&File",   "&Edit", "&Image",  "&Select",
    "Filte&r", "&View", "&Window", "&Help"};

const char *ctui_wm_photo_menu_title(int i) {
  return i >= 0 && i < CTUI_WM_PHOTO_MENUS ? TITLES[i] : "";
}

static CTUI_WM_PHOTO_MITEM *add(CTUI_WM_PHOTO_MLIST *masks, const char *label,
                                const char *keys, int act, int arg) {
  if (masks->n == masks->cap) {
    int cap = masks->cap ? masks->cap * 2 : 16;
    CTUI_WM_PHOTO_MITEM *item =
        realloc(masks->items, (size_t)cap * sizeof *item);

    if (!item) {
      return NULL;
    }

    masks->items = item;
    masks->cap = cap;
  }

  CTUI_WM_PHOTO_MITEM *menu_item = &masks->items[masks->n++];
  memset(menu_item, 0, sizeof *menu_item);
  snprintf(menu_item->label, sizeof menu_item->label, "%s", label ? label : "");
  snprintf(menu_item->keys, sizeof menu_item->keys, "%s", keys ? keys : "");
  menu_item->act = act;
  menu_item->arg = arg;

  if (!label) {
    menu_item->flags = CTUI_WM_PHOTO_ITEM_SEP;
  }

  return menu_item;
}

static void sep(CTUI_WM_PHOTO_MLIST *masks) { add(masks, NULL, NULL, 0, 0); }

static CTUI_WM_PHOTO_MLIST *submenu(CTUI_WM_PHOTO_MLIST *masks,
                                    const char *label) {
  CTUI_WM_PHOTO_MLIST *sub = calloc(1, sizeof *sub);
  CTUI_WM_PHOTO_MITEM *item =
      sub ? add(masks, label, NULL, CTUI_WM_PHOTO_ACT_SUBMENU, 0) : NULL;

  if (!item) {
    free(sub);
    return NULL;
  }

  item->sub = sub;
  return sub;
}

/* a catalog item into `masks` (its index kept for ACT_ITEM) */
static int add_item(CTUI_WM_PHOTO_MENUBAR *menubar, CTUI_WM_PHOTO_MLIST *masks,
                    CTUI_WM_PHOTO_ITEM *item, const char *keys) {
  if (item->sep) {
    sep(masks);
    return 0;
  }

  CTUI_WM_PHOTO_ITEM **grown =
      realloc(menubar->items, (size_t)(menubar->nitems + 1) * sizeof *grown);
  if (!grown) {
    return -1;
  }

  menubar->items = grown;
  menubar->items[menubar->nitems] = item;
  /* '&' in a filter's label would read as its letter */
  char label[72];
  size_t off = 0;

  for (const char *text = item->label; *text && off + 2 < sizeof label;
       text++) {
    if (*text == '&') {
      label[off++] = '&';
    }

    label[off++] = *text;
  }

  label[off] = '\0';
  return add(masks, label, keys, CTUI_WM_PHOTO_ACT_ITEM, menubar->nitems++)
             ? 0
             : -1;
}

/* Photoshop's shortcuts for the adjustments that have one */
static const char *adjust_keys(const char *id) {
  static const struct {
    const char *id, *keys;
  } KEYS[] = {
      {"levels", "Ctrl+L"},           {"curves", "Ctrl+M"},
      {"autoLevels", "Ctrl+Shift+L"}, {"hueSaturation", "Ctrl+U"},
      {"colorBalance", "Ctrl+B"},     {"blackWhite", "Ctrl+Alt+Shift+B"},
      {"invert", "Ctrl+I"},           {"desaturate", "Ctrl+Shift+U"}};
  for (size_t i = 0; i < sizeof KEYS / sizeof *KEYS; i++) {
    if (!strcmp(KEYS[i].id, id)) {
      return KEYS[i].keys;
    }
  }

  return NULL;
}

int ctui_wm_photo_menus_build(CTUI_WM_PHOTO_MENUBAR *menubar,
                              CTUI_WM_PHOTO_CATALOG *catalog) {
  memset(menubar, 0, sizeof *menubar);
  menubar->open = -1;
  CTUI_WM_PHOTO_MLIST *masks = &menubar->bar[0];

  add(masks, "&New...", "Ctrl+N", CTUI_WM_PHOTO_ACT_NEW, 0);
  add(masks, "&Open...", "Ctrl+O", CTUI_WM_PHOTO_ACT_OPEN, 0);
  add(masks, "Re&vert", "F12", CTUI_WM_PHOTO_ACT_REVERT, 0);
  sep(masks);
  add(masks, "&Save", "Ctrl+S", CTUI_WM_PHOTO_ACT_SAVE, 0);
  add(masks, "Save &As...", "Ctrl+Shift+S", CTUI_WM_PHOTO_ACT_SAVE_AS, 0);
  sep(masks);
  add(masks, "E&xit", "Ctrl+Q", CTUI_WM_PHOTO_ACT_QUIT, 0);

  CTUI_WM_PHOTO_MLIST *mlist = &menubar->bar[1];
  add(mlist, "&Undo", "Ctrl+Z", CTUI_WM_PHOTO_ACT_UNDO, 0);
  add(mlist, "Step For&ward", "Ctrl+Shift+Z", CTUI_WM_PHOTO_ACT_STEP_FWD, 0);
  add(mlist, "Step &Backward", "Ctrl+Alt+Z", CTUI_WM_PHOTO_ACT_STEP_BACK, 0);
  sep(mlist);
  add(mlist, "Cu&t", "Ctrl+X", CTUI_WM_PHOTO_ACT_CUT, 0);
  add(mlist, "&Copy", "Ctrl+C", CTUI_WM_PHOTO_ACT_COPY, 0);
  add(mlist, "&Paste", "Ctrl+V", CTUI_WM_PHOTO_ACT_PASTE, 0);
  sep(mlist);
  add(mlist, "&Fill...", "Shift+F5", CTUI_WM_PHOTO_ACT_FILL, 0);
  add(mlist, "Content-&Aware Fill", NULL, CTUI_WM_PHOTO_ACT_FILL_AWARE, 0);
  add(mlist, "C&lear", "Del", CTUI_WM_PHOTO_ACT_CLEAR, 0);

  CTUI_WM_PHOTO_MLIST *image_menu = &menubar->bar[2];
  CTUI_WM_PHOTO_MLIST *adj = submenu(image_menu, "&Adjustments");

  if (!adj) {
    return -1;
  }

  for (int i = 0; i < catalog->nadjust; i++) {
    if (add_item(menubar, adj, &catalog->adjust[i],
                 adjust_keys(catalog->adjust[i].id)) != 0) {
      return -1;
    }
  }

  sep(image_menu);
  add(image_menu, "Camera &Raw...", "Ctrl+Shift+A",
      CTUI_WM_PHOTO_ACT_CAMERA_RAW, 0);
  sep(image_menu);
  add(image_menu, "&Image Size...", "Ctrl+Alt+I", CTUI_WM_PHOTO_ACT_IMAGE_SIZE,
      0);
  add(image_menu, "Can&vas Size...", "Ctrl+Alt+C",
      CTUI_WM_PHOTO_ACT_CANVAS_SIZE, 0);
  CTUI_WM_PHOTO_MLIST *rot = submenu(image_menu, "Rotate &Canvas");

  if (!rot) {
    return -1;
  }

  add(rot, "&180°", NULL, CTUI_WM_PHOTO_ACT_ROTATE, 0);
  add(rot, "90° &CW", NULL, CTUI_WM_PHOTO_ACT_ROTATE, 1);
  add(rot, "90° CC&W", NULL, CTUI_WM_PHOTO_ACT_ROTATE, 2);
  sep(rot);
  add(rot, "Flip &Horizontal", NULL, CTUI_WM_PHOTO_ACT_ROTATE, 3);
  add(rot, "Flip &Vertical", NULL, CTUI_WM_PHOTO_ACT_ROTATE, 4);
  add(image_menu, "C&rop", NULL, CTUI_WM_PHOTO_ACT_CROP, 0);

  CTUI_WM_PHOTO_MLIST *photo_mlist = &menubar->bar[3];
  add(photo_mlist, "&All", "Ctrl+A", CTUI_WM_PHOTO_ACT_SELECT_ALL, 0);
  add(photo_mlist, "&Deselect", "Ctrl+D", CTUI_WM_PHOTO_ACT_DESELECT, 0);
  add(photo_mlist, "&Reselect", "Ctrl+Shift+D", CTUI_WM_PHOTO_ACT_RESELECT, 0);
  add(photo_mlist, "&Inverse", "Ctrl+Shift+I", CTUI_WM_PHOTO_ACT_INVERSE, 0);
  sep(photo_mlist);
  add(photo_mlist, "S&ubject", NULL, CTUI_WM_PHOTO_ACT_SUBJECT, 0);
  add(photo_mlist, "S&ky", NULL, CTUI_WM_PHOTO_ACT_SKY, 0);
  sep(photo_mlist);
  CTUI_WM_PHOTO_MLIST *mod = submenu(photo_mlist, "&Modify");

  if (!mod) {
    return -1;
  }

  add(mod, "&Border...", NULL, CTUI_WM_PHOTO_ACT_MODIFY, 0);
  add(mod, "&Smooth...", NULL, CTUI_WM_PHOTO_ACT_MODIFY, 1);
  add(mod, "&Expand...", NULL, CTUI_WM_PHOTO_ACT_MODIFY, 2);
  add(mod, "&Contract...", NULL, CTUI_WM_PHOTO_ACT_MODIFY, 3);
  add(mod, "&Feather...", "Shift+F6", CTUI_WM_PHOTO_ACT_MODIFY, 4);

  CTUI_WM_PHOTO_MLIST *filter_menu = &menubar->bar[4];
  add(filter_menu, "Last Filter", "Ctrl+F", CTUI_WM_PHOTO_ACT_LAST_FILTER, 0);
  sep(filter_menu);
  add(filter_menu, "Camera Raw &Filter...", "Ctrl+Shift+A",
      CTUI_WM_PHOTO_ACT_CAMERA_RAW, 0);
  sep(filter_menu);

  for (int i = 0; i < catalog->nfilters; i++) {
    char text[40];
    snprintf(text, sizeof text, "%s", catalog->filters[i].name);
    CTUI_WM_PHOTO_MLIST *sub = submenu(filter_menu, text);

    if (!sub) {
      return -1;
    }

    for (int k = 0; k < catalog->filters[i].n; k++) {
      if (add_item(menubar, sub, &catalog->filters[i].items[k], NULL) != 0) {
        return -1;
      }
    }
  }

  CTUI_WM_PHOTO_MLIST *view_menu = &menubar->bar[5];
  add(view_menu, "Zoom &In", "Ctrl++", CTUI_WM_PHOTO_ACT_ZOOM_IN, 0);
  add(view_menu, "Zoom &Out", "Ctrl+-", CTUI_WM_PHOTO_ACT_ZOOM_OUT, 0);
  add(view_menu, "&Fit on Screen", "Ctrl+0", CTUI_WM_PHOTO_ACT_FIT, 0);
  add(view_menu, "&Actual Pixels", "Ctrl+1", CTUI_WM_PHOTO_ACT_ACTUAL, 0);
  sep(view_menu);
  add(view_menu, "Selection &Edges", "Ctrl+H", CTUI_WM_PHOTO_ACT_EDGES, 0);

  CTUI_WM_PHOTO_MLIST *w = &menubar->bar[6];
  add(w, "&Navigator", NULL, CTUI_WM_PHOTO_ACT_PALETTE,
      CTUI_WM_PHOTO_PAL_NAVIGATOR);
  add(w, "&Info", "F8", CTUI_WM_PHOTO_ACT_PALETTE, CTUI_WM_PHOTO_PAL_INFO);
  add(w, "&Color", "F6", CTUI_WM_PHOTO_ACT_PALETTE, CTUI_WM_PHOTO_PAL_COLOR);
  add(w, "&History", NULL, CTUI_WM_PHOTO_ACT_PALETTE,
      CTUI_WM_PHOTO_PAL_HISTORY);

  CTUI_WM_PHOTO_MLIST *h = &menubar->bar[7];
  add(h, "&Keyboard Shortcuts", "F1", CTUI_WM_PHOTO_ACT_KEYS, 0);
  add(h, "&About ctui-photo...", NULL, CTUI_WM_PHOTO_ACT_ABOUT, 0);

  for (int i = 0; i < CTUI_WM_PHOTO_MENUS; i++) {
    if (!menubar->bar[i].items) {
      return -1;
    }
  }

  return 0;
}

static void list_free(CTUI_WM_PHOTO_MLIST *masks) {
  for (int i = 0; i < masks->n; i++) {
    if (masks->items[i].sub) {
      list_free(masks->items[i].sub);
      free(masks->items[i].sub);
    }
  }

  free(masks->items);
  memset(masks, 0, sizeof *masks);
}

void ctui_wm_photo_menus_free(CTUI_WM_PHOTO_MENUBAR *menubar) {
  for (int i = 0; i < CTUI_WM_PHOTO_MENUS; i++) {
    list_free(&menubar->bar[i]);
  }

  free(menubar->items);
  memset(menubar, 0, sizeof *menubar);
  menubar->open = -1;
}

CTUI_WM_PHOTO_MLIST *ctui_wm_photo_menus_level(CTUI_WM_PHOTO_MENUBAR *menubar,
                                               int level) {
  if (menubar->open < 0 || level >= menubar->depth || level < 0) {
    return NULL;
  }

  CTUI_WM_PHOTO_MLIST *masks = &menubar->bar[menubar->open];
  for (int i = 0; i < level; i++) {
    int cur_at = menubar->cur[i];
    if (cur_at < 0 || cur_at >= masks->n || !masks->items[cur_at].sub) {
      return NULL;
    }

    masks = masks->items[cur_at].sub;
  }

  return masks;
}

static int usable(const CTUI_WM_PHOTO_MITEM *item) {
  return !(item->flags & (CTUI_WM_PHOTO_ITEM_SEP | CTUI_WM_PHOTO_ITEM_OFF));
}

/* the next usable item from i going dir (wrapping), or -1 */
static int next(const CTUI_WM_PHOTO_MLIST *masks, int i, int dir) {
  for (int k = 0; k < masks->n; k++) {
    i = (i + dir + masks->n) % masks->n;
    if (usable(&masks->items[i])) {
      return i;
    }
  }

  return -1;
}

void ctui_wm_photo_menus_open(CTUI_WM_PHOTO_MENUBAR *menubar, int i) {
  menubar->open = i;
  menubar->depth = 1;
  menubar->cur[0] = next(&menubar->bar[i], -1, 1);
  menubar->cur[1] = menubar->cur[2] = -1;
}

void ctui_wm_photo_menus_close(CTUI_WM_PHOTO_MENUBAR *menubar) {
  menubar->open = -1;
  menubar->depth = 0;
}

void ctui_wm_photo_menus_hover(CTUI_WM_PHOTO_MENUBAR *menubar, int slot,
                               int i) {
  CTUI_WM_PHOTO_MLIST *masks = ctui_wm_photo_menus_level(menubar, slot);
  if (!masks || i < 0 || i >= masks->n) {
    return;
  }

  menubar->cur[slot] = usable(&masks->items[i]) ? i : -1;
  menubar->depth = slot + 1;

  if (menubar->cur[slot] >= 0 && masks->items[i].sub &&
      slot + 1 < CTUI_WM_PHOTO_DEPTH) {
    menubar->depth = slot + 2;
    menubar->cur[slot + 1] = -1;
  }
}

int ctui_wm_photo_menus_pick(CTUI_WM_PHOTO_MENUBAR *menubar, int level, int i,
                             int *act, int *arg) {
  CTUI_WM_PHOTO_MLIST *masks = ctui_wm_photo_menus_level(menubar, level);
  if (!masks || i < 0 || i >= masks->n || !usable(&masks->items[i])) {
    return CTUI_WM_PHOTO_MENU_NONE;
  }

  if (masks->items[i].sub) {
    ctui_wm_photo_menus_hover(menubar, level, i);
    if (menubar->depth > level + 1) {
      menubar->cur[level + 1] = next(masks->items[i].sub, -1, 1);
    }

    return CTUI_WM_PHOTO_MENU_MOVED;
  }

  *act = masks->items[i].act;
  *arg = masks->items[i].arg;
  ctui_wm_photo_menus_close(menubar);

  return CTUI_WM_PHOTO_MENU_CHOSEN;
}

/* the title whose letter is `letter`, or -1 */
static int title_of(uint32_t letter) {
  for (int i = 0; i < CTUI_WM_PHOTO_MENUS; i++) {
    const char *found = strchr(TITLES[i], '&');
    if (found && letter < 128 &&
        tolower((unsigned char)found[1]) == tolower((int)letter)) {
      return i;
    }
  }

  return -1;
}

int ctui_wm_photo_menus_key(CTUI_WM_PHOTO_MENUBAR *menubar,
                            const CTUI_KEYPRESS_EVENT_DATA *keypress, int *act,
                            int *arg) {
  int alt = (keypress->mods & CTUI_MOD_ALT) != 0;
  if (menubar->open < 0) {
    if (keypress->type == CTUI_KEY_F10) {
      ctui_wm_photo_menus_open(menubar, 0);
      return CTUI_WM_PHOTO_MENU_MOVED;
    }

    if (alt && keypress->type == CTUI_KEY_CHAR) {
      int title_at = title_of(keypress->ch);
      if (title_at >= 0) {
        ctui_wm_photo_menus_open(menubar, title_at);
        return CTUI_WM_PHOTO_MENU_MOVED;
      }
    }

    return CTUI_WM_PHOTO_MENU_NONE;
  }

  int slot = menubar->depth - 1;
  CTUI_WM_PHOTO_MLIST *masks = ctui_wm_photo_menus_level(menubar, slot);

  if (!masks) {
    ctui_wm_photo_menus_close(menubar);
    return CTUI_WM_PHOTO_MENU_CLOSED;
  }

  switch (keypress->type) {
  case CTUI_KEY_ESC:
    if (slot > 0) {
      menubar->depth--;
      return CTUI_WM_PHOTO_MENU_MOVED;
    }

    ctui_wm_photo_menus_close(menubar);
    return CTUI_WM_PHOTO_MENU_CLOSED;
  case CTUI_KEY_UP:
  case CTUI_KEY_DOWN:
    menubar->cur[slot] =
        next(masks,
             menubar->cur[slot] < 0 ? (keypress->type == CTUI_KEY_UP ? 0 : -1)
                                    : menubar->cur[slot],
             keypress->type == CTUI_KEY_UP ? -1 : 1);
    return CTUI_WM_PHOTO_MENU_MOVED;
  case CTUI_KEY_RIGHT:
    if (menubar->cur[slot] >= 0 && masks->items[menubar->cur[slot]].sub &&
        slot + 1 < CTUI_WM_PHOTO_DEPTH) {
      return ctui_wm_photo_menus_pick(menubar, slot, menubar->cur[slot], act,
                                      arg);
    }

    ctui_wm_photo_menus_open(menubar,
                             (menubar->open + 1) % CTUI_WM_PHOTO_MENUS);
    return CTUI_WM_PHOTO_MENU_MOVED;
  case CTUI_KEY_LEFT:
    if (slot > 0) {
      menubar->depth--;
      return CTUI_WM_PHOTO_MENU_MOVED;
    }

    ctui_wm_photo_menus_open(menubar,
                             (menubar->open + CTUI_WM_PHOTO_MENUS - 1) %
                                 CTUI_WM_PHOTO_MENUS);
    return CTUI_WM_PHOTO_MENU_MOVED;
  case CTUI_KEY_ENTER:
    if (menubar->cur[slot] < 0) {
      return CTUI_WM_PHOTO_MENU_MOVED;
    }

    return ctui_wm_photo_menus_pick(menubar, slot, menubar->cur[slot], act,
                                    arg);
  case CTUI_KEY_F10:
    ctui_wm_photo_menus_close(menubar);
    return CTUI_WM_PHOTO_MENU_CLOSED;
  case CTUI_KEY_CHAR:
    if (alt) {
      int title_at = title_of(keypress->ch);
      if (title_at >= 0) {
        ctui_wm_photo_menus_open(menubar, title_at);
        return CTUI_WM_PHOTO_MENU_MOVED;
      }
    }

    /* an item's letter */
    for (int i = 0; i < masks->n; i++) {
      const char *found = strchr(masks->items[i].label, '&');
      while (found && found[1] == '&') {
        found = strchr(found + 2, '&');
      }

      if (found && usable(&masks->items[i]) && keypress->ch < 128 &&
          tolower((unsigned char)found[1]) == tolower((int)keypress->ch)) {
        menubar->cur[slot] = i;
        return ctui_wm_photo_menus_pick(menubar, slot, i, act, arg);
      }
    }

    return CTUI_WM_PHOTO_MENU_MOVED; /* eaten while open */
  default:
    return CTUI_WM_PHOTO_MENU_MOVED;
  }
}

void ctui_wm_photo_menus_label(const char *label, char *out, size_t cap,
                               int *letter) {
  size_t off = 0;
  int col = 0;

  *letter = -1;
  for (const char *text = label; *text && off + 1 < cap; text++) {
    if (*text == '&') {
      if (text[1] == '&') {
        out[off++] = '&';
        text++;
        col++;
        continue;
      }

      if (*letter < 0 && text[1]) {
        *letter = col;
      }

      continue;
    }

    out[off++] = *text;
    /* columns: a UTF-8 lead byte starts one */
    if (((unsigned char)*text & 0xc0) != 0x80) {
      col++;
    }
  }

  out[off] = '\0';
}

int ctui_wm_photo_menus_cols(const CTUI_WM_PHOTO_MLIST *masks) {
  int line_w = 0;
  int key_w = 0;

  for (int i = 0; i < masks->n; i++) {
    char title[80];
    int letter;
    ctui_wm_photo_menus_label(masks->items[i].label, title, sizeof title,
                              &letter);

    int w = 0;
    for (const char *text = title; *text; text++) {
      w += ((unsigned char)*text & 0xc0) != 0x80;
    }

    line_w = w > line_w ? w : line_w;
    int len = (int)strlen(masks->items[i].keys);

    key_w = len > key_w ? len : key_w;
  }

  /* mark column + label + gap + keys + submenu arrow */
  return 3 + line_w + (key_w ? key_w + 3 : 0) + 3;
}

static CTUI_WM_PHOTO_MITEM *find_in(CTUI_WM_PHOTO_MLIST *masks, int act,
                                    int arg) {
  for (int i = 0; i < masks->n; i++) {
    if (masks->items[i].act == act && masks->items[i].arg == arg) {
      return &masks->items[i];
    }

    if (masks->items[i].sub) {
      CTUI_WM_PHOTO_MITEM *item = find_in(masks->items[i].sub, act, arg);
      if (item) {
        return item;
      }
    }
  }

  return NULL;
}

CTUI_WM_PHOTO_MITEM *ctui_wm_photo_menus_find(CTUI_WM_PHOTO_MENUBAR *menubar,
                                              int act, int arg) {
  for (int i = 0; i < CTUI_WM_PHOTO_MENUS; i++) {
    CTUI_WM_PHOTO_MITEM *item = find_in(&menubar->bar[i], act, arg);
    if (item) {
      return item;
    }
  }

  return NULL;
}
