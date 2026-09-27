/* ctui-vms: the networks and storage pages -- their actions, new
 * networks, pools and volumes, a pool's volumes */
#define _GNU_SOURCE

#include "vms_internal.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int g_oform_back; /* the view it goes back to */
static char g_of_name[64], g_of_text[1024];
static CTUI_ENTRY g_of_name_e = {.buf = g_of_name,
                                 .cap = sizeof g_of_name,
                                 .placeholder = "its name"};
static CTUI_ENTRY g_of_text_e = {.buf = g_of_text, .cap = sizeof g_of_text};
static const char *const g_net_modes[] = {"NAT: reaches out through the host",
                                          "isolated: host and machines only"};
static const char *const g_vol_formats[] = {"qcow2", "raw"};
/* one pool's volumes */
static char g_vol_pool[VIR_UUID_STRING_BUFLEN];

/* --- networks and storage pools --- */

CTUI_WM_VMS_NET *ctui_wm_vms_net_selected(void) {
  return g_page == PAGE_NETS && g_net_table.selected >= 0 &&
                 g_net_table.selected < g_v.net_count
             ? &g_v.nets[g_net_table.selected]
             : NULL;
}

CTUI_WM_VMS_POOL *ctui_wm_vms_pool_selected(void) {
  return g_page == PAGE_POOLS && g_pool_table.selected >= 0 &&
                 g_pool_table.selected < g_v.pool_count
             ? &g_v.pools[g_pool_table.selected]
             : NULL;
}

/* the running machines with an interface on the selected network */
void ctui_wm_vms_net_users(void) {
  g_net_users[0] = '\0';
  g_net_user_count = 0;
  const CTUI_WM_VMS_NET *n = ctui_wm_vms_net_selected();
  for (int i = 0; n && i < g_v.count; i++) {
    CTUI_WM_VMS_DETAILS d;
    if (!ctui_wm_vms_active(&g_v.vms[i]) ||
        ctui_wm_vms_details(&g_v, i, &d) != 0) {
      continue;
    }
    for (int k = 0; k < d.nic_count && k < CTUI_WM_VMS_NICS; k++) {
      if (!strcmp(d.nics[k].source, n->info.name)) {
        size_t l = strlen(g_net_users);
        snprintf(g_net_users + l, sizeof g_net_users - l, "%s%s",
                 l ? ", " : "", g_v.vms[i].name);
        g_net_user_count++;
        break;
      }
    }
  }
}

void ctui_wm_vms_nets_sync(void) {
  g_net_table.count = g_v.net_count;
  int at = g_net_sel[0] ? ctui_wm_vms_net_find(&g_v, g_net_sel) : -1;
  ctui_table_select(&g_net_table, at >= 0 ? at : g_net_table.selected);
  CTUI_WM_VMS_NET *n = ctui_wm_vms_net_selected();
  snprintf(g_net_sel, sizeof g_net_sel, "%s", n ? n->uuid : "");
  ctui_wm_vms_net_users();
}

void ctui_wm_vms_pools_sync(void) {
  g_pool_table.count = g_v.pool_count;
  int at = g_pool_sel[0] ? ctui_wm_vms_pool_find(&g_v, g_pool_sel) : -1;
  ctui_table_select(&g_pool_table, at >= 0 ? at : g_pool_table.selected);
  CTUI_WM_VMS_POOL *p = ctui_wm_vms_pool_selected();
  snprintf(g_pool_sel, sizeof g_pool_sel, "%s", p ? p->uuid : "");
}

void ctui_wm_vms_page_set(int page) {
  g_page = (page + PAGES) % PAGES;
  g_oview = OVIEW_LIST;
  g_status[0] = '\0';
  ctui_wm_vms_table_bind();
  ctui_wm_vms_page_refresh();
}

/* the page's object: its uuid and name, 0; -1 if none is selected */
int ctui_wm_vms_obj_selected(const char **uuid, const char **name, int *active_,
                             int *autostart) {
  CTUI_WM_VMS_NET *n = ctui_wm_vms_net_selected();
  CTUI_WM_VMS_POOL *p = ctui_wm_vms_pool_selected();
  if (n) {
    *uuid = n->uuid;
    *name = n->info.name;
    *active_ = n->active;
    *autostart = n->autostart;
    return 0;
  }
  if (p) {
    *uuid = p->uuid;
    *name = p->name;
    *active_ = p->active;
    *autostart = p->autostart;
    return 0;
  }
  return -1;
}

