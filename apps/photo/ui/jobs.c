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
  void (*fn)(PHOTO_UI *ui, void *arg, const int *cancel);
  void (*done)(PHOTO_UI *ui, void *arg);
  void *arg;
  int heavy;
  PHOTO_JOB *next;
};

static void *worker(void *arg) {
  PHOTO_UI *ui = arg;
  pthread_mutex_lock(&ui->jobs.lock);

  for (;;) {
    while (!ui->jobs.queue && !ui->jobs.stop) {
      pthread_cond_wait(&ui->jobs.wake, &ui->jobs.lock);
    }

    if (ui->jobs.stop) {
      break;
    }

    PHOTO_JOB *j = ui->jobs.queue;
    ui->jobs.queue = j->next;
    ui->jobs.running = j;
    ui->jobs.cancel = 0;
    pthread_mutex_unlock(&ui->jobs.lock);
    j->fn(ui, j->arg, &ui->jobs.cancel);
    pthread_mutex_lock(&ui->jobs.lock);
    ui->jobs.running = NULL;
    j->next = NULL;
    PHOTO_JOB **tail = &ui->jobs.finished;

    while (*tail) {
      tail = &(*tail)->next;
    }

    *tail = j;
    char ch = 1;

    (void)!write(ui->jobs.pipe[1], &ch, 1);
  }

  pthread_mutex_unlock(&ui->jobs.lock);
  return NULL;
}

/* the pipe woke the loop: every finished job's done() */
static int on_ready(CTUI_WIDGET *self, CTUI_EVENT *event) {
  PHOTO_UI *ui = self->widget_data;
  (void)event;
  char buf[64];

  while (read(ui->jobs.pipe[0], buf, sizeof buf) > 0) {
  }

  pthread_mutex_lock(&ui->jobs.lock);
  PHOTO_JOB *done = ui->jobs.finished;

  ui->jobs.finished = NULL;
  pthread_mutex_unlock(&ui->jobs.lock);

  while (done) {
    PHOTO_JOB *next = done->next;
    if (done->heavy) {
      ui->jobs.heavy--;
    }

    if (done->done) {
      done->done(ui, done->arg);
    }

    free(done);
    done = next;
  }

  ui->chrome_dirty = 1;
  return 1;
}

void ctui_wm_photo_jobs_init(PHOTO_UI *ui) {
  if (ui->jobs.started || pipe2(ui->jobs.pipe, O_CLOEXEC | O_NONBLOCK) != 0) {
    return;
  }

  if (pthread_create(&ui->jobs.thread, NULL, worker, ui) != 0) {
    close(ui->jobs.pipe[0]);
    close(ui->jobs.pipe[1]);
    ui->jobs.pipe[0] = ui->jobs.pipe[1] = -1;

    return;
  }

  ui->jobs.started = 1;
  ui->jobs.watch =
      ctui_io_watch(ui->jobs.pipe[0], CTUI_IO_READ, &ui->root, on_ready);
}

int ctui_wm_photo_job(PHOTO_UI *ui,
                      void (*fn)(PHOTO_UI *ui, void *arg, const int *cancel),
                      void (*done)(PHOTO_UI *ui, void *arg), void *arg,
                      int heavy) {
  if (!ui->jobs.started) {
    /* no thread: done here and now */
    int never = 0;
    fn(ui, arg, &never);

    if (done) {
      done(ui, arg);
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
    ui->jobs.heavy++;
  }

  pthread_mutex_lock(&ui->jobs.lock);
  PHOTO_JOB **tail = &ui->jobs.queue;

  while (*tail) {
    tail = &(*tail)->next;
  }

  *tail = j;
  pthread_cond_signal(&ui->jobs.wake);
  pthread_mutex_unlock(&ui->jobs.lock);

  return 0;
}

void ctui_wm_photo_job_cancel(PHOTO_UI *ui) {
  pthread_mutex_lock(&ui->jobs.lock);
  if (ui->jobs.running && ui->jobs.running->heavy) {
    __atomic_store_n(&ui->jobs.cancel, 1, __ATOMIC_RELAXED);
  }

  pthread_mutex_unlock(&ui->jobs.lock);
}

int ctui_wm_photo_busy(PHOTO_UI *ui) { return ui->jobs.heavy > 0; }

void ctui_wm_photo_jobs_stop(PHOTO_UI *ui) {
  if (!ui->jobs.started) {
    return;
  }

  pthread_mutex_lock(&ui->jobs.lock);
  ui->jobs.stop = 1;
  ui->jobs.cancel = 1;
  pthread_cond_signal(&ui->jobs.wake);
  pthread_mutex_unlock(&ui->jobs.lock);
  pthread_join(ui->jobs.thread, NULL);

  if (ui->jobs.watch) {
    ctui_io_unwatch(ui->jobs.watch);
    ui->jobs.watch = NULL;
  }

  /* what never ran or finished: freed without its done() */
  for (PHOTO_JOB *lists[2] = {ui->jobs.queue, ui->jobs.finished}, **job = lists;
       job < lists + 2; job++) {
    while (*job) {
      PHOTO_JOB *photo_job = (*job)->next;
      free(*job);
      *job = photo_job;
    }
  }

  ui->jobs.queue = ui->jobs.finished = NULL;
  close(ui->jobs.pipe[0]);
  close(ui->jobs.pipe[1]);
  ui->jobs.started = 0;
}
