/* Filter lists (filter.h): uBlock Origin's / Adblock Plus's network
 * rules, a subset, held as patterns and matched one by one (a list of
 * the user's is tens of rules: no index wanted yet). */
#define _POSIX_C_SOURCE 200809L

#include "web/filter.h"

#include "web/cookies.h"

#include <ctype.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>

const char CTUI_WM_FILTER_DEFAULT[] =
    "! ctui-web's built-in filters: analytics and beacons a site runs as\n"
    "! its own (another site's scripts and requests are refused anyway)\n"
    "! hosts named for it, on any site\n"
    "||analytics.$script,xhr,ping,image\n"
    "||plausible.$script,xhr,ping\n"
    "||matomo.$script,xhr,ping,image\n"
    "||piwik.$script,xhr,ping,image\n"
    "||umami.$script,xhr,ping\n"
    "! the services' own hosts (third parties: for privacy-v1's pictures)\n"
    "||plausible.io^\n"
    "||google-analytics.com^\n"
    "||googletagmanager.com^\n"
    "||analytics.google.com^\n"
    "||doubleclick.net^\n"
    "||cloudflareinsights.com^\n"
    "||usefathom.com^\n"
    "||simpleanalyticscdn.com^\n"
    "||gc.zgo.at^\n"
    "||stats.wp.com^\n"
    "||clarity.ms^\n"
    "||hotjar.com^\n"
    "||segment.io^\n"
    "||mixpanel.com^\n"
    "||nr-data.net^\n"
    "! their scripts and endpoints on a site's own paths\n"
    "/js/plausible.$script\n"
    "/api/event^$xhr,ping\n"
    "/matomo.js$script\n"
    "/matomo.php\n"
    "/piwik.js$script\n"
    "/piwik.php\n"
    "/umami.js$script\n"
    "/gtag/js$script\n"
    "/gtm.js$script\n"
    "/analytics.js$script\n"
    "/cdn-cgi/rum$xhr,ping\n"
    "/beacon.min.js$script\n";

typedef struct {
  char *pat;  /* * and ^ as they are; lower case unless case */
  char *text; /* the rule as written */
  int source; /* in f->sources */
  unsigned host : 1, start : 1, end : 1, exception : 1, matchcase : 1;
  int types;
  int party; /* 0 any, 1 first, 2 third */
  /* domain=: its names, NUL after each, an empty one at the end; ~ kept
   * before an excluded one; NULL none */
  char *domains;
} RULE;

struct CTUI_WM_FILTER {
  RULE *rules;
  int n, cap;
  char **sources;
  int nsources;
};

CTUI_WM_FILTER *ctui_wm_filter_new(void) {
  return calloc(1, sizeof(CTUI_WM_FILTER));
}

static void rule_free(RULE *r) {
  free(r->pat);
  free(r->text);
  free(r->domains);
}

void ctui_wm_filter_free(CTUI_WM_FILTER *f) {
  if (!f) {
    return;
  }
  for (int i = 0; i < f->n; i++) {
    rule_free(&f->rules[i]);
  }
  for (int i = 0; i < f->nsources; i++) {
    free(f->sources[i]);
  }
  free(f->rules);
  free(f->sources);
  free(f);
}

int ctui_wm_filter_count(const CTUI_WM_FILTER *f) { return f ? f->n : 0; }

static const struct {
  const char *word;
  int type;
} TYPES[] = {
    {"script", CTUI_WM_FILTER_SCRIPT},
    {"xhr", CTUI_WM_FILTER_XHR},
    {"xmlhttprequest", CTUI_WM_FILTER_XHR},
    {"image", CTUI_WM_FILTER_IMAGE},
    {"stylesheet", CTUI_WM_FILTER_STYLESHEET},
    {"css", CTUI_WM_FILTER_STYLESHEET},
    {"subdocument", CTUI_WM_FILTER_SUBDOCUMENT},
    {"frame", CTUI_WM_FILTER_SUBDOCUMENT},
    {"ping", CTUI_WM_FILTER_PING},
    {"beacon", CTUI_WM_FILTER_PING},
    {"other", CTUI_WM_FILTER_OTHER},
};

int ctui_wm_filter_type(const char *word) {
  for (size_t i = 0; i < sizeof TYPES / sizeof *TYPES; i++) {
    if (!strcasecmp(word, TYPES[i].word)) {
      return TYPES[i].type;
    }
  }
  return 0;
}

