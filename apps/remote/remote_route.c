/* ctui-remote's routing: phpanta's public/.htaccess as code (the build
 * stamp stripped, real files served, everything else to index.php), and
 * what a served file's headers say */
#define _DEFAULT_SOURCE
#include "remote_server.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>

/* "v-" and 8 lowercase hex digits: tools/build-assets.mjs's stamp */
static int stamp(const char *seg, size_t len) {
  if (len != 10 || seg[0] != 'v' || seg[1] != '-') {
    return 0;
  }
  for (size_t i = 2; i < len; i++) {
    if (!isxdigit((unsigned char)seg[i]) || isupper((unsigned char)seg[i])) {
      return 0;
    }
  }
  return 1;
}

static const char *ext_of(const char *file) {
  const char *slash = strrchr(file, '/');
  const char *dot = strrchr(slash ? slash : file, '.');
  return dot ? dot + 1 : "";
}

void ctui_wm_remote_route(const char *root, const char *path,
                          CTUI_WM_REMOTE_ROUTE *out) {
  memset(out, 0, sizeof *out);
  out->kind = CTUI_WM_REMOTE_CGI;
  if (path[0] != '/') {
    out->kind = CTUI_WM_REMOTE_BAD;
    return;
  }
  /* the path again, segment by segment: empty ones dropped, ".." refused
   * (the router never sees it), a dot-segment or file goes to it */
  char rel[PATH_MAX];
  size_t n = 0;
  int seg_no = 0, dotted = 0;
  const char *first = NULL, *second = NULL;
  for (const char *p = path; *p;) {
    while (*p == '/') {
      p++;
    }
    size_t len = strcspn(p, "/");
    if (len == 0) {
      break;
    }
    if ((len == 2 && p[0] == '.' && p[1] == '.') || (len == 1 && p[0] == '.')) {
      out->kind = CTUI_WM_REMOTE_BAD;
      return;
    }
    dotted |= p[0] == '.';
    /* /assets/js/v-XXXXXXXX/... or /assets/css/...: the stamp goes */
    if (seg_no == 2 && first && second && stamp(p, len) &&
        !strncmp(first, "assets/", 7) &&
        (!strncmp(second, "js/", 3) || !strncmp(second, "css/", 4))) {
      out->immutable = 1;
    } else {
      if (n + len + 2 > sizeof rel) {
        return; /* too long for a file: the router's */
      }
      rel[n++] = '/';
      memcpy(rel + n, p, len);
      n += len;
    }
    if (seg_no == 0) {
      first = p;
    } else if (seg_no == 1) {
      second = p;
    }
    seg_no++;
    p += len;
  }
  rel[n] = '\0';
  if (dotted || n == 0) {
    return;
  }
  const char *ext = ext_of(rel);
  if (!strncasecmp(ext, "php", 3) || !strcasecmp(ext, "phtml") ||
      !strcasecmp(ext, "phar")) {
    return; /* scripts are never served, nor run but for the router */
  }
  char full[PATH_MAX], real[PATH_MAX];
  struct stat st;
  if (snprintf(full, sizeof full, "%s%s", root, rel) >= (int)sizeof full ||
      !realpath(full, real) || stat(real, &st) != 0 || !S_ISREG(st.st_mode)) {
    return;
  }
  /* a symlink leading out of the root: not ours to serve */
  size_t rl = strlen(root);
  if (strncmp(real, root, rl) != 0 || real[rl] != '/') {
    return;
  }
  out->kind = CTUI_WM_REMOTE_FILE;
  snprintf(out->file, sizeof out->file, "%s", real);
}

static const struct {
  const char *ext, *type;
} MIME[] = {
    {"html", "text/html; charset=utf-8"},
    {"htm", "text/html; charset=utf-8"},
    {"css", "text/css; charset=utf-8"},
    {"js", "text/javascript; charset=utf-8"},
    {"mjs", "text/javascript; charset=utf-8"},
    {"map", "application/json"},
    {"json", "application/json"},
    {"webmanifest", "application/manifest+json"},
    {"txt", "text/plain; charset=utf-8"},
    {"svg", "image/svg+xml"},
    {"png", "image/png"},
    {"jpg", "image/jpeg"},
    {"jpeg", "image/jpeg"},
    {"gif", "image/gif"},
    {"ico", "image/vnd.microsoft.icon"},
    {"webp", "image/webp"},
    {"avif", "image/avif"},
    {"woff", "font/woff"},
    {"woff2", "font/woff2"},
    {"wasm", "application/wasm"},
};

const char *ctui_wm_remote_mime(const char *file) {
  const char *ext = ext_of(file);
  for (size_t i = 0; i < sizeof MIME / sizeof *MIME; i++) {
    if (!strcasecmp(ext, MIME[i].ext)) {
      return MIME[i].type;
    }
  }
  return "application/octet-stream";
}

/* .htaccess's tiers: what carries behaviour an hour (a year when its URL
 * names its content), pictures and fonts 30 days */
const char *ctui_wm_remote_cache(const char *file, int immutable) {
  const char *ext = ext_of(file);
  static const char *const CODE[] = {"css", "js", "mjs", "map"};
  static const char *const MEDIA[] = {"svg", "png",  "jpg",  "jpeg", "gif",
                                      "ico", "webp", "avif", "woff", "woff2"};
  for (size_t i = 0; i < sizeof CODE / sizeof *CODE; i++) {
    if (!strcasecmp(ext, CODE[i])) {
      return immutable ? "public, max-age=31536000, immutable"
                       : "public, max-age=3600";
    }
  }
  for (size_t i = 0; i < sizeof MEDIA / sizeof *MEDIA; i++) {
    if (!strcasecmp(ext, MEDIA[i])) {
      return "public, max-age=2592000";
    }
  }
  return "";
}
