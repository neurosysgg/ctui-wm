/* the supervisor's main loop and hub dispatch; the rest of it is split
 * by service into super_*.c (super_internal.h). signalfd is Linux, not
 * C11 */
#define _GNU_SOURCE

#include "super/super_internal.h"

#include "base/libc.h"
#include "look/lookconf.h"
#include "zone/zone.h"

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stddef.h>
#include <stdlib.h>
#include <sys/mman.h>
#include <sys/signalfd.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

/* systemd's watchdog (WatchdogSec= in ctui-wm.service): the main loop says
 * it's alive every half period; a loop stuck somewhere (a child that
 * never exits, a socket that never drains) misses it, and systemd kills
 * us and starts over -- every zone from scratch, up to the unit's start
 * limit. sd_notify by hand, so a basu build has it too. Its variables
 * are taken out of the environment (every shell and app we start would
 * inherit them, sv->watchdog has them) and put back only for a re-exec */

/* the ping period in ms, 0: no watchdog */
static long watchdog_take(SUPER *sv) {
  const struct {
    const char *name;
    char *dst;
    size_t cap;
  } VARS[] = {
      {"NOTIFY_SOCKET", sv->watchdog.socket, sizeof sv->watchdog.socket},
      {"WATCHDOG_USEC", sv->watchdog.usec, sizeof sv->watchdog.usec},
      {"WATCHDOG_PID", sv->watchdog.pid, sizeof sv->watchdog.pid}};
  for (size_t i = 0; i < sizeof VARS / sizeof *VARS; i++) {
    const char *v = getenv(VARS[i].name);
    if (v && strlen(v) < VARS[i].cap) {
      strcpy(VARS[i].dst, v);
    }
    unsetenv(VARS[i].name);
  }
  if (!sv->watchdog.socket[0] || !sv->watchdog.usec[0] ||
      (sv->watchdog.pid[0] && atol(sv->watchdog.pid) != (long)getpid())) {
    return 0;
  }
  return atol(sv->watchdog.usec) / 1000 / 2;
}

/* for the re-exec: the same pid, so the new image pings on */
static void watchdog_give_back(const SUPER *sv, int back) {
  const char *names[] = {"NOTIFY_SOCKET", "WATCHDOG_USEC", "WATCHDOG_PID"};
  const char *vals[] = {sv->watchdog.socket, sv->watchdog.usec,
                        sv->watchdog.pid};
  for (int i = 0; i < 3; i++) {
    if (back && vals[i][0]) {
      setenv(names[i], vals[i], 1);
    } else {
      unsetenv(names[i]);
    }
  }
}

static void notify_systemd(const SUPER *sv, const char *msg) {
  const char *path = sv->watchdog.socket;
  struct sockaddr_un a = {.sun_family = AF_UNIX};
  size_t len = strlen(path);
  if (!len || len >= sizeof a.sun_path || (path[0] != '/' && path[0] != '@')) {
    return;
  }
  memcpy(a.sun_path, path, len);
  if (a.sun_path[0] == '@') {
    a.sun_path[0] = '\0'; /* abstract */
  }
  int fd = socket(AF_UNIX, SOCK_DGRAM | SOCK_CLOEXEC, 0);
  if (fd >= 0) {
    sendto(fd, msg, strlen(msg), MSG_NOSIGNAL, (struct sockaddr *)&a,
           (socklen_t)(offsetof(struct sockaddr_un, sun_path) + len));
    close(fd);
  }
}

/* {"cmd":"restore"} (`ctui-wm restore`): everything from scratch, the
 * hard way out of zones a reload would keep as they are */
static void restore_command(SUPER *sv, int client, const CTUI_JSON *msg) {
  (void)client;
  (void)msg;
  ctui_wm_super_teardown(sv, "`ctui-wm restore`");
  ctui_wm_super_restore(sv);
}

/* {"cmd":"reload"} (ctui-settings, having saved the config): what a
 * SIGHUP does, from the main loop's signal read like one */
static void reload_command(SUPER *sv, int client, const CTUI_JSON *msg) {
  (void)sv;
  (void)client;
  (void)msg;
  ctui_logf(E_INF, "[CTUI_WM:SUPER] - reload asked over the hub\n");
  kill(getpid(), SIGHUP);
}

/* {"cmd": ...} from a zone or a popup, to the service it's for */
static const struct {
  const char *cmd;
  void (*run)(SUPER *sv, int client, const CTUI_JSON *msg);
} COMMANDS[] = {
    {"menu", ctui_wm_super_menu_command},
    {"widget_popup", ctui_wm_super_wpopup_command},
    {"tray", ctui_wm_super_tray_command},
    {"clipboard", ctui_wm_super_clip_command},
    {"launcher", ctui_wm_super_launcher_command},
    {"prompt", ctui_wm_super_prompt_command},
    {"window", ctui_wm_super_window_command},
    {"lights", ctui_wm_super_psvc_command},
    {"mouse", ctui_wm_super_psvc_command},
    {"screenshot", ctui_wm_super_shot_command},
    {"media", ctui_wm_super_media_command},
    {"volume", ctui_wm_super_volume_command},
    {"network", ctui_wm_super_network_command},
    {"vpn", ctui_wm_super_vpn_command},
    {"battery", ctui_wm_super_battery_command},
    {"bluetooth", ctui_wm_super_bluetooth_command},
    {"devices", ctui_wm_super_devices_command},
    {"layout", ctui_wm_super_layout_command},
    {"switcher", ctui_wm_super_switcher_command},
    {"session", ctui_wm_super_session_command},
    {"start", ctui_wm_super_start_command},
    {"window-menu", ctui_wm_super_window_menu},
    {"zone-click", ctui_wm_super_zone_click},
    {"tab", ctui_wm_super_tab_command},
    {"app", ctui_wm_super_app_command},
    {"chooser", ctui_wm_super_chooser_command},
    {"dismiss", ctui_wm_super_notify_command},
    {"hide", ctui_wm_super_notify_command},
    {"invoke", ctui_wm_super_notify_command},
    {"clear", ctui_wm_super_notify_command},
    {"restore", restore_command},
    {"reload", reload_command},
};

