/* ctui-vms: the networks and storage pages -- their actions, new
 * networks, pools and volumes, a pool's volumes */
#define _GNU_SOURCE

#include "vms_internal.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char *const NET_MODES[] = {"NAT: reaches out through the host",
                                        "isolated: host and machines only"};
static const char *const VOL_FORMATS[] = {"qcow2", "raw"};

/* --- networks and storage pools --- */

CTUI_WM_VMS_NET *ctui_wm_vms_net_selected(VMS_UI *ui) {
  return ui->page == PAGE_NETS && ui->net.table.selected >= 0 &&
                 ui->net.table.selected < ui->v.net_count
             ? &ui->v.nets[ui->net.table.selected]
             : NULL;
}

CTUI_WM_VMS_POOL *ctui_wm_vms_pool_selected(VMS_UI *ui) {
  return ui->page == PAGE_POOLS && ui->pool.table.selected >= 0 &&
                 ui->pool.table.selected < ui->v.pool_count
             ? &ui->v.pools[ui->pool.table.selected]
             : NULL;
}

/* the running machines with an interface on the selected network */
void ctui_wm_vms_net_users(VMS_UI *ui) {
  ui->net.users[0] = '\0';
  ui->net.user_count = 0;
  const CTUI_WM_VMS_NET *vms_net = ctui_wm_vms_net_selected(ui);

  for (int i = 0; vms_net && i < ui->v.count; i++) {
    CTUI_WM_VMS_DETAILS details;
    if (!ctui_wm_vms_active(&ui->v.vms[i]) ||
        ctui_wm_vms_details(&ui->v, i, &details) != 0) {
      continue;
    }

    for (int k = 0; k < details.nic_count && k < CTUI_WM_VMS_NICS; k++) {
      if (!strcmp(details.nics[k].source, vms_net->info.name)) {
        size_t len = strlen(ui->net.users);
        snprintf(ui->net.users + len, sizeof ui->net.users - len, "%s%s",
                 len ? ", " : "", ui->v.vms[i].name);
        ui->net.user_count++;
        break;
      }
    }
  }
}

void ctui_wm_vms_nets_sync(VMS_UI *ui) {
  ui->net.table.count = ui->v.net_count;
  int at = ui->net.sel[0] ? ctui_wm_vms_net_find(&ui->v, ui->net.sel) : -1;
  ctui_table_select(&ui->net.table, at >= 0 ? at : ui->net.table.selected);
  CTUI_WM_VMS_NET *vms_net = ctui_wm_vms_net_selected(ui);

  snprintf(ui->net.sel, sizeof ui->net.sel, "%s", vms_net ? vms_net->uuid : "");
  ctui_wm_vms_net_users(ui);
}

void ctui_wm_vms_pools_sync(VMS_UI *ui) {
  ui->pool.table.count = ui->v.pool_count;
  int at = ui->pool.sel[0] ? ctui_wm_vms_pool_find(&ui->v, ui->pool.sel) : -1;
  ctui_table_select(&ui->pool.table, at >= 0 ? at : ui->pool.table.selected);
  CTUI_WM_VMS_POOL *vms_pool = ctui_wm_vms_pool_selected(ui);

  snprintf(ui->pool.sel, sizeof ui->pool.sel, "%s",
           vms_pool ? vms_pool->uuid : "");
}

void ctui_wm_vms_page_set(VMS_UI *ui, int page) {
  ui->page = (page + PAGES) % PAGES;
  ui->oview = OVIEW_LIST;
  ui->status[0] = '\0';
  ctui_wm_vms_table_bind(ui);
  ctui_wm_vms_page_refresh(ui);
}

