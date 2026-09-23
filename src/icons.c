/* fork/pipe2/prctl are POSIX + Linux, not C11 */
#define _GNU_SOURCE

#include "icons.h"

#include "ctui.h"

#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/prctl.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

/* $1 kind ("name"/"app"), $2 name or app, $3 theme path or class, $4 the
 * cache, $5 the stylesheet. Prints the PNG's path, or nothing. */
static const char CTUI_WM_ICONS_SCRIPT[] =
    "find_icon() {\n"
    "  case \"$1\" in /*) [ -f \"$1\" ] && { echo \"$1\"; return; };; esac\n"
    "  if [ -n \"$2\" ] && [ -d \"$2\" ]; then\n"
    "    f=$(find \"$2\" \\( -name \"$1.png\" -o -name \"$1.svg\" -o -name "
    "\"$1.svgz\" \\) 2>/dev/null | head -n1)\n"
    "    [ -n \"$f\" ] && { echo \"$f\"; return; }\n"
    "  fi\n"
    "  kiconfinder6 \"$1\" 2>/dev/null\n"
    "}\n"
    "p=\n"
    "if [ \"$1\" = app ]; then\n"
    "  icon=\n"
    "  for d in \"${XDG_DATA_HOME:-$HOME/.local/share}\" $(printf %s "
    "\"${XDG_DATA_DIRS:-/usr/local/share:/usr/share}\" | tr : ' '); do\n"
    "    for n in \"$2\" \"$3\"; do\n"
    "      f=\"$d/applications/$n.desktop\"\n"
    "      [ -n \"$n\" ] && [ -f \"$f\" ] && { icon=$(grep -m1 '^Icon=' "
    "\"$f\" | cut -d= -f2-); break 2; }\n"
    "    done\n"
    "  done\n"
    "  for n in \"$icon\" \"$2\" \"$3\" \"$(printf %s \"$3\" | tr A-Z "
    "a-z)\"; do\n"
    "    [ -n \"$n\" ] && p=$(find_icon \"$n\") && [ -n \"$p\" ] && break\n"
    "  done\n"
    "else\n"
    "  p=$(find_icon \"$2\" \"$3\")\n"
    "fi\n"
    "case \"$p\" in\n"
    "  *.png) echo \"$p\" ;;\n"
    "  *.svg|*.svgz)\n"
    "    o=\"$4/$(printf %s \"$p\" | md5sum | cut -c1-16).png\"\n"
    "    { [ \"$o\" -nt \"$p\" ] || rsvg-convert -s \"$5\" -w 64 -h 64 -a "
    "-o \"$o\" \"$p\"; } && echo \"$o\" ;;\n"
    "esac\n";

/* a light fill/color for whatever doesn't set its own */
static const char CTUI_WM_ICONS_CSS[] =
    "svg { fill: #dcdcdc; color: #dcdcdc; }\n";

static void mkdir_p(const char *path) {
  char tmp[4096];
  snprintf(tmp, sizeof tmp, "%s", path);
  for (char *p = tmp + 1; *p; p++) {
    if (*p == '/') {
      *p = '\0';
      mkdir(tmp, 0700);
      *p = '/';
    }
  }
  mkdir(tmp, 0700);
}

void ctui_wm_icons_init(CTUI_WM_ICONS *ic, const char *dir) {
  *ic = (CTUI_WM_ICONS){.running = -1, .fd = -1};
  snprintf(ic->dir, sizeof ic->dir, "%s", dir);
  snprintf(ic->css, sizeof ic->css, "%s/symbolic.css", dir);
  mkdir_p(dir);
  FILE *f = fopen(ic->css, "w");
  if (f) {
    fputs(CTUI_WM_ICONS_CSS, f);
    fclose(f);
  }
}

/* abandon: the child may still run (else it's done and maybe reaped by
 * the supervisor's waitpid(-1) already: no signal to a pid that may be
 * reused) */
static void stop(CTUI_WM_ICONS *ic, int abandon) {
  if (ic->fd >= 0) {
    close(ic->fd);
    ic->fd = -1;
  }
  if (ic->pid > 0) {
    if (abandon) {
      kill(ic->pid, SIGTERM);
    }
    waitpid(ic->pid, NULL, abandon ? 0 : WNOHANG);
    ic->pid = 0;
  }
  free(ic->out.s);
  ic->out = (CTUI_WM_BUF){0};
  ic->running = -1;
}

void ctui_wm_icons_free(CTUI_WM_ICONS *ic) {
  stop(ic, 1);
  for (int i = 0; i < ic->count; i++) {
    free(ic->icons[i].key);
    free(ic->icons[i].path);
  }
  free(ic->icons);
  ic->icons = NULL;
  ic->count = 0;
}

