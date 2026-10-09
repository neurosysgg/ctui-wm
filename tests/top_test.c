/* ctui-top's collectors (apps/top/collect.h): the parsers, then two ticks
 * over a scratch /proc + /sys tree written here (counters moved between
 * them: the rates, a reused pid, an exec, a vanished process, a counter
 * going backwards), then the real machine once. */
#define _GNU_SOURCE

#include "top/arrange.h"
#include "top/collect.h"
#include "top/hist.h"
#include "top/plist.h"

#include "ctui.h"
#include "ctui_test.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static char g_root[] = "/tmp/ctui-wm-top-XXXXXX";

static void mkdirs(const char *path) {
  char buf[1024];
  snprintf(buf, sizeof buf, "%s", path);
  for (char *s = buf + 1; *s; s++) {
    if (*s == '/') {
      *s = '\0';
      mkdir(buf, 0755);
      *s = '/';
    }
  }
}

/* rel's file under the root, len bytes of text (-1: up to its NUL) */
static void put_n(const char *rel, const char *text, long len) {
  char path[1024];
  snprintf(path, sizeof path, "%s/%s", g_root, rel);
  mkdirs(path);
  FILE *f = fopen(path, "w");
  if (f) {
    fwrite(text, 1, len < 0 ? strlen(text) : (size_t)len, f);
    fclose(f);
  }
}

static void put(const char *rel, const char *text) { put_n(rel, text, -1); }

static void gone(const char *rel) {
  char cmd[1100];
  snprintf(cmd, sizeof cmd, "rm -rf '%s/%s'", g_root, rel);
  if (system(cmd) != 0) {
    fprintf(stderr, "couldn't remove %s\n", rel);
  }
}

/* a /proc/PID/stat line: fields up to starttime, and two after */
static void put_stat(int pid, const char *comm, char state, int ppid,
                     unsigned flags, unsigned long long ut,
                     unsigned long long st, int nice, int threads,
                     unsigned long long start) {
  char rel[64], text[512];
  snprintf(rel, sizeof rel, "proc/%d/stat", pid);
  snprintf(text, sizeof text,
           "%d (%s) %c %d 1 1 0 -1 %u 0 0 0 0 %llu %llu 0 0 20 %d %d 0 "
           "%llu 1000 50\n",
           pid, comm, state, ppid, flags, ut, st, nice, threads, start);
  put(rel, text);
}

static int fake_statfs(const char *path, struct statvfs *st) {
  memset(st, 0, sizeof *st);
  if (strstr(path, "/my disk")) {
    st->f_frsize = 4096;
    st->f_blocks = 100;
    st->f_bfree = 50;
    st->f_bavail = 40;
    return 0;
  }
  if (strstr(path, "/proc") || strstr(path, "/tmp/") == path + strlen(path)) {
    return -1;
  }
  st->f_frsize = 1024;
  st->f_blocks = 1000;
  st->f_bfree = 300;
  st->f_bavail = 200;
  return 0;
}

static int near(double a, double b) { return a > b - 0.01 && a < b + 0.01; }

