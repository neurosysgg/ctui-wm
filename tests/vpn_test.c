/* The VPN store (vpn.c) without Mullvad: the status lines (mullvad-cli
 * 2026.5's, the location of a disconnected tunnel left out), the relay
 * text, the state shown, its JSON, the commands each state allows. Then
 * the whole service against tools/systemd_fake.py on a private bus (the
 * unit started, stopped, refused, missing) and tools/mullvad_fake.py as
 * `mullvad` (never the real daemon or tunnel). */
/* strdup(), mkdtemp(), setenv() are POSIX, not C11 */
#define _DEFAULT_SOURCE

#include "services/vpn.h"
#include "widgets/vpnview.h"

#include "ctui.h"
#include "ctui_test.h"

#include "bus_fake.h"
#include "drawn_fixture.h"

#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static const char DISCONNECTED[] =
    "{\"state\":\"disconnected\",\"details\":{\"location\":{\"latitude\":"
    "52.6063,\"longitude\":11.867,\"ipv4\":\"192.0.2.7\",\"ipv6\":null,"
    "\"mullvad_exit_ip\":false,\"hostname\":null,\"city\":\"Stendal\","
    "\"country\":\"Germany\",\"entry_hostname\":null,\"entry_city\":null,"
    "\"entry_country\":null},\"locked_down\":false}}";

static const char CONNECTED[] =
    "{\"state\":\"connected\",\"details\":{\"endpoint\":{\"address\":"
    "\"198.51.100.1:51820\",\"protocol\":\"udp\",\"tunnel_type\":"
    "\"wireguard\"},\"location\":{\"latitude\":47.37,\"longitude\":8.54,"
    "\"ipv4\":\"198.51.100.9\",\"ipv6\":null,\"mullvad_exit_ip\":true,"
    "\"hostname\":\"ch-zrh-wg-001\",\"city\":\"Zurich\",\"country\":"
    "\"Switzerland\",\"entry_hostname\":null,\"entry_city\":null,"
    "\"entry_country\":null},\"feature_indicators\":[\"Quantum Resistance\"]"
    ",\"locked_down\":true}}";

/* `mullvad relay get && mullvad relay list`, trimmed */
static const char RELAYS[] =
    "Generic constraints\n"
    "    Location:               city ch zrh\n"
    "    Provider(s):            any\n"
    "    Ownership:              any\n"
    "WireGuard constraints\n"
    "    IP protocol:            any\n"
    "    Multihop state:         disabled\n"
    "    Multihop entry:         country se\n"
    "Albania (al)\n"
    "\tTirana (tia) @ 41.32795°N, 19.81902°W\n"
    "\t\tal-tia-wg-001 (103.124.165.2, 2a04:27c0:0:e::f001) - hosted by "
    "iRegister (rented)\n"
    "\n"
    "Australia (au)\n"
    "\tAdelaide (adl) @ -34.92123°N, 138.59950°W\n"
    "\t\tau-adl-wg-301 (103.214.20.50, 2404:f780:0:deb::c1f) - hosted by "
    "hostuniversal (rented)\n"
    "\tBrisbane (bne) @ -27.47100°N, 153.02340°W\n"
    "\n"
    "Côte d'Ivoire (ci)\n"
    "\tAbidjan (abj) @ 5.30°N, -4.01°W\n"
    "Not a country\n"
    "(xx)\n"
    "Switzerland (ch)\n"
    "\tZurich (zrh) @ 47.37°N, 8.54°W\n"
    "\tno city here\n";

static int g_changes;
static void count_change(CTUI_WM_VPN *v, void *userdata) {
  (void)v;
  (void)userdata;
  g_changes++;
}