static CTUI_WM_ICON *find(CTUI_WM_ICONS *ic, const char *key) {
  for (int i = 0; i < ic->count; i++) {
    if (strcmp(ic->icons[i].key, key) == 0) {
      return &ic->icons[i];
    }
  }
  return NULL;
}

static CTUI_WM_ICON *add(CTUI_WM_ICONS *ic, const char *key, const char *path) {
  ic->icons = realloc(ic->icons, (size_t)(ic->count + 1) * sizeof *ic->icons);
  CTUI_WM_ICON *icon = &ic->icons[ic->count++];
  *icon =
      (CTUI_WM_ICON){.key = strdup(key), .path = path ? strdup(path) : NULL};
  return icon;
}

/* keys are "kind\tA\tB": the script's arguments */
static void start_next(CTUI_WM_ICONS *ic) {
  int next = -1;
  for (int i = 0; next < 0 && i < ic->count; i++) {
    if (!ic->icons[i].path) {
      next = i;
    }
  }
  if (ic->running >= 0 || next < 0) {
    return;
  }
  char *key = strdup(ic->icons[next].key);
  char *a = strchr(key, '\t');
  char *b = a ? strchr(a + 1, '\t') : NULL;
  if (!a || !b) {
    free(key);
    free(ic->icons[next].path);
    ic->icons[next].path = strdup("");
    start_next(ic);
    return;
  }
  *a++ = '\0';
  *b++ = '\0';
  int p[2];
  if (pipe2(p, O_CLOEXEC) != 0) {
    free(key);
    return;
  }
  pid_t pid = fork();
  if (pid == 0) {
    /* the supervisor blocks these for signalfd */
    sigset_t none;
    sigemptyset(&none);
    sigprocmask(SIG_SETMASK, &none, NULL);
    prctl(PR_SET_PDEATHSIG, SIGTERM);
    int null = open("/dev/null", O_RDWR);
    dup2(null, 0);
    dup2(p[1], 1);
    dup2(null, 2);
    execlp("sh", "sh", "-c", CTUI_WM_ICONS_SCRIPT, "sh", key, a, b, ic->dir,
           ic->css, (char *)NULL);
    _exit(127);
  }
  close(p[1]);
  free(key);
  if (pid < 0) {
    close(p[0]);
    return;
  }
  fcntl(p[0], F_SETFL, fcntl(p[0], F_GETFL) | O_NONBLOCK);
  ic->pid = pid;
  ic->fd = p[0];
  ic->running = next;
}

static const char *lookup(CTUI_WM_ICONS *ic, const char *kind, const char *a,
                          const char *b) {
  if (!a || !a[0]) {
    return NULL;
  }
  CTUI_WM_BUF key = {0};
  ctui_wm_buf_printf(&key, "%s\t%s\t%s", kind, a, b ? b : "");
  CTUI_WM_ICON *icon = find(ic, key.s);
  if (!icon) {
    icon = add(ic, key.s, NULL);
    start_next(ic);
    icon = find(ic, key.s);
  }
  free(key.s);
  return icon->path && icon->path[0] ? icon->path : NULL;
}

const char *ctui_wm_icons_name(CTUI_WM_ICONS *ic, const char *name,
                               const char *theme_path) {
  return lookup(ic, "name", name, theme_path);
}

const char *ctui_wm_icons_app(CTUI_WM_ICONS *ic, const char *app,
                              const char *cls) {
  /* no desktop file name: the class alone */
  return app && app[0] ? lookup(ic, "app", app, cls)
                       : lookup(ic, "app", cls, "");
}

int ctui_wm_icons_prepare(CTUI_WM_ICONS *ic, struct pollfd *pfds, int cap) {
  if (ic->fd < 0 || cap < 1) {
    return 0;
  }
  pfds[0] = (struct pollfd){.fd = ic->fd, .events = POLLIN};
  return 1;
}

void ctui_wm_icons_dispatch(CTUI_WM_ICONS *ic, const struct pollfd *pfds,
                            int n) {
  if (n < 1 || ic->fd < 0 || pfds[0].fd != ic->fd || !pfds[0].revents) {
    return;
  }
  char buf[4096];
  ssize_t got;
  while ((got = read(ic->fd, buf, sizeof buf)) > 0) {
    ctui_wm_buf_add(&ic->out, buf, (size_t)got);
  }
  if (got < 0 && (errno == EAGAIN || errno == EINTR)) {
    return;
  }
  /* EOF: the answer is the first line */
  CTUI_WM_ICON *icon = &ic->icons[ic->running];
  ctui_wm_buf_add(&ic->out, "", 0);
  char *line = ic->out.s;
  line[strcspn(line, "\n")] = '\0';
  free(icon->path);
  icon->path = strdup(line[0] == '/' ? line : "");
  ctui_logf(E_INF, "[CTUI_WM:ICONS] - %s -> %s @ tick %d\n", icon->key,
            icon->path[0] ? icon->path : "(none)", ctui_tick_advance());
  stop(ic, 0);
  start_next(ic);
  if (ic->changed) {
    ic->changed(ic, ic->userdata);
  }
}

