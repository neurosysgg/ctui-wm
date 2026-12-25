#ifndef CTUI_WM_VPN_H
#define CTUI_WM_VPN_H

#include "base/bus.h"
#include "json/buf.h"

#include <poll.h>

/* Mullvad, followed by the supervisor (notes/vpn.md): its daemon's
 * systemd unit, which runs only while the user wants it, and the tunnel
 * the daemon keeps. Zones get both as JSON from the hub (one client for
 * every "vpn" widget) and send on/off, connect/disconnect and a relay
 * location back.
 *
 * Two sides, kept apart (the user's call): the daemon -- "off" is
 * mullvad-daemon.service stopped, nothing of Mullvad running -- and, while
 * it runs, the tunnel ("disconnected" only ever means the daemon is up).
 *
 *  - The daemon: the unit's LoadState/ActiveState over sd-bus
 *    (org.freedesktop.systemd1: LoadUnit, its PropertiesChanged once
 *    subscribed), StartUnit/StopUnit with interactive authorization:
 *    polkit asks for the password through our agent (pkagent.h). No unit
 *    or no `mullvad` CLI: "missing", and nothing else happens.
 *  - The tunnel: `mullvad status -j listen` runs while the daemon is
 *    active (a JSON line per change, respawned with a backoff: the socket
 *    comes up a moment after the unit), `mullvad relay get && mullvad
 *    relay list` reads the location constraint and the countries/cities,
 *    and every change asked for is one `mullvad connect|disconnect|
 *    reconnect|relay set location` run, one at a time, in order. The
 *    daemon's socket is open to every local user: none of these ask.
 *
 * Like volume.h, the store is plain data (the tests feed it the CLI's
 * text directly); ctui_wm_vpn_start() runs the CLI side, ctui_wm_vpn_bus()
 * the systemd side. */

/* the daemon's unit and the CLI */
#define CTUI_WM_VPN_UNIT "mullvad-daemon.service"
#define CTUI_WM_VPN_CLI "mullvad"

typedef struct {
  char *hostname; /* "ch-zrh-wg-001" */
  char *provider; /* who hosts it, "31173" ("" unknown) */
  int owned;      /* Mullvad's own server, not rented */
} CTUI_WM_VPN_RELAY;

typedef struct {
  char *code, *name;         /* "zrh", "Zurich" */
  CTUI_WM_VPN_RELAY *relays; /* its servers */
  int relay_count;
} CTUI_WM_VPN_CITY;

typedef struct {
  char *code, *name; /* "ch", "Switzerland" */
  CTUI_WM_VPN_CITY *cities;
  int city_count;
} CTUI_WM_VPN_COUNTRY;

#define CTUI_WM_VPN_QUEUE 4
/* mullvad, verb..., NULL: `relay set location CC CITY HOST` is the
 * longest */
#define CTUI_WM_VPN_ARGS 8

typedef struct CTUI_WM_VPN CTUI_WM_VPN;
struct CTUI_WM_VPN {
  int loaded; /* the daemon's state is known */
  /* the unit's ActiveState ("active", "activating", "deactivating",
   * "inactive", "failed", ...) or "missing" (no unit, no CLI, no systemd) */
  char daemon[16];
  /* the tunnel, while the daemon is active and has said: "connected",
   * "connecting", "disconnected", "disconnecting", "error"; "" unknown */
  char state[16];
  char *country, *city, *hostname; /* where the traffic leaves ("" none) */
  char *cause;                     /* the error state's reason ("" none) */
  int locked_down;
  /* the relay constraint ("relay get"): "any" or a country code, a city
   * code ("" for any city) and a server's hostname ("" for any) */
  char relay_country[8], relay_city[8], relay_host[32];
  CTUI_WM_VPN_COUNTRY *countries; /* "relay list", its order */
  int country_count;
  char *message; /* why the last thing asked didn't happen ("" none) */
  /* called after every change, e.g. to push the new state to the hub */
  void (*changed)(CTUI_WM_VPN *vpn, void *userdata);
  void *userdata;

  /* the CLI side, ctui_wm_vpn_start() on; all fds -1 when idle */
  int started;
  int have_cli;
  int listen_pidfd, listen_fd; /* mullvad status -j listen */
  CTUI_BUF listen_line;        /* its partial line */
  long listen_at_ms;           /* (re)spawn it at (0 = not scheduled) */
  int listen_fails;
  int fetch_pidfd, fetch_fd; /* relay get && relay list */
  CTUI_BUF fetch_out;
  long fetch_at_ms;
  int act_pidfd, act_fd; /* the run in flight (stderr on the same pipe) */
  CTUI_BUF act_out;
  int act_relay; /* it changes the relay: fetch again after it */
  char *queue[CTUI_WM_VPN_QUEUE][CTUI_WM_VPN_ARGS];
  int queued;
  int stop_after; /* "off" asked with the tunnel up: StopUnit once the
                   * disconnect ran */

