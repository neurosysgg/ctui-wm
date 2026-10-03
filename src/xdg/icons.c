/* fork/pipe2/prctl are POSIX + Linux, not C11 */
#define _GNU_SOURCE

#include "xdg/icons.h"

#include "base/spawn.h"
#include "ctui.h"
#include "xdg/icontheme.h"
#include "xdg/png.h"

#include <dirent.h>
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

/* $1 the icon file found, $2 the cache, $3 the stylesheet. Prints the PNG
 * to use: the file itself, or an SVG rendered into the cache (kept while
 * it's newer than the SVG). Other formats: nothing */
static const char CTUI_WM_ICONS_SCRIPT[] =
    "case \"$1\" in\n"
    "  *.png) printf '%s\\n' \"$1\" ;;\n"
    "  *.svg|*.svgz)\n"
    "    o=\"$2/$(printf %s \"$1\" | md5sum | cut -c1-16).png\"\n"
    "    { [ \"$o\" -nt \"$1\" ] || rsvg-convert -s \"$3\" -w 64 -h 64 -a "
    "-o \"$o\" \"$1\"; } && printf '%s\\n' \"$o\" ;;\n"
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
static int is_file(const char *path) {
  struct stat st;
  return stat(path, &st) == 0 && S_ISREG(st.st_mode);
}

/* name.png/.svg/.svgz anywhere under dir (a tray item's IconThemePath, a
 * small tree), depth-limited */
static int find_under(const char *dir, const char *name, int depth, char *out,
                      size_t cap) {
  static const char *const exts[] = {"png", "svg", "svgz"};
  for (size_t e = 0; e < sizeof exts / sizeof *exts; e++) {
    snprintf(out, cap, "%s/%s.%s", dir, name, exts[e]);
    if (is_file(out)) {
      return 1;
    }
  }
  DIR *d = depth > 0 ? opendir(dir) : NULL;
  struct dirent *de;
  int found = 0;
  while (d && !found && (de = readdir(d))) {
    if (de->d_name[0] == '.') {
      continue;
    }
    char sub[4096];
    struct stat st;
    snprintf(sub, sizeof sub, "%s/%s", dir, de->d_name);
    if (stat(sub, &st) == 0 && S_ISDIR(st.st_mode)) {
      found = find_under(sub, name, depth - 1, out, cap);
    }
  }
  if (d) {
    closedir(d);
  }
  return found;
}

/* an icon name (or absolute path) to a file: the item's own dir first, then
 * the icon theme */
static int find_icon(const char *name, const char *theme_path, char *out,
                     size_t cap) {
  if (name[0] == '/') {
    snprintf(out, cap, "%s", name);
    return is_file(out);
  }
  if (theme_path && *theme_path && find_under(theme_path, name, 4, out, cap)) {
    return 1;
  }
  return ctui_wm_icontheme_find(NULL, name, 64, out, cap) == 0;
}

/* the Icon= of app.desktop, from the first data dir that has it */
static int desktop_icon(const char *app, char *out, size_t cap) {
  const char *home = getenv("HOME"), *data = getenv("XDG_DATA_HOME");
  const char *dirs = getenv("XDG_DATA_DIRS");
  CTUI_WM_BUF list = {0};
  if (data && *data) {
    ctui_wm_buf_printf(&list, "%s", data);
  } else {
    ctui_wm_buf_printf(&list, "%s/.local/share", home ? home : "");
  }
  ctui_wm_buf_printf(&list, ":%s",
                     dirs && *dirs ? dirs : "/usr/local/share:/usr/share");
  int found = 0;
  for (char *save = NULL, *d = strtok_r(list.s, ":", &save); d && !found;
       d = strtok_r(NULL, ":", &save)) {
    char path[4096];
    snprintf(path, sizeof path, "%s/applications/%s.desktop", d, app);
    FILE *f = fopen(path, "r");
    char line[1024];
    while (f && !found && fgets(line, sizeof line, f)) {
      if (strncmp(line, "Icon=", 5) == 0) {
        line[strcspn(line, "\r\n")] = '\0';
        snprintf(out, cap, "%s", line + 5);
        found = out[0] != '\0';
      }
    }
    if (f) {
      fclose(f);
    }
  }
  free(list.s);
  return found;
}

/* whether an app id / window class can be a file name: they come from
 * the windows themselves, so no path (a "/" or a leading one reaching
 * any file) */
static int plain_name(const char *n) {
  return n && *n && !strchr(n, '/') && strcmp(n, ".") != 0 &&
         strcmp(n, "..") != 0;
}

/* the lookup itself, in the child: kind "name" (a: icon name, b: theme
 * path) or "app" (a: desktop file name, b: window class) */