/* the page's object: its uuid and name, 0; -1 if none is selected */
int ctui_wm_vms_obj_selected(VMS_UI *ui, const char **uuid, const char **name,
                             int *active_, int *autostart) {
  CTUI_WM_VMS_NET *net = ctui_wm_vms_net_selected(ui);
  CTUI_WM_VMS_POOL *pool = ctui_wm_vms_pool_selected(ui);

  if (net) {
    *uuid = net->uuid;
    *name = net->info.name;
    *active_ = net->active;
    *autostart = net->autostart;

    return 0;
  }

  if (pool) {
    *uuid = pool->uuid;
    *name = pool->name;
    *active_ = pool->active;
    *autostart = pool->autostart;

    return 0;
  }

  return -1;
}

/* start, stop, autostart, refresh on the page's object (a network's action,
 * shifted to the pool's on the storage page) */
void ctui_wm_vms_obj_act(VMS_UI *ui, CTUI_WM_VMS_ACTION net_action) {
  const char *uuid;
  const char *name;
  int on;
  int autostart;

  if (ctui_wm_vms_obj_selected(ui, &uuid, &name, &on, &autostart) != 0) {
    return;
  }

  CTUI_WM_VMS_ACTION action =
      ui->page == PAGE_POOLS
          ? (CTUI_WM_VMS_ACTION)(net_action - CTUI_WM_VMS_NET_START +
                                 CTUI_WM_VMS_POOL_START)
          : net_action;
  ctui_wm_vms_job_go(ui, uuid, name, action, NULL, NULL);
}

void ctui_wm_vms_obj_stop_ask(VMS_UI *ui) {
  const char *uuid;
  const char *name;
  int on;
  int autostart;

  if (ctui_wm_vms_obj_selected(ui, &uuid, &name, &on, &autostart) != 0) {
    return;
  }

  if (!on) {
    ctui_wm_vms_status(ui, 1, "%s isn't running", name);
    return;
  }

  if (ui->page == PAGE_NETS) {
    snprintf(ui->dlg.title, sizeof ui->dlg.title, "Stop network %s?", name);
    if (ui->net.user_count) {
      snprintf(ui->dlg.text, sizeof ui->dlg.text,
               "%s %s on it and lose%s the network (their interfaces stay "
               "cut off until they restart).",
               ui->net.users, ui->net.user_count == 1 ? "runs" : "run",
               ui->net.user_count == 1 ? "s" : "");
    }

    else {
      snprintf(ui->dlg.text, sizeof ui->dlg.text,
               "No running machine uses it. Machines on it can't start "
               "until it runs again.");
    }
  }

  else {
    snprintf(ui->dlg.title, sizeof ui->dlg.title, "Stop pool %s?", name);
    snprintf(ui->dlg.text, sizeof ui->dlg.text,
             "Its volumes can't be listed or made while it's stopped; "
             "machines using its files keep running.");
  }

  ui->dlg.box.buttons[0] = "Stop";
  ui->dlg.box.buttons[1] = "Cancel";
  ui->dlg.box.button_count = 2;
  ui->dlg.box.width = 0;
  ctui_wm_vms_dialog_open(ui, DLG_OBJ_STOP, uuid, 1);
}

void ctui_wm_vms_obj_menu_open(VMS_UI *ui) {
  const char *uuid;
  const char *name;
  int on;
  int autostart;

  if (ctui_wm_vms_obj_selected(ui, &uuid, &name, &on, &autostart) != 0) {
    return;
  }

  snprintf(ui->dlg.title, sizeof ui->dlg.title, "%s %s \xc2\xb7 %s",
           ui->page == PAGE_NETS ? "network" : "pool", name,
           on ? "active" : "inactive");
  ui->dlg.text[0] = '\0';
  ui->dlg.box.button_count = 0;
  ctui_wm_vms_menu_add(ui, on ? "Stop" : "Start",
                       on ? CTUI_WM_VMS_NET_STOP : CTUI_WM_VMS_NET_START);
  ctui_wm_vms_menu_add(ui, autostart ? "Autostart off" : "Autostart on",
                       autostart ? CTUI_WM_VMS_NET_AUTOSTART_OFF
                                 : CTUI_WM_VMS_NET_AUTOSTART_ON);

  if (ui->page == PAGE_POOLS && on) {
    ctui_wm_vms_menu_add(ui, "Volumes", ACT_VOLS);
  }

  ctui_wm_vms_menu_add(ui, "Edit XML", ACT_EDIT);
  ctui_wm_vms_menu_add(ui, "Delete", ACT_OBJ_DELETE);
  ctui_wm_vms_menu_add(ui, "Cancel", ACT_CANCEL);
  ui->dlg.box.width = 56;
  ctui_wm_vms_dialog_open(ui, DLG_OBJ_MENU, uuid, 0);
}

