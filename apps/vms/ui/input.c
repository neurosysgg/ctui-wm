/* ctui-vms: keys and the mouse */
#define _GNU_SOURCE

#include "vms_internal.h"

#include <stdio.h>

/* --- input --- */

static int list_key(const CTUI_KEYPRESS_EVENT_DATA *kp) {
  CTUI_WM_VM *vm = ctui_wm_vms_selected();
  uint32_t ch = kp->type == CTUI_KEY_CHAR ? kp->ch : 0;
  if (ch == 'c') {
    ctui_wm_vms_new_open();
    return 1;
  }
  if (vm && ch) {
    switch (ch) {
    case 's':
      if (vm->state == VIR_DOMAIN_PAUSED) {
        ctui_wm_vms_act(vm, CTUI_WM_VMS_RESUME);
      } else if (ctui_wm_vms_active(vm)) {
        ctui_wm_vms_status(1, "%s is running already", vm->name);
      } else {
        ctui_wm_vms_act(vm, CTUI_WM_VMS_START);
      }
      return 1;
    case 'S':
      ctui_wm_vms_act(vm, CTUI_WM_VMS_SHUTDOWN);
      return 1;
    case 'r':
      ctui_wm_vms_act(vm, CTUI_WM_VMS_REBOOT);
      return 1;
    case 'F':
      if (!ctui_wm_vms_active(vm)) {
        ctui_wm_vms_status(1, "%s isn't running", vm->name);
      } else {
        ctui_wm_vms_destroy_ask(vm);
      }
      return 1;
    case 'p':
      ctui_wm_vms_act(vm, vm->state == VIR_DOMAIN_PAUSED ? CTUI_WM_VMS_RESUME
                                                         : CTUI_WM_VMS_SUSPEND);
      return 1;
    case 'a':
      if (!vm->persistent) {
        ctui_wm_vms_status(1, "%s is transient: no autostart", vm->name);
      } else {
        ctui_wm_vms_act(vm, vm->autostart ? CTUI_WM_VMS_AUTOSTART_OFF
                                          : CTUI_WM_VMS_AUTOSTART_ON);
      }
      return 1;
    case 'v':
      ctui_wm_vms_view(vm);
      return 1;
    case 'm':
      ctui_wm_vms_menu_open(vm);
      return 1;
    case 'n':
      ctui_wm_vms_snaps_open(vm);
      return 1;
    case 't':
      ctui_wm_vms_snap_take_ask(vm);
      return 1;
    case 'e':
      ctui_wm_vms_edit_start(vm);
      return 1;
    }
  }
  if (vm && kp->type == CTUI_KEY_ENTER) {
    if (ctui_wm_vms_active(vm)) {
      ctui_wm_vms_view(vm);
    } else {
      ctui_wm_vms_status(0, "%s is off: s starts it, m for more", vm->name);
    }
    return 1;
  }
  int what = ctui_table_key(&g_table, kp);
  if (what == CTUI_TABLE_MOVED) {
    ctui_wm_vms_select_moved();
  }
  return what != CTUI_TABLE_NONE;
}

/* the page's cursor moved: remember whose it is */
static void obj_moved(void) {
  if (g_page == PAGE_NETS) {
    CTUI_WM_VMS_NET *n = ctui_wm_vms_net_selected();
    snprintf(g_net_sel, sizeof g_net_sel, "%s", n ? n->uuid : "");
    ctui_wm_vms_net_users();
  } else {
    CTUI_WM_VMS_POOL *p = ctui_wm_vms_pool_selected();
    snprintf(g_pool_sel, sizeof g_pool_sel, "%s", p ? p->uuid : "");
  }
}

/* the networks and storage pages */
static int obj_key(const CTUI_KEYPRESS_EVENT_DATA *kp) {
  const char *uuid, *name;
  int on, autostart;
  int have = ctui_wm_vms_obj_selected(&uuid, &name, &on, &autostart) == 0;
  uint32_t ch = kp->type == CTUI_KEY_CHAR ? kp->ch : 0;
  if (have && ch == 's') {
    if (on) {
      ctui_wm_vms_status(1, "%s is running already", name);
    } else {
      ctui_wm_vms_obj_act(CTUI_WM_VMS_NET_START);
    }
    return 1;
  }
  if (have && ch == 'S') {
    ctui_wm_vms_obj_stop_ask();
    return 1;
  }
  if (have && ch == 'a') {
    ctui_wm_vms_obj_act(autostart ? CTUI_WM_VMS_NET_AUTOSTART_OFF
                                  : CTUI_WM_VMS_NET_AUTOSTART_ON);
    return 1;
  }
  if (have && ch == 'r' && g_page == PAGE_POOLS) {
    if (!on) {
      ctui_wm_vms_status(1, "%s isn't running", name);
    } else {
      ctui_wm_vms_job_go(uuid, name, CTUI_WM_VMS_POOL_REFRESH, NULL, NULL);
    }
    return 1;
  }
  if (have && (ch == 'm' || kp->type == CTUI_KEY_ENTER)) {
    ctui_wm_vms_obj_menu_open();
    return 1;
  }
  if (ch == 'n') {
    ctui_wm_vms_oform_open(g_page == PAGE_NETS ? OFORM_NET : OFORM_POOL);
    return 1;
  }
  if (have && ch == 'e') {
    ctui_wm_vms_obj_edit();
    return 1;
  }
  if (have && (ch == 'D' || kp->type == CTUI_KEY_DELETE)) {
    ctui_wm_vms_obj_delete_ask();
    return 1;
  }
  if (have && (ch == 'v' || kp->type == CTUI_KEY_RIGHT) &&
      g_page == PAGE_POOLS) {
    ctui_wm_vms_vols_open();
    return 1;
  }
  CTUI_TABLE *t = g_page == PAGE_NETS ? &g_net_table : &g_pool_table;
  int what = ctui_table_key(t, kp);
  if (what == CTUI_TABLE_MOVED) {
    obj_moved();
  }
  return what != CTUI_TABLE_NONE;
}

