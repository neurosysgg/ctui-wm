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

void ctui_wm_dirs_free(CTUI_WM_DIRS *dirs) {
  for (int i = 0; i < dirs->count; i++) {
    free(dirs->d[i].path);
    free(dirs->d[i].prog);
  }

  free(dirs->d);
  dirs->d = NULL;
  dirs->count = dirs->cap = 0;
}

/* the launcher's hist_weight() (launcher.c): the same scale, so a
 * directory and a launch rank alike */
int ctui_wm_dirs_weight(const CTUI_WM_DIR *dir, long now) {
  long age = now - dir->last;
  int w = age < 86400 ? 8 : age < 7 * 86400 ? 4 : age < 30 * 86400 ? 2 : 1;
  long score = (long)dir->count * w * 5;

  return score > 999 ? 999 : (int)score;
}

static int dirs_max(const CTUI_WM_DIRS *dirs) {
  return dirs->max > 0 ? dirs->max : CTUI_WM_DIRS_MAX;
}

static int same_prog(const char *a, const char *b) {
  return a == b || (a && b && strcmp(a, b) == 0);
}

static int add_entry(CTUI_WM_DIRS *dirs, const char *prog, const char *path,
                     long now) {
  if (!path || path[0] != '/' || (prog && !*prog)) {
    return 0;
  }

  char text[4096];
  size_t len = strlen(path);

  while (len > 1 && path[len - 1] == '/') {
    len--;
  }

  if (len >= sizeof text) {
    return 0;
  }

  memcpy(text, path, len);
  text[len] = '\0';
  const char *home = getenv("HOME");

  if (strcmp(text, "/") == 0 || (home && strcmp(text, home) == 0)) {
    return 0;
  }

  for (int i = 0; i < dirs->count; i++) {
    if (strcmp(dirs->d[i].path, text) == 0 &&
        same_prog(dirs->d[i].prog, prog)) {
      dirs->d[i].count++;
      dirs->d[i].last = now;
      return 1;
    }
  }

  if (dirs->count >= dirs_max(dirs) && dirs->count > 0) {
    /* the weakest (then the oldest) makes room, as in the launcher */
    int worst = 0;
    for (int k = 1; k < dirs->count; k++) {
      int weight = ctui_wm_dirs_weight(&dirs->d[k], now);
      int worst_weight = ctui_wm_dirs_weight(&dirs->d[worst], now);

      if (weight < worst_weight ||
          (weight == worst_weight && dirs->d[k].last < dirs->d[worst].last)) {
        worst = k;
      }
    }

    free(dirs->d[worst].path);
    free(dirs->d[worst].prog);
    dirs->d[worst] = dirs->d[--dirs->count];
  }

  if (dirs->count == dirs->cap) {
    dirs->cap = dirs->cap ? dirs->cap * 2 : 16;
    dirs->d = realloc(dirs->d, (size_t)dirs->cap * sizeof *dirs->d);
  }

  dirs->d[dirs->count++] = (CTUI_WM_DIR){.path = strdup(text),
                                         .prog = prog ? strdup(prog) : NULL,
                                         .count = 1,
                                         .last = now};
  return 1;
}

int ctui_wm_dirs_add(CTUI_WM_DIRS *dirs, const char *path, long now) {
  return add_entry(dirs, NULL, path, now);
}

int ctui_wm_dirs_add_prog(CTUI_WM_DIRS *dirs, const char *prog,
                          const char *path, long now) {
  return prog ? add_entry(dirs, prog, path, now) : 0;
}

int ctui_wm_dirs_of_prog(const CTUI_WM_DIRS *dirs, const char *prog, int *out,
                         int max) {
  int total = 0;
  for (int i = 0; prog && i < dirs->count && total < max; i++) {
    if (dirs->d[i].prog && strcmp(dirs->d[i].prog, prog) == 0) {
      out[total++] = i;
    }
  }

  return total;
}

/* an entry with its weight at the ranking's now (qsort has no context) */
typedef struct {
  CTUI_WM_DIR d;
  int w;
} RANKED;

static int by_weight(const void *pa, const void *pb) {
  const RANKED *a = pa;
  const RANKED *b = pb;

  if (a->w != b->w) {
    return b->w - a->w;
  }

  if (a->d.last != b->d.last) {
    return a->d.last < b->d.last ? 1 : -1;
  }

  int order = strcmp(a->d.path, b->d.path);
  return order ? order
               : strcmp(a->d.prog ? a->d.prog : "", b->d.prog ? b->d.prog : "");
}

void ctui_wm_dirs_rank(CTUI_WM_DIRS *dirs, long now) {
  if (dirs->count < 2) {
    return;
  }

  RANKED *ranked = malloc((size_t)dirs->count * sizeof *ranked);
  if (!ranked) {
    return;
  }

  for (int i = 0; i < dirs->count; i++) {
    ranked[i] = (RANKED){dirs->d[i], ctui_wm_dirs_weight(&dirs->d[i], now)};
  }

  qsort(ranked, (size_t)dirs->count, sizeof *ranked, by_weight);
  for (int i = 0; i < dirs->count; i++) {
    dirs->d[i] = ranked[i].d;
  }

  free(ranked);
}