  /* the systemd side, ctui_wm_vpn_bus() on */
  sd_bus *bus;
  /* LoadUnit, PropertiesChanged, GetAll, the Start/StopUnit in flight */
  sd_bus_slot *slots[4];
  char unit_path[256];
};

void ctui_wm_vpn_init(CTUI_WM_VPN *vpn);
/* stops the CLI children and the bus side, drops everything, silently */
void ctui_wm_vpn_free(CTUI_WM_VPN *vpn);

/* one line of `mullvad status -j [listen]` into the tunnel's state:
 * {"state":"connected","details":{"location":{"country","city",
 * "hostname",...},"locked_down":false,...}} (details may be a string or
 * hold "cause":{"reason"} instead). -1 (store unchanged) if it isn't such
 * a line. */
int ctui_wm_vpn_status(CTUI_WM_VPN *vpn, const char *line);

/* the text of `mullvad relay get` and/or `mullvad relay list` into the
 * relay constraint (its first "Location:" line: "any", "country CC",
 * "city CC CTY", "hostname CC CTY HOST") and the countries, cities and
 * servers ("Name (cc)" at a line's start, "\tName (cty) @ ..." under it,
 * "\t\tcc-cty-wg-001 (ip, ...) - hosted by PROVIDER (Mullvad-owned|rented)"
 * under that). Replaces what a list in text
 * replaces: no country line, the countries stay. Returns the countries found.
 */
int ctui_wm_vpn_relays(CTUI_WM_VPN *vpn, const char *text);

/* the unit's state, as systemd said it ("missing" for no unit) */
void ctui_wm_vpn_daemon(CTUI_WM_VPN *vpn, const char *state, long now);

/* the state the widget shows (notes/vpn.md "Three states"): "missing",
 * "off" (the daemon not active), "starting"/"stopping" (it's on the way
 * up/down), "waiting" (up, the tunnel's state not known yet), else the
 * tunnel's state */
const char *ctui_wm_vpn_shown(const CTUI_WM_VPN *vpn);

/* the store as one JSON object for the hub: {"vpn":{"loaded","shown",
 * "daemon","state","location":{"country","city","hostname"},"cause",
 * "locked_down","relay":{"country","city","hostname"},"countries":[{"code",
 * "name","cities":[{"code","name","relays":[{"hostname","provider",
 * "owned"}]}]}],
 * "message"}} */
void ctui_wm_vpn_json(const CTUI_WM_VPN *vpn, CTUI_BUF *out);
/* the same with extra ("\"key\":value", NULL none) as the object's last
 * member: the supervisor's WireGuard tunnels, which aren't Mullvad's */
void ctui_wm_vpn_json_with(const CTUI_WM_VPN *vpn, const char *extra,
                           CTUI_BUF *out);

/* the user asked:
 *  - "on" / "off": the daemon started / stopped (off with the tunnel up
 *    disconnects it first; refused while lockdown mode is on: the
 *    daemon's firewall rules would outlive it, notes/vpn.md)
 *  - "connect", "disconnect", "reconnect": the tunnel (the daemon up or
 *    starting: then it waits for the daemon's socket)
 *  - "location": the relay constraint to country (a code from the list,
 *    or "any"), city ("" for any) and host (one of the city's servers,
 *    "" for any)
 * -1 if it doesn't fit the state (message says why when that's news) */
int ctui_wm_vpn_command(CTUI_WM_VPN *vpn, const char *action,
                        const char *country, const char *city,
                        const char *host);

/* starts the CLI side: looks for the CLI; the children follow the
 * daemon's state. 0, or -1 without the CLI ("missing"). */
int ctui_wm_vpn_start(CTUI_WM_VPN *vpn);
/* follows the unit on bus (the system bus). 0 on success. */
int ctui_wm_vpn_bus(CTUI_WM_VPN *vpn, sd_bus *bus);
/* fills up to cap pollfds (the running children's pipes); returns how
 * many */
int ctui_wm_vpn_prepare(CTUI_WM_VPN *vpn, struct pollfd *pfds, int cap);
/* reads what poll() reported on them */
void ctui_wm_vpn_dispatch(CTUI_WM_VPN *vpn, const struct pollfd *pfds,
                          int count, long now);
/* ms until the next timed step (a respawn, a fetch), -1 none; and taking
 * the steps that are due */
long ctui_wm_vpn_next_ms(const CTUI_WM_VPN *vpn, long now);
void ctui_wm_vpn_tick(CTUI_WM_VPN *vpn, long now);

#endif
