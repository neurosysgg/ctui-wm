/* mkstemp, fchmod, strdup, strncasecmp are POSIX, not C11 */
#define _POSIX_C_SOURCE 200809L

#include "web/cookies.h"

#include "ctui.h"

#include <ctype.h>
#include <errno.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

/* how many a site may hold and the jar altogether (the oldest go), and
 * the most a cookie's name and value may be together (RFC 6265 6.1's
 * least a browser takes) */
#define SITE_MAX 60
#define JAR_MAX 3000
#define COOKIE_MAX 4096
#define HOST_MAX 256
#define PATH_MAX_ 4096

typedef struct {
  char *name, *value;
  char *domain; /* lower case, no leading dot */
  char *path;
  char site[HOST_MAX];
  long long expires; /* Unix seconds; 0 = when the jar goes */
  long long created; /* the jar's counter: the older first, as RFC says */
  int host_only, secure;
  int http_only; /* not a page's scripts' (document.cookie) */
} COOKIE;

typedef struct {
  char site[HOST_MAX];
  int policy;
  int wanted;
} SITE;

struct CTUI_WM_COOKIES {
  pthread_mutex_t mu;
  COOKIE *v;
  int n, cap;
  SITE *s;
  int ns, caps;
  char *sites_path, *jar_path;
  int dirty; /* a kept site's cookies changed since the last save */
  long long seq;
};

int ctui_wm_cookies_path(const char *name, char *out, size_t cap) {
  const char *xdg = getenv("XDG_STATE_HOME"), *home = getenv("HOME");
  int n = xdg && xdg[0] == '/' ? snprintf(out, cap, "%s/ctui-web/%s", xdg, name)
          : home && home[0]
              ? snprintf(out, cap, "%s/.local/state/ctui-web/%s", home, name)
              : -1;
  return n > 0 && (size_t)n < cap ? 0 : -1;
}

/* --- sites --- */

/* the hosting suffixes that give each user a name of their own: a site
 * is a label under them */
static const char *const HOSTED[] = {
    "github.io",     "gitlab.io",       "pages.dev",         "netlify.app",
    "vercel.app",    "herokuapp.com",   "blogspot.com",      "workers.dev",
    "codeberg.page", "srht.site",       "neocities.org",     "appspot.com",
    "web.app",       "firebaseapp.com", "glitch.me",         "surge.sh",
    "fly.dev",       "onrender.com",    "azurewebsites.net", "cloudfront.net",
    "readthedocs.io"};

/* a country's second levels: a site is a label under them ("co.uk") */
static const char *const SECOND[] = {
    "co",  "com", "net", "org", "gov",  "edu",  "ac",  "ltd",
    "plc", "sch", "nhs", "mil", "gob",  "gouv", "nic", "or",
    "ne",  "go",  "gv",  "nom", "info", "biz",  "int", "police"};

static int is_ip(const char *h) {
  if (strchr(h, ':') || h[0] == '[') {
    return 1;
  }
  for (const char *c = h; *c; c++) {
    if (!isdigit((unsigned char)*c) && *c != '.') {
      return 0;
    }
  }
  return 1;
}

/* where h's last k labels start (h itself when it has no more) */
static const char *labels(const char *h, int k) {
  const char *p = h + strlen(h);
  while (p > h) {
    p--;
    if (*p == '.' && --k == 0) {
      return p + 1;
    }
  }
  return h;
}

static int has_suffix(const char *h, const char *s) {
  size_t hl = strlen(h), sl = strlen(s);
  return hl > sl && h[hl - sl - 1] == '.' && !strcmp(h + hl - sl, s);
}

int ctui_wm_cookies_site(const char *host, char *out, size_t cap) {
  char h[HOST_MAX];
  size_t n = strlen(host);
  while (n && host[n - 1] == '.') {
    n--;
  }
  if (n == 0 || n >= sizeof h) {
    return -1;
  }
  for (size_t i = 0; i < n; i++) {
    h[i] = (char)tolower((unsigned char)host[i]);
  }
  h[n] = '\0';
  const char *s = h;
  if (!is_ip(h)) {
    int k = 2;
    const char *tld = labels(h, 1), *sld = labels(h, 2);
    if (strlen(tld) == 2 && sld != h) {
      size_t sl = (size_t)(tld - 1 - sld);
      for (size_t i = 0; i < sizeof SECOND / sizeof *SECOND; i++) {
        if (strlen(SECOND[i]) == sl && !strncmp(sld, SECOND[i], sl)) {
          k = 3;
        }
      }
    }
    for (size_t i = 0; i < sizeof HOSTED / sizeof *HOSTED; i++) {
      if (has_suffix(h, HOSTED[i]) || !strcmp(h, HOSTED[i])) {
        k = 2;
        for (const char *c = HOSTED[i]; *c; c++) {
          k += *c == '.';
        }
      }
    }
    s = labels(h, k);
  }
  int w = snprintf(out, cap, "%s", s);
  return w >= 0 && (size_t)w < cap ? 0 : -1;
}

/* url's parts: https or not, host (lower case, no port, no userinfo),
 * path (no query or fragment; "/" when there's none): 0, or -1 */
