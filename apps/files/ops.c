/* ctui-files' operations (ops.h). The job's child speaks lines on a pipe:
 *   T <bytes> <items>        the totals (again when they grow)
 *   P <bytes> <items> <name> progress, working on name
 *   C <mixed> <name>         a conflict; it then reads one answer byte
 *   E <errno> <name>         something failed (the job goes on)
 *   A <name>                 the first name made in the destination
 *   D                        done; it exits
 * Names have their newlines replaced: they're only shown. */
#define _GNU_SOURCE

#include "ops.h"
#include "xtags.h"

#include "base/spawn.h"
#include "ctui.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <ftw.h>
#include <poll.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#define CHUNK (1 << 20) /* a file copies a MB at a time: progress, cancel */

/* --- names --- */

int ctui_wm_files_name_check(const char *name) {
  if (!name[0] || !strcmp(name, ".") || !strcmp(name, "..") ||
      strchr(name, '/')) {
    return EINVAL;
  }

  return strlen(name) > NAME_MAX ? ENAMETOOLONG : 0;
}

static int join(const char *dir, const char *name, char *out, size_t cap) {
  int written =
      snprintf(out, cap, "%s%s%s", dir,
               dir[0] && dir[strlen(dir) - 1] == '/' ? "" : "/", name);
  return written < 0 || (size_t)written >= cap ? -1 : 0;
}

int ctui_wm_files_mkdir(const char *dir, const char *name) {
  int bad = ctui_wm_files_name_check(name);
  char path[PATH_MAX];

  if (bad || join(dir, name, path, sizeof path) != 0) {
    return -(bad ? bad : ENAMETOOLONG);
  }

  return mkdir(path, 0777) == 0 ? 0 : -errno;
}

int ctui_wm_files_rename(const char *dir, const char *from, const char *to) {
  int bad = ctui_wm_files_name_check(to);
  char from_path[PATH_MAX];
  char to_path[PATH_MAX];

  if (bad || join(dir, from, from_path, sizeof from_path) != 0 ||
      join(dir, to, to_path, sizeof to_path) != 0) {
    return -(bad ? bad : ENAMETOOLONG);
  }

  if (renameat2(AT_FDCWD, from_path, AT_FDCWD, to_path, RENAME_NOREPLACE) ==
      0) {
    return 0;
  }

  if (errno != EINVAL && errno != ENOSYS) {
    return -errno;
  }

  /* a file system without RENAME_NOREPLACE: look first */
  struct stat file_info;
  if (lstat(to_path, &file_info) == 0) {
    return -EEXIST;
  }

  return rename(from_path, to_path) == 0 ? 0 : -errno;
}

static int exists(const char *dir, const char *name) {
  char path[PATH_MAX];
  struct stat file_info;
  return join(dir, name, path, sizeof path) != 0 ||
         lstat(path, &file_info) == 0;
}

/* name's `count`-th variant: "a (`count`).txt", or "a (copy).txt" / "a (copy
 * `count`).txt" */
static void numbered(const char *name, int is_dir, int copy, int count,
                     char *out, size_t cap) {
  /* the extension: from the last '.', not a leading one, files only */
  const char *dot = is_dir ? NULL : strrchr(name, '.');
  if (dot == name) {
    dot = NULL;
  }

  int stem = dot ? (int)(dot - name) : (int)strlen(name);
  const char *ext = dot ? dot : "";

  if (copy && count == 1) {
    snprintf(out, cap, "%.*s (copy)%s", stem, name, ext);
  }

  else if (copy) {
    snprintf(out, cap, "%.*s (copy %d)%s", stem, name, count, ext);
  }

  else {
    snprintf(out, cap, "%.*s (%d)%s", stem, name, count, ext);
  }
}

void ctui_wm_files_free_name(const char *dir, const char *name, int is_dir,
                             int copy, char *out, size_t cap) {
  for (int count = copy ? 1 : 2; count < 100000; count++) {
    numbered(name, is_dir, copy, count, out, cap);
    if (!exists(dir, out)) {
      return;
    }
  }
}

/* --- the clipboard --- */

void ctui_wm_files_uri(const char *path, char *out, size_t cap) {
  static const char hex[] = "0123456789ABCDEF";
  size_t written = (size_t)snprintf(out, cap, "file://");

  for (const unsigned char *bytes = (const unsigned char *)path;
       *bytes && written + 4 < cap; bytes++) {
    if ((*bytes >= 'a' && *bytes <= 'z') || (*bytes >= 'A' && *bytes <= 'Z') ||
        (*bytes >= '0' && *bytes <= '9') ||
        strchr("/-._~!$&'()*+,;=:@", *bytes)) {
      out[written++] = (char)*bytes;
    }

    else {
      out[written++] = '%';
      out[written++] = hex[*bytes >> 4];
      out[written++] = hex[*bytes & 15];
    }
  }

  out[written] = '\0';
}

