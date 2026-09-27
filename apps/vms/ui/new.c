/* ctui-vms: a new machine, a form handed to virt-install (install.h) */
#define _GNU_SOURCE

#include "vms_internal.h"

#include "install.h"

#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <time.h>

static char g_new_name[128], g_new_iso[PATH_MAX], g_new_os[64];
static CTUI_ENTRY g_new_name_e = {.buf = g_new_name,
                                  .cap = sizeof g_new_name,
                                  .placeholder = "a name"};
static CTUI_ENTRY g_new_iso_e = {.buf = g_new_iso,
                                 .cap = sizeof g_new_iso,
                                 .placeholder = "an ISO file, or a URL"};
static CTUI_ENTRY g_new_os_e = {.buf = g_new_os,
                                .cap = sizeof g_new_os,
                                .placeholder = "detect"};
static const char *g_iso_labels[ISOS + 1]; /* their names, then "-" */
static const char *g_pool_opts[32];
static int g_pool_opt_count;
static const char *g_net_opts[34]; /* networks, then user, none */
static int g_net_opt_count, g_net_opt_user, g_net_opt_none;
static const char *const g_firmwares[] = {"UEFI", "BIOS"};

/* --- a new machine (install.h) --- */

typedef struct {
  char *path;
  time_t mtime;
} ISO;

static int iso_newer(const void *a, const void *b) {
  const ISO *x = a, *y = b;
  return x->mtime < y->mtime ? 1 : x->mtime > y->mtime ? -1 : 0;
}

/* the *.iso files in dir, into isos (up to cap) */
static void isos_in(const char *dir, ISO *isos, int *n, int cap) {
  DIR *d = opendir(dir);
  struct dirent *e;
  while (d && (e = readdir(d)) && *n < cap) {
    size_t l = strlen(e->d_name);
    if (l < 5 || strcasecmp(e->d_name + l - 4, ".iso")) {
      continue;
    }
    char path[PATH_MAX];
    struct stat st;
    snprintf(path, sizeof path, "%s/%s", dir, e->d_name);
    if (stat(path, &st) != 0 || !S_ISREG(st.st_mode)) {
      continue;
    }
    for (int i = 0; i < *n; i++) {
      if (!strcmp(isos[i].path, path)) {
        goto next; /* a pool on ~/Downloads */
      }
    }
    isos[*n].path = strdup(path);
    isos[*n].mtime = st.st_mtime;
    *n += isos[*n].path != NULL;
  next:;
  }
  if (d) {
    closedir(d);
  }
}

/* installers lying around: ~/Downloads, ~, the directory pools */
static void isos_scan(void) {
  for (int i = 0; i < g_iso_count; i++) {
    free(g_isos[i]);
  }
  g_iso_count = 0;
  ISO found[128];
  int n = 0;
  const char *home = getenv("HOME");
  char dir[PATH_MAX];
  if (home) {
    snprintf(dir, sizeof dir, "%s/Downloads", home);
    isos_in(dir, found, &n, 128);
    isos_in(home, found, &n, 128);
  }
  for (int i = 0; i < g_v.pool_count; i++) {
    const CTUI_WM_VMS_POOL *p = &g_v.pools[i];
    if (p->active && !strcmp(p->info.type, "dir") && p->info.path[0]) {
      isos_in(p->info.path, found, &n, 128);
    }
  }
  qsort(found, (size_t)n, sizeof *found, iso_newer);
  for (int i = 0; i < n; i++) {
    if (g_iso_count < ISOS) {
      g_isos[g_iso_count] = found[i].path;
      const char *slash = strrchr(found[i].path, '/');
      g_iso_labels[g_iso_count++] = slash ? slash + 1 : found[i].path;
    } else {
      free(found[i].path);
    }
  }
  g_iso_labels[g_iso_count] = "\xe2\x80\x94"; /* typed above */
}

/* "archlinux-2026.09.01-x86_64.iso" -> "archlinux" */
static void name_from_iso(const char *path, char *out, size_t cap) {
  const char *base = strrchr(path, '/');
  base = base ? base + 1 : path;
  size_t n = strcspn(base, "-_. ");
  snprintf(out, cap, "%.*s", (int)n, base);
}

