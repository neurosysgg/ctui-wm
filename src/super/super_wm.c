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

static void probe_global(void *d, struct wl_registry *r, uint32_t name,
                         const char *iface, uint32_t version) {
  (void)r, (void)name, (void)version;
  if (strcmp(iface, "river_window_manager_v1") == 0) {
    *(int *)d = 1;
  }
}
static void probe_global_remove(void *d, struct wl_registry *r, uint32_t name) {
  (void)d, (void)r, (void)name;
}
static const struct wl_registry_listener PROBE = {probe_global,
                                                  probe_global_remove};

int ctui_wm_super_wm_river(void) {
  struct wl_display *dpy = wl_display_connect(NULL);
  if (!dpy) {
    return 0;
  }
  int found = 0;
  struct wl_registry *reg = wl_display_get_registry(dpy);
  wl_registry_add_listener(reg, &PROBE, &found);
  wl_display_roundtrip(dpy);
  wl_registry_destroy(reg);
  wl_display_disconnect(dpy);
  return found;
}

/* --- the process --- */

static void wm_spawn(SUPER *sv) {
  char dir[4096 + 8];
  snprintf(dir, sizeof dir, "%s/wm", sv->state_dir);
  ctui_wm_super_mkdir_p(dir);
  char config[4096 + 16];
  snprintf(config, sizeof config, "--config=%s", sv->config_path);
  /* ctui.log goes into the cwd */
  CTUI_WM_SPAWN s = {
      .argv = (const char *[]){sv->self_exe, "wm", config,
                               sv->verbosity & E_INF ? "-v" : NULL, NULL},
      .cwd = dir,
      .in = CTUI_WM_SPAWN_INHERIT,
      .out = CTUI_WM_SPAWN_INHERIT,
      .err = CTUI_WM_SPAWN_INHERIT};
  CTUI_WM_PROC p;
  pid_t pid = ctui_wm_spawn(&s, &p) == 0 ? p.pid : -1;
  sv->wm_pid = pid > 0 ? pid : 0;
  sv->wm_started_ms = ctui_wm_super_now_ms();
  sv->wm_respawn_at_ms = pid > 0 ? 0 : sv->wm_started_ms + 1000;
  ctui_logf(pid > 0 ? E_INF : E_ERR,
            "[CTUI_WM:SUPER] - river window manager started (pid %d) @ tick "
            "%d\n",
            (int)pid, ctui_tick_advance());
}

/* until the WM said hello (it has bound river's layer shell by then: before
 * that, river closes every layer surface, i.e. the zones), or it died, or
 * WM_HELLO_MS */
static void wm_await(SUPER *sv) {
  long until = ctui_wm_super_now_ms() + WM_HELLO_MS;
  while (sv->wm_pid > 0 && ctui_wm_hub_count(sv->hub, "wm") == 0) {
    long left = until - ctui_wm_super_now_ms();
    if (left <= 0) {
      ctui_logf(E_WRN, "[CTUI_WM:SUPER] - the window manager hasn't said "
                       "hello yet; starting the zones anyway\n");
      return;
    }
    struct pollfd pfds[CTUI_WM_HUB_MAX_CLIENTS + 1];
    int n = ctui_wm_hub_prepare(sv->hub, pfds, CTUI_WM_HUB_MAX_CLIENTS + 1);
    if (poll(pfds, (nfds_t)n, left < 50 ? (int)left : 50) > 0) {
      ctui_wm_hub_dispatch(sv->hub, pfds, n);
    }
    int status;
    if (waitpid(sv->wm_pid, &status, WNOHANG) == sv->wm_pid) {
      ctui_wm_super_wm_reaped(sv, sv->wm_pid, status);
      return;
    }
  }
}

int ctui_wm_super_wm_reaped(SUPER *sv, pid_t pid, int status) {
  if (pid != sv->wm_pid || pid <= 0) {
    return 0;
  }
  long now = ctui_wm_super_now_ms();
  if (now - sv->wm_started_ms > WM_STABLE_MS) {
    sv->wm_crashes = 0;
  }
  long backoff = 500L << (sv->wm_crashes < 5 ? sv->wm_crashes : 5);
  if (backoff > WM_BACKOFF_MAX_MS) {
    backoff = WM_BACKOFF_MAX_MS;
  }
  sv->wm_crashes++;
  sv->wm_pid = 0;
  /* a stop we asked for (a re-exec's restart) comes back at once */
  if (sv->wm_restart) {
    sv->wm_restart = 0;
    backoff = 0;
    sv->wm_crashes = 0;
  }
  sv->wm_respawn_at_ms = sv->wm_wanted ? now + backoff : 0;
  ctui_logf(E_WRN,
            "[CTUI_WM:SUPER] - the window manager (pid %d) exited (%s %d)%s "
            "@ tick %d\n",
            (int)pid, WIFSIGNALED(status) ? "signal" : "status",
            WIFSIGNALED(status) ? WTERMSIG(status) : WEXITSTATUS(status),
            sv->wm_wanted ? ", restarting" : "", ctui_tick_advance());
  return 1;
}

long ctui_wm_super_wm_next_ms(const SUPER *sv, long now) {
  if (!sv->wm_respawn_at_ms) {
    return -1;
  }
  return sv->wm_respawn_at_ms > now ? sv->wm_respawn_at_ms - now : 0;
}

