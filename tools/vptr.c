/* tools/vptr: a left-button drag in a headless or nested compositor, for
 * testing what needs a real pointer (drag and drop, a click at a spot):
 * `vptr W H x1 y1 x2 y2 [steps] [ms]` moves to (x1,y1) (W x H: the output's
 * extents), presses, moves to (x2,y2) in steps ms apart, releases. The
 * same spot twice is a click; `vptr W H click x y [n] [left|middle|right]`
 * is n clicks there (2: a double click) with that button (left by
 * default), without the drag's pauses; `vptr W H move x y
 * [ms]` only moves there (a hover) and stays ms (default 1000) before
 * it goes, for a screenshot meanwhile (`grim -c` draws the cursor);
 * `vptr W H scroll x y n [ms]` turns the wheel n clicks there (negative:
 * up), ms apart (default 150). Needs
 * zwlr_virtual_pointer_v1 (sway, river, most wlroots compositors). */
#define _POSIX_C_SOURCE 200809L
#include "wlr-virtual-pointer-unstable-v1-client-protocol.h"
#include <linux/input-event-codes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <wayland-client.h>

static struct wl_seat *seat;
static struct zwlr_virtual_pointer_manager_v1 *mgr;
static void reg(void *ctx, struct wl_registry *registry, uint32_t name,
                const char *iface, uint32_t value) {
  (void)ctx;
  (void)value;

  if (!strcmp(iface, wl_seat_interface.name)) {
    seat = wl_registry_bind(registry, name, &wl_seat_interface, 1);
  }

  if (!strcmp(iface, zwlr_virtual_pointer_manager_v1_interface.name)) {
    mgr = wl_registry_bind(registry, name,
                           &zwlr_virtual_pointer_manager_v1_interface, 1);
  }
}
static void unreg(void *ctx, struct wl_registry *registry, uint32_t count) {
  (void)ctx;
  (void)registry;
  (void)count;
}
static const struct wl_registry_listener REGISTRY = {reg, unreg};
static uint32_t now(void) {
  struct timespec now;
  clock_gettime(CLOCK_MONOTONIC, &now);
  return (uint32_t)(now.tv_sec * 1000 + now.tv_nsec / 1000000);
}
static void nap(int ms) {
  struct timespec now = {ms / 1000, (ms % 1000) * 1000000L};
  nanosleep(&now, NULL);
}