/* the form into n; iso gets the installer with ~ expanded */
static void new_fill(CTUI_WM_VMS_NEW *n, char *iso, size_t cap) {
  const char *home = getenv("HOME");
  if (g_new_iso[0] == '~' && (g_new_iso[1] == '/' || !g_new_iso[1]) &&
      home) {
    snprintf(iso, cap, "%s%s", home, g_new_iso + 1);
  } else {
    snprintf(iso, cap, "%s", g_new_iso);
  }
  int net = g_new_rows[NEW_NET].value;
  *n = (CTUI_WM_VMS_NEW){
      .uri = g_v.uri,
      .name = g_new_name,
      .iso = iso,
      .os = g_new_os,
      .mem_mib = g_new_rows[NEW_MEM].value * 1024,
      .vcpus = g_new_rows[NEW_CPUS].value,
      .disk_gib = g_new_rows[NEW_DISK].value,
      .pool = g_pool_opt_count ? g_pool_opts[g_new_rows[NEW_POOL].value] : "",
      .uefi = g_new_rows[NEW_FIRMWARE].value == 0,
      .net = net == g_net_opt_user   ? CTUI_WM_VMS_NET_USER
             : net == g_net_opt_none ? CTUI_WM_VMS_NET_NONE
                                     : CTUI_WM_VMS_NET_NETWORK,
      .network = net < g_net_opt_user ? g_net_opts[net] : NULL,
  };
}

/* the command it would run, or what's missing: for the pane */
static void new_update(void) {
  CTUI_WM_VMS_NEW n;
  char iso[PATH_MAX];
  new_fill(&n, iso, sizeof iso);
  const char *why = ctui_wm_vms_new_check(&n);
  snprintf(g_new_err, sizeof g_new_err, "%s", why ? why : "");
  CTUI_WM_VMS_ARGV a;
  if (ctui_wm_vms_new_argv(&n, &a) != 0 ||
      ctui_wm_vms_argv_line(a.argv, g_new_cmd, sizeof g_new_cmd) != 0) {
    snprintf(g_new_cmd, sizeof g_new_cmd, "(too long)");
  }
  g_new_rows[NEW_POOL].disabled = n.disk_gib == 0 || !g_pool_opt_count;
}

static void new_close(void) {
  g_view = VIEW_VMS;
  ctui_wm_vms_table_bind();
}

