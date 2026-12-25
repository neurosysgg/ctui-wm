/* The river window manager: its setup, the Wayland globals, the loop;
 * rwm_internal.h has its state, the files beside it the rest */

/* strdup(), sigaction(), readlink() are POSIX, not C11 */
#define _POSIX_C_SOURCE 200809L

#include "rwm_internal.h"

#include <errno.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

/* set by the signal handler (it has nothing else to reach) */
static volatile sig_atomic_t quit_flag, reload_flag;

static void on_signal(int sig) {
  if (sig == SIGHUP) {
    reload_flag = 1;
  }

  else {
    quit_flag = 1;
  }
}

long ctui_wm_rwm_now_ms(void) {
  struct timespec now;
  clock_gettime(CLOCK_MONOTONIC, &now);
  return now.tv_sec * 1000L + now.tv_nsec / 1000000L;
}

void ctui_wm_rwm_set_str(char **field, const char *text) {
  free(*field);
  *field = text ? strdup(text) : NULL;
}

/* --- setup and the loop --- */

static void wm_unavailable(void *ctx, struct river_window_manager_v1 *manager) {
  (void)manager;
  RWM *rwm = ctx;

  ctui_logf(E_ERR, "[CTUI_WM:RIVER] - river has a window manager already\n");
  rwm->finished = 1;
}

static void wm_finished(void *ctx, struct river_window_manager_v1 *manager) {
  (void)manager;
  ((RWM *)ctx)->finished = 1;
}

static void wm_locked(void *ctx, struct river_window_manager_v1 *manager) {
  (void)ctx, (void)manager;
}

static const struct river_window_manager_v1_listener WM = {
    .unavailable = wm_unavailable,
    .finished = wm_finished,
    .manage_start = ctui_wm_rwm_wm_manage_start,
    .render_start = ctui_wm_rwm_wm_render_start,
    .session_locked = wm_locked,
    .session_unlocked = wm_locked,
    .window = ctui_wm_rwm_wm_window,
    .output = ctui_wm_rwm_wm_output,
    .seat = ctui_wm_rwm_wm_seat,
};

static void reg_global(void *ctx, struct wl_registry *registry, uint32_t name,
                       const char *iface, uint32_t version) {
  RWM *rwm = ctx;
  GLOBAL *grown =
      realloc(rwm->globals, (size_t)(rwm->global_count + 1) * sizeof *grown);

  if (grown) {
    rwm->globals = grown;
    GLOBAL *global = &rwm->globals[rwm->global_count++];

    global->name = name;
    global->version = version;
    snprintf(global->iface, sizeof global->iface, "%s", iface);
  }

  if (rwm->frames) {
    ctui_wm_rwm_frames_global(rwm->frames, registry, name, iface, version);
  }

  if (rwm->inputs) {
    ctui_wm_rwm_inputs_global(rwm->inputs, registry, name, iface, version);
  }

  if (strcmp(iface, river_window_manager_v1_interface.name) == 0 &&
      version >= 4) {
    rwm->wm =
        wl_registry_bind(registry, name, &river_window_manager_v1_interface,
                         version < 5 ? version : 5);
  }

  else if (strcmp(iface, river_xkb_bindings_v1_interface.name) == 0 &&
           version >= 2) {
    rwm->xkb =
        wl_registry_bind(registry, name, &river_xkb_bindings_v1_interface,
                         version < 3 ? version : 3);
  }

  else if (strcmp(iface, river_layer_shell_v1_interface.name) == 0) {
    rwm->ls =
        wl_registry_bind(registry, name, &river_layer_shell_v1_interface, 1);
  }
}

static void reg_global_remove(void *ctx, struct wl_registry *registry,
                              uint32_t name) {
  (void)ctx, (void)registry, (void)name;
}

static const struct wl_registry_listener REGISTRY = {
    .global = reg_global,
    .global_remove = reg_global_remove,
};

