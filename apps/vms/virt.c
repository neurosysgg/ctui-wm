/* ctui-vms' model (virt.h). */
#define _GNU_SOURCE

#include "virt.h"

#include "base/spawn.h"
#include "ctui.h"

#include <libvirt/virterror.h>

#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/wait.h>
#include <unistd.h>

/* libvirt prints its errors on stderr unless told otherwise: over the UI */
static void quiet(void *opaque, virErrorPtr vir_err) {
  (void)opaque;
  ctui_logf(E_DBG, "[CTUI_WM:VIRT] %s\n",
            vir_err && vir_err->message ? vir_err->message : "?");
}

static void error_set(CTUI_WM_VMS *vms, const char *what) {
  const char *msg = virGetLastErrorMessage();
  snprintf(vms->error, sizeof vms->error, "%s: %s", what, msg ? msg : "?");
  ctui_logf(E_WRN, "[CTUI_WM:VIRT] %s\n", vms->error);
}

static void vm_free(CTUI_WM_VM *vm) {
  if (vm->dom) {
    virDomainFree(vm->dom);
    vm->dom = NULL;
  }
}

static void list_free(CTUI_WM_VMS *vms) {
  for (int i = 0; i < vms->count; i++) {
    vm_free(&vms->vms[i]);
  }

  free(vms->vms);
  vms->vms = NULL;
  vms->count = 0;
}

/* runs inside libvirt's dispatch: only notes it, the refresh runs later
 * from a clean stack (main.c) */
static int on_lifecycle(virConnectPtr conn, virDomainPtr dom, int event,
                        int detail, void *opaque) {
  (void)conn;
  CTUI_WM_VMS *vms = opaque;

  vms->changed = 1;
  ctui_logf(E_DBG, "[CTUI_WM:VIRT] %s: event %d/%d\n", virDomainGetName(dom),
            event, detail);

  if (vms->notify) {
    vms->notify(vms->ctx);
  }

  return 0;
}

/* a network or pool started, stopped, came or went: like a domain's */
static void on_object(virConnectPtr conn, void *obj, int event, int detail,
                      void *opaque) {
  (void)conn;
  (void)obj;
  CTUI_WM_VMS *vms = opaque;

  vms->changed = 1;
  ctui_logf(E_DBG, "[CTUI_WM:VIRT] network/pool event %d/%d\n", event, detail);

  if (vms->notify) {
    vms->notify(vms->ctx);
  }
}

static void on_close(virConnectPtr conn, int reason, void *opaque) {
  (void)conn;
  CTUI_WM_VMS *vms = opaque;

  vms->lost = 1;
  ctui_logf(E_WRN, "[CTUI_WM:VIRT] connection closed (%d)\n", reason);

  if (vms->notify) {
    vms->notify(vms->ctx);
  }
}

int ctui_wm_vms_open(CTUI_WM_VMS *vms, const char *uri) {
  virSetErrorFunc(NULL, quiet);
  vms->lifecycle_id = vms->net_event_id = vms->pool_event_id = -1;
  vms->lost = 0;
  vms->error[0] = '\0';
  vms->conn = virConnectOpen(uri);

  if (!vms->conn) {
    error_set(vms, "can't connect");
    return -1;
  }

  char *real = virConnectGetURI(vms->conn);
  snprintf(vms->uri, sizeof vms->uri, "%s", real ? real : uri ? uri : "");
  free(real);
  /* libvirt's *_EVENT_CALLBACK macros are its documented way to register
   * typed callbacks (it calls each with its own type); clang flags the
   * cast */
#ifdef __clang__
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wcast-function-type-mismatch"
#endif
  vms->lifecycle_id = virConnectDomainEventRegisterAny(
      vms->conn, NULL, VIR_DOMAIN_EVENT_ID_LIFECYCLE,
      VIR_DOMAIN_EVENT_CALLBACK(on_lifecycle), vms, NULL);
  vms->net_event_id = virConnectNetworkEventRegisterAny(
      vms->conn, NULL, VIR_NETWORK_EVENT_ID_LIFECYCLE,
      VIR_NETWORK_EVENT_CALLBACK(on_object), vms, NULL);
  vms->pool_event_id = virConnectStoragePoolEventRegisterAny(
      vms->conn, NULL, VIR_STORAGE_POOL_EVENT_ID_LIFECYCLE,
      VIR_STORAGE_POOL_EVENT_CALLBACK(on_object), vms, NULL);
#ifdef __clang__
#pragma clang diagnostic pop
#endif
  virConnectRegisterCloseCallback(vms->conn, on_close, vms, NULL);
  /* a daemon that died unseen closes the connection within ~20 s; fails
   * harmlessly on drivers without keepalives (test:///) */
  virConnectSetKeepAlive(vms->conn, 5, 3);
  ctui_logf(E_INF, "[CTUI_WM:VIRT] connected to %s\n", vms->uri);

  return 0;
}

void ctui_wm_vms_close(CTUI_WM_VMS *vms) {
  list_free(vms);
  free(vms->nets);
  free(vms->pools);
  vms->nets = NULL;
  vms->pools = NULL;
  vms->net_count = vms->pool_count = 0;

  if (vms->conn) {
    if (vms->lifecycle_id >= 0) {
      virConnectDomainEventDeregisterAny(vms->conn, vms->lifecycle_id);
    }

    if (vms->net_event_id >= 0) {
      virConnectNetworkEventDeregisterAny(vms->conn, vms->net_event_id);
    }

    if (vms->pool_event_id >= 0) {
      virConnectStoragePoolEventDeregisterAny(vms->conn, vms->pool_event_id);
    }

    virConnectUnregisterCloseCallback(vms->conn, on_close);
    virConnectClose(vms->conn);
    vms->conn = NULL;
  }

  vms->lifecycle_id = vms->net_event_id = vms->pool_event_id = -1;
}

static int by_name(const void *a, const void *b) {
  const CTUI_WM_VM *x = a;
  const CTUI_WM_VM *y = b;
  int order = strcasecmp(x->name, y->name);

  return order ? order : strcmp(x->name, y->name);
}

int ctui_wm_vms_find(const CTUI_WM_VMS *vms, const char *uuid) {
  for (int i = 0; i < vms->count; i++) {
    if (!strcmp(vms->vms[i].uuid, uuid)) {
      return i;
    }
  }

  return -1;
}

