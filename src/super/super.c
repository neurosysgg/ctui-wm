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
static long watchdog_take(SUPER *super) {
  const struct {
    const char *name;
    char *dst;
    size_t cap;
  } VARS[] = {
      {"NOTIFY_SOCKET", super->watchdog.socket, sizeof super->watchdog.socket},
      {"WATCHDOG_USEC", super->watchdog.usec, sizeof super->watchdog.usec},
      {"WATCHDOG_PID", super->watchdog.pid, sizeof super->watchdog.pid}};
  for (size_t i = 0; i < sizeof VARS / sizeof *VARS; i++) {
    const char *value = getenv(VARS[i].name);
    if (value && strlen(value) < VARS[i].cap) {
      strcpy(VARS[i].dst, value);
    }

    unsetenv(VARS[i].name);
  }

  if (!super->watchdog.socket[0] || !super->watchdog.usec[0] ||
      (super->watchdog.pid[0] && atol(super->watchdog.pid) != (long)getpid())) {
    return 0;
  }

  return atol(super->watchdog.usec) / 1000 / 2;
}

/* for the re-exec: the same pid, so the new image pings on */
static void watchdog_give_back(const SUPER *super, int back) {
  const char *names[] = {"NOTIFY_SOCKET", "WATCHDOG_USEC", "WATCHDOG_PID"};
  const char *vals[] = {super->watchdog.socket, super->watchdog.usec,
                        super->watchdog.pid};

  for (int i = 0; i < 3; i++) {
    if (back && vals[i][0]) {
      setenv(names[i], vals[i], 1);
    }

    else {
      unsetenv(names[i]);
    }
  }
}

static void notify_systemd(const SUPER *super, const char *msg) {
  const char *path = super->watchdog.socket;
  struct sockaddr_un addr = {.sun_family = AF_UNIX};
  size_t len = strlen(path);

  if (!len || len >= sizeof addr.sun_path ||
      (path[0] != '/' && path[0] != '@')) {
    return;
  }

  memcpy(addr.sun_path, path, len);
  if (addr.sun_path[0] == '@') {
    addr.sun_path[0] = '\0'; /* abstract */
  }

  int fd = socket(AF_UNIX, SOCK_DGRAM | SOCK_CLOEXEC, 0);
  if (fd >= 0) {
    sendto(fd, msg, strlen(msg), MSG_NOSIGNAL, (struct sockaddr *)&addr,
           (socklen_t)(offsetof(struct sockaddr_un, sun_path) + len));
    close(fd);
  }
}

/* {"cmd":"restore"} (`ctui-wm restore`): everything from scratch, the
 * hard way out of zones a reload would keep as they are */
static void restore_command(SUPER *super, int client, const CTUI_JSON *msg) {
  (void)client;
  (void)msg;
  ctui_wm_super_teardown(super, "`ctui-wm restore`");
  ctui_wm_super_restore(super);
}

/* {"cmd":"reload"} (ctui-settings, having saved the config): what a
 * SIGHUP does, from the main loop's signal read like one */
static void reload_command(SUPER *super, int client, const CTUI_JSON *msg) {
  (void)super;
  (void)client;
  (void)msg;
  ctui_logf(E_INF, "[CTUI_WM:SUPER] - reload asked over the hub\n");
  kill(getpid(), SIGHUP);
}

