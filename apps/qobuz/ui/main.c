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

static const CTUI_WM_NET_OPS NET = {.http = cserve_net_http,
                                    .header = cserve_http_reply_header,
                                    .http_stream = cserve_net_http_stream};

static void usage(FILE *file) {
  fprintf(file,
          "usage: ctui-qobuz WORD\n"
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
static int setup(CTUI_WM_QOBUZ *qobuz, CTUI_WM_QOBUZ_CONF *conf, char *dir,
                 size_t dir_cap, CTUI_WM_QOBUZ_USER *user, int session) {
  char err[512];
  char warn[512];

  ctui_wm_qobuz_init(qobuz, &NET);
  if (ctui_wm_qobuz_conf_load(NULL, qobuz, conf, warn, sizeof warn, err,
                              sizeof err) != 0) {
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

  if (session &&
      ctui_wm_qobuz_session_load(dir, qobuz, user, err, sizeof err) != 0) {
    fprintf(stderr, "ctui-qobuz: %s\n", err);
    return -1;
  }

  return 0;
}

static void print_user(const CTUI_WM_QOBUZ_USER *user) {
  printf("%s (user %lld): %s%s\n", user->name[0] ? user->name : "signed in",
         user->user_id, user->plan[0] ? user->plan : "no subscription",
         user->hires      ? ", hi-res streaming"
         : user->lossless ? ", CD-quality streaming"
                          : "");
}

static int login(const char *arg) {
  CTUI_WM_QOBUZ qobuz;
  CTUI_WM_QOBUZ_CONF conf;
  CTUI_WM_QOBUZ_USER user;
  char dir[4096];
  char err[512];

  if (setup(&qobuz, &conf, dir, sizeof dir, &user, 0) != 0) {
    return 1;
  }

  char line[4096] = "";
  if (arg) {
    snprintf(line, sizeof line, "%s", arg);
  }

  else {
    char *url = ctui_wm_qobuz_signin_url(&qobuz, conf.redirect);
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
  int rc = ctui_wm_qobuz_login(&qobuz, code, &user, err, sizeof err);

  explicit_bzero(code, sizeof code);
  if (rc != 0 ||
      ctui_wm_qobuz_session_save(dir, &qobuz, &user, err, sizeof err)) {
    fprintf(stderr, "ctui-qobuz: %s\n", err);
    explicit_bzero(qobuz.token, sizeof qobuz.token);
    return 1;
  }

  explicit_bzero(qobuz.token, sizeof qobuz.token);
  print_user(&user);
  return 0;
}

static int whoami(void) {
  CTUI_WM_QOBUZ qobuz;
  CTUI_WM_QOBUZ_CONF conf;
  CTUI_WM_QOBUZ_USER user;
  CTUI_WM_QOBUZ_USER now;
  char dir[4096];
  char err[512];

  if (setup(&qobuz, &conf, dir, sizeof dir, &user, 1) != 0) {
    return 1;
  }

  /* asked again: the subscription may have changed, the token expired */
  CTUI_WM_QOBUZ_PARAM extra[] = {{"extra", "partner"}};
  CTUI_JSON *json = ctui_wm_qobuz_post(&qobuz, "user/login", extra, 1, 0, NULL,
                                       err, sizeof err);
  int rc = json &&
           ctui_wm_qobuz_user_parse(json, &qobuz, &now, err, sizeof err) == 0;

  ctui_json_free(json);
  if (!rc) {
    fprintf(stderr, "ctui-qobuz: %s\n", err);
    explicit_bzero(qobuz.token, sizeof qobuz.token);
    return 1;
  }

  ctui_wm_qobuz_session_save(dir, &qobuz, &now, err, sizeof err);
  explicit_bzero(qobuz.token, sizeof qobuz.token);
  print_user(&now);

  return 0;
}

static int purchases(void) {
  CTUI_WM_QOBUZ qobuz;
  CTUI_WM_QOBUZ_CONF conf;
  CTUI_WM_QOBUZ_USER user;
  char dir[4096];
  char err[512];

  if (setup(&qobuz, &conf, dir, sizeof dir, &user, 1) != 0) {
    return 1;
  }

  CTUI_WM_QOBUZ_ALBUMS albums = {0};
  int rc = ctui_wm_qobuz_purchases(&qobuz, &albums, err, sizeof err);

  explicit_bzero(qobuz.token, sizeof qobuz.token);
  if (rc != 0) {
    fprintf(stderr, "ctui-qobuz: %s\n", err);
    ctui_wm_qobuz_albums_free(&albums);
    return 1;
  }

  for (int i = 0; i < albums.n; i++) {
    const CTUI_WM_QOBUZ_ALBUM *album = &albums.a[i];
    if (album->n == 1) {
      printf("track  %s - %s (from %s)\n", album->t[0].artist,
             album->t[0].title, album->title);
    }

    else {
      printf("album  %s - %s%s%.4s%s, %d tracks\n", album->artist, album->title,
             album->date[0] ? " (" : "", album->date, album->date[0] ? ")" : "",
             album->total);
    }
  }

  if (!albums.n) {
    printf("no purchases\n");
  }

  ctui_wm_qobuz_albums_free(&albums);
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
  }

  else {
    fprintf(stderr, "\r\033[K  %.1f MB", got / 1e6);
  }
}

static int sync_(int dry) {
  CTUI_WM_QOBUZ qobuz;
  CTUI_WM_QOBUZ_CONF conf;
  CTUI_WM_QOBUZ_USER user;
  char dir[4096];
  char err[512];

  if (setup(&qobuz, &conf, dir, sizeof dir, &user, 1) != 0) {
    return 1;
  }

  CTUI_WM_QOBUZ_ALBUMS albums = {0};
  CTUI_WM_QOBUZ_SYNCED synced = {0};
  CTUI_WM_QOBUZ_SYNC qobuz_sync = {.q = &qobuz,
                                   .c = &conf,
                                   .dir = dir,
                                   .dry = dry,
                                   .say = say,
                                   .progress = progress};
  int rc = ctui_wm_qobuz_purchases(&qobuz, &albums, err, sizeof err);

  if (rc == 0) {
    rc = ctui_wm_qobuz_sync(&qobuz_sync, &albums, &synced, err, sizeof err);
  }

  explicit_bzero(qobuz.token, sizeof qobuz.token);
  ctui_wm_qobuz_albums_free(&albums);

  if (isatty(2)) {
    fprintf(stderr, "\r\033[K");
  }

  if (qobuz.ncand > 1 && qobuz.signs) {
    printf("app_secret #%d of %d signs: keep only that one in %s\n",
           qobuz.signs, qobuz.ncand, conf.path);
  }

  else if (qobuz.ncand > 1 && !dry && synced.failed) {
    printf("none of the %d app_secret keys may sign (see the errors)\n",
           qobuz.ncand);
  }

  if (rc != 0) {
    fprintf(stderr, "ctui-qobuz: %s\n", err);
    return 1;
  }

  printf("%d %s, %d already there, %d failed (%s)\n", synced.fetched,
         dry ? "to fetch" : "fetched", synced.there, synced.failed,
         conf.music_dir);
  return synced.failed ? 1 : 0;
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
