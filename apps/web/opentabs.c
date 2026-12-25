/* mkstemp, strndup are POSIX, not C11 */
#define _POSIX_C_SOURCE 200809L

#include "opentabs.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define FILE_MAX (4 << 20)
#define FIRST "ctui-web tabs 1"

int ctui_wm_web_opentabs_path(char *out, size_t cap) {
  const char *xdg = getenv("XDG_STATE_HOME");
  const char *home = getenv("HOME");
  int written = xdg && xdg[0] == '/'
                    ? snprintf(out, cap, "%s/ctui-web/tabs", xdg)
                : home && home[0]
                    ? snprintf(out, cap, "%s/.local/state/ctui-web/tabs", home)
                    : -1;

  return written > 0 && (size_t)written < cap ? 0 : -1;
}

/* `text` as a field: tabs and line breaks (and other controls) as spaces */
static void put_field(CTUI_BUF *buf, const char *text) {
  char title[512];
  size_t field_len = 0;

  for (; text && *text; text++) {
    if (field_len + 1 == sizeof title) {
      ctui_buf_add(buf, title, field_len);
      field_len = 0;
    }

    title[field_len++] = (unsigned char)*text < 0x20 ? ' ' : *text;
  }

  if (field_len) {
    ctui_buf_add(buf, title, field_len);
  }
}

void ctui_wm_web_opentabs_begin(CTUI_BUF *buf) {
  ctui_buf_add(buf, FIRST "\n", sizeof FIRST);
}

void ctui_wm_web_opentabs_tab(CTUI_BUF *buf, int shown, const char *name) {
  ctui_buf_printf(buf, "tab\t%d\t", shown ? 1 : 0);
  put_field(buf, name);
  ctui_buf_add(buf, "\n", 1);
}

void ctui_wm_web_opentabs_page(CTUI_BUF *buf, int where, const char *url,
                               const char *title, int top, int sel) {
  ctui_buf_printf(buf, "%s\t%d\t%d\t",
                  where < 0   ? "back"
                  : where > 0 ? "fwd"
                              : "here",
                  top, sel);
  put_field(buf, url);
  ctui_buf_add(buf, "\t", 1);
  put_field(buf, title);
  ctui_buf_add(buf, "\n", 1);
}

static void tab_free(CTUI_WM_WEB_OPENTAB *opentab) {
  for (int i = 0; i < opentab->n; i++) {
    free(opentab->pages[i].url);
    free(opentab->pages[i].title);
  }

  free(opentab->pages);
  memset(opentab, 0, sizeof *opentab);
}

void ctui_wm_web_opentabs_free(CTUI_WM_WEB_OPENTABS *opentabs) {
  for (int i = 0; i < opentabs->n; i++) {
    tab_free(&opentabs->tabs[i]);
  }

  opentabs->n = 0;
  opentabs->shown = 0;
}

/* the line's fields split at its tabs into `fields` (in place: `line` is
 * ours), how many */
static int split(char *line, char **fields, int max) {
  int count = 0;
  fields[count++] = line;

  for (char *c = line; *c && count < max; c++) {
    if (*c == '\t') {
      *c = '\0';
      fields[count++] = c + 1;
    }
  }

  return count;
}

/* a number's field: -1 up to a million, else bad (*ok 0) */
static int num(const char *text, int *ok) {
  char *end;
  long number = strtol(text, &end, 10);

  if (end == text || *end || number < -1 || number > 1000000) {
    *ok = 0;
    return -1;
  }

  return (int)number;
}

/* the last tab read done: kept if it shows a page, its pages each way cut
 * to the most */
static void tab_end(CTUI_WM_WEB_OPENTABS *opentabs) {
  CTUI_WM_WEB_OPENTAB *opentab =
      opentabs->n ? &opentabs->tabs[opentabs->n - 1] : NULL;
  if (!opentab) {
    return;
  }

  if (opentab->here < 0) {
    tab_free(opentab);
    if (opentabs->shown == opentabs->n - 1) {
      opentabs->shown = 0;
    }

    opentabs->n--;
    return;
  }

  int over = opentab->here - CTUI_WM_WEB_OPENTABS_STOPS;
  for (int i = 0; i < over; i++) {
    free(opentab->pages[i].url);
    free(opentab->pages[i].title);
  }

  if (over > 0) {
    memmove(opentab->pages, opentab->pages + over,
            (size_t)(opentab->n - over) * sizeof *opentab->pages);
    opentab->n -= over;
    opentab->here -= over;
  }
}

