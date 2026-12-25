/* ctui-git's GitHub: see gh.h */
#define _GNU_SOURCE

#include "gh.h"

#include "parse.h"

#include "json/json.h"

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
  int count = 0;

  argv[count++] = "api";
  argv[count++] = "-X"; /* -f makes gh POST otherwise */
  argv[count++] = "GET";
  argv[count++] = "search/repositories";
  argv[count++] = "-f";
  argv[count++] = bufs->q;
  argv[count++] = "-f";
  argv[count++] = bufs->per;
  argv[count++] = "-f";
  argv[count++] = bufs->page;

  if (sort > 0 && sort < CTUI_WM_GH_SORTS) {
    snprintf(bufs->sort, sizeof bufs->sort, "sort=%s", g_sort_api[sort]);
    argv[count++] = "-f";
    argv[count++] = bufs->sort;
  }

  argv[count] = NULL;
  return 0;
}

/* a string member, copied; NULL when missing, null or empty */
static char *str_dup(const CTUI_JSON *object, const char *key) {
  const char *text = ctui_json_str(ctui_json_get(object, key), NULL);
  return text && text[0] ? strdup(text) : NULL;
}

static void repo_free(CTUI_WM_GH_REPO *repo) {
  free(repo->full_name);
  free(repo->description);
  free(repo->language);
  free(repo->homepage);
  free(repo->html_url);
  free(repo->default_branch);
  free(repo->license);
  free(repo->spdx);
  free(repo->topics);
}

static char *topics_join(const CTUI_JSON *array) {
  if (!array || array->type != CTUI_JSON_ARRAY || !array->count) {
    return NULL;
  }

  CTUI_BUF buf = {0};
  for (int i = 0; i < array->count; i++) {
    const char *text = ctui_json_str(&array->items[i], NULL);
    if (text && text[0]) {
      if (buf.len) {
        ctui_buf_add(&buf, ", ", 2);
      }

      ctui_buf_add(&buf, text, strlen(text));
    }
  }

  return buf.s;
}

static int known(const CTUI_WM_GH_SEARCH *search, const char *name) {
  for (int i = 0; i < search->count; i++) {
    if (!strcmp(search->items[i].full_name, name)) {
      return 1;
    }
  }

  return 0;
}

int ctui_wm_gh_search_parse(const char *json, CTUI_WM_GH_SEARCH *search,
                            char *err, size_t cap) {
  CTUI_JSON *value = ctui_json_parse(json, err, cap);
  if (!value) {
    return -1;
  }

  const CTUI_JSON *items = ctui_json_get(value, "items");
  if (value->type != CTUI_JSON_OBJECT || !items ||
      items->type != CTUI_JSON_ARRAY) {
    snprintf(err, cap, "not a search's answer (no \"items\")");
    ctui_json_free(value);
    return -1;
  }

  search->total =
      ctui_json_llong(ctui_json_get(value, "total_count"), search->total);
  search->incomplete = ctui_json_bool(
      ctui_json_get(value, "incomplete_results"), search->incomplete);
  int added = 0;

  for (int i = 0; i < items->count; i++) {
    const CTUI_JSON *object = &items->items[i];
    const char *name = ctui_json_str(ctui_json_get(object, "full_name"), NULL);

    if (object->type != CTUI_JSON_OBJECT || !name || !name[0] ||
        known(search, name)) {
      continue;
    }

    if (search->count == search->cap) {
      int col_count = search->cap ? 2 * search->cap : 64;
      CTUI_WM_GH_REPO *repo = realloc(search->items, col_count * sizeof *repo);

      if (!repo) {
        snprintf(err, cap, "out of memory");
        ctui_json_free(value);
        return -1;
      }

      search->items = repo;
      search->cap = col_count;
    }

    CTUI_WM_GH_REPO *item = &search->items[search->count++];
    *item = (CTUI_WM_GH_REPO){0};
    item->full_name = strdup(name);
    item->description = str_dup(object, "description");
    item->language = str_dup(object, "language");
    item->homepage = str_dup(object, "homepage");
    item->html_url = str_dup(object, "html_url");
    item->default_branch = str_dup(object, "default_branch");
    const CTUI_JSON *lic = ctui_json_get(object, "license");

    if (lic && lic->type == CTUI_JSON_OBJECT) {
      item->license = str_dup(lic, "name");
      item->spdx = str_dup(lic, "spdx_id");

      if (item->spdx && !strcmp(item->spdx, "NOASSERTION")) {
        free(item->spdx);
        item->spdx = NULL;
      }
    }

    item->topics = topics_join(ctui_json_get(object, "topics"));
    item->stars = ctui_json_llong(ctui_json_get(object, "stargazers_count"), 0);
    item->forks = ctui_json_llong(ctui_json_get(object, "forks_count"), 0);
    item->issues =
        ctui_json_llong(ctui_json_get(object, "open_issues_count"), 0);
    item->size_kb = ctui_json_llong(ctui_json_get(object, "size"), 0);
    item->created =
        ctui_wm_gh_time(ctui_json_str(ctui_json_get(object, "created_at"), ""));
    item->pushed =
        ctui_wm_gh_time(ctui_json_str(ctui_json_get(object, "pushed_at"), ""));
    item->archived = ctui_json_bool(ctui_json_get(object, "archived"), 0);
    item->fork = ctui_json_bool(ctui_json_get(object, "fork"), 0);
    item->is_template = ctui_json_bool(ctui_json_get(object, "is_template"), 0);
    added++;
  }

  ctui_json_free(value);
  return added;
}

