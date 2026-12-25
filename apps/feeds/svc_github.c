/* GitHub (svc.h): a repository's URL -> its releases' feed (tags' or
 * commits' when the URL points there), a user's -> their activity feed;
 * lists through the public API (no login: 60 calls an hour, and a 304
 * doesn't count, which the cache's revalidation makes most syncs):
 * a user's starred repositories -> their releases, the people they follow
 * -> their activity. */
#define _POSIX_C_SOURCE 200809L

#include "svc.h"

#include "json/json.h"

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

/* text[0..len) is a GitHub name (user, org, repo): letters, digits, - _ . */
static int name_ok(const char *text, size_t len) {
  if (len == 0 || len > 100) {
    return 0;
  }

  for (size_t i = 0; i < len; i++) {
    unsigned char ch = (unsigned char)text[i];
    if (!isalnum(ch) && ch != '-' && ch != '_' && ch != '.') {
      return 0;
    }
  }

  return !(len <= 2 && text[0] == '.'); /* "." and ".." */
}

/* typed's path on github.com (after "github.com/"), NULL if it's not one */
static const char *path_of(const char *typed) {
  const char *cur = typed;
  if (!strncasecmp(cur, "https://", 8)) {
    cur += 8;
  }

  else if (!strncasecmp(cur, "http://", 7)) {
    cur += 7;
  }

  if (!strncasecmp(cur, "www.", 4)) {
    cur += 4;
  }

  if (strncasecmp(cur, "github.com/", 11) != 0) {
    return NULL;
  }

  return cur + 11;
}

/* path's segments: up to 4, each (start, length); how many */
static int segments(const char *path, const char **seg, size_t *len) {
  int count = 0;
  const char *cur = path;
  size_t stop = strcspn(cur, "?#");
  const char *end = cur + stop;

  while (cur < end && count < 4) {
    while (cur < end && *cur == '/') {
      cur++;
    }

    if (cur >= end) {
      break;
    }

    const char *text = cur;
    while (cur < end && *cur != '/') {
      cur++;
    }

    seg[count] = text;
    len[count++] = (size_t)(cur - text);
  }

  return count;
}

