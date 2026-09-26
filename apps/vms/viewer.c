/* The command that shows a domain's screen (viewer.h). */
#include "viewer.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

static int in_path(const char *prog, const char *path) {
  char buf[4096];
  for (const char *p = path ? path : "/usr/bin:/bin"; *p;) {
    size_t len = strcspn(p, ":");
    if (len && len + strlen(prog) + 2 <= sizeof buf) {
      snprintf(buf, sizeof buf, "%.*s/%s", (int)len, p, prog);
      if (access(buf, X_OK) == 0) {
        return 1;
      }
    }
    p += len;
    p += *p == ':';
  }
  return 0;
}

/* s in single quotes, a ' inside as '\'' */
static int quote(const char *s, char *out, size_t cap, size_t *at) {
  if (*at + 1 >= cap) {
    return -1;
  }
  out[(*at)++] = '\'';
  for (; *s; s++) {
    const char *piece = *s == '\'' ? "'\\''" : NULL;
    size_t n = piece ? 4 : 1;
    if (*at + n + 1 >= cap) {
      return -1;
    }
    memcpy(out + *at, piece ? piece : s, n);
    *at += n;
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
  for (const char *p = cmd; *p;) {
    size_t i = 0;
    while (i < 3 && strncmp(p, vars[i].key, strlen(vars[i].key))) {
      i++;
    }
    if (i < 3) {
      if (quote(vars[i].value, out, cap, &at) != 0) {
        return -1;
      }
      p += strlen(vars[i].key);
      continue;
    }
    if (at + 2 >= cap) {
      return -1;
    }
    out[at++] = *p++;
  }
  out[at] = '\0';
  return 0;
}

int ctui_wm_vms_viewer(const CTUI_WM_JSON *viewers, const char *name,
                       const char *uuid, const char *uri, int looking_glass,
                       const char *path, char *out, size_t cap) {
  const char *cmd = ctui_wm_json_str(ctui_wm_json_get(viewers, name), NULL);
  if (!cmd) {
    cmd = ctui_wm_json_str(ctui_wm_json_get(viewers, "*"), NULL);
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
  pid_t pid = fork();
  if (pid < 0) {
    return -1;
  }
  if (pid == 0) {
    if (fork() != 0) {
      _exit(0);
    }
    setsid();
    int fd = open("/dev/null", O_RDWR);
    if (fd >= 0) {
      dup2(fd, 0);
      dup2(fd, 1);
      dup2(fd, 2);
      if (fd > 2) {
        close(fd);
      }
    }
    execl("/bin/sh", "sh", "-c", cmd, (char *)NULL);
    _exit(127);
  }
  while (waitpid(pid, NULL, 0) < 0 && errno == EINTR) {
  }
  return 0;
}
