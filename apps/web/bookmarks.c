/* mkstemp, fdopen, strdup, strncasecmp are POSIX, not C11 */
#define _POSIX_C_SOURCE 200809L

#include "bookmarks.h"

#include "json/buf.h"

#include "ctui.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

int ctui_wm_bookmarks_path(char *out, size_t cap) {
  const char *xdg = getenv("XDG_DATA_HOME");
  const char *home = getenv("HOME");
  int written =
      xdg && xdg[0] == '/'
          ? snprintf(out, cap, "%s/ctui-web/bookmarks.html", xdg)
      : home && home[0]
          ? snprintf(out, cap, "%s/.local/share/ctui-web/bookmarks.html", home)
          : -1;

  return written > 0 && (size_t)written < cap ? 0 : -1;
}

void ctui_wm_bookmarks_free(CTUI_WM_BOOKMARKS *bookmarks) {
  for (int i = 0; i < bookmarks->n; i++) {
    free(bookmarks->b[i].url);
    free(bookmarks->b[i].title);
  }

  free(bookmarks->b);
  bookmarks->b = NULL;
  bookmarks->n = bookmarks->cap = 0;
}

/* text[0..text_len) with HTML's few entities decoded and blanks (control
 * characters too) collapsed, trimmed -- a URL's dropped: malloc'd */
static char *text_of(const char *text, size_t text_len, int url) {
  CTUI_BUF buf = {0};
  ctui_buf_add(&buf, "", 0);
  int space = 0;

  for (size_t i = 0; i < text_len;) {
    static const struct {
      const char *ent, *ch;
    } ents[] = {{"&amp;", "&"},   {"&lt;", "<"},  {"&gt;", ">"},
                {"&quot;", "\""}, {"&#39;", "'"}, {"&#x27;", "'"},
                {"&nbsp;", " "}};
    const char *ch = NULL;
    size_t used = 1;

    for (size_t end = 0; text[i] == '&' && end < sizeof ents / sizeof *ents;
         end++) {
      size_t elem_len = strlen(ents[end].ent);
      if (i + elem_len <= text_len &&
          !strncasecmp(text + i, ents[end].ent, elem_len)) {
        ch = ents[end].ch;
        used = elem_len;
        break;
      }
    }

    char byte = ch ? ch[0] : text[i];
    if ((unsigned char)byte <= 0x20 || byte == 0x7f) {
      space = !url && buf.len > 0;
    }

    else {
      if (space) {
        ctui_buf_add(&buf, " ", 1);
        space = 0;
      }

      ctui_buf_add(&buf, &byte, 1);
    }

    i += used;
  }

  return buf.s;
}

static int add(CTUI_WM_BOOKMARKS *bookmarks, char *url, char *title, int depth,
               int folder) {
  if ((!url && !folder) || !title) {
    free(url);
    free(title);
    return -1;
  }

  if (bookmarks->n == bookmarks->cap) {
    int new_cap = bookmarks->cap ? bookmarks->cap * 2 : 16;
    CTUI_WM_BOOKMARK *bookmark =
        realloc(bookmarks->b, (size_t)new_cap * sizeof *bookmark);

    if (!bookmark) {
      free(url);
      free(title);
      return -1;
    }

    bookmarks->b = bookmark;
    bookmarks->cap = new_cap;
  }

  bookmarks->b[bookmarks->n++] = (CTUI_WM_BOOKMARK){url, title, depth};
  return 0;
}

int ctui_wm_bookmarks_parent(const CTUI_WM_BOOKMARKS *bookmarks, int folder) {
  if (folder < 0 || folder >= bookmarks->n) {
    return -1;
  }

  for (int i = folder - 1; i >= 0; i--) {
    if (!bookmarks->b[i].url &&
        bookmarks->b[i].depth == bookmarks->b[folder].depth - 1) {
      return i;
    }
  }

  return -1;
}

/* text[at..end) at "<a ": the attribute name's value inside the tag (quoted
 * or not), into *values / *value_len: 1, or 0 */
static int attr(const char *text, size_t at, size_t end, const char *name,
                const char **values, size_t *value_len) {
  size_t nl = strlen(name);
  for (size_t i = at; i + nl < end; i++) {
    if ((text[i - 1] == ' ' || text[i - 1] == '\t' || text[i - 1] == '\n') &&
        !strncasecmp(text + i, name, nl) && text[i + nl] == '=') {
      size_t j = i + nl + 1;
      char quote =
          j < end && (text[j] == '"' || text[j] == '\'') ? text[j++] : 0;
      size_t slot = j;

      while (slot < end && (quote ? text[slot] != quote
                                  : text[slot] != ' ' && text[slot] != '>')) {
        slot++;
      }

      *values = text + j;
      *value_len = slot - j;
      return 1;
    }
  }

  return 0;
}

/* text[i..count) starts the tag name (any case), its next character a blank,
 * '>' or (closing) nothing more */