int ctui_wm_vms_refresh(CTUI_WM_VMS *state) {
  state->changed = 0;
  if (!state->conn) {
    return -1;
  }

  virDomainPtr *doms = NULL;
  int total = virConnectListAllDomains(state->conn, &doms, 0);

  if (total < 0) {
    error_set(state, "can't list the domains");
    return -1;
  }

  CTUI_WM_VM *vms = calloc(total ? (size_t)total : 1, sizeof *vms);
  if (!vms) {
    for (int i = 0; i < total; i++) {
      virDomainFree(doms[i]);
    }

    free(doms);
    return -1;
  }

  for (int i = 0; i < total; i++) {
    CTUI_WM_VM *vm = &vms[i];
    vm->dom = doms[i];
    snprintf(vm->name, sizeof vm->name, "%s", virDomainGetName(doms[i]));
    virDomainGetUUIDString(doms[i], vm->uuid);
    /* the history survives the refresh; the domain pointer doesn't */
    int old = ctui_wm_vms_find(state, vm->uuid);

    if (old >= 0) {
      virDomainPtr dom = vm->dom;
      *vm = state->vms[old];
      state->vms[old].dom = NULL;
      vm_free(vm);
      vm->dom = dom;
    }

    if (virDomainGetState(doms[i], &vm->state, &vm->reason, 0) < 0) {
      vm->state = VIR_DOMAIN_NOSTATE;
    }

    virDomainInfo info;
    if (virDomainGetInfo(doms[i], &info) == 0) {
      vm->vcpus = info.nrVirtCpu;
      vm->mem_kib = info.memory;
      vm->max_kib = info.maxMem;
    }

    vm->persistent = virDomainIsPersistent(doms[i]) == 1;
    if (!vm->persistent || virDomainGetAutostart(doms[i], &vm->autostart)) {
      vm->autostart = 0;
    }

    if (vm->state != VIR_DOMAIN_RUNNING && vm->state != VIR_DOMAIN_PAUSED &&
        vm->state != VIR_DOMAIN_BLOCKED) {
      vm->have_last = vm->have_rates = 0; /* the next run starts afresh */
    }
  }

  free(doms);
  list_free(state);
  state->vms = vms;
  state->count = total;
  qsort(state->vms, (size_t)total, sizeof *state->vms, by_name);

  return 0;
}

static int net_by_name(const void *a, const void *b) {
  const CTUI_WM_VMS_NET *x = a;
  const CTUI_WM_VMS_NET *y = b;
  int order = strcasecmp(x->info.name, y->info.name);

  return order ? order : strcmp(x->info.name, y->info.name);
}

int ctui_wm_vms_refresh_nets(CTUI_WM_VMS *vms) {
  if (!vms->conn) {
    return -1;
  }

  virNetworkPtr *nets = NULL;
  int count = virConnectListAllNetworks(vms->conn, &nets, 0);

  if (count < 0) {
    error_set(vms, "can't list the networks");
    return -1;
  }

  CTUI_WM_VMS_NET *out = calloc(count ? (size_t)count : 1, sizeof *out);
  for (int i = 0; i < count; i++) {
    if (out) {
      CTUI_WM_VMS_NET *net = &out[i];
      char *xml = virNetworkGetXMLDesc(nets[i], 0);

      if (!xml || ctui_wm_vms_net_parse(xml, strlen(xml), &net->info) != 0) {
        snprintf(net->info.name, sizeof net->info.name, "%s",
                 virNetworkGetName(nets[i]));
      }

      free(xml);
      virNetworkGetUUIDString(nets[i], net->uuid);
      net->active = virNetworkIsActive(nets[i]) == 1;
      net->persistent = virNetworkIsPersistent(nets[i]) == 1;

      if (virNetworkGetAutostart(nets[i], &net->autostart) < 0) {
        net->autostart = 0;
      }
    }

    virNetworkFree(nets[i]);
  }

  free(nets);
  if (!out) {
    return -1;
  }

  qsort(out, (size_t)count, sizeof *out, net_by_name);
  free(vms->nets);
  vms->nets = out;
  vms->net_count = count;

  return 0;
}

static int pool_by_name(const void *a, const void *b) {
  const CTUI_WM_VMS_POOL *x = a;
  const CTUI_WM_VMS_POOL *y = b;
  int order = strcasecmp(x->name, y->name);

  return order ? order : strcmp(x->name, y->name);
}

int ctui_wm_vms_refresh_pools(CTUI_WM_VMS *vms) {
  if (!vms->conn) {
    return -1;
  }

  virStoragePoolPtr *pools = NULL;
  int count = virConnectListAllStoragePools(vms->conn, &pools, 0);

  if (count < 0) {
    error_set(vms, "can't list the storage pools");
    return -1;
  }

  CTUI_WM_VMS_POOL *out = calloc(count ? (size_t)count : 1, sizeof *out);
  for (int i = 0; i < count; i++) {
    if (out) {
      CTUI_WM_VMS_POOL *pool = &out[i];
      snprintf(pool->name, sizeof pool->name, "%s",
               virStoragePoolGetName(pools[i]));
      virStoragePoolGetUUIDString(pools[i], pool->uuid);
      char *xml = virStoragePoolGetXMLDesc(pools[i], 0);

      if (xml) {
        ctui_wm_vms_pool_parse(xml, strlen(xml), &pool->info);
      }

      free(xml);
      virStoragePoolInfo info;

      if (virStoragePoolGetInfo(pools[i], &info) == 0) {
        pool->state = info.state;
        pool->capacity = info.capacity;
        pool->allocation = info.allocation;
        pool->available = info.available;
      }

      pool->active = virStoragePoolIsActive(pools[i]) == 1;
      pool->persistent = virStoragePoolIsPersistent(pools[i]) == 1;

      if (virStoragePoolGetAutostart(pools[i], &pool->autostart) < 0) {
        pool->autostart = 0;
      }

      pool->volumes = pool->active ? virStoragePoolNumOfVolumes(pools[i]) : -1;
    }

    virStoragePoolFree(pools[i]);
  }

  free(pools);
  if (!out) {
    return -1;
  }

  qsort(out, (size_t)count, sizeof *out, pool_by_name);
  free(vms->pools);
  vms->pools = out;
  vms->pool_count = count;

  return 0;
}