static void test_store(void) {
  CTUI_WM_VPN v;
  ctui_wm_vpn_init(&v);
  v.changed = count_change;
  CTUI_TEST_ASSERT(!v.loaded && strcmp(ctui_wm_vpn_shown(&v), "off") == 0,
                   "nothing known yet: off");

  CTUI_TEST_ASSERT(ctui_wm_vpn_status(&v, CONNECTED) == 0 &&
                       strcmp(v.state, "connected") == 0 &&
                       strcmp(v.country, "Switzerland") == 0 &&
                       strcmp(v.city, "Zurich") == 0 &&
                       strcmp(v.hostname, "ch-zrh-wg-001") == 0 &&
                       v.locked_down,
                   "connected: the exit's country, city, relay; lockdown");
  CTUI_TEST_ASSERT(ctui_wm_vpn_status(&v, DISCONNECTED) == 0 &&
                       strcmp(v.state, "disconnected") == 0 &&
                       strcmp(v.country, "") == 0 && strcmp(v.city, "") == 0 &&
                       !v.locked_down,
                   "disconnected: the machine's own location isn't an exit");
  CTUI_TEST_ASSERT(
      ctui_wm_vpn_status(
          &v, "{\"state\":\"disconnecting\",\"details\":\"nothing\"}") == 0 &&
          strcmp(v.state, "disconnecting") == 0,
      "disconnecting: details are a string");
  CTUI_TEST_ASSERT(
      ctui_wm_vpn_status(&v, "{\"state\":\"error\",\"details\":{\"cause\":{"
                             "\"reason\":\"is_offline\"},"
                             "\"block_failure\":null}}") == 0 &&
          strcmp(v.state, "error") == 0 && strcmp(v.cause, "is_offline") == 0,
      "error: its cause");
  CTUI_TEST_ASSERT(ctui_wm_vpn_status(&v, "{\"state\":\"bogus\"}") == -1 &&
                       ctui_wm_vpn_status(&v, "Error: no daemon") == -1 &&
                       ctui_wm_vpn_status(&v, "") == -1 &&
                       ctui_wm_vpn_status(&v, "[1,2]") == -1 &&
                       strcmp(v.state, "error") == 0,
                   "not a status line: the store stays");

  CTUI_TEST_ASSERT(ctui_wm_vpn_relays(&v, RELAYS) == 4 && v.country_count == 4,
                   "four countries (not the stray lines)");
  CTUI_TEST_ASSERT(v.country_count == 4 &&
                       strcmp(v.countries[0].code, "al") == 0 &&
                       strcmp(v.countries[0].name, "Albania") == 0 &&
                       v.countries[1].city_count == 2 &&
                       strcmp(v.countries[1].cities[1].name, "Brisbane") == 0 &&
                       strcmp(v.countries[1].cities[1].code, "bne") == 0 &&
                       strcmp(v.countries[2].name, "Côte d'Ivoire") == 0 &&
                       v.countries[3].city_count == 1,
                   "names, codes, cities under their country (relays skipped)");
  CTUI_TEST_ASSERT(strcmp(v.relay_country, "ch") == 0 &&
                       strcmp(v.relay_city, "zrh") == 0,
                   "the constraint: the first Location line, not multihop's");
  CTUI_TEST_ASSERT(ctui_wm_vpn_relays(&v, "    Location:     any\n") == 0 &&
                       v.country_count == 4 &&
                       strcmp(v.relay_country, "any") == 0 && !v.relay_city[0],
                   "no countries in the text: the list stays; any");
  ctui_wm_vpn_relays(&v, "    Location:  hostname se got se-got-wg-001\n");
  CTUI_TEST_ASSERT(strcmp(v.relay_country, "se") == 0 &&
                       strcmp(v.relay_city, "got") == 0,
                   "a hostname constraint: its country and city");
  ctui_wm_vpn_relays(&v, "    Location:  country ch\n");
  CTUI_TEST_ASSERT(strcmp(v.relay_country, "ch") == 0 && !v.relay_city[0],
                   "a country constraint");

  /* the three states (notes/vpn.md) */
  v.state[0] = '\0';
  ctui_wm_vpn_daemon(&v, "inactive", 0);
  CTUI_TEST_ASSERT(v.loaded && strcmp(ctui_wm_vpn_shown(&v), "off") == 0,
                   "the daemon stopped: off");
  ctui_wm_vpn_daemon(&v, "activating", 0);
  CTUI_TEST_ASSERT(strcmp(ctui_wm_vpn_shown(&v), "starting") == 0,
                   "activating: starting");
  ctui_wm_vpn_daemon(&v, "active", 0);
  CTUI_TEST_ASSERT(strcmp(ctui_wm_vpn_shown(&v), "waiting") == 0,
                   "up, the tunnel not heard from: waiting");
  ctui_wm_vpn_status(&v, DISCONNECTED);
  CTUI_TEST_ASSERT(strcmp(ctui_wm_vpn_shown(&v), "disconnected") == 0,
                   "up, the tunnel down: disconnected");
  ctui_wm_vpn_status(&v, CONNECTED);
  ctui_wm_vpn_daemon(&v, "deactivating", 0);
  CTUI_TEST_ASSERT(strcmp(ctui_wm_vpn_shown(&v), "stopping") == 0 &&
                       !v.state[0] && !v.country[0] && !v.locked_down,
                   "going down: stopping, the tunnel forgotten");
  ctui_wm_vpn_daemon(&v, "failed", 0);
  CTUI_TEST_ASSERT(strcmp(ctui_wm_vpn_shown(&v), "off") == 0, "failed: off");

  static const char JSON_HEAD[] = "{\"vpn\":{\"loaded\":true,\"shown\":"
                                  "\"off\",\"daemon\":\"failed\","
                                  "\"state\":\"\",";
  CTUI_BUF b = {0};
  ctui_wm_vpn_json(&v, &b);
  CTUI_TEST_ASSERT(
      strncmp(b.s, JSON_HEAD, strlen(JSON_HEAD)) == 0 &&
          strstr(b.s, "\"relay\":{\"country\":\"ch\",\"city\":\"\"}") &&
          strstr(b.s,
                 "{\"code\":\"ci\",\"name\":\"C\\u00f4te d'Ivoire\","
                 "\"cities\":[{\"code\":\"abj\",\"name\":\"Abidjan\"}]}") &&
          strstr(b.s, "\"message\":\"\"}}"),
      "JSON: the state shown, the daemon's, the relay, the countries (%s)",
      b.s);
  free(b.s);

  /* commands: what each state allows (no bus, no CLI: nothing runs) */
  CTUI_TEST_ASSERT(ctui_wm_vpn_command(&v, "connect", "", "") == -1 &&
                       ctui_wm_vpn_command(&v, "location", "se", "") == -1 &&
                       !v.queued,
                   "off: no connect, no location");
  ctui_wm_vpn_daemon(&v, "active", 0);
  ctui_wm_vpn_status(&v, DISCONNECTED);
  CTUI_TEST_ASSERT(ctui_wm_vpn_command(&v, "on", "", "") == -1,
                   "on while up: nothing to do");
  CTUI_TEST_ASSERT(ctui_wm_vpn_command(&v, "connect", "", "") == 0 &&
                       ctui_wm_vpn_command(&v, "reconnect", "", "") == 0 &&
                       v.queued == 1 && strcmp(v.queue[0][0], "mullvad") == 0 &&
                       strcmp(v.queue[0][1], "reconnect") == 0,
                   "connect then reconnect: one run queued, the last asked");
  CTUI_TEST_ASSERT(ctui_wm_vpn_command(&v, "location", "au", "bne") == 0 &&
                       v.queued == 2 && strcmp(v.queue[1][4], "au") == 0 &&
                       strcmp(v.queue[1][5], "bne") == 0 && !v.queue[1][6] &&
                       strcmp(v.relay_country, "au") == 0 &&
                       strcmp(v.relay_city, "bne") == 0,
                   "a city: relay set location au bne, shown at once");
  CTUI_TEST_ASSERT(
      ctui_wm_vpn_command(&v, "location", "au", "xyz") == -1 &&
          ctui_wm_vpn_command(&v, "location", "zz", "") == -1 &&
          ctui_wm_vpn_command(&v, "location", "-x", "") == -1 &&
          ctui_wm_vpn_command(&v, "location", "", "") == -1 &&
          ctui_wm_vpn_command(&v, "bogus", "", "") == -1 && v.queued == 2,
      "no such city or country, a bad code, no such action: refused");
  CTUI_TEST_ASSERT(ctui_wm_vpn_command(&v, "location", "any", "tia") == 0 &&
                       v.queued == 2 && !v.queue[1][5] &&
                       strcmp(v.relay_country, "any") == 0,
                   "any: no city; it replaces the queued location");
  ctui_wm_vpn_status(&v, CONNECTED); /* locked down */
  g_changes = 0;
  CTUI_TEST_ASSERT(ctui_wm_vpn_command(&v, "off", "", "") == -1 &&
                       strstr(v.message, "lockdown") && g_changes == 1 &&
                       !v.stop_after,
                   "off in lockdown mode: refused, said why");
  ctui_wm_vpn_free(&v);

  ctui_wm_vpn_init(&v);
  ctui_wm_vpn_daemon(&v, "missing", 0);
  ctui_wm_vpn_daemon(&v, "active", 0);
  CTUI_TEST_ASSERT(strcmp(ctui_wm_vpn_shown(&v), "missing") == 0 &&
                       ctui_wm_vpn_command(&v, "on", "", "") == -1,
                   "missing stays missing; nothing to turn on");
  ctui_wm_vpn_free(&v);
}

