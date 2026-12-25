#ifndef CTUI_WM_QOBUZ_API_H
#define CTUI_WM_QOBUZ_API_H

#include "base/plugin.h"
#include "json/json.h"

#include <stddef.h>
#include <time.h>

/* Qobuz's JSON API (www.qobuz.com/api.json/0.2/), the way its web player
 * calls it (notes/music-streaming.md "Qobuz the web player's way"): every
 * call carries the app id (X-App-Id), a logged-in one the user's token
 * (X-User-Auth-Token); some are signed (request_ts + request_sig, below).
 * The app id, its secret and the OAuth private key are the user's to put
 * in qobuz.json (account.h): this code never fetches them. Blocking, over
 * net (plugins/net's client; the tests pass a fake). */

typedef struct {
  const CTUI_WM_NET_OPS *net;
  char api[512]; /* the methods' base, ending in '/' */
  char web[512]; /* the sign-in pages' ("https://www.qobuz.com") */
  char app_id[64];
  char secret[128]; /* the one signing */
  /* app_secret given as a list: all of it, tried in turn while Qobuz
   * refuses the signature (get_signed() below); which one signed (1-based,
   * 0 none yet) */
  char cand[8][128];
  int ncand, signs;
  char private_key[128];
  char token[1024]; /* the user's, "" before login */
  int timeout_ms;   /* each call (0: 30 s) */
} CTUI_WM_QOBUZ;

/* a call's parameter (both strings, unencoded) */
typedef struct {
  const char *k, *v;
} CTUI_WM_QOBUZ_PARAM;

/* `qobuz` with the public endpoints (the API's, the sign-in's) and no keys */
void ctui_wm_qobuz_init(CTUI_WM_QOBUZ *qobuz, const CTUI_WM_NET_OPS *net);

/* the signature of a call to method ("track/getFileUrl") with
 * qobuz_param[0..count) at `stamp`, as the web player makes it: md5 of the
 * method without its '/', the parameters' names and values sorted by name,
 * `stamp` and the secret */
void ctui_wm_qobuz_sign(const char *method,
                        const CTUI_WM_QOBUZ_PARAM *qobuz_param, int count,
                        const char *stamp, const char *secret, char out[33]);

/* the URL of a call (signed: request_ts = now and request_sig added): a
 * new string, or NULL (out of memory, method not "object/name") */
char *ctui_wm_qobuz_url(const CTUI_WM_QOBUZ *qobuz, const char *method,
                        const CTUI_WM_QOBUZ_PARAM *qobuz_param, int count,
                        int sign, time_t now);

/* the URL the user signs in at (in their browser): it sends them on to
 * redirect with ?code_autorisation=... (a new string, or NULL) */
char *ctui_wm_qobuz_signin_url(const CTUI_WM_QOBUZ *qobuz,
                               const char *redirect);
/* the code in what the user pasted: the address they landed on (its
 * code_autorisation, else its code), or the code itself, into out: 0, or
 * -1 (none in it, or too long) */
int ctui_wm_qobuz_code(const char *pasted, char *out, size_t cap);

/* a reply (HTTP status, body) as JSON: the tree, or NULL with why in err
 * (Qobuz's own {"status":"error","code":C,"message":M} as "C: M"; *code
 * gets C, or the HTTP status, 0 when the body isn't JSON at all) */
CTUI_JSON *ctui_wm_qobuz_reply(int status, const char *body, int *code,
                               char *err, size_t err_cap);

/* a GET of method over the net: its reply's tree, or NULL with why in err
 * (*code as above, -1 when no reply came; code may be NULL) */
CTUI_JSON *ctui_wm_qobuz_get(const CTUI_WM_QOBUZ *qobuz, const char *method,
                             const CTUI_WM_QOBUZ_PARAM *qobuz_param, int count,
                             int sign, int *code, char *err, size_t err_cap);
/* a signed GET: with secrets to try (qobuz->cand), each next one while Qobuz
 * refuses the signature until one signs; that one stays qobuz->secret
 * (qobuz->signs its place). Otherwise as get() */
CTUI_JSON *ctui_wm_qobuz_get_signed(CTUI_WM_QOBUZ *qobuz, const char *method,
                                    const CTUI_WM_QOBUZ_PARAM *qobuz_param,
                                    int count, int *code, char *err,
                                    size_t err_cap);
/* the same as a POST with an empty form (user/login does) */
CTUI_JSON *ctui_wm_qobuz_post(const CTUI_WM_QOBUZ *qobuz, const char *method,
                              const CTUI_WM_QOBUZ_PARAM *qobuz_param, int count,
                              int sign, int *code, char *err, size_t err_cap);

#endif
