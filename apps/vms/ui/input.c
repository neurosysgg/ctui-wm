/* ctui-vms: keys and the mouse */
#define _GNU_SOURCE

#include "vms_internal.h"

#include <stdio.h>

/* --- input --- */

static int list_key(VMS_UI *ui, const CTUI_KEYPRESS_EVENT_DATA *kp) {
  CTUI_WM_VM *vm = ctui_wm_vms_selected(ui);
  uint32_t ch = kp->type == CTUI_KEY_CHAR ? kp->ch : 0;
  if (ch == 'c') {
    ctui_wm_vms_new_open(ui);
    return 1;
  }
  if (vm && ch) {
    switch (ch) {
    case 's':
      if (vm->state == VIR_DOMAIN_PAUSED) {
        ctui_wm_vms_act(ui, vm, CTUI_WM_VMS_RESUME);
      } else if (ctui_wm_vms_active(vm)) {
        ctui_wm_vms_status(ui, 1, "%s is running already", vm->name);
      } else {
        ctui_wm_vms_act(ui, vm, CTUI_WM_VMS_START);
      }
      return 1;
    case 'S':
      ctui_wm_vms_act(ui, vm, CTUI_WM_VMS_SHUTDOWN);
      return 1;
    case 'r':
      ctui_wm_vms_act(ui, vm, CTUI_WM_VMS_REBOOT);
      return 1;
    case 'F':
      if (!ctui_wm_vms_active(vm)) {
        ctui_wm_vms_status(ui, 1, "%s isn't running", vm->name);
      } else {
        ctui_wm_vms_destroy_ask(ui, vm);
      }
      return 1;
    case 'p':
      ctui_wm_vms_act(ui, vm,
                      vm->state == VIR_DOMAIN_PAUSED ? CTUI_WM_VMS_RESUME
                                                     : CTUI_WM_VMS_SUSPEND);
      return 1;
    case 'a':
      if (!vm->persistent) {
        ctui_wm_vms_status(ui, 1, "%s is transient: no autostart", vm->name);
      } else {
        ctui_wm_vms_act(ui, vm,
                        vm->autostart ? CTUI_WM_VMS_AUTOSTART_OFF
                                      : CTUI_WM_VMS_AUTOSTART_ON);
      }
      return 1;
    case 'v':
      ctui_wm_vms_view(ui, vm);
      return 1;
    case 'm':
      ctui_wm_vms_menu_open(ui, vm);
      return 1;
    case 'n':
      ctui_wm_vms_snaps_open(ui, vm);
      return 1;
    case 't':
      ctui_wm_vms_snap_take_ask(ui, vm);
      return 1;
    case 'e':
      ctui_wm_vms_edit_start(ui, vm);
      return 1;
    }
  }
  if (vm && kp->type == CTUI_KEY_ENTER) {
    if (ctui_wm_vms_active(vm)) {
      ctui_wm_vms_view(ui, vm);
    } else {
      ctui_wm_vms_status(ui, 0, "%s is off: s starts it, m for more", vm->name);
    }
    return 1;
  }
  int what = ctui_table_key(&ui->table, kp);
  if (what == CTUI_TABLE_MOVED) {
    ctui_wm_vms_select_moved(ui);
  }
  return what != CTUI_TABLE_NONE;
}

/* the page's cursor moved: remember whose it is */
static void obj_moved(VMS_UI *ui) {
  if (ui->page == PAGE_NETS) {
    CTUI_WM_VMS_NET *n = ctui_wm_vms_net_selected(ui);
    snprintf(ui->net.sel, sizeof ui->net.sel, "%s", n ? n->uuid : "");
    ctui_wm_vms_net_users(ui);
  } else {
    CTUI_WM_VMS_POOL *p = ctui_wm_vms_pool_selected(ui);
    snprintf(ui->pool.sel, sizeof ui->pool.sel, "%s", p ? p->uuid : "");
  }
}

