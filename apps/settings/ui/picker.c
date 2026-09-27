/* ctui-settings' picker: a filtered list in a box over the page (xkb's
 * layouts, variants and options; apps, time zones, widget kinds)
 * (settings_internal.h) */
#define _GNU_SOURCE /* strcasestr, strcasecmp */

#include "settings_internal.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

/* --- the picker: xkb's list for a keyboard row --- */

PICKER g_pick;

static const CTUI_TABLE_COLUMN PICK_COLUMNS[] = {
    {.title = "Name", .width = 22},
    {.title = "Description"},
};

static const char *pick_cell(void *ctx, int row, int col, char *scratch,
                             size_t cap) {
  (void)ctx;
  (void)scratch;
  (void)cap;
  const CTUI_WM_XKB_ITEM *it = &g_pick.items[g_pick.shown[row]];
  if (col == 0) {
    return it->name;
  }
  if (g_pick.check == CTUI_WM_CHECK_XKB_OPTIONS && it->of) {
    snprintf(scratch, cap, "%s: %s", it->of, it->desc);
    return scratch;
  }
  return it->desc;
}

/* how well item i matches the filter: 0 its name exactly, 1 its name's
 * start, 2 inside its name, 3 its description (or group); -1 not */
static int pick_rank(const CTUI_WM_XKB_ITEM *it, const char *f) {
  if (!*f) {
    return 0;
  }
  const char *at = strcasestr(it->name, f);
  if (at) {
    return strcasecmp(it->name, f) == 0 ? 0 : at == it->name ? 1 : 2;
  }
  return strcasestr(it->desc, f) || (it->of && strcasestr(it->of, f)) ? 3
                                                                       : -1;
}

static void pick_filter(void) {
  g_pick.count = 0;
  for (int rank = 0; rank <= 3; rank++) {
    for (int i = 0; i < g_pick.n; i++) {
      const CTUI_WM_XKB_ITEM *it = &g_pick.items[i];
      if (g_pick.check == CTUI_WM_CHECK_XKB_VARIANT &&
          (!it->of || strcmp(it->of, g_pick.layout) != 0)) {
        continue;
      }
      if (pick_rank(it, g_pick.filter_buf) == rank) {
        g_pick.shown[g_pick.count++] = i;
      }
    }
  }
  g_pick.table.count = g_pick.count;
  ctui_table_select(&g_pick.table, 0);
}

/* the comma list's last item starts here: the one a pick replaces */
static char *last_item(char *list) {
  char *c = strrchr(list, ',');
  return c ? c + 1 : list;
}

void ctui_wm_settings_pick_open(PAGE *p, int row) {
  const CTUI_WM_SETTING *s = &p->def->settings[row];
  if (!g_xkb.n_layouts) {
    ctui_wm_settings_status(1,
                            "xkb's list of layouts isn't there (evdev.lst).");
    return;
  }
  g_pick.page = p;
  g_pick.row = row;
  g_pick.check = s->check;
  if (s->check == CTUI_WM_CHECK_XKB_VARIANT) {
    /* the variant for the layout at the same place in its list */
    int l = ctui_wm_settings_layout_row(p), k = 0;
    for (const char *c = p->texts[row]; *c; c++) {
      k += *c == ',';
    }
    const char *lp = l >= 0 ? p->texts[l] : "";
    for (int j = 0; j < k && lp; j++) {
      lp = strchr(lp, ',');
      lp = lp ? lp + 1 : NULL;
    }
    size_t len = lp ? strcspn(lp, ",") : 0;
    snprintf(g_pick.layout, sizeof g_pick.layout, "%.*s", (int)len,
             lp ? lp : "");
    if (!g_pick.layout[0]) {
      ctui_wm_settings_status(
          1, "Set the layout first: a variant is one of a layout's.");
      return;
    }
    g_pick.items = g_xkb.variants;
    g_pick.n = g_xkb.n_variants;
  } else if (s->check == CTUI_WM_CHECK_XKB_LAYOUT) {
    g_pick.items = g_xkb.layouts;
    g_pick.n = g_xkb.n_layouts;
  } else {
    g_pick.items = g_xkb.options;
    g_pick.n = g_xkb.n_options;
  }
  snprintf(g_pick.title, sizeof g_pick.title, " %s%s ",
           s->check == CTUI_WM_CHECK_XKB_LAYOUT    ? "Layouts"
           : s->check == CTUI_WM_CHECK_XKB_VARIANT ? "Variants of "
                                                   : "Options",
           s->check == CTUI_WM_CHECK_XKB_VARIANT ? g_pick.layout : "");
  g_pick.chosen = NULL;
  ctui_wm_settings_pick_show(last_item(p->texts[row]));
}