static int split(const char *url, int *https, char *host, size_t hcap,
                 char *path, size_t pcap) {
  const char *p = strstr(url, "://");
  if (!p) {
    return -1;
  }
  size_t sl = (size_t)(p - url);
  if (sl == 5 && !strncasecmp(url, "https", 5)) {
    *https = 1;
  } else if (sl == 4 && !strncasecmp(url, "http", 4)) {
    *https = 0;
  } else {
    return -1;
  }
  p += 3;
  size_t n = strcspn(p, "/?#");
  const char *a = p, *e = p + n;
  for (const char *c = e; c > a; c--) {
    if (c[-1] == '@') {
      a = c;
      break;
    }
  }
  if (*a == '[') {
    const char *rb = memchr(a, ']', (size_t)(e - a));
    if (!rb) {
      return -1;
    }
    e = rb + 1;
  } else {
    const char *colon = memchr(a, ':', (size_t)(e - a));
    e = colon ? colon : e;
  }
  size_t hl = (size_t)(e - a);
  while (hl && a[hl - 1] == '.') {
    hl--;
  }
  if (hl == 0 || hl >= hcap) {
    return -1;
  }
  for (size_t i = 0; i < hl; i++) {
    host[i] = (char)tolower((unsigned char)a[i]);
  }
  host[hl] = '\0';
  const char *q = p + n;
  size_t pl = *q == '/' ? strcspn(q, "?#") : 0;
  if (pl == 0) {
    q = "/";
    pl = 1;
  }
  if (pl >= pcap) {
    return -1;
  }
  memcpy(path, q, pl);
  path[pl] = '\0';
  return 0;
}

int ctui_wm_cookies_url_site(const char *url, char *out, size_t cap) {
  char host[HOST_MAX], path[PATH_MAX_];
  int https;
  return split(url, &https, host, sizeof host, path, sizeof path) == 0
             ? ctui_wm_cookies_site(host, out, cap)
             : -1;
}

static SITE *site_get(CTUI_WM_COOKIES *c, const char *site, int add) {
  for (int i = 0; i < c->ns; i++) {
    if (!strcmp(c->s[i].site, site)) {
      return &c->s[i];
    }
  }
  if (!add || strlen(site) >= HOST_MAX) {
    return NULL;
  }
  if (c->ns == c->caps) {
    int cap = c->caps ? c->caps * 2 : 16;
    SITE *s = realloc(c->s, (size_t)cap * sizeof *s);
    if (!s) {
      return NULL;
    }
    c->s = s;
    c->caps = cap;
  }
  SITE *s = &c->s[c->ns++];
  memset(s, 0, sizeof *s);
  snprintf(s->site, sizeof s->site, "%s", site);
  return s;
}

static int policy_of(CTUI_WM_COOKIES *c, const char *site) {
  SITE *s = site_get(c, site, 0);
  return s ? s->policy : CTUI_WM_COOKIES_ASK;
}

/* --- files --- */

/* path's folder and its parents made (0700) */
static int mkdirs(const char *path) {
  char p[4096];
  snprintf(p, sizeof p, "%s", path);
  char *slash = strrchr(p, '/');
  if (!slash || slash == p) {
    return 0;
  }
  *slash = '\0';
  for (char *c = p + 1;; c++) {
    if (*c == '/' || *c == '\0') {
      char k = *c;
      *c = '\0';
      if (mkdir(p, 0700) != 0 && errno != EEXIST) {
        return -1;
      }
      if (!k) {
        return 0;
      }
      *c = k;
    }
  }
}

/* path opened to be written in place of itself (0600): the stream, its
 * temporary name in tmp; NULL */
static FILE *begin(const char *path, char *tmp, size_t cap) {
  snprintf(tmp, cap, "%s.XXXXXX", path);
  int fd = mkdirs(path) == 0 ? mkstemp(tmp) : -1;
  if (fd < 0) {
    return NULL;
  }
  FILE *f = fdopen(fd, "w");
  if (!f) {
    close(fd);
    unlink(tmp);
  }
  return f;
}

static int finish(FILE *f, int ok, const char *tmp, const char *path) {
  if (fclose(f) != 0 || !ok || rename(tmp, path) != 0) {
    unlink(tmp);
    return -1;
  }
  return 0;
}

static const char *NAMES[] = {"ask", "allow", "keep", "never"};

static void read_sites(CTUI_WM_COOKIES *c) {
  FILE *f = c->sites_path ? fopen(c->sites_path, "r") : NULL;
  if (!f) {
    return;
  }
  char line[512];
  while (fgets(line, sizeof line, f)) {
    char word[16], site[HOST_MAX], norm[HOST_MAX];
    if (line[0] == '#' || sscanf(line, "%15s %255s", word, site) != 2 ||
        ctui_wm_cookies_site(site, norm, sizeof norm) != 0) {
      continue;
    }
    for (int p = CTUI_WM_COOKIES_ALLOW; p <= CTUI_WM_COOKIES_NEVER; p++) {
      SITE *s;
      if (!strcasecmp(word, NAMES[p]) && (s = site_get(c, norm, 1))) {
        s->policy = p;
      }
    }
  }
  fclose(f);
}

