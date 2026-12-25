/* strtoll, fdopen, mkstemp are POSIX, not C11 */
#define _POSIX_C_SOURCE 200809L

#include "web/visited.h"

#include "ctui.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

/* how long a visit counts (browsers' default), and how often one is
 * written again */
#define KEEP_DAYS 90
#define AGAIN_SECONDS 86400
#define MAX_URL 8192

int ctui_wm_visited_path(char *out, size_t cap) {
  const char *xdg = getenv("XDG_STATE_HOME");
  const char *home = getenv("HOME");
  int written =
      xdg && xdg[0] == '/' ? snprintf(out, cap, "%s/ctui-web/visited", xdg)
      : home && home[0]
          ? snprintf(out, cap, "%s/.local/state/ctui-web/visited", home)
          : -1;

  return written > 0 && (size_t)written < cap ? 0 : -1;
}

static uint64_t hash_of(const char *text, size_t len) {
  uint64_t h = 0xcbf29ce484222325ULL;
  for (size_t i = 0; i < len; i++) {
    h = (h ^ (unsigned char)text[i]) * 0x100000001b3ULL;
  }

  return h ? h : 1; /* 0 never: the empty slot's seen tells, but keep it */
}

static CTUI_WM_VISITED_SLOT *find(const CTUI_WM_VISITED *visited, uint64_t h) {
  if (!visited->cap) {
    return NULL;
  }

  for (size_t i = h & (visited->cap - 1);; i = (i + 1) & (visited->cap - 1)) {
    CTUI_WM_VISITED_SLOT *visited_slot = &visited->slot[i];
    if (!visited_slot->seen || visited_slot->hash == h) {
      return visited_slot;
    }
  }
}

static int grow(CTUI_WM_VISITED *visited) {
  size_t cap = visited->cap ? visited->cap * 2 : 1024;
  CTUI_WM_VISITED_SLOT *old = visited->slot;
  size_t ocap = visited->cap;

  visited->slot = calloc(cap, sizeof *visited->slot);
  if (!visited->slot) {
    visited->slot = old;
    return -1;
  }

  visited->cap = cap;
  for (size_t i = 0; i < ocap; i++) {
    if (old[i].seen) {
      *find(visited, old[i].hash) = old[i];
    }
  }

  free(old);
  return 0;
}

/* h seen at `when` (the later of two visits kept): 1 if new, -1 no memory */
static int put(CTUI_WM_VISITED *visited, uint64_t h, long long when) {
  if ((visited->n + 1) * 4 > visited->cap * 3 && grow(visited) != 0) {
    return -1;
  }

  CTUI_WM_VISITED_SLOT *slot = find(visited, h);
  if (slot->seen) {
    if (when > slot->seen) {
      slot->seen = when;
    }

    return 0;
  }

  *slot = (CTUI_WM_VISITED_SLOT){h, when};
  visited->n++;
  return 1;
}

/* dir and its parents made (0700: what was read is the user's) */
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

/* the file written again from what's kept: each URL's last visit. The
 * lines are read once more (the set keeps hashes only); a URL seen twice
 * goes out once, at its latest. */
