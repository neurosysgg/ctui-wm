/* libvirt's event loop on ctui's (virtev.h). Each handle or timeout is a
 * slot of its own, holding the widget its ctui watch or timer runs on, so
 * a firing finds its slot through self. A removed slot stops at once; its
 * free callback runs later from a clean stack (a 0 ms reaper timer), as
 * libvirt asks: running it inside the remove deadlocks libvirt. */
#include "virtev.h"

#include <libvirt/libvirt.h>

#include <stdlib.h>

typedef struct {
  CTUI_WIDGET w; /* widget_data = the slot */
  int id;
  int timer; /* a timeout, else a handle */
  int fd, events;
  int timeout; /* ms, -1 = off */
  virEventHandleCallback hcb;
  virEventTimeoutCallback tcb;
  void *opaque;
  virFreeCallback ff;
  CTUI_IO_WATCH *watch;
  CTUI_TIMER *tick;
  int dead;
} SLOT;

/* the slots: libvirt's event callbacks (virEventRegisterImpl) carry no
 * context of the implementation's, so its one table is process-wide */
static struct {
  SLOT **slots;
  int count, cap, next_id;
  CTUI_WIDGET reaper_w;
  CTUI_TIMER *reaper;
} g_ev = {.next_id = 1};

static SLOT *slot_new(void) {
  if (g_ev.count == g_ev.cap) {
    int cap = g_ev.cap ? g_ev.cap * 2 : 16;
    SLOT **grown = realloc(g_ev.slots, (size_t)cap * sizeof *grown);

    if (!grown) {
      return NULL;
    }

    g_ev.slots = grown;
    g_ev.cap = cap;
  }

  SLOT *slot = calloc(1, sizeof *slot);
  if (!slot) {
    return NULL;
  }

  slot->w.widget_data = slot;
  slot->id = g_ev.next_id++;
  g_ev.slots[g_ev.count++] = slot;

  return slot;
}

static SLOT *slot_find(int id, int timer) {
  for (int i = 0; i < g_ev.count; i++) {
    if (g_ev.slots[i]->id == id && g_ev.slots[i]->timer == timer &&
        !g_ev.slots[i]->dead) {
      return g_ev.slots[i];
    }
  }

  return NULL;
}

/* the dead slots' free callbacks, then the slots */
static void reap(void) {
  int kept = 0;
  for (int i = 0; i < g_ev.count; i++) {
    SLOT *slot = g_ev.slots[i];
    if (!slot->dead) {
      g_ev.slots[kept++] = slot;
      continue;
    }

    if (slot->ff) {
      slot->ff(slot->opaque);
    }

    free(slot);
  }

  g_ev.count = kept;
}

static int on_reap(CTUI_WIDGET *self, CTUI_EVENT *event) {
  (void)self;
  (void)event;
  ctui_timer_cancel(g_ev.reaper);
  g_ev.reaper = NULL;
  reap();

  return 0;
}

static void slot_kill(SLOT *slot) {
  if (slot->watch) {
    ctui_io_unwatch(slot->watch);
    slot->watch = NULL;
  }

  if (slot->tick) {
    ctui_timer_cancel(slot->tick);
    slot->tick = NULL;
  }

  slot->dead = 1;
  if (!g_ev.reaper) {
    g_ev.reaper = ctui_timer_register(0, &g_ev.reaper_w, on_reap);
  }
}

/* --- handles --- */

static unsigned io_events(int events) {
  return (events & VIR_EVENT_HANDLE_READABLE ? CTUI_IO_READ : 0u) |
         (events & VIR_EVENT_HANDLE_WRITABLE ? CTUI_IO_WRITE : 0u);
}

static int on_io(CTUI_WIDGET *self, CTUI_EVENT *event) {
  SLOT *slot = self->widget_data;
  const CTUI_IO_EVENT_DATA *io = event->event_data;
  int events = (io->ready & CTUI_IO_READ ? VIR_EVENT_HANDLE_READABLE : 0) |
               (io->ready & CTUI_IO_WRITE ? VIR_EVENT_HANDLE_WRITABLE : 0);

  events &= slot->events;
  if (!slot->dead && events) {
    slot->hcb(slot->id, slot->fd, events, slot->opaque);
  }

  return 1;
}

static int add_handle(int fd, int events, virEventHandleCallback callback,
                      void *opaque, virFreeCallback free_fn) {
  SLOT *slot = slot_new();
  if (!slot) {
    return -1;
  }

  slot->fd = fd;
  slot->events = events;
  slot->hcb = callback;
  slot->opaque = opaque;
  slot->ff = free_fn;
  /* a watch needs a mask to start with: paused right after if empty */
  slot->watch = ctui_io_watch(fd, CTUI_IO_READ, &slot->w, on_io);

  if (!slot->watch) {
    slot->ff = NULL; /* failed: libvirt keeps its opaque */
    slot_kill(slot);
    return -1;
  }

  ctui_io_set_events(slot->watch, io_events(events));
  ctui_logf(E_DBG, "[CTUI_WM:VIRTEV] handle %d fd %d %d\n", slot->id, fd,
            events);
  return slot->id;
}

static void update_handle(int id, int events) {
  SLOT *slot = slot_find(id, 0);
  if (slot) {
    slot->events = events;
    ctui_io_set_events(slot->watch, io_events(events));
  }
}

static int remove_handle(int id) {
  SLOT *slot = slot_find(id, 0);
  if (!slot) {
    return -1;
  }

  slot_kill(slot);
  return 0;
}

/* --- timeouts --- */

static int on_tick(CTUI_WIDGET *self, CTUI_EVENT *event) {
  (void)event;
  SLOT *slot = self->widget_data;

  if (!slot->dead) {
    slot->tcb(slot->id, slot->opaque);
  }

  return 1;
}

static void arm(SLOT *slot, int timeout) {
  if (slot->tick) {
    ctui_timer_cancel(slot->tick);
    slot->tick = NULL;
  }

  slot->timeout = timeout;
  if (timeout >= 0) {
    slot->tick = ctui_timer_register(timeout, &slot->w, on_tick);
  }
}

static int add_timeout(int timeout, virEventTimeoutCallback callback,
                       void *opaque, virFreeCallback free_fn) {
  SLOT *slot = slot_new();
  if (!slot) {
    return -1;
  }

  slot->timer = 1;
  slot->tcb = callback;
  slot->opaque = opaque;
  slot->ff = free_fn;
  arm(slot, timeout);

  return slot->id;
}

static void update_timeout(int id, int timeout) {
  SLOT *slot = slot_find(id, 1);
  if (slot && timeout != slot->timeout) {
    arm(slot, timeout);
  }
}

static int remove_timeout(int id) {
  SLOT *slot = slot_find(id, 1);
  if (!slot) {
    return -1;
  }

  slot_kill(slot);
  return 0;
}

void ctui_wm_vms_event_init(void) {
  virEventRegisterImpl(add_handle, update_handle, remove_handle, add_timeout,
                       update_timeout, remove_timeout);
}

void ctui_wm_vms_event_free(void) {
  for (int i = 0; i < g_ev.count; i++) {
    if (!g_ev.slots[i]->dead) {
      slot_kill(g_ev.slots[i]);
    }
  }

  if (g_ev.reaper) {
    ctui_timer_cancel(g_ev.reaper);
    g_ev.reaper = NULL;
  }

  reap();
  free(g_ev.slots);
  g_ev.slots = NULL;
  g_ev.count = g_ev.cap = 0;
}