int ctui_wm_vms_net_find(const CTUI_WM_VMS *vms, const char *uuid) {
  for (int i = 0; i < vms->net_count; i++) {
    if (!strcmp(vms->nets[i].uuid, uuid)) {
      return i;
    }
  }

  return -1;
}

int ctui_wm_vms_pool_find(const CTUI_WM_VMS *vms, const char *uuid) {
  for (int i = 0; i < vms->pool_count; i++) {
    if (!strcmp(vms->pools[i].uuid, uuid)) {
      return i;
    }
  }

  return -1;
}

int ctui_wm_vms_node(CTUI_WM_VMS *vms, unsigned long long *mem_kib, int *cpus) {
  virNodeInfo info;
  if (!vms->conn || virNodeGetInfo(vms->conn, &info) < 0) {
    return -1;
  }

  *mem_kib = info.memory;
  *cpus = (int)info.cpus;
  return 0;
}

int ctui_wm_vms_details(CTUI_WM_VMS *vms, int i, CTUI_WM_VMS_DETAILS *details) {
  CTUI_WM_VM *vm = &vms->vms[i];
  char *xml = virDomainGetXMLDesc(vm->dom, 0);

  if (!xml) {
    memset(details, 0, sizeof *details);
    error_set(vms, "can't read its XML");
    return -1;
  }

  int rc = ctui_wm_vms_details_parse(xml, strlen(xml), details);
  free(xml);
  int snaps = virDomainSnapshotNum(vm->dom, 0);

  details->snapshots = snaps > 0 ? snaps : 0;
  if (vm->state != VIR_DOMAIN_RUNNING || !details->nic_count) {
    return rc;
  }

  virDomainInterfacePtr *ifs = NULL;
  int count = virDomainInterfaceAddresses(
      vm->dom, &ifs, VIR_DOMAIN_INTERFACE_ADDRESSES_SRC_LEASE, 0);

  for (int k = 0; k < count; k++) {
    for (int c = 0; c < details->nic_count && c < CTUI_WM_VMS_NICS; c++) {
      CTUI_WM_VMS_NIC *nic = &details->nics[c];
      if (!ifs[k]->hwaddr || strcasecmp(ifs[k]->hwaddr, nic->mac) ||
          nic->ip[0]) {
        continue;
      }

      for (unsigned addr_at = 0; addr_at < ifs[k]->naddrs; addr_at++) {
        if (ifs[k]->addrs[addr_at].type == VIR_IP_ADDR_TYPE_IPV4 ||
            addr_at + 1 == ifs[k]->naddrs) {
          snprintf(nic->ip, sizeof nic->ip, "%s", ifs[k]->addrs[addr_at].addr);
          break;
        }
      }
    }

    virDomainInterfaceFree(ifs[k]);
  }

  free(ifs);
  return rc;
}

int ctui_wm_vms_snapshots(CTUI_WM_VMS *vms, int i, CTUI_WM_VMS_SNAP **out) {
  *out = NULL;
  virDomainSnapshotPtr *snaps = NULL;
  int total = virDomainListAllSnapshots(vms->vms[i].dom, &snaps, 0);

  if (total < 0) {
    error_set(vms, "can't list its snapshots");
    return -1;
  }

  CTUI_WM_VMS_SNAP *snap = total ? calloc((size_t)total, sizeof *snap) : NULL;
  int count = 0;

  for (int k = 0; k < total; k++) {
    char *xml = snap ? virDomainSnapshotGetXMLDesc(snaps[k], 0) : NULL;
    if (xml && ctui_wm_vms_snap_parse(xml, strlen(xml), &snap[count]) == 0) {
      snap[count++].current = virDomainSnapshotIsCurrent(snaps[k], 0) == 1;
    }

    free(xml);
    virDomainSnapshotFree(snaps[k]);
  }

  free(snaps);
  if (total && !snap) {
    snprintf(vms->error, sizeof vms->error, "out of memory");
    return -1;
  }

  ctui_wm_vms_snap_order(snap, count);
  *out = snap;
  return count;
}

/* the persistent XML (a driver without the flag: the only one it has);
 * the error said before the object is freed, which clears it */
char *ctui_wm_vms_net_xml(CTUI_WM_VMS *vms, int i) {
  virNetworkPtr net =
      virNetworkLookupByUUIDString(vms->conn, vms->nets[i].uuid);
  char *xml = net ? virNetworkGetXMLDesc(net, VIR_NETWORK_XML_INACTIVE) : NULL;

  if (net && !xml) {
    xml = virNetworkGetXMLDesc(net, 0);
  }

  if (!xml) {
    error_set(vms, "can't read its XML");
  }

  if (net) {
    virNetworkFree(net);
  }

  return xml;
}

char *ctui_wm_vms_pool_xml(CTUI_WM_VMS *vms, int i) {
  virStoragePoolPtr pool =
      virStoragePoolLookupByUUIDString(vms->conn, vms->pools[i].uuid);
  char *xml =
      pool ? virStoragePoolGetXMLDesc(pool, VIR_STORAGE_XML_INACTIVE) : NULL;

  if (pool && !xml) {
    xml = virStoragePoolGetXMLDesc(pool, 0);
  }

  if (!xml) {
    error_set(vms, "can't read its XML");
  }

  if (pool) {
    virStoragePoolFree(pool);
  }

  return xml;
}

static int vol_cmp(const void *a, const void *b) {
  return strcmp(((const CTUI_WM_VMS_VOL *)a)->name,
                ((const CTUI_WM_VMS_VOL *)b)->name);
}

