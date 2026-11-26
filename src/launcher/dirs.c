/* Recent directories (dirs.h). */
/* strdup, flock and mkdir's modes are POSIX / BSD, not C11 */
#define _DEFAULT_SOURCE

#include "launcher/dirs.h"

#include "base/fileread.h"
#include "ctui.h"

#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>

void ctui_wm_dirs_free(CTUI_WM_DIRS *ds) {
  for (int i = 0; i < ds->count; i++) {
    free(ds->d[i].path);
    free(ds->d[i].prog);
  }
  free(ds->d);
  ds->d = NULL;
  ds->count = ds->cap = 0;
}

/* the launcher's hist_weight() (launcher.c): the same scale, so a
 * directory and a launch rank alike */
int ctui_wm_dirs_weight(const CTUI_WM_DIR *d, long now) {
  long age = now - d->last;
  int w = age < 86400 ? 8 : age < 7 * 86400 ? 4 : age < 30 * 86400 ? 2 : 1;
  long s = (long)d->count * w * 5;
  return s > 999 ? 999 : (int)s;
}

static int dirs_max(const CTUI_WM_DIRS *ds) {
  return ds->max > 0 ? ds->max : CTUI_WM_DIRS_MAX;
}

static int same_prog(const char *a, const char *b) {
  return a == b || (a && b && strcmp(a, b) == 0);
}

static int add_entry(CTUI_WM_DIRS *ds, const char *prog, const char *path,
                     long now) {
  if (!path || path[0] != '/' || (prog && !*prog)) {
    return 0;
  }
  char p[4096];
  size_t n = strlen(path);
  while (n > 1 && path[n - 1] == '/') {
    n--;
  }
  if (n >= sizeof p) {
    return 0;
  }
  memcpy(p, path, n);
  p[n] = '\0';
  const char *home = getenv("HOME");
  if (strcmp(p, "/") == 0 || (home && strcmp(p, home) == 0)) {
    return 0;
  }
  for (int i = 0; i < ds->count; i++) {
    if (strcmp(ds->d[i].path, p) == 0 && same_prog(ds->d[i].prog, prog)) {
      ds->d[i].count++;
      ds->d[i].last = now;
      return 1;
    }
  }
  if (ds->count >= dirs_max(ds) && ds->count > 0) {
    /* the weakest (then the oldest) makes room, as in the launcher */
    int worst = 0;
    for (int k = 1; k < ds->count; k++) {
      int a = ctui_wm_dirs_weight(&ds->d[k], now);
      int b = ctui_wm_dirs_weight(&ds->d[worst], now);
      if (a < b || (a == b && ds->d[k].last < ds->d[worst].last)) {
        worst = k;
      }
    }
    free(ds->d[worst].path);
    free(ds->d[worst].prog);
    ds->d[worst] = ds->d[--ds->count];
  }
  if (ds->count == ds->cap) {
    ds->cap = ds->cap ? ds->cap * 2 : 16;
    ds->d = realloc(ds->d, (size_t)ds->cap * sizeof *ds->d);
  }
  ds->d[ds->count++] = (CTUI_WM_DIR){.path = strdup(p),
                                     .prog = prog ? strdup(prog) : NULL,
                                     .count = 1,
                                     .last = now};
  return 1;
}

int ctui_wm_dirs_add(CTUI_WM_DIRS *ds, const char *path, long now) {
  return add_entry(ds, NULL, path, now);
}

int ctui_wm_dirs_add_prog(CTUI_WM_DIRS *ds, const char *prog, const char *path,
                          long now) {
  return prog ? add_entry(ds, prog, path, now) : 0;
}

int ctui_wm_dirs_of_prog(const CTUI_WM_DIRS *ds, const char *prog, int *out,
                         int max) {
  int n = 0;
  for (int i = 0; prog && i < ds->count && n < max; i++) {
    if (ds->d[i].prog && strcmp(ds->d[i].prog, prog) == 0) {
      out[n++] = i;
    }
  }
  return n;
}

/* an entry with its weight at the ranking's now (qsort has no context) */
typedef struct {
  CTUI_WM_DIR d;
  int w;
} RANKED;

static int by_weight(const void *pa, const void *pb) {
  const RANKED *a = pa, *b = pb;
  if (a->w != b->w) {
    return b->w - a->w;
  }
  if (a->d.last != b->d.last) {
    return a->d.last < b->d.last ? 1 : -1;
  }
  int c = strcmp(a->d.path, b->d.path);
  return c ? c : strcmp(a->d.prog ? a->d.prog : "", b->d.prog ? b->d.prog : "");
}

void ctui_wm_dirs_rank(CTUI_WM_DIRS *ds, long now) {
  if (ds->count < 2) {
    return;
  }
  RANKED *r = malloc((size_t)ds->count * sizeof *r);
  if (!r) {
    return;
  }
  for (int i = 0; i < ds->count; i++) {
    r[i] = (RANKED){ds->d[i], ctui_wm_dirs_weight(&ds->d[i], now)};
  }
  qsort(r, (size_t)ds->count, sizeof *r, by_weight);
  for (int i = 0; i < ds->count; i++) {
    ds->d[i] = r[i].d;
  }
  free(r);
}

static int is_dir(const char *path) {
  struct stat st;
  return stat(path, &st) == 0 && S_ISDIR(st.st_mode);
}

int ctui_wm_dirs_prune(CTUI_WM_DIRS *ds, int (*exists)(const char *path)) {
  if (!exists) {
    exists = is_dir;
  }
  int out = 0, gone = 0;
  for (int i = 0; i < ds->count; i++) {
    if (exists(ds->d[i].path)) {
      ds->d[out++] = ds->d[i];
    } else {
      free(ds->d[i].path);
      free(ds->d[i].prog);
      gone++;
    }
  }
  ds->count = out;
  return gone;
}