static void reload(RWM *rwm) {
  char err[512];
  CTUI_WM_CONFIG *config =
      ctui_wm_config_load(rwm->config_path, err, sizeof err);

  if (!config) {
    ctui_logf(E_ERR, "[CTUI_WM:RIVER] - reload: %s\n", err);
    return;
  }

  CTUI_WM_RWM_RULES rules;
  if (ctui_wm_rwm_rules_load(config, &rules, err, sizeof err) != 0) {
    ctui_logf(E_ERR, "[CTUI_WM:RIVER] - reload: %s\n", err);
    ctui_wm_rwm_rules_free(&rules);
    ctui_wm_config_free(config);

    return;
  }

  /* the keys point into the old config: rebind before it goes */
  if (rwm->inputs) {
    ctui_wm_rwm_inputs_set(rwm->inputs, &rules.input);
  }

  ctui_wm_rwm_rules_free(&rwm->rules);
  rwm->rules = rules;

  if (rwm->own_cfg) {
    ctui_wm_config_free(rwm->own_cfg);
  }

  rwm->own_cfg = config;
  rwm->cfg = config;

  for (int i = 0; i < rwm->seat_count; i++) {
    rwm->seats[i]->rebind = 1;
  }

  for (int i = 0; i < rwm->win_count; i++) {
    rwm->wins[i]->border = -2;
    rwm->wins[i]->redecorate = 1; /* the rules' "frame" may have changed */
  }

  rwm->outputs_changed = rwm->restack = 1;
  river_window_manager_v1_manage_dirty(rwm->wm);
  ctui_logf(E_INF, "[CTUI_WM:RIVER] - config reloaded\n");
}

