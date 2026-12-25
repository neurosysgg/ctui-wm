/* The supervisor's side of river's window manager: `ctui-wm wm` (the river
 * plugin, plugins/river/rwm.h) as our child, started before any zone,
 * restarted when it dies (river keeps the windows meanwhile), kept across
 * a re-exec; and the window list's "river" backend, which is just the hub
 * between the store and that process. */
/* kill() is POSIX, not C11 */
#define _POSIX_C_SOURCE 200809L

#include "super/super_internal.h"

#include <errno.h>
#include <signal.h>
#include <sys/wait.h>
#include <time.h>
#include <wayland-client.h>

#define WM_HELLO_MS 3000   /* how long zones wait for a starting WM */
#define WM_STABLE_MS 30000 /* up this long: its crashes are forgiven */
#define WM_BACKOFF_MAX_MS 10000

/* --- is this river? --- */

static void probe_global(void *ctx, struct wl_registry *registry, uint32_t name,
                         const char *iface, uint32_t version) {
  (void)registry, (void)name, (void)version;
  if (strcmp(iface, "river_window_manager_v1") == 0) {
    *(int *)ctx = 1;
  }
}
static void probe_global_remove(void *ctx, struct wl_registry *registry,
                                uint32_t name) {
  (void)ctx, (void)registry, (void)name;
}
static const struct wl_registry_listener PROBE = {probe_global,
                                                  probe_global_remove};

int ctui_wm_super_wm_river(void) {
  struct wl_display *dpy = wl_display_connect(NULL);
  if (!dpy) {
    return 0;
  }

  int found = 0;
  struct wl_registry *registry = wl_display_get_registry(dpy);

  wl_registry_add_listener(registry, &PROBE, &found);
  wl_display_roundtrip(dpy);
  wl_registry_destroy(registry);
  wl_display_disconnect(dpy);

  return found;
}

/* --- the process --- */

static void wm_spawn(SUPER *super) {
  char dir[4096 + 8];
  snprintf(dir, sizeof dir, "%s/wm", super->state_dir);
  ctui_wm_super_mkdir_p(dir);
  char config[4096 + 16];
  snprintf(config, sizeof config, "--config=%s", super->config_path);
  /* ctui.log goes into the cwd */
  CTUI_WM_SPAWN spawn = {
      .argv = (const char *[]){super->self_exe, "wm", config,
                               super->verbosity & E_INF ? "-v" : NULL, NULL},
      .cwd = dir,
      .in = CTUI_WM_SPAWN_INHERIT,
      .out = CTUI_WM_SPAWN_INHERIT,
      .err = CTUI_WM_SPAWN_INHERIT};
  CTUI_WM_PROC proc;
  pid_t pid = ctui_wm_spawn(&spawn, &proc) == 0 ? proc.pid : -1;

  super->wm_pid = pid > 0 ? pid : 0;
  super->wm_started_ms = ctui_wm_super_now_ms();
  super->wm_respawn_at_ms = pid > 0 ? 0 : super->wm_started_ms + 1000;
  ctui_logf(pid > 0 ? E_INF : E_ERR,
            "[CTUI_WM:SUPER] - river window manager started (pid %d) @ tick "
            "%d\n",
            (int)pid, ctui_tick_advance());
}

/* until the WM said hello (it has bound river's layer shell by then: before
 * that, river closes every layer surface, i.e. the zones), or it died, or
 * WM_HELLO_MS */
static void wm_await(SUPER *super) {
  long until = ctui_wm_super_now_ms() + WM_HELLO_MS;
  while (super->wm_pid > 0 && ctui_wm_hub_count(super->hub, "wm") == 0) {
    long left = until - ctui_wm_super_now_ms();
    if (left <= 0) {
      ctui_logf(E_WRN, "[CTUI_WM:SUPER] - the window manager hasn't said "
                       "hello yet; starting the zones anyway\n");
      return;
    }

    struct pollfd pfds[CTUI_WM_HUB_MAX_CLIENTS + 1];
    int count =
        ctui_wm_hub_prepare(super->hub, pfds, CTUI_WM_HUB_MAX_CLIENTS + 1);

    if (poll(pfds, (nfds_t)count, left < 50 ? (int)left : 50) > 0) {
      ctui_wm_hub_dispatch(super->hub, pfds, count);
    }

    int status;
    if (waitpid(super->wm_pid, &status, WNOHANG) == super->wm_pid) {
      ctui_wm_super_wm_reaped(super, super->wm_pid, status);
      return;
    }
  }
}

int ctui_wm_super_wm_reaped(SUPER *super, pid_t pid, int status) {
  if (pid != super->wm_pid || pid <= 0) {
    return 0;
  }

  long now = ctui_wm_super_now_ms();
  if (now - super->wm_started_ms > WM_STABLE_MS) {
    super->wm_crashes = 0;
  }

  long backoff = 500L << (super->wm_crashes < 5 ? super->wm_crashes : 5);
  if (backoff > WM_BACKOFF_MAX_MS) {
    backoff = WM_BACKOFF_MAX_MS;
  }

  super->wm_crashes++;
  super->wm_pid = 0;

  /* a stop we asked for (a re-exec's restart) comes back at once */
  if (super->wm_restart) {
    super->wm_restart = 0;
    backoff = 0;
    super->wm_crashes = 0;
  }

  super->wm_respawn_at_ms = super->wm_wanted ? now + backoff : 0;
  ctui_logf(E_WRN,
            "[CTUI_WM:SUPER] - the window manager (pid %d) exited (%s %d)%s "
            "@ tick %d\n",
            (int)pid, WIFSIGNALED(status) ? "signal" : "status",
            WIFSIGNALED(status) ? WTERMSIG(status) : WEXITSTATUS(status),
            super->wm_wanted ? ", restarting" : "", ctui_tick_advance());
  return 1;
}