void ctui_wm_vms_obj_dialog_done(VMS_UI *ui, int pick) {
  if (pick < 0) {
    return;
  }

  if (ui->dlg.mode == DLG_OBJ_STOP) {
    if (pick == 0) {
      ctui_wm_vms_obj_act(ui, CTUI_WM_VMS_NET_STOP);
    }

    return;
  }

  if (ui->dlg.mode == DLG_OBJ_DELETE) {
    const char *uuid;
    const char *name;
    int on;
    int autostart;

    if (pick == 0 &&
        ctui_wm_vms_obj_selected(ui, &uuid, &name, &on, &autostart) == 0) {
      ctui_wm_vms_job_go(ui, uuid, name,
                         ui->page == PAGE_NETS ? CTUI_WM_VMS_NET_UNDEFINE
                                               : CTUI_WM_VMS_POOL_UNDEFINE,
                         NULL, NULL);
    }

    return;
  }

  if (ui->dlg.mode == DLG_VOL_DELETE) {
    const CTUI_WM_VMS_POOL *pool = ctui_wm_vms_vol_pool(ui);
    if (pick == 0 && pool) {
      ctui_wm_vms_job_go(ui, pool->uuid, pool->name, CTUI_WM_VMS_VOL_DELETE,
                         ui->dlg.about, ui->dlg.about);
    }

    return;
  }

  int action = ui->dlg.menu[pick];
  if (action == ACT_VOLS) {
    ctui_wm_vms_vols_open(ui);
  }

  else if (action == ACT_EDIT) {
    ctui_wm_vms_obj_edit(ui);
  }

  else if (action == ACT_OBJ_DELETE) {
    ctui_wm_vms_obj_delete_ask(ui);
  }

  else if (action == CTUI_WM_VMS_NET_STOP) {
    ctui_wm_vms_obj_stop_ask(ui);
  }

  else if (action == CTUI_WM_VMS_POOL_REFRESH) {
    const char *uuid;
    const char *name;
    int on;
    int autostart;

    if (ctui_wm_vms_obj_selected(ui, &uuid, &name, &on, &autostart) == 0) {
      ctui_wm_vms_job_go(ui, uuid, name, CTUI_WM_VMS_POOL_REFRESH, NULL, NULL);
    }
  }

  else if (action != ACT_CANCEL) {
    ctui_wm_vms_obj_act(ui, (CTUI_WM_VMS_ACTION)action);
  }
}

/* --- new networks, pools, volumes; a pool's volumes; deletes --- */

CTUI_WM_VMS_POOL *ctui_wm_vms_vol_pool(VMS_UI *ui) {
  int i = ctui_wm_vms_pool_find(&ui->v, ui->vol.pool);
  return i >= 0 ? &ui->v.pools[i] : NULL;
}

CTUI_WM_VMS_VOL *ctui_wm_vms_vol_selected(VMS_UI *ui) {
  return ui->page == PAGE_POOLS && ui->oview == OVIEW_VOLS &&
                 ui->vol.table.selected >= 0 &&
                 ui->vol.table.selected < ui->vol.count
             ? &ui->vol.list[ui->vol.table.selected]
             : NULL;
}

