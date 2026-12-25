/* ctui-settings' Sound, Network, Bluetooth, Power and Mouse models: see
 * live.h */
#define _GNU_SOURCE /* strdup */
#include "live.h"

#include "look/drawn.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

const char *ctui_wm_live_role(CTUI_WM_LIVE_PAGE page) {
  return page == CTUI_WM_LIVE_SOUND     ? "volume"
         : page == CTUI_WM_LIVE_NETWORK ? "network"
         : page == CTUI_WM_LIVE_POWER || page == CTUI_WM_LIVE_MOUSE
             ? "battery"
             : "bluetooth";
}

const char *ctui_wm_live_service(CTUI_WM_LIVE_PAGE page) {
  return page == CTUI_WM_LIVE_MOUSE ? "mouse" : ctui_wm_live_role(page);
}

void ctui_wm_live_clear(CTUI_WM_LIVE *live) {
  ctui_json_free(live->doc);
  free(live->rows);
  live->doc = NULL;
  live->rows = NULL;
  live->count = 0;
  live->loaded = 0;
}

static void add(CTUI_WM_LIVE *live, CTUI_WM_LIVE_KIND kind,
                const CTUI_JSON *item, const char *title) {
  CTUI_WM_LIVE_ROW *row =
      realloc(live->rows, (size_t)(live->count + 1) * sizeof *row);
  if (!row) {
    return;
  }

  live->rows = row;
  live->rows[live->count++] = (CTUI_WM_LIVE_ROW){kind, item, title, 0};
}

/* list's item `slot`, or NULL */
static const CTUI_JSON *item_at(const CTUI_JSON *list, int slot) {
  return list && list->type == CTUI_JSON_ARRAY && slot >= 0 &&
                 slot < list->count
             ? &list->items[slot]
             : NULL;
}

static void add_at(CTUI_WM_LIVE *live, CTUI_WM_LIVE_KIND kind,
                   const CTUI_JSON *item, int index) {
  add(live, kind, item, NULL);
  if (live->count && live->rows[live->count - 1].item == item) {
    live->rows[live->count - 1].index = index;
  }
}

static void add_list(CTUI_WM_LIVE *live, const CTUI_JSON *list,
                     CTUI_WM_LIVE_KIND kind, const char *title,
                     int even_empty) {
  int total = list && list->type == CTUI_JSON_ARRAY ? list->count : 0;
  if (!total && !even_empty) {
    return;
  }

  add(live, CTUI_WM_LIVE_HEAD, NULL, title);
  for (int i = 0; i < total; i++) {
    add(live, kind, &list->items[i], NULL);
  }
}

static const char *str(const CTUI_JSON *object, const char *key) {
  return ctui_json_str(ctui_json_get(object, key), "");
}

static int flag(const CTUI_JSON *object, const char *key) {
  return ctui_json_bool(ctui_json_get(object, key), 0);
}

static int num(const CTUI_JSON *object, const char *key) {
  return ctui_json_int(ctui_json_get(object, key), 0);
}

