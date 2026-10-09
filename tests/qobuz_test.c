/* ctui-qobuz's logic (apps/qobuz): the web player's request signature and
 * URLs, the sign-in address and the code pasted back, Qobuz's error
 * replies, qobuz.json read (the user's keys, the file's mode), the login
 * (oauth/callback, then user/login) and the session saved, albums, tracks,
 * purchases and file replies read, a FLAC's head retagged (whole and fed
 * in pieces), the names and paths a purchase goes to, the memo, and a
 * whole sync over a fake Qobuz (an album bought whole, a single track, a
 * sample refused, a file already there, a second sync fetching nothing). */
#define _POSIX_C_SOURCE 200809L

#include "qobuz/account.h"
#include "qobuz/api.h"
#include "qobuz/catalog.h"
#include "qobuz/flac.h"
#include "qobuz/sync.h"

#include "ctui.h"
#include "ctui_test.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define SECRET "0123456789abcdef0123456789abcdef"

static char g_dir[128];

/* --- a fake Qobuz --- */

static unsigned char g_flac[512];
static size_t g_flac_len;
static char g_log[64][1200]; /* "METHOD url [token]" per request */
static int g_nlog;
static int g_bad_sig;

static void logreq(const CTUI_WM_HTTP_REQ *req) {
  const char *tok = "";
  for (int i = 0; req->headers && req->headers[i]; i++) {
    if (!strncmp(req->headers[i], "X-User-Auth-Token: ", 19)) {
      tok = req->headers[i] + 19;
    }
  }
  if (g_nlog < 64) {
    snprintf(g_log[g_nlog++], sizeof g_log[0], "%s %s %s",
             req->method ? req->method : "GET", req->url, tok);
  }
}

/* a query parameter's value in url into out ("" when missing) */
static const char *qv(const char *url, const char *k, char *out, size_t cap) {
  char pat[64];
  snprintf(pat, sizeof pat, "%s=", k);
  out[0] = '\0';
  for (const char *s = strchr(url, '?'); s; s = strchr(s + 1, '&')) {
    if (!strncmp(s + 1, pat, strlen(pat))) {
      size_t n = strcspn(s + 1 + strlen(pat), "&");
      snprintf(out, cap, "%.*s", (int)n, s + 1 + strlen(pat));
    }
  }
  return out;
}

static const char *ALBUM =
    "{\"id\": \"A1\", \"title\": \"Night Songs\", \"version\": \"Deluxe\", "
    "\"artist\": {\"name\": \"The Band\"}, \"release_date_original\": "
    "\"2011-03-14\", \"genre\": {\"name\": \"Rock\"}, \"label\": {\"name\": "
    "\"Label\"}, \"upc\": \"0123\", \"media_count\": 1, \"tracks_count\": 2, "
    "\"image\": {\"large\": \"https://img.test/a1.jpg\"}, \"tracks\": "
    "{\"items\": [{\"id\": 11, \"title\": \"Opening/Intro\", "
    "\"track_number\": 1, \"performer\": {\"name\": \"The Band\"}, \"isrc\": "
    "\"GB0001\", \"duration\": 200, \"maximum_bit_depth\": 24, "
    "\"maximum_sampling_rate\": 96}, {\"id\": 12, \"title\": \"Second\", "
    "\"version\": \"Live\", \"track_number\": 2}]}}";

static int body(int status, const char *b, CTUI_WM_HTTP_REPLY *rep) {
  rep->status = status;
  rep->body = strdup(b);
  rep->len = strlen(b);
  return 0;
}

