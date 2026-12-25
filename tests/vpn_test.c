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
    "\t\tch-zrh-wg-001 (193.32.127.71, 2a03:1b20:a:f011:6::f001) - hosted by "
    "31173 (Mullvad-owned)\n"
    "\tno city here\n";

static int g_changes;
static void count_change(CTUI_WM_VPN *vpn, void *userdata) {
  (void)vpn;
  (void)userdata;
  g_changes++;
}

static void test_store(void) {
  CTUI_WM_VPN vpn;
  ctui_wm_vpn_init(&vpn);
  vpn.changed = count_change;
  CTUI_TEST_ASSERT(!vpn.loaded && strcmp(ctui_wm_vpn_shown(&vpn), "off") == 0,
                   "nothing known yet: off");

  CTUI_TEST_ASSERT(ctui_wm_vpn_status(&vpn, CONNECTED) == 0 &&
                       strcmp(vpn.state, "connected") == 0 &&
                       strcmp(vpn.country, "Switzerland") == 0 &&
                       strcmp(vpn.city, "Zurich") == 0 &&
                       strcmp(vpn.hostname, "ch-zrh-wg-001") == 0 &&
                       vpn.locked_down,
                   "connected: the exit's country, city, relay; lockdown");
  CTUI_TEST_ASSERT(ctui_wm_vpn_status(&vpn, DISCONNECTED) == 0 &&
                       strcmp(vpn.state, "disconnected") == 0 &&
                       strcmp(vpn.country, "") == 0 &&
                       strcmp(vpn.city, "") == 0 && !vpn.locked_down,
                   "disconnected: the machine's own location isn't an exit");
  CTUI_TEST_ASSERT(
      ctui_wm_vpn_status(
          &vpn, "{\"state\":\"disconnecting\",\"details\":\"nothing\"}") == 0 &&
          strcmp(vpn.state, "disconnecting") == 0,
      "disconnecting: details are a string");
  CTUI_TEST_ASSERT(
      ctui_wm_vpn_status(&vpn, "{\"state\":\"error\",\"details\":{\"cause\":{"
                               "\"reason\":\"is_offline\"},"
                               "\"block_failure\":null}}") == 0 &&
          strcmp(vpn.state, "error") == 0 &&
          strcmp(vpn.cause, "is_offline") == 0,
      "error: its cause");
  CTUI_TEST_ASSERT(ctui_wm_vpn_status(&vpn, "{\"state\":\"bogus\"}") == -1 &&
                       ctui_wm_vpn_status(&vpn, "Error: no daemon") == -1 &&
                       ctui_wm_vpn_status(&vpn, "") == -1 &&
                       ctui_wm_vpn_status(&vpn, "[1,2]") == -1 &&
                       strcmp(vpn.state, "error") == 0,
                   "not a status line: the store stays");

  CTUI_TEST_ASSERT(ctui_wm_vpn_relays(&vpn, RELAYS) == 4 &&
                       vpn.country_count == 4,
                   "four countries (not the stray lines)");
  CTUI_TEST_ASSERT(
      vpn.country_count == 4 && strcmp(vpn.countries[0].code, "al") == 0 &&
          strcmp(vpn.countries[0].name, "Albania") == 0 &&
          vpn.countries[1].city_count == 2 &&
          strcmp(vpn.countries[1].cities[1].name, "Brisbane") == 0 &&
          strcmp(vpn.countries[1].cities[1].code, "bne") == 0 &&
          strcmp(vpn.countries[2].name, "Côte d'Ivoire") == 0 &&
          vpn.countries[3].city_count == 1,
      "names, codes, cities under their country");
  CTUI_TEST_ASSERT(
      vpn.country_count == 4 && vpn.countries[0].cities[0].relay_count == 1 &&
          strcmp(vpn.countries[0].cities[0].relays[0].hostname,
                 "al-tia-wg-001") == 0 &&
          strcmp(vpn.countries[0].cities[0].relays[0].provider, "iRegister") ==
              0 &&
          !vpn.countries[0].cities[0].relays[0].owned &&
          vpn.countries[1].cities[0].relay_count == 1 &&
          vpn.countries[1].cities[1].relay_count == 0 &&
          vpn.countries[3].cities[0].relay_count == 1 &&
          strcmp(vpn.countries[3].cities[0].relays[0].provider, "31173") == 0 &&
          vpn.countries[3].cities[0].relays[0].owned,
      "the servers under their city: hostname, provider, owned");
  CTUI_TEST_ASSERT(strcmp(vpn.relay_country, "ch") == 0 &&
                       strcmp(vpn.relay_city, "zrh") == 0,
                   "the constraint: the first Location line, not multihop's");
  CTUI_TEST_ASSERT(ctui_wm_vpn_relays(&vpn, "    Location:     any\n") == 0 &&
                       vpn.country_count == 4 &&
                       strcmp(vpn.relay_country, "any") == 0 &&
                       !vpn.relay_city[0],
                   "no countries in the text: the list stays; any");
  ctui_wm_vpn_relays(&vpn, "    Location:  hostname se got se-got-wg-001\n");
  CTUI_TEST_ASSERT(strcmp(vpn.relay_country, "se") == 0 &&
                       strcmp(vpn.relay_city, "got") == 0 &&
                       strcmp(vpn.relay_host, "se-got-wg-001") == 0,
                   "a hostname constraint: its country, city and server");
  ctui_wm_vpn_relays(&vpn, "    Location:  country ch\n");
  CTUI_TEST_ASSERT(strcmp(vpn.relay_country, "ch") == 0 && !vpn.relay_city[0] &&
                       !vpn.relay_host[0],
                   "a country constraint");

  /* the three states (notes/vpn.md) */
  vpn.state[0] = '\0';
  ctui_wm_vpn_daemon(&vpn, "inactive", 0);
  CTUI_TEST_ASSERT(vpn.loaded && strcmp(ctui_wm_vpn_shown(&vpn), "off") == 0,
                   "the daemon stopped: off");
  ctui_wm_vpn_daemon(&vpn, "activating", 0);
  CTUI_TEST_ASSERT(strcmp(ctui_wm_vpn_shown(&vpn), "starting") == 0,
                   "activating: starting");
  ctui_wm_vpn_daemon(&vpn, "active", 0);
  CTUI_TEST_ASSERT(strcmp(ctui_wm_vpn_shown(&vpn), "waiting") == 0,
                   "up, the tunnel not heard from: waiting");
  ctui_wm_vpn_status(&vpn, DISCONNECTED);
  CTUI_TEST_ASSERT(strcmp(ctui_wm_vpn_shown(&vpn), "disconnected") == 0,
                   "up, the tunnel down: disconnected");
  ctui_wm_vpn_status(&vpn, CONNECTED);
  ctui_wm_vpn_daemon(&vpn, "deactivating", 0);
  CTUI_TEST_ASSERT(strcmp(ctui_wm_vpn_shown(&vpn), "stopping") == 0 &&
                       !vpn.state[0] && !vpn.country[0] && !vpn.locked_down,
                   "going down: stopping, the tunnel forgotten");
  ctui_wm_vpn_daemon(&vpn, "failed", 0);
  CTUI_TEST_ASSERT(strcmp(ctui_wm_vpn_shown(&vpn), "off") == 0, "failed: off");

  static const char JSON_HEAD[] = "{\"vpn\":{\"loaded\":true,\"shown\":"
                                  "\"off\",\"daemon\":\"failed\","
                                  "\"state\":\"\",";
  CTUI_BUF buf = {0};

  ctui_wm_vpn_json(&vpn, &buf);
  CTUI_TEST_ASSERT(
      strncmp(buf.s, JSON_HEAD, strlen(JSON_HEAD)) == 0 &&
          strstr(buf.s, "\"relay\":{\"country\":\"ch\",\"city\":\"\","
                        "\"hostname\":\"\"}") &&
          strstr(buf.s, "{\"code\":\"ci\",\"name\":\"C\\u00f4te d'Ivoire\","
                        "\"cities\":[{\"code\":\"abj\",\"name\":\"Abidjan\","
                        "\"relays\":[]}]}") &&
          strstr(buf.s, "{\"code\":\"tia\",\"name\":\"Tirana\","
                        "\"relays\":[{\"hostname\":\"al-tia-wg-001\","
                        "\"provider\":\"iRegister\",\"owned\":false}]}") &&
          strstr(buf.s, "\"message\":\"\"}}"),
      "JSON: the state shown, the daemon's, the relay, the countries (%s)",
      buf.s);
  free(buf.s);

  /* commands: what each state allows (no bus, no CLI: nothing runs) */
  CTUI_TEST_ASSERT(ctui_wm_vpn_command(&vpn, "connect", "", "", "") == -1 &&
                       ctui_wm_vpn_command(&vpn, "location", "se", "", "") ==
                           -1 &&
                       !vpn.queued,
                   "off: no connect, no location");
  ctui_wm_vpn_daemon(&vpn, "active", 0);
  ctui_wm_vpn_status(&vpn, DISCONNECTED);
  CTUI_TEST_ASSERT(ctui_wm_vpn_command(&vpn, "on", "", "", "") == -1,
                   "on while up: nothing to do");
  CTUI_TEST_ASSERT(
      ctui_wm_vpn_command(&vpn, "connect", "", "", "") == 0 &&
          ctui_wm_vpn_command(&vpn, "reconnect", "", "", "") == 0 &&
          vpn.queued == 1 && strcmp(vpn.queue[0][0], "mullvad") == 0 &&
          strcmp(vpn.queue[0][1], "reconnect") == 0,
      "connect then reconnect: one run queued, the last asked");
  CTUI_TEST_ASSERT(
      ctui_wm_vpn_command(&vpn, "location", "au", "bne", "") == 0 &&
          vpn.queued == 2 && strcmp(vpn.queue[1][4], "au") == 0 &&
          strcmp(vpn.queue[1][5], "bne") == 0 && !vpn.queue[1][6] &&
          strcmp(vpn.relay_country, "au") == 0 &&
          strcmp(vpn.relay_city, "bne") == 0,
      "a city: relay set location au bne, shown at once");
  CTUI_TEST_ASSERT(
      ctui_wm_vpn_command(&vpn, "location", "au", "xyz", "") == -1 &&
          ctui_wm_vpn_command(&vpn, "location", "zz", "", "") == -1 &&
          ctui_wm_vpn_command(&vpn, "location", "-x", "", "") == -1 &&
          ctui_wm_vpn_command(&vpn, "location", "", "", "") == -1 &&
          ctui_wm_vpn_command(&vpn, "bogus", "", "", "") == -1 &&
          vpn.queued == 2,
      "no such city or country, a bad code, no such action: refused");
  CTUI_TEST_ASSERT(ctui_wm_vpn_command(&vpn, "location", "au", "adl",
                                       "au-adl-wg-301") == 0 &&
                       vpn.queued == 2 && strcmp(vpn.queue[1][5], "adl") == 0 &&
                       strcmp(vpn.queue[1][6], "au-adl-wg-301") == 0 &&
                       !vpn.queue[1][7] &&
                       strcmp(vpn.relay_host, "au-adl-wg-301") == 0,
                   "a server: relay set location au adl au-adl-wg-301");
  CTUI_TEST_ASSERT(ctui_wm_vpn_command(&vpn, "location", "au", "bne",
                                       "au-adl-wg-301") == -1 &&
                       ctui_wm_vpn_command(&vpn, "location", "au", "",
                                           "au-adl-wg-301") == -1 &&
                       strcmp(vpn.relay_city, "adl") == 0,
                   "a server of another city, or with no city: refused");
  CTUI_TEST_ASSERT(
      ctui_wm_vpn_command(&vpn, "location", "any", "tia", "") == 0 &&
          vpn.queued == 2 && !vpn.queue[1][5] &&
          strcmp(vpn.relay_country, "any") == 0 && !vpn.relay_host[0],
      "any: no city; it replaces the queued location");
  ctui_wm_vpn_status(&vpn, CONNECTED); /* locked down */
  g_changes = 0;
  CTUI_TEST_ASSERT(ctui_wm_vpn_command(&vpn, "off", "", "", "") == -1 &&
                       strstr(vpn.message, "lockdown") && g_changes == 1 &&
                       !vpn.stop_after,
                   "off in lockdown mode: refused, said why");
  ctui_wm_vpn_free(&vpn);

  ctui_wm_vpn_init(&vpn);
  ctui_wm_vpn_daemon(&vpn, "missing", 0);
  ctui_wm_vpn_daemon(&vpn, "active", 0);
  CTUI_TEST_ASSERT(strcmp(ctui_wm_vpn_shown(&vpn), "missing") == 0 &&
                       ctui_wm_vpn_command(&vpn, "on", "", "", "") == -1,
                   "missing stays missing; nothing to turn on");
  ctui_wm_vpn_free(&vpn);
}

