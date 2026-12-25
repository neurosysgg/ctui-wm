/* fork/setsid/strdup, F_DUPFD_CLOEXEC */
#define _GNU_SOURCE

#include "services/idle.h"

#include "base/spawn.h"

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
  struct timespec now;
  clock_gettime(CLOCK_MONOTONIC, &now);
  return now.tv_sec * 1000 + now.tv_nsec / 1000000;
}

int ctui_wm_idle_allowed(CTUI_WM_IDLE_KIND kind, const char *block_inhibited,
                         int user_block) {
  if (user_block) {
    return 0;
  }

  const char *what = kind == CTUI_WM_IDLE_SUSPEND ? "sleep" : "idle";
  size_t text_len = strlen(what);

  for (const char *cur = block_inhibited; cur && *cur;) {
    size_t len = strcspn(cur, ":");
    if (len == text_len && strncmp(cur, what, text_len) == 0) {
      return 0;
    }

    cur += len + (cur[len] == ':');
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

static void power_mode(void *data, struct zwlr_output_power_v1 *power,
                       uint32_t mode) {
  (void)data, (void)power, (void)mode;
}

static void power_failed(void *data,
                         struct zwlr_output_power_v1 *output_power) {
  OUT *out = data;
  if (out->power == output_power) {
    zwlr_output_power_v1_destroy(output_power);
    out->power = NULL;
  }
}

static const struct zwlr_output_power_v1_listener POWER_LISTENER = {
    .mode = power_mode, .failed = power_failed};

static void screen_power(IDLE_WL *idle_wl, int on) {
  if (!idle_wl->power || on == !idle_wl->screen_off) {
    return;
  }

  idle_wl->screen_off = !on;
  for (OUT *out = idle_wl->outputs; out; out = out->next) {
    if (!on && !out->power) {
      out->power = zwlr_output_power_manager_v1_get_output_power(idle_wl->power,
                                                                 out->output);
      zwlr_output_power_v1_add_listener(out->power, &POWER_LISTENER, out);
    }

    if (out->power) {
      zwlr_output_power_v1_set_mode(out->power,
                                    on ? ZWLR_OUTPUT_POWER_V1_MODE_ON
                                       : ZWLR_OUTPUT_POWER_V1_MODE_OFF);
    }

    if (on && out->power) {
      zwlr_output_power_v1_destroy(out->power);
      out->power = NULL;
    }
  }

  wl_display_flush(idle_wl->display);
  ctui_logf(E_INF, "[CTUI_WM:IDLE] - monitors %s @ tick %d\n",
            on ? "on" : "off", ctui_tick_advance());
}

/* --- acting, once logind says nothing blocks it --- */

typedef struct {
  CTUI_WM_IDLE *w;
  unsigned generation;
  CTUI_WM_IDLE_KIND kind;
} CALL;

static CALL *call(CTUI_WM_IDLE *idle, CTUI_WM_IDLE_KIND kind) {
  CALL *call = malloc(sizeof *call);
  *call = (CALL){.w = idle, .generation = idle->generation, .kind = kind};
  return call;
}

static int live(const CALL *call) {
  return call->w->generation == call->generation;
}

static void act(CTUI_WM_IDLE *idle, CTUI_WM_IDLE_KIND kind) {
  ctui_logf(E_INF, "[CTUI_WM:IDLE] - idle: %s @ tick %d\n", KIND_NAMES[kind],
            ctui_tick_advance());
  if (kind == CTUI_WM_IDLE_LOCK) {
    ctui_wm_idle_lock(idle);
  }

  else if (kind == CTUI_WM_IDLE_SCREEN_OFF) {
    if (idle->wl) {
      screen_power(idle->wl, 0);
    }
  }

  else if (idle->bus) {
    int rc =
        sd_bus_call_method_async(idle->bus, NULL, LOGIND, LOGIND_PATH,
                                 LOGIND_MANAGER, "Suspend", NULL, NULL, "b", 0);
    if (rc < 0) {
      ctui_logf(E_WRN, "[CTUI_WM:IDLE] - can't suspend: %s\n", strerror(-rc));
    }
  }
}

static int inhibited_reply(sd_bus_message *msg, void *userdata,
                           sd_bus_error *err) {
  (void)err;
  CALL *call = userdata;
  CTUI_WM_IDLE *idle = call->w;
  const char *blocks = NULL;

  if (live(call) && idle->idled[call->kind]) {
    if (sd_bus_message_get_error(msg) ||
        sd_bus_message_read(msg, "v", "s", &blocks) < 0) {
      blocks = NULL; /* unknown: nothing known to block it */
    }

    int user = idle->blocked && idle->blocked(idle->userdata);
    if (ctui_wm_idle_allowed(call->kind, blocks, user)) {
      act(idle, call->kind);
    }

    else {
      ctui_logf(E_INF, "[CTUI_WM:IDLE] - idle: %s held back (%s) @ tick %d\n",
                KIND_NAMES[call->kind], user ? "the sleep/lock block" : blocks,
                ctui_tick_advance());
    }
  }

  free(call);
  return 0;
}

static void idled(CTUI_WM_IDLE *idle, CTUI_WM_IDLE_KIND kind) {
  idle->idled[kind] = 1;
  if (!idle->bus) {
    if (!(idle->blocked && idle->blocked(idle->userdata))) {
      act(idle, kind);
    }

    return;
  }

  CALL *method_call = call(idle, kind);
  if (sd_bus_call_method_async(idle->bus, NULL, LOGIND, LOGIND_PATH,
                               "org.freedesktop.DBus.Properties", "Get",
                               inhibited_reply, method_call, "ss",
                               LOGIND_MANAGER, "BlockInhibited") < 0) {
    free(method_call);
  }
}

static void note_idled(void *data,
                       struct ext_idle_notification_v1 *notification) {
  (void)notification;
  NOTE *note = data;

  idled(note->wl->w, note->kind);
}

static void note_resumed(void *data,
                         struct ext_idle_notification_v1 *notification) {
  (void)notification;
  NOTE *note = data;

  note->wl->w->idled[note->kind] = 0;
  if (note->kind == CTUI_WM_IDLE_SCREEN_OFF) {
    screen_power(note->wl, 1);
  }
}

static const struct ext_idle_notification_v1_listener NOTE_LISTENER = {
    .idled = note_idled, .resumed = note_resumed};

static void registry_global(void *data, struct wl_registry *registry,
                            uint32_t name, const char *iface,
                            uint32_t version) {
  IDLE_WL *idle_wl = data;
  if (strcmp(iface, ext_idle_notifier_v1_interface.name) == 0) {
    idle_wl->notifier =
        wl_registry_bind(registry, name, &ext_idle_notifier_v1_interface, 1);
  }

  else if (strcmp(iface, zwlr_output_power_manager_v1_interface.name) == 0) {
    idle_wl->power = wl_registry_bind(
        registry, name, &zwlr_output_power_manager_v1_interface, 1);
  }

  else if (strcmp(iface, wl_seat_interface.name) == 0 && !idle_wl->seat) {
    idle_wl->seat = wl_registry_bind(registry, name, &wl_seat_interface, 1);
  }

  else if (strcmp(iface, wl_output_interface.name) == 0) {
    OUT *out = calloc(1, sizeof *out);
    out->global = name;
    out->output = wl_registry_bind(registry, name, &wl_output_interface, 1);
    out->next = idle_wl->outputs;
    idle_wl->outputs = out;
  }

  (void)version;
}

static void out_free(OUT *out) {
  if (out->power) {
    zwlr_output_power_v1_destroy(out->power);
  }

  wl_output_destroy(out->output);
  free(out);
}

static void registry_remove(void *data, struct wl_registry *registry,
                            uint32_t name) {
  (void)registry;
  IDLE_WL *idle_wl = data;

  for (OUT **link = &idle_wl->outputs; *link; link = &(*link)->next) {
    if ((*link)->global == name) {
      OUT *out = *link;
      *link = out->next;
      out_free(out);

      return;
    }
  }
}

static const struct wl_registry_listener REGISTRY_LISTENER = {
    .global = registry_global, .global_remove = registry_remove};

static void wl_close(IDLE_WL *idle_wl) {
  if (idle_wl->reading) {
    wl_display_cancel_read(idle_wl->display);
  }

  screen_power(idle_wl, 1);
  for (int i = 0; i < CTUI_WM_IDLE_KINDS; i++) {
    if (idle_wl->notes[i].note) {
      ext_idle_notification_v1_destroy(idle_wl->notes[i].note);
    }
  }

  while (idle_wl->outputs) {
    OUT *out = idle_wl->outputs;
    idle_wl->outputs = out->next;
    out_free(out);
  }

  if (idle_wl->power) {
    zwlr_output_power_manager_v1_destroy(idle_wl->power);
  }

  if (idle_wl->notifier) {
    ext_idle_notifier_v1_destroy(idle_wl->notifier);
  }

  if (idle_wl->seat) {
    wl_seat_destroy(idle_wl->seat);
  }

  wl_registry_destroy(idle_wl->registry);
  wl_display_flush(idle_wl->display);
  wl_display_disconnect(idle_wl->display);
  free(idle_wl);
}

static IDLE_WL *wl_open(CTUI_WM_IDLE *idle, const CTUI_WM_IDLE_CFG *cfg) {
  struct wl_display *display = wl_display_connect(NULL);
  if (!display) {
    ctui_log(E_WRN, "[CTUI_WM:IDLE] - no Wayland compositor to talk to\n");
    return NULL;
  }

  IDLE_WL *idle_wl = calloc(1, sizeof *idle_wl);
  idle_wl->w = idle;
  idle_wl->display = display;
  idle_wl->registry = wl_display_get_registry(display);
  wl_registry_add_listener(idle_wl->registry, &REGISTRY_LISTENER, idle_wl);
  wl_display_roundtrip(display);

  if (!idle_wl->notifier || !idle_wl->seat) {
    ctui_logf(E_WRN,
              "[CTUI_WM:IDLE] - the compositor has no %s: no idle "
              "timeouts\n",
              idle_wl->seat ? "ext-idle-notify-v1" : "seat");
    wl_close(idle_wl);
    return NULL;
  }

  if (!idle_wl->power && cfg->screen_off_s) {
    ctui_log(E_WRN, "[CTUI_WM:IDLE] - the compositor has no "
                    "wlr-output-power-management: the monitors stay on\n");
  }

  int secs[] = {cfg->lock_s, cfg->screen_off_s, cfg->suspend_s};
  for (int i = 0; i < CTUI_WM_IDLE_KINDS; i++) {
    idle_wl->notes[i] = (NOTE){.wl = idle_wl, .kind = (CTUI_WM_IDLE_KIND)i};
    if (secs[i] > 0) {
      idle_wl->notes[i].note = ext_idle_notifier_v1_get_idle_notification(
          idle_wl->notifier, (uint32_t)secs[i] * 1000, idle_wl->seat);
      ext_idle_notification_v1_add_listener(idle_wl->notes[i].note,
                                            &NOTE_LISTENER, &idle_wl->notes[i]);
    }
  }

  wl_display_flush(display);
  return idle_wl;
}

/* --- the locker --- */

static void ready_close(CTUI_WM_IDLE *idle) {
  if (idle->ready_fd >= 0) {
    close(idle->ready_fd);
    idle->ready_fd = -1;
  }
}

int ctui_wm_idle_lock(CTUI_WM_IDLE *idle) {
  if (idle->lock_pid > 0) {
    return 0;
  }

  int own = !idle->lock_command || !idle->lock_command[0];
  if (own && !idle->self_exe) {
    return -1;
  }

  int ready[2] = {-1, -1};
  if (own && pipe2(ready, O_CLOEXEC) != 0) {
    ctui_logf(E_ERR, "[CTUI_WM:IDLE] - no ready pipe: %s\n", strerror(errno));
    return -1;
  }

  char config[4200];
  snprintf(config, sizeof config, "--config=%s",
           idle->config_path ? idle->config_path : "");
  /* our locker gets the ready pipe as its fd 3 */
  const char *argv[5] = {idle->self_exe, "lock"};
  int count = 2;

  if (idle->config_path) {
    argv[count++] = config;
  }

  argv[count] = "--ready-fd=3";
  CTUI_WM_SPAWN spawn = {.argv = own ? argv
                                     : (const char *const *)idle->lock_command,
                         .out = CTUI_WM_SPAWN_INHERIT,
                         .err = CTUI_WM_SPAWN_INHERIT,
                         .pass_fd = own ? ready[1] : 0,
                         .flags = CTUI_WM_SPAWN_SESSION};
  CTUI_WM_PROC proc;

  if (ctui_wm_spawn(&spawn, &proc) != 0) {
    ctui_logf(E_ERR, "[CTUI_WM:IDLE] - can't start the locker: %s\n",
              strerror(errno));
    if (own) {
      close(ready[0]);
      close(ready[1]);
    }

    return -1;
  }

  pid_t pid = proc.pid;
  idle->lock_pid = pid;
  idle->own = own;
  idle->lock_ready = 0;
  ready_close(idle);

  if (own) {
    close(ready[1]);
    fcntl(ready[0], F_SETFL, O_NONBLOCK);
    idle->ready_fd = ready[0];
  }

  ctui_logf(E_INF, "[CTUI_WM:IDLE] - locking: %s (pid %d) @ tick %d\n",
            own ? "ctui-wm lock" : idle->lock_command[0], (int)pid,
            ctui_tick_advance());
  return 0;
}

static void release_delay(CTUI_WM_IDLE *idle) {
  if (idle->delay_fd >= 0) {
    close(idle->delay_fd);
    idle->delay_fd = -1;
    ctui_logf(E_INF, "[CTUI_WM:IDLE] - sleep may go on @ tick %d\n",
              ctui_tick_advance());
  }

  idle->release_at = 0;
}

/* our locker's ready pipe: a byte = locked, the end = it never will */
static void ready_check(CTUI_WM_IDLE *idle) {
  char ch;
  ssize_t got = idle->ready_fd >= 0 ? read(idle->ready_fd, &ch, 1) : -1;

  if (got < 0) {
    return;
  }

  ready_close(idle);
  if (got == 1) {
    idle->lock_ready = 1;
    ctui_logf(E_INF, "[CTUI_WM:IDLE] - the screen is locked @ tick %d\n",
              ctui_tick_advance());

    if (idle->release_at) {
      release_delay(idle);
    }
  }
}

/* 1 if our locker may run again now: not CTUI_WM_IDLE_RESTARTS times
 * already within CTUI_WM_IDLE_RESTART_MS */
static int may_restart(CTUI_WM_IDLE *idle, long now) {
  long oldest = idle->restarts[0];
  for (int i = 1; i < CTUI_WM_IDLE_RESTARTS; i++) {
    oldest = idle->restarts[i] < oldest ? idle->restarts[i] : oldest;
  }

  if (oldest && now - oldest < CTUI_WM_IDLE_RESTART_MS) {
    return 0;
  }

  for (int i = 0; i < CTUI_WM_IDLE_RESTARTS; i++) {
    if (idle->restarts[i] == oldest) {
      idle->restarts[i] = now;
      break;
    }
  }

  return 1;
}

int ctui_wm_idle_reaped(CTUI_WM_IDLE *idle, pid_t pid, int status) {
  if (pid <= 0 || pid != idle->lock_pid) {
    return 0;
  }

  idle->lock_pid = 0;
  if (!idle->own) {
    /* a forking locker (swaylock -f) exits once the screen is locked */
    if (idle->release_at) {
      release_delay(idle);
    }

    return 1;
  }

  ready_check(idle);
  ready_close(idle);
  int clean = WIFEXITED(status) && WEXITSTATUS(status) == 0;

  if (clean || !idle->lock_ready) {
    /* unlocked, or it never locked (no PAM service, no ext-session-lock) */
    ctui_logf(clean ? E_INF : E_WRN, "[CTUI_WM:IDLE] - %s @ tick %d\n",
              clean ? "unlocked" : "the locker gave up without locking",
              ctui_tick_advance());
    if (idle->release_at) {
      release_delay(idle);
    }

    return 1;
  }

  /* died while the session is locked: nothing takes the password */
  if (!may_restart(idle, ctui_wm_idle_now_ms())) {
    ctui_log(E_ERR, "[CTUI_WM:IDLE] - the locker keeps dying: not running "
                    "it again (`ctui-wm lock` from a tty unlocks)\n");
    return 1;
  }

  ctui_logf(E_WRN,
            "[CTUI_WM:IDLE] - the locker died (%s %d) while "
            "locked: again @ tick %d\n",
            WIFSIGNALED(status) ? "signal" : "status",
            WIFSIGNALED(status) ? WTERMSIG(status) : WEXITSTATUS(status),
            ctui_tick_advance());
  ctui_wm_idle_lock(idle);
  return 1;
}

/* --- logind --- */

static int inhibit_reply(sd_bus_message *msg, void *userdata,
                         sd_bus_error *err) {
  (void)err;
  CALL *call = userdata;
  CTUI_WM_IDLE *idle = call->w;
  int fd;
  const sd_bus_error *bus_err = sd_bus_message_get_error(msg);

  if (!live(call)) {
  }

  else if (bus_err) {
    ctui_logf(E_WRN, "[CTUI_WM:IDLE] - logind won't wait for the lock: %s\n",
              bus_err->message);
  }

  else if (sd_bus_message_read(msg, "h", &fd) >= 0 && idle->delay_fd < 0) {
    idle->delay_fd = fcntl(fd, F_DUPFD_CLOEXEC, 3);
  }

  free(call);
  return 0;
}

static void take_delay(CTUI_WM_IDLE *idle) {
  if (!idle->bus || !idle->lock_before_sleep || idle->delay_fd >= 0) {
    return;
  }

  CALL *method_call = call(idle, CTUI_WM_IDLE_LOCK);
  if (sd_bus_call_method_async(idle->bus, NULL, LOGIND, LOGIND_PATH,
                               LOGIND_MANAGER, "Inhibit", inhibit_reply,
                               method_call, "ssss", "sleep", "ctui-wm",
                               "Locking the screen first", "delay") < 0) {
    free(method_call);
  }
}

static int on_prepare_for_sleep(sd_bus_message *msg, void *userdata,
                                sd_bus_error *err) {
  (void)err;
  CTUI_WM_IDLE *idle = userdata;
  int going;

  if (sd_bus_message_read(msg, "b", &going) < 0) {
    return 0;
  }

  if (!going) {
    ctui_logf(E_INF, "[CTUI_WM:IDLE] - back from sleep @ tick %d\n",
              ctui_tick_advance());
    if (idle->wl) {
      screen_power(idle->wl, 1);
    }

    take_delay(idle);
    return 0;
  }

  if (!idle->lock_before_sleep) {
    return 0;
  }

  int was_running = idle->lock_pid > 0;
  if (ctui_wm_idle_lock(idle) == 0 && !was_running) {
    idle->release_at = ctui_wm_idle_now_ms() + CTUI_WM_IDLE_LOCK_WAIT_MS;
  }

  else {
    release_delay(idle);
  }

  return 0;
}

static int on_lock(sd_bus_message *msg, void *userdata, sd_bus_error *err) {
  (void)msg, (void)err;
  ctui_log(E_INF, "[CTUI_WM:IDLE] - logind asks for a lock\n");
  ctui_wm_idle_lock(userdata);

  return 0;
}

static int session_reply(sd_bus_message *msg, void *userdata,
                         sd_bus_error *err) {
  (void)err;
  CALL *call = userdata;
  CTUI_WM_IDLE *idle = call->w;
  const char *path;

  if (live(call) && !sd_bus_message_get_error(msg) &&
      sd_bus_message_read(msg, "o", &path) >= 0) {
    free(idle->session_path);
    idle->session_path = strdup(path);
    sd_bus_match_signal(idle->bus, &idle->slots[1], LOGIND, path,
                        LOGIND ".Session", "Lock", on_lock, idle);
  }

  free(call);
  return 0;
}

static int bus_open(CTUI_WM_IDLE *idle, sd_bus *bus) {
  idle->bus = sd_bus_ref(bus);
  int rc = sd_bus_match_signal(bus, &idle->slots[0], LOGIND, LOGIND_PATH,
                               LOGIND_MANAGER, "PrepareForSleep",
                               on_prepare_for_sleep, idle);

  if (rc < 0) {
    ctui_logf(E_WRN, "[CTUI_WM:IDLE] - can't follow logind: %s\n",
              strerror(-rc));
    return -1;
  }

  take_delay(idle);
  /* the graphical session of ours: the supervisor itself may run outside
   * it (a systemd user service) */
  char *session = NULL;

  if (ctui_wm_bus_login_session(bus, &session) < 0) {
    ctui_log(E_WRN, "[CTUI_WM:IDLE] - no logind session: `loginctl "
                    "lock-session` won't lock\n");
    return 0;
  }

  CALL *method_call = call(idle, CTUI_WM_IDLE_LOCK);
  if (sd_bus_call_method_async(bus, NULL, LOGIND, LOGIND_PATH, LOGIND_MANAGER,
                               "GetSession", session_reply, method_call, "s",
                               session) < 0) {
    free(method_call);
  }

  free(session);
  return 0;
}

/* --- the lifecycle --- */

int ctui_wm_idle_open(CTUI_WM_IDLE *idle, const CTUI_WM_IDLE_CFG *cfg,
                      sd_bus *bus) {
  int (*blocked)(void *) = idle->blocked;
  void *userdata = idle->userdata;
  const char *self_exe = idle->self_exe;
  const char *config_path = idle->config_path;
  unsigned generation = idle->generation;
  /* a locker from before a close (a reload) is still ours to watch: it
   * gets run again if it dies while locked */
  CTUI_WM_IDLE was = *idle;

  *idle = (CTUI_WM_IDLE){.blocked = blocked,
                         .userdata = userdata,
                         .self_exe = self_exe,
                         .config_path = config_path,
                         .generation = generation,
                         .delay_fd = -1,
                         .ready_fd = -1,
                         .lock_before_sleep = cfg->lock_before_sleep};
  if (was.lock_pid > 0) {
    idle->lock_pid = was.lock_pid;
    idle->own = was.own;
    idle->ready_fd = was.ready_fd;
    idle->lock_ready = was.lock_ready;
    memcpy(idle->restarts, was.restarts, sizeof idle->restarts);
  }

  int count = 0;
  while (cfg->lock_command && cfg->lock_command[count]) {
    count++;
  }

  idle->lock_command = calloc((size_t)count + 1, sizeof *idle->lock_command);
  for (int i = 0; i < count; i++) {
    idle->lock_command[i] = strdup(cfg->lock_command[i]);
  }

  idle->wl = wl_open(idle, cfg);
  int bus_ok = bus && bus_open(idle, bus) == 0;

  if (!idle->wl && !bus_ok) {
    ctui_wm_idle_close(idle);
    return -1;
  }

  ctui_logf(E_INF,
            "[CTUI_WM:IDLE] - lock %ds, monitors off %ds, suspend %ds, "
            "lock before sleep %s%s @ tick %d\n",
            cfg->lock_s, cfg->screen_off_s, cfg->suspend_s,
            cfg->lock_before_sleep ? "on" : "off",
            idle->wl ? "" : " (no idle timeouts)", ctui_tick_advance());
  return 0;
}

void ctui_wm_idle_close(CTUI_WM_IDLE *idle) {
  idle->generation++;
  if (idle->wl) {
    wl_close(idle->wl);
    idle->wl = NULL;
  }

  release_delay(idle);
  for (int i = 0; i < 3; i++) {
    idle->slots[i] = sd_bus_slot_unref(idle->slots[i]);
  }

  idle->bus = sd_bus_unref(idle->bus);
  free(idle->session_path);
  idle->session_path = NULL;

  for (int i = 0; idle->lock_command && idle->lock_command[i]; i++) {
    free((char *)idle->lock_command[i]);
  }

  free(idle->lock_command);
  idle->lock_command = NULL;

  /* a running locker stays (it holds the screen), and so does what we
   * know of it: the next open takes it over */
  if (idle->lock_pid <= 0) {
    ready_close(idle);
  }

  memset(idle->idled, 0, sizeof idle->idled);
}

int ctui_wm_idle_prepare(CTUI_WM_IDLE *idle, struct pollfd *poll_fds) {
  IDLE_WL *idle_wl = idle->wl;
  if (!idle_wl) {
    return 0;
  }

  if (idle_wl->reading) {
    wl_display_cancel_read(idle_wl->display);
    idle_wl->reading = 0;
  }

  while (wl_display_prepare_read(idle_wl->display) != 0) {
    if (wl_display_dispatch_pending(idle_wl->display) < 0) {
      goto lost;
    }
  }

  idle_wl->reading = 1;
  wl_display_flush(idle_wl->display);
  *poll_fds = (struct pollfd){.fd = wl_display_get_fd(idle_wl->display),
                              .events = POLLIN};
  return 1;
lost:
  ctui_log(E_ERR, "[CTUI_WM:IDLE] - lost the compositor\n");
  wl_close(idle_wl);
  idle->wl = NULL;

  return 0;
}

void ctui_wm_idle_dispatch(CTUI_WM_IDLE *idle, const struct pollfd *poll_fds) {
  IDLE_WL *idle_wl = idle->wl;
  if (!idle_wl || !idle_wl->reading) {
    return;
  }

  idle_wl->reading = 0;
  int ok = poll_fds->revents ? wl_display_read_events(idle_wl->display) == 0
                             : (wl_display_cancel_read(idle_wl->display), 1);

  if (!ok || wl_display_dispatch_pending(idle_wl->display) < 0) {
    ctui_log(E_ERR, "[CTUI_WM:IDLE] - lost the compositor\n");
    wl_close(idle_wl);
    idle->wl = NULL;
  }
}

/* the ready pipe is looked at this often until the locker locks: it's
 * a second or so, not worth a pollfd of its own */
#define READY_POLL_MS 100

long ctui_wm_idle_next_ms(const CTUI_WM_IDLE *idle, long now_ms) {
  long next = -1;
  if (idle->release_at) {
    next = idle->release_at > now_ms ? idle->release_at - now_ms : 0;
  }

  if (idle->ready_fd >= 0 && (next < 0 || next > READY_POLL_MS)) {
    next = READY_POLL_MS;
  }

  return next;
}

void ctui_wm_idle_tick(CTUI_WM_IDLE *idle, long now_ms) {
  ready_check(idle);
  if (idle->release_at && now_ms >= idle->release_at) {
    ctui_log(E_WRN, "[CTUI_WM:IDLE] - the locker didn't fork in time; "
                    "letting sleep go on\n");
    release_delay(idle);
  }
}