void ctui_wm_super_on_hub(CTUI_WM_HUB *hub, int client, const CTUI_JSON *msg,
                          void *userdata) {
  SUPER *sv = userdata;
  const char *role = ctui_wm_hub_role(hub, client);
  if (strcmp(role, "wm") == 0) {
    ctui_wm_super_wm_hub(sv, client, msg);
    if (!msg || !ctui_json_get(msg, "cmd")) {
      return;
    }
  }
  if (!msg) {
    if (strcmp(role, "popup") == 0) {
      /* it exits once nothing's popped up; if something popped up in the
       * meantime, it needs a successor right away */
      sv->popup_not_before = 0;
    } else if (strcmp(role, "osd") == 0) {
      sv->osd_not_before = 0;
    } else if (strcmp(role, "clippopup") == 0) {
      sv->clip_pop.launched_at = 0;
    } else if (strcmp(role, "launcher") == 0) {
      sv->launch_pop.launched_at = 0;
      ctui_wm_super_launcher_icons_clear(sv);
    } else if (strcmp(role, "prompt") == 0) {
      ctui_wm_super_prompt_gone(sv);
    } else if (strcmp(role, "switcher") == 0) {
      ctui_wm_super_switcher_gone(sv);
    } else if (strncmp(role, "chooser:", 8) == 0) {
      ctui_wm_super_chooser_gone(sv, role);
    } else if (strcmp(role, "menu") == 0 && sv->menu.open &&
               sv->menu_gen[client] == sv->menu.gen) {
      /* the popup showing this menu went away without closing it */
      ctui_wm_menu_close(&sv->menu);
    }
    return;
  }
  if (ctui_json_get(msg, "hello")) {
    if (strncmp(role, "chooser:", 8) == 0) {
      ctui_wm_super_chooser_hello(sv, role);
    }
    if (strncmp(role, "layout:", 7) == 0) {
      ctui_wm_super_layout_hello(sv, client, role + 7);
    } else if (strncmp(role, "backdrop:", 9) == 0) {
      ctui_wm_super_layout_hello(sv, client, role + 9);
    }
    if (strcmp(role, "popup") == 0) {
      sv->popup_not_before = 0;
    }
    if (strcmp(role, "osd") == 0) {
      sv->osd_not_before = 0;
      ctui_wm_super_osd_send(sv, client);
    }
    if (strcmp(role, "popup") == 0 || strcmp(role, "notifications") == 0) {
      ctui_wm_super_notify_send(sv, client);
    } else if (strcmp(role, "tray") == 0) {
      ctui_wm_super_tray_send(sv, client);
    } else if (strcmp(role, "windows") == 0) {
      ctui_wm_super_windows_send(sv, client);
    } else if (strcmp(role, "media") == 0) {
      ctui_wm_super_media_send(sv, client);
    } else if (strcmp(role, "volume") == 0) {
      ctui_wm_super_volume_send(sv, client);
    } else if (strcmp(role, "network") == 0) {
      ctui_wm_super_network_send(sv, client);
    } else if (strcmp(role, "vpn") == 0) {
      ctui_wm_super_vpn_send(sv, client);
    } else if (strcmp(role, "battery") == 0) {
      ctui_wm_super_battery_send(sv, client);
    } else if (strcmp(role, "bluetooth") == 0) {
      ctui_wm_super_bluetooth_send(sv, client);
    } else if (strcmp(role, "devices") == 0) {
      ctui_wm_super_devices_send(sv, client);
    } else if (strcmp(role, "clipboard") == 0 ||
               strcmp(role, "clippopup") == 0) {
      ctui_wm_super_clip_send(sv, client);
      if (strcmp(role, "clippopup") == 0) {
        ctui_wm_super_kbd_popup_hello(sv, &sv->clip_pop, client);
      }
    } else if (strcmp(role, "launcher") == 0) {
      ctui_wm_super_launcher_send(sv, client);
      ctui_wm_super_kbd_popup_hello(sv, &sv->launch_pop, client);
    } else if (strcmp(role, "prompt") == 0) {
      ctui_wm_super_prompt_hello(sv, client);
    } else if (strcmp(role, "switcher") == 0) {
      ctui_wm_super_switcher_hello(sv, client);
    } else if (strcmp(role, "start") == 0) {
      ctui_wm_super_start_state(sv, client);
    } else if (strcmp(role, "menu") == 0) {
      sv->menu_gen[client] = sv->menu.gen;
      sv->menu_not_before = 0;
      ctui_wm_super_menu_send(sv, client);
    }
    return;
  }
  const char *cmd = ctui_json_str(ctui_json_get(msg, "cmd"), "");
  for (size_t i = 0; i < sizeof COMMANDS / sizeof *COMMANDS; i++) {
    if (strcmp(cmd, COMMANDS[i].cmd) == 0) {
      COMMANDS[i].run(sv, client, msg);
      return;
    }
  }
  ctui_logf(E_WRN, "[CTUI_WM:SUPER] - unknown hub command \"%s\"\n", cmd);
}

/* starts/stops/retunes every service to match the config */
static void apply_all(SUPER *sv) {
  ctui_wm_super_icons_apply(sv); /* before anything hands out an icon */
  ctui_wm_super_notify_apply(sv);
  ctui_wm_super_tray_apply(sv);
  ctui_wm_super_osd_apply(sv);
  ctui_wm_super_windows_apply(sv);
  ctui_wm_super_media_apply(sv);
  ctui_wm_super_volume_apply(sv);
  ctui_wm_super_network_apply(sv);
  ctui_wm_super_vpn_apply(sv);
  ctui_wm_super_battery_apply(sv);
  ctui_wm_super_psvc_apply(sv);
  ctui_wm_super_idle_apply(sv);
  ctui_wm_super_bluetooth_apply(sv);
  ctui_wm_super_devices_apply(sv);
  ctui_wm_super_files_apply(sv);
  ctui_wm_super_clip_apply(sv);
  ctui_wm_super_launcher_apply(sv);
  ctui_wm_super_agents_apply(sv);
  ctui_wm_super_plasma_apply(sv);
  ctui_wm_super_remote_apply(sv);
  ctui_wm_super_nodes_apply(sv); /* after the services: their state */
  ctui_wm_super_outputs_apply(sv, 0);
  if (!sv->outputs) {
    sv->outputs = ctui_wm_outputs_watch_open();
  }
}

/* stops every service and the hub, leaving the zones running: at exit,
 * and before a re-exec */