/* {"cmd": ...} from a zone or a popup, to the service it's for */
static const struct {
  const char *cmd;
  void (*run)(SUPER *super, int client, const CTUI_JSON *msg);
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
  SUPER *super = userdata;
  const char *role = ctui_wm_hub_role(hub, client);

  if (strcmp(role, "wm") == 0) {
    ctui_wm_super_wm_hub(super, client, msg);
    if (!msg || !ctui_json_get(msg, "cmd")) {
      return;
    }
  }

  if (!msg) {
    if (strcmp(role, "popup") == 0) {
      /* it exits once nothing's popped up; if something popped up in the
       * meantime, it needs a successor right away */
      super->popup_not_before = 0;
    }

    else if (strcmp(role, "osd") == 0) {
      super->osd_not_before = 0;
    }

    else if (strcmp(role, "clippopup") == 0) {
      super->clip_pop.launched_at = 0;
    }

    else if (strcmp(role, "launcher") == 0) {
      super->launch_pop.launched_at = 0;
      ctui_wm_super_launcher_icons_clear(super);
    }

    else if (strcmp(role, "prompt") == 0) {
      ctui_wm_super_prompt_gone(super);
    }

    else if (strcmp(role, "switcher") == 0) {
      ctui_wm_super_switcher_gone(super);
    }

    else if (strncmp(role, "chooser:", 8) == 0) {
      ctui_wm_super_chooser_gone(super, role);
    }

    else if (strcmp(role, "menu") == 0 && super->menu.open &&
             super->menu_gen[client] == super->menu.gen) {
      /* the popup showing this menu went away without closing it */
      ctui_wm_menu_close(&super->menu);
    }

    return;
  }

  if (ctui_json_get(msg, "hello")) {
    if (strncmp(role, "chooser:", 8) == 0) {
      ctui_wm_super_chooser_hello(super, role);
    }

    if (strncmp(role, "layout:", 7) == 0) {
      ctui_wm_super_layout_hello(super, client, role + 7);
    }

    else if (strncmp(role, "backdrop:", 9) == 0) {
      ctui_wm_super_layout_hello(super, client, role + 9);
    }

    if (strcmp(role, "popup") == 0) {
      super->popup_not_before = 0;
    }

    if (strcmp(role, "osd") == 0) {
      super->osd_not_before = 0;
      ctui_wm_super_osd_send(super, client);
    }

    if (strcmp(role, "popup") == 0 || strcmp(role, "notifications") == 0) {
      ctui_wm_super_notify_send(super, client);
    }

    else if (strcmp(role, "tray") == 0) {
      ctui_wm_super_tray_send(super, client);
    }

    else if (strcmp(role, "windows") == 0) {
      ctui_wm_super_windows_send(super, client);
    }

    else if (strcmp(role, "media") == 0) {
      ctui_wm_super_media_send(super, client);
    }

    else if (strcmp(role, "volume") == 0) {
      ctui_wm_super_volume_send(super, client);
    }

    else if (strcmp(role, "network") == 0) {
      ctui_wm_super_network_send(super, client);
    }

    else if (strcmp(role, "vpn") == 0) {
      ctui_wm_super_vpn_send(super, client);
    }

    else if (strcmp(role, "battery") == 0) {
      ctui_wm_super_battery_send(super, client);
    }

    else if (strcmp(role, "bluetooth") == 0) {
      ctui_wm_super_bluetooth_send(super, client);
    }

    else if (strcmp(role, "devices") == 0) {
      ctui_wm_super_devices_send(super, client);
    }

    else if (strcmp(role, "clipboard") == 0 || strcmp(role, "clippopup") == 0) {
      ctui_wm_super_clip_send(super, client);
      if (strcmp(role, "clippopup") == 0) {
        ctui_wm_super_kbd_popup_hello(super, &super->clip_pop, client);
      }
    }

    else if (strcmp(role, "launcher") == 0) {
      ctui_wm_super_launcher_send(super, client);
      ctui_wm_super_kbd_popup_hello(super, &super->launch_pop, client);
    }

    else if (strcmp(role, "prompt") == 0) {
      ctui_wm_super_prompt_hello(super, client);
    }

    else if (strcmp(role, "switcher") == 0) {
      ctui_wm_super_switcher_hello(super, client);
    }

    else if (strcmp(role, "start") == 0) {
      ctui_wm_super_start_state(super, client);
    }

    else if (strcmp(role, "menu") == 0) {
      super->menu_gen[client] = super->menu.gen;
      super->menu_not_before = 0;
      ctui_wm_super_menu_send(super, client);
    }

    return;
  }

  const char *cmd = ctui_json_str(ctui_json_get(msg, "cmd"), "");
  for (size_t i = 0; i < sizeof COMMANDS / sizeof *COMMANDS; i++) {
    if (strcmp(cmd, COMMANDS[i].cmd) == 0) {
      COMMANDS[i].run(super, client, msg);
      return;
    }
  }

  ctui_logf(E_WRN, "[CTUI_WM:SUPER] - unknown hub command \"%s\"\n", cmd);
}

/* starts/stops/retunes every service to match the config */
static void apply_all(SUPER *super) {
  ctui_wm_super_icons_apply(super); /* before anything hands out an icon */
  ctui_wm_super_notify_apply(super);
  ctui_wm_super_tray_apply(super);
  ctui_wm_super_osd_apply(super);
  ctui_wm_super_windows_apply(super);
  ctui_wm_super_media_apply(super);
  ctui_wm_super_volume_apply(super);
  ctui_wm_super_network_apply(super);
  ctui_wm_super_vpn_apply(super);
  ctui_wm_super_battery_apply(super);
  ctui_wm_super_psvc_apply(super);
  ctui_wm_super_idle_apply(super);
  ctui_wm_super_bluetooth_apply(super);
  ctui_wm_super_devices_apply(super);
  ctui_wm_super_files_apply(super);
  ctui_wm_super_clip_apply(super);
  ctui_wm_super_launcher_apply(super);
  ctui_wm_super_agents_apply(super);
  ctui_wm_super_plasma_apply(super);
  ctui_wm_super_remote_apply(super);
  ctui_wm_super_nodes_apply(super); /* after the services: their state */
  ctui_wm_super_outputs_apply(super, 0);

  if (!super->outputs) {
    super->outputs = ctui_wm_outputs_watch_open();
  }
}

/* stops every service and the hub, leaving the zones running: at exit,
 * and before a re-exec */
