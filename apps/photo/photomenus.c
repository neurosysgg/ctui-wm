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

static CTUI_WM_PHOTO_MITEM *add(CTUI_WM_PHOTO_MLIST *l, const char *label,
                                const char *keys, int act, int arg) {
  if (l->n == l->cap) {
    int cap = l->cap ? l->cap * 2 : 16;
    CTUI_WM_PHOTO_MITEM *ni = realloc(l->items, (size_t)cap * sizeof *ni);
    if (!ni) {
      return NULL;
    }
    l->items = ni;
    l->cap = cap;
  }
  CTUI_WM_PHOTO_MITEM *it = &l->items[l->n++];
  memset(it, 0, sizeof *it);
  snprintf(it->label, sizeof it->label, "%s", label ? label : "");
  snprintf(it->keys, sizeof it->keys, "%s", keys ? keys : "");
  it->act = act;
  it->arg = arg;
  if (!label) {
    it->flags = CTUI_WM_PHOTO_ITEM_SEP;
  }
  return it;
}

static void sep(CTUI_WM_PHOTO_MLIST *l) { add(l, NULL, NULL, 0, 0); }

static CTUI_WM_PHOTO_MLIST *submenu(CTUI_WM_PHOTO_MLIST *l, const char *label) {
  CTUI_WM_PHOTO_MLIST *sub = calloc(1, sizeof *sub);
  CTUI_WM_PHOTO_MITEM *it =
      sub ? add(l, label, NULL, CTUI_WM_PHOTO_ACT_SUBMENU, 0) : NULL;
  if (!it) {
    free(sub);
    return NULL;
  }
  it->sub = sub;
  return sub;
}

/* a catalog item into l (its index kept for ACT_ITEM) */
static int add_item(CTUI_WM_PHOTO_MENUBAR *m, CTUI_WM_PHOTO_MLIST *l,
                    CTUI_WM_PHOTO_ITEM *it, const char *keys) {
  if (it->sep) {
    sep(l);
    return 0;
  }
  CTUI_WM_PHOTO_ITEM **ni =
      realloc(m->items, (size_t)(m->nitems + 1) * sizeof *ni);
  if (!ni) {
    return -1;
  }
  m->items = ni;
  m->items[m->nitems] = it;
  /* '&' in a filter's label would read as its letter */
  char label[72];
  size_t o = 0;
  for (const char *s = it->label; *s && o + 2 < sizeof label; s++) {
    if (*s == '&') {
      label[o++] = '&';
    }
    label[o++] = *s;
  }
  label[o] = '\0';
  return add(l, label, keys, CTUI_WM_PHOTO_ACT_ITEM, m->nitems++) ? 0 : -1;
}

/* Photoshop's shortcuts for the adjustments that have one */
static const char *adjust_keys(const char *id) {
  static const struct {
    const char *id, *keys;
  } K[] = {{"levels", "Ctrl+L"},           {"curves", "Ctrl+M"},
           {"autoLevels", "Ctrl+Shift+L"}, {"hueSaturation", "Ctrl+U"},
           {"colorBalance", "Ctrl+B"},     {"blackWhite", "Ctrl+Alt+Shift+B"},
           {"invert", "Ctrl+I"},           {"desaturate", "Ctrl+Shift+U"}};
  for (size_t i = 0; i < sizeof K / sizeof *K; i++) {
    if (!strcmp(K[i].id, id)) {
      return K[i].keys;
    }
  }
  return NULL;
}

