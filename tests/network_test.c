/* The network store (network.c) without a bus: what its JSON makes of
 * NetworkManager's objects; and the network widget (widgets/netview.c)
 * rendering both layouts and hit-testing. The bus side and the secret
 * agent (agents/nmagent.c) against tools/nm_fake.py on a private bus
 * (tests/bus_fake.h). */
/* strdup(), mkdtemp(), kill() are POSIX, not C11 */
#define _DEFAULT_SOURCE

#include "agents/nmagent.h"
#include "services/network.h"
#include "widgets/netview.h"

#include "ctui.h"
#include "ctui_test.h"

#include "bus_fake.h"
#include "drawn_fixture.h"
#include <stdlib.h>
#include <string.h>

static void fill_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  self->w = comp->cols;
  self->h = comp->rows;
}

static CTUI_JSON *snapshot(const CTUI_WM_NETWORK *network) {
  CTUI_BUF buf = {0};
  ctui_wm_network_json(network, &buf);
  char err[128] = "";
  CTUI_JSON *msg = ctui_json_parse(buf.s, err, sizeof err);

  CTUI_TEST_ASSERT(msg && !strchr(buf.s, '\n'),
                   "network JSON parses and is one line");
  free(buf.s);
  return msg;
}

static void load(const CTUI_WM_NETWORK *network, CTUI_WM_NETVIEW *view) {
  CTUI_JSON *msg = snapshot(network);
  CTUI_TEST_ASSERT(ctui_wm_netview_load(view, msg),
                   "widget takes the snapshot");
  ctui_json_free(msg);
}

static CTUI_SCREEN *render(CTUI_WM_NETVIEW *view, int rows, int cols) {
  CTUI_SCREEN *screen = ctui_screen_create(rows, cols);
  CTUI_WIDGET widget =
      ctui_widget_make(0, 0, 0, 0, view, ctui_wm_netview_render, fill_layout);
  CTUI_WIDGET *widgets[] = {&widget};
  CTUI_APP app;
  ctui_app_init(&app, widgets, 1, rows, cols);
  ctui_app_render(&app, screen);
  ctui_app_free(&app);

  return screen;
}

static const CTUI_JSON *net_at(const CTUI_JSON *msg, int i) {
  const CTUI_JSON *nets =
      ctui_json_get(ctui_json_get(msg, "network"), "networks");
  return nets && i < nets->count ? &nets->items[i] : NULL;
}

static const char *field(const CTUI_JSON *value, const char *key) {
  return ctui_json_str(ctui_json_get(value, key), "?");
}

static void ap(CTUI_WM_NETWORK *network, const char *path, const char *ssid,
               int strength, int secure) {
  CTUI_WM_NET_AP *net_ap = ctui_wm_network_ap(network, path);
  ctui_wm_network_set(&net_ap->ssid, ssid);
  net_ap->strength = strength;
  net_ap->secure = secure;
}

static void saved(CTUI_WM_NETWORK *network, const char *path, const char *id,
                  const char *type, const char *ssid) {
  CTUI_WM_NET_SAVED *net_saved = ctui_wm_network_saved(network, path);
  ctui_wm_network_set(&net_saved->id, id);
  ctui_wm_network_set(&net_saved->type, type);

  if (ssid) {
    ctui_wm_network_set(&net_saved->ssid, ssid);
  }

  net_saved->loaded = 1;
}

static void device(CTUI_WM_NETWORK *network, const char *path,
                   const char *iface, unsigned type, unsigned state,
                   const char *active, const char *ap_path,
                   const char *const *aps) {
  CTUI_WM_NET_DEVICE *net_device = ctui_wm_network_device(network, path);
  ctui_wm_network_set(&net_device->iface, iface);
  net_device->type = type;
  net_device->state = state;
  net_device->managed = 1;
  ctui_wm_network_set(&net_device->active, active);
  ctui_wm_network_set(&net_device->ap, ap_path);

  for (int i = 0; aps && aps[i]; i++) {
    net_device->aps =
        realloc(net_device->aps,
                (size_t)(net_device->ap_count + 1) * sizeof *net_device->aps);
    net_device->aps[net_device->ap_count++] = strdup(aps[i]);
  }
}

/* --- the bus side: tools/nm_fake.py, the agent answering prompts --- */

static char g_json[16384];
static char g_tunnels[4096]; /* the WireGuard tunnels' JSON */

