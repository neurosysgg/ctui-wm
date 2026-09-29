/* The network store (network.c) without a bus: what its JSON makes of
 * NetworkManager's objects; and the network widget (widgets/netview.c)
 * rendering both layouts and hit-testing. The bus side runs against
 * tools/nm_fake.py on a private bus (see HISTORY.md). */
/* strdup() is POSIX, not C11 */
#define _POSIX_C_SOURCE 200809L

#include "services/network.h"
#include "widgets/netview.h"

#include "ctui.h"
#include "ctui_test.h"

#include "drawn_fixture.h"
#include <stdlib.h>
#include <string.h>

static void fill_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  self->w = comp->cols;
  self->h = comp->rows;
}

static CTUI_WM_JSON *snapshot(const CTUI_WM_NETWORK *n) {
  CTUI_WM_BUF b = {0};
  ctui_wm_network_json(n, &b);
  char err[128] = "";
  CTUI_WM_JSON *msg = ctui_wm_json_parse(b.s, err, sizeof err);
  CTUI_TEST_ASSERT(msg && !strchr(b.s, '\n'),
                   "network JSON parses and is one line");
  free(b.s);
  return msg;
}

static void load(const CTUI_WM_NETWORK *n, CTUI_WM_NETVIEW *nv) {
  CTUI_WM_JSON *msg = snapshot(n);
  CTUI_TEST_ASSERT(ctui_wm_netview_load(nv, msg), "widget takes the snapshot");
  ctui_wm_json_free(msg);
}

static CTUI_SCREEN *render(CTUI_WM_NETVIEW *nv, int rows, int cols) {
  CTUI_SCREEN *screen = ctui_screen_create(rows, cols);
  CTUI_WIDGET w =
      ctui_widget_make(0, 0, 0, 0, nv, ctui_wm_netview_render, fill_layout);
  CTUI_WIDGET *widgets[] = {&w};
  CTUI_APP app;
  ctui_app_init(&app, widgets, 1, rows, cols);
  ctui_app_render(&app, screen);
  ctui_app_free(&app);
  return screen;
}

static const CTUI_WM_JSON *net_at(const CTUI_WM_JSON *msg, int i) {
  const CTUI_WM_JSON *nets =
      ctui_wm_json_get(ctui_wm_json_get(msg, "network"), "networks");
  return nets && i < nets->count ? &nets->items[i] : NULL;
}

static const char *field(const CTUI_WM_JSON *v, const char *key) {
  return ctui_wm_json_str(ctui_wm_json_get(v, key), "?");
}

static void ap(CTUI_WM_NETWORK *n, const char *path, const char *ssid,
               int strength, int secure) {
  CTUI_WM_NET_AP *a = ctui_wm_network_ap(n, path);
  ctui_wm_network_set(&a->ssid, ssid);
  a->strength = strength;
  a->secure = secure;
}

static void saved(CTUI_WM_NETWORK *n, const char *path, const char *id,
                  const char *type, const char *ssid) {
  CTUI_WM_NET_SAVED *s = ctui_wm_network_saved(n, path);
  ctui_wm_network_set(&s->id, id);
  ctui_wm_network_set(&s->type, type);
  if (ssid) {
    ctui_wm_network_set(&s->ssid, ssid);
  }
  s->loaded = 1;
}

static void device(CTUI_WM_NETWORK *n, const char *path, const char *iface,
                   unsigned type, unsigned state, const char *active,
                   const char *ap_path, const char *const *aps) {
  CTUI_WM_NET_DEVICE *d = ctui_wm_network_device(n, path);
  ctui_wm_network_set(&d->iface, iface);
  d->type = type;
  d->state = state;
  d->managed = 1;
  ctui_wm_network_set(&d->active, active);
  ctui_wm_network_set(&d->ap, ap_path);
  for (int i = 0; aps && aps[i]; i++) {
    d->aps = realloc(d->aps, (size_t)(d->ap_count + 1) * sizeof *d->aps);
    d->aps[d->ap_count++] = strdup(aps[i]);
  }
}

