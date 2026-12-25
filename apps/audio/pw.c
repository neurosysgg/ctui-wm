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
  CTUI_WM_AUDIO_PW *player = data;
  atomic_fetch_add(&player->serial, 1);
}

static void on_core_error(void *data, uint32_t id, int seq, int res,
                          const char *message) {
  (void)seq;
  CTUI_WM_AUDIO_PW *player = &((PW *)data)->pw;

  if (id == PW_ID_CORE && res == -EPIPE) {
    atomic_store(&player->gone, 1);
  }

  ctui_logf(E_WRN, "[CTUI_WM:AUDIO] - PipeWire error on %u: %s\n", id,
            message ? message : "?");
}

static void on_core_done(void *data, uint32_t id, int seq) {
  PW *capture = (PW *)data;
  if (id == PW_ID_CORE && seq == capture->sync_seq) {
    capture->synced++;
    pw_thread_loop_signal(capture->pw.tl, 0);
  }
}

static const struct pw_core_events CORE_EVENTS = {
    PW_VERSION_CORE_EVENTS,
    .done = on_core_done,
    .error = on_core_error,
};

/* with the loop locked: a round trip, so what the server sent before it
 * (the globals, then what binding them brought) has been handled */
static void sync_wait(PW *capture) {
  capture->sync_seq = pw_core_sync(capture->pw.core, PW_ID_CORE, 0);
  int before = capture->synced;
  struct timespec abs;
  pw_thread_loop_get_time(capture->pw.tl, &abs,
                          (int64_t)SYNC_MS * SPA_NSEC_PER_MSEC);

  while (capture->synced == before && !atomic_load(&capture->pw.gone)) {
    if (pw_thread_loop_timed_wait_full(capture->pw.tl, &abs) != 0) {
      break;
    }
  }
}

CTUI_WM_AUDIO_PW *ctui_wm_audio_pw_new(char *err, size_t cap) {
  pw_init(NULL, NULL);
  PW *capture = calloc(1, sizeof *capture);

  if (!capture) {
    snprintf(err, cap, "out of memory");
    pw_deinit();
    return NULL;
  }

  CTUI_WM_AUDIO_PW *player = &capture->pw;
  player->tl = pw_thread_loop_new("ctui-audio", NULL);

  if (!player->tl) {
    snprintf(err, cap, "can't make PipeWire's loop");
    free(capture);
    pw_deinit();

    return NULL;
  }

  player->context =
      pw_context_new(pw_thread_loop_get_loop(player->tl), NULL, 0);
  if (!player->context || pw_thread_loop_start(player->tl) != 0) {
    snprintf(err, cap, "can't start PipeWire's loop");
    ctui_wm_audio_pw_free(player);
    return NULL;
  }

  pw_thread_loop_lock(player->tl);
  player->core = pw_context_connect(player->context, NULL, 0);

  if (player->core) {
    pw_core_add_listener(player->core, &capture->core_listener, &CORE_EVENTS,
                         capture);
    player->graph = ctui_wm_pw_graph_new(player->core, on_changed, player);
  }

  if (player->graph) {
    /* twice: the globals, then the nodes' info and the metadata's
     * properties their binding asked for */
    sync_wait(capture);
    sync_wait(capture);
  }

  pw_thread_loop_unlock(player->tl);
  if (!player->core || !player->graph) {
    snprintf(err, cap, "no PipeWire to talk to");
    ctui_wm_audio_pw_free(player);
    return NULL;
  }

  ctui_logf(E_INF, "[CTUI_WM:AUDIO] - connected to PipeWire @ tick %d\n",
            ctui_tick_advance());
  return player;
}

void ctui_wm_audio_pw_free(CTUI_WM_AUDIO_PW *player) {
  if (!player) {
    return;
  }

  PW *capture = (PW *)player;
  if (player->tl) {
    pw_thread_loop_lock(player->tl);
    ctui_wm_pw_graph_free(player->graph);

    if (player->core) {
      spa_hook_remove(&capture->core_listener);
      pw_core_disconnect(player->core);
    }

    pw_thread_loop_unlock(player->tl);
    pw_thread_loop_stop(player->tl);
  }

  if (player->context) {
    pw_context_destroy(player->context);
  }

  if (player->tl) {
    pw_thread_loop_destroy(player->tl);
  }

  free(capture);
  /* PipeWire's own state (its support plugins, the loaded modules) goes
   * too; the next pw_new() starts over */
  pw_deinit();
}

void ctui_wm_audio_pw_lock(CTUI_WM_AUDIO_PW *player) {
  pw_thread_loop_lock(player->tl);
}

void ctui_wm_audio_pw_unlock(CTUI_WM_AUDIO_PW *player) {
  pw_thread_loop_unlock(player->tl);
}

int ctui_wm_audio_pw_nodes(CTUI_WM_AUDIO_PW *player, CTUI_WM_PW_NODE *out,
                           int cap, char *def_sink, char *def_source,
                           int *rate) {
  pw_thread_loop_lock(player->tl);
  int count = ctui_wm_pw_graph_nodes(player->graph, out, cap);
  const char *text = ctui_wm_pw_graph_default(player->graph, 1);
  const char *msg = ctui_wm_pw_graph_default(player->graph, 0);

  snprintf(def_sink, 128, "%s", text ? text : "");
  snprintf(def_source, 128, "%s", msg ? msg : "");
  *rate = ctui_wm_pw_graph_rate(player->graph);
  pw_thread_loop_unlock(player->tl);

  return count;
}
