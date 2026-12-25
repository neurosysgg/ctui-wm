/* The Sites window's rows (siteprefs.h). */
#define _GNU_SOURCE

#include "siteprefs.h"

#include "web/filter.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>

/* site's row in all[0..*count), made at the end if missing (cap rows room):
 * NULL when it's full or too long */
static CTUI_WM_WEB_SITEPREF *row_of(CTUI_WM_WEB_SITEPREF *all, int *count,
                                    int cap, const char *site) {
  for (int i = 0; i < *count; i++) {
    if (!strcmp(all[i].site, site)) {
      return &all[i];
    }
  }

  if (*count >= cap || strlen(site) >= sizeof all->site) {
    return NULL;
  }

  CTUI_WM_WEB_SITEPREF *sitepref = &all[(*count)++];
  memset(sitepref, 0, sizeof *sitepref);
  snprintf(sitepref->site, sizeof sitepref->site, "%s", site);

  return sitepref;
}

static int by_site(const void *a, const void *b) {
  return strcmp(((const CTUI_WM_WEB_SITEPREF *)a)->site,
                ((const CTUI_WM_WEB_SITEPREF *)b)->site);
}

/* the scripts' decision a listed line says ("allow SITE", ...) */
static int scripts_word(const char *w, size_t len) {
  static const struct {
    const char *w;
    int policy;
  } WORDS[] = {{"allow", CTUI_WM_SCRIPT_SITE_ALLOW},
               {"never", CTUI_WM_SCRIPT_SITE_NEVER},
               {"this-time", CTUI_WM_SCRIPT_SITE_SESSION}};
  for (size_t i = 0; i < sizeof WORDS / sizeof *WORDS; i++) {
    if (strlen(WORDS[i].w) == len && !strncmp(WORDS[i].w, w, len)) {
      return WORDS[i].policy;
    }
  }

  return CTUI_WM_SCRIPT_SITE_ASK;
}

int ctui_wm_web_siteprefs_load(CTUI_WM_WEB_SITEPREFS *siteprefs,
                               CTUI_WM_COOKIES *jar,
                               const CTUI_WM_SCRIPT_SITES *sites,
                               const CTUI_WM_FILTER *lists,
                               const char *filters_path, long long now) {
  char filter[sizeof siteprefs->filter];
  snprintf(filter, sizeof filter, "%s", siteprefs->filter);
  ctui_wm_web_siteprefs_free(siteprefs);
  CTUI_WM_COOKIES_SITE *cookies_site = NULL;
  int ncs = jar ? ctui_wm_cookies_sites(jar, now, &cookies_site) : 0;
  int nsc = 0;
  int ntr = 0;
  char line[320];

  while (sites && ctui_wm_scripts_sites_list(sites, nsc, line, sizeof line)) {
    nsc++;
  }

  while (filters_path &&
         ctui_wm_filter_trust_list(filters_path, ntr, line, sizeof line)) {
    ntr++;
  }

  int cap = (ncs > 0 ? ncs : 0) + nsc + ntr;
  CTUI_WM_WEB_SITEPREF *all = cap ? calloc((size_t)cap, sizeof *all) : NULL;

  if (ncs < 0 || (cap && !all)) {
    free(cookies_site);
    free(all);
    snprintf(siteprefs->filter, sizeof siteprefs->filter, "%s", filter);

    return -1;
  }

  int total = 0;
  for (int i = 0; i < ncs; i++) {
    CTUI_WM_WEB_SITEPREF *sitepref =
        row_of(all, &total, cap, cookies_site[i].site);
    if (sitepref) {
      sitepref->cookies = cookies_site[i].policy;
      sitepref->count = cookies_site[i].count;
      sitepref->wanted = cookies_site[i].wanted;
      sitepref->lasts = cookies_site[i].lasts;
    }
  }

  free(cookies_site);
  for (int i = 0;
       i < nsc && ctui_wm_scripts_sites_list(sites, i, line, sizeof line);
       i++) {
    const char *space = strchr(line, ' ');
    CTUI_WM_WEB_SITEPREF *web_sitepref =
        space ? row_of(all, &total, cap, space + 1) : NULL;

    if (web_sitepref) {
      web_sitepref->scripts = scripts_word(line, (size_t)(space - line));
    }
  }

  for (int i = 0; i < ntr && filters_path &&
                  ctui_wm_filter_trust_list(filters_path, i, line, sizeof line);
       i++) {
    CTUI_WM_WEB_SITEPREF *pref_row = row_of(all, &total, cap, line);
    if (pref_row) {
      pref_row->filters = CTUI_WM_WEB_FILTERS_TRUSTED;
    }
  }

  /* trusted by a subscribed list rather than the user */
  const CTUI_WM_FILTER *site_filter = lists;
  for (int i = 0; site_filter && i < total; i++) {
    char url[300];
    snprintf(url, sizeof url, "https://%s/", all[i].site);

    if (!all[i].filters && ctui_wm_filter_trusted(site_filter, url)) {
      all[i].filters = CTUI_WM_WEB_FILTERS_LISTED;
    }
  }

  if (total) {
    qsort(all, (size_t)total, sizeof *all, by_site);
  }

  siteprefs->all = all;
  siteprefs->nall = total;
  siteprefs->shown =
      total ? malloc(sizeof *siteprefs->shown * (size_t)total) : NULL;

  if (total && !siteprefs->shown) {
    ctui_wm_web_siteprefs_free(siteprefs);
    return -1;
  }

  ctui_wm_web_siteprefs_filter(siteprefs, filter);
  return 0;
}

void ctui_wm_web_siteprefs_free(CTUI_WM_WEB_SITEPREFS *siteprefs) {
  free(siteprefs->all);
  free(siteprefs->shown);
  memset(siteprefs, 0, sizeof *siteprefs);
}

void ctui_wm_web_siteprefs_filter(CTUI_WM_WEB_SITEPREFS *siteprefs,
                                  const char *text) {
  if (text != siteprefs->filter) {
    snprintf(siteprefs->filter, sizeof siteprefs->filter, "%s",
             text ? text : "");
  }

  siteprefs->nshown = 0;
  for (int i = 0; siteprefs->shown && i < siteprefs->nall; i++) {
    if (!siteprefs->filter[0] ||
        strcasestr(siteprefs->all[i].site, siteprefs->filter)) {
      siteprefs->shown[siteprefs->nshown++] = i;
    }
  }
}

int ctui_wm_web_siteprefs_find(const CTUI_WM_WEB_SITEPREFS *siteprefs,
                               const char *site) {
  for (int i = 0; site && i < siteprefs->nshown; i++) {
    if (!strcmp(siteprefs->all[siteprefs->shown[i]].site, site)) {
      return i;
    }
  }

  return -1;
}

const CTUI_WM_WEB_SITEPREF *
ctui_wm_web_siteprefs_row(const CTUI_WM_WEB_SITEPREFS *siteprefs, int i) {
  return i >= 0 && i < siteprefs->nshown ? &siteprefs->all[siteprefs->shown[i]]
                                         : NULL;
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
    long long mins = (expires - now + 59) / 60;
    snprintf(out, cap, "in %lld min", mins);
    return;
  }

  time_t when = (time_t)expires;
  struct tm tm;

  if (!localtime_r(&when, &tm) || !strftime(out, cap, "%Y-%m-%d", &tm)) {
    snprintf(out, cap, "?");
  }
}