void ctui_wm_super_wm_tick(SUPER *sv, long now) {
  if (sv->wm_respawn_at_ms && now >= sv->wm_respawn_at_ms && sv->wm_wanted &&
      sv->wm_pid <= 0) {
    wm_spawn(sv);
  }
}

void ctui_wm_super_wm_stop(SUPER *sv) {
  sv->wm_wanted = 0;
  sv->wm_respawn_at_ms = 0;
  if (sv->wm_pid <= 0) {
    return;
  }
  kill(sv->wm_pid, SIGTERM);
  for (int i = 0; i < 100; i++) {
    if (waitpid(sv->wm_pid, NULL, WNOHANG) == sv->wm_pid) {
      sv->wm_pid = 0;
      return;
    }
    nanosleep(&(struct timespec){.tv_nsec = 20000000}, NULL);
  }
  kill(sv->wm_pid, SIGKILL);
  waitpid(sv->wm_pid, NULL, 0);
  sv->wm_pid = 0;
}

void ctui_wm_super_wm_upgrade(SUPER *sv) {
  if (sv->wm_pid > 0) {
    sv->wm_restart = 1;
    kill(sv->wm_pid, SIGTERM);
  }
}

void ctui_wm_super_wm_reload(SUPER *sv) {
  if (sv->wm_pid > 0) {
    kill(sv->wm_pid, SIGHUP);
  }
}

/* --- the window list's backend --- */

static int wm_command(void *impl, const char *action, const char *id) {
  SUPER *sv = impl;
  if (ctui_wm_hub_count(sv->hub, "wm") == 0) {
    return -1;
  }
  CTUI_BUF b = {0};
  ctui_buf_printf(&b, "{\"wm\":");
  ctui_json_quote(&b, action);
  ctui_buf_printf(&b, ",\"id\":");
  ctui_json_quote(&b, id);
  ctui_buf_printf(&b, "}");
  ctui_wm_hub_broadcast(sv->hub, "wm", b.s);
  free(b.s);
  return 0;
}

static int wm_place(void *impl, const char *id, const char *output, int x,
                    int y, int w, int h) {
  SUPER *sv = impl;
  if (ctui_wm_hub_count(sv->hub, "wm") == 0) {
    return -1;
  }
  CTUI_BUF b = {0};
  ctui_buf_printf(&b, "{\"wm\":\"place\",\"id\":");
  ctui_json_quote(&b, id);
  ctui_buf_printf(&b, ",\"output\":");
  ctui_json_quote(&b, output);
  ctui_buf_printf(&b, ",\"x\":%d,\"y\":%d,\"w\":%d,\"h\":%d}", x, y, w, h);
  ctui_wm_hub_broadcast(sv->hub, "wm", b.s);
  free(b.s);
  return 0;
}

static void wm_close(void *impl) { (void)impl; }

static const CTUI_WM_WINDOWS_BACKEND RIVER_BACKEND = {
    .name = "river",
    .command = wm_command,
    .place = wm_place,
    .close = wm_close,
};

int ctui_wm_super_wm_open(SUPER *sv) {
  sv->windows.backend = &RIVER_BACKEND;
  sv->windows.impl = sv;
  sv->wm_wanted = 1;
  if (sv->wm_pid <= 0) {
    wm_spawn(sv);
  }
  if (sv->wm_pid > 0) {
    wm_await(sv);
  }
  return 0;
}

void ctui_wm_super_wm_icons(SUPER *sv) {
  if (!sv->windows_on || sv->windows.backend != &RIVER_BACKEND ||
      ctui_wm_hub_count(sv->hub, "wm") == 0) {
    return;
  }
  for (int i = 0; i < sv->windows.count; i++) {
    CTUI_WM_WINDOW *w = &sv->windows.windows[i];
    const char *path = w->icon_path ? w->icon_path : "";
    if (w->wm_icon && strcmp(w->wm_icon, path) == 0) {
      continue;
    }
    CTUI_BUF b = {0};
    ctui_buf_printf(&b, "{\"wm\":\"icon\",\"id\":");
    ctui_json_quote(&b, w->id);
    ctui_buf_printf(&b, ",\"path\":");
    ctui_json_quote(&b, path);
    ctui_buf_printf(&b, "}");
    ctui_wm_hub_broadcast(sv->hub, "wm", b.s);
    free(b.s);
    free(w->wm_icon);
    w->wm_icon = strdup(path);
  }
}

void ctui_wm_super_wm_hub(SUPER *sv, int client, const CTUI_JSON *msg) {
  (void)client;
  if (!sv->windows_on || sv->windows.backend != &RIVER_BACKEND) {
    return;
  }
  if (!msg) {
    return; /* the list stays until a successor says hello */
  }
  if (ctui_json_get(msg, "hello")) {
    /* a restarted WM gets the windows from river in no particular order and
     * sends every one again: tell it which were minimized and which was
     * active first */
    for (int i = 0; i < sv->windows.count; i++) {
      if (sv->windows.windows[i].minimized) {
        wm_command(sv, "minimize", sv->windows.windows[i].id);
      }
    }
    if (sv->windows.active) {
      wm_command(sv, "activate", sv->windows.active);
    }
    ctui_wm_windows_reset(&sv->windows);
    ctui_wm_super_terminal_wm(sv, 1);
    ctui_wm_super_panes_wm(sv, 1);
    return;
  }
  ctui_wm_windows_event(&sv->windows, msg);
}
