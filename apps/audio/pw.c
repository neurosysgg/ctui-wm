/* ctui-audio's PipeWire connection: a thread loop, the core, the graph */
/* PipeWire's headers use POSIX locale_t: not C11 */
#define _GNU_SOURCE

#include "pw.h"

#include "ctui.h"

#include <pipewire/pipewire.h>

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

/* how long connecting waits for the graph's first round (the registry's
 * globals, their info, the metadata) */
#define SYNC_MS 1000

typedef struct {
  CTUI_WM_AUDIO_PW pw;
  struct spa_hook core_listener;
  int sync_seq, synced;
} PW;

static void on_changed(void *data) {
  CTUI_WM_AUDIO_PW *pw = data;
  atomic_fetch_add(&pw->serial, 1);
}

static void on_core_error(void *data, uint32_t id, int seq, int res,
                          const char *message) {
  (void)seq;
  CTUI_WM_AUDIO_PW *pw = &((PW *)data)->pw;
  if (id == PW_ID_CORE && res == -EPIPE) {
    atomic_store(&pw->gone, 1);
  }
  ctui_logf(E_WRN, "[CTUI_WM:AUDIO] - PipeWire error on %u: %s\n", id,
            message ? message : "?");
}

static void on_core_done(void *data, uint32_t id, int seq) {
  PW *p = (PW *)data;
  if (id == PW_ID_CORE && seq == p->sync_seq) {
    p->synced++;
    pw_thread_loop_signal(p->pw.tl, 0);
  }
}

static const struct pw_core_events CORE_EVENTS = {
    PW_VERSION_CORE_EVENTS,
    .done = on_core_done,
    .error = on_core_error,
};

/* with the loop locked: a round trip, so what the server sent before it
 * (the globals, then what binding them brought) has been handled */
static void sync_wait(PW *p) {
  p->sync_seq = pw_core_sync(p->pw.core, PW_ID_CORE, 0);
  int before = p->synced;
  struct timespec abs;
  pw_thread_loop_get_time(p->pw.tl, &abs, (int64_t)SYNC_MS * SPA_NSEC_PER_MSEC);
  while (p->synced == before && !atomic_load(&p->pw.gone)) {
    if (pw_thread_loop_timed_wait_full(p->pw.tl, &abs) != 0) {
      break;
    }
  }
}

CTUI_WM_AUDIO_PW *ctui_wm_audio_pw_new(char *err, size_t cap) {
  pw_init(NULL, NULL);
  PW *p = calloc(1, sizeof *p);
  if (!p) {
    snprintf(err, cap, "out of memory");
    pw_deinit();
    return NULL;
  }
  CTUI_WM_AUDIO_PW *pw = &p->pw;
  pw->tl = pw_thread_loop_new("ctui-audio", NULL);
  if (!pw->tl) {
    snprintf(err, cap, "can't make PipeWire's loop");
    free(p);
    pw_deinit();
    return NULL;
  }
  pw->context = pw_context_new(pw_thread_loop_get_loop(pw->tl), NULL, 0);
  if (!pw->context || pw_thread_loop_start(pw->tl) != 0) {
    snprintf(err, cap, "can't start PipeWire's loop");
    ctui_wm_audio_pw_free(pw);
    return NULL;
  }
  pw_thread_loop_lock(pw->tl);
  pw->core = pw_context_connect(pw->context, NULL, 0);
  if (pw->core) {
    pw_core_add_listener(pw->core, &p->core_listener, &CORE_EVENTS, p);
    pw->graph = ctui_wm_pw_graph_new(pw->core, on_changed, pw);
  }
  if (pw->graph) {
    /* twice: the globals, then the nodes' info and the metadata's
     * properties their binding asked for */
    sync_wait(p);
    sync_wait(p);
  }
  pw_thread_loop_unlock(pw->tl);
  if (!pw->core || !pw->graph) {
    snprintf(err, cap, "no PipeWire to talk to");
    ctui_wm_audio_pw_free(pw);
    return NULL;
  }
  ctui_logf(E_INF, "[CTUI_WM:AUDIO] - connected to PipeWire @ tick %d\n",
            ctui_tick_advance());
  return pw;
}

void ctui_wm_audio_pw_free(CTUI_WM_AUDIO_PW *pw) {
  if (!pw) {
    return;
  }
  PW *p = (PW *)pw;
  if (pw->tl) {
    pw_thread_loop_lock(pw->tl);
    ctui_wm_pw_graph_free(pw->graph);
    if (pw->core) {
      spa_hook_remove(&p->core_listener);
      pw_core_disconnect(pw->core);
    }
    pw_thread_loop_unlock(pw->tl);
    pw_thread_loop_stop(pw->tl);
  }
  if (pw->context) {
    pw_context_destroy(pw->context);
  }
  if (pw->tl) {
    pw_thread_loop_destroy(pw->tl);
  }
  free(p);
  /* PipeWire's own state (its support plugins, the loaded modules) goes
   * too; the next pw_new() starts over */
  pw_deinit();
}

void ctui_wm_audio_pw_lock(CTUI_WM_AUDIO_PW *pw) {
  pw_thread_loop_lock(pw->tl);
}

void ctui_wm_audio_pw_unlock(CTUI_WM_AUDIO_PW *pw) {
  pw_thread_loop_unlock(pw->tl);
}

int ctui_wm_audio_pw_nodes(CTUI_WM_AUDIO_PW *pw, CTUI_WM_PW_NODE *out, int cap,
                           char *def_sink, char *def_source, int *rate) {
  pw_thread_loop_lock(pw->tl);
  int n = ctui_wm_pw_graph_nodes(pw->graph, out, cap);
  const char *s = ctui_wm_pw_graph_default(pw->graph, 1);
  const char *m = ctui_wm_pw_graph_default(pw->graph, 0);
  snprintf(def_sink, 128, "%s", s ? s : "");
  snprintf(def_source, 128, "%s", m ? m : "");
  *rate = ctui_wm_pw_graph_rate(pw->graph);
  pw_thread_loop_unlock(pw->tl);
  return n;
}
