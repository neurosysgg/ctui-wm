/* the system tray host, its menus, and the icon cache */
#define _GNU_SOURCE

#include "super/super_internal.h"

#include "look/filter.h"
#include "look/lookconf.h"

#include <math.h>

/* --- the system tray host --- */

void ctui_wm_super_set_path(char **field, const char *path) {
  if (path ? *field && strcmp(*field, path) == 0 : !*field) {
    return;
  }
  free(*field);
  *field = path ? strdup(path) : NULL;
}

/* each item's PNG: its pixmap, else its icon name */
static void tray_icons(SUPER *sv) {
  for (int i = 0; i < sv->tray.count; i++) {
    CTUI_WM_TRAY_ITEM *item = &sv->tray.items[i];
    const char *path =
        item->pixmap
            ? ctui_wm_icons_pixmap(ctui_wm_super_icons(sv), item->pixmap,
                                   item->pixmap_w, item->pixmap_h)
            : NULL;
    if (!path && item->icon && item->icon[0]) {
      path = ctui_wm_icons_name(ctui_wm_super_icons(sv), item->icon,
                                item->icon_theme_path);
    }
    ctui_wm_super_set_path(&item->icon_path,
                           ctui_wm_icons_filtered(ctui_wm_super_icons(sv), path,
                                                  item->icon && item->icon[0]
                                                      ? item->icon
                                                      : item->id));
  }
}

void ctui_wm_super_tray_send(SUPER *sv, int client) {
  tray_icons(sv);
  CTUI_WM_BUF b = {0};
  ctui_wm_tray_json(&sv->tray, &b);
  if (client < 0) {
    ctui_wm_hub_broadcast(sv->hub, "tray", b.s);
  } else {
    ctui_wm_hub_send(sv->hub, client, b.s);
  }
  free(b.s);
}

static void tray_changed(CTUI_WM_TRAY *t, void *userdata) {
  SUPER *sv = userdata;
  /* an item that's gone takes its open menu with it */
  if (sv->menu.open && !ctui_wm_tray_find(t, sv->menu.key)) {
    ctui_wm_menu_close(&sv->menu);
  }
  ctui_wm_super_tray_send(sv, -1);
}

/* --- the tray menu --- */

/* each entry's PNG (icon-data, else icon-name in the tray item's own icon
 * dir, then the theme); returns how many are still being looked up */
static int menu_icons(SUPER *sv, CTUI_WM_MENU_NODE *node, const char *dir) {
  int owed = 0;
  for (int i = 0; i < node->count; i++) {
    CTUI_WM_MENU_NODE *c = &node->children[i];
    owed += menu_icons(sv, c, dir);
    if (c->icon_path || (!c->icon_name && !c->icon_data)) {
      continue;
    }
    CTUI_WM_ICONS *ic = ctui_wm_super_icons(sv);
    const char *path =
        c->icon_data ? ctui_wm_icons_png(ic, c->icon_data, c->icon_len) : NULL;
    if (!path && c->icon_name) {
      path = ctui_wm_icons_name(ic, c->icon_name, dir);
    }
    path = ctui_wm_icons_filtered(ic, path, c->icon_name);
    if (path || ctui_wm_icons_idle(ic)) {
      c->icon_path = strdup(path ? path : "");
    } else {
      owed++;
    }
  }
  return owed;
}

/* the open menu's icons, as far as they're known (icons_changed sends it
 * again when a lookup ends); how many are still to come */
static int menu_icons_resolve(SUPER *sv) {
  if (!sv->menu.open) {
    return 0;
  }
  const CTUI_WM_TRAY_ITEM *item =
      sv->tray_on && sv->menu.key ? ctui_wm_tray_find(&sv->tray, sv->menu.key)
                                  : NULL;
  return menu_icons(sv, &sv->menu.root, item ? item->icon_theme_path : NULL);
}

void ctui_wm_super_menu_send(SUPER *sv, int client) {
  menu_icons_resolve(sv);
  CTUI_WM_BUF b = {0};
  ctui_wm_menu_json(&sv->menu, &b);
  if (client < 0) {
    ctui_wm_hub_broadcast(sv->hub, "menu", b.s);
  } else {
    ctui_wm_hub_send(sv->hub, client, b.s);
  }
  free(b.s);
}

void ctui_wm_super_menu_changed(CTUI_WM_MENU *m, void *userdata) {
  (void)m;
  ctui_wm_super_menu_send(userdata, -1);
  ctui_wm_super_start_state(userdata, -1); /* the start button's pressed */
}

/* where a click that may open a menu was: {"zone", "col", "row"?, "cols",
 * "rows", "xpixel", "ypixel"} from the widget */
