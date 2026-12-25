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
static void files_exe(const SUPER *super, char *out, size_t cap) {
  const char *slash = strrchr(super->self_exe, '/');
  if (slash) {
    snprintf(out, cap, "%.*s/ctui-files", (int)(slash - super->self_exe),
             super->self_exe);
    if (access(out, X_OK) == 0) {
      return;
    }
  }

  snprintf(out, cap, "ctui-files");
}

static void fm_show(CTUI_WM_FILEMANAGER *filemanager, const char *path,
                    int select, void *userdata) {
  (void)filemanager;
  SUPER *super = userdata;
  char exe_path[4096 + 16];
  char dir[4096];

  files_exe(super, exe_path, sizeof exe_path);
  /* the tab's shell starts in the folder shown */
  snprintf(dir, sizeof dir, "%s", path);
  struct stat file_info;

  if (select || stat(path, &file_info) != 0 || !S_ISDIR(file_info.st_mode)) {
    char *text = strrchr(dir, '/');
    text[text == dir ? 1 : 0] = '\0';
  }

  char *argv[] = {exe_path, (char *)path, NULL};
  ctui_wm_super_tab_argv(super, dir, argv);
}

/* --- the file chooser --- */

#define CHOOSER_HELLO_MS 10000 /* a chooser that never says hello: gone */
#define CHOOSER_W 70           /* % of the screen */
#define CHOOSER_H 65

static int chooser_start(CTUI_WM_CHOOSER *ch, CTUI_WM_CHOOSER_REQ *req,
                         void *userdata) {
  (void)ch;
  SUPER *super = userdata;
  const CHILD *host =
      ctui_wm_super_overlay_kitty(super, super->cfg->launcher.screen);

  if (!host) {
    ctui_log(E_WRN, "[CTUI_WM:FILES] - no running zone to show a chooser "
                    "in\n");
    return -1;
  }

  char exe_path[4096 + 16];
  files_exe(super, exe_path, sizeof exe_path);
  /* ctui-files' flags; every string is argv, no shell */
  enum { MAX = 12 + CTUI_WM_CHOOSER_FILTERS };
  char *own[MAX] = {0};
  const char *args[MAX + 4] = {exe_path, "--popup"};
  int count = 2;
  int opened = 0;
#define FLAG(...)                                                              \
  do {                                                                         \
    if (asprintf(&own[opened], __VA_ARGS__) >= 0) {                            \
      args[count++] = own[opened++];                                           \
    }                                                                          \
  } while (0)
  FLAG("--config=%s", super->config_path);
  const char *mode = req->kind == CTUI_WM_CHOOSER_SAVE         ? "save"
                     : req->kind == CTUI_WM_CHOOSER_SAVE_FILES ? "save-files"
                     : req->directory                          ? "dir"
                     : req->multiple                           ? "open-multiple"
                                                               : "open";

  FLAG("--chooser=%s", mode);
  FLAG("--chooser-id=%u", req->id);

  if (req->title && req->title[0]) {
    FLAG("--title=%s", req->title);
  }

  if (req->accept && req->accept[0]) {
    FLAG("--accept=%s", req->accept);
  }

  const char *name = req->name;
  if (!name && req->file) {
    const char *slash = strrchr(req->file, '/');
    name = slash ? slash + 1 : req->file;
  }

  if (name && name[0]) {
    FLAG("--name=%s", name);
  }

  for (int i = 0; i < req->nfilters && opened < MAX - 1; i++) {
    FLAG("--filter=%s", req->filters[i]);
  }

  if (req->current_filter >= 0) {
    FLAG("--filter-index=%d", req->current_filter);
  }
#undef FLAG
  /* where it starts: the folder asked for, a save's file, else home */
  const char *home = getenv("HOME");
  const char *start = req->folder && req->folder[0] == '/' ? req->folder
                      : req->file && req->file[0] == '/'   ? req->file
                      : home && home[0]                    ? home
                                                           : "/";

  args[count++] = "--";
  args[count++] = start;
  args[count] = NULL;

  int w = host->out_w * CHOOSER_W / 100;
  int h = host->out_h * CHOOSER_H / 100;
  char output[80];
  char left[32];
  char top[32];
  char columns[32];
  char lines[32];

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

  snprintf(cwd, sizeof cwd, "%s/chooser", super->state_dir);
  ctui_wm_super_mkdir_p(cwd);
  int ok = ctui_wm_super_overlay_launch_argv(super, host, args, cwd, "dialog",
                                             panel);

  for (int i = 0; i < opened; i++) {
    free(own[i]);
  }

  req->started_ms = ctui_wm_super_now_ms();
  return ok ? 0 : -1;
}