int ctui_wm_vms_volumes(CTUI_WM_VMS *vms, int i, CTUI_WM_VMS_VOL **out) {
  *out = NULL;
  virStoragePoolPtr pool =
      virStoragePoolLookupByUUIDString(vms->conn, vms->pools[i].uuid);
  virStorageVolPtr *vols = NULL;
  int count = pool ? virStoragePoolListAllVolumes(pool, &vols, 0) : -1;

  if (count < 0) {
    error_set(vms, "can't list its volumes"); /* before the free clears it */
  }

  if (pool) {
    virStoragePoolFree(pool);
  }

  if (count < 0) {
    return -1;
  }

  *out = count ? calloc((size_t)count, sizeof **out) : NULL;
  for (int k = 0; k < count; k++) {
    CTUI_WM_VMS_VOL *vol = &(*out)[k];
    snprintf(vol->name, sizeof vol->name, "%s", virStorageVolGetName(vols[k]));
    char *path = virStorageVolGetPath(vols[k]);

    snprintf(vol->path, sizeof vol->path, "%s", path ? path : "");
    free(path);
    virStorageVolInfo info;

    if (virStorageVolGetInfo(vols[k], &info) == 0) {
      vol->capacity = info.capacity;
      vol->allocation = info.allocation;
    }

    /* the format: <target>'s <format type='qcow2'/> */
    char *xml = virStorageVolGetXMLDesc(vols[k], 0);
    const char *text = xml ? strstr(xml, "<target>") : NULL;
    const char *format_at = text ? strstr(text, "<format type=") : NULL;

    if (format_at && (format_at[13] == '\'' || format_at[13] == '"')) {
      snprintf(vol->format, sizeof vol->format, "%.*s",
               (int)strcspn(format_at + 14, "'\""), format_at + 14);
    }

    free(xml);
    virStorageVolFree(vols[k]);
  }

  free(vols);
  if (count > 1) {
    qsort(*out, (size_t)count, sizeof **out, vol_cmp);
  }

  return count;
}

/* a name libvirt and a file system both take */
static int plain_name(const char *text, size_t max) {
  size_t len = strlen(text);
  if (!len || len > max || text[0] == '.' || text[0] == '-') {
    return 0;
  }

  for (size_t i = 0; i < len; i++) {
    unsigned char ch = (unsigned char)text[i];
    if (!(isalnum(ch) || ch == '.' || ch == '_' || ch == '-')) {
      return 0;
    }
  }

  return 1;
}

/* `text` with &, <, >, ', " escaped for an XML attribute or text */
static void xml_text(const char *text, char *out, size_t cap) {
  size_t off = 0;
  for (; *text && off + 7 < cap; text++) {
    const char *end = *text == '&'    ? "&amp;"
                      : *text == '<'  ? "&lt;"
                      : *text == '>'  ? "&gt;"
                      : *text == '\'' ? "&apos;"
                      : *text == '"'  ? "&quot;"
                                      : NULL;
    if (end) {
      off += (size_t)snprintf(out + off, cap - off, "%s", end);
    }

    else {
      out[off++] = *text;
    }
  }

  out[off] = '\0';
}

int ctui_wm_vms_net_new_xml(const char *name, const char *subnet, int nat,
                            char *out, size_t cap, char *err, size_t err_cap) {
  if (!plain_name(name, 60)) {
    snprintf(err, err_cap, "a name: letters, digits, \".\", \"_\", \"-\"");
    return -1;
  }

  unsigned a;
  unsigned b;
  unsigned c;
  unsigned d;
  unsigned bits;
  char tail;

  if (sscanf(subnet, "%u.%u.%u.%u/%u%c", &a, &b, &c, &d, &bits, &tail) != 5 ||
      a > 255 || b > 255 || c > 255 || d > 255 || bits < 8 || bits > 30) {
    snprintf(err, err_cap, "a subnet like 192.168.150.0/24 (/8 to /30)");
    return -1;
  }

  unsigned mask = bits ? 0xffffffffu << (32 - bits) : 0;
  unsigned net = ((a << 24) | (b << 16) | (c << 8) | d) & mask;
  unsigned last = net | ~mask;
  char gw[16];
  char msg[16];
  char lo[16];
  char hi[16];
#define IP(addr, buf)                                                          \
  snprintf(buf, sizeof buf, "%u.%u.%u.%u", (addr) >> 24, ((addr) >> 16) & 255, \
           ((addr) >> 8) & 255, (addr) & 255)
  IP(net + 1, gw);
  IP(mask, msg);
  IP(net + 2, lo);
  IP(last - 1, hi);
#undef IP
  int written =
      snprintf(out, cap,
               "<network>\n"
               "  <name>%s</name>\n"
               "%s"
               "  <bridge stp='on' delay='0'/>\n"
               "  <ip address='%s' netmask='%s'>\n"
               "    <dhcp>\n"
               "      <range start='%s' end='%s'/>\n"
               "    </dhcp>\n"
               "  </ip>\n"
               "</network>\n",
               name, nat ? "  <forward mode='nat'/>\n" : "", gw, msg, lo, hi);

  if (written < 0 || (size_t)written >= cap) {
    snprintf(err, err_cap, "too long");
    return -1;
  }

  return 0;
}

int ctui_wm_vms_pool_new_xml(const char *name, const char *dir, char *out,
                             size_t cap, char *err, size_t err_cap) {
  if (!plain_name(name, 60)) {
    snprintf(err, err_cap, "a name: letters, digits, \".\", \"_\", \"-\"");
    return -1;
  }

  if (dir[0] != '/' || strstr(dir, "/../") || strlen(dir) > 1024) {
    snprintf(err, err_cap, "a folder: a whole path, from /");
    return -1;
  }

  char path[6200];
  xml_text(dir, path, sizeof path);
  int written = snprintf(out, cap,
                         "<pool type='dir'>\n"
                         "  <name>%s</name>\n"
                         "  <target>\n"
                         "    <path>%s</path>\n"
                         "  </target>\n"
                         "</pool>\n",
                         name, path);

  if (written < 0 || (size_t)written >= cap) {
    snprintf(err, err_cap, "too long");
    return -1;
  }

  return 0;
}

int ctui_wm_vms_vol_new_xml(const char *name, unsigned long long bytes,
                            const char *format, char *out, size_t cap,
                            char *err, size_t err_cap) {
  if (!plain_name(name, 200)) {
    snprintf(err, err_cap, "a name: letters, digits, \".\", \"_\", \"-\"");
    return -1;
  }

  if (!bytes) {
    snprintf(err, err_cap, "a size above 0");
    return -1;
  }

  int qcow2 = !strcmp(format, "qcow2");
  if (!qcow2 && strcmp(format, "raw")) {
    snprintf(err, err_cap, "a format: qcow2 or raw");
    return -1;
  }

  int written = snprintf(out, cap,
                         "<volume>\n"
                         "  <name>%s</name>\n"
                         "  <capacity unit='bytes'>%llu</capacity>\n"
                         "  <allocation unit='bytes'>%llu</allocation>\n"
                         "  <target>\n"
                         "    <format type='%s'/>\n"
                         "  </target>\n"
                         "</volume>\n",
                         name, bytes, qcow2 ? 0ULL : bytes, format);
  if (written < 0 || (size_t)written >= cap) {
    snprintf(err, err_cap, "too long");
    return -1;
  }

  return 0;
}