void ctui_wm_super_menu_click_from(SUPER *sv, const CTUI_WM_JSON *msg) {
  const char *zone = ctui_wm_json_str(ctui_wm_json_get(msg, "zone"), "");
  if (sscanf(zone, "%63[^/]/%63s", sv->click.screen, sv->click.zone) != 2) {
    sv->click.screen[0] = sv->click.zone[0] = '\0';
  }
  sv->click.col = ctui_wm_json_int(ctui_wm_json_get(msg, "col"), 0);
  sv->click.row = ctui_wm_json_int(ctui_wm_json_get(msg, "row"), -1);
  sv->click.cols = ctui_wm_json_int(ctui_wm_json_get(msg, "cols"), 0);
  sv->click.rows = ctui_wm_json_int(ctui_wm_json_get(msg, "rows"), 0);
  sv->click.xpixel = ctui_wm_json_int(ctui_wm_json_get(msg, "xpixel"), 0);
  sv->click.ypixel = ctui_wm_json_int(ctui_wm_json_get(msg, "ypixel"), 0);
}

int ctui_wm_super_menu_anchor(SUPER *sv, const char *key) {
  sv->menu.changed = ctui_wm_super_menu_changed;
  sv->menu.userdata = sv;
  sv->menu_center = 0;
  /* clicking the item whose menu is open closes it -- whichever of the
   * click and the popup's focus-out reaches us first */
  if (sv->menu.open && strcmp(sv->menu.key, key) == 0) {
    ctui_wm_menu_close(&sv->menu);
    return -1;
  }
  if (strcmp(sv->menu_closed_key, key) == 0 &&
      ctui_wm_super_now_ms() - sv->menu_closed_at < 500) {
    return -1;
  }
  const CHILD *host =
      ctui_wm_super_find_child(sv, sv->click.screen, sv->click.zone);
  if (!host) {
    ctui_logf(E_WRN,
              "[CTUI_WM:SUPER] - menu of %s: no zone %s/%s to show "
              "it at\n",
              key, sv->click.screen, sv->click.zone);
    return -1;
  }
  /* the zone's cell height in logical px (kitty reports device px),
   * rounded up: rounded down, a menu over a bottom bar covers its top */
  int rows = sv->click.rows > 0 ? sv->click.rows : 1;
  int cell_h = sv->click.ypixel > 0
                   ? (int)ceil(sv->click.ypixel / host->out_scale / rows)
                   : host->rect.h / rows;
  sv->menu.cell_h = cell_h > 0 ? cell_h : 16;
  if (sv->click.row >= 0 && rows > 2) {
    /* a tall zone (a window list): at the clicked row, below it in the
     * upper half, else above */
    sv->menu.up = sv->click.row >= rows / 2;
    sv->menu.anchor_y =
        host->rect.y + (sv->click.row + !sv->menu.up) * sv->menu.cell_h;
  } else {
    /* a zone in the upper half gets the menu below it, else above */
    sv->menu.up = host->rect.y + host->rect.h / 2 > host->out_h / 2;
    sv->menu.anchor_y =
        sv->menu.up ? host->rect.y : host->rect.y + host->rect.h;
  }
  sv->menu_not_before = 0;
  return 0;
}

/* the tray host wants item's menu shown (a click on the tray widget) */
static void tray_menu(CTUI_WM_TRAY *t, CTUI_WM_TRAY_ITEM *item,
                      void *userdata) {
  (void)t;
  SUPER *sv = userdata;
  if (ctui_wm_super_menu_anchor(sv, item->key) != 0) {
    return;
  }
  sv->menu.clicked = NULL;
  ctui_wm_menu_open(&sv->menu, sv->bus, item->key,
                    item->title && item->title[0] ? item->title : item->id,
                    item->service, item->menu);
}

/* the menu popup: under/over the click, as wide as the widest label; or
 * one a key opened centered, a quarter down (no click to know the cell
 * size from, so a width in px, like the switcher's) */
