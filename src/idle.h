#ifndef CTUI_WM_IDLE_H
#define CTUI_WM_IDLE_H

#include "config.h"

#include <poll.h>
#include <sys/types.h>
#include <systemd/sd-bus.h>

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
 * ctui_wm_idle_reaped(). */

#define CTUI_WM_IDLE_LOCK_WAIT_MS 3000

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

  /* internal */
  const char **lock_command; /* copied from the config */
  int lock_before_sleep;
  struct IDLE_WL *wl; /* the Wayland side, NULL without one */
  sd_bus *bus;        /* the system bus, NULL without one */
  sd_bus_slot *slots[3];
  char *session_path; /* our logind session, for its Lock signal */
  int idled[CTUI_WM_IDLE_KINDS]; /* its timeout has passed, no input since */
  unsigned generation;           /* for replies that outlive a close */
  int delay_fd;         /* the delay inhibitor, -1 = not held */
  long release_at;      /* when the delay goes regardless (0: not due) */
  pid_t lock_pid;       /* the locker, while it runs */
};

/* 1 if the action of kind may go ahead: not blocked by the user, nor by
 * logind's BlockInhibited ("sleep:idle:..."; NULL = unknown, no block) */
int ctui_wm_idle_allowed(CTUI_WM_IDLE_KIND kind, const char *block_inhibited,
                         int user_block);

/* starts following idleness per cfg (enabled). bus may be NULL (no logind
 * then); no Wayland compositor or none with ext-idle-notify-v1 is only
 * logged (then only logind's side runs). 0, or -1 (logged) if neither
 * side could start. */
int ctui_wm_idle_open(CTUI_WM_IDLE *w, const CTUI_WM_IDLE_CFG *cfg,
                      sd_bus *bus);
/* turns the monitors back on if they're off, drops the delay inhibitor */
void ctui_wm_idle_close(CTUI_WM_IDLE *w);

/* runs the locker now, unless it's running: 0, or -1 (logged) */
int ctui_wm_idle_lock(CTUI_WM_IDLE *w);
/* the supervisor reaped pid: 1 if it was the locker */
int ctui_wm_idle_reaped(CTUI_WM_IDLE *w, pid_t pid);

/* the clock release_at and the main loop's now_ms are on (monotonic ms) */
long ctui_wm_idle_now_ms(void);

/* the main loop's side */
int ctui_wm_idle_prepare(CTUI_WM_IDLE *w, struct pollfd *pfd);
void ctui_wm_idle_dispatch(CTUI_WM_IDLE *w, const struct pollfd *pfd);
long ctui_wm_idle_next_ms(const CTUI_WM_IDLE *w, long now_ms);
void ctui_wm_idle_tick(CTUI_WM_IDLE *w, long now_ms);

#endif