int ctui_wm_photo_menus_build(CTUI_WM_PHOTO_MENUBAR *m,
                              CTUI_WM_PHOTO_CATALOG *c) {
  memset(m, 0, sizeof *m);
  m->open = -1;
  CTUI_WM_PHOTO_MLIST *f = &m->bar[0];
  add(f, "&New...", "Ctrl+N", CTUI_WM_PHOTO_ACT_NEW, 0);
  add(f, "&Open...", "Ctrl+O", CTUI_WM_PHOTO_ACT_OPEN, 0);
  add(f, "Re&vert", "F12", CTUI_WM_PHOTO_ACT_REVERT, 0);
  sep(f);
  add(f, "&Save", "Ctrl+S", CTUI_WM_PHOTO_ACT_SAVE, 0);
  add(f, "Save &As...", "Ctrl+Shift+S", CTUI_WM_PHOTO_ACT_SAVE_AS, 0);
  sep(f);
  add(f, "E&xit", "Ctrl+Q", CTUI_WM_PHOTO_ACT_QUIT, 0);

  CTUI_WM_PHOTO_MLIST *e = &m->bar[1];
  add(e, "&Undo", "Ctrl+Z", CTUI_WM_PHOTO_ACT_UNDO, 0);
  add(e, "Step For&ward", "Ctrl+Shift+Z", CTUI_WM_PHOTO_ACT_STEP_FWD, 0);
  add(e, "Step &Backward", "Ctrl+Alt+Z", CTUI_WM_PHOTO_ACT_STEP_BACK, 0);
  sep(e);
  add(e, "Cu&t", "Ctrl+X", CTUI_WM_PHOTO_ACT_CUT, 0);
  add(e, "&Copy", "Ctrl+C", CTUI_WM_PHOTO_ACT_COPY, 0);
  add(e, "&Paste", "Ctrl+V", CTUI_WM_PHOTO_ACT_PASTE, 0);
  sep(e);
  add(e, "&Fill...", "Shift+F5", CTUI_WM_PHOTO_ACT_FILL, 0);
  add(e, "Content-&Aware Fill", NULL, CTUI_WM_PHOTO_ACT_FILL_AWARE, 0);
  add(e, "C&lear", "Del", CTUI_WM_PHOTO_ACT_CLEAR, 0);

  CTUI_WM_PHOTO_MLIST *im = &m->bar[2];
  CTUI_WM_PHOTO_MLIST *adj = submenu(im, "&Adjustments");
  if (!adj) {
    return -1;
  }
  for (int i = 0; i < c->nadjust; i++) {
    if (add_item(m, adj, &c->adjust[i], adjust_keys(c->adjust[i].id)) != 0) {
      return -1;
    }
  }
  sep(im);
  add(im, "Camera &Raw...", "Ctrl+Shift+A", CTUI_WM_PHOTO_ACT_CAMERA_RAW, 0);
  sep(im);
  add(im, "&Image Size...", "Ctrl+Alt+I", CTUI_WM_PHOTO_ACT_IMAGE_SIZE, 0);
  add(im, "Can&vas Size...", "Ctrl+Alt+C", CTUI_WM_PHOTO_ACT_CANVAS_SIZE, 0);
  CTUI_WM_PHOTO_MLIST *rot = submenu(im, "Rotate &Canvas");
  if (!rot) {
    return -1;
  }
  add(rot, "&180°", NULL, CTUI_WM_PHOTO_ACT_ROTATE, 0);
  add(rot, "90° &CW", NULL, CTUI_WM_PHOTO_ACT_ROTATE, 1);
  add(rot, "90° CC&W", NULL, CTUI_WM_PHOTO_ACT_ROTATE, 2);
  sep(rot);
  add(rot, "Flip &Horizontal", NULL, CTUI_WM_PHOTO_ACT_ROTATE, 3);
  add(rot, "Flip &Vertical", NULL, CTUI_WM_PHOTO_ACT_ROTATE, 4);
  add(im, "C&rop", NULL, CTUI_WM_PHOTO_ACT_CROP, 0);

  CTUI_WM_PHOTO_MLIST *s = &m->bar[3];
  add(s, "&All", "Ctrl+A", CTUI_WM_PHOTO_ACT_SELECT_ALL, 0);
  add(s, "&Deselect", "Ctrl+D", CTUI_WM_PHOTO_ACT_DESELECT, 0);
  add(s, "&Reselect", "Ctrl+Shift+D", CTUI_WM_PHOTO_ACT_RESELECT, 0);
  add(s, "&Inverse", "Ctrl+Shift+I", CTUI_WM_PHOTO_ACT_INVERSE, 0);
  sep(s);
  add(s, "S&ubject", NULL, CTUI_WM_PHOTO_ACT_SUBJECT, 0);
  add(s, "S&ky", NULL, CTUI_WM_PHOTO_ACT_SKY, 0);
  sep(s);
  CTUI_WM_PHOTO_MLIST *mod = submenu(s, "&Modify");
  if (!mod) {
    return -1;
  }
  add(mod, "&Border...", NULL, CTUI_WM_PHOTO_ACT_MODIFY, 0);
  add(mod, "&Smooth...", NULL, CTUI_WM_PHOTO_ACT_MODIFY, 1);
  add(mod, "&Expand...", NULL, CTUI_WM_PHOTO_ACT_MODIFY, 2);
  add(mod, "&Contract...", NULL, CTUI_WM_PHOTO_ACT_MODIFY, 3);
  add(mod, "&Feather...", "Shift+F6", CTUI_WM_PHOTO_ACT_MODIFY, 4);

  CTUI_WM_PHOTO_MLIST *fl = &m->bar[4];
  add(fl, "Last Filter", "Ctrl+F", CTUI_WM_PHOTO_ACT_LAST_FILTER, 0);
  sep(fl);
  add(fl, "Camera Raw &Filter...", "Ctrl+Shift+A", CTUI_WM_PHOTO_ACT_CAMERA_RAW,
      0);
  sep(fl);
  for (int i = 0; i < c->nfilters; i++) {
    char t[40];
    snprintf(t, sizeof t, "%s", c->filters[i].name);
    CTUI_WM_PHOTO_MLIST *sub = submenu(fl, t);
    if (!sub) {
      return -1;
    }
    for (int k = 0; k < c->filters[i].n; k++) {
      if (add_item(m, sub, &c->filters[i].items[k], NULL) != 0) {
        return -1;
      }
    }
  }

  CTUI_WM_PHOTO_MLIST *v = &m->bar[5];
  add(v, "Zoom &In", "Ctrl++", CTUI_WM_PHOTO_ACT_ZOOM_IN, 0);
  add(v, "Zoom &Out", "Ctrl+-", CTUI_WM_PHOTO_ACT_ZOOM_OUT, 0);
  add(v, "&Fit on Screen", "Ctrl+0", CTUI_WM_PHOTO_ACT_FIT, 0);
  add(v, "&Actual Pixels", "Ctrl+1", CTUI_WM_PHOTO_ACT_ACTUAL, 0);
  sep(v);
  add(v, "Selection &Edges", "Ctrl+H", CTUI_WM_PHOTO_ACT_EDGES, 0);

  CTUI_WM_PHOTO_MLIST *w = &m->bar[6];
  add(w, "&Navigator", NULL, CTUI_WM_PHOTO_ACT_PALETTE,
      CTUI_WM_PHOTO_PAL_NAVIGATOR);
  add(w, "&Info", "F8", CTUI_WM_PHOTO_ACT_PALETTE, CTUI_WM_PHOTO_PAL_INFO);
  add(w, "&Color", "F6", CTUI_WM_PHOTO_ACT_PALETTE, CTUI_WM_PHOTO_PAL_COLOR);
  add(w, "&History", NULL, CTUI_WM_PHOTO_ACT_PALETTE,
      CTUI_WM_PHOTO_PAL_HISTORY);

  CTUI_WM_PHOTO_MLIST *h = &m->bar[7];
  add(h, "&Keyboard Shortcuts", "F1", CTUI_WM_PHOTO_ACT_KEYS, 0);
  add(h, "&About ctui-photo...", NULL, CTUI_WM_PHOTO_ACT_ABOUT, 0);
  for (int i = 0; i < CTUI_WM_PHOTO_MENUS; i++) {
    if (!m->bar[i].items) {
      return -1;
    }
  }
  return 0;
}

