/* mkstemp, fdopen, strdup, strncasecmp are POSIX, not C11 */
#define _POSIX_C_SOURCE 200809L

#include "bookmarks.h"

#include "base/json.h"

#include "ctui.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

int ctui_wm_bookmarks_path(char *out, size_t cap) {
  const char *xdg = getenv("XDG_DATA_HOME"), *home = getenv("HOME");
  int n =
      xdg && xdg[0] == '/'
          ? snprintf(out, cap, "%s/ctui-web/bookmarks.html", xdg)
      : home && home[0]
          ? snprintf(out, cap, "%s/.local/share/ctui-web/bookmarks.html", home)
          : -1;
  return n > 0 && (size_t)n < cap ? 0 : -1;
}

void ctui_wm_bookmarks_free(CTUI_WM_BOOKMARKS *bm) {
  for (int i = 0; i < bm->n; i++) {
    free(bm->b[i].url);
    free(bm->b[i].title);
  }
  free(bm->b);
  bm->b = NULL;
  bm->n = bm->cap = 0;
}

/* s[0..n) with HTML's few entities decoded and blanks (control
 * characters too) collapsed, trimmed -- a URL's dropped: malloc'd */
static char *text_of(const char *s, size_t n, int url) {
  CTUI_WM_BUF b = {0};
  ctui_wm_buf_add(&b, "", 0);
  int space = 0;
  for (size_t i = 0; i < n;) {
    static const struct {
      const char *ent, *ch;
    } ents[] = {{"&amp;", "&"},   {"&lt;", "<"},  {"&gt;", ">"},
                {"&quot;", "\""}, {"&#39;", "'"}, {"&#x27;", "'"},
                {"&nbsp;", " "}};
    const char *ch = NULL;
    size_t k = 1;
    for (size_t e = 0; s[i] == '&' && e < sizeof ents / sizeof *ents; e++) {
      size_t el = strlen(ents[e].ent);
      if (i + el <= n && !strncasecmp(s + i, ents[e].ent, el)) {
        ch = ents[e].ch;
        k = el;
        break;
      }
    }
    char c = ch ? ch[0] : s[i];
    if ((unsigned char)c <= 0x20 || c == 0x7f) {
      space = !url && b.len > 0;
    } else {
      if (space) {
        ctui_wm_buf_add(&b, " ", 1);
        space = 0;
      }
      ctui_wm_buf_add(&b, &c, 1);
    }
    i += k;
  }
  return b.s;
}

static int add(CTUI_WM_BOOKMARKS *bm, char *url, char *title, int depth,
               int folder) {
  if ((!url && !folder) || !title) {
    free(url);
    free(title);
    return -1;
  }
  if (bm->n == bm->cap) {
    int c = bm->cap ? bm->cap * 2 : 16;
    CTUI_WM_BOOKMARK *g = realloc(bm->b, (size_t)c * sizeof *g);
    if (!g) {
      free(url);
      free(title);
      return -1;
    }
    bm->b = g;
    bm->cap = c;
  }
  bm->b[bm->n++] = (CTUI_WM_BOOKMARK){url, title, depth};
  return 0;
}

int ctui_wm_bookmarks_parent(const CTUI_WM_BOOKMARKS *bm, int folder) {
  if (folder < 0 || folder >= bm->n) {
    return -1;
  }
  for (int i = folder - 1; i >= 0; i--) {
    if (!bm->b[i].url && bm->b[i].depth == bm->b[folder].depth - 1) {
      return i;
    }
  }
  return -1;
}

/* s[at..n) at "<a ": the attribute name's value inside the tag (quoted
 * or not), into *v / *vn: 1, or 0 */
static int attr(const char *s, size_t at, size_t end, const char *name,
                const char **v, size_t *vn) {
  size_t nl = strlen(name);
  for (size_t i = at; i + nl < end; i++) {
    if ((s[i - 1] == ' ' || s[i - 1] == '\t' || s[i - 1] == '\n') &&
        !strncasecmp(s + i, name, nl) && s[i + nl] == '=') {
      size_t j = i + nl + 1;
      char q = j < end && (s[j] == '"' || s[j] == '\'') ? s[j++] : 0;
      size_t k = j;
      while (k < end && (q ? s[k] != q : s[k] != ' ' && s[k] != '>')) {
        k++;
      }
      *v = s + j;
      *vn = k - j;
      return 1;
    }
  }
  return 0;
}

/* s[i..n) starts the tag name (any case), its next character a blank,
 * '>' or (closing) nothing more */
static int tag_is(const char *s, size_t i, size_t n, const char *name) {
  size_t k = strlen(name);
  return i + k < n && !strncasecmp(s + i, name, k) &&
         (s[i + k] == ' ' || s[i + k] == '\t' || s[i + k] == '\n' ||
          s[i + k] == '\r' || s[i + k] == '>');
}