static void bus_changed(CTUI_WM_NETWORK *network, void *userdata) {
  (void)userdata;
  CTUI_BUF out = {0};

  ctui_wm_network_json(network, &out);
  snprintf(g_json, sizeof g_json, "%s", out.s);
  out.len = 0;
  ctui_wm_network_wireguard_json(network, &out);
  snprintf(g_tunnels, sizeof g_tunnels, "%s", out.s);
  free(out.s);
}

static int json_has(void *text) { return strstr(g_json, text) != NULL; }

static int wg_has(void *text) { return strstr(g_tunnels, text) != NULL; }

static int wg_has_not(void *text) { return !strstr(g_tunnels, text); }

/* keys from WireGuard's own documentation: well-formed, nobody's */
#define WG_PRIV "yAnz5TF+lXXJte14tji3zlMNq+hd2rYUIgJBgB3fBmk="
#define WG_PEER "xTIBA5rboUvnH4htodjb6e697QjLERt1NAB4mZqp8Dg="

static const char WG_WORK[] = "[Interface]\n"
                              "PrivateKey = " WG_PRIV "\n"
                              "Address = 10.8.0.2/24, fd00:8::2/64\n"
                              "DNS = 10.8.0.1, corp.example\n"
                              "PostUp = iptables -A FORWARD\n"
                              "\n"
                              "[Peer]\n"
                              "PublicKey = " WG_PEER "\n"
                              "AllowedIPs = 10.8.0.0/24, 192.168.50.0/24\n"
                              "Endpoint = vpn.example.com:51820\n"
                              "PersistentKeepalive = 25\n";

static void test_wireguard(BUS_FAKE *fake, CTUI_WM_NETWORK *network) {
  /* NM's external wrapper of Mullvad's device: not a tunnel, can't be
   * taken down from here (that broke Mullvad's tunnel) */
  CTUI_TEST_ASSERT(
      bus_fake_until(fake, wg_has, "\"loaded\":true", 3000) &&
          !strstr(g_tunnels, "wg0-mullvad") &&
          ctui_wm_network_wireguard(network, "wg-down", "wg0-mullvad", NULL, 0,
                                    NULL) == -1 &&
          ctui_wm_network_wireguard(network, "wg-up", "wg0-mullvad", NULL, 0,
                                    NULL) == -1,
      "an external WireGuard connection is left out (%s)", g_tunnels);
  CTUI_TEST_ASSERT(
      ctui_wm_network_wireguard(network, "wg-import", "work", WG_WORK,
                                sizeof WG_WORK - 1, "alice") == 0 &&
          strstr(network->wg_message, "not run (wg-quick only): PostUp") &&
          bus_fake_logged(fake, "nm",
                          "AddConnection2 wireguard work if=work auto=0 "
                          "perm=user:alice: peers=vpn.example.com:51820 "
                          "[10.8.0.0/24,192.168.50.0/24] ka=25 "
                          "ipv4=manual:10.8.0.2/24 dns=1 search=corp.example "
                          "ipv6=manual:fd00:8::2/64 dns=0 search=corp.example "
                          "flags=1",
                          3000),
      "a .conf imported: NM got its settings, owned by the user, the "
      "skipped PostUp said");
  CTUI_TEST_ASSERT(
      bus_fake_until(fake, wg_has, "\"name\":\"work\",\"uuid\":\"", 3000) &&
          strstr(g_tunnels,
                 "\"state\":\"\",\"endpoint\":\"vpn.example.com:"
                 "51820\",\"address\":\"10.8.0.2/24\",\"full\":false"),
      "the tunnel back from GetSettings: endpoint, address (%s)", g_tunnels);
  CTUI_TEST_ASSERT(
      ctui_wm_network_wireguard(network, "wg-up", "work", NULL, 0, NULL) == 0 &&
          bus_fake_until(fake, wg_has, "\"state\":\"connecting\"", 3000) &&
          bus_fake_until(fake, wg_has, "\"state\":\"connected\"", 3000),
      "up by name: connecting, then connected (%s)", g_tunnels);
  CTUI_TEST_ASSERT(ctui_wm_network_wireguard(network, "wg-down", "work", NULL,
                                             0, NULL) == 0 &&
                       bus_fake_logged(fake, "nm", "disconnected work", 3000) &&
                       bus_fake_until(fake, wg_has, "\"state\":\"\"", 3000),
                   "and down");

  /* the same name again: replaced, not a second one; full route now */
  static const char full[] =
      "[Interface]\nPrivateKey=" WG_PRIV "\nAddress=10.8.0.3/32\nDNS=10.8.0.1\n"
      "[Peer]\nPublicKey=" WG_PEER
      "\nAllowedIPs=0.0.0.0/0\nEndpoint=1.2.3.4:51820\n";
  CTUI_TEST_ASSERT(
      ctui_wm_network_wireguard(network, "wg-import", "work", full,
                                sizeof full - 1, "alice") == 0 &&
          bus_fake_logged(fake, "nm",
                          "Update2 wireguard work if=work auto=0 "
                          "perm=user:alice: peers=1.2.3.4:51820 [0.0.0.0/0] "
                          "ipv4=manual:10.8.0.3/32 dns=1 search=~ prio=-50 "
                          "ipv6=disabled: dns=0 search=",
                          3000) &&
          bus_fake_until(fake, wg_has, "\"full\":true", 3000) &&
          strstr(g_tunnels, "\"address\":\"10.8.0.3/32\"") &&
          !strstr(strstr(g_tunnels, "work") + 4, "\"name\":\"work\""),
      "re-imported: updated in place, every lookup to its DNS (%s)", g_tunnels);

  CTUI_TEST_ASSERT(ctui_wm_network_wireguard(network, "wg-import", "broken",
                                             "[Interface]\n", 12,
                                             "alice") == -1 &&
                       strstr(network->wg_message, "broken: no PrivateKey"),
                   "a .conf that doesn't parse: refused, said why (%s)",
                   network->wg_message ? network->wg_message : "");
  CTUI_TEST_ASSERT(
      ctui_wm_network_wireguard(network, "wg-import", "refuse-me", full,
                                sizeof full - 1, "alice") == 0 &&
          bus_fake_until(fake, wg_has, "import refuse-me: refused for the test",
                         3000),
      "NM refused: its reason in the message (%s)", g_tunnels);
  CTUI_TEST_ASSERT(ctui_wm_network_wireguard(network, "wg-up", "nope", NULL, 0,
                                             NULL) == -1 &&
                       ctui_wm_network_wireguard(network, "wg-down", "work",
                                                 NULL, 0, NULL) == -1 &&
                       ctui_wm_network_wireguard(network, "wg-import", "", full,
                                                 sizeof full - 1,
                                                 "alice") == -1,
                   "no such tunnel, one that isn't up, no name: refused");
  CTUI_TEST_ASSERT(
      ctui_wm_network_wireguard(network, "wg-delete", "work", NULL, 0, NULL) ==
              0 &&
          bus_fake_logged(fake, "nm", "Delete work", 3000) &&
          bus_fake_until(fake, wg_has_not, "\"name\":\"work\"", 3000),
      "deleted");
}

