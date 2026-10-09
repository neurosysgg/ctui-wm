/* ctui-top's disks: the mounted filesystems with a device under them
 * (/proc/self/mounts), their space (statvfs) and their traffic
 * (/proc/diskstats). */
#define _GNU_SOURCE
#include "sys/collect.h"

#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void ctui_wm_top_unescape(char *s) {
  char *o = s;
  for (; *s; s++) {
    if (s[0] == '\\' && s[1] >= '0' && s[1] <= '3' && s[2] >= '0' &&
        s[2] <= '7' && s[3] >= '0' && s[3] <= '7') {
      *o++ = (char)((s[1] - '0') * 64 + (s[2] - '0') * 8 + (s[3] - '0'));
      s += 3;
    } else {
      *o++ = *s;
    }
  }
  *o = '\0';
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
static void block_name(const CTUI_WM_TOP *t, const char *dev, char *out,
                       size_t cap) {
  char full[PATH_MAX + 256], real[PATH_MAX];
  snprintf(full, sizeof full, "%s%s", t->root, dev);
  const char *name = realpath(full, real) ? real : dev;
  const char *slash = strrchr(name, '/');
  snprintf(out, cap, "%s", slash ? slash + 1 : name);
}

static const CTUI_WM_TOP_DISK *find_disk(const CTUI_WM_TOP_DISK *v, int n,
                                         const char *dev) {
  for (int i = 0; i < n; i++) {
    if (!strcmp(v[i].dev, dev)) {
      return &v[i];
    }
  }
  return NULL;
}

/* one device's line of /proc/diskstats into d; 0, or -1 when it isn't
 * there */
static int disk_stat(const char *stats, CTUI_WM_TOP_DISK *d) {
  if (!d->block[0]) {
    return -1;
  }
  for (const char *line = stats; line && *line;) {
    unsigned maj, min;
    char name[64];
    unsigned long long f[10];
    if (sscanf(line,
               "%u %u %63s %llu %llu %llu %llu %llu %llu %llu %llu %llu %llu",
               &maj, &min, name, &f[0], &f[1], &f[2], &f[3], &f[4], &f[5],
               &f[6], &f[7], &f[8], &f[9]) == 13 &&
        !strcmp(name, d->block)) {
      /* diskstats' sectors are 512 bytes whatever the disk's are */
      d->read_bytes = f[2] * 512;
      d->write_bytes = f[6] * 512;
      d->io_ms = f[9];
      return 0;
    }
    line = strchr(line, '\n');
    line = line ? line + 1 : NULL;
  }
  return -1;
}

void ctui_wm_top_sample_disks(CTUI_WM_TOP *t, double dt_s) {
  enum { CAP = 65536 };
  char *mounts = malloc(CAP), *stats = malloc(CAP);
  if (!mounts || !stats ||
      ctui_wm_top_read(t, "/proc/self/mounts", mounts, CAP) < 0) {
    free(mounts);
    free(stats);
    return;
  }
  if (ctui_wm_top_read(t, "/proc/diskstats", stats, CAP) < 0) {
    stats[0] = '\0';
  }
  int cap = 8, n = 0;
  CTUI_WM_TOP_DISK *v = calloc((size_t)cap, sizeof *v);
  for (char *line = mounts, *next; v && line && *line; line = next) {
    next = strchr(line, '\n');
    if (next) {
      *next++ = '\0';
    }
    char dev[128], path[256], fstype[32];
    if (sscanf(line, "%127s %255s %31s", dev, path, fstype) != 3 ||
        strncmp(dev, "/dev/", 5) != 0 || !ctui_wm_top_real_fs(fstype)) {
      continue;
    }
    ctui_wm_top_unescape(dev);
    ctui_wm_top_unescape(path);
    /* a device mounted twice (btrfs subvolumes, binds): its first mount */
    if (find_disk(v, n, dev)) {
      continue;
    }
    if (n == cap) {
      CTUI_WM_TOP_DISK *g = realloc(v, (size_t)cap * 2 * sizeof *v);
      if (!g) {
        break;
      }
      v = g;
      cap *= 2;
    }
    CTUI_WM_TOP_DISK *d = &v[n++];
    memset(d, 0, sizeof *d);
    snprintf(d->dev, sizeof d->dev, "%s", dev);
    snprintf(d->path, sizeof d->path, "%s", path);
    snprintf(d->fstype, sizeof d->fstype, "%s", fstype);
    d->read_rate = d->write_rate = -1;
    d->busy_pct = -1;
    const CTUI_WM_TOP_DISK *p = find_disk(t->disks, t->ndisks, dev);
    if (p) {
      snprintf(d->block, sizeof d->block, "%s", p->block);
    } else {
      block_name(t, dev, d->block, sizeof d->block);
    }
    struct statvfs st;
    char full[512];
    snprintf(full, sizeof full, "%s%s", t->root, path);
    if (t->statfs && t->statfs(full, &st) == 0) {
      unsigned long long fr = st.f_frsize ? st.f_frsize : st.f_bsize;
      d->size = (unsigned long long)st.f_blocks * fr;
      d->free = (unsigned long long)st.f_bfree * fr;
      d->avail = (unsigned long long)st.f_bavail * fr;
    }
    d->stat_ok = disk_stat(stats, d) == 0;
    if (p && p->stat_ok && d->stat_ok && dt_s > 0) {
      d->read_rate = ctui_wm_top_rate(p->read_bytes, d->read_bytes, dt_s);
      d->write_rate = ctui_wm_top_rate(p->write_bytes, d->write_bytes, dt_s);
      double busy = ctui_wm_top_rate(p->io_ms, d->io_ms, dt_s) / 10.0;
      d->busy_pct = busy > 100 ? 100 : busy;
    }
  }
  free(mounts);
  free(stats);
  free(t->disks);
  t->disks = v;
  t->ndisks = v ? n : 0;
}