static int resolve(const char *kind, const char *a, const char *b, char *out,
                   size_t cap) {
  if (strcmp(kind, "app") != 0) {
    return find_icon(a, b, out, cap);
  }
  a = plain_name(a) ? a : "";
  b = plain_name(b) ? b : "";
  char icon[512] = "", lower[256];
  const char *files[] = {a, b};
  for (size_t i = 0; i < 2 && !icon[0]; i++) {
    if (*files[i]) {
      desktop_icon(files[i], icon, sizeof icon);
    }
  }
  snprintf(lower, sizeof lower, "%s", b);
  for (char *p = lower; *p; p++) {
    *p = (char)(*p >= 'A' && *p <= 'Z' ? *p - 'A' + 'a' : *p);
  }
  const char *names[] = {icon, a, b, lower};
  for (size_t i = 0; i < sizeof names / sizeof *names; i++) {
    if (names[i][0] && find_icon(names[i], NULL, out, cap)) {
      return 1;
    }
  }
  return 0;
}

typedef struct {
  const CTUI_WM_ICONS *ic;
  const char *key, *a, *b;
} LOOKUP;

/* in the fork: the lookup (slow: whole icon themes to search), then the
 * script converting what it found */
static int lookup_child(void *arg) {
  const LOOKUP *l = arg;
  char found[4096];
  if (!resolve(l->key, l->a, l->b, found, sizeof found)) {
    return 0;
  }
  ctui_wm_spawn_exec((const char *[]){"sh", "-c", CTUI_WM_ICONS_SCRIPT, "sh",
                                      found, l->ic->dir, l->ic->css, NULL});
  return 127;
}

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
  LOOKUP l = {ic, key, a, b};
  CTUI_WM_SPAWN s = {.fn = lookup_child,
                     .arg = &l,
                     .out = CTUI_WM_SPAWN_PIPE,
                     .flags = CTUI_WM_SPAWN_TIED | CTUI_WM_SPAWN_NONBLOCK};
  CTUI_WM_PROC proc;
  int rc = ctui_wm_spawn(&s, &proc);
  free(key);
  if (rc != 0) {
    return;
  }
  ic->pid = proc.pid;
  ic->fd = proc.out;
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
    add(ic, key.s, NULL);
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

