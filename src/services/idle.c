/* fork/setsid/strdup, F_DUPFD_CLOEXEC */
#define _GNU_SOURCE

#include "services/idle.h"

#include "ext-idle-notify-v1-client-protocol.h"
#include "wlr-output-power-management-unstable-v1-client-protocol.h"

#include "ctui.h"

#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#include <wayland-client.h>

#define LOGIND "org.freedesktop.login1"
#define LOGIND_PATH "/org/freedesktop/login1"
#define LOGIND_MANAGER LOGIND ".Manager"

static const char *const KIND_NAMES[] = {"lock", "screen off", "suspend"};

long ctui_wm_idle_now_ms(void) {
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

int ctui_wm_idle_allowed(CTUI_WM_IDLE_KIND kind, const char *block_inhibited,
                         int user_block) {
  if (user_block) {
    return 0;
  }
  const char *what = kind == CTUI_WM_IDLE_SUSPEND ? "sleep" : "idle";
  size_t n = strlen(what);
  for (const char *p = block_inhibited; p && *p;) {
    size_t len = strcspn(p, ":");
    if (len == n && strncmp(p, what, n) == 0) {
      return 0;
    }
    p += len + (p[len] == ':');
  }
  return 1;
}

/* --- the Wayland side --- */

typedef struct OUT {
  struct wl_output *output;
  uint32_t global;
  struct zwlr_output_power_v1 *power; /* while switched off */
  struct OUT *next;
} OUT;

typedef struct IDLE_WL IDLE_WL;

typedef struct {
  IDLE_WL *wl;
  CTUI_WM_IDLE_KIND kind;
  struct ext_idle_notification_v1 *note;
} NOTE;

struct IDLE_WL {
  CTUI_WM_IDLE *w;
  struct wl_display *display;
  struct wl_registry *registry;
  struct wl_seat *seat;
  struct ext_idle_notifier_v1 *notifier;
  struct zwlr_output_power_manager_v1 *power;
  OUT *outputs;
  NOTE notes[CTUI_WM_IDLE_KINDS];
  int screen_off; /* we switched the monitors off */
  int reading;
};

static void power_mode(void *data, struct zwlr_output_power_v1 *p,
                       uint32_t mode) {
  (void)data, (void)p, (void)mode;
}

static void power_failed(void *data, struct zwlr_output_power_v1 *p) {
  OUT *o = data;
  if (o->power == p) {
    zwlr_output_power_v1_destroy(p);
    o->power = NULL;
  }
}

static const struct zwlr_output_power_v1_listener POWER_LISTENER = {
    .mode = power_mode, .failed = power_failed};

static void screen_power(IDLE_WL *wl, int on) {
  if (!wl->power || on == !wl->screen_off) {
    return;
  }
  wl->screen_off = !on;
  for (OUT *o = wl->outputs; o; o = o->next) {
    if (!on && !o->power) {
      o->power = zwlr_output_power_manager_v1_get_output_power(wl->power,
                                                                o->output);
      zwlr_output_power_v1_add_listener(o->power, &POWER_LISTENER, o);
    }
    if (o->power) {
      zwlr_output_power_v1_set_mode(o->power,
                                    on ? ZWLR_OUTPUT_POWER_V1_MODE_ON
                                       : ZWLR_OUTPUT_POWER_V1_MODE_OFF);
    }
    if (on && o->power) {
      zwlr_output_power_v1_destroy(o->power);
      o->power = NULL;
    }
  }
  wl_display_flush(wl->display);
  ctui_logf(E_INF, "[CTUI_WM:IDLE] - monitors %s @ tick %d\n",
            on ? "on" : "off", ctui_tick_advance());
}

/* --- acting, once logind says nothing blocks it --- */

typedef struct {
  CTUI_WM_IDLE *w;
  unsigned generation;
  CTUI_WM_IDLE_KIND kind;
} CALL;

static CALL *call(CTUI_WM_IDLE *w, CTUI_WM_IDLE_KIND kind) {
  CALL *c = malloc(sizeof *c);
  *c = (CALL){.w = w, .generation = w->generation, .kind = kind};
  return c;
}

static int live(const CALL *c) { return c->w->generation == c->generation; }

static void act(CTUI_WM_IDLE *w, CTUI_WM_IDLE_KIND kind) {
  ctui_logf(E_INF, "[CTUI_WM:IDLE] - idle: %s @ tick %d\n", KIND_NAMES[kind],
            ctui_tick_advance());
  if (kind == CTUI_WM_IDLE_LOCK) {
    ctui_wm_idle_lock(w);
  } else if (kind == CTUI_WM_IDLE_SCREEN_OFF) {
    if (w->wl) {
      screen_power(w->wl, 0);
    }
  } else if (w->bus) {
    int r = sd_bus_call_method_async(w->bus, NULL, LOGIND, LOGIND_PATH,
                                     LOGIND_MANAGER, "Suspend", NULL, NULL,
                                     "b", 0);
    if (r < 0) {
      ctui_logf(E_WRN, "[CTUI_WM:IDLE] - can't suspend: %s\n", strerror(-r));
    }
  }
}

static int inhibited_reply(sd_bus_message *m, void *userdata,
                           sd_bus_error *err) {
  (void)err;
  CALL *c = userdata;
  CTUI_WM_IDLE *w = c->w;
  const char *blocks = NULL;
  if (live(c) && w->idled[c->kind]) {
    if (sd_bus_message_get_error(m) ||
        sd_bus_message_read(m, "v", "s", &blocks) < 0) {
      blocks = NULL; /* unknown: nothing known to block it */
    }
    int user = w->blocked && w->blocked(w->userdata);
    if (ctui_wm_idle_allowed(c->kind, blocks, user)) {
      act(w, c->kind);
    } else {
      ctui_logf(E_INF, "[CTUI_WM:IDLE] - idle: %s held back (%s) @ tick %d\n",
                KIND_NAMES[c->kind], user ? "the sleep/lock block" : blocks,
                ctui_tick_advance());
    }
  }
  free(c);
  return 0;
}

static void idled(CTUI_WM_IDLE *w, CTUI_WM_IDLE_KIND kind) {
  w->idled[kind] = 1;
  if (!w->bus) {
    if (!(w->blocked && w->blocked(w->userdata))) {
      act(w, kind);
    }
    return;
  }
  CALL *c = call(w, kind);
  if (sd_bus_call_method_async(w->bus, NULL, LOGIND, LOGIND_PATH,
                               "org.freedesktop.DBus.Properties", "Get",
                               inhibited_reply, c, "ss", LOGIND_MANAGER,
                               "BlockInhibited") < 0) {
    free(c);
  }
}

static void note_idled(void *data, struct ext_idle_notification_v1 *n) {
  (void)n;
  NOTE *note = data;
  idled(note->wl->w, note->kind);
}

static void note_resumed(void *data, struct ext_idle_notification_v1 *n) {
  (void)n;
  NOTE *note = data;
  note->wl->w->idled[note->kind] = 0;
  if (note->kind == CTUI_WM_IDLE_SCREEN_OFF) {
    screen_power(note->wl, 1);
  }
}

static const struct ext_idle_notification_v1_listener NOTE_LISTENER = {
    .idled = note_idled, .resumed = note_resumed};

static void registry_global(void *data, struct wl_registry *reg,
                            uint32_t name, const char *iface,
                            uint32_t version) {
  IDLE_WL *wl = data;
  if (strcmp(iface, ext_idle_notifier_v1_interface.name) == 0) {
    wl->notifier =
        wl_registry_bind(reg, name, &ext_idle_notifier_v1_interface, 1);
  } else if (strcmp(iface, zwlr_output_power_manager_v1_interface.name) ==
             0) {
    wl->power = wl_registry_bind(reg, name,
                                 &zwlr_output_power_manager_v1_interface, 1);
  } else if (strcmp(iface, wl_seat_interface.name) == 0 && !wl->seat) {
    wl->seat = wl_registry_bind(reg, name, &wl_seat_interface, 1);
  } else if (strcmp(iface, wl_output_interface.name) == 0) {
    OUT *o = calloc(1, sizeof *o);
    o->global = name;
    o->output = wl_registry_bind(reg, name, &wl_output_interface, 1);
    o->next = wl->outputs;
    wl->outputs = o;
  }
  (void)version;
}

static void out_free(OUT *o) {
  if (o->power) {
    zwlr_output_power_v1_destroy(o->power);
  }
  wl_output_destroy(o->output);
  free(o);
}

static void registry_remove(void *data, struct wl_registry *reg,
                            uint32_t name) {
  (void)reg;
  IDLE_WL *wl = data;
  for (OUT **pp = &wl->outputs; *pp; pp = &(*pp)->next) {
    if ((*pp)->global == name) {
      OUT *o = *pp;
      *pp = o->next;
      out_free(o);
      return;
    }
  }
}

static const struct wl_registry_listener REGISTRY_LISTENER = {
    .global = registry_global, .global_remove = registry_remove};

static void wl_close(IDLE_WL *wl) {
  if (wl->reading) {
    wl_display_cancel_read(wl->display);
  }
  screen_power(wl, 1);
  for (int i = 0; i < CTUI_WM_IDLE_KINDS; i++) {
    if (wl->notes[i].note) {
      ext_idle_notification_v1_destroy(wl->notes[i].note);
    }
  }
  while (wl->outputs) {
    OUT *o = wl->outputs;
    wl->outputs = o->next;
    out_free(o);
  }
  if (wl->power) {
    zwlr_output_power_manager_v1_destroy(wl->power);
  }
  if (wl->notifier) {
    ext_idle_notifier_v1_destroy(wl->notifier);
  }
  if (wl->seat) {
    wl_seat_destroy(wl->seat);
  }
  wl_registry_destroy(wl->registry);
  wl_display_flush(wl->display);
  wl_display_disconnect(wl->display);
  free(wl);
}

static IDLE_WL *wl_open(CTUI_WM_IDLE *w, const CTUI_WM_IDLE_CFG *cfg) {
  struct wl_display *display = wl_display_connect(NULL);
  if (!display) {
    ctui_log(E_WRN, "[CTUI_WM:IDLE] - no Wayland compositor to talk to\n");
    return NULL;
  }
  IDLE_WL *wl = calloc(1, sizeof *wl);
  wl->w = w;
  wl->display = display;
  wl->registry = wl_display_get_registry(display);
  wl_registry_add_listener(wl->registry, &REGISTRY_LISTENER, wl);
  wl_display_roundtrip(display);
  if (!wl->notifier || !wl->seat) {
    ctui_logf(E_WRN, "[CTUI_WM:IDLE] - the compositor has no %s: no idle "
                     "timeouts\n",
              wl->seat ? "ext-idle-notify-v1" : "seat");
    wl_close(wl);
    return NULL;
  }
  if (!wl->power && cfg->screen_off_s) {
    ctui_log(E_WRN, "[CTUI_WM:IDLE] - the compositor has no "
                    "wlr-output-power-management: the monitors stay on\n");
  }
  int secs[] = {cfg->lock_s, cfg->screen_off_s, cfg->suspend_s};
  for (int i = 0; i < CTUI_WM_IDLE_KINDS; i++) {
    wl->notes[i] = (NOTE){.wl = wl, .kind = (CTUI_WM_IDLE_KIND)i};
    if (secs[i] > 0) {
      wl->notes[i].note = ext_idle_notifier_v1_get_idle_notification(
          wl->notifier, (uint32_t)secs[i] * 1000, wl->seat);
      ext_idle_notification_v1_add_listener(wl->notes[i].note,
                                            &NOTE_LISTENER, &wl->notes[i]);
    }
  }
  wl_display_flush(display);
  return wl;
}

/* --- the locker --- */

static void ready_close(CTUI_WM_IDLE *w) {
  if (w->ready_fd >= 0) {
    close(w->ready_fd);
    w->ready_fd = -1;
  }
}

int ctui_wm_idle_lock(CTUI_WM_IDLE *w) {
  if (w->lock_pid > 0) {
    return 0;
  }
  int own = !w->lock_command || !w->lock_command[0];
  if (own && !w->self_exe) {
    return -1;
  }
  int ready[2] = {-1, -1};
  if (own && pipe2(ready, O_CLOEXEC) != 0) {
    ctui_logf(E_ERR, "[CTUI_WM:IDLE] - no ready pipe: %s\n",
              strerror(errno));
    return -1;
  }
  pid_t pid = fork();
  if (pid < 0) {
    ctui_logf(E_ERR, "[CTUI_WM:IDLE] - can't fork the locker: %s\n",
              strerror(errno));
    if (own) {
      close(ready[0]);
      close(ready[1]);
    }
    return -1;
  }
  if (pid == 0) {
    setsid();
    sigset_t none;
    sigemptyset(&none);
    sigprocmask(SIG_SETMASK, &none, NULL);
    int null = open("/dev/null", O_RDWR);
    if (null >= 0) {
      dup2(null, 0);
    }
    if (own) {
      char config[4200], fd[32];
      snprintf(config, sizeof config, "--config=%s",
               w->config_path ? w->config_path : "");
      /* dup(): the copy isn't close-on-exec */
      snprintf(fd, sizeof fd, "--ready-fd=%d", dup(ready[1]));
      char *argv[5] = {(char *)w->self_exe, "lock"};
      int n = 2;
      if (w->config_path) {
        argv[n++] = config;
      }
      argv[n] = fd;
      execv(w->self_exe, argv);
    } else {
      execvp(w->lock_command[0], (char *const *)w->lock_command);
    }
    _exit(127);
  }
  w->lock_pid = pid;
  w->own = own;
  w->lock_ready = 0;
  ready_close(w);
  if (own) {
    close(ready[1]);
    fcntl(ready[0], F_SETFL, O_NONBLOCK);
    w->ready_fd = ready[0];
  }
  ctui_logf(E_INF, "[CTUI_WM:IDLE] - locking: %s (pid %d) @ tick %d\n",
            own ? "ctui-wm lock" : w->lock_command[0], (int)pid,
            ctui_tick_advance());
  return 0;
}

static void release_delay(CTUI_WM_IDLE *w) {
  if (w->delay_fd >= 0) {
    close(w->delay_fd);
    w->delay_fd = -1;
    ctui_logf(E_INF, "[CTUI_WM:IDLE] - sleep may go on @ tick %d\n",
              ctui_tick_advance());
  }
  w->release_at = 0;
}

/* our locker's ready pipe: a byte = locked, the end = it never will */
static void ready_check(CTUI_WM_IDLE *w) {
  char c;
  ssize_t n = w->ready_fd >= 0 ? read(w->ready_fd, &c, 1) : -1;
  if (n < 0) {
    return;
  }
  ready_close(w);
  if (n == 1) {
    w->lock_ready = 1;
    ctui_logf(E_INF, "[CTUI_WM:IDLE] - the screen is locked @ tick %d\n",
              ctui_tick_advance());
    if (w->release_at) {
      release_delay(w);
    }
  }
}

/* 1 if our locker may run again now: not CTUI_WM_IDLE_RESTARTS times
 * already within CTUI_WM_IDLE_RESTART_MS */
static int may_restart(CTUI_WM_IDLE *w, long now) {
  long oldest = w->restarts[0];
  for (int i = 1; i < CTUI_WM_IDLE_RESTARTS; i++) {
    oldest = w->restarts[i] < oldest ? w->restarts[i] : oldest;
  }
  if (oldest && now - oldest < CTUI_WM_IDLE_RESTART_MS) {
    return 0;
  }
  for (int i = 0; i < CTUI_WM_IDLE_RESTARTS; i++) {
    if (w->restarts[i] == oldest) {
      w->restarts[i] = now;
      break;
    }
  }
  return 1;
}

int ctui_wm_idle_reaped(CTUI_WM_IDLE *w, pid_t pid, int status) {
  if (pid <= 0 || pid != w->lock_pid) {
    return 0;
  }
  w->lock_pid = 0;
  if (!w->own) {
    /* a forking locker (swaylock -f) exits once the screen is locked */
    if (w->release_at) {
      release_delay(w);
    }
    return 1;
  }
  ready_check(w);
  ready_close(w);
  int clean = WIFEXITED(status) && WEXITSTATUS(status) == 0;
  if (clean || !w->lock_ready) {
    /* unlocked, or it never locked (no PAM service, no ext-session-lock) */
    ctui_logf(clean ? E_INF : E_WRN, "[CTUI_WM:IDLE] - %s @ tick %d\n",
              clean ? "unlocked" : "the locker gave up without locking",
              ctui_tick_advance());
    if (w->release_at) {
      release_delay(w);
    }
    return 1;
  }
  /* died while the session is locked: nothing takes the password */
  if (!may_restart(w, ctui_wm_idle_now_ms())) {
    ctui_log(E_ERR, "[CTUI_WM:IDLE] - the locker keeps dying: not running "
                    "it again (`ctui-wm lock` from a tty unlocks)\n");
    return 1;
  }
  ctui_logf(E_WRN, "[CTUI_WM:IDLE] - the locker died (%s %d) while "
                   "locked: again @ tick %d\n",
            WIFSIGNALED(status) ? "signal" : "status",
            WIFSIGNALED(status) ? WTERMSIG(status) : WEXITSTATUS(status),
            ctui_tick_advance());
  ctui_wm_idle_lock(w);
  return 1;
}

/* --- logind --- */

static int inhibit_reply(sd_bus_message *m, void *userdata,
                         sd_bus_error *err) {
  (void)err;
  CALL *c = userdata;
  CTUI_WM_IDLE *w = c->w;
  int fd;
  const sd_bus_error *e = sd_bus_message_get_error(m);
  if (!live(c)) {
  } else if (e) {
    ctui_logf(E_WRN, "[CTUI_WM:IDLE] - logind won't wait for the lock: %s\n",
              e->message);
  } else if (sd_bus_message_read(m, "h", &fd) >= 0 && w->delay_fd < 0) {
    w->delay_fd = fcntl(fd, F_DUPFD_CLOEXEC, 3);
  }
  free(c);
  return 0;
}

static void take_delay(CTUI_WM_IDLE *w) {
  if (!w->bus || !w->lock_before_sleep || w->delay_fd >= 0) {
    return;
  }
  CALL *c = call(w, CTUI_WM_IDLE_LOCK);
  if (sd_bus_call_method_async(w->bus, NULL, LOGIND, LOGIND_PATH,
                               LOGIND_MANAGER, "Inhibit", inhibit_reply, c,
                               "ssss", "sleep", "ctui-wm",
                               "Locking the screen first", "delay") < 0) {
    free(c);
  }
}

static int on_prepare_for_sleep(sd_bus_message *m, void *userdata,
                                sd_bus_error *err) {
  (void)err;
  CTUI_WM_IDLE *w = userdata;
  int going;
  if (sd_bus_message_read(m, "b", &going) < 0) {
    return 0;
  }
  if (!going) {
    ctui_logf(E_INF, "[CTUI_WM:IDLE] - back from sleep @ tick %d\n",
              ctui_tick_advance());
    if (w->wl) {
      screen_power(w->wl, 1);
    }
    take_delay(w);
    return 0;
  }
  if (!w->lock_before_sleep) {
    return 0;
  }
  int was_running = w->lock_pid > 0;
  if (ctui_wm_idle_lock(w) == 0 && !was_running) {
    w->release_at = ctui_wm_idle_now_ms() + CTUI_WM_IDLE_LOCK_WAIT_MS;
  } else {
    release_delay(w);
  }
  return 0;
}

static int on_lock(sd_bus_message *m, void *userdata, sd_bus_error *err) {
  (void)m, (void)err;
  ctui_log(E_INF, "[CTUI_WM:IDLE] - logind asks for a lock\n");
  ctui_wm_idle_lock(userdata);
  return 0;
}

static int session_reply(sd_bus_message *m, void *userdata,
                         sd_bus_error *err) {
  (void)err;
  CALL *c = userdata;
  CTUI_WM_IDLE *w = c->w;
  const char *path;
  if (live(c) && !sd_bus_message_get_error(m) &&
      sd_bus_message_read(m, "o", &path) >= 0) {
    free(w->session_path);
    w->session_path = strdup(path);
    sd_bus_match_signal(w->bus, &w->slots[1], LOGIND, path,
                        LOGIND ".Session", "Lock", on_lock, w);
  }
  free(c);
  return 0;
}

static int bus_open(CTUI_WM_IDLE *w, sd_bus *bus) {
  w->bus = sd_bus_ref(bus);
  int r = sd_bus_match_signal(bus, &w->slots[0], LOGIND, LOGIND_PATH,
                              LOGIND_MANAGER, "PrepareForSleep",
                              on_prepare_for_sleep, w);
  if (r < 0) {
    ctui_logf(E_WRN, "[CTUI_WM:IDLE] - can't follow logind: %s\n",
              strerror(-r));
    return -1;
  }
  take_delay(w);
  /* the graphical session of ours: the supervisor itself may run outside
   * it (a systemd user service) */
  char *session = NULL;
  if (ctui_wm_bus_login_session(bus, &session) < 0) {
    ctui_log(E_WRN, "[CTUI_WM:IDLE] - no logind session: `loginctl "
                    "lock-session` won't lock\n");
    return 0;
  }
  CALL *c = call(w, CTUI_WM_IDLE_LOCK);
  if (sd_bus_call_method_async(bus, NULL, LOGIND, LOGIND_PATH, LOGIND_MANAGER,
                               "GetSession", session_reply, c, "s",
                               session) < 0) {
    free(c);
  }
  free(session);
  return 0;
}

/* --- the lifecycle --- */

int ctui_wm_idle_open(CTUI_WM_IDLE *w, const CTUI_WM_IDLE_CFG *cfg,
                      sd_bus *bus) {
  int (*blocked)(void *) = w->blocked;
  void *userdata = w->userdata;
  const char *self_exe = w->self_exe, *config_path = w->config_path;
  unsigned generation = w->generation;
  /* a locker from before a close (a reload) is still ours to watch: it
   * gets run again if it dies while locked */
  CTUI_WM_IDLE was = *w;
  *w = (CTUI_WM_IDLE){.blocked = blocked,
                      .userdata = userdata,
                      .self_exe = self_exe,
                      .config_path = config_path,
                      .generation = generation,
                      .delay_fd = -1,
                      .ready_fd = -1,
                      .lock_before_sleep = cfg->lock_before_sleep};
  if (was.lock_pid > 0) {
    w->lock_pid = was.lock_pid;
    w->own = was.own;
    w->ready_fd = was.ready_fd;
    w->lock_ready = was.lock_ready;
    memcpy(w->restarts, was.restarts, sizeof w->restarts);
  }
  int n = 0;
  while (cfg->lock_command && cfg->lock_command[n]) {
    n++;
  }
  w->lock_command = calloc((size_t)n + 1, sizeof *w->lock_command);
  for (int i = 0; i < n; i++) {
    w->lock_command[i] = strdup(cfg->lock_command[i]);
  }
  w->wl = wl_open(w, cfg);
  int bus_ok = bus && bus_open(w, bus) == 0;
  if (!w->wl && !bus_ok) {
    ctui_wm_idle_close(w);
    return -1;
  }
  ctui_logf(E_INF,
            "[CTUI_WM:IDLE] - lock %ds, monitors off %ds, suspend %ds, "
            "lock before sleep %s%s @ tick %d\n",
            cfg->lock_s, cfg->screen_off_s, cfg->suspend_s,
            cfg->lock_before_sleep ? "on" : "off",
            w->wl ? "" : " (no idle timeouts)", ctui_tick_advance());
  return 0;
}

void ctui_wm_idle_close(CTUI_WM_IDLE *w) {
  w->generation++;
  if (w->wl) {
    wl_close(w->wl);
    w->wl = NULL;
  }
  release_delay(w);
  for (int i = 0; i < 3; i++) {
    w->slots[i] = sd_bus_slot_unref(w->slots[i]);
  }
  w->bus = sd_bus_unref(w->bus);
  free(w->session_path);
  w->session_path = NULL;
  for (int i = 0; w->lock_command && w->lock_command[i]; i++) {
    free((char *)w->lock_command[i]);
  }
  free(w->lock_command);
  w->lock_command = NULL;
  /* a running locker stays (it holds the screen), and so does what we
   * know of it: the next open takes it over */
  if (w->lock_pid <= 0) {
    ready_close(w);
  }
  memset(w->idled, 0, sizeof w->idled);
}

int ctui_wm_idle_prepare(CTUI_WM_IDLE *w, struct pollfd *pfd) {
  IDLE_WL *wl = w->wl;
  if (!wl) {
    return 0;
  }
  if (wl->reading) {
    wl_display_cancel_read(wl->display);
    wl->reading = 0;
  }
  while (wl_display_prepare_read(wl->display) != 0) {
    if (wl_display_dispatch_pending(wl->display) < 0) {
      goto lost;
    }
  }
  wl->reading = 1;
  wl_display_flush(wl->display);
  *pfd = (struct pollfd){.fd = wl_display_get_fd(wl->display),
                         .events = POLLIN};
  return 1;
lost:
  ctui_log(E_ERR, "[CTUI_WM:IDLE] - lost the compositor\n");
  wl_close(wl);
  w->wl = NULL;
  return 0;
}

void ctui_wm_idle_dispatch(CTUI_WM_IDLE *w, const struct pollfd *pfd) {
  IDLE_WL *wl = w->wl;
  if (!wl || !wl->reading) {
    return;
  }
  wl->reading = 0;
  int ok = pfd->revents ? wl_display_read_events(wl->display) == 0
                        : (wl_display_cancel_read(wl->display), 1);
  if (!ok || wl_display_dispatch_pending(wl->display) < 0) {
    ctui_log(E_ERR, "[CTUI_WM:IDLE] - lost the compositor\n");
    wl_close(wl);
    w->wl = NULL;
  }
}

/* the ready pipe is looked at this often until the locker locks: it's
 * a second or so, not worth a pollfd of its own */
#define READY_POLL_MS 100

long ctui_wm_idle_next_ms(const CTUI_WM_IDLE *w, long now_ms) {
  long next = -1;
  if (w->release_at) {
    next = w->release_at > now_ms ? w->release_at - now_ms : 0;
  }
  if (w->ready_fd >= 0 && (next < 0 || next > READY_POLL_MS)) {
    next = READY_POLL_MS;
  }
  return next;
}

void ctui_wm_idle_tick(CTUI_WM_IDLE *w, long now_ms) {
  ready_check(w);
  if (w->release_at && now_ms >= w->release_at) {
    ctui_log(E_WRN, "[CTUI_WM:IDLE] - the locker didn't fork in time; "
                    "letting sleep go on\n");
    release_delay(w);
  }
}