static void rewrite(CTUI_WM_VISITED *visited, long long cut) {
  char tmp[sizeof visited->path + 16];
  snprintf(tmp, sizeof tmp, "%s.XXXXXX", visited->path);
  int fd = mkstemp(tmp);

  if (fd < 0) {
    return;
  }

  FILE *in = fopen(visited->path, "r");
  FILE *out = fdopen(fd, "w");

  if (!in || !out) {
    if (in) {
      fclose(in);
    }

    if (out) {
      fclose(out);
    }

    else {
      close(fd);
    }

    unlink(tmp);
    return;
  }

  /* a URL is written at its line whose time is its slot's (its last) */
  char *line = NULL;
  size_t cap = 0;
  ssize_t got;
  CTUI_WM_VISITED done = {0};
  int ok = 1;

  while ((got = getline(&line, &cap, in)) > 0) {
    char *found = memchr(line, ' ', (size_t)got);
    if (!found) {
      continue;
    }

    long long number = strtoll(line, NULL, 10);
    size_t ulen = (size_t)(line + got - (found + 1));
    ulen -= ulen && found[ulen] == '\n';
    uint64_t h = hash_of(found + 1, ulen);
    const CTUI_WM_VISITED_SLOT *slot = find(visited, h);

    if (number < cut || !slot || !slot->seen || slot->seen != number) {
      continue;
    }

    if (put(&done, h, number) == 1 &&
        fprintf(out, "%lld %.*s\n", number, (int)ulen, found + 1) < 0) {
      ok = 0;
    }
  }

  free(line);
  ctui_wm_visited_free(&done);
  fclose(in);

  if (fclose(out) != 0 || !ok || rename(tmp, visited->path) != 0) {
    unlink(tmp);
  }
}

int ctui_wm_visited_open(CTUI_WM_VISITED *visited, const char *path) {
  memset(visited, 0, sizeof *visited);
  if (grow(visited) != 0) {
    return -1;
  }

  if (!path) {
    return 0;
  }

  snprintf(visited->path, sizeof visited->path, "%s", path);
  FILE *file = fopen(path, "r");

  if (!file) {
    return 0;
  }

  long long cut = (long long)time(NULL) - KEEP_DAYS * 86400LL;
  size_t lines = 0;
  char *line = NULL;
  size_t cap = 0;
  ssize_t got;

  while ((got = getline(&line, &cap, file)) > 0) {
    lines++;
    char *found = memchr(line, ' ', (size_t)got);

    if (!found) {
      continue;
    }

    long long number = strtoll(line, NULL, 10);
    size_t ulen = (size_t)(line + got - (found + 1));

    ulen -= ulen && found[ulen] == '\n';
    if (number >= cut && ulen &&
        put(visited, hash_of(found + 1, ulen), number) < 0) {
      break;
    }
  }

  free(line);
  fclose(file);

  /* mostly stale or repeated lines: written again */
  if (lines > 256 && lines > visited->n * 2) {
    rewrite(visited, cut);
  }

  return 0;
}

void ctui_wm_visited_free(CTUI_WM_VISITED *visited) {
  free(visited->slot);
  visited->slot = NULL;
  visited->cap = visited->n = 0;
}

int ctui_wm_visited_add(CTUI_WM_VISITED *visited, const char *url,
                        long long now) {
  size_t len = strlen(url);
  if (!len || len > MAX_URL || strpbrk(url, "\n\r")) {
    return 0;
  }

  uint64_t h = hash_of(url, len);
  const CTUI_WM_VISITED_SLOT *slot = find(visited, h);
  int again = slot && slot->seen && now - slot->seen >= AGAIN_SECONDS;
  int fresh = put(visited, h, now);

  if (fresh < 0) {
    return -1;
  }

  if ((fresh || again) && visited->path[0]) {
    char buf[MAX_URL + 32];
    int written = snprintf(buf, sizeof buf, "%lld %s\n", now, url);
    int fd =
        open(visited->path, O_WRONLY | O_APPEND | O_CREAT | O_CLOEXEC, 0600);

    if (fd < 0 && errno == ENOENT && mkdirs(visited->path) == 0) {
      fd = open(visited->path, O_WRONLY | O_APPEND | O_CREAT | O_CLOEXEC, 0600);
    }

    if (fd < 0 || write(fd, buf, (size_t)written) != written) {
      ctui_logf(E_WRN, "[CTUI_WM:WEB] - visited: can't write %s\n",
                visited->path);
    }

    if (fd >= 0) {
      close(fd);
    }
  }

  return fresh;
}

int ctui_wm_visited_has(const CTUI_WM_VISITED *visited, const char *url) {
  const CTUI_WM_VISITED_SLOT *slot = find(visited, hash_of(url, strlen(url)));
  return slot && slot->seen;
}
