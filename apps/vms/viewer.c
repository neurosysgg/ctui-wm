/* The command that shows a domain's screen (viewer.h). */
#include "viewer.h"

#include "base/spawn.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

static int in_path(const char *prog, const char *path) {
  char buf[4096];
  for (const char *cur = path ? path : "/usr/bin:/bin"; *cur;) {
    size_t len = strcspn(cur, ":");
    if (len && len + strlen(prog) + 2 <= sizeof buf) {
      snprintf(buf, sizeof buf, "%.*s/%s", (int)len, cur, prog);
      if (access(buf, X_OK) == 0) {
        return 1;
      }
    }

    cur += len;
    cur += *cur == ':';
  }

  return 0;
}

/* `text` in single quotes, a ' inside as '\'' */
static int quote(const char *text, char *out, size_t cap, size_t *at) {
  if (*at + 1 >= cap) {
    return -1;
  }

  out[(*at)++] = '\'';
  for (; *text; text++) {
    const char *piece = *text == '\'' ? "'\\''" : NULL;
    size_t len = piece ? 4 : 1;

    if (*at + len + 1 >= cap) {
      return -1;
    }

    memcpy(out + *at, piece ? piece : text, len);
    *at += len;
  }

  if (*at + 1 >= cap) {
    return -1;
  }

  out[(*at)++] = '\'';
  return 0;
}

static int expand(const char *cmd, const char *name, const char *uuid,
                  const char *uri, char *out, size_t cap) {
  const struct {
    const char *key, *value;
  } vars[] = {{"{name}", name}, {"{uuid}", uuid}, {"{uri}", uri}};
  size_t at = 0;

  for (const char *cur = cmd; *cur;) {
    size_t i = 0;
    while (i < 3 && strncmp(cur, vars[i].key, strlen(vars[i].key))) {
      i++;
    }

    if (i < 3) {
      if (quote(vars[i].value, out, cap, &at) != 0) {
        return -1;
      }

      cur += strlen(vars[i].key);
      continue;
    }

    if (at + 2 >= cap) {
      return -1;
    }

    out[at++] = *cur++;
  }

  out[at] = '\0';
  return 0;
}

int ctui_wm_vms_viewer(const CTUI_JSON *viewers, const char *name,
                       const char *uuid, const char *uri, int looking_glass,
                       const char *path, char *out, size_t cap) {
  const char *cmd = ctui_json_str(ctui_json_get(viewers, name), NULL);
  if (!cmd) {
    cmd = ctui_json_str(ctui_json_get(viewers, "*"), NULL);
  }

  if (!cmd && looking_glass && in_path("looking-glass-client", path)) {
    cmd = "looking-glass-client";
  }

  if (!cmd && in_path("virt-viewer", path)) {
    cmd = "virt-viewer --connect {uri} --uuid {uuid}";
  }

  if (!cmd && in_path("virt-manager", path)) {
    cmd = "virt-manager --connect {uri} --show-domain-console {name}";
  }

  if (!cmd) {
    return -1;
  }

  return expand(cmd, name, uuid, uri, out, cap);
}

int ctui_wm_vms_spawn(const char *cmd) {
  CTUI_WM_SPAWN spawn = {.argv = (const char *[]){"/bin/sh", "-c", cmd, NULL},
                         .flags = CTUI_WM_SPAWN_DETACH};
  CTUI_WM_PROC proc;
  return ctui_wm_spawn(&spawn, &proc);
}
