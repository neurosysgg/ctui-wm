/* ctui-top's CPU box: /proc/stat's per-core ticks, each core's clock,
 * the CPU's hwmon chip, the load, uptime and pressure. */
#define _GNU_SOURCE
#include "sys/collect.h"

#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define NO_TEMP -300.0

int ctui_wm_top_parse_cpu_line(const char *line, CTUI_WM_TOP_CPU *cpu) {
  if (strncmp(line, "cpu", 3) != 0) {
    return -2;
  }

  int core = -1;
  const char *text = line + 3;

  if (*text >= '0' && *text <= '9') {
    char *end;
    core = (int)strtol(text, &end, 10);
    text = end;
  }

  if (*text != ' ') {
    return -2;
  }

  unsigned long long ticks[8] = {0};
  if (sscanf(text, "%llu %llu %llu %llu %llu %llu %llu %llu", &ticks[0],
             &ticks[1], &ticks[2], &ticks[3], &ticks[4], &ticks[5], &ticks[6],
             &ticks[7]) < 4) {
    return -2;
  }

  memset(cpu, 0, sizeof *cpu);
  cpu->user = ticks[0];
  cpu->nice = ticks[1];
  cpu->system = ticks[2];
  cpu->idle = ticks[3];
  cpu->iowait = ticks[4];
  cpu->irq = ticks[5];
  cpu->softirq = ticks[6];
  cpu->steal = ticks[7];
  cpu->pct = cpu->user_pct = cpu->system_pct = cpu->iowait_pct = -1;
  cpu->online = 1;
  cpu->temp_c = NO_TEMP;
  cpu->sensor = -1;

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
static void scan_hwmon(CTUI_WM_TOP *top_state) {
  static const char *const chips[] = {"k10temp", "zenpower", "coretemp",
                                      "cpu_thermal", "acpitz"};
  CTUI_WM_TOP_CPUS *cpus = &top_state->cpu;

  top_state->hwmon_scanned = 1;
  cpus->chip[0] = '\0';
  cpus->nsensors = 0;
  char dir[512];
  snprintf(dir, sizeof dir, "%s/sys/class/hwmon", top_state->root);
  DIR *folder = opendir(dir);

  if (!folder) {
    return;
  }

  int best = (int)(sizeof chips / sizeof *chips);
  const struct dirent *entry;

  while ((entry = readdir(folder))) {
    if (entry->d_name[0] == '.') {
      continue;
    }

    char path[512];
    char name[64];

    snprintf(path, sizeof path, "/sys/class/hwmon/%s/name", entry->d_name);
    if (ctui_wm_top_read(top_state, path, name, sizeof name) <= 0) {
      continue;
    }

    name[strcspn(name, "\n")] = '\0';
    for (int i = 0; i < best; i++) {
      if (!strcmp(name, chips[i])) {
        best = i;
        snprintf(cpus->chip, sizeof cpus->chip, "%s", name);
        snprintf(top_state->hwmon_dir, sizeof top_state->hwmon_dir,
                 "/sys/class/hwmon/%s", entry->d_name);
      }
    }
  }

  closedir(folder);
  if (!cpus->chip[0]) {
    return;
  }

  for (int count = 1; count <= 64 && cpus->nsensors < CTUI_WM_TOP_SENSORS;
       count++) {
    char path[640];
    char buf[64];

    snprintf(path, sizeof path, "%s/temp%d_input", top_state->hwmon_dir, count);
    if (ctui_wm_top_read(top_state, path, buf, sizeof buf) <= 0) {
      continue;
    }

    CTUI_WM_TOP_SENSOR *sensor = &cpus->sensors[cpus->nsensors++];
    sensor->input = count;
    sensor->core = -1;
    sensor->temp_c = NO_TEMP;
    snprintf(path, sizeof path, "%s/temp%d_label", top_state->hwmon_dir, count);

    if (ctui_wm_top_read(top_state, path, buf, sizeof buf) > 0) {
      buf[strcspn(buf, "\n")] = '\0';
      snprintf(sensor->label, sizeof sensor->label, "%s", buf);
    }

    else {
      snprintf(sensor->label, sizeof sensor->label, "temp%d", count);
    }

    if (!strncmp(sensor->label, "Core ", 5)) {
      sensor->core = atoi(sensor->label + 5);
    }
  }
}

static void read_temps(CTUI_WM_TOP *top_state) {
  CTUI_WM_TOP_CPUS *cpus = &top_state->cpu;
  cpus->package_c = NO_TEMP;
  int package = -1;

  for (int i = 0; i < cpus->nsensors; i++) {
    CTUI_WM_TOP_SENSOR *sensor = &cpus->sensors[i];
    char path[640];
    char buf[64];

    snprintf(path, sizeof path, "%s/temp%d_input", top_state->hwmon_dir,
             sensor->input);
    sensor->temp_c = ctui_wm_top_read(top_state, path, buf, sizeof buf) > 0
                         ? strtol(buf, NULL, 10) / 1000.0
                         : NO_TEMP;
    /* Tdie is the real one where Tctl has an offset (some Zen 1) */
    int rank = !strcmp(sensor->label, "Tdie")          ? 3
               : !strcmp(sensor->label, "Tctl")        ? 2
               : !strncmp(sensor->label, "Package", 7) ? 2
                                                       : 0;

    if (sensor->temp_c > NO_TEMP && (package < 0 || rank > package)) {
      package = rank;
      cpus->package_c = sensor->temp_c;
    }
  }
}

/* each core's "Core K" sensor (coretemp), by its topology/core_id */
static void map_core_sensors(CTUI_WM_TOP *top_state) {
  CTUI_WM_TOP_CPUS *cpus = &top_state->cpu;
  for (int i = 0; i < cpus->ncores; i++) {
    cpus->cores[i].sensor = -1;
    char path[128];
    char buf[32];

    snprintf(path, sizeof path,
             "/sys/devices/system/cpu/cpu%d/topology/core_id", i);
    if (ctui_wm_top_read(top_state, path, buf, sizeof buf) <= 0) {
      continue;
    }

    int id = atoi(buf);
    for (int k = 0; k < cpus->nsensors; k++) {
      if (cpus->sensors[k].core == id) {
        cpus->cores[i].sensor = k;
      }
    }
  }
}

static double psi_some10(const CTUI_WM_TOP *top_state, const char *what) {
  char path[64];
  char buf[256];

  snprintf(path, sizeof path, "/proc/pressure/%s", what);
  if (ctui_wm_top_read(top_state, path, buf, sizeof buf) <= 0) {
    return -1;
  }

  const char *text = strstr(buf, "some avg10=");
  return text ? strtod(text + 11, NULL) : -1;
}

void ctui_wm_top_sample_cpu(CTUI_WM_TOP *top_state) {
  CTUI_WM_TOP_CPUS *cpus = &top_state->cpu;
  enum { CAP = 65536 }; /* 1024 cores' lines and then some */
  char *buf = malloc(CAP);

  if (!buf || ctui_wm_top_read(top_state, "/proc/stat", buf, CAP) < 0) {
    free(buf);
    return;
  }

  CTUI_WM_TOP_CPU total = {.pct = -1};
  CTUI_WM_TOP_CPU *cores = NULL;
  int ncores = 0;

  for (char *line = buf; line && *line;) {
    CTUI_WM_TOP_CPU top_cpu;
    int slot = ctui_wm_top_parse_cpu_line(line, &top_cpu);

    if (slot == -1) {
      total = top_cpu;
    }

    else if (slot >= 0 && slot < 4096) {
      if (slot >= ncores) {
        CTUI_WM_TOP_CPU *grown =
            realloc(cores, (size_t)(slot + 1) * sizeof *grown);
        if (!grown) {
          break;
        }

        for (int i = ncores; i <= slot; i++) {
          grown[i] = (CTUI_WM_TOP_CPU){.pct = -1,
                                       .user_pct = -1,
                                       .system_pct = -1,
                                       .iowait_pct = -1,
                                       .temp_c = NO_TEMP,
                                       .sensor = -1};
        }

        cores = grown;
        ncores = slot + 1;
      }

      cores[slot] = top_cpu;
    }

    else if (slot == -2 && strncmp(line, "cpu", 3) != 0 && ncores) {
      break; /* the cpu lines come first */
    }

    line = strchr(line, '\n');
    line = line ? line + 1 : NULL;
  }

  free(buf);
  ctui_wm_top_cpu_rate(&cpus->total, &total);

  for (int i = 0; i < ncores && i < cpus->ncores; i++) {
    ctui_wm_top_cpu_rate(&cpus->cores[i], &cores[i]);
    cores[i].sensor = cpus->cores[i].sensor;
  }

  /* the core-to-sensor map is read again only when a core came or went */
  int remap = ncores != cpus->ncores || !top_state->hwmon_scanned;
  free(cpus->cores);
  cpus->cores = cores;
  cpus->ncores = ncores;
  cpus->total = total;

  if (!top_state->hwmon_scanned) {
    scan_hwmon(top_state);
  }

  if (remap) {
    map_core_sensors(top_state);
  }

  read_temps(top_state);
  cpus->total.temp_c = cpus->package_c;

  for (int i = 0; i < ncores; i++) {
    CTUI_WM_TOP_CPU *core = &cores[i];
    core->temp_c = core->sensor >= 0 ? cpus->sensors[core->sensor].temp_c
                                     : cpus->package_c;
    char path[128];
    char freq_text[32];

    snprintf(path, sizeof path,
             "/sys/devices/system/cpu/cpu%d/cpufreq/scaling_cur_freq", i);
    core->freq_mhz =
        core->online && ctui_wm_top_read(top_state, path, freq_text,
                                         sizeof freq_text) > 0
            ? (int)(strtol(freq_text, NULL, 10) / 1000)
            : 0;
  }

  char load_text[256];
  if (ctui_wm_top_read(top_state, "/proc/loadavg", load_text,
                       sizeof load_text) > 0) {
    sscanf(load_text, "%lf %lf %lf", &cpus->load[0], &cpus->load[1],
           &cpus->load[2]);
  }

  if (ctui_wm_top_read(top_state, "/proc/uptime", load_text, sizeof load_text) >
      0) {
    cpus->uptime_s = strtod(load_text, NULL);
  }

  cpus->psi_cpu = psi_some10(top_state, "cpu");
  cpus->psi_mem = psi_some10(top_state, "memory");
  cpus->psi_io = psi_some10(top_state, "io");
}
