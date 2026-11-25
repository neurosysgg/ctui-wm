/* `ctui-mail watch` (watcher.h): the watch threads (apps/mail/watch.c) report
 * through a queue and a pipe to this thread, which owns the bus: the tray
 * item, its menu, the notifications. */
/* explicit_bzero(), pipe2() */
#define _GNU_SOURCE

#include "ui/watcher.h"

#include "ui/load.h"
#include "watch.h"

#include "app/appshell.h"
#include "app/tray.h"
#include "json/buf.h"

#include "ctui.h"

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/signalfd.h>
#include <unistd.h>
#ifdef __linux__
#include <sys/prctl.h>
#endif

#define WATCH_NAME "org.ctuiwm.MailWatch"

/* the menu: accounts are 1..n */
enum { ID_CHECK = 100000, ID_QUIT, ID_OPEN };

typedef struct {
  int known, ok, idle;
  long long unseen;
  char err[256];
} ACC;

/* the watcher's whole state: one, made in ctui_wm_mail_ui_watch(), handed
 * to every function here as `wt` (the tray's callbacks find it in its ud,
 * the watch threads' reports in theirs) */
typedef struct {
  CTUI_WM_APPSHELL *sh;
  CTUI_WM_MAIL_UI m;
  int n;
  CTUI_WM_MAIL_WATCH *w;
  pthread_t *th;
  int *started;
  char **secret;
  char (*scope)[1024];
  ACC *acc;
  int running; /* threads not yet STOPPED */

  CTUI_WM_TRAY tray;
  CTUI_WM_TRAY_ENTRY *menu;
  int attention; /* new mail since the last click */
  int quit;

  pthread_mutex_t qlock;
  CTUI_WM_MAIL_WATCH_EVENT *q;
  int qn, qcap;
  int evfd[2];
} WATCHER;

/* --- from the watch threads --- */

static void on_event(const CTUI_WM_MAIL_WATCH_EVENT *e, void *ud) {
  WATCHER *wt = ud;
  (void)ud;
  pthread_mutex_lock(&wt->qlock);
  if (wt->qn == wt->qcap) {
    int cap = wt->qcap ? wt->qcap * 2 : 16;
    CTUI_WM_MAIL_WATCH_EVENT *q = realloc(wt->q, (size_t)cap * sizeof *q);
    if (!q) {
      pthread_mutex_unlock(&wt->qlock);
      return;
    }
    wt->q = q;
    wt->qcap = cap;
  }
  wt->q[wt->qn++] = *e;
  pthread_mutex_unlock(&wt->qlock);
  (void)!write(wt->evfd[1], "e", 1);
}

static void poke_all(WATCHER *wt, char what) {
  for (int i = 0; i < wt->n; i++) {
    if (wt->started[i]) {
      ctui_wm_mail_watch_poke(&wt->w[i], what);
    }
  }
}

/* --- what the item shows --- */

static long long total_unseen(WATCHER *wt) {
  long long t = 0;
  for (int i = 0; i < wt->n; i++) {
    if (wt->acc[i].known && wt->acc[i].unseen > 0) {
      t += wt->acc[i].unseen;
    }
  }
  return t;
}

static int any_failing(WATCHER *wt) {
  for (int i = 0; i < wt->n; i++) {
    if (wt->started[i] && !wt->acc[i].ok && wt->acc[i].err[0]) {
      return 1;
    }
  }
  return 0;
}

static const char *status_now(WATCHER *wt) {
  if (wt->attention) {
    return "NeedsAttention";
  }
  return total_unseen(wt) > 0 || any_failing(wt) ? "Active" : "Passive";
}

static const char *icon_now(WATCHER *wt) {
  return total_unseen(wt) > 0 ? "mail-unread" : "mail-read";
}