int ctui_wm_live_take(CTUI_WM_LIVE *live, const CTUI_JSON *msg) {
  const CTUI_JSON *st = ctui_json_get(msg, ctui_wm_live_role(live->page));
  if (!st || st->type != CTUI_JSON_OBJECT) {
    return 0;
  }

  /* the message goes when the handler returns: a copy of our own */
  CTUI_BUF buf = {0};
  ctui_json_write(&buf, st);
  CTUI_JSON *doc = buf.s ? ctui_json_parse(buf.s, NULL, 0) : NULL;

  free(buf.s);
  if (!doc) {
    return 0;
  }

  ctui_wm_live_clear(live);
  live->doc = doc;
  live->got = 1;
  live->loaded = flag(doc, "loaded");

  switch (live->page) {
  case CTUI_WM_LIVE_SOUND:
    add_list(live, ctui_json_get(doc, "sinks"), CTUI_WM_LIVE_SINK, "Output", 1);
    add_list(live, ctui_json_get(doc, "sources"), CTUI_WM_LIVE_SOURCE, "Input",
             1);
    add_list(live, ctui_json_get(doc, "streams"), CTUI_WM_LIVE_STREAM,
             "Apps playing", 0);
    break;
  case CTUI_WM_LIVE_NETWORK: {
    add_list(live, ctui_json_get(doc, "wired"), CTUI_WM_LIVE_WIRED, "Wired", 0);
    const CTUI_JSON *wifi = ctui_json_get(doc, "wifi");

    if (flag(wifi, "hardware") || flag(wifi, "device")) {
      add(live, CTUI_WM_LIVE_HEAD, NULL, "Wi-Fi");
      add(live, CTUI_WM_LIVE_WIFI, wifi, NULL);
      const CTUI_JSON *nets = ctui_json_get(doc, "networks");

      for (int i = 0; flag(wifi, "enabled") && nets &&
                      nets->type == CTUI_JSON_ARRAY && i < nets->count;
           i++) {
        add(live, CTUI_WM_LIVE_NET, &nets->items[i], NULL);
      }
    }

    break;
  }

  case CTUI_WM_LIVE_POWER: {
    add_list(live, ctui_json_get(doc, "profiles"), CTUI_WM_LIVE_PROFILE,
             "Power profile", 0);
    const CTUI_JSON *block = ctui_json_get(doc, "block");

    if (flag(block, "available")) {
      add(live, CTUI_WM_LIVE_HEAD, NULL, "Sleep");
      add(live, CTUI_WM_LIVE_BLOCK, block, NULL);
    }

    add_list(live, ctui_json_get(doc, "displays"), CTUI_WM_LIVE_DISPLAY,
             "Brightness", 0);
    add_list(live, ctui_json_get(doc, "devices"), CTUI_WM_LIVE_BATTERY,
             "Batteries", 0);
    add_list(live, ctui_json_get(block, "others"), CTUI_WM_LIVE_AWAKE,
             "Keeping it awake", 0);
    break;
  }

  case CTUI_WM_LIVE_MOUSE: {
    /* the battery widget's extras that open the hidpp popup: the mice */
    const CTUI_JSON *ex = ctui_json_get(doc, "extras");
    for (int i = 0; ex && ex->type == CTUI_JSON_ARRAY && i < ex->count; i++) {
      const CTUI_JSON *item = &ex->items[i];
      const CTUI_JSON *member = ctui_json_get(item, "mouse");

      if (strcmp(str(item, "widget"), "hidpp") != 0 || !member ||
          member->type != CTUI_JSON_OBJECT) {
        continue;
      }

      add(live, CTUI_WM_LIVE_HEAD, item, NULL);
      add(live, CTUI_WM_LIVE_MOUSE_DPI, item, NULL);
      add(live, CTUI_WM_LIVE_MOUSE_RATE, item, NULL);

      if (num(member, "lod") >= 0) {
        add(live, CTUI_WM_LIVE_MOUSE_LOD, item, NULL);
      }

      if (flag(member, "lights")) {
        add(live, CTUI_WM_LIVE_MOUSE_LIGHT, item, NULL);
      }

      add(live, CTUI_WM_LIVE_MOUSE_MODE, item, NULL);
      const CTUI_JSON *map = ctui_json_get(member, "mapping");
      const CTUI_JSON *levels = ctui_json_get(map, "levels");
      const CTUI_JSON *boxes = ctui_json_get(map, "buttons");

      if (levels && levels->type == CTUI_JSON_ARRAY && levels->count) {
        add(live, CTUI_WM_LIVE_HEAD, item, "DPI levels");
        for (int k = 0; k < levels->count; k++) {
          add_at(live, CTUI_WM_LIVE_MOUSE_LEVEL, item, k);
        }
      }

      if (boxes && boxes->type == CTUI_JSON_ARRAY && boxes->count) {
        add(live, CTUI_WM_LIVE_HEAD, item, "Buttons");
        for (int k = 0; k < boxes->count; k++) {
          add_at(live, CTUI_WM_LIVE_MOUSE_BUTTON, item, k);
        }
      }
    }

    break;
  }

  case CTUI_WM_LIVE_BLUETOOTH: {
    const CTUI_JSON *array = ctui_json_get(doc, "adapter");
    if (array && array->type == CTUI_JSON_OBJECT) {
      add(live, CTUI_WM_LIVE_HEAD, NULL, "Adapter");
      add(live, CTUI_WM_LIVE_ADAPTER, array, NULL);
      add_list(live, ctui_json_get(doc, "devices"), CTUI_WM_LIVE_DEVICE,
               "Devices", 1);
    }

    break;
  }
  }

  return 1;
}

#define BAR_CELLS 10

/* a bar of BAR_CELLS for percent (past 100 the whole bar) */
static void bar(int percent, char *out, size_t cap) {
  int fill = (percent + 5) / 10;
  size_t len = 0;

  out[0] = '\0';
  for (int i = 0; i < BAR_CELLS && len + 4 < cap; i++) {
    len += (size_t)snprintf(out + len, cap - len, "%s", i < fill ? "█" : "░");
  }

  snprintf(out + len, cap - len, " %3d%%", percent);
}

static const char *const LOD_NAMES[] = {"low", "medium", "high"};

/* a mouse's light choices, as the hidpp popup's: the mouse's own (-2),
 * off (-1), the look's accent */
static const char *const LIGHT_NAMES[] = {"its profile's", "off", "the accent"};
static int accent_rgb(void) {
  const CTUI_LOOK *look = ctui_drawn_look();
  const unsigned char *accent = look ? look->color[CTUI_LOOK_ACCENT] : NULL;
  return accent ? accent[0] << 16 | accent[1] << 8 | accent[2] : 0xffffff;
}
static int light_value(int i) {
  return i == 0 ? -2 : i == 1 ? -1 : accent_rgb();
}
static int light_index(int light) {
  for (int i = 0; i < 3; i++) {
    if (light_value(i) == light) {
      return i;
    }
  }

  return -1; /* another colour */
}

/* a mouse's numbers in a list, "125 250 [1k] 2k" (the one it has in []);
 * `in_thousands`: 1000 as "1k" */
static void num_list(const CTUI_JSON *list, int now, int in_thousands,
                     char *out, size_t cap) {
  size_t len = 0;
  out[0] = '\0';

  for (int i = 0; list && list->type == CTUI_JSON_ARRAY && i < list->count &&
                  len + 1 < cap;
       i++) {
    int value = ctui_json_int(&list->items[i], 0);
    char one[16];

    if (in_thousands && value >= 1000 && value % 1000 == 0) {
      snprintf(one, sizeof one, "%dk", value / 1000);
    }

    else {
      snprintf(one, sizeof one, "%d", value);
    }

    len +=
        (size_t)snprintf(out + len, cap - len, "%s%s%s%s", i ? " " : "",
                         value == now ? "[" : "", one, value == now ? "]" : "");
  }
}

