/* Which pages run their scripts (scripts.h): an author's [[html]] block
 * on Wikidot, asked every time, and ordinary pages by their site's
 * decision (notes/js-subset.md j1a) -- and a page's scripts as one thing
 * its owner keeps (a frame's, the top page's). */
#define _POSIX_C_SOURCE 200809L

#include "webview/scripts.h"

#include "markup/markup.h"
#include "web/cookies.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

/* url's host (lower case) into host, and where its path starts (*path):
 * 0, or -1 for no scheme://host */
static int url_host(const char *url, char *host, size_t cap,
                    const char **path) {
  const char *h = strstr(url, "://");
  if (!h) {
    return -1;
  }
  h += 3;
  size_t n = strcspn(h, "/?#");
  size_t hn = strcspn(h, ":/?#");
  if (hn == 0 || hn >= cap) {
    return -1;
  }
  for (size_t i = 0; i < hn; i++) {
    host[i] = (char)(h[i] >= 'A' && h[i] <= 'Z' ? h[i] + 32 : h[i]);
  }
  host[hn] = '\0';
  *path = h + n;
  return 0;
}

/* --- the sites' decisions (j1a) --- */

struct CTUI_WM_SCRIPT_DECISION {
  char site[128];
  int policy; /* CTUI_WM_SCRIPT_SITE_* */
};
typedef struct CTUI_WM_SCRIPT_DECISION DECISION;

static const char *const WORDS[] = {"ask", "allow", "never", "this-time"};

static DECISION *decision(CTUI_WM_SCRIPT_SITES *st, const char *site,
                          int make) {
  for (int i = 0; i < st->n; i++) {
    if (!strcmp(st->d[i].site, site)) {
      return &st->d[i];
    }
  }
  if (!make || strlen(site) >= sizeof st->d->site) {
    return NULL;
  }
  if (st->n == st->cap) {
    int cap = st->cap ? st->cap * 2 : 16;
    DECISION *x = realloc(st->d, sizeof *x * (size_t)cap);
    if (!x) {
      return NULL;
    }
    st->d = x;
    st->cap = cap;
  }
  DECISION *d = &st->d[st->n++];
  snprintf(d->site, sizeof d->site, "%s", site);
  d->policy = CTUI_WM_SCRIPT_SITE_ASK;
  return d;
}

/* path's folder and its parents made (0700) */
static void folders(const char *path) {
  char p[4096];
  snprintf(p, sizeof p, "%s", path);
  for (char *c = p + 1; *c; c++) {
    if (*c == '/') {
      *c = '\0';
      mkdir(p, 0700);
      *c = '/';
    }
  }
}

/* the decisions written (a temp file renamed in): 0, or -1 */
static int sites_write(const CTUI_WM_SCRIPT_SITES *st) {
  if (!st->path) {
    return 0;
  }
  char tmp[4096 + 16];
  snprintf(tmp, sizeof tmp, "%s.tmp-%d", st->path, (int)getpid());
  folders(st->path);
  FILE *f = fopen(tmp, "w");
  if (!f) {
    return -1;
  }
  int ok = fputs("# ctui-web's script decisions: \"allow SITE\", \"never "
                 "SITE\";\n# \"off\": no page asked about, none run.\n",
                 f) >= 0;
  if (ok && st->off) {
    ok = fputs("off\n", f) >= 0;
  }
  for (int i = 0; ok && i < st->n; i++) {
    int p = st->d[i].policy;
    if (p == CTUI_WM_SCRIPT_SITE_ALLOW || p == CTUI_WM_SCRIPT_SITE_NEVER) {
      ok = fprintf(f, "%s %s\n", WORDS[p], st->d[i].site) > 0;
    }
  }
  if (fclose(f) != 0 || !ok || rename(tmp, st->path) != 0) {
    unlink(tmp);
    return -1;
  }
  return 0;
}

