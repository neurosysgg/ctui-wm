/* the system tray host, its menus, and the icon cache */
#define _GNU_SOURCE

#include "super/super_internal.h"

#include "look/lookconf.h"
#include "widgets/lookicons.h"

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
static void tray_icons(SUPER *super) {
  for (int i = 0; i < super->tray.count; i++) {
    CTUI_WM_TRAY_ITEM *item = &super->tray.items[i];
    const char *path =
        item->pixmap
            ? ctui_wm_icons_pixmap(ctui_wm_super_icons(super), item->pixmap,
                                   item->pixmap_w, item->pixmap_h)
            : NULL;

    if (!path && item->icon && item->icon[0]) {
      path = ctui_wm_icons_name(ctui_wm_super_icons(super), item->icon,
                                item->icon_theme_path);
    }

    ctui_wm_super_set_path(
        &item->icon_path,
        ctui_wm_icons_filtered(ctui_wm_super_icons(super), path,
                               item->icon && item->icon[0] ? item->icon
                                                           : item->id));
  }
}

void ctui_wm_super_tray_send(SUPER *super, int client) {
  tray_icons(super);
  CTUI_BUF buf = {0};

  ctui_wm_tray_json(&super->tray, &buf);
  if (client < 0) {
    ctui_wm_hub_broadcast(super->hub, "tray", buf.s);
  }

  else {
    ctui_wm_hub_send(super->hub, client, buf.s);
  }

  free(buf.s);
}

static void tray_changed(CTUI_WM_TRAY *tray, void *userdata) {
  SUPER *super = userdata;
  /* an item that's gone takes its open menu with it */
  if (super->menu.open && !ctui_wm_tray_find(tray, super->menu.key)) {
    ctui_wm_menu_close(&super->menu);
  }

  ctui_wm_super_tray_send(super, -1);
}

/* --- the tray menu --- */

/* each entry's PNG (icon-data, else icon-name in the tray item's own icon
 * dir, then the theme); returns how many are still being looked up */
static int menu_icons(SUPER *super, CTUI_WM_MENU_NODE *node, const char *dir) {
  int owed = 0;
  for (int i = 0; i < node->count; i++) {
    CTUI_WM_MENU_NODE *menu_node = &node->children[i];
    owed += menu_icons(super, menu_node, dir);

    if (menu_node->icon_path ||
        (!menu_node->icon_name && !menu_node->icon_data)) {
      continue;
    }

    CTUI_WM_ICONS *icons = ctui_wm_super_icons(super);
    const char *path = menu_node->icon_data
                           ? ctui_wm_icons_png(icons, menu_node->icon_data,
                                               menu_node->icon_len)
                           : NULL;

    if (!path && menu_node->icon_name) {
      path = ctui_wm_icons_name(icons, menu_node->icon_name, dir);
    }

    path = ctui_wm_icons_filtered(icons, path, menu_node->icon_name);
    if (path || ctui_wm_icons_idle(icons)) {
      menu_node->icon_path = strdup(path ? path : "");
    }

    else {
      owed++;
    }
  }

  return owed;
}

/* the open menu's icons, as far as they're known (icons_changed sends it
 * again when a lookup ends); how many are still to come */
static int menu_icons_resolve(SUPER *super) {
  if (!super->menu.open) {
    return 0;
  }

  const CTUI_WM_TRAY_ITEM *item =
      super->tray_on && super->menu.key
          ? ctui_wm_tray_find(&super->tray, super->menu.key)
          : NULL;
  return menu_icons(super, &super->menu.root,
                    item ? item->icon_theme_path : NULL);
}

void ctui_wm_super_menu_send(SUPER *super, int client) {
  menu_icons_resolve(super);
  CTUI_BUF buf = {0};

  ctui_wm_menu_json(&super->menu, &buf);
  if (client < 0) {
    ctui_wm_hub_broadcast(super->hub, "menu", buf.s);
  }

  else {
    ctui_wm_hub_send(super->hub, client, buf.s);
  }

  free(buf.s);
}