/* --- the service against the fakes --- */

static char g_dir[] = "/tmp/ctui-wm-vpn-XXXXXX";

/* the bus and the children served until cond, at most ms */
static int vpn_until(BUS_FAKE *fake, CTUI_WM_VPN *vpn,
                     int (*cond)(CTUI_WM_VPN *), int ms) {
  for (long end = bus_fake_now_ms() + ms;;) {
    if (cond(vpn)) {
      return 1;
    }

    if (bus_fake_now_ms() >= end) {
      return 0;
    }

    struct pollfd pfds[3];
    int count = ctui_wm_vpn_prepare(vpn, pfds, 3);
    long next = ctui_wm_vpn_next_ms(vpn, bus_fake_now_ms());

    if (poll(pfds, (nfds_t)count, next >= 0 && next < 5 ? (int)next : 5) > 0) {
      ctui_wm_vpn_dispatch(vpn, pfds, count, bus_fake_now_ms());
    }

    ctui_wm_vpn_tick(vpn, bus_fake_now_ms());
    bus_fake_pump(fake, 5);
  }
}

static int shown_off(CTUI_WM_VPN *vpn) {
  return vpn->loaded && strcmp(ctui_wm_vpn_shown(vpn), "off") == 0;
}
static int shown_disconnected(CTUI_WM_VPN *vpn) {
  return strcmp(ctui_wm_vpn_shown(vpn), "disconnected") == 0 &&
         vpn->country_count == 3;
}
static int shown_connected(CTUI_WM_VPN *vpn) {
  return strcmp(ctui_wm_vpn_shown(vpn), "connected") == 0 && vpn->act_fd < 0 &&
         !vpn->queued;
}
static int in_gothenburg(CTUI_WM_VPN *vpn) {
  return shown_connected(vpn) && strcmp(vpn->hostname, "se-got-wg-001") == 0 &&
         vpn->fetch_fd < 0 && !vpn->fetch_at_ms;
}
/* the constraint read back as a server (relay get, after the set) */
static int has_host(CTUI_WM_VPN *vpn) {
  return strcmp(vpn->relay_host, "se-got-wg-001") == 0 && !vpn->queued &&
         vpn->act_pidfd < 0 && vpn->fetch_pidfd < 0 && !vpn->fetch_at_ms;
}
static int has_message(CTUI_WM_VPN *vpn) {
  return vpn->message && *vpn->message;
}
static int shown_missing(CTUI_WM_VPN *vpn) {
  return strcmp(ctui_wm_vpn_shown(vpn), "missing") == 0;
}

