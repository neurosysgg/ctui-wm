/* A domain's details from its XML (details.h). */
#include "details.h"

#include <libxml/parser.h>
#include <libxml/tree.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int is(const xmlNode *node, const char *name) {
  return node->type == XML_ELEMENT_NODE &&
         !strcmp((const char *)node->name, name);
}

static const xmlNode *child(const xmlNode *node, const char *name) {
  for (const xmlNode *child = node ? node->children : NULL; child;
       child = child->next) {
    if (is(child, name)) {
      return child;
    }
  }

  return NULL;
}

/* an attribute into out (cap bytes); "" if missing. Returns out. */
static char *attr(const xmlNode *node, const char *name, char *out,
                  size_t cap) {
  out[0] = '\0';
  xmlChar *prop = node ? xmlGetProp(node, (const xmlChar *)name) : NULL;

  if (prop) {
    snprintf(out, cap, "%s", (const char *)prop);
    xmlFree(prop);
  }

  return out;
}

static void text(const xmlNode *node, char *out, size_t cap) {
  out[0] = '\0';
  xmlChar *content = node ? xmlNodeGetContent(node) : NULL;

  if (content) {
    snprintf(out, cap, "%s", (const char *)content);
    xmlFree(content);
  }
}

static void disk(const xmlNode *node, CTUI_WM_VMS_DETAILS *details) {
  if (details->disk_count++ >= CTUI_WM_VMS_DISKS) {
    return;
  }

  CTUI_WM_VMS_DISK *vms_disk = &details->disks[details->disk_count - 1];
  attr(node, "device", vms_disk->device, sizeof vms_disk->device);
  attr(child(node, "target"), "dev", vms_disk->target, sizeof vms_disk->target);
  const xmlNode *src = child(node, "source");
  static const char *const keys[] = {"file", "dev", "dir", "name", "volume"};

  for (size_t i = 0; i < sizeof keys / sizeof *keys && !vms_disk->source[0];
       i++) {
    attr(src, keys[i], vms_disk->source, sizeof vms_disk->source);
  }

  char pool[96];
  if (attr(src, "pool", pool, sizeof pool)[0]) {
    char vol[160];
    snprintf(vol, sizeof vol, "%.*s", (int)sizeof vol - 1, vms_disk->source);
    snprintf(vms_disk->source, sizeof vms_disk->source, "%s/%s", pool, vol);
  }
}

static void nic(const xmlNode *node, CTUI_WM_VMS_DETAILS *details) {
  if (details->nic_count >= CTUI_WM_VMS_NICS) {
    details->nic_count++;
    return;
  }

  CTUI_WM_VMS_NIC *vms_nic = &details->nics[details->nic_count++];
  const xmlNode *src = child(node, "source");
  static const char *const keys[] = {"network", "bridge", "dev"};

  for (size_t i = 0; i < sizeof keys / sizeof *keys && !vms_nic->source[0];
       i++) {
    attr(src, keys[i], vms_nic->source, sizeof vms_nic->source);
  }

  if (!vms_nic->source[0]) {
    attr(node, "type", vms_nic->source, sizeof vms_nic->source); /* user, ... */
  }

  attr(child(node, "mac"), "address", vms_nic->mac, sizeof vms_nic->mac);
  attr(child(node, "model"), "type", vms_nic->model, sizeof vms_nic->model);
}

static void graphics(const xmlNode *node, CTUI_WM_VMS_DETAILS *details) {
  char type[16];
  char port[16];
  char one[40];

  attr(node, "type", type, sizeof type);
  attr(node, "port", port, sizeof port);

  if (port[0] && port[0] != '-' && strcmp(port, "0")) {
    snprintf(one, sizeof one, "%s :%s", type, port);
  }

  else {
    snprintf(one, sizeof one, "%s", type);
  }

  size_t len = strlen(details->graphics);
  snprintf(details->graphics + len, sizeof details->graphics - len, "%s%s",
           len ? ", " : "", one);
}

/* the region looking-glass reads: a <shmem> device, or (older guides) an
 * ivshmem device on QEMU's own command line */
static int names_looking_glass(const xmlNode *node) {
  char name[128];
  return strstr(attr(node, "name", name, sizeof name), "looking-glass") ||
         strstr(attr(node, "value", name, sizeof name), "looking-glass");
}