/* start, stop, autostart, refresh on the page's object (a network's action,
 * shifted to the pool's on the storage page) */
void ctui_wm_vms_obj_act(CTUI_WM_VMS_ACTION net_action) {
  const char *uuid, *name;
  int on, autostart;
  if (ctui_wm_vms_obj_selected(&uuid, &name, &on, &autostart) != 0) {
    return;
  }
  CTUI_WM_VMS_ACTION a =
      g_page == PAGE_POOLS
          ? (CTUI_WM_VMS_ACTION)(net_action - CTUI_WM_VMS_NET_START +
                                 CTUI_WM_VMS_POOL_START)
          : net_action;
  ctui_wm_vms_job_go(uuid, name, a, NULL, NULL);
}

void ctui_wm_vms_obj_stop_ask(void) {
  const char *uuid, *name;
  int on, autostart;
  if (ctui_wm_vms_obj_selected(&uuid, &name, &on, &autostart) != 0) {
    return;
  }
  if (!on) {
    ctui_wm_vms_status(1, "%s isn't running", name);
    return;
  }
  if (g_page == PAGE_NETS) {
    snprintf(g_dlg_title, sizeof g_dlg_title, "Stop network %s?", name);
    if (g_net_user_count) {
      snprintf(g_dlg_text, sizeof g_dlg_text,
               "%s %s on it and lose%s the network (their interfaces stay "
               "cut off until they restart).",
               g_net_users, g_net_user_count == 1 ? "runs" : "run",
               g_net_user_count == 1 ? "s" : "");
    } else {
      snprintf(g_dlg_text, sizeof g_dlg_text,
               "No running machine uses it. Machines on it can't start "
               "until it runs again.");
    }
  } else {
    snprintf(g_dlg_title, sizeof g_dlg_title, "Stop pool %s?", name);
    snprintf(g_dlg_text, sizeof g_dlg_text,
             "Its volumes can't be listed or made while it's stopped; "
             "machines using its files keep running.");
  }
  g_dlg.buttons[0] = "Stop";
  g_dlg.buttons[1] = "Cancel";
  g_dlg.button_count = 2;
  g_dlg.width = 0;
  ctui_wm_vms_dialog_open(DLG_OBJ_STOP, uuid, 1);
}

void ctui_wm_vms_obj_menu_open(void) {
  const char *uuid, *name;
  int on, autostart;
  if (ctui_wm_vms_obj_selected(&uuid, &name, &on, &autostart) != 0) {
    return;
  }
  snprintf(g_dlg_title, sizeof g_dlg_title, "%s %s \xc2\xb7 %s",
           g_page == PAGE_NETS ? "network" : "pool", name,
           on ? "active" : "inactive");
  g_dlg_text[0] = '\0';
  g_dlg.button_count = 0;
  ctui_wm_vms_menu_add(on ? "Stop" : "Start",
                       on ? CTUI_WM_VMS_NET_STOP : CTUI_WM_VMS_NET_START);
  ctui_wm_vms_menu_add(autostart ? "Autostart off" : "Autostart on",
                       autostart ? CTUI_WM_VMS_NET_AUTOSTART_OFF
                                 : CTUI_WM_VMS_NET_AUTOSTART_ON);
  if (g_page == PAGE_POOLS && on) {
    ctui_wm_vms_menu_add("Volumes", ACT_VOLS);
  }
  ctui_wm_vms_menu_add("Edit XML", ACT_EDIT);
  ctui_wm_vms_menu_add("Delete", ACT_OBJ_DELETE);
  ctui_wm_vms_menu_add("Cancel", ACT_CANCEL);
  g_dlg.width = 56;
  ctui_wm_vms_dialog_open(DLG_OBJ_MENU, uuid, 0);
}