static int reserved(const char *text, size_t len) {
  for (size_t i = 0; i < sizeof RESERVED / sizeof *RESERVED; i++) {
    if (strlen(RESERVED[i]) == len && !strncasecmp(RESERVED[i], text, len)) {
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
  int count = path ? segments(path, seg, len) : 0;

  if (!count || !name_ok(seg[0], len[0]) || reserved(seg[0], len[0])) {
    return -1;
  }

  /* a feed already: the plain fetch takes it */
  size_t last = len[count - 1];
  if (last > 5 && !strncasecmp(seg[count - 1] + last - 5, ".atom", 5)) {
    return -1;
  }

  int w;
  if (count == 1) {
    w = snprintf(feed, cap, "https://github.com/%.*s.atom", (int)len[0],
                 seg[0]);
    snprintf(title, tcap, "%.*s", (int)len[0], seg[0]);
  }

  else {
    size_t rest_len = len[1];
    if (rest_len > 4 && !strncasecmp(seg[1] + rest_len - 4, ".git", 4)) {
      rest_len -= 4;
    }

    if (!name_ok(seg[1], rest_len)) {
      return -1;
    }

    const char *what = "releases";
    char branch[256] = "";

    if (count >= 3 && len[2] == 4 && !strncmp(seg[2], "tags", 4)) {
      what = "tags";
    }

    else if (count >= 3 && len[2] == 7 && !strncmp(seg[2], "commits", 7)) {
      what = "commits";
      if (count >= 4 && len[3] < sizeof branch - 1) {
        snprintf(branch, sizeof branch, "/%.*s", (int)len[3], seg[3]);
      }
    }

    w = snprintf(feed, cap, "https://github.com/%.*s/%.*s/%s%s.atom",
                 (int)len[0], seg[0], (int)rest_len, seg[1], what, branch);
    snprintf(title, tcap, "%.*s/%.*s%s%s", (int)len[0], seg[0], (int)rest_len,
             seg[1], strcmp(what, "releases") ? " " : "",
             strcmp(what, "releases") ? what : "");
  }

  return w > 0 && (size_t)w < cap ? 0 : -1;
}

static int match(const char *typed) {
  char feed[4096];
  char title[256];
  return resolve(typed, feed, sizeof feed, title, sizeof title) == 0;
}

/* a list's account as typed: "user", "@user", a profile's URL */
static int account(const char *in, char *out, size_t cap) {
  const char *path = path_of(in);
  /* a profile's URL: its first segment; else the whole of it a name */
  size_t len = path ? strcspn(path, "/?#") : strlen(in[0] == '@' ? in + 1 : in);

  if (!path) {
    path = in[0] == '@' ? in + 1 : in;
  }

  if (!name_ok(path, len) || len >= cap || reserved(path, len)) {
    return -1;
  }

  memcpy(out, path, len);
  out[len] = '\0';
  return 0;
}

static int page_url(CTUI_WM_FEEDS_SVC_JOB *job) {
  snprintf(job->url, sizeof job->url, API "/users/%s/%s?per_page=%d&page=%lld",
           job->scratch, job->kind, PER_PAGE, job->n);
  job->accept = "application/vnd.github+json";
  return CTUI_WM_FEEDS_SVC_FETCH;
}

/* a page of the list: its entries followed; DONE, FETCH (another), FAIL */
static int page(CTUI_WM_FEEDS_SVC_JOB *job, const CTUI_WM_FETCHED *fetched) {
  if (fetched->status != 200) {
    if (fetched->status == 404) {
      snprintf(job->err, sizeof job->err, "GitHub has no user %s",
               job->scratch);
    }

    else if (fetched->status == 403 || fetched->status == 429) {
      snprintf(job->err, sizeof job->err,
               "GitHub's limit (60 calls an hour without a login): HTTP %d",
               fetched->status);
    }

    else {
      ctui_wm_feeds_svc_failed(job, fetched);
    }

    return CTUI_WM_FEEDS_SVC_FAIL;
  }

  char perr[128];
  CTUI_JSON *value =
      ctui_json_parse(fetched->body ? fetched->body : "", perr, sizeof perr);

  if (!value || value->type != CTUI_JSON_ARRAY) {
    snprintf(job->err, sizeof job->err, "not GitHub's answer%s%s",
             value ? "" : ": ", value ? "" : perr);
    ctui_json_free(value);
    return CTUI_WM_FEEDS_SVC_FAIL;
  }

  int starred = !strcmp(job->kind, "starred");
  for (int i = 0; i < value->count; i++) {
    const char *name = ctui_json_str(
        ctui_json_get(&value->items[i], starred ? "full_name" : "login"), NULL);
    const char *slash = name ? strchr(name, '/') : NULL;

    if (!name || (starred ? !slash || !name_ok(name, (size_t)(slash - name)) ||
                                !name_ok(slash + 1, strlen(slash + 1))
                          : !name_ok(name, strlen(name)))) {
      continue;
    }

    char url[512];
    snprintf(url, sizeof url, "https://github.com/%s%s", name,
             starred ? "/releases.atom" : ".atom");

    if (ctui_wm_feeds_svc_follow(job, url, name) != 0) {
      ctui_json_free(value);
      return CTUI_WM_FEEDS_SVC_FAIL;
    }
  }

  int full = value->count >= PER_PAGE;
  ctui_json_free(value);

  if (full) {
    job->n++;
    return page_url(job);
  }

  return CTUI_WM_FEEDS_SVC_DONE;
}

/* a single's input ("owner/repo", "@user", a URL) as the URL resolve()
 * takes: 0, or -1 */
static int single_url(const CTUI_WM_FEEDS_SVC_JOB *job, char *out, size_t cap) {
  const char *path = path_of(job->in);
  if (!path) {
    path = job->in[0] == '@' ? job->in + 1 : job->in;
  }

  const char *seg[4];
  size_t len[4];
  int count = segments(path, seg, len);
  int user = !strcmp(job->single, "user");

  if (count < (user ? 1 : 2)) {
    return -1;
  }

  int w = user ? snprintf(out, cap, "github.com/%.*s", (int)len[0], seg[0])
               : snprintf(out, cap, "github.com/%.*s/%.*s/%s", (int)len[0],
                          seg[0], (int)len[1], seg[1],
                          !strcmp(job->single, "releases") ? "" : job->single);
  return w > 0 && (size_t)w < cap ? 0 : -1;
}

static int step(CTUI_WM_FEEDS_SVC_JOB *job, const CTUI_WM_FETCHED *fetched) {
  if (!job->kind) {
    char typed[1200];
    const char *in = job->in;

    if (job->single) {
      in = single_url(job, typed, sizeof typed) == 0 ? typed : "";
    }

    if (resolve(in, job->feed, sizeof job->feed, job->title,
                sizeof job->title) != 0) {
      snprintf(job->err, sizeof job->err, "not a GitHub user or repository: %s",
               job->in);
      return CTUI_WM_FEEDS_SVC_FAIL;
    }

    return CTUI_WM_FEEDS_SVC_DONE;
  }

  if (!fetched) {
    if (account(job->in, job->scratch, sizeof job->scratch) != 0) {
      snprintf(job->err, sizeof job->err, "not a GitHub user name: %s",
               job->in);
      return CTUI_WM_FEEDS_SVC_FAIL;
    }

    snprintf(job->account, sizeof job->account, "%s", job->scratch);
    job->n = 1;
    return page_url(job);
  }

  return page(job, fetched);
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