static void menu_launch(SUPER *sv) {
  const CHILD *host =
      sv->menu_center
          ? ctui_wm_super_overlay_host(sv, sv->menu_screen[0] ? sv->menu_screen
                                                              : NULL)
          : ctui_wm_super_find_child(sv, sv->click.screen, sv->click.zone);
  if (!host) {
    ctui_wm_menu_close(&sv->menu);
    return;
  }
  /* placed by the zone clicked, but a terminal zone's kitty doesn't host
   * it: its strips would see the popup in their `ls` */
  const CHILD *in = host;
  if (!sv->menu_center && host->cfg &&
      strcmp(
          ctui_wm_json_str(ctui_wm_json_get(host->cfg->content, "widget"), ""),
          "terminal") == 0) {
    in = ctui_wm_super_overlay_host(sv, host->screen);
    in = in ? in : host;
  }
  int cols, lines;
  ctui_wm_menu_size(&sv->menu, &cols, &lines);
  cols += sv->cfg->popups.cols;
  lines += sv->cfg->popups.rows;
  char output[80], left[32], top[32], columns[32], nlines[32];
  snprintf(output, sizeof output, "output-name=%s", host->screen);
  if (sv->menu_center == 2) {
    int width = 260 < host->out_w ? 260 : host->out_w;
    int x = sv->menu_x + width > host->out_w ? host->out_w - width : sv->menu_x;
    snprintf(left, sizeof left, "margin-left=%d", x > 0 ? x : 0);
    snprintf(top, sizeof top, "margin-top=%d", sv->menu_y > 0 ? sv->menu_y : 0);
    snprintf(columns, sizeof columns, "columns=%dpx", width);
  } else if (sv->menu_center) {
    int width = host->out_w * 16 / 100;
    width = width > 260 ? width : 260;
    width = width < host->out_w ? width : host->out_w;
    snprintf(left, sizeof left, "margin-left=%d", (host->out_w - width) / 2);
    snprintf(top, sizeof top, "margin-top=%d", host->out_h / 4);
    snprintf(columns, sizeof columns, "columns=%dpx", width);
  } else {
    int max_lines = host->out_h / sv->menu.cell_h - 2;
    if (lines > max_lines) {
      lines = max_lines > 1 ? max_lines : 1;
    }
    int zcols = sv->click.cols > 0 ? sv->click.cols : 1;
    int cell_w = sv->click.xpixel > 0
                     ? (int)ceil(sv->click.xpixel / host->out_scale / zcols)
                     : host->rect.w / zcols;
    int x = host->rect.x + sv->click.col * cell_w;
    if (x + cols * cell_w > host->out_w) {
      x = host->out_w - cols * cell_w;
    }
    int y = sv->menu.up ? sv->menu.anchor_y - lines * sv->menu.cell_h
                        : sv->menu.anchor_y;
    snprintf(left, sizeof left, "margin-left=%d", x > 0 ? x : 0);
    snprintf(top, sizeof top, "margin-top=%d", y > 0 ? y : 0);
    snprintf(columns, sizeof columns, "columns=%d", cols);
  }
  snprintf(nlines, sizeof nlines, "lines=%d", lines);
  /* on-demand: the popup focuses itself, so the keyboard works and a
   * click anywhere else takes the focus away (which closes it) */
  const char *panel[] = {"edge=none",
                         "layer=overlay",
                         "focus-policy=on-demand",
                         output,
                         left,
                         top,
                         columns,
                         nlines,
                         NULL};
  /* "tooltip" is the closest KWin namespace to a menu (it has none for
   * popup menus); without one the menu would be a Normal window */
  int ok = ctui_wm_super_overlay_launch(sv, in, "menu", "tooltip", panel, 1);
  sv->menu_not_before = ctui_wm_super_now_ms() + (ok ? 3000 : 1000);
}

void ctui_wm_super_menu_check(SUPER *sv) {
  if (sv->menu.open && sv->menu.loaded &&
      ctui_wm_hub_count(sv->hub, "menu") == 0 &&
      ctui_wm_super_now_ms() >= sv->menu_not_before) {
    menu_launch(sv);
  }
}

/* {"cmd": "menu", "action": "click"|"show"|"close", "gen", "id"} from the
 * popup; one about an older menu is dropped */
void ctui_wm_super_menu_command(SUPER *sv, int client,
                                const CTUI_WM_JSON *msg) {
  (void)client;
  const char *action = ctui_wm_json_str(ctui_wm_json_get(msg, "action"), "");
  unsigned gen = ctui_wm_json_uint(ctui_wm_json_get(msg, "gen"), 0);
  int id = ctui_wm_json_int(ctui_wm_json_get(msg, "id"), 0);
  if (!sv->menu.open || gen != sv->menu.gen) {
    return;
  }
  if (strcmp(action, "close") == 0) {
    snprintf(sv->menu_closed_key, sizeof sv->menu_closed_key, "%s",
             sv->menu.key);
    sv->menu_closed_at = ctui_wm_super_now_ms();
    /* a terminal zone's menu, left by a key: the keyboard back to the zone
     * (a click elsewhere has taken it already) */
    if (ctui_wm_json_bool(ctui_wm_json_get(msg, "key"), 0) &&
        (strncmp(sv->menu.key, "tab:", 4) == 0 ||
         strncmp(sv->menu.key, "group:", 6) == 0 ||
         strncmp(sv->menu.key, "arrange:", 8) == 0)) {
      ctui_wm_super_zone_focus_later(sv, sv->tabmenu_zone,
                                     CTUI_WM_SUPER_REFOCUS_MS);
    }
    ctui_wm_menu_close(&sv->menu);
  } else if (strcmp(action, "click") == 0) {
    ctui_wm_menu_click(&sv->menu, id);
  } else if (strcmp(action, "show") == 0) {
    ctui_wm_menu_show(&sv->menu, id);
  }
}

