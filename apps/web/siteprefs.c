/* The Sites window's rows (siteprefs.h). */
#define _GNU_SOURCE

#include "siteprefs.h"

#include "web/filter.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>

/* site's row in all[0..*n), made at the end if missing (cap rows room):
 * NULL when it's full or too long */
static CTUI_WM_WEB_SITEPREF *row_of(CTUI_WM_WEB_SITEPREF *all, int *n, int cap,
                                    const char *site) {
  for (int i = 0; i < *n; i++) {
    if (!strcmp(all[i].site, site)) {
      return &all[i];
    }
  }
  if (*n >= cap || strlen(site) >= sizeof all->site) {
    return NULL;
  }
  CTUI_WM_WEB_SITEPREF *r = &all[(*n)++];
  memset(r, 0, sizeof *r);
  snprintf(r->site, sizeof r->site, "%s", site);
  return r;
}

static int by_site(const void *a, const void *b) {
  return strcmp(((const CTUI_WM_WEB_SITEPREF *)a)->site,
                ((const CTUI_WM_WEB_SITEPREF *)b)->site);
}

/* the scripts' decision a listed line says ("allow SITE", ...) */
static int scripts_word(const char *w, size_t n) {
  static const struct {
    const char *w;
    int policy;
  } WORDS[] = {{"allow", CTUI_WM_SCRIPT_SITE_ALLOW},
               {"never", CTUI_WM_SCRIPT_SITE_NEVER},
               {"this-time", CTUI_WM_SCRIPT_SITE_SESSION}};
  for (size_t i = 0; i < sizeof WORDS / sizeof *WORDS; i++) {
    if (strlen(WORDS[i].w) == n && !strncmp(WORDS[i].w, w, n)) {
      return WORDS[i].policy;
    }
  }
  return CTUI_WM_SCRIPT_SITE_ASK;
}

int ctui_wm_web_siteprefs_load(CTUI_WM_WEB_SITEPREFS *s, CTUI_WM_COOKIES *jar,
                               const CTUI_WM_SCRIPT_SITES *sc,
                               const CTUI_WM_FILTER *lists,
                               const char *filters_path, long long now) {
  char filter[sizeof s->filter];
  snprintf(filter, sizeof filter, "%s", s->filter);
  ctui_wm_web_siteprefs_free(s);
  CTUI_WM_COOKIES_SITE *cs = NULL;
  int ncs = jar ? ctui_wm_cookies_sites(jar, now, &cs) : 0;
  int nsc = 0, ntr = 0;
  char line[320];
  while (sc && ctui_wm_scripts_sites_list(sc, nsc, line, sizeof line)) {
    nsc++;
  }
  while (filters_path &&
         ctui_wm_filter_trust_list(filters_path, ntr, line, sizeof line)) {
    ntr++;
  }
  int cap = (ncs > 0 ? ncs : 0) + nsc + ntr;
  CTUI_WM_WEB_SITEPREF *all = cap ? calloc((size_t)cap, sizeof *all) : NULL;
  if (ncs < 0 || (cap && !all)) {
    free(cs);
    free(all);
    snprintf(s->filter, sizeof s->filter, "%s", filter);
    return -1;
  }
  int n = 0;
  for (int i = 0; i < ncs; i++) {
    CTUI_WM_WEB_SITEPREF *r = row_of(all, &n, cap, cs[i].site);
    if (r) {
      r->cookies = cs[i].policy;
      r->count = cs[i].count;
      r->wanted = cs[i].wanted;
      r->lasts = cs[i].lasts;
    }
  }
  free(cs);
  for (int i = 0;
       i < nsc && ctui_wm_scripts_sites_list(sc, i, line, sizeof line); i++) {
    const char *sp = strchr(line, ' ');
    CTUI_WM_WEB_SITEPREF *r = sp ? row_of(all, &n, cap, sp + 1) : NULL;
    if (r) {
      r->scripts = scripts_word(line, (size_t)(sp - line));
    }
  }
  for (int i = 0; i < ntr && filters_path &&
                  ctui_wm_filter_trust_list(filters_path, i, line, sizeof line);
       i++) {
    CTUI_WM_WEB_SITEPREF *r = row_of(all, &n, cap, line);
    if (r) {
      r->filters = CTUI_WM_WEB_FILTERS_TRUSTED;
    }
  }
  /* trusted by a subscribed list rather than the user */
  const CTUI_WM_FILTER *f = lists;
  for (int i = 0; f && i < n; i++) {
    char url[300];
    snprintf(url, sizeof url, "https://%s/", all[i].site);
    if (!all[i].filters && ctui_wm_filter_trusted(f, url)) {
      all[i].filters = CTUI_WM_WEB_FILTERS_LISTED;
    }
  }
  if (n) {
    qsort(all, (size_t)n, sizeof *all, by_site);
  }
  s->all = all;
  s->nall = n;
  s->shown = n ? malloc(sizeof *s->shown * (size_t)n) : NULL;
  if (n && !s->shown) {
    ctui_wm_web_siteprefs_free(s);
    return -1;
  }
  ctui_wm_web_siteprefs_filter(s, filter);
  return 0;
}

