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

static int rm_one(const char *path, const struct stat *file_info, int flag,
                  struct FTW *ftw) {
  (void)file_info, (void)flag, (void)ftw;
  remove(path);
  return 0;
}

/* folders opened up first: a member's mode 000 would keep rm_one out */
static int open_up(const char *path, const struct stat *file_info, int flag,
                   struct FTW *ftw) {
  (void)ftw;
  if (flag == FTW_D || flag == FTW_DNR) {
    chmod(path, (file_info->st_mode & 07777) | 0700);
  }

  return 0;
}

/* entries of dir, 0 when empty or missing */
static int entries(const char *dir) {
  DIR *folder = opendir(dir);
  int count = 0;

  if (folder) {
    struct dirent *entry;
    while ((entry = readdir(folder))) {
      count += strcmp(entry->d_name, ".") && strcmp(entry->d_name, "..");
    }

    closedir(folder);
  }

  return count;
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
  static char box[64];
  static char file_path[80];
  static char dest[80];

  if (!box[0]) {
    ctui_log_init(0);
    /* box/in.arc is the input, box/out/ the extraction: box itself must
     * hold nothing else afterwards */
    snprintf(box, sizeof box, "fuzz-archive.%d", (int)getpid());
    mkdir(box, 0700);
    snprintf(file_path, sizeof file_path, "%s/in.arc", box);
    snprintf(dest, sizeof dest, "%s/out", box);
  }

  int fd = open(file_path, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
  if (fd < 0 || write(fd, data, size) != (ssize_t)size) {
    if (fd >= 0) {
      close(fd);
    }

    return 0;
  }

  close(fd);

  CTUI_WM_ARCHIVE_ENTRY *entry = NULL;
  int count = 0;
  char err[256];

  if (ctui_wm_archive_list(file_path, &entry, &count, err, sizeof err) == 0) {
    const char **names = calloc(count ? count : 1, sizeof *names);
    int member_at = 0;

    for (int i = 0; i < count; i++) {
      FUZZ_CHECK(entry[i].path && entry[i].path[0] != '/', "a listed path: %s",
                 entry[i].path ? entry[i].path : "(null)");
      char tidy[4096];

      if (ctui_wm_archive_tidy(entry[i].path, tidy, sizeof tidy)) {
        FUZZ_CHECK(tidy[0] != '/' && strcmp(tidy, "..") &&
                       strncmp(tidy, "../", 3) && !strstr(tidy, "/../"),
                   "tidied path climbs out: %s", tidy);
      }

      if (member_at < 32) {
        names[member_at++] = entry[i].path;
      }
    }

    mkdir(dest, 0700);
    ctui_wm_archive_extract(file_path, names, member_at, dest, err, sizeof err);
    free(names);
    ctui_wm_archive_list_free(entry, count);
    nftw(dest, open_up, 16, FTW_PHYS);
    nftw(dest, rm_one, 16, FTW_DEPTH | FTW_PHYS);
  }

  unlink(file_path);
  FUZZ_CHECK(entries(box) == 0, "something was written beside the "
                                "extraction folder");
  return 0;
}
