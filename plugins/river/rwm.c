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
  } else {
    quit_flag = 1;
  }
}

long ctui_wm_rwm_now_ms(void) {
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return ts.tv_sec * 1000L + ts.tv_nsec / 1000000L;
}

void ctui_wm_rwm_set_str(char **field, const char *s) {
  free(*field);
  *field = s ? strdup(s) : NULL;
}

/* --- setup and the loop --- */

static void wm_unavailable(void *d, struct river_window_manager_v1 *m) {
  (void)m;
  RWM *r = d;
  ctui_logf(E_ERR, "[CTUI_WM:RIVER] - river has a window manager already\n");
  r->finished = 1;
}

static void wm_finished(void *d, struct river_window_manager_v1 *m) {
  (void)m;
  ((RWM *)d)->finished = 1;
}

static void wm_locked(void *d, struct river_window_manager_v1 *m) {
  (void)d, (void)m;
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

static void reg_global(void *d, struct wl_registry *reg, uint32_t name,
                       const char *iface, uint32_t version) {
  RWM *r = d;
  GLOBAL *grown =
      realloc(r->globals, (size_t)(r->global_count + 1) * sizeof *grown);
  if (grown) {
    r->globals = grown;
    GLOBAL *g = &r->globals[r->global_count++];
    g->name = name;
    g->version = version;
    snprintf(g->iface, sizeof g->iface, "%s", iface);
  }
  if (r->frames) {
    ctui_wm_rwm_frames_global(r->frames, reg, name, iface, version);
  }
  if (r->inputs) {
    ctui_wm_rwm_inputs_global(r->inputs, reg, name, iface, version);
  }
  if (strcmp(iface, river_window_manager_v1_interface.name) == 0 &&
      version >= 4) {
    r->wm = wl_registry_bind(reg, name, &river_window_manager_v1_interface,
                             version < 5 ? version : 5);
  } else if (strcmp(iface, river_xkb_bindings_v1_interface.name) == 0 &&
             version >= 2) {
    r->xkb = wl_registry_bind(reg, name, &river_xkb_bindings_v1_interface,
                              version < 3 ? version : 3);
  } else if (strcmp(iface, river_layer_shell_v1_interface.name) == 0) {
    r->ls = wl_registry_bind(reg, name, &river_layer_shell_v1_interface, 1);
  }
}

static void reg_global_remove(void *d, struct wl_registry *reg, uint32_t name) {
  (void)d, (void)reg, (void)name;
}

static const struct wl_registry_listener REGISTRY = {
    .global = reg_global,
    .global_remove = reg_global_remove,
};

static void reload(RWM *r) {
  char err[512];
  CTUI_WM_CONFIG *cfg = ctui_wm_config_load(r->config_path, err, sizeof err);
  if (!cfg) {
    ctui_logf(E_ERR, "[CTUI_WM:RIVER] - reload: %s\n", err);
    return;
  }
  CTUI_WM_RWM_RULES rules;
  if (ctui_wm_rwm_rules_load(cfg, &rules, err, sizeof err) != 0) {
    ctui_logf(E_ERR, "[CTUI_WM:RIVER] - reload: %s\n", err);
    ctui_wm_rwm_rules_free(&rules);
    ctui_wm_config_free(cfg);
    return;
  }
  /* the keys point into the old config: rebind before it goes */
  if (r->inputs) {
    ctui_wm_rwm_inputs_set(r->inputs, &rules.input);
  }
  ctui_wm_rwm_rules_free(&r->rules);
  r->rules = rules;
  if (r->own_cfg) {
    ctui_wm_config_free(r->own_cfg);
  }
  r->own_cfg = cfg;
  r->cfg = cfg;
  for (int i = 0; i < r->seat_count; i++) {
    r->seats[i]->rebind = 1;
  }
  for (int i = 0; i < r->win_count; i++) {
    r->wins[i]->border = -2;
    r->wins[i]->redecorate = 1; /* the rules' "frame" may have changed */
  }
  r->outputs_changed = r->restack = 1;
  river_window_manager_v1_manage_dirty(r->wm);
  ctui_logf(E_INF, "[CTUI_WM:RIVER] - config reloaded\n");
}

int ctui_wm_rwm_main(const CTUI_WM_CONFIG *cfg, const char *config_path) {
  static RWM rwm; /* the WM's state, one a process (big: not stacked) */
  RWM *r = &rwm;
  r->cfg = cfg;
  r->config_path = config_path;
  r->hub_fd = -1;
  r->layer_told = -1;
  char err[512];
  if (ctui_wm_rwm_rules_load(cfg, &r->rules, err, sizeof err) != 0) {
    fprintf(stderr, "ctui-wm wm: %s\n", err);
    ctui_logf(E_ERR, "[CTUI_WM:RIVER] - %s (defaults used)\n", err);
    ctui_wm_rwm_rules_free(&r->rules);
    ctui_wm_rwm_rules_load(NULL, &r->rules, err, sizeof err);
  }
  ssize_t n = readlink("/proc/self/exe", r->self_exe, sizeof r->self_exe - 1);
  r->self_exe[n > 0 ? n : 0] = '\0';

  r->display = wl_display_connect(NULL);
  if (!r->display) {
    fprintf(stderr, "ctui-wm wm: no Wayland compositor\n");
    return 1;
  }
  static const CTUI_WM_RWM_FRAME_CB FRAME_CB = {
      .press = ctui_wm_rwm_frame_pressed,
      .click = ctui_wm_rwm_frame_clicked,
      .menu = ctui_wm_rwm_frame_menu};
  r->frames = ctui_wm_rwm_frames_new(r->display, &FRAME_CB, r);
  if (!r->frames) {
    ctui_logf(E_WRN, "[CTUI_WM:RIVER] - no font: windows get no frames\n");
  }
  r->inputs = ctui_wm_rwm_inputs_new(&r->rules.input);
  r->registry = wl_display_get_registry(r->display);
  wl_registry_add_listener(r->registry, &REGISTRY, r);
  wl_display_roundtrip(r->display);
  if (!r->wm || !r->ls) {
    fprintf(stderr, "ctui-wm wm: the compositor isn't river 0.4 (no "
                    "river_window_manager_v1 v4 + river_layer_shell_v1)\n");
    wl_display_disconnect(r->display);
    return 1;
  }
  river_window_manager_v1_add_listener(r->wm, &WM, r);
  char instance[64];
  ctui_wm_rwm_instance(wl_display_get_fd(r->display), instance,
                       sizeof instance);
  ctui_wm_rwm_mem_load(RWM_MEMORY_FILE, instance, &r->memory);

  struct sigaction sa = {.sa_handler = on_signal};
  sigemptyset(&sa.sa_mask);
  sigaction(SIGTERM, &sa, NULL);
  sigaction(SIGINT, &sa, NULL);
  sigaction(SIGHUP, &sa, NULL);
  signal(SIGCHLD, SIG_IGN); /* ctui_wm_rwm_spawn()'s children reap themselves */
  signal(SIGPIPE, SIG_IGN);

  ctui_wm_rwm_hub_connect(r);
  ctui_logf(E_INF, "[CTUI_WM:RIVER] - window manager up\n");
  int rc = 0;
  while (!r->finished && !quit_flag) {
    if (reload_flag) {
      reload_flag = 0;
      reload(r);
    }
    while (wl_display_prepare_read(r->display) != 0) {
      if (wl_display_dispatch_pending(r->display) < 0) {
        rc = 1;
        goto done;
      }
    }
    wl_display_flush(r->display);
    struct pollfd pfd[2] = {
        {.fd = wl_display_get_fd(r->display), .events = POLLIN},
        {.fd = r->hub_fd, .events = POLLIN},
    };
    long wait = -1;
    if (r->hub_fd < 0) {
      wait = r->hub_retry_at - ctui_wm_rwm_now_ms();
      wait = wait < 0 ? 0 : wait;
    }
    int got = poll(pfd, r->hub_fd >= 0 ? 2 : 1, (int)wait);
    if (got < 0) {
      wl_display_cancel_read(r->display);
      if (errno == EINTR) {
        continue;
      }
      rc = 1;
      break;
    }
    if (pfd[0].revents & (POLLIN | POLLERR | POLLHUP)) {
      if (wl_display_read_events(r->display) < 0) {
        ctui_logf(E_ERR, "[CTUI_WM:RIVER] - lost the compositor\n");
        rc = 1;
        break;
      }
    } else {
      wl_display_cancel_read(r->display);
    }
    if (wl_display_dispatch_pending(r->display) < 0) {
      ctui_logf(E_ERR, "[CTUI_WM:RIVER] - protocol error %d\n",
                wl_display_get_error(r->display));
      rc = 1;
      break;
    }
    if (r->hub_fd >= 0 && (pfd[1].revents & (POLLIN | POLLERR | POLLHUP))) {
      ctui_wm_rwm_hub_read(r);
    }
    if (r->hub_fd < 0 && ctui_wm_rwm_now_ms() >= r->hub_retry_at) {
      ctui_wm_rwm_hub_connect(r);
      if (r->hub_fd >= 0) {
        /* the fresh hub gets every window */
        river_window_manager_v1_manage_dirty(r->wm);
      }
    }
  }
done:
  ctui_logf(E_INF, "[CTUI_WM:RIVER] - window manager down\n");
  ctui_wm_rwm_hub_close(r);
  for (int i = 0; i < r->win_count; i++) {
    ctui_wm_rwm_frame_free(r->wins[i]->frame);
    r->wins[i]->frame = NULL;
  }
  ctui_wm_rwm_frames_free(r->frames);
  ctui_wm_rwm_inputs_free(r->inputs);
  wl_display_disconnect(r->display);
  ctui_wm_rwm_rules_free(&r->rules);
  ctui_wm_rwm_mem_clear(&r->memory);
  free(r->mem_saved);
  if (r->own_cfg) {
    ctui_wm_config_free(r->own_cfg);
  }
  return rc;
}