void ctui_wm_gh_search_free(CTUI_WM_GH_SEARCH *search) {
  for (int i = 0; i < search->count; i++) {
    repo_free(&search->items[i]);
  }

  free(search->items);
  *search = (CTUI_WM_GH_SEARCH){0};
}

int ctui_wm_gh_search_more(const CTUI_WM_GH_SEARCH *search) {
  return search->count < search->total && search->count < CTUI_WM_GH_SEARCH_MAX;
}

/* the JSON body's errors[].message after msg's text */
static void body_reason(const char *out, char *msg, size_t cap) {
  CTUI_JSON *value = ctui_json_parse(out, NULL, 0);
  const CTUI_JSON *errors = ctui_json_get(value, "errors");

  for (int i = 0;
       errors && errors->type == CTUI_JSON_ARRAY && i < errors->count; i++) {
    const char *text =
        ctui_json_str(ctui_json_get(&errors->items[i], "message"), NULL);
    if (text && text[0]) {
      size_t len = strlen(msg);
      snprintf(msg + len, cap - len, "%s%s", len ? ": " : "", text);
      break;
    }
  }

  ctui_json_free(value);
}

void ctui_wm_gh_error(const char *err, const char *out, char *msg, size_t cap) {
  const char *cur = err ? err : "";
  cur += strspn(cur, " \n");

  if (!strncmp(cur, "gh: ", 4)) {
    cur += 4;
  }

  int len = (int)strcspn(cur, "\n");
  /* "(HTTP 422)" says nothing a person needs */
  if (len > 0 && cur[len - 1] == ')') {
    for (int i = len - 1; i >= 0; i--) {
      if (cur[i] == '(') {
        if (!strncmp(cur + i, "(HTTP ", 6)) {
          len = i;
          while (len > 0 && cur[len - 1] == ' ') {
            len--;
          }
        }

        break;
      }
    }
  }

  snprintf(msg, cap, "%.*s", len, cur);
  if (out && out[strspn(out, " \n")] == '{') {
    body_reason(out, msg, cap);
  }

  for (char *c = msg; *c; c++) {
    /* one line, drawable */
    if ((unsigned char)*c < 0x20 || *c == 0x7f) {
      *c = ' ';
    }
  }
}

long long ctui_wm_gh_time(const char *iso) {
  struct tm tm = {0};
  const char *end = iso ? strptime(iso, "%Y-%m-%dT%H:%M:%S", &tm) : NULL;

  if (!end || (*end && *end != 'Z')) {
    return 0;
  }

  return (long long)timegm(&tm);
}

void ctui_wm_gh_count(long long count, char *out, size_t cap) {
  if (count < 1000) {
    snprintf(out, cap, "%lld", count);
  }

  else if (count < 99950) {
    snprintf(out, cap, "%.1fk", count / 1000.0);
  }

  else if (count < 999500) {
    snprintf(out, cap, "%lldk", (count + 500) / 1000);
  }

  else {
    snprintf(out, cap, "%.1fM", count / 1e6);
  }
}

void ctui_wm_gh_size(long long kb, char *out, size_t cap) {
  if (kb < 1000) {
    snprintf(out, cap, "%lld KB", kb < 0 ? 0 : kb);
  }

  else if (kb < 1000 * 1000) {
    snprintf(out, cap, "%.1f MB", kb / 1024.0);
  }

  else {
    snprintf(out, cap, "%.1f GB", kb / (1024.0 * 1024.0));
  }
}

/* `text` as markdown text: every ASCII punctuation escaped, line breaks as
 * spaces */
