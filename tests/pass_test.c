/* The password store over a browser profile (plugins/moz/pass.h, the
 * `pass` slot; notes/password-manager.md "Plan", pw1): logins.json's
 * form fields read, a saved login matched to a page and its form's action
 * the way Firefox does, then a real NSS key database made here (with and
 * without a primary password): a site's logins counted without it, found
 * with their user names, a password decrypted, logins.json replaced by
 * rename picked up. */
/* explicit_bzero(), mkdtemp() */
#define _DEFAULT_SOURCE

#include "logins.h"
#include "pass.h"

#include "ctui.h"
#include "ctui_test.h"

#include <nss.h>
#include <nssb64.h>
#include <pk11pub.h>
#include <pk11sdr.h>
#include <secitem.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static char g_root[64];
static char g_err[512];

static void write_file(const char *dir, const char *name, const char *text) {
  char path[512];
  snprintf(path, sizeof path, "%s/%s", dir, name);
  FILE *file = fopen(path, "w");

  if (file) {
    fputs(text, file);
    fclose(file);
  }
}

static void test_parse(void) {
  CTUI_WM_MOZ_LOGIN *login = NULL;
  int count = 0;
  int rc = ctui_wm_moz_logins_parse(
      "{\"logins\":[{\"id\":7,\"hostname\":\"https://a.test\","
      "\"httpRealm\":null,\"formSubmitURL\":\"https://a.test\","
      "\"usernameField\":\"login\",\"passwordField\":\"pw\","
      "\"guid\":\"{abc}\",\"timeLastUsed\":1700000000123,"
      "\"encryptedUsername\":\"U\",\"encryptedPassword\":\"P\"},"
      "{\"id\":8,\"hostname\":\"https://b.test\",\"httpRealm\":\"Basic\","
      "\"formSubmitURL\":null,\"encryptedUsername\":\"U\","
      "\"encryptedPassword\":\"P\"}]}",
      &login, &count, g_err, sizeof g_err);

  CTUI_TEST_ASSERT(rc == 0 && count == 2, "two logins");
  if (count == 2) {
    CTUI_TEST_ASSERT(
        login[0].action && !strcmp(login[0].action, "https://a.test") &&
            !strcmp(login[0].user_field, "login") &&
            !strcmp(login[0].pass_field, "pw") &&
            !strcmp(login[0].guid, "{abc}") && login[0].used == 1700000000123LL,
        "a form's login: its action, fields, guid, last use");
    CTUI_TEST_ASSERT(!login[1].action && !strcmp(login[1].realm, "Basic") &&
                         !strcmp(login[1].guid, "8") && !*login[1].user_field &&
                         login[1].used == 0,
                     "an HTTP auth login: no action; no guid: its id");
  }

  ctui_wm_moz_logins_free(login, count);
}

static void test_match(void) {
  CTUI_WM_MOZ_LOGIN login = {.origin = "https://GitHub.com:443",
                             .action = "https://github.com"};
  CTUI_TEST_ASSERT(ctui_wm_moz_pass_match(&login, "https://github.com", NULL) ==
                       2,
                   "the same origin, case and default port aside");
  CTUI_TEST_ASSERT(
      ctui_wm_moz_pass_match(&login, "https://github.com/login?x", NULL) == 2,
      "what follows the origin doesn't count");
  CTUI_TEST_ASSERT(
      !ctui_wm_moz_pass_match(&login, "https://gist.github.com", NULL),
      "a subdomain is another site");
  CTUI_TEST_ASSERT(
      !ctui_wm_moz_pass_match(&login, "https://github.com:8443", NULL),
      "another port is another site");
  CTUI_TEST_ASSERT(!ctui_wm_moz_pass_match(&login, "http://github.com", NULL),
                   "an https login never on an http page");
  CTUI_TEST_ASSERT(!ctui_wm_moz_pass_match(&login, "https://github.com",
                                           "https://evil.test"),
                   "a form posting elsewhere than it was saved for: not");
  CTUI_TEST_ASSERT(ctui_wm_moz_pass_match(&login, "https://github.com",
                                          "https://github.com:443") == 2,
                   "posting where it was saved for");
  CTUI_WM_MOZ_LOGIN h = {.origin = "http://github.com",
                         .action = "http://github.com"};

  CTUI_TEST_ASSERT(ctui_wm_moz_pass_match(&h, "https://github.com",
                                          "https://github.com") == 1,
                   "an http login on its host's https page (the action too)");
  CTUI_TEST_ASSERT(ctui_wm_moz_pass_match(&h, "http://github.com", NULL) == 2,
                   "an http login on its own page");
  CTUI_WM_MOZ_LOGIN any = {.origin = "https://a.test", .action = ""};

  CTUI_TEST_ASSERT(
      ctui_wm_moz_pass_match(&any, "https://a.test", "https://b.test") == 2,
      "no saved action: any");
  any.action = "javascript:";
  CTUI_TEST_ASSERT(
      ctui_wm_moz_pass_match(&any, "https://a.test", "https://b.test") == 2,
      "a saved action that isn't an origin: any");
  CTUI_WM_MOZ_LOGIN auth = {.origin = "https://a.test", .action = NULL};
  CTUI_TEST_ASSERT(!ctui_wm_moz_pass_match(&auth, "https://a.test", NULL),
                   "an HTTP auth login: not a form's");
  CTUI_WM_MOZ_LOGIN odd = {.origin = "chrome://FirefoxAccounts", .action = ""};
  CTUI_TEST_ASSERT(!ctui_wm_moz_pass_match(&odd, "https://a.test", NULL) &&
                       !ctui_wm_moz_pass_match(&login, "not a url", NULL) &&
                       !ctui_wm_moz_pass_match(&login, "https://", NULL),
                   "the browser's own and broken origins: nothing");
  CTUI_WM_MOZ_LOGIN ui = {.origin = "https://a.test", .action = ""};

  CTUI_TEST_ASSERT(ctui_wm_moz_pass_match(&ui, "https://me:pw@a.test/", NULL) ==
                       2,
                   "a URL's userinfo isn't its host");
  CTUI_TEST_ASSERT(
      !ctui_wm_moz_pass_match(&ui, "https://a.test@b@evil.test/", NULL) &&
          ctui_wm_moz_pass_match(&ui, "https://evil.test@x@a.test", NULL) == 2,
      "the host after the last '@' (fuzz)");
}