static void parsers(void) {
  CTUI_WM_TOP_CPU c;
  CTUI_TEST_ASSERT(ctui_wm_top_parse_cpu_line(
                       "cpu  10 1 5 80 4 0 0 0 7 0\n", &c) == -1 &&
                       c.user == 10 && c.nice == 1 && c.idle == 80 &&
                       c.iowait == 4 && c.pct == -1 && c.online,
                   "the total line; guest (7) isn't added again");
  CTUI_TEST_ASSERT(ctui_wm_top_parse_cpu_line("cpu12 1 2 3 4\n", &c) == 12 &&
                       c.idle == 4 && c.steal == 0,
                   "a core, old kernels' four fields");
  CTUI_TEST_ASSERT(ctui_wm_top_parse_cpu_line("intr 5 6\n", &c) == -2 &&
                       ctui_wm_top_parse_cpu_line("cpux 1 2 3 4\n", &c) ==
                           -2 &&
                       ctui_wm_top_parse_cpu_line("cpu0 1 2\n", &c) == -2,
                   "not a cpu line");

  CTUI_WM_TOP_CPU prev, cur;
  ctui_wm_top_parse_cpu_line("cpu0 100 0 100 800 0 0 0 0\n", &prev);
  ctui_wm_top_parse_cpu_line("cpu0 50 0 50 400 0 0 0 0\n", &cur);
  ctui_wm_top_cpu_rate(&prev, &cur);
  CTUI_TEST_ASSERT(cur.pct == 0, "counters gone backwards: no time, 0");
  prev.online = 0;
  ctui_wm_top_cpu_rate(&prev, &cur);
  CTUI_TEST_ASSERT(cur.pct == 0, "nothing to compare against: unchanged");
  prev.online = 1;
  ctui_wm_top_parse_cpu_line("cpu0 100 0 100 800 0 0 0 0\n", &cur);
  ctui_wm_top_cpu_rate(&prev, &cur);
  CTUI_TEST_ASSERT(cur.pct == 0 && cur.user_pct == 0,
                   "no ticks between: idle, not a division by 0");
  ctui_wm_top_parse_cpu_line("cpu0 100 0 100 800 50 0 0 0\n", &prev);
  ctui_wm_top_parse_cpu_line("cpu0 150 0 100 850 40 0 0 0\n", &cur);
  ctui_wm_top_cpu_rate(&prev, &cur);
  CTUI_TEST_ASSERT(near(cur.pct, 50) && near(cur.iowait_pct, 0),
                   "iowait going backwards on its own counts 0 (%.2f)",
                   cur.pct);

  CTUI_WM_TOP_MEM m = {0};
  CTUI_TEST_ASSERT(ctui_wm_top_parse_meminfo("MemTotal: 1000 kB\n"
                                             "MemFree: 900 kB\n",
                                             &m) == 0 &&
                       m.available == 900 * 1024 && m.used == 100 * 1024,
                   "no MemAvailable (before 3.14): free stands in");
  CTUI_TEST_ASSERT(ctui_wm_top_parse_meminfo("MemFree: 1 kB\n", &m) == -1,
                   "no total: no memory");

  CTUI_WM_TOP_PROC p = {0};
  CTUI_TEST_ASSERT(
      ctui_wm_top_parse_pid_stat("77 (we(i)rd) name) Z 1 77 77 0 -1 4194304 "
                                 "0 0 0 0 3 4 0 0 20 -3 1 0 555 0 0\n",
                                 &p) == 0 &&
          p.pid == 77 && !strcmp(p.comm, "we(i)rd) name") && p.state == 'Z' &&
          p.ppid == 1 && p.ticks == 7 && p.nice == -3 && p.threads == 1 &&
          p.start == 555 && !p.kthread,
      "comm runs to the last ')' (%s)", p.comm);
  CTUI_TEST_ASSERT(ctui_wm_top_parse_pid_stat("77 (x) S 1\n", &p) == -1 &&
                       ctui_wm_top_parse_pid_stat("77 x S 1 2 3\n", &p) == -1 &&
                       ctui_wm_top_parse_pid_stat("", &p) == -1,
                   "a cut-off stat doesn't parse");

  char s[] = "/mnt/my\\040disk\\011tab\\\\x\\9";
  ctui_wm_top_unescape(s);
  CTUI_TEST_ASSERT(!strcmp(s, "/mnt/my disk\ttab\\\\x\\9"),
                   "mounts' octal escapes, the rest kept: %s", s);
  CTUI_TEST_ASSERT(ctui_wm_top_real_fs("ext4") && ctui_wm_top_real_fs("vfat") &&
                       !ctui_wm_top_real_fs("tmpfs") &&
                       !ctui_wm_top_real_fs("squashfs") &&
                       !ctui_wm_top_real_fs("proc"),
                   "real filesystems");
  CTUI_TEST_ASSERT(ctui_wm_top_rate(100, 300, 2) == 100 &&
                       ctui_wm_top_rate(300, 100, 2) == 0 &&
                       ctui_wm_top_rate(100, 300, 0) == 0,
                   "rates: per second, a counter going back = 0");
}