int ctui_wm_scripts_sites_open(CTUI_WM_SCRIPT_SITES *st, const char *path) {
  ctui_wm_scripts_sites_close(st);
  if (path && !(st->path = strdup(path))) {
    return -1;
  }
  st->on = 1;
  FILE *f = path ? fopen(path, "r") : NULL;
  char line[512];
  while (f && fgets(line, sizeof line, f)) {
    char word[16], site[256], norm[128];
    int k = sscanf(line, "%15s %255s", word, site);
    if (line[0] == '#' || k < 1) {
      continue;
    }
    if (k == 1 && !strcasecmp(word, "off")) {
      st->off = 1;
      continue;
    }
    DECISION *d;
    if (k == 2 && ctui_wm_cookies_site(site, norm, sizeof norm) == 0 &&
        (!strcasecmp(word, "allow") || !strcasecmp(word, "never")) &&
        (d = decision(st, norm, 1))) {
      d->policy = (word[0] | 32) == 'a' ? CTUI_WM_SCRIPT_SITE_ALLOW
                                        : CTUI_WM_SCRIPT_SITE_NEVER;
    }
  }
  if (f) {
    fclose(f);
  }
  return 0;
}

void ctui_wm_scripts_sites_close(CTUI_WM_SCRIPT_SITES *st) {
  free(st->path);
  free(st->d);
  memset(st, 0, sizeof *st);
}

int ctui_wm_scripts_sites_on(const CTUI_WM_SCRIPT_SITES *st) {
  return st && st->on;
}

int ctui_wm_scripts_sites_policy(CTUI_WM_SCRIPT_SITES *st, const char *site) {
  if (st->off) {
    return CTUI_WM_SCRIPT_SITE_NEVER;
  }
  const DECISION *d = site ? decision(st, site, 0) : NULL;
  return d ? d->policy : CTUI_WM_SCRIPT_SITE_ASK;
}

int ctui_wm_scripts_sites_decide(CTUI_WM_SCRIPT_SITES *st, const char *site,
                                 int policy) {
  DECISION *d = decision(st, site, 1);
  if (!d) {
    return -1;
  }
  int was = d->policy;
  d->policy = policy;
  int disk = policy != CTUI_WM_SCRIPT_SITE_SESSION;
  /* a session's answer over a written one leaves the file alone */
  return disk || was == CTUI_WM_SCRIPT_SITE_ALLOW ||
                 was == CTUI_WM_SCRIPT_SITE_NEVER
             ? sites_write(st)
             : 0;
}

int ctui_wm_scripts_sites_off(const CTUI_WM_SCRIPT_SITES *st) {
  return st->off;
}

int ctui_wm_scripts_sites_set_off(CTUI_WM_SCRIPT_SITES *st, int off) {
  st->off = off != 0;
  return sites_write(st);
}

int ctui_wm_scripts_sites_list(const CTUI_WM_SCRIPT_SITES *st, int i, char *out,
                               size_t cap) {
  for (int k = 0; k < st->n; k++) {
    int p = st->d[k].policy;
    if (p != CTUI_WM_SCRIPT_SITE_ASK && i-- == 0) {
      snprintf(out, cap, "%s %s", WORDS[p], st->d[k].site);
      return 1;
    }
  }
  return 0;
}

static int web(const char *url) {
  return !strncasecmp(url, "https://", 8) || !strncasecmp(url, "http://", 7);
}

/* the libraries let come from a CDN (the user's call, session 151), by
 * their names there */
static const char *const LIBS[] = {"jquery",
                                   "jqueryui",
                                   "jquery-ui",
                                   "jquery-ui-dist",
                                   "jquery-migrate",
                                   "bootstrap",
                                   "popper.js",
                                   "@popperjs/core",
                                   "underscore",
                                   "underscore.js",
                                   "lodash",
                                   "lodash.js",
                                   "twitter-bootstrap",
                                   NULL};

/* the CDNs, a library's name after path there ("NAME/" or "NAME@") */
static const struct {
  const char *host, *path;
} CDNS[] = {
    {"ajax.googleapis.com", "/ajax/libs/"},
    {"cdnjs.cloudflare.com", "/ajax/libs/"},
    {"cdn.jsdelivr.net", "/npm/"},
    {"unpkg.com", "/"},
};

int ctui_wm_scripts_known_library(const char *url) {
  char host[256];
  const char *path;
  if (!url || strncasecmp(url, "https://", 8) ||
      url_host(url, host, sizeof host, &path) != 0) {
    return 0;
  }
  /* only jQuery's own files there */
  if (!strcmp(host, "code.jquery.com")) {
    return 1;
  }
  for (size_t c = 0; c < sizeof CDNS / sizeof *CDNS; c++) {
    size_t pn = strlen(CDNS[c].path);
    if (strcmp(host, CDNS[c].host) || strncmp(path, CDNS[c].path, pn)) {
      continue;
    }
    const char *rest = path + pn;
    for (int i = 0; LIBS[i]; i++) {
      size_t n = strlen(LIBS[i]);
      if (!strncmp(rest, LIBS[i], n) && (rest[n] == '/' || rest[n] == '@')) {
        return 1;
      }
    }
  }
  return 0;
}