/* a button row's names: what it does now, its factory binding, the want */
static void mouse_binding(const CTUI_WM_LIVE_ROW *row, char *now, char *factory,
                          char *want, size_t cap) {
  const CTUI_JSON *member = ctui_json_get(row->item, "mouse");
  const CTUI_JSON *body = item_at(
      ctui_json_get(ctui_json_get(member, "mapping"), "buttons"), row->index);

  snprintf(now, cap, "%s", str(body, "now"));
  snprintf(factory, cap, "%s", str(body, "factory"));
  snprintf(want, cap, "%s", body ? str(body, "want") : "default");
}

static void mouse_cell(const CTUI_WM_LIVE_ROW *row, int col, char *out,
                       size_t cap) {
  const CTUI_JSON *member = ctui_json_get(row->item, "mouse");
  int onboard = strcmp(str(member, "mode"), "onboard") == 0;

  switch (row->kind) {
  case CTUI_WM_LIVE_HEAD:
    if (row->title) {
      if (col == 0) {
        snprintf(out, cap, "%s", row->title);
      }

      else if (col == 2) {
        snprintf(out, cap, "%s",
                 strcmp(row->title, "Buttons") == 0
                     ? "a change is written into the mouse (its slot 1)"
                     : "the mouse's DPI buttons step through them");
      }
    }

    else if (col == 0) {
      snprintf(out, cap, "%s", str(member, "name"));
    }

    else if (col == 1 && !flag(member, "online")) {
      snprintf(out, cap, "asleep");
    }

    else if (col == 2 && !flag(member, "online")) {
      snprintf(out, cap, "a change waits till it wakes");
    }

    break;
  case CTUI_WM_LIVE_MOUSE_DPI:
    if (col == 0) {
      snprintf(out, cap, "DPI");
    }

    else if (col == 1) {
      snprintf(out, cap, "‹ %d ›", num(member, "dpi"));
    }

    else {
      char list[96];
      num_list(ctui_json_get(member, "presets"), num(member, "dpi"), 0, list,
               sizeof list);
      snprintf(out, cap, "%d-%d · %s", num(member, "dpi_min"),
               num(member, "dpi_max"), list);
    }

    break;
  case CTUI_WM_LIVE_MOUSE_RATE:
    if (col == 0) {
      snprintf(out, cap, "Report rate");
    }

    else if (col == 1) {
      snprintf(out, cap, "%d Hz", num(member, "rate"));
    }

    else {
      num_list(ctui_json_get(member, "rates"), num(member, "rate"), 1, out,
               cap);
    }

    break;
  case CTUI_WM_LIVE_MOUSE_LOD: {
    int number = num(member, "lod");
    if (col == 0) {
      snprintf(out, cap, "Lift-off distance");
    }

    else if (col == 1 && number >= 0 && number <= 2) {
      snprintf(out, cap, "%s", LOD_NAMES[number]);
    }

    break;
  }

  case CTUI_WM_LIVE_MOUSE_LIGHT: {
    int light = num(member, "light");
    if (col == 0) {
      snprintf(out, cap, "Lights");
    }

    else if (col == 1) {
      int at = light_index(light);
      if (at >= 0) {
        snprintf(out, cap, "%s", LIGHT_NAMES[at]);
      }

      else {
        snprintf(out, cap, "#%06x", (unsigned)light & 0xffffff);
      }
    }

    else {
      snprintf(out, cap, "its profile's · off · the accent (off while idle)");
    }

    break;
  }

  case CTUI_WM_LIVE_MOUSE_LEVEL: {
    const CTUI_JSON *map = ctui_json_get(member, "mapping");
    int dpi =
        ctui_json_int(item_at(ctui_json_get(map, "levels"), row->index), 0);

    if (col == 0) {
      snprintf(out, cap, "%s Level %d",
               num(map, "level") == row->index ? "●" : " ", row->index + 1);
    }

    else if (col == 1) {
      snprintf(out, cap, "%d dpi", dpi);
    }

    else {
      snprintf(out, cap, "%s",
               num(map, "level") == row->index ? "in use · enter: change it"
                                               : "enter: change it");
    }

    break;
  }

  case CTUI_WM_LIVE_MOUSE_BUTTON: {
    char now[64];
    char factory[64];
    char want[64];

    mouse_binding(row, now, factory, want, sizeof now);
    if (col == 0) {
      snprintf(out, cap, "  %d · %s", row->index + 1, factory);
    }

    else if (col == 1) {
      snprintf(out, cap, "%s",
               strcmp(want, "default") != 0 ? want
               : strcmp(now, factory) != 0  ? factory
                                            : now);
    }

    else if (strcmp(want, "default") != 0 && strcmp(now, want) != 0) {
      snprintf(out, cap, "set when the mouse wakes");
    }

    else {
      snprintf(out, cap, "%s",
               strcmp(want, "default") != 0 ? "yours · enter: change it"
                                            : "enter: change it");
    }

    break;
  }

  case CTUI_WM_LIVE_MOUSE_MODE:
    if (col == 0) {
      snprintf(out, cap, "Settings from");
    }

    else if (col == 1) {
      if (onboard && flag(ctui_json_get(member, "mapping"), "slot")) {
        snprintf(out, cap, "your mapping");
      }

      else if (onboard) {
        snprintf(out, cap, "its profile %d", num(member, "profile"));
      }

      else {
        snprintf(out, cap, "ctui-wm");
      }
    }

    else {
      snprintf(out, cap, "%s",
               onboard && flag(ctui_json_get(member, "mapping"), "slot")
                   ? "kept in the mouse; enter: all back to the factory's"
               : onboard ? "the mouse's own (G HUB's); a change here takes over"
                         : "set again whenever it wakes; enter: its profile");
    }

    break;
  default:
    break;
  }
}

