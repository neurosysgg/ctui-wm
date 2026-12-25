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

static void on_event(const CTUI_WM_MAIL_WATCH_EVENT *event, void *ctx) {
  WATCHER *watcher = ctx;
  (void)ctx;
  pthread_mutex_lock(&watcher->qlock);

  if (watcher->qn == watcher->qcap) {
    int cap = watcher->qcap ? watcher->qcap * 2 : 16;
    CTUI_WM_MAIL_WATCH_EVENT *watch_event =
        realloc(watcher->q, (size_t)cap * sizeof *watch_event);

    if (!watch_event) {
      pthread_mutex_unlock(&watcher->qlock);
      return;
    }

    watcher->q = watch_event;
    watcher->qcap = cap;
  }

  watcher->q[watcher->qn++] = *event;
  pthread_mutex_unlock(&watcher->qlock);
  (void)!write(watcher->evfd[1], "e", 1);
}

static void poke_all(WATCHER *watcher, char what) {
  for (int i = 0; i < watcher->n; i++) {
    if (watcher->started[i]) {
      ctui_wm_mail_watch_poke(&watcher->w[i], what);
    }
  }
}

/* --- what the item shows --- */

static long long total_unseen(WATCHER *watcher) {
  long long when = 0;
  for (int i = 0; i < watcher->n; i++) {
    if (watcher->acc[i].known && watcher->acc[i].unseen > 0) {
      when += watcher->acc[i].unseen;
    }
  }

  return when;
}

static int any_failing(WATCHER *watcher) {
  for (int i = 0; i < watcher->n; i++) {
    if (watcher->started[i] && !watcher->acc[i].ok && watcher->acc[i].err[0]) {
      return 1;
    }
  }

  return 0;
}

static const char *status_now(WATCHER *watcher) {
  if (watcher->attention) {
    return "NeedsAttention";
  }

  return total_unseen(watcher) > 0 || any_failing(watcher) ? "Active"
                                                           : "Passive";
}

static const char *icon_now(WATCHER *watcher) {
  return total_unseen(watcher) > 0 ? "mail-unread" : "mail-read";
}

/* an account's line: "name: 3 unread", or what's wrong */
static void acc_line(WATCHER *watcher, int i, char *out, size_t cap) {
  const ACC *account = &watcher->acc[i];
  const char *name = watcher->m.acc[i].name;

  if (!watcher->started[i]) {
    snprintf(out, cap, "%s: %s", name,
             account->err[0] ? account->err : "not watched");
  }

  else if (account->ok) {
    snprintf(out, cap, "%s: %lld unread%s", name, account->unseen,
             account->idle ? "" : " (polled)");
  }

  else if (account->err[0]) {
    snprintf(out, cap, "%s: %s", name, account->err);
  }

  else {
    snprintf(out, cap, "%s: connecting", name);
  }
}

/* a 32-bit ARGB envelope, size x size, network byte order (the SNI
 * pixmap), a red dot on it with unread mail */
static void envelope(unsigned char *px, int size, int unread) {
  memset(px, 0, (size_t)size * (size_t)size * 4);
  int x0 = size / 11;
  int x1 = size - 1 - size / 11;
  int y0 = size * 5 / 22;
  int y1 = size - 1 - size * 5 / 22;
  int cx = (x0 + x1) / 2;
  int h = (y1 - y0) * 3 / 5;

  for (int y = y0; y <= y1; y++) {
    for (int x = x0; x <= x1; x++) {
      unsigned char *bytes = px + ((size_t)y * (size_t)size + (size_t)x) * 4;
      int edge = x == x0 || x == x1 || y == y0 || y == y1;
      /* the flap: a V from the top corners */
      int dx = x < cx ? x - x0 : x1 - x;
      int flap = (y - y0) * (cx - x0) / (h ? h : 1);
      int line = y - y0 <= h && (dx == flap || dx == flap + 1) && dx <= cx - x0;
      unsigned char value = edge || line ? 0x40 : 0xEE;

      bytes[0] = 0xFF;
      bytes[1] = bytes[2] = bytes[3] = value;
    }
  }

  if (!unread) {
    return;
  }

  int radius = size / 5 + 1;
  int ox = size - radius - 1;
  int oy = radius + 1;

  for (int y = oy - radius; y <= oy + radius; y++) {
    for (int x = ox - radius; x <= ox + radius; x++) {
      if (x < 0 || y < 0 || x >= size || y >= size ||
          (x - ox) * (x - ox) + (y - oy) * (y - oy) > radius * radius) {
        continue;
      }

      unsigned char *px_at = px + ((size_t)y * (size_t)size + (size_t)x) * 4;
      px_at[0] = 0xFF;
      px_at[1] = 0xE0;
      px_at[2] = 0x30;
      px_at[3] = 0x30;
    }
  }
}