/* an account's line: "name: 3 unread", or what's wrong */
static void acc_line(WATCHER *wt, int i, char *out, size_t cap) {
  const ACC *a = &wt->acc[i];
  const char *name = wt->m.acc[i].name;
  if (!wt->started[i]) {
    snprintf(out, cap, "%s: %s", name, a->err[0] ? a->err : "not watched");
  } else if (a->ok) {
    snprintf(out, cap, "%s: %lld unread%s", name, a->unseen,
             a->idle ? "" : " (polled)");
  } else if (a->err[0]) {
    snprintf(out, cap, "%s: %s", name, a->err);
  } else {
    snprintf(out, cap, "%s: connecting", name);
  }
}

/* a 32-bit ARGB envelope, size x size, network byte order (the SNI
 * pixmap), a red dot on it with unread mail */
static void envelope(unsigned char *px, int size, int unread) {
  memset(px, 0, (size_t)size * (size_t)size * 4);
  int x0 = size / 11, x1 = size - 1 - size / 11;
  int y0 = size * 5 / 22, y1 = size - 1 - size * 5 / 22;
  int cx = (x0 + x1) / 2, h = (y1 - y0) * 3 / 5;
  for (int y = y0; y <= y1; y++) {
    for (int x = x0; x <= x1; x++) {
      unsigned char *p = px + ((size_t)y * (size_t)size + (size_t)x) * 4;
      int edge = x == x0 || x == x1 || y == y0 || y == y1;
      /* the flap: a V from the top corners */
      int dx = x < cx ? x - x0 : x1 - x;
      int flap = (y - y0) * (cx - x0) / (h ? h : 1);
      int line = y - y0 <= h && (dx == flap || dx == flap + 1) && dx <= cx - x0;
      unsigned char v = edge || line ? 0x40 : 0xEE;
      p[0] = 0xFF;
      p[1] = p[2] = p[3] = v;
    }
  }
  if (!unread) {
    return;
  }
  int r = size / 5 + 1, ox = size - r - 1, oy = r + 1;
  for (int y = oy - r; y <= oy + r; y++) {
    for (int x = ox - r; x <= ox + r; x++) {
      if (x < 0 || y < 0 || x >= size || y >= size ||
          (x - ox) * (x - ox) + (y - oy) * (y - oy) > r * r) {
        continue;
      }
      unsigned char *p = px + ((size_t)y * (size_t)size + (size_t)x) * 4;
      p[0] = 0xFF;
      p[1] = 0xE0;
      p[2] = 0x30;
      p[3] = 0x30;
    }
  }
}

static void pixmap(CTUI_WM_TRAY *t, unsigned char *px, int size) {
  WATCHER *wt = t->ud;
  envelope(px, size, total_unseen(wt) > 0);
}

/* the tray told what's what now */
static void refresh_item(WATCHER *wt) {
  CTUI_WM_TRAY *t = &wt->tray;
  snprintf(t->status, sizeof t->status, "%s", status_now(wt));
  snprintf(t->icon, sizeof t->icon, "%s", icon_now(wt));
  t->tip[0] = '\0';
  if (!wt->menu) {
    ctui_wm_tray_update(t);
    return;
  }
  size_t used = 0;
  int k = 0;
  for (int i = 0; i < wt->n; i++) {
    char line[512];
    acc_line(wt, i, line, sizeof line);
    int w = snprintf(t->tip + used, sizeof t->tip - used, "%s%s", i ? "\n" : "",
                     line);
    if (w > 0 && (size_t)w < sizeof t->tip - used) {
      used += (size_t)w;
    }
    CTUI_WM_TRAY_ENTRY *e = &wt->menu[k++];
    *e = (CTUI_WM_TRAY_ENTRY){.id = i + 1, .disabled = 1};
    snprintf(e->label, sizeof e->label, "%s", line);
  }
  wt->menu[k++] = (CTUI_WM_TRAY_ENTRY){.id = CTUI_WM_TRAY_SEP};
  wt->menu[k++] = (CTUI_WM_TRAY_ENTRY){
      .id = ID_OPEN, .label = "Open ctui-mail", .icon = "mail-client"};
  wt->menu[k++] = (CTUI_WM_TRAY_ENTRY){
      .id = ID_CHECK, .label = "Check now", .icon = "view-refresh"};
  wt->menu[k++] = (CTUI_WM_TRAY_ENTRY){
      .id = ID_QUIT, .label = "Quit", .icon = "application-exit"};
  t->entries = wt->menu;
  t->nentries = k;
  ctui_wm_tray_update(t);
}