/* each path through fmt ("%s\n", ...) after head, as one string */
static char *clip_join(const CTUI_WM_FILES_CLIP *clip, const char *head,
                       int uri, const char *sep, int last_sep) {
  size_t cap = strlen(head) + 1;
  size_t len = 0;

  for (int i = 0; i < clip->count; i++) {
    cap += strlen(clip->paths[i]) * 3 + 16;
  }

  char *out = malloc(cap);
  len = (size_t)snprintf(out, cap, "%s", head);

  for (int i = 0; i < clip->count; i++) {
    /* straight into out, sized for it: no path cut at a buffer's end */
    if (uri) {
      ctui_wm_files_uri(clip->paths[i], out + len, cap - len);
    }

    else {
      snprintf(out + len, cap - len, "%s", clip->paths[i]);
    }

    len += strlen(out + len);
    int more = i + 1 < clip->count || last_sep;

    len += (size_t)snprintf(out + len, cap - len, "%s", more ? sep : "");
  }

  return out;
}

char *ctui_wm_files_clip_gnome(const CTUI_WM_FILES_CLIP *clip) {
  return clip_join(clip, clip->op == CTUI_WM_FILES_CUT ? "cut\n" : "copy\n", 1,
                   "\n", 0);
}

char *ctui_wm_files_clip_uris(const CTUI_WM_FILES_CLIP *clip) {
  return clip_join(clip, "", 1, "\r\n", 1);
}

char *ctui_wm_files_clip_text(const CTUI_WM_FILES_CLIP *clip) {
  return clip_join(clip, "", 0, "\n", 0);
}

static int unhex(int ch) {
  return ch >= '0' && ch <= '9'   ? ch - '0'
         : ch >= 'a' && ch <= 'f' ? ch - 'a' + 10
         : ch >= 'A' && ch <= 'F' ? ch - 'A' + 10
                                  : -1;
}

int ctui_wm_files_clip_parse(CTUI_WM_FILES_CLIP *clip, const char *text,
                             int gnome) {
  ctui_wm_files_clip_free(clip);
  const char *str = text;

  if (gnome) {
    size_t len = strcspn(str, "\r\n");
    clip->op = len == 3 && !strncmp(str, "cut", 3) ? CTUI_WM_FILES_CUT
                                                   : CTUI_WM_FILES_COPY;
    str += len;
  }

  while (*str) {
    str += strspn(str, "\r\n");
    size_t text_len = strcspn(str, "\r\n");
    const char *line = str;

    str += text_len;
    if (text_len == 0 || line[0] == '#') {
      continue; /* a uri-list's comments */
    }

    /* file:///path or file://localhost/path; other hosts aren't ours */
    const char *cur = NULL;
    if (text_len > 7 && !strncmp(line, "file:///", 8)) {
      cur = line + 7;
    }

    else if (text_len > 16 && !strncmp(line, "file://localhost/", 17)) {
      cur = line + 16;
    }

    if (!cur) {
      continue;
    }

    char *path = malloc(text_len + 1);
    size_t off = 0;

    for (; cur < line + text_len; cur++) {
      int hi;
      int lo;

      if (*cur == '%' && cur + 2 < line + text_len &&
          (hi = unhex(cur[1])) >= 0 && (lo = unhex(cur[2])) >= 0) {
        path[off++] = (char)(hi << 4 | lo);
        cur += 2;
      }

      else {
        path[off++] = *cur;
      }
    }

    path[off] = '\0';
    if (!off || memchr(path, '\0', off)) {
      /* "%00" */
      free(path);
      continue;
    }

    clip->paths =
        realloc(clip->paths, sizeof *clip->paths * (size_t)(clip->count + 1));
    clip->paths[clip->count++] = path;
  }

  return clip->count > 0 ? 0 : -1;
}

void ctui_wm_files_clip_free(CTUI_WM_FILES_CLIP *clip) {
  for (int i = 0; i < clip->count; i++) {
    free(clip->paths[i]);
  }

  free(clip->paths);
  clip->paths = NULL;
  clip->count = 0;
}

/* --- the trash --- */

static int mkdirs(const char *path, mode_t mode) {
  char buf[PATH_MAX];
  snprintf(buf, sizeof buf, "%s", path);

  for (char *cur = buf + 1; *cur; cur++) {
    if (*cur == '/') {
      *cur = '\0';
      if (mkdir(buf, mode) != 0 && errno != EEXIST) {
        return -errno;
      }

      *cur = '/';
    }
  }

  return mkdir(buf, mode) == 0 || errno == EEXIST ? 0 : -errno;
}

/* a trash directory's files/ and info/ */
static int trash_ready(const char *trash) {
  char path[PATH_MAX];
  int rc = mkdirs(trash, 0700);

  if (rc == 0 && join(trash, "files", path, sizeof path) == 0) {
    rc = mkdir(path, 0700) == 0 || errno == EEXIST ? 0 : -errno;
  }

  if (rc == 0 && join(trash, "info", path, sizeof path) == 0) {
    rc = mkdir(path, 0700) == 0 || errno == EEXIST ? 0 : -errno;
  }

  return rc;
}