int ctui_wm_vms_details_parse(const char *xml, size_t len,
                              CTUI_WM_VMS_DETAILS *details) {
  memset(details, 0, sizeof *details);
  xmlDoc *doc =
      xmlReadMemory(xml, (int)len, "domain.xml", NULL,
                    XML_PARSE_NONET | XML_PARSE_NOERROR | XML_PARSE_NOWARNING);
  const xmlNode *root = doc ? xmlDocGetRootElement(doc) : NULL;

  if (!root || !is(root, "domain")) {
    xmlFreeDoc(doc);
    return -1;
  }

  text(child(root, "title"), details->title, sizeof details->title);
  const xmlNode *os_node = child(root, "os");

  attr(os_node, "firmware", details->firmware, sizeof details->firmware);
  if (!details->firmware[0] && child(os_node, "loader")) {
    snprintf(details->firmware, sizeof details->firmware, "efi");
  }

  attr(child(os_node, "type"), "machine", details->machine,
       sizeof details->machine);
  /* <metadata><libosinfo:libosinfo><libosinfo:os id="http://..."/> */
  const xmlNode *osinfo = child(child(root, "metadata"), "libosinfo");

  if (osinfo) {
    char id[128];
    attr(child(osinfo, "os"), "id", id, sizeof id);
    const char *text = strstr(id, "://");

    snprintf(details->os, sizeof details->os, "%.*s",
             (int)sizeof details->os - 1, text ? text + 3 : id);
  }

  const xmlNode *devices = child(root, "devices");
  for (const xmlNode *child = devices ? devices->children : NULL; child;
       child = child->next) {
    if (is(child, "disk")) {
      disk(child, details);
    }

    else if (is(child, "interface")) {
      nic(child, details);
    }

    else if (is(child, "graphics")) {
      graphics(child, details);
    }

    else if (is(child, "hostdev")) {
      char type[16];
      details->hostdevs++;
      details->pci_hostdevs +=
          !strcmp(attr(child, "type", type, sizeof type), "pci");
    }

    else if (is(child, "shmem") && names_looking_glass(child)) {
      details->looking_glass = 1;
    }
  }

  const xmlNode *qemu = child(root, "commandline");
  for (const xmlNode *child = qemu ? qemu->children : NULL; child;
       child = child->next) {
    if (is(child, "arg") && names_looking_glass(child)) {
      details->looking_glass = 1;
    }
  }

  xmlFreeDoc(doc);
  return 0;
}

/* --- snapshots --- */

int ctui_wm_vms_snap_parse(const char *xml, size_t len,
                           CTUI_WM_VMS_SNAP *snap) {
  memset(snap, 0, sizeof *snap);
  xmlDoc *doc =
      xmlReadMemory(xml, (int)len, "snapshot.xml", NULL,
                    XML_PARSE_NONET | XML_PARSE_NOERROR | XML_PARSE_NOWARNING);
  const xmlNode *root = doc ? xmlDocGetRootElement(doc) : NULL;

  if (!root || !is(root, "domainsnapshot")) {
    xmlFreeDoc(doc);
    return -1;
  }

  text(child(root, "name"), snap->name, sizeof snap->name);
  text(child(child(root, "parent"), "name"), snap->parent, sizeof snap->parent);
  text(child(root, "description"), snap->description, sizeof snap->description);
  text(child(root, "state"), snap->state, sizeof snap->state);
  char title[32];

  text(child(root, "creationTime"), title, sizeof title);
  snap->created = strtoll(title, NULL, 10);
  attr(child(root, "memory"), "snapshot", snap->memory, sizeof snap->memory);
  const xmlNode *disks = child(root, "disks");

  for (const xmlNode *child = disks ? disks->children : NULL; child;
       child = child->next) {
    char how[16];
    if (!is(child, "disk") ||
        !strcmp(attr(child, "snapshot", how, sizeof how), "no")) {
      continue;
    }

    snap->disks++;
    snap->external += !strcmp(how, "external");
  }

  xmlFreeDoc(doc);
  return 0;
}

