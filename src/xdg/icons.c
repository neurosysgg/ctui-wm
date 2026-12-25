/* fork/pipe2/prctl are POSIX + Linux, not C11 */
#define _GNU_SOURCE

#include "xdg/icons.h"

#include "base/spawn.h"
#include "ctui.h"
#include "look/png.h"
#include "xdg/icontheme.h"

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

  for (char *cur = tmp + 1; *cur; cur++) {
    if (*cur == '/') {
      *cur = '\0';
      mkdir(tmp, 0700);
      *cur = '/';
    }
  }

  mkdir(tmp, 0700);
}

void ctui_wm_icons_init(CTUI_WM_ICONS *icons, const char *dir) {
  *icons = (CTUI_WM_ICONS){.running = -1, .fd = -1};
  snprintf(icons->dir, sizeof icons->dir, "%s", dir);
  snprintf(icons->css, sizeof icons->css, "%s/symbolic.css", dir);
  mkdir_p(dir);
  FILE *file = fopen(icons->css, "w");

  if (file) {
    fputs(CTUI_WM_ICONS_CSS, file);
    fclose(file);
  }
}

/* abandon: the child may still run (else it's done and maybe reaped by
 * the supervisor's waitpid(-1) already: no signal to a pid that may be
 * reused) */
static void stop(CTUI_WM_ICONS *icons, int abandon) {
  if (icons->fd >= 0) {
    close(icons->fd);
    icons->fd = -1;
  }

  if (icons->pid > 0) {
    if (abandon) {
      kill(icons->pid, SIGTERM);
    }

    waitpid(icons->pid, NULL, abandon ? 0 : WNOHANG);
    icons->pid = 0;
  }

  free(icons->out.s);
  icons->out = (CTUI_BUF){0};
  icons->running = -1;
}

/* the filter gone, its own arg freed */
static void filter_drop(CTUI_WM_ICONS_FILTER *filter) {
  if (filter->free_arg) {
    filter->free_arg(filter->arg);
  }

  *filter = (CTUI_WM_ICONS_FILTER){0};
}

void ctui_wm_icons_free(CTUI_WM_ICONS *icons) {
  stop(icons, 1);
  for (int i = 0; i < icons->count; i++) {
    free(icons->icons[i].key);
    free(icons->icons[i].path);
  }

  free(icons->icons);
  icons->icons = NULL;
  icons->count = 0;
  filter_drop(&icons->filter);
}

static CTUI_WM_ICON *find(CTUI_WM_ICONS *icons, const char *key) {
  for (int i = 0; i < icons->count; i++) {
    if (strcmp(icons->icons[i].key, key) == 0) {
      return &icons->icons[i];
    }
  }

  return NULL;
}

static CTUI_WM_ICON *add(CTUI_WM_ICONS *icons, const char *key,
                         const char *path) {
  icons->icons =
      realloc(icons->icons, (size_t)(icons->count + 1) * sizeof *icons->icons);
  CTUI_WM_ICON *icon = &icons->icons[icons->count++];

  *icon =
      (CTUI_WM_ICON){.key = strdup(key), .path = path ? strdup(path) : NULL};
  return icon;
}

/* keys are "kind\tA\tB": the script's arguments */
static int is_file(const char *path) {
  struct stat file_info;
  return stat(path, &file_info) == 0 && S_ISREG(file_info.st_mode);
}

/* name.png/.svg/.svgz anywhere under dir (a tray item's IconThemePath, a
 * small tree), depth-limited */