CTUI_WM_LIVE_CTL ctui_wm_live_control(const CTUI_WM_LIVE *live, int i, int col,
                                      int *cells, int *value, int *max) {
  *cells = *value = 0;
  *max = 1;

  if (i < 0 || i >= live->count || live->page == CTUI_WM_LIVE_MOUSE) {
    return CTUI_WM_LIVE_CTL_NONE;
  }

  const CTUI_WM_LIVE_ROW *row = &live->rows[i];
  const CTUI_JSON *object = row->item;

  switch (row->kind) {
  case CTUI_WM_LIVE_SINK:
  case CTUI_WM_LIVE_SOURCE:
  case CTUI_WM_LIVE_STREAM:
  case CTUI_WM_LIVE_DISPLAY:
    if (col == 0 &&
        (row->kind == CTUI_WM_LIVE_SINK || row->kind == CTUI_WM_LIVE_SOURCE)) {
      *cells = 2;
      *value = flag(object, "default");
      return CTUI_WM_LIVE_CTL_MARK;
    }

    if (col == 1 &&
        (row->kind == CTUI_WM_LIVE_DISPLAY || !flag(object, "mute"))) {
      *cells = BAR_CELLS;
      *value = num(object, "percent");
      *max = 100;

      return CTUI_WM_LIVE_CTL_BAR;
    }

    break;
  case CTUI_WM_LIVE_PROFILE:
    if (col == 0) {
      *cells = 2;
      *value =
          strcmp(ctui_json_str(object, ""), str(live->doc, "profile")) == 0;
      return CTUI_WM_LIVE_CTL_MARK;
    }

    break;
  case CTUI_WM_LIVE_NET:
    if (col == 0 && flag(object, "secure")) {
      *cells = 2;
      return CTUI_WM_LIVE_CTL_LOCK;
    }

    if (col == 1) {
      *cells = 4;
      int number = num(object, "strength"); /* the text's thresholds */

      *value = number >= 75 ? 4 : number >= 50 ? 3 : number >= 25 ? 2 : 1;
      *max = 4;
      return CTUI_WM_LIVE_CTL_SIGNAL;
    }

    break;
  case CTUI_WM_LIVE_WIFI:
  case CTUI_WM_LIVE_BLOCK:
  case CTUI_WM_LIVE_ADAPTER:
    if (col == 1 &&
        !(row->kind == CTUI_WM_LIVE_ADAPTER && flag(object, "blocked"))) {
      *cells = 4;
      *value = flag(object, row->kind == CTUI_WM_LIVE_WIFI      ? "enabled"
                            : row->kind == CTUI_WM_LIVE_ADAPTER ? "powered"
                                                                : "on");
      return CTUI_WM_LIVE_CTL_SWITCH;
    }

    break;
  default:
    break;
  }

  return CTUI_WM_LIVE_CTL_NONE;
}