/* a host's characters (a plain host line's) */
static int host_char(char c) {
  return isalnum((unsigned char)c) || c == '.' || c == '-' || c == '_';
}

/* the options s (n bytes, after the $) into r: 0, or -1 (one not known) */
static int options(RULE *r, const char *s, size_t n) {
  int plus = 0, minus = 0;
  for (size_t i = 0; i < n;) {
    size_t k = i;
    while (k < n && s[k] != ',') {
      k++;
    }
    char opt[512];
    size_t len = k - i;
    if (len == 0 || len >= sizeof opt) {
      return -1;
    }
    memcpy(opt, s + i, len);
    opt[len] = '\0';
    i = k + 1;
    int neg = opt[0] == '~';
    const char *o = opt + neg;
    int t = ctui_wm_filter_type(o);
    if (t) {
      *(neg ? &minus : &plus) |= t;
    } else if (!strcasecmp(o, "third-party") || !strcasecmp(o, "3p")) {
      r->party = neg ? 1 : 2;
    } else if (!strcasecmp(o, "first-party") || !strcasecmp(o, "1p")) {
      r->party = neg ? 2 : 1;
    } else if (!neg && !strcasecmp(o, "match-case")) {
      r->matchcase = 1;
    } else if (!neg && !strcasecmp(o, "important")) {
      /* taken as a plain one */
    } else if (!neg &&
               (!strncasecmp(o, "domain=", 7) || !strncasecmp(o, "from=", 5))) {
      const char *v = strchr(o, '=') + 1;
      size_t vn = strlen(v);
      if (!vn || r->domains) {
        return -1;
      }
      r->domains = malloc(vn + 2);
      if (!r->domains) {
        return -1;
      }
      for (size_t j = 0; j < vn; j++) {
        r->domains[j] = v[j] == '|' ? '\0' : (char)tolower((unsigned char)v[j]);
      }
      r->domains[vn] = r->domains[vn + 1] = '\0';
    } else {
      return -1;
    }
  }
  r->types = (plus ? plus : CTUI_WM_FILTER_ALL) & ~minus;
  return r->types ? 0 : -1;
}

typedef enum { TAKEN, COMMENT, COSMETIC, SKIPPED } KIND;

/* one line (n bytes, trimmed) as a rule into r */
static KIND parse(const char *s, size_t n, RULE *r) {
  memset(r, 0, sizeof *r);
  if (n == 0 || s[0] == '!' || s[0] == '[') {
    return COMMENT;
  }
  /* a hosts file's line: "0.0.0.0 host" (its own comments: #) */
  if (s[0] == '#' && (n < 2 || s[1] != '#')) {
    return COMMENT;
  }
  for (size_t i = 0; i + 1 < n; i++) {
    if (s[i] == '#' &&
        (s[i + 1] == '#' ||
         (i + 2 < n && strchr("@?$%", s[i + 1]) && s[i + 2] == '#'))) {
      return COSMETIC;
    }
  }
  const char *p = s;
  size_t pn = n;
  char hostbuf[512];
  if ((n > 8 && !strncmp(s, "0.0.0.0 ", 8)) ||
      (n > 10 && !strncmp(s, "127.0.0.1 ", 10))) {
    const char *h = memchr(s, ' ', n);
    while (h < s + n && (*h == ' ' || *h == '\t')) {
      h++;
    }
    size_t hn = (size_t)(s + n - h);
    while (hn && (h[hn - 1] == ' ' || h[hn - 1] == '\t')) {
      hn--;
    }
    for (size_t i = 0; i < hn; i++) {
      if (!host_char(h[i])) {
        return SKIPPED;
      }
    }
    if (!hn || !memchr(h, '.', hn) || hn + 3 >= sizeof hostbuf) {
      return COMMENT; /* "0.0.0.0 localhost" and the like */
    }
    snprintf(hostbuf, sizeof hostbuf, "||%.*s^", (int)hn, h);
    p = hostbuf;
    pn = strlen(hostbuf);
  }
  if (pn >= 2 && p[0] == '@' && p[1] == '@') {
    r->exception = 1;
    p += 2;
    pn -= 2;
  }
  /* the options: after the last $ (not a regex's) */
  const char *dollar = NULL;
  for (size_t i = pn; i-- > 0;) {
    if (p[i] == '$') {
      dollar = p + i;
      break;
    }
  }
  r->types = CTUI_WM_FILTER_ALL;
  if (dollar) {
    if (options(r, dollar + 1, (size_t)(p + pn - dollar - 1)) != 0) {
      rule_free(r);
      return SKIPPED;
    }
    pn = (size_t)(dollar - p);
  }
  if (pn >= 2 && p[0] == '/' && p[pn - 1] == '/') {
    rule_free(r); /* a regex */
    return SKIPPED;
  }
  /* a plain host: the host and those under it */
  int plain = pn > 0 && memchr(p, '.', pn) != NULL;
  for (size_t i = 0; plain && i < pn; i++) {
    plain = host_char(p[i]);
  }
  if (pn >= 2 && p[0] == '|' && p[1] == '|') {
    r->host = 1;
    p += 2;
    pn -= 2;
  } else if (pn >= 1 && p[0] == '|') {
    r->start = 1;
    p++;
    pn--;
  } else if (plain) {
    r->host = 1;
  }
  if (pn >= 1 && p[pn - 1] == '|') {
    r->end = 1;
    pn--;
  }
  if (pn == 0 && !r->domains) {
    rule_free(r); /* everything: not a rule anyone means */
    return SKIPPED;
  }
  r->pat = malloc(pn + 2);
  r->text = strndup(s, n);
  if (!r->pat || !r->text) {
    rule_free(r);
    return SKIPPED;
  }
  for (size_t i = 0; i < pn; i++) {
    r->pat[i] = r->matchcase ? p[i] : (char)tolower((unsigned char)p[i]);
  }
  r->pat[pn] = '\0';
  /* example.org: up to its end ("example.org.evil" isn't it) */
  if (plain && r->host && pn && r->pat[pn - 1] != '^') {
    r->pat[pn] = '^';
    r->pat[pn + 1] = '\0';
  }
  return TAKEN;
}

