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
  const char *st = getenv("XDG_STATE_HOME");
  const char *home = getenv("HOME");
  char base[CTUI_WM_AUDIO_PATH];

  if (st && *st) {
    snprintf(base, sizeof base, "%s", st);
  }

  else if (home && *home) {
    snprintf(base, sizeof base, "%s/.local/state", home);
  }

  else {
    return -1;
  }

  for (char *cur = base + 1; *cur; cur++) {
    if (*cur == '/') {
      *cur = '\0';
      mkdir(base, 0700);
      *cur = '/';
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

static size_t frame_bytes(const CTUI_WM_AUDIO_SOURCE *source) {
  return (size_t)source->channels * sizeof(float);
}

static int map_file(CTUI_WM_AUDIO_SOURCE *source) {
  /* a mapping longer than the file: pages past its end are never touched
   * (readers stop at the published frames), and it never has to move */
  void *mapped = mmap(NULL, source->map_frames * frame_bytes(source),
                      PROT_READ | PROT_WRITE, MAP_SHARED, source->fd, 0);
  if (mapped == MAP_FAILED) {
    return -1;
  }

  source->map = mapped;
  return 0;
}

/* DIR/take-MS-PID-SEQ.f32 and .json: this instance's (the sweep leaves a
 * running instance's alone by the pid). 0, or -1 */
static int new_names(const char *dir, char path[CTUI_WM_AUDIO_PATH],
                     char side[CTUI_WM_AUDIO_PATH]) {
  static unsigned seq; /* names this process made: never twice (a global
                        * on purpose: the process is what it counts for) */
  struct timespec now;
  clock_gettime(CLOCK_REALTIME, &now);

  char id[96];
  snprintf(id, sizeof id, "take-%lld%03ld-%d-%u", (long long)now.tv_sec,
           now.tv_nsec / 1000000, (int)getpid(), seq++);

  if ((size_t)snprintf(path, CTUI_WM_AUDIO_PATH, "%s/%s.f32", dir, id) >=
          CTUI_WM_AUDIO_PATH ||
      (size_t)snprintf(side, CTUI_WM_AUDIO_PATH, "%s/%s.json", dir, id) >=
          CTUI_WM_AUDIO_PATH) {
    errno = ENAMETOOLONG;
    return -1;
  }

  return 0;
}

int ctui_wm_audio_source_create(CTUI_WM_AUDIO_SOURCE *source, const char *dir,
                                int rate, int channels, const char *origin,
                                size_t max_frames) {
  memset(source, 0, sizeof *source);
  source->fd = -1;

  if (rate <= 0 || channels < 1 || channels > 2) {
    errno = EINVAL;
    return -1;
  }

  source->rate = rate;
  source->channels = channels;
  source->map_frames =
      max_frames ? max_frames : CTUI_WM_AUDIO_SOURCE_ROOM / frame_bytes(source);
  snprintf(source->origin, sizeof source->origin, "%s", origin ? origin : "");

  if (new_names(dir, source->path, source->side) != 0) {
    return -1;
  }

  source->fd = open(source->path, O_RDWR | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
  if (source->fd < 0) {
    return -1;
  }

  if (map_file(source) != 0 || ctui_wm_audio_source_sync(source) != 0) {
    int saved_errno = errno;
    ctui_wm_audio_source_close(source, 1);
    errno = saved_errno;

    return -1;
  }

  return 0;
}

int ctui_wm_audio_source_reserve(CTUI_WM_AUDIO_SOURCE *source, size_t frames) {
  if (frames <= source->file_frames) {
    return 0;
  }

  if (frames > source->map_frames) {
    errno = EFBIG;
    return -1;
  }

  size_t want = frames - source->file_frames < GROW_FRAMES
                    ? source->file_frames + GROW_FRAMES
                    : frames;
  want = want > source->map_frames ? source->map_frames : want;
  /* fallocate: the blocks exist, so a write through the mapping can't
   * SIGBUS on a full disk later (ftruncate alone makes a sparse file) */
  off_t len = (off_t)(want * frame_bytes(source));
  int rc = posix_fallocate(source->fd, 0, len);

  if (rc == EOPNOTSUPP || rc == EINVAL) {
    rc = ftruncate(source->fd, len) == 0 ? 0 : errno;
  }

  if (rc != 0) {
    errno = rc;
    return -1;
  }

  source->file_frames = want;
  return 0;
}

/* Linux 5.14; musl's headers may lack the name */
#ifndef MADV_POPULATE_WRITE
#define MADV_POPULATE_WRITE 23
#endif

int ctui_wm_audio_source_prefault(CTUI_WM_AUDIO_SOURCE *source, size_t from,
                                  size_t to) {
  if (to <= from) {
    return 0;
  }

  if (ctui_wm_audio_source_reserve(source, to) != 0) {
    return -1;
  }

  size_t page = (size_t)sysconf(_SC_PAGESIZE);
  uintptr_t a = (uintptr_t)ctui_wm_audio_source_at(source, from) / page * page;
  uintptr_t b = (uintptr_t)ctui_wm_audio_source_at(source, to);

  if (madvise((void *)a, b - a, MADV_POPULATE_WRITE) == 0) {
    return 0;
  }

  /* an older kernel: a write per page does the same, from the first page
   * boundary at or past from (the page holding from was mapped in with the
   * frames before it, and may be being written right now); only frames
   * nobody has written yet (zeros: the file was allocated so) */
  uintptr_t first =
      ((uintptr_t)ctui_wm_audio_source_at(source, from) + page - 1) / page *
      page;
  for (uintptr_t page_at = first; page_at < b; page_at += page) {
    *(volatile char *)page_at = 0;
  }

  return 0;
}

int ctui_wm_audio_source_sync(CTUI_WM_AUDIO_SOURCE *source) {
  CTUI_BUF buf = {0};
  ctui_buf_printf(&buf, "{\"rate\": %d, \"channels\": %d, \"frames\": %zu, ",
                  source->rate, source->channels,
                  ctui_wm_audio_source_frames(source));
  ctui_buf_printf(&buf, "\"origin\": ");
  ctui_json_quote(&buf, source->origin);
  ctui_buf_printf(&buf, "}\n");
  /* written beside and renamed over: a crash leaves the old one or the
   * new one, never half of either */
  char tmp[CTUI_WM_AUDIO_PATH + 8];
  snprintf(tmp, sizeof tmp, "%s.new", source->side);
  int fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
  int ok = fd >= 0 && buf.s && write(fd, buf.s, buf.len) == (ssize_t)buf.len;

  if (fd >= 0) {
    ok = close(fd) == 0 && ok;
  }

  free(buf.s);
  if (!ok || rename(tmp, source->side) != 0) {
    unlink(tmp);
    return -1;
  }

  return 0;
}

int ctui_wm_audio_source_finish(CTUI_WM_AUDIO_SOURCE *source) {
  size_t len = ctui_wm_audio_source_frames(source);
  if (ftruncate(source->fd, (off_t)(len * frame_bytes(source))) != 0) {
    return -1;
  }

  source->file_frames = len;
  return ctui_wm_audio_source_sync(source);
}

int ctui_wm_audio_source_open(CTUI_WM_AUDIO_SOURCE *source, const char *side) {
  memset(source, 0, sizeof *source);
  source->fd = -1;
  size_t text_len = strlen(side);

  if (text_len < 6 || strcmp(side + text_len - 5, ".json") ||
      text_len + 1 > sizeof source->side) {
    return -1;
  }

  memcpy(source->side, side, text_len + 1);
  snprintf(source->path, sizeof source->path, "%.*s.f32", (int)(text_len - 5),
           side);

  FILE *file = fopen(side, "re");
  if (!file) {
    return -1;
  }

  char text[CTUI_WM_AUDIO_PATH * 2];
  size_t len = fread(text, 1, sizeof text - 1, file);

  fclose(file);
  text[len] = '\0';
  CTUI_JSON *json = ctui_json_parse(text, NULL, 0);

  if (!json) {
    return -1;
  }

  source->rate = ctui_json_int(ctui_json_get(json, "rate"), 0);
  source->channels = ctui_json_int(ctui_json_get(json, "channels"), 0);
  long long frames = ctui_json_llong(ctui_json_get(json, "frames"), -1);

  snprintf(source->origin, sizeof source->origin, "%s",
           ctui_json_str(ctui_json_get(json, "origin"), ""));
  ctui_json_free(json);

  if (source->rate <= 0 || source->channels < 1 || source->channels > 2 ||
      frames < 0) {
    return -1;
  }

  source->fd = open(source->path, O_RDWR | O_CLOEXEC);
  struct stat file_info;

  if (source->fd < 0 || fstat(source->fd, &file_info) != 0) {
    ctui_wm_audio_source_close(source, 0);
    return -1;
  }

  source->file_frames = (size_t)file_info.st_size / frame_bytes(source);
  size_t have = (size_t)frames < source->file_frames ? (size_t)frames
                                                     : source->file_frames;

  source->map_frames = source->file_frames ? source->file_frames : 1;
  if (map_file(source) != 0) {
    ctui_wm_audio_source_close(source, 0);
    return -1;
  }

  ctui_wm_audio_source_publish(source, have);
  return 0;
}

int ctui_wm_audio_source_adopt(CTUI_WM_AUDIO_SOURCE *source) {
  char dir[CTUI_WM_AUDIO_PATH];
  char path[CTUI_WM_AUDIO_PATH];
  char side[CTUI_WM_AUDIO_PATH];
  const char *slash = strrchr(source->side, '/');

  snprintf(dir, sizeof dir, "%.*s", slash ? (int)(slash - source->side) : 1,
           slash ? source->side : ".");
  if (new_names(dir, path, side) != 0 || rename(source->path, path) != 0) {
    return -1;
  }

  if (rename(source->side, side) != 0) {
    rename(path, source->path);
    return -1;
  }

  memcpy(source->path, path, sizeof path);
  memcpy(source->side, side, sizeof side);
  return 0;
}

void ctui_wm_audio_source_close(CTUI_WM_AUDIO_SOURCE *source, int remove) {
  if (source->map) {
    munmap(source->map, source->map_frames * frame_bytes(source));
    source->map = NULL;
  }

  if (source->fd >= 0) {
    close(source->fd);
    source->fd = -1;
  }

  if (remove) {
    if (source->path[0]) {
      unlink(source->path);
    }

    if (source->side[0]) {
      unlink(source->side);
    }
  }
}

/* take-MS-PID-SEQ.json: its pid, or -1 */
static long name_pid(const char *name) {
  if (strncmp(name, "take-", 5)) {
    return -1;
  }

  const char *cur = strchr(name + 5, '-');
  if (!cur) {
    return -1;
  }

  char *end;
  long pid = strtol(cur + 1, &end, 10);
  return *end == '-' && pid > 0 ? pid : -1;
}

int ctui_wm_audio_spool_sweep(const char *dir, char kept[][CTUI_WM_AUDIO_PATH],
                              int cap) {
  DIR *folder = opendir(dir);
  if (!folder) {
    return -1;
  }

  int count = 0;
  struct dirent *entry;

  while ((entry = readdir(folder))) {
    size_t len = strlen(entry->d_name);
    if (len < 6 || strcmp(entry->d_name + len - 5, ".json")) {
      continue;
    }

    long pid = name_pid(entry->d_name);
    if (pid < 0 || (kill((pid_t)pid, 0) == 0 || errno == EPERM)) {
      continue; /* not ours, or its instance still runs */
    }

    char side[CTUI_WM_AUDIO_PATH];
    if ((size_t)snprintf(side, sizeof side, "%s/%s", dir, entry->d_name) >=
        sizeof side) {
      continue;
    }

    CTUI_WM_AUDIO_SOURCE source;
    if (ctui_wm_audio_source_open(&source, side) != 0) {
      /* a sidecar without its file (or unreadable): nothing to recover */
      unlink(side);
      continue;
    }

    int recorded =
        !source.origin[0] && ctui_wm_audio_source_frames(&source) > 0;
    ctui_wm_audio_source_close(&source, !recorded);

    if (recorded && count < cap) {
      memcpy(kept[count], side, strlen(side) + 1);
    }

    count += recorded;
  }

  closedir(folder);
  return count;
}