int main(void) {
  ctui_log_init(E_ALL);

  /* --- the store, shaped like this machine's NM --- */
  CTUI_WM_NETWORK n;
  ctui_wm_network_init(&n);
  CTUI_WM_JSON *msg = snapshot(&n);
  CTUI_WM_JSON *net = ctui_wm_json_get(msg, "network");
  CTUI_TEST_ASSERT(!ctui_wm_json_bool(ctui_wm_json_get(net, "loaded"), 1) &&
                       ctui_wm_json_get(net, "primary")->type ==
                           CTUI_WM_JSON_NULL &&
                       strcmp(field(net, "state"), "unknown") == 0,
                   "empty: not loaded, no primary");
  ctui_wm_json_free(msg);

  n.loaded = 1;
  n.state = 70;
  n.connectivity = 4;
  n.wifi_enabled = n.wifi_hardware = n.networking = 1;
  ctui_wm_network_set(&n.primary, "/A/1");
  static const char *const wlan_aps[] = {"/AP/1", "/AP/2", "/AP/3",
                                         "/AP/4", "/AP/5", NULL};
  device(&n, "/D/3", "wlan0", CTUI_WM_NM_DEVICE_WIFI, 100, "/A/1", "/AP/2",
         wlan_aps);
  device(&n, "/D/2", "enp10s0", CTUI_WM_NM_DEVICE_ETHERNET, 20, "/", "", NULL);
  device(&n, "/D/4", "virbr0", 13, 100, "/A/2", "", NULL);
  static const char *const p2p_aps[] = {"/AP/9", NULL};
  device(&n, "/D/5", "wlan1", CTUI_WM_NM_DEVICE_WIFI, 30, "/", "/", p2p_aps);
  n.devices[3].managed = 0;
  ap(&n, "/AP/1", "HomeWLAN", 75, 1);
  ap(&n, "/AP/2", "HomeWLAN", 57, 1);
  ap(&n, "/AP/3", "FRITZ!Box", 72, 4);
  ap(&n, "/AP/4", "Vodafone Hotspot", 40, 0);
  ap(&n, "/AP/5", "", 35, 1);
  ap(&n, "/AP/9", "Unmanaged", 99, 0);
  CTUI_WM_NET_ACTIVE *a = ctui_wm_network_active(&n, "/A/1");
  ctui_wm_network_set(&a->id, "HomeWLAN");
  ctui_wm_network_set(&a->type, "802-11-wireless");
  ctui_wm_network_set(&a->settings, "/S/1");
  a->state = 2;
  a = ctui_wm_network_active(&n, "/A/2");
  ctui_wm_network_set(&a->id, "virbr0");
  ctui_wm_network_set(&a->type, "bridge");
  saved(&n, "/S/1", "HomeWLAN", "802-11-wireless", "HomeWLAN");
  saved(&n, "/S/2", "FRITZ!Box", "802-11-wireless", "FRITZ!Box");
  saved(&n, "/S/3", "Wired connection 1", "802-3-ethernet", NULL);
  CTUI_TEST_ASSERT(ctui_wm_network_ap(&n, "/AP/1") == &n.aps[0] &&
                       n.ap_count == 6,
                   "objects are found by path, not added twice");

  msg = snapshot(&n);
  net = ctui_wm_json_get(msg, "network");
  const CTUI_WM_JSON *p = ctui_wm_json_get(net, "primary");
  CTUI_TEST_ASSERT(
      strcmp(field(net, "state"), "connected") == 0 &&
          strcmp(field(net, "connectivity"), "full") == 0 &&
          ctui_wm_json_bool(
              ctui_wm_json_get(ctui_wm_json_get(net, "wifi"), "device"), 0),
      "state, connectivity, a Wi-Fi device");
  CTUI_TEST_ASSERT(strcmp(field(p, "name"), "HomeWLAN") == 0 &&
                       strcmp(field(p, "type"), "wifi") == 0 &&
                       ctui_wm_json_num(ctui_wm_json_get(p, "strength"), 0) ==
                           57,
                   "primary: the access point in use's strength");
  const CTUI_WM_JSON *wired = ctui_wm_json_get(net, "wired");
  CTUI_TEST_ASSERT(
      wired->count == 1 &&
          strcmp(field(&wired->items[0], "device"), "enp10s0") == 0 &&
          strcmp(field(&wired->items[0], "state"), "unavailable") == 0,
      "wired: ethernet only (no bridge), no cable = "
      "unavailable");
  const CTUI_WM_JSON *nets = ctui_wm_json_get(net, "networks");
  CTUI_TEST_ASSERT(nets->count == 3, "one entry per SSID, no hidden ones, "
                                     "nothing from an unmanaged device");
  CTUI_TEST_ASSERT(
      strcmp(field(net_at(msg, 0), "ssid"), "HomeWLAN") == 0 &&
          strcmp(field(net_at(msg, 0), "state"), "active") == 0 &&
          ctui_wm_json_num(ctui_wm_json_get(net_at(msg, 0), "strength"), 0) ==
              57 &&
          strcmp(field(net_at(msg, 1), "ssid"), "FRITZ!Box") == 0 &&
          ctui_wm_json_bool(ctui_wm_json_get(net_at(msg, 1), "known"), 0) &&
          ctui_wm_json_bool(ctui_wm_json_get(net_at(msg, 1), "secure"), 0) &&
          strcmp(field(net_at(msg, 2), "ssid"), "Vodafone Hotspot") == 0 &&
          !ctui_wm_json_bool(ctui_wm_json_get(net_at(msg, 2), "known"), 1) &&
          !ctui_wm_json_bool(ctui_wm_json_get(net_at(msg, 2), "secure"), 1),
      "the one in use first, then saved, then the rest; lock and saved "
      "flags");
  ctui_wm_json_free(msg);

  ap(&n, "/AP/4", "Vodafone Hotspot", 90, 0);
  n.devices[0].state = 50;
  msg = snapshot(&n);
  CTUI_TEST_ASSERT(
      strcmp(field(net_at(msg, 0), "state"), "connecting") == 0 &&
          strcmp(field(net_at(msg, 1), "ssid"), "FRITZ!Box") == 0,
      "connecting still leads; saved beats a stronger unsaved one");
  ctui_wm_json_free(msg);

  /* a hidden network: not in the scan, known by its saved SSID */
  n.devices[0].state = 100;
  ctui_wm_network_set(&n.devices[0].ap, "/AP/5");
  n.devices[0].ap_count = 4; /* /AP/1-2 gone, as if out of range */
  free(n.devices[0].aps[0]);
  n.devices[0].aps[0] = strdup("/AP/3");
  saved(&n, "/S/1", "Hidden", "802-11-wireless", "Hidden");
  msg = snapshot(&n);
  CTUI_TEST_ASSERT(strcmp(field(net_at(msg, 0), "ssid"), "Hidden") == 0 &&
                       strcmp(field(net_at(msg, 0), "state"), "active") == 0,
                   "the network in use shows even when it's not in the "
                   "scan");
  ctui_wm_json_free(msg);
  saved(&n, "/S/1", "HomeWLAN", "802-11-wireless", "HomeWLAN");
  ctui_wm_network_set(&n.devices[0].ap, "/AP/2");
  free(n.devices[0].aps[0]);
  n.devices[0].aps[0] = strdup("/AP/1");
  n.devices[0].ap_count = 5;
  ap(&n, "/AP/4", "Vodafone Hotspot", 40, 0);

  static const unsigned char raw[] = {'C', 'a', 'f', 0xc3, 0xa9, 0, '\a'};
  char *ssid = ctui_wm_network_ssid(raw, sizeof raw);
  CTUI_TEST_ASSERT(strcmp(ssid, "Café\\x00\\x07") == 0,
                   "SSID bytes: NUL and control bytes escaped (%s)", ssid);
  free(ssid);
  static const unsigned char odd[] = {'a', '\\', 0xff, 0xc3, 'b', 0xe2, 0x82};
  ssid = ctui_wm_network_ssid(odd, sizeof odd);
  CTUI_TEST_ASSERT(strcmp(ssid, "a\\\\\\xff\\xc3b\\xe2\\x82") == 0,
                   "a backslash doubled, bytes that aren't UTF-8 escaped, a "
                   "cut-off sequence too (%s)",
                   ssid);
  free(ssid);
  static const unsigned char home_x[] = {'H', 'o', 'm', 'e', 0, 'x'};
  char *with = ctui_wm_network_ssid(home_x, sizeof home_x);
  char *without = ctui_wm_network_ssid(home_x, 4);
  CTUI_TEST_ASSERT(strcmp(with, without) != 0,
                   "\"Home\\0x\" and \"Home\" stay two networks (%s)", with);
  free(with);
  free(without);

  /* --- the widget, full layout --- */
  CTUI_WM_NETVIEW nv = ctui_wm_netview_make();
  load(&n, &nv);
  CTUI_SCREEN *screen = render(&nv, 6, 32);
  CTUI_TEST_ASSERT(ctui_test_row_contains(screen, 0, "Wi-Fi on") &&
                       ctui_test_row_contains(screen, 0, "↻"),
                   "header: the switch and the scan button");
  CTUI_TEST_ASSERT(ctui_test_row_contains(screen, 1, "▂▄▆█ HomeWLAN") &&
                       ctui_test_row_contains(screen, 1, "🔒 ✕"),
                   "in use: bars, name, lock, the disconnect button");
  CTUI_TEST_ASSERT(ctui_test_row_contains(screen, 2, "FRITZ!Box") &&
                       ctui_test_row_contains(screen, 3, "Vodafone Hotspot") &&
                       !ctui_test_row_contains(screen, 3, "🔒") &&
                       !ctui_test_row_contains(screen, 4, "enp10s0"),
                   "the rest; an open network has no lock; no cable, no "
                   "wired row");
  ctui_screen_free(screen);
  drawn_begin();
  screen = render(&nv, 6, 32);
  CTUI_TEST_ASSERT(drawn_at(screen, 0, 6, 4) && drawn_at(screen, 0, 30, 2) &&
                       ctui_test_row_contains(screen, 0, "Wi-Fi ") &&
                       !ctui_test_row_contains(screen, 0, "on"),
                   "in a look: the switch a toggle, ↻ a chip");
  CTUI_TEST_ASSERT(drawn_at(screen, 1, 0, 4) && drawn_at(screen, 1, 28, 2) &&
                       drawn_at(screen, 1, 30, 2) &&
                       ctui_test_row_contains(screen, 1, " HomeWLAN") &&
                       drawn_at(screen, 3, 0, 4) && drawn_cells(screen, 3) == 4,
                   "... bars, lock and ✕ drawn; an open one: the bars alone");
  ctui_screen_free(screen);
  drawn_end();
  {
    char dc[256];
    CTUI_TEST_ASSERT(ctui_wm_netview_click(&nv, 1, 30, dc, sizeof dc) &&
                         strstr(dc, "\"disconnect\"") &&
                         ctui_wm_netview_click(&nv, 0, 8, dc, sizeof dc) &&
                         strstr(dc, "\"wifi\"") &&
                         ctui_wm_netview_click(&nv, 0, 30, dc, sizeof dc) &&
                         strstr(dc, "\"scan\""),
                     "... the clicks land on them");
  }

  char cmd[512];
  CTUI_TEST_ASSERT(ctui_wm_netview_click(&nv, 0, 1, cmd, sizeof cmd) &&
                       strcmp(cmd, "{\"cmd\":\"network\",\"action\":\"wifi\","
                                   "\"value\":0}") == 0,
                   "\"Wi-Fi on\" switches it off");
  CTUI_TEST_ASSERT(ctui_wm_netview_click(&nv, 0, 31, cmd, sizeof cmd) &&
                       strstr(cmd, "\"action\":\"scan\""),
                   "↻ scans");
  CTUI_TEST_ASSERT(ctui_wm_netview_click(&nv, 1, 31, cmd, sizeof cmd) &&
                       strstr(cmd, "\"action\":\"disconnect\","
                                   "\"ssid\":\"HomeWLAN\""),
                   "✕ disconnects");
  CTUI_TEST_ASSERT(!ctui_wm_netview_click(&nv, 1, 8, cmd, sizeof cmd),
                   "the rest of the row in use does nothing");
  CTUI_TEST_ASSERT(ctui_wm_netview_click(&nv, 2, 8, cmd, sizeof cmd) &&
                       strstr(cmd, "\"action\":\"connect\","
                                   "\"ssid\":\"FRITZ!Box\""),
                   "another network's row connects it");
  CTUI_TEST_ASSERT(!ctui_wm_netview_click(&nv, 0, 20, cmd, sizeof cmd) &&
                       !ctui_wm_netview_click(&nv, 5, 3, cmd, sizeof cmd),
                   "the header's middle and empty rows: nothing");

  /* a cable in, connecting */
  n.devices[1].state = 70;
  ctui_wm_network_set(&n.devices[1].active, "/A/3");
  a = ctui_wm_network_active(&n, "/A/3");
  ctui_wm_network_set(&a->id, "Wired connection 1");
  ctui_wm_network_set(&a->type, "802-3-ethernet");
  n.connectivity = 3;
  load(&n, &nv);
  screen = render(&nv, 6, 32);
  CTUI_TEST_ASSERT(
      ctui_test_row_contains(screen, 0, "limited") &&
          ctui_test_row_contains(screen, 1, "Wired connection 1") &&
          ctui_test_row_contains(screen, 1, "…") &&
          ctui_test_row_contains(screen, 2, "HomeWLAN"),
      "limited connectivity in the header; the wired device "
      "first, connecting");
  ctui_screen_free(screen);
  CTUI_TEST_ASSERT(ctui_wm_netview_click(&nv, 1, 31, cmd, sizeof cmd) &&
                       strstr(cmd, "\"action\":\"disconnect\","
                                   "\"device\":\"enp10s0\""),
                   "… cancels, by device");
  n.devices[1].state = 30;
  load(&n, &nv);
  screen = render(&nv, 6, 32);
  ctui_screen_free(screen);
  CTUI_TEST_ASSERT(ctui_wm_netview_click(&nv, 1, 8, cmd, sizeof cmd) &&
                       strstr(cmd, "\"action\":\"connect\","
                                   "\"device\":\"enp10s0\""),
                   "a disconnected wired device's row connects it");

  /* --- one row --- */
  screen = render(&nv, 1, 32);
  CTUI_TEST_ASSERT(ctui_test_row_contains(screen, 0, "▂▄▆█ HomeWLAN (limited)"),
                   "one row: the connection in use and its connectivity");
  ctui_screen_free(screen);
  drawn_begin();
  screen = render(&nv, 1, 32);
  CTUI_TEST_ASSERT(
      drawn_at(screen, 0, 0, 4) && drawn_cells(screen, 0) == 4 &&
          ctui_test_row_contains(screen, 0, " HomeWLAN (limited)") &&
          !ctui_test_row_contains(screen, 0, "▂"),
      "in a look: the bars drawn over their 4 cells");
  ctui_screen_free(screen);
  drawn_end();
  ctui_wm_network_set(&n.primary, "/");
  n.state = 20;
  n.wifi_enabled = 0;
  n.devices[1].state = 20;
  load(&n, &nv);
  screen = render(&nv, 1, 32);
  CTUI_TEST_ASSERT(ctui_test_row_contains(screen, 0, "wifi off"),
                   "... none, Wi-Fi off: says so");
  ctui_screen_free(screen);
  screen = render(&nv, 4, 32);
  CTUI_TEST_ASSERT(ctui_test_row_contains(screen, 0, "Wi-Fi off") &&
                       ctui_test_row_contains(screen, 0, "disconnected") &&
                       !ctui_test_row_contains(screen, 0, "↻") &&
                       !ctui_test_row_contains(screen, 1, "HomeWLAN"),
                   "full layout, Wi-Fi off: no scan, no networks");
  ctui_screen_free(screen);
  CTUI_TEST_ASSERT(ctui_wm_netview_click(&nv, 0, 7, cmd, sizeof cmd) &&
                       strstr(cmd, "\"value\":1"),
                   "\"Wi-Fi off\" switches it on");
  n.wifi_hardware = 0;
  load(&n, &nv);
  screen = render(&nv, 4, 32);
  CTUI_TEST_ASSERT(ctui_test_row_contains(screen, 0, "off (switch)"),
                   "the hardware switch is off: says so");
  ctui_screen_free(screen);
  CTUI_TEST_ASSERT(!ctui_wm_netview_click(&nv, 0, 7, cmd, sizeof cmd),
                   "... and can't be flipped from here");

  n.loaded = 0;
  load(&n, &nv);
  screen = render(&nv, 3, 32);
  CTUI_TEST_ASSERT(ctui_test_row_contains(screen, 0, "no network"),
                   "no NetworkManager: the empty text");
  ctui_screen_free(screen);

  ctui_wm_netview_clear(&nv);
  ctui_wm_network_free(&n);
  return ctui_test_summary();
}
