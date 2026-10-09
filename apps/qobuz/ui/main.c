/* ctui-qobuz (notes/music-streaming.md, q1 + q4): the user's Qobuz account
 * from a shell -- signing in, their purchases listed and synced into their
 * music folder. The keys are the user's (account.h: qobuz.json). Streaming
 * and the screen come later (q2, q3: in ctui-mus with its overhaul). */
/* explicit_bzero() */
#define _DEFAULT_SOURCE

#include "account.h"
#include "api.h"
#include "catalog.h"
#include "sync.h"

#include "http.h"
#include "net.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static const CTUI_WM_NET_OPS NET = {.http = ctui_wm_net_http,
                                    .header = ctui_wm_http_reply_header,
                                    .http_stream = ctui_wm_net_http_stream};

static void usage(FILE *f) {
  fprintf(f, "usage: ctui-qobuz WORD\n"
             "  login [URL|CODE]  sign in: open the address it prints, then "
             "paste\n"
             "                    the one the browser lands on (or pass it)\n"
             "  logout            forget the session\n"
             "  whoami            who's signed in, and their subscription\n"
             "  purchases         what's been bought\n"
             "  sync [--dry-run]  the purchases not fetched yet into the "
             "music folder\n"
             "keys and settings: ~/.config/ctui-wm/qobuz.json "
             "($CTUI_WM_QOBUZ): app_id,\n"
             "app_secret, private_key (your own keys), music_dir,\nformat, "
             "redirect_url\n");
}

/* the settings, and the session unless signing in */
static int setup(CTUI_WM_QOBUZ *q, CTUI_WM_QOBUZ_CONF *c, char *dir,
                 size_t dir_cap, CTUI_WM_QOBUZ_USER *u, int session) {
  char err[512], warn[512];
  ctui_wm_qobuz_init(q, &NET);
  if (ctui_wm_qobuz_conf_load(NULL, q, c, warn, sizeof warn, err, sizeof err) !=
      0) {
    fprintf(stderr, "ctui-qobuz: %s\n", err);
    return -1;
  }
  if (warn[0]) {
    fprintf(stderr, "ctui-qobuz: %s\n", warn);
  }
  if (ctui_wm_qobuz_dir(dir, dir_cap) != 0) {
    fprintf(stderr, "ctui-qobuz: no state dir (HOME unset)\n");
    return -1;
  }
  if (session && ctui_wm_qobuz_session_load(dir, q, u, err, sizeof err) != 0) {
    fprintf(stderr, "ctui-qobuz: %s\n", err);
    return -1;
  }
  return 0;
}

static void print_user(const CTUI_WM_QOBUZ_USER *u) {
  printf("%s (user %lld): %s%s\n", u->name[0] ? u->name : "signed in",
         u->user_id, u->plan[0] ? u->plan : "no subscription",
         u->hires      ? ", hi-res streaming"
         : u->lossless ? ", CD-quality streaming"
                       : "");
}

static int login(const char *arg) {
  CTUI_WM_QOBUZ q;
  CTUI_WM_QOBUZ_CONF c;
  CTUI_WM_QOBUZ_USER u;
  char dir[4096], err[512];
  if (setup(&q, &c, dir, sizeof dir, &u, 0) != 0) {
    return 1;
  }
  char line[4096] = "";
  if (arg) {
    snprintf(line, sizeof line, "%s", arg);
  } else {
    char *url = ctui_wm_qobuz_signin_url(&q, c.redirect);
    if (!url) {
      return 1;
    }
    printf("Sign in at:\n  %s\nthen paste the address the browser lands on "
           "(it holds code_autorisation=...):\n> ",
           url);
    free(url);
    fflush(stdout);
    if (!fgets(line, sizeof line, stdin)) {
      return 1;
    }
  }
  char code[1024];
  if (ctui_wm_qobuz_code(line, code, sizeof code) != 0) {
    fprintf(stderr, "ctui-qobuz: no code in that\n");
    return 1;
  }
  explicit_bzero(line, sizeof line);
  int rc = ctui_wm_qobuz_login(&q, code, &u, err, sizeof err);
  explicit_bzero(code, sizeof code);
  if (rc != 0 || ctui_wm_qobuz_session_save(dir, &q, &u, err, sizeof err)) {
    fprintf(stderr, "ctui-qobuz: %s\n", err);
    explicit_bzero(q.token, sizeof q.token);
    return 1;
  }
  explicit_bzero(q.token, sizeof q.token);
  print_user(&u);
  return 0;
}

static int whoami(void) {
  CTUI_WM_QOBUZ q;
  CTUI_WM_QOBUZ_CONF c;
  CTUI_WM_QOBUZ_USER u, now;
  char dir[4096], err[512];
  if (setup(&q, &c, dir, sizeof dir, &u, 1) != 0) {
    return 1;
  }
  /* asked again: the subscription may have changed, the token expired */
  CTUI_WM_QOBUZ_PARAM e[] = {{"extra", "partner"}};
  CTUI_JSON *j =
      ctui_wm_qobuz_post(&q, "user/login", e, 1, 0, NULL, err, sizeof err);
  int rc = j && ctui_wm_qobuz_user_parse(j, &q, &now, err, sizeof err) == 0;
  ctui_json_free(j);
  if (!rc) {
    fprintf(stderr, "ctui-qobuz: %s\n", err);
    explicit_bzero(q.token, sizeof q.token);
    return 1;
  }
  ctui_wm_qobuz_session_save(dir, &q, &now, err, sizeof err);
  explicit_bzero(q.token, sizeof q.token);
  print_user(&now);
  return 0;
}