static int fake_http(const CTUI_WM_HTTP_REQ *req, CTUI_WM_HTTP_REPLY *rep,
                     char *err, size_t err_cap) {
  logreq(req);
  memset(rep, 0, sizeof *rep);
  const char *u = req->url;
  char v[256], w[256];
  if (!strncmp(u, "https://nowhere.test/", 21)) {
    snprintf(err, err_cap, "connection refused");
    return -1;
  }
  if (strstr(u, "/oauth/callback?")) {
    if (!strcmp(qv(u, "code", v, sizeof v), "good") &&
        !strcmp(qv(u, "private_key", w, sizeof w), "PK")) {
      return body(200, "{\"token\": \"tok123\", \"user_id\": 42}", rep);
    }
    return body(400,
                "{\"status\": \"error\", \"code\": 400, \"message\": "
                "\"Invalid code\"}",
                rep);
  }
  if (strstr(u, "/user/login?")) {
    return body(200,
                "{\"user\": {\"id\": 42, \"display_name\": \"Neuro\", "
                "\"credential\": {\"label\": \"x\", \"parameters\": "
                "{\"short_label\": \"Studio\", \"lossless_streaming\": true, "
                "\"hires_streaming\": true}}}}",
                rep);
  }
  if (strstr(u, "/purchase/getUserPurchases?")) {
    if (!strcmp(qv(u, "type", v, sizeof v), "albums")) {
      return body(200,
                  "{\"albums\": {\"offset\": 0, \"limit\": 50, \"total\": 1, "
                  "\"items\": [{\"id\": \"A1\", \"title\": \"Night Songs\", "
                  "\"artist\": {\"name\": \"The Band\"}, \"tracks_count\": "
                  "2}]}}",
                  rep);
    }
    return body(200,
                "{\"tracks\": {\"offset\": 0, \"limit\": 50, \"total\": 1, "
                "\"items\": [{\"id\": 21, \"title\": \"Single\", "
                "\"performer\": {\"name\": \"Solo\"}, \"track_number\": 1, "
                "\"album\": {\"id\": \"A2\", \"title\": \"Single\", "
                "\"artist\": {\"name\": \"Solo\"}, \"released_at\": "
                "1600000000}}]}}",
                rep);
  }
  if (strstr(u, "/album/get?")) {
    return body(200, ALBUM, rep);
  }
  if (strstr(u, "/track/getFileUrl?")) {
    char ts[32], sig[64], id[32], fmt[8], intent[32], want[33];
    qv(u, "request_ts", ts, sizeof ts);
    qv(u, "request_sig", sig, sizeof sig);
    qv(u, "track_id", id, sizeof id);
    qv(u, "format_id", fmt, sizeof fmt);
    qv(u, "intent", intent, sizeof intent);
    CTUI_WM_QOBUZ_PARAM p[] = {
        {"track_id", id}, {"format_id", fmt}, {"intent", intent}};
    ctui_wm_qobuz_sign("track/getFileUrl", p, 3, ts, SECRET, want);
    if (strcmp(sig, want) || strcmp(intent, "download")) {
      g_bad_sig++;
      return body(400,
                  "{\"status\": \"error\", \"code\": 400, \"message\": "
                  "\"Invalid Request Signature parameter (request_sig)\"}",
                  rep);
    }
    if (!strcmp(id, "12")) {
      return body(200,
                  "{\"track_id\": 12, \"sample\": true, \"url\": "
                  "\"https://cdn.test/12.flac\"}",
                  rep);
    }
    char b[256];
    snprintf(b, sizeof b,
             "{\"track_id\": %s, \"url\": \"https://cdn.test/%s.flac\", "
             "\"format_id\": 27, \"mime_type\": \"audio/flac\", "
             "\"bit_depth\": 24, \"sampling_rate\": 96}",
             id, id);
    return body(200, b, rep);
  }
  snprintf(err, err_cap, "unexpected %s", u);
  return -1;
}

static int fake_header(const CTUI_WM_HTTP_REPLY *rep, const char *name,
                       char *val, size_t cap) {
  (void)rep;
  (void)name;
  (void)val;
  (void)cap;
  return 0;
}

static int fake_stream(const CTUI_WM_HTTP_REQ *req,
                       const CTUI_WM_HTTP_SINK *sink, CTUI_WM_HTTP_REPLY *rep,
                       char *err, size_t err_cap) {
  logreq(req);
  memset(rep, 0, sizeof *rep);
  rep->body = strdup("");
  const char *data;
  size_t len;
  if (strstr(req->url, "https://cdn.test/")) {
    data = (const char *)g_flac;
    len = g_flac_len;
  } else if (!strcmp(req->url, "https://img.test/a1.jpg")) {
    data = "JPEGDATA";
    len = 8;
  } else {
    snprintf(err, err_cap, "unexpected %s", req->url);
    return -1;
  }
  rep->status = 200;
  if (sink->head && sink->head(sink->ctx, rep)) {
    return 0;
  }
  for (size_t at = 0; at < len; at += 7) {
    if (sink->body(sink->ctx, data + at, len - at < 7 ? len - at : 7)) {
      return 0;
    }
  }
  return 0;
}

static const CTUI_WM_NET_OPS FAKE = {
    .http = fake_http, .header = fake_header, .http_stream = fake_stream};

/* --- a FLAC file --- */

static size_t put_block(unsigned char *p, int last, int type, const void *data,
                        size_t len) {
  p[0] = (unsigned char)((last ? 0x80 : 0) | type);
  p[1] = (unsigned char)(len >> 16);
  p[2] = (unsigned char)(len >> 8);
  p[3] = (unsigned char)len;
  memcpy(p + 4, data, len);
  return 4 + len;
}

static size_t put32(unsigned char *p, uint32_t v) {
  p[0] = (unsigned char)v;
  p[1] = (unsigned char)(v >> 8);
  p[2] = (unsigned char)(v >> 16);
  p[3] = (unsigned char)(v >> 24);
  return 4;
}

/* fLaC, STREAMINFO, a comment (vendor "ref": TITLE=old,
 * REPLAYGAIN_TRACK_GAIN=-3 dB), padding, then "AUDIO..." */
static size_t make_flac(unsigned char *out) {
  unsigned char si[34] = {0}, vc[128];
  size_t n = 0;
  n += put32(vc + n, 3);
  memcpy(vc + n, "ref", 3);
  n += 3;
  n += put32(vc + n, 2);
  static const char *c[] = {"TITLE=old", "REPLAYGAIN_TRACK_GAIN=-3 dB"};
  for (int i = 0; i < 2; i++) {
    n += put32(vc + n, (uint32_t)strlen(c[i]));
    memcpy(vc + n, c[i], strlen(c[i]));
    n += strlen(c[i]);
  }
  unsigned char pad[10] = {0};
  size_t at = 0;
  memcpy(out, "fLaC", 4);
  at = 4;
  at += put_block(out + at, 0, 0, si, sizeof si);
  at += put_block(out + at, 0, 4, vc, n);
  at += put_block(out + at, 1, 1, pad, sizeof pad);
  memcpy(out + at, "AUDIO-FRAMES-0123456789", 23);
  return at + 23;
}

/* the comments of FLAC data (len bytes) joined by '|' into out, the
 * blocks' types as digits into types ("041": last one padding) */