void ctui_wm_live_cell(const CTUI_WM_LIVE *live, int i, int col, char *out,
                       size_t cap) {
  out[0] = '\0';
  if (i < 0 || i >= live->count) {
    return;
  }

  const CTUI_WM_LIVE_ROW *row = &live->rows[i];
  const CTUI_JSON *object = row->item;

  if (live->page == CTUI_WM_LIVE_MOUSE) {
    mouse_cell(row, col, out, cap);
    return;
  }

  switch (row->kind) {
  case CTUI_WM_LIVE_HEAD:
    if (col == 0) {
      snprintf(out, cap, "%s", row->title);
    }

    break;
  case CTUI_WM_LIVE_SINK:
  case CTUI_WM_LIVE_SOURCE:
  case CTUI_WM_LIVE_STREAM:
    if (col == 0) {
      snprintf(out, cap, "%s %s%s",
               row->kind != CTUI_WM_LIVE_STREAM && flag(object, "default")
                   ? "●"
                   : " ",
               live->drawn ? " " : "", str(object, "label"));
    }

    else if (col == 1) {
      if (flag(object, "mute")) {
        snprintf(out, cap, "muted (%d%%)", num(object, "percent"));
      }

      else {
        bar(num(object, "percent"), out, cap);
      }
    }

    else {
      snprintf(out, cap, "%s",
               row->kind == CTUI_WM_LIVE_STREAM ? str(object, "detail")
               : flag(object, "default")        ? "the default"
                                                : "");
    }

    break;
  case CTUI_WM_LIVE_WIRED:
    snprintf(out, cap, "%s",
             col == 0   ? str(object, "device")
             : col == 1 ? str(object, "state")
                        : str(object, "connection"));
    break;
  case CTUI_WM_LIVE_WIFI:
    snprintf(out, cap, "%s",
             col == 0   ? "Wi-Fi"
             : col == 1 ? (flag(object, "enabled") ? "on" : "off")
             : !flag(object, "hardware") ? "switched off by a key or switch"
                                         : "");
    break;
  case CTUI_WM_LIVE_NET: {
    const char *st = str(object, "state");
    if (col == 0) {
      snprintf(out, cap, "%s %s", flag(object, "secure") ? "🔒" : "  ",
               str(object, "ssid")[0] ? str(object, "ssid") : "(hidden)");
    }

    else if (col == 1) {
      int number = num(object, "strength");
      snprintf(out, cap, "%s %3d%%",
               number >= 75   ? "▂▄▆█"
               : number >= 50 ? "▂▄▆ "
               : number >= 25 ? "▂▄  "
                              : "▂   ",
               number);
    }

    else {
      snprintf(out, cap, "%s",
               strcmp(st, "active") == 0       ? "connected"
               : strcmp(st, "connecting") == 0 ? "connecting…"
               : flag(object, "known")         ? "saved"
                                               : "");
    }

    break;
  }

  case CTUI_WM_LIVE_ADAPTER:
    snprintf(out, cap, "%s",
             col == 0   ? str(object, "name")
             : col == 1 ? (flag(object, "blocked")   ? "blocked (rfkill)"
                           : flag(object, "powered") ? "on"
                                                     : "off")
             : flag(object, "discovering") ? "looking for devices…"
                                           : "");
    break;
  case CTUI_WM_LIVE_PROFILE: {
    const char *name = ctui_json_str(object, "");
    int on = strcmp(name, str(live->doc, "profile")) == 0;

    if (col == 0) {
      snprintf(out, cap, "%s %s%s", on ? "●" : " ", live->drawn ? " " : "",
               name);
    }

    else if (col == 2 && on && str(live->doc, "degraded")[0]) {
      snprintf(out, cap, "held back: %s", str(live->doc, "degraded"));
    }

    break;
  }

  case CTUI_WM_LIVE_BLOCK:
    snprintf(out, cap, "%s",
             col == 0   ? "Block sleep and the lock"
             : col == 1 ? (flag(object, "on") ? "on" : "off")
                        : "till turned off (it stays across restarts)");
    break;
  case CTUI_WM_LIVE_DISPLAY:
    if (col == 0) {
      snprintf(out, cap, "%s", str(object, "label"));
    }

    else if (col == 1) {
      bar(num(object, "percent"), out, cap);
    }

    else {
      snprintf(out, cap, "%s", flag(object, "internal") ? "built in" : "");
    }

    break;
  case CTUI_WM_LIVE_BATTERY:
    if (col == 0) {
      snprintf(out, cap, "%s", str(object, "name"));
    }

    else if (col == 1) {
      snprintf(out, cap, "%d%% %s", num(object, "percent"),
               str(object, "state"));
    }

    else {
      long long value = ctui_json_llong(ctui_json_get(object, "time"), 0);
      if (value > 0) {
        snprintf(out, cap, "%s, %lld:%02lld h %s", str(object, "kind"),
                 value / 3600, value / 60 % 60,
                 strcmp(str(object, "state"), "charging") == 0 ? "to full"
                                                               : "left");
      }

      else {
        snprintf(out, cap, "%s", str(object, "kind"));
      }
    }

    break;
  case CTUI_WM_LIVE_AWAKE:
    snprintf(out, cap, "%s",
             col == 0   ? str(object, "app")
             : col == 2 ? str(object, "reason")
                        : "");
    break;
  case CTUI_WM_LIVE_DEVICE:
    if (col == 0) {
      snprintf(out, cap, "%s", str(object, "name"));
    }

    else if (col == 1) {
      const char *st = str(object, "state");
      snprintf(out, cap, "%s", strcmp(st, "new") == 0 ? "not paired" : st);
    }

    else if (num(object, "battery") >= 0) {
      snprintf(out, cap, "%s, battery %d%%", str(object, "kind"),
               num(object, "battery"));
    }

    else {
      snprintf(out, cap, "%s", str(object, "kind"));
    }

    break;
  case CTUI_WM_LIVE_MOUSE_DPI: /* mouse_cell()'s */
  case CTUI_WM_LIVE_MOUSE_RATE:
  case CTUI_WM_LIVE_MOUSE_LOD:
  case CTUI_WM_LIVE_MOUSE_LIGHT:
  case CTUI_WM_LIVE_MOUSE_MODE:
  case CTUI_WM_LIVE_MOUSE_LEVEL:
  case CTUI_WM_LIVE_MOUSE_BUTTON:
    break;
  }
}

int ctui_wm_live_next(const CTUI_WM_LIVE *live, int i, int dir) {
  for (; i >= 0 && i < live->count; i += dir) {
    if (live->rows[i].kind != CTUI_WM_LIVE_HEAD) {
      return i;
    }
  }

  return -1;
}