void ctui_wm_web_siteprefs_free(CTUI_WM_WEB_SITEPREFS *s) {
  free(s->all);
  free(s->shown);
  memset(s, 0, sizeof *s);
}

void ctui_wm_web_siteprefs_filter(CTUI_WM_WEB_SITEPREFS *s, const char *text) {
  if (text != s->filter) {
    snprintf(s->filter, sizeof s->filter, "%s", text ? text : "");
  }
  s->nshown = 0;
  for (int i = 0; s->shown && i < s->nall; i++) {
    if (!s->filter[0] || strcasestr(s->all[i].site, s->filter)) {
      s->shown[s->nshown++] = i;
    }
  }
}

int ctui_wm_web_siteprefs_find(const CTUI_WM_WEB_SITEPREFS *s,
                               const char *site) {
  for (int i = 0; site && i < s->nshown; i++) {
    if (!strcmp(s->all[s->shown[i]].site, site)) {
      return i;
    }
  }
  return -1;
}

const CTUI_WM_WEB_SITEPREF *
ctui_wm_web_siteprefs_row(const CTUI_WM_WEB_SITEPREFS *s, int i) {
  return i >= 0 && i < s->nshown ? &s->all[s->shown[i]] : NULL;
}

const char *ctui_wm_web_siteprefs_cookies_word(int policy) {
  switch (policy) {
  case CTUI_WM_COOKIES_KEEP:
    return "keep";
  case CTUI_WM_COOKIES_ALLOW:
    return "session";
  case CTUI_WM_COOKIES_NEVER:
    return "never";
  default:
    return "ask";
  }
}

const char *ctui_wm_web_siteprefs_scripts_word(int policy) {
  switch (policy) {
  case CTUI_WM_SCRIPT_SITE_ALLOW:
    return "allow";
  case CTUI_WM_SCRIPT_SITE_SESSION:
    return "this time";
  case CTUI_WM_SCRIPT_SITE_NEVER:
    return "never";
  default:
    return "ask";
  }
}

const char *ctui_wm_web_siteprefs_filters_word(int filters) {
  return filters == CTUI_WM_WEB_FILTERS_TRUSTED  ? "trusted"
         : filters == CTUI_WM_WEB_FILTERS_LISTED ? "a list's"
                                                 : "on";
}

void ctui_wm_web_siteprefs_when(long long expires, long long now, char *out,
                                size_t cap) {
  if (!expires) {
    snprintf(out, cap, "session");
    return;
  }
  if (expires > now && expires - now < 3600) {
    long long m = (expires - now + 59) / 60;
    snprintf(out, cap, "in %lld min", m);
    return;
  }
  time_t t = (time_t)expires;
  struct tm tm;
  if (!localtime_r(&t, &tm) || !strftime(out, cap, "%Y-%m-%d", &tm)) {
    snprintf(out, cap, "?");
  }
}