static int comments(const unsigned char *d, size_t len, char *out, size_t cap,
                    char *types, size_t tcap) {
  out[0] = types[0] = '\0';
  if (len < 4 || memcmp(d, "fLaC", 4)) {
    return -1;
  }
  size_t at = 4, nt = 0;
  for (int last = 0; !last;) {
    if (at + 4 > len) {
      return -1;
    }
    last = d[at] & 0x80;
    int type = d[at] & 0x7f;
    size_t bl = (size_t)d[at + 1] << 16 | (size_t)d[at + 2] << 8 | d[at + 3];
    if (nt + 2 < tcap) {
      types[nt++] = (char)('0' + type);
      types[nt] = '\0';
    }
    if (type == 4) {
      const unsigned char *p = d + at + 4;
      uint32_t vl = p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24;
      size_t o = 4 + vl;
      uint32_t cnt =
          p[o] | p[o + 1] << 8 | p[o + 2] << 16 | (uint32_t)p[o + 3] << 24;
      o += 4;
      snprintf(out, cap, "vendor=%.*s", (int)vl, p + 4);
      for (uint32_t i = 0; i < cnt; i++) {
        uint32_t cl =
            p[o] | p[o + 1] << 8 | p[o + 2] << 16 | (uint32_t)p[o + 3] << 24;
        size_t ol = strlen(out);
        snprintf(out + ol, cap - ol, "|%.*s", (int)cl, p + o + 4);
        o += 4 + cl;
      }
    }
    at += 4 + bl;
  }
  return (int)at;
}

/* --- the tests --- */

static void test_sign(void) {
  char sig[33];
  CTUI_WM_QOBUZ_PARAM p[] = {
      {"track_id", "123456"}, {"format_id", "27"}, {"intent", "download"}};
  ctui_wm_qobuz_sign("track/getFileUrl", p, 3, "1700000000", SECRET, sig);
  CTUI_TEST_ASSERT(!strcmp(sig, "d4a06def241c40820ed492e128f56673"),
                   "sign: getFileUrl's parameters sorted by name (%s)", sig);
  ctui_wm_qobuz_sign("userLibrary/getAlbumsList", NULL, 0, "1700000000", SECRET,
                     sig);
  CTUI_TEST_ASSERT(!strcmp(sig, "a57950bae6df412041c45937975664a0"),
                   "sign: a method without parameters");

  CTUI_WM_QOBUZ q;
  ctui_wm_qobuz_init(&q, &FAKE);
  snprintf(q.app_id, sizeof q.app_id, "100000000");
  snprintf(q.secret, sizeof q.secret, SECRET);
  CTUI_WM_QOBUZ_PARAM s[] = {{"query", "a b&c/é"}};
  char *url = ctui_wm_qobuz_url(&q, "catalog/search", s, 1, 0, 0);
  CTUI_TEST_ASSERT(
      url && !strcmp(url, "https://www.qobuz.com/api.json/0.2/catalog/search"
                          "?query=a%20b%26c%2F%C3%A9"),
      "url: values encoded as encodeURIComponent() does (%s)",
      url ? url : "none");
  free(url);
  url = ctui_wm_qobuz_url(&q, "track/getFileUrl", p, 3, 1, 1700000000);
  CTUI_TEST_ASSERT(url && strstr(url, "&request_ts=1700000000&request_sig="
                                      "d4a06def241c40820ed492e128f56673"),
                   "url: a signed one carries its time and signature");
  free(url);
  CTUI_TEST_ASSERT(!ctui_wm_qobuz_url(&q, "nomethod", NULL, 0, 0, 0) &&
                       !ctui_wm_qobuz_url(&q, "a/b/c", NULL, 0, 0, 0) &&
                       !ctui_wm_qobuz_url(&q, "/b", NULL, 0, 0, 0),
                   "url: a method is object/name");

  url = ctui_wm_qobuz_signin_url(&q, "http://localhost/");
  CTUI_TEST_ASSERT(url && !strcmp(url, "https://www.qobuz.com/signin/oauth?"
                                       "ext_app_id=100000000&redirect_url="
                                       "http%3A%2F%2Flocalhost%2F"),
                   "signin: the address the user opens (%s)",
                   url ? url : "none");
  free(url);
  char code[64];
  CTUI_TEST_ASSERT(ctui_wm_qobuz_code("http://localhost/?code=ab%2Bc&x=1\n",
                                      code, sizeof code) == 0 &&
                       !strcmp(code, "ab+c"),
                   "code: from the address the browser landed on, decoded");
  CTUI_TEST_ASSERT(
      ctui_wm_qobuz_code("http://localhost/?code_autorisation=qb%3D1&s=2", code,
                         sizeof code) == 0 &&
          !strcmp(code, "qb=1"),
      "code: Qobuz's code_autorisation");
  CTUI_TEST_ASSERT(
      ctui_wm_qobuz_code("http://localhost/?code_autorisation=a+b%2Bc", code,
                         sizeof code) == 0 &&
          !strcmp(code, "a b+c"),
      "code: a '+' is a blank, as the web player reads it");
  CTUI_TEST_ASSERT(
      ctui_wm_qobuz_code("http://localhost/?code=x&code_autorisation=y", code,
                         sizeof code) == 0 &&
          !strcmp(code, "y"),
      "code: code_autorisation before a plain code");
  CTUI_TEST_ASSERT(ctui_wm_qobuz_code("  xyz123\n", code, sizeof code) == 0 &&
                       !strcmp(code, "xyz123"),
                   "code: pasted alone");
  CTUI_TEST_ASSERT(
      ctui_wm_qobuz_code("https://x/?error=denied", code, sizeof code) != 0 &&
          ctui_wm_qobuz_code("https://x/?nocode=1", code, sizeof code) != 0 &&
          ctui_wm_qobuz_code("", code, sizeof code) != 0 &&
          ctui_wm_qobuz_code("https://x/?code=a%0Ab", code, sizeof code) != 0,
      "code: none in it, or a control character in it");

  char err[256];
  int c;
  CTUI_JSON *j = ctui_wm_qobuz_reply(
      400,
      "{\"status\": \"error\", \"code\": 400, \"message\": \"Invalid "
      "Request\"}",
      &c, err, sizeof err);
  CTUI_TEST_ASSERT(!j && c == 400 && !strcmp(err, "400: Invalid Request"),
                   "reply: Qobuz's error said as it says it (%s)", err);
  j = ctui_wm_qobuz_reply(502, "<html>", &c, err, sizeof err);
  CTUI_TEST_ASSERT(!j && c == 502 && !strcmp(err, "HTTP 502"),
                   "reply: a proxy's page is its HTTP status");
  j = ctui_wm_qobuz_reply(200, "[1]", &c, err, sizeof err);
  CTUI_TEST_ASSERT(!j && c == 0, "reply: a 200 that isn't an object");
}