int ctui_wm_bookmarks_parse(CTUI_WM_BOOKMARKS *bm, const char *s, size_t n) {
  ctui_wm_bookmarks_free(bm);
  /* the <DL>s open (the first is the top's); an entry is no deeper than
   * the one before it allows: one past a folder, else the same */
  int open = 0, allowed = 0;
  for (size_t i = 0; i + 3 < n; i++) {
    if (s[i] != '<') {
      continue;
    }
    if (tag_is(s, i + 1, n, "dl")) {
      open++;
      continue;
    }
    if (s[i + 1] == '/' && tag_is(s, i + 2, n, "dl")) {
      open -= open > 0;
      continue;
    }
    int folder = tag_is(s, i + 1, n, "h3");
    if (!folder && !tag_is(s, i + 1, n, "a")) {
      continue;
    }
    const char *gt = memchr(s + i, '>', n - i);
    if (!gt) {
      break;
    }
    size_t tag_end = (size_t)(gt - s);
    const char *href = NULL;
    size_t hn = 0;
    if (!folder && (!attr(s, i + 2, tag_end, "href", &href, &hn) || !hn)) {
      continue;
    }
    size_t t = tag_end + 1, e = t;
    const char *close = folder ? "</h3" : "</a";
    while (e + 3 < n && strncasecmp(s + e, close, strlen(close))) {
      e++;
    }
    if (e + 3 >= n) {
      e = n;
    }
    int depth = open > 1 ? open - 1 : 0;
    depth = depth > allowed ? allowed : depth;
    char *url = folder ? NULL : text_of(href, hn, 1);
    char *title = text_of(s + t, e - t, 0);
    if (!folder && url && !url[0]) {
      free(url); /* nothing but blanks */
      free(title);
    } else if (add(bm, url, title, depth, folder) != 0) {
      return -1;
    } else {
      allowed = depth + folder;
    }
    i = e;
  }
  return bm->n;
}

int ctui_wm_bookmarks_load(CTUI_WM_BOOKMARKS *bm, const char *path) {
  memset(bm, 0, sizeof *bm);
  if (!path) {
    return 0;
  }
  snprintf(bm->path, sizeof bm->path, "%s", path);
  FILE *f = fopen(path, "rb");
  if (!f) {
    return 0;
  }
  CTUI_WM_BUF b = {0};
  char buf[8192];
  for (;;) {
    size_t k = fread(buf, 1, sizeof buf, f);
    ctui_wm_buf_add(&b, buf, k);
    if (k < sizeof buf || b.len >= (8u << 20)) {
      break;
    }
  }
  fclose(f);
  int rc = b.s ? ctui_wm_bookmarks_parse(bm, b.s, b.len) : 0;
  free(b.s);
  return rc < 0 ? -1 : 0;
}

/* s with &, <, >, " written as entities */
static void escaped(CTUI_WM_BUF *b, const char *s) {
  for (; *s; s++) {
    const char *e = *s == '&'   ? "&amp;"
                    : *s == '<' ? "&lt;"
                    : *s == '>' ? "&gt;"
                    : *s == '"' ? "&quot;"
                                : NULL;
    if (e) {
      ctui_wm_buf_add(b, e, strlen(e));
    } else {
      ctui_wm_buf_add(b, s, 1);
    }
  }
}

char *ctui_wm_bookmarks_format(const CTUI_WM_BOOKMARKS *bm, size_t *len) {
  CTUI_WM_BUF b = {0};
  ctui_wm_buf_printf(&b,
                     "<!DOCTYPE NETSCAPE-Bookmark-file-1>\n"
                     "<!-- This is an automatically generated file.\n"
                     "     It will be read and overwritten.\n"
                     "     DO NOT EDIT! -->\n"
                     "<META HTTP-EQUIV=\"Content-Type\" CONTENT=\"text/html; "
                     "charset=UTF-8\">\n"
                     "<TITLE>Bookmarks</TITLE>\n<H1>Bookmarks</H1>\n"
                     "<DL><p>\n");
  /* the folders open (each a <DL> of its own) */
  int open = 0;
  for (int i = 0; i < bm->n; i++) {
    const CTUI_WM_BOOKMARK *k = &bm->b[i];
    for (; open > k->depth; open--) {
      for (int d = 0; d < open; d++) {
        ctui_wm_buf_add(&b, "    ", 4);
      }
      ctui_wm_buf_add(&b, "</DL><p>\n", 9);
    }
    for (int d = 0; d <= open; d++) {
      ctui_wm_buf_add(&b, "    ", 4);
    }
    if (!k->url) {
      ctui_wm_buf_add(&b, "<DT><H3>", 8);
      escaped(&b, k->title);
      ctui_wm_buf_add(&b, "</H3>\n", 6);
      for (int d = 0; d <= open; d++) {
        ctui_wm_buf_add(&b, "    ", 4);
      }
      ctui_wm_buf_add(&b, "<DL><p>\n", 8);
      open++;
      continue;
    }
    ctui_wm_buf_add(&b, "<DT><A HREF=\"", 13);
    escaped(&b, k->url);
    ctui_wm_buf_add(&b, "\">", 2);
    escaped(&b, k->title);
    ctui_wm_buf_add(&b, "</A>\n", 5);
  }
  for (; open > 0; open--) {
    ctui_wm_buf_add(&b, "</DL><p>\n", 9);
  }
  ctui_wm_buf_add(&b, "</DL><p>\n", 9);
  *len = b.s ? b.len : 0;
  return b.s;
}

