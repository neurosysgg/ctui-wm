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

static int scheme_len(const char *text) {
  if (!((*text >= 'a' && *text <= 'z') || (*text >= 'A' && *text <= 'Z'))) {
    return 0;
  }

  int i = 1;
  while ((text[i] >= 'a' && text[i] <= 'z') ||
         (text[i] >= 'A' && text[i] <= 'Z') ||
         (text[i] >= '0' && text[i] <= '9') || text[i] == '+' ||
         text[i] == '-' || text[i] == '.') {
    i++;
  }

  return text[i] == ':' ? i : 0;
}

int ctui_wm_url_has_scheme(const char *text) { return scheme_len(text) > 0; }

int ctui_wm_url_origin(const char *url, char *out, size_t cap) {
  int len = scheme_len(url);
  if (!len || url[len + 1] != '/' || url[len + 2] != '/') {
    return -1;
  }

  const char *h = url + len + 3;
  size_t text_len = strcspn(h, "/?#\\");

  /* the host follows the userinfo's last '@' */
  for (size_t i = text_len; i > 0; i--) {
    if (h[i - 1] == '@') {
      h += i;
      text_len -= i;
      break;
    }
  }

  int https = len == 5 && !strncasecmp(url, "https", 5);
  int http = len == 4 && !strncasecmp(url, "http", 4);
  const char *dflt = https ? ":443" : http ? ":80" : NULL;

  if (dflt && text_len > strlen(dflt) &&
      !memcmp(h + text_len - strlen(dflt), dflt, strlen(dflt))) {
    text_len -= strlen(dflt);
  }

  if (!text_len || (size_t)len + 3 + text_len >= cap) {
    return -1;
  }

  for (int i = 0; i < len; i++) {
    out[i] = (char)tolower((unsigned char)url[i]);
  }

  memcpy(out + len, "://", 3);
  for (size_t i = 0; i < text_len; i++) {
    out[len + 3 + i] = (char)tolower((unsigned char)h[i]);
  }

  out[len + 3 + text_len] = '\0';
  return 0;
}

static void split(const char *text, URL *url) {
  memset(url, 0, sizeof *url);
  int len = scheme_len(text);

  if (len) {
    url->scheme = (PART){text, (size_t)len, 1};
    text += len + 1;
  }

  if (text[0] == '/' && text[1] == '/') {
    text += 2;
    size_t text_len = strcspn(text, "/?#");

    url->auth = (PART){text, text_len, 1};
    text += text_len;
  }

  size_t size = strcspn(text, "?#");
  url->path = (PART){text, size, 1};
  text += size;

  if (*text == '?') {
    text++;
    size = strcspn(text, "#");
    url->query = (PART){text, size, 1};
    text += size;
  }

  if (*text == '#') {
    text++;
    url->frag = (PART){text, strlen(text), 1};
  }
}

/* RFC 3986 5.2.4, in place: cur[0..len) -> cur[0..return) */
static size_t dots(char *cur, size_t len) {
  char *in = cur;
  char *end = cur + len;
  size_t out = 0;

  while (in < end) {
    size_t left = (size_t)(end - in);
    if (left >= 3 && !strncmp(in, "../", 3)) {
      in += 3;
    }

    else if (left >= 2 && !strncmp(in, "./", 2)) {
      in += 2;
    }

    else if (left >= 3 && !strncmp(in, "/./", 3)) {
      in += 2;
    }

    else if (left == 2 && !strncmp(in, "/.", 2)) {
      in[1] = '/';
      in += 1;
    }

    else if ((left >= 4 && !strncmp(in, "/../", 4)) ||
             (left == 3 && !strncmp(in, "/..", 3))) {
      if (left == 3) {
        in[2] = '/';
        in += 2;
      }

      else {
        in += 3;
      }

      /* the last segment written goes, with its '/' */
      while (out > 0 && cur[out - 1] != '/') {
        out--;
      }

      if (out > 0) {
        out--;
      }
    }

    else if ((left == 1 && in[0] == '.') ||
             (left == 2 && !strncmp(in, "..", 2))) {
      in = end;
    }

    else {
      /* the first segment of what's left (its leading '/' too) */
      size_t slot = in[0] == '/' ? 1 : 0;
      while (in + slot < end && in[slot] != '/') {
        slot++;
      }

      memmove(cur + out, in, slot);
      out += slot;
      in += slot;
    }
  }

  return out;
}