static void write_text(const char *path, const char *s, int mode) {
  FILE *f = fopen(path, "w");
  if (f) {
    fputs(s, f);
    fclose(f);
  }
  chmod(path, (mode_t)mode);
}

static void test_conf(void) {
  char path[256], warn[256], err[256];
  snprintf(path, sizeof path, "%s/qobuz.json", g_dir);
  CTUI_WM_QOBUZ q;
  CTUI_WM_QOBUZ_CONF c;
  ctui_wm_qobuz_init(&q, &FAKE);
  write_text(path,
             "{\"app_id\": \"100000000\", \"app_secret\": \"" SECRET "\",\n"
             " \"private_key\": \"PK\", // the user's\n"
             " \"music_dir\": \"~/Muzak\", \"format\": 6,\n"
             " \"api\": \"http://127.0.0.1:9/api.json/0.2\"}",
             0600);
  int rc =
      ctui_wm_qobuz_conf_load(path, &q, &c, warn, sizeof warn, err, sizeof err);
  char want[300];
  snprintf(want, sizeof want, "%s/Muzak", getenv("HOME"));
  CTUI_TEST_ASSERT(rc == 0 && !strcmp(q.app_id, "100000000") &&
                       !strcmp(q.secret, SECRET) &&
                       !strcmp(q.private_key, "PK") && c.format == 6 &&
                       !strcmp(c.music_dir, want) && !warn[0] &&
                       !strcmp(q.api, "http://127.0.0.1:9/api.json/0.2/") &&
                       !strcmp(c.redirect, "http://localhost/"),
                   "conf: the keys, ~ expanded, the API's base with its "
                   "'/', the defaults (%s)",
                   err);
  chmod(path, 0644);
  rc =
      ctui_wm_qobuz_conf_load(path, &q, &c, warn, sizeof warn, err, sizeof err);
  CTUI_TEST_ASSERT(rc == 0 && strstr(warn, "chmod 600"),
                   "conf: a file others can read is said");
  write_text(path,
             "{\"app_id\": \"1\", \"app_secret\": \"has space\", "
             "\"private_key\": \"PK\"}",
             0600);
  rc = ctui_wm_qobuz_conf_load(path, &q, &c, NULL, 0, err, sizeof err);
  CTUI_TEST_ASSERT(rc != 0 && strstr(err, "app_secret"),
                   "conf: a key with a blank in it (%s)", err);
  write_text(path,
             "{\"app_id\": \"1\", \"app_secret\": [\"one\", \"two\"], "
             "\"private_key\": \"p\"}",
             0600);
  rc = ctui_wm_qobuz_conf_load(path, &q, &c, NULL, 0, err, sizeof err);
  CTUI_TEST_ASSERT(rc == 0 && q.ncand == 2 && !strcmp(q.secret, "one") &&
                       !strcmp(q.cand[1], "two") && !q.signs,
                   "conf: app_secret as a list, the first one signing first");
  write_text(path,
             "{\"app_id\": \"1\", \"app_secret\": [\"one\", 2], "
             "\"private_key\": \"p\"}",
             0600);
  rc = ctui_wm_qobuz_conf_load(path, &q, &c, NULL, 0, err, sizeof err);
  CTUI_TEST_ASSERT(rc != 0 && strstr(err, "#2"), "conf: a list's bad key (%s)",
                   err);
  write_text(path, "{\"app_id\": \"1\", \"app_secret\": \"s\"}", 0600);
  rc = ctui_wm_qobuz_conf_load(path, &q, &c, NULL, 0, err, sizeof err);
  CTUI_TEST_ASSERT(rc != 0 && strstr(err, "private_key"),
                   "conf: a key missing");
  write_text(path,
             "{\"app_id\": \"1\", \"app_secret\": \"s\", "
             "\"private_key\": \"p\", \"format\": 99}",
             0600);
  rc = ctui_wm_qobuz_conf_load(path, &q, &c, NULL, 0, err, sizeof err);
  CTUI_TEST_ASSERT(rc != 0 && strstr(err, "format"),
                   "conf: a format Qobuz has no such one of");
  unlink(path);
  rc = ctui_wm_qobuz_conf_load(path, &q, &c, NULL, 0, err, sizeof err);
  CTUI_TEST_ASSERT(rc != 0, "conf: no file");
}

