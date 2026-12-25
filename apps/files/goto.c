/* PATH_MAX (dir.h) */
#define _DEFAULT_SOURCE

#include "goto.h"

#include "dir.h"
#include "launcher/launcher.h"

#include <stdio.h>
#include <string.h>

void ctui_wm_files_goto_line(const char *typed, const char *cwd, char *out,
                             size_t cap) {
  char path[8192];
  char esc[16384];

  if (typed[0] == '/' || typed[0] == '~') {
    snprintf(path, sizeof path, "%s", typed);
  }

  else {
    snprintf(path, sizeof path, "%s%s%s", cwd, strcmp(cwd, "/") == 0 ? "" : "/",
             typed);
  }

  /* a leading ~ stays bare, or zsh won't expand it */
  size_t keep = path[0] == '~' ? strcspn(path, "/") : 0;
  ctui_wm_launcher_escape(path + keep, esc, sizeof esc);
  snprintf(out, cap, "cd %.*s%s", (int)keep, path, esc);
}

void ctui_wm_files_goto_text(const char *insert, char *out, size_t cap) {
  if (!strncmp(insert, "cd ", 3)) {
    insert += 3;
  }

  ctui_wm_launcher_unescape(insert, out, cap);
}

int ctui_wm_files_goto_resolve(const char *typed, const char *cwd,
                               const char *home, char *out, size_t cap) {
  while (*typed == ' ') {
    typed++;
  }

  if (!*typed) {
    return -1;
  }

  char path[8192];
  if (typed[0] == '~' && (!typed[1] || typed[1] == '/')) {
    snprintf(path, sizeof path, "%s%s", home, typed + 1);
  }

  else if (typed[0] == '/') {
    snprintf(path, sizeof path, "%s", typed);
  }

  else {
    snprintf(path, sizeof path, "%s/%s", cwd, typed);
  }

  return ctui_wm_files_tidy(path, out, cap);
}