/* the pool's volumes read again, the selection kept by name */
void ctui_wm_vms_vols_load(VMS_UI *ui) {
  free(ui->vol.list);
  ui->vol.list = NULL;
  ui->vol.count = 0;
  int i = ctui_wm_vms_pool_find(&ui->v, ui->vol.pool);

  if (i >= 0 && ui->v.pools[i].active) {
    int total = ctui_wm_vms_volumes(&ui->v, i, &ui->vol.list);
    ui->vol.count = total > 0 ? total : 0;

    if (total < 0) {
      ctui_wm_vms_status(ui, 1, "%s", ui->v.error);
    }
  }

  ui->vol.table.count = ui->vol.count;
  int at = -1;

  for (int k = 0; k < ui->vol.count; k++) {
    at = !strcmp(ui->vol.list[k].name, ui->vol.sel) ? k : at;
  }

  ctui_table_select(&ui->vol.table, at >= 0 ? at : ui->vol.table.selected);
  CTUI_WM_VMS_VOL *vms_vol = ctui_wm_vms_vol_selected(ui);

  snprintf(ui->vol.sel, sizeof ui->vol.sel, "%s", vms_vol ? vms_vol->name : "");
}

void ctui_wm_vms_vols_open(VMS_UI *ui) {
  CTUI_WM_VMS_POOL *vms_pool = ctui_wm_vms_pool_selected(ui);
  if (!vms_pool) {
    return;
  }

  if (!vms_pool->active) {
    ctui_wm_vms_status(ui, 1, "%s isn't running: s starts it", vms_pool->name);
    return;
  }

  snprintf(ui->vol.pool, sizeof ui->vol.pool, "%s", vms_pool->uuid);
  ui->vol.sel[0] = '\0';
  ui->vol.table.selected = 0;
  ui->vol.table.scroll = 0;
  ui->oview = OVIEW_VOLS;
  ctui_wm_vms_table_bind(ui);
  ctui_wm_vms_vols_load(ui);
}

static void vols_close(VMS_UI *ui) {
  ui->oview = OVIEW_LIST;
  ctui_wm_vms_table_bind(ui);
}

/* a subnet no network here has yet: 192.168.100.0/24 and on */
static void free_subnet(VMS_UI *ui, char *out, size_t cap) {
  for (int k = 100; k < 250; k++) {
    char prefix[24];
    snprintf(prefix, sizeof prefix, "192.168.%d.", k);
    int taken = 0;

    for (int i = 0; i < ui->v.net_count && !taken; i++) {
      taken = !strncmp(ui->v.nets[i].info.ip, prefix, strlen(prefix));
    }

    if (!taken) {
      snprintf(out, cap, "192.168.%d.0/24", k);
      return;
    }
  }

  snprintf(out, cap, "10.77.0.0/24");
}

/* the form for a new network (OFORM_NET), pool or volume, in the list's
 * place */