static int tag_is(const char *text, size_t i, size_t count, const char *name) {
  size_t len = strlen(name);
  return i + len < count && !strncasecmp(text + i, name, len) &&
         (text[i + len] == ' ' || text[i + len] == '\t' ||
          text[i + len] == '\n' || text[i + len] == '\r' ||
          text[i + len] == '>');
}

int ctui_wm_bookmarks_parse(CTUI_WM_BOOKMARKS *bookmarks, const char *text,
                            size_t len) {
  ctui_wm_bookmarks_free(bookmarks);
  /* the <DL>s open (the first is the top's); an entry is no deeper than
   * the one before it allows: one past a folder, else the same */
  int open = 0;
  int allowed = 0;

  for (size_t i = 0; i + 3 < len; i++) {
    if (text[i] != '<') {
      continue;
    }

    if (tag_is(text, i + 1, len, "dl")) {
      open++;
      continue;
    }

    if (text[i + 1] == '/' && tag_is(text, i + 2, len, "dl")) {
      open -= open > 0;
      continue;
    }

    int folder = tag_is(text, i + 1, len, "h3");
    if (!folder && !tag_is(text, i + 1, len, "a")) {
      continue;
    }

    const char *found = memchr(text + i, '>', len - i);
    if (!found) {
      break;
    }

    size_t tag_end = (size_t)(found - text);
    const char *href = NULL;
    size_t head_len = 0;

    if (!folder &&
        (!attr(text, i + 2, tag_end, "href", &href, &head_len) || !head_len)) {
      continue;
    }

    size_t text_at = tag_end + 1;
    size_t end = text_at;
    const char *close = folder ? "</h3" : "</a";

    while (end + 3 < len && strncasecmp(text + end, close, strlen(close))) {
      end++;
    }

    if (end + 3 >= len) {
      end = len;
    }

    int depth = open > 1 ? open - 1 : 0;
    depth = depth > allowed ? allowed : depth;
    char *url = folder ? NULL : text_of(href, head_len, 1);
    char *title = text_of(text + text_at, end - text_at, 0);

    if (!folder && url && !url[0]) {
      free(url); /* nothing but blanks */
      free(title);
    }

    else if (add(bookmarks, url, title, depth, folder) != 0) {
      return -1;
    }

    else {
      allowed = depth + folder;
    }

    i = end;
  }

  return bookmarks->n;
}

int ctui_wm_bookmarks_load(CTUI_WM_BOOKMARKS *bookmarks, const char *path) {
  memset(bookmarks, 0, sizeof *bookmarks);
  if (!path) {
    return 0;
  }

  snprintf(bookmarks->path, sizeof bookmarks->path, "%s", path);
  FILE *file = fopen(path, "rb");

  if (!file) {
    return 0;
  }

  CTUI_BUF out_buf = {0};
  char buf[8192];

  for (;;) {
    size_t got = fread(buf, 1, sizeof buf, file);
    ctui_buf_add(&out_buf, buf, got);

    if (got < sizeof buf || out_buf.len >= (8u << 20)) {
      break;
    }
  }

  fclose(file);
  int rc = out_buf.s
               ? ctui_wm_bookmarks_parse(bookmarks, out_buf.s, out_buf.len)
               : 0;

  free(out_buf.s);
  return rc < 0 ? -1 : 0;
}

/* `text` with &, <, >, " written as entities */
static void escaped(CTUI_BUF *buf, const char *text) {
  for (; *text; text++) {
    const char *end = *text == '&'   ? "&amp;"
                      : *text == '<' ? "&lt;"
                      : *text == '>' ? "&gt;"
                      : *text == '"' ? "&quot;"
                                     : NULL;
    if (end) {
      ctui_buf_add(buf, end, strlen(end));
    }

    else {
      ctui_buf_add(buf, text, 1);
    }
  }
}

