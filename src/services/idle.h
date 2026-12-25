#ifndef CTUI_WM_IDLE_H
#define CTUI_WM_IDLE_H

#include "base/bus.h"
#include "base/config.h"

#include <poll.h>
#include <sys/types.h>

/* What an idle session does, off KDE (powerdevil does it there; swayidle
 * elsewhere, which this replaces): run by the supervisor on a Wayland
 * connection of its own plus the system bus.
 *   - ext-idle-notify-v1: after "lock" seconds without input the screen
 *     locker runs, after "screen_off" the monitors go off
 *     (wlr-output-power-management-v1) until the next input, after
 *     "suspend" logind suspends. The compositor already holds these back
 *     for Wayland idle inhibitors (a fullscreen video); each also waits
 *     for logind's block inhibitors (BlockInhibited: "idle" for locking
 *     and the monitors, "sleep" for suspend) and for the user's own
 *     sleep/lock block (blocked()).
 *   - logind: "lock_before_sleep" holds a delay inhibitor, and on
 *     PrepareForSleep runs the locker and lets sleep go on once it has
 *     forked (swaylock -f) or after CTUI_WM_IDLE_LOCK_WAIT_MS. The
 *     session's Lock signal (`loginctl lock-session`) runs it too.
 * The locker runs once at a time; the supervisor hands its exit to
 * ctui_wm_idle_reaped(). Without a "lock_command" it is our own,
 * `self_exe lock --config=config_path --ready-fd=N`: the screen counts as
 * locked when it writes to the ready pipe (so sleep needn't wait for the
 * fallback), and if it dies after that without unlocking (exit 0) it is
 * run again at once, since the compositor keeps the session locked with
 * nothing to type into -- at most CTUI_WM_IDLE_RESTARTS times within
 * CTUI_WM_IDLE_RESTART_MS. */

#define CTUI_WM_IDLE_LOCK_WAIT_MS 3000
#define CTUI_WM_IDLE_RESTARTS 3
#define CTUI_WM_IDLE_RESTART_MS 10000

/* what an idle timeout does */
typedef enum {
  CTUI_WM_IDLE_LOCK,
  CTUI_WM_IDLE_SCREEN_OFF,
  CTUI_WM_IDLE_SUSPEND,
  CTUI_WM_IDLE_KINDS
} CTUI_WM_IDLE_KIND;

typedef struct CTUI_WM_IDLE CTUI_WM_IDLE;
struct CTUI_WM_IDLE {
  /* 1 while the user's own sleep/lock block is on (battery.h) */
  int (*blocked)(void *userdata);
  void *userdata;
  /* our own locker: this binary and the config it's given (kept across
   * ctui_wm_idle_open(), like the two above) */
  const char *self_exe, *config_path;

  /* internal */
  const char **lock_command; /* copied from the config */
  int lock_before_sleep;
  struct IDLE_WL *wl; /* the Wayland side, NULL without one */
  sd_bus *bus;        /* the system bus, NULL without one */
  sd_bus_slot *slots[3];
  char *session_path;            /* our logind session, for its Lock signal */
  int idled[CTUI_WM_IDLE_KINDS]; /* its timeout has passed, no input since */
  unsigned generation;           /* for replies that outlive a close */
  int delay_fd;                  /* the delay inhibitor, -1 = not held */
  long release_at; /* when the delay goes regardless (0: not due) */
  pid_t lock_pid;  /* the locker, while it runs */
  int own;         /* ...and it is ours */
  int ready_fd;    /* its ready pipe until it locks, -1 = none */
  int lock_ready;  /* it said the screen is locked */
  long restarts[CTUI_WM_IDLE_RESTARTS]; /* when it was last run again */
};

/* 1 if the action of kind may go ahead: not blocked by the user, nor by
 * logind's BlockInhibited ("sleep:idle:..."; NULL = unknown, no block) */
int ctui_wm_idle_allowed(CTUI_WM_IDLE_KIND kind, const char *block_inhibited,
                         int user_block);

/* starts following idleness per cfg (enabled). bus may be NULL (no logind
 * then); no Wayland compositor or none with ext-idle-notify-v1 is only
 * logged (then only logind's side runs). 0, or -1 (logged) if neither
 * side could start. */
int ctui_wm_idle_open(CTUI_WM_IDLE *idle, const CTUI_WM_IDLE_CFG *cfg,
                      sd_bus *bus);
/* turns the monitors back on if they're off, drops the delay inhibitor */
void ctui_wm_idle_close(CTUI_WM_IDLE *idle);

/* runs the locker now, unless it's running: 0, or -1 (logged) */
int ctui_wm_idle_lock(CTUI_WM_IDLE *idle);
/* the supervisor reaped pid (waitpid()'s status): 1 if it was the
 * locker */
int ctui_wm_idle_reaped(CTUI_WM_IDLE *idle, pid_t pid, int status);

/* the clock release_at and the main loop's now_ms are on (monotonic ms) */
long ctui_wm_idle_now_ms(void);

/* the main loop's side */
int ctui_wm_idle_prepare(CTUI_WM_IDLE *idle, struct pollfd *poll_fds);
void ctui_wm_idle_dispatch(CTUI_WM_IDLE *idle, const struct pollfd *poll_fds);
long ctui_wm_idle_next_ms(const CTUI_WM_IDLE *idle, long now_ms);
void ctui_wm_idle_tick(CTUI_WM_IDLE *idle, long now_ms);

#endif