int ctui_wm_filter_add(CTUI_WM_FILTER *f, const char *text, size_t n,
                       const char *source, CTUI_WM_FILTER_COUNTS *c) {
  CTUI_WM_FILTER_COUNTS k = {0};
  char **sv = realloc(f->sources, sizeof *sv * (size_t)(f->nsources + 1));
  if (!sv) {
    return -1;
  }
  f->sources = sv;
  if (!(sv[f->nsources] = strdup(source ? source : "?"))) {
    return -1;
  }
  int src = f->nsources++;
  for (size_t i = 0; i < n;) {
    size_t e = i;
    while (e < n && text[e] != '\n' && text[e] != '\r') {
      e++;
    }
    size_t a = i, b = e;
    while (a < b && isspace((unsigned char)text[a])) {
      a++;
    }
    while (b > a && isspace((unsigned char)text[b - 1])) {
      b--;
    }
    i = e + 1;
    RULE r;
    KIND kind = parse(text + a, b - a, &r);
    if (kind == COSMETIC) {
      k.cosmetic++;
    } else if (kind == SKIPPED) {
      k.skipped++;
    } else if (kind == TAKEN) {
      if (f->n == f->cap) {
        int cap = f->cap ? f->cap * 2 : 32;
        RULE *x = realloc(f->rules, sizeof *x * (size_t)cap);
        if (!x) {
          rule_free(&r);
          if (c) {
            *c = k;
          }
          return -1;
        }
        f->rules = x;
        f->cap = cap;
      }
      r.source = src;
      f->rules[f->n++] = r;
      k.rules++;
    }
  }
  if (c) {
    *c = k;
  }
  return 0;
}

/* --- matching --- */

/* a separator (^): not a letter, a digit, _ - . % */
static int sep(char c) {
  return !(isalnum((unsigned char)c) || c == '_' || c == '-' || c == '.' ||
           c == '%');
}

/* p (with * and ^) matches all of s; lead: or anywhere from its start
 * on (as if p began with *), tail: or only its start (as if p ended in
 * *). One star remembered: O(|p| |s|) at worst */
static int glob(const char *p, const char *s, int lead, int tail) {
  const char *sp = lead ? p : NULL, *ss = s;
  while (*s) {
    if (!*p && tail) {
      return 1;
    }
    if (*p == '*') {
      sp = ++p;
      ss = s;
      continue;
    }
    if (*p && (*p == '^' ? sep(*s) : *p == *s)) {
      p++;
      s++;
      continue;
    }
    if (sp) {
      p = sp;
      s = ++ss;
      continue;
    }
    return 0;
  }
  while (*p == '*' || *p == '^') {
    p++; /* ^ at the end matches the end */
  }
  return !*p;
}

