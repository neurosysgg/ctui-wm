/* ctui-top's disks: the mounted filesystems with a device under them
 * (/proc/self/mounts), their space (statvfs) and their traffic
 * (/proc/diskstats). */
#define _GNU_SOURCE
#include "sys/collect.h"

#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void ctui_wm_top_unescape(char *text) {
  char *out = text;
  for (; *text; text++) {
    if (text[0] == '\\' && text[1] >= '0' && text[1] <= '3' && text[2] >= '0' &&
        text[2] <= '7' && text[3] >= '0' && text[3] <= '7') {
      *out++ =
          (char)((text[1] - '0') * 64 + (text[2] - '0') * 8 + (text[3] - '0'));
      text += 3;
    }

    else {
      *out++ = *text;
    }
  }

  *out = '\0';
}

int ctui_wm_top_real_fs(const char *fstype) {
  static const char *const real[] = {
      "ext2",     "ext3",   "ext4",    "xfs",     "btrfs", "f2fs",     "vfat",
      "exfat",    "ntfs",   "ntfs3",   "fuseblk", "zfs",   "bcachefs", "jfs",
      "reiserfs", "nilfs2", "hfsplus", "msdos",   "udf",   "iso9660"};
  for (size_t i = 0; i < sizeof real / sizeof *real; i++) {
    if (!strcmp(fstype, real[i])) {
      return 1;
    }
  }

  return 0;
}

/* the device's name in /proc/diskstats: /dev/mapper/x is a link to
 * ../dm-0, /dev/disk/by-uuid/... to the partition */
static void block_name(const CTUI_WM_TOP *top_state, const char *dev, char *out,
                       size_t cap) {
  char full[PATH_MAX + 256];
  char real[PATH_MAX];
  snprintf(full, sizeof full, "%s%s", top_state->root, dev);
  const char *name = realpath(full, real) ? real : dev;
  const char *slash = strrchr(name, '/');

  snprintf(out, cap, "%s", slash ? slash + 1 : name);
}

static const CTUI_WM_TOP_DISK *find_disk(const CTUI_WM_TOP_DISK *disk,
                                         int count, const char *dev) {
  for (int i = 0; i < count; i++) {
    if (!strcmp(disk[i].dev, dev)) {
      return &disk[i];
    }
  }

  return NULL;
}

/* one device's line of /proc/diskstats into `disk`; 0, or -1 when it isn't
 * there */
static int disk_stat(const char *stats, CTUI_WM_TOP_DISK *disk) {
  if (!disk->block[0]) {
    return -1;
  }

  for (const char *line = stats; line && *line;) {
    unsigned maj;
    unsigned min;
    char name[64];
    unsigned long long stat_fields[10];

    if (sscanf(line,
               "%u %u %63s %llu %llu %llu %llu %llu %llu %llu %llu %llu %llu",
               &maj, &min, name, &stat_fields[0], &stat_fields[1],
               &stat_fields[2], &stat_fields[3], &stat_fields[4],
               &stat_fields[5], &stat_fields[6], &stat_fields[7],
               &stat_fields[8], &stat_fields[9]) == 13 &&
        !strcmp(name, disk->block)) {
      /* diskstats' sectors are 512 bytes whatever the disk's are */
      disk->read_bytes = stat_fields[2] * 512;
      disk->write_bytes = stat_fields[6] * 512;
      disk->io_ms = stat_fields[9];

      return 0;
    }

    line = strchr(line, '\n');
    line = line ? line + 1 : NULL;
  }

  return -1;
}

void ctui_wm_top_sample_disks(CTUI_WM_TOP *top_state, double dt_s) {
  enum { CAP = 65536 };
  char *mounts = malloc(CAP);
  char *stats = malloc(CAP);

  if (!mounts || !stats ||
      ctui_wm_top_read(top_state, "/proc/self/mounts", mounts, CAP) < 0) {
    free(mounts);
    free(stats);
    return;
  }

  if (ctui_wm_top_read(top_state, "/proc/diskstats", stats, CAP) < 0) {
    stats[0] = '\0';
  }

  int cap = 8;
  int count = 0;
  CTUI_WM_TOP_DISK *disk = calloc((size_t)cap, sizeof *disk);

  for (char *line = mounts, *next; disk && line && *line; line = next) {
    next = strchr(line, '\n');
    if (next) {
      *next++ = '\0';
    }

    char dev[128];
    char path[256];
    char fstype[32];

    if (sscanf(line, "%127s %255s %31s", dev, path, fstype) != 3 ||
        strncmp(dev, "/dev/", 5) != 0 || !ctui_wm_top_real_fs(fstype)) {
      continue;
    }

    ctui_wm_top_unescape(dev);
    ctui_wm_top_unescape(path);

    /* a device mounted twice (btrfs subvolumes, binds): its first mount */
    if (find_disk(disk, count, dev)) {
      continue;
    }

    if (count == cap) {
      CTUI_WM_TOP_DISK *top_disk =
          realloc(disk, (size_t)cap * 2 * sizeof *disk);
      if (!top_disk) {
        break;
      }

      disk = top_disk;
      cap *= 2;
    }

    CTUI_WM_TOP_DISK *new_disk = &disk[count++];
    memset(new_disk, 0, sizeof *new_disk);
    snprintf(new_disk->dev, sizeof new_disk->dev, "%s", dev);
    snprintf(new_disk->path, sizeof new_disk->path, "%s", path);
    snprintf(new_disk->fstype, sizeof new_disk->fstype, "%s", fstype);
    new_disk->read_rate = new_disk->write_rate = -1;
    new_disk->busy_pct = -1;
    const CTUI_WM_TOP_DISK *prev_disk =
        find_disk(top_state->disks, top_state->ndisks, dev);

    if (prev_disk) {
      snprintf(new_disk->block, sizeof new_disk->block, "%s", prev_disk->block);
    }

    else {
      block_name(top_state, dev, new_disk->block, sizeof new_disk->block);
    }

    struct statvfs st;
    char full[512];

    snprintf(full, sizeof full, "%s%s", top_state->root, path);
    if (top_state->statfs && top_state->statfs(full, &st) == 0) {
      unsigned long long frag_size = st.f_frsize ? st.f_frsize : st.f_bsize;
      new_disk->size = (unsigned long long)st.f_blocks * frag_size;
      new_disk->free = (unsigned long long)st.f_bfree * frag_size;
      new_disk->avail = (unsigned long long)st.f_bavail * frag_size;
    }

    new_disk->stat_ok = disk_stat(stats, new_disk) == 0;
    if (prev_disk && prev_disk->stat_ok && new_disk->stat_ok && dt_s > 0) {
      new_disk->read_rate =
          ctui_wm_top_rate(prev_disk->read_bytes, new_disk->read_bytes, dt_s);
      new_disk->write_rate =
          ctui_wm_top_rate(prev_disk->write_bytes, new_disk->write_bytes, dt_s);
      double busy =
          ctui_wm_top_rate(prev_disk->io_ms, new_disk->io_ms, dt_s) / 10.0;

      new_disk->busy_pct = busy > 100 ? 100 : busy;
    }
  }

  free(mounts);
  free(stats);
  free(top_state->disks);
  top_state->disks = disk;
  top_state->ndisks = disk ? count : 0;
}