static void first_tick(void) {
  put("proc/stat", "cpu  1000 0 500 8000 100 0 0 0 0 0\n"
                   "cpu0 500 0 250 4000 50 0 0 0 0 0\n"
                   "cpu1 500 0 250 4000 50 0 0 0 0 0\n"
                   "intr 12345 1 2 3\n"
                   "ctxt 999\n");
  put("proc/meminfo", "MemTotal:        1000 kB\n"
                      "MemFree:          200 kB\n"
                      "MemAvailable:     600 kB\n"
                      "Buffers:           50 kB\n"
                      "Cached:           300 kB\n"
                      "SwapCached:         7 kB\n"
                      "Shmem:             20 kB\n"
                      "SReclaimable:      40 kB\n"
                      "SwapTotal:        500 kB\n"
                      "SwapFree:         400 kB\n");
  put("sys/block/zram0/mm_stat", "4096 1024 2048 0 2048 0 0 0 0\n");
  put("proc/loadavg", "0.50 0.25 0.10 1/100 123\n");
  put("proc/uptime", "1234.50 99.00\n");
  put("proc/pressure/cpu", "some avg10=1.50 avg60=0.20 avg300=0.00 total=9\n"
                           "full avg10=0.00 avg60=0.00 avg300=0.00 total=0\n");
  put("sys/class/hwmon/hwmon0/name", "nvme\n");
  put("sys/class/hwmon/hwmon0/temp1_input", "30000\n");
  put("sys/class/hwmon/hwmon5/name", "coretemp\n");
  put("sys/class/hwmon/hwmon5/temp1_label", "Package id 0\n");
  put("sys/class/hwmon/hwmon5/temp1_input", "61000\n");
  put("sys/class/hwmon/hwmon5/temp2_label", "Core 0\n");
  put("sys/class/hwmon/hwmon5/temp2_input", "55000\n");
  put("sys/class/hwmon/hwmon5/temp4_label", "Core 1\n");
  put("sys/class/hwmon/hwmon5/temp4_input", "57500\n");
  put("sys/devices/system/cpu/cpu0/topology/core_id", "0\n");
  put("sys/devices/system/cpu/cpu1/topology/core_id", "1\n");
  put("sys/devices/system/cpu/cpu0/cpufreq/scaling_cur_freq", "3600000\n");

  put("proc/net/dev",
      "Inter-|   Receive                            |  Transmit\n"
      " face |bytes    packets errs drop fifo frame compressed multicast|"
      "bytes    packets errs drop fifo colls carrier compressed\n"
      "    lo:    1000      10    0    0    0     0          0         0 "
      "    1000      10    0    0    0     0       0          0\n"
      "  eth0:    5000      50    0    0    0     0          0         0 "
      "    2000      20    0    0    0     0       0          0\n");
  put("sys/class/net/lo/operstate", "unknown\n");
  put("sys/class/net/eth0/operstate", "up\n");

  put("proc/self/mounts", "/dev/sda1 / ext4 rw,relatime 0 0\n"
                          "proc /proc proc rw 0 0\n"
                          "tmpfs /tmp tmpfs rw 0 0\n"
                          "/dev/mapper/root /my\\040disk btrfs rw 0 0\n"
                          "/dev/mapper/root /home btrfs rw,subvol=/home 0 0\n"
                          "/dev/loop0 /snap/x squashfs ro 0 0\n");
  put("dev/sda1", "");
  put("dev/dm-0", "");
  char link[1024];
  snprintf(link, sizeof link, "%s/dev/mapper/root", g_root);
  mkdirs(link);
  if (symlink("../dm-0", link) != 0) {
    fprintf(stderr, "symlink: %s\n", strerror(errno));
  }
  put("proc/diskstats",
      "   8       0 sda 99 0 9999 0 99 0 9999 0 0 999 0 0 0 0\n"
      "   8       1 sda1 10 0 2000 0 5 0 1000 0 0 100 0 0 0 0\n"
      " 254       0 dm-0 1 0 8 0 1 0 8 0 0 0 0 0 0 0\n");

  put_stat(1, "init", 'S', 0, 0x400100, 50, 25, 0, 1, 10);
  put("proc/1/statm", "100 25 10 1 0 5 0\n");
  put("proc/1/status", "Name:\tinit\nUmask:\t0022\nState:\tS\n"
                       "Uid:\t1000\t1000\t1000\t1000\n");
  put_n("proc/1/cmdline", "/sbin/init\0splash\0", 18);
  put("proc/1/io", "rchar: 1\nwchar: 2\nsyscr: 3\nsyscw: 4\n"
                   "read_bytes: 4096\nwrite_bytes: 0\n"
                   "cancelled_write_bytes: 0\n");
  put_stat(2, "kthreadd", 'S', 0, 0x00208040, 0, 0, 0, 1, 11);
  put("proc/2/statm", "0 0 0 0 0 0 0\n");
  put("proc/2/status", "Name:\tkthreadd\nUid:\t0\t0\t0\t0\n");
  put("proc/2/cmdline", "");
  put_stat(300, "a) (b", 'R', 1, 0, 10, 10, -5, 4, 500);
  put("proc/300/statm", "10 2 0 0 0 0 0\n");
  put("proc/300/status", "Name:\ta) (b\nUid:\t1000\t1000\t1000\t1000\n");
  put_n("proc/300/cmdline", "first\0", 6);
  put_stat(400, "sh", 'S', 1, 0, 0, 0, 0, 1, 600);
  put("proc/400/statm", "10 1 0 0 0 0 0\n");
  put("proc/400/status", "Name:\tsh\nUid:\t1000\t1000\t1000\t1000\n");
  put_n("proc/400/cmdline", "sh\0-c\0x\0", 8);
  put("proc/500/.keep", ""); /* a pid whose files are gone already */
}