int ctui_wm_rwm_main(const CTUI_WM_CONFIG *config, const char *config_path) {
  static RWM rwm; /* the WM's state, one a process (big: not stacked) */
  RWM *manager = &rwm;

  manager->cfg = config;
  manager->config_path = config_path;
  manager->hub_fd = -1;
  manager->layer_told = -1;
  char err[512];

  if (ctui_wm_rwm_rules_load(config, &manager->rules, err, sizeof err) != 0) {
    fprintf(stderr, "ctui-wm wm: %s\n", err);
    ctui_logf(E_ERR, "[CTUI_WM:RIVER] - %s (defaults used)\n", err);
    ctui_wm_rwm_rules_free(&manager->rules);
    ctui_wm_rwm_rules_load(NULL, &manager->rules, err, sizeof err);
  }

  ssize_t got_len = readlink("/proc/self/exe", manager->self_exe,
                             sizeof manager->self_exe - 1);
  manager->self_exe[got_len > 0 ? got_len : 0] = '\0';

  manager->display = wl_display_connect(NULL);
  if (!manager->display) {
    fprintf(stderr, "ctui-wm wm: no Wayland compositor\n");
    return 1;
  }

  static const CTUI_WM_RWM_FRAME_CB FRAME_CB = {
      .press = ctui_wm_rwm_frame_pressed,
      .click = ctui_wm_rwm_frame_clicked,
      .menu = ctui_wm_rwm_frame_menu};
  manager->frames =
      ctui_wm_rwm_frames_new(manager->display, &FRAME_CB, manager);

  if (!manager->frames) {
    ctui_logf(E_WRN, "[CTUI_WM:RIVER] - no font: windows get no frames\n");
  }

  manager->inputs = ctui_wm_rwm_inputs_new(&manager->rules.input);
  manager->registry = wl_display_get_registry(manager->display);
  wl_registry_add_listener(manager->registry, &REGISTRY, manager);
  wl_display_roundtrip(manager->display);

  if (!manager->wm || !manager->ls) {
    fprintf(stderr, "ctui-wm wm: the compositor isn't river 0.4 (no "
                    "river_window_manager_v1 v4 + river_layer_shell_v1)\n");
    wl_display_disconnect(manager->display);
    return 1;
  }

  river_window_manager_v1_add_listener(manager->wm, &WM, manager);
  char instance[64];

  ctui_wm_rwm_instance(wl_display_get_fd(manager->display), instance,
                       sizeof instance);
  ctui_wm_rwm_mem_load(RWM_MEMORY_FILE, instance, &manager->memory);

  struct sigaction action = {.sa_handler = on_signal};
  sigemptyset(&action.sa_mask);
  sigaction(SIGTERM, &action, NULL);
  sigaction(SIGINT, &action, NULL);
  sigaction(SIGHUP, &action, NULL);
  signal(SIGCHLD, SIG_IGN); /* ctui_wm_rwm_spawn()'s children reap themselves */
  signal(SIGPIPE, SIG_IGN);

  ctui_wm_rwm_hub_connect(manager);
  ctui_logf(E_INF, "[CTUI_WM:RIVER] - window manager up\n");
  int rc = 0;

  while (!manager->finished && !quit_flag) {
    if (reload_flag) {
      reload_flag = 0;
      reload(manager);
    }

    while (wl_display_prepare_read(manager->display) != 0) {
      if (wl_display_dispatch_pending(manager->display) < 0) {
        rc = 1;
        goto done;
      }
    }

    wl_display_flush(manager->display);
    struct pollfd poll_fds[2] = {
        {.fd = wl_display_get_fd(manager->display), .events = POLLIN},
        {.fd = manager->hub_fd, .events = POLLIN},
    };
    long wait = -1;

    if (manager->hub_fd < 0) {
      wait = manager->hub_retry_at - ctui_wm_rwm_now_ms();
      wait = wait < 0 ? 0 : wait;
    }

    int got = poll(poll_fds, manager->hub_fd >= 0 ? 2 : 1, (int)wait);
    if (got < 0) {
      wl_display_cancel_read(manager->display);
      if (errno == EINTR) {
        continue;
      }

      rc = 1;
      break;
    }

    if (poll_fds[0].revents & (POLLIN | POLLERR | POLLHUP)) {
      if (wl_display_read_events(manager->display) < 0) {
        ctui_logf(E_ERR, "[CTUI_WM:RIVER] - lost the compositor\n");
        rc = 1;
        break;
      }
    }

    else {
      wl_display_cancel_read(manager->display);
    }

    if (wl_display_dispatch_pending(manager->display) < 0) {
      ctui_logf(E_ERR, "[CTUI_WM:RIVER] - protocol error %d\n",
                wl_display_get_error(manager->display));
      rc = 1;
      break;
    }

    if (manager->hub_fd >= 0 &&
        (poll_fds[1].revents & (POLLIN | POLLERR | POLLHUP))) {
      ctui_wm_rwm_hub_read(manager);
    }

    if (manager->hub_fd < 0 && ctui_wm_rwm_now_ms() >= manager->hub_retry_at) {
      ctui_wm_rwm_hub_connect(manager);
      if (manager->hub_fd >= 0) {
        /* the fresh hub gets every window */
        river_window_manager_v1_manage_dirty(manager->wm);
      }
    }
  }

done:
  ctui_logf(E_INF, "[CTUI_WM:RIVER] - window manager down\n");
  ctui_wm_rwm_hub_close(manager);

  for (int i = 0; i < manager->win_count; i++) {
    ctui_wm_rwm_frame_free(manager->wins[i]->frame);
    manager->wins[i]->frame = NULL;
  }

  ctui_wm_rwm_frames_free(manager->frames);
  ctui_wm_rwm_inputs_free(manager->inputs);
  wl_display_disconnect(manager->display);
  ctui_wm_rwm_rules_free(&manager->rules);
  ctui_wm_rwm_mem_clear(&manager->memory);
  free(manager->mem_saved);

  if (manager->own_cfg) {
    ctui_wm_config_free(manager->own_cfg);
  }

  return rc;
}
