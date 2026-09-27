/* ctui-vms' model (virt.h). */
#define _GNU_SOURCE

#include "virt.h"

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
static void quiet(void *opaque, virErrorPtr e) {
  (void)opaque;
  ctui_logf(E_DBG, "[CTUI_WM:VIRT] %s\n", e && e->message ? e->message : "?");
}

static void error_set(CTUI_WM_VMS *v, const char *what) {
  const char *msg = virGetLastErrorMessage();
  snprintf(v->error, sizeof v->error, "%s: %s", what, msg ? msg : "?");
  ctui_logf(E_WRN, "[CTUI_WM:VIRT] %s\n", v->error);
}

static void vm_free(CTUI_WM_VM *vm) {
  if (vm->dom) {
    virDomainFree(vm->dom);
    vm->dom = NULL;
  }
}

static void list_free(CTUI_WM_VMS *v) {
  for (int i = 0; i < v->count; i++) {
    vm_free(&v->vms[i]);
  }
  free(v->vms);
  v->vms = NULL;
  v->count = 0;
}

/* runs inside libvirt's dispatch: only notes it, the refresh runs later
 * from a clean stack (main.c) */
static int on_lifecycle(virConnectPtr conn, virDomainPtr dom, int event,
                        int detail, void *opaque) {
  (void)conn;
  CTUI_WM_VMS *v = opaque;
  v->changed = 1;
  ctui_logf(E_DBG, "[CTUI_WM:VIRT] %s: event %d/%d\n",
            virDomainGetName(dom), event, detail);
  if (v->notify) {
    v->notify(v->ctx);
  }
  return 0;
}

/* a network or pool started, stopped, came or went: like a domain's */
static void on_object(virConnectPtr conn, void *obj, int event, int detail,
                      void *opaque) {
  (void)conn;
  (void)obj;
  CTUI_WM_VMS *v = opaque;
  v->changed = 1;
  ctui_logf(E_DBG, "[CTUI_WM:VIRT] network/pool event %d/%d\n", event,
            detail);
  if (v->notify) {
    v->notify(v->ctx);
  }
}

static void on_close(virConnectPtr conn, int reason, void *opaque) {
  (void)conn;
  CTUI_WM_VMS *v = opaque;
  v->lost = 1;
  ctui_logf(E_WRN, "[CTUI_WM:VIRT] connection closed (%d)\n", reason);
  if (v->notify) {
    v->notify(v->ctx);
  }
}

int ctui_wm_vms_open(CTUI_WM_VMS *v, const char *uri) {
  virSetErrorFunc(NULL, quiet);
  v->lifecycle_id = v->net_event_id = v->pool_event_id = -1;
  v->lost = 0;
  v->error[0] = '\0';
  v->conn = virConnectOpen(uri);
  if (!v->conn) {
    error_set(v, "can't connect");
    return -1;
  }
  char *real = virConnectGetURI(v->conn);
  snprintf(v->uri, sizeof v->uri, "%s", real ? real : uri ? uri : "");
  free(real);
  /* libvirt's *_EVENT_CALLBACK macros are its documented way to register
   * typed callbacks (it calls each with its own type); clang flags the
   * cast */
#ifdef __clang__
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wcast-function-type-mismatch"
#endif
  v->lifecycle_id = virConnectDomainEventRegisterAny(
      v->conn, NULL, VIR_DOMAIN_EVENT_ID_LIFECYCLE,
      VIR_DOMAIN_EVENT_CALLBACK(on_lifecycle), v, NULL);
  v->net_event_id = virConnectNetworkEventRegisterAny(
      v->conn, NULL, VIR_NETWORK_EVENT_ID_LIFECYCLE,
      VIR_NETWORK_EVENT_CALLBACK(on_object), v, NULL);
  v->pool_event_id = virConnectStoragePoolEventRegisterAny(
      v->conn, NULL, VIR_STORAGE_POOL_EVENT_ID_LIFECYCLE,
      VIR_STORAGE_POOL_EVENT_CALLBACK(on_object), v, NULL);
#ifdef __clang__
#pragma clang diagnostic pop
#endif
  virConnectRegisterCloseCallback(v->conn, on_close, v, NULL);
  /* a daemon that died unseen closes the connection within ~20 s; fails
   * harmlessly on drivers without keepalives (test:///) */
  virConnectSetKeepAlive(v->conn, 5, 3);
  ctui_logf(E_INF, "[CTUI_WM:VIRT] connected to %s\n", v->uri);
  return 0;
}