long ctui_wm_super_wm_next_ms(const SUPER *super, long now) {
  if (!super->wm_respawn_at_ms) {
    return -1;
  }

  return super->wm_respawn_at_ms > now ? super->wm_respawn_at_ms - now : 0;
}

void ctui_wm_super_wm_tick(SUPER *super, long now) {
  if (super->wm_respawn_at_ms && now >= super->wm_respawn_at_ms &&
      super->wm_wanted && super->wm_pid <= 0) {
    wm_spawn(super);
  }
}

void ctui_wm_super_wm_stop(SUPER *super) {
  super->wm_wanted = 0;
  super->wm_respawn_at_ms = 0;

  if (super->wm_pid <= 0) {
    return;
  }

  kill(super->wm_pid, SIGTERM);
  for (int i = 0; i < 100; i++) {
    if (waitpid(super->wm_pid, NULL, WNOHANG) == super->wm_pid) {
      super->wm_pid = 0;
      return;
    }

    nanosleep(&(struct timespec){.tv_nsec = 20000000}, NULL);
  }

  kill(super->wm_pid, SIGKILL);
  waitpid(super->wm_pid, NULL, 0);
  super->wm_pid = 0;
}

void ctui_wm_super_wm_upgrade(SUPER *super) {
  if (super->wm_pid > 0) {
    super->wm_restart = 1;
    kill(super->wm_pid, SIGTERM);
  }
}

void ctui_wm_super_wm_reload(SUPER *super) {
  if (super->wm_pid > 0) {
    kill(super->wm_pid, SIGHUP);
  }
}

/* --- the window list's backend --- */

static int wm_command(void *impl, const char *action, const char *id) {
  SUPER *super = impl;
  if (ctui_wm_hub_count(super->hub, "wm") == 0) {
    return -1;
  }

  CTUI_BUF buf = {0};
  ctui_buf_printf(&buf, "{\"wm\":");
  ctui_json_quote(&buf, action);
  ctui_buf_printf(&buf, ",\"id\":");
  ctui_json_quote(&buf, id);
  ctui_buf_printf(&buf, "}");
  ctui_wm_hub_broadcast(super->hub, "wm", buf.s);
  free(buf.s);

  return 0;
}

static int wm_place(void *impl, const char *id, const char *output, int x,
                    int y, int w, int h) {
  SUPER *super = impl;
  if (ctui_wm_hub_count(super->hub, "wm") == 0) {
    return -1;
  }

  CTUI_BUF buf = {0};
  ctui_buf_printf(&buf, "{\"wm\":\"place\",\"id\":");
  ctui_json_quote(&buf, id);
  ctui_buf_printf(&buf, ",\"output\":");
  ctui_json_quote(&buf, output);
  ctui_buf_printf(&buf, ",\"x\":%d,\"y\":%d,\"w\":%d,\"h\":%d}", x, y, w, h);
  ctui_wm_hub_broadcast(super->hub, "wm", buf.s);
  free(buf.s);

  return 0;
}

static void wm_close(void *impl) { (void)impl; }

static const CTUI_WM_WINDOWS_BACKEND RIVER_BACKEND = {
    .name = "river",
    .command = wm_command,
    .place = wm_place,
    .close = wm_close,
};

int ctui_wm_super_wm_open(SUPER *super) {
  super->windows.backend = &RIVER_BACKEND;
  super->windows.impl = super;
  super->wm_wanted = 1;

  if (super->wm_pid <= 0) {
    wm_spawn(super);
  }

  if (super->wm_pid > 0) {
    wm_await(super);
  }

  return 0;
}

void ctui_wm_super_wm_icons(SUPER *super) {
  if (!super->windows_on || super->windows.backend != &RIVER_BACKEND ||
      ctui_wm_hub_count(super->hub, "wm") == 0) {
    return;
  }

  for (int i = 0; i < super->windows.count; i++) {
    CTUI_WM_WINDOW *w = &super->windows.windows[i];
    const char *path = w->icon_path ? w->icon_path : "";

    if (w->wm_icon && strcmp(w->wm_icon, path) == 0) {
      continue;
    }

    CTUI_BUF buf = {0};
    ctui_buf_printf(&buf, "{\"wm\":\"icon\",\"id\":");
    ctui_json_quote(&buf, w->id);
    ctui_buf_printf(&buf, ",\"path\":");
    ctui_json_quote(&buf, path);
    ctui_buf_printf(&buf, "}");
    ctui_wm_hub_broadcast(super->hub, "wm", buf.s);
    free(buf.s);
    free(w->wm_icon);
    w->wm_icon = strdup(path);
  }
}

void ctui_wm_super_wm_hub(SUPER *super, int client, const CTUI_JSON *msg) {
  (void)client;
  if (!super->windows_on || super->windows.backend != &RIVER_BACKEND) {
    return;
  }

  if (!msg) {
    return; /* the list stays until a successor says hello */
  }

  if (ctui_json_get(msg, "hello")) {
    /* a restarted WM gets the windows from river in no particular order and
     * sends every one again: tell it which were minimized and which was
     * active first */
    for (int i = 0; i < super->windows.count; i++) {
      if (super->windows.windows[i].minimized) {
        wm_command(super, "minimize", super->windows.windows[i].id);
      }
    }

    if (super->windows.active) {
      wm_command(super, "activate", super->windows.active);
    }

    ctui_wm_windows_reset(&super->windows);
    ctui_wm_super_terminal_wm(super, 1);
    ctui_wm_super_panes_wm(super, 1);

    return;
  }

  ctui_wm_windows_event(&super->windows, msg);
}