static void services_stop(SUPER *sv) {
  if (sv->notify_on) {
    ctui_wm_notify_free(&sv->notify);
    sv->notify_on = 0;
  }
  ctui_wm_menu_free(&sv->menu);
  memset(&sv->menu, 0, sizeof sv->menu);
  if (sv->tray_on) {
    ctui_wm_tray_free(&sv->tray);
    sv->tray_on = 0;
  }
  if (sv->plasma_on) {
    ctui_wm_plasma_free(&sv->plasma);
    sv->plasma_on = 0;
  }
  if (sv->osd_on) {
    ctui_wm_osd_free(&sv->osd);
    sv->osd_on = 0;
  }
  if (sv->windows_on) {
    ctui_wm_windows_free(&sv->windows);
    sv->windows_on = 0;
  }
  if (sv->media_on) {
    ctui_wm_media_free(&sv->media);
    sv->media_on = 0;
  }
  if (sv->volume_on) {
    ctui_wm_volume_free(&sv->volume);
    sv->volume_on = 0;
  }
  if (sv->network_on) {
    ctui_wm_network_free(&sv->network);
    sv->network_on = 0;
  }
  if (sv->vpn_on) {
    ctui_wm_vpn_free(&sv->vpn);
    sv->vpn_on = 0;
    free(sv->wg_sent);
    sv->wg_sent = NULL;
  }
  ctui_wm_super_psvc_stop(sv);
  ctui_wm_super_remote_stop(sv);
  ctui_wm_super_nodes_stop(sv);
  if (sv->battery_on) {
    ctui_wm_battery_free(&sv->battery);
    sv->battery_on = 0;
  }
  if (sv->idle_on) {
    ctui_wm_idle_close(&sv->idle);
    sv->idle_on = 0;
    free(sv->idle_settings);
    sv->idle_settings = NULL;
  }
  if (sv->bluetooth_on) {
    ctui_wm_bluetooth_free(&sv->bluetooth);
    sv->bluetooth_on = 0;
  }
  ctui_wm_super_files_stop(sv);
  if (sv->devices_on) {
    ctui_wm_devices_free(&sv->devices);
    sv->devices_on = 0;
  }
  ctui_wm_super_dev_notes_clear(sv);
  ctui_wm_super_launcher_icons_clear(sv);
  if (sv->icons_on) {
    ctui_wm_icons_free(&sv->icons);
    sv->icons_on = 0;
  }
  if (sv->clip_on) {
    ctui_wm_super_clip_save_now(sv);
    ctui_wm_wlclip_close(&sv->wlclip);
    ctui_wm_clipboard_free(&sv->clip);
    sv->clip_on = 0;
  }
  if (sv->launcher_on) {
    ctui_wm_launcher_free(&sv->launcher);
    sv->launcher_on = 0;
  }
  for (int i = 0; i < sv->place_count; i++) {
    free(sv->places[i].app);
  }
  sv->place_count = 0;
  ctui_wm_super_agents_stop(sv);
  if (sv->bus) {
    ctui_wm_bus_close(sv->bus);
    sv->bus = NULL;
  }
  if (sv->sysbus) {
    ctui_wm_bus_close(sv->sysbus);
    sv->sysbus = NULL;
  }
  ctui_wm_hub_close(sv->hub);
  sv->hub = NULL;
  ctui_wm_outputs_watch_close(sv->outputs);
  sv->outputs = NULL;
}

/* whether the binary at self_exe accepts the config (`ctui-wm check`, its
 * report on stderr): a re-exec into one that doesn't would take every
 * zone down with it */
static int binary_ok(const SUPER *sv) {
  char config[4096 + 16];
  snprintf(config, sizeof config, "--config=%s", sv->config_path);
  CTUI_WM_SPAWN s = {.argv =
                         (const char *[]){sv->self_exe, "check", config, NULL},
                     .in = CTUI_WM_SPAWN_INHERIT,
                     .err = CTUI_WM_SPAWN_INHERIT};
  CTUI_WM_PROC p;
  return ctui_wm_spawn(&s, &p) == 0 && ctui_wm_spawn_wait(&p, 10000) == 0;
}

/* replaces this process with the binary at self_exe (a new build, or the
 * same one), keeping every zone -- and the shells in terminal zones --
 * running: same pid, so our kittys stay our children. Their pids, pidfds
 * and signatures go over in a memfd (--handoff=FD); the services stop
 * here and start again there (bus names gone for a moment, the
 * notification history lost); the new image then SIGUSR2s every zone
 * still running the old binary. Returns only if nothing was exec'd, with
 * everything running again: 1 if the services were restarted on the way
 * (the caller's pollfds are stale), 0 if nothing was touched */
static int reexec(SUPER *sv) {
  if (!binary_ok(sv)) {
    ctui_logf(E_ERR,
              "[CTUI_WM:SUPER] - re-exec: `%s check` failed, keeping the "
              "running binary\n",
              sv->self_exe);
    return 0;
  }
  /* a zone halfway through getting the keyboard: the successor doesn't
   * know, and an exclusive zone would keep it */
  for (int i = 0; i < sv->child_count; i++) {
    if (sv->children[i].unflip_at_ms && sv->children[i].pid) {
      ctui_wm_super_zone_unflip(sv, &sv->children[i]);
    }
  }
  CTUI_BUF b = {0};
  ctui_wm_super_handoff_write(sv, &b);
  int keep[CTUI_WM_MAX_SHARED + 1], nkeep = 0;
  int mfd = memfd_create("ctui-wm-handoff", 0);
  if (mfd < 0 || write(mfd, b.s, b.len) != (ssize_t)b.len) {
    ctui_logf(E_ERR, "[CTUI_WM:SUPER] - re-exec: handoff failed: %s\n",
              strerror(errno));
    free(b.s);
    if (mfd >= 0) {
      close(mfd);
    }
    return 0;
  }
  ctui_logf(E_INF, "[CTUI_WM:SUPER] - re-exec into %s @ tick %d\n",
            sv->self_exe, ctui_tick_advance());
  free(b.s);
  services_stop(sv);
  keep[nkeep++] = mfd;
  ctui_wm_super_handoff_fds(sv, keep, CTUI_WM_MAX_SHARED + 1, &nkeep);
  /* nothing else of ours may leak into the new image (helper pipes would
   * keep their children alive forever) */
  ctui_wm_close_range(3, ~0U, CLOSE_RANGE_CLOEXEC);
  for (int i = 0; i < nkeep; i++) {
    fcntl(keep[i], F_SETFD, 0);
  }
  char config[4096 + 16], handoff[32];
  snprintf(config, sizeof config, "--config=%s", sv->config_path);
  snprintf(handoff, sizeof handoff, "--handoff=%d", mfd);
  char *argv[] = {sv->self_exe, config, handoff,
                  sv->verbosity & E_INF ? "-v" : NULL, NULL};
  ctui_wm_super_stall_stop();
  ctui_log_shutdown();
  watchdog_give_back(sv, 1);
  execv(sv->self_exe, argv);
  watchdog_give_back(sv, 0);

  ctui_log_init(sv->verbosity);
  ctui_logf(E_ERR, "[CTUI_WM:SUPER] - re-exec: %s: %s\n", sv->self_exe,
            strerror(errno));
  for (int i = 0; i < nkeep; i++) {
    fcntl(keep[i], F_SETFD, FD_CLOEXEC);
  }
  close(mfd);
  sv->hub = ctui_wm_hub_open(ctui_wm_hub_socket(), ctui_wm_super_on_hub, sv);
  apply_all(sv);
  return 1;
}

