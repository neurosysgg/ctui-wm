/* clock_gettime() is POSIX, not C11 */
#define _POSIX_C_SOURCE 200809L

#include "bus.h"

#include "ctui.h"

#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

sd_bus *ctui_wm_bus_open(void) {
  sd_bus *bus = NULL;
  int r = sd_bus_open_user(&bus);
  if (r < 0) {
    ctui_logf(E_ERR, "[CTUI_WM:BUS] - no session bus: %s\n", strerror(-r));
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
  int r = sd_bus_open_system(&bus);
  if (r < 0) {
    ctui_logf(E_ERR, "[CTUI_WM:BUS] - no system bus: %s\n", strerror(-r));
    return NULL;
  }
  ctui_logf(E_INF, "[CTUI_WM:BUS] - on the system bus @ tick %d\n",
            ctui_tick_advance());
  return bus;
}

void ctui_wm_bus_prepare(sd_bus *bus, struct pollfd *pfd, long *timeout_ms) {
  pfd->fd = sd_bus_get_fd(bus);
  int events = sd_bus_get_events(bus);
  pfd->events = (short)(events < 0 ? POLLIN : events);
  pfd->revents = 0;

  uint64_t until;
  if (sd_bus_get_timeout(bus, &until) < 0 || until == UINT64_MAX) {
    return;
  }
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  uint64_t now = (uint64_t)ts.tv_sec * 1000000 + (uint64_t)ts.tv_nsec / 1000;
  /* round up, or poll() wakes a hair early and spins until it's due */
  long ms = until > now ? (long)((until - now + 999) / 1000) : 0;
  if (*timeout_ms < 0 || ms < *timeout_ms) {
    *timeout_ms = ms;
  }
}

void ctui_wm_bus_dispatch(sd_bus *bus) {
  int r;
  while ((r = sd_bus_process(bus, NULL)) > 0) {
  }
  if (r < 0) {
    ctui_logf(E_ERR, "[CTUI_WM:BUS] - processing failed: %s\n", strerror(-r));
  }
}

void ctui_wm_bus_close(sd_bus *bus) { sd_bus_flush_close_unref(bus); }