void ctui_wm_vms_new_open(void) {
  if (!g_v.conn) {
    return;
  }
  ctui_wm_vms_refresh_nets(&g_v);
  ctui_wm_vms_refresh_pools(&g_v);
  isos_scan();
  unsigned long long mem_kib = 8ull << 20;
  int cpus = 4;
  ctui_wm_vms_node(&g_v, &mem_kib, &cpus);
  int mem_gib = (int)(mem_kib >> 20);
  mem_gib = mem_gib < 1 ? 1 : mem_gib;

  /* the active pools, "default" first; the largest free space bounds the
   * disk slider */
  g_pool_opt_count = 0;
  unsigned long long most = 0;
  for (int i = 0; i < g_v.pool_count && g_pool_opt_count < 32; i++) {
    const CTUI_WM_VMS_POOL *p = &g_v.pools[i];
    if (!p->active) {
      continue;
    }
    most = p->available > most ? p->available : most;
    if (!strcmp(p->name, "default") && g_pool_opt_count) {
      g_pool_opts[g_pool_opt_count++] = g_pool_opts[0];
      g_pool_opts[0] = p->name;
    } else {
      g_pool_opts[g_pool_opt_count++] = p->name;
    }
  }
  int disk_max = most ? (int)(most >> 30) : 1024;
  disk_max = disk_max > 4096 ? 4096 : disk_max < 8 ? 8 : disk_max;

  /* the networks, "default" first, then user networking and none */
  g_net_opt_count = 0;
  for (int i = 0; i < g_v.net_count && g_net_opt_count < 32; i++) {
    const char *name = g_v.nets[i].info.name;
    if (!strcmp(name, "default") && g_net_opt_count) {
      g_net_opts[g_net_opt_count++] = g_net_opts[0];
      g_net_opts[0] = name;
    } else {
      g_net_opts[g_net_opt_count++] = name;
    }
  }
  g_net_opt_user = g_net_opt_count;
  g_net_opts[g_net_opt_count++] = "user networking";
  g_net_opt_none = g_net_opt_count;
  g_net_opts[g_net_opt_count++] = "none";

  CTUI_FORM_ROW *r = g_new_rows;
  memset(g_new_rows, 0, sizeof g_new_rows);
  r[NEW_NAME] = (CTUI_FORM_ROW){.kind = CTUI_FORM_ENTRY, .label = "Name",
                                .entry = &g_new_name_e};
  r[NEW_ISO] = (CTUI_FORM_ROW){.kind = CTUI_FORM_ENTRY, .label = "Installer",
                               .entry = &g_new_iso_e};
  r[NEW_FOUND] = (CTUI_FORM_ROW){.kind = CTUI_FORM_CHOICE,
                                 .label = "  found",
                                 .options = g_iso_labels,
                                 .option_count = g_iso_count + 1,
                                 .value = g_iso_count,
                                 .disabled = !g_iso_count,
                                 .hint = g_iso_count ? NULL
                                                     : "no ISO in ~/Downloads, "
                                                       "~ or a pool"};
  r[NEW_OS] = (CTUI_FORM_ROW){.kind = CTUI_FORM_ENTRY, .label = "OS",
                              .entry = &g_new_os_e};
  r[NEW_GAP1] = (CTUI_FORM_ROW){.kind = CTUI_FORM_HEADING, .label = ""};
  r[NEW_MEM] = (CTUI_FORM_ROW){.kind = CTUI_FORM_SLIDER,
                               .label = "Memory",
                               .min = 1,
                               .max = mem_gib,
                               .value = mem_gib >= 8 ? 4 : (mem_gib + 1) / 2,
                               .hint = "GiB"};
  r[NEW_CPUS] = (CTUI_FORM_ROW){.kind = CTUI_FORM_SLIDER,
                                .label = "vCPUs",
                                .min = 1,
                                .max = cpus,
                                .value = cpus >= 4 ? 2 : 1};
  r[NEW_DISK] = (CTUI_FORM_ROW){.kind = CTUI_FORM_SLIDER,
                                .label = "Disk",
                                .min = 0,
                                .max = disk_max,
                                .step = 8,
                                .value = disk_max >= 32 ? 32 : disk_max,
                                .hint = "GiB (0: none)"};
  r[NEW_POOL] = (CTUI_FORM_ROW){.kind = CTUI_FORM_CHOICE,
                                .label = "  in pool",
                                .options = g_pool_opts,
                                .option_count = g_pool_opt_count,
                                .hint = g_pool_opt_count ? NULL
                                                         : "none active"};
  r[NEW_FIRMWARE] = (CTUI_FORM_ROW){.kind = CTUI_FORM_CHOICE,
                                    .label = "Firmware",
                                    .options = g_firmwares,
                                    .option_count = 2};
  r[NEW_NET] = (CTUI_FORM_ROW){.kind = CTUI_FORM_CHOICE,
                               .label = "Network",
                               .options = g_net_opts,
                               .option_count = g_net_opt_count,
                               .value = g_net_opt_user > 0 ? 0
                                                           : g_net_opt_user};
  r[NEW_GAP2] = (CTUI_FORM_ROW){.kind = CTUI_FORM_HEADING, .label = ""};
  r[NEW_CREATE] = (CTUI_FORM_ROW){.kind = CTUI_FORM_BUTTON,
                                  .label = "Create"};
  r[NEW_CANCEL] = (CTUI_FORM_ROW){.kind = CTUI_FORM_BUTTON,
                                  .label = "Cancel"};
  g_form.scroll = 0;
  ctui_form_focus(&g_form, 0);
  g_view = VIEW_NEW;
  ctui_wm_vms_table_bind();
  new_update();
}