/* --- the service against the fakes --- */

static char g_dir[] = "/tmp/ctui-wm-vpn-XXXXXX";

/* the bus and the children served until cond, at most ms */
static int vpn_until(BUS_FAKE *f, CTUI_WM_VPN *v, int (*cond)(CTUI_WM_VPN *),
                     int ms) {
  for (long end = bus_fake_now_ms() + ms;;) {
    if (cond(v)) {
      return 1;
    }
    if (bus_fake_now_ms() >= end) {
      return 0;
    }
    struct pollfd pfds[3];
    int n = ctui_wm_vpn_prepare(v, pfds, 3);
    long next = ctui_wm_vpn_next_ms(v, bus_fake_now_ms());
    if (poll(pfds, (nfds_t)n, next >= 0 && next < 5 ? (int)next : 5) > 0) {
      ctui_wm_vpn_dispatch(v, pfds, n, bus_fake_now_ms());
    }
    ctui_wm_vpn_tick(v, bus_fake_now_ms());
    bus_fake_pump(f, 5);
  }
}

static int shown_off(CTUI_WM_VPN *v) {
  return v->loaded && strcmp(ctui_wm_vpn_shown(v), "off") == 0;
}
static int shown_disconnected(CTUI_WM_VPN *v) {
  return strcmp(ctui_wm_vpn_shown(v), "disconnected") == 0 &&
         v->country_count == 3;
}
static int shown_connected(CTUI_WM_VPN *v) {
  return strcmp(ctui_wm_vpn_shown(v), "connected") == 0 && v->act_fd < 0 &&
         !v->queued;
}
static int in_gothenburg(CTUI_WM_VPN *v) {
  return shown_connected(v) && strcmp(v->hostname, "se-got-wg-001") == 0 &&
         v->fetch_fd < 0 && !v->fetch_at_ms;
}
static int has_message(CTUI_WM_VPN *v) { return v->message && *v->message; }
static int shown_missing(CTUI_WM_VPN *v) {
  return strcmp(ctui_wm_vpn_shown(v), "missing") == 0;
}

