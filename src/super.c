/* the supervisor's main loop and hub dispatch; the rest of it is split
 * by service into super_*.c (super_internal.h). signalfd is Linux, not
 * C11 */
#define _GNU_SOURCE

#include "super_internal.h"

#include "zone.h"

#include <poll.h>
#include <signal.h>
#include <sys/signalfd.h>

/* {"cmd": ...} from a zone or a popup, to the service it's for */
static const struct {
  const char *cmd;
  void (*run)(SUPER *sv, int client, const CTUI_WM_JSON *msg);
} COMMANDS[] = {
    {"menu", ctui_wm_super_menu_command},
    {"widget_popup", ctui_wm_super_wpopup_command},
    {"tray", ctui_wm_super_tray_command},
    {"clipboard", ctui_wm_super_clip_command},
    {"launcher", ctui_wm_super_launcher_command},
    {"window", ctui_wm_super_window_command},
    {"media", ctui_wm_super_media_command},
    {"volume", ctui_wm_super_volume_command},
    {"network", ctui_wm_super_network_command},
    {"battery", ctui_wm_super_battery_command},
    {"bluetooth", ctui_wm_super_bluetooth_command},
    {"devices", ctui_wm_super_devices_command},
    {"dismiss", ctui_wm_super_notify_command},
    {"hide", ctui_wm_super_notify_command},
    {"invoke", ctui_wm_super_notify_command},
    {"clear", ctui_wm_super_notify_command},
};

static void on_hub(CTUI_WM_HUB *hub, int client, const CTUI_WM_JSON *msg,
                   void *userdata) {
  SUPER *sv = userdata;
  const char *role = ctui_wm_hub_role(hub, client);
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
    } else if (strcmp(role, "menu") == 0 && sv->menu.open &&
               sv->menu_gen[client] == sv->menu.gen) {
      /* the popup showing this menu went away without closing it */
      ctui_wm_menu_close(&sv->menu);
    }
    return;
  }
  if (ctui_wm_json_get(msg, "hello")) {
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
    } else if (strcmp(role, "menu") == 0) {
      sv->menu_gen[client] = sv->menu.gen;
      sv->menu_not_before = 0;
      ctui_wm_super_menu_send(sv, client);
    }
    return;
  }
  const char *cmd = ctui_wm_json_str(ctui_wm_json_get(msg, "cmd"), "");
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
  ctui_wm_super_notify_apply(sv);
  ctui_wm_super_tray_apply(sv);
  ctui_wm_super_osd_apply(sv);
  ctui_wm_super_kwin_apply(sv);
  ctui_wm_super_media_apply(sv);
  ctui_wm_super_volume_apply(sv);
  ctui_wm_super_network_apply(sv);
  ctui_wm_super_battery_apply(sv);
  ctui_wm_super_bluetooth_apply(sv);
  ctui_wm_super_devices_apply(sv);
  ctui_wm_super_clip_apply(sv);
  ctui_wm_super_launcher_apply(sv);
  ctui_wm_super_plasma_apply(sv);
}

