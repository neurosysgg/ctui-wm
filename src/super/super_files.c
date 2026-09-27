/* ctui-files as the desktop's file manager (the config's "files"):
 * "show in folder" through org.freedesktop.FileManager1 opens ctui-files
 * in a tab of the terminal zone; the file chooser portal shows it as a
 * popup in chooser mode (--chooser=...), which says hello as "chooser:ID"
 * and answers {"cmd":"chooser","id":ID,"paths":[...]} or "cancel". */
#define _GNU_SOURCE

#include "super/super_internal.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

/* ctui-files next to our own binary (a build tree, an install), else
 * whatever PATH finds */
static void files_exe(const SUPER *sv, char *out, size_t cap) {
  const char *slash = strrchr(sv->self_exe, '/');
  if (slash) {
    snprintf(out, cap, "%.*s/ctui-files", (int)(slash - sv->self_exe),
             sv->self_exe);
    if (access(out, X_OK) == 0) {
      return;
    }
  }
  snprintf(out, cap, "ctui-files");
}

static void fm_show(CTUI_WM_FILEMANAGER *fm, const char *path, int select,
                    void *userdata) {
  (void)fm;
  SUPER *sv = userdata;
  char exe[4096 + 16], dir[4096];
  files_exe(sv, exe, sizeof exe);
  /* the tab's shell starts in the folder shown */
  snprintf(dir, sizeof dir, "%s", path);
  struct stat st;
  if (select || stat(path, &st) != 0 || !S_ISDIR(st.st_mode)) {
    char *s = strrchr(dir, '/');
    s[s == dir ? 1 : 0] = '\0';
  }
  char *argv[] = {exe, (char *)path, NULL};
  ctui_wm_super_tab_argv(sv, dir, argv);
}

/* --- the file chooser --- */

#define CHOOSER_HELLO_MS 10000 /* a chooser that never says hello: gone */
#define CHOOSER_W 70           /* % of the screen */
#define CHOOSER_H 65

static int chooser_start(CTUI_WM_CHOOSER *ch, CTUI_WM_CHOOSER_REQ *q,
                         void *userdata) {
  (void)ch;
  SUPER *sv = userdata;
  const CHILD *host = ctui_wm_super_overlay_host(sv, sv->cfg->launcher.screen);
  if (!host) {
    ctui_log(E_WRN, "[CTUI_WM:FILES] - no running zone to show a chooser "
                    "in\n");
    return -1;
  }
  char exe[4096 + 16];
  files_exe(sv, exe, sizeof exe);
  /* ctui-files' flags; every string is argv, no shell */
  enum { MAX = 12 + CTUI_WM_CHOOSER_FILTERS };
  char *own[MAX] = {0};
  const char *args[MAX + 4] = {exe, "--popup"};
  int n = 2, o = 0;
#define FLAG(...)                                                              \
  do {                                                                         \
    if (asprintf(&own[o], __VA_ARGS__) >= 0) {                                 \
      args[n++] = own[o++];                                                    \
    }                                                                          \
  } while (0)
  FLAG("--config=%s", sv->config_path);
  const char *mode = q->kind == CTUI_WM_CHOOSER_SAVE         ? "save"
                     : q->kind == CTUI_WM_CHOOSER_SAVE_FILES ? "save-files"
                     : q->directory                          ? "dir"
                     : q->multiple                           ? "open-multiple"
                                                             : "open";
  FLAG("--chooser=%s", mode);
  FLAG("--chooser-id=%u", q->id);
  if (q->title && q->title[0]) {
    FLAG("--title=%s", q->title);
  }
  if (q->accept && q->accept[0]) {
    FLAG("--accept=%s", q->accept);
  }
  const char *name = q->name;
  if (!name && q->file) {
    const char *slash = strrchr(q->file, '/');
    name = slash ? slash + 1 : q->file;
  }
  if (name && name[0]) {
    FLAG("--name=%s", name);
  }
  for (int i = 0; i < q->nfilters && o < MAX - 1; i++) {
    FLAG("--filter=%s", q->filters[i]);
  }
  if (q->current_filter >= 0) {
    FLAG("--filter-index=%d", q->current_filter);
  }
#undef FLAG
  /* where it starts: the folder asked for, a save's file, else home */
  const char *home = getenv("HOME");
  const char *start = q->folder && q->folder[0] == '/' ? q->folder
                      : q->file && q->file[0] == '/'   ? q->file
                      : home && home[0]                ? home
                                                       : "/";
  args[n++] = "--";
  args[n++] = start;
  args[n] = NULL;

  int w = host->out_w * CHOOSER_W / 100, h = host->out_h * CHOOSER_H / 100;
  char output[80], left[32], top[32], columns[32], lines[32];
  snprintf(output, sizeof output, "output-name=%s", host->screen);
  snprintf(left, sizeof left, "margin-left=%d", (host->out_w - w) / 2);
  snprintf(top, sizeof top, "margin-top=%d", (host->out_h - h) / 2);
  snprintf(columns, sizeof columns, "columns=%dpx", w);
  snprintf(lines, sizeof lines, "lines=%dpx", h);
  const char *panel[] = {"edge=none",
                         "layer=overlay",
                         "focus-policy=on-demand",
                         output,
                         left,
                         top,
                         columns,
                         lines,
                         NULL};
  char cwd[4096 + 16];
  snprintf(cwd, sizeof cwd, "%s/chooser", sv->state_dir);
  ctui_wm_super_mkdir_p(cwd);
  int ok =
      ctui_wm_super_overlay_launch_argv(sv, host, args, cwd, "dialog", panel);
  for (int i = 0; i < o; i++) {
    free(own[i]);
  }
  q->started_ms = ctui_wm_super_now_ms();
  return ok ? 0 : -1;
}

