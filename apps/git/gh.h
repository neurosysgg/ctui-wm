#ifndef CTUI_WM_GIT_GH_H
#define CTUI_WM_GIT_GH_H

#include "json/buf.h"

#include <stddef.h>

/* ctui-git's GitHub: what gh (GitHub's CLI, a child like git: it holds the
 * token, the host, the rate limit) is asked and what its answers mean.
 * The call itself is gitrun.h's ctui_wm_gh_start(). */

/* one repo of a search's results */
typedef struct {
  char *full_name; /* "owner/name" */
  char *description, *language, *homepage, *html_url, *default_branch;
  char *license; /* its name ("MIT License"), NULL = none */
  char *spdx;    /* "MIT", NULL = none or GitHub's "NOASSERTION" */
  char *topics;  /* ", "-joined, NULL = none */
  long long stars, forks, issues, size_kb;
  long long created, pushed; /* Unix times, 0 = unknown */
  int archived, fork, is_template;
} CTUI_WM_GH_REPO;

typedef struct {
  CTUI_WM_GH_REPO *items;
  int count, cap;
  long long total; /* GitHub's count of all matches */
  int incomplete;  /* GitHub gave up early: the count is a floor */
} CTUI_WM_GH_SEARCH;

/* GitHub serves at most this many results of one search */
#define CTUI_WM_GH_SEARCH_MAX 1000

enum {
  CTUI_WM_GH_SORT_BEST,
  CTUI_WM_GH_SORT_STARS,
  CTUI_WM_GH_SORT_FORKS,
  CTUI_WM_GH_SORT_UPDATED,
  CTUI_WM_GH_SORTS
};
/* "best match", "stars", ... */
const char *ctui_wm_gh_sort_name(int sort);

/* the strings a search's argv points at */
typedef struct {
  char q[512], sort[64], page[64], per[64];
} CTUI_WM_GH_ARGS;
/* the arguments after "gh" for one page (1-based) of per_page repos
 * matching query (GitHub's search syntax), into argv (16 slots,
 * NULL-terminated, pointing into bufs). 0, or -1 when the query is empty
 * or too long. */
int ctui_wm_gh_search_args(const char *query, int sort, int page, int per_page,
                           CTUI_WM_GH_ARGS *bufs, const char **argv);

/* one page of search/repositories' JSON appended to `search` (a repo already
 * there is skipped: pages shift when the ranking does). The number added,
 * or -1 with err set. */
int ctui_wm_gh_search_parse(const char *json, CTUI_WM_GH_SEARCH *search,
                            char *err, size_t cap);
void ctui_wm_gh_search_free(CTUI_WM_GH_SEARCH *search);
/* whether another page is worth asking for */
int ctui_wm_gh_search_more(const CTUI_WM_GH_SEARCH *search);

/* what went wrong, in a line: gh's stderr's first line ("gh: " and a
 * trailing "(HTTP 422)" left out), then the JSON body's errors[].message
 * when there is one (a query GitHub can't read says why there); control
 * bytes become spaces */
void ctui_wm_gh_error(const char *err, const char *out, char *msg, size_t cap);

/* r's card as markdown (for the markup view): its name, description,
 * counts, topics, language, license, dates (ages from now), homepage and
 * page as links, archived / fork / template; appended to out */
void ctui_wm_gh_card_md(const CTUI_WM_GH_REPO *repo, long long now,
                        CTUI_BUF *out);

/* "2009-03-01T20:39:25Z" -> Unix time, 0 if it isn't one */
long long ctui_wm_gh_time(const char *iso);
/* 950, 13.4k, 211k, 1.2M */
void ctui_wm_gh_count(long long count, char *out, size_t cap);
/* a repo's size (GitHub's, in KB): "812 KB", "7.1 MB", "4.4 GB" */
void ctui_wm_gh_size(long long kb, char *out, size_t cap);

#endif