static void second_tick(void) {
  /* one second later (clock ticks at 100 Hz) */
  put("proc/stat", "cpu  1100 0 550 8040 110 0 0 0 0 0\n"
                   "cpu0 600 0 250 4000 50 0 0 0 0 0\n"
                   "cpu1 500 0 300 4040 60 0 0 0 0 0\n");
  put("proc/net/dev",
      "Inter-|   Receive                            |  Transmit\n"
      " face |bytes    packets errs drop fifo frame compressed multicast|"
      "bytes    packets errs drop fifo colls carrier compressed\n"
      "  eth0:    7000      70    0    0    0     0          0         0 "
      "    1500      15    0    0    0     0       0          0\n");
  put("proc/diskstats",
      "   8       1 sda1 11 0 2004 0 5 0 1000 0 0 600 0 0 0 0\n"
      " 254       0 dm-0 1 0 8 0 1 0 8 0 0 0 0 0 0 0\n");
  put_stat(1, "init", 'S', 0, 0x400100, 100, 25, 0, 1, 10);
  put("proc/1/io", "read_bytes: 8192\nwrite_bytes: 512\n");
  put("proc/1/status", "Name:\tinit\nUid:\t0\t0\t0\t0\n"); /* not read again */
  gone("proc/2");
  /* pid 300 reused: another process, another start */
  put_stat(300, "b", 'S', 1, 0, 0, 1, 0, 1, 900);
  put_n("proc/300/cmdline", "second\0", 7);
  /* pid 400 exec'd python: the same start, a new comm */
  put_stat(400, "python", 'S', 1, 0, 1, 0, 0, 2, 600);
  put_n("proc/400/cmdline", "python\0x.py\0", 12);
}