/* `text` encrypted with the open database's SDR key, base64 without line
 * breaks, into a new string */
static char *sdr_encrypt(const char *text) {
  SECItem keyid = {siBuffer, NULL, 0};
  SECItem in = {siBuffer, (unsigned char *)text, (unsigned)strlen(text)};
  SECItem out = {siBuffer, NULL, 0};

  if (PK11SDR_Encrypt(&keyid, &in, &out, NULL) != SECSuccess) {
    return NULL;
  }

  char *buf = NSSBase64_EncodeItem(NULL, NULL, 0, &out);
  SECITEM_FreeItem(&out, PR_FALSE);

  if (!buf) {
    return NULL;
  }

  char *bytes = malloc(strlen(buf) + 1);
  size_t off = 0;

  for (const char *c = buf; *c; c++) {
    if (*c != '\r' && *c != '\n') {
      bytes[off++] = *c;
    }
  }

  bytes[off] = '\0';
  PORT_Free(buf);
  return bytes;
}

/* origin, action (NULL: an HTTP auth login), user, password, guid, last
 * used */
typedef struct {
  const char *origin, *action, *user, *pass, *guid;
  long long used;
} SAVED;

static const SAVED LOGINS[] = {
    {"https://github.com", "https://github.com", "octo", "gh-pw", "{g1}", 3000},
    {"https://github.com", "", "other", "gh-pw2", "{g2}", 5000},
    /* octo's old http login: the https one stands for it */
    {"http://github.com", "http://github.com", "octo", "old-pw", "{g3}", 9000},
    {"http://github.com", "http://github.com", "legacy", "legacy-pw", "{g4}",
     1},
    {"https://example.com:8443", "https://example.com:8443", "a", "pa", "{g5}",
     0},
    {"https://github.com", NULL, "auth", "auth-pw", "{g6}", 0},
    {"chrome://FirefoxAccounts", "", "fxa", "fxa-pw", "{g7}", 0},
};

/* logins.json for LOGINS[0..len) (the open database's key) into dir: 0, or
 * -1 */
static int write_logins(const char *dir, size_t len) {
  char json[16384];
  size_t written = (size_t)snprintf(json, sizeof json,
                                    "{\"nextId\":9,\"version\":3,\"logins\":[");
  int rc = 0;

  for (size_t i = 0; i < len; i++) {
    const SAVED *saved = &LOGINS[i];
    char *url = sdr_encrypt(saved->user);
    char *cur = sdr_encrypt(saved->pass);
    char action[128];

    snprintf(action, sizeof action, "\"%s\"",
             saved->action ? saved->action : "");
    if (!url || !cur) {
      rc = -1;
    }

    else {
      written += (size_t)snprintf(
          json + written, sizeof json - written,
          "%s{\"id\":%zu,\"hostname\":\"%s\",\"httpRealm\":%s,"
          "\"formSubmitURL\":%s,\"usernameField\":\"%s\","
          "\"passwordField\":\"pw\",\"encryptedUsername\":\"%s\","
          "\"encryptedPassword\":\"%s\",\"guid\":\"%s\",\"encType\":1,"
          "\"timeLastUsed\":%lld}",
          i ? "," : "", i + 1, saved->origin,
          saved->action ? "null" : "\"Basic\"", saved->action ? action : "null",
          i == 0 ? "login" : "", url, cur, saved->guid, saved->used);
    }

    free(url);
    free(cur);
  }

  snprintf(json + written, sizeof json - written, "]}");
  /* the way Firefox writes it: a new file renamed over the old */
  char tmp[256];
  char path[256];

  snprintf(tmp, sizeof tmp, "%s/logins.json.tmp", dir);
  snprintf(path, sizeof path, "%s/logins.json", dir);
  write_file(dir, "logins.json.tmp", json);

  return rename(tmp, path) == 0 ? rc : -1;
}