static const char *cli_log(void) {
  static char buf[4096];
  char path[64];
  snprintf(path, sizeof path, "%s/state.log", g_dir);
  buf[0] = '\0';
  FILE *f = fopen(path, "r");
  if (f) {
    size_t n = fread(buf, 1, sizeof buf - 1, f);
    buf[n] = '\0';
    fclose(f);
  }
  return buf;
}

static void test_service(void) {
  char cmd[8192], state[64], up[80], cwd[4096];
  if (!mkdtemp(g_dir) || !getcwd(cwd, sizeof cwd)) {
    return;
  }
  snprintf(state, sizeof state, "%s/state", g_dir);
  snprintf(up, sizeof up, "%s/state.up", g_dir);
  const char *old = getenv("PATH");
  char *was = strdup(old ? old : "/usr/bin:/bin");
  char newpath[8192];
  snprintf(newpath, sizeof newpath, "%s:%s", g_dir, was);
  setenv("PATH", newpath, 1);
  setenv("MULLVAD_FAKE_STATE", state, 1);
  /* never the real one: the fake must be the mullvad found */
  snprintf(cmd, sizeof cmd,
           "ln -s '%s/tools/mullvad_fake.py' '%s/mullvad' && "
           "[ \"$(command -v mullvad)\" = '%s/mullvad' ]",
           cwd, g_dir, g_dir);
  BUS_FAKE f;
  if (system(cmd) != 0) {
    printf("  -- the fake mullvad isn't the one found: skipped\n");
    goto done;
  }
  if (bus_fake_open(&f) == 0) {
    CTUI_TEST_ASSERT(bus_fake_run(&f, "systemd", "org.freedesktop.systemd1",
                                  "--up-file", up, NULL) == 0,
                     "the systemd fake is up");
    CTUI_WM_VPN v;
    ctui_wm_vpn_init(&v);
    CTUI_TEST_ASSERT(ctui_wm_vpn_start(&v) == 0 &&
                         ctui_wm_vpn_bus(&v, f.bus) == 0 &&
                         vpn_until(&f, &v, shown_off, 3000),
                     "the unit is inactive: off");
    CTUI_TEST_ASSERT(bus_fake_logged(&f, "systemd",
                                     "LoadUnit mullvad-daemon.service", 1000) &&
                         bus_fake_logged(&f, "systemd", "Subscribe", 1000) &&
                         !strstr(cli_log(), "status"),
                     "the unit followed; no CLI run while the daemon is off");

    CTUI_TEST_ASSERT(ctui_wm_vpn_command(&v, "on", "", "") == 0 &&
                         vpn_until(&f, &v, shown_disconnected, 5000),
                     "on: started, the listener's first line, the countries");
    CTUI_TEST_ASSERT(bus_fake_logged(&f, "systemd",
                                     "StartUnit mullvad-daemon.service "
                                     "replace",
                                     1000) &&
                         strcmp(v.relay_country, "ch") == 0,
                     "StartUnit, replace; the constraint read");

    CTUI_TEST_ASSERT(ctui_wm_vpn_command(&v, "connect", "", "") == 0 &&
                         vpn_until(&f, &v, shown_connected, 5000) &&
                         strcmp(v.city, "Zurich") == 0 &&
                         strcmp(v.hostname, "ch-zrh-wg-001") == 0,
                     "connect: connected, the exit in Zurich");
    CTUI_TEST_ASSERT(ctui_wm_vpn_command(&v, "location", "se", "got") == 0 &&
                         vpn_until(&f, &v, in_gothenburg, 5000) &&
                         strcmp(v.relay_city, "got") == 0 &&
                         strstr(cli_log(), "relay set location se got\n"),
                     "a city: set, the tunnel moved there, the constraint "
                     "read back");
    CTUI_TEST_ASSERT(ctui_wm_vpn_command(&v, "location", "ch", "xyz") == -1,
                     "a city that isn't on the list: refused");

    CTUI_TEST_ASSERT(ctui_wm_vpn_command(&v, "off", "", "") == 0 &&
                         strcmp(ctui_wm_vpn_shown(&v), "stopping") == 0 &&
                         vpn_until(&f, &v, shown_off, 5000),
                     "off while connected: stopping, then off");
    const char *log = cli_log();
    const char *disc = strstr(log, "\ndisconnect\n");
    CTUI_TEST_ASSERT(
        disc && bus_fake_logged(&f, "systemd", "StopUnit", 1000) &&
            v.listen_fd < 0 && !v.state[0],
        "the tunnel disconnected before the unit stopped; nothing listens");
    CTUI_TEST_ASSERT(ctui_wm_vpn_command(&v, "connect", "", "") == -1,
                     "off: no connect");
    ctui_wm_vpn_free(&v);
    bus_fake_close(&f);
  }

  /* polkit says no */
  if (bus_fake_open(&f) == 0) {
    bus_fake_run(&f, "systemd", "org.freedesktop.systemd1", "--deny",
                 "--up-file", up, NULL);
    CTUI_WM_VPN v;
    ctui_wm_vpn_init(&v);
    ctui_wm_vpn_start(&v);
    ctui_wm_vpn_bus(&v, f.bus);
    vpn_until(&f, &v, shown_off, 3000);
    CTUI_TEST_ASSERT(ctui_wm_vpn_command(&v, "on", "", "") == 0 &&
                         vpn_until(&f, &v, has_message, 3000) &&
                         strcmp(v.message, "not authorized") == 0 &&
                         shown_off(&v),
                     "refused: still off, said so");
    ctui_wm_vpn_free(&v);
    bus_fake_close(&f);
  }

  /* not installed */
  if (bus_fake_open(&f) == 0) {
    bus_fake_run(&f, "systemd", "org.freedesktop.systemd1", "--missing", NULL);
    CTUI_WM_VPN v;
    ctui_wm_vpn_init(&v);
    ctui_wm_vpn_start(&v);
    ctui_wm_vpn_bus(&v, f.bus);
    CTUI_TEST_ASSERT(vpn_until(&f, &v, shown_missing, 3000) && v.loaded,
                     "no unit: missing");
    ctui_wm_vpn_free(&v);
    bus_fake_close(&f);
  }

  /* no CLI */
  setenv("PATH", "/nonexistent", 1);
  CTUI_WM_VPN v;
  ctui_wm_vpn_init(&v);
  CTUI_TEST_ASSERT(ctui_wm_vpn_start(&v) == -1 && shown_missing(&v) && v.loaded,
                   "no mullvad on PATH: missing");
  ctui_wm_vpn_free(&v);

done:
  setenv("PATH", was, 1);
  free(was);
  unsetenv("MULLVAD_FAKE_STATE");
  snprintf(cmd, sizeof cmd, "rm -rf '%s'", g_dir);
  if (system(cmd) != 0) {
    printf("  -- couldn't remove %s\n", g_dir);
  }
}