static void keys(CTUI_WM_QOBUZ *q) {
  ctui_wm_qobuz_init(q, &FAKE);
  snprintf(q->app_id, sizeof q->app_id, "100000000");
  snprintf(q->secret, sizeof q->secret, SECRET);
  snprintf(q->private_key, sizeof q->private_key, "PK");
}

static void test_login(void) {
  CTUI_WM_QOBUZ q;
  CTUI_WM_QOBUZ_USER u;
  char err[256];
  keys(&q);
  g_nlog = 0;
  int rc = ctui_wm_qobuz_login(&q, "good", &u, err, sizeof err);
  CTUI_TEST_ASSERT(rc == 0 && !strcmp(q.token, "tok123") && u.user_id == 42 &&
                       !strcmp(u.name, "Neuro") && !strcmp(u.plan, "Studio") &&
                       u.lossless && u.hires,
                   "login: the code for a token, then user/login (%s)", err);
  CTUI_TEST_ASSERT(g_nlog == 2 && !strncmp(g_log[0], "GET ", 4) &&
                       g_log[0][strlen(g_log[0]) - 1] == ' ' &&
                       !strncmp(g_log[1], "POST ", 5) &&
                       strstr(g_log[1], "user/login?extra=partner tok123"),
                   "login: the callback without a token, user/login POSTed "
                   "with it");
  rc = ctui_wm_qobuz_login(&q, "bad", &u, err, sizeof err);
  CTUI_TEST_ASSERT(rc != 0 && !q.token[0] && strstr(err, "Invalid code"),
                   "login: a refused code (%s)", err);

  CTUI_WM_QOBUZ_USER v = {.user_id = 42, .lossless = 1};
  snprintf(v.name, sizeof v.name, "Ne\"uro");
  snprintf(q.token, sizeof q.token, "tok123");
  rc = ctui_wm_qobuz_session_save(g_dir, &q, &v, err, sizeof err);
  char path[256];
  snprintf(path, sizeof path, "%s/session.json", g_dir);
  struct stat st;
  CTUI_TEST_ASSERT(rc == 0 && stat(path, &st) == 0 &&
                       (st.st_mode & 0777) == 0600,
                   "session: saved for the user alone");
  CTUI_WM_QOBUZ q2;
  keys(&q2);
  rc = ctui_wm_qobuz_session_load(g_dir, &q2, &u, err, sizeof err);
  CTUI_TEST_ASSERT(rc == 0 && !strcmp(q2.token, "tok123") && u.user_id == 42 &&
                       !strcmp(u.name, "Ne\"uro") && u.lossless && !u.hires,
                   "session: read back");
  CTUI_TEST_ASSERT(
      ctui_wm_qobuz_session_remove(g_dir) == 0 &&
          ctui_wm_qobuz_session_load(g_dir, &q2, &u, err, sizeof err) == 1,
      "session: removed, then none");
}