static void clicked(WATCHER *wt) {
  wt->attention = 0;
  poke_all(wt, 'c');
  refresh_item(wt);
}

/* the reader, in a tab of the terminal zone (the hub), else in a terminal
 * of the desktop's */
static void open_reader(WATCHER *wt) {
  char self[4096];
  char *argv[] = {(char *)ctui_wm_tray_self(self, sizeof self, "ctui-mail"),
                  NULL};
  ctui_wm_tray_launch(wt->sh, argv);
}

static void on_activate(CTUI_WM_TRAY *t) {
  WATCHER *wt = t->ud;
  wt->attention = 0;
  refresh_item(wt);
  open_reader(wt);
}

static void on_secondary(CTUI_WM_TRAY *t) {
  WATCHER *wt = t->ud;
  clicked(wt);
}

static void on_menu(CTUI_WM_TRAY *t, int id) {
  WATCHER *wt = t->ud;
  if (id == ID_CHECK) {
    clicked(wt);
  } else if (id == ID_OPEN) {
    open_reader(wt);
  } else if (id == ID_QUIT) {
    wt->quit = 1;
  }
}

static void on_opened(CTUI_WM_TRAY *t, const char *tag) {
  (void)tag;
  on_activate(t);
}

/* logind: after a resume every connection is suspect */
static void on_resumed(CTUI_WM_TRAY *t) {
  WATCHER *wt = t->ud;
  ctui_logf(E_INF, "[CTUI_WM:MAIL] - resumed: reconnecting\n");
  poke_all(wt, 'r');
}

/* --- notifications --- */

static void notify_new(WATCHER *wt, const CTUI_WM_MAIL_WATCH_EVENT *e) {
  const char *acc = wt->m.acc[e->account].name;
  char summary[600];
  CTUI_BUF body = {0};
  if (e->fresh == 1 && e->n_mail == 1) {
    snprintf(summary, sizeof summary, "%s",
             e->mail[0].from[0] ? e->mail[0].from : "New mail");
    const char *subj =
        e->mail[0].subject[0] ? e->mail[0].subject : "(no subject)";
    ctui_buf_add(&body, subj, strlen(subj));
  } else {
    snprintf(summary, sizeof summary, "%d new mails", e->fresh);
    for (int i = 0; i < e->n_mail; i++) {
      ctui_buf_printf(&body, "%s%s: %s", i ? "\n" : "",
                      e->mail[i].from[0] ? e->mail[i].from : "?",
                      e->mail[i].subject);
    }
    if (e->fresh > e->n_mail) {
      ctui_buf_printf(&body, "\n... and %d more", e->fresh - e->n_mail);
    }
  }
  ctui_buf_printf(&body, "\n%s", acc);
  ctui_wm_tray_notify(&wt->tray, "mail-unread", summary, body.s,
                      "email.arrived", acc);
  free(body.s);
}

/* --- the loop --- */

static void take_events(WATCHER *wt) {
  char buf[256];
  while (read(wt->evfd[0], buf, sizeof buf) > 0) {
  }
  pthread_mutex_lock(&wt->qlock);
  CTUI_WM_MAIL_WATCH_EVENT *q = wt->q;
  int n = wt->qn;
  wt->q = NULL;
  wt->qn = wt->qcap = 0;
  pthread_mutex_unlock(&wt->qlock);
  int changed = 0;
  for (int i = 0; i < n; i++) {
    const CTUI_WM_MAIL_WATCH_EVENT *e = &q[i];
    ACC *a = &wt->acc[e->account];
    switch (e->kind) {
    case CTUI_WM_MAIL_WATCH_COUNTS:
      changed |= !a->known || !a->ok || a->unseen != e->unseen;
      a->known = a->ok = 1;
      a->unseen = e->unseen;
      a->idle = e->idle;
      a->err[0] = '\0';
      break;
    case CTUI_WM_MAIL_WATCH_NEW:
      wt->attention = 1;
      changed = 1;
      notify_new(wt, e);
      break;
    case CTUI_WM_MAIL_WATCH_ERROR:
      a->ok = 0;
      snprintf(a->err, sizeof a->err, "%.200s (again in %d s)", e->err,
               e->retry_ms / 1000);
      changed = 1;
      break;
    case CTUI_WM_MAIL_WATCH_STOPPED:
      wt->running--;
      break;
    }
  }
  free(q);
  if (changed) {
    refresh_item(wt);
  }
}