static int write_sites(CTUI_WM_COOKIES *c) {
  if (!c->sites_path) {
    return 0;
  }
  char tmp[4096 + 16];
  FILE *f = begin(c->sites_path, tmp, sizeof tmp);
  if (!f) {
    return -1;
  }
  int ok =
      fputs("# ctui-web's cookie decisions: \"keep SITE\" (kept signed in: "
            "on disk),\n# \"allow SITE\" (in memory, till ctui-web "
            "closes), \"never SITE\".\n",
            f) >= 0;
  for (int i = 0; ok && i < c->ns; i++) {
    if (c->s[i].policy != CTUI_WM_COOKIES_ASK) {
      ok = fprintf(f, "%s %s\n", NAMES[c->s[i].policy], c->s[i].site) > 0;
    }
  }
  return finish(f, ok, tmp, c->sites_path);
}

/* --- the jar --- */

static void cookie_free(COOKIE *k) {
  free(k->name);
  free(k->value);
  free(k->domain);
  free(k->path);
}

static void drop(CTUI_WM_COOKIES *c, int i) {
  if (policy_of(c, c->v[i].site) == CTUI_WM_COOKIES_KEEP) {
    c->dirty = 1;
  }
  cookie_free(&c->v[i]);
  memmove(&c->v[i], &c->v[i + 1], (size_t)(c->n - i - 1) * sizeof *c->v);
  c->n--;
}

static void drop_expired(CTUI_WM_COOKIES *c, long long now) {
  for (int i = c->n - 1; i >= 0; i--) {
    if (c->v[i].expires && c->v[i].expires <= now) {
      drop(c, i);
    }
  }
}

/* k stored (taken over), its namesake (name, domain, path) replaced; an
 * expired one only removes it. 1 if something changed, 0 (a secure one
 * kept from an http page), -1 no memory (k freed either way) */
static int store(CTUI_WM_COOKIES *c, COOKIE *k, int https, long long now,
                 int script) {
  int at = -1;
  for (int i = 0; i < c->n; i++) {
    if (!strcmp(c->v[i].name, k->name) && !strcmp(c->v[i].domain, k->domain) &&
        !strcmp(c->v[i].path, k->path)) {
      at = i;
      break;
    }
  }
  if (at >= 0 &&
      ((c->v[at].secure && !https) || (c->v[at].http_only && script))) {
    cookie_free(k);
    return 0;
  }
  int kept = policy_of(c, k->site) == CTUI_WM_COOKIES_KEEP;
  if (k->expires && k->expires <= now) {
    cookie_free(k);
    if (at < 0) {
      return 0;
    }
    drop(c, at);
    return 1;
  }
  c->dirty |= kept;
  if (at >= 0) {
    k->created = c->v[at].created;
    cookie_free(&c->v[at]);
    c->v[at] = *k;
    return 1;
  }
  /* full: the site's oldest go first, else the jar's */
  int mine = 0, oldest = -1;
  for (int i = 0; i < c->n; i++) {
    if (!strcmp(c->v[i].site, k->site)) {
      mine++;
      if (oldest < 0 || c->v[i].created < c->v[oldest].created) {
        oldest = i;
      }
    }
  }
  if (mine >= SITE_MAX) {
    drop(c, oldest);
  } else if (c->n >= JAR_MAX) {
    drop(c, 0);
  }
  if (c->n == c->cap) {
    int cap = c->cap ? c->cap * 2 : 32;
    COOKIE *v = realloc(c->v, (size_t)cap * sizeof *v);
    if (!v) {
      cookie_free(k);
      return -1;
    }
    c->v = v;
    c->cap = cap;
  }
  k->created = k->created ? k->created : ++c->seq;
  c->v[c->n++] = *k;
  return 1;
}

static int domain_match(const char *host, const char *domain) {
  return !strcmp(host, domain) || (has_suffix(host, domain) && !is_ip(host));
}

static int path_match(const char *req, const char *path) {
  size_t pl = strlen(path);
  return !strncmp(req, path, pl) &&
         (req[pl] == '\0' || path[pl - 1] == '/' || req[pl] == '/');
}

static void trim(const char **a, const char **e) {
  while (*a < *e && (**a == ' ' || **a == '\t')) {
    (*a)++;
  }
  while (*e > *a && ((*e)[-1] == ' ' || (*e)[-1] == '\t')) {
    (*e)--;
  }
}

/* a control character in [a, e) (RFC 6265bis: such a cookie is refused;
 * a line break would also break every request carrying it, a tab the
 * cookies.txt line it's kept in) */
static int controls(const char *a, const char *e) {
  for (; a < e; a++) {
    unsigned char ch = (unsigned char)*a;
    if (ch < 0x20 || ch == 0x7f) {
      return 1;
    }
  }
  return 0;
}

static char *dupn(const char *s, size_t n) {
  char *d = malloc(n + 1);
  if (d) {
    memcpy(d, s, n);
    d[n] = '\0';
  }
  return d;
}

/* --- dates (RFC 6265 5.1.1) --- */

static int delim(unsigned char ch) {
  return ch == 0x09 || (ch >= 0x20 && ch <= 0x2f) ||
         (ch >= 0x3b && ch <= 0x40) || (ch >= 0x5b && ch <= 0x60) ||
         (ch >= 0x7b && ch <= 0x7e);
}