/* the handoff an old binary left in fd (--handoff), NULL if unreadable */
static CTUI_JSON *handoff_read(int fd) {
  CTUI_BUF b = {0};
  char chunk[4096];
  ssize_t n;
  lseek(fd, 0, SEEK_SET);
  while ((n = read(fd, chunk, sizeof chunk)) > 0) {
    ctui_buf_add(&b, chunk, (size_t)n);
  }
  close(fd);
  char err[256];
  CTUI_JSON *h = b.s ? ctui_json_parse(b.s, err, sizeof err) : NULL;
  if (!h) {
    ctui_logf(E_ERR, "[CTUI_WM:SUPER] - unreadable handoff: %s\n",
              b.s ? err : "empty");
  }
  free(b.s);
  return h;
}

/* the main loop's own state */
typedef struct {
  int sfd;          /* the signalfd */
  long watchdog_ms; /* the ping period, 0: no watchdog */
  long watchdog_at; /* the next ping */
  int running, failed;
} LOOP;

/* one round's poll set: where each source's pollfds start in it (-1: not
 * in this round) and how many it took */
typedef struct {
  struct pollfd pfds[3 + CTUI_WM_HUB_MAX_CLIENTS + 1 + 3 + 1 + 2 + 1 + 3 +
                     CTUI_WM_WLCLIP_MAX_WRITES + CTUI_WM_MAX_SHARED +
                     CTUI_WM_PKAGENT_MAX + CTUI_WM_SUPER_PSVC + 4];
  int n;
  int zones_at, zones_n, bus_at, sysbus_at, hub_at, hub_n, icons_at, icons_n;
  int wlclip_at, wlclip_n, pkagent_at, pkagent_n, outputs_at, windows_at;
  int idle_at, brightness_at, volume_at, volume_n, vpn_at, vpn_n, nodes_at;
  int psvc_at[CTUI_WM_SUPER_PSVC];
} ROUND;

#define ROUND_LEFT(r) ((int)(sizeof(r)->pfds / sizeof *(r)->pfds) - (r)->n)

/* timeout lowered to next (ms from now; < 0: nothing due) */
static void sooner(long *timeout, long next) {
  if (next >= 0 && (*timeout < 0 || next < *timeout)) {
    *timeout = next;
  }
}

/* timeout lowered to a deadline (overdue: now) */
static void sooner_at(long *timeout, long at, long now) {
  sooner(timeout, at > now ? at - now : 0);
}

/* how long this round's poll may wait: the nearest of every service's
 * timers, -1 for nothing due */
static long loop_timeout(SUPER *sv, const LOOP *lp, long now) {
  long timeout = ctui_wm_super_zones_next_ms(sv, now);
  sooner(&timeout, ctui_wm_super_wm_next_ms(sv, now));
  sooner(&timeout, ctui_wm_super_remote_next_ms(sv, now));
  sooner(&timeout, ctui_wm_super_nodes_next_ms(sv, now));
  sooner(&timeout, ctui_wm_super_switcher_next_ms(sv, now));
  if (sv->notify_on) {
    sooner(&timeout, ctui_wm_notify_next_ms(&sv->notify, now));
    /* a popup that's due but held back (launch in flight/failed) */
    if (ctui_wm_notify_popups(&sv->notify) > 0 && sv->hub &&
        ctui_wm_hub_count(sv->hub, "popup") == 0) {
      sooner_at(&timeout, sv->popup_not_before, now);
    }
  }
  if (sv->osd_on && sv->osd.visible) {
    sooner(&timeout, ctui_wm_osd_next_ms(&sv->osd, now));
    if (ctui_wm_hub_count(sv->hub, "osd") == 0) {
      sooner_at(&timeout, sv->osd_not_before, now);
    }
  }
  /* a loaded menu whose popup is held back */
  if (sv->menu.open && sv->menu.loaded &&
      ctui_wm_hub_count(sv->hub, "menu") == 0) {
    sooner_at(&timeout, sv->menu_not_before, now);
  }
  if (sv->windows_on) {
    sooner(&timeout, ctui_wm_windows_next_ms(&sv->windows, now));
    sooner(&timeout, ctui_wm_super_windows_due(sv, now));
  }
  if (sv->volume_on) {
    sooner(&timeout, ctui_wm_volume_next_ms(&sv->volume, now));
  }
  if (sv->vpn_on) {
    sooner(&timeout, ctui_wm_vpn_next_ms(&sv->vpn, now));
  }
  if (sv->battery_on) {
    sooner(&timeout, ctui_wm_battery_next_ms(&sv->battery, now));
  }
  for (int i = 0; i < CTUI_WM_SUPER_PSVC; i++) {
    if (sv->psvc[i] && sv->psvc[i]->next_ms) {
      sooner(&timeout, sv->psvc[i]->next_ms(sv->psvc[i], now));
    }
  }
  if (sv->idle_on) {
    sooner(&timeout, ctui_wm_idle_next_ms(&sv->idle, now));
  }
  if (sv->bluetooth_on) {
    sooner(&timeout, ctui_wm_bluetooth_next_ms(&sv->bluetooth, now));
  }
  if (sv->clip_on) {
    sooner(&timeout, ctui_wm_wlclip_next_ms(&sv->wlclip, now));
    if (sv->clip_save_at) {
      sooner_at(&timeout, sv->clip_save_at, now);
    }
    if (sv->clip_pop.wanted) {
      timeout = 0;
    }
  }
  if (sv->launch_pop.wanted) {
    timeout = 0;
  }
  sooner(&timeout, ctui_wm_super_agents_next_ms(sv, now));
  /* a pending ctrl+Enter placement expiring */
  for (int i = 0; i < sv->place_count; i++) {
    sooner_at(&timeout, sv->places[i].until, now);
  }
  if (sv->outputs_reload_at) {
    sooner_at(&timeout, sv->outputs_reload_at, now);
  }
  if (lp->watchdog_ms) {
    sooner_at(&timeout, lp->watchdog_at, now);
  }
  sooner(&timeout, ctui_wm_super_network_due(sv, now));
  return timeout;
}