void ctui_wm_vms_close(CTUI_WM_VMS *v) {
  list_free(v);
  free(v->nets);
  free(v->pools);
  v->nets = NULL;
  v->pools = NULL;
  v->net_count = v->pool_count = 0;
  if (v->conn) {
    if (v->lifecycle_id >= 0) {
      virConnectDomainEventDeregisterAny(v->conn, v->lifecycle_id);
    }
    if (v->net_event_id >= 0) {
      virConnectNetworkEventDeregisterAny(v->conn, v->net_event_id);
    }
    if (v->pool_event_id >= 0) {
      virConnectStoragePoolEventDeregisterAny(v->conn, v->pool_event_id);
    }
    virConnectUnregisterCloseCallback(v->conn, on_close);
    virConnectClose(v->conn);
    v->conn = NULL;
  }
  v->lifecycle_id = v->net_event_id = v->pool_event_id = -1;
}

static int by_name(const void *a, const void *b) {
  const CTUI_WM_VM *x = a, *y = b;
  int c = strcasecmp(x->name, y->name);
  return c ? c : strcmp(x->name, y->name);
}

int ctui_wm_vms_find(const CTUI_WM_VMS *v, const char *uuid) {
  for (int i = 0; i < v->count; i++) {
    if (!strcmp(v->vms[i].uuid, uuid)) {
      return i;
    }
  }
  return -1;
}

