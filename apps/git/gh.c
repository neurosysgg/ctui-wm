/* ctui-git's GitHub: see gh.h */
#define _GNU_SOURCE

#include "gh.h"

#include "parse.h"

#include "base/json.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static const char *const g_sort_names[CTUI_WM_GH_SORTS] = {
    "best match", "stars", "forks", "updated"};
/* the API's names; best match is no sort */
static const char *const g_sort_api[CTUI_WM_GH_SORTS] = {NULL, "stars", "forks",
                                                         "updated"};

const char *ctui_wm_gh_sort_name(int sort) {
  return sort >= 0 && sort < CTUI_WM_GH_SORTS ? g_sort_names[sort] : "";
}

int ctui_wm_gh_search_args(const char *query, int sort, int page, int per_page,
                           CTUI_WM_GH_ARGS *bufs, const char **argv) {
  if (!query || !query[strspn(query, " \t")] ||
      (size_t)snprintf(bufs->q, sizeof bufs->q, "q=%s", query) >=
          sizeof bufs->q) {
    return -1;
  }
  snprintf(bufs->page, sizeof bufs->page, "page=%d", page);
  snprintf(bufs->per, sizeof bufs->per, "per_page=%d", per_page);
  int n = 0;
  argv[n++] = "api";
  argv[n++] = "-X"; /* -f makes gh POST otherwise */
  argv[n++] = "GET";
  argv[n++] = "search/repositories";
  argv[n++] = "-f";
  argv[n++] = bufs->q;
  argv[n++] = "-f";
  argv[n++] = bufs->per;
  argv[n++] = "-f";
  argv[n++] = bufs->page;
  if (sort > 0 && sort < CTUI_WM_GH_SORTS) {
    snprintf(bufs->sort, sizeof bufs->sort, "sort=%s", g_sort_api[sort]);
    argv[n++] = "-f";
    argv[n++] = bufs->sort;
  }
  argv[n] = NULL;
  return 0;
}

/* a string member, copied; NULL when missing, null or empty */
static char *str_dup(const CTUI_WM_JSON *o, const char *key) {
  const char *s = ctui_wm_json_str(ctui_wm_json_get(o, key), NULL);
  return s && s[0] ? strdup(s) : NULL;
}

static void repo_free(CTUI_WM_GH_REPO *r) {
  free(r->full_name);
  free(r->description);
  free(r->language);
  free(r->homepage);
  free(r->html_url);
  free(r->default_branch);
  free(r->license);
  free(r->spdx);
  free(r->topics);
}

static char *topics_join(const CTUI_WM_JSON *a) {
  if (!a || a->type != CTUI_WM_JSON_ARRAY || !a->count) {
    return NULL;
  }
  CTUI_WM_BUF b = {0};
  for (int i = 0; i < a->count; i++) {
    const char *t = ctui_wm_json_str(&a->items[i], NULL);
    if (t && t[0]) {
      if (b.len) {
        ctui_wm_buf_add(&b, ", ", 2);
      }
      ctui_wm_buf_add(&b, t, strlen(t));
    }
  }
  return b.s;
}

static int known(const CTUI_WM_GH_SEARCH *s, const char *name) {
  for (int i = 0; i < s->count; i++) {
    if (!strcmp(s->items[i].full_name, name)) {
      return 1;
    }
  }
  return 0;
}

int ctui_wm_gh_search_parse(const char *json, CTUI_WM_GH_SEARCH *s,
                            char *err, size_t cap) {
  CTUI_WM_JSON *v = ctui_wm_json_parse(json, err, cap);
  if (!v) {
    return -1;
  }
  const CTUI_WM_JSON *items = ctui_wm_json_get(v, "items");
  if (v->type != CTUI_WM_JSON_OBJECT || !items ||
      items->type != CTUI_WM_JSON_ARRAY) {
    snprintf(err, cap, "not a search's answer (no \"items\")");
    ctui_wm_json_free(v);
    return -1;
  }
  s->total = ctui_wm_json_llong(ctui_wm_json_get(v, "total_count"), s->total);
  s->incomplete = ctui_wm_json_bool(ctui_wm_json_get(v, "incomplete_results"),
                                    s->incomplete);
  int added = 0;
  for (int i = 0; i < items->count; i++) {
    const CTUI_WM_JSON *o = &items->items[i];
    const char *name = ctui_wm_json_str(ctui_wm_json_get(o, "full_name"), NULL);
    if (o->type != CTUI_WM_JSON_OBJECT || !name || !name[0] || known(s, name)) {
      continue;
    }
    if (s->count == s->cap) {
      int nc = s->cap ? 2 * s->cap : 64;
      CTUI_WM_GH_REPO *n = realloc(s->items, nc * sizeof *n);
      if (!n) {
        snprintf(err, cap, "out of memory");
        ctui_wm_json_free(v);
        return -1;
      }
      s->items = n;
      s->cap = nc;
    }
    CTUI_WM_GH_REPO *r = &s->items[s->count++];
    *r = (CTUI_WM_GH_REPO){0};
    r->full_name = strdup(name);
    r->description = str_dup(o, "description");
    r->language = str_dup(o, "language");
    r->homepage = str_dup(o, "homepage");
    r->html_url = str_dup(o, "html_url");
    r->default_branch = str_dup(o, "default_branch");
    const CTUI_WM_JSON *lic = ctui_wm_json_get(o, "license");
    if (lic && lic->type == CTUI_WM_JSON_OBJECT) {
      r->license = str_dup(lic, "name");
      r->spdx = str_dup(lic, "spdx_id");
      if (r->spdx && !strcmp(r->spdx, "NOASSERTION")) {
        free(r->spdx);
        r->spdx = NULL;
      }
    }
    r->topics = topics_join(ctui_wm_json_get(o, "topics"));
    r->stars = ctui_wm_json_llong(ctui_wm_json_get(o, "stargazers_count"), 0);
    r->forks = ctui_wm_json_llong(ctui_wm_json_get(o, "forks_count"), 0);
    r->issues = ctui_wm_json_llong(ctui_wm_json_get(o, "open_issues_count"), 0);
    r->size_kb = ctui_wm_json_llong(ctui_wm_json_get(o, "size"), 0);
    r->created = ctui_wm_gh_time(
        ctui_wm_json_str(ctui_wm_json_get(o, "created_at"), ""));
    r->pushed = ctui_wm_gh_time(
        ctui_wm_json_str(ctui_wm_json_get(o, "pushed_at"), ""));
    r->archived = ctui_wm_json_bool(ctui_wm_json_get(o, "archived"), 0);
    r->fork = ctui_wm_json_bool(ctui_wm_json_get(o, "fork"), 0);
    r->is_template = ctui_wm_json_bool(ctui_wm_json_get(o, "is_template"), 0);
    added++;
  }
  ctui_wm_json_free(v);
  return added;
}