/* the leading 1..max digits of t (n long), followed by anything: -1 if
 * there are none or more */
static int digits(const char *t, size_t n, int min, int max, int *v) {
  int k = 0, x = 0;
  while ((size_t)k < n && isdigit((unsigned char)t[k])) {
    x = x * 10 + (t[k] - '0');
    k++;
    if (k > max) {
      return -1;
    }
  }
  if (k < min) {
    return -1;
  }
  *v = x;
  return k;
}

static long long days_from_civil(long long y, int m, int d) {
  y -= m <= 2;
  long long era = (y >= 0 ? y : y - 399) / 400;
  long long yoe = y - era * 400;
  long long doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
  long long doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
  return era * 146097 + doe - 719468;
}

long long ctui_wm_cookies_date(const char *s) {
  static const char MON[] = "janfebmaraprmayjunjulaugsepoctnovdec";
  int hh = -1, mi = 0, ss = 0, day = -1, mon = -1, year = -1;
  for (const char *p = s; *p;) {
    while (*p && delim((unsigned char)*p)) {
      p++;
    }
    const char *t = p;
    while (*p && !delim((unsigned char)*p)) {
      p++;
    }
    size_t n = (size_t)(p - t);
    if (!n) {
      break;
    }
    int a, b, c, k;
    if (hh < 0 && (k = digits(t, n, 1, 2, &a)) > 0 && t[k] == ':') {
      int k2 = digits(t + k + 1, n - (size_t)k - 1, 1, 2, &b);
      if (k2 > 0 && t[k + 1 + k2] == ':' &&
          digits(t + k + k2 + 2, n - (size_t)(k + k2 + 2), 1, 2, &c) > 0) {
        hh = a;
        mi = b;
        ss = c;
        continue;
      }
    }
    if (day < 0 && digits(t, n, 1, 2, &a) > 0) {
      day = a;
      continue;
    }
    if (mon < 0 && n >= 3) {
      for (int m = 0; m < 12; m++) {
        if (!strncasecmp(t, MON + m * 3, 3)) {
          mon = m + 1;
        }
      }
      if (mon > 0) {
        continue;
      }
    }
    if (year < 0 && digits(t, n, 2, 4, &a) > 0) {
      year = a;
    }
  }
  if (year >= 70 && year <= 99) {
    year += 1900;
  } else if (year >= 0 && year <= 69) {
    year += 2000;
  }
  if (hh < 0 || day < 1 || day > 31 || mon < 0 || year < 1601 || hh > 23 ||
      mi > 59 || ss > 59) {
    return -1;
  }
  return days_from_civil(year, mon, day) * 86400 + hh * 3600 + mi * 60 + ss;
}

/* --- Set-Cookie --- */

/* one Set-Cookie value from url's (https, host, path), made for party:
 * 1 stored / removed, 0 refused, -1 no memory */