static void pixmap(CTUI_WM_TRAY *tray, unsigned char *px, int size) {
  WATCHER *watcher = tray->ud;
  envelope(px, size, total_unseen(watcher) > 0);
}

/* the tray told what's what now */
static void refresh_item(WATCHER *watcher) {
  CTUI_WM_TRAY *tray = &watcher->tray;
  snprintf(tray->status, sizeof tray->status, "%s", status_now(watcher));
  snprintf(tray->icon, sizeof tray->icon, "%s", icon_now(watcher));
  tray->tip[0] = '\0';

  if (!watcher->menu) {
    ctui_wm_tray_update(tray);
    return;
  }

  size_t used = 0;
  int count = 0;

  for (int i = 0; i < watcher->n; i++) {
    char line[512];
    acc_line(watcher, i, line, sizeof line);
    int w = snprintf(tray->tip + used, sizeof tray->tip - used, "%s%s",
                     i ? "\n" : "", line);

    if (w > 0 && (size_t)w < sizeof tray->tip - used) {
      used += (size_t)w;
    }

    CTUI_WM_TRAY_ENTRY *entry = &watcher->menu[count++];
    *entry = (CTUI_WM_TRAY_ENTRY){.id = i + 1, .disabled = 1};
    snprintf(entry->label, sizeof entry->label, "%s", line);
  }

  watcher->menu[count++] = (CTUI_WM_TRAY_ENTRY){.id = CTUI_WM_TRAY_SEP};
  watcher->menu[count++] = (CTUI_WM_TRAY_ENTRY){
      .id = ID_OPEN, .label = "Open ctui-mail", .icon = "mail-client"};
  watcher->menu[count++] = (CTUI_WM_TRAY_ENTRY){
      .id = ID_CHECK, .label = "Check now", .icon = "view-refresh"};
  watcher->menu[count++] = (CTUI_WM_TRAY_ENTRY){
      .id = ID_QUIT, .label = "Quit", .icon = "application-exit"};
  tray->entries = watcher->menu;
  tray->nentries = count;
  ctui_wm_tray_update(tray);
}

static void clicked(WATCHER *watcher) {
  watcher->attention = 0;
  poke_all(watcher, 'c');
  refresh_item(watcher);
}

/* the reader, in a tab of the terminal zone (the hub), else in a terminal
 * of the desktop's */
static void open_reader(WATCHER *watcher) {
  char self[4096];
  char *argv[] = {(char *)ctui_wm_tray_self(self, sizeof self, "ctui-mail"),
                  NULL};

  ctui_wm_tray_launch(watcher->sh, argv);
}

static void on_activate(CTUI_WM_TRAY *tray) {
  WATCHER *watcher = tray->ud;
  watcher->attention = 0;
  refresh_item(watcher);
  open_reader(watcher);
}

static void on_secondary(CTUI_WM_TRAY *tray) {
  WATCHER *watcher = tray->ud;
  clicked(watcher);
}

static void on_menu(CTUI_WM_TRAY *tray, int id) {
  WATCHER *watcher = tray->ud;
  if (id == ID_CHECK) {
    clicked(watcher);
  }

  else if (id == ID_OPEN) {
    open_reader(watcher);
  }

  else if (id == ID_QUIT) {
    watcher->quit = 1;
  }
}

static void on_opened(CTUI_WM_TRAY *tray, const char *tag) {
  (void)tag;
  on_activate(tray);
}

/* logind: after a resume every connection is suspect */
static void on_resumed(CTUI_WM_TRAY *tray) {
  WATCHER *watcher = tray->ud;
  ctui_logf(E_INF, "[CTUI_WM:MAIL] - resumed: reconnecting\n");
  poke_all(watcher, 'r');
}

/* --- notifications --- */

