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

static const CTUI_TABLE_COLUMN PICK_COLUMNS[] = {
    {.title = "Name", .width = 22},
    {.title = "Description"},
};

static const char *pick_cell(void *ctx, int row, int col, char *scratch,
                             size_t cap) {
  SETTINGS_UI *ui = ctx;
  (void)scratch;
  (void)cap;
  const CTUI_WM_XKB_ITEM *it = &ui->pick.items[ui->pick.shown[row]];
  if (col == 0) {
    return it->name;
  }
  if (ui->pick.check == CTUI_WM_CHECK_XKB_OPTIONS && it->of) {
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
  return strcasestr(it->desc, f) || (it->of && strcasestr(it->of, f)) ? 3 : -1;
}

static void pick_filter(SETTINGS_UI *ui) {
  ui->pick.count = 0;
  for (int rank = 0; rank <= 3; rank++) {
    for (int i = 0; i < ui->pick.n; i++) {
      const CTUI_WM_XKB_ITEM *it = &ui->pick.items[i];
      if (ui->pick.check == CTUI_WM_CHECK_XKB_VARIANT &&
          (!it->of || strcmp(it->of, ui->pick.layout) != 0)) {
        continue;
      }
      if (pick_rank(it, ui->pick.filter_buf) == rank) {
        ui->pick.shown[ui->pick.count++] = i;
      }
    }
  }
  ui->pick.table.count = ui->pick.count;
  ctui_table_select(&ui->pick.table, 0);
}

/* the comma list's last item starts here: the one a pick replaces */
static char *last_item(char *list) {
  char *c = strrchr(list, ',');
  return c ? c + 1 : list;
}

void ctui_wm_settings_pick_open(SETTINGS_UI *ui, PAGE *p, int row) {
  const CTUI_WM_SETTING *s = &p->def->settings[row];
  if (!ui->xkb.n_layouts) {
    ctui_wm_settings_status(ui, 1,
                            "xkb's list of layouts isn't there (evdev.lst).");
    return;
  }
  ui->pick.page = p;
  ui->pick.row = row;
  ui->pick.check = s->check;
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
    snprintf(ui->pick.layout, sizeof ui->pick.layout, "%.*s", (int)len,
             lp ? lp : "");
    if (!ui->pick.layout[0]) {
      ctui_wm_settings_status(
          ui, 1, "Set the layout first: a variant is one of a layout's.");
      return;
    }
    ui->pick.items = ui->xkb.variants;
    ui->pick.n = ui->xkb.n_variants;
  } else if (s->check == CTUI_WM_CHECK_XKB_LAYOUT) {
    ui->pick.items = ui->xkb.layouts;
    ui->pick.n = ui->xkb.n_layouts;
  } else {
    ui->pick.items = ui->xkb.options;
    ui->pick.n = ui->xkb.n_options;
  }
  snprintf(ui->pick.title, sizeof ui->pick.title, " %s%s ",
           s->check == CTUI_WM_CHECK_XKB_LAYOUT    ? "Layouts"
           : s->check == CTUI_WM_CHECK_XKB_VARIANT ? "Variants of "
                                                   : "Options",
           s->check == CTUI_WM_CHECK_XKB_VARIANT ? ui->pick.layout : "");
  ui->pick.chosen = NULL;
  ctui_wm_settings_pick_show(ui, last_item(p->texts[row]));
}

/* the list in pick.items shown, the cursor on now */
void ctui_wm_settings_pick_show(SETTINGS_UI *ui, const char *now) {
  free(ui->pick.shown);
  ui->pick.shown = calloc((size_t)ui->pick.n + 1, sizeof *ui->pick.shown);
  ui->pick.filter = (CTUI_ENTRY){.buf = ui->pick.filter_buf,
                                 .cap = sizeof ui->pick.filter_buf,
                                 .placeholder = "type to filter",
                                 .style = &ui->sh.style};
  ctui_entry_clear(&ui->pick.filter);
  ui->pick.table = (CTUI_TABLE){.columns = PICK_COLUMNS,
                                .ctx = ui,
                                .column_count = 2,
                                .header = 1,
                                .sort_col = -1,
                                .cell = pick_cell,
                                .style = &ui->sh.style};
  pick_filter(ui);
  for (int i = 0; i < ui->pick.count; i++) {
    if (strcmp(ui->pick.items[ui->pick.shown[i]].name, now) == 0) {
      ctui_table_select(&ui->pick.table, i);
    }
  }
  ui->pick.open = 1;
}

void ctui_wm_settings_pick_close(SETTINGS_UI *ui) {
  ui->pick.open = 0;
  free(ui->pick.shown);
  ui->pick.shown = NULL;
}