/* path's folder and its parents made */
static int mkdirs(const char *path) {
  char p[4096];
  snprintf(p, sizeof p, "%s", path);
  for (char *c = p + 1; *c; c++) {
    if (*c == '/') {
      *c = '\0';
      if (mkdir(p, 0700) != 0 && errno != EEXIST) {
        return -1;
      }
      *c = '/';
    }
  }
  return 0;
}

static int save(const CTUI_WM_BOOKMARKS *bm) {
  if (!bm->path[0]) {
    return 0;
  }
  size_t len;
  char *s = ctui_wm_bookmarks_format(bm, &len);
  char tmp[sizeof bm->path + 16];
  snprintf(tmp, sizeof tmp, "%s.XXXXXX", bm->path);
  int fd = s && mkdirs(bm->path) == 0 ? mkstemp(tmp) : -1;
  FILE *f = fd >= 0 ? fdopen(fd, "w") : NULL;
  int ok = f && fwrite(s, 1, len, f) == len;
  if (f) {
    ok &= fclose(f) == 0;
  } else if (fd >= 0) {
    close(fd);
  }
  ok = ok && rename(tmp, bm->path) == 0;
  if (!ok) {
    if (fd >= 0) {
      unlink(tmp);
    }
    ctui_logf(E_WRN, "[CTUI_WM:WEB] - bookmarks: can't write %s\n", bm->path);
  }
  free(s);
  return ok ? 0 : -1;
}

int ctui_wm_bookmarks_add(CTUI_WM_BOOKMARKS *bm, const char *url,
                          const char *title) {
  for (int i = 0; i < bm->n; i++) {
    if (bm->b[i].url && !strcmp(bm->b[i].url, url)) {
      return 0;
    }
  }
  if (add(bm, strdup(url), strdup(title && title[0] ? title : url), 0, 0) !=
      0) {
    return -1;
  }
  if (save(bm) != 0) {
    bm->n--;
    free(bm->b[bm->n].url);
    free(bm->b[bm->n].title);
    return -1;
  }
  return 1;
}

int ctui_wm_bookmarks_set_folder(CTUI_WM_BOOKMARKS *bm, const char *title,
                                 const CTUI_WM_BOOKMARK *in, int n) {
  /* where the folder is, and where what it holds ends */
  int at = -1;
  for (int i = 0; i < bm->n && at < 0; i++) {
    at = !bm->b[i].url && bm->b[i].depth == 0 && !strcmp(bm->b[i].title, title)
             ? i
             : -1;
  }
  int end = at < 0 ? bm->n : at + 1;
  while (at >= 0 && end < bm->n && bm->b[end].depth > 0) {
    end++;
  }
  /* the new list made apart: on failure bm stays as it was */
  CTUI_WM_BOOKMARKS nb = {0};
  int ok = 1;
  for (int i = 0; ok && i < (at < 0 ? bm->n : at); i++) {
    const CTUI_WM_BOOKMARK *b = &bm->b[i];
    ok = add(&nb, b->url ? strdup(b->url) : NULL, strdup(b->title), b->depth,
             !b->url) == 0;
  }
  ok = ok && add(&nb, NULL, strdup(title), 0, 1) == 0;
  for (int i = 0; ok && i < n; i++) {
    const CTUI_WM_BOOKMARK *b = &in[i];
    const char *t = b->title && b->title[0] ? b->title : b->url ? b->url : "";
    ok = add(&nb, b->url ? strdup(b->url) : NULL, strdup(t), b->depth + 1,
             !b->url) == 0;
  }
  for (int i = end; ok && i < bm->n; i++) {
    const CTUI_WM_BOOKMARK *b = &bm->b[i];
    ok = add(&nb, b->url ? strdup(b->url) : NULL, strdup(b->title), b->depth,
             !b->url) == 0;
  }
  if (!ok) {
    ctui_wm_bookmarks_free(&nb);
    return -1;
  }
  snprintf(nb.path, sizeof nb.path, "%s", bm->path);
  ctui_wm_bookmarks_free(bm);
  *bm = nb;
  return save(bm);
}