/* a profile in dir: a key database (primary `password`, "" for none),
 * logins.json with the first `len` LOGINS. 0, or -1 */
static int make_profile(const char *dir, const char *password, size_t len) {
  char spec[256];
  snprintf(spec, sizeof spec, "sql:%s", dir);
  NSSInitContext *ctx = NSS_InitContext(spec, "", "", "", NULL,
                                        NSS_INIT_NOMODDB | NSS_INIT_NOROOTINIT);

  if (!ctx) {
    return -1;
  }

  PK11SlotInfo *slot = PK11_GetInternalKeySlot();
  int rc = -1;

  if (slot &&
      (PK11_NeedUserInit(slot)
           ? PK11_InitPin(slot, NULL, password) == SECSuccess
           : 1) &&
      PK11_CheckUserPassword(slot, password) == SECSuccess) {
    rc = write_logins(dir, len);
  }

  if (slot) {
    PK11_FreeSlot(slot);
  }

  NSS_ShutdownContext(ctx);
  return rc;
}

static int has_secret(const char *id, const char *want) {
  char *text = ctui_wm_moz_pass_secret(id, g_err, sizeof g_err);
  int ok = text && !strcmp(text, want);

  if (text) {
    explicit_bzero(text, strlen(text));
    free(text);
  }

  return ok;
}