/* every running source's pollfds into r (the signalfd first); the buses
 * may lower the timeout */
static void loop_prepare(SUPER *sv, const LOOP *lp, ROUND *r, long *timeout) {
  r->n = 0;
  r->pfds[r->n++] = (struct pollfd){.fd = lp->sfd, .events = POLLIN};
  r->zones_at = r->n;
  r->zones_n =
      ctui_wm_super_zones_prepare(sv, &r->pfds[r->n], CTUI_WM_MAX_SHARED);
  r->n += r->zones_n;
  r->bus_at = r->sysbus_at = r->hub_at = r->icons_at = r->wlclip_at = -1;
  r->pkagent_at = r->outputs_at = r->windows_at = r->idle_at = -1;
  r->brightness_at = r->volume_at = r->vpn_at = r->nodes_at = -1;
  r->hub_n = r->icons_n = r->wlclip_n = r->pkagent_n = r->volume_n = 0;
  r->vpn_n = 0;
  if (sv->bus) {
    r->bus_at = r->n;
    ctui_wm_bus_prepare(sv->bus, &r->pfds[r->n++], timeout);
  }
  if (sv->sysbus) {
    r->sysbus_at = r->n;
    ctui_wm_bus_prepare(sv->sysbus, &r->pfds[r->n++], timeout);
  }
  if (sv->hub) {
    r->hub_at = r->n;
    r->hub_n = ctui_wm_hub_prepare(sv->hub, &r->pfds[r->n], ROUND_LEFT(r));
    r->n += r->hub_n;
  }
  if (sv->icons_on) {
    r->icons_at = r->n;
    r->icons_n =
        ctui_wm_icons_prepare(&sv->icons, &r->pfds[r->n], ROUND_LEFT(r));
    r->n += r->icons_n;
  }
  if (sv->clip_on) {
    r->wlclip_at = r->n;
    r->wlclip_n =
        ctui_wm_wlclip_prepare(&sv->wlclip, &r->pfds[r->n], ROUND_LEFT(r));
    r->n += r->wlclip_n;
  }
  if (sv->pkagent_on) {
    r->pkagent_at = r->n;
    r->pkagent_n =
        ctui_wm_pkagent_prepare(&sv->pkagent, &r->pfds[r->n], ROUND_LEFT(r));
    r->n += r->pkagent_n;
  }
  if (ctui_wm_outputs_watch_prepare(sv->outputs, &r->pfds[r->n])) {
    r->outputs_at = r->n++;
  }
  if (sv->windows_on && ctui_wm_windows_prepare(&sv->windows, &r->pfds[r->n])) {
    r->windows_at = r->n++;
  }
  if (sv->idle_on && ctui_wm_idle_prepare(&sv->idle, &r->pfds[r->n])) {
    r->idle_at = r->n++;
  }
  if (sv->battery_on &&
      ctui_wm_brightness_prepare(&sv->battery.brightness, &r->pfds[r->n])) {
    r->brightness_at = r->n++;
  }
  for (int i = 0; i < CTUI_WM_SUPER_PSVC; i++) {
    r->psvc_at[i] = -1;
    if (sv->psvc[i] && sv->psvc[i]->prepare &&
        sv->psvc[i]->prepare(sv->psvc[i], &r->pfds[r->n])) {
      r->psvc_at[i] = r->n++;
    }
  }
  if (ctui_wm_super_nodes_prepare(sv, &r->pfds[r->n])) {
    r->nodes_at = r->n++;
  }
  if (sv->vpn_on) {
    r->vpn_at = r->n;
    r->vpn_n = ctui_wm_vpn_prepare(&sv->vpn, &r->pfds[r->n], ROUND_LEFT(r));
    r->n += r->vpn_n;
  }
  /* last: volume takes the rest */
  if (sv->volume_on) {
    r->volume_at = r->n;
    r->volume_n =
        ctui_wm_volume_prepare(&sv->volume, &r->pfds[r->n], ROUND_LEFT(r));
    r->n += r->volume_n;
  }
}

/* one signal off the signalfd (one per wakeup keeps the respawn check in
 * the zones' tick honest; the fd stays readable if more are queued).
 * Returns 1 if this round's pollfds are stale: the services stopped or
 * were retuned on the way (a reload, a re-exec that didn't happen) */
static int loop_signal(SUPER *sv, LOOP *lp) {
  struct signalfd_siginfo si;
  if (read(lp->sfd, &si, sizeof si) != sizeof si) {
    return 0;
  }
  if (si.ssi_signo == SIGCHLD) {
    ctui_wm_super_reap(sv);
  } else if (si.ssi_signo == SIGUSR2 ||
             (si.ssi_signo == SIGHUP && ctui_wm_super_binary_changed(sv))) {
    /* a new build (or asked to): re-exec, zones kept. Also re-reads the
     * config, like a reload. Still here: it didn't happen */
    return reexec(sv);
  } else if (si.ssi_signo == SIGHUP) {
    ctui_wm_super_layout_forget(sv);
    ctui_wm_super_reload(sv);
    apply_all(sv);
    ctui_wm_super_wm_reload(sv);
    return 1;
  } else {
    ctui_logf(E_INF, "[CTUI_WM:SUPER] - signal %u, shutting down\n",
              si.ssi_signo);
    lp->running = 0;
  }
  return 0;
}

/* what poll found ready, to each source; nothing here reloads, so the
 * round's pollfds hold throughout */