/* --- PNG --- */

static uint32_t crc32_of(uint32_t crc, const unsigned char *p, size_t n) {
  static uint32_t table[256];
  if (!table[1]) {
    for (uint32_t i = 0; i < 256; i++) {
      uint32_t c = i;
      for (int k = 0; k < 8; k++) {
        c = c & 1 ? 0xEDB88320u ^ (c >> 1) : c >> 1;
      }
      table[i] = c;
    }
  }
  crc = ~crc;
  for (size_t i = 0; i < n; i++) {
    crc = table[(crc ^ p[i]) & 0xFF] ^ (crc >> 8);
  }
  return ~crc;
}

static void be32(unsigned char *p, uint32_t v) {
  p[0] = (unsigned char)(v >> 24);
  p[1] = (unsigned char)(v >> 16);
  p[2] = (unsigned char)(v >> 8);
  p[3] = (unsigned char)v;
}

static int chunk(FILE *f, const char *type, const unsigned char *data,
                 size_t len) {
  unsigned char head[8], tail[4];
  be32(head, (uint32_t)len);
  memcpy(head + 4, type, 4);
  uint32_t crc = crc32_of(crc32_of(0, head + 4, 4), data, len);
  be32(tail, crc);
  return fwrite(head, 1, 8, f) == 8 && fwrite(data, 1, len, f) == len &&
                 fwrite(tail, 1, 4, f) == 4
             ? 0
             : -1;
}

int ctui_wm_icons_write_png(const char *path, const unsigned char *rgba, int w,
                            int h) {
  if (w <= 0 || h <= 0) {
    return -1;
  }
  /* each row starts with its filter type: 0, none */
  size_t row = (size_t)w * 4, raw_len = (row + 1) * (size_t)h;
  unsigned char *raw = malloc(raw_len);
  for (int y = 0; y < h; y++) {
    raw[(row + 1) * (size_t)y] = 0;
    memcpy(raw + (row + 1) * (size_t)y + 1, rgba + row * (size_t)y, row);
  }
  size_t z_len;
  unsigned char *z = ctui_deflate_compress(raw, raw_len, &z_len);
  free(raw);
  if (!z) {
    return -1;
  }
  /* written next to it and renamed in, so a zone never reads half a file */
  char tmp[4096 + 8];
  snprintf(tmp, sizeof tmp, "%s.tmp", path);
  FILE *f = fopen(tmp, "wb");
  unsigned char ihdr[13];
  be32(ihdr, (uint32_t)w);
  be32(ihdr + 4, (uint32_t)h);
  memcpy(ihdr + 8, "\x08\x06\x00\x00\x00", 5); /* 8-bit RGBA */
  int r = f && fwrite("\x89PNG\r\n\x1a\n", 1, 8, f) == 8 &&
                  chunk(f, "IHDR", ihdr, sizeof ihdr) == 0 &&
                  chunk(f, "IDAT", z, z_len) == 0 &&
                  chunk(f, "IEND", NULL, 0) == 0
              ? 0
              : -1;
  if (f && fclose(f) != 0) {
    r = -1;
  }
  free(z);
  if (r == 0 && rename(tmp, path) != 0) {
    r = -1;
  }
  if (r != 0) {
    unlink(tmp);
  }
  return r;
}

const char *ctui_wm_icons_pixmap(CTUI_WM_ICONS *ic, const unsigned char *rgba,
                                 int w, int h) {
  if (!rgba || w <= 0 || h <= 0) {
    return NULL;
  }
  /* FNV-1a over the size and the pixels */
  uint64_t hash = 0xcbf29ce484222325u;
  unsigned char dims[8];
  be32(dims, (uint32_t)w);
  be32(dims + 4, (uint32_t)h);
  for (size_t i = 0; i < 8; i++) {
    hash = (hash ^ dims[i]) * 0x100000001b3u;
  }
  for (size_t i = 0; i < (size_t)w * (size_t)h * 4; i++) {
    hash = (hash ^ rgba[i]) * 0x100000001b3u;
  }
  char key[64];
  snprintf(key, sizeof key, "pixmap\t%016llx\t", (unsigned long long)hash);
  CTUI_WM_ICON *icon = find(ic, key);
  if (!icon) {
    char path[4096 + 32];
    snprintf(path, sizeof path, "%s/px-%016llx.png", ic->dir,
             (unsigned long long)hash);
    struct stat st;
    int ok =
        stat(path, &st) == 0 || ctui_wm_icons_write_png(path, rgba, w, h) == 0;
    if (!ok) {
      ctui_logf(E_WRN, "[CTUI_WM:ICONS] - can't write %s\n", path);
    }
    icon = add(ic, key, ok ? path : "");
  }
  return icon->path[0] ? icon->path : NULL;
}