static int bus_up(WATCHER *wt) {
  CTUI_WM_TRAY *t = &wt->tray;
  t->name = WATCH_NAME;
  t->id = "ctui-mail";
  t->title = "Mail";
  t->category = "Communications";
  t->ud = wt;
  t->pixmap = pixmap;
  t->activate = on_activate;
  t->secondary = on_secondary;
  t->menu = on_menu;
  t->opened = on_opened;
  t->resumed = on_resumed;
  snprintf(t->status, sizeof t->status, "%s", status_now(wt));
  snprintf(t->icon, sizeof t->icon, "%s", icon_now(wt));
  snprintf(t->attention, sizeof t->attention, "mail-unread");
  snprintf(t->tip_title, sizeof t->tip_title, "Mail");
  return ctui_wm_tray_open(t);
}

static void start_watches(WATCHER *wt) {
  for (int i = 0; i < wt->n; i++) {
    const CTUI_WM_MAIL_ACCOUNT *a = &wt->m.acc[i];
    ACC *st = &wt->acc[i];
    if (strcmp(a->in.type, "imap") != 0) {
      snprintf(st->err, sizeof st->err, "%s isn't watched (IMAP only)",
               a->in.type);
      continue;
    }
    wt->secret[i] = ctui_wm_mail_ui_secret(
        &wt->m, a, wt->scope[i], sizeof wt->scope[i], st->err, sizeof st->err);
    if (!wt->secret[i]) {
      continue;
    }
    CTUI_WM_MAIL_WATCH *w = &wt->w[i];
    *w = (CTUI_WM_MAIL_WATCH){.a = a,
                              .index = i,
                              .secret = wt->secret[i],
                              .scope = wt->scope[i],
                              .report = on_event,
                              .ud = wt};
    if (ctui_wm_mail_watch_init(w) != 0) {
      snprintf(st->err, sizeof st->err, "no pipe");
      continue;
    }
    wt->started[i] =
        pthread_create(&wt->th[i], NULL, ctui_wm_mail_watch_run, w) == 0;
    if (wt->started[i]) {
      wt->running++;
    } else {
      snprintf(st->err, sizeof st->err, "no thread");
      ctui_wm_mail_watch_free(w);
    }
  }
}