static void test_catalog(void) {
  char err[256];
  CTUI_JSON *j = ctui_json_parse(ALBUM, err, sizeof err);
  CTUI_WM_QOBUZ_ALBUM a;
  int rc = ctui_wm_qobuz_album_parse(j, &a, err, sizeof err);
  ctui_json_free(j);
  CTUI_TEST_ASSERT(
      rc == 0 && !strcmp(a.id, "A1") &&
          !strcmp(a.title, "Night Songs (Deluxe)") &&
          !strcmp(a.artist, "The Band") && !strcmp(a.date, "2011-03-14") &&
          !strcmp(a.genre, "Rock") && a.total == 2 && a.discs == 1 && a.n == 2,
      "album: read, its version in its title");
  CTUI_TEST_ASSERT(a.n == 2 && a.t[0].id == 11 && a.t[0].bits == 24 &&
                       a.t[0].khz == 96 && !strcmp(a.t[0].isrc, "GB0001") &&
                       !strcmp(a.t[1].title, "Second (Live)") &&
                       !strcmp(a.t[1].artist, "The Band") && a.t[1].disc == 1,
                   "album: its tracks, the album's artist where one has "
                   "none");

  CTUI_WM_QOBUZ_ALBUMS l = {0};
  int total;
  j = ctui_json_parse(
      "{\"tracks\": {\"total\": 3, \"items\": [{\"id\": 21, \"title\": "
      "\"S\", \"album\": {\"id\": 99, \"title\": \"Al\", \"released_at\": "
      "1600000000}}, {\"id\": 22}, {\"title\": \"no id\", \"album\": {\"id\": "
      "\"X\"}}]}}",
      err, sizeof err);
  int got =
      ctui_wm_qobuz_purchases_parse(j, "tracks", &l, &total, err, sizeof err);
  ctui_json_free(j);
  CTUI_TEST_ASSERT(got == 1 && total == 3 && l.n == 1 && l.a[0].n == 1 &&
                       !strcmp(l.a[0].id, "99") &&
                       !strcmp(l.a[0].date, "2020-09-13") &&
                       l.a[0].t[0].id == 21,
                   "purchases: a track as its album holding it; those "
                   "without an album or id skipped");
  ctui_wm_qobuz_albums_free(&l);
  j = ctui_json_parse("{\"albums\": 5}", err, sizeof err);
  CTUI_TEST_ASSERT(ctui_wm_qobuz_purchases_parse(j, "albums", &l, &total, err,
                                                 sizeof err) < 0,
                   "purchases: no list");
  ctui_json_free(j);

  CTUI_WM_QOBUZ_FILE f;
  static const struct {
    const char *json, *why;
  } files[] = {
      {"{\"url\": \"https://x/1\", \"sample\": true}", "sample"},
      {"{\"url_template\": \"https://x/$SEGMENT$\"}", "segments"},
      {"{\"format_id\": 5}", "no file"},
      {"{\"url\": \"file:///etc/passwd\"}", "web address"},
  };
  for (size_t i = 0; i < sizeof files / sizeof *files; i++) {
    j = ctui_json_parse(files[i].json, err, sizeof err);
    rc = ctui_wm_qobuz_file_parse(j, &f, err, sizeof err);
    ctui_json_free(j);
    CTUI_TEST_ASSERT(rc != 0 && strstr(err, files[i].why), "file: refused: %s",
                     err);
    ctui_wm_qobuz_file_free(&f);
  }
  j = ctui_json_parse("{\"url\": \"https://x/1\", \"format_id\": 7, "
                      "\"bit_depth\": 24, \"sampling_rate\": 88.2, "
                      "\"mime_type\": \"audio/flac\"}",
                      err, sizeof err);
  rc = ctui_wm_qobuz_file_parse(j, &f, err, sizeof err);
  ctui_json_free(j);
  CTUI_TEST_ASSERT(rc == 0 && f.format == 7 && f.bits == 24 && f.khz == 88.2 &&
                       !strcmp(f.mime, "audio/flac"),
                   "file: its format");
  ctui_wm_qobuz_file_free(&f);

  char name[200];
  ctui_wm_qobuz_name_part("AC/DC\x01: .Live.. ", name, sizeof name);
  CTUI_TEST_ASSERT(!strcmp(name, "AC-DC: .Live"),
                   "name: '/' as '-', controls and trailing dots gone (%s)",
                   name);
  ctui_wm_qobuz_name_part("..hidden", name, sizeof name);
  CTUI_TEST_ASSERT(!strcmp(name, "_.hidden"), "name: no leading dot");
  ctui_wm_qobuz_name_part(" ..", name, sizeof name);
  CTUI_TEST_ASSERT(!strcmp(name, "_"), "name: nothing left");
  char longs[400] = "";
  for (int i = 0; i < 119; i++) {
    strcat(longs, "a");
  }
  strcat(longs, "\xc3\xa9tail");
  ctui_wm_qobuz_name_part(longs, name, sizeof name);
  CTUI_TEST_ASSERT(strlen(name) == 119,
                   "name: cut before a character, not inside it (%zu)",
                   strlen(name));

  char path[4096];
  rc = ctui_wm_qobuz_track_path("/m", &a, &a.t[0], "flac", path, sizeof path);
  CTUI_TEST_ASSERT(
      rc == 0 &&
          !strcmp(
              path,
              "/m/The Band/Night Songs (Deluxe) (2011)/01 Opening-Intro.flac"),
      "path: artist / album (year) / NN title (%s)", path);
  a.discs = 2;
  a.t[1].disc = 2;
  ctui_wm_qobuz_track_path("/m", &a, &a.t[1], "mp3", path, sizeof path);
  CTUI_TEST_ASSERT(strstr(path, "/2-02 Second (Live).mp3"),
                   "path: the disc first when there are several");
  CTUI_BUF b = {0};
  const char *tags[24];
  int n = ctui_wm_qobuz_tags(&a, &a.t[0], &b, tags, 24);
  int title = 0, total_d = 0, empty = 0;
  for (int i = 0; i < n; i++) {
    title += !strcmp(tags[i], "TITLE=Opening/Intro");
    total_d += !strcmp(tags[i], "DISCTOTAL=2");
    empty += strchr(tags[i], '=')[1] == '\0';
  }
  CTUI_TEST_ASSERT(n > 8 && !tags[n] && title && total_d && !empty,
                   "tags: the track's, the album's, none empty (%d)", n);
  free(b.s);
  ctui_wm_qobuz_album_free(&a);
}

static int collect(void *ctx, const char *buf, size_t n) {
  ctui_buf_add(ctx, buf, n);
  return 0;
}