char *ctui_wm_vms_xml(CTUI_WM_VMS *vms, int i) {
  char *xml = virDomainGetXMLDesc(vms->vms[i].dom, VIR_DOMAIN_XML_INACTIVE |
                                                       VIR_DOMAIN_XML_SECURE);
  if (!xml) {
    error_set(vms, "can't read its XML");
  }

  return xml;
}

/* a name like "block.3.rd.bytes": prefix, a number, suffix */
static int counter(const char *name, const char *prefix, const char *suffix) {
  size_t len = strlen(prefix);
  if (strncmp(name, prefix, len)) {
    return 0;
  }

  const char *cur = name + len;
  if (*cur < '0' || *cur > '9') {
    return 0;
  }

  while (*cur >= '0' && *cur <= '9') {
    cur++;
  }

  return !strcmp(cur, suffix);
}

static unsigned long long ull(const virTypedParameter *param) {
  switch (param->type) {
  case VIR_TYPED_PARAM_ULLONG:
    return param->value.ul;
  case VIR_TYPED_PARAM_LLONG:
    return param->value.l > 0 ? (unsigned long long)param->value.l : 0;
  case VIR_TYPED_PARAM_UINT:
    return param->value.ui;
  case VIR_TYPED_PARAM_INT:
    return param->value.i > 0 ? (unsigned long long)param->value.i : 0;
  default:
    return 0;
  }
}

void ctui_wm_vms_sample_parse(const virTypedParameter *params, int count,
                              CTUI_WM_VMS_SAMPLE *sample) {
  long long at = sample->at_ms;
  memset(sample, 0, sizeof *sample);
  sample->at_ms = at;

  for (int i = 0; i < count; i++) {
    const char *field = params[i].field;
    unsigned long long x = ull(&params[i]);

    if (!strcmp(field, "cpu.time")) {
      sample->cpu_ns = x;
    }

    else if (!strcmp(field, "balloon.current")) {
      sample->balloon_kib = x;
    }

    else if (!strcmp(field, "balloon.rss")) {
      sample->rss_kib = x;
    }

    else if (!strcmp(field, "vcpu.current")) {
      sample->vcpus = (int)x;
    }

    else if (counter(field, "block.", ".rd.bytes")) {
      sample->rd += x;
    }

    else if (counter(field, "block.", ".wr.bytes")) {
      sample->wr += x;
    }

    else if (counter(field, "net.", ".rx.bytes")) {
      sample->rx += x;
    }

    else if (counter(field, "net.", ".tx.bytes")) {
      sample->tx += x;
    }
  }
}

static double per_s(unsigned long long prev, unsigned long long cur,
                    double secs) {
  return cur > prev ? (double)(cur - prev) / secs : 0;
}

void ctui_wm_vms_rates(const CTUI_WM_VMS_SAMPLE *prev,
                       const CTUI_WM_VMS_SAMPLE *cur, CTUI_WM_VMS_RATES *out) {
  memset(out, 0, sizeof *out);
  double secs = (double)(cur->at_ms - prev->at_ms) / 1000.0;

  if (secs <= 0) {
    return;
  }

  int vcpus = cur->vcpus > 0 ? cur->vcpus : 1;
  out->cpu = per_s(prev->cpu_ns, cur->cpu_ns, secs) / 1e9 / vcpus * 100.0;

  if (out->cpu > 100) {
    out->cpu = 100;
  }

  out->rd = per_s(prev->rd, cur->rd, secs);
  out->wr = per_s(prev->wr, cur->wr, secs);
  out->rx = per_s(prev->rx, cur->rx, secs);
  out->tx = per_s(prev->tx, cur->tx, secs);
}

int ctui_wm_vms_stats(CTUI_WM_VMS *vms, long long now_ms) {
  if (!vms->conn) {
    return -1;
  }

  virDomainStatsRecordPtr *recs = NULL;
  unsigned what = VIR_DOMAIN_STATS_CPU_TOTAL | VIR_DOMAIN_STATS_BALLOON |
                  VIR_DOMAIN_STATS_VCPU | VIR_DOMAIN_STATS_INTERFACE |
                  VIR_DOMAIN_STATS_BLOCK;
  int count = virConnectGetAllDomainStats(
      vms->conn, what, &recs, VIR_CONNECT_GET_ALL_DOMAINS_STATS_ACTIVE);

  if (count < 0) {
    error_set(vms, "can't read the stats");
    return -1;
  }

  for (int i = 0; i < count; i++) {
    char uuid[VIR_UUID_STRING_BUFLEN];
    if (virDomainGetUUIDString(recs[i]->dom, uuid) < 0) {
      continue;
    }

    int found = ctui_wm_vms_find(vms, uuid);
    if (found < 0) {
      continue; /* started since the last refresh: next time */
    }

    CTUI_WM_VM *vm = &vms->vms[found];
    CTUI_WM_VMS_SAMPLE sample = {.at_ms = now_ms};

    ctui_wm_vms_sample_parse(recs[i]->params, recs[i]->nparams, &sample);
    if (vm->have_last) {
      ctui_wm_vms_rates(&vm->last, &sample, &vm->rates);
      vm->have_rates = 1;

      if (vm->hist_count == CTUI_WM_VMS_HISTORY) {
        memmove(vm->hist, vm->hist + 1, CTUI_WM_VMS_HISTORY - 1);
        vm->hist_count--;
      }

      vm->hist[vm->hist_count++] = (unsigned char)(vm->rates.cpu + 0.5);
    }

    vm->last = sample;
    vm->have_last = 1;

    if (sample.balloon_kib) {
      vm->mem_kib = sample.balloon_kib;
    }
  }

  virDomainStatsRecordListFree(recs);
  return 0;
}

const char *ctui_wm_vms_state_name(int state) {
  switch (state) {
  case VIR_DOMAIN_RUNNING:
  case VIR_DOMAIN_BLOCKED:
    return "running";
  case VIR_DOMAIN_PAUSED:
    return "paused";
  case VIR_DOMAIN_SHUTDOWN:
    return "stopping";
  case VIR_DOMAIN_SHUTOFF:
    return "shut off";
  case VIR_DOMAIN_CRASHED:
    return "crashed";
  case VIR_DOMAIN_PMSUSPENDED:
    return "suspended";
  default:
    return "unknown";
  }
}