static int set_one(CTUI_WM_COOKIES *c, int https, const char *host,
                   const char *rpath, const char *value, size_t vlen,
                   long long now, int script) {
  const char *end = value + vlen;
  const char *semi = memchr(value, ';', vlen);
  const char *pe = semi ? semi : end;
  const char *eq = memchr(value, '=', (size_t)(pe - value));
  if (!eq) {
    return 0;
  }
  const char *na = value, *ne = eq, *va = eq + 1, *ve = pe;
  trim(&na, &ne);
  trim(&va, &ve);
  if (na == ne || (size_t)(ne - na) + (size_t)(ve - va) > COOKIE_MAX ||
      controls(na, ne) || controls(va, ve)) {
    return 0;
  }
  char domain[HOST_MAX] = "", path[PATH_MAX_] = "";
  long long expires = 0, max_age = 0;
  int have_age = 0, secure = 0, http_only = 0;
  for (const char *a = semi; a && a < end;) {
    a++;
    const char *ae = memchr(a, ';', (size_t)(end - a));
    ae = ae ? ae : end;
    const char *k = a, *ke = memchr(a, '=', (size_t)(ae - a));
    const char *v = ke ? ke + 1 : ae, *vend = ae;
    ke = ke ? ke : ae;
    trim(&k, &ke);
    trim(&v, &vend);
    size_t kl = (size_t)(ke - k), vl = (size_t)(vend - v);
    char val[PATH_MAX_];
    if (vl >= sizeof val) {
      a = ae;
      continue;
    }
    memcpy(val, v, vl);
    val[vl] = '\0';
    if (controls(val, val + vl)) {
      /* a path or domain with a line break would be a cookies.txt line
       * of its own */
      return 0;
    }
    if (kl == 7 && !strncasecmp(k, "expires", 7)) {
      long long t = ctui_wm_cookies_date(val);
      if (t >= 0) {
        /* 0 means a session cookie here: a date that far back is gone */
        expires = t > 0 ? t : 1;
      }
    } else if (kl == 7 && !strncasecmp(k, "max-age", 7)) {
      char *e;
      long long d = strtoll(val, &e, 10);
      if (vl && *e == '\0' &&
          (isdigit((unsigned char)val[0]) || val[0] == '-')) {
        have_age = 1;
        max_age = d <= 0 ? 1 : (d > 400LL * 86400 ? 400LL * 86400 : d) + now;
      }
    } else if (kl == 6 && !strncasecmp(k, "domain", 6)) {
      const char *d = val[0] == '.' ? val + 1 : val;
      size_t dl = strlen(d);
      if (dl >= sizeof domain) {
        return 0;
      }
      for (size_t i = 0; i <= dl; i++) {
        domain[i] = (char)tolower((unsigned char)d[i]);
      }
    } else if (kl == 4 && !strncasecmp(k, "path", 4)) {
      if (val[0] == '/') {
        memcpy(path, val, vl + 1);
      } else {
        path[0] = '\0';
      }
    } else if (kl == 6 && !strncasecmp(k, "secure", 6)) {
      secure = 1;
    } else if (kl == 8 && !strncasecmp(k, "httponly", 8)) {
      http_only = 1;
    }
    a = ae;
  }
  if (have_age) {
    expires = max_age;
  }
  if (expires > now + 400LL * 86400) {
    expires = now + 400LL * 86400; /* RFC 6265bis' longest */
  }
  int host_only = domain[0] == '\0';
  if (host_only) {
    snprintf(domain, sizeof domain, "%s", host);
  } else {
    char hs[HOST_MAX], ds[HOST_MAX];
    /* the host's own domain or above it, but not a suffix sites share */
    if (!domain_match(host, domain) ||
        ctui_wm_cookies_site(host, hs, sizeof hs) != 0 ||
        ctui_wm_cookies_site(domain, ds, sizeof ds) != 0 || strcmp(hs, ds) ||
        strlen(domain) < strlen(hs)) {
      return 0;
    }
  }
  if (!path[0]) {
    /* the default: the request path's folder */
    const char *slash = strrchr(rpath, '/');
    size_t pl = slash && slash != rpath ? (size_t)(slash - rpath) : 1;
    memcpy(path, rpath[0] == '/' ? rpath : "/", pl);
    path[pl] = '\0';
  }
  if ((secure && !https) || (http_only && script)) {
    /* a script can't make one it couldn't read (RFC 6265bis 5.7) */
    return 0;
  }
  if (!strncmp(na, "__Secure-", 9) && !secure) {
    return 0;
  }
  if (!strncmp(na, "__Host-", 7) &&
      (!secure || !host_only || strcmp(path, "/"))) {
    return 0;
  }
  COOKIE k = {.expires = expires,
              .host_only = host_only,
              .secure = secure,
              .http_only = http_only};
  if (ctui_wm_cookies_site(domain, k.site, sizeof k.site) != 0) {
    return 0;
  }
  k.name = dupn(na, (size_t)(ne - na));
  k.value = dupn(va, (size_t)(ve - va));
  k.domain = strdup(domain);
  k.path = strdup(path);
  if (!k.name || !k.value || !k.domain || !k.path) {
    cookie_free(&k);
    return -1;
  }
  return store(c, &k, https, now, script);
}

/* url, made for party, may have cookies: its parts, its site's policy
 * (ASK noted as wanted when note) -- 1, or 0 if it may not */
static int may(CTUI_WM_COOKIES *c, const char *url, const char *party, int note,
               int *https, char *host, char *path) {
  char site[HOST_MAX];
  if (split(url, https, host, HOST_MAX, path, PATH_MAX_) != 0 ||
      ctui_wm_cookies_site(host, site, sizeof site) != 0 ||
      (party && strcmp(site, party))) {
    return 0;
  }
  int p = policy_of(c, site);
  if (p == CTUI_WM_COOKIES_ASK && note) {
    SITE *s = site_get(c, site, 1);
    if (s) {
      s->wanted = 1;
    }
  }
  return p == CTUI_WM_COOKIES_ALLOW || p == CTUI_WM_COOKIES_KEEP;
}

int ctui_wm_cookies_set(CTUI_WM_COOKIES *c, const char *url, const char *party,
                        const char *value, long long now) {
  char host[HOST_MAX], path[PATH_MAX_];
  int https, r = 0;
  pthread_mutex_lock(&c->mu);
  if (may(c, url, party, 1, &https, host, path)) {
    r = set_one(c, https, host, path, value, strlen(value), now, 0) > 0;
  }
  pthread_mutex_unlock(&c->mu);
  return r;
}

int ctui_wm_cookies_take(CTUI_WM_COOKIES *c, const char *url, const char *party,
                         const char *h, size_t n, long long now) {
  char host[HOST_MAX], path[PATH_MAX_];
  int https, r = 0, any = 0;
  for (size_t i = 0; i + 11 <= n && !any; i++) {
    any =
        (i == 0 || h[i - 1] == '\n') && !strncasecmp(h + i, "set-cookie:", 11);
  }
  if (!any) {
    return 0;
  }
  pthread_mutex_lock(&c->mu);
  if (may(c, url, party, 1, &https, host, path)) {
    for (size_t i = 0; i < n;) {
      const char *nl = memchr(h + i, '\n', n - i);
      size_t ll = nl ? (size_t)(nl - (h + i)) : n - i;
      size_t vl = ll;
      vl -= vl && h[i + vl - 1] == '\r';
      if (vl > 11 && !strncasecmp(h + i, "set-cookie:", 11)) {
        r += set_one(c, https, host, path, h + i + 11, vl - 11, now, 0) > 0;
      }
      i += ll + 1;
    }
  }
  pthread_mutex_unlock(&c->mu);
  return r;
}