static void test_flac(void) {
  unsigned char in[512];
  size_t len = make_flac(in);
  const char *tags[] = {"TITLE=New", "ARTIST=Who", "ISRC=", NULL};
  CTUI_BUF out = {0};
  char err[256], cm[1024], types[16];
  long end = ctui_wm_qobuz_flac_retag(in, len, tags, &out, err, sizeof err);
  CTUI_TEST_ASSERT(end == (long)len - 23, "retag: the head's end found");
  int at = comments((unsigned char *)out.s, out.len, cm, sizeof cm, types,
                    sizeof types);
  CTUI_TEST_ASSERT(at > 0 && !strcmp(types, "041") &&
                       !strcmp(cm, "vendor=ref|REPLAYGAIN_TRACK_GAIN=-3 "
                                   "dB|TITLE=New|ARTIST=Who"),
                   "retag: TITLE replaced, the rest kept, an empty one "
                   "skipped, padding last (%s %s)",
                   types, cm);
  CTUI_TEST_ASSERT(at == (int)out.len && out.len == 4 + 38 + (4 + 69) + 4100,
                   "retag: 4 KiB of padding (%zu)", out.len);
  free(out.s);
  memset(&out, 0, sizeof out);
  CTUI_TEST_ASSERT(ctui_wm_qobuz_flac_retag(in, len - 30, tags, &out, err,
                                            sizeof err) == 0 &&
                       !out.s,
                   "retag: a part of the head is \"more\"");
  CTUI_TEST_ASSERT(ctui_wm_qobuz_flac_retag((const unsigned char *)"ID3\x03", 4,
                                            tags, &out, err, sizeof err) < 0 &&
                       ctui_wm_qobuz_flac_retag((const unsigned char *)"fX", 2,
                                                tags, &out, err,
                                                sizeof err) < 0,
                   "retag: not FLAC");
  unsigned char bad[64];
  memcpy(bad, in, 64);
  bad[4] = 4; /* the first block not STREAMINFO */
  CTUI_TEST_ASSERT(
      ctui_wm_qobuz_flac_retag(bad, 64, tags, &out, err, sizeof err) < 0,
      "retag: STREAMINFO not first");

  /* fed a byte at a time: the same file */
  CTUI_BUF whole = {0}, bytes = {0};
  CTUI_WM_QOBUZ_FLAC f = {.tags = tags, .out = collect, .ctx = &whole};
  int rc = ctui_wm_qobuz_flac_feed(&f, (char *)in, len, err, sizeof err);
  rc |= ctui_wm_qobuz_flac_end(&f, err, sizeof err);
  ctui_wm_qobuz_flac_free(&f);
  CTUI_WM_QOBUZ_FLAC g = {.tags = tags, .out = collect, .ctx = &bytes};
  for (size_t i = 0; i < len; i++) {
    rc |= ctui_wm_qobuz_flac_feed(&g, (char *)in + i, 1, err, sizeof err);
  }
  rc |= ctui_wm_qobuz_flac_end(&g, err, sizeof err);
  ctui_wm_qobuz_flac_free(&g);
  CTUI_TEST_ASSERT(
      rc == 0 && whole.len == bytes.len &&
          !memcmp(whole.s, bytes.s, whole.len) &&
          !memcmp(whole.s + whole.len - 23, "AUDIO-FRAMES-0123456789", 23),
      "feed: in pieces as whole, the audio after the head");
  free(whole.s);
  free(bytes.s);
  memset(&whole, 0, sizeof whole);
  CTUI_WM_QOBUZ_FLAC h = {.tags = tags, .out = collect, .ctx = &whole};
  rc = ctui_wm_qobuz_flac_feed(&h, (char *)in, 20, err, sizeof err);
  CTUI_TEST_ASSERT(rc == 0 && ctui_wm_qobuz_flac_end(&h, err, sizeof err) < 0,
                   "feed: a file ending inside its head (%s)", err);
  ctui_wm_qobuz_flac_free(&h);
  free(whole.s);
}

static void test_memo(void) {
  CTUI_WM_QOBUZ_MEMO m = {0};
  char err[256];
  ctui_wm_qobuz_memo_set(&m, 11, "/m/a \"b\".flac");
  ctui_wm_qobuz_memo_set(&m, 12, "/m/c.flac");
  ctui_wm_qobuz_memo_set(&m, 11, "/m/d.flac");
  int rc = ctui_wm_qobuz_memo_save(g_dir, &m, err, sizeof err);
  ctui_wm_qobuz_memo_free(&m);
  rc |= ctui_wm_qobuz_memo_load(g_dir, &m, err, sizeof err);
  CTUI_TEST_ASSERT(rc == 0 && m.n == 2 &&
                       !strcmp(ctui_wm_qobuz_memo_get(&m, 11), "/m/d.flac") &&
                       !strcmp(ctui_wm_qobuz_memo_get(&m, 12), "/m/c.flac") &&
                       !ctui_wm_qobuz_memo_get(&m, 13),
                   "memo: saved, read back, one id once");
  ctui_wm_qobuz_memo_free(&m);
  char path[256];
  snprintf(path, sizeof path, "%s/purchases.json", g_dir);
  unlink(path);
  CTUI_TEST_ASSERT(ctui_wm_qobuz_memo_load(g_dir, &m, err, sizeof err) == 0 &&
                       m.n == 0,
                   "memo: none yet");
}

static int g_said_sample;

static void said(void *ctx, const char *line) {
  (void)ctx;
  g_said_sample += strstr(line, "30 s sample") != NULL;
}