static const char *cli_log(void) {
  static char buf[4096];
  char path[64];

  snprintf(path, sizeof path, "%s/state.log", g_dir);
  buf[0] = '\0';
  FILE *file = fopen(path, "r");

  if (file) {
    size_t got = fread(buf, 1, sizeof buf - 1, file);
    buf[got] = '\0';
    fclose(file);
  }

  return buf;
}

static void test_service(void) {
  char cmd[8192];
  char state[64];
  char up[80];
  char cwd[4096];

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
  BUS_FAKE fake;

  if (system(cmd) != 0) {
    printf("  -- the fake mullvad isn't the one found: skipped\n");
    goto done;
  }

  if (bus_fake_open(&fake) == 0) {
    CTUI_TEST_ASSERT(bus_fake_run(&fake, "systemd", "org.freedesktop.systemd1",
                                  "--up-file", up, NULL) == 0,
                     "the systemd fake is up");
    CTUI_WM_VPN vpn;
    ctui_wm_vpn_init(&vpn);
    CTUI_TEST_ASSERT(ctui_wm_vpn_start(&vpn) == 0 &&
                         ctui_wm_vpn_bus(&vpn, fake.bus) == 0 &&
                         vpn_until(&fake, &vpn, shown_off, 3000),
                     "the unit is inactive: off");
    CTUI_TEST_ASSERT(bus_fake_logged(&fake, "systemd",
                                     "LoadUnit mullvad-daemon.service", 1000) &&
                         bus_fake_logged(&fake, "systemd", "Subscribe", 1000) &&
                         !strstr(cli_log(), "status"),
                     "the unit followed; no CLI run while the daemon is off");

    CTUI_TEST_ASSERT(ctui_wm_vpn_command(&vpn, "on", "", "", "") == 0 &&
                         vpn_until(&fake, &vpn, shown_disconnected, 5000),
                     "on: started, the listener's first line, the countries");
    CTUI_TEST_ASSERT(bus_fake_logged(&fake, "systemd",
                                     "StartUnit mullvad-daemon.service "
                                     "replace",
                                     1000) &&
                         strcmp(vpn.relay_country, "ch") == 0,
                     "StartUnit, replace; the constraint read");

    CTUI_TEST_ASSERT(ctui_wm_vpn_command(&vpn, "connect", "", "", "") == 0 &&
                         vpn_until(&fake, &vpn, shown_connected, 5000) &&
                         strcmp(vpn.city, "Zurich") == 0 &&
                         strcmp(vpn.hostname, "ch-zrh-wg-001") == 0,
                     "connect: connected, the exit in Zurich");
    CTUI_TEST_ASSERT(ctui_wm_vpn_command(&vpn, "location", "se", "got", "") ==
                             0 &&
                         vpn_until(&fake, &vpn, in_gothenburg, 5000) &&
                         strcmp(vpn.relay_city, "got") == 0 &&
                         strstr(cli_log(), "relay set location se got\n"),
                     "a city: set, the tunnel moved there, the constraint "
                     "read back");
    CTUI_TEST_ASSERT(ctui_wm_vpn_command(&vpn, "location", "ch", "xyz", "") ==
                         -1,
                     "a city that isn't on the list: refused");
    CTUI_TEST_ASSERT(
        ctui_wm_vpn_command(&vpn, "location", "se", "got", "se-got-wg-001") ==
                0 &&
            vpn_until(&fake, &vpn, has_host, 5000) &&
            strcmp(vpn.relay_city, "got") == 0 &&
            strstr(cli_log(), "relay set location se got se-got-wg-001\n"),
        "a server: set, the constraint read back with its hostname");

    CTUI_TEST_ASSERT(ctui_wm_vpn_command(&vpn, "off", "", "", "") == 0 &&
                         strcmp(ctui_wm_vpn_shown(&vpn), "stopping") == 0 &&
                         vpn_until(&fake, &vpn, shown_off, 5000),
                     "off while connected: stopping, then off");
    const char *log = cli_log();
    const char *disc = strstr(log, "\ndisconnect\n");

    CTUI_TEST_ASSERT(
        disc && bus_fake_logged(&fake, "systemd", "StopUnit", 1000) &&
            vpn.listen_fd < 0 && !vpn.state[0],
        "the tunnel disconnected before the unit stopped; nothing listens");
    CTUI_TEST_ASSERT(ctui_wm_vpn_command(&vpn, "connect", "", "", "") == -1,
                     "off: no connect");
    ctui_wm_vpn_free(&vpn);
    bus_fake_close(&fake);
  }

  /* polkit says no */
  if (bus_fake_open(&fake) == 0) {
    bus_fake_run(&fake, "systemd", "org.freedesktop.systemd1", "--deny",
                 "--up-file", up, NULL);
    CTUI_WM_VPN vpn;
    ctui_wm_vpn_init(&vpn);
    ctui_wm_vpn_start(&vpn);
    ctui_wm_vpn_bus(&vpn, fake.bus);
    vpn_until(&fake, &vpn, shown_off, 3000);
    CTUI_TEST_ASSERT(ctui_wm_vpn_command(&vpn, "on", "", "", "") == 0 &&
                         vpn_until(&fake, &vpn, has_message, 3000) &&
                         strcmp(vpn.message, "not authorized") == 0 &&
                         shown_off(&vpn),
                     "refused: still off, said so");
    ctui_wm_vpn_free(&vpn);
    bus_fake_close(&fake);
  }

  /* not installed */
  if (bus_fake_open(&fake) == 0) {
    bus_fake_run(&fake, "systemd", "org.freedesktop.systemd1", "--missing",
                 NULL);
    CTUI_WM_VPN vpn;
    ctui_wm_vpn_init(&vpn);
    ctui_wm_vpn_start(&vpn);
    ctui_wm_vpn_bus(&vpn, fake.bus);
    CTUI_TEST_ASSERT(vpn_until(&fake, &vpn, shown_missing, 3000) && vpn.loaded,
                     "no unit: missing");
    ctui_wm_vpn_free(&vpn);
    bus_fake_close(&fake);
  }

  /* no CLI */
  setenv("PATH", "/nonexistent", 1);
  CTUI_WM_VPN vpn;
  ctui_wm_vpn_init(&vpn);
  CTUI_TEST_ASSERT(ctui_wm_vpn_start(&vpn) == -1 && shown_missing(&vpn) &&
                       vpn.loaded,
                   "no mullvad on PATH: missing");
  ctui_wm_vpn_free(&vpn);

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
static void view_load(const CTUI_WM_VPN *vpn, CTUI_WM_VPNVIEW *view) {
  CTUI_BUF buf = {0};
  ctui_wm_vpn_json(vpn, &buf);
  char err[128] = "";
  CTUI_JSON *msg = ctui_json_parse(buf.s, err, sizeof err);

  CTUI_TEST_ASSERT(msg && ctui_wm_vpnview_load(view, msg),
                   "the widget takes the snapshot");
  ctui_json_free(msg);
  free(buf.s);
}

static CTUI_SCREEN *view_render(CTUI_WM_VPNVIEW *view, int rows, int cols) {
  CTUI_SCREEN *screen = ctui_screen_create(rows, cols);
  CTUI_WIDGET widget =
      ctui_widget_make(0, 0, 0, 0, view, ctui_wm_vpnview_render, fill_layout);
  CTUI_WIDGET *widgets[] = {&widget};
  CTUI_APP app;
  ctui_app_init(&app, widgets, 1, rows, cols);
  ctui_app_render(&app, screen);
  ctui_app_free(&app);

  return screen;
}

static int clicks(CTUI_WM_VPNVIEW *view, int row, int col, const char *want) {
  char cmd[256];
  return ctui_wm_vpnview_click(view, row, col, cmd, sizeof cmd) == 1 &&
         strcmp(cmd, want) == 0;
}

static int key(CTUI_WM_VPNVIEW *view, CTUI_KEYTYPE type, uint32_t ch,
               char *cmd) {
  CTUI_KEYPRESS_EVENT_DATA keypress = {.type = type, .ch = ch};
  cmd[0] = '\0';
  return ctui_wm_vpnview_key(view, &keypress, cmd, 256);
}

/* whether row's cells from col on are on the cursor (no look: sel_bg) */
static int on_cursor(const CTUI_SCREEN *screen, int row, int col) {
  return screen->cells[row * screen->cols + col].bg == CTUI_COLOR_CYAN;
}

#define LOCATION(rest) "{\"cmd\":\"vpn\",\"action\":\"location\"," rest "}"

static void test_widget(void) {
  CTUI_WM_VPN vpn;
  ctui_wm_vpn_init(&vpn);

  CTUI_WM_VPNVIEW view = ctui_wm_vpnview_make();
  char cmd[256];

  /* connected, lockdown on, the constraint Zurich */
  ctui_wm_vpn_daemon(&vpn, "active", 0);
  ctui_wm_vpn_status(&vpn, CONNECTED);
  ctui_wm_vpn_relays(&vpn, RELAYS);
  view_load(&vpn, &view);
  CTUI_SCREEN *screen = view_render(&view, 14, 44);

  CTUI_TEST_ASSERT(ctui_test_row_contains(screen, 0, "Mullvad on") &&
                       ctui_test_row_contains(screen, 0, "lockdown") &&
                       ctui_test_row_contains(screen, 0, "\xe2\x86\xbb"),
                   "header: the switch, why off won't go, ↻");
  CTUI_TEST_ASSERT(ctui_test_row_contains(screen, 1, "Zurich, Switzerland") &&
                       ctui_test_row_contains(screen, 1, "\xe2\x9c\x95") &&
                       ctui_test_row_contains(screen, 2, "   ch-zrh-wg-001"),
                   "the exit with ✕, the relay under it");
  CTUI_TEST_ASSERT(
      ctui_test_row_contains(screen, 4, " Search countries, servers") &&
          ctui_test_row_contains(screen, 5, "   Any country") &&
          ctui_test_row_contains(screen, 6, "   Albania") &&
          ctui_test_row_contains(screen, 6, "\xe2\x96\xb8") &&
          !ctui_test_row_contains(screen, 8, "\xe2\x96\xb8") &&
          ctui_test_row_contains(screen, 9, "\xe2\x97\x8f  Switzerland"),
      "the search, a card per country (▸ where it has servers); a city in "
      "the closed one: its country dotted");
  CTUI_TEST_ASSERT(!on_cursor(screen, 5, 3) && view.list_row == 5 &&
                       view.bar_col == -1,
                   "no cursor yet, no scrollbar while it all fits");
  ctui_screen_free(screen);
  CTUI_TEST_ASSERT(
      clicks(&view, 0, 1, "{\"cmd\":\"vpn\",\"action\":\"off\"}") &&
          clicks(&view, 0, 43, "{\"cmd\":\"vpn\",\"action\":\"reconnect\"}") &&
          clicks(&view, 1, 43, "{\"cmd\":\"vpn\",\"action\":\"disconnect\"}"),
      "the switch turns it off, ↻ reconnects, ✕ disconnects");
  CTUI_TEST_ASSERT(clicks(&view, 5, 4, LOCATION("\"country\":\"any\"")) &&
                       clicks(&view, 7, 4, LOCATION("\"country\":\"au\"")),
                   "a country's row picks it");
  CTUI_TEST_ASSERT(!ctui_wm_vpnview_click(&view, 1, 4, cmd, sizeof cmd) &&
                       !ctui_wm_vpnview_click(&view, 2, 4, cmd, sizeof cmd),
                   "a tunnel's row and its relay: nothing but ✕");

  /* a country with one city: its servers right under it */
  CTUI_TEST_ASSERT(ctui_wm_vpnview_click(&view, 6, 43, cmd, sizeof cmd) == 2,
                   "▸ opens the card, no command");
  screen = view_render(&view, 14, 44);
  CTUI_TEST_ASSERT(
      ctui_test_row_contains(screen, 6, "\xe2\x96\xbe") &&
          ctui_test_row_contains(screen, 7, "     al-tia-wg-001") &&
          ctui_test_row_contains(screen, 7, "iRegister") &&
          ctui_test_row_contains(screen, 8, "   Australia"),
      "one city: no city row, its server with who hosts it");
  CTUI_TEST_ASSERT(on_cursor(screen, 6, 10), "the cursor on what was clicked");
  ctui_screen_free(screen);
  CTUI_TEST_ASSERT(clicks(&view, 7, 8,
                          LOCATION("\"country\":\"al\",\"city\":\"tia\","
                                   "\"hostname\":\"al-tia-wg-001\"")),
                   "a server picks it (with its city)");

  /* another country: the first one closes; its cities open on their own */
  CTUI_TEST_ASSERT(ctui_wm_vpnview_click(&view, 8, 43, cmd, sizeof cmd) == 2,
                   "Australia's ▸");
  screen = view_render(&view, 14, 44);
  CTUI_TEST_ASSERT(ctui_test_row_contains(screen, 6, "\xe2\x96\xb8") &&
                       ctui_test_row_contains(screen, 7, "   Australia") &&
                       ctui_test_row_contains(screen, 8, "     Adelaide") &&
                       ctui_test_row_contains(screen, 8, "\xe2\x96\xb8") &&
                       ctui_test_row_contains(screen, 9, "     Brisbane") &&
                       !ctui_test_row_contains(screen, 9, "\xe2\x96\xb8"),
                   "one card open at a time; its cities closed (▸ where they "
                   "have servers)");
  ctui_screen_free(screen);
  CTUI_TEST_ASSERT(ctui_wm_vpnview_click(&view, 8, 43, cmd, sizeof cmd) == 2,
                   "a city's ▸");
  screen = view_render(&view, 14, 44);
  CTUI_TEST_ASSERT(ctui_test_row_contains(screen, 9, "       au-adl-wg-301") &&
                       ctui_test_row_contains(screen, 9, "hostuniversal") &&
                       ctui_test_row_contains(screen, 10, "     Brisbane"),
                   "the city open: its servers under it");
  ctui_screen_free(screen);
  CTUI_TEST_ASSERT(
      clicks(&view, 8, 8, LOCATION("\"country\":\"au\",\"city\":\"adl\"")) &&
          clicks(&view, 9, 10,
                 LOCATION("\"country\":\"au\",\"city\":\"adl\","
                          "\"hostname\":\"au-adl-wg-301\"")),
      "a city picks it, a server picks it");

  /* the keys, from the server just clicked */
  CTUI_TEST_ASSERT(
      key(&view, CTUI_KEY_LEFT, 0, cmd) == 2 && view.cur == 3 &&
          key(&view, CTUI_KEY_LEFT, 0, cmd) == 2 && !view.rows[3].open &&
          view.cur == 3 && key(&view, CTUI_KEY_LEFT, 0, cmd) == 2 &&
          view.cur == 2 && key(&view, CTUI_KEY_LEFT, 0, cmd) == 2 &&
          !view.rows[2].open && view.nrows == 5,
      "←: up to the city, closes it, up to the country, closes it");
  CTUI_TEST_ASSERT(
      key(&view, CTUI_KEY_RIGHT, 0, cmd) == 2 && view.rows[2].open &&
          key(&view, CTUI_KEY_RIGHT, 0, cmd) == 2 && view.cur == 3 &&
          key(&view, CTUI_KEY_ENTER, 0, cmd) == 1 &&
          strcmp(cmd, LOCATION("\"country\":\"au\","
                               "\"city\":\"adl\"")) == 0,
      "→ opens it again, → steps in, Enter picks the city");
  CTUI_TEST_ASSERT(
      key(&view, CTUI_KEY_HOME, 0, cmd) == 2 && view.cur == 0 &&
          key(&view, CTUI_KEY_UP, 0, cmd) == 2 &&
          view.cur == CTUI_WM_VPNVIEW_AT_ACTION &&
          key(&view, CTUI_KEY_ENTER, 0, cmd) == 1 &&
          strcmp(cmd, "{\"cmd\":\"vpn\",\"action\":\"disconnect\"}") == 0,
      "Home, ↑ to ✕: Enter disconnects");
  CTUI_TEST_ASSERT(
      key(&view, CTUI_KEY_UP, 0, cmd) == 2 &&
          view.cur == CTUI_WM_VPNVIEW_AT_RECONNECT &&
          key(&view, CTUI_KEY_ENTER, 0, cmd) == 1 && strstr(cmd, "reconnect") &&
          key(&view, CTUI_KEY_UP, 0, cmd) == 2 &&
          key(&view, CTUI_KEY_UP, 0, cmd) == 2 &&
          view.cur == CTUI_WM_VPNVIEW_AT_SWITCH &&
          key(&view, CTUI_KEY_ENTER, 0, cmd) == 1 && strstr(cmd, "\"off\""),
      "↑ to ↻ and the switch (and no further): Enter on each");
  screen = view_render(&view, 14, 44);
  CTUI_TEST_ASSERT(on_cursor(screen, 0, 6) && !on_cursor(screen, 0, 8),
                   "the switch's cursor: on its label");
  ctui_screen_free(screen);
  CTUI_TEST_ASSERT(
      key(&view, CTUI_KEY_END, 0, cmd) == 2 && view.cur == view.nrows - 1 &&
          ctui_wm_vpnview_hover(&view, 6, 10) == 1 && view.cur == 1 &&
          ctui_wm_vpnview_hover(&view, 6, 12) == 0 &&
          ctui_wm_vpnview_hover(&view, 3, 10) == 0 && view.cur == 1,
      "End; the pointer moves the cursor (not off a row)");

  /* the search */
  CTUI_TEST_ASSERT(key(&view, CTUI_KEY_CHAR, 'Z', cmd) == 2 &&
                       key(&view, CTUI_KEY_CHAR, 'r', cmd) == 2 &&
                       strcmp(view.query, "Zr") == 0 && view.nrows == 2 &&
                       view.cur == 0,
                   "typing searches (Zurich's code): Switzerland and its "
                   "server, the cursor on the first");
  screen = view_render(&view, 14, 44);
  CTUI_TEST_ASSERT(ctui_test_row_contains(screen, 4, " Zr\xe2\x96\x8f") &&
                       ctui_test_row_contains(screen, 4, "\xe2\x9c\x95") &&
                       ctui_test_row_contains(screen, 5, "Switzerland") &&
                       ctui_test_row_contains(screen, 6, "ch-zrh-wg-001") &&
                       ctui_test_row_contains(screen, 6, "Mullvad-owned") &&
                       !ctui_test_row_contains(screen, 7, "Albania"),
                   "the field shows it; what has a match opened");
  ctui_screen_free(screen);
  CTUI_TEST_ASSERT(key(&view, CTUI_KEY_ENTER, 0, cmd) == 1 &&
                       strcmp(cmd, LOCATION("\"country\":\"ch\"")) == 0,
                   "Enter picks the first");
  key(&view, CTUI_KEY_CHAR, 'x', cmd);
  screen = view_render(&view, 14, 44);
  CTUI_TEST_ASSERT(view.nrows == 0 &&
                       ctui_test_row_contains(screen, 5, "nothing found"),
                   "no match: said so");
  ctui_screen_free(screen);
  CTUI_TEST_ASSERT(key(&view, CTUI_KEY_CHAR, 0x7f, cmd) == 2 &&
                       strcmp(view.query, "Zr") == 0 && view.nrows == 2,
                   "Backspace takes it back");
  key(&view, CTUI_KEY_CHAR, 0x15, cmd);
  const char *quote = "wg-301";

  for (; *quote; quote++) {
    key(&view, CTUI_KEY_CHAR, (uint32_t)*quote, cmd);
  }

  CTUI_TEST_ASSERT(view.nrows == 3 && view.rows[0].open && view.rows[1].open &&
                       view.rows[2].kind == CTUI_WM_VPNVIEW_ROW_RELAY,
                   "a server's hostname: its country and city opened to it");
  screen = view_render(&view, 14, 44);
  CTUI_TEST_ASSERT(clicks(&view, 4, 43, "") == 0 && !view.query[0] &&
                       view.nrows == 5,
                   "the field's ✕ clears it (ctrl+U before)");
  ctui_screen_free(screen);
  key(&view, CTUI_KEY_CHAR, 'a', cmd);
  CTUI_TEST_ASSERT(key(&view, CTUI_KEY_ESC, 0, cmd) == 2 && !view.query[0] &&
                       key(&view, CTUI_KEY_ESC, 0, cmd) == 0,
                   "Esc clears it (then isn't ours)");

  /* scrolled: a scrollbar, the cards from where it's scrolled to */
  view.first = 2;
  screen = view_render(&view, 8, 44);
  CTUI_TEST_ASSERT(view.list_rows == 3 && view.bar_col == 43 &&
                       ctui_test_row_contains(screen, 5, "   Australia") &&
                       ctui_test_row_contains(screen, 5,
                                              "\xe2\x96\xb8\xe2\x94"
                                              "\x82") &&
                       ctui_test_row_contains(screen, 7, "\xe2\x94\x83") &&
                       ctui_test_row_contains(screen, 7, "Switzerland"),
                   "a short list: the scrollbar in the last column (its "
                   "thumb at the bottom), ▸ before it");
  ctui_screen_free(screen);
  CTUI_TEST_ASSERT(clicks(&view, 5, 4, LOCATION("\"country\":\"au\"")),
                   "scrolled: a click picks what's shown there");
  CTUI_TEST_ASSERT(ctui_wm_vpnview_click(&view, 7, 42, cmd, sizeof cmd) == 2 &&
                       view.first == 3,
                   "opened at the bottom: scrolled to show it (first %d)",
                   view.first);
  screen = view_render(&view, 8, 44);
  CTUI_TEST_ASSERT(ctui_test_row_contains(screen, 6, "Switzerland") &&
                       ctui_test_row_contains(screen, 7, "ch-zrh-wg-001"),
                   "its card in view");
  ctui_screen_free(screen);
  CTUI_TEST_ASSERT(key(&view, CTUI_KEY_PGUP, 0, cmd) == 2 && view.cur == 2 &&
                       view.first == 2 &&
                       key(&view, CTUI_KEY_PGDN, 0, cmd) == 2 &&
                       view.cur == 4 && view.first == 2 &&
                       key(&view, CTUI_KEY_PGDN, 0, cmd) == 2 &&
                       view.cur == 5 && view.first == 3,
                   "PgUp / PgDn a page less one, the view following");

  screen = view_render(&view, 1, 30);
  CTUI_TEST_ASSERT(ctui_test_row_contains(screen, 0, "\xf0\x9f\x9b\xa1 Zurich"),
                   "one row: the shield and the exit city");
  ctui_screen_free(screen);
  view.cur = CTUI_WM_VPNVIEW_AT_NONE;
  view.first = 0;
  drawn_begin();
  screen = view_render(&view, 1, 30);
  CTUI_TEST_ASSERT(drawn_at(screen, 0, 0, 2) && drawn_cells(screen, 0) == 2 &&
                       ctui_test_row_contains(screen, 0, " Zurich"),
                   "in a look: the shield drawn");
  ctui_screen_free(screen);
  screen = view_render(&view, 14, 44);
  int unders = view.under.nput;

  CTUI_TEST_ASSERT(drawn_at(screen, 0, 9, 4) && drawn_at(screen, 0, 41, 2) &&
                       drawn_at(screen, 1, 1, 2) &&
                       drawn_at(screen, 1, 41, 2) &&
                       drawn_at(screen, 6, 41, 2) && drawn_at(screen, 9, 1, 2),
                   "in a look: a column in, the switch, the chips, the shield, "
                   "the dot");
  CTUI_TEST_ASSERT(ctui_test_row_contains(screen, 4, "  Search") &&
                       ctui_test_row_contains(screen, 6, "    Albania") &&
                       unders > 0,
                   "in a look: the cards and the field under the text");
  ctui_screen_free(screen);
  view.cur = 1;
  screen = view_render(&view, 14, 44);
  CTUI_TEST_ASSERT(view.under.nput == unders + 1 && !on_cursor(screen, 6, 10),
                   "in a look: the cursor the accent bar (%d placements, %d "
                   "without)",
                   view.under.nput, unders);
  ctui_screen_free(screen);
  drawn_end();

  /* disconnected: a button connects */
  ctui_wm_vpn_status(&vpn, DISCONNECTED);
  view_load(&vpn, &view);
  screen = view_render(&view, 14, 44);
  CTUI_TEST_ASSERT(ctui_test_row_contains(screen, 1, "disconnected") &&
                       ctui_test_row_contains(screen, 1, "[Connect]") &&
                       !ctui_test_row_contains(screen, 1, "Germany") &&
                       !ctui_test_row_contains(screen, 0, "lockdown") &&
                       !ctui_test_row_contains(screen, 0, "\xe2\x86\xbb") &&
                       ctui_test_row_contains(screen, 4, "Any country"),
                   "disconnected: no exit shown (the machine's own), no ↻");
  ctui_screen_free(screen);
  CTUI_TEST_ASSERT(
      clicks(&view, 1, 40, "{\"cmd\":\"vpn\",\"action\":\"connect\"}") &&
          !ctui_wm_vpnview_click(&view, 1, 5, cmd, sizeof cmd),
      "the button connects, the rest of the row doesn't");
  CTUI_TEST_ASSERT(view.cur == CTUI_WM_VPNVIEW_AT_ACTION &&
                       key(&view, CTUI_KEY_ENTER, 0, cmd) == 1 &&
                       strstr(cmd, "connect") &&
                       key(&view, CTUI_KEY_UP, 0, cmd) == 2 &&
                       view.cur == CTUI_WM_VPNVIEW_AT_SWITCH,
                   "Enter on the button connects; no ↻ to stop on");
  screen = view_render(&view, 14, 44);
  CTUI_TEST_ASSERT(!on_cursor(screen, 1, 36), "the cursor off the button");
  ctui_screen_free(screen);
  view.cur = CTUI_WM_VPNVIEW_AT_ACTION;
  screen = view_render(&view, 14, 44);
  CTUI_TEST_ASSERT(on_cursor(screen, 1, 36), "the cursor on it, no look");
  ctui_screen_free(screen);
  screen = view_render(&view, 1, 30);
  CTUI_TEST_ASSERT(ctui_test_row_contains(screen, 0, "disconnected"),
                   "one row: disconnected");
  ctui_screen_free(screen);

  /* the daemon stopped: off, never "disconnected"; the button turns it on */
  ctui_wm_vpn_daemon(&vpn, "inactive", 0);
  free(vpn.message);
  vpn.message = strdup("not authorized");
  view_load(&vpn, &view);
  screen = view_render(&view, 14, 44);
  CTUI_TEST_ASSERT(ctui_test_row_contains(screen, 0, "Mullvad off") &&
                       ctui_test_row_contains(screen, 1, "off") &&
                       ctui_test_row_contains(screen, 1, "[Turn on]") &&
                       !ctui_test_row_contains(screen, 1, "disconnected") &&
                       !ctui_test_row_contains(screen, 3, "Search") &&
                       !ctui_test_row_contains(screen, 4, "Any country"),
                   "off: the daemon down, turning it on, no search or cards");
  CTUI_TEST_ASSERT(ctui_test_row_contains(screen, 13, "not authorized"),
                   "the last refusal on the last row");
  ctui_screen_free(screen);
  CTUI_TEST_ASSERT(
      clicks(&view, 1, 40, "{\"cmd\":\"vpn\",\"action\":\"on\"}") &&
          clicks(&view, 0, 1, "{\"cmd\":\"vpn\",\"action\":\"on\"}"),
      "turn on, from the button or the switch");
  drawn_begin();
  screen = view_render(&view, 14, 44);
  CTUI_TEST_ASSERT(
      ctui_test_row_contains(screen, 1, " Turn on ") &&
          !ctui_test_row_contains(screen, 1, "[") &&
          clicks(&view, 1, 40, "{\"cmd\":\"vpn\",\"action\":\"on\"}"),
      "in a look: the button raised, no brackets");
  ctui_screen_free(screen);
  drawn_end();
  screen = view_render(&view, 1, 30);
  CTUI_TEST_ASSERT(ctui_test_row_contains(screen, 0, "\xf0\x9f\x9b\xa1 off"),
                   "one row: off");
  ctui_screen_free(screen);

  /* no Mullvad: the empty text */
  CTUI_JSON *none =
      ctui_json_parse("{\"vpn\":{\"shown\":\"missing\"}}", NULL, 0);
  CTUI_TEST_ASSERT(ctui_wm_vpnview_load(&view, none),
                   "a missing service loads");
  ctui_json_free(none);
  screen = view_render(&view, 1, 30);
  CTUI_TEST_ASSERT(ctui_test_row_contains(screen, 0, "no vpn"),
                   "missing: the empty text");
  ctui_screen_free(screen);
  CTUI_JSON *other = ctui_json_parse("{\"network\":{}}", NULL, 0);

  CTUI_TEST_ASSERT(!ctui_wm_vpnview_load(&view, other),
                   "another role's message: not ours");
  ctui_json_free(other);

  ctui_wm_vpnview_free(&view);
  ctui_wm_vpn_free(&vpn);
}

/* the store's JSON with WireGuard's tunnels, as the supervisor sends it */
static void wg_load(const CTUI_WM_VPN *vpn, CTUI_WM_VPNVIEW *view,
                    const char *wg_text) {
  CTUI_BUF buf = {0};
  ctui_wm_vpn_json_with(vpn, wg_text, &buf);
  CTUI_JSON *msg = ctui_json_parse(buf.s, NULL, 0);

  CTUI_TEST_ASSERT(msg && ctui_wm_vpnview_load(view, msg),
                   "the widget takes the snapshot with tunnels");
  ctui_json_free(msg);
  free(buf.s);
}

#define TUNNELS(work_state, message)                                           \
  "\"wireguard\":{\"loaded\":true,\"tunnels\":["                               \
  "{\"name\":\"home\",\"uuid\":\"u-home\",\"state\":\"\",\"endpoint\":"        \
  "\"1.2.3.4:51820\",\"address\":\"10.9.0.5/32\",\"full\":false},"             \
  "{\"name\":\"work\",\"uuid\":\"u-work\",\"state\":\"" work_state "\","       \
  "\"endpoint\":\"vpn.example.com:51820\",\"address\":\"10.8.0.2/24\","        \
  "\"full\":true}],\"message\":\"" message "\"}"

#define WG_CMD(action, name)                                                   \
  "{\"cmd\":\"vpn\",\"action\":\"" action "\",\"name\":\"" name "\"}"

/* WireGuard's card: NM's tunnels, whatever Mullvad's daemon is doing */
static void test_wg_widget(void) {
  CTUI_WM_VPN vpn;
  ctui_wm_vpn_init(&vpn);

  CTUI_WM_VPNVIEW view = ctui_wm_vpnview_make();
  char cmd[256];

  /* Mullvad's daemon off, one tunnel up */
  ctui_wm_vpn_daemon(&vpn, "inactive", 0);
  wg_load(&vpn, &view, TUNNELS("connected", ""));
  CTUI_SCREEN *screen = view_render(&view, 20, 44);

  CTUI_TEST_ASSERT(ctui_test_row_contains(screen, 0, "WireGuard") &&
                       ctui_test_row_contains(screen, 0, "[Import]") &&
                       ctui_test_row_contains(screen, 1, "home") &&
                       ctui_test_row_contains(screen, 1, "10.9.0.5/32") &&
                       ctui_test_row_contains(screen, 1, "[Connect]") &&
                       ctui_test_row_contains(screen, 2, "work") &&
                       ctui_test_row_contains(screen, 2, "\xe2\x9c\x95"),
                   "the tunnels on top: by name, address, endpoint; Connect "
                   "or ✕");
  CTUI_TEST_ASSERT(ctui_test_row_contains(screen, 4, "Mullvad off") &&
                       ctui_test_row_contains(screen, 5, "[Turn on]"),
                   "Mullvad's card under it, its switch its own");
  ctui_screen_free(screen);
  CTUI_TEST_ASSERT(clicks(&view, 1, 40, WG_CMD("wg-up", "u-home")) &&
                       clicks(&view, 1, 10, WG_CMD("wg-up", "u-home")) &&
                       clicks(&view, 2, 43, WG_CMD("wg-down", "u-work")) &&
                       !ctui_wm_vpnview_click(&view, 2, 10, cmd, sizeof cmd) &&
                       clicks(&view, 5, 40,
                              "{\"cmd\":\"vpn\",\"action\":"
                              "\"on\"}"),
                   "Connect (or the row) up, ✕ down, by uuid; Mullvad's "
                   "button still its daemon's");
  screen = view_render(&view, 1, 30);
  CTUI_TEST_ASSERT(ctui_test_row_contains(screen, 0, "\xf0\x9f\x9b\xa1 work"),
                   "one row: the tunnel up, Mullvad's daemon off");
  ctui_screen_free(screen);

  /* Mullvad's connected too: the full tunnel said */
  ctui_wm_vpn_daemon(&vpn, "active", 0);
  ctui_wm_vpn_status(&vpn, CONNECTED);
  wg_load(&vpn, &view, TUNNELS("connected", ""));
  screen = view_render(&view, 20, 44);
  CTUI_TEST_ASSERT(
      ctui_test_row_contains(screen, 19, "work takes all traffic, inside"),
      "a full tunnel inside Mullvad's: the last row says so");
  ctui_screen_free(screen);
  screen = view_render(&view, 1, 30);
  CTUI_TEST_ASSERT(ctui_test_row_contains(screen, 0, "Zurich + work"),
                   "one row: both");
  ctui_screen_free(screen);
  wg_load(&vpn, &view, TUNNELS("connecting", "import x: refused"));
  screen = view_render(&view, 20, 44);
  CTUI_TEST_ASSERT(ctui_test_row_contains(screen, 2, "\xe2\x80\xa6") &&
                       ctui_test_row_contains(screen, 19, "import x: refused"),
                   "connecting: … (it cancels); WireGuard's failure on the "
                   "last row");
  ctui_screen_free(screen);
  CTUI_TEST_ASSERT(clicks(&view, 2, 43, WG_CMD("wg-down", "u-work")),
                   "… cancels");

  /* no Mullvad at all: WireGuard alone */
  CTUI_JSON *missing = ctui_json_parse(
      "{\"vpn\":{\"shown\":\"missing\"," TUNNELS("", "") "}}", NULL, 0);
  CTUI_TEST_ASSERT(ctui_wm_vpnview_load(&view, missing),
                   "Mullvad missing, tunnels there");
  ctui_json_free(missing);
  screen = view_render(&view, 20, 44);
  CTUI_TEST_ASSERT(ctui_test_row_contains(screen, 2, "[Connect]") &&
                       !ctui_test_row_contains(screen, 4, "Mullvad"),
                   "missing Mullvad: the tunnels alone");
  ctui_screen_free(screen);
  screen = view_render(&view, 1, 30);
  CTUI_TEST_ASSERT(ctui_test_row_contains(screen, 0, "disconnected") &&
                       !ctui_test_row_contains(screen, 0, "no vpn"),
                   "one row: disconnected, not \"no vpn\"");
  ctui_screen_free(screen);

  /* the keys: ↓ to Import, a path typed, Enter imports it */
  screen = view_render(&view, 20, 44);
  ctui_screen_free(screen);
  view.cur = CTUI_WM_VPNVIEW_AT_NONE;
  CTUI_TEST_ASSERT(key(&view, CTUI_KEY_DOWN, 0, cmd) == 2 &&
                       view.cur == CTUI_WM_VPNVIEW_AT_IMPORT &&
                       key(&view, CTUI_KEY_ENTER, 0, cmd) == 2 &&
                       view.importing && strcmp(view.path, "~/") == 0,
                   "↓ to Import, Enter opens the field at ~/");

  for (const char *at = "work.confx"; *at; at++) {
    key(&view, CTUI_KEY_CHAR, (uint32_t)*at, cmd);
  }

  key(&view, CTUI_KEY_CHAR, 0x7f, cmd);
  screen = view_render(&view, 20, 44);
  CTUI_TEST_ASSERT(ctui_test_row_contains(screen, 3, "~/work.conf") &&
                       ctui_test_row_contains(screen, 0, "\xe2\x9c\x95"),
                   "typed into the field (Backspace too); ✕ in the title "
                   "drops it");
  ctui_screen_free(screen);
  CTUI_TEST_ASSERT(key(&view, CTUI_KEY_ENTER, 0, cmd) == 1 &&
                       strcmp(cmd, "{\"cmd\":\"vpn\",\"action\":\"wg-import\","
                                   "\"path\":\"~/work.conf\"}") == 0 &&
                       !view.importing,
                   "Enter imports the path, the field closes (%s)", cmd);
  CTUI_TEST_ASSERT(key(&view, CTUI_KEY_ENTER, 0, cmd) == 2 && view.importing &&
                       key(&view, CTUI_KEY_ESC, 0, cmd) == 2 && !view.importing,
                   "Esc drops the field");

  /* Delete on a tunnel asks; Enter deletes, anything else takes it back */
  CTUI_TEST_ASSERT(key(&view, CTUI_KEY_DOWN, 0, cmd) == 2 &&
                       view.cur == CTUI_WM_VPNVIEW_AT_TUNNEL &&
                       key(&view, CTUI_KEY_DELETE, 0, cmd) == 2 &&
                       view.deleting == 0,
                   "↓ to the first tunnel, Delete asks");
  screen = view_render(&view, 20, 44);
  CTUI_TEST_ASSERT(ctui_test_row_contains(screen, 1, "Delete home?") &&
                       ctui_test_row_contains(screen, 1, "[Delete]"),
                   "the row asks");
  ctui_screen_free(screen);
  CTUI_TEST_ASSERT(key(&view, CTUI_KEY_ESC, 0, cmd) == 2 &&
                       view.deleting == -1 &&
                       key(&view, CTUI_KEY_DELETE, 0, cmd) == 2 &&
                       key(&view, CTUI_KEY_ENTER, 0, cmd) == 1 &&
                       strcmp(cmd, WG_CMD("wg-delete", "u-home")) == 0,
                   "Esc takes it back; asked again, Enter deletes");
  CTUI_TEST_ASSERT(key(&view, CTUI_KEY_ENTER, 0, cmd) == 1 &&
                       strcmp(cmd, WG_CMD("wg-up", "u-home")) == 0 &&
                       key(&view, CTUI_KEY_DOWN, 0, cmd) == 2 &&
                       view.cur == CTUI_WM_VPNVIEW_AT_TUNNEL - 1,
                   "Enter on a tunnel down: up; ↓ to the next");

  /* a new snapshot in another order: the cursor stays on its tunnel */
  CTUI_JSON *swapped = ctui_json_parse(
      "{\"vpn\":{\"shown\":\"missing\",\"wireguard\":{\"loaded\":true,"
      "\"tunnels\":[{\"name\":\"aaa\",\"uuid\":\"u-aaa\"},{\"name\":"
      "\"work\",\"uuid\":\"u-work\"}]}}}",
      NULL, 0);
  ctui_wm_vpnview_load(&view, swapped);
  ctui_json_free(swapped);
  CTUI_TEST_ASSERT(view.cur == CTUI_WM_VPNVIEW_AT_TUNNEL - 1 &&
                       strcmp(view.tunnels[1].name, "work") == 0,
                   "the cursor follows its tunnel by uuid");

  /* neither Mullvad nor NM: the empty text */
  CTUI_JSON *none =
      ctui_json_parse("{\"vpn\":{\"shown\":\"missing\"}}", NULL, 0);
  ctui_wm_vpnview_load(&view, none);
  ctui_json_free(none);
  screen = view_render(&view, 20, 44);
  CTUI_TEST_ASSERT(ctui_test_row_contains(screen, 0, "no vpn"),
                   "nothing at all: the empty text");
  ctui_screen_free(screen);

  ctui_wm_vpnview_free(&view);
  ctui_wm_vpn_free(&vpn);
}

int main(void) {
  ctui_log_init(E_ALL);
  test_store();
  test_widget();
  test_wg_widget();
  test_service();

  return ctui_test_summary();
}