/* the host of url: its start and its length (0: none) */
static size_t host_of(const char *url, const char **h) {
  const char *s = strstr(url, "://");
  if (!s) {
    *h = url;
    return 0;
  }
  s += 3;
  size_t n = strcspn(s, "/?#");
  const char *at = memchr(s, '@', n);
  if (at) {
    n -= (size_t)(at + 1 - s);
    s = at + 1;
  }
  size_t port = 0;
  while (port < n && s[port] != ':') {
    port++;
  }
  *h = s;
  return port;
}

static int pattern(const RULE *r, const char *u) {
  if (r->host) {
    const char *h;
    size_t hn = host_of(u, &h);
    for (size_t i = 0; i < hn; i++) {
      if ((i == 0 || h[i - 1] == '.') && glob(r->pat, h + i, 0, !r->end)) {
        return 1;
      }
    }
    return 0;
  }
  return glob(r->pat, u, !r->start, !r->end);
}

/* page's host (lower case) is d or under it */
static int under(const char *host, size_t hn, const char *d) {
  size_t dn = strlen(d);
  return dn && hn >= dn && !strncmp(host + hn - dn, d, dn) &&
         (hn == dn || host[hn - dn - 1] == '.');
}

static int domains(const RULE *r, const char *page) {
  if (!r->domains) {
    return 1;
  }
  char host[256];
  const char *h;
  size_t hn = page ? host_of(page, &h) : 0;
  if (hn >= sizeof host) {
    hn = 0;
  }
  for (size_t i = 0; i < hn; i++) {
    host[i] = (char)tolower((unsigned char)h[i]);
  }
  host[hn] = '\0';
  int any_in = 0, in = 0;
  for (const char *d = r->domains; *d; d += strlen(d) + 1) {
    if (*d == '~') {
      if (under(host, hn, d + 1)) {
        return 0;
      }
    } else {
      any_in = 1;
      in |= under(host, hn, d);
    }
  }
  return !any_in || in;
}

static int applies(const RULE *r, const char *lower, const char *url, int third,
                   const char *page, int type) {
  return (r->types & type) && (r->party == 0 || (r->party == 2) == third) &&
         pattern(r, r->matchcase ? url : lower) && domains(r, page);
}

int ctui_wm_filter_match(const CTUI_WM_FILTER *f, const char *url,
                         const char *page, int type, char *why, size_t cap) {
  if (!f || !f->n || !url) {
    return 0;
  }
  size_t n = strlen(url);
  char stack[2048];
  char *lower = n < sizeof stack ? stack : malloc(n + 1);
  if (!lower) {
    return 0;
  }
  memcpy(lower, url, n + 1);
  for (size_t i = 0; i < n; i++) {
    lower[i] = (char)tolower((unsigned char)lower[i]);
  }
  char a[128], b[128];
  int third = page && *page &&
              ctui_wm_cookies_url_site(page, a, sizeof a) == 0 &&
              (ctui_wm_cookies_url_site(url, b, sizeof b) != 0 || strcmp(a, b));
  const RULE *hit = NULL;
  for (int i = 0; i < f->n && !hit; i++) {
    const RULE *r = &f->rules[i];
    if (!r->exception && applies(r, lower, url, third, page, type)) {
      hit = r;
    }
  }
  for (int i = 0; hit && i < f->n; i++) {
    const RULE *r = &f->rules[i];
    if (r->exception && applies(r, lower, url, third, page, type)) {
      hit = NULL;
    }
  }
  if (lower != stack) {
    free(lower);
  }
  if (hit && why && cap) {
    snprintf(why, cap, "%s (%s)", hit->text, f->sources[hit->source]);
  }
  return hit != NULL;
}

/* --- the app's --- */

static struct {
  CTUI_WM_FILTER *f;
  int def; /* the built-in list on */
  CTUI_WM_FILTER_COUNTS cdef, cuser;
} g_app;

/* path's bytes (malloc'd, NUL-terminated), NULL: none */
static char *slurp(const char *path, size_t *n) {
  FILE *fp = path ? fopen(path, "rb") : NULL;
  if (!fp) {
    return NULL;
  }
  char *buf = NULL;
  size_t len = 0, cap = 0;
  for (;;) {
    if (len + 4096 + 1 > cap) {
      cap = cap ? cap * 2 : 8192;
      char *x = cap <= (64u << 20) ? realloc(buf, cap) : NULL;
      if (!x) {
        free(buf);
        fclose(fp);
        return NULL;
      }
      buf = x;
    }
    size_t want = cap - len - 1, got = fread(buf + len, 1, want, fp);
    len += got;
    if (got < want) {
      break; /* its end (or an error: what came is kept) */
    }
  }
  fclose(fp);
  buf[len] = '\0';
  *n = len;
  return buf;
}