static void chooser_close(CTUI_WM_CHOOSER *ch, CTUI_WM_CHOOSER_REQ *req,
                          void *userdata) {
  (void)ch;
  SUPER *super = userdata;
  char role[32];

  snprintf(role, sizeof role, "chooser:%u", req->id);
  ctui_wm_hub_broadcast(super->hub, role, "{\"close\":1}");
}

/* "chooser:ID" -> its request, or NULL */
static CTUI_WM_CHOOSER_REQ *chooser_of(SUPER *super, const char *role) {
  if (!super->chooser_on || strncmp(role, "chooser:", 8) != 0) {
    return NULL;
  }

  char *end;
  unsigned long id = strtoul(role + 8, &end, 10);
  return *end ? NULL : ctui_wm_chooser_find(&super->chooser, (unsigned)id);
}

void ctui_wm_super_chooser_hello(SUPER *super, const char *role) {
  CTUI_WM_CHOOSER_REQ *req = chooser_of(super, role);
  if (req) {
    req->seen = 1;
  }
}

/* its popup went away without an answer (closed, crashed) */
void ctui_wm_super_chooser_gone(SUPER *super, const char *role) {
  CTUI_WM_CHOOSER_REQ *req = chooser_of(super, role);
  if (req) {
    ctui_wm_chooser_cancel(&super->chooser, req->id, CTUI_WM_CHOOSER_CANCELLED);
  }
}

void ctui_wm_super_chooser_command(SUPER *super, int client,
                                   const CTUI_JSON *msg) {
  (void)client;
  if (!super->chooser_on) {
    return;
  }

  unsigned id = ctui_json_uint(ctui_json_get(msg, "id"), 0);
  const CTUI_JSON *array = ctui_json_get(msg, "paths");

  if (!array || array->type != CTUI_JSON_ARRAY || !array->count) {
    ctui_wm_chooser_cancel(&super->chooser, id, CTUI_WM_CHOOSER_CANCELLED);
    return;
  }

  const char *paths[256] = {0};
  int total = 0;

  for (int i = 0; i < array->count && total < 256; i++) {
    const char *value = ctui_json_str(&array->items[i], "");
    if (value[0] == '/') {
      paths[total++] = value;
    }
  }

  ctui_wm_chooser_answer(&super->chooser, id, paths, total);
}

void ctui_wm_super_files_tick(SUPER *super, long now) {
  if (!super->chooser_on) {
    return;
  }

  ctui_wm_chooser_reap(&super->chooser);
  for (int i = 0; i < super->chooser.count; i++) {
    CTUI_WM_CHOOSER_REQ *req = super->chooser.reqs[i];
    if (!req->seen && now - req->started_ms > CHOOSER_HELLO_MS) {
      ctui_logf(E_WRN, "[CTUI_WM:FILES] - chooser %u never showed up\n",
                req->id);
      ctui_wm_chooser_cancel(&super->chooser, req->id, CTUI_WM_CHOOSER_ENDED);
      i = -1;
    }
  }
}

/* --- on and off --- */

void ctui_wm_super_files_apply(SUPER *super) {
  if (super->cfg->files_chooser && !super->chooser_on) {
    if (!super->bus) {
      super->bus = ctui_wm_bus_open();
    }

    super->chooser = (CTUI_WM_CHOOSER){
        .start = chooser_start, .close = chooser_close, .userdata = super};
    if (super->bus && ctui_wm_chooser_bus(&super->chooser, super->bus) == 0) {
      super->chooser_on = 1;
    }

    else {
      ctui_wm_chooser_free(&super->chooser);
    }
  }

  else if (!super->cfg->files_chooser && super->chooser_on) {
    ctui_wm_chooser_free(&super->chooser);
    super->chooser_on = 0;
  }

  if (super->cfg->files_manager && !super->fm_on) {
    if (!super->bus) {
      super->bus = ctui_wm_bus_open();
    }

    super->fm = (CTUI_WM_FILEMANAGER){.show = fm_show, .userdata = super};
    if (super->bus && ctui_wm_filemanager_bus(&super->fm, super->bus) == 0) {
      super->fm_on = 1;
    }

    else {
      ctui_wm_filemanager_free(&super->fm);
    }
  }

  else if (!super->cfg->files_manager && super->fm_on) {
    ctui_wm_filemanager_free(&super->fm);
    super->fm_on = 0;
  }
}

void ctui_wm_super_files_stop(SUPER *super) {
  if (super->chooser_on) {
    ctui_wm_chooser_free(&super->chooser);
    super->chooser_on = 0;
  }

  if (super->fm_on) {
    ctui_wm_filemanager_free(&super->fm);
    super->fm_on = 0;
  }
}