static void pick_choose(SETTINGS_UI *ui) {
  if (ui->pick.count > 0 && ui->pick.chosen) {
    void (*chosen)(SETTINGS_UI *, const char *) = ui->pick.chosen;
    char name[64];
    snprintf(name, sizeof name, "%s",
             ui->pick.items[ui->pick.shown[ui->pick.table.selected]].name);
    ctui_wm_settings_pick_close(ui);
    chosen(ui, name);
    return;
  }
  if (ui->pick.count > 0) {
    PAGE *p = ui->pick.page;
    char *text = p->texts[ui->pick.row];
    char *at = last_item(text);
    const char *name =
        ui->pick.items[ui->pick.shown[ui->pick.table.selected]].name;
    snprintf(at, CTUI_WM_SET_TEXT_CAP - (size_t)(at - text), "%s", name);
    ctui_entry_set(&p->entries[ui->pick.row], text);
    ctui_wm_settings_changed(ui, p, ui->pick.row);
    ctui_wm_settings_status(ui, 0, "%s: %s (add another after a comma)",
                            p->def->settings[ui->pick.row].label, name);
  }
  ctui_wm_settings_pick_close(ui);
}

void ctui_wm_settings_pick_table_layout(CTUI_WIDGET *self,
                                        CTUI_COMPOSITOR *comp) {
  SETTINGS_UI *ui = SETTINGS_UI_OF(self, pick_table_w);
  (void)comp;
  self->x = ui->pick.x + 2;
  self->y = ui->pick.y + 3;
  self->w = ui->pick.w - 4;
  self->h = ui->pick.h - 5;
}

void ctui_wm_settings_pick_render(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  SETTINGS_UI *ui = self->widget_data;
  if (!ui->pick.open) {
    return;
  }
  const CTUI_STYLE *st = &ui->sh.style;
  ui->pick.w = self->w - 8 > 90 ? 90 : self->w - 8;
  ui->pick.h = self->h - 4;
  ui->pick.x = (self->w - ui->pick.w) / 2;
  ui->pick.y = 2;
  if (ui->pick.w < 20 || ui->pick.h < 6) {
    return;
  }
  ctui_wm_settings_draw_box(ui, self, comp, ui->pick.x, ui->pick.y, ui->pick.w,
                            ui->pick.h, ui->pick.title,
                            "enter pick \xc2\xb7 esc cancel");
  ctui_widget_puts(self, comp, ui->pick.y + 1, ui->pick.x + 2, "/", st->dim_fg,
                   st->bg);
  ctui_entry_draw(self, comp, ui->pick.y + 1, ui->pick.x + 4, ui->pick.w - 6,
                  &ui->pick.filter, 1);
  ctui_widget_init(&ui->pick_table_w, comp);
  ctui_wm_appshell_listbox(self, ui->pick.y + 3, ui->pick.x + 1, ui->pick.w - 2,
                           ui->pick.h - 5);
  ctui_widget_dispatch_render(&ui->pick_table_w, comp);
}

int ctui_wm_settings_pick_key(SETTINGS_UI *ui,
                              const CTUI_KEYPRESS_EVENT_DATA *kp) {
  switch (kp->type) {
  case CTUI_KEY_ESC:
    ctui_wm_settings_pick_close(ui);
    return 1;
  case CTUI_KEY_ENTER:
    pick_choose(ui);
    return 1;
  case CTUI_KEY_UP:
  case CTUI_KEY_DOWN:
  case CTUI_KEY_PGUP:
  case CTUI_KEY_PGDN:
    return ctui_table_key(&ui->pick.table, kp);
  default:
    if (ctui_entry_key(&ui->pick.filter, kp)) {
      pick_filter(ui);
    }
    return 1;
  }
}

int ctui_wm_settings_pick_mouse(SETTINGS_UI *ui,
                                const CTUI_MOUSE_EVENT_DATA *m) {
  int inside = m->col >= ui->pick.x && m->col < ui->pick.x + ui->pick.w &&
               m->row >= ui->pick.y && m->row < ui->pick.y + ui->pick.h;
  if (!inside && !ctui_scrollbar_held(m)) { /* not a thumb's drag */
    if (m->action == CTUI_MOUSE_PRESS) {
      ctui_wm_settings_pick_close(ui);
    }
    return 1;
  }
  int what = ctui_table_mouse(&ui->pick.table, &ui->pick_table_w, m);
  if (what == CTUI_TABLE_ACTIVATE) {
    pick_choose(ui);
  }
  return 1;
}