int ctui_wm_scripts_site_linked(const char *page, const char *src) {
  char a[128], b[128];
  return (web(page) && web(src) &&
          ctui_wm_cookies_url_site(page, a, sizeof a) == 0 &&
          ctui_wm_cookies_url_site(src, b, sizeof b) == 0 && !strcmp(a, b)) ||
                 ctui_wm_scripts_known_library(src)
             ? CTUI_WM_SCRIPTS_FETCH
             : CTUI_WM_SCRIPTS_REFUSE;
}

/* --- Wikidot's blocks --- */

int ctui_wm_scripts_wikidot_block(const char *url) {
  char host[256];
  const char *path;
  if (!url || url_host(url, host, sizeof host, &path) != 0) {
    return 0;
  }
  size_t n = strlen(host);
  return n > 12 && !strcmp(host + n - 12, ".wdfiles.com") &&
         !strncmp(path, "/local--html/", 13);
}

/* the bytes have a <script> or an on...= attribute in a tag (roughly: a
 * comment's counts too -- the user's only asked about a page that has
 * none) */
static int source_has_scripts(const char *b, size_t n) {
  int in_tag = 0;
  for (size_t i = 0; i < n; i++) {
    if (b[i] == '<') {
      in_tag = 1;
      if (n - i > 7 && !strncasecmp(b + i + 1, "script", 6) &&
          strchr(" \t\r\n>", b[i + 7])) {
        return 1;
      }
    } else if (b[i] == '>') {
      in_tag = 0;
    } else if (in_tag && strchr(" \t\r\n", b[i]) && n - i > 4 &&
               (b[i + 1] | 32) == 'o' && (b[i + 2] | 32) == 'n') {
      size_t k = i + 3;
      while (k < n && ((b[k] | 32) >= 'a' && (b[k] | 32) <= 'z')) {
        k++;
      }
      if (k > i + 3 && k < n && b[k] == '=') {
        return 1;
      }
    }
  }
  return 0;
}

/* p's document has scripts (a <script>, an on...= attribute): in the tree
 * shown, else in its bytes (reader mode shows a part without them) */
static int has_scripts(const CTUI_WM_PAGE *p) {
  const CTUI_WM_DOM *d = ctui_wm_markup_dom(p->view.doc);
  for (int e = 0; d && (e = ctui_wm_dom_next(d, e, 0, 0)) >= 0;) {
    if (d->nodes[e].type != CTUI_WM_DOM_ELEM) {
      continue;
    }
    if (!strcmp(ctui_wm_dom_name(d, e), "script")) {
      return 1;
    }
    const CTUI_WM_DOM_NODE *x = &d->nodes[e];
    for (uint32_t a = x->attr; a < x->attr + x->nattr; a++) {
      if (!strncmp(d->pool.s + d->attrs[a].name, "on", 2)) {
        return 1;
      }
    }
  }
  return p->cur.body && source_has_scripts(p->cur.body, p->cur.len);
}

/* p shows the source's page in place of url's own, which has scripts */
static int src_real(const CTUI_WM_PAGE *p) {
  return p->src && p->src->real && p->cur.url &&
         p->src->real(p->src->ctx, p->cur.url) && !has_scripts(p);
}

/* the part of a wdfiles.com / wikidot.com host before it (the wiki's
 * name): its length, 0 neither */
static size_t wiki_of(const char *host) {
  size_t n = strlen(host);
  if (n > 12 && !strcmp(host + n - 12, ".wdfiles.com")) {
    return n - 12;
  }
  if (n > 12 && !strcmp(host + n - 12, ".wikidot.com")) {
    return n - 12;
  }
  return 0;
}

int ctui_wm_scripts_wikidot_linked(const char *page, const char *src) {
  if (strstr(src, "html-block-iframe.js")) {
    return CTUI_WM_SCRIPTS_SKIP;
  }
  char ph[256], sh[256];
  const char *path;
  if (url_host(page, ph, sizeof ph, &path) != 0 ||
      url_host(src, sh, sizeof sh, &path) != 0 ||
      (strncmp(src, "https://", 8) && strncmp(src, "http://", 7))) {
    return CTUI_WM_SCRIPTS_REFUSE;
  }
  size_t a = wiki_of(ph), b = wiki_of(sh);
  return a && a == b && !strncmp(ph, sh, a) ? CTUI_WM_SCRIPTS_FETCH
                                            : CTUI_WM_SCRIPTS_REFUSE;
}