/* the list in g_pick.items shown, the cursor on now */
void ctui_wm_settings_pick_show(const char *now) {
  free(g_pick.shown);
  g_pick.shown = calloc((size_t)g_pick.n + 1, sizeof *g_pick.shown);
  g_pick.filter = (CTUI_ENTRY){.buf = g_pick.filter_buf,
                               .cap = sizeof g_pick.filter_buf,
                               .placeholder = "type to filter",
                               .style = &g_sh.style};
  ctui_entry_clear(&g_pick.filter);
  g_pick.table = (CTUI_TABLE){.columns = PICK_COLUMNS,
                              .column_count = 2,
                              .header = 1,
                              .sort_col = -1,
                              .cell = pick_cell,
                              .style = &g_sh.style};
  pick_filter();
  for (int i = 0; i < g_pick.count; i++) {
    if (strcmp(g_pick.items[g_pick.shown[i]].name, now) == 0) {
      ctui_table_select(&g_pick.table, i);
    }
  }
  g_pick.open = 1;
}

void ctui_wm_settings_pick_close(void) {
  g_pick.open = 0;
  free(g_pick.shown);
  g_pick.shown = NULL;
}

static void pick_choose(void) {
  if (g_pick.count > 0 && g_pick.chosen) {
    void (*chosen)(const char *) = g_pick.chosen;
    char name[64];
    snprintf(name, sizeof name, "%s",
             g_pick.items[g_pick.shown[g_pick.table.selected]].name);
    ctui_wm_settings_pick_close();
    chosen(name);
    return;
  }
  if (g_pick.count > 0) {
    PAGE *p = g_pick.page;
    char *text = p->texts[g_pick.row];
    char *at = last_item(text);
    const char *name = g_pick.items[g_pick.shown[g_pick.table.selected]].name;
    snprintf(at, CTUI_WM_SET_TEXT_CAP - (size_t)(at - text), "%s", name);
    ctui_entry_set(&p->entries[g_pick.row], text);
    ctui_wm_settings_changed(p, g_pick.row);
    ctui_wm_settings_status(0, "%s: %s (add another after a comma)",
                            p->def->settings[g_pick.row].label, name);
  }
  ctui_wm_settings_pick_close();
}

void ctui_wm_settings_pick_table_layout(CTUI_WIDGET *self,
                                        CTUI_COMPOSITOR *comp) {
  (void)comp;
  self->x = g_pick.x + 2;
  self->y = g_pick.y + 3;
  self->w = g_pick.w - 4;
  self->h = g_pick.h - 4;
}

void ctui_wm_settings_pick_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  if (!g_pick.open) {
    return;
  }
  const CTUI_STYLE *st = &g_sh.style;
  g_pick.w = self->w - 8 > 90 ? 90 : self->w - 8;
  g_pick.h = self->h - 4;
  g_pick.x = (self->w - g_pick.w) / 2;
  g_pick.y = 2;
  if (g_pick.w < 20 || g_pick.h < 6) {
    return;
  }
  ctui_wm_settings_draw_box(self, comp, g_pick.x, g_pick.y, g_pick.w, g_pick.h,
                            g_pick.title);
  ctui_widget_puts(self, comp, g_pick.y + 1, g_pick.x + 2, "/", st->dim_fg,
                   st->bg);
  ctui_entry_draw(self, comp, g_pick.y + 1, g_pick.x + 4, g_pick.w - 6,
                  &g_pick.filter, 1);
  const char *keys = " enter: pick · esc: cancel ";
  ctui_widget_puts_cut(self, comp, g_pick.y + g_pick.h - 1, g_pick.x + 2,
                       keys, g_pick.w - 4, st->dim_fg, st->bg);
  ctui_widget_init(&g_pick_table_w, comp);
  ctui_widget_dispatch_render(&g_pick_table_w, comp);
}

int ctui_wm_settings_pick_key(const CTUI_KEYPRESS_EVENT_DATA *kp) {
  switch (kp->type) {
  case CTUI_KEY_ESC:
    ctui_wm_settings_pick_close();
    return 1;
  case CTUI_KEY_ENTER:
    pick_choose();
    return 1;
  case CTUI_KEY_UP:
  case CTUI_KEY_DOWN:
  case CTUI_KEY_PGUP:
  case CTUI_KEY_PGDN:
    return ctui_table_key(&g_pick.table, kp);
  default:
    if (ctui_entry_key(&g_pick.filter, kp)) {
      pick_filter();
    }
    return 1;
  }
}

int ctui_wm_settings_pick_mouse(const CTUI_MOUSE_EVENT_DATA *m) {
  int inside = m->col >= g_pick.x && m->col < g_pick.x + g_pick.w &&
               m->row >= g_pick.y && m->row < g_pick.y + g_pick.h;
  if (!inside) {
    if (m->action == CTUI_MOUSE_PRESS) {
      ctui_wm_settings_pick_close();
    }
    return 1;
  }
  int what = ctui_table_mouse(&g_pick.table, &g_pick_table_w, m);
  if (what == CTUI_TABLE_ACTIVATE) {
    pick_choose();
  }
  return 1;
}
