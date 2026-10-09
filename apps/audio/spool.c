/* ctui-audio's spool files: a source's frames in a mapped file, its sidecar */
#define _GNU_SOURCE

#include "spool.h"

#include "json/json.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

/* the file grows by at least this much at a time (a 48 kHz stereo second
 * is 384 kB) */
#define GROW_FRAMES ((size_t)1 << 18)

int ctui_wm_audio_spool_dir(char *out, size_t cap) {
  const char *st = getenv("XDG_STATE_HOME"), *home = getenv("HOME");
  char base[CTUI_WM_AUDIO_PATH];
  if (st && *st) {
    snprintf(base, sizeof base, "%s", st);
  } else if (home && *home) {
    snprintf(base, sizeof base, "%s/.local/state", home);
  } else {
    return -1;
  }
  for (char *p = base + 1; *p; p++) {
    if (*p == '/') {
      *p = '\0';
      mkdir(base, 0700);
      *p = '/';
    }
  }
  mkdir(base, 0700);
  if ((size_t)snprintf(out, cap, "%s/ctui-audio", base) >= cap) {
    return -1;
  }
  if (mkdir(out, 0700) != 0 && errno != EEXIST) {
    return -1;
  }
  return 0;
}

static size_t frame_bytes(const CTUI_WM_AUDIO_SOURCE *s) {
  return (size_t)s->channels * sizeof(float);
}

static int map_file(CTUI_WM_AUDIO_SOURCE *s) {
  /* a mapping longer than the file: pages past its end are never touched
   * (readers stop at the published frames), and it never has to move */
  void *m = mmap(NULL, s->map_frames * frame_bytes(s), PROT_READ | PROT_WRITE,
                 MAP_SHARED, s->fd, 0);
  if (m == MAP_FAILED) {
    return -1;
  }
  s->map = m;
  return 0;
}

/* DIR/take-MS-PID-SEQ.f32 and .json: this instance's (the sweep leaves a
 * running instance's alone by the pid). 0, or -1 */
static int new_names(const char *dir, char path[CTUI_WM_AUDIO_PATH],
                     char side[CTUI_WM_AUDIO_PATH]) {
  static unsigned seq; /* names this process made: never twice (a global
                        * on purpose: the process is what it counts for) */
  struct timespec t;
  clock_gettime(CLOCK_REALTIME, &t);
  char id[96];
  snprintf(id, sizeof id, "take-%lld%03ld-%d-%u", (long long)t.tv_sec,
           t.tv_nsec / 1000000, (int)getpid(), seq++);
  if ((size_t)snprintf(path, CTUI_WM_AUDIO_PATH, "%s/%s.f32", dir, id) >=
          CTUI_WM_AUDIO_PATH ||
      (size_t)snprintf(side, CTUI_WM_AUDIO_PATH, "%s/%s.json", dir, id) >=
          CTUI_WM_AUDIO_PATH) {
    errno = ENAMETOOLONG;
    return -1;
  }
  return 0;
}