const char *ctui_wm_vms_reason_name(int state, int reason) {
  if (state == VIR_DOMAIN_SHUTOFF) {
    switch (reason) {
    case VIR_DOMAIN_SHUTOFF_CRASHED:
      return "crashed";
    case VIR_DOMAIN_SHUTOFF_SAVED:
      return "saved";
    case VIR_DOMAIN_SHUTOFF_FAILED:
      return "failed to start";
    case VIR_DOMAIN_SHUTOFF_DESTROYED:
      return "forced off";
    default:
      return NULL;
    }
  }

  if (state == VIR_DOMAIN_PAUSED) {
    switch (reason) {
    case VIR_DOMAIN_PAUSED_IOERROR:
      return "I/O error";
    case VIR_DOMAIN_PAUSED_MIGRATION:
      return "migrating";
    case VIR_DOMAIN_PAUSED_SNAPSHOT:
      return "snapshot";
    case VIR_DOMAIN_PAUSED_SHUTTING_DOWN:
      return "shutting down";
    default:
      return NULL;
    }
  }

  return NULL;
}

/* --- actions --- */

const char *ctui_wm_vms_action_name(CTUI_WM_VMS_ACTION action) {
  static const char *const names[] = {
      "start",
      "shut down",
      "reboot",
      "force off",
      "pause",
      "resume",
      "turn autostart on",
      "turn autostart off",
      "take a snapshot of",
      "revert",
      "delete a snapshot of",
      "delete snapshots of",
      "save the XML of",
      "start network",
      "stop network",
      "turn autostart on for network",
      "turn autostart off for network",
      "start pool",
      "stop pool",
      "turn autostart on for pool",
      "turn autostart off for pool",
      "refresh pool",
      "save the XML of network",
      "save the XML of pool",
      "delete network",
      "delete pool",
      "create network",
      "create pool",
      "create a volume in",
      "delete a volume in",
      "create",
  };
  return (unsigned)action < sizeof names / sizeof *names ? names[action] : "?";
}

/* the snapshot actions (a named one, or a new one from its XML) */
static int snap_do(virDomainPtr dom, CTUI_WM_VMS_ACTION action,
                   const char *arg) {
  if (action == CTUI_WM_VMS_SNAP_TAKE) {
    virDomainSnapshotPtr snapshot = virDomainSnapshotCreateXML(dom, arg, 0);
    if (snapshot) {
      virDomainSnapshotFree(snapshot);
    }

    return snapshot ? 0 : -1;
  }

  virDomainSnapshotPtr snapshot = virDomainSnapshotLookupByName(dom, arg, 0);
  if (!snapshot) {
    return -1;
  }

  int rc = action == CTUI_WM_VMS_SNAP_REVERT
               ? virDomainRevertToSnapshot(snapshot, 0)
               : virDomainSnapshotDelete(
                     snapshot, action == CTUI_WM_VMS_SNAP_DELETE_TREE
                                   ? VIR_DOMAIN_SNAPSHOT_DELETE_CHILDREN
                                   : 0);
  virDomainSnapshotFree(snapshot);
  return rc;
}

/* defining, forgetting, creating networks and pools; volumes */
static int define_do(virConnectPtr conn, const char *uuid,
                     CTUI_WM_VMS_ACTION action, const char *arg) {
  int rc = -1;
  switch (action) {
  case CTUI_WM_VMS_NET_DEFINE:
  case CTUI_WM_VMS_NET_CREATE: {
    virNetworkPtr net = virNetworkDefineXML(conn, arg);
    rc = net ? 0 : -1;

    if (net && action == CTUI_WM_VMS_NET_CREATE) {
      rc = virNetworkCreate(net) < 0 || virNetworkSetAutostart(net, 1) < 0 ? -1
                                                                           : 0;
    }

    if (net) {
      virNetworkFree(net);
    }

    break;
  }

  case CTUI_WM_VMS_POOL_DEFINE:
  case CTUI_WM_VMS_POOL_CREATE: {
    virStoragePoolPtr pool = virStoragePoolDefineXML(conn, arg, 0);
    rc = pool ? 0 : -1;

    if (pool && action == CTUI_WM_VMS_POOL_CREATE) {
      /* build: the folder made if it isn't there */
      rc = virStoragePoolBuild(pool, 0) < 0 ||
                   virStoragePoolCreate(pool, 0) < 0 ||
                   virStoragePoolSetAutostart(pool, 1) < 0
               ? -1
               : 0;
    }

    if (pool) {
      virStoragePoolFree(pool);
    }

    break;
  }

  case CTUI_WM_VMS_NET_UNDEFINE: {
    virNetworkPtr network = virNetworkLookupByUUIDString(conn, uuid);
    if (network) {
      if (virNetworkIsActive(network) == 1) {
        virNetworkDestroy(network);
      }

      rc = virNetworkUndefine(network);
      virNetworkFree(network);
    }

    break;
  }

  case CTUI_WM_VMS_POOL_UNDEFINE: {
    virStoragePoolPtr pool = virStoragePoolLookupByUUIDString(conn, uuid);
    if (pool) {
      if (virStoragePoolIsActive(pool) == 1) {
        virStoragePoolDestroy(pool);
      }

      rc = virStoragePoolUndefine(pool);
      virStoragePoolFree(pool);
    }

    break;
  }

  case CTUI_WM_VMS_VOL_CREATE:
  case CTUI_WM_VMS_VOL_DELETE: {
    virStoragePoolPtr pool = virStoragePoolLookupByUUIDString(conn, uuid);
    if (pool && action == CTUI_WM_VMS_VOL_CREATE) {
      virStorageVolPtr volume = virStorageVolCreateXML(pool, arg, 0);
      rc = volume ? 0 : -1;

      if (volume) {
        virStorageVolFree(volume);
      }
    }

    else if (pool) {
      virStorageVolPtr volume = virStorageVolLookupByName(pool, arg);
      rc = volume ? virStorageVolDelete(volume, 0) : -1;

      if (volume) {
        virStorageVolFree(volume);
      }
    }

    if (pool) {
      virStoragePoolFree(pool);
    }

    break;
  }

  default:
    break;
  }

  return rc;
}