/* {"cmd":"tray","key","action","delta"} plus where the click was
 * ("zone", "col", "cols", "rows", "xpixel", "ypixel"), in case it opens
 * a menu */
void ctui_wm_super_tray_command(SUPER *sv, int client,
                                const CTUI_WM_JSON *msg) {
  (void)client;
  ctui_wm_super_menu_click_from(sv, msg);
  if (sv->tray_on) {
    ctui_wm_tray_action(&sv->tray,
                        ctui_wm_json_str(ctui_wm_json_get(msg, "key"), ""),
                        ctui_wm_json_str(ctui_wm_json_get(msg, "action"), ""),
                        ctui_wm_json_int(ctui_wm_json_get(msg, "delta"), 0));
  }
}

/* starts/stops the tray host to match the config */
void ctui_wm_super_tray_apply(SUPER *sv) {
  if (sv->cfg->tray && !sv->tray_on) {
    if (!sv->bus) {
      sv->bus = ctui_wm_bus_open();
    }
    ctui_wm_tray_init(&sv->tray);
    sv->tray.changed = tray_changed;
    sv->tray.menu = tray_menu;
    sv->tray.userdata = sv;
    sv->menu.changed = ctui_wm_super_menu_changed;
    sv->menu.userdata = sv;
    sv->tray_on = sv->bus && ctui_wm_tray_bus(&sv->tray, sv->bus) == 0;
  } else if (!sv->cfg->tray && sv->tray_on) {
    ctui_wm_menu_close(&sv->menu);
    ctui_wm_tray_free(&sv->tray);
    sv->tray_on = 0;
    ctui_wm_super_tray_send(sv, -1);
  }
}

/* --- icons --- */

/* a lookup finished: whoever shows icons gets them */
static void icons_changed(CTUI_WM_ICONS *ic, void *userdata) {
  (void)ic;
  SUPER *sv = userdata;
  if (sv->launch_icon_count) {
    ctui_wm_super_launcher_icons_send(sv);
  }
  if (sv->tray_on) {
    ctui_wm_super_tray_send(sv, -1);
  }
  if (sv->windows_on) {
    sv->windows_dirty = 1;
  }
  if (sv->menu.open && ctui_wm_menu_has_icons(&sv->menu.root)) {
    ctui_wm_super_menu_send(sv, -1);
  }
  if (sv->notify_on && ctui_wm_super_notify_icons_owed(sv)) {
    ctui_wm_super_notify_send(sv, -1);
  }
}

/* --- the app icons' period filter (look/filter.h) --- */

static CTUI_WM_LOOK g_icon_look; /* the filter's look, as long as it's set */

static void icon_filter(const unsigned char *src, int w, int h,
                        unsigned char *out, int size, void *arg) {
  CTUI_WM_LOOK l = *(const CTUI_WM_LOOK *)arg;
  l.filter.size = size; /* the look's, or its bigger sibling's */
  ctui_wm_filter_icon(src, w, h, &l, out);
}

void ctui_wm_super_icons_apply(SUPER *sv) {
  CTUI_WM_LOOK l;
  char err[160];
  CTUI_WM_ICONS_FILTER f = {0};
  if (ctui_wm_look_parse(sv->cfg->look, &l, err, sizeof err) == 1 &&
      l.filter.on) {
    g_icon_look = l;
    const char *data = getenv("XDG_DATA_HOME"), *home = getenv("HOME");
    f = (CTUI_WM_ICONS_FILTER){.fn = icon_filter,
                               .arg = &g_icon_look,
                               .size = l.filter.size,
                               .key = ctui_wm_filter_hash(&l)};
    if (data && data[0]) {
      snprintf(f.overrides, sizeof f.overrides, "%s/ctui-wm/looks/%s/icons",
               data, l.name);
    } else {
      snprintf(f.overrides, sizeof f.overrides,
               "%s/.local/share/ctui-wm/looks/%s/icons", home ? home : "",
               l.name);
    }
  }
  ctui_wm_icons_set_filter(ctui_wm_super_icons(sv), &f);
}

CTUI_WM_ICONS *ctui_wm_super_icons(SUPER *sv) {
  if (!sv->icons_on) {
    const char *cache = getenv("XDG_CACHE_HOME");
    const char *home = getenv("HOME");
    char dir[4096];
    if (cache && cache[0]) {
      snprintf(dir, sizeof dir, "%s/ctui-wm/icons", cache);
    } else {
      snprintf(dir, sizeof dir, "%s/.cache/ctui-wm/icons",
               home ? home : "/tmp");
    }
    ctui_wm_icons_init(&sv->icons, dir);
    sv->icons.changed = icons_changed;
    sv->icons.userdata = sv;
    sv->icons_on = 1;
  }
  return &sv->icons;
}