static void loop_dispatch(SUPER *sv, const LOOP *lp, ROUND *r) {
  ctui_wm_super_stall_phase("zones");
  if (lp->running) {
    ctui_wm_super_zones_dispatch(sv, &r->pfds[r->zones_at], r->zones_n);
  }
  /* before the bus: a call there may end an authentication (its fd is
   * then closed; the stale pollfd matches no connection) */
  ctui_wm_super_stall_phase("pkagent");
  if (r->pkagent_at >= 0 && sv->pkagent_on) {
    ctui_wm_pkagent_dispatch(&sv->pkagent, &r->pfds[r->pkagent_at],
                             r->pkagent_n);
  }
  ctui_wm_super_stall_phase("bus");
  if (r->bus_at >= 0) {
    ctui_wm_bus_dispatch(sv->bus);
  }
  ctui_wm_super_stall_phase("system bus");
  if (r->sysbus_at >= 0) {
    ctui_wm_bus_dispatch(sv->sysbus);
  }
  ctui_wm_super_stall_phase("hub");
  if (r->hub_at >= 0) {
    ctui_wm_hub_dispatch(sv->hub, &r->pfds[r->hub_at], r->hub_n);
  }
  ctui_wm_super_stall_phase("icons");
  if (r->icons_at >= 0) {
    ctui_wm_icons_dispatch(&sv->icons, &r->pfds[r->icons_at], r->icons_n);
  }
  ctui_wm_super_stall_phase("windows");
  if (r->windows_at >= 0 && sv->windows_on) {
    ctui_wm_windows_dispatch(&sv->windows, &r->pfds[r->windows_at]);
  }
  ctui_wm_super_stall_phase("idle");
  if (r->idle_at >= 0 && sv->idle_on) {
    ctui_wm_idle_dispatch(&sv->idle, &r->pfds[r->idle_at]);
  }
  ctui_wm_super_stall_phase("brightness");
  if (r->brightness_at >= 0 && sv->battery_on) {
    ctui_wm_brightness_dispatch(&sv->battery.brightness,
                                &r->pfds[r->brightness_at],
                                ctui_wm_super_now_ms());
  }
  ctui_wm_super_stall_phase("plugin services");
  for (int i = 0; i < CTUI_WM_SUPER_PSVC; i++) {
    if (r->psvc_at[i] >= 0 && sv->psvc[i] && sv->psvc[i]->dispatch) {
      sv->psvc[i]->dispatch(sv->psvc[i], &r->pfds[r->psvc_at[i]],
                            ctui_wm_super_now_ms());
    }
  }
  long now = ctui_wm_super_now_ms();
  ctui_wm_super_stall_phase("clipboard");
  if (r->wlclip_at >= 0 && sv->clip_on) {
    ctui_wm_wlclip_dispatch(&sv->wlclip, &r->pfds[r->wlclip_at], r->wlclip_n,
                            now);
  }
  ctui_wm_super_stall_phase("volume");
  if (r->volume_at >= 0 && sv->volume_on) {
    ctui_wm_volume_dispatch(&sv->volume, &r->pfds[r->volume_at], r->volume_n,
                            now);
  }
  ctui_wm_super_stall_phase("vpn");
  if (r->vpn_at >= 0 && sv->vpn_on) {
    ctui_wm_vpn_dispatch(&sv->vpn, &r->pfds[r->vpn_at], r->vpn_n, now);
  }
  /* last: a write through the files runs the services' commands */
  ctui_wm_super_stall_phase("nodes");
  if (r->nodes_at >= 0) {
    ctui_wm_super_nodes_dispatch(sv, &r->pfds[r->nodes_at]);
  }
}

/* the outputs watch, once dispatched: a change settles for a second, then
 * reloads (or tears down / restores); the layout editor's edit reloads
 * too. Both after every dispatch: a reload makes the round's pollfds stale */
static void loop_outputs(SUPER *sv, LOOP *lp, const ROUND *r) {
  long now = ctui_wm_super_now_ms();
  int outputs =
      r->outputs_at >= 0
          ? ctui_wm_outputs_watch_dispatch(sv->outputs, &r->pfds[r->outputs_at])
          : 0;
  if (outputs > 0) {
    /* a monitor plugged in or out, or resized: the compositor sends that
     * in bursts, so wait for it to settle */
    sv->outputs_reload_at = now + 1000;
  } else if (outputs < 0) {
    /* no zone can draw or come back without it: stop, as a failure, so
     * systemd starts us again (a few times) should it return */
    ctui_log(E_ERR, "[CTUI_WM:SUPER] - the compositor is gone, stopping\n");
    lp->running = 0;
    lp->failed = 1;
  }
  if (lp->running && sv->outputs_reload_at && now >= sv->outputs_reload_at) {
    sv->outputs_reload_at = 0;
    CTUI_WM_OUTPUT any[1];
    if (ctui_wm_outputs_watch_list(sv->outputs, any, 1) == 0) {
      /* all gone at once: the VT switched away (river takes every output
       * back, closing every surface) or all monitors off -- not an
       * unplug. Nothing can draw now; their return restores */
      if (!sv->torn_down) {
        ctui_wm_super_teardown(sv, "no outputs at all (VT switch?)");
      }
    } else if (sv->torn_down) {
      ctui_wm_super_restore(sv);
    } else {
      ctui_logf(E_INF, "[CTUI_WM:SUPER] - the outputs changed: reloading\n");
      /* a monitor plugged in gets its "outputs" settings first */
      ctui_wm_super_outputs_apply(sv, 1);
      ctui_wm_super_reload(sv);
    }
  }
  if (lp->running && sv->layout_pending) {
    /* the layout editor's edit (or its revert): a reload from its text,
     * the services retuned to the new config like after a SIGHUP */
    sv->layout_pending = 0;
    ctui_wm_super_reload(sv);
    apply_all(sv);
  }
}