static void fixture(void) {
  CTUI_TEST_ASSERT(mkdtemp(g_root) != NULL, "a scratch root");
  first_tick();
  CTUI_WM_TOP t;
  ctui_wm_top_init(&t, g_root);
  t.clk_tck = 100;
  t.page_size = 4096;
  t.statfs = fake_statfs;
  ctui_wm_top_sample(&t, 10000);

  const CTUI_WM_TOP_CPUS *c = &t.cpu;
  CTUI_TEST_ASSERT(c->ncores == 2 && c->total.pct == -1 &&
                       c->cores[0].pct == -1,
                   "two cores, no rates on the first tick");
  CTUI_TEST_ASSERT(!strcmp(c->chip, "coretemp") && c->nsensors == 3 &&
                       near(c->package_c, 61) &&
                       c->cores[0].sensor == 1 && near(c->cores[0].temp_c, 55) &&
                       c->cores[1].sensor == 2 &&
                       near(c->cores[1].temp_c, 57.5) &&
                       near(c->total.temp_c, 61),
                   "coretemp found by name (not the first hwmon), its "
                   "sparse sensors, each core's by core_id (%s %d %.1f)",
                   c->chip, c->nsensors, c->package_c);
  CTUI_TEST_ASSERT(c->cores[0].freq_mhz == 3600 && c->cores[1].freq_mhz == 0,
                   "clock per core, 0 where cpufreq has none");
  CTUI_TEST_ASSERT(near(c->load[0], 0.5) && near(c->load[2], 0.1) &&
                       near(c->uptime_s, 1234.5) && near(c->psi_cpu, 1.5) &&
                       c->psi_mem == -1,
                   "load, uptime, pressure (memory's file missing: -1)");

  const CTUI_WM_TOP_MEM *m = &t.mem;
  CTUI_TEST_ASSERT(m->ok && m->total == 1000 * 1024 &&
                       m->used == 400 * 1024 && m->cache == 320 * 1024 &&
                       m->buffers == 50 * 1024 && m->swap_total == 500 * 1024 &&
                       m->swap_free == 400 * 1024 && m->zram_orig == 4096 &&
                       m->zram_used == 2048,
                   "memory: used = total - available, cache = cached + "
                   "reclaimable slab - shmem; zram");

  CTUI_TEST_ASSERT(t.ndisks == 2 && !strcmp(t.disks[0].path, "/") &&
                       !strcmp(t.disks[0].block, "sda1") &&
                       !strcmp(t.disks[1].path, "/my disk") &&
                       !strcmp(t.disks[1].block, "dm-0") &&
                       !strcmp(t.disks[1].fstype, "btrfs"),
                   "real filesystems once each (the second subvolume "
                   "skipped), the escaped path, /dev/mapper's link to dm-0 "
                   "(%d)",
                   t.ndisks);
  CTUI_TEST_ASSERT(t.disks[1].size == 409600 && t.disks[1].free == 204800 &&
                       t.disks[1].avail == 163840 &&
                       t.disks[0].size == 1024000 &&
                       t.disks[0].read_bytes == 2000 * 512 &&
                       t.disks[0].read_rate == -1,
                   "space from statvfs; diskstats' sectors are 512 bytes");

  CTUI_TEST_ASSERT(t.nnets == 2 && !strcmp(t.nets[1].name, "eth0") &&
                       t.nets[1].rx == 5000 && t.nets[1].tx == 2000 &&
                       t.nets[1].up && t.nets[0].up &&
                       t.nets[1].rx_rate == -1,
                   "interfaces, their counters and state (lo's unknown "
                   "counts as up)");

  CTUI_TEST_ASSERT(t.nprocs == 4 && t.procs_running == 1,
                   "four processes (500's files gone: skipped): %d",
                   t.nprocs);
  const CTUI_WM_TOP_PROC *p = ctui_wm_top_proc(&t, 1);
  CTUI_TEST_ASSERT(p && p->uid == 1000 && p->rss == 25 * 4096 &&
                       !strcmp(p->cmdline, "/sbin/init splash") &&
                       p->io_read == 4096 && p->cpu == -1 && !p->kthread,
                   "pid 1: uid, RSS in pages, the args joined, I/O");
  p = ctui_wm_top_proc(&t, 2);
  CTUI_TEST_ASSERT(p && p->kthread && !p->cmdline[0] && p->io_read == -1 &&
                       p->uid == 0,
                   "a kernel thread: no args, no io file");
  p = ctui_wm_top_proc(&t, 300);
  CTUI_TEST_ASSERT(p && !strcmp(p->comm, "a) (b") && p->nice == -5 &&
                       p->threads == 4 && p->state == 'R',
                   "a comm with parens and a space");
  CTUI_TEST_ASSERT(!ctui_wm_top_proc(&t, 500) && !ctui_wm_top_proc(&t, 3),
                   "no such pids");

  second_tick();
  ctui_wm_top_sample(&t, 11000);
  CTUI_TEST_ASSERT(near(c->total.pct, 75) && near(c->total.user_pct, 50) &&
                       near(c->total.system_pct, 25) &&
                       near(c->total.iowait_pct, 5) &&
                       near(c->cores[0].pct, 100) &&
                       near(c->cores[1].pct, 50),
                   "CPU over the tick: total %.1f, cores %.1f %.1f",
                   c->total.pct, c->cores[0].pct, c->cores[1].pct);
  CTUI_TEST_ASSERT(t.nnets == 1 && t.nets[0].rx_rate == 2000 &&
                       t.nets[0].tx_rate == 0,
                   "net rates; a counter gone backwards counts 0");
  CTUI_TEST_ASSERT(t.disks[0].read_rate == 2048 &&
                       t.disks[0].write_rate == 0 &&
                       near(t.disks[0].busy_pct, 50),
                   "disk rates and busy time (%.1f)", t.disks[0].busy_pct);
  CTUI_TEST_ASSERT(t.nprocs == 3 && !ctui_wm_top_proc(&t, 2),
                   "a process gone");
  p = ctui_wm_top_proc(&t, 1);
  CTUI_TEST_ASSERT(p && near(p->cpu, 50) && p->io_read_rate == 4096 &&
                       p->io_write_rate == 512 && p->uid == 1000,
                   "pid 1's CPU %% of a core and I/O rates; its uid "
                   "isn't read again");
  p = ctui_wm_top_proc(&t, 300);
  CTUI_TEST_ASSERT(p && p->cpu == -1 && !strcmp(p->cmdline, "second") &&
                       p->start == 900,
                   "a reused pid is a new process: no rate, its own args");
  p = ctui_wm_top_proc(&t, 400);
  CTUI_TEST_ASSERT(p && near(p->cpu, 1) && !strcmp(p->comm, "python") &&
                       !strcmp(p->cmdline, "python x.py"),
                   "an exec: the same process, its args read again");

  /* a core goes offline: its line disappears */
  put("proc/stat", "cpu  1100 0 550 8140 110 0 0 0 0 0\n"
                   "cpu0 600 0 250 4100 50 0 0 0 0 0\n");
  ctui_wm_top_sample(&t, 12000);
  CTUI_TEST_ASSERT(c->ncores == 1 && near(c->cores[0].pct, 0) &&
                       c->cores[0].sensor == 1,
                   "a core gone: the rest keep their rates and sensors");
  put("proc/stat", "cpu  1100 0 550 8240 110 0 0 0 0 0\n"
                   "cpu0 600 0 250 4200 50 0 0 0 0 0\n"
                   "cpu2 1 0 0 1 0 0 0 0 0 0\n");
  ctui_wm_top_sample(&t, 13000);
  CTUI_TEST_ASSERT(c->ncores == 3 && !c->cores[1].online &&
                       c->cores[2].online && c->cores[2].pct == -1,
                   "a gap in the numbers: the missing core offline, the "
                   "new one waits a tick");
  ctui_wm_top_free(&t);

  char rm[1100];
  snprintf(rm, sizeof rm, "rm -rf '%s'", g_root);
  CTUI_TEST_ASSERT(system(rm) == 0, "cleaned up");
}