static void notify_new(WATCHER *watcher,
                       const CTUI_WM_MAIL_WATCH_EVENT *event) {
  const char *acc = watcher->m.acc[event->account].name;
  char summary[600];
  CTUI_BUF body = {0};

  if (event->fresh == 1 && event->n_mail == 1) {
    snprintf(summary, sizeof summary, "%s",
             event->mail[0].from[0] ? event->mail[0].from : "New mail");
    const char *subj =
        event->mail[0].subject[0] ? event->mail[0].subject : "(no subject)";

    ctui_buf_add(&body, subj, strlen(subj));
  }

  else {
    snprintf(summary, sizeof summary, "%d new mails", event->fresh);
    for (int i = 0; i < event->n_mail; i++) {
      ctui_buf_printf(&body, "%s%s: %s", i ? "\n" : "",
                      event->mail[i].from[0] ? event->mail[i].from : "?",
                      event->mail[i].subject);
    }

    if (event->fresh > event->n_mail) {
      ctui_buf_printf(&body, "\n... and %d more", event->fresh - event->n_mail);
    }
  }

  ctui_buf_printf(&body, "\n%s", acc);
  ctui_wm_tray_notify(&watcher->tray, "mail-unread", summary, body.s,
                      "email.arrived", acc);
  free(body.s);
}

/* --- the loop --- */

static void take_events(WATCHER *watcher) {
  char buf[256];
  while (read(watcher->evfd[0], buf, sizeof buf) > 0) {
  }

  pthread_mutex_lock(&watcher->qlock);
  CTUI_WM_MAIL_WATCH_EVENT *event = watcher->q;
  int count = watcher->qn;

  watcher->q = NULL;
  watcher->qn = watcher->qcap = 0;
  pthread_mutex_unlock(&watcher->qlock);
  int changed = 0;

  for (int i = 0; i < count; i++) {
    const CTUI_WM_MAIL_WATCH_EVENT *watch_event = &event[i];
    ACC *account = &watcher->acc[watch_event->account];

    switch (watch_event->kind) {
    case CTUI_WM_MAIL_WATCH_COUNTS:
      changed |= !account->known || !account->ok ||
                 account->unseen != watch_event->unseen;
      account->known = account->ok = 1;
      account->unseen = watch_event->unseen;
      account->idle = watch_event->idle;
      account->err[0] = '\0';
      break;
    case CTUI_WM_MAIL_WATCH_NEW:
      watcher->attention = 1;
      changed = 1;
      notify_new(watcher, watch_event);
      break;
    case CTUI_WM_MAIL_WATCH_ERROR:
      account->ok = 0;
      snprintf(account->err, sizeof account->err, "%.200s (again in %d s)",
               watch_event->err, watch_event->retry_ms / 1000);
      changed = 1;
      break;
    case CTUI_WM_MAIL_WATCH_STOPPED:
      watcher->running--;
      break;
    }
  }

  free(event);
  if (changed) {
    refresh_item(watcher);
  }
}

static int bus_up(WATCHER *watcher) {
  CTUI_WM_TRAY *tray = &watcher->tray;
  tray->name = WATCH_NAME;
  tray->id = "ctui-mail";
  tray->title = "Mail";
  tray->category = "Communications";
  tray->ud = watcher;
  tray->pixmap = pixmap;
  tray->activate = on_activate;
  tray->secondary = on_secondary;
  tray->menu = on_menu;
  tray->opened = on_opened;
  tray->resumed = on_resumed;
  snprintf(tray->status, sizeof tray->status, "%s", status_now(watcher));
  snprintf(tray->icon, sizeof tray->icon, "%s", icon_now(watcher));
  snprintf(tray->attention, sizeof tray->attention, "mail-unread");
  snprintf(tray->tip_title, sizeof tray->tip_title, "Mail");

  return ctui_wm_tray_open(tray);
}

static void start_watches(WATCHER *watcher) {
  for (int i = 0; i < watcher->n; i++) {
    const CTUI_WM_MAIL_ACCOUNT *account = &watcher->m.acc[i];
    ACC *st = &watcher->acc[i];

    if (strcmp(account->in.type, "imap") != 0) {
      snprintf(st->err, sizeof st->err, "%s isn't watched (IMAP only)",
               account->in.type);
      continue;
    }

    watcher->secret[i] = ctui_wm_mail_ui_secret(
        &watcher->m, account, watcher->scope[i], sizeof watcher->scope[i],
        st->err, sizeof st->err);
    if (!watcher->secret[i]) {
      continue;
    }

    CTUI_WM_MAIL_WATCH *w = &watcher->w[i];
    *w = (CTUI_WM_MAIL_WATCH){.a = account,
                              .index = i,
                              .secret = watcher->secret[i],
                              .scope = watcher->scope[i],
                              .report = on_event,
                              .ud = watcher};

    if (ctui_wm_mail_watch_init(w) != 0) {
      snprintf(st->err, sizeof st->err, "no pipe");
      continue;
    }

    watcher->started[i] =
        pthread_create(&watcher->th[i], NULL, ctui_wm_mail_watch_run, w) == 0;
    if (watcher->started[i]) {
      watcher->running++;
    }

    else {
      snprintf(st->err, sizeof st->err, "no thread");
      ctui_wm_mail_watch_free(w);
    }
  }
}

