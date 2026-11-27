/* ctui-top's collectors (apps/top/collect.h): the parsers, then two ticks
 * over a scratch /proc + /sys tree written here (counters moved between
 * them: the rates, a reused pid, an exec, a vanished process, a counter
 * going backwards), then the real machine once. */
#define _GNU_SOURCE

#include "sys/collect.h"
#include "sys/hist.h"
#include "top/act.h"
#include "top/arrange.h"
#include "top/graphs.h"
#include "top/plist.h"
#include "top/procinfo.h"

#include "ctui.h"
#include "ctui_test.h"

#include <dirent.h>
#include <errno.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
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
  CTUI_TEST_ASSERT(
      ctui_wm_top_parse_cpu_line("cpu  10 1 5 80 4 0 0 0 7 0\n", &c) == -1 &&
          c.user == 10 && c.nice == 1 && c.idle == 80 && c.iowait == 4 &&
          c.pct == -1 && c.online,
      "the total line; guest (7) isn't added again");
  CTUI_TEST_ASSERT(ctui_wm_top_parse_cpu_line("cpu12 1 2 3 4\n", &c) == 12 &&
                       c.idle == 4 && c.steal == 0,
                   "a core, old kernels' four fields");
  CTUI_TEST_ASSERT(ctui_wm_top_parse_cpu_line("intr 5 6\n", &c) == -2 &&
                       ctui_wm_top_parse_cpu_line("cpux 1 2 3 4\n", &c) == -2 &&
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
                   "ctxt 999\n"
                   "btime 1700000000\n");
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
                       "Uid:\t1000\t1000\t1000\t1000\n"
                       "VmPeak:\t    2000 kB\nVmSize:\t    1500 kB\n"
                       "VmHWM:\t     300 kB\nVmSwap:\t       4 kB\n");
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
  /* pid 1's details */
  put("proc/1/cgroup", "0::/init.scope\n");
  put("proc/1/fd/0", "");
  put("proc/1/fd/1", "");
  put("proc/1/fd/2", "");
  char lnk[1024];
  snprintf(lnk, sizeof lnk, "%s/proc/1/exe", g_root);
  if (symlink("/sbin/init (deleted)", lnk) != 0) {
    fprintf(stderr, "symlink: %s\n", strerror(errno));
  }
  snprintf(lnk, sizeof lnk, "%s/proc/1/cwd", g_root);
  if (symlink("/", lnk) != 0) {
    fprintf(stderr, "symlink: %s\n", strerror(errno));
  }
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
  CTUI_TEST_ASSERT(
      !strcmp(c->chip, "coretemp") && c->nsensors == 3 &&
          near(c->package_c, 61) && c->cores[0].sensor == 1 &&
          near(c->cores[0].temp_c, 55) && c->cores[1].sensor == 2 &&
          near(c->cores[1].temp_c, 57.5) && near(c->total.temp_c, 61),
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
  CTUI_TEST_ASSERT(m->ok && m->total == 1000 * 1024 && m->used == 400 * 1024 &&
                       m->cache == 320 * 1024 && m->buffers == 50 * 1024 &&
                       m->swap_total == 500 * 1024 &&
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
  CTUI_TEST_ASSERT(
      t.disks[1].size == 409600 && t.disks[1].free == 204800 &&
          t.disks[1].avail == 163840 && t.disks[0].size == 1024000 &&
          t.disks[0].read_bytes == 2000 * 512 && t.disks[0].read_rate == -1,
      "space from statvfs; diskstats' sectors are 512 bytes");

  CTUI_TEST_ASSERT(t.nnets == 2 && !strcmp(t.nets[1].name, "eth0") &&
                       t.nets[1].rx == 5000 && t.nets[1].tx == 2000 &&
                       t.nets[1].up && t.nets[0].up && t.nets[1].rx_rate == -1,
                   "interfaces, their counters and state (lo's unknown "
                   "counts as up)");

  CTUI_TEST_ASSERT(t.nprocs == 4 && t.procs_running == 1,
                   "four processes (500's files gone: skipped): %d", t.nprocs);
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

  CTUI_WM_TOP_DETAILS d;
  p = ctui_wm_top_proc(&t, 1);
  CTUI_TEST_ASSERT(p && ctui_wm_top_details(&t, p, &d) == 0 &&
                       !strcmp(d.exe, "/sbin/init (deleted)") &&
                       !strcmp(d.cwd, "/") && !strcmp(d.unit, "init.scope") &&
                       d.started == 1700000000 + 10 / 100 && d.fds == 3 &&
                       d.vm_peak == 2000 * 1024 && d.vm_hwm == 300 * 1024 &&
                       d.vm_swap == 4 * 1024 && d.rchar == 1 && d.syscw == 4,
                   "details: exe and folder, its unit, started (boot time + "
                   "start), open files, memory peaks, I/O counts");
  CTUI_WM_TOP_PROC ghost = p ? *p : (CTUI_WM_TOP_PROC){.pid = 1};
  ghost.start = 999;
  CTUI_TEST_ASSERT(ctui_wm_top_details(&t, &ghost, &d) == -1,
                   "details of a process that's another now: none");
  p = ctui_wm_top_proc(&t, 2);
  CTUI_TEST_ASSERT(p && ctui_wm_top_details(&t, p, &d) == 0 && !d.exe[0] &&
                       d.fds == -1 && d.rchar == -1 && d.vm_peak == -1,
                   "unreadable ones stay unknown");
  char unit[64];
  ctui_wm_top_cgroup_unit("12:pids:/x\n0::/user.slice/user-1000.slice/"
                          "user@1000.service/app.slice/kitty-1-2.scope\n",
                          unit, sizeof unit);
  CTUI_TEST_ASSERT(!strcmp(unit, "kitty-1-2.scope"),
                   "the cgroup v2 line's last part: %s", unit);
  ctui_wm_top_cgroup_unit("0::/\n", unit, sizeof unit);
  CTUI_TEST_ASSERT(!unit[0], "the root cgroup: none");

  second_tick();
  ctui_wm_top_sample(&t, 11000);
  CTUI_TEST_ASSERT(near(c->total.pct, 75) && near(c->total.user_pct, 50) &&
                       near(c->total.system_pct, 25) &&
                       near(c->total.iowait_pct, 5) &&
                       near(c->cores[0].pct, 100) && near(c->cores[1].pct, 50),
                   "CPU over the tick: total %.1f, cores %.1f %.1f",
                   c->total.pct, c->cores[0].pct, c->cores[1].pct);
  CTUI_TEST_ASSERT(t.nnets == 1 && t.nets[0].rx_rate == 2000 &&
                       t.nets[0].tx_rate == 0,
                   "net rates; a counter gone backwards counts 0");
  CTUI_TEST_ASSERT(t.disks[0].read_rate == 2048 && t.disks[0].write_rate == 0 &&
                       near(t.disks[0].busy_pct, 50),
                   "disk rates and busy time (%.1f)", t.disks[0].busy_pct);
  CTUI_TEST_ASSERT(t.nprocs == 3 && !ctui_wm_top_proc(&t, 2), "a process gone");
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
                       r.v[CTUI_WM_TOP_HIST - 1] ==
                           (CTUI_WM_TOP_HIST + 4) % 100,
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
  CTUI_TEST_ASSERT(ctui_wm_top_scale(&quiet, NULL, 10, 1024, a, NULL, &shown) ==
                           1024 &&
                       a[0] == 0,
                   "nothing moving: the floor");
  for (int i = 0; i < 30; i++) {
    ctui_wm_top_rates_push(&quiet, i == 0 ? 1e6 : 10);
  }
  CTUI_TEST_ASSERT(ctui_wm_top_scale(&quiet, NULL, 10, 1024, a, NULL, &shown) ==
                       1024,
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
  const unsigned all = CTUI_WM_TOP_SHOW_ALL & ~(1u << CTUI_WM_TOP_BOX_GPU);
  ctui_wm_top_layout(60, 200, all, 3, NULL, b);
  const CTUI_WM_TOP_RECT *cpu = &b[CTUI_WM_TOP_BOX_CPU],
                         *mem = &b[CTUI_WM_TOP_BOX_MEM],
                         *dk = &b[CTUI_WM_TOP_BOX_DISKS],
                         *net = &b[CTUI_WM_TOP_BOX_NET],
                         *pr = &b[CTUI_WM_TOP_BOX_PROCS];
  CTUI_TEST_ASSERT(cpu->row == 0 && cpu->rows == 21 && cpu->cols == 200,
                   "CPU across the top third (%d rows)", cpu->rows);
  CTUI_TEST_ASSERT(mem->row == 21 && mem->rows == 8 && dk->row == 29 &&
                       dk->rows == 5 && net->row == 34 && net->rows == 26 &&
                       mem->cols == 84 && pr->col == 84 && pr->cols == 116 &&
                       pr->rows == 39,
                   "memory, the disks (as many rows as they need) and the "
                   "network on the left, the processes on the right "
                   "(%d %d %d / %d %d)",
                   mem->rows, dk->rows, net->rows, mem->cols, pr->cols);
  ctui_wm_top_layout(60, 200, 1u << CTUI_WM_TOP_BOX_PROCS, 3, NULL, b);
  CTUI_TEST_ASSERT(pr->row == 0 && pr->rows == 60 && pr->col == 0 &&
                       pr->cols == 200 && !b[CTUI_WM_TOP_BOX_CPU].rows,
                   "one box alone: the whole screen");
  ctui_wm_top_layout(60, 200, all & ~(1u << CTUI_WM_TOP_BOX_PROCS), 3, NULL, b);
  CTUI_TEST_ASSERT(mem->cols == 200 && net->cols == 200 && !pr->rows,
                   "no processes: the left side takes the width");
  ctui_wm_top_layout(60, 200, 1u << CTUI_WM_TOP_BOX_MEM, 3, NULL, b);
  CTUI_TEST_ASSERT(mem->rows == 55 && dk->rows == 5 && !net->rows,
                   "memory without the network: it takes what the disks "
                   "don't need");
  ctui_wm_top_layout(10, 40, CTUI_WM_TOP_SHOW_ALL, 2, NULL, b);
  int fits = 1;
  for (int i = 0; i < CTUI_WM_TOP_BOXES; i++) {
    fits &= !b[i].rows || (b[i].rows >= 3 && b[i].row + b[i].rows <= 10 &&
                           b[i].col + b[i].cols <= 40);
  }
  CTUI_TEST_ASSERT(fits, "a tiny window: what's shown fits, the rest gone");
}

/* the seams dragged: each follows the pointer, the rest stays put, a
 * resize keeps the proportions, no box squeezed out */
static void seams(void) {
  CTUI_WM_TOP_RECT b[CTUI_WM_TOP_BOXES];
  CTUI_WM_TOP_SIZES sz = {0};
  const CTUI_WM_TOP_RECT *cpu = &b[CTUI_WM_TOP_BOX_CPU],
                         *gpu = &b[CTUI_WM_TOP_BOX_GPU],
                         *mem = &b[CTUI_WM_TOP_BOX_MEM],
                         *dk = &b[CTUI_WM_TOP_BOX_DISKS],
                         *net = &b[CTUI_WM_TOP_BOX_NET],
                         *pr = &b[CTUI_WM_TOP_BOX_PROCS];
  ctui_wm_top_layout(60, 210, CTUI_WM_TOP_SHOW_ALL, 3, &sz, b);
  CTUI_TEST_ASSERT(
      cpu->rows == 21 && gpu->col == 140 && mem->cols == 88 &&
          ctui_wm_top_seam_line(b, CTUI_WM_TOP_SEAM_BAND) == 21 &&
          ctui_wm_top_seam_line(b, CTUI_WM_TOP_SEAM_GPU) == 140 &&
          ctui_wm_top_seam_line(b, CTUI_WM_TOP_SEAM_LEFT) == 88 &&
          ctui_wm_top_seam_line(b, CTUI_WM_TOP_SEAM_MEM) == 29 &&
          ctui_wm_top_seam_line(b, CTUI_WM_TOP_SEAM_DISKS) == 34,
      "none dragged: btop's places, the seams' lines between the boxes");
  CTUI_TEST_ASSERT(
      ctui_wm_top_seam_at(b, 20, 50) == CTUI_WM_TOP_SEAM_BAND &&
          ctui_wm_top_seam_at(b, 21, 150) == CTUI_WM_TOP_SEAM_BAND &&
          ctui_wm_top_seam_at(b, 10, 139) == CTUI_WM_TOP_SEAM_GPU &&
          ctui_wm_top_seam_at(b, 10, 140) == CTUI_WM_TOP_SEAM_GPU &&
          ctui_wm_top_seam_at(b, 40, 87) == CTUI_WM_TOP_SEAM_LEFT &&
          ctui_wm_top_seam_at(b, 40, 88) == CTUI_WM_TOP_SEAM_LEFT &&
          ctui_wm_top_seam_at(b, 28, 10) == CTUI_WM_TOP_SEAM_MEM &&
          ctui_wm_top_seam_at(b, 29, 10) == CTUI_WM_TOP_SEAM_MEM &&
          ctui_wm_top_seam_at(b, 34, 10) == CTUI_WM_TOP_SEAM_DISKS &&
          ctui_wm_top_seam_at(b, 30, 10) == -1 &&
          ctui_wm_top_seam_at(b, 28, 100) == -1 &&
          ctui_wm_top_seam_at(b, 10, 100) == -1,
      "a seam is the edge cells either side of it, over its own span");

  ctui_wm_top_seam_drag(&sz, b, 60, 210, CTUI_WM_TOP_SEAM_BAND, 30);
  ctui_wm_top_layout(60, 210, CTUI_WM_TOP_SHOW_ALL, 3, &sz, b);
  CTUI_TEST_ASSERT(
      cpu->rows == 30 && gpu->rows == 30 && mem->row == 30 && pr->row == 30 &&
          pr->rows == 30 && mem->rows == 8 && net->row + net->rows == 60,
      "the band dragged down: everything below follows (%d)", cpu->rows);
  ctui_wm_top_seam_drag(&sz, b, 60, 210, CTUI_WM_TOP_SEAM_GPU, 105);
  ctui_wm_top_seam_drag(&sz, b, 60, 210, CTUI_WM_TOP_SEAM_LEFT, 120);
  ctui_wm_top_layout(60, 210, CTUI_WM_TOP_SHOW_ALL, 3, &sz, b);
  CTUI_TEST_ASSERT(cpu->cols == 105 && gpu->col == 105 && gpu->cols == 105 &&
                       mem->cols == 120 && net->cols == 120 && pr->col == 120 &&
                       pr->cols == 90,
                   "the CPU | GPU and the left side | processes dragged");
  ctui_wm_top_seam_drag(&sz, b, 60, 210, CTUI_WM_TOP_SEAM_MEM, 42);
  ctui_wm_top_layout(60, 210, CTUI_WM_TOP_SHOW_ALL, 3, &sz, b);
  CTUI_TEST_ASSERT(mem->rows == 12 && dk->row == 42 && dk->rows == 5 &&
                       net->row == 47,
                   "memory taller: the disks keep theirs, the network gives");
  ctui_wm_top_seam_drag(&sz, b, 60, 210, CTUI_WM_TOP_SEAM_DISKS, 50);
  ctui_wm_top_layout(60, 210, CTUI_WM_TOP_SHOW_ALL, 3, &sz, b);
  CTUI_TEST_ASSERT(dk->rows == 8 && net->row == 50 && net->rows == 10,
                   "the disks dragged taller than they need");

  ctui_wm_top_layout(120, 420, CTUI_WM_TOP_SHOW_ALL, 3, &sz, b);
  CTUI_TEST_ASSERT(cpu->rows == 60 && gpu->col == 210 && pr->col == 240,
                   "a resize: the same proportions (%d %d %d)", cpu->rows,
                   gpu->col, pr->col);

  ctui_wm_top_seam_drag(&sz, b, 120, 420, CTUI_WM_TOP_SEAM_BAND, 119);
  ctui_wm_top_seam_drag(&sz, b, 120, 420, CTUI_WM_TOP_SEAM_LEFT, 0);
  ctui_wm_top_layout(60, 210, CTUI_WM_TOP_SHOW_ALL, 3, &sz, b);
  int fits = 1;
  for (int i = 0; i < CTUI_WM_TOP_BOXES; i++) {
    fits &= b[i].row + b[i].rows <= 60 && b[i].col + b[i].cols <= 210;
  }
  CTUI_TEST_ASSERT(fits && pr->rows >= 3 && net->rows >= 3 && net->cols >= 8,
                   "dragged to an edge: the other side keeps a box");

  ctui_wm_top_layout(60, 210, 1u << CTUI_WM_TOP_BOX_PROCS, 3, &sz, b);
  int none = 1;
  for (int s = 0; s < CTUI_WM_TOP_SEAMS; s++) {
    none &= ctui_wm_top_seam_line(b, s) < 0;
  }
  CTUI_TEST_ASSERT(none && pr->rows == 60 && pr->cols == 210,
                   "one box alone: no seams, the drags don't matter");
}

static const char *fake_user(unsigned uid, void *ctx) {
  (void)ctx;
  return uid == 0 ? "root" : uid == 1000 ? "me" : "zed";
}

static void process_rows(void) {
  CTUI_WM_TOP t;
  memset(&t, 0, sizeof t);
  CTUI_WM_TOP_PROC procs[5] = {
      {.pid = 1,
       .uid = 0,
       .cpu = 0.5,
       .rss = 900,
       .comm = "init",
       .cmdline = "/sbin/init"},
      {.pid = 20,
       .uid = 1000,
       .cpu = 30,
       .rss = 100,
       .comm = "zen",
       .cmdline = "/opt/zen/zen -contentproc"},
      {.pid = 30,
       .uid = 1000,
       .cpu = 30,
       .rss = 500,
       .comm = "kitty",
       .cmdline = "kitty"},
      {.pid = 40,
       .uid = 2000,
       .cpu = 90,
       .rss = 50,
       .comm = "Build",
       .cmdline = "make -j16"},
      {.pid = 50,
       .uid = 0,
       .cpu = -1,
       .rss = 10,
       .comm = "kworker",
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

  for (int i = 0; i < 5; i++) {
    procs[i].gpu_mem = -1; /* as the collector leaves them */
  }
  procs[3].on_gpu = 1;
  procs[1].on_gpu = 1;
  procs[1].gpu_mem = 2000;
  pl.sort = CTUI_WM_TOP_SORT_GPU;
  pl.desc = 1;
  ctui_wm_top_plist_build(&pl, &t);
  CTUI_TEST_ASSERT(procs[pl.rows[0]].pid == 20 && procs[pl.rows[1]].pid == 40,
                   "by GPU: its VRAM first, then on one at all");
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
  CTUI_TEST_ASSERT(
      ctui_wm_top_sort_parse("threads") == CTUI_WM_TOP_SORT_THREADS &&
          ctui_wm_top_sort_parse("x") == -1 &&
          !strcmp(ctui_wm_top_sort_name(CTUI_WM_TOP_SORT_IO), "io"),
      "sort names");
  ctui_wm_top_plist_free(&pl);
}

static void tree_rows(void) {
  CTUI_WM_TOP t;
  memset(&t, 0, sizeof t);
  /* sorted by pid, as the collector keeps them */
  CTUI_WM_TOP_PROC procs[] = {
      {.pid = 1,
       .ppid = 0,
       .cpu = 1,
       .rss = 10,
       .comm = "init",
       .cmdline = "init"},
      {.pid = 2,
       .ppid = 0,
       .cpu = 0,
       .rss = 0,
       .comm = "kthreadd",
       .cmdline = ""},
      {.pid = 10,
       .ppid = 1,
       .cpu = 2,
       .rss = 100,
       .comm = "shell",
       .cmdline = "zsh"},
      {.pid = 11,
       .ppid = 1,
       .cpu = 3,
       .rss = 200,
       .comm = "daemon",
       .cmdline = "d"},
      {.pid = 20,
       .ppid = 10,
       .cpu = 40,
       .rss = 1000,
       .comm = "make",
       .cmdline = "make"},
      {.pid = 30,
       .ppid = 2,
       .cpu = 0,
       .rss = 0,
       .comm = "kworker",
       .cmdline = ""},
      {.pid = 99,
       .ppid = 77,
       .cpu = 0,
       .rss = 5,
       .comm = "orphan",
       .cmdline = "o"},
  };
  for (int i = 0; i < 7; i++) {
    procs[i].start = (unsigned long long)procs[i].pid * 10;
  }
  t.procs = procs;
  t.nprocs = 7;
  CTUI_WM_TOP_PLIST pl;
  ctui_wm_top_plist_init(&pl, 1000, NULL, NULL);
  pl.sort = CTUI_WM_TOP_SORT_PID;
  pl.desc = 0;
  pl.tree = 1;
  ctui_wm_top_plist_build(&pl, &t);
  int want[] = {1, 10, 20, 11, 2, 30, 99}, depth[] = {0, 1, 2, 1, 0, 1, 0};
  int ok = pl.count == 7;
  for (int r = 0; ok && r < 7; r++) {
    ok = procs[pl.rows[r]].pid == want[r] && pl.info[r].depth == depth[r];
  }
  CTUI_TEST_ASSERT(ok, "the tree: children under parents, depth first, "
                       "an orphan its own root");
  char g[64];
  ctui_wm_top_plist_guides(&pl, 2, g, sizeof g);
  CTUI_TEST_ASSERT(
      !strcmp(g, "\xe2\x94\x82 \xe2\x94\x94\xe2\x94\x80\xe2\x94\x80 "),
      "guides: the parent's line goes on below, its own └─ (%s)", g);
  ctui_wm_top_plist_guides(&pl, 3, g, sizeof g);
  CTUI_TEST_ASSERT(!strcmp(g, "\xe2\x94\x94\xe2\x94\x80\xe2\x94\x80 "),
                   "the last child: └─ (%s)", g);
  ctui_wm_top_plist_guides(&pl, 0, g, sizeof g);
  CTUI_TEST_ASSERT(!strcmp(g, "\xe2\x96\xbe "), "a root with children: ▾ (%s)",
                   g);
  ctui_wm_top_plist_guides(&pl, 6, g, sizeof g);
  CTUI_TEST_ASSERT(!g[0], "a root without: nothing");
  CTUI_TEST_ASSERT(ctui_wm_top_plist_parent(&pl, 2) == 1 &&
                       ctui_wm_top_plist_parent(&pl, 3) == 0 &&
                       ctui_wm_top_plist_parent(&pl, 4) == -1,
                   "a row's parent row");

  ctui_wm_top_plist_select(&pl, &t, 3); /* daemon */
  CTUI_TEST_ASSERT(ctui_wm_top_plist_fold(&pl, &t, 1, 1) && pl.count == 6 &&
                       pl.info[1].folded && pl.info[1].cpu == 42 &&
                       pl.info[1].rss == 1100 && procs[pl.rows[2]].pid == 11 &&
                       pl.selected == 2,
                   "folded: its branch summed, the cursor kept on its process");
  ctui_wm_top_plist_guides(&pl, 1, g, sizeof g);
  CTUI_TEST_ASSERT(!strcmp(g, "\xe2\x94\x9c\xe2\x94\x80\xe2\x96\xb8 "),
                   "a folded branch: ▸ (%s)", g);
  CTUI_TEST_ASSERT(!ctui_wm_top_plist_fold(&pl, &t, 2, 1),
                   "a leaf doesn't fold");
  procs[2].cpu = 9; /* a tick later: still folded */
  ctui_wm_top_plist_build(&pl, &t);
  CTUI_TEST_ASSERT(pl.count == 6 && pl.info[1].folded && pl.info[1].cpu == 49,
                   "a fold kept across ticks, by pid and start");
  procs[2].start = 5; /* pid 10 is another process now */
  ctui_wm_top_plist_build(&pl, &t);
  CTUI_TEST_ASSERT(pl.count == 7 && pl.nfolds == 0,
                   "a reused pid isn't folded: the fold is dropped");
  procs[2].start = 100;
  ctui_wm_top_plist_fold(&pl, &t, 1, 1);
  CTUI_TEST_ASSERT(ctui_wm_top_plist_fold(&pl, &t, 1, 0) && pl.count == 7,
                   "unfolded");

  snprintf(pl.filter, sizeof pl.filter, "make");
  ctui_wm_top_plist_build(&pl, &t);
  CTUI_TEST_ASSERT(pl.count == 3 && procs[pl.rows[2]].pid == 20 &&
                       pl.info[2].match && !pl.info[0].match &&
                       !pl.info[1].match,
                   "a filter in the tree: the match and the branch above it");
  pl.filter[0] = '\0';
  pl.sort = CTUI_WM_TOP_SORT_CPU;
  pl.desc = 1;
  ctui_wm_top_plist_build(&pl, &t);
  CTUI_TEST_ASSERT(procs[pl.rows[0]].pid == 1 && procs[pl.rows[1]].pid == 10 &&
                       procs[pl.rows[3]].pid == 11,
                   "siblings in the sort's order (zsh 9 %% before d 3 %%)");
  pl.tree = 0;
  ctui_wm_top_plist_build(&pl, &t);
  ctui_wm_top_plist_guides(&pl, 0, g, sizeof g);
  CTUI_TEST_ASSERT(pl.count == 7 && procs[pl.rows[0]].pid == 20 && !g[0],
                   "flat again: no guides");
  ctui_wm_top_plist_free(&pl);
}

static void *idle_thread(void *arg) {
  (void)arg;
  pause();
  return NULL;
}

/* a child of two threads, waiting */
static pid_t child(void) {
  int fds[2];
  if (pipe(fds) != 0) {
    return -1;
  }
  pid_t pid = fork();
  if (pid == 0) {
    pthread_t th;
    pthread_create(&th, NULL, idle_thread, NULL);
    if (write(fds[1], "x", 1) != 1) {
      _exit(1);
    }
    pause();
    _exit(0);
  }
  char c;
  if (read(fds[0], &c, 1) != 1) {
    pid = -1;
  }
  close(fds[0]);
  close(fds[1]);
  return pid;
}

static int nice_of(pid_t pid, const char *tid) {
  char path[128], buf[1024];
  snprintf(path, sizeof path, "/proc/%d/task/%s/stat", pid, tid);
  FILE *f = fopen(path, "r");
  size_t n = f ? fread(buf, 1, sizeof buf - 1, f) : 0;
  if (f) {
    fclose(f);
  }
  buf[n] = '\0';
  CTUI_WM_TOP_PROC p = {0};
  return ctui_wm_top_parse_pid_stat(buf, &p) == 0 ? p.nice : -99;
}

static void actions(void) {
  pid_t pid = child();
  CTUI_TEST_ASSERT(pid > 0, "a child to act on");
  CTUI_WM_TOP t;
  ctui_wm_top_init(&t, NULL);
  ctui_wm_top_sample(&t, 0);
  const CTUI_WM_TOP_PROC *p = ctui_wm_top_proc(&t, pid);
#ifdef __SANITIZE_THREAD__
  int ok = p && p->threads >= 2; /* ThreadSanitizer adds threads of its own */
#else
  int ok = p && p->threads == 2;
#endif
  CTUI_TEST_ASSERT(ok, "found, two threads (%d)", p ? p->threads : -1);
  unsigned long long start = p ? p->start : 0;

  CTUI_TEST_ASSERT(ctui_wm_top_signal(NULL, pid, start + 1, SIGTERM) == ESRCH &&
                       kill(pid, 0) == 0,
                   "another start time: not that process, nothing sent");
  CTUI_TEST_ASSERT(ctui_wm_top_signal(NULL, 1, 0, SIGTERM) == EINVAL,
                   "never init");
  CTUI_TEST_ASSERT(ctui_wm_top_renice(NULL, pid, start, 7) == 0,
                   "a lower priority");
  char task[64], tids[2][16] = {"", ""};
  snprintf(task, sizeof task, "/proc/%d/task", pid);
  DIR *d = opendir(task);
  int n = 0;
  const struct dirent *e;
  while (d && (e = readdir(d))) {
    if (e->d_name[0] != '.' && n < 2) {
      snprintf(tids[n++], sizeof tids[0], "%s", e->d_name);
    }
  }
  if (d) {
    closedir(d);
  }
  CTUI_TEST_ASSERT(n == 2 && nice_of(pid, tids[0]) == 7 &&
                       nice_of(pid, tids[1]) == 7,
                   "on every thread, not just the main one");
  int floor = ctui_wm_top_nice_floor();
  int r = ctui_wm_top_renice(NULL, pid, start, -5);
  CTUI_TEST_ASSERT(floor <= -5 ? r == 0 : r == EACCES,
                   "a higher one only within RLIMIT_NICE (floor %d: %s)", floor,
                   ctui_wm_top_act_error(r));
  CTUI_TEST_ASSERT(ctui_wm_top_signal(NULL, pid, start, SIGTERM) == 0,
                   "TERM to the right process");
  int status = 0;
  CTUI_TEST_ASSERT(waitpid(pid, &status, 0) == pid && WIFSIGNALED(status) &&
                       WTERMSIG(status) == SIGTERM,
                   "it ended by it");
  CTUI_TEST_ASSERT(ctui_wm_top_signal(NULL, pid, start, SIGTERM) == ESRCH &&
                       ctui_wm_top_renice(NULL, pid, start, 5) == ESRCH,
                   "gone: said so");
  CTUI_TEST_ASSERT(!strcmp(ctui_wm_top_prio_name(5), "Below Normal") &&
                       !strcmp(ctui_wm_top_prio_name(-10), "High") &&
                       !strcmp(ctui_wm_top_prio_name(19), "Low") &&
                       !strcmp(ctui_wm_top_prio_name(0), "Normal"),
                   "Task Manager's names");
  ctui_wm_top_free(&t);
}

/* a fake NVML: one card, two processes (one known in both lists) */
static int f_ok(void) { return 0; }
static int f_count(unsigned int *n) {
  *n = 1;
  return 0;
}
static int f_handle(unsigned int i, CTUI_WM_TOP_NVML_DEV *d) {
  *d = (CTUI_WM_TOP_NVML_DEV)(size_t)(i + 1);
  return 0;
}
static int f_name(CTUI_WM_TOP_NVML_DEV d, char *out, unsigned int len) {
  (void)d;
  snprintf(out, len, "Fake RTX");
  return 0;
}
static int f_util(CTUI_WM_TOP_NVML_DEV d, CTUI_WM_TOP_NVML_UTIL *u) {
  (void)d;
  u->gpu = 33;
  u->memory = 12;
  return 0;
}
static int f_mem(CTUI_WM_TOP_NVML_DEV d, CTUI_WM_TOP_NVML_MEM *m) {
  (void)d;
  m->total = 8ull << 30;
  m->used = 1200ull << 20; /* with the reserved part */
  m->free = m->total - m->used;
  return 0;
}
static unsigned int g_mem2_version;
static int f_mem2(CTUI_WM_TOP_NVML_DEV d, CTUI_WM_TOP_NVML_MEM2 *m) {
  (void)d;
  g_mem2_version = m->version;
  m->total = 8ull << 30;
  m->reserved = 321ull << 20;
  m->used = 868ull << 20;
  return 0;
}
static int f_temp(CTUI_WM_TOP_NVML_DEV d, int sensor, unsigned int *c) {
  (void)d;
  *c = sensor == 0 ? 48 : 0;
  return 0;
}
static int f_power(CTUI_WM_TOP_NVML_DEV d, unsigned int *mw) {
  (void)d;
  *mw = 33940;
  return 0;
}
static int f_limit(CTUI_WM_TOP_NVML_DEV d, unsigned int *mw) {
  (void)d;
  *mw = 310000;
  return 0;
}
static int f_clock(CTUI_WM_TOP_NVML_DEV d, int type, unsigned int *mhz) {
  (void)d;
  *mhz = type == 0 ? 225 : 810;
  return 0;
}
static int f_nofan(CTUI_WM_TOP_NVML_DEV d, unsigned int *pct) {
  (void)d;
  (void)pct;
  return 3; /* NVML_ERROR_NOT_SUPPORTED */
}
static int f_gprocs(CTUI_WM_TOP_NVML_DEV d, unsigned int *n,
                    CTUI_WM_TOP_NVML_PROC *out) {
  (void)d;
  out[0] = (CTUI_WM_TOP_NVML_PROC){.pid = 1, .used = 64ull << 20};
  out[1] = (CTUI_WM_TOP_NVML_PROC){.pid = 300, .used = ~0ull};
  *n = 2;
  return 0;
}
static int f_cprocs(CTUI_WM_TOP_NVML_DEV d, unsigned int *n,
                    CTUI_WM_TOP_NVML_PROC *out) {
  (void)d;
  out[0] = (CTUI_WM_TOP_NVML_PROC){.pid = 1, .used = 1ull << 30};
  *n = 1;
  return 0;
}

static void gpus(void) {
  static const CTUI_WM_TOP_NVML fake = {.init = f_ok,
                                        .shutdown = f_ok,
                                        .count = f_count,
                                        .handle = f_handle,
                                        .name = f_name,
                                        .util = f_util,
                                        .mem = f_mem,
                                        .mem2 = f_mem2,
                                        .temp = f_temp,
                                        .power = f_power,
                                        .limit = f_limit,
                                        .clock = f_clock,
                                        .fan = f_nofan,
                                        .gprocs = f_gprocs,
                                        .cprocs = f_cprocs};
  /* put() writes under g_root: a root of its own there, the template
   * back afterwards for the fixture */
  char saved[sizeof g_root];
  memcpy(saved, g_root, sizeof saved);
  CTUI_TEST_ASSERT(mkdtemp(g_root) != NULL, "a scratch root for the GPUs");
  const char *root = g_root;
  /* one amdgpu card and a connector beside it */
  put("sys/class/drm/card0/device/gpu_busy_percent", "57\n");
  put("sys/class/drm/card0/device/mem_busy_percent", "20\n");
  put("sys/class/drm/card0/device/mem_info_vram_used", "1073741824\n");
  put("sys/class/drm/card0/device/mem_info_vram_total", "17179869184\n");
  put("sys/class/drm/card0/device/product_name", "Radeon Fake\n");
  put("sys/class/drm/card0/device/hwmon/hwmon4/temp1_input", "61000\n");
  put("sys/class/drm/card0/device/hwmon/hwmon4/power1_average", "45000000\n");
  put("sys/class/drm/card0/device/hwmon/hwmon4/power1_cap", "200000000\n");
  put("sys/class/drm/card0/device/hwmon/hwmon4/freq1_input", "2100000000\n");
  put("sys/class/drm/card0/device/hwmon/hwmon4/pwm1", "128\n");
  put("sys/class/drm/card0-DP-1/status", "connected\n");
  put("sys/class/drm/card1/device/vendor", "0x8086\n"); /* not amdgpu */

  CTUI_WM_TOP_GPUS g;
  memset(&g, 0, sizeof g);
  g.nvml = &fake;
  ctui_wm_top_gpus_sample(&g, root);
  const CTUI_WM_TOP_GPU *n = &g.gpu[0], *a = &g.gpu[1];
  CTUI_TEST_ASSERT(
      g.n == 2 && !strcmp(n->kind, "nvidia") && !strcmp(n->name, "Fake RTX") &&
          n->load == 33 && n->mem_load == 12 && n->temp_c == 48 &&
          near(n->power_w, 33.94) && n->power_limit_w == 310 &&
          n->clock_mhz == 225 && n->mem_clock_mhz == 810 && n->fan_pct == -1,
      "NVML: the card's numbers; no fan: unknown (%d cards)", g.n);
  CTUI_TEST_ASSERT(n->vram_used == 868ll << 20 && n->vram_total == 8ll << 30 &&
                       g_mem2_version ==
                           (unsigned)sizeof(CTUI_WM_TOP_NVML_MEM2) + (2u << 24),
                   "VRAM from the v2 call (the reserved part not \"used\", as "
                   "nvidia-smi), its version stamped");
  const CTUI_WM_TOP_GPU_PROC *p1 = ctui_wm_top_gpu_proc(&g, 1),
                             *p3 = ctui_wm_top_gpu_proc(&g, 300);
  CTUI_TEST_ASSERT(g.nprocs == 2 && p1 &&
                       p1->vram == (64ll << 20) + (1ll << 30) && p3 &&
                       p3->vram == -1 && !ctui_wm_top_gpu_proc(&g, 2),
                   "its processes: graphics and compute summed, \"not "
                   "available\" unknown");
  CTUI_TEST_ASSERT(!strcmp(a->kind, "amdgpu") &&
                       !strcmp(a->name, "Radeon Fake") && a->load == 57 &&
                       a->mem_load == 20 && a->vram_used == 1ll << 30 &&
                       a->vram_total == 16ll << 30 && near(a->temp_c, 61) &&
                       near(a->power_w, 45) && near(a->power_limit_w, 200) &&
                       a->clock_mhz == 2100 && a->fan_pct == 50,
                   "amdgpu over sysfs: its card (not the connector, not "
                   "the Intel one), hwmon's numbers");
  ctui_wm_top_gpus_sample(&g, root);
  CTUI_TEST_ASSERT(g.n == 2 && g.nprocs == 2, "a second look: the same");
  ctui_wm_top_gpus_free(&g);

  CTUI_WM_TOP_GPUS none;
  memset(&none, 0, sizeof none);
  ctui_wm_top_gpus_sample(&none, "/nonexistent-root");
  CTUI_TEST_ASSERT(none.n == 0 && none.nprocs == 0,
                   "no cards, no NVML under a root: none");

  /* the GPU box beside the CPU, a third */
  CTUI_WM_TOP_RECT b[CTUI_WM_TOP_BOXES];
  ctui_wm_top_layout(60, 210, CTUI_WM_TOP_SHOW_ALL, 3, NULL, b);
  CTUI_TEST_ASSERT(
      b[CTUI_WM_TOP_BOX_CPU].cols == 140 && b[CTUI_WM_TOP_BOX_GPU].col == 140 &&
          b[CTUI_WM_TOP_BOX_GPU].cols == 70 &&
          b[CTUI_WM_TOP_BOX_GPU].rows == b[CTUI_WM_TOP_BOX_CPU].rows,
      "the GPU beside the CPU: a third of the top band");
  ctui_wm_top_layout(
      60, 210, CTUI_WM_TOP_SHOW_ALL & ~(1u << CTUI_WM_TOP_BOX_CPU), 3, NULL, b);
  CTUI_TEST_ASSERT(!b[CTUI_WM_TOP_BOX_CPU].rows &&
                       b[CTUI_WM_TOP_BOX_GPU].col == 0 &&
                       b[CTUI_WM_TOP_BOX_GPU].cols == 210,
                   "the CPU off: the GPU takes the band");

  char rm[1100];
  snprintf(rm, sizeof rm, "rm -rf '%s'", root);
  CTUI_TEST_ASSERT(system(rm) == 0, "cleaned up");
  memcpy(g_root, saved, sizeof saved);
}

static void real_machine(void) {
  CTUI_WM_TOP t;
  ctui_wm_top_init(&t, NULL);
  ctui_wm_top_sample(&t, 0);
  const CTUI_WM_TOP_PROC *was = ctui_wm_top_proc(&t, getpid());
  long long ns0 = was ? was->run_ns : -1;
  /* a few ms of CPU between the two: the clock's ns must show them */
  struct timespec a, b;
  clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &a);
  volatile unsigned spin = 0;
  do {
    for (int i = 0; i < 100000; i++) {
      spin += (unsigned)i;
    }
    clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &b);
  } while ((b.tv_sec - a.tv_sec) * 1000000000LL + (b.tv_nsec - a.tv_nsec) <
           3000000);
  (void)spin; /* read once: used, for gcc's -Wunused-but-set-variable */
  ctui_wm_top_sample(&t, 100);
  const CTUI_WM_TOP_PROC *me = ctui_wm_top_proc(&t, getpid());
  const CTUI_WM_TOP_PROC *init = ctui_wm_top_proc(&t, 1);
  CTUI_TEST_ASSERT(me && ns0 >= 0 && me->run_ns >= ns0 + 3000000 &&
                       me->cpu == (double)(me->run_ns - ns0) / 1e7 / 0.1 &&
                       init && init->run_ns > 0,
                   "CPU time off the process clocks, in ns (this one's "
                   "%.3f %%; init's, another user's, read too)",
                   me ? me->cpu : -1.0);
  CTUI_TEST_ASSERT(t.cpu.ncores > 0 && t.cpu.total.pct >= 0 && t.mem.ok &&
                       t.mem.total > 0 && t.nprocs > 1,
                   "the real /proc reads (%d cores, %d processes)",
                   t.cpu.ncores, t.nprocs);
  CTUI_TEST_ASSERT(me && me->uid == getuid() && me->cpu >= 0 &&
                       strstr(me->cmdline, "top_test") && me->rss > 0,
                   "this test finds itself");
  ctui_wm_top_free(&t);
}

/* the graphs under the pointer (graphs.c) */
static void test_graphs(void) {
  CTUI_WM_TOP_GRAPH_SET s = {0};
  CTUI_WM_TOP_GRAPH a = {.kind = CTUI_WM_TOP_G_CPU,
                         .row = 2,
                         .col = 10,
                         .cols = 10,
                         .rows = 3,
                         .count = 4};
  CTUI_WM_TOP_GRAPH b = {.kind = CTUI_WM_TOP_G_CORE,
                         .index = 3,
                         .row = 0,
                         .col = 0,
                         .cols = 40,
                         .rows = 10,
                         .count = 100,
                         .big = 1};
  ctui_wm_top_graphs_add(&s, &a);
  CTUI_TEST_ASSERT(ctui_wm_top_graphs_at(&s, 2, 10, 0) == &s.g[0] &&
                       ctui_wm_top_graphs_at(&s, 4, 19, 0) == &s.g[0] &&
                       !ctui_wm_top_graphs_at(&s, 5, 10, 0) &&
                       !ctui_wm_top_graphs_at(&s, 2, 20, 0) &&
                       !ctui_wm_top_graphs_at(&s, 2, 10, 1),
                   "a graph found by its cells; not past them, nor as a big "
                   "one");
  ctui_wm_top_graphs_add(&s, &b);
  CTUI_TEST_ASSERT(ctui_wm_top_graphs_at(&s, 2, 12, 0) == &s.g[1] &&
                       ctui_wm_top_graphs_at(&s, 2, 12, 1) == &s.g[1],
                   "the one drawn last wins (the big window over the boxes)");

  CTUI_TEST_ASSERT(ctui_wm_top_graph_sample(&a, 19, -1, 0, 0) == 3 &&
                       ctui_wm_top_graph_sample(&a, 16, -1, 0, 0) == 0 &&
                       ctui_wm_top_graph_sample(&a, 15, -1, 0, 0) == -1,
                   "as text: a column a sample, the newest at the right");
  a.drawn = 1;
  /* 10 x 3 cells of 10 x 20 px: 100 x 60, a point every 6 px from x 98 */
  CTUI_TEST_ASSERT(ctui_wm_top_graph_sample(&a, 19, 100 + 98, 10, 20) == 3 &&
                       ctui_wm_top_graph_sample(&a, 19, 100 + 92, 10, 20) ==
                           2 &&
                       ctui_wm_top_graph_sample(&a, 19, -1, 10, 20) == 2 &&
                       ctui_wm_top_graph_sample(&a, 18, -1, 10, 20) == 1 &&
                       ctui_wm_top_graph_sample(&a, 10, 100, 10, 20) == -1,
                   "drawn: by the pixel (without one the cell's middle: "
                   "x 95, halfway, the older), on the look's spacing; the "
                   "frame none");
  a.span = 49; /* 98 / 49: every 2 px */
  CTUI_TEST_ASSERT(ctui_wm_top_graph_sample(&a, 19, 100 + 96, 10, 20) == 2,
                   "a big graph's span spaces them");
  CTUI_TEST_ASSERT(ctui_wm_top_graph_sample(&a, 19, -1, 0, 0) == 3,
                   "the cell size unknown: as text");

  char t[32];
  ctui_wm_top_ago(0, 2000, t, sizeof t);
  CTUI_TEST_ASSERT(!strcmp(t, "now"), "the newest: now");
  ctui_wm_top_ago(9, 2000, t, sizeof t);
  CTUI_TEST_ASSERT(!strcmp(t, "18 s ago"), "9 back at 2 s: %s", t);
  ctui_wm_top_ago(62, 2000, t, sizeof t);
  CTUI_TEST_ASSERT(!strcmp(t, "2:04 ago"), "62 back: %s", t);
}

int main(void) {
  ctui_log_init(E_ERR);
  parsers();
  history();
  arrangement();
  seams();
  process_rows();
  tree_rows();
  test_graphs();
  actions();
  gpus();
  fixture();
  real_machine();
  return ctui_test_summary();
}