static void chooser_close(CTUI_WM_CHOOSER *ch, CTUI_WM_CHOOSER_REQ *q,
                          void *userdata) {
  (void)ch;
  SUPER *sv = userdata;
  char role[32];
  snprintf(role, sizeof role, "chooser:%u", q->id);
  ctui_wm_hub_broadcast(sv->hub, role, "{\"close\":1}");
}

/* "chooser:ID" -> its request, or NULL */
static CTUI_WM_CHOOSER_REQ *chooser_of(SUPER *sv, const char *role) {
  if (!sv->chooser_on || strncmp(role, "chooser:", 8) != 0) {
    return NULL;
  }
  char *end;
  unsigned long id = strtoul(role + 8, &end, 10);
  return *end ? NULL : ctui_wm_chooser_find(&sv->chooser, (unsigned)id);
}

void ctui_wm_super_chooser_hello(SUPER *sv, const char *role) {
  CTUI_WM_CHOOSER_REQ *q = chooser_of(sv, role);
  if (q) {
    q->seen = 1;
  }
}

/* its popup went away without an answer (closed, crashed) */
void ctui_wm_super_chooser_gone(SUPER *sv, const char *role) {
  CTUI_WM_CHOOSER_REQ *q = chooser_of(sv, role);
  if (q) {
    ctui_wm_chooser_cancel(&sv->chooser, q->id, CTUI_WM_CHOOSER_CANCELLED);
  }
}

void ctui_wm_super_chooser_command(SUPER *sv, int client,
                                   const CTUI_WM_JSON *msg) {
  (void)client;
  if (!sv->chooser_on) {
    return;
  }
  unsigned id = ctui_wm_json_uint(ctui_wm_json_get(msg, "id"), 0);
  const CTUI_WM_JSON *a = ctui_wm_json_get(msg, "paths");
  if (!a || a->type != CTUI_WM_JSON_ARRAY || !a->count) {
    ctui_wm_chooser_cancel(&sv->chooser, id, CTUI_WM_CHOOSER_CANCELLED);
    return;
  }
  const char *paths[256];
  int n = 0;
  for (int i = 0; i < a->count && n < 256; i++) {
    const char *p = ctui_wm_json_str(&a->items[i], "");
    if (p[0] == '/') {
      paths[n++] = p;
    }
  }
  ctui_wm_chooser_answer(&sv->chooser, id, paths, n);
}

void ctui_wm_super_files_tick(SUPER *sv, long now) {
  if (!sv->chooser_on) {
    return;
  }
  ctui_wm_chooser_reap(&sv->chooser);
  for (int i = 0; i < sv->chooser.count; i++) {
    CTUI_WM_CHOOSER_REQ *q = sv->chooser.reqs[i];
    if (!q->seen && now - q->started_ms > CHOOSER_HELLO_MS) {
      ctui_logf(E_WRN, "[CTUI_WM:FILES] - chooser %u never showed up\n", q->id);
      ctui_wm_chooser_cancel(&sv->chooser, q->id, CTUI_WM_CHOOSER_ENDED);
      i = -1;
    }
  }
}

/* --- on and off --- */

void ctui_wm_super_files_apply(SUPER *sv) {
  if (sv->cfg->files_chooser && !sv->chooser_on) {
    if (!sv->bus) {
      sv->bus = ctui_wm_bus_open();
    }
    sv->chooser = (CTUI_WM_CHOOSER){
        .start = chooser_start, .close = chooser_close, .userdata = sv};
    if (sv->bus && ctui_wm_chooser_bus(&sv->chooser, sv->bus) == 0) {
      sv->chooser_on = 1;
    } else {
      ctui_wm_chooser_free(&sv->chooser);
    }
  } else if (!sv->cfg->files_chooser && sv->chooser_on) {
    ctui_wm_chooser_free(&sv->chooser);
    sv->chooser_on = 0;
  }
  if (sv->cfg->files_manager && !sv->fm_on) {
    if (!sv->bus) {
      sv->bus = ctui_wm_bus_open();
    }
    sv->fm = (CTUI_WM_FILEMANAGER){.show = fm_show, .userdata = sv};
    if (sv->bus && ctui_wm_filemanager_bus(&sv->fm, sv->bus) == 0) {
      sv->fm_on = 1;
    } else {
      ctui_wm_filemanager_free(&sv->fm);
    }
  } else if (!sv->cfg->files_manager && sv->fm_on) {
    ctui_wm_filemanager_free(&sv->fm);
    sv->fm_on = 0;
  }
}

void ctui_wm_super_files_stop(SUPER *sv) {
  if (sv->chooser_on) {
    ctui_wm_chooser_free(&sv->chooser);
    sv->chooser_on = 0;
  }
  if (sv->fm_on) {
    ctui_wm_filemanager_free(&sv->fm);
    sv->fm_on = 0;
  }
}