static void history(void) {
  CTUI_WM_TOP_RING r = {0};
  ctui_wm_top_ring_push(&r, -1);
  ctui_wm_top_ring_push(&r, 12.4);
  ctui_wm_top_ring_push(&r, 150);
  CTUI_TEST_ASSERT(r.count == 2 && r.v[0] == 12 && r.v[1] == 100,
                   "a ring: no rate isn't a sample, rounded, clamped");
  for (int i = 0; i < CTUI_WM_TOP_HIST + 5; i++) {
    ctui_wm_top_ring_push(&r, i % 100);
  }
  CTUI_TEST_ASSERT(r.count == CTUI_WM_TOP_HIST &&
                       r.v[CTUI_WM_TOP_HIST - 1] == (CTUI_WM_TOP_HIST + 4) % 100,
                   "full: the oldest goes, the newest at the end");

  CTUI_WM_TOP_RATES rx = {0}, tx = {0};
  unsigned char a[CTUI_WM_TOP_HIST], b[CTUI_WM_TOP_HIST];
  int shown;
  ctui_wm_top_rates_push(&rx, 100);
  ctui_wm_top_rates_push(&rx, 3000);
  ctui_wm_top_rates_push(&tx, 1500);
  double scale = ctui_wm_top_scale(&rx, &tx, 10, 1024, a, b, &shown);
  CTUI_TEST_ASSERT(scale == 5120 && shown == 2 && a[1] == 59 && b[0] == 0 &&
                       b[1] == 29,
                   "one scale for both, 1-2-5 steps of the floor (%.0f): "
                   "the shorter history padded at the old end",
                   scale);
  CTUI_WM_TOP_RATES quiet = {0};
  ctui_wm_top_rates_push(&quiet, 0);
  CTUI_TEST_ASSERT(ctui_wm_top_scale(&quiet, NULL, 10, 1024, a, NULL,
                                     &shown) == 1024 &&
                       a[0] == 0,
                   "nothing moving: the floor");
  for (int i = 0; i < 30; i++) {
    ctui_wm_top_rates_push(&quiet, i == 0 ? 1e6 : 10);
  }
  CTUI_TEST_ASSERT(ctui_wm_top_scale(&quiet, NULL, 10, 1024, a, NULL,
                                     &shown) == 1024,
                   "a peak out of the window no longer counts");

  char s[32];
  ctui_wm_top_bytes(0, s, sizeof s);
  CTUI_TEST_ASSERT(!strcmp(s, "0"), "0 bytes: %s", s);
  ctui_wm_top_bytes(512, s, sizeof s);
  CTUI_TEST_ASSERT(!strcmp(s, "512B"), "bytes: %s", s);
  ctui_wm_top_bytes(1536, s, sizeof s);
  CTUI_TEST_ASSERT(!strcmp(s, "1.5K"), "a figure after the point: %s", s);
  ctui_wm_top_bytes(33523994624.0, s, sizeof s);
  CTUI_TEST_ASSERT(!strcmp(s, "31G"), "none past 10: %s", s);
  ctui_wm_top_bytes(1000, s, sizeof s);
  CTUI_TEST_ASSERT(!strcmp(s, "1.0K"), "1000 shows as K (three figures): %s",
                   s);
  ctui_wm_top_uptime(5, s, sizeof s);
  CTUI_TEST_ASSERT(!strcmp(s, "5s"), "%s", s);
  ctui_wm_top_uptime(245, s, sizeof s);
  CTUI_TEST_ASSERT(!strcmp(s, "4:05"), "%s", s);
  ctui_wm_top_uptime(11052, s, sizeof s);
  CTUI_TEST_ASSERT(!strcmp(s, "3:04:12"), "%s", s);
  ctui_wm_top_uptime(2 * 86400 + 3 * 3600 + 4 * 60, s, sizeof s);
  CTUI_TEST_ASSERT(!strcmp(s, "2d 3:04"), "uptimes: %s", s);
}