/* the networks and storage pages */
static int obj_key(VMS_UI *ui, const CTUI_KEYPRESS_EVENT_DATA *kp) {
  const char *uuid, *name;
  int on, autostart;
  int have = ctui_wm_vms_obj_selected(ui, &uuid, &name, &on, &autostart) == 0;
  uint32_t ch = kp->type == CTUI_KEY_CHAR ? kp->ch : 0;
  if (have && ch == 's') {
    if (on) {
      ctui_wm_vms_status(ui, 1, "%s is running already", name);
    } else {
      ctui_wm_vms_obj_act(ui, CTUI_WM_VMS_NET_START);
    }
    return 1;
  }
  if (have && ch == 'S') {
    ctui_wm_vms_obj_stop_ask(ui);
    return 1;
  }
  if (have && ch == 'a') {
    ctui_wm_vms_obj_act(ui, autostart ? CTUI_WM_VMS_NET_AUTOSTART_OFF
                                      : CTUI_WM_VMS_NET_AUTOSTART_ON);
    return 1;
  }
  if (have && ch == 'r' && ui->page == PAGE_POOLS) {
    if (!on) {
      ctui_wm_vms_status(ui, 1, "%s isn't running", name);
    } else {
      ctui_wm_vms_job_go(ui, uuid, name, CTUI_WM_VMS_POOL_REFRESH, NULL, NULL);
    }
    return 1;
  }
  if (have && (ch == 'm' || kp->type == CTUI_KEY_ENTER)) {
    ctui_wm_vms_obj_menu_open(ui);
    return 1;
  }
  if (ch == 'n') {
    ctui_wm_vms_oform_open(ui, ui->page == PAGE_NETS ? OFORM_NET : OFORM_POOL);
    return 1;
  }
  if (have && ch == 'e') {
    ctui_wm_vms_obj_edit(ui);
    return 1;
  }
  if (have && (ch == 'D' || kp->type == CTUI_KEY_DELETE)) {
    ctui_wm_vms_obj_delete_ask(ui);
    return 1;
  }
  if (have && (ch == 'v' || kp->type == CTUI_KEY_RIGHT) &&
      ui->page == PAGE_POOLS) {
    ctui_wm_vms_vols_open(ui);
    return 1;
  }
  CTUI_TABLE *t = ui->page == PAGE_NETS ? &ui->net.table : &ui->pool.table;
  int what = ctui_table_key(t, kp);
  if (what == CTUI_TABLE_MOVED) {
    obj_moved(ui);
  }
  return what != CTUI_TABLE_NONE;
}

static int snap_key(VMS_UI *ui, const CTUI_KEYPRESS_EVENT_DATA *kp) {
  CTUI_WM_VM *vm = ctui_wm_vms_snap_vm(ui);
  CTUI_WM_VMS_SNAP *sn = ctui_wm_vms_snap_selected(ui);
  uint32_t ch = kp->type == CTUI_KEY_CHAR ? kp->ch : 0;
  if (kp->type == CTUI_KEY_ESC || kp->type == CTUI_KEY_LEFT || ch == 'n' ||
      ch == 0x7f || ch == 0x08 || !vm) {
    ctui_wm_vms_snaps_close(ui);
    return 1;
  }
  if (ch == 't') {
    ctui_wm_vms_snap_take_ask(ui, vm);
    return 1;
  }
  if (ch == 'm') {
    ctui_wm_vms_snap_menu_open(ui, vm);
    return 1;
  }
  if (sn && (ch == 'r' || kp->type == CTUI_KEY_ENTER)) {
    ctui_wm_vms_snap_revert_ask(ui, vm, sn);
    return 1;
  }
  if (sn && (ch == 'D' || kp->type == CTUI_KEY_DELETE)) {
    ctui_wm_vms_snap_delete_ask(ui, vm, sn);
    return 1;
  }
  int what = ctui_table_key(&ui->snap.table, kp);
  if (what == CTUI_TABLE_MOVED) {
    sn = ctui_wm_vms_snap_selected(ui);
    snprintf(ui->snap.sel, sizeof ui->snap.sel, "%s", sn ? sn->name : "");
  }
  return what != CTUI_TABLE_NONE;
}