/* --- Cookie --- */

static int by_order(const void *a, const void *b) {
  const COOKIE *x = *(const COOKIE *const *)a, *y = *(const COOKIE *const *)b;
  size_t xl = strlen(x->path), yl = strlen(y->path);
  if (xl != yl) {
    return xl > yl ? -1 : 1;
  }
  return x->created < y->created ? -1 : x->created > y->created;
}

/* the Cookie header's value (header()), or what a page's scripts see
 * (script: the HttpOnly ones left out) */
static size_t header_of(CTUI_WM_COOKIES *c, const char *url, const char *party,
                        long long now, char *out, size_t cap, int script) {
  char host[HOST_MAX], path[PATH_MAX_];
  int https;
  size_t len = 0;
  if (cap) {
    out[0] = '\0';
  }
  pthread_mutex_lock(&c->mu);
  if (!cap || !may(c, url, party, 0, &https, host, path)) {
    pthread_mutex_unlock(&c->mu);
    return 0;
  }
  drop_expired(c, now);
  const COOKIE **m = c->n > 0 ? malloc((size_t)c->n * sizeof *m) : NULL;
  int nm = 0;
  for (int i = 0; m && i < c->n; i++) {
    const COOKIE *k = &c->v[i];
    if ((k->host_only ? !strcmp(host, k->domain)
                      : domain_match(host, k->domain)) &&
        path_match(path, k->path) && (!k->secure || https) &&
        !(script && k->http_only)) {
      m[nm++] = k;
    }
  }
  if (nm) {
    qsort(m, (size_t)nm, sizeof *m, by_order);
  }
  for (int i = 0; i < nm; i++) {
    size_t need = (len ? 2 : 0) + strlen(m[i]->name) + 1 + strlen(m[i]->value);
    if (len + need >= cap) {
      break;
    }
    len += (size_t)snprintf(out + len, cap - len, "%s%s=%s", len ? "; " : "",
                            m[i]->name, m[i]->value);
  }
  free(m);
  pthread_mutex_unlock(&c->mu);
  return len;
}

size_t ctui_wm_cookies_header(CTUI_WM_COOKIES *c, const char *url,
                              const char *party, long long now, char *out,
                              size_t cap) {
  return header_of(c, url, party, now, out, cap, 0);
}

size_t ctui_wm_cookies_script_get(CTUI_WM_COOKIES *c, const char *url,
                                  long long now, char *out, size_t cap) {
  return header_of(c, url, NULL, now, out, cap, 1);
}

int ctui_wm_cookies_script_set(CTUI_WM_COOKIES *c, const char *url,
                               const char *value, long long now) {
  char host[HOST_MAX], path[PATH_MAX_];
  int https, r = 0;
  pthread_mutex_lock(&c->mu);
  if (may(c, url, NULL, 1, &https, host, path)) {
    r = set_one(c, https, host, path, value, strlen(value), now, 1) > 0;
  }
  pthread_mutex_unlock(&c->mu);
  return r;
}

/* --- decisions --- */

int ctui_wm_cookies_policy(CTUI_WM_COOKIES *c, const char *site) {
  pthread_mutex_lock(&c->mu);
  int p = policy_of(c, site);
  pthread_mutex_unlock(&c->mu);
  return p;
}

static void forget(CTUI_WM_COOKIES *c, const char *site) {
  for (int i = c->n - 1; i >= 0; i--) {
    if (!strcmp(c->v[i].site, site)) {
      drop(c, i);
    }
  }
}

int ctui_wm_cookies_decide(CTUI_WM_COOKIES *c, const char *site, int policy) {
  pthread_mutex_lock(&c->mu);
  SITE *s = site_get(c, site, 1);
  int r = -1;
  if (s) {
    int was = s->policy;
    if (policy == CTUI_WM_COOKIES_ASK || policy == CTUI_WM_COOKIES_NEVER) {
      forget(c, site);
    }
    /* kept or not, the file changes */
    c->dirty |=
        (was == CTUI_WM_COOKIES_KEEP) != (policy == CTUI_WM_COOKIES_KEEP);
    s->policy = policy;
    s->wanted = 0;
    r = write_sites(c);
  }
  pthread_mutex_unlock(&c->mu);
  return r;
}

int ctui_wm_cookies_wanted(CTUI_WM_COOKIES *c, const char *site) {
  pthread_mutex_lock(&c->mu);
  SITE *s = site_get(c, site, 0);
  int w = s && s->policy == CTUI_WM_COOKIES_ASK && s->wanted;
  pthread_mutex_unlock(&c->mu);
  return w;
}

void ctui_wm_cookies_asked(CTUI_WM_COOKIES *c, const char *site) {
  pthread_mutex_lock(&c->mu);
  SITE *s = site_get(c, site, 0);
  if (s) {
    s->wanted = 0;
  }
  pthread_mutex_unlock(&c->mu);
}

