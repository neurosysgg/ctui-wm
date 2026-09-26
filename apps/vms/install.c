/* A new machine's virt-install command (install.h). */
#include "install.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

typedef struct {
  CTUI_WM_VMS_ARGV *a;
  int argc;
  size_t at;
  int bad;
} BUILD;

static void arg(BUILD *b, const char *fmt, ...)
    __attribute__((format(printf, 2, 3)));
static void arg(BUILD *b, const char *fmt, ...) {
  if (b->bad || b->argc == CTUI_WM_VMS_ARGS) {
    b->bad = 1;
    return;
  }
  size_t room = sizeof b->a->buf - b->at;
  va_list ap;
  va_start(ap, fmt);
  int n = vsnprintf(b->a->buf + b->at, room, fmt, ap);
  va_end(ap);
  if (n < 0 || (size_t)n >= room) {
    b->bad = 1;
    return;
  }
  b->a->argv[b->argc++] = b->a->buf + b->at;
  b->a->argv[b->argc] = NULL;
  b->at += (size_t)n + 1;
}

static int is_url(const char *s) {
  return !strncmp(s, "http://", 7) || !strncmp(s, "https://", 8) ||
         !strncmp(s, "ftp://", 6);
}

const char *ctui_wm_vms_new_check(const CTUI_WM_VMS_NEW *n) {
  if (!n->name || !n->name[0]) {
    return "it needs a name";
  }
  if (strchr(n->name, '/')) {
    return "a name without \"/\"";
  }
  if (!n->iso || !n->iso[0]) {
    return "it needs an installer: an ISO file or a URL (anything else: "
           "virt-manager)";
  }
  if (n->mem_mib < 128) {
    return "at least 128 MiB of memory";
  }
  if (n->vcpus < 1) {
    return "at least one vCPU";
  }
  if (n->disk_gib < 0) {
    return "a disk size of 0 (none) or more";
  }
  if (n->net == CTUI_WM_VMS_NET_NETWORK && (!n->network || !n->network[0])) {
    return "which network?";
  }
  if (strchr(n->name, ',') || (n->pool && strchr(n->pool, ',')) ||
      (n->network && strchr(n->network, ','))) {
    return "no \",\" in names (virt-install's separator)";
  }
  return NULL;
}

int ctui_wm_vms_new_argv(const CTUI_WM_VMS_NEW *n, CTUI_WM_VMS_ARGV *a) {
  BUILD b = {.a = a};
  a->argv[0] = NULL;
  arg(&b, "virt-install");
  if (n->uri && n->uri[0]) {
    arg(&b, "--connect");
    arg(&b, "%s", n->uri);
  }
  arg(&b, "--name");
  arg(&b, "%s", n->name);
  arg(&b, "--memory");
  arg(&b, "%d", n->mem_mib);
  arg(&b, "--vcpus");
  arg(&b, "%d", n->vcpus);
  arg(&b, "--osinfo");
  if (n->os && n->os[0]) {
    arg(&b, "%s", n->os);
  } else {
    arg(&b, "detect=on,require=off"); /* unknown: generic, not an error */
  }
  arg(&b, is_url(n->iso) ? "--location" : "--cdrom");
  arg(&b, "%s", n->iso);
  arg(&b, "--disk");
  if (n->disk_gib > 0) {
    if (n->pool && n->pool[0]) {
      arg(&b, "pool=%s,size=%d,format=qcow2", n->pool, n->disk_gib);
    } else {
      arg(&b, "size=%d,format=qcow2", n->disk_gib);
    }
  } else {
    arg(&b, "none");
  }
  arg(&b, "--network");
  if (n->net == CTUI_WM_VMS_NET_NETWORK) {
    arg(&b, "network=%s", n->network);
  } else {
    arg(&b, n->net == CTUI_WM_VMS_NET_USER ? "user" : "none");
  }
  if (n->uefi) {
    arg(&b, "--boot");
    arg(&b, "uefi");
  }
  arg(&b, "--noautoconsole");
  return b.bad ? -1 : 0;
}

/* a word the shell takes as it is */
static int plain(const char *s) {
  if (!*s) {
    return 0;
  }
  for (; *s; s++) {
    if (!strchr("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ"
                "0123456789-_./:=,+@%",
                *s)) {
      return 0;
    }
  }
  return 1;
}

int ctui_wm_vms_argv_line(char *const argv[], char *out, size_t cap) {
  size_t at = 0;
  if (!cap) {
    return -1;
  }
  out[0] = '\0';
  for (int i = 0; argv[i]; i++) {
    const char *s = argv[i];
    char word[1024];
    size_t w = 0;
    if (strlen(s) + 2 >= sizeof word) {
      return -1;
    }
    if (plain(s)) {
      w = (size_t)snprintf(word, sizeof word, "%s", s);
    } else {
      word[w++] = '\'';
      for (; *s && w + 5 < sizeof word; s++) {
        if (*s == '\'') {
          memcpy(word + w, "'\\''", 4);
          w += 4;
        } else {
          word[w++] = *s;
        }
      }
      if (*s) {
        return -1; /* its quotes made it too long */
      }
      word[w++] = '\'';
      word[w] = '\0';
    }
    if (at + (i ? 1 : 0) + w >= cap) {
      return -1;
    }
    if (i) {
      out[at++] = ' ';
    }
    memcpy(out + at, word, w + 1);
    at += w;
  }
  return 0;
}