void ctui_wm_vms_oform_open(VMS_UI *ui, int kind) {
  ui->oform.kind = kind;
  ui->oform.back = ui->oview;
  ui->oform.err[0] = '\0';
  memset(ui->oform.rows, 0, sizeof ui->oform.rows);
  ctui_entry_set(&ui->oform.name_e, kind == OFORM_VOL ? "disk.qcow2" : "");
  ui->oform.rows[OF_NAME] = (CTUI_FORM_ROW){
      .kind = CTUI_FORM_ENTRY, .label = "Name", .entry = &ui->oform.name_e};

  for (int r = OF_TEXT; r <= OF_GAP; r++) {
    ui->oform.rows[r] = (CTUI_FORM_ROW){.kind = CTUI_FORM_HEADING, .label = ""};
  }

  char text[1024] = "";
  if (kind == OFORM_NET) {
    free_subnet(ui, text, sizeof text);
    ui->oform.rows[OF_TEXT] = (CTUI_FORM_ROW){
        .kind = CTUI_FORM_ENTRY, .label = "Subnet", .entry = &ui->oform.text_e};
    ui->oform.rows[OF_CHOICE] = (CTUI_FORM_ROW){.kind = CTUI_FORM_CHOICE,
                                                .label = "Mode",
                                                .options = NET_MODES,
                                                .option_count = 2};
  }

  else if (kind == OFORM_POOL) {
    const char *home = getenv("HOME");
    snprintf(text, sizeof text, "%s",
             strstr(ui->v.uri, "session") && home ? home
                                                  : "/var/lib/libvirt/images/");

    if (strstr(ui->v.uri, "session") && home) {
      snprintf(text, sizeof text, "%s/VMs", home);
    }

    ui->oform.rows[OF_TEXT] = (CTUI_FORM_ROW){.kind = CTUI_FORM_ENTRY,
                                              .label = "Folder",
                                              .hint = "made if it isn't there",
                                              .entry = &ui->oform.text_e};
  }

  else {
    const CTUI_WM_VMS_POOL *pool = ctui_wm_vms_vol_pool(ui);
    int max = pool && pool->available ? (int)(pool->available >> 30) : 64;

    max = max < 1 ? 1 : max > 16384 ? 16384 : max;
    ui->oform.rows[OF_CHOICE] = (CTUI_FORM_ROW){.kind = CTUI_FORM_CHOICE,
                                                .label = "Format",
                                                .options = VOL_FORMATS,
                                                .option_count = 2};
    ui->oform.rows[OF_SIZE] = (CTUI_FORM_ROW){.kind = CTUI_FORM_SLIDER,
                                              .label = "Size",
                                              .hint = "GiB",
                                              .value = max < 20 ? max : 20,
                                              .min = 1,
                                              .max = max};
  }

  ctui_entry_set(&ui->oform.text_e, text);
  ui->oform.rows[OF_CREATE] =
      (CTUI_FORM_ROW){.kind = CTUI_FORM_BUTTON, .label = "Create"};
  ui->oform.rows[OF_CANCEL] =
      (CTUI_FORM_ROW){.kind = CTUI_FORM_BUTTON, .label = "Cancel"};
  ui->oview = OVIEW_FORM;
  ctui_wm_vms_table_bind(ui);
  ctui_form_focus(&ui->oform.form, OF_NAME);
}

static void oform_close(VMS_UI *ui) {
  ui->oview = ui->oform.back;
  ctui_wm_vms_table_bind(ui);

  if (ui->oview == OVIEW_VOLS) {
    ctui_wm_vms_vols_load(ui);
  }
}