void ctui_wm_gh_search_free(CTUI_WM_GH_SEARCH *s) {
  for (int i = 0; i < s->count; i++) {
    repo_free(&s->items[i]);
  }
  free(s->items);
  *s = (CTUI_WM_GH_SEARCH){0};
}

int ctui_wm_gh_search_more(const CTUI_WM_GH_SEARCH *s) {
  return s->count < s->total && s->count < CTUI_WM_GH_SEARCH_MAX;
}

/* the JSON body's errors[].message after msg's text */
static void body_reason(const char *out, char *msg, size_t cap) {
  CTUI_WM_JSON *v = ctui_wm_json_parse(out, NULL, 0);
  const CTUI_WM_JSON *es = ctui_wm_json_get(v, "errors");
  for (int i = 0; es && es->type == CTUI_WM_JSON_ARRAY && i < es->count; i++) {
    const char *m = ctui_wm_json_str(ctui_wm_json_get(&es->items[i], "message"),
                                     NULL);
    if (m && m[0]) {
      size_t l = strlen(msg);
      snprintf(msg + l, cap - l, "%s%s", l ? ": " : "", m);
      break;
    }
  }
  ctui_wm_json_free(v);
}

void ctui_wm_gh_error(const char *err, const char *out, char *msg, size_t cap) {
  const char *p = err ? err : "";
  p += strspn(p, " \n");
  if (!strncmp(p, "gh: ", 4)) {
    p += 4;
  }
  int n = (int)strcspn(p, "\n");
  /* "(HTTP 422)" says nothing a person needs */
  if (n > 0 && p[n - 1] == ')') {
    for (int i = n - 1; i >= 0; i--) {
      if (p[i] == '(') {
        if (!strncmp(p + i, "(HTTP ", 6)) {
          n = i;
          while (n > 0 && p[n - 1] == ' ') {
            n--;
          }
        }
        break;
      }
    }
  }
  snprintf(msg, cap, "%.*s", n, p);
  if (out && out[strspn(out, " \n")] == '{') {
    body_reason(out, msg, cap);
  }
  for (char *c = msg; *c; c++) { /* one line, drawable */
    if ((unsigned char)*c < 0x20 || *c == 0x7f) {
      *c = ' ';
    }
  }
}

long long ctui_wm_gh_time(const char *iso) {
  struct tm tm = {0};
  const char *e = iso ? strptime(iso, "%Y-%m-%dT%H:%M:%S", &tm) : NULL;
  if (!e || (*e && *e != 'Z')) {
    return 0;
  }
  return (long long)timegm(&tm);
}

void ctui_wm_gh_count(long long n, char *out, size_t cap) {
  if (n < 1000) {
    snprintf(out, cap, "%lld", n);
  } else if (n < 99950) {
    snprintf(out, cap, "%.1fk", n / 1000.0);
  } else if (n < 999500) {
    snprintf(out, cap, "%lldk", (n + 500) / 1000);
  } else {
    snprintf(out, cap, "%.1fM", n / 1e6);
  }
}

void ctui_wm_gh_size(long long kb, char *out, size_t cap) {
  if (kb < 1000) {
    snprintf(out, cap, "%lld KB", kb < 0 ? 0 : kb);
  } else if (kb < 1000 * 1000) {
    snprintf(out, cap, "%.1f MB", kb / 1024.0);
  } else {
    snprintf(out, cap, "%.1f GB", kb / (1024.0 * 1024.0));
  }
}

