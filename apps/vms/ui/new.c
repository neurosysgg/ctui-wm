/* ctui-vms: a new machine, a form handed to virt-install (install.h) */
#define _GNU_SOURCE

#include "vms_internal.h"

#include "install.h"

#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <time.h>

static const char *const FIRMWARES[] = {"UEFI", "BIOS"};

/* --- a new machine (install.h) --- */

typedef struct {
  char *path;
  time_t mtime;
} ISO;

static int iso_newer(const void *a, const void *b) {
  const ISO *x = a, *y = b;
  return x->mtime < y->mtime   ? 1
         : x->mtime > y->mtime ? -1
                               : strcmp(x->path, y->path); /* copies */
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
static void isos_scan(VMS_UI *ui) {
  for (int i = 0; i < ui->inst.iso_count; i++) {
    free(ui->inst.isos[i]);
  }
  ui->inst.iso_count = 0;
  ISO found[128];
  int n = 0;
  const char *home = getenv("HOME");
  char dir[PATH_MAX];
  if (home) {
    snprintf(dir, sizeof dir, "%s/Downloads", home);
    isos_in(dir, found, &n, 128);
    isos_in(home, found, &n, 128);
  }
  for (int i = 0; i < ui->v.pool_count; i++) {
    const CTUI_WM_VMS_POOL *p = &ui->v.pools[i];
    if (p->active && !strcmp(p->info.type, "dir") && p->info.path[0]) {
      isos_in(p->info.path, found, &n, 128);
    }
  }
  qsort(found, (size_t)n, sizeof *found, iso_newer);
  for (int i = 0; i < n; i++) {
    if (ui->inst.iso_count < ISOS) {
      ui->inst.isos[ui->inst.iso_count] = found[i].path;
      const char *slash = strrchr(found[i].path, '/');
      ui->inst.iso_labels[ui->inst.iso_count++] =
          slash ? slash + 1 : found[i].path;
    } else {
      free(found[i].path);
    }
  }
  ui->inst.iso_labels[ui->inst.iso_count] = "\xe2\x80\x94"; /* typed above */
}

/* "archlinux-2026.09.01-x86_64.iso" -> "archlinux" */
static void name_from_iso(const char *path, char *out, size_t cap) {
  const char *base = strrchr(path, '/');
  base = base ? base + 1 : path;
  size_t n = strcspn(base, "-_. ");
  snprintf(out, cap, "%.*s", (int)n, base);
}

/* the form into n; iso gets the installer with ~ expanded */
static void new_fill(VMS_UI *ui, CTUI_WM_VMS_NEW *n, char *iso, size_t cap) {
  const char *home = getenv("HOME");
  if (ui->inst.iso[0] == '~' && (ui->inst.iso[1] == '/' || !ui->inst.iso[1]) &&
      home) {
    snprintf(iso, cap, "%s%s", home, ui->inst.iso + 1);
  } else {
    snprintf(iso, cap, "%s", ui->inst.iso);
  }
  int net = ui->inst.rows[NEW_NET].value;
  *n = (CTUI_WM_VMS_NEW){
      .uri = ui->v.uri,
      .name = ui->inst.name,
      .iso = iso,
      .os = ui->inst.os,
      .mem_mib = ui->inst.rows[NEW_MEM].value * 1024,
      .vcpus = ui->inst.rows[NEW_CPUS].value,
      .disk_gib = ui->inst.rows[NEW_DISK].value,
      .pool = ui->inst.pool_opt_count
                  ? ui->inst.pool_opts[ui->inst.rows[NEW_POOL].value]
                  : "",
      .uefi = ui->inst.rows[NEW_FIRMWARE].value == 0,
      .net = net == ui->inst.net_opt_user   ? CTUI_WM_VMS_NET_USER
             : net == ui->inst.net_opt_none ? CTUI_WM_VMS_NET_NONE
                                            : CTUI_WM_VMS_NET_NETWORK,
      .network = net < ui->inst.net_opt_user ? ui->inst.net_opts[net] : NULL,
  };
}

/* the command it would run, or what's missing: for the pane */
static void new_update(VMS_UI *ui) {
  CTUI_WM_VMS_NEW n;
  char iso[PATH_MAX];
  new_fill(ui, &n, iso, sizeof iso);
  const char *why = ctui_wm_vms_new_check(&n);
  snprintf(ui->inst.err, sizeof ui->inst.err, "%s", why ? why : "");
  CTUI_WM_VMS_ARGV a;
  if (ctui_wm_vms_new_argv(&n, &a) != 0 ||
      ctui_wm_vms_argv_line(a.argv, ui->inst.cmd, sizeof ui->inst.cmd) != 0) {
    snprintf(ui->inst.cmd, sizeof ui->inst.cmd, "(too long)");
  }
  ui->inst.rows[NEW_POOL].disabled =
      n.disk_gib == 0 || !ui->inst.pool_opt_count;
}

static void new_close(VMS_UI *ui) {
  ui->view = VIEW_VMS;
  ctui_wm_vms_table_bind(ui);
}

void ctui_wm_vms_new_open(VMS_UI *ui) {
  if (!ui->v.conn) {
    return;
  }
  ctui_wm_vms_refresh_nets(&ui->v);
  ctui_wm_vms_refresh_pools(&ui->v);
  isos_scan(ui);
  unsigned long long mem_kib = 8ull << 20;
  int cpus = 4;
  ctui_wm_vms_node(&ui->v, &mem_kib, &cpus);
  int mem_gib = (int)(mem_kib >> 20);
  mem_gib = mem_gib < 1 ? 1 : mem_gib;

  /* the active pools, "default" first; the largest free space bounds the
   * disk slider */
  ui->inst.pool_opt_count = 0;
  unsigned long long most = 0;
  for (int i = 0; i < ui->v.pool_count && ui->inst.pool_opt_count < 32; i++) {
    const CTUI_WM_VMS_POOL *p = &ui->v.pools[i];
    if (!p->active) {
      continue;
    }
    most = p->available > most ? p->available : most;
    if (!strcmp(p->name, "default") && ui->inst.pool_opt_count) {
      ui->inst.pool_opts[ui->inst.pool_opt_count++] = ui->inst.pool_opts[0];
      ui->inst.pool_opts[0] = p->name;
    } else {
      ui->inst.pool_opts[ui->inst.pool_opt_count++] = p->name;
    }
  }
  int disk_max = most ? (int)(most >> 30) : 1024;
  disk_max = disk_max > 4096 ? 4096 : disk_max < 8 ? 8 : disk_max;

  /* the networks, "default" first, then user networking and none */
  ui->inst.net_opt_count = 0;
  for (int i = 0; i < ui->v.net_count && ui->inst.net_opt_count < 32; i++) {
    const char *name = ui->v.nets[i].info.name;
    if (!strcmp(name, "default") && ui->inst.net_opt_count) {
      ui->inst.net_opts[ui->inst.net_opt_count++] = ui->inst.net_opts[0];
      ui->inst.net_opts[0] = name;
    } else {
      ui->inst.net_opts[ui->inst.net_opt_count++] = name;
    }
  }
  ui->inst.net_opt_user = ui->inst.net_opt_count;
  ui->inst.net_opts[ui->inst.net_opt_count++] = "user networking";
  ui->inst.net_opt_none = ui->inst.net_opt_count;
  ui->inst.net_opts[ui->inst.net_opt_count++] = "none";

  CTUI_FORM_ROW *r = ui->inst.rows;
  memset(ui->inst.rows, 0, sizeof ui->inst.rows);
  r[NEW_NAME] = (CTUI_FORM_ROW){
      .kind = CTUI_FORM_ENTRY, .label = "Name", .entry = &ui->inst.name_e};
  r[NEW_ISO] = (CTUI_FORM_ROW){
      .kind = CTUI_FORM_ENTRY, .label = "Installer", .entry = &ui->inst.iso_e};
  r[NEW_FOUND] =
      (CTUI_FORM_ROW){.kind = CTUI_FORM_CHOICE,
                      .label = "  found",
                      .options = ui->inst.iso_labels,
                      .option_count = ui->inst.iso_count + 1,
                      .value = ui->inst.iso_count,
                      .disabled = !ui->inst.iso_count,
                      .hint = ui->inst.iso_count ? NULL
                                                 : "no ISO in ~/Downloads, "
                                                   "~ or a pool"};
  r[NEW_OS] = (CTUI_FORM_ROW){
      .kind = CTUI_FORM_ENTRY, .label = "OS", .entry = &ui->inst.os_e};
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
  r[NEW_POOL] =
      (CTUI_FORM_ROW){.kind = CTUI_FORM_CHOICE,
                      .label = "  in pool",
                      .options = ui->inst.pool_opts,
                      .option_count = ui->inst.pool_opt_count,
                      .hint = ui->inst.pool_opt_count ? NULL : "none active"};
  r[NEW_FIRMWARE] = (CTUI_FORM_ROW){.kind = CTUI_FORM_CHOICE,
                                    .label = "Firmware",
                                    .options = FIRMWARES,
                                    .option_count = 2};
  r[NEW_NET] = (CTUI_FORM_ROW){
      .kind = CTUI_FORM_CHOICE,
      .label = "Network",
      .options = ui->inst.net_opts,
      .option_count = ui->inst.net_opt_count,
      .value = ui->inst.net_opt_user > 0 ? 0 : ui->inst.net_opt_user};
  r[NEW_GAP2] = (CTUI_FORM_ROW){.kind = CTUI_FORM_HEADING, .label = ""};
  r[NEW_CREATE] = (CTUI_FORM_ROW){.kind = CTUI_FORM_BUTTON, .label = "Create"};
  r[NEW_CANCEL] = (CTUI_FORM_ROW){.kind = CTUI_FORM_BUTTON, .label = "Cancel"};
  ui->inst.form.scroll = 0;
  ctui_form_focus(&ui->inst.form, 0);
  ui->view = VIEW_NEW;
  ctui_wm_vms_table_bind(ui);
  new_update(ui);
}

static void new_create(VMS_UI *ui) {
  CTUI_WM_VMS_NEW n;
  char iso[PATH_MAX];
  new_fill(ui, &n, iso, sizeof iso);
  const char *why = ctui_wm_vms_new_check(&n);
  struct stat st;
  if (!why && strstr(iso, "://") == NULL &&
      (stat(iso, &st) != 0 || !S_ISREG(st.st_mode))) {
    why = "no such installer file";
  }
  for (int i = 0; !why && i < ui->v.count; i++) {
    why = strcmp(ui->v.vms[i].name, n.name) ? NULL : "that name is taken";
  }
  CTUI_WM_VMS_ARGV a;
  if (!why && ctui_wm_vms_new_argv(&n, &a) != 0) {
    why = "its command came out too long";
  }
  int slot = why ? -1 : ctui_wm_vms_job_slot(ui);
  char cant[160];
  if (!why && slot < 0) {
    why = "no helper process";
  } else if (!why && ctui_wm_vms_job_run(&ui->jobs[slot], a.argv, n.name,
                                         CTUI_WM_VMS_INSTALL) != 0) {
    snprintf(cant, sizeof cant, "can't run %s: %s", a.argv[0], strerror(errno));
    why = cant;
  }
  if (why) {
    ctui_wm_vms_status(ui, 1, "can't create %s: %s", n.name[0] ? n.name : "it",
                       why);
    return;
  }
  ctui_wm_vms_job_watch(ui, slot);
  new_close(ui);
  ctui_wm_vms_status(ui, 0, "creating %s: virt-install runs\xe2\x80\xa6",
                     n.name);
}

/* virt-install is done: the machine runs its installer, shown */
void ctui_wm_vms_new_done(VMS_UI *ui, const CTUI_WM_VMS_JOB *j) {
  ctui_wm_vms_page_refresh(ui);
  if (j->err[0]) {
    ctui_wm_vms_status(ui, 1, "can't create %s: %s", j->name, j->err);
    return;
  }
  for (int i = 0; i < ui->v.count; i++) {
    if (!strcmp(ui->v.vms[i].name, j->name)) {
      if (ui->page == PAGE_VMS && ui->view == VIEW_VMS) {
        ctui_table_select(&ui->table, i);
        ctui_wm_vms_select_moved(ui);
      }
      ctui_wm_vms_view(ui, &ui->v.vms[i]);
      break;
    }
  }
  ctui_wm_vms_status(ui, 0, "%s created: its installer runs, in its viewer",
                     j->name);
}

/* what a key or a click did to the form (the focused row's) */
void ctui_wm_vms_new_form_did(VMS_UI *ui, int what) {
  int row = ui->inst.form.focus;
  CTUI_FORM_ROW *found = &ui->inst.rows[NEW_FOUND];
  if (what == CTUI_FORM_CHANGED && row == NEW_FOUND &&
      found->value < ui->inst.iso_count) {
    const char *path = ui->inst.isos[found->value], *home = getenv("HOME");
    size_t hl = home ? strlen(home) : 0;
    char shown[PATH_MAX];
    if (hl > 1 && !strncmp(path, home, hl) && path[hl] == '/') {
      snprintf(shown, sizeof shown, "~%s", path + hl); /* new_fill expands */
      path = shown;
    }
    ctui_entry_set(&ui->inst.iso_e, path);
    if (!ui->inst.name[0]) {
      char name[64];
      name_from_iso(ui->inst.isos[found->value], name, sizeof name);
      ctui_entry_set(&ui->inst.name_e, name);
    }
  } else if (what == CTUI_FORM_CHANGED && row == NEW_ISO) {
    found->value = ui->inst.iso_count; /* typed: none of the found */
  } else if (what == CTUI_FORM_PRESSED) {
    if (row == NEW_CREATE) {
      new_create(ui);
      return;
    }
    if (row == NEW_CANCEL) {
      new_close(ui);
      return;
    }
    ctui_form_focus(&ui->inst.form, row + 1); /* Enter in an entry: the next */
  }
  new_update(ui);
}

int ctui_wm_vms_new_key(VMS_UI *ui, const CTUI_KEYPRESS_EVENT_DATA *kp) {
  if (kp->type == CTUI_KEY_ESC && !ctui_form_list_open(&ui->inst.form)) {
    new_close(ui);
    return 1;
  }
  ctui_wm_vms_new_form_did(ui, ctui_form_key(&ui->inst.form, kp));
  return 1;
}