/* --- the widget (widgets/vpnview.c) --- */

static void fill_layout(CTUI_WIDGET *self, CTUI_COMPOSITOR *comp) {
  self->w = comp->cols;
  self->h = comp->rows;
}

/* the store's JSON into the widget, as the hub would hand it over */
static void view_load(const CTUI_WM_VPN *v, CTUI_WM_VPNVIEW *vv) {
  CTUI_BUF b = {0};
  ctui_wm_vpn_json(v, &b);
  char err[128] = "";
  CTUI_JSON *msg = ctui_json_parse(b.s, err, sizeof err);
  CTUI_TEST_ASSERT(msg && ctui_wm_vpnview_load(vv, msg),
                   "the widget takes the snapshot");
  ctui_json_free(msg);
  free(b.s);
}

static CTUI_SCREEN *view_render(CTUI_WM_VPNVIEW *vv, int rows, int cols) {
  CTUI_SCREEN *screen = ctui_screen_create(rows, cols);
  CTUI_WIDGET w =
      ctui_widget_make(0, 0, 0, 0, vv, ctui_wm_vpnview_render, fill_layout);
  CTUI_WIDGET *widgets[] = {&w};
  CTUI_APP app;
  ctui_app_init(&app, widgets, 1, rows, cols);
  ctui_app_render(&app, screen);
  ctui_app_free(&app);
  return screen;
}