int main(int argc, char **argv) {
  int hover = argc > 3 && !strcmp(argv[3], "move");
  int wheel = argc > 3 && !strcmp(argv[3], "scroll");
  int click = hover || wheel || (argc > 3 && !strcmp(argv[3], "click"));

  if (argc < (click ? 6 : 7)) {
    fprintf(stderr, "usage: vptr W H x1 y1 x2 y2 [steps] [ms]\n"
                    "       vptr W H click x y [n] [left|middle|right]\n"
                    "       vptr W H move x y [ms]\n"
                    "       vptr W H scroll x y n [ms]\n");
    return 2;
  }

  unsigned number = atoi(argv[1]);
  unsigned screen_h = atoi(argv[2]);
  int x1 = atoi(argv[3 + click]);
  int y1 = atoi(argv[4 + click]);
  int to_x = click ? x1 : atoi(argv[5]);
  int to_y = click ? y1 : atoi(argv[6]);
  int clicks = click && !hover ? (argc > 6 ? atoi(argv[6]) : 1) : 0;
  int apart = wheel && argc > 7 ? atoi(argv[7]) : 150;
  int hold = hover ? (argc > 6 ? atoi(argv[6]) : 1000) : 0;
  const char *which = click && !hover && argc > 7 ? argv[7] : "left";
  unsigned button = !strcmp(which, "right")    ? BTN_RIGHT
                    : !strcmp(which, "middle") ? BTN_MIDDLE
                                               : BTN_LEFT;
  int steps = argc > 7 ? atoi(argv[7]) : 20;
  int ms = argc > 8 ? atoi(argv[8]) : 30;
  struct wl_display *display = wl_display_connect(NULL);

  if (!display) {
    fprintf(stderr, "no display\n");
    return 1;
  }

  struct wl_registry *registry = wl_display_get_registry(display);
  wl_registry_add_listener(registry, &REGISTRY, NULL);
  wl_display_roundtrip(display);

  if (!mgr) {
    fprintf(stderr, "no virtual pointer manager\n");
    return 1;
  }

  struct zwlr_virtual_pointer_v1 *pointer =
      zwlr_virtual_pointer_manager_v1_create_virtual_pointer(mgr, seat);
#define MOVE(x, y)                                                             \
  do {                                                                         \
    zwlr_virtual_pointer_v1_motion_absolute(pointer, now(), (x), (y), number,  \
                                            screen_h);                         \
    zwlr_virtual_pointer_v1_frame(pointer);                                    \
    wl_display_flush(display);                                                 \
  } while (0)
  MOVE(x1 - 8, y1);
  nap(click ? 50 : 150);
  wl_display_roundtrip(display);
  MOVE(x1, y1);
  nap(click ? 150 : 400);
  wl_display_roundtrip(display);

  if (wheel) {
    for (int i = 0; i < (clicks < 0 ? -clicks : clicks); i++) {
      if (i) {
        nap(apart);
      }

      int dir = clicks < 0 ? -1 : 1;
      zwlr_virtual_pointer_v1_axis_source(pointer,
                                          WL_POINTER_AXIS_SOURCE_WHEEL);
      zwlr_virtual_pointer_v1_axis_discrete(pointer, now(),
                                            WL_POINTER_AXIS_VERTICAL_SCROLL,
                                            wl_fixed_from_int(15 * dir), dir);
      zwlr_virtual_pointer_v1_frame(pointer);
      wl_display_roundtrip(display);
    }

    nap(200);
    zwlr_virtual_pointer_v1_destroy(pointer);
    wl_display_roundtrip(display);

    return 0;
  }

  if (click) {
    /* 100 ms apart: well inside a double click's time (the WM's 400) */
    for (int i = 0; i < clicks; i++) {
      if (i) {
        nap(100);
      }

      zwlr_virtual_pointer_v1_button(pointer, now(), button,
                                     WL_POINTER_BUTTON_STATE_PRESSED);
      zwlr_virtual_pointer_v1_frame(pointer);
      wl_display_roundtrip(display);
      nap(30);
      zwlr_virtual_pointer_v1_button(pointer, now(), button,
                                     WL_POINTER_BUTTON_STATE_RELEASED);
      zwlr_virtual_pointer_v1_frame(pointer);
      wl_display_roundtrip(display);
    }

    nap(hover ? hold : 100);
    zwlr_virtual_pointer_v1_destroy(pointer);
    wl_display_roundtrip(display);

    return 0;
  }

  zwlr_virtual_pointer_v1_button(pointer, now(), BTN_LEFT,
                                 WL_POINTER_BUTTON_STATE_PRESSED);
  zwlr_virtual_pointer_v1_frame(pointer);
  wl_display_flush(display);
  nap(ms * 3);

  for (int i = 1; i <= steps; i++) {
    MOVE(x1 + (to_x - x1) * i / steps, y1 + (to_y - y1) * i / steps);
    nap(ms);
    wl_display_roundtrip(display);
  }

  nap(300);
  zwlr_virtual_pointer_v1_button(pointer, now(), BTN_LEFT,
                                 WL_POINTER_BUTTON_STATE_RELEASED);
  zwlr_virtual_pointer_v1_frame(pointer);
  wl_display_roundtrip(display);
  nap(200);
  zwlr_virtual_pointer_v1_destroy(pointer);
  wl_display_roundtrip(display);

  return 0;
}