int ctui_wm_vms_on_key(CTUI_WIDGET *self, CTUI_EVENT *ev) {
  VMS_UI *ui = self->widget_data;
  const CTUI_KEYPRESS_EVENT_DATA *kp = ev->event_data;
  if (ui->dlg.box.open) {
    int what = ctui_dialog_key(&ui->dlg.box, kp);
    if (what == CTUI_DIALOG_CHOSEN || what == CTUI_DIALOG_CANCEL) {
      ctui_wm_vms_dialog_done(ui, what == CTUI_DIALOG_CHOSEN ? ui->dlg.box.focus
                                                             : -1);
    }
    return 1;
  }
  ui->status[0] = '\0';
  if (kp->type == CTUI_KEY_CHAR && kp->ch == 0x03) {
    ctui_app_quit();
    return 0;
  }
  if (ui->page == PAGE_VMS && ui->view == VIEW_NEW && ui->v.conn) {
    return ctui_wm_vms_new_key(ui, kp); /* q is a letter in a name here */
  }
  if (ui->page != PAGE_VMS && ui->oview == OVIEW_FORM && ui->v.conn) {
    return ctui_wm_vms_oform_key(ui, kp); /* the same for the small forms */
  }
  if (kp->type == CTUI_KEY_CHAR && kp->ch == 'q') {
    ctui_app_quit();
    return 0;
  }
  if ((kp->type == CTUI_KEY_TAB || kp->type == CTUI_KEY_BACKTAB) &&
      ui->v.conn) {
    ctui_wm_vms_page_set(ui, ui->page + (kp->type == CTUI_KEY_TAB ? 1 : -1));
    return 1;
  }
  if (ui->page == PAGE_POOLS && ui->oview == OVIEW_VOLS && ui->v.conn) {
    return ctui_wm_vms_vol_key(ui, kp);
  }
  if (ui->page != PAGE_VMS && ui->v.conn) {
    if (kp->type == CTUI_KEY_ESC) {
      ctui_wm_vms_page_set(ui, PAGE_VMS);
      return 1;
    }
    return obj_key(ui, kp);
  }
  if (ui->view == VIEW_SNAPS && ui->v.conn) {
    return snap_key(ui, kp);
  }
  if (kp->type == CTUI_KEY_ESC) {
    if (ctui_wm_appshell_esc_quits(&ui->sh)) {
      ctui_app_quit();
    }
    return 1;
  }
  if (!ui->v.conn) {
    if (kp->type == CTUI_KEY_CHAR && kp->ch == 'R') {
      ctui_wm_vms_connect_now(ui);
    }
    return 1;
  }
  return list_key(ui, kp);
}

/* the list or form the page shows, as the handler below finds them */
static CTUI_TABLE *shown_table(VMS_UI *ui) {
  if (ui->page == PAGE_POOLS && ui->oview == OVIEW_VOLS) {
    return &ui->vol.table;
  }
  if (ui->page != PAGE_VMS) {
    return ui->page == PAGE_NETS ? &ui->net.table : &ui->pool.table;
  }
  return ui->view == VIEW_SNAPS ? &ui->snap.table : &ui->table;
}

/* the pointer moved, no button held: what's under it lit and its shape
 * said; 1 if something lit changed */
static int hover(VMS_UI *ui, const CTUI_MOUSE_EVENT_DATA *m) {
  if (ui->dlg.box.open) {
    return ctui_dialog_mouse(&ui->dlg.box, m) != CTUI_DIALOG_NONE;
  }
  if (!ui->v.conn) {
    return 0;
  }
  int tab = 0;
  for (int p = 0; m->row == ui->header_w.y && p < PAGES; p++) {
    tab = m->col >= ui->page_from[p] && m->col < ui->page_to[p] ? p + 1 : tab;
  }
  if (tab) {
    ctui_pointer_shape("pointer");
  }
  int changed = tab != ui->page_hover;
  ui->page_hover = tab;
  if (ui->page == PAGE_VMS && ui->view == VIEW_NEW) {
    return changed | (ctui_form_mouse(&ui->inst.form, &ui->table_w, m) ==
                      CTUI_FORM_HOVER);
  }
  if (ui->page != PAGE_VMS && ui->oview == OVIEW_FORM) {
    return changed | (ctui_form_mouse(&ui->oform.form, &ui->table_w, m) ==
                      CTUI_FORM_HOVER);
  }
  return changed | (ctui_table_mouse(shown_table(ui), &ui->table_w, m) ==
                    CTUI_TABLE_HOVER);
}

