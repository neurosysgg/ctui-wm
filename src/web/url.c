#include "web/url.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

typedef struct {
  const char *p;
  size_t n;
  int has;
} PART;

typedef struct {
  PART scheme, auth, path, query, frag;
} URL;

static int scheme_len(const char *s) {
  if (!((*s >= 'a' && *s <= 'z') || (*s >= 'A' && *s <= 'Z'))) {
    return 0;
  }
  int i = 1;
  while ((s[i] >= 'a' && s[i] <= 'z') || (s[i] >= 'A' && s[i] <= 'Z') ||
         (s[i] >= '0' && s[i] <= '9') || s[i] == '+' || s[i] == '-' ||
         s[i] == '.') {
    i++;
  }
  return s[i] == ':' ? i : 0;
}

int ctui_wm_url_has_scheme(const char *s) { return scheme_len(s) > 0; }

int ctui_wm_url_origin(const char *url, char *out, size_t cap) {
  int k = scheme_len(url);
  if (!k || url[k + 1] != '/' || url[k + 2] != '/') {
    return -1;
  }
  const char *h = url + k + 3;
  size_t n = strcspn(h, "/?#\\");
  /* the host follows the userinfo's last '@' */
  for (size_t i = n; i > 0; i--) {
    if (h[i - 1] == '@') {
      h += i;
      n -= i;
      break;
    }
  }
  int https = k == 5 && !strncasecmp(url, "https", 5);
  int http = k == 4 && !strncasecmp(url, "http", 4);
  const char *dflt = https ? ":443" : http ? ":80" : NULL;
  if (dflt && n > strlen(dflt) &&
      !memcmp(h + n - strlen(dflt), dflt, strlen(dflt))) {
    n -= strlen(dflt);
  }
  if (!n || (size_t)k + 3 + n >= cap) {
    return -1;
  }
  for (int i = 0; i < k; i++) {
    out[i] = (char)tolower((unsigned char)url[i]);
  }
  memcpy(out + k, "://", 3);
  for (size_t i = 0; i < n; i++) {
    out[k + 3 + i] = (char)tolower((unsigned char)h[i]);
  }
  out[k + 3 + n] = '\0';
  return 0;
}

static void split(const char *s, URL *u) {
  memset(u, 0, sizeof *u);
  int k = scheme_len(s);
  if (k) {
    u->scheme = (PART){s, (size_t)k, 1};
    s += k + 1;
  }
  if (s[0] == '/' && s[1] == '/') {
    s += 2;
    size_t n = strcspn(s, "/?#");
    u->auth = (PART){s, n, 1};
    s += n;
  }
  size_t n = strcspn(s, "?#");
  u->path = (PART){s, n, 1};
  s += n;
  if (*s == '?') {
    s++;
    n = strcspn(s, "#");
    u->query = (PART){s, n, 1};
    s += n;
  }
  if (*s == '#') {
    s++;
    u->frag = (PART){s, strlen(s), 1};
  }
}

/* RFC 3986 5.2.4, in place: p[0..n) -> p[0..return) */
static size_t dots(char *p, size_t n) {
  char *in = p, *end = p + n;
  size_t out = 0;
  while (in < end) {
    size_t left = (size_t)(end - in);
    if (left >= 3 && !strncmp(in, "../", 3)) {
      in += 3;
    } else if (left >= 2 && !strncmp(in, "./", 2)) {
      in += 2;
    } else if (left >= 3 && !strncmp(in, "/./", 3)) {
      in += 2;
    } else if (left == 2 && !strncmp(in, "/.", 2)) {
      in[1] = '/';
      in += 1;
    } else if ((left >= 4 && !strncmp(in, "/../", 4)) ||
               (left == 3 && !strncmp(in, "/..", 3))) {
      if (left == 3) {
        in[2] = '/';
        in += 2;
      } else {
        in += 3;
      }
      /* the last segment written goes, with its '/' */
      while (out > 0 && p[out - 1] != '/') {
        out--;
      }
      if (out > 0) {
        out--;
      }
    } else if ((left == 1 && in[0] == '.') ||
               (left == 2 && !strncmp(in, "..", 2))) {
      in = end;
    } else {
      /* the first segment of what's left (its leading '/' too) */
      size_t k = in[0] == '/' ? 1 : 0;
      while (in + k < end && in[k] != '/') {
        k++;
      }
      memmove(p + out, in, k);
      out += k;
      in += k;
    }
  }
  return out;
}