static int has_not(void *text) { return !strstr(g_json, text); }

static int asking(void *arg) {
  CTUI_WM_PROMPTS *prompts = arg;
  return prompts->count > 0;
}

static int no_prompt(void *arg) {
  CTUI_WM_PROMPTS *prompts = arg;
  return prompts->count == 0;
}

static int agent_ready(void *arg) {
  CTUI_WM_NMAGENT *agent = arg;
  return agent->registered;
}

static void answer(CTUI_WM_PROMPTS *prompts, const char *value) {
  const char *values[] = {value};
  ctui_wm_prompts_answer(prompts, prompts->items[0].id, prompts->items[0].round,
                         values, 1);
}

static void test_bus(void) {
  BUS_FAKE fake;
  if (bus_fake_open(&fake) != 0) {
    return;
  }

  CTUI_TEST_ASSERT(
      bus_fake_run(&fake, "nm", "org.freedesktop.NetworkManager", NULL) == 0,
      "the fake NetworkManager is up");
  CTUI_WM_NETWORK network;
  ctui_wm_network_init(&network);
  network.changed = bus_changed;
  CTUI_WM_PROMPTS prompts;
  ctui_wm_prompts_init(&prompts);

  CTUI_WM_NMAGENT agent = {0};
  CTUI_TEST_ASSERT(ctui_wm_network_bus(&network, fake.bus) == 0 &&
                       ctui_wm_nmagent_start(&agent, fake.bus, &prompts) == 0,
                   "followed on the bus, the agent exported");
  CTUI_TEST_ASSERT(
      bus_fake_until(&fake, json_has, "\"ssid\":\"FarAway\"", 5000) &&
          bus_fake_until(&fake, json_has, "\"primary\":{\"name\":\"HomeNet\"",
                         3000) &&
          bus_fake_until(&fake, json_has, "\"known\":true,\"state\":\"active\"",
                         3000) &&
          bus_fake_until(&fake, agent_ready, &agent, 3000),
      "NM's objects read, the agent registered (%s)", g_json);
  CTUI_TEST_ASSERT(
      strstr(g_json, "\"state\":\"connected\",\"connectivity\":\"full\"") &&
          strstr(g_json, "\"wifi\":{\"enabled\":true,\"hardware\":true,"
                         "\"device\":true}") &&
          strstr(g_json, "{\"device\":\"eth0\"") &&
          strstr(g_json, "\"networks\":[{\"ssid\":\"HomeNet\",\"strength\":82,"
                         "\"secure\":true,\"known\":true,\"state\":"
                         "\"active\"}") &&
          strstr(g_json, "{\"ssid\":\"CoffeeShop\",\"strength\":41,"
                         "\"secure\":false,\"known\":false"),
      "the state as JSON (%s)", g_json);

  bus_fake_signal(&fake, "nm", SIGUSR1);
  CTUI_TEST_ASSERT(
      bus_fake_until(&fake, json_has, "\"connectivity\":\"limited\"", 3000),
      "connectivity followed");
  CTUI_TEST_ASSERT(ctui_wm_network_command(&network, "scan", NULL, NULL, 0) ==
                           0 &&
                       bus_fake_logged(&fake, "nm", "scan done", 3000),
                   "a scan asked for");
  CTUI_TEST_ASSERT(
      ctui_wm_network_command(&network, "disconnect", "HomeNet", NULL, 0) ==
              0 &&
          bus_fake_until(&fake, json_has, "\"primary\":null", 3000),
      "disconnected (%s)", g_json);
  CTUI_TEST_ASSERT(
      ctui_wm_network_command(&network, "connect", "CoffeeShop", NULL, 0) ==
              0 &&
          bus_fake_until(&fake, json_has, "\"state\":\"connecting\"", 3000) &&
          bus_fake_until(&fake, json_has,
                         "\"primary\":{\"name\":\"CoffeeShop\"", 3000) &&
          strstr(g_json, "\"secure\":false,\"known\":true,\"state\":"
                         "\"active\""),
      "an open network: saved and connected (%s)", g_json);

  /* a secured one: NM asks the agent; a wrong password, then the right */
  CTUI_TEST_ASSERT(
      ctui_wm_network_command(&network, "connect", "Neighbour", NULL, 0) == 0 &&
          bus_fake_until(&fake, asking, &prompts, 3000) &&
          prompts.items[0].field_count == 1 &&
          prompts.items[0].fields[0].secret &&
          strstr(prompts.items[0].text, "Neighbour"),
      "a secured network: its password asked for");
  answer(&prompts, "short");
  CTUI_TEST_ASSERT(prompts.count == 1 && prompts.items[0].error,
                   "too short for WPA: asked again (%s)",
                   prompts.items[0].error ? prompts.items[0].error : "");
  int round = prompts.items[0].round;

  answer(&prompts, "wrongpass");
  CTUI_TEST_ASSERT(bus_fake_logged(&fake, "nm", "psk 'wrongpass'", 3000) &&
                       bus_fake_until(&fake, asking, &prompts, 3000),
                   "NM didn't take it: asked again");
  bus_fake_settle(&fake, 100);
  CTUI_TEST_ASSERT(prompts.count == 1 && prompts.items[0].round != round,
                   "a new round of the prompt");
  answer(&prompts, "hunter22");
  CTUI_TEST_ASSERT(bus_fake_logged(&fake, "nm", "connected Neighbour", 3000) &&
                       bus_fake_until(&fake, json_has,
                                      "\"primary\":{\"name\":\"Neighbour\"",
                                      3000) &&
                       prompts.count == 0,
                   "the right one: connected");
  CTUI_TEST_ASSERT(
      ctui_wm_network_command(&network, "connect", "FarAway", NULL, 0) == 0 &&
          bus_fake_until(&fake, asking, &prompts, 3000),
      "another: asked");
  bus_fake_signal(&fake, "nm", SIGUSR2);
  CTUI_TEST_ASSERT(bus_fake_logged(&fake, "nm", "CancelGetSecrets", 3000) &&
                       bus_fake_until(&fake, no_prompt, &prompts, 3000),
                   "NM cancelled: the prompt went");
  CTUI_TEST_ASSERT(
      ctui_wm_network_command(&network, "connect", "FarAway", NULL, 0) == 0 &&
          bus_fake_logged(&fake, "nm", "connected FarAway", 3000) &&
          prompts.count == 0,
      "saved meanwhile: connected without asking");
  CTUI_TEST_ASSERT(
      ctui_wm_network_command(&network, "forget", "Neighbour", NULL, 0) == 0 &&
          bus_fake_logged(&fake, "nm", "Delete Neighbour", 3000),
      "a network forgotten");
  bus_fake_settle(&fake, 100);
  CTUI_TEST_ASSERT(
      ctui_wm_network_command(&network, "connect", "Neighbour", NULL, 0) == 0 &&
          bus_fake_until(&fake, asking, &prompts, 3000),
      "so it's new again: asked once more");

  if (prompts.count) {
    ctui_wm_prompts_cancel(&prompts, prompts.items[0].id);
  }

  CTUI_TEST_ASSERT(bus_fake_logged(&fake, "nm", "UserCanceled", 3000) &&
                       prompts.count == 0,
                   "the user cancelled: NM is told");

  CTUI_TEST_ASSERT(
      ctui_wm_network_command(&network, "forget", "CoffeeShop", NULL, 0) == 0 &&
          bus_fake_logged(&fake, "nm", "Delete CoffeeShop", 3000) &&
          bus_fake_until(&fake, has_not, "\"secure\":false,\"known\":true",
                         3000),
      "forgotten: not known any more");
  CTUI_TEST_ASSERT(
      ctui_wm_network_command(&network, "connect", NULL, "eth0", 0) == 0 &&
          bus_fake_logged(&fake, "nm", "connected Wired connection 1", 3000),
      "the wired device connected");
  CTUI_TEST_ASSERT(
      ctui_wm_network_command(&network, "disconnect", NULL, "eth0", 0) == 0 &&
          bus_fake_logged(&fake, "nm", "disconnected Wired connection 1", 3000),
      "and disconnected");
  CTUI_TEST_ASSERT(
      ctui_wm_network_command(&network, "wifi", NULL, NULL, 0) == 0 &&
          bus_fake_until(&fake, json_has, "\"wifi\":{\"enabled\":false", 3000),
      "Wi-Fi switched off");
  CTUI_TEST_ASSERT(
      ctui_wm_network_command(&network, "connect", NULL, "eth9", 0) == -1 &&
          ctui_wm_network_command(&network, "teleport", NULL, NULL, 0) == -1 &&
          ctui_wm_network_command(&network, "forget", "", NULL, 0) == -1,
      "an unknown device or action: refused");

  test_wireguard(&fake, &network);

  bus_fake_signal(&fake, "nm", SIGTERM);
  CTUI_TEST_ASSERT(bus_fake_until(&fake, json_has, "\"loaded\":false", 3000) &&
                       strstr(g_json, "\"wired\":[],\"networks\":[]"),
                   "NM gone: everything forgotten (%s)", g_json);
  bus_fake_settle(&fake, 50);
  CTUI_TEST_ASSERT(!agent.owner && !agent.registered, "the agent waits for it");
  ctui_wm_nmagent_stop(&agent);
  ctui_wm_prompts_free(&prompts);
  ctui_wm_network_free(&network);
  bus_fake_close(&fake);
}