void ctui_wm_vms_obj_dialog_done(int pick) {
  if (pick < 0) {
    return;
  }
  if (g_dlg_mode == DLG_OBJ_STOP) {
    if (pick == 0) {
      ctui_wm_vms_obj_act(CTUI_WM_VMS_NET_STOP);
    }
    return;
  }
  if (g_dlg_mode == DLG_OBJ_DELETE) {
    const char *uuid, *name;
    int on, autostart;
    if (pick == 0 &&
        ctui_wm_vms_obj_selected(&uuid, &name, &on, &autostart) == 0) {
      ctui_wm_vms_job_go(uuid, name,
                         g_page == PAGE_NETS ? CTUI_WM_VMS_NET_UNDEFINE
                                             : CTUI_WM_VMS_POOL_UNDEFINE,
                         NULL, NULL);
    }
    return;
  }
  if (g_dlg_mode == DLG_VOL_DELETE) {
    const CTUI_WM_VMS_POOL *p = ctui_wm_vms_vol_pool();
    if (pick == 0 && p) {
      ctui_wm_vms_job_go(p->uuid, p->name, CTUI_WM_VMS_VOL_DELETE, g_dlg_snap,
                         g_dlg_snap);
    }
    return;
  }
  int a = g_menu[pick];
  if (a == ACT_VOLS) {
    ctui_wm_vms_vols_open();
  } else if (a == ACT_EDIT) {
    ctui_wm_vms_obj_edit();
  } else if (a == ACT_OBJ_DELETE) {
    ctui_wm_vms_obj_delete_ask();
  } else if (a == CTUI_WM_VMS_NET_STOP) {
    ctui_wm_vms_obj_stop_ask();
  } else if (a == CTUI_WM_VMS_POOL_REFRESH) {
    const char *uuid, *name;
    int on, autostart;
    if (ctui_wm_vms_obj_selected(&uuid, &name, &on, &autostart) == 0) {
      ctui_wm_vms_job_go(uuid, name, CTUI_WM_VMS_POOL_REFRESH, NULL, NULL);
    }
  } else if (a != ACT_CANCEL) {
    ctui_wm_vms_obj_act((CTUI_WM_VMS_ACTION)a);
  }
}

/* --- new networks, pools, volumes; a pool's volumes; deletes --- */

CTUI_WM_VMS_POOL *ctui_wm_vms_vol_pool(void) {
  int i = ctui_wm_vms_pool_find(&g_v, g_vol_pool);
  return i >= 0 ? &g_v.pools[i] : NULL;
}

CTUI_WM_VMS_VOL *ctui_wm_vms_vol_selected(void) {
  return g_page == PAGE_POOLS && g_oview == OVIEW_VOLS &&
                 g_vol_table.selected >= 0 && g_vol_table.selected < g_vol_count
             ? &g_vols[g_vol_table.selected]
             : NULL;
}

/* the pool's volumes read again, the selection kept by name */
void ctui_wm_vms_vols_load(void) {
  free(g_vols);
  g_vols = NULL;
  g_vol_count = 0;
  int i = ctui_wm_vms_pool_find(&g_v, g_vol_pool);
  if (i >= 0 && g_v.pools[i].active) {
    int n = ctui_wm_vms_volumes(&g_v, i, &g_vols);
    g_vol_count = n > 0 ? n : 0;
    if (n < 0) {
      ctui_wm_vms_status(1, "%s", g_v.error);
    }
  }
  g_vol_table.count = g_vol_count;
  int at = -1;
  for (int k = 0; k < g_vol_count; k++) {
    at = !strcmp(g_vols[k].name, g_vol_sel) ? k : at;
  }
  ctui_table_select(&g_vol_table, at >= 0 ? at : g_vol_table.selected);
  CTUI_WM_VMS_VOL *v = ctui_wm_vms_vol_selected();
  snprintf(g_vol_sel, sizeof g_vol_sel, "%s", v ? v->name : "");
}

void ctui_wm_vms_vols_open(void) {
  CTUI_WM_VMS_POOL *p = ctui_wm_vms_pool_selected();
  if (!p) {
    return;
  }
  if (!p->active) {
    ctui_wm_vms_status(1, "%s isn't running: s starts it", p->name);
    return;
  }
  snprintf(g_vol_pool, sizeof g_vol_pool, "%s", p->uuid);
  g_vol_sel[0] = '\0';
  g_vol_table.selected = 0;
  g_vol_table.scroll = 0;
  g_oview = OVIEW_VOLS;
  ctui_wm_vms_table_bind();
  ctui_wm_vms_vols_load();
}