/* s as markdown text: every ASCII punctuation escaped, line breaks as
 * spaces */
static void md_text(CTUI_WM_BUF *b, const char *s) {
  for (; *s; s++) {
    unsigned char c = (unsigned char)*s;
    if (c == '\n' || c == '\r' || c == '\t') {
      ctui_wm_buf_add(b, " ", 1);
      continue;
    }
    if (c < 0x20) {
      continue;
    }
    if (c < 0x80 && strchr("!\"#$%&'()*+,-./:;<=>?@[\\]^_`{|}~", c)) {
      ctui_wm_buf_add(b, "\\", 1);
    }
    ctui_wm_buf_add(b, s, 1);
  }
}

/* url as a markdown link to itself (a homepage without a scheme gets
 * https://); nothing if it can't be one */
static void md_link(CTUI_WM_BUF *b, const char *url) {
  const char *scheme = strstr(url, "://") ? "" : "https://";
  ctui_wm_buf_add(b, "<", 1);
  ctui_wm_buf_add(b, scheme, strlen(scheme));
  for (const char *p = url; *p; p++) {
    if ((unsigned char)*p > ' ' && *p != '<' && *p != '>') {
      ctui_wm_buf_add(b, p, 1);
    }
  }
  ctui_wm_buf_add(b, ">", 1);
}

static void md_day(CTUI_WM_BUF *b, long long t, long long now) {
  time_t tt = (time_t)t;
  struct tm tm;
  char day[32], age[32];
  gmtime_r(&tt, &tm);
  strftime(day, sizeof day, "%Y-%m-%d", &tm);
  ctui_wm_git_age(t, now, age, sizeof age);
  ctui_wm_buf_printf(b, "%s (%s ago)", day, age);
}

void ctui_wm_gh_card_md(const CTUI_WM_GH_REPO *r, long long now,
                        CTUI_WM_BUF *out) {
  ctui_wm_buf_add(out, "# ", 2);
  md_text(out, r->full_name);
  ctui_wm_buf_add(out, "\n\n", 2);
  if (r->archived || r->fork || r->is_template) {
    ctui_wm_buf_printf(out, "> [!NOTE]\n> %s%s%s\n\n",
                       r->archived ? "Archived: read-only. " : "",
                       r->fork ? "A fork. " : "",
                       r->is_template ? "A template." : "");
  }
  if (r->description) {
    md_text(out, r->description);
    ctui_wm_buf_add(out, "\n\n", 2);
  }
  char stars[32], forks[32], issues[32], size[32];
  ctui_wm_gh_count(r->stars, stars, sizeof stars);
  ctui_wm_gh_count(r->forks, forks, sizeof forks);
  ctui_wm_gh_count(r->issues, issues, sizeof issues);
  ctui_wm_gh_size(r->size_kb, size, sizeof size);
  ctui_wm_buf_printf(out,
                     "\xe2\x98\x85 **%s** star%s \xc2\xb7 **%s** fork%s "
                     "\xc2\xb7 **%s** open issue%s \xc2\xb7 %s\n\n",
                     stars, r->stars == 1 ? "" : "s", forks,
                     r->forks == 1 ? "" : "s", issues,
                     r->issues == 1 ? "" : "s", size);
  if (r->topics) {
    ctui_wm_buf_add(out, "- **Topics:** ", 14);
    md_text(out, r->topics);
    ctui_wm_buf_add(out, "\n", 1);
  }
  if (r->language) {
    ctui_wm_buf_add(out, "- **Language:** ", 16);
    md_text(out, r->language);
    ctui_wm_buf_add(out, "\n", 1);
  }
  ctui_wm_buf_add(out, "- **License:** ", 15);
  if (r->license) {
    md_text(out, r->license);
    if (r->spdx && strcmp(r->spdx, r->license)) {
      ctui_wm_buf_add(out, " \\(", 3);
      md_text(out, r->spdx);
      ctui_wm_buf_add(out, "\\)", 2);
    }
  } else {
    ctui_wm_buf_add(out, "none given", 10);
  }
  ctui_wm_buf_add(out, "\n", 1);
  if (r->default_branch) {
    ctui_wm_buf_add(out, "- **Default branch:** ", 22);
    md_text(out, r->default_branch);
    ctui_wm_buf_add(out, "\n", 1);
  }
  if (r->created) {
    ctui_wm_buf_add(out, "- **Created:** ", 15);
    md_day(out, r->created, now);
    ctui_wm_buf_add(out, "\n", 1);
  }
  if (r->pushed) {
    ctui_wm_buf_add(out, "- **Last push:** ", 17);
    md_day(out, r->pushed, now);
    ctui_wm_buf_add(out, "\n", 1);
  }
  if (r->homepage) {
    ctui_wm_buf_add(out, "- **Homepage:** ", 16);
    md_link(out, r->homepage);
    ctui_wm_buf_add(out, "\n", 1);
  }
  if (r->html_url) {
    ctui_wm_buf_add(out, "- **On GitHub:** ", 17);
    md_link(out, r->html_url);
    ctui_wm_buf_add(out, "\n", 1);
  }
}
