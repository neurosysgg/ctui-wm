#ifndef CTUI_WM_QOBUZ_ACCOUNT_H
#define CTUI_WM_QOBUZ_ACCOUNT_H

#include "api.h"

#include <stddef.h>

/* What ctui-qobuz keeps. The user's settings (qobuz.json: $CTUI_WM_QOBUZ,
 * else $XDG_CONFIG_HOME/ctui-wm/qobuz.json), written by hand:
 *
 *   {"app_id": "...", "app_secret": "..." or ["...", ...], "private_key":
 * "...", "music_dir": "~/Music/Qobuz", "format": 27, "redirect_url":
 * "http://localhost/"}
 *
 * The first three are the keys a Qobuz app calls with: the user's own
 * (a partner key Qobuz issued them), never shipped or fetched here.
 * app_secret may be a list (up to 8), each tried in turn on the first
 * signed call until one signs (ctui-qobuz says which one did, to keep only
 * that).  music_dir: where purchases go; format:
 * the best one wanted (27 FLAC 24 bit up to 192 kHz, 7 24 bit up to 96, 6 CD, 5
 * MP3); redirect_url: where the sign-in sends the browser back to. "api" and
 * "web" replace Qobuz's endpoints (a fake one's, tools/qobuz_fake.py).
 *
 * The session (the state dir's session.json, 0600): the user's token and
 * what user/login said about them. */

typedef struct {
  char path[4096];
  char music_dir[4096];
  char redirect[1024];
  int format;
} CTUI_WM_QOBUZ_CONF;

/* qobuz.json's path into out: 0, or -1 */
int ctui_wm_qobuz_conf_path(char *out, size_t cap);
/* the state dir ($XDG_STATE_HOME/ctui-qobuz) into out: 0, or -1 */
int ctui_wm_qobuz_dir(char *out, size_t cap);

/* path's settings (NULL: conf_path()'s) into q's keys and `conf`: 0, or -1
 * with why in err (missing, not JSON, a key missing or not a key's
 * shape). A file others may read is said in *warn (NULL: not wanted) */
int ctui_wm_qobuz_conf_load(const char *path, CTUI_WM_QOBUZ *qobuz,
                            CTUI_WM_QOBUZ_CONF *conf, char *warn,
                            size_t warn_cap, char *err, size_t err_cap);

/* who's logged in */
typedef struct {
  long long user_id;
  char name[256];
  char plan[128];      /* the subscription's label ("Studio", ""= none) */
  int lossless, hires; /* streaming in CD quality, in hi-res */
} CTUI_WM_QOBUZ_USER;

/* user/login's reply into `qobuz_user` (and its token into `qobuz`, if it
 * sends one): 0, or -1 with why in err */
int ctui_wm_qobuz_user_parse(const CTUI_JSON *json, CTUI_WM_QOBUZ *qobuz,
                             CTUI_WM_QOBUZ_USER *qobuz_user, char *err,
                             size_t err_cap);
/* oauth/callback's reply: the token into `qobuz`, the user's id into *user_id:
 * 0, or -1 with why in err */
int ctui_wm_qobuz_oauth_parse(const CTUI_JSON *json, CTUI_WM_QOBUZ *qobuz,
                              long long *user_id, char *err, size_t err_cap);

/* the code the user pasted traded for a token, then user/login: 0 with
 * q's token and `user`, or -1 with why in err */
int ctui_wm_qobuz_login(CTUI_WM_QOBUZ *qobuz, const char *code,
                        CTUI_WM_QOBUZ_USER *user, char *err, size_t err_cap);

/* the session saved into dir (0600, replaced whole), read back, removed:
 * 0, or -1 with why in err (read: 1 when there is none) */
int ctui_wm_qobuz_session_save(const char *dir, const CTUI_WM_QOBUZ *qobuz,
                               const CTUI_WM_QOBUZ_USER *user, char *err,
                               size_t err_cap);
int ctui_wm_qobuz_session_load(const char *dir, CTUI_WM_QOBUZ *qobuz,
                               CTUI_WM_QOBUZ_USER *user, char *err,
                               size_t err_cap);
int ctui_wm_qobuz_session_remove(const char *dir);

/* text (len bytes) written to path through a temporary file renamed over
 * it, with mode: 0, or -1 (errno) */
int ctui_wm_qobuz_write_file(const char *path, const char *text, size_t len,
                             int mode);
/* path's contents (NUL-terminated, malloc'd; *len its length, may be
 * NULL), or NULL (errno) */
char *ctui_wm_qobuz_read_file(const char *path, size_t *len);
/* dir and its parents made (the new ones with mode): 0, or -1 */
int ctui_wm_qobuz_mkdirs(const char *dir, int mode);

#endif