static void list_free(CTUI_WM_PHOTO_MLIST *l) {
  for (int i = 0; i < l->n; i++) {
    if (l->items[i].sub) {
      list_free(l->items[i].sub);
      free(l->items[i].sub);
    }
  }
  free(l->items);
  memset(l, 0, sizeof *l);
}

void ctui_wm_photo_menus_free(CTUI_WM_PHOTO_MENUBAR *m) {
  for (int i = 0; i < CTUI_WM_PHOTO_MENUS; i++) {
    list_free(&m->bar[i]);
  }
  free(m->items);
  memset(m, 0, sizeof *m);
  m->open = -1;
}

CTUI_WM_PHOTO_MLIST *ctui_wm_photo_menus_level(CTUI_WM_PHOTO_MENUBAR *m,
                                               int k) {
  if (m->open < 0 || k >= m->depth || k < 0) {
    return NULL;
  }
  CTUI_WM_PHOTO_MLIST *l = &m->bar[m->open];
  for (int i = 0; i < k; i++) {
    int c = m->cur[i];
    if (c < 0 || c >= l->n || !l->items[c].sub) {
      return NULL;
    }
    l = l->items[c].sub;
  }
  return l;
}

static int usable(const CTUI_WM_PHOTO_MITEM *it) {
  return !(it->flags & (CTUI_WM_PHOTO_ITEM_SEP | CTUI_WM_PHOTO_ITEM_OFF));
}