int ctui_wm_cookies_count(CTUI_WM_COOKIES *c, const char *site, long long now) {
  pthread_mutex_lock(&c->mu);
  drop_expired(c, now);
  int n = 0;
  for (int i = 0; i < c->n; i++) {
    n += !strcmp(c->v[i].site, site);
  }
  pthread_mutex_unlock(&c->mu);
  return n;
}

void ctui_wm_cookies_forget(CTUI_WM_COOKIES *c, const char *site) {
  pthread_mutex_lock(&c->mu);
  forget(c, site);
  pthread_mutex_unlock(&c->mu);
}

/* --- looking at the jar --- */

static int by_site(const void *a, const void *b) {
  return strcmp(((const CTUI_WM_COOKIES_SITE *)a)->site,
                ((const CTUI_WM_COOKIES_SITE *)b)->site);
}

int ctui_wm_cookies_sites(CTUI_WM_COOKIES *c, long long now,
                          CTUI_WM_COOKIES_SITE **out) {
  *out = NULL;
  pthread_mutex_lock(&c->mu);
  drop_expired(c, now);
  /* at most every decided site and every cookie's own */
  int cap = c->ns + c->n, n = 0;
  CTUI_WM_COOKIES_SITE *v = cap ? calloc((size_t)cap, sizeof *v) : NULL;
  if (!v) {
    pthread_mutex_unlock(&c->mu);
    return cap ? -1 : 0;
  }
  for (int i = 0; i < c->ns; i++) {
    const SITE *s = &c->s[i];
    if (s->policy != CTUI_WM_COOKIES_ASK || s->wanted) {
      snprintf(v[n].site, sizeof v[n].site, "%s", s->site);
      v[n].policy = s->policy;
      v[n++].wanted = s->policy == CTUI_WM_COOKIES_ASK && s->wanted;
    }
  }
  for (int i = 0; i < c->n; i++) {
    const COOKIE *k = &c->v[i];
    int at = 0;
    while (at < n && strcmp(v[at].site, k->site)) {
      at++;
    }
    if (at == n) {
      snprintf(v[n].site, sizeof v[n].site, "%s", k->site);
      v[n++].policy = policy_of(c, k->site);
    }
    v[at].count++;
    if (k->expires > v[at].lasts) {
      v[at].lasts = k->expires;
    }
  }
  pthread_mutex_unlock(&c->mu);
  if (!n) {
    free(v);
    return 0;
  }
  qsort(v, (size_t)n, sizeof *v, by_site);
  *out = v;
  return n;
}

static int by_name(const void *a, const void *b) {
  const CTUI_WM_COOKIE *x = a, *y = b;
  int d = strcmp(x->name, y->name);
  d = d ? d : strcmp(x->domain, y->domain);
  return d ? d : strcmp(x->path, y->path);
}

int ctui_wm_cookies_list(CTUI_WM_COOKIES *c, const char *site, long long now,
                         CTUI_WM_COOKIE **out) {
  *out = NULL;
  pthread_mutex_lock(&c->mu);
  drop_expired(c, now);
  int mine = 0;
  for (int i = 0; i < c->n; i++) {
    mine += !strcmp(c->v[i].site, site);
  }
  CTUI_WM_COOKIE *v = mine ? calloc((size_t)mine, sizeof *v) : NULL;
  if (!v) {
    pthread_mutex_unlock(&c->mu);
    return mine ? -1 : 0;
  }
  int n = 0, ok = 1;
  for (int i = 0; ok && i < c->n && n < mine; i++) {
    const COOKIE *k = &c->v[i];
    if (strcmp(k->site, site)) {
      continue;
    }
    CTUI_WM_COOKIE *o = &v[n++];
    *o = (CTUI_WM_COOKIE){.name = strdup(k->name),
                          .value = strdup(k->value),
                          .domain = strdup(k->domain),
                          .path = strdup(k->path),
                          .expires = k->expires,
                          .host_only = k->host_only,
                          .secure = k->secure,
                          .http_only = k->http_only};
    ok = o->name && o->value && o->domain && o->path;
  }
  pthread_mutex_unlock(&c->mu);
  if (!ok) {
    ctui_wm_cookies_list_free(v, n);
    return -1;
  }
  qsort(v, (size_t)n, sizeof *v, by_name);
  *out = v;
  return n;
}

void ctui_wm_cookies_list_free(CTUI_WM_COOKIE *v, int n) {
  for (int i = 0; v && i < n; i++) {
    free(v[i].name);
    free(v[i].value);
    free(v[i].domain);
    free(v[i].path);
  }
  free(v);
}

int ctui_wm_cookies_remove(CTUI_WM_COOKIES *c, const char *name,
                           const char *domain, const char *path) {
  pthread_mutex_lock(&c->mu);
  int r = 0;
  for (int i = 0; i < c->n; i++) {
    if (!strcmp(c->v[i].name, name) && !strcmp(c->v[i].domain, domain) &&
        !strcmp(c->v[i].path, path)) {
      drop(c, i);
      r = 1;
      break;
    }
  }
  pthread_mutex_unlock(&c->mu);
  return r;
}