/* a "! default: off" line (the user's word on the built-in list) */
static int default_line(const char *s, size_t n) {
  static const char W[] = "! default:";
  if (n < sizeof W - 1 || strncasecmp(s, W, sizeof W - 1)) {
    return 0;
  }
  s += sizeof W - 1;
  n -= sizeof W - 1;
  while (n && isspace((unsigned char)*s)) {
    s++;
    n--;
  }
  return n >= 3 && !strncasecmp(s, "off", 3)  ? -1
         : n >= 2 && !strncasecmp(s, "on", 2) ? 1
                                              : 0;
}

/* the built-in list's word in text: 1 on, 0 off */
static int default_on(const char *text, size_t n) {
  int on = 1;
  for (size_t i = 0; i < n;) {
    size_t e = i;
    while (e < n && text[e] != '\n') {
      e++;
    }
    int d = default_line(text + i, e - i);
    on = d < 0 ? 0 : d > 0 ? 1 : on;
    i = e + 1;
  }
  return on;
}

int ctui_wm_filter_open(const char *path) {
  ctui_wm_filter_close();
  g_app.f = ctui_wm_filter_new();
  if (!g_app.f) {
    return -1;
  }
  size_t n = 0;
  char *text = slurp(path, &n);
  g_app.def = text ? default_on(text, n) : 1;
  int rc = 0;
  if (g_app.def) {
    rc |= ctui_wm_filter_add(g_app.f, CTUI_WM_FILTER_DEFAULT,
                             sizeof CTUI_WM_FILTER_DEFAULT - 1, "default",
                             &g_app.cdef);
  }
  if (text) {
    rc |= ctui_wm_filter_add(g_app.f, text, n, "filters", &g_app.cuser);
  }
  free(text);
  return rc;
}

void ctui_wm_filter_close(void) {
  ctui_wm_filter_free(g_app.f);
  memset(&g_app, 0, sizeof g_app);
}

const CTUI_WM_FILTER *ctui_wm_filter_app(void) { return g_app.f; }

int ctui_wm_filter_app_default(void) { return g_app.f && g_app.def; }

void ctui_wm_filter_app_counts(CTUI_WM_FILTER_COUNTS *def,
                               CTUI_WM_FILTER_COUNTS *user) {
  *def = g_app.cdef;
  *user = g_app.cuser;
}

/* path's folders made (its state folder and ctui-web's) */
static void folders(const char *path) {
  char d[4096];
  snprintf(d, sizeof d, "%s", path);
  for (char *s = d + 1; *s; s++) {
    if (*s == '/') {
      *s = '\0';
      if (mkdir(d, 0700) != 0 && errno != EEXIST) {
        return;
      }
      *s = '/';
    }
  }
}

int ctui_wm_filter_set_default(const char *path, int on) {
  static const char HEAD[] =
      "! ctui-web's filters: yours, beside the built-in list (`ctui-web\n"
      "! filters` shows it). uBlock Origin's network rules, a subset:\n"
      "!   ||host.example^     a host and those under it\n"
      "!   /path/part$script   anywhere in an address; $script, xhr, image,\n"
      "!                       ping, 1p / 3p, domain=a.example|~b.example\n"
      "!   @@||host.example^   an exception: never blocked\n";
  size_t n = 0;
  char *old = slurp(path, &n);
  char tmp[4096];
  if (snprintf(tmp, sizeof tmp, "%s.tmp", path) >= (int)sizeof tmp) {
    free(old);
    return -1;
  }
  folders(path);
  FILE *fp = fopen(tmp, "w");
  if (!fp) {
    free(old);
    return -1;
  }
  if (!old) {
    fputs(HEAD, fp);
  }
  if (!on) {
    fputs("! default: off\n", fp);
  }
  for (size_t i = 0; old && i < n;) {
    size_t e = i;
    while (e < n && old[e] != '\n') {
      e++;
    }
    if (!default_line(old + i, e - i)) {
      fwrite(old + i, 1, e - i, fp);
      fputc('\n', fp);
    }
    i = e + 1;
  }
  free(old);
  int bad = ferror(fp);
  bad |= fclose(fp) != 0;
  if (bad || rename(tmp, path) != 0) {
    remove(tmp);
    return -1;
  }
  return 0;
}