int ctui_wm_mail_ui_watch(CTUI_WM_APPSHELL *shell, const char *profile_arg) {
  static WATCHER state;
  WATCHER *watcher = &state;

  watcher->sh = shell;
  pthread_mutex_init(&watcher->qlock, NULL);
  watcher->evfd[0] = watcher->evfd[1] = -1;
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

  if (sfd < 0 || pipe2(watcher->evfd, O_CLOEXEC | O_NONBLOCK) != 0) {
    fprintf(stderr, "ctui-mail: %s\n", strerror(errno));
    return 1;
  }

  if (bus_up(watcher) != 0) {
    return 1;
  }

  if (ctui_wm_mail_ui_load(&watcher->m, profile_arg) != 0) {
    return 1;
  }

  if (!watcher->m.have_vault) {
    ctui_wm_mail_ui_unload(&watcher->m);
    return 1;
  }

  watcher->n = watcher->m.n;
  size_t len = watcher->n ? (size_t)watcher->n : 1;

  watcher->w = calloc(len, sizeof *watcher->w);
  watcher->th = calloc(len, sizeof *watcher->th);
  watcher->started = calloc(len, sizeof *watcher->started);
  watcher->secret = calloc(len, sizeof *watcher->secret);
  watcher->scope = calloc(len, sizeof *watcher->scope);
  watcher->acc = calloc(len, sizeof *watcher->acc);
  watcher->menu = calloc(len + 4, sizeof *watcher->menu);

  if (!watcher->w || !watcher->th || !watcher->started || !watcher->secret ||
      !watcher->scope || !watcher->acc || !watcher->menu) {
    fprintf(stderr, "ctui-mail: out of memory\n");
    return 1;
  }

  /* NSS on this thread only: every secret first, then the threads; then
   * NSS goes (its heap and libraries), the secrets stay in memory */
  start_watches(watcher);
  ctui_wm_mail_ui_close_vault(&watcher->m);
  ctui_logf(E_INF, "[CTUI_WM:MAIL] - watching %d of %d accounts\n",
            watcher->running, watcher->n);
  refresh_item(watcher);

  long stop_by = 0;
  while (watcher->running > 0 || !watcher->quit) {
    if (watcher->quit && !stop_by) {
      poke_all(watcher, 'q');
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

    struct pollfd polls[4] = {{sfd, POLLIN, 0}, {watcher->evfd[0], POLLIN, 0}};
    int piece_count =
        2 + ctui_wm_tray_prepare(&watcher->tray, &polls[2], &timeout);
    int ready = poll(polls, (nfds_t)piece_count,
                     timeout > INT32_MAX ? -1 : (int)timeout);

    if (ready < 0 && errno != EINTR) {
      break;
    }

    if (polls[0].revents) {
      struct signalfd_siginfo info;
      while (read(sfd, &info, sizeof info) == sizeof info) {
        watcher->quit = 1;
      }
    }

    if (polls[1].revents) {
      take_events(watcher);
    }

    ctui_wm_tray_dispatch(&watcher->tray);
  }

  int all_stopped = watcher->running == 0;
  for (int i = 0; i < watcher->n && all_stopped; i++) {
    if (watcher->started[i]) {
      pthread_join(watcher->th[i], NULL);
      ctui_wm_mail_watch_free(&watcher->w[i]);
    }
  }

  ctui_wm_tray_close(&watcher->tray);
  /* threads still connecting read their secret: left to the exit */
  if (all_stopped) {
    for (int i = 0; i < watcher->n; i++) {
      if (watcher->secret[i]) {
        explicit_bzero(watcher->secret[i], strlen(watcher->secret[i]));
        free(watcher->secret[i]);
      }
    }

    ctui_wm_mail_ui_unload(&watcher->m);
    free(watcher->w);
    free(watcher->th);
    free(watcher->started);
    free(watcher->secret);
    free(watcher->scope);
    free(watcher->acc);
    free(watcher->menu);
    free(watcher->q);
  }

  close(sfd);
  ctui_logf(E_INF, "[CTUI_WM:MAIL] - watch ended\n");
  return 0;
}
