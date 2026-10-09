/* ctui-feeds' reader: episodes (PLAN.md "Integrations", i4) -- an item's
 * enclosure downloaded into the media folder (media.h) with its progress
 * shown, played once it's there (ctui-audio in a tab for what it reads,
 * the desktop's default app for the rest), deleted */
#define _GNU_SOURCE

#include "ui/feeds_internal.h"

#include "media.h"

#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define TIMEOUT_MS 30000

/* a download under way */
typedef struct RD_DL {
  unsigned id;
  char path[4200];
  char title[256]; /* the item's, for the status line */
  int play;        /* played once it's there */
} DL;

static int media_path(const CTUI_WM_FEEDS_ITEM *it, char *out, size_t cap) {
  char dir[4096];
  return it && it->enc_url && ctui_wm_feeds_media_dir(dir, sizeof dir) == 0 &&
                 ctui_wm_feeds_media_path(dir, it->enc_url, it->enc_type, out,
                                          cap) == 0
             ? 0
             : -1;
}

static DL *dl_of(FEEDS_UI *ui, const char *path) {
  for (int i = 0; i < ui->media.n; i++) {
    if (!strcmp(ui->media.dls[i].path, path)) {
      return &ui->media.dls[i];
    }
  }
  return NULL;
}

/* ctui-audio beside our own binary (a build tree, an install), else PATH's */
static void audio_exe(char *out, size_t cap) {
  char self[PATH_MAX];
  ssize_t n = readlink("/proc/self/exe", self, sizeof self - 1);
  snprintf(out, cap, "ctui-audio");
  if (n > 0) {
    self[n] = '\0';
    char *slash = strrchr(self, '/');
    if (slash) {
      snprintf(out, cap, "%.*s/ctui-audio", (int)(slash - self), self);
      if (access(out, X_OK) != 0) {
        snprintf(out, cap, "ctui-audio");
      }
    }
  }
}

static void play(FEEDS_UI *ui, const char *path, const char *title) {
  ctui_wm_feeds_media_touch(path);
  if (ctui_wm_feeds_media_ours(path)) {
    char exe[PATH_MAX];
    audio_exe(exe, sizeof exe);
    char *argv[] = {exe, (char *)path, NULL};
    if (ctui_wm_appshell_tab(ui->sh, NULL, argv) == 0) {
      ctui_wm_feeds_rd_status(ui, 0, "playing %s in ctui-audio (a new tab)",
                              title);
      return;
    }
    if (ctui_wm_appshell_run_here(NULL, argv) >= 0) {
      ctui_wm_feeds_rd_status(ui, 0, "back from ctui-audio");
      return;
    }
  }
  int failed = ctui_wm_appshell_open(ui->sh, path) != 0;
  ctui_wm_feeds_rd_status(ui, failed, "%s %s", failed ? "can't open" : "opened",
                          title);
}

static const char *title_of(const CTUI_WM_FEEDS_ITEM *it) {
  return it->title && it->title[0] ? it->title : "the episode";
}

void ctui_wm_feeds_rd_media_get(FEEDS_UI *ui, int row, int then_play) {
  CTUI_WM_FEEDS_ITEM *it = ctui_wm_feeds_rd_item(ui, row, NULL);
  char path[4200];
  if (!it || !it->enc_url) {
    ctui_wm_feeds_rd_status(ui, 0, "this item has no episode to fetch");
    return;
  }
  if (strncmp(it->enc_url, "https://", 8) != 0 &&
      strncmp(it->enc_url, "http://", 7) != 0) {
    ctui_wm_feeds_rd_status(ui, 0, "%s: only web files download", it->enc_url);
    return;
  }
  if (media_path(it, path, sizeof path) != 0) {
    ctui_wm_feeds_rd_status(ui, 1, "no folder for downloads");
    return;
  }
  if (ctui_wm_feeds_media_state(path, NULL) == CTUI_WM_FEEDS_MEDIA_DONE) {
    if (then_play) {
      play(ui, path, title_of(it));
    } else {
      ctui_wm_feeds_rd_status(ui, 0, "already downloaded: P plays it");
    }
    return;
  }
  DL *d = dl_of(ui, path);
  if (d) {
    d->play |= then_play;
    ctui_wm_feeds_rd_status(ui, 0, "downloading%s",
                            d->play ? ", plays when done" : "");
    return;
  }
  char dir[4096];
  snprintf(dir, sizeof dir, "%s", path);
  char *slash = strrchr(dir, '/');
  if (slash) {
    *slash = '\0';
  }
  /* the folder and its parents (0700: what was fetched is the user's) */
  for (char *c = dir + 1;; c++) {
    if (*c == '/' || !*c) {
      char was = *c;
      *c = '\0';
      mkdir(dir, 0700);
      *c = was;
      if (!was) {
        break;
      }
    }
  }
  if (ui->media.n == ui->media.cap) {
    int cap = ui->media.cap ? ui->media.cap * 2 : 4;
    DL *n = realloc(ui->media.dls, (size_t)cap * sizeof *n);
    if (!n) {
      return;
    }
    ui->media.dls = n;
    ui->media.cap = cap;
  }
  d = &ui->media.dls[ui->media.n];
  memset(d, 0, sizeof *d);
  snprintf(d->path, sizeof d->path, "%s", path);
  snprintf(d->title, sizeof d->title, "%s", title_of(it));
  d->play = then_play;
  CTUI_WM_HTTP_REQ req = {.url = it->enc_url, .timeout_ms = TIMEOUT_MS};
  d->id =
      ctui_wm_fetch_download(ctui_wm_feeds_rd_fetcher(ui), &req, path, NULL);
  if (!d->id) {
    ctui_wm_feeds_rd_status(ui, 1, "can't download: out of memory");
    return;
  }
  ui->media.n++;
  ctui_wm_feeds_rd_status(ui, 0, "downloading %s%s", d->title,
                          then_play ? " (plays when done)" : "");
}

