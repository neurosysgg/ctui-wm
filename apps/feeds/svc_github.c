/* GitHub (svc.h): a repository's URL -> its releases' feed (tags' or
 * commits' when the URL points there), a user's -> their activity feed;
 * lists through the public API (no login: 60 calls an hour, and a 304
 * doesn't count, which the cache's revalidation makes most syncs):
 * a user's starred repositories -> their releases, the people they follow
 * -> their activity. */
#define _POSIX_C_SOURCE 200809L

#include "svc.h"

#include "base/json.h"

#include <ctype.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>

#define PER_PAGE 100
#define API "https://api.github.com"

static const CTUI_WM_FEEDS_SVC_KIND KINDS[] = {
    {"starred", "Starred repositories: their releases", NULL},
    {"following", "People followed: their activity", NULL},
};

#define REPO_ASK "repository: owner/repo, or its URL"
static const CTUI_WM_FEEDS_SVC_KIND SINGLES[] = {
    {"commits", "A repository's commits", REPO_ASK},
    {"releases", "A repository's releases", REPO_ASK},
    {"tags", "A repository's tags", REPO_ASK},
    {"user", "A user's activity", "user: a name, or their profile's URL"},
};

/* the first path segments that are GitHub's own pages, not a user's */
static const char *const RESERVED[] = {
    "about",
    "account",
    "apps",
    "blog",
    "collections",
    "contact",
    "customer-stories",
    "enterprise",
    "events",
    "explore",
    "features",
    "issues",
    "login",
    "marketplace",
    "new",
    "notifications",
    "orgs",
    "organizations",
    "pricing",
    "pulls",
    "search",
    "security",
    "settings",
    "site",
    "sponsors",
    "stars",
    "team",
    "topics",
    "trending",
    "users",
};

/* s[0..n) is a GitHub name (user, org, repo): letters, digits, - _ . */
static int name_ok(const char *s, size_t n) {
  if (n == 0 || n > 100) {
    return 0;
  }
  for (size_t i = 0; i < n; i++) {
    unsigned char c = (unsigned char)s[i];
    if (!isalnum(c) && c != '-' && c != '_' && c != '.') {
      return 0;
    }
  }
  return !(n <= 2 && s[0] == '.'); /* "." and ".." */
}

/* typed's path on github.com (after "github.com/"), NULL if it's not one */
static const char *path_of(const char *typed) {
  const char *p = typed;
  if (!strncasecmp(p, "https://", 8)) {
    p += 8;
  } else if (!strncasecmp(p, "http://", 7)) {
    p += 7;
  }
  if (!strncasecmp(p, "www.", 4)) {
    p += 4;
  }
  if (strncasecmp(p, "github.com/", 11) != 0) {
    return NULL;
  }
  return p + 11;
}

/* path's segments: up to 4, each (start, length); how many */
static int segments(const char *path, const char **seg, size_t *len) {
  int n = 0;
  const char *p = path;
  size_t stop = strcspn(p, "?#");
  const char *end = p + stop;
  while (p < end && n < 4) {
    while (p < end && *p == '/') {
      p++;
    }
    if (p >= end) {
      break;
    }
    const char *s = p;
    while (p < end && *p != '/') {
      p++;
    }
    seg[n] = s;
    len[n++] = (size_t)(p - s);
  }
  return n;
}

static int reserved(const char *s, size_t n) {
  for (size_t i = 0; i < sizeof RESERVED / sizeof *RESERVED; i++) {
    if (strlen(RESERVED[i]) == n && !strncasecmp(RESERVED[i], s, n)) {
      return 1;
    }
  }
  return 0;
}

/* typed as a feed: 0 with feed + title, -1 */
static int resolve(const char *typed, char *feed, size_t cap, char *title,
                   size_t tcap) {
  const char *path = path_of(typed);
  const char *seg[4];
  size_t len[4];
  int n = path ? segments(path, seg, len) : 0;
  if (!n || !name_ok(seg[0], len[0]) || reserved(seg[0], len[0])) {
    return -1;
  }
  /* a feed already: the plain fetch takes it */
  size_t last = len[n - 1];
  if (last > 5 && !strncasecmp(seg[n - 1] + last - 5, ".atom", 5)) {
    return -1;
  }
  int w;
  if (n == 1) {
    w = snprintf(feed, cap, "https://github.com/%.*s.atom", (int)len[0],
                 seg[0]);
    snprintf(title, tcap, "%.*s", (int)len[0], seg[0]);
  } else {
    size_t rl = len[1];
    if (rl > 4 && !strncasecmp(seg[1] + rl - 4, ".git", 4)) {
      rl -= 4;
    }
    if (!name_ok(seg[1], rl)) {
      return -1;
    }
    const char *what = "releases";
    char branch[256] = "";
    if (n >= 3 && len[2] == 4 && !strncmp(seg[2], "tags", 4)) {
      what = "tags";
    } else if (n >= 3 && len[2] == 7 && !strncmp(seg[2], "commits", 7)) {
      what = "commits";
      if (n >= 4 && len[3] < sizeof branch - 1) {
        snprintf(branch, sizeof branch, "/%.*s", (int)len[3], seg[3]);
      }
    }
    w = snprintf(feed, cap, "https://github.com/%.*s/%.*s/%s%s.atom",
                 (int)len[0], seg[0], (int)rl, seg[1], what, branch);
    snprintf(title, tcap, "%.*s/%.*s%s%s", (int)len[0], seg[0], (int)rl, seg[1],
             strcmp(what, "releases") ? " " : "",
             strcmp(what, "releases") ? what : "");
  }
  return w > 0 && (size_t)w < cap ? 0 : -1;
}

static int match(const char *typed) {
  char feed[4096], title[256];
  return resolve(typed, feed, sizeof feed, title, sizeof title) == 0;
}