/* every service's timers, and the popups due to be (re)launched */
static void loop_tick(SUPER *sv, const LOOP *lp) {
  long now = ctui_wm_super_now_ms();
  if (sv->clip_on) {
    ctui_wm_wlclip_tick(&sv->wlclip, now);
    if (sv->clip_save_at && now >= sv->clip_save_at) {
      ctui_wm_super_clip_save_now(sv);
    }
    if (sv->clip_pop.wanted) {
      const CTUI_WM_CLIPBOARD_CFG *cc = &sv->cfg->clipboard;
      ctui_wm_super_kbd_popup_launch(sv, &sv->clip_pop, "clip-popup",
                                     cc->screen, cc->width, cc->lines);
    }
  }
  if (sv->volume_on) {
    ctui_wm_volume_tick(&sv->volume, now);
  }
  if (sv->vpn_on) {
    ctui_wm_vpn_tick(&sv->vpn, now);
  }
  if (sv->notify_on) {
    ctui_wm_notify_tick(&sv->notify, now);
    ctui_wm_super_popup_check(sv);
  }
  if (sv->osd_on) {
    ctui_wm_osd_tick(&sv->osd, now);
    ctui_wm_super_osd_check(sv);
  }
  ctui_wm_super_menu_check(sv);
  if (sv->launch_pop.wanted) {
    const CTUI_WM_LAUNCHER_CFG *lc = &sv->cfg->launcher;
    ctui_wm_super_kbd_popup_launch(sv, &sv->launch_pop, "launcher-popup",
                                   lc->screen, lc->width, lc->lines);
  }
  if (sv->place_count) {
    ctui_wm_super_place_check(sv);
  }
  ctui_wm_super_agents_tick(sv, now);
  ctui_wm_super_files_tick(sv, now);
  ctui_wm_super_remote_tick(sv, now);
  ctui_wm_super_nodes_tick(sv, now);
  if (ctui_wm_super_network_due(sv, now) == 0) {
    ctui_wm_super_network_send(sv, -1);
  }
  if (sv->bluetooth_on) {
    ctui_wm_bluetooth_tick(&sv->bluetooth, now);
  }
  if (sv->battery_on) {
    ctui_wm_battery_tick(&sv->battery, now);
  }
  for (int i = 0; i < CTUI_WM_SUPER_PSVC; i++) {
    if (sv->psvc[i] && sv->psvc[i]->tick) {
      sv->psvc[i]->tick(sv->psvc[i], now);
    }
  }
  if (sv->idle_on) {
    ctui_wm_idle_tick(&sv->idle, now);
  }
  if (sv->windows_on) {
    ctui_wm_windows_tick(&sv->windows, now);
    if (ctui_wm_super_windows_due(sv, now) == 0) {
      ctui_wm_super_windows_send(sv, -1);
    }
  }
  if (lp->running) {
    ctui_wm_super_wm_tick(sv, ctui_wm_super_now_ms());
    ctui_wm_super_switcher_tick(sv, ctui_wm_super_now_ms());
    ctui_wm_super_zones_tick(sv, ctui_wm_super_now_ms());
  }
}

/* one round of the main loop: the watchdog's ping, a poll until the next
 * timer, then a signal, what's ready, the outputs and the timers */
static void loop_round(SUPER *sv, LOOP *lp) {
  long now = ctui_wm_super_now_ms();
  if (lp->watchdog_ms && now >= lp->watchdog_at) {
    notify_systemd(sv, "WATCHDOG=1");
    lp->watchdog_at = now + lp->watchdog_ms;
  }
  ctui_wm_super_stall_beat();
  long timeout = loop_timeout(sv, lp, now);
  ROUND r;
  ctui_wm_super_stall_phase("prepare");
  loop_prepare(sv, lp, &r, &timeout);
  ctui_wm_super_stall_phase("poll");
  int ready = poll(r.pfds, (nfds_t)r.n, (int)timeout);
  /* a long poll is the loop at rest, not a stall */
  ctui_wm_super_stall_beat();
  ctui_wm_super_stall_phase("signal");
  if (ready > 0 && r.pfds[0].revents && loop_signal(sv, lp)) {
    return;
  }
  loop_dispatch(sv, lp, &r);
  ctui_wm_super_stall_phase("outputs");
  loop_outputs(sv, lp, &r);
  ctui_wm_super_stall_phase("tick");
  loop_tick(sv, lp);
}

/* everything up to the main loop: the dirs, the log, the config, the hub,
 * the services, then the zones (started, or adopted from a handoff).
 * Returns 0, or 1 having said why on stderr */
static int loop_start(SUPER *sv, LOOP *lp, const sigset_t *mask,
                      int handoff_fd) {
  /* before anything is started, so nothing inherits them */
  lp->watchdog_ms = watchdog_take(sv);
  ctui_wm_super_init_dirs(sv);
  char err[512];
  if (ctui_wm_runtime_dir_trusted(err, sizeof err) != 0) {
    fprintf(stderr, "ctui-wm: %s\n", err);
    return 1;
  }
  ctui_wm_super_write_watcher(sv);
  if (chdir(sv->state_dir) != 0) {
    fprintf(stderr, "ctui-wm: can't enter %s\n", sv->state_dir);
    return 1;
  }
  ctui_log_init(sv->verbosity);
  if (lp->watchdog_ms) {
    ctui_wm_super_stall_start(15000);
  }

  sv->cfg = ctui_wm_config_load(sv->config_path, err, sizeof err);
  if (!sv->cfg) {
    fprintf(stderr, "ctui-wm: %s\n", err);
    ctui_logf(E_ERR, "[CTUI_WM:SUPER] - %s\n", err);
    ctui_log_shutdown();
    return 1;
  }

  sv->hub = ctui_wm_hub_open(ctui_wm_hub_socket(), ctui_wm_super_on_hub, sv);
  CTUI_JSON *handoff = handoff_fd >= 0 ? handoff_read(handoff_fd) : NULL;
  /* the window manager the old image ran is ours still (same pid) */
  sv->wm_pid = (pid_t)ctui_json_int(ctui_json_get(handoff, "wm"), 0);
  apply_all(sv);
  ctui_wm_super_kitty_warn(sv, sv->cfg);

  lp->sfd = signalfd(-1, mask, SFD_CLOEXEC);

  int zones = handoff ? ctui_wm_super_adopt_all(sv, handoff)
                      : ctui_wm_super_start_all(sv);
  if (zones == 0) {
    fprintf(stderr, "ctui-wm: no zones to run on the connected outputs\n");
  }
  /* a fresh start (a login): the terminal zone has the keyboard, the way a
   * click on it would give it; an upgrade leaves the focus where it is.
   * Once the other zones are up: river hands the keyboard to each
   * on-demand surface that maps */
  const CHILD *term = handoff ? NULL : ctui_wm_super_terminal_zone(sv);
  if (term) {
    char name[130];
    snprintf(name, sizeof name, "%s/%s", term->screen, term->zone);
    ctui_wm_super_zone_focus_later(sv, name, 1500);
  }
  if (handoff) {
    ctui_json_free(handoff);
    ctui_wm_super_upgrade_zones(sv);
    ctui_wm_super_wm_upgrade(sv);
  }
  return 0;
}

/* the main loop's end: everything stopped, the zones too */
static void loop_stop(SUPER *sv, LOOP *lp) {
  services_stop(sv);
  ctui_wm_super_wm_stop(sv);
  ctui_wm_super_switcher_free(sv);
  ctui_wm_super_stop_all(sv);
  ctui_wm_config_free(sv->cfg);
  close(lp->sfd);
  ctui_log_shutdown();
}