static int purchases(void) {
  CTUI_WM_QOBUZ q;
  CTUI_WM_QOBUZ_CONF c;
  CTUI_WM_QOBUZ_USER u;
  char dir[4096], err[512];
  if (setup(&q, &c, dir, sizeof dir, &u, 1) != 0) {
    return 1;
  }
  CTUI_WM_QOBUZ_ALBUMS l = {0};
  int rc = ctui_wm_qobuz_purchases(&q, &l, err, sizeof err);
  explicit_bzero(q.token, sizeof q.token);
  if (rc != 0) {
    fprintf(stderr, "ctui-qobuz: %s\n", err);
    ctui_wm_qobuz_albums_free(&l);
    return 1;
  }
  for (int i = 0; i < l.n; i++) {
    const CTUI_WM_QOBUZ_ALBUM *a = &l.a[i];
    if (a->n == 1) {
      printf("track  %s - %s (from %s)\n", a->t[0].artist, a->t[0].title,
             a->title);
    } else {
      printf("album  %s - %s%s%.4s%s, %d tracks\n", a->artist, a->title,
             a->date[0] ? " (" : "", a->date, a->date[0] ? ")" : "", a->total);
    }
  }
  if (!l.n) {
    printf("no purchases\n");
  }
  ctui_wm_qobuz_albums_free(&l);
  return 0;
}

static void say(void *ctx, const char *line) {
  (void)ctx;
  if (isatty(2)) {
    fprintf(stderr, "\r\033[K");
  }
  printf("%s\n", line);
  fflush(stdout);
}

static void progress(void *ctx, size_t got, size_t total) {
  (void)ctx;
  if (!isatty(2)) {
    return;
  }
  if (total) {
    fprintf(stderr, "\r\033[K  %.1f / %.1f MB", got / 1e6, total / 1e6);
  } else {
    fprintf(stderr, "\r\033[K  %.1f MB", got / 1e6);
  }
}

static int sync_(int dry) {
  CTUI_WM_QOBUZ q;
  CTUI_WM_QOBUZ_CONF c;
  CTUI_WM_QOBUZ_USER u;
  char dir[4096], err[512];
  if (setup(&q, &c, dir, sizeof dir, &u, 1) != 0) {
    return 1;
  }
  CTUI_WM_QOBUZ_ALBUMS l = {0};
  CTUI_WM_QOBUZ_SYNCED r = {0};
  CTUI_WM_QOBUZ_SYNC s = {.q = &q,
                          .c = &c,
                          .dir = dir,
                          .dry = dry,
                          .say = say,
                          .progress = progress};
  int rc = ctui_wm_qobuz_purchases(&q, &l, err, sizeof err);
  if (rc == 0) {
    rc = ctui_wm_qobuz_sync(&s, &l, &r, err, sizeof err);
  }
  explicit_bzero(q.token, sizeof q.token);
  ctui_wm_qobuz_albums_free(&l);
  if (isatty(2)) {
    fprintf(stderr, "\r\033[K");
  }
  if (q.ncand > 1 && q.signs) {
    printf("app_secret #%d of %d signs: keep only that one in %s\n", q.signs,
           q.ncand, c.path);
  } else if (q.ncand > 1 && !dry && r.failed) {
    printf("none of the %d app_secret keys may sign (see the errors)\n",
           q.ncand);
  }
  if (rc != 0) {
    fprintf(stderr, "ctui-qobuz: %s\n", err);
    return 1;
  }
  printf("%d %s, %d already there, %d failed (%s)\n", r.fetched,
         dry ? "to fetch" : "fetched", r.there, r.failed, c.music_dir);
  return r.failed ? 1 : 0;
}

int main(int argc, char **argv) {
  const char *w = argc > 1 ? argv[1] : NULL;
  if (!w || !strcmp(w, "help") || !strcmp(w, "--help") || !strcmp(w, "-h")) {
    usage(w ? stdout : stderr);
    return w ? 0 : 2;
  }
  if (!strcmp(w, "login") && argc <= 3) {
    return login(argc == 3 ? argv[2] : NULL);
  }
  if (!strcmp(w, "logout") && argc == 2) {
    char dir[4096];
    return ctui_wm_qobuz_dir(dir, sizeof dir) == 0 &&
                   ctui_wm_qobuz_session_remove(dir) == 0
               ? 0
               : 1;
  }
  if (!strcmp(w, "whoami") && argc == 2) {
    return whoami();
  }
  if (!strcmp(w, "purchases") && argc == 2) {
    return purchases();
  }
  if (!strcmp(w, "sync") &&
      (argc == 2 || (argc == 3 && !strcmp(argv[2], "--dry-run")))) {
    return sync_(argc == 3);
  }
  usage(stderr);
  return 2;
}