static void md_text(CTUI_BUF *buf, const char *text) {
  for (; *text; text++) {
    unsigned char ch = (unsigned char)*text;
    if (ch == '\n' || ch == '\r' || ch == '\t') {
      ctui_buf_add(buf, " ", 1);
      continue;
    }

    if (ch < 0x20) {
      continue;
    }

    if (ch < 0x80 && strchr("!\"#$%&'()*+,-./:;<=>?@[\\]^_`{|}~", ch)) {
      ctui_buf_add(buf, "\\", 1);
    }

    ctui_buf_add(buf, text, 1);
  }
}

/* url as a markdown link to itself (a homepage without a scheme gets
 * https://); nothing if it can't be one */
static void md_link(CTUI_BUF *buf, const char *url) {
  const char *scheme = strstr(url, "://") ? "" : "https://";
  ctui_buf_add(buf, "<", 1);
  ctui_buf_add(buf, scheme, strlen(scheme));

  for (const char *cur = url; *cur; cur++) {
    if ((unsigned char)*cur > ' ' && *cur != '<' && *cur != '>') {
      ctui_buf_add(buf, cur, 1);
    }
  }

  ctui_buf_add(buf, ">", 1);
}

static void md_day(CTUI_BUF *buf, long long when, long long now) {
  time_t stamp = (time_t)when;
  struct tm tm;
  char day[32];
  char age[32];

  gmtime_r(&stamp, &tm);
  strftime(day, sizeof day, "%Y-%m-%d", &tm);
  ctui_wm_git_age(when, now, age, sizeof age);
  ctui_buf_printf(buf, "%s (%s ago)", day, age);
}

void ctui_wm_gh_card_md(const CTUI_WM_GH_REPO *repo, long long now,
                        CTUI_BUF *out) {
  ctui_buf_add(out, "# ", 2);
  md_text(out, repo->full_name);
  ctui_buf_add(out, "\n\n", 2);

  if (repo->archived || repo->fork || repo->is_template) {
    ctui_buf_printf(out, "> [!NOTE]\n> %s%s%s\n\n",
                    repo->archived ? "Archived: read-only. " : "",
                    repo->fork ? "A fork. " : "",
                    repo->is_template ? "A template." : "");
  }

  if (repo->description) {
    md_text(out, repo->description);
    ctui_buf_add(out, "\n\n", 2);
  }

  char stars[32];
  char forks[32];
  char issues[32];
  char size[32];

  ctui_wm_gh_count(repo->stars, stars, sizeof stars);
  ctui_wm_gh_count(repo->forks, forks, sizeof forks);
  ctui_wm_gh_count(repo->issues, issues, sizeof issues);
  ctui_wm_gh_size(repo->size_kb, size, sizeof size);
  ctui_buf_printf(out,
                  "\xe2\x98\x85 **%s** star%s \xc2\xb7 **%s** fork%s "
                  "\xc2\xb7 **%s** open issue%s \xc2\xb7 %s\n\n",
                  stars, repo->stars == 1 ? "" : "s", forks,
                  repo->forks == 1 ? "" : "s", issues,
                  repo->issues == 1 ? "" : "s", size);

  if (repo->topics) {
    ctui_buf_add(out, "- **Topics:** ", 14);
    md_text(out, repo->topics);
    ctui_buf_add(out, "\n", 1);
  }

  if (repo->language) {
    ctui_buf_add(out, "- **Language:** ", 16);
    md_text(out, repo->language);
    ctui_buf_add(out, "\n", 1);
  }

  ctui_buf_add(out, "- **License:** ", 15);
  if (repo->license) {
    md_text(out, repo->license);
    if (repo->spdx && strcmp(repo->spdx, repo->license)) {
      ctui_buf_add(out, " \\(", 3);
      md_text(out, repo->spdx);
      ctui_buf_add(out, "\\)", 2);
    }
  }

  else {
    ctui_buf_add(out, "none given", 10);
  }

  ctui_buf_add(out, "\n", 1);
  if (repo->default_branch) {
    ctui_buf_add(out, "- **Default branch:** ", 22);
    md_text(out, repo->default_branch);
    ctui_buf_add(out, "\n", 1);
  }

  if (repo->created) {
    ctui_buf_add(out, "- **Created:** ", 15);
    md_day(out, repo->created, now);
    ctui_buf_add(out, "\n", 1);
  }

  if (repo->pushed) {
    ctui_buf_add(out, "- **Last push:** ", 17);
    md_day(out, repo->pushed, now);
    ctui_buf_add(out, "\n", 1);
  }

  if (repo->homepage) {
    ctui_buf_add(out, "- **Homepage:** ", 16);
    md_link(out, repo->homepage);
    ctui_buf_add(out, "\n", 1);
  }

  if (repo->html_url) {
    ctui_buf_add(out, "- **On GitHub:** ", 17);
    md_link(out, repo->html_url);
    ctui_buf_add(out, "\n", 1);
  }
}