/* {"cmd":cmd,"action":action,key:value} (+ extra, already JSON) */
static int build(char *out, size_t cap, const char *cmd, const char *action,
                 const char *key, const char *value, const char *extra) {
  CTUI_BUF buf = {0};
  ctui_buf_printf(&buf, "{\"cmd\":\"%s\",\"action\":\"%s\"", cmd, action);

  if (key) {
    ctui_buf_printf(&buf, ",\"%s\":", key);
    ctui_json_quote(&buf, value);
  }

  if (extra) {
    ctui_buf_printf(&buf, ",%s", extra);
  }

  ctui_buf_add(&buf, "}", 1);
  return ctui_buf_move(&buf, out, cap) ? 0 : -1;
}

#define WHAT(...)                                                              \
  do {                                                                         \
    if (what) {                                                                \
      snprintf(what, what_cap, __VA_ARGS__);                                   \
    }                                                                          \
  } while (0)

/* the neighbour of now in list (dir -1/1; 0: the next, round), or -1 */
static int list_step(const CTUI_JSON *list, int now, int dir) {
  int total = list && list->type == CTUI_JSON_ARRAY ? list->count : 0;
  if (total == 0) {
    return -1;
  }

  int at = -1;
  for (int i = 0; i < total; i++) {
    if (ctui_json_int(&list->items[i], 0) == now) {
      at = i;
    }
  }

  if (dir == 0) {
    /* past the last (or not in it): the first above now, else the first */
    for (int i = 0; i < total; i++) {
      if (ctui_json_int(&list->items[i], 0) > now) {
        return ctui_json_int(&list->items[i], 0);
      }
    }

    return ctui_json_int(&list->items[0], 0);
  }

  if (at < 0 || at + dir < 0 || at + dir >= total) {
    return -1;
  }

  return ctui_json_int(&list->items[at + dir], 0);
}