int ctui_wm_files_trash_dir(const char *path, const char *home_trash, char *out,
                            size_t cap, char *top, size_t topcap) {
  struct stat file_info;
  struct stat info;

  if (lstat(path, &file_info) != 0) {
    return -errno;
  }

  /* the home trash, or where it would be made */
  char probe[PATH_MAX];
  snprintf(probe, sizeof probe, "%s", home_trash);

  while (stat(probe, &info) != 0) {
    char *slash = strrchr(probe, '/');
    if (!slash || slash == probe) {
      snprintf(probe, sizeof probe, "/");
      stat(probe, &info);
      break;
    }

    *slash = '\0';
  }

  if (info.st_dev == file_info.st_dev) {
    snprintf(out, cap, "%s", home_trash);
    int rc = trash_ready(out);
    return rc ? rc : 0;
  }

  /* the top of path's file system: up while the device stays */
  char dir[PATH_MAX];
  char cur[PATH_MAX];

  snprintf(cur, sizeof cur, "%s", path);
  snprintf(dir, sizeof dir, "%s", path);

  while (strcmp(cur, "/") != 0) {
    char *slash = strrchr(cur, '/');
    if (!slash) {
      return -EXDEV;
    }

    slash[slash == cur ? 1 : 0] = '\0';
    struct stat dir_stat;

    if (stat(cur, &dir_stat) != 0 || dir_stat.st_dev != file_info.st_dev) {
      break;
    }

    snprintf(dir, sizeof dir, "%s", cur);
  }

  snprintf(top, topcap, "%s", dir);
  unsigned uid = (unsigned)getuid();
  /* an admin-made, sticky, shared .Trash: its UID directory */
  char shared[PATH_MAX];
  struct stat trash_stat;

  if (join(dir, ".Trash", shared, sizeof shared) == 0 &&
      lstat(shared, &trash_stat) == 0 && S_ISDIR(trash_stat.st_mode) &&
      (trash_stat.st_mode & S_ISVTX)) {
    snprintf(out, cap, "%s/%u", shared, uid);
    if (trash_ready(out) == 0) {
      return 1;
    }
  }

  char own[64];
  snprintf(own, sizeof own, ".Trash-%u", uid);

  if (join(dir, own, out, cap) != 0) {
    return -ENAMETOOLONG;
  }

  if (mkdir(out, 0700) != 0 && errno != EEXIST) {
    return -errno;
  }

  if (lstat(out, &trash_stat) != 0 || !S_ISDIR(trash_stat.st_mode) ||
      trash_stat.st_uid != uid) {
    return -EACCES; /* someone else's, or a link: not trusted */
  }

  int rc = trash_ready(out);
  return rc ? rc : 1;
}