static int snap_key(const CTUI_KEYPRESS_EVENT_DATA *kp) {
  CTUI_WM_VM *vm = ctui_wm_vms_snap_vm();
  CTUI_WM_VMS_SNAP *sn = ctui_wm_vms_snap_selected();
  uint32_t ch = kp->type == CTUI_KEY_CHAR ? kp->ch : 0;
  if (kp->type == CTUI_KEY_ESC || kp->type == CTUI_KEY_LEFT || ch == 'n' ||
      ch == 0x7f || ch == 0x08 || !vm) {
    ctui_wm_vms_snaps_close();
    return 1;
  }
  if (ch == 't') {
    ctui_wm_vms_snap_take_ask(vm);
    return 1;
  }
  if (ch == 'm') {
    ctui_wm_vms_snap_menu_open(vm);
    return 1;
  }
  if (sn && (ch == 'r' || kp->type == CTUI_KEY_ENTER)) {
    ctui_wm_vms_snap_revert_ask(vm, sn);
    return 1;
  }
  if (sn && (ch == 'D' || kp->type == CTUI_KEY_DELETE)) {
    ctui_wm_vms_snap_delete_ask(vm, sn);
    return 1;
  }
  int what = ctui_table_key(&g_snap_table, kp);
  if (what == CTUI_TABLE_MOVED) {
    sn = ctui_wm_vms_snap_selected();
    snprintf(g_snap_sel, sizeof g_snap_sel, "%s", sn ? sn->name : "");
  }
  return what != CTUI_TABLE_NONE;
}

int ctui_wm_vms_on_key(CTUI_WIDGET *self, CTUI_EVENT *ev) {
  (void)self;
  const CTUI_KEYPRESS_EVENT_DATA *kp = ev->event_data;
  if (g_dlg.open) {
    int what = ctui_dialog_key(&g_dlg, kp);
    if (what == CTUI_DIALOG_CHOSEN || what == CTUI_DIALOG_CANCEL) {
      ctui_wm_vms_dialog_done(what == CTUI_DIALOG_CHOSEN ? g_dlg.focus : -1);
    }
    return 1;
  }
  g_status[0] = '\0';
  if (kp->type == CTUI_KEY_CHAR && kp->ch == 0x03) {
    ctui_app_quit();
    return 0;
  }
  if (g_page == PAGE_VMS && g_view == VIEW_NEW && g_v.conn) {
    return ctui_wm_vms_new_key(kp); /* q is a letter in a name here */
  }
  if (g_page != PAGE_VMS && g_oview == OVIEW_FORM && g_v.conn) {
    return ctui_wm_vms_oform_key(kp); /* the same for the small forms */
  }
  if (kp->type == CTUI_KEY_CHAR && kp->ch == 'q') {
    ctui_app_quit();
    return 0;
  }
  if ((kp->type == CTUI_KEY_TAB || kp->type == CTUI_KEY_BACKTAB) && g_v.conn) {
    ctui_wm_vms_page_set(g_page + (kp->type == CTUI_KEY_TAB ? 1 : -1));
    return 1;
  }
  if (g_page == PAGE_POOLS && g_oview == OVIEW_VOLS && g_v.conn) {
    return ctui_wm_vms_vol_key(kp);
  }
  if (g_page != PAGE_VMS && g_v.conn) {
    if (kp->type == CTUI_KEY_ESC) {
      ctui_wm_vms_page_set(PAGE_VMS);
      return 1;
    }
    return obj_key(kp);
  }
  if (g_view == VIEW_SNAPS && g_v.conn) {
    return snap_key(kp);
  }
  if (kp->type == CTUI_KEY_ESC) {
    if (ctui_wm_appshell_esc_quits(&g_sh)) {
      ctui_app_quit();
    }
    return 1;
  }
  if (!g_v.conn) {
    if (kp->type == CTUI_KEY_CHAR && kp->ch == 'R') {
      ctui_wm_vms_connect_now();
    }
    return 1;
  }
  return list_key(kp);
}