int ctui_wm_live_command(const CTUI_WM_LIVE *live, int i, const char *verb,
                         char *out, size_t cap, char *what, size_t what_cap) {
  const CTUI_WM_LIVE_ROW *row =
      i >= 0 && i < live->count ? &live->rows[i] : NULL;
  const CTUI_JSON *object = row ? row->item : NULL;

  if (what) {
    what[0] = '\0';
  }

  /* page-wide: whichever row */
  if (live->page == CTUI_WM_LIVE_NETWORK && strcmp(verb, "scan") == 0) {
    WHAT("Looking for Wi-Fi networks…");
    return build(out, cap, "network", "scan", NULL, NULL, NULL);
  }

  if (live->page == CTUI_WM_LIVE_NETWORK && strcmp(verb, "wifi") == 0) {
    const CTUI_JSON *wifi = ctui_json_get(live->doc, "wifi");
    int on = !flag(wifi, "enabled");

    WHAT("Wi-Fi %s", on ? "on" : "off");
    return build(out, cap, "network", "wifi", NULL, NULL,
                 on ? "\"value\":1" : "\"value\":0");
  }

  if (live->page == CTUI_WM_LIVE_BLUETOOTH &&
      (strcmp(verb, "power") == 0 || strcmp(verb, "scan") == 0)) {
    const CTUI_JSON *array = ctui_json_get(live->doc, "adapter");
    if (!array || array->type != CTUI_JSON_OBJECT) {
      return -1;
    }

    int power = strcmp(verb, "power") == 0;
    int on = power ? !flag(array, "powered") : !flag(array, "discovering");

    WHAT("%s %s", power ? "Bluetooth" : "Looking for devices",
         on ? "on" : "off");
    return build(out, cap, "bluetooth", verb, NULL, NULL,
                 on ? "\"value\":1" : "\"value\":0");
  }

  if (!row || !object) {
    return -1;
  }

  switch (row->kind) {
  case CTUI_WM_LIVE_SINK:
  case CTUI_WM_LIVE_SOURCE:
  case CTUI_WM_LIVE_STREAM: {
    const char *kind = row->kind == CTUI_WM_LIVE_SINK     ? "sink"
                       : row->kind == CTUI_WM_LIVE_SOURCE ? "source"
                                                          : "stream";
    char key[32];
    const char *name_text = str(object, "name");

    if (row->kind == CTUI_WM_LIVE_STREAM) {
      snprintf(key, sizeof key, "%d", num(object, "index"));
      name_text = key;
    }

    char extra[64];
    snprintf(extra, sizeof extra, "\"kind\":\"%s\"", kind);

    if (strcmp(verb, "enter") == 0 && row->kind != CTUI_WM_LIVE_STREAM) {
      WHAT("%s: the default %s now", str(object, "label"),
           row->kind == CTUI_WM_LIVE_SINK ? "output" : "input");
      return build(out, cap, "volume", "default", "key", name_text, extra);
    }

    if (strcmp(verb, "mute") == 0) {
      WHAT("%s: %s", str(object, "label"),
           flag(object, "mute") ? "unmuted" : "muted");
      return build(out, cap, "volume", "mute", "key", name_text, extra);
    }

    if (strcmp(verb, "up") == 0 || strcmp(verb, "down") == 0) {
      snprintf(extra, sizeof extra, "\"kind\":\"%s\",\"value\":%d,\"max\":100",
               kind, strcmp(verb, "up") == 0 ? 5 : -5);
      return build(out, cap, "volume", "step", "key", name_text, extra);
    }

    return -1;
  }

  case CTUI_WM_LIVE_WIRED:
    if (strcmp(verb, "enter") == 0) {
      int on = strcmp(str(object, "state"), "connected") == 0 ||
               strcmp(str(object, "state"), "connecting") == 0;
      WHAT("%s: %s", str(object, "device"),
           on ? "disconnecting" : "connecting");
      return build(out, cap, "network", on ? "disconnect" : "connect", "device",
                   str(object, "device"), NULL);
    }

    return -1;
  case CTUI_WM_LIVE_WIFI:
    if (strcmp(verb, "enter") == 0) {
      return ctui_wm_live_command(live, i, "wifi", out, cap, what, what_cap);
    }

    return -1;
  case CTUI_WM_LIVE_NET: {
    const char *ssid = str(object, "ssid");
    if (!ssid[0]) {
      return -1; /* a hidden one: nmtui's */
    }

    if (strcmp(verb, "enter") == 0) {
      int on = strcmp(str(object, "state"), "") != 0;
      WHAT("%s: %s", ssid, on ? "disconnecting" : "connecting");
      return build(out, cap, "network", on ? "disconnect" : "connect", "ssid",
                   ssid, NULL);
    }

    if (strcmp(verb, "forget") == 0 && flag(object, "known")) {
      WHAT("%s: forgotten", ssid);
      return build(out, cap, "network", "forget", "ssid", ssid, NULL);
    }

    return -1;
  }

  case CTUI_WM_LIVE_ADAPTER:
    if (strcmp(verb, "enter") == 0) {
      return ctui_wm_live_command(live, i, "power", out, cap, what, what_cap);
    }

    return -1;
  case CTUI_WM_LIVE_DEVICE: {
    const char *st = str(object, "state");
    const char *addr = str(object, "address");

    if (strcmp(verb, "enter") == 0) {
      const char *action = strcmp(st, "connected") == 0 ? "disconnect"
                           : strcmp(st, "paired") == 0  ? "connect"
                           : strcmp(st, "new") == 0     ? "pair"
                                                        : NULL;
      if (!action) {
        return -1;
      }

      WHAT("%s: %s", str(object, "name"),
           strcmp(action, "pair") == 0      ? "pairing (confirm on both ends)"
           : strcmp(action, "connect") == 0 ? "connecting"
                                            : "disconnecting");
      return build(out, cap, "bluetooth", action, "address", addr, NULL);
    }

    if (strcmp(verb, "remove") == 0 && strcmp(st, "new") != 0) {
      WHAT("%s: removed", str(object, "name"));
      return build(out, cap, "bluetooth", "remove", "address", addr, NULL);
    }

    return -1;
  }

  case CTUI_WM_LIVE_PROFILE:
    if (strcmp(verb, "enter") == 0) {
      const char *name = ctui_json_str(object, "");
      WHAT("Power profile: %s", name);
      return build(out, cap, "battery", "profile", "value", name, NULL);
    }

    return -1;
  case CTUI_WM_LIVE_BLOCK:
    if (strcmp(verb, "enter") == 0) {
      int on = !flag(object, "on");
      WHAT("Sleep and the lock %s", on ? "blocked" : "allowed again");
      return build(out, cap, "battery", "block", NULL, NULL,
                   on ? "\"value\":1" : "\"value\":0");
    }

    return -1;
  case CTUI_WM_LIVE_DISPLAY:
    if (strcmp(verb, "up") == 0 || strcmp(verb, "down") == 0) {
      return build(out, cap, "battery", "brightness", "display",
                   str(object, "name"),
                   strcmp(verb, "up") == 0 ? "\"delta\":5" : "\"delta\":-5");
    }

    return -1;
  case CTUI_WM_LIVE_MOUSE_DPI:
  case CTUI_WM_LIVE_MOUSE_RATE:
  case CTUI_WM_LIVE_MOUSE_LOD:
  case CTUI_WM_LIVE_MOUSE_LIGHT:
  case CTUI_WM_LIVE_MOUSE_MODE: {
    /* the hidpp popup's commands (plugins/hidpp/hidppview.c) */
    const CTUI_JSON *member = ctui_json_get(object, "mouse");
    const char *serial = str(object, "serial");
    const char *name = str(member, "name");
    int enter = strcmp(verb, "enter") == 0;
    int dir = strcmp(verb, "up") == 0 ? 1 : strcmp(verb, "down") == 0 ? -1 : 0;

    if (!enter && !dir) {
      return -1;
    }

    char extra[64];
    if (row->kind == CTUI_WM_LIVE_MOUSE_MODE) {
      if (!enter) {
        return -1;
      }

      /* on a mapping of ours: all back to the factory's (onboard drops
       * every setting) */
      int onboard = strcmp(str(member, "mode"), "onboard") == 0 &&
                    !flag(ctui_json_get(member, "mapping"), "slot");
      WHAT("%s: %s", name,
           onboard ? "set by ctui-wm now" : "back to its own profile");
      return build(out, cap, "mouse", onboard ? "host" : "onboard", "serial",
                   serial, NULL);
    }

    if (row->kind == CTUI_WM_LIVE_MOUSE_DPI) {
      if (dir) {
        snprintf(extra, sizeof extra, "\"dpi_step\":%d", dir);
        return build(out, cap, "mouse", "set", "serial", serial, extra);
      }

      int dpi =
          list_step(ctui_json_get(member, "presets"), num(member, "dpi"), 0);
      if (dpi < 0) {
        return -1;
      }

      WHAT("%s: %d dpi", name, dpi);
      snprintf(extra, sizeof extra, "\"dpi\":%d", dpi);
    }

    else if (row->kind == CTUI_WM_LIVE_MOUSE_RATE) {
      int rate =
          list_step(ctui_json_get(member, "rates"), num(member, "rate"), dir);
      if (rate < 0) {
        return -1;
      }

      WHAT("%s: %d Hz", name, rate);
      snprintf(extra, sizeof extra, "\"rate\":%d", rate);
    }

    else if (row->kind == CTUI_WM_LIVE_MOUSE_LIGHT) {
      int at = light_index(num(member, "light"));
      int to = (at < 0 ? 2 : at) + (enter ? 1 : dir);

      if (enter) {
        to %= 3;
      }

      else if (to < 0 || to > 2) {
        return -1;
      }

      WHAT("%s: lights %s", name, LIGHT_NAMES[to]);
      snprintf(extra, sizeof extra, "\"light\":%d", light_value(to));
    }

    else {
      int lod = num(member, "lod") + (enter ? 1 : dir);
      if (enter) {
        lod %= 3;
      }

      else if (lod < 0 || lod > 2) {
        return -1;
      }

      WHAT("%s: lift-off %s", name, LOD_NAMES[lod]);
      snprintf(extra, sizeof extra, "\"lod\":%d", lod);
    }

    return build(out, cap, "mouse", "set", "serial", serial, extra);
  }

  case CTUI_WM_LIVE_MOUSE_LEVEL:
  case CTUI_WM_LIVE_MOUSE_BUTTON:
    if (strcmp(verb, "up") == 0 || strcmp(verb, "down") == 0) {
      /* the DPI row's: the next level */
      char extra[32];
      snprintf(extra, sizeof extra, "\"dpi_step\":%d",
               strcmp(verb, "up") == 0 ? 1 : -1);
      return build(out, cap, "mouse", "set", "serial", str(object, "serial"),
                   extra);
    }

    return -1; /* enter: the page's editor */
  case CTUI_WM_LIVE_BATTERY:
  case CTUI_WM_LIVE_AWAKE:
  case CTUI_WM_LIVE_HEAD:
    break;
  }

  return -1;
}