int ctui_wm_vms_on_mouse(CTUI_WIDGET *self, CTUI_EVENT *ev) {
  VMS_UI *ui = self->widget_data;
  const CTUI_MOUSE_EVENT_DATA *m = ev->event_data;
  if (ctui_wm_appshell_hovering(m) && !ctui_scrollbar_held(m)) {
    return hover(ui, m);
  }
  int held = ctui_scrollbar_held(m); /* a thumb's drag, wherever it went */
  if (ui->dlg.box.open) {
    int what = ctui_dialog_mouse(&ui->dlg.box, m);
    if (what == CTUI_DIALOG_CHOSEN || what == CTUI_DIALOG_CANCEL) {
      ctui_wm_vms_dialog_done(ui, what == CTUI_DIALOG_CHOSEN ? ui->dlg.box.focus
                                                             : -1);
    }
    return 1;
  }
  if (ui->v.conn && m->row == ui->header_w.y && m->action == CTUI_MOUSE_PRESS &&
      m->button == 0) {
    for (int p = 0; p < PAGES; p++) {
      if (m->col >= ui->page_from[p] && m->col < ui->page_to[p]) {
        ctui_wm_vms_page_set(ui, p);
        return 1;
      }
    }
  }
  if (!ui->v.conn ||
      (!held && !ctui_widget_contains(&ui->table_w, m->row, m->col))) {
    return 0;
  }
  if (ui->page == PAGE_VMS && ui->view == VIEW_NEW) {
    ctui_wm_vms_new_form_did(ui,
                             ctui_form_mouse(&ui->inst.form, &ui->table_w, m));
    return 1;
  }
  if (ui->page != PAGE_VMS && ui->oview == OVIEW_FORM) {
    ctui_wm_vms_oform_did(ui,
                          ctui_form_mouse(&ui->oform.form, &ui->table_w, m));
    return 1;
  }
  if (ui->page == PAGE_POOLS && ui->oview == OVIEW_VOLS) {
    int what = ctui_table_mouse(&ui->vol.table, &ui->table_w, m);
    CTUI_WM_VMS_VOL *v = ctui_wm_vms_vol_selected(ui);
    snprintf(ui->vol.sel, sizeof ui->vol.sel, "%s", v ? v->name : "");
    if (what == CTUI_TABLE_SORT) {
      ui->vol.table.sort_col = -1;
    } else if (what == CTUI_TABLE_MENU && v) {
      ctui_wm_vms_vol_delete_ask(ui);
    }
    return what != CTUI_TABLE_NONE;
  }
  if (ui->page != PAGE_VMS) {
    CTUI_TABLE *t = ui->page == PAGE_NETS ? &ui->net.table : &ui->pool.table;
    int what = ctui_table_mouse(t, &ui->table_w, m);
    if (what == CTUI_TABLE_SORT) {
      t->sort_col = -1;
    } else if (what == CTUI_TABLE_MOVED) {
      obj_moved(ui);
    } else if (what == CTUI_TABLE_MENU || what == CTUI_TABLE_ACTIVATE) {
      obj_moved(ui);
      ctui_wm_vms_obj_menu_open(ui);
    }
    return what != CTUI_TABLE_NONE;
  }
  if (ui->view == VIEW_SNAPS) {
    int what = ctui_table_mouse(&ui->snap.table, &ui->table_w, m);
    CTUI_WM_VMS_SNAP *sn = ctui_wm_vms_snap_selected(ui);
    snprintf(ui->snap.sel, sizeof ui->snap.sel, "%s", sn ? sn->name : "");
    if (what == CTUI_TABLE_SORT) {
      ui->snap.table.sort_col = -1; /* the tree's order stays */
    } else if (what == CTUI_TABLE_MOVED) {
      ui->status[0] = '\0';
    } else if ((what == CTUI_TABLE_MENU || what == CTUI_TABLE_ACTIVATE) &&
               ctui_wm_vms_snap_vm(ui)) {
      ctui_wm_vms_snap_menu_open(ui, ctui_wm_vms_snap_vm(ui));
    }
    return what != CTUI_TABLE_NONE;
  }
  int what = ctui_table_mouse(&ui->table, &ui->table_w, m);
  CTUI_WM_VM *vm = ctui_wm_vms_selected(ui);
  if (what == CTUI_TABLE_SORT) {
    ui->table.sort_col = -1; /* the list stays by name */
  } else if (what == CTUI_TABLE_MOVED) {
    ui->status[0] = '\0';
    ctui_wm_vms_select_moved(ui);
  } else if (what == CTUI_TABLE_MENU && vm) {
    ctui_wm_vms_select_moved(ui);
    ctui_wm_vms_menu_open(ui, vm);
  } else if (what == CTUI_TABLE_ACTIVATE && vm) {
    if (ctui_wm_vms_active(vm)) {
      ctui_wm_vms_view(ui, vm);
    } else {
      ctui_wm_vms_menu_open(ui, vm);
    }
  }
  return what != CTUI_TABLE_NONE;
}