int ctui_wm_icons_idle(const CTUI_WM_ICONS *ic) {
  for (int i = 0; i < ic->count; i++) {
    if (!ic->icons[i].path) {
      return 0;
    }
  }
  return 1;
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

/* raw as a zlib stream of stored (uncompressed) blocks: what
 * ctui_deflate_compress() declines (past its input cap) still makes a
 * PNG, ~4 bytes a pixel; NULL out of memory */
static unsigned char *zlib_stored(const unsigned char *raw, size_t len,
                                  size_t *out_len) {
  size_t blocks = len / 65535 + 1;
  unsigned char *z = malloc(2 + blocks * 5 + len + 4);
  if (!z) {
    return NULL;
  }
  unsigned char *o = z;
  *o++ = 0x78;
  *o++ = 0x01;
  uint32_t a = 1, b = 0;
  size_t at = 0;
  do {
    size_t n = len - at > 65535 ? 65535 : len - at;
    *o++ = at + n == len; /* BFINAL, BTYPE 00 */
    o[0] = (unsigned char)n;
    o[1] = (unsigned char)(n >> 8);
    o[2] = (unsigned char)~n;
    o[3] = (unsigned char)(~n >> 8);
    o += 4;
    memcpy(o, raw + at, n);
    o += n;
    /* Adler-32, the sums reduced every 5552 bytes (zlib's NMAX) */
    for (size_t i = 0; i < n;) {
      size_t end = n - i > 5552 ? i + 5552 : n;
      for (; i < end; i++) {
        a += raw[at + i];
        b += a;
      }
      a %= 65521;
      b %= 65521;
    }
    at += n;
  } while (at < len);
  be32(o, b << 16 | a);
  o += 4;
  *out_len = (size_t)(o - z);
  return z;
}

int ctui_wm_icons_write_png(const char *path, const unsigned char *rgba, int w,
                            int h) {
  if (w <= 0 || h <= 0) {
    return -1;
  }
  /* each row starts with its filter type: 0, none */
  size_t row = (size_t)w * 4, raw_len = (row + 1) * (size_t)h;
  unsigned char *raw = malloc(raw_len);
  if (!raw) {
    return -1;
  }
  for (int y = 0; y < h; y++) {
    raw[(row + 1) * (size_t)y] = 0;
    memcpy(raw + (row + 1) * (size_t)y + 1, rgba + row * (size_t)y, row);
  }
  size_t z_len;
  unsigned char *z = ctui_deflate_compress(raw, raw_len, &z_len);
  if (!z) {
    /* past ctui's cap (a page's picture): stored, kitty reads it once */
    z = zlib_stored(raw, raw_len, &z_len);
  }
  free(raw);
  if (!z) {
    return -1;
  }
  /* written next to it and renamed in, so a zone never reads half a file */
  char tmp[4096 + 32];
  snprintf(tmp, sizeof tmp, "%s.%ld.tmp", path, (long)getpid());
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

const char *ctui_wm_icons_png(CTUI_WM_ICONS *ic, const unsigned char *png,
                              size_t len) {
  static const unsigned char SIG[8] = {0x89, 'P',  'N',  'G',
                                       '\r', '\n', 0x1a, '\n'};
  if (!png || len < 8 || memcmp(png, SIG, 8) != 0) {
    return NULL;
  }
  uint64_t hash = 0xcbf29ce484222325u;
  for (size_t i = 0; i < len; i++) {
    hash = (hash ^ png[i]) * 0x100000001b3u;
  }
  char key[64];
  snprintf(key, sizeof key, "png\t%016llx\t", (unsigned long long)hash);
  CTUI_WM_ICON *icon = find(ic, key);
  if (!icon) {
    char path[4096 + 32];
    snprintf(path, sizeof path, "%s/png-%016llx.png", ic->dir,
             (unsigned long long)hash);
    struct stat st;
    int ok = stat(path, &st) == 0;
    FILE *f = ok ? NULL : fopen(path, "wb");
    if (f) {
      ok = fwrite(png, 1, len, f) == len;
      ok = fclose(f) == 0 && ok;
      if (!ok) {
        unlink(path);
      }
    }
    if (!ok) {
      ctui_logf(E_WRN, "[CTUI_WM:ICONS] - can't write %s\n", path);
    }
    icon = add(ic, key, ok ? path : "");
  }
  return icon && icon->path && icon->path[0] ? icon->path : NULL;
}

/* --- the filter --- */

void ctui_wm_icons_set_filter(CTUI_WM_ICONS *ic,
                              const CTUI_WM_ICONS_FILTER *f) {
  if (f && f->fn && f->size > 0) {
    ic->filter = *f;
  } else {
    ic->filter = (CTUI_WM_ICONS_FILTER){0};
  }
}

/* a hand-made icon for name, into out */
static int override(const CTUI_WM_ICONS *ic, const char *name, char *out,
                    size_t cap) {
  if (!ic->filter.overrides[0] || !plain_name(name)) {
    return 0;
  }
  snprintf(out, cap, "%s/%s.png", ic->filter.overrides, name);
  return is_file(out);
}

/* the filtered PNG of path into out (made if it isn't on disk yet) */
static int filter_file(const CTUI_WM_ICONS *ic, const char *path, char *out,
                       size_t cap) {
  struct stat st;
  if (stat(path, &st) != 0) {
    return 0;
  }
  uint64_t h = 0xcbf29ce484222325u;
  for (const char *p = path; *p; p++) {
    h = (h ^ (unsigned char)*p) * 0x100000001b3u;
  }
  const uint64_t v[] = {(uint64_t)st.st_size, (uint64_t)st.st_mtime,
                        ic->filter.key};
  for (size_t i = 0; i < sizeof v / sizeof *v; i++) {
    for (int b = 0; b < 8; b++) {
      h = (h ^ ((v[i] >> (8 * b)) & 0xff)) * 0x100000001b3u;
    }
  }
  snprintf(out, cap, "%s/flt-%016llx.png", ic->dir, (unsigned long long)h);
  char big[4096 + 64];
  int big_size = ctui_wm_icons_big_path(out, ic->filter.size, big, sizeof big);
  if (is_file(out) && (!big_size || is_file(big))) {
    return 1;
  }
  unsigned char *src;
  int w, hh;
  if (ctui_wm_png_load(path, &src, &w, &hh) != 0) {
    ctui_logf(E_WRN, "[CTUI_WM:ICONS] - can't read %s to filter it\n", path);
    return 0;
  }
  /* the icon itself, then its bigger sibling (missing: the zones keep the
   * small one) */
  const struct {
    const char *file;
    int size;
  } want[] = {{out, ic->filter.size}, {big, big_size}};
  int ok = 1;
  for (int i = 0; i < 2; i++) {
    int size = want[i].size;
    if (!size || is_file(want[i].file)) {
      continue;
    }
    unsigned char *dst = malloc((size_t)size * (size_t)size * 4);
    ic->filter.fn(src, w, hh, dst, size, ic->filter.arg);
    int r = ctui_wm_icons_write_png(want[i].file, dst, size, size);
    free(dst);
    if (r != 0) {
      ctui_logf(E_WRN, "[CTUI_WM:ICONS] - can't write %s\n", want[i].file);
      ok = i ? ok : 0;
    }
  }
  free(src);
  return ok;
}

int ctui_wm_icons_big_path(const char *path, int size, char *out, size_t cap) {
  size_t n = strlen(path);
  int big = size * 3 / 2;
  if (n < 4 || strcmp(path + n - 4, ".png") != 0 || big <= size) {
    return 0;
  }
  int len = snprintf(out, cap, "%.*s@%d.png", (int)(n - 4), path, big);
  return len > 0 && (size_t)len < cap ? big : 0;
}

const char *ctui_wm_icons_filtered(CTUI_WM_ICONS *ic, const char *path,
                                   const char *name) {
  if (!path || !ic->filter.fn) {
    return path;
  }
  char key[4096 + 600];
  snprintf(key, sizeof key, "flt\t%s\t%016llx\t%s", path, ic->filter.key,
           name ? name : "");
  CTUI_WM_ICON *icon = find(ic, key);
  if (!icon) {
    char out[4096 + 64];
    int ok = (name && override(ic, name, out, sizeof out)) ||
             filter_file(ic, path, out, sizeof out);
    icon = add(ic, key, ok ? out : "");
  }
  return icon->path[0] ? icon->path : path;
}