void ctui_wm_super_menu_changed(CTUI_WM_MENU *menu, void *userdata) {
  (void)menu;
  ctui_wm_super_menu_send(userdata, -1);
  ctui_wm_super_start_state(userdata, -1); /* the start button's pressed */
}

/* where a click that may open a menu was: {"zone", "col", "row"?, "cols",
 * "rows", "xpixel", "ypixel"} from the widget */
void ctui_wm_super_menu_click_from(SUPER *super, const CTUI_JSON *msg) {
  const char *zone = ctui_json_str(ctui_json_get(msg, "zone"), "");
  if (sscanf(zone, "%63[^/]/%63s", super->click.screen, super->click.zone) !=
      2) {
    super->click.screen[0] = super->click.zone[0] = '\0';
  }

  super->click.col = ctui_json_int(ctui_json_get(msg, "col"), 0);
  super->click.row = ctui_json_int(ctui_json_get(msg, "row"), -1);
  super->click.cols = ctui_json_int(ctui_json_get(msg, "cols"), 0);
  super->click.rows = ctui_json_int(ctui_json_get(msg, "rows"), 0);
  super->click.xpixel = ctui_json_int(ctui_json_get(msg, "xpixel"), 0);
  super->click.ypixel = ctui_json_int(ctui_json_get(msg, "ypixel"), 0);
}

int ctui_wm_super_menu_anchor(SUPER *super, const char *key) {
  super->menu.changed = ctui_wm_super_menu_changed;
  super->menu.userdata = super;
  super->menu_center = 0;

  /* clicking the item whose menu is open closes it -- whichever of the
   * click and the popup's focus-out reaches us first */
  if (super->menu.open && strcmp(super->menu.key, key) == 0) {
    ctui_wm_menu_close(&super->menu);
    return -1;
  }

  if (strcmp(super->menu_closed_key, key) == 0 &&
      ctui_wm_super_now_ms() - super->menu_closed_at < 500) {
    return -1;
  }

  const CHILD *host =
      ctui_wm_super_find_child(super, super->click.screen, super->click.zone);
  if (!host) {
    ctui_logf(E_WRN,
              "[CTUI_WM:SUPER] - menu of %s: no zone %s/%s to show "
              "it at\n",
              key, super->click.screen, super->click.zone);
    return -1;
  }

  /* the zone's cell height in logical px (kitty reports device px),
   * rounded up: rounded down, a menu over a bottom bar covers its top */
  int rows = super->click.rows > 0 ? super->click.rows : 1;
  int cell_h = super->click.ypixel > 0
                   ? (int)ceil(super->click.ypixel / host->out_scale / rows)
                   : host->rect.h / rows;

  super->menu.cell_h = cell_h > 0 ? cell_h : 16;
  if (super->click.row >= 0 && rows > 2) {
    /* a tall zone (a window list): at the clicked row, below it in the
     * upper half, else above */
    super->menu.up = super->click.row >= rows / 2;
    super->menu.anchor_y = host->rect.y + (super->click.row + !super->menu.up) *
                                              super->menu.cell_h;
  }

  else {
    /* a zone in the upper half gets the menu below it, else above */
    super->menu.up = host->rect.y + host->rect.h / 2 > host->out_h / 2;
    super->menu.anchor_y =
        super->menu.up ? host->rect.y : host->rect.y + host->rect.h;
  }

  super->menu_not_before = 0;
  return 0;
}

/* the tray host wants item's menu shown (a click on the tray widget) */
static void tray_menu(CTUI_WM_TRAY *tray, CTUI_WM_TRAY_ITEM *item,
                      void *userdata) {
  (void)tray;
  SUPER *super = userdata;

  if (ctui_wm_super_menu_anchor(super, item->key) != 0) {
    return;
  }

  super->menu.clicked = NULL;
  ctui_wm_menu_open(&super->menu, super->bus, item->key,
                    item->title && item->title[0] ? item->title : item->id,
                    item->service, item->menu);
}

/* the menu popup: under/over the click, as wide as the widest label; or
 * one a key opened centered, a quarter down (no click to know the cell
 * size from, so a width in px, like the switcher's) */