/* src into out at *at, XML-escaped; -1 once it doesn't fit */
static int put_escaped(char *out, size_t cap, size_t *at, const char *src) {
  for (const char *cur = src; *cur; cur++) {
    const char *end = *cur == '&'   ? "&amp;"
                      : *cur == '<' ? "&lt;"
                      : *cur == '>' ? "&gt;"
                                    : NULL;
    char one[2] = {*cur, '\0'};
    const char *w = end ? end : one;
    size_t len = strlen(w);

    if (*at + len >= cap) {
      return -1;
    }

    memcpy(out + *at, w, len);
    *at += len;
  }

  out[*at] = '\0';
  return 0;
}

static int put(char *out, size_t cap, size_t *at, const char *text) {
  size_t len = strlen(text);
  if (*at + len >= cap) {
    return -1;
  }

  memcpy(out + *at, text, len + 1);
  *at += len;
  return 0;
}

int ctui_wm_vms_snap_xml(const char *name, const char *description, char *out,
                         size_t cap) {
  size_t at = 0;
  if (!cap) {
    return -1;
  }

  out[0] = '\0';
  int rc = put(out, cap, &at, "<domainsnapshot><name>") ||
           put_escaped(out, cap, &at, name) || put(out, cap, &at, "</name>");

  if (!rc && description && description[0]) {
    rc = put(out, cap, &at, "<description>") ||
         put_escaped(out, cap, &at, description) ||
         put(out, cap, &at, "</description>");
  }

  rc = rc || put(out, cap, &at, "</domainsnapshot>");
  return rc ? -1 : 0;
}

static int has(const CTUI_WM_VMS_SNAP *snap, int count, const char *name) {
  for (int i = 0; name[0] && i < count; i++) {
    if (!strcmp(snap[i].name, name)) {
      return 1;
    }
  }

  return 0;
}

/* appends parent's children (oldest first) and theirs to out, from in */
static void place(const CTUI_WM_VMS_SNAP *in, int count, unsigned char *used,
                  const char *parent, int depth, CTUI_WM_VMS_SNAP *out,
                  int *at) {
  for (;;) {
    int pick = -1;
    for (int i = 0; i < count; i++) {
      int root = !has(in, count, in[i].parent);
      if (used[i] || (parent ? root || strcmp(in[i].parent, parent) : !root)) {
        continue;
      }

      if (pick < 0 || in[i].created < in[pick].created ||
          (in[i].created == in[pick].created &&
           strcmp(in[i].name, in[pick].name) < 0)) {
        pick = i;
      }
    }

    if (pick < 0) {
      return;
    }

    used[pick] = 1;
    int own_at = (*at)++;

    out[own_at] = in[pick];
    out[own_at].depth = depth;
    out[own_at].children = 0;
    int before = *at;

    place(in, count, used, in[pick].name, depth + 1, out, at);
    for (int i = before; i < *at; i++) {
      out[own_at].children += out[i].depth == depth + 1;
    }
  }
}

void ctui_wm_vms_snap_order(CTUI_WM_VMS_SNAP *snap, int count) {
  if (count <= 0) {
    return;
  }

  CTUI_WM_VMS_SNAP *out = malloc(sizeof *out * (size_t)count);
  unsigned char *used = calloc((size_t)count, 1);

  if (!out || !used) {
    free(out);
    free(used);
    return; /* left as it was */
  }

  int at = 0;
  place(snap, count, used, NULL, 0, out, &at);

  /* a cycle (a broken tree) never reaches its members: after the rest */
  for (int i = 0; i < count; i++) {
    if (!used[i]) {
      out[at] = snap[i];
      out[at].depth = 0;
      out[at++].children = 0;
    }
  }

  memcpy(snap, out, sizeof *out * (size_t)count);
  free(out);
  free(used);
}

/* --- networks and pools --- */

static xmlDoc *doc_of(const char *xml, size_t len, const char *root_name,
                      const xmlNode **root) {
  xmlDoc *doc =
      xmlReadMemory(xml, (int)len, "object.xml", NULL,
                    XML_PARSE_NONET | XML_PARSE_NOERROR | XML_PARSE_NOWARNING);
  *root = doc ? xmlDocGetRootElement(doc) : NULL;

  if (!*root || !is(*root, root_name)) {
    xmlFreeDoc(doc);
    *root = NULL;
    return NULL;
  }

  return doc;
}

