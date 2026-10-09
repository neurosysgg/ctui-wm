/* ctui-top's CPU box: /proc/stat's per-core ticks, each core's clock,
 * the CPU's hwmon chip, the load, uptime and pressure. */
#define _GNU_SOURCE
#include "sys/collect.h"

#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define NO_TEMP -300.0

int ctui_wm_top_parse_cpu_line(const char *line, CTUI_WM_TOP_CPU *c) {
  if (strncmp(line, "cpu", 3) != 0) {
    return -2;
  }
  int core = -1;
  const char *s = line + 3;
  if (*s >= '0' && *s <= '9') {
    char *end;
    core = (int)strtol(s, &end, 10);
    s = end;
  }
  if (*s != ' ') {
    return -2;
  }
  unsigned long long v[8] = {0};
  if (sscanf(s, "%llu %llu %llu %llu %llu %llu %llu %llu", &v[0], &v[1], &v[2],
             &v[3], &v[4], &v[5], &v[6], &v[7]) < 4) {
    return -2;
  }
  memset(c, 0, sizeof *c);
  c->user = v[0];
  c->nice = v[1];
  c->system = v[2];
  c->idle = v[3];
  c->iowait = v[4];
  c->irq = v[5];
  c->softirq = v[6];
  c->steal = v[7];
  c->pct = c->user_pct = c->system_pct = c->iowait_pct = -1;
  c->online = 1;
  c->temp_c = NO_TEMP;
  c->sensor = -1;
  return core;
}

static unsigned long long diff(unsigned long long prev,
                               unsigned long long cur) {
  return cur > prev ? cur - prev : 0;
}

void ctui_wm_top_cpu_rate(const CTUI_WM_TOP_CPU *prev, CTUI_WM_TOP_CPU *cur) {
  if (!prev->online || !cur->online) {
    return; /* back from offline: no tick to compare against yet */
  }
  /* the total is the fields' own differences summed, each at least 0:
   * iowait going backwards on its own (it does) doesn't shrink it */
  double user =
      (double)(diff(prev->user, cur->user) + diff(prev->nice, cur->nice));
  double system =
      (double)(diff(prev->system, cur->system) + diff(prev->irq, cur->irq) +
               diff(prev->softirq, cur->softirq));
  double iowait = (double)diff(prev->iowait, cur->iowait);
  double idle = (double)diff(prev->idle, cur->idle) + iowait;
  double busy = user + system + (double)diff(prev->steal, cur->steal);
  double total = busy + idle;
  if (total <= 0) {
    cur->pct = cur->user_pct = cur->system_pct = cur->iowait_pct = 0;
    return;
  }
  cur->pct = 100.0 * busy / total;
  cur->user_pct = 100.0 * user / total;
  cur->system_pct = 100.0 * system / total;
  cur->iowait_pct = 100.0 * iowait / total;
}

/* the hwmon chip that's the CPU's, looked up once: its folder and its
 * sensors' labels (hwmonN's number isn't stable across boots) */
static void scan_hwmon(CTUI_WM_TOP *t) {
  static const char *const chips[] = {"k10temp", "zenpower", "coretemp",
                                      "cpu_thermal", "acpitz"};
  CTUI_WM_TOP_CPUS *c = &t->cpu;
  t->hwmon_scanned = 1;
  c->chip[0] = '\0';
  c->nsensors = 0;
  char dir[512];
  snprintf(dir, sizeof dir, "%s/sys/class/hwmon", t->root);
  DIR *d = opendir(dir);
  if (!d) {
    return;
  }
  int best = (int)(sizeof chips / sizeof *chips);
  const struct dirent *e;
  while ((e = readdir(d))) {
    if (e->d_name[0] == '.') {
      continue;
    }
    char path[512], name[64];
    snprintf(path, sizeof path, "/sys/class/hwmon/%s/name", e->d_name);
    if (ctui_wm_top_read(t, path, name, sizeof name) <= 0) {
      continue;
    }
    name[strcspn(name, "\n")] = '\0';
    for (int i = 0; i < best; i++) {
      if (!strcmp(name, chips[i])) {
        best = i;
        snprintf(c->chip, sizeof c->chip, "%s", name);
        snprintf(t->hwmon_dir, sizeof t->hwmon_dir, "/sys/class/hwmon/%s",
                 e->d_name);
      }
    }
  }
  closedir(d);
  if (!c->chip[0]) {
    return;
  }
  for (int n = 1; n <= 64 && c->nsensors < CTUI_WM_TOP_SENSORS; n++) {
    char path[640], buf[64];
    snprintf(path, sizeof path, "%s/temp%d_input", t->hwmon_dir, n);
    if (ctui_wm_top_read(t, path, buf, sizeof buf) <= 0) {
      continue;
    }
    CTUI_WM_TOP_SENSOR *s = &c->sensors[c->nsensors++];
    s->input = n;
    s->core = -1;
    s->temp_c = NO_TEMP;
    snprintf(path, sizeof path, "%s/temp%d_label", t->hwmon_dir, n);
    if (ctui_wm_top_read(t, path, buf, sizeof buf) > 0) {
      buf[strcspn(buf, "\n")] = '\0';
      snprintf(s->label, sizeof s->label, "%s", buf);
    } else {
      snprintf(s->label, sizeof s->label, "temp%d", n);
    }
    if (!strncmp(s->label, "Core ", 5)) {
      s->core = atoi(s->label + 5);
    }
  }
}