void ctui_wm_feeds_rd_media_delete(FEEDS_UI *ui, int row) {
  CTUI_WM_FEEDS_ITEM *it = ctui_wm_feeds_rd_item(ui, row, NULL);
  char path[4200];
  if (!it || !it->enc_url || media_path(it, path, sizeof path) != 0) {
    ctui_wm_feeds_rd_status(ui, 0, "this item has no episode");
    return;
  }
  DL *d = dl_of(ui, path);
  if (d) {
    ctui_wm_fetch_cancel(ctui_wm_feeds_rd_fetcher(ui), d->id);
    *d = ui->media.dls[--ui->media.n];
  }
  /* a cancelled download writes on until its next piece: its .part may
   * come back once, harmless (resumed or trimmed) */
  int n = ctui_wm_feeds_media_remove(path);
  ctui_wm_feeds_rd_status(ui, 0,
                          d   ? "download stopped and deleted"
                          : n ? "download deleted"
                              : "nothing downloaded to delete");
}

int ctui_wm_feeds_rd_media_took(FEEDS_UI *ui, const CTUI_WM_FETCHED *r) {
  for (int i = 0; i < ui->media.n; i++) {
    if (ui->media.dls[i].id != r->id) {
      continue;
    }
    DL d = ui->media.dls[i];
    ui->media.dls[i] = ui->media.dls[--ui->media.n];
    if (r->status == 200) {
      char dir[4096];
      if (ctui_wm_feeds_media_dir(dir, sizeof dir) == 0) {
        ctui_wm_feeds_media_trim(dir, CTUI_WM_FEEDS_MEDIA_CAP, d.path);
      }
      if (d.play) {
        play(ui, d.path, d.title);
      } else {
        ctui_wm_feeds_rd_status(ui, 0, "downloaded %s: P plays it", d.title);
      }
    } else if (r->status) {
      ctui_wm_feeds_rd_status(ui, 1, "%s: HTTP %d", d.title, r->status);
    } else {
      ctui_wm_feeds_rd_status(ui, 1, "%s: %s (D tries again, from there)",
                              d.title, r->err[0] ? r->err : "failed");
    }
    return 1;
  }
  return 0;
}

static void mb(long long n, char *out, size_t cap) {
  snprintf(out, cap, "%.1f", (double)n / (1 << 20));
}

int ctui_wm_feeds_rd_media_state(FEEDS_UI *ui, const CTUI_WM_FEEDS_ITEM *it,
                                 int *pct) {
  char path[4200];
  *pct = -1;
  if (!it || !it->enc_url || media_path(it, path, sizeof path) != 0) {
    return -1;
  }
  DL *d = dl_of(ui, path);
  if (d) {
    long long got = 0, total = 0;
    ctui_wm_fetch_progress(ctui_wm_feeds_rd_fetcher(ui), d->id, &got, &total);
    if (total > 0) {
      *pct = (int)(got * 100 / total);
    }
    return MEDIA_LOADING;
  }
  return ctui_wm_feeds_media_state(path, NULL);
}

void ctui_wm_feeds_rd_media_text(FEEDS_UI *ui, const CTUI_WM_FEEDS_ITEM *it,
                                 char *out, size_t cap) {
  char path[4200];
  out[0] = '\0';
  if (!it || !it->enc_url || media_path(it, path, sizeof path) != 0) {
    return;
  }
  DL *d = dl_of(ui, path);
  long long size = 0;
  if (d) {
    long long got = 0, total = 0;
    ctui_wm_fetch_progress(ctui_wm_feeds_rd_fetcher(ui), d->id, &got, &total);
    char g[32], t[32];
    mb(got, g, sizeof g);
    mb(total, t, sizeof t);
    if (total > 0) {
      snprintf(out, cap, "downloading %d%% (%s of %s MB)%s \xc2\xb7 d stops",
               (int)(got * 100 / total), g, t,
               d->play ? ", plays when done" : "");
    } else {
      snprintf(out, cap, "downloading (%s MB)%s \xc2\xb7 d stops", g,
               d->play ? ", plays when done" : "");
    }
    return;
  }
  switch (ctui_wm_feeds_media_state(path, &size)) {
  case CTUI_WM_FEEDS_MEDIA_DONE:
    snprintf(out, cap, "downloaded \xc2\xb7 P plays \xc2\xb7 d deletes");
    break;
  case CTUI_WM_FEEDS_MEDIA_PART: {
    char g[32];
    mb(size, g, sizeof g);
    snprintf(out, cap, "%s MB downloaded \xc2\xb7 D goes on \xc2\xb7 d deletes",
             g);
    break;
  }
  default:
    snprintf(out, cap, "P plays \xc2\xb7 D downloads");
    break;
  }
}

int ctui_wm_feeds_rd_media_busy(FEEDS_UI *ui) { return ui->media.n; }

void ctui_wm_feeds_rd_media_free(FEEDS_UI *ui) {
  free(ui->media.dls);
  ui->media.dls = NULL;
  ui->media.n = ui->media.cap = 0;
}