static int find_under(const char *dir, const char *name, int depth, char *out,
                      size_t cap) {
  static const char *const exts[] = {"png", "svg", "svgz"};
  for (size_t end = 0; end < sizeof exts / sizeof *exts; end++) {
    snprintf(out, cap, "%s/%s.%s", dir, name, exts[end]);
    if (is_file(out)) {
      return 1;
    }
  }

  DIR *folder = depth > 0 ? opendir(dir) : NULL;
  struct dirent *entry;
  int found = 0;

  while (folder && !found && (entry = readdir(folder))) {
    if (entry->d_name[0] == '.') {
      continue;
    }

    char sub[4096];
    struct stat file_info;

    snprintf(sub, sizeof sub, "%s/%s", dir, entry->d_name);
    if (stat(sub, &file_info) == 0 && S_ISDIR(file_info.st_mode)) {
      found = find_under(sub, name, depth - 1, out, cap);
    }
  }

  if (folder) {
    closedir(folder);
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
  const char *home = getenv("HOME");
  const char *data = getenv("XDG_DATA_HOME");
  const char *dirs = getenv("XDG_DATA_DIRS");
  CTUI_BUF list = {0};

  if (data && *data) {
    ctui_buf_printf(&list, "%s", data);
  }

  else {
    ctui_buf_printf(&list, "%s/.local/share", home ? home : "");
  }

  ctui_buf_printf(&list, ":%s",
                  dirs && *dirs ? dirs : "/usr/local/share:/usr/share");
  int found = 0;

  for (char *save = NULL, *part = strtok_r(list.s, ":", &save); part && !found;
       part = strtok_r(NULL, ":", &save)) {
    char path[4096];
    snprintf(path, sizeof path, "%s/applications/%s.desktop", part, app);
    FILE *file = fopen(path, "r");
    char line[1024];

    while (file && !found && fgets(line, sizeof line, file)) {
      if (strncmp(line, "Icon=", 5) == 0) {
        line[strcspn(line, "\r\n")] = '\0';
        snprintf(out, cap, "%s", line + 5);
        found = out[0] != '\0';
      }
    }

    if (file) {
      fclose(file);
    }
  }

  free(list.s);
  return found;
}

/* whether an app id / window class can be a file name: they come from
 * the windows themselves, so no path (a "/" or a leading one reaching
 * any file) */
static int plain_name(const char *name) {
  return name && *name && !strchr(name, '/') && strcmp(name, ".") != 0 &&
         strcmp(name, "..") != 0;
}

/* the lookup itself, in the child: kind "name" (a: icon name, b: theme
 * path) or "app" (a: desktop file name, b: window class) */
static int resolve(const char *kind, const char *wanted, const char *fallback,
                   char *out, size_t cap) {
  if (strcmp(kind, "app") != 0) {
    return find_icon(wanted, fallback, out, cap);
  }

  wanted = plain_name(wanted) ? wanted : "";
  fallback = plain_name(fallback) ? fallback : "";
  char icon[512] = "";
  char lower[256];
  const char *files[] = {wanted, fallback};

  for (size_t i = 0; i < 2 && !icon[0]; i++) {
    if (*files[i]) {
      desktop_icon(files[i], icon, sizeof icon);
    }
  }

  snprintf(lower, sizeof lower, "%s", fallback);
  for (char *cur = lower; *cur; cur++) {
    *cur = (char)(*cur >= 'A' && *cur <= 'Z' ? *cur - 'A' + 'a' : *cur);
  }

  const char *names[] = {icon, wanted, fallback, lower};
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
  const LOOKUP *lookup_ctx = arg;
  char found[4096];

  if (!resolve(lookup_ctx->key, lookup_ctx->a, lookup_ctx->b, found,
               sizeof found)) {
    return 0;
  }

  ctui_wm_spawn_exec((const char *[]){"sh", "-c", CTUI_WM_ICONS_SCRIPT, "sh",
                                      found, lookup_ctx->ic->dir,
                                      lookup_ctx->ic->css, NULL});
  return 127;
}

static void start_next(CTUI_WM_ICONS *icons) {
  int next = -1;
  for (int i = 0; next < 0 && i < icons->count; i++) {
    if (!icons->icons[i].path) {
      next = i;
    }
  }

  if (icons->running >= 0 || next < 0) {
    return;
  }

  char *key = strdup(icons->icons[next].key);
  char *wanted = strchr(key, '\t');
  char *fallback = wanted ? strchr(wanted + 1, '\t') : NULL;

  if (!wanted || !fallback) {
    free(key);
    free(icons->icons[next].path);
    icons->icons[next].path = strdup("");
    start_next(icons);

    return;
  }

  *wanted++ = '\0';
  *fallback++ = '\0';
  LOOKUP lookup_ctx = {icons, key, wanted, fallback};
  CTUI_WM_SPAWN spawn = {.fn = lookup_child,
                         .arg = &lookup_ctx,
                         .out = CTUI_WM_SPAWN_PIPE,
                         .flags = CTUI_WM_SPAWN_TIED | CTUI_WM_SPAWN_NONBLOCK};
  CTUI_WM_PROC proc;
  int rc = ctui_wm_spawn(&spawn, &proc);

  free(key);
  if (rc != 0) {
    return;
  }

  icons->pid = proc.pid;
  icons->fd = proc.out;
  icons->running = next;
}

static const char *lookup(CTUI_WM_ICONS *icons, const char *kind,
                          const char *wanted, const char *base) {
  if (!wanted || !wanted[0]) {
    return NULL;
  }

  CTUI_BUF key = {0};
  ctui_buf_printf(&key, "%s\t%s\t%s", kind, wanted, base ? base : "");
  CTUI_WM_ICON *icon = find(icons, key.s);

  if (!icon) {
    icon = add(icons, key.s, NULL);
    start_next(icons); /* sets paths, never moves the array */
  }

  free(key.s);
  return icon->path && icon->path[0] ? icon->path : NULL;
}

const char *ctui_wm_icons_name(CTUI_WM_ICONS *icons, const char *name,
                               const char *theme_path) {
  return lookup(icons, "name", name, theme_path);
}

const char *ctui_wm_icons_app(CTUI_WM_ICONS *icons, const char *app,
                              const char *cls) {
  /* no desktop file name: the class alone */
  return app && app[0] ? lookup(icons, "app", app, cls)
                       : lookup(icons, "app", cls, "");
}

int ctui_wm_icons_idle(const CTUI_WM_ICONS *icons) {
  for (int i = 0; i < icons->count; i++) {
    if (!icons->icons[i].path) {
      return 0;
    }
  }

  return 1;
}

int ctui_wm_icons_prepare(CTUI_WM_ICONS *icons, struct pollfd *pfds, int cap) {
  if (icons->fd < 0 || cap < 1) {
    return 0;
  }

  pfds[0] = (struct pollfd){.fd = icons->fd, .events = POLLIN};
  return 1;
}

void ctui_wm_icons_dispatch(CTUI_WM_ICONS *icons, const struct pollfd *pfds,
                            int count) {
  if (count < 1 || icons->fd < 0 || pfds[0].fd != icons->fd ||
      !pfds[0].revents) {
    return;
  }

  char buf[4096];
  ssize_t got;

  while ((got = read(icons->fd, buf, sizeof buf)) > 0) {
    ctui_buf_add(&icons->out, buf, (size_t)got);
  }

  if (got < 0 && (errno == EAGAIN || errno == EINTR)) {
    return;
  }

  /* EOF: the answer is the first line */
  CTUI_WM_ICON *icon = &icons->icons[icons->running];
  ctui_buf_add(&icons->out, "", 0);
  char *line = icons->out.s;

  line[strcspn(line, "\n")] = '\0';
  free(icon->path);
  icon->path = strdup(line[0] == '/' ? line : "");
  ctui_logf(E_INF, "[CTUI_WM:ICONS] - %s -> %s @ tick %d\n", icon->key,
            icon->path[0] ? icon->path : "(none)", ctui_tick_advance());
  stop(icons, 0);
  start_next(icons);

  if (icons->changed) {
    icons->changed(icons, icons->userdata);
  }
}

static void be32(unsigned char *bytes, uint32_t value) {
  bytes[0] = (unsigned char)(value >> 24);
  bytes[1] = (unsigned char)(value >> 16);
  bytes[2] = (unsigned char)(value >> 8);
  bytes[3] = (unsigned char)value;
}

const char *ctui_wm_icons_pixmap(CTUI_WM_ICONS *icons,
                                 const unsigned char *rgba, int w, int h) {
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
  CTUI_WM_ICON *icon = find(icons, key);

  if (!icon) {
    char path[4096 + 32];
    snprintf(path, sizeof path, "%s/px-%016llx.png", icons->dir,
             (unsigned long long)hash);
    struct stat file_info;
    int ok = stat(path, &file_info) == 0 ||
             ctui_look_png_write(path, rgba, w, h) == 0;

    if (!ok) {
      ctui_logf(E_WRN, "[CTUI_WM:ICONS] - can't write %s\n", path);
    }

    icon = add(icons, key, ok ? path : "");
  }

  return icon->path[0] ? icon->path : NULL;
}

const char *ctui_wm_icons_png(CTUI_WM_ICONS *icons, const unsigned char *png,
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
  CTUI_WM_ICON *icon = find(icons, key);

  if (!icon) {
    char path[4096 + 32];
    snprintf(path, sizeof path, "%s/png-%016llx.png", icons->dir,
             (unsigned long long)hash);
    struct stat file_info;
    int ok = stat(path, &file_info) == 0;
    FILE *file = ok ? NULL : fopen(path, "wb");

    if (file) {
      ok = fwrite(png, 1, len, file) == len;
      ok = fclose(file) == 0 && ok;

      if (!ok) {
        unlink(path);
      }
    }

    if (!ok) {
      ctui_logf(E_WRN, "[CTUI_WM:ICONS] - can't write %s\n", path);
    }

    icon = add(icons, key, ok ? path : "");
  }

  return icon && icon->path && icon->path[0] ? icon->path : NULL;
}

/* --- the filter --- */

void ctui_wm_icons_set_filter(CTUI_WM_ICONS *icons,
                              const CTUI_WM_ICONS_FILTER *icons_filter) {
  filter_drop(&icons->filter);
  if (icons_filter && icons_filter->fn && icons_filter->size > 0) {
    icons->filter = *icons_filter;
  }

  else if (icons_filter && icons_filter->free_arg) {
    icons_filter->free_arg(icons_filter->arg); /* taken, not kept */
  }
}

/* a hand-made icon for name, into out */
static int override(const CTUI_WM_ICONS *icons, const char *name, char *out,
                    size_t cap) {
  if (!icons->filter.overrides[0] || !plain_name(name)) {
    return 0;
  }

  snprintf(out, cap, "%s/%s.png", icons->filter.overrides, name);
  return is_file(out);
}

/* the filtered PNG of path into out (made if it isn't on disk yet) */
static int filter_file(const CTUI_WM_ICONS *icons, const char *path, char *out,
                       size_t cap) {
  struct stat file_info;
  if (stat(path, &file_info) != 0) {
    return 0;
  }

  uint64_t h = 0xcbf29ce484222325u;
  for (const char *cur = path; *cur; cur++) {
    h = (h ^ (unsigned char)*cur) * 0x100000001b3u;
  }

  const uint64_t hashed[] = {(uint64_t)file_info.st_size,
                             (uint64_t)file_info.st_mtime, icons->filter.key};
  for (size_t i = 0; i < sizeof hashed / sizeof *hashed; i++) {
    for (int byte_at = 0; byte_at < 8; byte_at++) {
      h = (h ^ ((hashed[i] >> (8 * byte_at)) & 0xff)) * 0x100000001b3u;
    }
  }

  snprintf(out, cap, "%s/flt-%016llx.png", icons->dir, (unsigned long long)h);
  char big[4096 + 64];
  int big_size =
      ctui_wm_icons_big_path(out, icons->filter.size, big, sizeof big);

  if (is_file(out) && (!big_size || is_file(big))) {
    return 1;
  }

  unsigned char *src;
  int w;
  int hh;

  if (ctui_look_png_load(path, &src, &w, &hh) != 0) {
    ctui_logf(E_WRN, "[CTUI_WM:ICONS] - can't read %s to filter it\n", path);
    return 0;
  }

  /* the icon itself, then its bigger sibling (missing: the zones keep the
   * small one) */
  const struct {
    const char *file;
    int size;
  } want[] = {{out, icons->filter.size}, {big, big_size}};
  int ok = 1;

  for (int i = 0; i < 2; i++) {
    int size = want[i].size;
    if (!size || is_file(want[i].file)) {
      continue;
    }

    unsigned char *dst = malloc((size_t)size * (size_t)size * 4);
    icons->filter.fn(src, w, hh, dst, size, icons->filter.arg);
    int rc = ctui_look_png_write(want[i].file, dst, size, size);

    free(dst);
    if (rc != 0) {
      ctui_logf(E_WRN, "[CTUI_WM:ICONS] - can't write %s\n", want[i].file);
      ok = i ? ok : 0;
    }
  }

  free(src);
  return ok;
}

int ctui_wm_icons_big_path(const char *path, int size, char *out, size_t cap) {
  size_t text_len = strlen(path);
  int big = size * 3 / 2;

  if (text_len < 4 || strcmp(path + text_len - 4, ".png") != 0 || big <= size) {
    return 0;
  }

  int len = snprintf(out, cap, "%.*s@%d.png", (int)(text_len - 4), path, big);
  return len > 0 && (size_t)len < cap ? big : 0;
}

const char *ctui_wm_icons_filtered(CTUI_WM_ICONS *icons, const char *path,
                                   const char *name) {
  if (!path || !icons->filter.fn) {
    return path;
  }

  char key[4096 + 600];
  snprintf(key, sizeof key, "flt\t%s\t%016llx\t%s", path, icons->filter.key,
           name ? name : "");
  CTUI_WM_ICON *icon = find(icons, key);

  if (!icon) {
    char out[4096 + 64];
    int ok = (name && override(icons, name, out, sizeof out)) ||
             filter_file(icons, path, out, sizeof out);

    icon = add(icons, key, ok ? out : "");
  }

  return icon->path[0] ? icon->path : path;
}