static int is_dir(const char *path) {
  struct stat file_info;
  return stat(path, &file_info) == 0 && S_ISDIR(file_info.st_mode);
}

int ctui_wm_dirs_prune(CTUI_WM_DIRS *dirs, int (*exists)(const char *path)) {
  if (!exists) {
    exists = is_dir;
  }

  int out = 0;
  int gone = 0;

  for (int i = 0; i < dirs->count; i++) {
    if (exists(dirs->d[i].path)) {
      dirs->d[out++] = dirs->d[i];
    }

    else {
      free(dirs->d[i].path);
      free(dirs->d[i].prog);
      gone++;
    }
  }

  dirs->count = out;
  return gone;
}

void ctui_wm_dirs_json(const CTUI_WM_DIRS *dirs, CTUI_BUF *out) {
  ctui_buf_add(out, "{\"dirs\":[", 9);
  for (int i = 0; i < dirs->count; i++) {
    ctui_buf_add(out, i ? ",{\"path\":" : "{\"path\":", i ? 9 : 8);
    ctui_json_quote(out, dirs->d[i].path);

    if (dirs->d[i].prog) {
      ctui_buf_add(out, ",\"prog\":", 8);
      ctui_json_quote(out, dirs->d[i].prog);
    }

    ctui_buf_printf(out, ",\"count\":%d,\"last\":%ld}", dirs->d[i].count,
                    dirs->d[i].last);
  }

  ctui_buf_add(out, "]}", 2);
}

int ctui_wm_dirs_load(CTUI_WM_DIRS *dirs, const CTUI_JSON *obj) {
  const CTUI_JSON *arr = ctui_json_get(obj, "dirs");
  if (!arr || arr->type != CTUI_JSON_ARRAY) {
    return 0;
  }

  int max = dirs->max;
  ctui_wm_dirs_free(dirs);
  dirs->max = max;

  for (int i = 0; i < arr->count && dirs->count < dirs_max(dirs); i++) {
    const CTUI_JSON *item = &arr->items[i];
    const char *path = ctui_json_str(ctui_json_get(item, "path"), NULL);
    const char *prog = ctui_json_str(ctui_json_get(item, "prog"), NULL);
    int count = ctui_json_int(ctui_json_get(item, "count"), 0);

    if (!path || path[0] != '/' || count < 1 || (prog && !*prog)) {
      continue;
    }

    if (dirs->count == dirs->cap) {
      dirs->cap = dirs->cap ? dirs->cap * 2 : 16;
      dirs->d = realloc(dirs->d, (size_t)dirs->cap * sizeof *dirs->d);
    }

    dirs->d[dirs->count++] = (CTUI_WM_DIR){
        .path = strdup(path),
        .prog = prog ? strdup(prog) : NULL,
        .count = count,
        .last = (long)ctui_json_llong(ctui_json_get(item, "last"), 0)};
  }

  return 1;
}

int ctui_wm_dirs_read(CTUI_WM_DIRS *dirs, const char *file) {
  char *text = ctui_wm_file_read(file, NULL);
  if (!text) {
    return 0;
  }

  CTUI_JSON *doc = text[0] ? ctui_json_parse(text, NULL, 0) : NULL;
  free(text);
  int ok = doc && ctui_wm_dirs_load(dirs, doc);

  ctui_json_free(doc);
  if (!ok) {
    ctui_logf(E_WRN, "[CTUI_WM:DIRS] - %s unreadable, starting empty\n", file);
    return -1;
  }

  return 0;
}

int ctui_wm_dirs_write(const CTUI_WM_DIRS *dirs, const char *file) {
  char tmp[4096 + 16];
  snprintf(tmp, sizeof tmp, "%s.%ld.tmp", file, (long)getpid());
  FILE *stream = fopen(tmp, "wb");

  if (!stream) {
    return -1;
  }

  CTUI_BUF buf = {0};
  ctui_wm_dirs_json(dirs, &buf);
  int ok = fwrite(buf.s, 1, buf.len, stream) == buf.len &&
           fputc('\n', stream) != EOF;

  free(buf.s);
  ok = fclose(stream) == 0 && ok;

  if (!ok || rename(tmp, file) != 0) {
    unlink(tmp);
    return -1;
  }

  return 0;
}

/* FILE in the state dir (made) */
static void state_file(const char *file, char *out, size_t cap) {
  const char *st = getenv("XDG_STATE_HOME");
  const char *home = getenv("HOME");
  char dir[2048];

  if (st && *st) {
    snprintf(dir, sizeof dir, "%s/ctui-wm", st);
  }

  else {
    snprintf(dir, sizeof dir, "%s/.local/state/ctui-wm",
             home && *home ? home : "/tmp");
  }

  for (char *text = dir + 1; *text; text++) {
    if (*text == '/') {
      *text = '\0';
      mkdir(dir, 0700);
      *text = '/';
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
    CTUI_WM_DIRS dirs = {0};
    ctui_wm_dirs_read(&dirs, file);
    rc =
        add_entry(&dirs, prog, path, now) ? ctui_wm_dirs_write(&dirs, file) : 0;
    ctui_wm_dirs_free(&dirs);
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
