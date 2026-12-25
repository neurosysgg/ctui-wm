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
  const char *xdg = getenv("XDG_STATE_HOME");
  const char *home = getenv("HOME");
  int written =
      xdg && xdg[0] == '/' ? snprintf(out, cap, "%s/ctui-web/%s", xdg, name)
      : home && home[0]
          ? snprintf(out, cap, "%s/.local/state/ctui-web/%s", home, name)
          : -1;

  return written > 0 && (size_t)written < cap ? 0 : -1;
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

/* where h's last `label_count` labels start (h itself when it has no more) */
static const char *labels(const char *h, int label_count) {
  const char *cur = h + strlen(h);
  while (cur > h) {
    cur--;
    if (*cur == '.' && --label_count == 0) {
      return cur + 1;
    }
  }

  return h;
}

static int has_suffix(const char *h, const char *text) {
  size_t len = strlen(h);
  size_t text_len = strlen(text);
  return len > text_len && h[len - text_len - 1] == '.' &&
         !strcmp(h + len - text_len, text);
}

int ctui_wm_cookies_site(const char *host, char *out, size_t cap) {
  char h[HOST_MAX];
  size_t len = strlen(host);

  while (len && host[len - 1] == '.') {
    len--;
  }

  if (len == 0 || len >= sizeof h) {
    return -1;
  }

  for (size_t i = 0; i < len; i++) {
    h[i] = (char)tolower((unsigned char)host[i]);
  }

  h[len] = '\0';
  const char *text = h;

  if (!is_ip(h)) {
    int label_count = 2;
    const char *tld = labels(h, 1);
    const char *sld = labels(h, 2);

    if (strlen(tld) == 2 && sld != h) {
      size_t suffix_len = (size_t)(tld - 1 - sld);
      for (size_t i = 0; i < sizeof SECOND / sizeof *SECOND; i++) {
        if (strlen(SECOND[i]) == suffix_len &&
            !strncmp(sld, SECOND[i], suffix_len)) {
          label_count = 3;
        }
      }
    }

    for (size_t i = 0; i < sizeof HOSTED / sizeof *HOSTED; i++) {
      if (has_suffix(h, HOSTED[i]) || !strcmp(h, HOSTED[i])) {
        label_count = 2;
        for (const char *c = HOSTED[i]; *c; c++) {
          label_count += *c == '.';
        }
      }
    }

    text = labels(h, label_count);
  }

  int w = snprintf(out, cap, "%s", text);
  return w >= 0 && (size_t)w < cap ? 0 : -1;
}

/* url's parts: https or not, host (lower case, no port, no userinfo),
 * path (no query or fragment; "/" when there's none): 0, or -1 */
static int split(const char *url, int *https, char *host, size_t hcap,
                 char *path, size_t pcap) {
  const char *found = strstr(url, "://");
  if (!found) {
    return -1;
  }

  size_t suffix_len = (size_t)(found - url);
  if (suffix_len == 5 && !strncasecmp(url, "https", 5)) {
    *https = 1;
  }

  else if (suffix_len == 4 && !strncasecmp(url, "http", 4)) {
    *https = 0;
  }

  else {
    return -1;
  }

  found += 3;
  size_t len = strcspn(found, "/?#");
  const char *attr_at = found;
  const char *end = found + len;

  for (const char *c = end; c > attr_at; c--) {
    if (c[-1] == '@') {
      attr_at = c;
      break;
    }
  }

  if (*attr_at == '[') {
    const char *at = memchr(attr_at, ']', (size_t)(end - attr_at));
    if (!at) {
      return -1;
    }

    end = at + 1;
  }

  else {
    const char *colon = memchr(attr_at, ':', (size_t)(end - attr_at));
    end = colon ? colon : end;
  }

  size_t head_len = (size_t)(end - attr_at);
  while (head_len && attr_at[head_len - 1] == '.') {
    head_len--;
  }

  if (head_len == 0 || head_len >= hcap) {
    return -1;
  }

  for (size_t i = 0; i < head_len; i++) {
    host[i] = (char)tolower((unsigned char)attr_at[i]);
  }

  host[head_len] = '\0';
  const char *query = found + len;
  size_t text_len = *query == '/' ? strcspn(query, "?#") : 0;

  if (text_len == 0) {
    query = "/";
    text_len = 1;
  }

  if (text_len >= pcap) {
    return -1;
  }

  memcpy(path, query, text_len);
  path[text_len] = '\0';
  return 0;
}

int ctui_wm_cookies_url_site(const char *url, char *out, size_t cap) {
  char host[HOST_MAX];
  char path[PATH_MAX_];
  int https;

  return split(url, &https, host, sizeof host, path, sizeof path) == 0
             ? ctui_wm_cookies_site(host, out, cap)
             : -1;
}

static SITE *site_get(CTUI_WM_COOKIES *cookies, const char *site, int add) {
  for (int i = 0; i < cookies->ns; i++) {
    if (!strcmp(cookies->s[i].site, site)) {
      return &cookies->s[i];
    }
  }

  if (!add || strlen(site) >= HOST_MAX) {
    return NULL;
  }

  if (cookies->ns == cookies->caps) {
    int cap = cookies->caps ? cookies->caps * 2 : 16;
    SITE *each_site = realloc(cookies->s, (size_t)cap * sizeof *each_site);

    if (!each_site) {
      return NULL;
    }

    cookies->s = each_site;
    cookies->caps = cap;
  }

  SITE *each_site = &cookies->s[cookies->ns++];
  memset(each_site, 0, sizeof *each_site);
  snprintf(each_site->site, sizeof each_site->site, "%s", site);

  return each_site;
}