int ctui_wm_super_run(const char *config_path, int verbosity, int handoff_fd) {
  /* a second supervisor would take over the sockets and state files the
   * live one's zones use, and remove them on its way out */
  if (handoff_fd < 0 && ctui_wm_hub_alive(ctui_wm_hub_socket())) {
    fprintf(stderr,
            "ctui-wm: a supervisor is already running (%s answers); "
            "`systemctl --user reload ctui-wm` reloads it\n",
            ctui_wm_hub_socket());
    return 1;
  }
  /* blocked from the start: startup (the WM spawn, its 3 s wait) is long
   * enough for a reload or a stop to arrive, and the default action is a
   * clean exit that systemd doesn't restart. The signalfd picks up what
   * came meanwhile (a re-exec'd image inherits mask and pending) */
  sigset_t mask;
  sigemptyset(&mask);
  sigaddset(&mask, SIGCHLD);
  sigaddset(&mask, SIGHUP);
  sigaddset(&mask, SIGUSR2);
  sigaddset(&mask, SIGTERM);
  sigaddset(&mask, SIGINT);
  sigprocmask(SIG_BLOCK, &mask, NULL);
  SUPER sv = {
      .config_path = config_path,
      .verbosity = verbosity,
      .clip_pop = {.role = "clippopup", .close_msg = "{\"clipboard_close\":1}"},
      .launch_pop = {.role = "launcher", .close_msg = "{\"launcher_close\":1}"},
      .prompt_pop = {.role = "prompt", .close_msg = "{\"prompt\":null}"},
      .launch_icon_client = -1,
      .wm_panes_sent = -1};
  LOOP lp = {.sfd = -1, .running = 1};
  if (loop_start(&sv, &lp, &mask, handoff_fd) != 0) {
    return 1;
  }
  while (lp.running) {
    loop_round(&sv, &lp);
  }
  ctui_wm_super_stall_stop(); /* the teardown takes its time */
  loop_stop(&sv, &lp);
  return lp.failed ? 1 : 0;
}

int ctui_wm_super_check(const char *config_path) {
  char err[512];
  CTUI_WM_CONFIG *cfg = ctui_wm_config_load(config_path, err, sizeof err);
  if (!cfg) {
    fprintf(stderr, "ctui-wm: %s\n", err);
    return 1;
  }
  SUPER sv = {.config_path = config_path};
  ctui_wm_super_init_dirs(&sv);
  CHILD *children;
  HOST *hosts;
  int n = ctui_wm_super_plan_children(&sv, cfg, &children);
  int nh = ctui_wm_super_plan_hosts(&sv, children, n, &hosts);
  sv.hosts = hosts; /* the zones' command lines name theirs */
  sv.host_count = nh;
  int bad = 0;
  CTUI_LOOK look;
  if (ctui_look_parse(cfg->look, &look, err, sizeof err) < 0) {
    fprintf(stderr, "ctui-wm: %s\n", err);
    bad++;
  }
  CTUI_WM_MENU_NODE start_root = {0};
  CTUI_WM_START start;
  if (ctui_wm_super_start_build(cfg->start, NULL, NULL, 0, 1, &start_root,
                                &start, err, sizeof err) != 0) {
    fprintf(stderr, "ctui-wm: %s\n", err);
    bad++;
  }
  ctui_wm_super_start_free(&start);
  ctui_wm_menu_node_clear(&start_root);
  for (int i = 0; i < n; i++) {
    if (ctui_wm_zone_check(cfg, children[i].screen, children[i].zone, err,
                           sizeof err) != 0) {
      fprintf(stderr, "ctui-wm: %s/%s: %s\n", children[i].screen,
              children[i].zone, err);
      bad++;
    }
    ARGV a;
    ctui_wm_super_build_argv(&sv, &children[i], &a);
    if (a.overflow) {
      fprintf(stderr,
              "ctui-wm: %s/%s: too many or too long \"keys\"/\"kitty\" "
              "options (at most %d arguments, %zu bytes)\n",
              children[i].screen, children[i].zone, CTUI_WM_MAX_ARGS - 1,
              sizeof a.arena);
      bad++;
    }
  }
  CTUI_BUF report = {0};
  int refused = ctui_wm_super_kitty_check(cfg, &report);
  for (const char *l = report.s; refused > 0 && l && *l;) {
    const char *nl = strchr(l, '\n');
    fprintf(stderr, "ctui-wm: %.*s\n", (int)(nl - l), l);
    l = nl + 1;
  }
  if (refused < 0) {
    fprintf(stderr, "ctui-wm: note: kitty couldn't be asked about the "
                    "\"kitty\" options, not checked\n");
  }
  bad += refused > 0 ? refused : 0;
  free(report.s);
  for (int i = 0; i < nh; i++) {
    ARGV a;
    ctui_wm_super_build_host_argv(&sv, &hosts[i], &a);
    if (a.overflow) {
      fprintf(stderr,
              "ctui-wm: shared kitty %d: too many or too long "
              "\"kitty\" options\n",
              i + 1);
      bad++;
    }
  }
  printf("config %s: %s\n", bad ? "has errors" : "OK", config_path);
  for (int i = 0; i < n; i++) {
    CHILD *c = &children[i];
    printf("\n%s/%s: %dx%d @ %d,%d, layer %s, type %s%s\n", c->screen, c->zone,
           c->rect.w, c->rect.h, c->rect.x, c->rect.y, c->cfg->layer,
           c->cfg->type, c->cfg->reserve ? ", reserves space" : "");
    ARGV a;
    ctui_wm_super_build_argv(&sv, c, &a);
    if (c->host >= 0 && hosts[c->host].ctui) {
      printf("  on ctui-host (%d): %s, its link fd 3\n  ", c->host + 1,
             hosts[c->host].sock);
    } else if (c->host >= 0) {
      printf("  in shared kitty %d: kitten @ --to=unix:%s\n  ", c->host + 1,
             hosts[c->host].sock);
    }
    printf(" ");
    for (int k = 0; k < a.argc; k++) {
      printf(" %s", a.argv[k]);
    }
    printf("\n");
  }
  for (int i = 0; i < nh; i++) {
    printf(hosts[i].ctui ? "\nctui-host (%d):\n " : "\nshared kitty %d:\n ",
           i + 1);
    ARGV a;
    ctui_wm_super_build_host_argv(&sv, &hosts[i], &a);
    for (int k = 0; k < a.argc; k++) {
      printf(" %s", a.argv[k]);
    }
    printf("\n");
  }
  free(hosts);
  free(children);
  ctui_wm_config_free(cfg);
  return bad ? 1 : 0;
}