static void test_store(void) {
  char dir[128];
  snprintf(dir, sizeof dir, "%s/plain", g_root);
  mkdir(dir, 0700);
  size_t all = sizeof LOGINS / sizeof *LOGINS;

  CTUI_TEST_ASSERT(make_profile(dir, "", all) == 0,
                   "a profile without a primary password made");
  CTUI_TEST_ASSERT(ctui_wm_moz_pass_count("https://github.com") == 0,
                   "nothing open: no logins");
  CTUI_TEST_ASSERT(ctui_wm_moz_pass_open(dir, g_err, sizeof g_err) == 0,
                   "a profile's directory opened");
  CTUI_TEST_ASSERT(ctui_wm_moz_pass_count("https://github.com") == 4 &&
                       ctui_wm_moz_pass_count("http://github.com") == 2 &&
                       ctui_wm_moz_pass_count("https://example.com:8443") ==
                           1 &&
                       ctui_wm_moz_pass_count("https://example.com") == 0,
                   "counted by origin (the HTTP auth login left out)");
  CTUI_WM_PASS_LOGIN *login = NULL;
  int count = 0;
  int rc = ctui_wm_moz_pass_find("https://github.com", "https://github.com",
                                 &login, &count, g_err, sizeof g_err);

  CTUI_TEST_ASSERT(rc == 0 && count == 3,
                   "found: github's own two, http's one");
  if (rc == 0 && count == 3) {
    CTUI_TEST_ASSERT(!strcmp(login[0].user, "other") &&
                         !strcmp(login[1].user, "octo") &&
                         !strcmp(login[2].user, "legacy"),
                     "the site's own first, most recently used first; octo's "
                     "http login left out for its https one");
    CTUI_TEST_ASSERT(!strcmp(login[1].user_field, "login") &&
                         !strcmp(login[1].pass_field, "pw") &&
                         !strcmp(login[1].origin, "https://github.com") &&
                         login[1].used == 3000,
                     "with their fields' names, origin, last use");
    CTUI_TEST_ASSERT(has_secret(login[1].id, "gh-pw") &&
                         has_secret(login[2].id, "legacy-pw"),
                     "a password by its id");
  }

  ctui_wm_moz_pass_logins_free(login, count);
  rc = ctui_wm_moz_pass_find("https://github.com", "https://evil.test", &login,
                             &count, g_err, sizeof g_err);
  CTUI_TEST_ASSERT(rc == 0 && count == 1 && !strcmp(login[0].user, "other"),
                   "a form posting elsewhere: only the login saved for any "
                   "action");
  ctui_wm_moz_pass_logins_free(login, count);
  CTUI_TEST_ASSERT(!ctui_wm_moz_pass_secret("{nope}", g_err, sizeof g_err) &&
                       strstr(g_err, "gone") &&
                       !ctui_wm_moz_pass_secret("", g_err, sizeof g_err),
                   "an unknown id: nothing");

  /* the browser rewrites logins.json (Sync): picked up on the next look */
  NSSInitContext *ctx = NULL;
  char spec[256];

  snprintf(spec, sizeof spec, "sql:%s", dir);
  ctui_wm_moz_pass_close();
  ctx = NSS_InitContext(spec, "", "", "", NULL,
                        NSS_INIT_NOMODDB | NSS_INIT_NOROOTINIT);
  CTUI_TEST_ASSERT(ctx && write_logins(dir, 2) == 0, "logins.json rewritten");

  if (ctx) {
    NSS_ShutdownContext(ctx);
  }

  CTUI_TEST_ASSERT(ctui_wm_moz_pass_open(dir, g_err, sizeof g_err) == 0 &&
                       ctui_wm_moz_pass_count("https://github.com") == 2,
                   "opened again: two");
  ctx = NSS_InitContext(spec, "", "", "", NULL,
                        NSS_INIT_NOMODDB | NSS_INIT_NOROOTINIT);
  int wrote = ctx && write_logins(dir, 5) == 0;

  if (ctx) {
    NSS_ShutdownContext(ctx);
  }

  CTUI_TEST_ASSERT(wrote && ctui_wm_moz_pass_count("https://github.com") == 4,
                   "replaced by rename while open: read again");
  ctui_wm_moz_pass_close();

  /* found under the browser's root, as ctui-web passes it */
  char root[128];
  snprintf(root, sizeof root, "%s/zen", g_root);
  mkdir(root, 0700);
  write_file(root, "installs.ini", "[Install1]\nDefault=../plain\n");
  write_file(root, "profiles.ini", "[Profile0]\nPath=unused\nDefault=1\n");
  CTUI_TEST_ASSERT(ctui_wm_moz_pass_open(root, g_err, sizeof g_err) == 0 &&
                       ctui_wm_moz_pass_count("https://github.com") == 4,
                   "a browser's root: the profile it uses");
  ctui_wm_moz_pass_close();
  CTUI_TEST_ASSERT(ctui_wm_moz_pass_open(g_root, g_err, sizeof g_err) == -1,
                   "neither a profile nor a root: refused");

  /* a primary password */
  snprintf(dir, sizeof dir, "%s/locked", g_root);
  mkdir(dir, 0700);
  CTUI_TEST_ASSERT(make_profile(dir, "sesame", all) == 0,
                   "a profile with a primary password made");
  CTUI_TEST_ASSERT(ctui_wm_moz_pass_open(dir, g_err, sizeof g_err) == 0 &&
                       ctui_wm_moz_pass_count("https://github.com") == 4,
                   "counted without the password");
  CTUI_TEST_ASSERT(ctui_wm_moz_pass_find("https://github.com", NULL, &login,
                                         &count, g_err, sizeof g_err) == 1 &&
                       !login && !count,
                   "found: asks for the password first");
  CTUI_TEST_ASSERT(!ctui_wm_moz_pass_secret("{g1}", g_err, sizeof g_err) &&
                       strstr(g_err, "primary password"),
                   "no password while locked");
  CTUI_TEST_ASSERT(ctui_wm_moz_pass_unlock("wrong", g_err, sizeof g_err) ==
                           -1 &&
                       strstr(g_err, "wrong"),
                   "a wrong password: refused");
  CTUI_TEST_ASSERT(ctui_wm_moz_pass_unlock("sesame", g_err, sizeof g_err) == 0,
                   "the right one");
  rc = ctui_wm_moz_pass_find("https://github.com", NULL, &login, &count, g_err,
                             sizeof g_err);
  CTUI_TEST_ASSERT(rc == 0 && count == 3 && has_secret("{g1}", "gh-pw"),
                   "unlocked: found and decrypted");
  ctui_wm_moz_pass_logins_free(login, count);
  ctui_wm_moz_pass_close();
}

int main(void) {
  ctui_log_init(E_ERR);
  snprintf(g_root, sizeof g_root, "/tmp/ctui-wm-pass-test-XXXXXX");
  CTUI_TEST_ASSERT(mkdtemp(g_root) != NULL, "scratch dir");
  test_parse();
  test_match();
  test_store();
  char cmd[128];

  snprintf(cmd, sizeof cmd, "rm -rf %s", g_root);
  (void)!system(cmd);
  return ctui_test_summary();
}