/* the slot back to nothing (its scripts closed) */
void ctui_wm_scripts_slot_drop(CTUI_WM_SCRIPTS_SLOT *slot) {
  ctui_wm_scripts_close(slot->s);
  *slot = (CTUI_WM_SCRIPTS_SLOT){0};
}

int ctui_wm_scripts_slot_judge(CTUI_WM_SCRIPTS_SLOT *slot, CTUI_WM_PAGE *p,
                               const char *top, CTUI_WM_SCRIPT_SITES *sites) {
  if (slot->body != p->cur.body) {
    /* another document shown: judged anew (and asked anew) */
    ctui_wm_scripts_slot_drop(slot);
    slot->body = p->cur.body;
  }
  if (slot->are != CTUI_WM_SCRIPTS_UNJUDGED || !p->cur.body || p->job) {
    return slot->are == CTUI_WM_SCRIPTS_WAITING;
  }
  slot->are = CTUI_WM_SCRIPTS_NONE;
  char site[128], top_site[128];
  if (ctui_wm_scripts_wikidot_block(p->cur.url)) {
    /* one shown as "an app" has scripts by what made it one */
    if (p->app || has_scripts(p)) {
      slot->are = CTUI_WM_SCRIPTS_WAITING;
    }
  } else if (ctui_wm_scripts_sites_on(sites) && !p->app && web(p->cur.url) &&
             ctui_wm_cookies_url_site(p->cur.url, site, sizeof site) == 0 &&
             (!top ||
              (ctui_wm_cookies_url_site(top, top_site, sizeof top_site) == 0 &&
               !strcmp(site, top_site))) &&
             (has_scripts(p) || (slot->real = src_real(p)))) {
    int pol = ctui_wm_scripts_sites_policy(sites, site);
    snprintf(slot->site, sizeof slot->site, "%s", site);
    slot->are = pol == CTUI_WM_SCRIPT_SITE_ASK     ? CTUI_WM_SCRIPTS_WAITING
                : pol == CTUI_WM_SCRIPT_SITE_NEVER ? CTUI_WM_SCRIPTS_NONE
                                                   : CTUI_WM_SCRIPTS_ALLOWED;
  }
  return slot->are == CTUI_WM_SCRIPTS_WAITING;
}

const char *ctui_wm_scripts_slot_asks(const CTUI_WM_SCRIPTS_SLOT *slot) {
  return slot->are == CTUI_WM_SCRIPTS_WAITING && slot->site[0] ? slot->site
                                                               : NULL;
}

int ctui_wm_scripts_slot_allowed(const CTUI_WM_SCRIPTS_SLOT *slot) {
  return slot->are == CTUI_WM_SCRIPTS_ALLOWED;
}

/* slot's scripts opened on p (parsed as a scripted page) and run */
static void slot_start(CTUI_WM_SCRIPTS_SLOT *slot, CTUI_WM_PAGE *p) {
  char origin[256] = "", host[200];
  const char *path;
  if (url_host(p->cur.url, host, sizeof host, &path) == 0) {
    snprintf(origin, sizeof origin, "%s://%s",
             strncmp(p->cur.url, "http:", 5) ? "https" : "http", host);
  }
  slot->told = 0;
  slot->s = ctui_wm_scripts_open(p, slot->ops, &slot->ui, origin, 1000);
  if (slot->s) {
    ctui_wm_scripts_run_page(slot->s, slot->site[0]
                                          ? ctui_wm_scripts_site_linked
                                          : ctui_wm_scripts_wikidot_linked);
  } else {
    ctui_wm_page_msg(p, CTUI_WM_PAGE_ERROR, "scripts: the engine didn't start");
  }
}