int main(void) {
  ctui_log_init(E_ALL);

  /* --- the store, shaped like this machine's NM --- */
  CTUI_WM_NETWORK network;
  ctui_wm_network_init(&network);

  CTUI_JSON *msg = snapshot(&network);
  CTUI_JSON *net = ctui_json_get(msg, "network");

  CTUI_TEST_ASSERT(!ctui_json_bool(ctui_json_get(net, "loaded"), 1) &&
                       ctui_json_get(net, "primary")->type == CTUI_JSON_NULL &&
                       strcmp(field(net, "state"), "unknown") == 0,
                   "empty: not loaded, no primary");
  ctui_json_free(msg);

  network.loaded = 1;
  network.state = 70;
  network.connectivity = 4;
  network.wifi_enabled = network.wifi_hardware = network.networking = 1;
  ctui_wm_network_set(&network.primary, "/A/1");
  static const char *const wlan_aps[] = {"/AP/1", "/AP/2", "/AP/3",
                                         "/AP/4", "/AP/5", NULL};

  device(&network, "/D/3", "wlan0", CTUI_WM_NM_DEVICE_WIFI, 100, "/A/1",
         "/AP/2", wlan_aps);
  device(&network, "/D/2", "enp10s0", CTUI_WM_NM_DEVICE_ETHERNET, 20, "/", "",
         NULL);
  device(&network, "/D/4", "virbr0", 13, 100, "/A/2", "", NULL);
  static const char *const p2p_aps[] = {"/AP/9", NULL};

  device(&network, "/D/5", "wlan1", CTUI_WM_NM_DEVICE_WIFI, 30, "/", "/",
         p2p_aps);
  network.devices[3].managed = 0;
  ap(&network, "/AP/1", "HomeWLAN", 75, 1);
  ap(&network, "/AP/2", "HomeWLAN", 57, 1);
  ap(&network, "/AP/3", "FRITZ!Box", 72, 4);
  ap(&network, "/AP/4", "Vodafone Hotspot", 40, 0);
  ap(&network, "/AP/5", "", 35, 1);
  ap(&network, "/AP/9", "Unmanaged", 99, 0);
  CTUI_WM_NET_ACTIVE *net_active = ctui_wm_network_active(&network, "/A/1");

  ctui_wm_network_set(&net_active->id, "HomeWLAN");
  ctui_wm_network_set(&net_active->type, "802-11-wireless");
  ctui_wm_network_set(&net_active->settings, "/S/1");
  net_active->state = 2;
  net_active = ctui_wm_network_active(&network, "/A/2");
  ctui_wm_network_set(&net_active->id, "virbr0");
  ctui_wm_network_set(&net_active->type, "bridge");
  saved(&network, "/S/1", "HomeWLAN", "802-11-wireless", "HomeWLAN");
  saved(&network, "/S/2", "FRITZ!Box", "802-11-wireless", "FRITZ!Box");
  saved(&network, "/S/3", "Wired connection 1", "802-3-ethernet", NULL);
  CTUI_TEST_ASSERT(ctui_wm_network_ap(&network, "/AP/1") == &network.aps[0] &&
                       network.ap_count == 6,
                   "objects are found by path, not added twice");

  msg = snapshot(&network);
  net = ctui_json_get(msg, "network");
  const CTUI_JSON *part = ctui_json_get(net, "primary");

  CTUI_TEST_ASSERT(
      strcmp(field(net, "state"), "connected") == 0 &&
          strcmp(field(net, "connectivity"), "full") == 0 &&
          ctui_json_bool(ctui_json_get(ctui_json_get(net, "wifi"), "device"),
                         0),
      "state, connectivity, a Wi-Fi device");
  CTUI_TEST_ASSERT(strcmp(field(part, "name"), "HomeWLAN") == 0 &&
                       strcmp(field(part, "type"), "wifi") == 0 &&
                       ctui_json_num(ctui_json_get(part, "strength"), 0) == 57,
                   "primary: the access point in use's strength");
  const CTUI_JSON *wired = ctui_json_get(net, "wired");
  CTUI_TEST_ASSERT(
      wired->count == 1 &&
          strcmp(field(&wired->items[0], "device"), "enp10s0") == 0 &&
          strcmp(field(&wired->items[0], "state"), "unavailable") == 0,
      "wired: ethernet only (no bridge), no cable = "
      "unavailable");
  const CTUI_JSON *nets = ctui_json_get(net, "networks");

  CTUI_TEST_ASSERT(nets->count == 3, "one entry per SSID, no hidden ones, "
                                     "nothing from an unmanaged device");
  CTUI_TEST_ASSERT(
      strcmp(field(net_at(msg, 0), "ssid"), "HomeWLAN") == 0 &&
          strcmp(field(net_at(msg, 0), "state"), "active") == 0 &&
          ctui_json_num(ctui_json_get(net_at(msg, 0), "strength"), 0) == 57 &&
          strcmp(field(net_at(msg, 1), "ssid"), "FRITZ!Box") == 0 &&
          ctui_json_bool(ctui_json_get(net_at(msg, 1), "known"), 0) &&
          ctui_json_bool(ctui_json_get(net_at(msg, 1), "secure"), 0) &&
          strcmp(field(net_at(msg, 2), "ssid"), "Vodafone Hotspot") == 0 &&
          !ctui_json_bool(ctui_json_get(net_at(msg, 2), "known"), 1) &&
          !ctui_json_bool(ctui_json_get(net_at(msg, 2), "secure"), 1),
      "the one in use first, then saved, then the rest; lock and saved "
      "flags");
  ctui_json_free(msg);

  ap(&network, "/AP/4", "Vodafone Hotspot", 90, 0);
  network.devices[0].state = 50;
  msg = snapshot(&network);
  CTUI_TEST_ASSERT(
      strcmp(field(net_at(msg, 0), "state"), "connecting") == 0 &&
          strcmp(field(net_at(msg, 1), "ssid"), "FRITZ!Box") == 0,
      "connecting still leads; saved beats a stronger unsaved one");
  ctui_json_free(msg);

  /* a hidden network: not in the scan, known by its saved SSID */
  network.devices[0].state = 100;
  ctui_wm_network_set(&network.devices[0].ap, "/AP/5");
  network.devices[0].ap_count = 4; /* /AP/1-2 gone, as if out of range */
  free(network.devices[0].aps[0]);
  network.devices[0].aps[0] = strdup("/AP/3");
  saved(&network, "/S/1", "Hidden", "802-11-wireless", "Hidden");
  msg = snapshot(&network);
  CTUI_TEST_ASSERT(strcmp(field(net_at(msg, 0), "ssid"), "Hidden") == 0 &&
                       strcmp(field(net_at(msg, 0), "state"), "active") == 0,
                   "the network in use shows even when it's not in the "
                   "scan");
  ctui_json_free(msg);
  saved(&network, "/S/1", "HomeWLAN", "802-11-wireless", "HomeWLAN");
  ctui_wm_network_set(&network.devices[0].ap, "/AP/2");
  free(network.devices[0].aps[0]);
  network.devices[0].aps[0] = strdup("/AP/1");
  network.devices[0].ap_count = 5;
  ap(&network, "/AP/4", "Vodafone Hotspot", 40, 0);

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
  CTUI_WM_NETVIEW view = ctui_wm_netview_make();
  load(&network, &view);
  CTUI_SCREEN *screen = render(&view, 6, 32);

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
  screen = render(&view, 6, 32);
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
    char disconnect_cmd[256];
    CTUI_TEST_ASSERT(ctui_wm_netview_click(&view, 1, 30, disconnect_cmd,
                                           sizeof disconnect_cmd) &&
                         strstr(disconnect_cmd, "\"disconnect\"") &&
                         ctui_wm_netview_click(&view, 0, 8, disconnect_cmd,
                                               sizeof disconnect_cmd) &&
                         strstr(disconnect_cmd, "\"wifi\"") &&
                         ctui_wm_netview_click(&view, 0, 30, disconnect_cmd,
                                               sizeof disconnect_cmd) &&
                         strstr(disconnect_cmd, "\"scan\""),
                     "... the clicks land on them");
  }

  char cmd[512];
  CTUI_TEST_ASSERT(ctui_wm_netview_click(&view, 0, 1, cmd, sizeof cmd) &&
                       strcmp(cmd, "{\"cmd\":\"network\",\"action\":\"wifi\","
                                   "\"value\":0}") == 0,
                   "\"Wi-Fi on\" switches it off");
  CTUI_TEST_ASSERT(ctui_wm_netview_click(&view, 0, 31, cmd, sizeof cmd) &&
                       strstr(cmd, "\"action\":\"scan\""),
                   "↻ scans");
  CTUI_TEST_ASSERT(ctui_wm_netview_click(&view, 1, 31, cmd, sizeof cmd) &&
                       strstr(cmd, "\"action\":\"disconnect\","
                                   "\"ssid\":\"HomeWLAN\""),
                   "✕ disconnects");
  CTUI_TEST_ASSERT(!ctui_wm_netview_click(&view, 1, 8, cmd, sizeof cmd),
                   "the rest of the row in use does nothing");
  CTUI_TEST_ASSERT(ctui_wm_netview_click(&view, 2, 8, cmd, sizeof cmd) &&
                       strstr(cmd, "\"action\":\"connect\","
                                   "\"ssid\":\"FRITZ!Box\""),
                   "another network's row connects it");
  CTUI_TEST_ASSERT(!ctui_wm_netview_click(&view, 0, 20, cmd, sizeof cmd) &&
                       !ctui_wm_netview_click(&view, 5, 3, cmd, sizeof cmd),
                   "the header's middle and empty rows: nothing");

  /* a cable in, connecting */
  network.devices[1].state = 70;
  ctui_wm_network_set(&network.devices[1].active, "/A/3");
  net_active = ctui_wm_network_active(&network, "/A/3");
  ctui_wm_network_set(&net_active->id, "Wired connection 1");
  ctui_wm_network_set(&net_active->type, "802-3-ethernet");
  network.connectivity = 3;
  load(&network, &view);
  screen = render(&view, 6, 32);
  CTUI_TEST_ASSERT(
      ctui_test_row_contains(screen, 0, "limited") &&
          ctui_test_row_contains(screen, 1, "Wired connection 1") &&
          ctui_test_row_contains(screen, 1, "…") &&
          ctui_test_row_contains(screen, 2, "HomeWLAN"),
      "limited connectivity in the header; the wired device "
      "first, connecting");
  ctui_screen_free(screen);
  CTUI_TEST_ASSERT(ctui_wm_netview_click(&view, 1, 31, cmd, sizeof cmd) &&
                       strstr(cmd, "\"action\":\"disconnect\","
                                   "\"device\":\"enp10s0\""),
                   "… cancels, by device");
  network.devices[1].state = 30;
  load(&network, &view);
  screen = render(&view, 6, 32);
  ctui_screen_free(screen);
  CTUI_TEST_ASSERT(ctui_wm_netview_click(&view, 1, 8, cmd, sizeof cmd) &&
                       strstr(cmd, "\"action\":\"connect\","
                                   "\"device\":\"enp10s0\""),
                   "a disconnected wired device's row connects it");

  /* --- one row --- */
  screen = render(&view, 1, 32);
  CTUI_TEST_ASSERT(ctui_test_row_contains(screen, 0, "▂▄▆█ HomeWLAN (limited)"),
                   "one row: the connection in use and its connectivity");
  ctui_screen_free(screen);
  drawn_begin();
  screen = render(&view, 1, 32);
  CTUI_TEST_ASSERT(
      drawn_at(screen, 0, 0, 4) && drawn_cells(screen, 0) == 4 &&
          ctui_test_row_contains(screen, 0, " HomeWLAN (limited)") &&
          !ctui_test_row_contains(screen, 0, "▂"),
      "in a look: the bars drawn over their 4 cells");
  ctui_screen_free(screen);
  drawn_end();
  ctui_wm_network_set(&network.primary, "/");
  network.state = 20;
  network.wifi_enabled = 0;
  network.devices[1].state = 20;
  load(&network, &view);
  screen = render(&view, 1, 32);
  CTUI_TEST_ASSERT(ctui_test_row_contains(screen, 0, "wifi off"),
                   "... none, Wi-Fi off: says so");
  ctui_screen_free(screen);
  screen = render(&view, 4, 32);
  CTUI_TEST_ASSERT(ctui_test_row_contains(screen, 0, "Wi-Fi off") &&
                       ctui_test_row_contains(screen, 0, "disconnected") &&
                       !ctui_test_row_contains(screen, 0, "↻") &&
                       !ctui_test_row_contains(screen, 1, "HomeWLAN"),
                   "full layout, Wi-Fi off: no scan, no networks");
  ctui_screen_free(screen);
  CTUI_TEST_ASSERT(ctui_wm_netview_click(&view, 0, 7, cmd, sizeof cmd) &&
                       strstr(cmd, "\"value\":1"),
                   "\"Wi-Fi off\" switches it on");
  network.wifi_hardware = 0;
  load(&network, &view);
  screen = render(&view, 4, 32);
  CTUI_TEST_ASSERT(ctui_test_row_contains(screen, 0, "off (switch)"),
                   "the hardware switch is off: says so");
  ctui_screen_free(screen);
  CTUI_TEST_ASSERT(!ctui_wm_netview_click(&view, 0, 7, cmd, sizeof cmd),
                   "... and can't be flipped from here");

  network.loaded = 0;
  load(&network, &view);
  screen = render(&view, 3, 32);
  CTUI_TEST_ASSERT(ctui_test_row_contains(screen, 0, "no network"),
                   "no NetworkManager: the empty text");
  ctui_screen_free(screen);

  ctui_wm_netview_clear(&view);
  ctui_wm_network_free(&network);
  test_bus();

  return ctui_test_summary();
}