int ctui_wm_vms_refresh(CTUI_WM_VMS *v) {
  v->changed = 0;
  if (!v->conn) {
    return -1;
  }
  virDomainPtr *doms = NULL;
  int n = virConnectListAllDomains(v->conn, &doms, 0);
  if (n < 0) {
    error_set(v, "can't list the domains");
    return -1;
  }
  CTUI_WM_VM *vms = calloc(n ? (size_t)n : 1, sizeof *vms);
  if (!vms) {
    for (int i = 0; i < n; i++) {
      virDomainFree(doms[i]);
    }
    free(doms);
    return -1;
  }
  for (int i = 0; i < n; i++) {
    CTUI_WM_VM *vm = &vms[i];
    vm->dom = doms[i];
    snprintf(vm->name, sizeof vm->name, "%s", virDomainGetName(doms[i]));
    virDomainGetUUIDString(doms[i], vm->uuid);
    /* the history survives the refresh; the domain pointer doesn't */
    int old = ctui_wm_vms_find(v, vm->uuid);
    if (old >= 0) {
      virDomainPtr dom = vm->dom;
      *vm = v->vms[old];
      v->vms[old].dom = NULL;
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
  list_free(v);
  v->vms = vms;
  v->count = n;
  qsort(v->vms, (size_t)n, sizeof *v->vms, by_name);
  return 0;
}

static int net_by_name(const void *a, const void *b) {
  const CTUI_WM_VMS_NET *x = a, *y = b;
  return strcasecmp(x->info.name, y->info.name);
}

int ctui_wm_vms_refresh_nets(CTUI_WM_VMS *v) {
  if (!v->conn) {
    return -1;
  }
  virNetworkPtr *nets = NULL;
  int n = virConnectListAllNetworks(v->conn, &nets, 0);
  if (n < 0) {
    error_set(v, "can't list the networks");
    return -1;
  }
  CTUI_WM_VMS_NET *out = calloc(n ? (size_t)n : 1, sizeof *out);
  for (int i = 0; i < n; i++) {
    if (out) {
      CTUI_WM_VMS_NET *k = &out[i];
      char *xml = virNetworkGetXMLDesc(nets[i], 0);
      if (!xml || ctui_wm_vms_net_parse(xml, strlen(xml), &k->info) != 0) {
        snprintf(k->info.name, sizeof k->info.name, "%s",
                 virNetworkGetName(nets[i]));
      }
      free(xml);
      virNetworkGetUUIDString(nets[i], k->uuid);
      k->active = virNetworkIsActive(nets[i]) == 1;
      k->persistent = virNetworkIsPersistent(nets[i]) == 1;
      if (virNetworkGetAutostart(nets[i], &k->autostart) < 0) {
        k->autostart = 0;
      }
    }
    virNetworkFree(nets[i]);
  }
  free(nets);
  if (!out) {
    return -1;
  }
  qsort(out, (size_t)n, sizeof *out, net_by_name);
  free(v->nets);
  v->nets = out;
  v->net_count = n;
  return 0;
}

static int pool_by_name(const void *a, const void *b) {
  const CTUI_WM_VMS_POOL *x = a, *y = b;
  return strcasecmp(x->name, y->name);
}

int ctui_wm_vms_refresh_pools(CTUI_WM_VMS *v) {
  if (!v->conn) {
    return -1;
  }
  virStoragePoolPtr *pools = NULL;
  int n = virConnectListAllStoragePools(v->conn, &pools, 0);
  if (n < 0) {
    error_set(v, "can't list the storage pools");
    return -1;
  }
  CTUI_WM_VMS_POOL *out = calloc(n ? (size_t)n : 1, sizeof *out);
  for (int i = 0; i < n; i++) {
    if (out) {
      CTUI_WM_VMS_POOL *k = &out[i];
      snprintf(k->name, sizeof k->name, "%s",
               virStoragePoolGetName(pools[i]));
      virStoragePoolGetUUIDString(pools[i], k->uuid);
      char *xml = virStoragePoolGetXMLDesc(pools[i], 0);
      if (xml) {
        ctui_wm_vms_pool_parse(xml, strlen(xml), &k->info);
      }
      free(xml);
      virStoragePoolInfo info;
      if (virStoragePoolGetInfo(pools[i], &info) == 0) {
        k->state = info.state;
        k->capacity = info.capacity;
        k->allocation = info.allocation;
        k->available = info.available;
      }
      k->active = virStoragePoolIsActive(pools[i]) == 1;
      k->persistent = virStoragePoolIsPersistent(pools[i]) == 1;
      if (virStoragePoolGetAutostart(pools[i], &k->autostart) < 0) {
        k->autostart = 0;
      }
      k->volumes = k->active ? virStoragePoolNumOfVolumes(pools[i]) : -1;
    }
    virStoragePoolFree(pools[i]);
  }
  free(pools);
  if (!out) {
    return -1;
  }
  qsort(out, (size_t)n, sizeof *out, pool_by_name);
  free(v->pools);
  v->pools = out;
  v->pool_count = n;
  return 0;
}

int ctui_wm_vms_net_find(const CTUI_WM_VMS *v, const char *uuid) {
  for (int i = 0; i < v->net_count; i++) {
    if (!strcmp(v->nets[i].uuid, uuid)) {
      return i;
    }
  }
  return -1;
}

int ctui_wm_vms_pool_find(const CTUI_WM_VMS *v, const char *uuid) {
  for (int i = 0; i < v->pool_count; i++) {
    if (!strcmp(v->pools[i].uuid, uuid)) {
      return i;
    }
  }
  return -1;
}

int ctui_wm_vms_node(CTUI_WM_VMS *v, unsigned long long *mem_kib, int *cpus) {
  virNodeInfo info;
  if (!v->conn || virNodeGetInfo(v->conn, &info) < 0) {
    return -1;
  }
  *mem_kib = info.memory;
  *cpus = (int)info.cpus;
  return 0;
}

int ctui_wm_vms_details(CTUI_WM_VMS *v, int i, CTUI_WM_VMS_DETAILS *d) {
  CTUI_WM_VM *vm = &v->vms[i];
  char *xml = virDomainGetXMLDesc(vm->dom, 0);
  if (!xml) {
    memset(d, 0, sizeof *d);
    error_set(v, "can't read its XML");
    return -1;
  }
  int rc = ctui_wm_vms_details_parse(xml, strlen(xml), d);
  free(xml);
  int snaps = virDomainSnapshotNum(vm->dom, 0);
  d->snapshots = snaps > 0 ? snaps : 0;
  if (vm->state != VIR_DOMAIN_RUNNING || !d->nic_count) {
    return rc;
  }
  virDomainInterfacePtr *ifs = NULL;
  int n = virDomainInterfaceAddresses(
      vm->dom, &ifs, VIR_DOMAIN_INTERFACE_ADDRESSES_SRC_LEASE, 0);
  for (int k = 0; k < n; k++) {
    for (int c = 0; c < d->nic_count && c < CTUI_WM_VMS_NICS; c++) {
      CTUI_WM_VMS_NIC *nic = &d->nics[c];
      if (!ifs[k]->hwaddr || strcasecmp(ifs[k]->hwaddr, nic->mac) ||
          nic->ip[0]) {
        continue;
      }
      for (unsigned a = 0; a < ifs[k]->naddrs; a++) {
        if (ifs[k]->addrs[a].type == VIR_IP_ADDR_TYPE_IPV4 ||
            a + 1 == ifs[k]->naddrs) {
          snprintf(nic->ip, sizeof nic->ip, "%s", ifs[k]->addrs[a].addr);
          break;
        }
      }
    }
    virDomainInterfaceFree(ifs[k]);
  }
  free(ifs);
  return rc;
}

int ctui_wm_vms_snapshots(CTUI_WM_VMS *v, int i, CTUI_WM_VMS_SNAP **out) {
  *out = NULL;
  virDomainSnapshotPtr *snaps = NULL;
  int n = virDomainListAllSnapshots(v->vms[i].dom, &snaps, 0);
  if (n < 0) {
    error_set(v, "can't list its snapshots");
    return -1;
  }
  CTUI_WM_VMS_SNAP *s = n ? calloc((size_t)n, sizeof *s) : NULL;
  int count = 0;
  for (int k = 0; k < n; k++) {
    char *xml = s ? virDomainSnapshotGetXMLDesc(snaps[k], 0) : NULL;
    if (xml && ctui_wm_vms_snap_parse(xml, strlen(xml), &s[count]) == 0) {
      s[count++].current = virDomainSnapshotIsCurrent(snaps[k], 0) == 1;
    }
    free(xml);
    virDomainSnapshotFree(snaps[k]);
  }
  free(snaps);
  if (n && !s) {
    snprintf(v->error, sizeof v->error, "out of memory");
    return -1;
  }
  ctui_wm_vms_snap_order(s, count);
  *out = s;
  return count;
}

/* the persistent XML (a driver without the flag: the only one it has);
 * the error said before the object is freed, which clears it */
char *ctui_wm_vms_net_xml(CTUI_WM_VMS *v, int i) {
  virNetworkPtr n = virNetworkLookupByUUIDString(v->conn, v->nets[i].uuid);
  char *xml = n ? virNetworkGetXMLDesc(n, VIR_NETWORK_XML_INACTIVE) : NULL;
  if (n && !xml) {
    xml = virNetworkGetXMLDesc(n, 0);
  }
  if (!xml) {
    error_set(v, "can't read its XML");
  }
  if (n) {
    virNetworkFree(n);
  }
  return xml;
}

char *ctui_wm_vms_pool_xml(CTUI_WM_VMS *v, int i) {
  virStoragePoolPtr p =
      virStoragePoolLookupByUUIDString(v->conn, v->pools[i].uuid);
  char *xml = p ? virStoragePoolGetXMLDesc(p, VIR_STORAGE_XML_INACTIVE) : NULL;
  if (p && !xml) {
    xml = virStoragePoolGetXMLDesc(p, 0);
  }
  if (!xml) {
    error_set(v, "can't read its XML");
  }
  if (p) {
    virStoragePoolFree(p);
  }
  return xml;
}

static int vol_cmp(const void *a, const void *b) {
  return strcmp(((const CTUI_WM_VMS_VOL *)a)->name,
                ((const CTUI_WM_VMS_VOL *)b)->name);
}

int ctui_wm_vms_volumes(CTUI_WM_VMS *v, int i, CTUI_WM_VMS_VOL **out) {
  *out = NULL;
  virStoragePoolPtr p =
      virStoragePoolLookupByUUIDString(v->conn, v->pools[i].uuid);
  virStorageVolPtr *vols = NULL;
  int n = p ? virStoragePoolListAllVolumes(p, &vols, 0) : -1;
  if (n < 0) {
    error_set(v, "can't list its volumes"); /* before the free clears it */
  }
  if (p) {
    virStoragePoolFree(p);
  }
  if (n < 0) {
    return -1;
  }
  *out = n ? calloc((size_t)n, sizeof **out) : NULL;
  for (int k = 0; k < n; k++) {
    CTUI_WM_VMS_VOL *o = &(*out)[k];
    snprintf(o->name, sizeof o->name, "%s", virStorageVolGetName(vols[k]));
    char *path = virStorageVolGetPath(vols[k]);
    snprintf(o->path, sizeof o->path, "%s", path ? path : "");
    free(path);
    virStorageVolInfo info;
    if (virStorageVolGetInfo(vols[k], &info) == 0) {
      o->capacity = info.capacity;
      o->allocation = info.allocation;
    }
    /* the format: <target>'s <format type='qcow2'/> */
    char *xml = virStorageVolGetXMLDesc(vols[k], 0);
    const char *t = xml ? strstr(xml, "<target>") : NULL;
    const char *f = t ? strstr(t, "<format type=") : NULL;
    if (f && (f[13] == '\'' || f[13] == '"')) {
      snprintf(o->format, sizeof o->format, "%.*s",
               (int)strcspn(f + 14, "'\""), f + 14);
    }
    free(xml);
    virStorageVolFree(vols[k]);
  }
  free(vols);
  if (n > 1) {
    qsort(*out, (size_t)n, sizeof **out, vol_cmp);
  }
  return n;
}

/* a name libvirt and a file system both take */
static int plain_name(const char *s, size_t max) {
  size_t n = strlen(s);
  if (!n || n > max || s[0] == '.' || s[0] == '-') {
    return 0;
  }
  for (size_t i = 0; i < n; i++) {
    unsigned char c = (unsigned char)s[i];
    if (!(isalnum(c) || c == '.' || c == '_' || c == '-')) {
      return 0;
    }
  }
  return 1;
}

/* s with &, <, >, ', " escaped for an XML attribute or text */
static void xml_text(const char *s, char *out, size_t cap) {
  size_t o = 0;
  for (; *s && o + 7 < cap; s++) {
    const char *e = *s == '&'    ? "&amp;"
                    : *s == '<'  ? "&lt;"
                    : *s == '>'  ? "&gt;"
                    : *s == '\'' ? "&apos;"
                    : *s == '"'  ? "&quot;"
                                 : NULL;
    if (e) {
      o += (size_t)snprintf(out + o, cap - o, "%s", e);
    } else {
      out[o++] = *s;
    }
  }
  out[o] = '\0';
}

int ctui_wm_vms_net_new_xml(const char *name, const char *subnet, int nat,
                            char *out, size_t cap, char *err, size_t err_cap) {
  if (!plain_name(name, 60)) {
    snprintf(err, err_cap, "a name: letters, digits, \".\", \"_\", \"-\"");
    return -1;
  }
  unsigned a, b, c, d, bits;
  char tail;
  if (sscanf(subnet, "%u.%u.%u.%u/%u%c", &a, &b, &c, &d, &bits, &tail) != 5 ||
      a > 255 || b > 255 || c > 255 || d > 255 || bits < 8 || bits > 30) {
    snprintf(err, err_cap, "a subnet like 192.168.150.0/24 (/8 to /30)");
    return -1;
  }
  unsigned mask = bits ? 0xffffffffu << (32 - bits) : 0;
  unsigned net = ((a << 24) | (b << 16) | (c << 8) | d) & mask;
  unsigned last = net | ~mask;
  char gw[16], m[16], lo[16], hi[16];
#define IP(x, buf)                                                            \
  snprintf(buf, sizeof buf, "%u.%u.%u.%u", (x) >> 24, ((x) >> 16) & 255,     \
           ((x) >> 8) & 255, (x) & 255)
  IP(net + 1, gw);
  IP(mask, m);
  IP(net + 2, lo);
  IP(last - 1, hi);
#undef IP
  int n = snprintf(out, cap,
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
                   name, nat ? "  <forward mode='nat'/>\n" : "", gw, m, lo,
                   hi);
  if (n < 0 || (size_t)n >= cap) {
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
  int n = snprintf(out, cap,
                   "<pool type='dir'>\n"
                   "  <name>%s</name>\n"
                   "  <target>\n"
                   "    <path>%s</path>\n"
                   "  </target>\n"
                   "</pool>\n",
                   name, path);
  if (n < 0 || (size_t)n >= cap) {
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
  int n = snprintf(out, cap,
                   "<volume>\n"
                   "  <name>%s</name>\n"
                   "  <capacity unit='bytes'>%llu</capacity>\n"
                   "  <allocation unit='bytes'>%llu</allocation>\n"
                   "  <target>\n"
                   "    <format type='%s'/>\n"
                   "  </target>\n"
                   "</volume>\n",
                   name, bytes, qcow2 ? 0ULL : bytes, format);
  if (n < 0 || (size_t)n >= cap) {
    snprintf(err, err_cap, "too long");
    return -1;
  }
  return 0;
}

char *ctui_wm_vms_xml(CTUI_WM_VMS *v, int i) {
  char *xml = virDomainGetXMLDesc(
      v->vms[i].dom, VIR_DOMAIN_XML_INACTIVE | VIR_DOMAIN_XML_SECURE);
  if (!xml) {
    error_set(v, "can't read its XML");
  }
  return xml;
}

/* a name like "block.3.rd.bytes": prefix, a number, suffix */
static int counter(const char *name, const char *prefix, const char *suffix) {
  size_t pl = strlen(prefix);
  if (strncmp(name, prefix, pl)) {
    return 0;
  }
  const char *p = name + pl;
  if (*p < '0' || *p > '9') {
    return 0;
  }
  while (*p >= '0' && *p <= '9') {
    p++;
  }
  return !strcmp(p, suffix);
}

static unsigned long long ull(const virTypedParameter *p) {
  switch (p->type) {
  case VIR_TYPED_PARAM_ULLONG:
    return p->value.ul;
  case VIR_TYPED_PARAM_LLONG:
    return p->value.l > 0 ? (unsigned long long)p->value.l : 0;
  case VIR_TYPED_PARAM_UINT:
    return p->value.ui;
  case VIR_TYPED_PARAM_INT:
    return p->value.i > 0 ? (unsigned long long)p->value.i : 0;
  default:
    return 0;
  }
}

void ctui_wm_vms_sample_parse(const virTypedParameter *params, int n,
                              CTUI_WM_VMS_SAMPLE *s) {
  long long at = s->at_ms;
  memset(s, 0, sizeof *s);
  s->at_ms = at;
  for (int i = 0; i < n; i++) {
    const char *f = params[i].field;
    unsigned long long x = ull(&params[i]);
    if (!strcmp(f, "cpu.time")) {
      s->cpu_ns = x;
    } else if (!strcmp(f, "balloon.current")) {
      s->balloon_kib = x;
    } else if (!strcmp(f, "balloon.rss")) {
      s->rss_kib = x;
    } else if (!strcmp(f, "vcpu.current")) {
      s->vcpus = (int)x;
    } else if (counter(f, "block.", ".rd.bytes")) {
      s->rd += x;
    } else if (counter(f, "block.", ".wr.bytes")) {
      s->wr += x;
    } else if (counter(f, "net.", ".rx.bytes")) {
      s->rx += x;
    } else if (counter(f, "net.", ".tx.bytes")) {
      s->tx += x;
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

int ctui_wm_vms_stats(CTUI_WM_VMS *v, long long now_ms) {
  if (!v->conn) {
    return -1;
  }
  virDomainStatsRecordPtr *recs = NULL;
  unsigned what = VIR_DOMAIN_STATS_CPU_TOTAL | VIR_DOMAIN_STATS_BALLOON |
                  VIR_DOMAIN_STATS_VCPU | VIR_DOMAIN_STATS_INTERFACE |
                  VIR_DOMAIN_STATS_BLOCK;
  int n = virConnectGetAllDomainStats(
      v->conn, what, &recs, VIR_CONNECT_GET_ALL_DOMAINS_STATS_ACTIVE);
  if (n < 0) {
    error_set(v, "can't read the stats");
    return -1;
  }
  for (int i = 0; i < n; i++) {
    char uuid[VIR_UUID_STRING_BUFLEN];
    if (virDomainGetUUIDString(recs[i]->dom, uuid) < 0) {
      continue;
    }
    int k = ctui_wm_vms_find(v, uuid);
    if (k < 0) {
      continue; /* started since the last refresh: next time */
    }
    CTUI_WM_VM *vm = &v->vms[k];
    CTUI_WM_VMS_SAMPLE s = {.at_ms = now_ms};
    ctui_wm_vms_sample_parse(recs[i]->params, recs[i]->nparams, &s);
    if (vm->have_last) {
      ctui_wm_vms_rates(&vm->last, &s, &vm->rates);
      vm->have_rates = 1;
      if (vm->hist_count == CTUI_WM_VMS_HISTORY) {
        memmove(vm->hist, vm->hist + 1, CTUI_WM_VMS_HISTORY - 1);
        vm->hist_count--;
      }
      vm->hist[vm->hist_count++] = (unsigned char)(vm->rates.cpu + 0.5);
    }
    vm->last = s;
    vm->have_last = 1;
    if (s.balloon_kib) {
      vm->mem_kib = s.balloon_kib;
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

const char *ctui_wm_vms_action_name(CTUI_WM_VMS_ACTION a) {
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
  return (unsigned)a < sizeof names / sizeof *names ? names[a] : "?";
}

/* the snapshot actions (a named one, or a new one from its XML) */
static int snap_do(virDomainPtr dom, CTUI_WM_VMS_ACTION a, const char *arg) {
  if (a == CTUI_WM_VMS_SNAP_TAKE) {
    virDomainSnapshotPtr s = virDomainSnapshotCreateXML(dom, arg, 0);
    if (s) {
      virDomainSnapshotFree(s);
    }
    return s ? 0 : -1;
  }
  virDomainSnapshotPtr s = virDomainSnapshotLookupByName(dom, arg, 0);
  if (!s) {
    return -1;
  }
  int rc = a == CTUI_WM_VMS_SNAP_REVERT
               ? virDomainRevertToSnapshot(s, 0)
               : virDomainSnapshotDelete(
                     s, a == CTUI_WM_VMS_SNAP_DELETE_TREE
                            ? VIR_DOMAIN_SNAPSHOT_DELETE_CHILDREN
                            : 0);
  virDomainSnapshotFree(s);
  return rc;
}

/* defining, forgetting, creating networks and pools; volumes */
static int define_do(virConnectPtr conn, const char *uuid,
                     CTUI_WM_VMS_ACTION a, const char *arg) {
  int rc = -1;
  switch (a) {
  case CTUI_WM_VMS_NET_DEFINE:
  case CTUI_WM_VMS_NET_CREATE: {
    virNetworkPtr n = virNetworkDefineXML(conn, arg);
    rc = n ? 0 : -1;
    if (n && a == CTUI_WM_VMS_NET_CREATE) {
      rc = virNetworkCreate(n) < 0 || virNetworkSetAutostart(n, 1) < 0 ? -1 : 0;
    }
    if (n) {
      virNetworkFree(n);
    }
    break;
  }
  case CTUI_WM_VMS_POOL_DEFINE:
  case CTUI_WM_VMS_POOL_CREATE: {
    virStoragePoolPtr p = virStoragePoolDefineXML(conn, arg, 0);
    rc = p ? 0 : -1;
    if (p && a == CTUI_WM_VMS_POOL_CREATE) {
      /* build: the folder made if it isn't there */
      rc = virStoragePoolBuild(p, 0) < 0 || virStoragePoolCreate(p, 0) < 0 ||
                   virStoragePoolSetAutostart(p, 1) < 0
               ? -1
               : 0;
    }
    if (p) {
      virStoragePoolFree(p);
    }
    break;
  }
  case CTUI_WM_VMS_NET_UNDEFINE: {
    virNetworkPtr n = virNetworkLookupByUUIDString(conn, uuid);
    if (n) {
      if (virNetworkIsActive(n) == 1) {
        virNetworkDestroy(n);
      }
      rc = virNetworkUndefine(n);
      virNetworkFree(n);
    }
    break;
  }
  case CTUI_WM_VMS_POOL_UNDEFINE: {
    virStoragePoolPtr p = virStoragePoolLookupByUUIDString(conn, uuid);
    if (p) {
      if (virStoragePoolIsActive(p) == 1) {
        virStoragePoolDestroy(p);
      }
      rc = virStoragePoolUndefine(p);
      virStoragePoolFree(p);
    }
    break;
  }
  case CTUI_WM_VMS_VOL_CREATE:
  case CTUI_WM_VMS_VOL_DELETE: {
    virStoragePoolPtr p = virStoragePoolLookupByUUIDString(conn, uuid);
    if (p && a == CTUI_WM_VMS_VOL_CREATE) {
      virStorageVolPtr v = virStorageVolCreateXML(p, arg, 0);
      rc = v ? 0 : -1;
      if (v) {
        virStorageVolFree(v);
      }
    } else if (p) {
      virStorageVolPtr v = virStorageVolLookupByName(p, arg);
      rc = v ? virStorageVolDelete(v, 0) : -1;
      if (v) {
        virStorageVolFree(v);
      }
    }
    if (p) {
      virStoragePoolFree(p);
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
                     CTUI_WM_VMS_ACTION a, const char *arg, char *err,
                     size_t cap) {
  int rc = -1;
  if (a >= CTUI_WM_VMS_NET_START && a <= CTUI_WM_VMS_NET_AUTOSTART_OFF) {
    virNetworkPtr n = virNetworkLookupByUUIDString(conn, uuid);
    if (n) {
      rc = a == CTUI_WM_VMS_NET_START  ? virNetworkCreate(n)
           : a == CTUI_WM_VMS_NET_STOP ? virNetworkDestroy(n)
                                       : virNetworkSetAutostart(
                                             n, a == CTUI_WM_VMS_NET_AUTOSTART_ON);
      virNetworkFree(n);
    }
  } else if (a >= CTUI_WM_VMS_POOL_START && a <= CTUI_WM_VMS_POOL_REFRESH) {
    virStoragePoolPtr p = virStoragePoolLookupByUUIDString(conn, uuid);
    if (p) {
      rc = a == CTUI_WM_VMS_POOL_START     ? virStoragePoolCreate(p, 0)
           : a == CTUI_WM_VMS_POOL_STOP    ? virStoragePoolDestroy(p)
           : a == CTUI_WM_VMS_POOL_REFRESH ? virStoragePoolRefresh(p, 0)
                                           : virStoragePoolSetAutostart(
                                                 p, a == CTUI_WM_VMS_POOL_AUTOSTART_ON);
      virStoragePoolFree(p);
    }
  } else if (a >= CTUI_WM_VMS_NET_DEFINE && a <= CTUI_WM_VMS_VOL_DELETE) {
    rc = define_do(conn, uuid, a, arg);
  } else {
    snprintf(err, cap, "not a libvirt action");
    return -1;
  }
  if (rc < 0) {
    const char *msg = virGetLastErrorMessage();
    snprintf(err, cap, "%s", msg ? msg : "failed");
  }
  return rc < 0 ? -1 : 0;
}

int ctui_wm_vms_do(virConnectPtr conn, const char *uuid, CTUI_WM_VMS_ACTION a,
                   const char *arg, char *err, size_t cap) {
  virSetErrorFunc(NULL, quiet);
  err[0] = '\0';
  if (a >= CTUI_WM_VMS_NET_DEFINE && a != CTUI_WM_VMS_NET_UNDEFINE &&
      a != CTUI_WM_VMS_POOL_UNDEFINE && (!arg || !arg[0])) {
    snprintf(err, cap, "nothing to %s it with", ctui_wm_vms_action_name(a));
    return -1;
  }
  if (a >= CTUI_WM_VMS_NET_START) {
    return object_do(conn, uuid, a, arg, err, cap);
  }
  if (a >= CTUI_WM_VMS_SNAP_TAKE && (!arg || !arg[0])) {
    snprintf(err, cap, "nothing to %s it with", ctui_wm_vms_action_name(a));
    return -1;
  }
  virDomainPtr dom = virDomainLookupByUUIDString(conn, uuid);
  int rc = -1;
  if (dom) {
    switch (a) {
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
      rc = virDomainSetAutostart(dom, a == CTUI_WM_VMS_AUTOSTART_ON);
      break;
    case CTUI_WM_VMS_SNAP_TAKE:
    case CTUI_WM_VMS_SNAP_REVERT:
    case CTUI_WM_VMS_SNAP_DELETE:
    case CTUI_WM_VMS_SNAP_DELETE_TREE:
      rc = snap_do(dom, a, arg);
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

int ctui_wm_vms_job_start(CTUI_WM_VMS_JOB *j, const char *uri,
                          const char *uuid, const char *name,
                          CTUI_WM_VMS_ACTION a, const char *arg,
                          const char *snap) {
  int p[2];
  if (pipe2(p, O_CLOEXEC) < 0) {
    return -1;
  }
  fcntl(p[0], F_SETFL, O_NONBLOCK);
  pid_t pid = fork();
  if (pid < 0) {
    close(p[0]);
    close(p[1]);
    return -1;
  }
  if (pid == 0) {
    /* the child: a connection of its own (the parent's socket is shared,
     * never used here), the message out, _exit (ctui's atexit restores
     * the terminal: the parent's business) */
    signal(SIGPIPE, SIG_IGN);
    int null = open("/dev/null", O_WRONLY);
    if (null >= 0) {
      dup2(null, 2); /* libxml2's schema checks print: never over the UI */
      close(null);
    }
    char err[512] = "";
    virSetErrorFunc(NULL, quiet);
    virConnectPtr c = virConnectOpen(uri && uri[0] ? uri : NULL);
    if (!c) {
      const char *msg = virGetLastErrorMessage();
      snprintf(err, sizeof err, "can't connect: %s", msg ? msg : "?");
    } else {
      ctui_wm_vms_do(c, uuid, a, arg, err, sizeof err);
      virConnectClose(c);
    }
    size_t len = strlen(err);
    for (size_t off = 0; off < len;) {
      ssize_t w = write(p[1], err + off, len - off);
      if (w <= 0) {
        break;
      }
      off += (size_t)w;
    }
    _exit(err[0] ? 1 : 0);
  }
  close(p[1]);
  memset(j, 0, sizeof *j);
  j->pid = pid;
  j->fd = p[0];
  j->action = a;
  snprintf(j->name, sizeof j->name, "%s", name);
  snprintf(j->uuid, sizeof j->uuid, "%s", uuid);
  snprintf(j->snap, sizeof j->snap, "%s", snap ? snap : "");
  ctui_logf(E_INF, "[CTUI_WM:VIRT] %s %s: pid %d\n",
            ctui_wm_vms_action_name(a), name, (int)pid);
  return 0;
}

int ctui_wm_vms_job_run(CTUI_WM_VMS_JOB *j, char *const argv[],
                        const char *name, CTUI_WM_VMS_ACTION a) {
  int p[2];
  if (pipe2(p, O_CLOEXEC) < 0) {
    return -1;
  }
  fcntl(p[0], F_SETFL, O_NONBLOCK);
  pid_t pid = fork();
  if (pid < 0) {
    close(p[0]);
    close(p[1]);
    return -1;
  }
  if (pid == 0) {
    int null = open("/dev/null", O_RDONLY);
    if (null >= 0) {
      dup2(null, 0); /* it never asks: nothing to answer with */
      close(null);
    }
    dup2(p[1], 1);
    dup2(p[1], 2);
    signal(SIGPIPE, SIG_DFL);
    execvp(argv[0], argv);
    dprintf(2, "ERROR can't run %s: %s\n", argv[0], strerror(errno));
    _exit(127);
  }
  close(p[1]);
  memset(j, 0, sizeof *j);
  j->pid = pid;
  j->fd = p[0];
  j->action = a;
  j->cmd = 1;
  snprintf(j->name, sizeof j->name, "%s", name);
  ctui_logf(E_INF, "[CTUI_WM:VIRT] %s %s: %s, pid %d\n",
            ctui_wm_vms_action_name(a), name, argv[0], (int)pid);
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
    size_t n = strlen(j->err);
    while (n && (j->err[n - 1] == '\n' || j->err[n - 1] == ' ')) {
      j->err[--n] = '\0';
    }
    line = strrchr(j->err, '\n');
    line = line ? line + 1 : j->err;
  } else {
    line += strlen("ERROR");
    line += strspn(line, " \t:");
  }
  size_t l = strcspn(line, "\n");
  memmove(j->err, line, l);
  j->err[l] = '\0';
  if (!j->err[0]) {
    snprintf(j->err, sizeof j->err, "it failed");
  }
}

static int done(CTUI_WM_VMS_JOB *j);

int ctui_wm_vms_job_read(CTUI_WM_VMS_JOB *j) {
  for (;;) {
    ssize_t n = read(j->fd, j->err + j->len, sizeof j->err - 1 - j->len);
    if (n > 0) {
      j->len += (size_t)n;
      if (j->len < sizeof j->err - 1) {
        continue;
      }
      if (j->cmd) { /* a command's output: its tail matters, keep half */
        size_t keep = (sizeof j->err - 1) / 2;
        memmove(j->err, j->err + j->len - keep, keep);
        j->len = keep;
        continue;
      }
      char sink[256]; /* a longer message: the rest dropped */
      while (read(j->fd, sink, sizeof sink) > 0) {
      }
      n = 0;
    }
    if (n < 0 && errno == EINTR) {
      continue;
    }
    if (n < 0 && errno == EAGAIN) {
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
    } else if (w && r[1] && r[1] != '\n') {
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