static void oform_create(VMS_UI *ui) {
  char xml[8192];
  char err[200] = "";
  const char *name = ui->oform.name;
  int rc = -1;

  if (ui->oform.kind == OFORM_NET) {
    rc = ctui_wm_vms_net_new_xml(name, ui->oform.text,
                                 ui->oform.rows[OF_CHOICE].value == 0, xml,
                                 sizeof xml, err, sizeof err);
    for (int i = 0; rc == 0 && i < ui->v.net_count; i++) {
      if (!strcmp(ui->v.nets[i].info.name, name)) {
        snprintf(err, sizeof err, "there's a network called %s", name);
        rc = -1;
      }
    }

    rc = rc == 0 ? ctui_wm_vms_job_go(ui, "", name, CTUI_WM_VMS_NET_CREATE, xml,
                                      NULL)
                 : -1;
  }

  else if (ui->oform.kind == OFORM_POOL) {
    char dir[1100];
    const char *home = getenv("HOME");

    if (ui->oform.text[0] == '~' && home) {
      snprintf(dir, sizeof dir, "%s%s", home, ui->oform.text + 1);
    }

    else {
      snprintf(dir, sizeof dir, "%s", ui->oform.text);
    }

    size_t len = strlen(dir);
    while (len > 1 && dir[len - 1] == '/') {
      dir[--len] = '\0';
    }

    rc = ctui_wm_vms_pool_new_xml(name, dir, xml, sizeof xml, err, sizeof err);
    for (int i = 0; rc == 0 && i < ui->v.pool_count; i++) {
      if (!strcmp(ui->v.pools[i].name, name)) {
        snprintf(err, sizeof err, "there's a pool called %s", name);
        rc = -1;
      }
    }

    rc = rc == 0 ? ctui_wm_vms_job_go(ui, "", name, CTUI_WM_VMS_POOL_CREATE,
                                      xml, NULL)
                 : -1;
  }

  else {
    const CTUI_WM_VMS_POOL *pool = ctui_wm_vms_vol_pool(ui);
    rc = pool ? ctui_wm_vms_vol_new_xml(
                    name,
                    (unsigned long long)ui->oform.rows[OF_SIZE].value << 30,
                    VOL_FORMATS[ui->oform.rows[OF_CHOICE].value], xml,
                    sizeof xml, err, sizeof err)
              : -1;

    for (int i = 0; rc == 0 && i < ui->vol.count; i++) {
      if (!strcmp(ui->vol.list[i].name, name)) {
        snprintf(err, sizeof err, "there's a volume called %s", name);
        rc = -1;
      }
    }

    if (rc == 0) {
      snprintf(ui->vol.sel, sizeof ui->vol.sel, "%s", name);
      rc = ctui_wm_vms_job_go(ui, pool->uuid, pool->name,
                              CTUI_WM_VMS_VOL_CREATE, xml, name);
    }
  }

  if (rc != 0) {
    if (err[0]) {
      snprintf(ui->oform.err, sizeof ui->oform.err, "%s", err);
      ctui_wm_vms_status(ui, 1, "can't create it: %s", err);
    }

    return;
  }

  oform_close(ui);
  ctui_wm_vms_status(ui, 0, "creating %s\xe2\x80\xa6", name);
}

/* what a key or a click did to the form */
void ctui_wm_vms_oform_did(VMS_UI *ui, int what) {
  int row = ui->oform.form.focus;
  if (what == CTUI_FORM_CHANGED) {
    ui->oform.err[0] = '\0';
  }

  else if (what == CTUI_FORM_PRESSED) {
    if (row == OF_CREATE) {
      oform_create(ui);
    }

    else if (row == OF_CANCEL) {
      oform_close(ui);
    }

    else {
      ctui_form_focus(&ui->oform.form,
                      row + 1); /* Enter in an entry: the next */
    }
  }
}

int ctui_wm_vms_oform_key(VMS_UI *ui,
                          const CTUI_KEYPRESS_EVENT_DATA *keypress) {
  if (keypress->type == CTUI_KEY_ESC && !ctui_form_list_open(&ui->oform.form)) {
    oform_close(ui);
    return 1;
  }

  ctui_wm_vms_oform_did(ui, ctui_form_key(&ui->oform.form, keypress));
  return 1;
}

/* the page's network or pool: its XML in $EDITOR */
void ctui_wm_vms_obj_edit(VMS_UI *ui) {
  const char *uuid;
  const char *name;
  int on;
  int autostart;

  if (ctui_wm_vms_obj_selected(ui, &uuid, &name, &on, &autostart) != 0) {
    return;
  }

  if (ctui_wm_vms_job_for(ui, uuid)) {
    ctui_wm_vms_status(ui, 1, "%s is busy: wait for it", name);
    return;
  }

  int net = ui->page == PAGE_NETS;
  int i = net ? ctui_wm_vms_net_find(&ui->v, uuid)
              : ctui_wm_vms_pool_find(&ui->v, uuid);
  char *xml = i < 0 ? NULL
              : net ? ctui_wm_vms_net_xml(&ui->v, i)
                    : ctui_wm_vms_pool_xml(&ui->v, i);

  if (!xml) {
    ctui_wm_vms_status(ui, 1, "%s", ui->v.error);
    return;
  }

  ctui_wm_vms_edit_begin(ui, net ? EDIT_NET : EDIT_POOL, uuid, name, xml);
}