static void arrangement(void) {
  CTUI_WM_TOP_RECT b[CTUI_WM_TOP_BOXES];
  ctui_wm_top_layout(60, 200, CTUI_WM_TOP_SHOW_ALL, 3, b);
  const CTUI_WM_TOP_RECT *cpu = &b[CTUI_WM_TOP_BOX_CPU],
                         *mem = &b[CTUI_WM_TOP_BOX_MEM],
                         *dk = &b[CTUI_WM_TOP_BOX_DISKS],
                         *net = &b[CTUI_WM_TOP_BOX_NET],
                         *pr = &b[CTUI_WM_TOP_BOX_PROCS];
  CTUI_TEST_ASSERT(cpu->row == 0 && cpu->rows == 21 && cpu->cols == 200,
                   "CPU across the top third (%d rows)", cpu->rows);
  CTUI_TEST_ASSERT(mem->row == 21 && mem->rows == 8 && dk->row == 29 &&
                       dk->rows == 5 && net->row == 34 &&
                       net->rows == 26 && mem->cols == 84 &&
                       pr->col == 84 && pr->cols == 116 && pr->rows == 39,
                   "memory, the disks (as many rows as they need) and the "
                   "network on the left, the processes on the right "
                   "(%d %d %d / %d %d)",
                   mem->rows, dk->rows, net->rows, mem->cols, pr->cols);
  ctui_wm_top_layout(60, 200, 1u << CTUI_WM_TOP_BOX_PROCS, 3, b);
  CTUI_TEST_ASSERT(pr->row == 0 && pr->rows == 60 && pr->col == 0 &&
                       pr->cols == 200 && !b[CTUI_WM_TOP_BOX_CPU].rows,
                   "one box alone: the whole screen");
  ctui_wm_top_layout(60, 200, CTUI_WM_TOP_SHOW_ALL & ~(1u << CTUI_WM_TOP_BOX_PROCS),
                     3, b);
  CTUI_TEST_ASSERT(mem->cols == 200 && net->cols == 200 && !pr->rows,
                   "no processes: the left side takes the width");
  ctui_wm_top_layout(60, 200, 1u << CTUI_WM_TOP_BOX_MEM, 3, b);
  CTUI_TEST_ASSERT(mem->rows == 55 && dk->rows == 5 && !net->rows,
                   "memory without the network: it takes what the disks "
                   "don't need");
  ctui_wm_top_layout(10, 40, CTUI_WM_TOP_SHOW_ALL, 2, b);
  int fits = 1;
  for (int i = 0; i < CTUI_WM_TOP_BOXES; i++) {
    fits &= !b[i].rows || (b[i].rows >= 3 && b[i].row + b[i].rows <= 10 &&
                           b[i].col + b[i].cols <= 40);
  }
  CTUI_TEST_ASSERT(fits, "a tiny window: what's shown fits, the rest gone");
}

static const char *fake_user(unsigned uid, void *ctx) {
  (void)ctx;
  return uid == 0 ? "root" : uid == 1000 ? "me" : "zed";
}