/* a list's account as typed: "user", "@user", a profile's URL */
static int account(const char *in, char *out, size_t cap) {
  const char *p = path_of(in);
  /* a profile's URL: its first segment; else the whole of it a name */
  size_t n = p ? strcspn(p, "/?#") : strlen(in[0] == '@' ? in + 1 : in);
  if (!p) {
    p = in[0] == '@' ? in + 1 : in;
  }
  if (!name_ok(p, n) || n >= cap || reserved(p, n)) {
    return -1;
  }
  memcpy(out, p, n);
  out[n] = '\0';
  return 0;
}

static int page_url(CTUI_WM_FEEDS_SVC_JOB *j) {
  snprintf(j->url, sizeof j->url, API "/users/%s/%s?per_page=%d&page=%lld",
           j->scratch, j->kind, PER_PAGE, j->n);
  j->accept = "application/vnd.github+json";
  return CTUI_WM_FEEDS_SVC_FETCH;
}

/* a page of the list: its entries followed; DONE, FETCH (another), FAIL */
static int page(CTUI_WM_FEEDS_SVC_JOB *j, const CTUI_WM_FETCHED *r) {
  if (r->status != 200) {
    if (r->status == 404) {
      snprintf(j->err, sizeof j->err, "GitHub has no user %s", j->scratch);
    } else if (r->status == 403 || r->status == 429) {
      snprintf(j->err, sizeof j->err,
               "GitHub's limit (60 calls an hour without a login): HTTP %d",
               r->status);
    } else {
      ctui_wm_feeds_svc_failed(j, r);
    }
    return CTUI_WM_FEEDS_SVC_FAIL;
  }
  char perr[128];
  CTUI_WM_JSON *v =
      ctui_wm_json_parse(r->body ? r->body : "", perr, sizeof perr);
  if (!v || v->type != CTUI_WM_JSON_ARRAY) {
    snprintf(j->err, sizeof j->err, "not GitHub's answer%s%s", v ? "" : ": ",
             v ? "" : perr);
    ctui_wm_json_free(v);
    return CTUI_WM_FEEDS_SVC_FAIL;
  }
  int starred = !strcmp(j->kind, "starred");
  for (int i = 0; i < v->count; i++) {
    const char *name = ctui_wm_json_str(
        ctui_wm_json_get(&v->items[i], starred ? "full_name" : "login"), NULL);
    const char *slash = name ? strchr(name, '/') : NULL;
    if (!name || (starred ? !slash || !name_ok(name, (size_t)(slash - name)) ||
                                !name_ok(slash + 1, strlen(slash + 1))
                          : !name_ok(name, strlen(name)))) {
      continue;
    }
    char url[512];
    snprintf(url, sizeof url, "https://github.com/%s%s", name,
             starred ? "/releases.atom" : ".atom");
    if (ctui_wm_feeds_svc_follow(j, url, name) != 0) {
      ctui_wm_json_free(v);
      return CTUI_WM_FEEDS_SVC_FAIL;
    }
  }
  int full = v->count >= PER_PAGE;
  ctui_wm_json_free(v);
  if (full) {
    j->n++;
    return page_url(j);
  }
  return CTUI_WM_FEEDS_SVC_DONE;
}

/* a single's input ("owner/repo", "@user", a URL) as the URL resolve()
 * takes: 0, or -1 */
static int single_url(const CTUI_WM_FEEDS_SVC_JOB *j, char *out, size_t cap) {
  const char *p = path_of(j->in);
  if (!p) {
    p = j->in[0] == '@' ? j->in + 1 : j->in;
  }
  const char *seg[4];
  size_t len[4];
  int n = segments(p, seg, len), user = !strcmp(j->single, "user");
  if (n < (user ? 1 : 2)) {
    return -1;
  }
  int w = user ? snprintf(out, cap, "github.com/%.*s", (int)len[0], seg[0])
               : snprintf(out, cap, "github.com/%.*s/%.*s/%s", (int)len[0],
                          seg[0], (int)len[1], seg[1],
                          !strcmp(j->single, "releases") ? "" : j->single);
  return w > 0 && (size_t)w < cap ? 0 : -1;
}

static int step(CTUI_WM_FEEDS_SVC_JOB *j, const CTUI_WM_FETCHED *r) {
  if (!j->kind) {
    char typed[1200];
    const char *in = j->in;
    if (j->single) {
      in = single_url(j, typed, sizeof typed) == 0 ? typed : "";
    }
    if (resolve(in, j->feed, sizeof j->feed, j->title, sizeof j->title) != 0) {
      snprintf(j->err, sizeof j->err, "not a GitHub user or repository: %s",
               j->in);
      return CTUI_WM_FEEDS_SVC_FAIL;
    }
    return CTUI_WM_FEEDS_SVC_DONE;
  }
  if (!r) {
    if (account(j->in, j->scratch, sizeof j->scratch) != 0) {
      snprintf(j->err, sizeof j->err, "not a GitHub user name: %s", j->in);
      return CTUI_WM_FEEDS_SVC_FAIL;
    }
    snprintf(j->account, sizeof j->account, "%s", j->scratch);
    j->n = 1;
    return page_url(j);
  }
  return page(j, r);
}

const CTUI_WM_FEEDS_SVC ctui_wm_feeds_svc_github = {
    .name = "github",
    .title = "GitHub",
    .account = "a GitHub user name (or their profile's URL)",
    .kinds = KINDS,
    .nkinds = (int)(sizeof KINDS / sizeof *KINDS),
    .singles = SINGLES,
    .nsingles = (int)(sizeof SINGLES / sizeof *SINGLES),
    .site = "github.com",
    .host = "api.github.com",
    .gap_ms = 1000,
    .match = match,
    .step = step,
};
