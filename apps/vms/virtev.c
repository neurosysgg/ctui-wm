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
  SLOT *s = calloc(1, sizeof *s);
  if (!s) {
    return NULL;
  }
  s->w.widget_data = s;
  s->id = g_ev.next_id++;
  g_ev.slots[g_ev.count++] = s;
  return s;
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
    SLOT *s = g_ev.slots[i];
    if (!s->dead) {
      g_ev.slots[kept++] = s;
      continue;
    }
    if (s->ff) {
      s->ff(s->opaque);
    }
    free(s);
  }
  g_ev.count = kept;
}

static int on_reap(CTUI_WIDGET *self, CTUI_EVENT *ev) {
  (void)self;
  (void)ev;
  ctui_timer_cancel(g_ev.reaper);
  g_ev.reaper = NULL;
  reap();
  return 0;
}

static void slot_kill(SLOT *s) {
  if (s->watch) {
    ctui_io_unwatch(s->watch);
    s->watch = NULL;
  }
  if (s->tick) {
    ctui_timer_cancel(s->tick);
    s->tick = NULL;
  }
  s->dead = 1;
  if (!g_ev.reaper) {
    g_ev.reaper = ctui_timer_register(0, &g_ev.reaper_w, on_reap);
  }
}

/* --- handles --- */

static unsigned io_events(int events) {
  return (events & VIR_EVENT_HANDLE_READABLE ? CTUI_IO_READ : 0u) |
         (events & VIR_EVENT_HANDLE_WRITABLE ? CTUI_IO_WRITE : 0u);
}

static int on_io(CTUI_WIDGET *self, CTUI_EVENT *ev) {
  SLOT *s = self->widget_data;
  const CTUI_IO_EVENT_DATA *io = ev->event_data;
  int events = (io->ready & CTUI_IO_READ ? VIR_EVENT_HANDLE_READABLE : 0) |
               (io->ready & CTUI_IO_WRITE ? VIR_EVENT_HANDLE_WRITABLE : 0);
  events &= s->events;
  if (!s->dead && events) {
    s->hcb(s->id, s->fd, events, s->opaque);
  }
  return 1;
}

static int add_handle(int fd, int events, virEventHandleCallback cb,
                      void *opaque, virFreeCallback ff) {
  SLOT *s = slot_new();
  if (!s) {
    return -1;
  }
  s->fd = fd;
  s->events = events;
  s->hcb = cb;
  s->opaque = opaque;
  s->ff = ff;
  /* a watch needs a mask to start with: paused right after if empty */
  s->watch = ctui_io_watch(fd, CTUI_IO_READ, &s->w, on_io);
  if (!s->watch) {
    s->ff = NULL; /* failed: libvirt keeps its opaque */
    slot_kill(s);
    return -1;
  }
  ctui_io_set_events(s->watch, io_events(events));
  ctui_logf(E_DBG, "[CTUI_WM:VIRTEV] handle %d fd %d %d\n", s->id, fd, events);
  return s->id;
}

static void update_handle(int id, int events) {
  SLOT *s = slot_find(id, 0);
  if (s) {
    s->events = events;
    ctui_io_set_events(s->watch, io_events(events));
  }
}

static int remove_handle(int id) {
  SLOT *s = slot_find(id, 0);
  if (!s) {
    return -1;
  }
  slot_kill(s);
  return 0;
}

/* --- timeouts --- */

static int on_tick(CTUI_WIDGET *self, CTUI_EVENT *ev) {
  (void)ev;
  SLOT *s = self->widget_data;
  if (!s->dead) {
    s->tcb(s->id, s->opaque);
  }
  return 1;
}

static void arm(SLOT *s, int timeout) {
  if (s->tick) {
    ctui_timer_cancel(s->tick);
    s->tick = NULL;
  }
  s->timeout = timeout;
  if (timeout >= 0) {
    s->tick = ctui_timer_register(timeout, &s->w, on_tick);
  }
}

static int add_timeout(int timeout, virEventTimeoutCallback cb, void *opaque,
                       virFreeCallback ff) {
  SLOT *s = slot_new();
  if (!s) {
    return -1;
  }
  s->timer = 1;
  s->tcb = cb;
  s->opaque = opaque;
  s->ff = ff;
  arm(s, timeout);
  return s->id;
}

static void update_timeout(int id, int timeout) {
  SLOT *s = slot_find(id, 1);
  if (s && timeout != s->timeout) {
    arm(s, timeout);
  }
}

static int remove_timeout(int id) {
  SLOT *s = slot_find(id, 1);
  if (!s) {
    return -1;
  }
  slot_kill(s);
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
