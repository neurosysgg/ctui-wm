/* An archive from outside (plugins/archive over libarchive: zip, tar and
 * its compressions, 7z, iso, cpio, rar, ...): listed, each entry's path
 * tidied, then every member taken out into a scratch folder -- nothing
 * may land beside it (a "../" or absolute path, a link pointing out). */
#include "fuzz.h"

#include "arcread.h"
#include "ctui.h"

#include <dirent.h>
#include <fcntl.h>
#include <ftw.h>
#include <sys/stat.h>
#include <unistd.h>

static int rm_one(const char *path, const struct stat *st, int flag,
                  struct FTW *ftw) {
  (void)st, (void)flag, (void)ftw;
  remove(path);
  return 0;
}

/* folders opened up first: a member's mode 000 would keep rm_one out */
static int open_up(const char *path, const struct stat *st, int flag,
                   struct FTW *ftw) {
  (void)ftw;
  if (flag == FTW_D || flag == FTW_DNR) {
    chmod(path, (st->st_mode & 07777) | 0700);
  }
  return 0;
}

/* entries of dir, 0 when empty or missing */
static int entries(const char *dir) {
  DIR *d = opendir(dir);
  int n = 0;
  if (d) {
    struct dirent *e;
    while ((e = readdir(d))) {
      n += strcmp(e->d_name, ".") && strcmp(e->d_name, "..");
    }
    closedir(d);
  }
  return n;
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
  static char box[64], arc[80], dest[80];
  if (!box[0]) {
    ctui_log_init(0);
    /* box/in.arc is the input, box/out/ the extraction: box itself must
     * hold nothing else afterwards */
    snprintf(box, sizeof box, "fuzz-archive.%d", (int)getpid());
    mkdir(box, 0700);
    snprintf(arc, sizeof arc, "%s/in.arc", box);
    snprintf(dest, sizeof dest, "%s/out", box);
  }
  int fd = open(arc, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
  if (fd < 0 || write(fd, data, size) != (ssize_t)size) {
    if (fd >= 0) {
      close(fd);
    }
    return 0;
  }
  close(fd);

  CTUI_WM_ARCHIVE_ENTRY *e = NULL;
  int n = 0;
  char err[256];
  if (ctui_wm_archive_list(arc, &e, &n, err, sizeof err) == 0) {
    const char **names = calloc(n ? n : 1, sizeof *names);
    int m = 0;
    for (int i = 0; i < n; i++) {
      FUZZ_CHECK(e[i].path && e[i].path[0] != '/', "a listed path: %s",
                 e[i].path ? e[i].path : "(null)");
      char tidy[4096];
      if (ctui_wm_archive_tidy(e[i].path, tidy, sizeof tidy)) {
        FUZZ_CHECK(tidy[0] != '/' && strcmp(tidy, "..") &&
                       strncmp(tidy, "../", 3) && !strstr(tidy, "/../"),
                   "tidied path climbs out: %s", tidy);
      }
      if (m < 32) {
        names[m++] = e[i].path;
      }
    }
    mkdir(dest, 0700);
    ctui_wm_archive_extract(arc, names, m, dest, err, sizeof err);
    free(names);
    ctui_wm_archive_list_free(e, n);
    nftw(dest, open_up, 16, FTW_PHYS);
    nftw(dest, rm_one, 16, FTW_DEPTH | FTW_PHYS);
  }
  unlink(arc);
  FUZZ_CHECK(entries(box) == 0, "something was written beside the "
                                "extraction folder");
  return 0;
}