static void process_rows(void) {
  CTUI_WM_TOP t;
  memset(&t, 0, sizeof t);
  CTUI_WM_TOP_PROC procs[5] = {
      {.pid = 1, .uid = 0, .cpu = 0.5, .rss = 900, .comm = "init",
       .cmdline = "/sbin/init"},
      {.pid = 20, .uid = 1000, .cpu = 30, .rss = 100, .comm = "zen",
       .cmdline = "/opt/zen/zen -contentproc"},
      {.pid = 30, .uid = 1000, .cpu = 30, .rss = 500, .comm = "kitty",
       .cmdline = "kitty"},
      {.pid = 40, .uid = 2000, .cpu = 90, .rss = 50, .comm = "Build",
       .cmdline = "make -j16"},
      {.pid = 50, .uid = 0, .cpu = -1, .rss = 10, .comm = "kworker",
       .cmdline = ""},
  };
  t.procs = procs;
  t.nprocs = 5;
  CTUI_WM_TOP_PLIST pl;
  ctui_wm_top_plist_init(&pl, 1000, fake_user, NULL);
  ctui_wm_top_plist_build(&pl, &t);
  CTUI_TEST_ASSERT(pl.count == 5 && procs[pl.rows[0]].pid == 40 &&
                       procs[pl.rows[1]].pid == 20 &&
                       procs[pl.rows[2]].pid == 30 &&
                       procs[pl.rows[4]].pid == 50 && pl.cursor_pid == 40,
                   "by CPU, busiest first, ties by pid; the cursor on the "
                   "first");
  ctui_wm_top_plist_select(&pl, &t, 2);
  procs[2].cpu = 95; /* kitty gets busy: it moves to the top */
  ctui_wm_top_plist_build(&pl, &t);
  CTUI_TEST_ASSERT(pl.cursor_pid == 30 && pl.selected == 0,
                   "the cursor follows its process to its new row");
  procs[2].pid = 31; /* gone (another pid in its place) */
  ctui_wm_top_plist_build(&pl, &t);
  CTUI_TEST_ASSERT(pl.selected == 0 && pl.cursor_pid == 31,
                   "its process gone: the row it was on, and whoever's "
                   "there now");
  procs[2].pid = 30;

  pl.sort = CTUI_WM_TOP_SORT_USER;
  pl.desc = 0;
  ctui_wm_top_plist_build(&pl, &t);
  CTUI_TEST_ASSERT(procs[pl.rows[0]].uid == 1000 &&
                       procs[pl.rows[2]].uid == 0 &&
                       procs[pl.rows[4]].uid == 2000,
                   "by user name (me, root, zed), not uid");
  pl.sort = CTUI_WM_TOP_SORT_NAME;
  ctui_wm_top_plist_build(&pl, &t);
  CTUI_TEST_ASSERT(procs[pl.rows[0]].pid == 40,
                   "by name, any case (Build first)");
  pl.sort = CTUI_WM_TOP_SORT_MEM;
  pl.desc = 1;
  ctui_wm_top_plist_build(&pl, &t);
  CTUI_TEST_ASSERT(procs[pl.rows[0]].pid == 1 && procs[pl.rows[4]].pid == 50,
                   "by memory");

  snprintf(pl.filter, sizeof pl.filter, "ZEN");
  ctui_wm_top_plist_build(&pl, &t);
  CTUI_TEST_ASSERT(pl.count == 1 && procs[pl.rows[0]].pid == 20,
                   "the filter: in the name or the command, any case");
  snprintf(pl.filter, sizeof pl.filter, "contentproc");
  ctui_wm_top_plist_build(&pl, &t);
  CTUI_TEST_ASSERT(pl.count == 1, "the command's middle");
  snprintf(pl.filter, sizeof pl.filter, "40");
  ctui_wm_top_plist_build(&pl, &t);
  CTUI_TEST_ASSERT(pl.count == 1 && procs[pl.rows[0]].pid == 40,
                   "digits: a pid");
  snprintf(pl.filter, sizeof pl.filter, "nothing-like-it");
  ctui_wm_top_plist_build(&pl, &t);
  CTUI_TEST_ASSERT(pl.count == 0 && !ctui_wm_top_plist_cursor(&pl, &t) &&
                       pl.cursor_pid == 0,
                   "nothing left: no cursor");
  pl.filter[0] = '\0';
  pl.own_only = 1;
  ctui_wm_top_plist_build(&pl, &t);
  CTUI_TEST_ASSERT(pl.count == 2, "your own only");
  CTUI_TEST_ASSERT(ctui_wm_top_sort_parse("threads") ==
                           CTUI_WM_TOP_SORT_THREADS &&
                       ctui_wm_top_sort_parse("x") == -1 &&
                       !strcmp(ctui_wm_top_sort_name(CTUI_WM_TOP_SORT_IO),
                               "io"),
                   "sort names");
  ctui_wm_top_plist_free(&pl);
}

static void real_machine(void) {
  CTUI_WM_TOP t;
  ctui_wm_top_init(&t, NULL);
  ctui_wm_top_sample(&t, 0);
  ctui_wm_top_sample(&t, 100);
  const CTUI_WM_TOP_PROC *me = ctui_wm_top_proc(&t, getpid());
  CTUI_TEST_ASSERT(t.cpu.ncores > 0 && t.cpu.total.pct >= 0 && t.mem.ok &&
                       t.mem.total > 0 && t.nprocs > 1,
                   "the real /proc reads (%d cores, %d processes)",
                   t.cpu.ncores, t.nprocs);
  CTUI_TEST_ASSERT(me && me->uid == getuid() && me->cpu >= 0 &&
                       strstr(me->cmdline, "top_test") && me->rss > 0,
                   "this test finds itself");
  ctui_wm_top_free(&t);
}

int main(void) {
  ctui_log_init(E_ERR);
  parsers();
  history();
  arrangement();
  process_rows();
  fixture();
  real_machine();
  return ctui_test_summary();
}