char *ctui_wm_bookmarks_format(const CTUI_WM_BOOKMARKS *bookmarks,
                               size_t *len) {
  CTUI_BUF buf = {0};
  ctui_buf_printf(&buf,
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

  for (int i = 0; i < bookmarks->n; i++) {
    const CTUI_WM_BOOKMARK *bookmark = &bookmarks->b[i];
    for (; open > bookmark->depth; open--) {
      for (int depth = 0; depth < open; depth++) {
        ctui_buf_add(&buf, "    ", 4);
      }

      ctui_buf_add(&buf, "</DL><p>\n", 9);
    }

    for (int depth = 0; depth <= open; depth++) {
      ctui_buf_add(&buf, "    ", 4);
    }

    if (!bookmark->url) {
      ctui_buf_add(&buf, "<DT><H3>", 8);
      escaped(&buf, bookmark->title);
      ctui_buf_add(&buf, "</H3>\n", 6);

      for (int depth = 0; depth <= open; depth++) {
        ctui_buf_add(&buf, "    ", 4);
      }

      ctui_buf_add(&buf, "<DL><p>\n", 8);
      open++;
      continue;
    }

    ctui_buf_add(&buf, "<DT><A HREF=\"", 13);
    escaped(&buf, bookmark->url);
    ctui_buf_add(&buf, "\">", 2);
    escaped(&buf, bookmark->title);
    ctui_buf_add(&buf, "</A>\n", 5);
  }

  for (; open > 0; open--) {
    ctui_buf_add(&buf, "</DL><p>\n", 9);
  }

  ctui_buf_add(&buf, "</DL><p>\n", 9);
  *len = buf.s ? buf.len : 0;
  return buf.s;
}

/* path's folder and its parents made */
static int mkdirs(const char *path) {
  char file_path[4096];
  snprintf(file_path, sizeof file_path, "%s", path);

  for (char *c = file_path + 1; *c; c++) {
    if (*c == '/') {
      *c = '\0';
      if (mkdir(file_path, 0700) != 0 && errno != EEXIST) {
        return -1;
      }

      *c = '/';
    }
  }

  return 0;
}

static int save(const CTUI_WM_BOOKMARKS *bookmarks) {
  if (!bookmarks->path[0]) {
    return 0;
  }

  size_t len;
  char *text = ctui_wm_bookmarks_format(bookmarks, &len);
  char tmp[sizeof bookmarks->path + 16];
  snprintf(tmp, sizeof tmp, "%s.XXXXXX", bookmarks->path);
  int fd = text && mkdirs(bookmarks->path) == 0 ? mkstemp(tmp) : -1;
  FILE *file = fd >= 0 ? fdopen(fd, "w") : NULL;
  int ok = file && fwrite(text, 1, len, file) == len;

  if (file) {
    ok &= fclose(file) == 0;
  }

  else if (fd >= 0) {
    close(fd);
  }

  ok = ok && rename(tmp, bookmarks->path) == 0;
  if (!ok) {
    if (fd >= 0) {
      unlink(tmp);
    }

    ctui_logf(E_WRN, "[CTUI_WM:WEB] - bookmarks: can't write %s\n",
              bookmarks->path);
  }

  free(text);
  return ok ? 0 : -1;
}

int ctui_wm_bookmarks_add(CTUI_WM_BOOKMARKS *bookmarks, const char *url,
                          const char *title) {
  for (int i = 0; i < bookmarks->n; i++) {
    if (bookmarks->b[i].url && !strcmp(bookmarks->b[i].url, url)) {
      return 0;
    }
  }

  if (add(bookmarks, strdup(url), strdup(title && title[0] ? title : url), 0,
          0) != 0) {
    return -1;
  }

  if (save(bookmarks) != 0) {
    bookmarks->n--;
    free(bookmarks->b[bookmarks->n].url);
    free(bookmarks->b[bookmarks->n].title);

    return -1;
  }

  return 1;
}

int ctui_wm_bookmarks_set_folder(CTUI_WM_BOOKMARKS *bookmarks,
                                 const char *title, const CTUI_WM_BOOKMARK *in,
                                 int count) {
  /* where the folder is, and where what it holds ends */
  int at = -1;
  for (int i = 0; i < bookmarks->n && at < 0; i++) {
    at = !bookmarks->b[i].url && bookmarks->b[i].depth == 0 &&
                 !strcmp(bookmarks->b[i].title, title)
             ? i
             : -1;
  }

  int end = at < 0 ? bookmarks->n : at + 1;
  while (at >= 0 && end < bookmarks->n && bookmarks->b[end].depth > 0) {
    end++;
  }

  /* the new list made apart: on failure `bookmarks` stays as it was */
  CTUI_WM_BOOKMARKS new_marks = {0};
  int ok = 1;

  for (int i = 0; ok && i < (at < 0 ? bookmarks->n : at); i++) {
    const CTUI_WM_BOOKMARK *bookmark = &bookmarks->b[i];
    ok = add(&new_marks, bookmark->url ? strdup(bookmark->url) : NULL,
             strdup(bookmark->title), bookmark->depth, !bookmark->url) == 0;
  }

  ok = ok && add(&new_marks, NULL, strdup(title), 0, 1) == 0;
  for (int i = 0; ok && i < count; i++) {
    const CTUI_WM_BOOKMARK *bookmark = &in[i];
    const char *text = bookmark->title && bookmark->title[0] ? bookmark->title
                       : bookmark->url                       ? bookmark->url
                                                             : "";

    ok = add(&new_marks, bookmark->url ? strdup(bookmark->url) : NULL,
             strdup(text), bookmark->depth + 1, !bookmark->url) == 0;
  }

  for (int i = end; ok && i < bookmarks->n; i++) {
    const CTUI_WM_BOOKMARK *bookmark = &bookmarks->b[i];
    ok = add(&new_marks, bookmark->url ? strdup(bookmark->url) : NULL,
             strdup(bookmark->title), bookmark->depth, !bookmark->url) == 0;
  }

  if (!ok) {
    ctui_wm_bookmarks_free(&new_marks);
    return -1;
  }

  snprintf(new_marks.path, sizeof new_marks.path, "%s", bookmarks->path);
  ctui_wm_bookmarks_free(bookmarks);
  *bookmarks = new_marks;

  return save(bookmarks);
}