static void read_temps(CTUI_WM_TOP *t) {
  CTUI_WM_TOP_CPUS *c = &t->cpu;
  c->package_c = NO_TEMP;
  int package = -1;
  for (int i = 0; i < c->nsensors; i++) {
    CTUI_WM_TOP_SENSOR *s = &c->sensors[i];
    char path[640], buf[64];
    snprintf(path, sizeof path, "%s/temp%d_input", t->hwmon_dir, s->input);
    s->temp_c = ctui_wm_top_read(t, path, buf, sizeof buf) > 0
                    ? strtol(buf, NULL, 10) / 1000.0
                    : NO_TEMP;
    /* Tdie is the real one where Tctl has an offset (some Zen 1) */
    int rank = !strcmp(s->label, "Tdie")          ? 3
               : !strcmp(s->label, "Tctl")        ? 2
               : !strncmp(s->label, "Package", 7) ? 2
                                                  : 0;
    if (s->temp_c > NO_TEMP && (package < 0 || rank > package)) {
      package = rank;
      c->package_c = s->temp_c;
    }
  }
}

/* each core's "Core K" sensor (coretemp), by its topology/core_id */
static void map_core_sensors(CTUI_WM_TOP *t) {
  CTUI_WM_TOP_CPUS *c = &t->cpu;
  for (int i = 0; i < c->ncores; i++) {
    c->cores[i].sensor = -1;
    char path[128], buf[32];
    snprintf(path, sizeof path,
             "/sys/devices/system/cpu/cpu%d/topology/core_id", i);
    if (ctui_wm_top_read(t, path, buf, sizeof buf) <= 0) {
      continue;
    }
    int id = atoi(buf);
    for (int k = 0; k < c->nsensors; k++) {
      if (c->sensors[k].core == id) {
        c->cores[i].sensor = k;
      }
    }
  }
}

static double psi_some10(const CTUI_WM_TOP *t, const char *what) {
  char path[64], buf[256];
  snprintf(path, sizeof path, "/proc/pressure/%s", what);
  if (ctui_wm_top_read(t, path, buf, sizeof buf) <= 0) {
    return -1;
  }
  const char *s = strstr(buf, "some avg10=");
  return s ? strtod(s + 11, NULL) : -1;
}

void ctui_wm_top_sample_cpu(CTUI_WM_TOP *t) {
  CTUI_WM_TOP_CPUS *c = &t->cpu;
  enum { CAP = 65536 }; /* 1024 cores' lines and then some */
  char *buf = malloc(CAP);
  if (!buf || ctui_wm_top_read(t, "/proc/stat", buf, CAP) < 0) {
    free(buf);
    return;
  }
  CTUI_WM_TOP_CPU total = {.pct = -1};
  CTUI_WM_TOP_CPU *cores = NULL;
  int ncores = 0;
  for (char *line = buf; line && *line;) {
    CTUI_WM_TOP_CPU v;
    int k = ctui_wm_top_parse_cpu_line(line, &v);
    if (k == -1) {
      total = v;
    } else if (k >= 0 && k < 4096) {
      if (k >= ncores) {
        CTUI_WM_TOP_CPU *g = realloc(cores, (size_t)(k + 1) * sizeof *g);
        if (!g) {
          break;
        }
        for (int i = ncores; i <= k; i++) {
          g[i] = (CTUI_WM_TOP_CPU){.pct = -1,
                                   .user_pct = -1,
                                   .system_pct = -1,
                                   .iowait_pct = -1,
                                   .temp_c = NO_TEMP,
                                   .sensor = -1};
        }
        cores = g;
        ncores = k + 1;
      }
      cores[k] = v;
    } else if (k == -2 && strncmp(line, "cpu", 3) != 0 && ncores) {
      break; /* the cpu lines come first */
    }
    line = strchr(line, '\n');
    line = line ? line + 1 : NULL;
  }
  free(buf);
  ctui_wm_top_cpu_rate(&c->total, &total);
  for (int i = 0; i < ncores && i < c->ncores; i++) {
    ctui_wm_top_cpu_rate(&c->cores[i], &cores[i]);
    cores[i].sensor = c->cores[i].sensor;
  }
  /* the core-to-sensor map is read again only when a core came or went */
  int remap = ncores != c->ncores || !t->hwmon_scanned;
  free(c->cores);
  c->cores = cores;
  c->ncores = ncores;
  c->total = total;
  if (!t->hwmon_scanned) {
    scan_hwmon(t);
  }
  if (remap) {
    map_core_sensors(t);
  }
  read_temps(t);
  c->total.temp_c = c->package_c;
  for (int i = 0; i < ncores; i++) {
    CTUI_WM_TOP_CPU *k = &cores[i];
    k->temp_c = k->sensor >= 0 ? c->sensors[k->sensor].temp_c : c->package_c;
    char path[128], f[32];
    snprintf(path, sizeof path,
             "/sys/devices/system/cpu/cpu%d/cpufreq/scaling_cur_freq", i);
    k->freq_mhz = k->online && ctui_wm_top_read(t, path, f, sizeof f) > 0
                      ? (int)(strtol(f, NULL, 10) / 1000)
                      : 0;
  }

  char lb[256];
  if (ctui_wm_top_read(t, "/proc/loadavg", lb, sizeof lb) > 0) {
    sscanf(lb, "%lf %lf %lf", &c->load[0], &c->load[1], &c->load[2]);
  }
  if (ctui_wm_top_read(t, "/proc/uptime", lb, sizeof lb) > 0) {
    c->uptime_s = strtod(lb, NULL);
  }
  c->psi_cpu = psi_some10(t, "cpu");
  c->psi_mem = psi_some10(t, "memory");
  c->psi_io = psi_some10(t, "io");
}