/* the next usable item from i going dir (wrapping), or -1 */
static int next(const CTUI_WM_PHOTO_MLIST *l, int i, int dir) {
  for (int k = 0; k < l->n; k++) {
    i = (i + dir + l->n) % l->n;
    if (usable(&l->items[i])) {
      return i;
    }
  }
  return -1;
}

void ctui_wm_photo_menus_open(CTUI_WM_PHOTO_MENUBAR *m, int i) {
  m->open = i;
  m->depth = 1;
  m->cur[0] = next(&m->bar[i], -1, 1);
  m->cur[1] = m->cur[2] = -1;
}

void ctui_wm_photo_menus_close(CTUI_WM_PHOTO_MENUBAR *m) {
  m->open = -1;
  m->depth = 0;
}

void ctui_wm_photo_menus_hover(CTUI_WM_PHOTO_MENUBAR *m, int k, int i) {
  CTUI_WM_PHOTO_MLIST *l = ctui_wm_photo_menus_level(m, k);
  if (!l || i < 0 || i >= l->n) {
    return;
  }
  m->cur[k] = usable(&l->items[i]) ? i : -1;
  m->depth = k + 1;
  if (m->cur[k] >= 0 && l->items[i].sub && k + 1 < CTUI_WM_PHOTO_DEPTH) {
    m->depth = k + 2;
    m->cur[k + 1] = -1;
  }
}

int ctui_wm_photo_menus_pick(CTUI_WM_PHOTO_MENUBAR *m, int k, int i, int *act,
                             int *arg) {
  CTUI_WM_PHOTO_MLIST *l = ctui_wm_photo_menus_level(m, k);
  if (!l || i < 0 || i >= l->n || !usable(&l->items[i])) {
    return CTUI_WM_PHOTO_MENU_NONE;
  }
  if (l->items[i].sub) {
    ctui_wm_photo_menus_hover(m, k, i);
    if (m->depth > k + 1) {
      m->cur[k + 1] = next(l->items[i].sub, -1, 1);
    }
    return CTUI_WM_PHOTO_MENU_MOVED;
  }
  *act = l->items[i].act;
  *arg = l->items[i].arg;
  ctui_wm_photo_menus_close(m);
  return CTUI_WM_PHOTO_MENU_CHOSEN;
}

/* the title whose letter is c, or -1 */
static int title_of(uint32_t c) {
  for (int i = 0; i < CTUI_WM_PHOTO_MENUS; i++) {
    const char *a = strchr(TITLES[i], '&');
    if (a && c < 128 && tolower((unsigned char)a[1]) == tolower((int)c)) {
      return i;
    }
  }
  return -1;
}

