/* ctui-photo's worker thread (photo_internal.h): the engine's slow work
 * (a filter on 36 MP takes seconds, a RAW opens in one) off the UI
 * thread. Jobs run one at a time in order; a finished one's done() runs on
 * the UI thread, woken through a pipe the run loop watches. */
#define _GNU_SOURCE

#include "photo_internal.h"

#include <fcntl.h>
#include <pthread.h>
#include <stdlib.h>
#include <unistd.h>

struct PHOTO_JOB {
  void (*fn)(void *arg, const int *cancel);
  void (*done)(void *arg);
  void *arg;
  int heavy;
  PHOTO_JOB *next;
};

static pthread_t g_thread;
static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t g_wake = PTHREAD_COND_INITIALIZER;
static PHOTO_JOB *g_queue, *g_finished; /* waiting / done, in order */
static PHOTO_JOB *g_running;
static int g_cancel, g_stop, g_started;
static int g_pipe[2] = {-1, -1};
static int g_heavy; /* heavy jobs queued or running (the UI's thread only) */
static CTUI_IO_WATCH *g_watch;

static void *worker(void *unused) {
  (void)unused;
  pthread_mutex_lock(&g_lock);
  for (;;) {
    while (!g_queue && !g_stop) {
      pthread_cond_wait(&g_wake, &g_lock);
    }
    if (g_stop) {
      break;
    }
    PHOTO_JOB *j = g_queue;
    g_queue = j->next;
    g_running = j;
    g_cancel = 0;
    pthread_mutex_unlock(&g_lock);
    j->fn(j->arg, &g_cancel);
    pthread_mutex_lock(&g_lock);
    g_running = NULL;
    j->next = NULL;
    PHOTO_JOB **tail = &g_finished;
    while (*tail) {
      tail = &(*tail)->next;
    }
    *tail = j;
    char c = 1;
    (void)!write(g_pipe[1], &c, 1);
  }
  pthread_mutex_unlock(&g_lock);
  return NULL;
}

/* the pipe woke the loop: every finished job's done() */
static int on_ready(CTUI_WIDGET *self, CTUI_EVENT *ev) {
  (void)self;
  (void)ev;
  char buf[64];
  while (read(g_pipe[0], buf, sizeof buf) > 0) {
  }
  pthread_mutex_lock(&g_lock);
  PHOTO_JOB *done = g_finished;
  g_finished = NULL;
  pthread_mutex_unlock(&g_lock);
  while (done) {
    PHOTO_JOB *next = done->next;
    if (done->heavy) {
      g_heavy--;
    }
    if (done->done) {
      done->done(done->arg);
    }
    free(done);
    done = next;
  }
  g_chrome_dirty = 1;
  return 1;
}

void ctui_wm_photo_jobs_init(void) {
  if (g_started || pipe2(g_pipe, O_CLOEXEC | O_NONBLOCK) != 0) {
    return;
  }
  if (pthread_create(&g_thread, NULL, worker, NULL) != 0) {
    close(g_pipe[0]);
    close(g_pipe[1]);
    g_pipe[0] = g_pipe[1] = -1;
    return;
  }
  g_started = 1;
  g_watch = ctui_io_watch(g_pipe[0], CTUI_IO_READ, &g_root, on_ready);
}

int ctui_wm_photo_job(void (*fn)(void *arg, const int *cancel),
                      void (*done)(void *arg), void *arg, int heavy) {
  if (!g_started) {
    /* no thread: done here and now */
    int never = 0;
    fn(arg, &never);
    if (done) {
      done(arg);
    }
    return 0;
  }
  PHOTO_JOB *j = calloc(1, sizeof *j);
  if (!j) {
    return -1;
  }
  j->fn = fn;
  j->done = done;
  j->arg = arg;
  j->heavy = heavy;
  if (heavy) {
    g_heavy++;
  }
  pthread_mutex_lock(&g_lock);
  PHOTO_JOB **tail = &g_queue;
  while (*tail) {
    tail = &(*tail)->next;
  }
  *tail = j;
  pthread_cond_signal(&g_wake);
  pthread_mutex_unlock(&g_lock);
  return 0;
}

void ctui_wm_photo_job_cancel(void) {
  pthread_mutex_lock(&g_lock);
  if (g_running && g_running->heavy) {
    __atomic_store_n(&g_cancel, 1, __ATOMIC_RELAXED);
  }
  pthread_mutex_unlock(&g_lock);
}

int ctui_wm_photo_busy(void) { return g_heavy > 0; }

void ctui_wm_photo_jobs_stop(void) {
  if (!g_started) {
    return;
  }
  pthread_mutex_lock(&g_lock);
  g_stop = 1;
  g_cancel = 1;
  pthread_cond_signal(&g_wake);
  pthread_mutex_unlock(&g_lock);
  pthread_join(g_thread, NULL);
  if (g_watch) {
    ctui_io_unwatch(g_watch);
    g_watch = NULL;
  }
  /* what never ran or finished: freed without its done() */
  for (PHOTO_JOB *l[2] = {g_queue, g_finished}, **p = l; p < l + 2; p++) {
    while (*p) {
      PHOTO_JOB *n = (*p)->next;
      free(*p);
      *p = n;
    }
  }
  g_queue = g_finished = NULL;
  close(g_pipe[0]);
  close(g_pipe[1]);
  g_started = 0;
}