/* a network's or a pool's action */
static int object_do(virConnectPtr conn, const char *uuid,
                     CTUI_WM_VMS_ACTION action, const char *arg, char *err,
                     size_t cap) {
  int rc = -1;
  if (action >= CTUI_WM_VMS_NET_START &&
      action <= CTUI_WM_VMS_NET_AUTOSTART_OFF) {
    virNetworkPtr net = virNetworkLookupByUUIDString(conn, uuid);
    if (net) {
      rc = action == CTUI_WM_VMS_NET_START ? virNetworkCreate(net)
           : action == CTUI_WM_VMS_NET_STOP
               ? virNetworkDestroy(net)
               : virNetworkSetAutostart(net,
                                        action == CTUI_WM_VMS_NET_AUTOSTART_ON);
      virNetworkFree(net);
    }
  }

  else if (action >= CTUI_WM_VMS_POOL_START &&
           action <= CTUI_WM_VMS_POOL_REFRESH) {
    virStoragePoolPtr pool = virStoragePoolLookupByUUIDString(conn, uuid);
    if (pool) {
      rc = action == CTUI_WM_VMS_POOL_START  ? virStoragePoolCreate(pool, 0)
           : action == CTUI_WM_VMS_POOL_STOP ? virStoragePoolDestroy(pool)
           : action == CTUI_WM_VMS_POOL_REFRESH
               ? virStoragePoolRefresh(pool, 0)
               : virStoragePoolSetAutostart(
                     pool, action == CTUI_WM_VMS_POOL_AUTOSTART_ON);
      virStoragePoolFree(pool);
    }
  }

  else if (action >= CTUI_WM_VMS_NET_DEFINE &&
           action <= CTUI_WM_VMS_VOL_DELETE) {
    rc = define_do(conn, uuid, action, arg);
  }

  else {
    snprintf(err, cap, "not a libvirt action");
    return -1;
  }

  if (rc < 0) {
    const char *msg = virGetLastErrorMessage();
    snprintf(err, cap, "%s", msg ? msg : "failed");
  }

  return rc < 0 ? -1 : 0;
}

int ctui_wm_vms_do(virConnectPtr conn, const char *uuid,
                   CTUI_WM_VMS_ACTION action, const char *arg, char *err,
                   size_t cap) {
  virSetErrorFunc(NULL, quiet);
  err[0] = '\0';

  if (action >= CTUI_WM_VMS_NET_DEFINE && action != CTUI_WM_VMS_NET_UNDEFINE &&
      action != CTUI_WM_VMS_POOL_UNDEFINE && (!arg || !arg[0])) {
    snprintf(err, cap, "nothing to %s it with",
             ctui_wm_vms_action_name(action));
    return -1;
  }

  if (action >= CTUI_WM_VMS_NET_START) {
    return object_do(conn, uuid, action, arg, err, cap);
  }

  if (action >= CTUI_WM_VMS_SNAP_TAKE && (!arg || !arg[0])) {
    snprintf(err, cap, "nothing to %s it with",
             ctui_wm_vms_action_name(action));
    return -1;
  }

  virDomainPtr dom = virDomainLookupByUUIDString(conn, uuid);
  int rc = -1;

  if (dom) {
    switch (action) {
    case CTUI_WM_VMS_START:
      rc = virDomainCreate(dom);
      break;
    case CTUI_WM_VMS_SHUTDOWN:
      rc = virDomainShutdown(dom);
      break;
    case CTUI_WM_VMS_REBOOT:
      rc = virDomainReboot(dom, 0);
      break;
    case CTUI_WM_VMS_DESTROY:
      rc = virDomainDestroy(dom);
      break;
    case CTUI_WM_VMS_SUSPEND:
      rc = virDomainSuspend(dom);
      break;
    case CTUI_WM_VMS_RESUME:
      rc = virDomainResume(dom);
      break;
    case CTUI_WM_VMS_AUTOSTART_ON:
    case CTUI_WM_VMS_AUTOSTART_OFF:
      rc = virDomainSetAutostart(dom, action == CTUI_WM_VMS_AUTOSTART_ON);
      break;
    case CTUI_WM_VMS_SNAP_TAKE:
    case CTUI_WM_VMS_SNAP_REVERT:
    case CTUI_WM_VMS_SNAP_DELETE:
    case CTUI_WM_VMS_SNAP_DELETE_TREE:
      rc = snap_do(dom, action, arg);
      break;
    case CTUI_WM_VMS_DEFINE: {
      /* checked against libvirt's schema first, like virsh edit: a
       * misspelt element fails instead of silently going away. The XML
       * names the domain itself: one with another uuid is a new domain. */
      virDomainPtr def =
          virDomainDefineXMLFlags(conn, arg, VIR_DOMAIN_DEFINE_VALIDATE);
      char got[VIR_UUID_STRING_BUFLEN] = "";

      if (def && virDomainGetUUIDString(def, got) == 0 && strcmp(got, uuid)) {
        ctui_logf(E_WRN, "[CTUI_WM:VIRT] the XML defined another domain, %s\n",
                  virDomainGetName(def));
      }

      rc = def ? 0 : -1;
      if (def) {
        virDomainFree(def);
      }

      break;
    }

    default: /* the objects' (object_do) and commands, not here */
      break;
    }
  }

  if (rc < 0) {
    const char *msg = virGetLastErrorMessage();
    snprintf(err, cap, "%s", msg ? msg : "failed");
  }

  if (dom) {
    virDomainFree(dom);
  }

  return rc < 0 ? -1 : 0;
}

typedef struct {
  const char *uri, *uuid;
  CTUI_WM_VMS_ACTION a;
  const char *arg;
} JOB_ARGS;

/* the child: a connection of its own (the parent's socket is shared,
 * never used here), the message out on stdout, _exit (ctui's atexit
 * restores the terminal: the parent's business) */