int ctui_wm_url_join(const char *base, const char *ref, char *out, size_t cap) {
  URL b, r, t;
  split(base, &b);
  split(ref, &r);
  size_t room = strlen(base) + strlen(ref) + 2;
  char *path = malloc(room);
  if (!path) {
    return -1;
  }
  size_t plen = 0;
  if (r.scheme.has) {
    t = r;
  } else {
    if (!b.scheme.has) {
      free(path);
      return -1;
    }
    t.scheme = b.scheme;
    t.frag = r.frag;
    if (r.auth.has) {
      t.auth = r.auth;
      t.path = r.path;
      t.query = r.query;
    } else {
      t.auth = b.auth;
      if (!r.path.n) {
        t.path = b.path;
        t.query = r.query.has ? r.query : b.query;
      } else {
        t.query = r.query;
        if (r.path.p[0] == '/') {
          t.path = r.path;
        } else {
          /* merged: base's folder, then ref */
          if (b.auth.has && !b.path.n) {
            path[plen++] = '/';
          } else {
            size_t k = b.path.n;
            while (k > 0 && b.path.p[k - 1] != '/') {
              k--;
            }
            memcpy(path, b.path.p, k);
            plen = k;
          }
          memcpy(path + plen, r.path.p, r.path.n);
          plen += r.path.n;
          t.path = (PART){NULL, 0, 1};
        }
      }
    }
  }
  if (t.path.p) {
    memcpy(path, t.path.p, t.path.n);
    plen = t.path.n;
  }
  plen = dots(path, plen);
  int n = snprintf(out, cap, "%.*s:%s%.*s%.*s%s%.*s%s%.*s", (int)t.scheme.n,
                   t.scheme.p, t.auth.has ? "//" : "", (int)t.auth.n,
                   t.auth.has ? t.auth.p : "", (int)plen, path,
                   t.query.has ? "?" : "", (int)t.query.n,
                   t.query.has ? t.query.p : "", t.frag.has ? "#" : "",
                   (int)t.frag.n, t.frag.has ? t.frag.p : "");
  free(path);
  return n >= 0 && (size_t)n < cap ? 0 : -1;
}

int ctui_wm_url_of_path(const char *path, const char *cwd, const char *home,
                        char *out, size_t cap) {
  char base[4096];
  const char *rest = path;
  if (path[0] == '~' && (path[1] == '/' || !path[1])) {
    if (!home || home[0] != '/') {
      return -1;
    }
    rest = path[1] ? path + 2 : "";
    if (snprintf(base, sizeof base, "%s/", home) >= (int)sizeof base) {
      return -1;
    }
  } else if (path[0] == '/') {
    rest = path + 1;
    snprintf(base, sizeof base, "/");
  } else if (!cwd || cwd[0] != '/' ||
             snprintf(base, sizeof base, "%s/", cwd) >= (int)sizeof base) {
    return -1;
  }
  /* base, then rest, both percent-encoded where a URL can't hold a byte */
  char url[8192];
  size_t o = (size_t)snprintf(url, sizeof url, "file://");
  for (int part = 0; part < 2; part++) {
    for (const char *c = part ? rest : base; *c; c++) {
      unsigned char u = (unsigned char)*c;
      int keep = (u >= 'a' && u <= 'z') || (u >= 'A' && u <= 'Z') ||
                 (u >= '0' && u <= '9') || strchr("/-._~!$&'()*+,;=:@", u);
      if (o + 4 >= sizeof url) {
        return -1;
      }
      o += keep ? (size_t)snprintf(url + o, 2, "%c", u)
                : (size_t)snprintf(url + o, 4, "%%%02X", u);
    }
  }
  /* "." and ".." gone, as a link's would */
  return ctui_wm_url_join(url, url, out, cap);
}