int ctui_wm_url_join(const char *base, const char *ref, char *out, size_t cap) {
  URL url;
  URL ref_url;
  URL target;

  split(base, &url);
  split(ref, &ref_url);
  size_t room = strlen(base) + strlen(ref) + 2;
  char *path = malloc(room);

  if (!path) {
    return -1;
  }

  size_t plen = 0;
  if (ref_url.scheme.has) {
    target = ref_url;
  }

  else {
    if (!url.scheme.has) {
      free(path);
      return -1;
    }

    target.scheme = url.scheme;
    target.frag = ref_url.frag;

    if (ref_url.auth.has) {
      target.auth = ref_url.auth;
      target.path = ref_url.path;
      target.query = ref_url.query;
    }

    else {
      target.auth = url.auth;
      if (!ref_url.path.n) {
        target.path = url.path;
        target.query = ref_url.query.has ? ref_url.query : url.query;
      }

      else {
        target.query = ref_url.query;
        if (ref_url.path.p[0] == '/') {
          target.path = ref_url.path;
        }

        else {
          /* merged: base's folder, then ref */
          if (url.auth.has && !url.path.n) {
            path[plen++] = '/';
          }

          else {
            size_t dir_len = url.path.n;
            while (dir_len > 0 && url.path.p[dir_len - 1] != '/') {
              dir_len--;
            }

            memcpy(path, url.path.p, dir_len);
            plen = dir_len;
          }

          memcpy(path + plen, ref_url.path.p, ref_url.path.n);
          plen += ref_url.path.n;
          target.path = (PART){NULL, 0, 1};
        }
      }
    }
  }

  if (target.path.p) {
    memcpy(path, target.path.p, target.path.n);
    plen = target.path.n;
  }

  plen = dots(path, plen);
  int written = snprintf(
      out, cap, "%.*s:%s%.*s%.*s%s%.*s%s%.*s", (int)target.scheme.n,
      target.scheme.p, target.auth.has ? "//" : "", (int)target.auth.n,
      target.auth.has ? target.auth.p : "", (int)plen, path,
      target.query.has ? "?" : "", (int)target.query.n,
      target.query.has ? target.query.p : "", target.frag.has ? "#" : "",
      (int)target.frag.n, target.frag.has ? target.frag.p : "");

  free(path);
  return written >= 0 && (size_t)written < cap ? 0 : -1;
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
  }

  else if (path[0] == '/') {
    rest = path + 1;
    snprintf(base, sizeof base, "/");
  }

  else if (!cwd || cwd[0] != '/' ||
           snprintf(base, sizeof base, "%s/", cwd) >= (int)sizeof base) {
    return -1;
  }

  /* base, then rest, both percent-encoded where a URL can't hold a byte */
  char url[8192];
  size_t written = (size_t)snprintf(url, sizeof url, "file://");

  for (int part = 0; part < 2; part++) {
    for (const char *c = part ? rest : base; *c; c++) {
      unsigned char byte = (unsigned char)*c;
      int keep = (byte >= 'a' && byte <= 'z') || (byte >= 'A' && byte <= 'Z') ||
                 (byte >= '0' && byte <= '9') ||
                 strchr("/-._~!$&'()*+,;=:@", byte);

      if (written + 4 >= sizeof url) {
        return -1;
      }

      written += keep ? (size_t)snprintf(url + written, 2, "%c", byte)
                      : (size_t)snprintf(url + written, 4, "%%%02X", byte);
    }
  }

  /* "." and ".." gone, as a link's would */
  return ctui_wm_url_join(url, url, out, cap);
}