static void services_stop(SUPER *super) {
  if (super->notify_on) {
    ctui_wm_notify_free(&super->notify);
    super->notify_on = 0;
  }

  ctui_wm_menu_free(&super->menu);
  memset(&super->menu, 0, sizeof super->menu);

  if (super->tray_on) {
    ctui_wm_tray_free(&super->tray);
    super->tray_on = 0;
  }

  if (super->plasma_on) {
    ctui_wm_plasma_free(&super->plasma);
    super->plasma_on = 0;
  }

  if (super->osd_on) {
    ctui_wm_osd_free(&super->osd);
    super->osd_on = 0;
  }

  if (super->windows_on) {
    ctui_wm_windows_free(&super->windows);
    super->windows_on = 0;
  }

  if (super->media_on) {
    ctui_wm_media_free(&super->media);
    super->media_on = 0;
  }

  if (super->volume_on) {
    ctui_wm_volume_free(&super->volume);
    super->volume_on = 0;
  }

  if (super->network_on) {
    ctui_wm_network_free(&super->network);
    super->network_on = 0;
  }

  if (super->vpn_on) {
    ctui_wm_vpn_free(&super->vpn);
    super->vpn_on = 0;
    free(super->wg_sent);
    super->wg_sent = NULL;
  }

  ctui_wm_super_psvc_stop(super);
  ctui_wm_super_remote_stop(super);
  ctui_wm_super_nodes_stop(super);

  if (super->battery_on) {
    ctui_wm_battery_free(&super->battery);
    super->battery_on = 0;
  }

  if (super->idle_on) {
    ctui_wm_idle_close(&super->idle);
    super->idle_on = 0;
    free(super->idle_settings);
    super->idle_settings = NULL;
  }

  if (super->bluetooth_on) {
    ctui_wm_bluetooth_free(&super->bluetooth);
    super->bluetooth_on = 0;
  }

  ctui_wm_super_files_stop(super);
  if (super->devices_on) {
    ctui_wm_devices_free(&super->devices);
    super->devices_on = 0;
  }

  ctui_wm_super_dev_notes_clear(super);
  ctui_wm_super_launcher_icons_clear(super);

  if (super->icons_on) {
    ctui_wm_icons_free(&super->icons);
    super->icons_on = 0;
  }

  if (super->clip_on) {
    ctui_wm_super_clip_save_now(super);
    ctui_wm_wlclip_close(&super->wlclip);
    ctui_wm_clipboard_free(&super->clip);
    super->clip_on = 0;
  }

  if (super->launcher_on) {
    ctui_wm_launcher_free(&super->launcher);
    super->launcher_on = 0;
  }

  for (int i = 0; i < super->place_count; i++) {
    free(super->places[i].app);
  }

  super->place_count = 0;
  ctui_wm_super_agents_stop(super);

  if (super->bus) {
    ctui_wm_bus_close(super->bus);
    super->bus = NULL;
  }

  if (super->sysbus) {
    ctui_wm_bus_close(super->sysbus);
    super->sysbus = NULL;
  }

  ctui_wm_hub_close(super->hub);
  super->hub = NULL;
  ctui_wm_outputs_watch_close(super->outputs);
  super->outputs = NULL;
}

/* whether the binary at self_exe accepts the config (`ctui-wm check`, its
 * report on stderr): a re-exec into one that doesn't would take every
 * zone down with it */