int ctui_wm_photo_menus_key(CTUI_WM_PHOTO_MENUBAR *m,
                            const CTUI_KEYPRESS_EVENT_DATA *kp, int *act,
                            int *arg) {
  int alt = (kp->mods & CTUI_MOD_ALT) != 0;
  if (m->open < 0) {
    if (kp->type == CTUI_KEY_F10) {
      ctui_wm_photo_menus_open(m, 0);
      return CTUI_WM_PHOTO_MENU_MOVED;
    }
    if (alt && kp->type == CTUI_KEY_CHAR) {
      int t = title_of(kp->ch);
      if (t >= 0) {
        ctui_wm_photo_menus_open(m, t);
        return CTUI_WM_PHOTO_MENU_MOVED;
      }
    }
    return CTUI_WM_PHOTO_MENU_NONE;
  }
  int k = m->depth - 1;
  CTUI_WM_PHOTO_MLIST *l = ctui_wm_photo_menus_level(m, k);
  if (!l) {
    ctui_wm_photo_menus_close(m);
    return CTUI_WM_PHOTO_MENU_CLOSED;
  }
  switch (kp->type) {
  case CTUI_KEY_ESC:
    if (k > 0) {
      m->depth--;
      return CTUI_WM_PHOTO_MENU_MOVED;
    }
    ctui_wm_photo_menus_close(m);
    return CTUI_WM_PHOTO_MENU_CLOSED;
  case CTUI_KEY_UP:
  case CTUI_KEY_DOWN:
    m->cur[k] =
        next(l, m->cur[k] < 0 ? (kp->type == CTUI_KEY_UP ? 0 : -1) : m->cur[k],
             kp->type == CTUI_KEY_UP ? -1 : 1);
    return CTUI_WM_PHOTO_MENU_MOVED;
  case CTUI_KEY_RIGHT:
    if (m->cur[k] >= 0 && l->items[m->cur[k]].sub &&
        k + 1 < CTUI_WM_PHOTO_DEPTH) {
      return ctui_wm_photo_menus_pick(m, k, m->cur[k], act, arg);
    }
    ctui_wm_photo_menus_open(m, (m->open + 1) % CTUI_WM_PHOTO_MENUS);
    return CTUI_WM_PHOTO_MENU_MOVED;
  case CTUI_KEY_LEFT:
    if (k > 0) {
      m->depth--;
      return CTUI_WM_PHOTO_MENU_MOVED;
    }
    ctui_wm_photo_menus_open(m, (m->open + CTUI_WM_PHOTO_MENUS - 1) %
                                    CTUI_WM_PHOTO_MENUS);
    return CTUI_WM_PHOTO_MENU_MOVED;
  case CTUI_KEY_ENTER:
    if (m->cur[k] < 0) {
      return CTUI_WM_PHOTO_MENU_MOVED;
    }
    return ctui_wm_photo_menus_pick(m, k, m->cur[k], act, arg);
  case CTUI_KEY_F10:
    ctui_wm_photo_menus_close(m);
    return CTUI_WM_PHOTO_MENU_CLOSED;
  case CTUI_KEY_CHAR:
    if (alt) {
      int t = title_of(kp->ch);
      if (t >= 0) {
        ctui_wm_photo_menus_open(m, t);
        return CTUI_WM_PHOTO_MENU_MOVED;
      }
    }
    /* an item's letter */
    for (int i = 0; i < l->n; i++) {
      const char *a = strchr(l->items[i].label, '&');
      while (a && a[1] == '&') {
        a = strchr(a + 2, '&');
      }
      if (a && usable(&l->items[i]) && kp->ch < 128 &&
          tolower((unsigned char)a[1]) == tolower((int)kp->ch)) {
        m->cur[k] = i;
        return ctui_wm_photo_menus_pick(m, k, i, act, arg);
      }
    }
    return CTUI_WM_PHOTO_MENU_MOVED; /* eaten while open */
  default:
    return CTUI_WM_PHOTO_MENU_MOVED;
  }
}

void ctui_wm_photo_menus_label(const char *label, char *out, size_t cap,
                               int *letter) {
  size_t o = 0;
  int col = 0;
  *letter = -1;
  for (const char *s = label; *s && o + 1 < cap; s++) {
    if (*s == '&') {
      if (s[1] == '&') {
        out[o++] = '&';
        s++;
        col++;
        continue;
      }
      if (*letter < 0 && s[1]) {
        *letter = col;
      }
      continue;
    }
    out[o++] = *s;
    /* columns: a UTF-8 lead byte starts one */
    if (((unsigned char)*s & 0xc0) != 0x80) {
      col++;
    }
  }
  out[o] = '\0';
}

int ctui_wm_photo_menus_cols(const CTUI_WM_PHOTO_MLIST *l) {
  int lw = 0, kw = 0;
  for (int i = 0; i < l->n; i++) {
    char t[80];
    int letter;
    ctui_wm_photo_menus_label(l->items[i].label, t, sizeof t, &letter);
    int w = 0;
    for (const char *s = t; *s; s++) {
      w += ((unsigned char)*s & 0xc0) != 0x80;
    }
    lw = w > lw ? w : lw;
    int k = (int)strlen(l->items[i].keys);
    kw = k > kw ? k : kw;
  }
  /* mark column + label + gap + keys + submenu arrow */
  return 3 + lw + (kw ? kw + 3 : 0) + 3;
}

static CTUI_WM_PHOTO_MITEM *find_in(CTUI_WM_PHOTO_MLIST *l, int act, int arg) {
  for (int i = 0; i < l->n; i++) {
    if (l->items[i].act == act && l->items[i].arg == arg) {
      return &l->items[i];
    }
    if (l->items[i].sub) {
      CTUI_WM_PHOTO_MITEM *f = find_in(l->items[i].sub, act, arg);
      if (f) {
        return f;
      }
    }
  }
  return NULL;
}

CTUI_WM_PHOTO_MITEM *ctui_wm_photo_menus_find(CTUI_WM_PHOTO_MENUBAR *m, int act,
                                              int arg) {
  for (int i = 0; i < CTUI_WM_PHOTO_MENUS; i++) {
    CTUI_WM_PHOTO_MITEM *f = find_in(&m->bar[i], act, arg);
    if (f) {
      return f;
    }
  }
  return NULL;
}