int ctui_wm_mail_ui_watch(CTUI_WM_APPSHELL *sh, const char *profile_arg) {
  static WATCHER state;
  WATCHER *wt = &state;
  wt->sh = sh;
  pthread_mutex_init(&wt->qlock, NULL);
  wt->evfd[0] = wt->evfd[1] = -1;
  /* no terminal, so no ctui_init(): the log (the shell's path) opened here */
  /* warnings and errors: what each check found (a line every few minutes,
   * for weeks) is the tray's to show, not the disk's */
  ctui_log_init(E_WRN | E_ERR);
#ifdef __linux__
  /* it holds every account's secret for as long as it runs: no core file */
  prctl(PR_SET_DUMPABLE, 0);
#endif
  sigset_t sigs;
  sigemptyset(&sigs);
  sigaddset(&sigs, SIGTERM);
  sigaddset(&sigs, SIGINT);
  sigaddset(&sigs, SIGHUP);
  /* before any thread, so they inherit it */
  pthread_sigmask(SIG_BLOCK, &sigs, NULL);
  int sfd = signalfd(-1, &sigs, SFD_CLOEXEC | SFD_NONBLOCK);
  if (sfd < 0 || pipe2(wt->evfd, O_CLOEXEC | O_NONBLOCK) != 0) {
    fprintf(stderr, "ctui-mail: %s\n", strerror(errno));
    return 1;
  }
  if (bus_up(wt) != 0) {
    return 1;
  }
  if (ctui_wm_mail_ui_load(&wt->m, profile_arg) != 0) {
    return 1;
  }
  if (!wt->m.have_vault) {
    ctui_wm_mail_ui_unload(&wt->m);
    return 1;
  }
  wt->n = wt->m.n;
  size_t n = wt->n ? (size_t)wt->n : 1;
  wt->w = calloc(n, sizeof *wt->w);
  wt->th = calloc(n, sizeof *wt->th);
  wt->started = calloc(n, sizeof *wt->started);
  wt->secret = calloc(n, sizeof *wt->secret);
  wt->scope = calloc(n, sizeof *wt->scope);
  wt->acc = calloc(n, sizeof *wt->acc);
  wt->menu = calloc(n + 4, sizeof *wt->menu);
  if (!wt->w || !wt->th || !wt->started || !wt->secret || !wt->scope ||
      !wt->acc || !wt->menu) {
    fprintf(stderr, "ctui-mail: out of memory\n");
    return 1;
  }
  /* NSS on this thread only: every secret first, then the threads; then
   * NSS goes (its heap and libraries), the secrets stay in memory */
  start_watches(wt);
  ctui_wm_mail_ui_close_vault(&wt->m);
  ctui_logf(E_INF, "[CTUI_WM:MAIL] - watching %d of %d accounts\n", wt->running,
            wt->n);
  refresh_item(wt);

  long stop_by = 0;
  while (wt->running > 0 || !wt->quit) {
    if (wt->quit && !stop_by) {
      poke_all(wt, 'q');
      /* a thread stuck connecting gets this long, then the exit ends it */
      stop_by = cserve_net_now() + 3000;
    }
    long timeout = -1;
    if (stop_by) {
      timeout = stop_by - cserve_net_now();
      if (timeout <= 0) {
        break;
      }
    }
    struct pollfd p[4] = {{sfd, POLLIN, 0}, {wt->evfd[0], POLLIN, 0}};
    int np = 2 + ctui_wm_tray_prepare(&wt->tray, &p[2], &timeout);
    int r = poll(p, (nfds_t)np, timeout > INT32_MAX ? -1 : (int)timeout);
    if (r < 0 && errno != EINTR) {
      break;
    }
    if (p[0].revents) {
      struct signalfd_siginfo si;
      while (read(sfd, &si, sizeof si) == sizeof si) {
        wt->quit = 1;
      }
    }
    if (p[1].revents) {
      take_events(wt);
    }
    ctui_wm_tray_dispatch(&wt->tray);
  }
  int all_stopped = wt->running == 0;
  for (int i = 0; i < wt->n && all_stopped; i++) {
    if (wt->started[i]) {
      pthread_join(wt->th[i], NULL);
      ctui_wm_mail_watch_free(&wt->w[i]);
    }
  }
  ctui_wm_tray_close(&wt->tray);
  /* threads still connecting read their secret: left to the exit */
  if (all_stopped) {
    for (int i = 0; i < wt->n; i++) {
      if (wt->secret[i]) {
        explicit_bzero(wt->secret[i], strlen(wt->secret[i]));
        free(wt->secret[i]);
      }
    }
    ctui_wm_mail_ui_unload(&wt->m);
    free(wt->w);
    free(wt->th);
    free(wt->started);
    free(wt->secret);
    free(wt->scope);
    free(wt->acc);
    free(wt->menu);
    free(wt->q);
  }
  close(sfd);
  ctui_logf(E_INF, "[CTUI_WM:MAIL] - watch ended\n");
  return 0;
}