/* 255.255.255.0 -> 24; -1 if it isn't a netmask */
static int prefix_of(const char *mask) {
  unsigned a;
  unsigned b;
  unsigned c;
  unsigned d;

  if (sscanf(mask, "%u.%u.%u.%u", &a, &b, &c, &d) != 4 || a > 255 || b > 255 ||
      c > 255 || d > 255) {
    return -1;
  }

  unsigned long mask_bits = (unsigned long)a << 24 | b << 16 | c << 8 | d;
  int bits = 0;

  while (bits < 32 && (mask_bits & (1ul << (31 - bits)))) {
    bits++;
  }

  return (mask_bits & ((1ul << (32 - bits)) - 1)) ? -1 : bits;
}

int ctui_wm_vms_net_parse(const char *xml, size_t len,
                          CTUI_WM_VMS_NETINFO *netinfo) {
  memset(netinfo, 0, sizeof *netinfo);
  const xmlNode *root;
  xmlDoc *doc = doc_of(xml, len, "network", &root);

  if (!doc) {
    return -1;
  }

  text(child(root, "name"), netinfo->name, sizeof netinfo->name);
  attr(child(root, "forward"), "mode", netinfo->forward,
       sizeof netinfo->forward);

  if (!netinfo->forward[0] && child(root, "forward")) {
    snprintf(netinfo->forward, sizeof netinfo->forward,
             "nat"); /* the default mode */
  }

  attr(child(root, "bridge"), "name", netinfo->bridge, sizeof netinfo->bridge);
  const xmlNode *ip = NULL;

  for (const xmlNode *child = root->children; child; child = child->next) {
    char family[8];
    if (!is(child, "ip")) {
      continue;
    }

    attr(child, "family", family, sizeof family);
    if (!ip || (!family[0] || !strcmp(family, "ipv4"))) {
      ip = child;
      if (!family[0] || !strcmp(family, "ipv4")) {
        break;
      }
    }
  }

  if (ip) {
    char addr[40];
    char mask[20];
    char pre[8];

    attr(ip, "address", addr, sizeof addr);
    attr(ip, "prefix", pre, sizeof pre);
    int bits = pre[0]                                      ? atoi(pre)
               : attr(ip, "netmask", mask, sizeof mask)[0] ? prefix_of(mask)
                                                           : -1;

    if (bits >= 0 && bits <= 128) {
      snprintf(netinfo->ip, sizeof netinfo->ip, "%.39s/%d", addr, bits);
    }

    else {
      snprintf(netinfo->ip, sizeof netinfo->ip, "%s", addr);
    }

    const xmlNode *range = child(child(ip, "dhcp"), "range");
    if (range) {
      char from[40];
      char to[40];

      attr(range, "start", from, sizeof from);
      attr(range, "end", to, sizeof to);
      snprintf(netinfo->dhcp, sizeof netinfo->dhcp, "%s - %s", from, to);
    }
  }

  xmlFreeDoc(doc);
  return 0;
}

int ctui_wm_vms_pool_parse(const char *xml, size_t len,
                           CTUI_WM_VMS_POOLINFO *poolinfo) {
  memset(poolinfo, 0, sizeof *poolinfo);
  const xmlNode *root;
  xmlDoc *doc = doc_of(xml, len, "pool", &root);

  if (!doc) {
    return -1;
  }

  attr(root, "type", poolinfo->type, sizeof poolinfo->type);
  text(child(child(root, "target"), "path"), poolinfo->path,
       sizeof poolinfo->path);

  if (!poolinfo->path[0]) {
    /* a pool without a target: its source */
    const xmlNode *src = child(root, "source");
    attr(child(src, "dir"), "path", poolinfo->path, sizeof poolinfo->path);

    if (!poolinfo->path[0]) {
      attr(child(src, "device"), "path", poolinfo->path, sizeof poolinfo->path);
    }

    if (!poolinfo->path[0]) {
      text(child(src, "name"), poolinfo->path, sizeof poolinfo->path);
    }
  }

  xmlFreeDoc(doc);
  return 0;
}