int ctui_wm_files_trash(const char *path, const char *home_trash, time_t now) {
  char trash[PATH_MAX];
  char top[PATH_MAX] = "";
  int where = ctui_wm_files_trash_dir(path, home_trash, trash, sizeof trash,
                                      top, sizeof top);

  if (where < 0) {
    return where;
  }

  const char *base = strrchr(path, '/');
  base = base ? base + 1 : path;
  struct stat file_info;

  if (lstat(path, &file_info) != 0) {
    return -errno;
  }

  /* Path: absolute in the home trash, relative to the top elsewhere */
  const char *rel = path;
  size_t len = strlen(top);

  if (where == 1 && len && !strncmp(path, top, len) && path[len] == '/') {
    rel = path + len + (len == 1 ? 0 : 1);
  }

  char uri[PATH_MAX * 3 + 16];
  ctui_wm_files_uri(rel, uri, sizeof uri);
  char when[32];
  struct tm tm;
  localtime_r(&now, &tm);
  strftime(when, sizeof when, "%Y-%m-%dT%H:%M:%S", &tm);

  char files[PATH_MAX];
  char info[PATH_MAX];

  join(trash, "files", files, sizeof files);
  join(trash, "info", info, sizeof info);
  char name[NAME_MAX + 1];

  for (int count = 1; count < 100000; count++) {
    if (count == 1) {
      snprintf(name, sizeof name, "%s", base);
    }

    else {
      numbered(base, S_ISDIR(file_info.st_mode), 0, count, name, sizeof name);
    }

    char ipath[PATH_MAX + 16];
    char fpath[PATH_MAX];

    if (snprintf(ipath, sizeof ipath, "%s/%s.trashinfo", info, name) >=
            (int)sizeof ipath ||
        join(files, name, fpath, sizeof fpath) != 0) {
      return -ENAMETOOLONG;
    }

    /* the info file claims the name (O_EXCL), then the file moves in */
    int fd = open(ipath, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
    if (fd < 0 && errno == EEXIST) {
      continue;
    }

    if (fd < 0) {
      return -errno;
    }

    struct stat files_stat;
    if (lstat(fpath, &files_stat) == 0) {
      /* a stray in files/ without its info */
      close(fd);
      unlink(ipath);
      continue;
    }

    FILE *file = fdopen(fd, "w");
    if (!file) {
      int saved_errno = errno;
      close(fd);
      unlink(ipath);

      return -saved_errno;
    }

    fprintf(file, "[Trash Info]\nPath=%s\nDeletionDate=%s\n", uri + 7, when);
    int werr = fclose(file) != 0;

    if (werr || rename(path, fpath) != 0) {
      int err_no = werr ? EIO : errno;
      unlink(ipath);
      return -err_no;
    }

    return 0;
  }

  return -EEXIST;
}

int ctui_wm_files_view_trash(const char *path, const char *home_trash,
                             unsigned uid, char *trash, size_t cap) {
  size_t len = strlen(path);
  if (len < 7 || strcmp(path + len - 6, "/files") != 0 || len - 6 >= PATH_MAX) {
    return 0;
  }

  char dir[PATH_MAX];
  char want[32];
  snprintf(dir, sizeof dir, "%.*s", (int)(len - 6), path);
  const char *base = strrchr(dir, '/') + 1;
  int ok = home_trash && *home_trash && strcmp(dir, home_trash) == 0;

  snprintf(want, sizeof want, ".Trash-%u", uid);
  ok = ok || strcmp(base, want) == 0;
  snprintf(want, sizeof want, "%u", uid);

  if (!ok && strcmp(base, want) == 0 && base - dir >= 8) {
    /* <top>/.Trash/UID */
    ok = strncmp(base - 8, "/.Trash/", 8) == 0;
  }

  if (ok) {
    snprintf(trash, cap, "%s", dir);
  }

  return ok;
}

int ctui_wm_files_trash_info(const char *trash, const char *name, char *path,
                             size_t cap, time_t *deleted) {
  char ipath[PATH_MAX + 32];
  snprintf(ipath, sizeof ipath, "%s/info/%s.trashinfo", trash, name);
  FILE *file = fopen(ipath, "r");

  if (!file) {
    return -1;
  }

  char line[PATH_MAX * 3 + 32];
  char raw[PATH_MAX * 3 + 32] = "";

  *deleted = 0;
  while (fgets(line, sizeof line, file)) {
    line[strcspn(line, "\n")] = '\0';
    if (!strncmp(line, "Path=", 5)) {
      snprintf(raw, sizeof raw, "%s", line + 5);
    }

    else if (!strncmp(line, "DeletionDate=", 13)) {
      struct tm tm = {0};
      if (strptime(line + 13, "%Y-%m-%dT%H:%M:%S", &tm)) {
        tm.tm_isdst = -1;
        *deleted = mktime(&tm);
      }
    }
  }

  fclose(file);
  if (!raw[0]) {
    return -1;
  }

  /* %XX-decoded; a relative one is below the trash's top directory (the
   * folder holding .Trash-UID, or .Trash/UID's parent's parent) */
  char dec[PATH_MAX];
  size_t off = 0;

  for (size_t i = 0; raw[i] && off + 1 < sizeof dec; i++) {
    int hi;
    int lo;

    if (raw[i] == '%' && raw[i + 1] && raw[i + 2] &&
        (hi = unhex(raw[i + 1])) >= 0 && (lo = unhex(raw[i + 2])) >= 0) {
      dec[off++] = (char)(hi << 4 | lo);
      i += 2;
    }

    else {
      dec[off++] = raw[i];
    }
  }

  dec[off] = '\0';
  if (dec[0] == '/') {
    snprintf(path, cap, "%s", dec);
    return 0;
  }

  char top[PATH_MAX];
  snprintf(top, sizeof top, "%s", trash);
  char *slash = strrchr(top, '/');

  if (slash && !strncmp(slash + 1, ".Trash-", 7)) {
    *slash = '\0';
  }

  else if (slash) {
    /* .Trash/UID */
    *slash = '\0';
    slash = strrchr(top, '/');

    if (slash) {
      *slash = '\0';
    }
  }

  int written = snprintf(path, cap, "%s/%s", top[0] ? top : "", dec);
  return written < 0 || (size_t)written >= cap ? -1 : 0;
}

int ctui_wm_files_restore(const char *trash, const char *name, char *out,
                          size_t cap) {
  char orig[PATH_MAX];
  char from[PATH_MAX + 16];
  char ipath[PATH_MAX + 32];
  time_t when;

  if (ctui_wm_files_trash_info(trash, name, orig, sizeof orig, &when) != 0) {
    return -ENOENT;
  }

  snprintf(from, sizeof from, "%s/files/%s", trash, name);
  snprintf(ipath, sizeof ipath, "%s/info/%s.trashinfo", trash, name);
  struct stat file_info;

  if (lstat(from, &file_info) != 0) {
    return -errno;
  }

  char dir[PATH_MAX];
  char base[NAME_MAX + 1];
  const char *slash = strrchr(orig, '/');

  snprintf(dir, sizeof dir, "%.*s", (int)(slash == orig ? 1 : slash - orig),
           orig);
  snprintf(base, sizeof base, "%s", slash + 1);
  int rc = mkdirs(dir, 0777);

  if (rc) {
    return rc;
  }

  char to[PATH_MAX + NAME_MAX + 2];
  snprintf(to, sizeof to, "%s", orig);
  struct stat taken;

  if (lstat(to, &taken) == 0) {
    char free_name[NAME_MAX + 1];
    ctui_wm_files_free_name(dir, base, S_ISDIR(file_info.st_mode), 0, free_name,
                            sizeof free_name);
    join(dir, free_name, to, sizeof to);
  }

  if (renameat2(AT_FDCWD, from, AT_FDCWD, to, RENAME_NOREPLACE) != 0 &&
      (errno != EINVAL || rename(from, to) != 0)) {
    return -errno;
  }

  unlink(ipath);
  snprintf(out, cap, "%s", to);
  return 0;
}

int ctui_wm_files_trash_tidy(const char *trash) {
  char info[PATH_MAX + 8];
  snprintf(info, sizeof info, "%s/info", trash);
  DIR *folder = opendir(info);

  if (!folder) {
    return 0;
  }

  int gone = 0;
  struct dirent *dir_entry;

  while ((dir_entry = readdir(folder))) {
    size_t len = strlen(dir_entry->d_name);
    if (len <= 10 || strcmp(dir_entry->d_name + len - 10, ".trashinfo")) {
      continue;
    }

    char entry[PATH_MAX * 2];
    snprintf(entry, sizeof entry, "%s/files/%.*s", trash, (int)(len - 10),
             dir_entry->d_name);
    struct stat file_info;

    if (lstat(entry, &file_info) != 0 && errno == ENOENT) {
      char ipath[PATH_MAX * 2];
      snprintf(ipath, sizeof ipath, "%s/%s", info, dir_entry->d_name);
      gone += unlink(ipath) == 0;
    }
  }

  closedir(folder);
  return gone;
}

/* --- the job: the child's side --- */

/* the job's run, in the child it forked: nftw() hands its callbacks no
 * userdata, and a signal handler sets cancel -- so this is the child
 * process's own, one of it */
static volatile sig_atomic_t g_cancel;
static struct {
  int out, in; /* the pipes to and from the app */
  CTUI_WM_FILES_JOB *job;
  int sticky; /* an "all" answer given */
  long long bytes;
  int items;
  /* the totals of a tree being scanned: file bytes and entries */
  long long scan_bytes;
  int scan_items;
} g_run = {.out = -1, .in = -1};

static void on_term(int sig) {
  (void)sig;
  g_cancel = 1;
}

static void say(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static void say(const char *fmt, ...) {
  char buf[1024];
  va_list ap;
  va_start(ap, fmt);
  int written = vsnprintf(buf, sizeof buf, fmt, ap);

  va_end(ap);
  if (written <= 0) {
    return;
  }

  if ((size_t)written >= sizeof buf) {
    written = sizeof buf - 1;
    buf[written - 1] = '\n';
  }

  /* newlines inside names would split the line */
  for (int i = 0; i < written - 1; i++) {
    if (buf[i] == '\n' || buf[i] == '\r') {
      buf[i] = '?';
    }
  }

  for (int off = 0; off < written;) {
    ssize_t w = write(g_run.out, buf + off, (size_t)(written - off));
    if (w < 0 && errno == EINTR) {
      continue;
    }

    if (w <= 0) {
      g_cancel = 1; /* the app is gone: stop, cleaning up */
      return;
    }

    off += (int)w;
  }
}

static const char *base_of(const char *path) {
  const char *text = strrchr(path, '/');
  return text && text[1] ? text + 1 : path;
}

static void progress(const char *name) {
  say("P %lld %d %s\n", g_run.bytes, g_run.items, name);
}

static void fail(int err, const char *path) { say("E %d %s\n", err, path); }

/* the totals of a tree: file bytes and entries */
static int scan_one(const char *cur, const struct stat *file_info, int flag,
                    struct FTW *ftw) {
  (void)cur;
  (void)flag;
  (void)ftw;
  g_run.scan_items++;

  if (S_ISREG(file_info->st_mode)) {
    g_run.scan_bytes += file_info->st_size;
  }

  return g_cancel ? 1 : 0;
}

static int remove_one(const char *path, const struct stat *file_info, int flag,
                      struct FTW *ftw) {
  (void)file_info;
  (void)ftw;

  if (g_cancel) {
    return 1;
  }

  if ((flag == FTW_DP ? rmdir(path) : unlink(path)) != 0) {
    fail(errno, path);
  }

  g_run.items++;
  if (ftw->level == 0 || g_run.items % 64 == 0) {
    progress(base_of(path));
  }

  return 0;
}

static int remove_tree(const char *path) {
  return nftw(path, remove_one, 32, FTW_DEPTH | FTW_PHYS);
}

/* one answer for a conflict over dst's name */
static int ask(const char *name, int mixed) {
  if (g_run.sticky == CTUI_WM_FILES_SKIP_ALL) {
    return CTUI_WM_FILES_SKIP;
  }

  if (g_run.sticky == CTUI_WM_FILES_REPLACE_ALL && !mixed) {
    return CTUI_WM_FILES_REPLACE;
  }

  say("C %d %s\n", mixed, name);
  char answer = CTUI_WM_FILES_CANCEL;

  while (read(g_run.in, &answer, 1) < 0 && errno == EINTR && !g_cancel) {
  }

  if (answer == CTUI_WM_FILES_SKIP_ALL || answer == CTUI_WM_FILES_REPLACE_ALL) {
    g_run.sticky = answer;
    answer = answer == CTUI_WM_FILES_SKIP_ALL ? CTUI_WM_FILES_SKIP
                                              : CTUI_WM_FILES_REPLACE;
  }

  if (answer == CTUI_WM_FILES_REPLACE && mixed) {
    answer = CTUI_WM_FILES_KEEP;
  }

  if (answer == CTUI_WM_FILES_CANCEL) {
    g_cancel = 1;
  }

  return answer;
}

/* a regular file's bytes into a temp file next to dst, renamed onto dst
 * (over it only with replace) */
static int copy_file(const char *src, const struct stat *file_info,
                     const char *dst, int replace) {
  int in = open(src, O_RDONLY | O_CLOEXEC);
  if (in < 0) {
    return -errno;
  }

  char tmp[PATH_MAX + 32];
  const char *slash = strrchr(dst, '/');
  snprintf(tmp, sizeof tmp, "%.*s/.%s.ctui-part-%d", (int)(slash - dst), dst,
           slash + 1, (int)getpid());
  int out = open(tmp, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);

  if (out < 0) {
    int saved_errno = errno;
    close(in);
    return -saved_errno;
  }

  int err = 0;
  int plain = 0;

  for (;;) {
    if (g_cancel) {
      err = ECANCELED;
      break;
    }

    ssize_t got;
    if (!plain) {
      got = copy_file_range(in, NULL, out, NULL, CHUNK, 0);
      if (got < 0 && (errno == EXDEV || errno == EINVAL || errno == ENOSYS ||
                      errno == EOPNOTSUPP)) {
        plain = 1;
        continue;
      }
    }

    else {
      char buf[1 << 16];
      got = read(in, buf, sizeof buf);

      for (ssize_t off = 0; got > 0 && off < got;) {
        ssize_t w = write(out, buf + off, (size_t)(got - off));
        if (w < 0 && errno == EINTR) {
          continue;
        }

        if (w <= 0) {
          got = -1;
          break;
        }

        off += w;
      }
    }

    if (got < 0 && errno == EINTR) {
      continue;
    }

    if (got < 0) {
      err = errno;
      break;
    }

    if (got == 0) {
      break;
    }

    long long before = g_run.bytes;
    g_run.bytes += got;

    if (g_run.bytes / CHUNK != before / CHUNK) {
      progress(base_of(src));
    }
  }

  if (!err) {
    /* its tags, rating, comment (and any other user.* attribute) along */
    ctui_wm_files_xattrs_copy_fd(in, out);
  }

  close(in);
  if (!err) {
    fchmod(out, file_info->st_mode & 07777);
    struct timespec times[2] = {file_info->st_atim, file_info->st_mtim};

    futimens(out, times);
  }

  if (close(out) != 0 && !err) {
    err = errno;
  }

  if (!err) {
    int rc = replace
                 ? rename(tmp, dst)
                 : renameat2(AT_FDCWD, tmp, AT_FDCWD, dst, RENAME_NOREPLACE);
    if (rc != 0 && !replace && (errno == EINVAL || errno == ENOSYS)) {
      rc = rename(tmp, dst);
    }

    err = rc != 0 ? errno : 0;
  }

  if (err) {
    unlink(tmp);
  }

  return -err;
}

static int put(const char *src, const char *dstdir, const char *name, int move,
               int top);

/* src's entries into the existing directory dst */
static int put_children(const char *src, const char *dst, int move) {
  DIR *folder = opendir(src);
  if (!folder) {
    fail(errno, src);
    return -1;
  }

  int bad = 0;
  struct dirent *entry;
  /* the names first: moving entries while reading the directory skips */
  char **names = NULL;
  int count = 0;

  while ((entry = readdir(folder))) {
    if (!strcmp(entry->d_name, ".") || !strcmp(entry->d_name, "..")) {
      continue;
    }

    names = realloc(names, sizeof *names * (size_t)(count + 1));
    names[count++] = strdup(entry->d_name);
  }

  closedir(folder);
  for (int i = 0; i < count; i++) {
    char child[PATH_MAX];
    if (!g_cancel && join(src, names[i], child, sizeof child) == 0 &&
        put(child, dst, names[i], move, 0) != 0) {
      bad = 1;
    }

    free(names[i]);
  }

  free(names);
  return bad || g_cancel ? -1 : 0;
}

/* src (`file_info`: its lstat) made as dst: a copy, a folder with its entries.
 * Over dst only with replace. 0, or -1 (reported) */
static int make(const char *src, const struct stat *file_info, const char *dst,
                int replace) {
  int rc = 0;
  if (S_ISDIR(file_info->st_mode)) {
    if (mkdir(dst, 0700) != 0) {
      fail(errno, dst);
      return -1;
    }

    g_run.items++;
    rc = put_children(src, dst, 0);
    ctui_wm_files_xattrs_copy_path(src, dst);
    chmod(dst, file_info->st_mode & 07777);
    struct timespec times[2] = {file_info->st_atim, file_info->st_mtim};

    utimensat(AT_FDCWD, dst, times, AT_SYMLINK_NOFOLLOW);
    return rc;
  }

  if (S_ISREG(file_info->st_mode)) {
    rc = copy_file(src, file_info, dst, replace);
  }

  else if (S_ISLNK(file_info->st_mode)) {
    char target[PATH_MAX];
    ssize_t got = readlink(src, target, sizeof target - 1);

    if (got < 0) {
      rc = -errno;
    }

    else {
      target[got] = '\0';
      if (replace) {
        unlink(dst);
      }

      rc = symlink(target, dst) == 0 ? 0 : -errno;
    }
  }

  else if (S_ISFIFO(file_info->st_mode)) {
    if (replace) {
      unlink(dst);
    }

    rc = mkfifo(dst, file_info->st_mode & 07777) == 0 ? 0 : -errno;
  }

  else {
    rc = -EOPNOTSUPP; /* devices, sockets */
  }

  if (rc != 0) {
    if (rc != -ECANCELED) {
      fail(-rc, src);
    }

    return -1;
  }

  g_run.items++;
  progress(base_of(dst));
  return 0;
}

/* src as dstdir/name: copied, or moved (renamed, else copied and
 * removed). Conflicts asked. 0, or -1 (reported) */
static int put(const char *src, const char *dstdir, const char *name, int move,
               int top) {
  if (g_cancel) {
    return -1;
  }

  struct stat file_info;
  struct stat info;

  if (lstat(src, &file_info) != 0) {
    fail(errno, src);
    return -1;
  }

  char dst[PATH_MAX];
  char free_name[NAME_MAX + 1];

  if (join(dstdir, name, dst, sizeof dst) != 0) {
    fail(ENAMETOOLONG, src);
    return -1;
  }

  size_t len = strlen(src);
  if (S_ISDIR(file_info.st_mode) && !strncmp(dst, src, len) &&
      dst[len] == '/') {
    fail(EINVAL, src); /* a folder into itself */
    return -1;
  }

  int replace = 0;
  if (lstat(dst, &info) == 0) {
    if (info.st_dev == file_info.st_dev && info.st_ino == file_info.st_ino) {
      if (move) {
        g_run.items++;
        return 0; /* already there */
      }

      ctui_wm_files_free_name(dstdir, name, S_ISDIR(file_info.st_mode), 1,
                              free_name, sizeof free_name);
      return put(src, dstdir, free_name, 0, top);
    }

    if (S_ISDIR(file_info.st_mode) && S_ISDIR(info.st_mode)) {
      /* folder onto folder: merged, conflicts asked inside */
      if (top) {
        say("A %s\n", name);
      }

      int rc = put_children(src, dst, move);
      if (rc == 0 && move && rmdir(src) != 0) {
        fail(errno, src);
        rc = -1;
      }

      g_run.items++;
      return rc;
    }

    int mixed = S_ISDIR(file_info.st_mode) != S_ISDIR(info.st_mode);
    switch (ask(name, mixed)) {
    case CTUI_WM_FILES_REPLACE:
      replace = 1;
      break;
    case CTUI_WM_FILES_KEEP:
      ctui_wm_files_free_name(dstdir, name, S_ISDIR(file_info.st_mode), 0,
                              free_name, sizeof free_name);
      return put(src, dstdir, free_name, move, top);
    case CTUI_WM_FILES_SKIP:
      g_run.items++;
      if (S_ISREG(file_info.st_mode)) {
        g_run.bytes += file_info.st_size;
      }

      progress(name);
      return 0;
    default:
      return -1; /* cancelled */
    }
  }

  if (top) {
    say("A %s\n", name);
  }

  if (move) {
    if (replace
            ? rename(src, dst) == 0
            : renameat2(AT_FDCWD, src, AT_FDCWD, dst, RENAME_NOREPLACE) == 0) {
      g_run.items++;
      progress(name);
      return 0;
    }

    if (errno != EXDEV) {
      fail(errno, src);
      return -1;
    }

    /* another file system: copy, then remove what was copied */
    g_run.scan_bytes = 0;
    g_run.scan_items = 0;
    nftw(src, scan_one, 32, FTW_PHYS);
    g_run.job->bytes_total += g_run.scan_bytes;
    say("T %lld %d\n", g_run.job->bytes_total, g_run.job->items_total);

    if (make(src, &file_info, dst, replace) != 0) {
      return -1;
    }

    int items = g_run.items;
    int rc = remove_tree(src) == 0 ? 0 : -1;

    g_run.items = items;
    return rc;
  }

  return make(src, &file_info, dst, replace);
}

static void job_run(CTUI_WM_FILES_JOB *j) {
  g_run.job = j;
  if (j->kind == CTUI_WM_FILES_JOB_COPY ||
      j->kind == CTUI_WM_FILES_JOB_DELETE) {
    for (int i = 0; i < j->count && !g_cancel; i++) {
      nftw(j->srcs[i], scan_one, 32, FTW_PHYS);
    }

    j->bytes_total = j->kind == CTUI_WM_FILES_JOB_COPY ? g_run.scan_bytes : 0;
    j->items_total = g_run.scan_items;
  }

  else {
    j->items_total = j->count;
  }

  say("T %lld %d\n", j->bytes_total, j->items_total);
  time_t now = time(NULL);

  for (int i = 0; i < j->count && !g_cancel; i++) {
    const char *src = j->srcs[i];
    switch (j->kind) {
    case CTUI_WM_FILES_JOB_COPY:
    case CTUI_WM_FILES_JOB_MOVE:
      put(src, j->dest, base_of(src), j->kind == CTUI_WM_FILES_JOB_MOVE, 1);
      break;
    case CTUI_WM_FILES_JOB_TRASH: {
      int rc = ctui_wm_files_trash(src, j->home_trash, now);
      if (rc != 0) {
        fail(-rc, src);
      }

      g_run.items++;
      progress(base_of(src));
      break;
    }

    case CTUI_WM_FILES_JOB_DELETE:
      remove_tree(src);
      break;
    default:
      break;
    }
  }

  say("D\n");
}

/* --- the job: the app's side --- */

/* the child: its reports on stdout, our answers on stdin */
static int job_child(void *arg) {
  signal(SIGINT, SIG_IGN);
  signal(SIGPIPE, SIG_IGN);
  struct sigaction action = {.sa_handler = on_term};

  sigaction(SIGTERM, &action, NULL);
  g_run.out = 1;
  g_run.in = 0;
  job_run(arg);

  return 0;
}

int ctui_wm_files_job_start(CTUI_WM_FILES_JOB *j) {
  CTUI_WM_SPAWN spawn = {.fn = job_child,
                         .arg = j,
                         .in = CTUI_WM_SPAWN_PIPE,
                         .out = CTUI_WM_SPAWN_PIPE,
                         .flags = CTUI_WM_SPAWN_NONBLOCK};
  CTUI_WM_PROC proc;

  if (ctui_wm_spawn(&spawn, &proc) != 0) {
    return -1;
  }

  j->pid = proc.pid;
  j->from_child = proc.out;
  j->to_child = proc.in;
  j->line_len = 0;
  ctui_logf(E_INF, "[CTUI_WM:FILES] - job %d: %d item%s, pid %d\n", j->kind,
            j->count, j->count == 1 ? "" : "s", (int)proc.pid);

  return 0;
}

static void job_line(CTUI_WM_FILES_JOB *j, char *line, int *what) {
  char *rest = line + (line[0] && line[1] ? 2 : 1);
  int count = 0;

  switch (line[0]) {
  case 'T':
    sscanf(rest, "%lld %d", &j->bytes_total, &j->items_total);
    break;
  case 'P':
    if (sscanf(rest, "%lld %d %n", &j->bytes_done, &j->items_done, &count) >=
        2) {
      snprintf(j->current, sizeof j->current, "%s", rest + count);
    }

    if (*what < CTUI_WM_FILES_JOB_PROGRESS) {
      *what = CTUI_WM_FILES_JOB_PROGRESS;
    }

    break;
  case 'C':
    if (sscanf(rest, "%d %n", &j->conflict_mixed, &count) >= 1) {
      snprintf(j->conflict_name, sizeof j->conflict_name, "%s", rest + count);
      j->conflict = 1;
      *what = CTUI_WM_FILES_JOB_CONFLICT;
    }

    break;
  case 'E': {
    int err = 0;
    if (sscanf(rest, "%d %n", &err, &count) >= 1) {
      if (!j->errors++) {
        snprintf(j->error, sizeof j->error, "%s: %s", base_of(rest + count),
                 strerror(err));
      }

      ctui_logf(E_WRN, "[CTUI_WM:FILES] - %s: %s\n", rest + count,
                strerror(err));
    }

    break;
  }

  case 'A':
    if (!j->first[0]) {
      snprintf(j->first, sizeof j->first, "%s", rest);
    }

    break;
  case 'D':
    j->done = 1;
    break;
  default:
    break;
  }
}

int ctui_wm_files_job_read(CTUI_WM_FILES_JOB *j) {
  int what = CTUI_WM_FILES_JOB_NOTHING;
  if (j->from_child < 0) {
    return what;
  }

  for (;;) {
    ssize_t got = read(j->from_child, j->line + j->line_len,
                       sizeof j->line - 1 - j->line_len);
    if (got < 0 && errno == EINTR) {
      continue;
    }

    if (got < 0 && errno == EAGAIN) {
      break;
    }

    if (got <= 0) {
      j->done = 1; /* EOF: gone, done or not */
      break;
    }

    j->line_len += (size_t)got;
    j->line[j->line_len] = '\0';
    char *newline;

    while ((newline = memchr(j->line, '\n', j->line_len))) {
      *newline = '\0';
      job_line(j, j->line, &what);
      size_t used = (size_t)(newline + 1 - j->line);

      memmove(j->line, newline + 1, j->line_len - used);
      j->line_len -= used;
    }

    if (j->line_len == sizeof j->line - 1) {
      j->line_len = 0; /* a line that long: not ours */
    }
  }

  if (j->done) {
    close(j->from_child);
    j->from_child = -1;

    if (j->pid > 0) {
      while (waitpid(j->pid, NULL, 0) < 0 && errno == EINTR) {
      }

      j->pid = 0;
    }

    j->conflict = 0;
    what = CTUI_WM_FILES_JOB_DONE;
    ctui_logf(E_INF,
              "[CTUI_WM:FILES] - job %d done: %d/%d items, %d "
              "error%s%s\n",
              j->kind, j->items_done, j->items_total, j->errors,
              j->errors == 1 ? "" : "s", j->cancelled ? ", cancelled" : "");
  }

  return what;
}

void ctui_wm_files_job_answer(CTUI_WM_FILES_JOB *j, int answer) {
  char answer_byte = (char)answer;
  j->conflict = 0;

  if (answer == CTUI_WM_FILES_CANCEL) {
    j->cancelled = 1;
  }

  if (j->to_child >= 0) {
    (void)!write(j->to_child, &answer_byte, 1);
  }
}

void ctui_wm_files_job_cancel(CTUI_WM_FILES_JOB *j) {
  j->cancelled = 1;
  if (j->conflict) {
    ctui_wm_files_job_answer(j, CTUI_WM_FILES_CANCEL);
  }

  if (j->pid > 0) {
    kill(j->pid, SIGTERM);
  }
}

void ctui_wm_files_job_free(CTUI_WM_FILES_JOB *j) {
  if (j->pid > 0) {
    kill(j->pid, SIGTERM);
  }

  if (j->to_child >= 0) {
    close(j->to_child);
  }

  if (j->from_child >= 0) {
    close(j->from_child);
  }

  if (j->pid > 0) {
    while (waitpid(j->pid, NULL, 0) < 0 && errno == EINTR) {
    }
  }

  for (int i = 0; i < j->count; i++) {
    free(j->srcs[i]);
  }

  free(j->srcs);
  *j = (CTUI_WM_FILES_JOB){.from_child = -1, .to_child = -1};
}

int ctui_wm_files_job_permille(const CTUI_WM_FILES_JOB *j) {
  long long done = j->bytes_total > 0 ? j->bytes_done : j->items_done;
  long long total = j->bytes_total > 0 ? j->bytes_total : j->items_total;

  if (total <= 0) {
    return 0;
  }

  return done >= total ? 1000 : (int)(done * 1000 / total);
}