static int binary_ok(const SUPER *super) {
  char config[4096 + 16];
  snprintf(config, sizeof config, "--config=%s", super->config_path);
  CTUI_WM_SPAWN spawn = {
      .argv = (const char *[]){super->self_exe, "check", config, NULL},
      .in = CTUI_WM_SPAWN_INHERIT,
      .err = CTUI_WM_SPAWN_INHERIT};
  CTUI_WM_PROC proc;

  return ctui_wm_spawn(&spawn, &proc) == 0 &&
         ctui_wm_spawn_wait(&proc, 10000) == 0;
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
static int reexec(SUPER *super) {
  if (!binary_ok(super)) {
    ctui_logf(E_ERR,
              "[CTUI_WM:SUPER] - re-exec: `%s check` failed, keeping the "
              "running binary\n",
              super->self_exe);
    return 0;
  }

  /* a zone halfway through getting the keyboard: the successor doesn't
   * know, and an exclusive zone would keep it */
  for (int i = 0; i < super->child_count; i++) {
    if (super->children[i].unflip_at_ms && super->children[i].pid) {
      ctui_wm_super_zone_unflip(super, &super->children[i]);
    }
  }

  CTUI_BUF buf = {0};
  ctui_wm_super_handoff_write(super, &buf);
  int keep[CTUI_WM_MAX_SHARED + 1];
  int nkeep = 0;
  int mfd = memfd_create("ctui-wm-handoff", 0);

  if (mfd < 0 || write(mfd, buf.s, buf.len) != (ssize_t)buf.len) {
    ctui_logf(E_ERR, "[CTUI_WM:SUPER] - re-exec: handoff failed: %s\n",
              strerror(errno));
    free(buf.s);

    if (mfd >= 0) {
      close(mfd);
    }

    return 0;
  }

  ctui_logf(E_INF, "[CTUI_WM:SUPER] - re-exec into %s @ tick %d\n",
            super->self_exe, ctui_tick_advance());
  free(buf.s);
  services_stop(super);
  keep[nkeep++] = mfd;
  ctui_wm_super_handoff_fds(super, keep, CTUI_WM_MAX_SHARED + 1, &nkeep);
  /* nothing else of ours may leak into the new image (helper pipes would
   * keep their children alive forever) */
  ctui_wm_close_range(3, ~0U, CLOSE_RANGE_CLOEXEC);

  for (int i = 0; i < nkeep; i++) {
    fcntl(keep[i], F_SETFD, 0);
  }

  char config[4096 + 16];
  char handoff[32];

  snprintf(config, sizeof config, "--config=%s", super->config_path);
  snprintf(handoff, sizeof handoff, "--handoff=%d", mfd);
  char *argv[] = {super->self_exe, config, handoff,
                  super->verbosity & E_INF ? "-v" : NULL, NULL};

  ctui_wm_super_stall_stop();
  ctui_log_shutdown();
  watchdog_give_back(super, 1);
  execv(super->self_exe, argv);
  watchdog_give_back(super, 0);

  ctui_log_init(super->verbosity);
  ctui_logf(E_ERR, "[CTUI_WM:SUPER] - re-exec: %s: %s\n", super->self_exe,
            strerror(errno));

  for (int i = 0; i < nkeep; i++) {
    fcntl(keep[i], F_SETFD, FD_CLOEXEC);
  }

  close(mfd);
  super->hub =
      ctui_wm_hub_open(ctui_wm_hub_socket(), ctui_wm_super_on_hub, super);
  apply_all(super);

  return 1;
}

/* the handoff an old binary left in fd (--handoff), NULL if unreadable */
static CTUI_JSON *handoff_read(int fd) {
  CTUI_BUF buf = {0};
  char chunk[4096];
  ssize_t got;

  lseek(fd, 0, SEEK_SET);
  while ((got = read(fd, chunk, sizeof chunk)) > 0) {
    ctui_buf_add(&buf, chunk, (size_t)got);
  }

  close(fd);
  char err[256];
  CTUI_JSON *h = buf.s ? ctui_json_parse(buf.s, err, sizeof err) : NULL;

  if (!h) {
    ctui_logf(E_ERR, "[CTUI_WM:SUPER] - unreadable handoff: %s\n",
              buf.s ? err : "empty");
  }

  free(buf.s);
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

#define ROUND_LEFT(round)                                                      \
  ((int)(sizeof(round)->pfds / sizeof *(round)->pfds) - (round)->n)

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
static long loop_timeout(SUPER *super, const LOOP *loop, long now) {
  long timeout = ctui_wm_super_zones_next_ms(super, now);
  sooner(&timeout, ctui_wm_super_wm_next_ms(super, now));
  sooner(&timeout, ctui_wm_super_remote_next_ms(super, now));
  sooner(&timeout, ctui_wm_super_nodes_next_ms(super, now));
  sooner(&timeout, ctui_wm_super_switcher_next_ms(super, now));

  if (super->notify_on) {
    sooner(&timeout, ctui_wm_notify_next_ms(&super->notify, now));
    /* a popup that's due but held back (launch in flight/failed) */
    if (ctui_wm_notify_popups(&super->notify) > 0 && super->hub &&
        ctui_wm_hub_count(super->hub, "popup") == 0) {
      sooner_at(&timeout, super->popup_not_before, now);
    }
  }

  if (super->osd_on && super->osd.visible) {
    sooner(&timeout, ctui_wm_osd_next_ms(&super->osd, now));
    if (ctui_wm_hub_count(super->hub, "osd") == 0) {
      sooner_at(&timeout, super->osd_not_before, now);
    }
  }

  /* a loaded menu whose popup is held back */
  if (super->menu.open && super->menu.loaded &&
      ctui_wm_hub_count(super->hub, "menu") == 0) {
    sooner_at(&timeout, super->menu_not_before, now);
  }

  if (super->windows_on) {
    sooner(&timeout, ctui_wm_windows_next_ms(&super->windows, now));
    sooner(&timeout, ctui_wm_super_windows_due(super, now));
  }

  if (super->volume_on) {
    sooner(&timeout, ctui_wm_volume_next_ms(&super->volume, now));
  }

  if (super->vpn_on) {
    sooner(&timeout, ctui_wm_vpn_next_ms(&super->vpn, now));
  }

  if (super->battery_on) {
    sooner(&timeout, ctui_wm_battery_next_ms(&super->battery, now));
  }

  for (int i = 0; i < CTUI_WM_SUPER_PSVC; i++) {
    if (super->psvc[i] && super->psvc[i]->next_ms) {
      sooner(&timeout, super->psvc[i]->next_ms(super->psvc[i], now));
    }
  }

  if (super->idle_on) {
    sooner(&timeout, ctui_wm_idle_next_ms(&super->idle, now));
  }

  if (super->bluetooth_on) {
    sooner(&timeout, ctui_wm_bluetooth_next_ms(&super->bluetooth, now));
  }

  if (super->clip_on) {
    sooner(&timeout, ctui_wm_wlclip_next_ms(&super->wlclip, now));
    if (super->clip_save_at) {
      sooner_at(&timeout, super->clip_save_at, now);
    }

    if (super->clip_pop.wanted) {
      timeout = 0;
    }
  }

  if (super->launch_pop.wanted) {
    timeout = 0;
  }

  sooner(&timeout, ctui_wm_super_agents_next_ms(super, now));
  /* a pending ctrl+Enter placement expiring */
  for (int i = 0; i < super->place_count; i++) {
    sooner_at(&timeout, super->places[i].until, now);
  }

  if (super->outputs_reload_at) {
    sooner_at(&timeout, super->outputs_reload_at, now);
  }

  if (loop->watchdog_ms) {
    sooner_at(&timeout, loop->watchdog_at, now);
  }

  sooner(&timeout, ctui_wm_super_network_due(super, now));
  return timeout;
}

/* every running source's pollfds into `round` (the signalfd first); the buses
 * may lower the timeout */
static void loop_prepare(SUPER *super, const LOOP *loop, ROUND *round,
                         long *timeout) {
  round->n = 0;
  round->pfds[round->n++] = (struct pollfd){.fd = loop->sfd, .events = POLLIN};
  round->zones_at = round->n;
  round->zones_n = ctui_wm_super_zones_prepare(super, &round->pfds[round->n],
                                               CTUI_WM_MAX_SHARED);
  round->n += round->zones_n;
  round->bus_at = round->sysbus_at = round->hub_at = round->icons_at =
      round->wlclip_at = -1;
  round->pkagent_at = round->outputs_at = round->windows_at = round->idle_at =
      -1;
  round->brightness_at = round->volume_at = round->vpn_at = round->nodes_at =
      -1;
  round->hub_n = round->icons_n = round->wlclip_n = round->pkagent_n =
      round->volume_n = 0;
  round->vpn_n = 0;

  if (super->bus) {
    round->bus_at = round->n;
    ctui_wm_bus_prepare(super->bus, &round->pfds[round->n++], timeout);
  }

  if (super->sysbus) {
    round->sysbus_at = round->n;
    ctui_wm_bus_prepare(super->sysbus, &round->pfds[round->n++], timeout);
  }

  if (super->hub) {
    round->hub_at = round->n;
    round->hub_n = ctui_wm_hub_prepare(super->hub, &round->pfds[round->n],
                                       ROUND_LEFT(round));
    round->n += round->hub_n;
  }

  if (super->icons_on) {
    round->icons_at = round->n;
    round->icons_n = ctui_wm_icons_prepare(
        &super->icons, &round->pfds[round->n], ROUND_LEFT(round));
    round->n += round->icons_n;
  }

  if (super->clip_on) {
    round->wlclip_at = round->n;
    round->wlclip_n = ctui_wm_wlclip_prepare(
        &super->wlclip, &round->pfds[round->n], ROUND_LEFT(round));
    round->n += round->wlclip_n;
  }

  if (super->pkagent_on) {
    round->pkagent_at = round->n;
    round->pkagent_n = ctui_wm_pkagent_prepare(
        &super->pkagent, &round->pfds[round->n], ROUND_LEFT(round));
    round->n += round->pkagent_n;
  }

  if (ctui_wm_outputs_watch_prepare(super->outputs, &round->pfds[round->n])) {
    round->outputs_at = round->n++;
  }

  if (super->windows_on &&
      ctui_wm_windows_prepare(&super->windows, &round->pfds[round->n])) {
    round->windows_at = round->n++;
  }

  if (super->idle_on &&
      ctui_wm_idle_prepare(&super->idle, &round->pfds[round->n])) {
    round->idle_at = round->n++;
  }

  if (super->battery_on &&
      ctui_wm_brightness_prepare(&super->battery.brightness,
                                 &round->pfds[round->n])) {
    round->brightness_at = round->n++;
  }

  for (int i = 0; i < CTUI_WM_SUPER_PSVC; i++) {
    round->psvc_at[i] = -1;
    if (super->psvc[i] && super->psvc[i]->prepare &&
        super->psvc[i]->prepare(super->psvc[i], &round->pfds[round->n])) {
      round->psvc_at[i] = round->n++;
    }
  }

  if (ctui_wm_super_nodes_prepare(super, &round->pfds[round->n])) {
    round->nodes_at = round->n++;
  }

  if (super->vpn_on) {
    round->vpn_at = round->n;
    round->vpn_n = ctui_wm_vpn_prepare(&super->vpn, &round->pfds[round->n],
                                       ROUND_LEFT(round));
    round->n += round->vpn_n;
  }

  /* last: volume takes the rest */
  if (super->volume_on) {
    round->volume_at = round->n;
    round->volume_n = ctui_wm_volume_prepare(
        &super->volume, &round->pfds[round->n], ROUND_LEFT(round));
    round->n += round->volume_n;
  }
}

/* one signal off the signalfd (one per wakeup keeps the respawn check in
 * the zones' tick honest; the fd stays readable if more are queued).
 * Returns 1 if this round's pollfds are stale: the services stopped or
 * were retuned on the way (a reload, a re-exec that didn't happen) */
static int loop_signal(SUPER *super, LOOP *loop) {
  struct signalfd_siginfo info;
  if (read(loop->sfd, &info, sizeof info) != sizeof info) {
    return 0;
  }

  if (info.ssi_signo == SIGCHLD) {
    ctui_wm_super_reap(super);
  }

  else if (info.ssi_signo == SIGUSR2 ||
           (info.ssi_signo == SIGHUP && ctui_wm_super_binary_changed(super))) {
    /* a new build (or asked to): re-exec, zones kept. Also re-reads the
     * config, like a reload. Still here: it didn't happen */
    return reexec(super);
  }

  else if (info.ssi_signo == SIGHUP) {
    ctui_wm_super_layout_forget(super);
    ctui_wm_super_reload(super);
    apply_all(super);
    ctui_wm_super_wm_reload(super);

    return 1;
  }

  else {
    ctui_logf(E_INF, "[CTUI_WM:SUPER] - signal %u, shutting down\n",
              info.ssi_signo);
    loop->running = 0;
  }

  return 0;
}

/* what poll found ready, to each source; nothing here reloads, so the
 * round's pollfds hold throughout */
static void loop_dispatch(SUPER *super, const LOOP *loop, ROUND *round) {
  ctui_wm_super_stall_phase("zones");
  if (loop->running) {
    ctui_wm_super_zones_dispatch(super, &round->pfds[round->zones_at],
                                 round->zones_n);
  }

  /* before the bus: a call there may end an authentication (its fd is
   * then closed; the stale pollfd matches no connection) */
  ctui_wm_super_stall_phase("pkagent");
  if (round->pkagent_at >= 0 && super->pkagent_on) {
    ctui_wm_pkagent_dispatch(&super->pkagent, &round->pfds[round->pkagent_at],
                             round->pkagent_n);
  }

  ctui_wm_super_stall_phase("bus");
  if (round->bus_at >= 0) {
    ctui_wm_bus_dispatch(super->bus);
  }

  ctui_wm_super_stall_phase("system bus");
  if (round->sysbus_at >= 0) {
    ctui_wm_bus_dispatch(super->sysbus);
  }

  ctui_wm_super_stall_phase("hub");
  if (round->hub_at >= 0) {
    ctui_wm_hub_dispatch(super->hub, &round->pfds[round->hub_at], round->hub_n);
  }

  ctui_wm_super_stall_phase("icons");
  if (round->icons_at >= 0) {
    ctui_wm_icons_dispatch(&super->icons, &round->pfds[round->icons_at],
                           round->icons_n);
  }

  ctui_wm_super_stall_phase("windows");
  if (round->windows_at >= 0 && super->windows_on) {
    ctui_wm_windows_dispatch(&super->windows, &round->pfds[round->windows_at]);
  }

  ctui_wm_super_stall_phase("idle");
  if (round->idle_at >= 0 && super->idle_on) {
    ctui_wm_idle_dispatch(&super->idle, &round->pfds[round->idle_at]);
  }

  ctui_wm_super_stall_phase("brightness");
  if (round->brightness_at >= 0 && super->battery_on) {
    ctui_wm_brightness_dispatch(&super->battery.brightness,
                                &round->pfds[round->brightness_at],
                                ctui_wm_super_now_ms());
  }

  ctui_wm_super_stall_phase("plugin services");
  for (int i = 0; i < CTUI_WM_SUPER_PSVC; i++) {
    if (round->psvc_at[i] >= 0 && super->psvc[i] && super->psvc[i]->dispatch) {
      super->psvc[i]->dispatch(super->psvc[i], &round->pfds[round->psvc_at[i]],
                               ctui_wm_super_now_ms());
    }
  }

  long now = ctui_wm_super_now_ms();
  ctui_wm_super_stall_phase("clipboard");

  if (round->wlclip_at >= 0 && super->clip_on) {
    ctui_wm_wlclip_dispatch(&super->wlclip, &round->pfds[round->wlclip_at],
                            round->wlclip_n, now);
  }

  ctui_wm_super_stall_phase("volume");
  if (round->volume_at >= 0 && super->volume_on) {
    ctui_wm_volume_dispatch(&super->volume, &round->pfds[round->volume_at],
                            round->volume_n, now);
  }

  ctui_wm_super_stall_phase("vpn");
  if (round->vpn_at >= 0 && super->vpn_on) {
    ctui_wm_vpn_dispatch(&super->vpn, &round->pfds[round->vpn_at], round->vpn_n,
                         now);
  }

  /* last: a write through the files runs the services' commands */
  ctui_wm_super_stall_phase("nodes");
  if (round->nodes_at >= 0) {
    ctui_wm_super_nodes_dispatch(super, &round->pfds[round->nodes_at]);
  }
}

/* the outputs watch, once dispatched: a change settles for a second, then
 * reloads (or tears down / restores); the layout editor's edit reloads
 * too. Both after every dispatch: a reload makes the round's pollfds stale */
static void loop_outputs(SUPER *super, LOOP *loop, const ROUND *round) {
  long now = ctui_wm_super_now_ms();
  int outputs = round->outputs_at >= 0
                    ? ctui_wm_outputs_watch_dispatch(
                          super->outputs, &round->pfds[round->outputs_at])
                    : 0;

  if (outputs > 0) {
    /* a monitor plugged in or out, or resized: the compositor sends that
     * in bursts, so wait for it to settle */
    super->outputs_reload_at = now + 1000;
  }

  else if (outputs < 0) {
    /* no zone can draw or come back without it: stop, as a failure, so
     * systemd starts us again (a few times) should it return */
    ctui_log(E_ERR, "[CTUI_WM:SUPER] - the compositor is gone, stopping\n");
    loop->running = 0;
    loop->failed = 1;
  }

  if (loop->running && super->outputs_reload_at &&
      now >= super->outputs_reload_at) {
    super->outputs_reload_at = 0;
    CTUI_WM_OUTPUT any[1];

    if (ctui_wm_outputs_watch_list(super->outputs, any, 1) == 0) {
      /* all gone at once: the VT switched away (river takes every output
       * back, closing every surface) or all monitors off -- not an
       * unplug. Nothing can draw now; their return restores */
      if (!super->torn_down) {
        ctui_wm_super_teardown(super, "no outputs at all (VT switch?)");
      }
    }

    else if (super->torn_down) {
      ctui_wm_super_restore(super);
    }

    else {
      ctui_logf(E_INF, "[CTUI_WM:SUPER] - the outputs changed: reloading\n");
      /* a monitor plugged in gets its "outputs" settings first */
      ctui_wm_super_outputs_apply(super, 1);
      ctui_wm_super_reload(super);
    }
  }

  if (loop->running && super->layout_pending) {
    /* the layout editor's edit (or its revert): a reload from its text,
     * the services retuned to the new config like after a SIGHUP */
    super->layout_pending = 0;
    ctui_wm_super_reload(super);
    apply_all(super);
  }
}

/* every service's timers, and the popups due to be (re)launched */
static void loop_tick(SUPER *super, const LOOP *loop) {
  long now = ctui_wm_super_now_ms();
  if (super->clip_on) {
    ctui_wm_wlclip_tick(&super->wlclip, now);
    if (super->clip_save_at && now >= super->clip_save_at) {
      ctui_wm_super_clip_save_now(super);
    }

    if (super->clip_pop.wanted) {
      const CTUI_WM_CLIPBOARD_CFG *cc = &super->cfg->clipboard;
      ctui_wm_super_kbd_popup_launch(super, &super->clip_pop, "clip-popup",
                                     cc->screen, cc->width, cc->lines);
    }
  }

  if (super->volume_on) {
    ctui_wm_volume_tick(&super->volume, now);
  }

  if (super->vpn_on) {
    ctui_wm_vpn_tick(&super->vpn, now);
  }

  if (super->notify_on) {
    ctui_wm_notify_tick(&super->notify, now);
    ctui_wm_super_popup_check(super);
  }

  if (super->osd_on) {
    ctui_wm_osd_tick(&super->osd, now);
    ctui_wm_super_osd_check(super);
  }

  ctui_wm_super_menu_check(super);
  if (super->launch_pop.wanted) {
    const CTUI_WM_LAUNCHER_CFG *config = &super->cfg->launcher;
    ctui_wm_super_kbd_popup_launch(super, &super->launch_pop, "launcher-popup",
                                   config->screen, config->width,
                                   config->lines);
  }

  if (super->place_count) {
    ctui_wm_super_place_check(super);
  }

  ctui_wm_super_agents_tick(super, now);
  ctui_wm_super_files_tick(super, now);
  ctui_wm_super_remote_tick(super, now);
  ctui_wm_super_nodes_tick(super, now);

  if (ctui_wm_super_network_due(super, now) == 0) {
    ctui_wm_super_network_send(super, -1);
  }

  if (super->bluetooth_on) {
    ctui_wm_bluetooth_tick(&super->bluetooth, now);
  }

  if (super->battery_on) {
    ctui_wm_battery_tick(&super->battery, now);
  }

  for (int i = 0; i < CTUI_WM_SUPER_PSVC; i++) {
    if (super->psvc[i] && super->psvc[i]->tick) {
      super->psvc[i]->tick(super->psvc[i], now);
    }
  }

  if (super->idle_on) {
    ctui_wm_idle_tick(&super->idle, now);
  }

  if (super->windows_on) {
    ctui_wm_windows_tick(&super->windows, now);
    if (ctui_wm_super_windows_due(super, now) == 0) {
      ctui_wm_super_windows_send(super, -1);
    }
  }

  if (loop->running) {
    ctui_wm_super_wm_tick(super, ctui_wm_super_now_ms());
    ctui_wm_super_switcher_tick(super, ctui_wm_super_now_ms());
    ctui_wm_super_zones_tick(super, ctui_wm_super_now_ms());
  }
}

/* one round of the main loop: the watchdog's ping, a poll until the next
 * timer, then a signal, what's ready, the outputs and the timers */
static void loop_round(SUPER *super, LOOP *loop) {
  long now = ctui_wm_super_now_ms();
  if (loop->watchdog_ms && now >= loop->watchdog_at) {
    notify_systemd(super, "WATCHDOG=1");
    loop->watchdog_at = now + loop->watchdog_ms;
  }

  ctui_wm_super_stall_beat();
  long timeout = loop_timeout(super, loop, now);
  ROUND round_state;

  ctui_wm_super_stall_phase("prepare");
  loop_prepare(super, loop, &round_state, &timeout);
  ctui_wm_super_stall_phase("poll");
  int ready = poll(round_state.pfds, (nfds_t)round_state.n, (int)timeout);

  /* a long poll is the loop at rest, not a stall */
  ctui_wm_super_stall_beat();
  ctui_wm_super_stall_phase("signal");

  if (ready > 0 && round_state.pfds[0].revents && loop_signal(super, loop)) {
    return;
  }

  loop_dispatch(super, loop, &round_state);
  ctui_wm_super_stall_phase("outputs");
  loop_outputs(super, loop, &round_state);
  ctui_wm_super_stall_phase("tick");
  loop_tick(super, loop);
}

/* everything up to the main loop: the dirs, the log, the config, the hub,
 * the services, then the zones (started, or adopted from a handoff).
 * Returns 0, or 1 having said why on stderr */
static int loop_start(SUPER *super, LOOP *loop, const sigset_t *mask,
                      int handoff_fd) {
  /* before anything is started, so nothing inherits them */
  loop->watchdog_ms = watchdog_take(super);
  ctui_wm_super_init_dirs(super);
  char err[512];

  if (ctui_wm_runtime_dir_trusted(err, sizeof err) != 0) {
    fprintf(stderr, "ctui-wm: %s\n", err);
    return 1;
  }

  ctui_wm_super_write_watcher(super);
  if (chdir(super->state_dir) != 0) {
    fprintf(stderr, "ctui-wm: can't enter %s\n", super->state_dir);
    return 1;
  }

  ctui_log_init(super->verbosity);
  if (loop->watchdog_ms) {
    ctui_wm_super_stall_start(15000);
  }

  super->cfg = ctui_wm_config_load(super->config_path, err, sizeof err);
  if (!super->cfg) {
    fprintf(stderr, "ctui-wm: %s\n", err);
    ctui_logf(E_ERR, "[CTUI_WM:SUPER] - %s\n", err);
    ctui_log_shutdown();

    return 1;
  }

  super->hub =
      ctui_wm_hub_open(ctui_wm_hub_socket(), ctui_wm_super_on_hub, super);
  CTUI_JSON *handoff = handoff_fd >= 0 ? handoff_read(handoff_fd) : NULL;

  /* the window manager the old image ran is ours still (same pid) */
  super->wm_pid = (pid_t)ctui_json_int(ctui_json_get(handoff, "wm"), 0);
  apply_all(super);
  ctui_wm_super_kitty_warn(super, super->cfg);

  loop->sfd = signalfd(-1, mask, SFD_CLOEXEC);

  int zones = handoff ? ctui_wm_super_adopt_all(super, handoff)
                      : ctui_wm_super_start_all(super);
  if (zones == 0) {
    fprintf(stderr, "ctui-wm: no zones to run on the connected outputs\n");
  }

  /* a fresh start (a login): the terminal zone has the keyboard, the way a
   * click on it would give it; an upgrade leaves the focus where it is.
   * Once the other zones are up: river hands the keyboard to each
   * on-demand surface that maps */
  const CHILD *term = handoff ? NULL : ctui_wm_super_terminal_zone(super);
  if (term) {
    char name[130];
    snprintf(name, sizeof name, "%s/%s", term->screen, term->zone);
    ctui_wm_super_zone_focus_later(super, name, 1500);
  }

  if (handoff) {
    ctui_json_free(handoff);
    ctui_wm_super_upgrade_zones(super);
    ctui_wm_super_wm_upgrade(super);
  }

  return 0;
}

/* the main loop's end: everything stopped, the zones too */
static void loop_stop(SUPER *super, LOOP *loop) {
  services_stop(super);
  ctui_wm_super_wm_stop(super);
  ctui_wm_super_switcher_free(super);
  ctui_wm_super_stop_all(super);
  ctui_wm_config_free(super->cfg);
  close(loop->sfd);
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
  SUPER super = {
      .config_path = config_path,
      .verbosity = verbosity,
      .clip_pop = {.role = "clippopup", .close_msg = "{\"clipboard_close\":1}"},
      .launch_pop = {.role = "launcher", .close_msg = "{\"launcher_close\":1}"},
      .prompt_pop = {.role = "prompt", .close_msg = "{\"prompt\":null}"},
      .launch_icon_client = -1,
      .wm_panes_sent = -1};
  LOOP loop = {.sfd = -1, .running = 1};

  if (loop_start(&super, &loop, &mask, handoff_fd) != 0) {
    return 1;
  }

  while (loop.running) {
    loop_round(&super, &loop);
  }

  ctui_wm_super_stall_stop(); /* the teardown takes its time */
  loop_stop(&super, &loop);
  return loop.failed ? 1 : 0;
}

int ctui_wm_super_check(const char *config_path) {
  char err[512];
  CTUI_WM_CONFIG *config = ctui_wm_config_load(config_path, err, sizeof err);

  if (!config) {
    fprintf(stderr, "ctui-wm: %s\n", err);
    return 1;
  }

  SUPER super = {.config_path = config_path};
  ctui_wm_super_init_dirs(&super);
  CHILD *children;
  HOST *hosts;
  int count = ctui_wm_super_plan_children(&super, config, &children);
  int new_h = ctui_wm_super_plan_hosts(&super, children, count, &hosts);

  super.hosts = hosts; /* the zones' command lines name theirs */
  super.host_count = new_h;
  int bad = 0;
  CTUI_LOOK look;

  if (ctui_look_parse(config->look, &look, err, sizeof err) < 0) {
    fprintf(stderr, "ctui-wm: %s\n", err);
    bad++;
  }

  CTUI_WM_MENU_NODE start_root = {0};
  CTUI_WM_START start;

  if (ctui_wm_super_start_build(config->start, NULL, NULL, 0, 1, &start_root,
                                &start, err, sizeof err) != 0) {
    fprintf(stderr, "ctui-wm: %s\n", err);
    bad++;
  }

  ctui_wm_super_start_free(&start);
  ctui_wm_menu_node_clear(&start_root);

  for (int i = 0; i < count; i++) {
    if (ctui_wm_zone_check(config, children[i].screen, children[i].zone, err,
                           sizeof err) != 0) {
      fprintf(stderr, "ctui-wm: %s/%s: %s\n", children[i].screen,
              children[i].zone, err);
      bad++;
    }

    ARGV args;
    ctui_wm_super_build_argv(&super, &children[i], &args);

    if (args.overflow) {
      fprintf(stderr,
              "ctui-wm: %s/%s: too many or too long \"keys\"/\"kitty\" "
              "options (at most %d arguments, %zu bytes)\n",
              children[i].screen, children[i].zone, CTUI_WM_MAX_ARGS - 1,
              sizeof args.arena);
      bad++;
    }
  }

  CTUI_BUF report = {0};
  int refused = ctui_wm_super_kitty_check(config, &report);

  for (const char *line = report.s; refused > 0 && line && *line;) {
    const char *newline = strchr(line, '\n');
    fprintf(stderr, "ctui-wm: %.*s\n", (int)(newline - line), line);
    line = newline + 1;
  }

  if (refused < 0) {
    fprintf(stderr, "ctui-wm: note: kitty couldn't be asked about the "
                    "\"kitty\" options, not checked\n");
  }

  bad += refused > 0 ? refused : 0;
  free(report.s);

  for (int i = 0; i < new_h; i++) {
    ARGV args;
    ctui_wm_super_build_host_argv(&super, &hosts[i], &args);

    if (args.overflow) {
      fprintf(stderr,
              "ctui-wm: shared kitty %d: too many or too long "
              "\"kitty\" options\n",
              i + 1);
      bad++;
    }
  }

  printf("config %s: %s\n", bad ? "has errors" : "OK", config_path);
  for (int i = 0; i < count; i++) {
    CHILD *child = &children[i];
    printf("\n%s/%s: %dx%d @ %d,%d, layer %s, type %s%s\n", child->screen,
           child->zone, child->rect.w, child->rect.h, child->rect.x,
           child->rect.y, child->cfg->layer, child->cfg->type,
           child->cfg->reserve ? ", reserves space" : "");
    ARGV args;
    ctui_wm_super_build_argv(&super, child, &args);

    if (child->host >= 0 && hosts[child->host].ctui) {
      printf("  on ctui-host (%d): %s, its link fd 3\n  ", child->host + 1,
             hosts[child->host].sock);
    }

    else if (child->host >= 0) {
      printf("  in shared kitty %d: kitten @ --to=unix:%s\n  ", child->host + 1,
             hosts[child->host].sock);
    }

    printf(" ");
    for (int k = 0; k < args.argc; k++) {
      printf(" %s", args.argv[k]);
    }

    printf("\n");
  }

  for (int i = 0; i < new_h; i++) {
    printf(hosts[i].ctui ? "\nctui-host (%d):\n " : "\nshared kitty %d:\n ",
           i + 1);
    ARGV args;
    ctui_wm_super_build_host_argv(&super, &hosts[i], &args);

    for (int k = 0; k < args.argc; k++) {
      printf(" %s", args.argv[k]);
    }

    printf("\n");
  }

  free(hosts);
  free(children);
  ctui_wm_config_free(config);

  return bad ? 1 : 0;
}