void ctui_wm_dirs_json(const CTUI_WM_DIRS *ds, CTUI_BUF *out) {
  ctui_buf_add(out, "{\"dirs\":[", 9);
  for (int i = 0; i < ds->count; i++) {
    ctui_buf_add(out, i ? ",{\"path\":" : "{\"path\":", i ? 9 : 8);
    ctui_json_quote(out, ds->d[i].path);
    if (ds->d[i].prog) {
      ctui_buf_add(out, ",\"prog\":", 8);
      ctui_json_quote(out, ds->d[i].prog);
    }
    ctui_buf_printf(out, ",\"count\":%d,\"last\":%ld}", ds->d[i].count,
                    ds->d[i].last);
  }
  ctui_buf_add(out, "]}", 2);
}

int ctui_wm_dirs_load(CTUI_WM_DIRS *ds, const CTUI_JSON *obj) {
  const CTUI_JSON *arr = ctui_json_get(obj, "dirs");
  if (!arr || arr->type != CTUI_JSON_ARRAY) {
    return 0;
  }
  int max = ds->max;
  ctui_wm_dirs_free(ds);
  ds->max = max;
  for (int i = 0; i < arr->count && ds->count < dirs_max(ds); i++) {
    const CTUI_JSON *e = &arr->items[i];
    const char *path = ctui_json_str(ctui_json_get(e, "path"), NULL);
    const char *prog = ctui_json_str(ctui_json_get(e, "prog"), NULL);
    int count = ctui_json_int(ctui_json_get(e, "count"), 0);
    if (!path || path[0] != '/' || count < 1 || (prog && !*prog)) {
      continue;
    }
    if (ds->count == ds->cap) {
      ds->cap = ds->cap ? ds->cap * 2 : 16;
      ds->d = realloc(ds->d, (size_t)ds->cap * sizeof *ds->d);
    }
    ds->d[ds->count++] = (CTUI_WM_DIR){
        .path = strdup(path),
        .prog = prog ? strdup(prog) : NULL,
        .count = count,
        .last = (long)ctui_json_llong(ctui_json_get(e, "last"), 0)};
  }
  return 1;
}

int ctui_wm_dirs_read(CTUI_WM_DIRS *ds, const char *file) {
  char *text = ctui_wm_file_read(file, NULL);
  if (!text) {
    return 0;
  }
  CTUI_JSON *doc = text[0] ? ctui_json_parse(text, NULL, 0) : NULL;
  free(text);
  int ok = doc && ctui_wm_dirs_load(ds, doc);
  ctui_json_free(doc);
  if (!ok) {
    ctui_logf(E_WRN, "[CTUI_WM:DIRS] - %s unreadable, starting empty\n", file);
    return -1;
  }
  return 0;
}

int ctui_wm_dirs_write(const CTUI_WM_DIRS *ds, const char *file) {
  char tmp[4096 + 16];
  snprintf(tmp, sizeof tmp, "%s.%ld.tmp", file, (long)getpid());
  FILE *f = fopen(tmp, "wb");
  if (!f) {
    return -1;
  }
  CTUI_BUF b = {0};
  ctui_wm_dirs_json(ds, &b);
  int ok = fwrite(b.s, 1, b.len, f) == b.len && fputc('\n', f) != EOF;
  free(b.s);
  ok = fclose(f) == 0 && ok;
  if (!ok || rename(tmp, file) != 0) {
    unlink(tmp);
    return -1;
  }
  return 0;
}

/* FILE in the state dir (made) */
static void state_file(const char *file, char *out, size_t cap) {
  const char *st = getenv("XDG_STATE_HOME"), *home = getenv("HOME");
  char dir[2048];
  if (st && *st) {
    snprintf(dir, sizeof dir, "%s/ctui-wm", st);
  } else {
    snprintf(dir, sizeof dir, "%s/.local/state/ctui-wm",
             home && *home ? home : "/tmp");
  }
  for (char *s = dir + 1; *s; s++) {
    if (*s == '/') {
      *s = '\0';
      mkdir(dir, 0700);
      *s = '/';
    }
  }
  mkdir(dir, 0700);
  snprintf(out, cap, "%s/%s", dir, file);
}

void ctui_wm_dirs_path(char *out, size_t cap) {
  state_file("dirs.json", out, cap);
}

void ctui_wm_dirs_progs_path(char *out, size_t cap) {
  state_file("progs.json", out, cap);
}

static int note(const char *file, const char *prog, const char *path,
                long now) {
  char lock[4096 + 8];
  snprintf(lock, sizeof lock, "%s.lock", file);
  int fd = open(lock, O_RDWR | O_CREAT | O_CLOEXEC, 0600);
  if (fd < 0) {
    return -1;
  }
  int rc = -1;
  if (flock(fd, LOCK_EX) == 0) {
    CTUI_WM_DIRS ds = {0};
    ctui_wm_dirs_read(&ds, file);
    rc = add_entry(&ds, prog, path, now) ? ctui_wm_dirs_write(&ds, file) : 0;
    ctui_wm_dirs_free(&ds);
    flock(fd, LOCK_UN);
  }
  close(fd);
  return rc;
}

int ctui_wm_dirs_note(const char *file, const char *path, long now) {
  return note(file, NULL, path, now);
}

int ctui_wm_dirs_note_prog(const char *file, const char *prog, const char *path,
                           long now) {
  return prog && *prog ? note(file, prog, path, now) : -1;
}