static int job_child(void *arg) {
  const JOB_ARGS *args = arg;
  signal(SIGPIPE, SIG_IGN);
  char err[512] = "";
  virSetErrorFunc(NULL, quiet);
  virConnectPtr conn =
      virConnectOpen(args->uri && args->uri[0] ? args->uri : NULL);

  if (!conn) {
    const char *msg = virGetLastErrorMessage();
    snprintf(err, sizeof err, "can't connect: %s", msg ? msg : "?");
  }

  else {
    ctui_wm_vms_do(conn, args->uuid, args->a, args->arg, err, sizeof err);
    virConnectClose(conn);
  }

  size_t len = strlen(err);
  for (size_t off = 0; off < len;) {
    ssize_t w = write(1, err + off, len - off);
    if (w <= 0) {
      break;
    }

    off += (size_t)w;
  }

  _exit(err[0] ? 1 : 0);
}

int ctui_wm_vms_job_start(CTUI_WM_VMS_JOB *j, const char *uri, const char *uuid,
                          const char *name, CTUI_WM_VMS_ACTION vms_action,
                          const char *arg, const char *snap) {
  JOB_ARGS args = {uri, uuid, vms_action, arg};
  /* stderr stays on /dev/null: libxml2's schema checks print, never over
   * the UI */
  CTUI_WM_SPAWN spawn = {.fn = job_child,
                         .arg = &args,
                         .out = CTUI_WM_SPAWN_PIPE,
                         .flags = CTUI_WM_SPAWN_NONBLOCK};
  CTUI_WM_PROC proc;

  if (ctui_wm_spawn(&spawn, &proc) != 0) {
    return -1;
  }

  memset(j, 0, sizeof *j);
  j->pid = proc.pid;
  j->fd = proc.out;
  j->action = vms_action;
  snprintf(j->name, sizeof j->name, "%s", name);
  snprintf(j->uuid, sizeof j->uuid, "%s", uuid);
  snprintf(j->snap, sizeof j->snap, "%s", snap ? snap : "");
  ctui_logf(E_INF, "[CTUI_WM:VIRT] %s %s: pid %d\n",
            ctui_wm_vms_action_name(vms_action), name, (int)proc.pid);

  return 0;
}

int ctui_wm_vms_job_run(CTUI_WM_VMS_JOB *j, char *const argv[],
                        const char *name, CTUI_WM_VMS_ACTION vms_action) {
  /* stdin on /dev/null: it never asks, nothing to answer with */
  CTUI_WM_SPAWN spawn = {.argv = (const char *const *)argv,
                         .out = CTUI_WM_SPAWN_PIPE,
                         .err = CTUI_WM_SPAWN_OUT,
                         .flags = CTUI_WM_SPAWN_NONBLOCK};
  CTUI_WM_PROC proc;

  if (ctui_wm_spawn(&spawn, &proc) != 0) {
    return -1;
  }

  memset(j, 0, sizeof *j);
  j->pid = proc.pid;
  j->fd = proc.out;
  j->action = vms_action;
  j->cmd = 1;
  snprintf(j->name, sizeof j->name, "%s", name);
  ctui_logf(E_INF, "[CTUI_WM:VIRT] %s %s: %s, pid %d\n",
            ctui_wm_vms_action_name(vms_action), name, argv[0], (int)proc.pid);

  return 0;
}

/* a command's output (its tail, in err) down to what to say: "" when it
 * went well, else its first ERROR line, else its last line */
static void cmd_verdict(CTUI_WM_VMS_JOB *j, int ok) {
  if (ok) {
    j->err[0] = '\0';
    return;
  }

  char *line = strstr(j->err, "ERROR");
  if (!line) {
    size_t len = strlen(j->err);
    while (len && (j->err[len - 1] == '\n' || j->err[len - 1] == ' ')) {
      j->err[--len] = '\0';
    }

    line = strrchr(j->err, '\n');
    line = line ? line + 1 : j->err;
  }

  else {
    line += strlen("ERROR");
    line += strspn(line, " \t:");
  }

  size_t text_len = strcspn(line, "\n");
  memmove(j->err, line, text_len);
  j->err[text_len] = '\0';

  if (!j->err[0]) {
    snprintf(j->err, sizeof j->err, "it failed");
  }
}

static int done(CTUI_WM_VMS_JOB *j);

int ctui_wm_vms_job_read(CTUI_WM_VMS_JOB *j) {
  for (;;) {
    ssize_t got = read(j->fd, j->err + j->len, sizeof j->err - 1 - j->len);
    if (got > 0) {
      j->len += (size_t)got;
      if (j->len < sizeof j->err - 1) {
        continue;
      }

      if (j->cmd) {
        /* a command's output: its tail matters, keep half */
        size_t keep = (sizeof j->err - 1) / 2;
        memmove(j->err, j->err + j->len - keep, keep);
        j->len = keep;
        continue;
      }

      char sink[256]; /* a longer message: the rest dropped */
      while (read(j->fd, sink, sizeof sink) > 0) {
      }

      got = 0;
    }

    if (got < 0 && errno == EINTR) {
      continue;
    }

    if (got < 0 && errno == EAGAIN) {
      return 0;
    }

    break; /* EOF (or an error): the child is done */
  }

  j->err[j->len] = '\0';
  close(j->fd);
  j->fd = -1;
  int status = 0;

  while (waitpid(j->pid, &status, 0) < 0 && errno == EINTR) {
  }

  int ok = WIFEXITED(status) && WEXITSTATUS(status) == 0;
  if (j->cmd) {
    ctui_logf(ok ? E_INF : E_WRN, "[CTUI_WM:VIRT] %s %s said: %s\n",
              ctui_wm_vms_action_name(j->action), j->name, j->err);
    cmd_verdict(j, ok);
    return done(j);
  }

  /* one line (a schema error spans several): "a\nb\n" -> "a; b" */
  char one[sizeof j->err];
  size_t w = 0;

  for (const char *r = j->err; *r && w + 3 < sizeof one; r++) {
    if (*r != '\n') {
      one[w++] = *r;
    }

    else if (w && r[1] && r[1] != '\n') {
      one[w++] = ';';
      one[w++] = ' ';
    }
  }

  one[w] = '\0';
  memcpy(j->err, one, w + 1);

  if (!j->err[0] && !ok) {
    snprintf(j->err, sizeof j->err, "its helper died");
  }

  return done(j);
}

static int done(CTUI_WM_VMS_JOB *j) {
  ctui_logf(E_INF, "[CTUI_WM:VIRT] %s %s: %s\n",
            ctui_wm_vms_action_name(j->action), j->name,
            j->err[0] ? j->err : "done");
  return 1;
}
