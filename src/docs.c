/* readlink() is POSIX, realpath() XSI: not C11 */
#define _XOPEN_SOURCE 700

#include "docs.h"

#include "base/config.h"
#include "ctui.h"

#include <dirent.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static int has_index(const char *dir) {
  char path[PATH_MAX + 16];
  snprintf(path, sizeof path, "%s/index.md", dir);
  return access(path, R_OK) == 0;
}

int ctui_wm_docs_dir(const char *exe, char *out, size_t cap) {
  const char *env = getenv("CTUI_WM_DOCS_DIR");
  if (env && *env) {
    snprintf(out, cap, "%s", env);
    return has_index(out) ? 0 : -1;
  }

  char bin[PATH_MAX];
  snprintf(bin, sizeof bin, "%s", exe);
  char *slash = strrchr(bin, '/');

  if (!slash) {
    return -1;
  }

  *slash = '\0';
  const char *tries[] = {"%s/../share/doc/ctui-wm", "%s/docs"};

  for (size_t i = 0; i < sizeof tries / sizeof *tries; i++) {
    char dir[PATH_MAX + 32];
    snprintf(dir, sizeof dir, tries[i], bin);
    char real[PATH_MAX];

    if (realpath(dir, real) && has_index(real)) {
      snprintf(out, cap, "%s", real);
      return 0;
    }
  }

  return -1;
}

int ctui_wm_docs_page(const char *dir, const char *page, char *out,
                      size_t cap) {
  if (!page || !*page) {
    page = "index";
  }

  if (strchr(page, '/')) {
    return -1; /* a page, not a path */
  }

  size_t len = strlen(page);
  int ext = len > 3 && strcmp(page + len - 3, ".md") == 0;
  int w = snprintf(out, cap, "%s/%s%s", dir, page, ext ? "" : ".md");

  return w > 0 && (size_t)w < cap && access(out, R_OK) == 0 ? 0 : -1;
}

/* whether the first word of cmd is a program on path */
static int on_path(const char *cmd, const char *path) {
  char prog[256];
  snprintf(prog, sizeof prog, "%.*s", (int)strcspn(cmd, " \t"), cmd);

  if (strchr(prog, '/')) {
    return access(prog, X_OK) == 0;
  }

  while (path && *path) {
    size_t len = strcspn(path, ":");
    char file[PATH_MAX + 256];

    snprintf(file, sizeof file, "%.*s/%s", (int)len, path, prog);
    if (len && access(file, X_OK) == 0) {
      return 1;
    }

    path += len + (path[len] == ':');
  }

  return 0;
}

const char *ctui_wm_docs_viewer(const char *configured, const char *path) {
  if (configured && *configured) {
    return configured;
  }

  static const char *const viewers[] = CTUI_WM_DOCS_VIEWERS;
  for (int i = 0; viewers[i]; i++) {
    if (on_path(viewers[i], path)) {
      return viewers[i];
    }
  }

  return NULL;
}

static void usage(FILE *file) {
  fprintf(file, "usage: ctui-wm docs [-c CONFIG] [--viewer=CMD] [--path] "
                "[PAGE]\n");
}

static int md_page(const struct dirent *entry) {
  size_t len = strlen(entry->d_name);
  return len > 3 && strcmp(entry->d_name + len - 3, ".md") == 0;
}

/* the pages there are, for a PAGE that isn't one */
static void list_pages(const char *dir) {
  struct dirent **pages;
  int count = scandir(dir, &pages, md_page, alphasort);

  if (count < 0) {
    fprintf(stderr, "(can't list %s)\n", dir);
    return;
  }

  for (int i = 0; i < count; i++) {
    fprintf(stderr, "%.*s\n", (int)strlen(pages[i]->d_name) - 3,
            pages[i]->d_name);
    free(pages[i]);
  }

  free(pages);
}

int ctui_wm_docs_main(int argc, char **argv) {
  const char *config = NULL;
  const char *viewer = NULL;
  const char *page = NULL;
  int print_path = 0;

  for (int i = 0; i < argc; i++) {
    if (strcmp(argv[i], "-c") == 0 && i + 1 < argc) {
      config = argv[++i];
    }

    else if (strncmp(argv[i], "--config=", 9) == 0) {
      config = argv[i] + 9;
    }

    else if (strncmp(argv[i], "--viewer=", 9) == 0) {
      viewer = argv[i] + 9;
    }

    else if (strcmp(argv[i], "--path") == 0) {
      print_path = 1;
    }

    else if (strcmp(argv[i], "-h") == 0 || strcmp(argv[i], "--help") == 0) {
      usage(stdout);
      return 0;
    }

    else if (!page && argv[i][0] != '-') {
      page = argv[i];
    }

    else {
      usage(stderr);
      return 2;
    }
  }

  char exe_path[PATH_MAX] = "";
  ssize_t got = readlink("/proc/self/exe", exe_path, sizeof exe_path - 1);
  exe_path[got > 0 ? got : 0] = '\0';
  char dir[PATH_MAX];

  if (ctui_wm_docs_dir(exe_path, dir, sizeof dir) != 0) {
    fprintf(stderr,
            "ctui-wm docs: no manual found (looked for index.md in "
            "$CTUI_WM_DOCS_DIR, <bin>/../share/doc/ctui-wm and <bin>/docs; "
            "`make install` puts it in the first)\n");
    return 1;
  }

  if (print_path) {
    printf("%s\n", dir);
    return 0;
  }

  char file[PATH_MAX + 64];
  if (ctui_wm_docs_page(dir, page, file, sizeof file) != 0) {
    fprintf(stderr, "ctui-wm docs: no page \"%s\"; there are:\n", page);
    list_pages(dir);
    return 1;
  }

  char configured[1024]; /* the config's viewer, past the config */
  if (!viewer) {
    char err[512];
    CTUI_WM_CONFIG *settings = ctui_wm_config_load(
        config ? config : ctui_wm_config_default_path(), err, sizeof err);

    if (settings && settings->docs_viewer) {
      snprintf(configured, sizeof configured, "%s", settings->docs_viewer);
      viewer = configured;
    }

    ctui_wm_config_free(settings);
  }

  viewer = ctui_wm_docs_viewer(viewer, getenv("PATH"));
  if (!viewer) {
    fprintf(stderr,
            "ctui-wm docs: no viewer installed (tried frogmouth, "
            "glow, bat, less); the manual is in %s\n",
            dir);
    return 1;
  }

  /* frogmouth follows the links between pages relative to its cwd */
  if (chdir(dir) != 0) {
    perror(dir);
  }

  char script[1200];
  snprintf(script, sizeof script, "exec %s \"$1\"", viewer);
  execl("/bin/sh", "sh", "-c", script, "sh", file, (char *)NULL);
  perror("/bin/sh");

  return 127;
}
