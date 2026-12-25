/* clock_gettime() is POSIX, not C11 */
#define _POSIX_C_SOURCE 200809L

#include "base/bus.h"

#include "ctui.h"

#include <errno.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#ifndef CTUI_WM_BASU
#include <systemd/sd-login.h>
#endif

sd_bus *ctui_wm_bus_open(void) {
  sd_bus *bus = NULL;
  int rc = sd_bus_open_user(&bus);

  if (rc < 0) {
    ctui_logf(E_ERR, "[CTUI_WM:BUS] - no session bus: %s\n", strerror(-rc));
    return NULL;
  }

  const char *unique = NULL;
  sd_bus_get_unique_name(bus, &unique);
  ctui_logf(E_INF, "[CTUI_WM:BUS] - connected as %s @ tick %d\n",
            unique ? unique : "?", ctui_tick_advance());

  return bus;
}

sd_bus *ctui_wm_bus_open_system(void) {
  const char *which = getenv("CTUI_WM_SYSTEM_BUS");
  if (which && strcmp(which, "session") == 0) {
    ctui_log(E_WRN, "[CTUI_WM:BUS] - CTUI_WM_SYSTEM_BUS=session: system "
                    "services come from the session bus\n");
    return ctui_wm_bus_open();
  }

  sd_bus *bus = NULL;
  int rc = sd_bus_open_system(&bus);

  if (rc < 0) {
    ctui_logf(E_ERR, "[CTUI_WM:BUS] - no system bus: %s\n", strerror(-rc));
    return NULL;
  }

  ctui_logf(E_INF, "[CTUI_WM:BUS] - on the system bus @ tick %d\n",
            ctui_tick_advance());
  return bus;
}

void ctui_wm_bus_prepare(sd_bus *bus, struct pollfd *poll_fds,
                         long *timeout_ms) {
  poll_fds->fd = sd_bus_get_fd(bus);
  int events = sd_bus_get_events(bus);

  poll_fds->events = (short)(events < 0 ? POLLIN : events);
  poll_fds->revents = 0;

  uint64_t until;
  if (sd_bus_get_timeout(bus, &until) < 0 || until == UINT64_MAX) {
    return;
  }

  struct timespec now_ts;
  clock_gettime(CLOCK_MONOTONIC, &now_ts);

  uint64_t now =
      (uint64_t)now_ts.tv_sec * 1000000 + (uint64_t)now_ts.tv_nsec / 1000;
  /* round up, or poll() wakes a hair early and spins until it's due */
  long ms = until > now ? (long)((until - now + 999) / 1000) : 0;

  if (*timeout_ms < 0 || ms < *timeout_ms) {
    *timeout_ms = ms;
  }
}

void ctui_wm_bus_dispatch(sd_bus *bus) {
  int result;
  while ((result = sd_bus_process(bus, NULL)) > 0) {
  }

  if (result < 0) {
    ctui_logf(E_ERR, "[CTUI_WM:BUS] - processing failed: %s\n",
              strerror(-result));
  }
}

#ifdef CTUI_WM_BASU
#define LOGIND "org.freedesktop.login1"
#define LOGIND_PATH "/org/freedesktop/login1"

/* the Id of the session this process is in (GetSessionByPID), else the
 * user's Display session: sd-login's two answers, asked of logind */
static int logind_session(sd_bus *system, char **id) {
  sd_bus_error err = SD_BUS_ERROR_NULL;
  sd_bus_message *reply = NULL;
  const char *path = NULL;
  int r = sd_bus_call_method(system, LOGIND, LOGIND_PATH, LOGIND ".Manager",
                             "GetSessionByPID", &err, &reply, "u",
                             (uint32_t)getpid());

  if (r >= 0) {
    r = sd_bus_message_read(reply, "o", &path);
  }

  if (r >= 0) {
    r = sd_bus_get_property_string(system, LOGIND, path, LOGIND ".Session",
                                   "Id", &err, id);
  }

  sd_bus_message_unref(reply);
  sd_bus_error_free(&err);

  if (r >= 0) {
    return 0;
  }

  reply = NULL;
  r = sd_bus_call_method(system, LOGIND, LOGIND_PATH, LOGIND ".Manager",
                         "GetUser", &err, &reply, "u", (uint32_t)getuid());

  if (r >= 0) {
    r = sd_bus_message_read(reply, "o", &path);
  }

  sd_bus_message *display = NULL;
  const char *sid = NULL;

  if (r >= 0) {
    r = sd_bus_get_property(system, LOGIND, path, LOGIND ".User", "Display",
                            &err, &display, "(so)");
  }

  if (r >= 0) {
    r = sd_bus_message_read(display, "(so)", &sid, NULL);
  }

  if (r >= 0) {
    /* "" when the user has no graphical session */
    *id = sid && sid[0] ? strdup(sid) : NULL;
    r = *id ? 0 : -ENXIO;
  }

  sd_bus_message_unref(display);
  sd_bus_message_unref(reply);
  sd_bus_error_free(&err);

  return r;
}
#endif

int ctui_wm_bus_login_session(sd_bus *system, char **id) {
  *id = NULL;
#ifdef CTUI_WM_BASU
  return system ? logind_session(system, id) : -ENOTCONN;
#else
  (void)system;
  int rc = sd_pid_get_session(0, id);

  if (rc < 0) {
    rc = sd_uid_get_display(getuid(), id);
  }

  return rc;
#endif
}

void ctui_wm_bus_close(sd_bus *bus) { sd_bus_flush_close_unref(bus); }