static void new_create(void) {
  CTUI_WM_VMS_NEW n;
  char iso[PATH_MAX];
  new_fill(&n, iso, sizeof iso);
  const char *why = ctui_wm_vms_new_check(&n);
  struct stat st;
  if (!why && strstr(iso, "://") == NULL &&
      (stat(iso, &st) != 0 || !S_ISREG(st.st_mode))) {
    why = "no such installer file";
  }
  for (int i = 0; !why && i < g_v.count; i++) {
    why = strcmp(g_v.vms[i].name, n.name) ? NULL : "that name is taken";
  }
  CTUI_WM_VMS_ARGV a;
  if (!why && ctui_wm_vms_new_argv(&n, &a) != 0) {
    why = "its command came out too long";
  }
  int slot = why ? -1 : ctui_wm_vms_job_slot();
  if (!why && (slot < 0 || ctui_wm_vms_job_run(&g_jobs[slot], a.argv, n.name,
                                               CTUI_WM_VMS_INSTALL) != 0)) {
    why = "no helper process";
  }
  if (why) {
    ctui_wm_vms_status(1, "can't create %s: %s", n.name[0] ? n.name : "it",
                       why);
    return;
  }
  ctui_wm_vms_job_watch(slot);
  new_close();
  ctui_wm_vms_status(0, "creating %s: virt-install runs\xe2\x80\xa6", n.name);
}

/* virt-install is done: the machine runs its installer, shown */
void ctui_wm_vms_new_done(const CTUI_WM_VMS_JOB *j) {
  ctui_wm_vms_page_refresh();
  if (j->err[0]) {
    ctui_wm_vms_status(1, "can't create %s: %s", j->name, j->err);
    return;
  }
  for (int i = 0; i < g_v.count; i++) {
    if (!strcmp(g_v.vms[i].name, j->name)) {
      if (g_page == PAGE_VMS && g_view == VIEW_VMS) {
        ctui_table_select(&g_table, i);
        ctui_wm_vms_select_moved();
      }
      ctui_wm_vms_view(&g_v.vms[i]);
      break;
    }
  }
  ctui_wm_vms_status(0, "%s created: its installer runs, in its viewer",
                     j->name);
}

/* what a key or a click did to the form (the focused row's) */
void ctui_wm_vms_new_form_did(int what) {
  int row = g_form.focus;
  CTUI_FORM_ROW *found = &g_new_rows[NEW_FOUND];
  if (what == CTUI_FORM_CHANGED && row == NEW_FOUND &&
      found->value < g_iso_count) {
    const char *path = g_isos[found->value], *home = getenv("HOME");
    size_t hl = home ? strlen(home) : 0;
    char shown[PATH_MAX];
    if (hl > 1 && !strncmp(path, home, hl) && path[hl] == '/') {
      snprintf(shown, sizeof shown, "~%s", path + hl); /* new_fill expands */
      path = shown;
    }
    ctui_entry_set(&g_new_iso_e, path);
    if (!g_new_name[0]) {
      char name[64];
      name_from_iso(g_isos[found->value], name, sizeof name);
      ctui_entry_set(&g_new_name_e, name);
    }
  } else if (what == CTUI_FORM_CHANGED && row == NEW_ISO) {
    found->value = g_iso_count; /* typed: none of the found */
  } else if (what == CTUI_FORM_PRESSED) {
    if (row == NEW_CREATE) {
      new_create();
      return;
    }
    if (row == NEW_CANCEL) {
      new_close();
      return;
    }
    ctui_form_focus(&g_form, row + 1); /* Enter in an entry: the next */
  }
  new_update();
}

int ctui_wm_vms_new_key(const CTUI_KEYPRESS_EVENT_DATA *kp) {
  if (kp->type == CTUI_KEY_ESC) {
    new_close();
    return 1;
  }
  ctui_wm_vms_new_form_did(ctui_form_key(&g_form, kp));
  return 1;
}
