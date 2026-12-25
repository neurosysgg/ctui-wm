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

static void arg(BUILD *build, const char *fmt, ...)
    __attribute__((format(printf, 2, 3)));
static void arg(BUILD *build, const char *fmt, ...) {
  if (build->bad || build->argc == CTUI_WM_VMS_ARGS) {
    build->bad = 1;
    return;
  }

  size_t room = sizeof build->a->buf - build->at;
  va_list ap;
  va_start(ap, fmt);
  int written = vsnprintf(build->a->buf + build->at, room, fmt, ap);

  va_end(ap);
  if (written < 0 || (size_t)written >= room) {
    build->bad = 1;
    return;
  }

  build->a->argv[build->argc++] = build->a->buf + build->at;
  build->a->argv[build->argc] = NULL;
  build->at += (size_t)written + 1;
}

static int is_url(const char *text) {
  return !strncmp(text, "http://", 7) || !strncmp(text, "https://", 8) ||
         !strncmp(text, "ftp://", 6);
}

const char *ctui_wm_vms_new_check(const CTUI_WM_VMS_NEW *new) {
  if (!new->name || !new->name[0]) {
    return "it needs a name";
  }

  if (strchr(new->name, '/')) {
    return "a name without \"/\"";
  }

  if (!new->iso || !new->iso[0]) {
    return "it needs an installer: an ISO file or a URL (anything else: "
           "virt-manager)";
  }

  if (new->mem_mib < 128) {
    return "at least 128 MiB of memory";
  }

  if (new->vcpus < 1) {
    return "at least one vCPU";
  }

  if (new->disk_gib < 0) {
    return "a disk size of 0 (none) or more";
  }

  if (new->net == CTUI_WM_VMS_NET_NETWORK &&
      (!new->network || !new->network[0])) {
    return "which network?";
  }

  if (strchr(new->name, ',') || (new->pool && strchr(new->pool, ',')) ||
      (new->network && strchr(new->network, ','))) {
    return "no \",\" in names (virt-install's separator)";
  }

  return NULL;
}

int ctui_wm_vms_new_argv(const CTUI_WM_VMS_NEW *new, CTUI_WM_VMS_ARGV *a) {
  BUILD b = {.a = a};
  a->argv[0] = NULL;
  arg(&b, "virt-install");

  if (new->uri && new->uri[0]) {
    arg(&b, "--connect");
    arg(&b, "%s", new->uri);
  }

  arg(&b, "--name");
  arg(&b, "%s", new->name);
  arg(&b, "--memory");
  arg(&b, "%d", new->mem_mib);
  arg(&b, "--vcpus");
  arg(&b, "%d", new->vcpus);
  arg(&b, "--osinfo");

  if (new->os && new->os[0]) {
    arg(&b, "%s", new->os);
  }

  else {
    arg(&b, "detect=on,require=off"); /* unknown: generic, not an error */
  }

  arg(&b, is_url(new->iso) ? "--location" : "--cdrom");
  arg(&b, "%s", new->iso);
  arg(&b, "--disk");

  if (new->disk_gib > 0) {
    if (new->pool && new->pool[0]) {
      arg(&b, "pool=%s,size=%d,format=qcow2", new->pool, new->disk_gib);
    }

    else {
      arg(&b, "size=%d,format=qcow2", new->disk_gib);
    }
  }

  else {
    arg(&b, "none");
  }

  arg(&b, "--network");
  if (new->net == CTUI_WM_VMS_NET_NETWORK) {
    arg(&b, "network=%s", new->network);
  }

  else {
    arg(&b, new->net == CTUI_WM_VMS_NET_USER ? "user" : "none");
  }

  if (new->uefi) {
    arg(&b, "--boot");
    arg(&b, "uefi");
  }

  arg(&b, "--noautoconsole");
  return b.bad ? -1 : 0;
}

/* a word the shell takes as it is */
static int plain(const char *text) {
  if (!*text) {
    return 0;
  }

  for (; *text; text++) {
    if (!strchr("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ"
                "0123456789-_./:=,+@%",
                *text)) {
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
    const char *text = argv[i];
    char word[1024];
    size_t w = 0;

    if (strlen(text) + 2 >= sizeof word) {
      return -1;
    }

    if (plain(text)) {
      w = (size_t)snprintf(word, sizeof word, "%s", text);
    }

    else {
      word[w++] = '\'';
      for (; *text && w + 5 < sizeof word; text++) {
        if (*text == '\'') {
          memcpy(word + w, "'\\''", 4);
          w += 4;
        }

        else {
          word[w++] = *text;
        }
      }

      if (*text) {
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