void ctui_wm_live_mouse_binding(const CTUI_WM_LIVE *live, int i, char *now,
                                char *factory, char *want, size_t cap) {
  now[0] = factory[0] = want[0] = '\0';
  if (i >= 0 && i < live->count &&
      live->rows[i].kind == CTUI_WM_LIVE_MOUSE_BUTTON) {
    mouse_binding(&live->rows[i], now, factory, want, cap);
  }
}

int ctui_wm_live_mouse_button(const CTUI_WM_LIVE *live, int i, const char *want,
                              char *out, size_t cap, char *what,
                              size_t what_cap) {
  if (what && what_cap) {
    what[0] = '\0';
  }

  if (i < 0 || i >= live->count ||
      live->rows[i].kind != CTUI_WM_LIVE_MOUSE_BUTTON) {
    return -1;
  }

  const CTUI_WM_LIVE_ROW *row = &live->rows[i];
  CTUI_BUF buf = {0};

  ctui_buf_printf(&buf, "\"button\":[%d,", row->index);
  ctui_json_quote(&buf, want);
  ctui_buf_add(&buf, "]", 1);
  char now[64];
  char factory[64];
  char was[64];

  mouse_binding(row, now, factory, was, sizeof now);
  WHAT("Button %d (%s): %s", row->index + 1, factory,
       strcmp(want, "default") == 0 ? "as from the factory" : want);
  int rc = build(out, cap, "mouse", "set", "serial", str(row->item, "serial"),
                 buf.s ? buf.s : "");

  free(buf.s);
  return rc;
}

int ctui_wm_live_mouse_level(const CTUI_WM_LIVE *live, int i, int dpi,
                             char *out, size_t cap, char *what,
                             size_t what_cap) {
  if (what && what_cap) {
    what[0] = '\0';
  }

  if (i < 0 || i >= live->count ||
      live->rows[i].kind != CTUI_WM_LIVE_MOUSE_LEVEL) {
    return -1;
  }

  const CTUI_WM_LIVE_ROW *row = &live->rows[i];
  const CTUI_JSON *member = ctui_json_get(row->item, "mouse");
  const CTUI_JSON *levels =
      ctui_json_get(ctui_json_get(member, "mapping"), "levels");
  /* all five sent: the others as they are */
  CTUI_BUF buf = {0};

  ctui_buf_add(&buf, "\"levels\":[", 10);
  for (int k = 0;
       levels && levels->type == CTUI_JSON_ARRAY && k < levels->count; k++) {
    ctui_buf_printf(&buf, "%s%d", k ? "," : "",
                    k == row->index ? dpi
                                    : ctui_json_int(&levels->items[k], 0));
  }

  ctui_buf_add(&buf, "]", 1);
  WHAT("Level %d: %d dpi", row->index + 1, dpi);
  int rc = build(out, cap, "mouse", "set", "serial", str(row->item, "serial"),
                 buf.s ? buf.s : "");

  free(buf.s);
  return rc;
}