static int clicks(const CTUI_WM_VPNVIEW *vv, int row, int col,
                  const char *want) {
  char cmd[256];
  return ctui_wm_vpnview_click(vv, row, col, cmd, sizeof cmd) &&
         strcmp(cmd, want) == 0;
}

static void test_widget(void) {
  CTUI_WM_VPN v;
  ctui_wm_vpn_init(&v);
  CTUI_WM_VPNVIEW vv = ctui_wm_vpnview_make();

  /* connected, lockdown on, the constraint Switzerland */
  ctui_wm_vpn_daemon(&v, "active", 0);
  ctui_wm_vpn_status(&v, CONNECTED);
  ctui_wm_vpn_relays(&v, RELAYS);
  view_load(&v, &vv);
  CTUI_SCREEN *screen = view_render(&vv, 14, 44);
  CTUI_TEST_ASSERT(ctui_test_row_contains(screen, 0, "VPN on") &&
                       ctui_test_row_contains(screen, 0, "lockdown") &&
                       ctui_test_row_contains(screen, 0, "\xe2\x86\xbb"),
                   "header: the switch, why off won't go, ↻");
  CTUI_TEST_ASSERT(ctui_test_row_contains(screen, 1, "Zurich, Switzerland") &&
                       ctui_test_row_contains(screen, 1, "\xe2\x9c\x95") &&
                       ctui_test_row_contains(screen, 2, "   ch-zrh-wg-001"),
                   "the exit with ✕, the relay under it");
  CTUI_TEST_ASSERT(
      ctui_test_row_contains(screen, 3, "   Any country") &&
          ctui_test_row_contains(screen, 4, "   Albania") &&
          ctui_test_row_contains(screen, 7, "\xe2\x97\x8f  Switzerland"),
      "the countries from column 3, any first, the chosen one dotted");
  ctui_screen_free(screen);
  CTUI_TEST_ASSERT(
      clicks(&vv, 0, 1, "{\"cmd\":\"vpn\",\"action\":\"off\"}") &&
          clicks(&vv, 0, 43, "{\"cmd\":\"vpn\",\"action\":\"reconnect\"}") &&
          clicks(&vv, 1, 43, "{\"cmd\":\"vpn\",\"action\":\"disconnect\"}"),
      "the switch turns it off, ↻ reconnects, ✕ disconnects");
  CTUI_TEST_ASSERT(clicks(&vv, 3, 4,
                          "{\"cmd\":\"vpn\",\"action\":\"location\","
                          "\"country\":\"any\"}") &&
                       clicks(&vv, 5, 4,
                              "{\"cmd\":\"vpn\",\"action\":\"location\","
                              "\"country\":\"au\"}"),
                   "a country picks it");
  char cmd[256];
  CTUI_TEST_ASSERT(!ctui_wm_vpnview_click(&vv, 1, 4, cmd, sizeof cmd) &&
                       !ctui_wm_vpnview_click(&vv, 2, 4, cmd, sizeof cmd),
                   "a tunnel's row and its relay: nothing but ✕");
  /* scrolled past "Any country" and further than the list's own row */
  vv.first = 4;
  screen = view_render(&vv, 14, 44);
  CTUI_TEST_ASSERT(
      vv.list_row == 3 &&
          ctui_test_row_contains(screen, 3, "\xe2\x97\x8f  Switzerland") &&
          !ctui_test_row_contains(screen, 4, "Any country"),
      "scrolled: the list still there to scroll (first row %d)", vv.list_row);
  ctui_screen_free(screen);
  CTUI_TEST_ASSERT(clicks(&vv, 3, 4,
                          "{\"cmd\":\"vpn\",\"action\":\"location\","
                          "\"country\":\"ch\"}"),
                   "scrolled: a click picks what's shown there");
  vv.first = 0;

  screen = view_render(&vv, 1, 30);
  CTUI_TEST_ASSERT(ctui_test_row_contains(screen, 0, "\xf0\x9f\x9b\xa1 Zurich"),
                   "one row: the shield and the exit city");
  ctui_screen_free(screen);
  drawn_begin();
  screen = view_render(&vv, 1, 30);
  CTUI_TEST_ASSERT(drawn_at(screen, 0, 0, 2) && drawn_cells(screen, 0) == 2 &&
                       ctui_test_row_contains(screen, 0, " Zurich"),
                   "in a look: the shield drawn");
  ctui_screen_free(screen);
  screen = view_render(&vv, 14, 44);
  CTUI_TEST_ASSERT(drawn_at(screen, 0, 4, 4) && drawn_at(screen, 0, 42, 2) &&
                       drawn_at(screen, 1, 0, 2) &&
                       drawn_at(screen, 1, 42, 2) && drawn_at(screen, 7, 0, 2),
                   "in a look: the switch, ↻ and ✕ chips, the shield, the dot");
  ctui_screen_free(screen);
  drawn_end();

  /* disconnected: the row connects */
  ctui_wm_vpn_status(&v, DISCONNECTED);
  view_load(&v, &vv);
  screen = view_render(&vv, 14, 44);
  CTUI_TEST_ASSERT(ctui_test_row_contains(screen, 1, "disconnected") &&
                       ctui_test_row_contains(screen, 1, "connect") &&
                       !ctui_test_row_contains(screen, 1, "Germany") &&
                       !ctui_test_row_contains(screen, 0, "lockdown") &&
                       !ctui_test_row_contains(screen, 0, "\xe2\x86\xbb") &&
                       ctui_test_row_contains(screen, 2, "Any country"),
                   "disconnected: no exit shown (the machine's own), no ↻");
  ctui_screen_free(screen);
  CTUI_TEST_ASSERT(
      clicks(&vv, 1, 5, "{\"cmd\":\"vpn\",\"action\":\"connect\"}"),
      "the row connects");
  screen = view_render(&vv, 1, 30);
  CTUI_TEST_ASSERT(ctui_test_row_contains(screen, 0, "disconnected"),
                   "one row: disconnected");
  ctui_screen_free(screen);

  /* the daemon stopped: off, never "disconnected"; the row turns it on */
  ctui_wm_vpn_daemon(&v, "inactive", 0);
  free(v.message);
  v.message = strdup("not authorized");
  view_load(&v, &vv);
  screen = view_render(&vv, 14, 44);
  CTUI_TEST_ASSERT(ctui_test_row_contains(screen, 0, "VPN off") &&
                       ctui_test_row_contains(screen, 1, "off") &&
                       ctui_test_row_contains(screen, 1, "turn on") &&
                       !ctui_test_row_contains(screen, 1, "disconnected") &&
                       !ctui_test_row_contains(screen, 2, "Any country"),
                   "off: the daemon down, turning it on, no countries");
  CTUI_TEST_ASSERT(ctui_test_row_contains(screen, 13, "not authorized"),
                   "the last refusal on the last row");
  ctui_screen_free(screen);
  CTUI_TEST_ASSERT(clicks(&vv, 1, 5, "{\"cmd\":\"vpn\",\"action\":\"on\"}") &&
                       clicks(&vv, 0, 1, "{\"cmd\":\"vpn\",\"action\":\"on\"}"),
                   "turn on, from the row or the switch");
  screen = view_render(&vv, 1, 30);
  CTUI_TEST_ASSERT(ctui_test_row_contains(screen, 0, "\xf0\x9f\x9b\xa1 off"),
                   "one row: off");
  ctui_screen_free(screen);

  /* no Mullvad: the empty text */
  CTUI_JSON *none =
      ctui_json_parse("{\"vpn\":{\"shown\":\"missing\"}}", NULL, 0);
  CTUI_TEST_ASSERT(ctui_wm_vpnview_load(&vv, none), "a missing service loads");
  ctui_json_free(none);
  screen = view_render(&vv, 1, 30);
  CTUI_TEST_ASSERT(ctui_test_row_contains(screen, 0, "no vpn"),
                   "missing: the empty text");
  ctui_screen_free(screen);
  CTUI_JSON *other = ctui_json_parse("{\"network\":{}}", NULL, 0);
  CTUI_TEST_ASSERT(!ctui_wm_vpnview_load(&vv, other),
                   "another role's message: not ours");
  ctui_json_free(other);

  ctui_wm_vpnview_free(&vv);
  ctui_wm_vpn_free(&v);
}

int main(void) {
  ctui_log_init(E_ALL);
  test_store();
  test_widget();
  test_service();
  return ctui_test_summary();
}