static void vols_close(void) {
  g_oview = OVIEW_LIST;
  ctui_wm_vms_table_bind();
}

/* a subnet no network here has yet: 192.168.100.0/24 and on */
static void free_subnet(char *out, size_t cap) {
  for (int k = 100; k < 250; k++) {
    char prefix[24];
    snprintf(prefix, sizeof prefix, "192.168.%d.", k);
    int taken = 0;
    for (int i = 0; i < g_v.net_count && !taken; i++) {
      taken = !strncmp(g_v.nets[i].info.ip, prefix, strlen(prefix));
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
void ctui_wm_vms_oform_open(int kind) {
  g_oform_kind = kind;
  g_oform_back = g_oview;
  g_oform_err[0] = '\0';
  memset(g_of_rows, 0, sizeof g_of_rows);
  ctui_entry_set(&g_of_name_e, kind == OFORM_VOL ? "disk.qcow2" : "");
  g_of_rows[OF_NAME] = (CTUI_FORM_ROW){.kind = CTUI_FORM_ENTRY,
                                       .label = "Name",
                                       .entry = &g_of_name_e};
  for (int r = OF_TEXT; r <= OF_GAP; r++) {
    g_of_rows[r] = (CTUI_FORM_ROW){.kind = CTUI_FORM_HEADING, .label = ""};
  }
  char text[1024] = "";
  if (kind == OFORM_NET) {
    free_subnet(text, sizeof text);
    g_of_rows[OF_TEXT] = (CTUI_FORM_ROW){.kind = CTUI_FORM_ENTRY,
                                         .label = "Subnet",
                                         .entry = &g_of_text_e};
    g_of_rows[OF_CHOICE] = (CTUI_FORM_ROW){.kind = CTUI_FORM_CHOICE,
                                           .label = "Mode",
                                           .options = g_net_modes,
                                           .option_count = 2};
  } else if (kind == OFORM_POOL) {
    const char *home = getenv("HOME");
    snprintf(text, sizeof text, "%s",
             strstr(g_v.uri, "session") && home ? home
                                                : "/var/lib/libvirt/images/");
    if (strstr(g_v.uri, "session") && home) {
      snprintf(text, sizeof text, "%s/VMs", home);
    }
    g_of_rows[OF_TEXT] = (CTUI_FORM_ROW){.kind = CTUI_FORM_ENTRY,
                                         .label = "Folder",
                                         .hint = "made if it isn't there",
                                         .entry = &g_of_text_e};
  } else {
    const CTUI_WM_VMS_POOL *p = ctui_wm_vms_vol_pool();
    int max = p && p->available ? (int)(p->available >> 30) : 64;
    max = max < 1 ? 1 : max > 16384 ? 16384 : max;
    g_of_rows[OF_CHOICE] = (CTUI_FORM_ROW){.kind = CTUI_FORM_CHOICE,
                                           .label = "Format",
                                           .options = g_vol_formats,
                                           .option_count = 2};
    g_of_rows[OF_SIZE] = (CTUI_FORM_ROW){.kind = CTUI_FORM_SLIDER,
                                         .label = "Size",
                                         .hint = "GiB",
                                         .value = max < 20 ? max : 20,
                                         .min = 1,
                                         .max = max};
  }
  ctui_entry_set(&g_of_text_e, text);
  g_of_rows[OF_CREATE] =
      (CTUI_FORM_ROW){.kind = CTUI_FORM_BUTTON, .label = "Create"};
  g_of_rows[OF_CANCEL] =
      (CTUI_FORM_ROW){.kind = CTUI_FORM_BUTTON, .label = "Cancel"};
  g_oview = OVIEW_FORM;
  ctui_wm_vms_table_bind();
  ctui_form_focus(&g_oform, OF_NAME);
}

static void oform_close(void) {
  g_oview = g_oform_back;
  ctui_wm_vms_table_bind();
  if (g_oview == OVIEW_VOLS) {
    ctui_wm_vms_vols_load();
  }
}

static void oform_create(void) {
  char xml[8192], err[200] = "";
  const char *name = g_of_name;
  int rc = -1;
  if (g_oform_kind == OFORM_NET) {
    rc = ctui_wm_vms_net_new_xml(name, g_of_text,
                                 g_of_rows[OF_CHOICE].value == 0, xml,
                                 sizeof xml, err, sizeof err);
    for (int i = 0; rc == 0 && i < g_v.net_count; i++) {
      if (!strcmp(g_v.nets[i].info.name, name)) {
        snprintf(err, sizeof err, "there's a network called %s", name);
        rc = -1;
      }
    }
    rc = rc == 0
             ? ctui_wm_vms_job_go("", name, CTUI_WM_VMS_NET_CREATE, xml, NULL)
             : -1;
  } else if (g_oform_kind == OFORM_POOL) {
    char dir[1100];
    const char *home = getenv("HOME");
    if (g_of_text[0] == '~' && home) {
      snprintf(dir, sizeof dir, "%s%s", home, g_of_text + 1);
    } else {
      snprintf(dir, sizeof dir, "%s", g_of_text);
    }
    size_t dl = strlen(dir);
    while (dl > 1 && dir[dl - 1] == '/') {
      dir[--dl] = '\0';
    }
    rc = ctui_wm_vms_pool_new_xml(name, dir, xml, sizeof xml, err,
                                  sizeof err);
    for (int i = 0; rc == 0 && i < g_v.pool_count; i++) {
      if (!strcmp(g_v.pools[i].name, name)) {
        snprintf(err, sizeof err, "there's a pool called %s", name);
        rc = -1;
      }
    }
    rc = rc == 0
             ? ctui_wm_vms_job_go("", name, CTUI_WM_VMS_POOL_CREATE, xml, NULL)
             : -1;
  } else {
    const CTUI_WM_VMS_POOL *p = ctui_wm_vms_vol_pool();
    rc = p ? ctui_wm_vms_vol_new_xml(
                 name, (unsigned long long)g_of_rows[OF_SIZE].value << 30,
                 g_vol_formats[g_of_rows[OF_CHOICE].value], xml, sizeof xml,
                 err, sizeof err)
           : -1;
    for (int i = 0; rc == 0 && i < g_vol_count; i++) {
      if (!strcmp(g_vols[i].name, name)) {
        snprintf(err, sizeof err, "there's a volume called %s", name);
        rc = -1;
      }
    }
    if (rc == 0) {
      snprintf(g_vol_sel, sizeof g_vol_sel, "%s", name);
      rc = ctui_wm_vms_job_go(p->uuid, p->name, CTUI_WM_VMS_VOL_CREATE, xml,
                              name);
    }
  }
  if (rc != 0) {
    if (err[0]) {
      snprintf(g_oform_err, sizeof g_oform_err, "%s", err);
      ctui_wm_vms_status(1, "can't create it: %s", err);
    }
    return;
  }
  oform_close();
  ctui_wm_vms_status(0, "creating %s\xe2\x80\xa6", name);
}

/* what a key or a click did to the form */
void ctui_wm_vms_oform_did(int what) {
  int row = g_oform.focus;
  if (what == CTUI_FORM_CHANGED) {
    g_oform_err[0] = '\0';
  } else if (what == CTUI_FORM_PRESSED) {
    if (row == OF_CREATE) {
      oform_create();
    } else if (row == OF_CANCEL) {
      oform_close();
    } else {
      ctui_form_focus(&g_oform, row + 1); /* Enter in an entry: the next */
    }
  }
}

int ctui_wm_vms_oform_key(const CTUI_KEYPRESS_EVENT_DATA *kp) {
  if (kp->type == CTUI_KEY_ESC) {
    oform_close();
    return 1;
  }
  ctui_wm_vms_oform_did(ctui_form_key(&g_oform, kp));
  return 1;
}

/* the page's network or pool: its XML in $EDITOR */
void ctui_wm_vms_obj_edit(void) {
  const char *uuid, *name;
  int on, autostart;
  if (ctui_wm_vms_obj_selected(&uuid, &name, &on, &autostart) != 0) {
    return;
  }
  if (ctui_wm_vms_job_for(uuid)) {
    ctui_wm_vms_status(1, "%s is busy: wait for it", name);
    return;
  }
  int net = g_page == PAGE_NETS;
  int i = net ? ctui_wm_vms_net_find(&g_v, uuid)
              : ctui_wm_vms_pool_find(&g_v, uuid);
  char *xml = i < 0 ? NULL
              : net ? ctui_wm_vms_net_xml(&g_v, i)
                    : ctui_wm_vms_pool_xml(&g_v, i);
  if (!xml) {
    ctui_wm_vms_status(1, "%s", g_v.error);
    return;
  }
  ctui_wm_vms_edit_begin(net ? EDIT_NET : EDIT_POOL, uuid, name, xml);
}

void ctui_wm_vms_obj_delete_ask(void) {
  const char *uuid, *name;
  int on, autostart;
  if (ctui_wm_vms_obj_selected(&uuid, &name, &on, &autostart) != 0) {
    return;
  }
  if (g_page == PAGE_NETS) {
    snprintf(g_dlg_title, sizeof g_dlg_title, "Delete network %s?", name);
    if (g_net_user_count) {
      snprintf(g_dlg_text, sizeof g_dlg_text,
               "%s %s on it and lose%s it; machines set up for it won't "
               "start until they get another network.",
               g_net_users, g_net_user_count == 1 ? "runs" : "run",
               g_net_user_count == 1 ? "s" : "");
    } else {
      snprintf(g_dlg_text, sizeof g_dlg_text,
               "It stops and is forgotten; machines set up for it won't "
               "start until they get another network.");
    }
  } else {
    const CTUI_WM_VMS_POOL *p = ctui_wm_vms_pool_selected();
    snprintf(g_dlg_title, sizeof g_dlg_title, "Delete pool %s?", name);
    snprintf(g_dlg_text, sizeof g_dlg_text,
             "It stops and is forgotten. Its files stay%s%s, volumes and "
             "all.",
             p && p->info.path[0] ? " in " : "",
             p && p->info.path[0] ? p->info.path : "");
  }
  g_dlg.buttons[0] = "Delete";
  g_dlg.buttons[1] = "Cancel";
  g_dlg.button_count = 2;
  g_dlg.width = 0;
  ctui_wm_vms_dialog_open(DLG_OBJ_DELETE, uuid, 1);
}

void ctui_wm_vms_vol_delete_ask(void) {
  const CTUI_WM_VMS_VOL *v = ctui_wm_vms_vol_selected();
  const CTUI_WM_VMS_POOL *p = ctui_wm_vms_vol_pool();
  if (!v || !p) {
    return;
  }
  snprintf(g_dlg_title, sizeof g_dlg_title, "Delete volume %s?", v->name);
  snprintf(g_dlg_text, sizeof g_dlg_text,
           "Its data is gone for good: a machine using it loses that disk.");
  snprintf(g_dlg_snap, sizeof g_dlg_snap, "%s", v->name);
  g_dlg.buttons[0] = "Delete";
  g_dlg.buttons[1] = "Cancel";
  g_dlg.button_count = 2;
  g_dlg.width = 0;
  ctui_wm_vms_dialog_open(DLG_VOL_DELETE, p->uuid, 1);
}

/* the volumes view's keys */
int ctui_wm_vms_vol_key(const CTUI_KEYPRESS_EVENT_DATA *kp) {
  uint32_t ch = kp->type == CTUI_KEY_CHAR ? kp->ch : 0;
  if (kp->type == CTUI_KEY_ESC || kp->type == CTUI_KEY_LEFT) {
    vols_close();
    return 1;
  }
  if (ch == 'n') {
    ctui_wm_vms_oform_open(OFORM_VOL);
    return 1;
  }
  if (ch == 'D' || kp->type == CTUI_KEY_DELETE) {
    ctui_wm_vms_vol_delete_ask();
    return 1;
  }
  if (ch == 'r') {
    ctui_wm_vms_vols_load();
    ctui_wm_vms_status(0, "read again");
    return 1;
  }
  int what = ctui_table_key(&g_vol_table, kp);
  if (what == CTUI_TABLE_MOVED) {
    CTUI_WM_VMS_VOL *v = ctui_wm_vms_vol_selected();
    snprintf(g_vol_sel, sizeof g_vol_sel, "%s", v ? v->name : "");
  }
  return what != CTUI_TABLE_NONE;
}