int ctui_wm_super_run(const char *config_path, int verbosity) {
  SUPER sv = {
      .config_path = config_path,
      .verbosity = verbosity,
      .clip_pop = {.role = "clippopup", .close_msg = "{\"clipboard_close\":1}"},
      .launch_pop = {.role = "launcher", .close_msg = "{\"launcher_close\":1}"},
      .launch_icon_client = -1};
  ctui_wm_super_init_dirs(&sv);
  ctui_wm_super_write_watcher(&sv);
  if (chdir(sv.state_dir) != 0) {
    fprintf(stderr, "ctui-wm: can't enter %s\n", sv.state_dir);
    return 1;
  }
  ctui_log_init(verbosity);

  char err[512];
  sv.cfg = ctui_wm_config_load(config_path, err, sizeof err);
  if (!sv.cfg) {
    fprintf(stderr, "ctui-wm: %s\n", err);
    ctui_logf(E_ERR, "[CTUI_WM:SUPER] - %s\n", err);
    ctui_log_shutdown();
    return 1;
  }

  sv.hub = ctui_wm_hub_open(ctui_wm_hub_socket(), on_hub, &sv);
  apply_all(&sv);

  sigset_t mask;
  sigemptyset(&mask);
  sigaddset(&mask, SIGCHLD);
  sigaddset(&mask, SIGHUP);
  sigaddset(&mask, SIGTERM);
  sigaddset(&mask, SIGINT);
  sigprocmask(SIG_BLOCK, &mask, NULL);
  int sfd = signalfd(-1, &mask, SFD_CLOEXEC);

  if (ctui_wm_super_start_all(&sv) == 0) {
    fprintf(stderr, "ctui-wm: no zones to run on the connected outputs\n");
  }

  int running = 1;
  while (running) {
    long now = ctui_wm_super_now_ms();
    long timeout = ctui_wm_super_zones_next_ms(&sv, now);
    if (sv.notify_on) {
      long next = ctui_wm_notify_next_ms(&sv.notify, now);
      if (next >= 0 && (timeout < 0 || next < timeout)) {
        timeout = next;
      }
      /* a popup that's due but held back (launch in flight/failed) */
      if (ctui_wm_notify_popups(&sv.notify) > 0 && sv.hub &&
          ctui_wm_hub_count(sv.hub, "popup") == 0) {
        long in = sv.popup_not_before > now ? sv.popup_not_before - now : 0;
        if (timeout < 0 || in < timeout) {
          timeout = in;
        }
      }
    }

    if (sv.osd_on && sv.osd.visible) {
      long next = ctui_wm_osd_next_ms(&sv.osd, now);
      if (ctui_wm_hub_count(sv.hub, "osd") == 0) {
        long in = sv.osd_not_before > now ? sv.osd_not_before - now : 0;
        next = next < in ? next : in;
      }
      if (timeout < 0 || next < timeout) {
        timeout = next;
      }
    }

    /* a loaded menu whose popup is held back */
    if (sv.menu.open && sv.menu.loaded &&
        ctui_wm_hub_count(sv.hub, "menu") == 0) {
      long in = sv.menu_not_before > now ? sv.menu_not_before - now : 0;
      if (timeout < 0 || in < timeout) {
        timeout = in;
      }
    }

    if (sv.kwin_on) {
      long next = ctui_wm_kwin_next_ms(&sv.kwin, now);
      long due = ctui_wm_super_windows_due(&sv, now);
      if (due >= 0 && (next < 0 || due < next)) {
        next = due;
      }
      if (next >= 0 && (timeout < 0 || next < timeout)) {
        timeout = next;
      }
    }

    if (sv.volume_on) {
      long next = ctui_wm_volume_next_ms(&sv.volume, now);
      if (next >= 0 && (timeout < 0 || next < timeout)) {
        timeout = next;
      }
    }

    if (sv.bluetooth_on) {
      long next = ctui_wm_bluetooth_next_ms(&sv.bluetooth, now);
      if (next >= 0 && (timeout < 0 || next < timeout)) {
        timeout = next;
      }
    }

    if (sv.clip_on) {
      long next = ctui_wm_wlclip_next_ms(&sv.wlclip, now);
      if (sv.clip_save_at) {
        long in = sv.clip_save_at > now ? sv.clip_save_at - now : 0;
        next = next < 0 || in < next ? in : next;
      }
      if (sv.clip_pop.wanted) {
        next = 0;
      }
      if (next >= 0 && (timeout < 0 || next < timeout)) {
        timeout = next;
      }
    }

    if (sv.launch_pop.wanted) {
      timeout = 0;
    }
    /* a pending ctrl+Enter placement expiring */
    for (int i = 0; i < sv.place_count; i++) {
      long in = sv.places[i].until > now ? sv.places[i].until - now : 0;
      if (timeout < 0 || in < timeout) {
        timeout = in;
      }
    }

    long network_next = ctui_wm_super_network_due(&sv, now);
    if (network_next >= 0 && (timeout < 0 || network_next < timeout)) {
      timeout = network_next;
    }

    struct pollfd pfds[3 + CTUI_WM_HUB_MAX_CLIENTS + 1 + 3 + 1 + 2 +
                       CTUI_WM_WLCLIP_MAX_WRITES + CTUI_WM_MAX_SHARED];
    int npfd = 0;
    pfds[npfd++] = (struct pollfd){.fd = sfd, .events = POLLIN};
    int zones_at = npfd;
    int zones_n = ctui_wm_super_zones_prepare(&sv, &pfds[npfd],
                                              CTUI_WM_MAX_SHARED);
    npfd += zones_n;
    int bus_at = -1, sysbus_at = -1, hub_at = -1, hub_n = 0, volume_at = -1;
    int icons_at = -1, icons_n = 0, wlclip_at = -1, wlclip_n = 0;
    if (sv.bus) {
      bus_at = npfd;
      ctui_wm_bus_prepare(sv.bus, &pfds[npfd++], &timeout);
    }
    if (sv.sysbus) {
      sysbus_at = npfd;
      ctui_wm_bus_prepare(sv.sysbus, &pfds[npfd++], &timeout);
    }
    if (sv.hub) {
      hub_at = npfd;
      hub_n = ctui_wm_hub_prepare(sv.hub, &pfds[npfd],
                                  (int)(sizeof pfds / sizeof *pfds) - npfd);
      npfd += hub_n;
    }
    if (sv.icons_on) {
      icons_at = npfd;
      icons_n = ctui_wm_icons_prepare(&sv.icons, &pfds[npfd],
                                      (int)(sizeof pfds / sizeof *pfds) - npfd);
      npfd += icons_n;
    }
    if (sv.clip_on) {
      wlclip_at = npfd;
      wlclip_n = ctui_wm_wlclip_prepare(
          &sv.wlclip, &pfds[npfd], (int)(sizeof pfds / sizeof *pfds) - npfd);
      npfd += wlclip_n;
    }
    if (sv.volume_on) {
      volume_at = npfd;
      npfd += ctui_wm_volume_prepare(&sv.volume, &pfds[npfd],
                                     (int)(sizeof pfds / sizeof *pfds) - npfd);
    }

    if (poll(pfds, (nfds_t)npfd, (int)timeout) > 0 && pfds[0].revents) {
      struct signalfd_siginfo si;
      while (read(sfd, &si, sizeof si) == sizeof si) {
        if (si.ssi_signo == SIGCHLD) {
          ctui_wm_super_reap(&sv);
        } else if (si.ssi_signo == SIGHUP) {
          ctui_wm_super_reload(&sv);
          apply_all(&sv);
        } else {
          ctui_logf(E_INF, "[CTUI_WM:SUPER] - signal %u, shutting down\n",
                    si.ssi_signo);
          running = 0;
        }
        /* one signal per wakeup keeps the respawn check below honest;
         * the fd stays readable if more are queued */
        break;
      }
    }
    if (running) {
      ctui_wm_super_zones_dispatch(&sv, &pfds[zones_at], zones_n);
    }
    if (bus_at >= 0) {
      ctui_wm_bus_dispatch(sv.bus);
    }
    if (sysbus_at >= 0) {
      ctui_wm_bus_dispatch(sv.sysbus);
    }
    if (hub_at >= 0) {
      ctui_wm_hub_dispatch(sv.hub, &pfds[hub_at], hub_n);
    }
    if (icons_at >= 0) {
      ctui_wm_icons_dispatch(&sv.icons, &pfds[icons_at], icons_n);
    }
    now = ctui_wm_super_now_ms();
    if (wlclip_at >= 0 && sv.clip_on) {
      ctui_wm_wlclip_dispatch(&sv.wlclip, &pfds[wlclip_at], wlclip_n, now);
    }
    if (sv.clip_on) {
      ctui_wm_wlclip_tick(&sv.wlclip, now);
      if (sv.clip_save_at && now >= sv.clip_save_at) {
        ctui_wm_super_clip_save_now(&sv);
      }
      if (sv.clip_pop.wanted) {
        const CTUI_WM_CLIPBOARD_CFG *cc = &sv.cfg->clipboard;
        ctui_wm_super_kbd_popup_launch(&sv, &sv.clip_pop, "clip-popup",
                                       cc->screen, cc->width, cc->lines);
      }
    }
    if (volume_at >= 0 && sv.volume_on) {
      ctui_wm_volume_dispatch(&sv.volume, &pfds[volume_at], npfd - volume_at,
                              now);
    }
    if (sv.volume_on) {
      ctui_wm_volume_tick(&sv.volume, now);
    }
    if (sv.notify_on) {
      ctui_wm_notify_tick(&sv.notify, now);
      ctui_wm_super_popup_check(&sv);
    }
    if (sv.osd_on) {
      ctui_wm_osd_tick(&sv.osd, now);
      ctui_wm_super_osd_check(&sv);
    }
    ctui_wm_super_menu_check(&sv);
    if (sv.launch_pop.wanted) {
      const CTUI_WM_LAUNCHER_CFG *lc = &sv.cfg->launcher;
      ctui_wm_super_kbd_popup_launch(&sv, &sv.launch_pop, "launcher-popup",
                                     lc->screen, lc->width, lc->lines);
    }
    if (sv.place_count) {
      ctui_wm_super_place_check(&sv);
    }
    if (ctui_wm_super_network_due(&sv, now) == 0) {
      ctui_wm_super_network_send(&sv, -1);
    }
    if (sv.bluetooth_on) {
      ctui_wm_bluetooth_tick(&sv.bluetooth, now);
    }
    if (sv.kwin_on) {
      ctui_wm_kwin_tick(&sv.kwin, now);
      if (ctui_wm_super_windows_due(&sv, now) == 0) {
        ctui_wm_super_windows_send(&sv, -1);
      }
    }
    if (running) {
      ctui_wm_super_zones_tick(&sv, ctui_wm_super_now_ms());
    }
  }

  if (sv.notify_on) {
    ctui_wm_notify_free(&sv.notify);
  }
  ctui_wm_menu_free(&sv.menu);
  if (sv.tray_on) {
    ctui_wm_tray_free(&sv.tray);
  }
  if (sv.plasma_on) {
    ctui_wm_plasma_free(&sv.plasma);
  }
  if (sv.osd_on) {
    ctui_wm_osd_free(&sv.osd);
  }
  if (sv.kwin_on) {
    ctui_wm_kwin_free(&sv.kwin);
  }
  if (sv.media_on) {
    ctui_wm_media_free(&sv.media);
  }
  if (sv.volume_on) {
    ctui_wm_volume_free(&sv.volume);
  }
  if (sv.network_on) {
    ctui_wm_network_free(&sv.network);
  }
  if (sv.battery_on) {
    ctui_wm_battery_free(&sv.battery);
  }
  if (sv.bluetooth_on) {
    ctui_wm_bluetooth_free(&sv.bluetooth);
  }
  if (sv.devices_on) {
    ctui_wm_devices_free(&sv.devices);
  }
  ctui_wm_super_dev_notes_clear(&sv);
  ctui_wm_super_launcher_icons_clear(&sv);
  if (sv.icons_on) {
    ctui_wm_icons_free(&sv.icons);
  }
  if (sv.clip_on) {
    ctui_wm_super_clip_save_now(&sv);
    ctui_wm_wlclip_close(&sv.wlclip);
    ctui_wm_clipboard_free(&sv.clip);
  }
  if (sv.launcher_on) {
    ctui_wm_launcher_free(&sv.launcher);
  }
  for (int i = 0; i < sv.place_count; i++) {
    free(sv.places[i].app);
  }
  if (sv.bus) {
    ctui_wm_bus_close(sv.bus);
  }
  if (sv.sysbus) {
    ctui_wm_bus_close(sv.sysbus);
  }
  ctui_wm_hub_close(sv.hub);
  ctui_wm_super_stop_all(&sv);
  ctui_wm_config_free(sv.cfg);
  close(sfd);
  ctui_log_shutdown();
  return 0;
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
  int bad = 0;
  for (int i = 0; i < n; i++) {
    if (ctui_wm_zone_check(cfg, children[i].screen, children[i].zone, err,
                           sizeof err) != 0) {
      fprintf(stderr, "ctui-wm: %s/%s: %s\n", children[i].screen,
              children[i].zone, err);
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
    if (c->host >= 0) {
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
    printf("\nshared kitty %d:\n ", i + 1);
    ARGV a;
    ctui_wm_super_build_host_argv(&hosts[i], &a);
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