static int policy_of(CTUI_WM_COOKIES *cookies, const char *site) {
  SITE *each_site = site_get(cookies, site, 0);
  return each_site ? each_site->policy : CTUI_WM_COOKIES_ASK;
}

/* --- files --- */

/* path's folder and its parents made (0700) */
static int mkdirs(const char *path) {
  char file_path[4096];
  snprintf(file_path, sizeof file_path, "%s", path);
  char *slash = strrchr(file_path, '/');

  if (!slash || slash == file_path) {
    return 0;
  }

  *slash = '\0';
  for (char *c = file_path + 1;; c++) {
    if (*c == '/' || *c == '\0') {
      char key = *c;
      *c = '\0';

      if (mkdir(file_path, 0700) != 0 && errno != EEXIST) {
        return -1;
      }

      if (!key) {
        return 0;
      }

      *c = key;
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

  FILE *file = fdopen(fd, "w");
  if (!file) {
    close(fd);
    unlink(tmp);
  }

  return file;
}

static int finish(FILE *file, int ok, const char *tmp, const char *path) {
  if (fclose(file) != 0 || !ok || rename(tmp, path) != 0) {
    unlink(tmp);
    return -1;
  }

  return 0;
}

static const char *NAMES[] = {"ask", "allow", "keep", "never"};

static void read_sites(CTUI_WM_COOKIES *cookies) {
  FILE *file = cookies->sites_path ? fopen(cookies->sites_path, "r") : NULL;
  if (!file) {
    return;
  }

  char line[512];
  while (fgets(line, sizeof line, file)) {
    char word[16];
    char site[HOST_MAX];
    char norm[HOST_MAX];

    if (line[0] == '#' || sscanf(line, "%15s %255s", word, site) != 2 ||
        ctui_wm_cookies_site(site, norm, sizeof norm) != 0) {
      continue;
    }

    for (int policy = CTUI_WM_COOKIES_ALLOW; policy <= CTUI_WM_COOKIES_NEVER;
         policy++) {
      SITE *each_site;
      if (!strcasecmp(word, NAMES[policy]) &&
          (each_site = site_get(cookies, norm, 1))) {
        each_site->policy = policy;
      }
    }
  }

  fclose(file);
}

static int write_sites(CTUI_WM_COOKIES *cookies) {
  if (!cookies->sites_path) {
    return 0;
  }

  char tmp[4096 + 16];
  FILE *file = begin(cookies->sites_path, tmp, sizeof tmp);

  if (!file) {
    return -1;
  }

  int ok =
      fputs("# ctui-web's cookie decisions: \"keep SITE\" (kept signed in: "
            "on disk),\n# \"allow SITE\" (in memory, till ctui-web "
            "closes), \"never SITE\".\n",
            file) >= 0;
  for (int i = 0; ok && i < cookies->ns; i++) {
    if (cookies->s[i].policy != CTUI_WM_COOKIES_ASK) {
      ok = fprintf(file, "%s %s\n", NAMES[cookies->s[i].policy],
                   cookies->s[i].site) > 0;
    }
  }

  return finish(file, ok, tmp, cookies->sites_path);
}

/* --- the jar --- */

static void cookie_free(COOKIE *cookie) {
  free(cookie->name);
  free(cookie->value);
  free(cookie->domain);
  free(cookie->path);
}

static void drop(CTUI_WM_COOKIES *cookies, int i) {
  if (policy_of(cookies, cookies->v[i].site) == CTUI_WM_COOKIES_KEEP) {
    cookies->dirty = 1;
  }

  cookie_free(&cookies->v[i]);
  memmove(&cookies->v[i], &cookies->v[i + 1],
          (size_t)(cookies->n - i - 1) * sizeof *cookies->v);
  cookies->n--;
}

static void drop_expired(CTUI_WM_COOKIES *cookies, long long now) {
  for (int i = cookies->n - 1; i >= 0; i--) {
    if (cookies->v[i].expires && cookies->v[i].expires <= now) {
      drop(cookies, i);
    }
  }
}

/* `cookie` stored (taken over), its namesake (name, domain, path) replaced; an
 * expired one only removes it. 1 if something changed, 0 (a secure one
 * kept from an http page), -1 no memory (`cookie` freed either way) */
static int store(CTUI_WM_COOKIES *cookies, COOKIE *cookie, int https,
                 long long now, int script) {
  int at = -1;
  for (int i = 0; i < cookies->n; i++) {
    if (!strcmp(cookies->v[i].name, cookie->name) &&
        !strcmp(cookies->v[i].domain, cookie->domain) &&
        !strcmp(cookies->v[i].path, cookie->path)) {
      at = i;
      break;
    }
  }

  if (at >= 0 && ((cookies->v[at].secure && !https) ||
                  (cookies->v[at].http_only && script))) {
    cookie_free(cookie);
    return 0;
  }

  int kept = policy_of(cookies, cookie->site) == CTUI_WM_COOKIES_KEEP;
  if (cookie->expires && cookie->expires <= now) {
    cookie_free(cookie);
    if (at < 0) {
      return 0;
    }

    drop(cookies, at);
    return 1;
  }

  cookies->dirty |= kept;
  if (at >= 0) {
    cookie->created = cookies->v[at].created;
    cookie_free(&cookies->v[at]);
    cookies->v[at] = *cookie;

    return 1;
  }

  /* full: the site's oldest go first, else the jar's */
  int mine = 0;
  int oldest = -1;

  for (int i = 0; i < cookies->n; i++) {
    if (!strcmp(cookies->v[i].site, cookie->site)) {
      mine++;
      if (oldest < 0 || cookies->v[i].created < cookies->v[oldest].created) {
        oldest = i;
      }
    }
  }

  if (mine >= SITE_MAX) {
    drop(cookies, oldest);
  }

  else if (cookies->n >= JAR_MAX) {
    drop(cookies, 0);
  }

  if (cookies->n == cookies->cap) {
    int cap = cookies->cap ? cookies->cap * 2 : 32;
    COOKIE *grown = realloc(cookies->v, (size_t)cap * sizeof *grown);

    if (!grown) {
      cookie_free(cookie);
      return -1;
    }

    cookies->v = grown;
    cookies->cap = cap;
  }

  cookie->created = cookie->created ? cookie->created : ++cookies->seq;
  cookies->v[cookies->n++] = *cookie;
  return 1;
}

static int domain_match(const char *host, const char *domain) {
  return !strcmp(host, domain) || (has_suffix(host, domain) && !is_ip(host));
}

static int path_match(const char *req, const char *path) {
  size_t len = strlen(path);
  return !strncmp(req, path, len) &&
         (req[len] == '\0' || path[len - 1] == '/' || req[len] == '/');
}

static void trim(const char **start_at, const char **end_at) {
  while (*start_at < *end_at && (**start_at == ' ' || **start_at == '\t')) {
    (*start_at)++;
  }

  while (*end_at > *start_at &&
         ((*end_at)[-1] == ' ' || (*end_at)[-1] == '\t')) {
    (*end_at)--;
  }
}

/* a control character in [a, `end`) (RFC 6265bis: such a cookie is refused;
 * a line break would also break every request carrying it, a tab the
 * cookies.txt line it's kept in) */
static int controls(const char *start, const char *end) {
  for (; start < end; start++) {
    unsigned char ch = (unsigned char)*start;
    if (ch < 0x20 || ch == 0x7f) {
      return 1;
    }
  }

  return 0;
}

static char *dupn(const char *text, size_t len) {
  char *buf = malloc(len + 1);
  if (buf) {
    memcpy(buf, text, len);
    buf[len] = '\0';
  }

  return buf;
}

/* --- dates (RFC 6265 5.1.1) --- */

static int delim(unsigned char ch) {
  return ch == 0x09 || (ch >= 0x20 && ch <= 0x2f) ||
         (ch >= 0x3b && ch <= 0x40) || (ch >= 0x5b && ch <= 0x60) ||
         (ch >= 0x7b && ch <= 0x7e);
}

/* the leading 1..max digits of `text` (`len` long), followed by anything: -1 if
 * there are none or more */
static int digits(const char *text, size_t len, int min, int max,
                  int *value_out) {
  int slot = 0;
  int x = 0;

  while ((size_t)slot < len && isdigit((unsigned char)text[slot])) {
    x = x * 10 + (text[slot] - '0');
    slot++;

    if (slot > max) {
      return -1;
    }
  }

  if (slot < min) {
    return -1;
  }

  *value_out = x;
  return slot;
}

static long long days_from_civil(long long y, int count, int mday) {
  y -= count <= 2;
  long long era = (y >= 0 ? y : y - 399) / 400;
  long long yoe = y - era * 400;
  long long doy = (153 * (count + (count > 2 ? -3 : 9)) + 2) / 5 + mday - 1;
  long long doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;

  return era * 146097 + doe - 719468;
}

long long ctui_wm_cookies_date(const char *text) {
  static const char MON[] = "janfebmaraprmayjunjulaugsepoctnovdec";
  int hh = -1;
  int middle = 0;
  int ss = 0;
  int day = -1;
  int mon = -1;
  int year = -1;

  for (const char *cur = text; *cur;) {
    while (*cur && delim((unsigned char)*cur)) {
      cur++;
    }

    const char *str = cur;
    while (*cur && !delim((unsigned char)*cur)) {
      cur++;
    }

    size_t len = (size_t)(cur - str);
    if (!len) {
      break;
    }

    int first_num;
    int second_num;
    int third_len;
    int slot;

    if (hh < 0 && (slot = digits(str, len, 1, 2, &first_num)) > 0 &&
        str[slot] == ':') {
      int second_len =
          digits(str + slot + 1, len - (size_t)slot - 1, 1, 2, &second_num);
      if (second_len > 0 && str[slot + 1 + second_len] == ':' &&
          digits(str + slot + second_len + 2,
                 len - (size_t)(slot + second_len + 2), 1, 2, &third_len) > 0) {
        hh = first_num;
        middle = second_num;
        ss = third_len;
        continue;
      }
    }

    if (day < 0 && digits(str, len, 1, 2, &first_num) > 0) {
      day = first_num;
      continue;
    }

    if (mon < 0 && len >= 3) {
      for (int month_at = 0; month_at < 12; month_at++) {
        if (!strncasecmp(str, MON + month_at * 3, 3)) {
          mon = month_at + 1;
        }
      }

      if (mon > 0) {
        continue;
      }
    }

    if (year < 0 && digits(str, len, 2, 4, &first_num) > 0) {
      year = first_num;
    }
  }

  if (year >= 70 && year <= 99) {
    year += 1900;
  }

  else if (year >= 0 && year <= 69) {
    year += 2000;
  }

  if (hh < 0 || day < 1 || day > 31 || mon < 0 || year < 1601 || hh > 23 ||
      middle > 59 || ss > 59) {
    return -1;
  }

  return days_from_civil(year, mon, day) * 86400 + hh * 3600 + middle * 60 + ss;
}

/* --- Set-Cookie --- */

/* one Set-Cookie value from url's (https, host, path), made for party:
 * 1 stored / removed, 0 refused, -1 no memory */
static int set_one(CTUI_WM_COOKIES *cookies, int https, const char *host,
                   const char *rpath, const char *value, size_t vlen,
                   long long now, int script) {
  const char *end = value + vlen;
  const char *semi = memchr(value, ';', vlen);
  const char *pair_end = semi ? semi : end;
  const char *equals = memchr(value, '=', (size_t)(pair_end - value));

  if (!equals) {
    return 0;
  }

  const char *name_at = value;
  const char *name_end = equals;
  const char *value_at = equals + 1;
  const char *value_end = pair_end;

  trim(&name_at, &name_end);
  trim(&value_at, &value_end);

  if (name_at == name_end ||
      (size_t)(name_end - name_at) + (size_t)(value_end - value_at) >
          COOKIE_MAX ||
      controls(name_at, name_end) || controls(value_at, value_end)) {
    return 0;
  }

  char domain[HOST_MAX] = "";
  char path[PATH_MAX_] = "";
  long long expires = 0;
  long long max_age = 0;
  int have_age = 0;
  int secure = 0;
  int http_only = 0;

  for (const char *attr_at = semi; attr_at && attr_at < end;) {
    attr_at++;
    const char *found = memchr(attr_at, ';', (size_t)(end - attr_at));
    found = found ? found : end;
    const char *key = attr_at;
    const char *at = memchr(attr_at, '=', (size_t)(found - attr_at));
    const char *attr_value = at ? at + 1 : found;
    const char *vend = found;

    at = at ? at : found;
    trim(&key, &at);
    trim(&attr_value, &vend);
    size_t key_len = (size_t)(at - key);
    size_t value_len = (size_t)(vend - attr_value);
    char val[PATH_MAX_];

    if (value_len >= sizeof val) {
      attr_at = found;
      continue;
    }

    memcpy(val, attr_value, value_len);
    val[value_len] = '\0';

    if (controls(val, val + value_len)) {
      /* a path or domain with a line break would be a cookies.txt line
       * of its own */
      return 0;
    }

    if (key_len == 7 && !strncasecmp(key, "expires", 7)) {
      long long when = ctui_wm_cookies_date(val);
      if (when >= 0) {
        /* 0 means a session cookie here: a date that far back is gone */
        expires = when > 0 ? when : 1;
      }
    }

    else if (key_len == 7 && !strncasecmp(key, "max-age", 7)) {
      char *stop;
      long long number = strtoll(val, &stop, 10);

      if (value_len && *stop == '\0' &&
          (isdigit((unsigned char)val[0]) || val[0] == '-')) {
        have_age = 1;
        max_age = number <= 0
                      ? 1
                      : (number > 400LL * 86400 ? 400LL * 86400 : number) + now;
      }
    }

    else if (key_len == 6 && !strncasecmp(key, "domain", 6)) {
      const char *domain_at = val[0] == '.' ? val + 1 : val;
      size_t len = strlen(domain_at);

      if (len >= sizeof domain) {
        return 0;
      }

      for (size_t i = 0; i <= len; i++) {
        domain[i] = (char)tolower((unsigned char)domain_at[i]);
      }
    }

    else if (key_len == 4 && !strncasecmp(key, "path", 4)) {
      if (val[0] == '/') {
        memcpy(path, val, value_len + 1);
      }

      else {
        path[0] = '\0';
      }
    }

    else if (key_len == 6 && !strncasecmp(key, "secure", 6)) {
      secure = 1;
    }

    else if (key_len == 8 && !strncasecmp(key, "httponly", 8)) {
      http_only = 1;
    }

    attr_at = found;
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
  }

  else {
    char hosts[HOST_MAX];
    char domain_site[HOST_MAX];

    /* the host's own domain or above it, but not a suffix sites share */
    if (!domain_match(host, domain) ||
        ctui_wm_cookies_site(host, hosts, sizeof hosts) != 0 ||
        ctui_wm_cookies_site(domain, domain_site, sizeof domain_site) != 0 ||
        strcmp(hosts, domain_site) || strlen(domain) < strlen(hosts)) {
      return 0;
    }
  }

  if (!path[0]) {
    /* the default: the request path's folder */
    const char *slash = strrchr(rpath, '/');
    size_t prefix_len = slash && slash != rpath ? (size_t)(slash - rpath) : 1;

    memcpy(path, rpath[0] == '/' ? rpath : "/", prefix_len);
    path[prefix_len] = '\0';
  }

  if ((secure && !https) || (http_only && script)) {
    /* a script can't make one it couldn't read (RFC 6265bis 5.7) */
    return 0;
  }

  if (!strncmp(name_at, "__Secure-", 9) && !secure) {
    return 0;
  }

  if (!strncmp(name_at, "__Host-", 7) &&
      (!secure || !host_only || strcmp(path, "/"))) {
    return 0;
  }

  COOKIE cookie = {.expires = expires,
                   .host_only = host_only,
                   .secure = secure,
                   .http_only = http_only};
  if (ctui_wm_cookies_site(domain, cookie.site, sizeof cookie.site) != 0) {
    return 0;
  }

  cookie.name = dupn(name_at, (size_t)(name_end - name_at));
  cookie.value = dupn(value_at, (size_t)(value_end - value_at));
  cookie.domain = strdup(domain);
  cookie.path = strdup(path);

  if (!cookie.name || !cookie.value || !cookie.domain || !cookie.path) {
    cookie_free(&cookie);
    return -1;
  }

  return store(cookies, &cookie, https, now, script);
}

/* url, made for party, may have cookies: its parts, its site's policy
 * (ASK noted as wanted when note) -- 1, or 0 if it may not */
static int may(CTUI_WM_COOKIES *cookies, const char *url, const char *party,
               int note, int *https, char *host, char *path) {
  char site[HOST_MAX];
  if (split(url, https, host, HOST_MAX, path, PATH_MAX_) != 0 ||
      ctui_wm_cookies_site(host, site, sizeof site) != 0 ||
      (party && strcmp(site, party))) {
    return 0;
  }

  int policy = policy_of(cookies, site);
  if (policy == CTUI_WM_COOKIES_ASK && note) {
    SITE *each_site = site_get(cookies, site, 1);
    if (each_site) {
      each_site->wanted = 1;
    }
  }

  return policy == CTUI_WM_COOKIES_ALLOW || policy == CTUI_WM_COOKIES_KEEP;
}

int ctui_wm_cookies_set(CTUI_WM_COOKIES *cookies, const char *url,
                        const char *party, const char *value, long long now) {
  char host[HOST_MAX];
  char path[PATH_MAX_];
  int https;
  int result = 0;

  pthread_mutex_lock(&cookies->mu);
  if (may(cookies, url, party, 1, &https, host, path)) {
    result =
        set_one(cookies, https, host, path, value, strlen(value), now, 0) > 0;
  }

  pthread_mutex_unlock(&cookies->mu);
  return result;
}

int ctui_wm_cookies_take(CTUI_WM_COOKIES *cookies, const char *url,
                         const char *party, const char *h, size_t len,
                         long long now) {
  char host[HOST_MAX];
  char path[PATH_MAX_];
  int https;
  int result = 0;
  int any = 0;

  for (size_t i = 0; i + 11 <= len && !any; i++) {
    any =
        (i == 0 || h[i - 1] == '\n') && !strncasecmp(h + i, "set-cookie:", 11);
  }

  if (!any) {
    return 0;
  }

  pthread_mutex_lock(&cookies->mu);
  if (may(cookies, url, party, 1, &https, host, path)) {
    for (size_t i = 0; i < len;) {
      const char *newline = memchr(h + i, '\n', len - i);
      size_t line_len = newline ? (size_t)(newline - (h + i)) : len - i;
      size_t value_len = line_len;

      value_len -= value_len && h[i + value_len - 1] == '\r';
      if (value_len > 11 && !strncasecmp(h + i, "set-cookie:", 11)) {
        result += set_one(cookies, https, host, path, h + i + 11,
                          value_len - 11, now, 0) > 0;
      }

      i += line_len + 1;
    }
  }

  pthread_mutex_unlock(&cookies->mu);
  return result;
}

/* --- Cookie --- */

static int by_order(const void *a, const void *b) {
  const COOKIE *x = *(const COOKIE *const *)a;
  const COOKIE *y = *(const COOKIE *const *)b;
  size_t len = strlen(x->path);
  size_t text_len = strlen(y->path);

  if (len != text_len) {
    return len > text_len ? -1 : 1;
  }

  return x->created < y->created ? -1 : x->created > y->created;
}

/* the Cookie header's value (header()), or what a page's scripts see
 * (script: the HttpOnly ones left out) */
static size_t header_of(CTUI_WM_COOKIES *cookies, const char *url,
                        const char *party, long long now, char *out, size_t cap,
                        int script) {
  char host[HOST_MAX];
  char path[PATH_MAX_];
  int https;
  size_t len = 0;

  if (cap) {
    out[0] = '\0';
  }

  pthread_mutex_lock(&cookies->mu);
  if (!cap || !may(cookies, url, party, 0, &https, host, path)) {
    pthread_mutex_unlock(&cookies->mu);
    return 0;
  }

  drop_expired(cookies, now);
  const COOKIE **cookie =
      cookies->n > 0 ? malloc((size_t)cookies->n * sizeof *cookie) : NULL;
  int name_at = 0;

  for (int i = 0; cookie && i < cookies->n; i++) {
    const COOKIE *candidate = &cookies->v[i];
    if ((candidate->host_only ? !strcmp(host, candidate->domain)
                              : domain_match(host, candidate->domain)) &&
        path_match(path, candidate->path) && (!candidate->secure || https) &&
        !(script && candidate->http_only)) {
      cookie[name_at++] = candidate;
    }
  }

  if (name_at) {
    qsort(cookie, (size_t)name_at, sizeof *cookie, by_order);
  }

  for (int i = 0; i < name_at; i++) {
    size_t need =
        (len ? 2 : 0) + strlen(cookie[i]->name) + 1 + strlen(cookie[i]->value);
    if (len + need >= cap) {
      break;
    }

    len += (size_t)snprintf(out + len, cap - len, "%s%s=%s", len ? "; " : "",
                            cookie[i]->name, cookie[i]->value);
  }

  free(cookie);
  pthread_mutex_unlock(&cookies->mu);
  return len;
}

size_t ctui_wm_cookies_header(CTUI_WM_COOKIES *cookies, const char *url,
                              const char *party, long long now, char *out,
                              size_t cap) {
  return header_of(cookies, url, party, now, out, cap, 0);
}

size_t ctui_wm_cookies_script_get(CTUI_WM_COOKIES *cookies, const char *url,
                                  long long now, char *out, size_t cap) {
  return header_of(cookies, url, NULL, now, out, cap, 1);
}

int ctui_wm_cookies_script_set(CTUI_WM_COOKIES *cookies, const char *url,
                               const char *value, long long now) {
  char host[HOST_MAX];
  char path[PATH_MAX_];
  int https;
  int result = 0;

  pthread_mutex_lock(&cookies->mu);
  if (may(cookies, url, NULL, 1, &https, host, path)) {
    result =
        set_one(cookies, https, host, path, value, strlen(value), now, 1) > 0;
  }

  pthread_mutex_unlock(&cookies->mu);
  return result;
}

/* --- decisions --- */

int ctui_wm_cookies_policy(CTUI_WM_COOKIES *cookies, const char *site) {
  pthread_mutex_lock(&cookies->mu);
  int policy = policy_of(cookies, site);

  pthread_mutex_unlock(&cookies->mu);
  return policy;
}

static void forget(CTUI_WM_COOKIES *cookies, const char *site) {
  for (int i = cookies->n - 1; i >= 0; i--) {
    if (!strcmp(cookies->v[i].site, site)) {
      drop(cookies, i);
    }
  }
}

int ctui_wm_cookies_decide(CTUI_WM_COOKIES *cookies, const char *site,
                           int policy) {
  pthread_mutex_lock(&cookies->mu);
  SITE *each_site = site_get(cookies, site, 1);
  int result = -1;

  if (each_site) {
    int was = each_site->policy;
    if (policy == CTUI_WM_COOKIES_ASK || policy == CTUI_WM_COOKIES_NEVER) {
      forget(cookies, site);
    }

    /* kept or not, the file changes */
    cookies->dirty |=
        (was == CTUI_WM_COOKIES_KEEP) != (policy == CTUI_WM_COOKIES_KEEP);
    each_site->policy = policy;
    each_site->wanted = 0;
    result = write_sites(cookies);
  }

  pthread_mutex_unlock(&cookies->mu);
  return result;
}

int ctui_wm_cookies_wanted(CTUI_WM_COOKIES *cookies, const char *site) {
  pthread_mutex_lock(&cookies->mu);
  SITE *each_site = site_get(cookies, site, 0);
  int w = each_site && each_site->policy == CTUI_WM_COOKIES_ASK &&
          each_site->wanted;

  pthread_mutex_unlock(&cookies->mu);
  return w;
}

void ctui_wm_cookies_asked(CTUI_WM_COOKIES *cookies, const char *site) {
  pthread_mutex_lock(&cookies->mu);
  SITE *each_site = site_get(cookies, site, 0);

  if (each_site) {
    each_site->wanted = 0;
  }

  pthread_mutex_unlock(&cookies->mu);
}

int ctui_wm_cookies_count(CTUI_WM_COOKIES *cookies, const char *site,
                          long long now) {
  pthread_mutex_lock(&cookies->mu);
  drop_expired(cookies, now);
  int count = 0;

  for (int i = 0; i < cookies->n; i++) {
    count += !strcmp(cookies->v[i].site, site);
  }

  pthread_mutex_unlock(&cookies->mu);
  return count;
}

void ctui_wm_cookies_forget(CTUI_WM_COOKIES *cookies, const char *site) {
  pthread_mutex_lock(&cookies->mu);
  forget(cookies, site);
  pthread_mutex_unlock(&cookies->mu);
}

/* --- looking at the jar --- */

static int by_site(const void *a, const void *b) {
  return strcmp(((const CTUI_WM_COOKIES_SITE *)a)->site,
                ((const CTUI_WM_COOKIES_SITE *)b)->site);
}

int ctui_wm_cookies_sites(CTUI_WM_COOKIES *cookies, long long now,
                          CTUI_WM_COOKIES_SITE **out) {
  *out = NULL;
  pthread_mutex_lock(&cookies->mu);
  drop_expired(cookies, now);
  /* at most every decided site and every cookie's own */
  int cap = cookies->ns + cookies->n;
  int total = 0;
  CTUI_WM_COOKIES_SITE *cookies_site =
      cap ? calloc((size_t)cap, sizeof *cookies_site) : NULL;

  if (!cookies_site) {
    pthread_mutex_unlock(&cookies->mu);
    return cap ? -1 : 0;
  }

  for (int i = 0; i < cookies->ns; i++) {
    const SITE *site = &cookies->s[i];
    if (site->policy != CTUI_WM_COOKIES_ASK || site->wanted) {
      snprintf(cookies_site[total].site, sizeof cookies_site[total].site, "%s",
               site->site);
      cookies_site[total].policy = site->policy;
      cookies_site[total++].wanted =
          site->policy == CTUI_WM_COOKIES_ASK && site->wanted;
    }
  }

  for (int i = 0; i < cookies->n; i++) {
    const COOKIE *cookie = &cookies->v[i];
    int at = 0;

    while (at < total && strcmp(cookies_site[at].site, cookie->site)) {
      at++;
    }

    if (at == total) {
      snprintf(cookies_site[total].site, sizeof cookies_site[total].site, "%s",
               cookie->site);
      cookies_site[total++].policy = policy_of(cookies, cookie->site);
    }

    cookies_site[at].count++;
    if (cookie->expires > cookies_site[at].lasts) {
      cookies_site[at].lasts = cookie->expires;
    }
  }

  pthread_mutex_unlock(&cookies->mu);
  if (!total) {
    free(cookies_site);
    return 0;
  }

  qsort(cookies_site, (size_t)total, sizeof *cookies_site, by_site);
  *out = cookies_site;
  return total;
}

static int by_name(const void *a, const void *b) {
  const CTUI_WM_COOKIE *x = a;
  const CTUI_WM_COOKIE *y = b;
  int order = strcmp(x->name, y->name);

  order = order ? order : strcmp(x->domain, y->domain);
  return order ? order : strcmp(x->path, y->path);
}

int ctui_wm_cookies_list(CTUI_WM_COOKIES *cookies, const char *site,
                         long long now, CTUI_WM_COOKIE **out) {
  *out = NULL;
  pthread_mutex_lock(&cookies->mu);
  drop_expired(cookies, now);
  int mine = 0;

  for (int i = 0; i < cookies->n; i++) {
    mine += !strcmp(cookies->v[i].site, site);
  }

  CTUI_WM_COOKIE *cookie = mine ? calloc((size_t)mine, sizeof *cookie) : NULL;
  if (!cookie) {
    pthread_mutex_unlock(&cookies->mu);
    return mine ? -1 : 0;
  }

  int count = 0;
  int ok = 1;

  for (int i = 0; ok && i < cookies->n && count < mine; i++) {
    const COOKIE *cookie_in = &cookies->v[i];
    if (strcmp(cookie_in->site, site)) {
      continue;
    }

    CTUI_WM_COOKIE *cookie_out = &cookie[count++];
    *cookie_out = (CTUI_WM_COOKIE){.name = strdup(cookie_in->name),
                                   .value = strdup(cookie_in->value),
                                   .domain = strdup(cookie_in->domain),
                                   .path = strdup(cookie_in->path),
                                   .expires = cookie_in->expires,
                                   .host_only = cookie_in->host_only,
                                   .secure = cookie_in->secure,
                                   .http_only = cookie_in->http_only};
    ok = cookie_out->name && cookie_out->value && cookie_out->domain &&
         cookie_out->path;
  }

  pthread_mutex_unlock(&cookies->mu);
  if (!ok) {
    ctui_wm_cookies_list_free(cookie, count);
    return -1;
  }

  qsort(cookie, (size_t)count, sizeof *cookie, by_name);
  *out = cookie;
  return count;
}

void ctui_wm_cookies_list_free(CTUI_WM_COOKIE *cookie, int count) {
  for (int i = 0; cookie && i < count; i++) {
    free(cookie[i].name);
    free(cookie[i].value);
    free(cookie[i].domain);
    free(cookie[i].path);
  }

  free(cookie);
}

int ctui_wm_cookies_remove(CTUI_WM_COOKIES *cookies, const char *name,
                           const char *domain, const char *path) {
  pthread_mutex_lock(&cookies->mu);
  int removed = 0;

  for (int i = 0; i < cookies->n; i++) {
    if (!strcmp(cookies->v[i].name, name) &&
        !strcmp(cookies->v[i].domain, domain) &&
        !strcmp(cookies->v[i].path, path)) {
      drop(cookies, i);
      removed = 1;
      break;
    }
  }

  pthread_mutex_unlock(&cookies->mu);
  return removed;
}

/* --- the kept ones on disk (Netscape's cookies.txt) --- */

static void read_jar(CTUI_WM_COOKIES *cookies, long long now) {
  FILE *file = cookies->jar_path ? fopen(cookies->jar_path, "r") : NULL;
  if (!file) {
    return;
  }

  char *line = NULL;
  size_t lcap = 0;
  ssize_t got;

  while ((got = getline(&line, &lcap, file)) > 0) {
    while (got && (line[got - 1] == '\n' || line[got - 1] == '\r')) {
      line[--got] = '\0';
    }

    char *label = line;
    int http_only = !strncmp(label, "#HttpOnly_", 10);

    if (http_only) {
      label += 10;
    }

    else if (label[0] == '#' || !label[0]) {
      continue;
    }

    char *jar_fields[7];
    int field_count = 0;
    char *cur = label;

    for (char *text; field_count < 6 && (text = strchr(cur, '\t'));
         cur = text + 1) {
      *text = '\0';
      jar_fields[field_count++] = cur;
    }

    if (field_count != 6) {
      continue;
    }

    jar_fields[6] = cur;
    const char *dom =
        jar_fields[0][0] == '.' ? jar_fields[0] + 1 : jar_fields[0];
    COOKIE cookie = {.host_only = strcasecmp(jar_fields[1], "TRUE") != 0,
                     .secure = !strcasecmp(jar_fields[3], "TRUE"),
                     .http_only = http_only,
                     .expires = strtoll(jar_fields[4], NULL, 10)};

    if ((cookie.expires && cookie.expires <= now) || jar_fields[2][0] != '/' ||
        ctui_wm_cookies_site(dom, cookie.site, sizeof cookie.site) != 0 ||
        policy_of(cookies, cookie.site) != CTUI_WM_COOKIES_KEEP ||
        !jar_fields[5][0]) {
      continue;
    }

    if (controls(jar_fields[5], jar_fields[5] + strlen(jar_fields[5])) ||
        controls(jar_fields[6], jar_fields[6] + strlen(jar_fields[6]))) {
      continue;
    }

    cookie.name = strdup(jar_fields[5]);
    cookie.value = strdup(jar_fields[6]);
    cookie.domain = strdup(dom);
    cookie.path = strdup(jar_fields[2]);

    for (char *query = cookie.domain; query && *query; query++) {
      *query = (char)tolower((unsigned char)*query);
    }

    if (!cookie.name || !cookie.value || !cookie.domain || !cookie.path) {
      cookie_free(&cookie);
      continue;
    }

    store(cookies, &cookie, 1, now, 0);
  }

  free(line);
  fclose(file);
  cookies->dirty = 0;
}

static int save(CTUI_WM_COOKIES *cookies) {
  if (!cookies->dirty || !cookies->jar_path) {
    return 0;
  }

  char tmp[4096 + 16];
  FILE *file = begin(cookies->jar_path, tmp, sizeof tmp);

  if (!file) {
    return -1;
  }

  int ok = fputs("# Netscape HTTP Cookie File\n# ctui-web's, for the sites "
                 "kept signed in. Don't share it: it signs in as you.\n",
                 file) >= 0;
  for (int i = 0; ok && i < cookies->n; i++) {
    const COOKIE *cookie = &cookies->v[i];
    if (policy_of(cookies, cookie->site) == CTUI_WM_COOKIES_KEEP) {
      ok = fprintf(file, "%s%s%s\t%s\t%s\t%s\t%lld\t%s\t%s\n",
                   cookie->http_only ? "#HttpOnly_" : "",
                   cookie->host_only ? "" : ".", cookie->domain,
                   cookie->host_only ? "FALSE" : "TRUE", cookie->path,
                   cookie->secure ? "TRUE" : "FALSE", cookie->expires,
                   cookie->name, cookie->value) > 0;
    }
  }

  int rc = finish(file, ok, tmp, cookies->jar_path);
  if (rc == 0) {
    cookies->dirty = 0;
  }

  else {
    ctui_logf(E_WRN, "[CTUI_WM:COOKIES] - %s not written\n", cookies->jar_path);
  }

  return rc;
}

int ctui_wm_cookies_save(CTUI_WM_COOKIES *cookies) {
  pthread_mutex_lock(&cookies->mu);
  int rc = save(cookies);

  pthread_mutex_unlock(&cookies->mu);
  return rc;
}

CTUI_WM_COOKIES *ctui_wm_cookies_new(const char *sites_path,
                                     const char *jar_path) {
  CTUI_WM_COOKIES *cookies = calloc(1, sizeof *cookies);
  if (!cookies) {
    return NULL;
  }

  pthread_mutex_init(&cookies->mu, NULL);
  cookies->sites_path = sites_path ? strdup(sites_path) : NULL;
  cookies->jar_path = jar_path ? strdup(jar_path) : NULL;

  if ((sites_path && !cookies->sites_path) ||
      (jar_path && !cookies->jar_path)) {
    ctui_wm_cookies_free(cookies);
    return NULL;
  }

  read_sites(cookies);
  struct timespec now;
  clock_gettime(CLOCK_REALTIME, &now);
  read_jar(cookies, (long long)now.tv_sec);

  return cookies;
}

void ctui_wm_cookies_free(CTUI_WM_COOKIES *cookies) {
  if (!cookies) {
    return;
  }

  save(cookies);
  for (int i = 0; i < cookies->n; i++) {
    cookie_free(&cookies->v[i]);
  }

  free(cookies->v);
  free(cookies->s);
  free(cookies->sites_path);
  free(cookies->jar_path);
  pthread_mutex_destroy(&cookies->mu);
  free(cookies);
}