static void menu_launch(SUPER *super) {
  const CHILD *host =
      super->menu_center
          ? ctui_wm_super_overlay_host(
                super, super->menu_screen[0] ? super->menu_screen : NULL)
          : ctui_wm_super_find_child(super, super->click.screen,
                                     super->click.zone);
  if (!host) {
    ctui_wm_menu_close(&super->menu);
    return;
  }

  /* placed by the zone clicked, but a terminal zone's kitty doesn't host
   * it (its strips would see the popup in their `ls`), nor ctui-host's */
  const CHILD *in =
      super->menu_center ? host : ctui_wm_super_popup_in(super, host);
  if (!in) {
    ctui_wm_menu_close(&super->menu);
    return;
  }

  int cols;
  int lines;
  ctui_wm_menu_size(&super->menu, &cols, &lines);
  cols += super->cfg->popups.cols;
  lines += super->cfg->popups.rows;
  char output[80];
  char left[32];
  char top[32];
  char columns[32];
  char nlines[32];

  snprintf(output, sizeof output, "output-name=%s", host->screen);
  if (super->menu_center == 2) {
    int width = 260 < host->out_w ? 260 : host->out_w;
    int x = super->menu_x + width > host->out_w ? host->out_w - width
                                                : super->menu_x;

    snprintf(left, sizeof left, "margin-left=%d", x > 0 ? x : 0);
    snprintf(top, sizeof top, "margin-top=%d",
             super->menu_y > 0 ? super->menu_y : 0);
    snprintf(columns, sizeof columns, "columns=%dpx", width);
  }

  else if (super->menu_center) {
    int width = host->out_w * 16 / 100;
    width = width > 260 ? width : 260;
    width = width < host->out_w ? width : host->out_w;
    snprintf(left, sizeof left, "margin-left=%d", (host->out_w - width) / 2);
    snprintf(top, sizeof top, "margin-top=%d", host->out_h / 4);
    snprintf(columns, sizeof columns, "columns=%dpx", width);
  }

  else {
    int max_lines = host->out_h / super->menu.cell_h - 2;
    if (lines > max_lines) {
      lines = max_lines > 1 ? max_lines : 1;
    }

    int zcols = super->click.cols > 0 ? super->click.cols : 1;
    int cell_w = super->click.xpixel > 0
                     ? (int)ceil(super->click.xpixel / host->out_scale / zcols)
                     : host->rect.w / zcols;
    int x = host->rect.x + super->click.col * cell_w;

    if (x + cols * cell_w > host->out_w) {
      x = host->out_w - cols * cell_w;
    }

    int y = super->menu.up ? super->menu.anchor_y - lines * super->menu.cell_h
                           : super->menu.anchor_y;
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
  int ok = ctui_wm_super_overlay_launch(super, in, "menu", "tooltip", panel, 1);

  super->menu_not_before = ctui_wm_super_now_ms() + (ok ? 3000 : 1000);
}

void ctui_wm_super_menu_check(SUPER *super) {
  if (super->menu.open && super->menu.loaded &&
      ctui_wm_hub_count(super->hub, "menu") == 0 &&
      ctui_wm_super_now_ms() >= super->menu_not_before) {
    menu_launch(super);
  }
}

/* {"cmd": "menu", "action": "click"|"show"|"close", "gen", "id"} from the
 * popup; one about an older menu is dropped */
void ctui_wm_super_menu_command(SUPER *super, int client,
                                const CTUI_JSON *msg) {
  (void)client;
  const char *action = ctui_json_str(ctui_json_get(msg, "action"), "");
  unsigned gen = ctui_json_uint(ctui_json_get(msg, "gen"), 0);
  int id = ctui_json_int(ctui_json_get(msg, "id"), 0);

  if (!super->menu.open || gen != super->menu.gen) {
    return;
  }

  if (strcmp(action, "close") == 0) {
    snprintf(super->menu_closed_key, sizeof super->menu_closed_key, "%s",
             super->menu.key);
    super->menu_closed_at = ctui_wm_super_now_ms();

    /* a terminal zone's menu, left by a key: the keyboard back to the zone
     * (a click elsewhere has taken it already) */
    if (ctui_json_bool(ctui_json_get(msg, "key"), 0) &&
        (strncmp(super->menu.key, "tab:", 4) == 0 ||
         strncmp(super->menu.key, "group:", 6) == 0 ||
         strncmp(super->menu.key, "arrange:", 8) == 0)) {
      ctui_wm_super_zone_focus_later(super, super->tabmenu_zone,
                                     CTUI_WM_SUPER_REFOCUS_MS);
    }

    ctui_wm_menu_close(&super->menu);
  }

  else if (strcmp(action, "click") == 0) {
    ctui_wm_menu_click(&super->menu, id);
  }

  else if (strcmp(action, "show") == 0) {
    ctui_wm_menu_show(&super->menu, id);
  }
}

/* {"cmd":"tray","key","action","delta"} plus where the click was
 * ("zone", "col", "cols", "rows", "xpixel", "ypixel"), in case it opens
 * a menu */
void ctui_wm_super_tray_command(SUPER *super, int client,
                                const CTUI_JSON *msg) {
  (void)client;
  ctui_wm_super_menu_click_from(super, msg);

  if (super->tray_on) {
    ctui_wm_tray_action(&super->tray,
                        ctui_json_str(ctui_json_get(msg, "key"), ""),
                        ctui_json_str(ctui_json_get(msg, "action"), ""),
                        ctui_json_int(ctui_json_get(msg, "delta"), 0));
  }
}

/* starts/stops the tray host to match the config */
void ctui_wm_super_tray_apply(SUPER *super) {
  if (super->cfg->tray && !super->tray_on) {
    if (!super->bus) {
      super->bus = ctui_wm_bus_open();
    }

    ctui_wm_tray_init(&super->tray);
    super->tray.changed = tray_changed;
    super->tray.menu = tray_menu;
    super->tray.userdata = super;
    super->menu.changed = ctui_wm_super_menu_changed;
    super->menu.userdata = super;
    super->tray_on =
        super->bus && ctui_wm_tray_bus(&super->tray, super->bus) == 0;
  }

  else if (!super->cfg->tray && super->tray_on) {
    ctui_wm_menu_close(&super->menu);
    ctui_wm_tray_free(&super->tray);
    super->tray_on = 0;
    ctui_wm_super_tray_send(super, -1);
  }
}

/* --- icons --- */

/* a lookup finished: whoever shows icons gets them */
static void icons_changed(CTUI_WM_ICONS *icons, void *userdata) {
  (void)icons;
  SUPER *super = userdata;

  if (super->launch_icon_count) {
    ctui_wm_super_launcher_icons_send(super);
  }

  if (super->tray_on) {
    ctui_wm_super_tray_send(super, -1);
  }

  if (super->windows_on) {
    super->windows_dirty = 1;
  }

  if (super->menu.open && ctui_wm_menu_has_icons(&super->menu.root)) {
    ctui_wm_super_menu_send(super, -1);
  }

  if (super->notify_on && ctui_wm_super_notify_icons_owed(super)) {
    ctui_wm_super_notify_send(super, -1);
  }
}

/* --- the app icons' period filter (look/filter.h) --- */

void ctui_wm_super_icons_apply(SUPER *super) {
  CTUI_LOOK look;
  char err[160];

  ctui_wm_lookicons_filter(
      ctui_wm_super_icons(super),
      ctui_look_parse(super->cfg->look, &look, err, sizeof err) == 1 ? &look
                                                                     : NULL);
}

CTUI_WM_ICONS *ctui_wm_super_icons(SUPER *super) {
  if (!super->icons_on) {
    const char *cache = getenv("XDG_CACHE_HOME");
    const char *home = getenv("HOME");
    char dir[4096];

    if (cache && cache[0]) {
      snprintf(dir, sizeof dir, "%s/ctui-wm/icons", cache);
    }

    else {
      snprintf(dir, sizeof dir, "%s/.cache/ctui-wm/icons",
               home ? home : "/tmp");
    }

    ctui_wm_icons_init(&super->icons, dir);
    super->icons.changed = icons_changed;
    super->icons.userdata = super;
    super->icons_on = 1;
  }

  return &super->icons;
}