void ctui_wm_vms_obj_delete_ask(VMS_UI *ui) {
  const char *uuid;
  const char *name;
  int on;
  int autostart;

  if (ctui_wm_vms_obj_selected(ui, &uuid, &name, &on, &autostart) != 0) {
    return;
  }

  if (ui->page == PAGE_NETS) {
    snprintf(ui->dlg.title, sizeof ui->dlg.title, "Delete network %s?", name);
    if (ui->net.user_count) {
      snprintf(ui->dlg.text, sizeof ui->dlg.text,
               "%s %s on it and lose%s it; machines set up for it won't "
               "start until they get another network.",
               ui->net.users, ui->net.user_count == 1 ? "runs" : "run",
               ui->net.user_count == 1 ? "s" : "");
    }

    else {
      snprintf(ui->dlg.text, sizeof ui->dlg.text,
               "It stops and is forgotten; machines set up for it won't "
               "start until they get another network.");
    }
  }

  else {
    const CTUI_WM_VMS_POOL *pool = ctui_wm_vms_pool_selected(ui);
    snprintf(ui->dlg.title, sizeof ui->dlg.title, "Delete pool %s?", name);
    snprintf(ui->dlg.text, sizeof ui->dlg.text,
             "It stops and is forgotten. Its files stay%s%s, volumes and "
             "all.",
             pool && pool->info.path[0] ? " in " : "",
             pool && pool->info.path[0] ? pool->info.path : "");
  }

  ui->dlg.box.buttons[0] = "Delete";
  ui->dlg.box.buttons[1] = "Cancel";
  ui->dlg.box.button_count = 2;
  ui->dlg.box.width = 0;
  ctui_wm_vms_dialog_open(ui, DLG_OBJ_DELETE, uuid, 1);
}

void ctui_wm_vms_vol_delete_ask(VMS_UI *ui) {
  const CTUI_WM_VMS_VOL *vol = ctui_wm_vms_vol_selected(ui);
  const CTUI_WM_VMS_POOL *pool = ctui_wm_vms_vol_pool(ui);

  if (!vol || !pool) {
    return;
  }

  snprintf(ui->dlg.title, sizeof ui->dlg.title, "Delete volume %s?", vol->name);
  snprintf(ui->dlg.text, sizeof ui->dlg.text,
           "Its data is gone for good: a machine using it loses that disk.");
  snprintf(ui->dlg.about, sizeof ui->dlg.about, "%s", vol->name);
  ui->dlg.box.buttons[0] = "Delete";
  ui->dlg.box.buttons[1] = "Cancel";
  ui->dlg.box.button_count = 2;
  ui->dlg.box.width = 0;
  ctui_wm_vms_dialog_open(ui, DLG_VOL_DELETE, pool->uuid, 1);
}

/* the volumes view's keys */
int ctui_wm_vms_vol_key(VMS_UI *ui, const CTUI_KEYPRESS_EVENT_DATA *keypress) {
  uint32_t ch = keypress->type == CTUI_KEY_CHAR ? keypress->ch : 0;
  if (keypress->type == CTUI_KEY_ESC || keypress->type == CTUI_KEY_LEFT) {
    vols_close(ui);
    return 1;
  }

  if (ch == 'n') {
    ctui_wm_vms_oform_open(ui, OFORM_VOL);
    return 1;
  }

  if (ch == 'D' || keypress->type == CTUI_KEY_DELETE) {
    ctui_wm_vms_vol_delete_ask(ui);
    return 1;
  }

  if (ch == 'r') {
    ctui_wm_vms_vols_load(ui);
    ctui_wm_vms_status(ui, 0, "read again");
    return 1;
  }

  int what = ctui_table_key(&ui->vol.table, keypress);
  if (what == CTUI_TABLE_MOVED) {
    CTUI_WM_VMS_VOL *vms_vol = ctui_wm_vms_vol_selected(ui);
    snprintf(ui->vol.sel, sizeof ui->vol.sel, "%s",
             vms_vol ? vms_vol->name : "");
  }

  return what != CTUI_TABLE_NONE;
}