static void test_sync(void) {
  g_flac_len = make_flac(g_flac);
  CTUI_WM_QOBUZ q;
  keys(&q);
  snprintf(q.token, sizeof q.token, "tok123");
  CTUI_WM_QOBUZ_CONF c = {.format = 27};
  snprintf(c.music_dir, sizeof c.music_dir, "%s/music", g_dir);
  char err[256];
  CTUI_WM_QOBUZ_ALBUMS l = {0};
  int rc = ctui_wm_qobuz_purchases(&q, &l, err, sizeof err);
  CTUI_TEST_ASSERT(rc == 0 && l.n == 2 && l.a[0].n == 0 && l.a[1].n == 1,
                   "purchases: an album (its tracks for later), a single "
                   "track (%s)",
                   err);
  /* the user's own copy of the single, where it would go */
  char own[512];
  snprintf(own, sizeof own, "%s/Solo/Single (2020)", c.music_dir);
  ctui_wm_qobuz_mkdirs(own, 0755);
  strcat(own, "/01 Single.flac");
  write_text(own, "mine", 0644);

  /* the secret given as candidates: the wrong ones first */
  snprintf(q.cand[0], sizeof q.cand[0], "wrong1");
  snprintf(q.cand[1], sizeof q.cand[1], "wrong2");
  snprintf(q.cand[2], sizeof q.cand[2], SECRET);
  snprintf(q.secret, sizeof q.secret, "wrong1");
  q.ncand = 3;
  CTUI_WM_QOBUZ_SYNC s = {.q = &q, .c = &c, .dir = g_dir, .say = said};
  CTUI_WM_QOBUZ_SYNCED r;
  g_nlog = 0;
  g_bad_sig = 0;
  rc = ctui_wm_qobuz_sync(&s, &l, &r, err, sizeof err);
  CTUI_TEST_ASSERT(rc == 0 && r.fetched == 1 && r.there == 1 && r.failed == 1 &&
                       g_said_sample == 1,
                   "sync: one fetched, one there, the sample refused and "
                   "said (%d %d %d: %s)",
                   r.fetched, r.there, r.failed, err);
  CTUI_TEST_ASSERT(q.signs == 3 && !strcmp(q.secret, SECRET) && g_bad_sig == 2,
                   "sync: the candidates tried on the first signed call "
                   "only, the third kept (%d, %d refused)",
                   q.signs, g_bad_sig);
  char path[512], cm[1024], types[16];
  snprintf(path, sizeof path,
           "%s/The Band/Night Songs (Deluxe) (2011)/01 Opening-Intro.flac",
           c.music_dir);
  size_t len;
  char *got = ctui_wm_qobuz_read_file(path, &len);
  int at = got ? comments((unsigned char *)got, len, cm, sizeof cm, types,
                          sizeof types)
               : -1;
  CTUI_TEST_ASSERT(at > 0 && strstr(cm, "TITLE=Opening/Intro") &&
                       strstr(cm, "ALBUM=Night Songs (Deluxe)") &&
                       strstr(cm, "REPLAYGAIN_TRACK_GAIN") &&
                       len - (size_t)at == 23,
                   "sync: the file tagged, its audio whole (%s)", cm);
  free(got);
  char cover[512];
  snprintf(cover, sizeof cover,
           "%s/The Band/Night Songs (Deluxe) (2011)/cover.jpg", c.music_dir);
  got = ctui_wm_qobuz_read_file(cover, NULL);
  CTUI_TEST_ASSERT(got && !strcmp(got, "JPEGDATA"), "sync: the cover beside");
  free(got);
  got = ctui_wm_qobuz_read_file(own, NULL);
  CTUI_TEST_ASSERT(got && !strcmp(got, "mine"), "sync: the user's file kept");
  free(got);
  char part[600];
  snprintf(part, sizeof part, "%s.part", path);
  CTUI_TEST_ASSERT(access(part, F_OK) != 0, "sync: no .part left");
  int signed_ok = 1;
  for (int i = 0; i < g_nlog; i++) {
    if (strstr(g_log[i], "getFileUrl") && !strstr(g_log[i], " tok123")) {
      signed_ok = 0;
    }
  }
  CTUI_TEST_ASSERT(signed_ok, "sync: getFileUrl with the user's token");

  /* again: only the sample is asked for */
  ctui_wm_qobuz_albums_free(&l);
  ctui_wm_qobuz_purchases(&q, &l, err, sizeof err);
  g_nlog = 0;
  rc = ctui_wm_qobuz_sync(&s, &l, &r, err, sizeof err);
  int files = 0;
  for (int i = 0; i < g_nlog; i++) {
    files += strstr(g_log[i], "getFileUrl") != NULL;
  }
  CTUI_TEST_ASSERT(rc == 0 && r.fetched == 0 && r.there == 0 && r.failed == 1 &&
                       files == 1,
                   "sync again: what's done isn't asked for (%d %d %d, %d)",
                   r.fetched, r.there, r.failed, files);

  s.dry = 1;
  unlink(path);
  rc = ctui_wm_qobuz_sync(&s, &l, &r, err, sizeof err);
  CTUI_TEST_ASSERT(rc == 0 && r.fetched == 2 && access(path, F_OK) != 0,
                   "sync --dry-run: a removed file would be fetched again, "
                   "nothing written");
  ctui_wm_qobuz_albums_free(&l);

  /* no reply */
  CTUI_WM_QOBUZ bad = q;
  snprintf(bad.api, sizeof bad.api, "https://nowhere.test/");
  CTUI_WM_QOBUZ_ALBUMS none = {0};
  rc = ctui_wm_qobuz_purchases(&bad, &none, err, sizeof err);
  CTUI_TEST_ASSERT(rc != 0 && !strcmp(err, "purchase/getUserPurchases: "
                                           "connection refused"),
                   "purchases: a failed call says its method, not its URL "
                   "(%s)",
                   err);
  ctui_wm_qobuz_albums_free(&none);
}

int main(void) {
  ctui_log_init(E_ERR);
  snprintf(g_dir, sizeof g_dir, "/tmp/ctui-qobuz-test-XXXXXX");
  if (!mkdtemp(g_dir)) {
    return 1;
  }
  test_sign();
  test_conf();
  test_login();
  test_catalog();
  test_flac();
  test_memo();
  test_sync();
  char cmd[256];
  snprintf(cmd, sizeof cmd, "rm -rf '%s'", g_dir);
  if (system(cmd) != 0) {
    printf("couldn't remove %s\n", g_dir);
  }
  return ctui_test_summary();
}