int ctui_wm_vms_on_mouse(CTUI_WIDGET *self, CTUI_EVENT *ev) {
  (void)self;
  const CTUI_MOUSE_EVENT_DATA *m = ev->event_data;
  int held = ctui_scrollbar_held(m); /* a thumb's drag, wherever it went */
  if (g_dlg.open) {
    int what = ctui_dialog_mouse(&g_dlg, m);
    if (what == CTUI_DIALOG_CHOSEN || what == CTUI_DIALOG_CANCEL) {
      ctui_wm_vms_dialog_done(what == CTUI_DIALOG_CHOSEN ? g_dlg.focus : -1);
    }
    return 1;
  }
  if (g_v.conn && m->row == g_header_w.y && m->action == CTUI_MOUSE_PRESS &&
      m->button == 0) {
    for (int p = 0; p < PAGES; p++) {
      if (m->col >= g_page_from[p] && m->col < g_page_to[p]) {
        ctui_wm_vms_page_set(p);
        return 1;
      }
    }
  }
  if (!g_v.conn ||
      (!held && !ctui_widget_contains(&g_table_w_, m->row, m->col))) {
    return 0;
  }
  if (g_page == PAGE_VMS && g_view == VIEW_NEW) {
    ctui_wm_vms_new_form_did(ctui_form_mouse(&g_form, &g_table_w_, m));
    return 1;
  }
  if (g_page != PAGE_VMS && g_oview == OVIEW_FORM) {
    ctui_wm_vms_oform_did(ctui_form_mouse(&g_oform, &g_table_w_, m));
    return 1;
  }
  if (g_page == PAGE_POOLS && g_oview == OVIEW_VOLS) {
    int what = ctui_table_mouse(&g_vol_table, &g_table_w_, m);
    CTUI_WM_VMS_VOL *v = ctui_wm_vms_vol_selected();
    snprintf(g_vol_sel, sizeof g_vol_sel, "%s", v ? v->name : "");
    if (what == CTUI_TABLE_SORT) {
      g_vol_table.sort_col = -1;
    } else if (what == CTUI_TABLE_MENU && v) {
      ctui_wm_vms_vol_delete_ask();
    }
    return what != CTUI_TABLE_NONE;
  }
  if (g_page != PAGE_VMS) {
    CTUI_TABLE *t = g_page == PAGE_NETS ? &g_net_table : &g_pool_table;
    int what = ctui_table_mouse(t, &g_table_w_, m);
    if (what == CTUI_TABLE_SORT) {
      t->sort_col = -1;
    } else if (what == CTUI_TABLE_MOVED) {
      obj_moved();
    } else if (what == CTUI_TABLE_MENU || what == CTUI_TABLE_ACTIVATE) {
      obj_moved();
      ctui_wm_vms_obj_menu_open();
    }
    return what != CTUI_TABLE_NONE;
  }
  if (g_view == VIEW_SNAPS) {
    int what = ctui_table_mouse(&g_snap_table, &g_table_w_, m);
    CTUI_WM_VMS_SNAP *sn = ctui_wm_vms_snap_selected();
    snprintf(g_snap_sel, sizeof g_snap_sel, "%s", sn ? sn->name : "");
    if (what == CTUI_TABLE_SORT) {
      g_snap_table.sort_col = -1; /* the tree's order stays */
    } else if (what == CTUI_TABLE_MOVED) {
      g_status[0] = '\0';
    } else if ((what == CTUI_TABLE_MENU || what == CTUI_TABLE_ACTIVATE) &&
               ctui_wm_vms_snap_vm()) {
      ctui_wm_vms_snap_menu_open(ctui_wm_vms_snap_vm());
    }
    return what != CTUI_TABLE_NONE;
  }
  int what = ctui_table_mouse(&g_table, &g_table_w_, m);
  CTUI_WM_VM *vm = ctui_wm_vms_selected();
  if (what == CTUI_TABLE_SORT) {
    g_table.sort_col = -1; /* the list stays by name */
  } else if (what == CTUI_TABLE_MOVED) {
    g_status[0] = '\0';
    ctui_wm_vms_select_moved();
  } else if (what == CTUI_TABLE_MENU && vm) {
    ctui_wm_vms_select_moved();
    ctui_wm_vms_menu_open(vm);
  } else if (what == CTUI_TABLE_ACTIVATE && vm) {
    if (ctui_wm_vms_active(vm)) {
      ctui_wm_vms_view(vm);
    } else {
      ctui_wm_vms_menu_open(vm);
    }
  }
  return what != CTUI_TABLE_NONE;
}