int ctui_wm_audio_source_create(CTUI_WM_AUDIO_SOURCE *s, const char *dir,
                                int rate, int channels, const char *origin,
                                size_t max_frames) {
  memset(s, 0, sizeof *s);
  s->fd = -1;
  if (rate <= 0 || channels < 1 || channels > 2) {
    errno = EINVAL;
    return -1;
  }
  s->rate = rate;
  s->channels = channels;
  s->map_frames =
      max_frames ? max_frames : CTUI_WM_AUDIO_SOURCE_ROOM / frame_bytes(s);
  snprintf(s->origin, sizeof s->origin, "%s", origin ? origin : "");
  if (new_names(dir, s->path, s->side) != 0) {
    return -1;
  }
  s->fd = open(s->path, O_RDWR | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
  if (s->fd < 0) {
    return -1;
  }
  if (map_file(s) != 0 || ctui_wm_audio_source_sync(s) != 0) {
    int e = errno;
    ctui_wm_audio_source_close(s, 1);
    errno = e;
    return -1;
  }
  return 0;
}

int ctui_wm_audio_source_reserve(CTUI_WM_AUDIO_SOURCE *s, size_t frames) {
  if (frames <= s->file_frames) {
    return 0;
  }
  if (frames > s->map_frames) {
    errno = EFBIG;
    return -1;
  }
  size_t want = frames - s->file_frames < GROW_FRAMES
                    ? s->file_frames + GROW_FRAMES
                    : frames;
  want = want > s->map_frames ? s->map_frames : want;
  /* fallocate: the blocks exist, so a write through the mapping can't
   * SIGBUS on a full disk later (ftruncate alone makes a sparse file) */
  off_t len = (off_t)(want * frame_bytes(s));
  int rc = posix_fallocate(s->fd, 0, len);
  if (rc == EOPNOTSUPP || rc == EINVAL) {
    rc = ftruncate(s->fd, len) == 0 ? 0 : errno;
  }
  if (rc != 0) {
    errno = rc;
    return -1;
  }
  s->file_frames = want;
  return 0;
}

/* Linux 5.14; musl's headers may lack the name */
#ifndef MADV_POPULATE_WRITE
#define MADV_POPULATE_WRITE 23
#endif

int ctui_wm_audio_source_prefault(CTUI_WM_AUDIO_SOURCE *s, size_t from,
                                  size_t to) {
  if (to <= from) {
    return 0;
  }
  if (ctui_wm_audio_source_reserve(s, to) != 0) {
    return -1;
  }
  size_t page = (size_t)sysconf(_SC_PAGESIZE);
  uintptr_t a = (uintptr_t)ctui_wm_audio_source_at(s, from) / page * page;
  uintptr_t b = (uintptr_t)ctui_wm_audio_source_at(s, to);
  if (madvise((void *)a, b - a, MADV_POPULATE_WRITE) == 0) {
    return 0;
  }
  /* an older kernel: a write per page does the same, from the first page
   * boundary at or past from (the page holding from was mapped in with the
   * frames before it, and may be being written right now); only frames
   * nobody has written yet (zeros: the file was allocated so) */
  uintptr_t first =
      ((uintptr_t)ctui_wm_audio_source_at(s, from) + page - 1) / page * page;
  for (uintptr_t p = first; p < b; p += page) {
    *(volatile char *)p = 0;
  }
  return 0;
}

int ctui_wm_audio_source_sync(CTUI_WM_AUDIO_SOURCE *s) {
  CTUI_BUF b = {0};
  ctui_buf_printf(&b, "{\"rate\": %d, \"channels\": %d, \"frames\": %zu, ",
                  s->rate, s->channels, ctui_wm_audio_source_frames(s));
  ctui_buf_printf(&b, "\"origin\": ");
  ctui_json_quote(&b, s->origin);
  ctui_buf_printf(&b, "}\n");
  /* written beside and renamed over: a crash leaves the old one or the
   * new one, never half of either */
  char tmp[CTUI_WM_AUDIO_PATH + 8];
  snprintf(tmp, sizeof tmp, "%s.new", s->side);
  int fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
  int ok = fd >= 0 && b.s && write(fd, b.s, b.len) == (ssize_t)b.len;
  if (fd >= 0) {
    ok = close(fd) == 0 && ok;
  }
  free(b.s);
  if (!ok || rename(tmp, s->side) != 0) {
    unlink(tmp);
    return -1;
  }
  return 0;
}

int ctui_wm_audio_source_finish(CTUI_WM_AUDIO_SOURCE *s) {
  size_t n = ctui_wm_audio_source_frames(s);
  if (ftruncate(s->fd, (off_t)(n * frame_bytes(s))) != 0) {
    return -1;
  }
  s->file_frames = n;
  return ctui_wm_audio_source_sync(s);
}

int ctui_wm_audio_source_open(CTUI_WM_AUDIO_SOURCE *s, const char *side) {
  memset(s, 0, sizeof *s);
  s->fd = -1;
  size_t n = strlen(side);
  if (n < 6 || strcmp(side + n - 5, ".json") || n + 1 > sizeof s->side) {
    return -1;
  }
  memcpy(s->side, side, n + 1);
  snprintf(s->path, sizeof s->path, "%.*s.f32", (int)(n - 5), side);

  FILE *f = fopen(side, "re");
  if (!f) {
    return -1;
  }
  char text[CTUI_WM_AUDIO_PATH * 2];
  size_t len = fread(text, 1, sizeof text - 1, f);
  fclose(f);
  text[len] = '\0';
  CTUI_JSON *j = ctui_json_parse(text, NULL, 0);
  if (!j) {
    return -1;
  }
  s->rate = ctui_json_int(ctui_json_get(j, "rate"), 0);
  s->channels = ctui_json_int(ctui_json_get(j, "channels"), 0);
  long long frames = ctui_json_llong(ctui_json_get(j, "frames"), -1);
  snprintf(s->origin, sizeof s->origin, "%s",
           ctui_json_str(ctui_json_get(j, "origin"), ""));
  ctui_json_free(j);
  if (s->rate <= 0 || s->channels < 1 || s->channels > 2 || frames < 0) {
    return -1;
  }
  s->fd = open(s->path, O_RDWR | O_CLOEXEC);
  struct stat st;
  if (s->fd < 0 || fstat(s->fd, &st) != 0) {
    ctui_wm_audio_source_close(s, 0);
    return -1;
  }
  s->file_frames = (size_t)st.st_size / frame_bytes(s);
  size_t have =
      (size_t)frames < s->file_frames ? (size_t)frames : s->file_frames;
  s->map_frames = s->file_frames ? s->file_frames : 1;
  if (map_file(s) != 0) {
    ctui_wm_audio_source_close(s, 0);
    return -1;
  }
  ctui_wm_audio_source_publish(s, have);
  return 0;
}

int ctui_wm_audio_source_adopt(CTUI_WM_AUDIO_SOURCE *s) {
  char dir[CTUI_WM_AUDIO_PATH], path[CTUI_WM_AUDIO_PATH],
      side[CTUI_WM_AUDIO_PATH];
  const char *slash = strrchr(s->side, '/');
  snprintf(dir, sizeof dir, "%.*s", slash ? (int)(slash - s->side) : 1,
           slash ? s->side : ".");
  if (new_names(dir, path, side) != 0 || rename(s->path, path) != 0) {
    return -1;
  }
  if (rename(s->side, side) != 0) {
    rename(path, s->path);
    return -1;
  }
  memcpy(s->path, path, sizeof path);
  memcpy(s->side, side, sizeof side);
  return 0;
}

void ctui_wm_audio_source_close(CTUI_WM_AUDIO_SOURCE *s, int remove) {
  if (s->map) {
    munmap(s->map, s->map_frames * frame_bytes(s));
    s->map = NULL;
  }
  if (s->fd >= 0) {
    close(s->fd);
    s->fd = -1;
  }
  if (remove) {
    if (s->path[0]) {
      unlink(s->path);
    }
    if (s->side[0]) {
      unlink(s->side);
    }
  }
}

/* take-MS-PID-SEQ.json: its pid, or -1 */
static long name_pid(const char *name) {
  if (strncmp(name, "take-", 5)) {
    return -1;
  }
  const char *p = strchr(name + 5, '-');
  if (!p) {
    return -1;
  }
  char *end;
  long pid = strtol(p + 1, &end, 10);
  return *end == '-' && pid > 0 ? pid : -1;
}

int ctui_wm_audio_spool_sweep(const char *dir, char kept[][CTUI_WM_AUDIO_PATH],
                              int cap) {
  DIR *d = opendir(dir);
  if (!d) {
    return -1;
  }
  int n = 0;
  struct dirent *e;
  while ((e = readdir(d))) {
    size_t len = strlen(e->d_name);
    if (len < 6 || strcmp(e->d_name + len - 5, ".json")) {
      continue;
    }
    long pid = name_pid(e->d_name);
    if (pid < 0 || (kill((pid_t)pid, 0) == 0 || errno == EPERM)) {
      continue; /* not ours, or its instance still runs */
    }
    char side[CTUI_WM_AUDIO_PATH];
    if ((size_t)snprintf(side, sizeof side, "%s/%s", dir, e->d_name) >=
        sizeof side) {
      continue;
    }
    CTUI_WM_AUDIO_SOURCE s;
    if (ctui_wm_audio_source_open(&s, side) != 0) {
      /* a sidecar without its file (or unreadable): nothing to recover */
      unlink(side);
      continue;
    }
    int recorded = !s.origin[0] && ctui_wm_audio_source_frames(&s) > 0;
    ctui_wm_audio_source_close(&s, !recorded);
    if (recorded && n < cap) {
      memcpy(kept[n], side, strlen(side) + 1);
    }
    n += recorded;
  }
  closedir(d);
  return n;
}