void ctui_wm_scripts_slot_decide(CTUI_WM_SCRIPTS_SLOT *slot, CTUI_WM_PAGE *p,
                                 int yes, const CTUI_WM_SCRIPT_OPS *ops,
                                 const CTUI_WM_SCRIPT_UI *ui) {
  if (slot->are != CTUI_WM_SCRIPTS_WAITING &&
      slot->are != CTUI_WM_SCRIPTS_ALLOWED) {
    return;
  }
  if (!yes || !ops || slot->real) {
    /* (a real one's page runs: the owner fetches it again) */
    slot->are = CTUI_WM_SCRIPTS_DECLINED;
    return;
  }
  slot->are = CTUI_WM_SCRIPTS_RUN;
  slot->ops = ops;
  if (ui) {
    slot->ui = *ui;
  }
  /* parsed again as its markup says (not "an app", not the reader's
   * pick), its buttons live */
  p->scripted = 1;
  ctui_wm_page_set_reader(p, p->reader);
  slot->body = p->cur.body;
  slot_start(slot, p);
}

int ctui_wm_scripts_slot_reader(CTUI_WM_SCRIPTS_SLOT *slot, CTUI_WM_PAGE *p) {
  if (slot->body != p->cur.body) {
    return 0;
  }
  if (slot->are == CTUI_WM_SCRIPTS_RUN && p->scripted) {
    /* stopped, the page in reader mode */
    ctui_wm_scripts_close(slot->s);
    slot->s = NULL;
    slot->are = CTUI_WM_SCRIPTS_PAUSED;
    p->scripted = 0;
    ctui_wm_page_set_reader(p, 1);
    slot->body = p->cur.body;
    return 1;
  }
  if (slot->are == CTUI_WM_SCRIPTS_PAUSED) {
    /* reader mode off: let run again (decide()'s parse shows it whole) */
    slot->are = CTUI_WM_SCRIPTS_ALLOWED;
    p->reader = 0;
    return 1;
  }
  return 0;
}

void ctui_wm_scripts_slot_tick(CTUI_WM_SCRIPTS_SLOT *slot, CTUI_WM_PAGE *p,
                               long long now_ms, int *fired) {
  if (slot->are != CTUI_WM_SCRIPTS_RUN || !slot->s) {
    return;
  }
  if (slot->body != p->cur.body) {
    /* another document: not this one's scripts */
    ctui_wm_scripts_slot_drop(slot);
    return;
  }
  if (ctui_wm_scripts_stale(slot->s)) {
    /* parsed again (a sheet that came only restyles a scripted page:
     * something else did): it starts over on the new tree -- its scripts
     * run in there, so nothing more now (slot may be gone) */
    ctui_wm_scripts_close(slot->s);
    slot->s = NULL;
    ctui_wm_page_msg(p, CTUI_WM_PAGE_WARN,
                     "scripts: the page was parsed again, its scripts run "
                     "again on it");
    slot_start(slot, p);
    return;
  }
  /* a timer's code can open a dialog, and while it waits the slot's owner
   * may go (another page shown): neither touched after the call */
  *fired += ctui_wm_scripts_tick(slot->s, now_ms);
}

void ctui_wm_scripts_slot_resized(CTUI_WM_SCRIPTS_SLOT *slot) {
  if (ctui_wm_scripts_slot_running(slot)) {
    ctui_wm_scripts_resized(slot->s);
  }
}

int ctui_wm_scripts_slot_running(const CTUI_WM_SCRIPTS_SLOT *slot) {
  return slot->are == CTUI_WM_SCRIPTS_RUN && slot->s;
}

int ctui_wm_scripts_slot_can_back(const CTUI_WM_SCRIPTS_SLOT *slot) {
  return ctui_wm_scripts_slot_running(slot) &&
         ctui_wm_scripts_history(slot->s) > 0;
}

int ctui_wm_scripts_slot_back(CTUI_WM_SCRIPTS_SLOT *slot) {
  return ctui_wm_scripts_slot_can_back(slot) && ctui_wm_scripts_back(slot->s);
}

int ctui_wm_scripts_slot_done(CTUI_WM_SCRIPTS_SLOT *slot, int *ran,
                              int *refused) {
  if (slot->told || !ctui_wm_scripts_slot_running(slot) ||
      ctui_wm_scripts_loading(slot->s)) {
    return 0;
  }
  slot->told = 1;
  ctui_wm_scripts_counts(slot->s, ran, refused);
  return 1;
}

long ctui_wm_scripts_slot_next_ms(const CTUI_WM_SCRIPTS_SLOT *slot,
                                  long long now_ms) {
  return slot->are == CTUI_WM_SCRIPTS_RUN && slot->s
             ? ctui_wm_scripts_next_ms(slot->s, now_ms)
             : -1;
}