static void parse_line(CTUI_WM_WEB_OPENTABS *opentabs, char *line) {
  char *fields[6];
  int field_count = split(line, fields, 6);
  int ok = 1;

  if (!strcmp(fields[0], "tab") && field_count >= 2) {
    tab_end(opentabs);
    if (opentabs->n == CTUI_WM_WEB_OPENTABS_MAX) {
      return;
    }

    CTUI_WM_WEB_OPENTAB *tab = &opentabs->tabs[opentabs->n++];
    memset(tab, 0, sizeof *tab);
    tab->here = -1;
    snprintf(tab->name, sizeof tab->name, "%s",
             field_count >= 3 ? fields[2] : "");

    if (!strcmp(fields[1], "1")) {
      opentabs->shown = opentabs->n - 1;
    }

    return;
  }

  int where = !strcmp(fields[0], "back")   ? -1
              : !strcmp(fields[0], "here") ? 0
              : !strcmp(fields[0], "fwd")  ? 1
                                           : 2;
  CTUI_WM_WEB_OPENTAB *opentab =
      opentabs->n ? &opentabs->tabs[opentabs->n - 1] : NULL;

  if (where == 2 || field_count < 4 || !opentab || !*fields[3]) {
    return;
  }

  int top = num(fields[1], &ok);
  int sel = num(fields[2], &ok);

  /* back pages before the one shown, forward ones after it, one shown */
  if (!ok || (where < 0 && opentab->here >= 0) ||
      (where == 0 && opentab->here >= 0) || (where > 0 && opentab->here < 0) ||
      (where > 0 && opentab->n - opentab->here > CTUI_WM_WEB_OPENTABS_STOPS)) {
    return;
  }

  CTUI_WM_WEB_OPENPAGE *openpage = realloc(
      opentab->pages, (size_t)(opentab->n + 1) * sizeof *opentab->pages);
  if (!openpage) {
    return;
  }

  opentab->pages = openpage;
  CTUI_WM_WEB_OPENPAGE *page = &opentab->pages[opentab->n];

  page->url = strdup(fields[3]);
  page->title = strdup(field_count >= 5 ? fields[4] : "");
  page->top = top;
  page->sel = sel;

  if (!page->url || !page->title) {
    free(page->url);
    free(page->title);
    return;
  }

  if (where == 0) {
    opentab->here = opentab->n;
  }

  opentab->n++;
}

void ctui_wm_web_opentabs_parse(CTUI_WM_WEB_OPENTABS *opentabs,
                                const char *text, size_t len) {
  ctui_wm_web_opentabs_free(opentabs);
  size_t text_len = strlen(FIRST);

  if (len < text_len + 1 || memcmp(text, FIRST, text_len) ||
      text[text_len] != '\n') {
    return;
  }

  char *line = NULL;
  for (size_t i = text_len + 1; i < len;) {
    const char *newline = memchr(text + i, '\n', len - i);
    size_t line_len = newline ? (size_t)(newline - (text + i)) : len - i;
    char *buf = realloc(line, line_len + 1);

    if (!buf) {
      break;
    }

    line = buf;
    memcpy(line, text + i, line_len);
    line[line_len] = '\0';
    i += line_len + 1;
    /* a NUL inside ends the line there: a field can't hold one */
    parse_line(opentabs, line);
  }

  free(line);
  tab_end(opentabs);

  if (opentabs->shown >= opentabs->n) {
    opentabs->shown = 0;
  }
}

void ctui_wm_web_opentabs_load(CTUI_WM_WEB_OPENTABS *opentabs,
                               const char *path) {
  ctui_wm_web_opentabs_free(opentabs);
  FILE *file = path ? fopen(path, "r") : NULL;

  if (!file) {
    return;
  }

  char *buf = malloc(FILE_MAX);
  size_t got = buf ? fread(buf, 1, FILE_MAX, file) : 0;

  fclose(file);
  if (buf) {
    ctui_wm_web_opentabs_parse(opentabs, buf, got);
  }

  free(buf);
}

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

int ctui_wm_web_opentabs_save(const char *path, const char *text, size_t len) {
  char tmp[4096 + 16];
  if (!path ||
      snprintf(tmp, sizeof tmp, "%s.XXXXXX", path) >= (int)sizeof tmp) {
    return -1;
  }

  int fd = mkdirs(path) == 0 ? mkstemp(tmp) : -1;
  FILE *file = fd >= 0 ? fdopen(fd, "w") : NULL;

  if (!file) {
    if (fd >= 0) {
      close(fd);
      unlink(tmp);
    }

    return -1;
  }

  int ok = fwrite(text, 1, len, file) == len;
  if (fclose(file) != 0 || !ok || rename(tmp, path) != 0) {
    unlink(tmp);
    return -1;
  }

  return 0;
}