/* --- the kept ones on disk (Netscape's cookies.txt) --- */

static void read_jar(CTUI_WM_COOKIES *c, long long now) {
  FILE *f = c->jar_path ? fopen(c->jar_path, "r") : NULL;
  if (!f) {
    return;
  }
  char *line = NULL;
  size_t lcap = 0;
  ssize_t n;
  while ((n = getline(&line, &lcap, f)) > 0) {
    while (n && (line[n - 1] == '\n' || line[n - 1] == '\r')) {
      line[--n] = '\0';
    }
    char *l = line;
    int http_only = !strncmp(l, "#HttpOnly_", 10);
    if (http_only) {
      l += 10;
    } else if (l[0] == '#' || !l[0]) {
      continue;
    }
    char *f7[7];
    int k = 0;
    char *p = l;
    for (char *t; k < 6 && (t = strchr(p, '\t')); p = t + 1) {
      *t = '\0';
      f7[k++] = p;
    }
    if (k != 6) {
      continue;
    }
    f7[6] = p;
    const char *dom = f7[0][0] == '.' ? f7[0] + 1 : f7[0];
    COOKIE ck = {.host_only = strcasecmp(f7[1], "TRUE") != 0,
                 .secure = !strcasecmp(f7[3], "TRUE"),
                 .http_only = http_only,
                 .expires = strtoll(f7[4], NULL, 10)};
    if ((ck.expires && ck.expires <= now) || f7[2][0] != '/' ||
        ctui_wm_cookies_site(dom, ck.site, sizeof ck.site) != 0 ||
        policy_of(c, ck.site) != CTUI_WM_COOKIES_KEEP || !f7[5][0]) {
      continue;
    }
    if (controls(f7[5], f7[5] + strlen(f7[5])) ||
        controls(f7[6], f7[6] + strlen(f7[6]))) {
      continue;
    }
    ck.name = strdup(f7[5]);
    ck.value = strdup(f7[6]);
    ck.domain = strdup(dom);
    ck.path = strdup(f7[2]);
    for (char *q = ck.domain; q && *q; q++) {
      *q = (char)tolower((unsigned char)*q);
    }
    if (!ck.name || !ck.value || !ck.domain || !ck.path) {
      cookie_free(&ck);
      continue;
    }
    store(c, &ck, 1, now, 0);
  }
  free(line);
  fclose(f);
  c->dirty = 0;
}

static int save(CTUI_WM_COOKIES *c) {
  if (!c->dirty || !c->jar_path) {
    return 0;
  }
  char tmp[4096 + 16];
  FILE *f = begin(c->jar_path, tmp, sizeof tmp);
  if (!f) {
    return -1;
  }
  int ok = fputs("# Netscape HTTP Cookie File\n# ctui-web's, for the sites "
                 "kept signed in. Don't share it: it signs in as you.\n",
                 f) >= 0;
  for (int i = 0; ok && i < c->n; i++) {
    const COOKIE *k = &c->v[i];
    if (policy_of(c, k->site) == CTUI_WM_COOKIES_KEEP) {
      ok = fprintf(f, "%s%s%s\t%s\t%s\t%s\t%lld\t%s\t%s\n",
                   k->http_only ? "#HttpOnly_" : "", k->host_only ? "" : ".",
                   k->domain, k->host_only ? "FALSE" : "TRUE", k->path,
                   k->secure ? "TRUE" : "FALSE", k->expires, k->name,
                   k->value) > 0;
    }
  }
  int r = finish(f, ok, tmp, c->jar_path);
  if (r == 0) {
    c->dirty = 0;
  } else {
    ctui_logf(E_WRN, "[CTUI_WM:COOKIES] - %s not written\n", c->jar_path);
  }
  return r;
}

int ctui_wm_cookies_save(CTUI_WM_COOKIES *c) {
  pthread_mutex_lock(&c->mu);
  int r = save(c);
  pthread_mutex_unlock(&c->mu);
  return r;
}

CTUI_WM_COOKIES *ctui_wm_cookies_new(const char *sites_path,
                                     const char *jar_path) {
  CTUI_WM_COOKIES *c = calloc(1, sizeof *c);
  if (!c) {
    return NULL;
  }
  pthread_mutex_init(&c->mu, NULL);
  c->sites_path = sites_path ? strdup(sites_path) : NULL;
  c->jar_path = jar_path ? strdup(jar_path) : NULL;
  if ((sites_path && !c->sites_path) || (jar_path && !c->jar_path)) {
    ctui_wm_cookies_free(c);
    return NULL;
  }
  read_sites(c);
  struct timespec ts;
  clock_gettime(CLOCK_REALTIME, &ts);
  read_jar(c, (long long)ts.tv_sec);
  return c;
}

void ctui_wm_cookies_free(CTUI_WM_COOKIES *c) {
  if (!c) {
    return;
  }
  save(c);
  for (int i = 0; i < c->n; i++) {
    cookie_free(&c->v[i]);
  }
  free(c->v);
  free(c->s);
  free(c->sites_path);
  free(c->jar_path);
  pthread_mutex_destroy(&c->mu);
  free(c);
}
