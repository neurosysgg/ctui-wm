/* A domain's details from its XML (details.h). */
#include "details.h"

#include <libxml/parser.h>
#include <libxml/tree.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int is(const xmlNode *n, const char *name) {
  return n->type == XML_ELEMENT_NODE && !strcmp((const char *)n->name, name);
}

static const xmlNode *child(const xmlNode *n, const char *name) {
  for (const xmlNode *c = n ? n->children : NULL; c; c = c->next) {
    if (is(c, name)) {
      return c;
    }
  }
  return NULL;
}

/* an attribute into out (cap bytes); "" if missing. Returns out. */
static char *attr(const xmlNode *n, const char *name, char *out, size_t cap) {
  out[0] = '\0';
  xmlChar *v = n ? xmlGetProp(n, (const xmlChar *)name) : NULL;
  if (v) {
    snprintf(out, cap, "%s", (const char *)v);
    xmlFree(v);
  }
  return out;
}

static void text(const xmlNode *n, char *out, size_t cap) {
  out[0] = '\0';
  xmlChar *v = n ? xmlNodeGetContent(n) : NULL;
  if (v) {
    snprintf(out, cap, "%s", (const char *)v);
    xmlFree(v);
  }
}

static void disk(const xmlNode *n, CTUI_WM_VMS_DETAILS *d) {
  if (d->disk_count++ >= CTUI_WM_VMS_DISKS) {
    return;
  }
  CTUI_WM_VMS_DISK *k = &d->disks[d->disk_count - 1];
  attr(n, "device", k->device, sizeof k->device);
  attr(child(n, "target"), "dev", k->target, sizeof k->target);
  const xmlNode *src = child(n, "source");
  static const char *const keys[] = {"file", "dev", "dir", "name", "volume"};
  for (size_t i = 0; i < sizeof keys / sizeof *keys && !k->source[0]; i++) {
    attr(src, keys[i], k->source, sizeof k->source);
  }
  char pool[96];
  if (attr(src, "pool", pool, sizeof pool)[0]) {
    char vol[160];
    snprintf(vol, sizeof vol, "%.*s", (int)sizeof vol - 1, k->source);
    snprintf(k->source, sizeof k->source, "%s/%s", pool, vol);
  }
}

static void nic(const xmlNode *n, CTUI_WM_VMS_DETAILS *d) {
  if (d->nic_count >= CTUI_WM_VMS_NICS) {
    d->nic_count++;
    return;
  }
  CTUI_WM_VMS_NIC *k = &d->nics[d->nic_count++];
  const xmlNode *src = child(n, "source");
  static const char *const keys[] = {"network", "bridge", "dev"};
  for (size_t i = 0; i < sizeof keys / sizeof *keys && !k->source[0]; i++) {
    attr(src, keys[i], k->source, sizeof k->source);
  }
  if (!k->source[0]) {
    attr(n, "type", k->source, sizeof k->source); /* user, ... */
  }
  attr(child(n, "mac"), "address", k->mac, sizeof k->mac);
  attr(child(n, "model"), "type", k->model, sizeof k->model);
}

static void graphics(const xmlNode *n, CTUI_WM_VMS_DETAILS *d) {
  char type[16], port[16], one[40];
  attr(n, "type", type, sizeof type);
  attr(n, "port", port, sizeof port);
  if (port[0] && port[0] != '-' && strcmp(port, "0")) {
    snprintf(one, sizeof one, "%s :%s", type, port);
  } else {
    snprintf(one, sizeof one, "%s", type);
  }
  size_t l = strlen(d->graphics);
  snprintf(d->graphics + l, sizeof d->graphics - l, "%s%s", l ? ", " : "",
           one);
}

/* the region looking-glass reads: a <shmem> device, or (older guides) an
 * ivshmem device on QEMU's own command line */
static int names_looking_glass(const xmlNode *n) {
  char name[128];
  return strstr(attr(n, "name", name, sizeof name), "looking-glass") ||
         strstr(attr(n, "value", name, sizeof name), "looking-glass");
}

int ctui_wm_vms_details_parse(const char *xml, size_t len,
                              CTUI_WM_VMS_DETAILS *d) {
  memset(d, 0, sizeof *d);
  xmlDoc *doc = xmlReadMemory(xml, (int)len, "domain.xml", NULL,
                              XML_PARSE_NONET | XML_PARSE_NOERROR |
                                  XML_PARSE_NOWARNING);
  const xmlNode *root = doc ? xmlDocGetRootElement(doc) : NULL;
  if (!root || !is(root, "domain")) {
    xmlFreeDoc(doc);
    return -1;
  }
  text(child(root, "title"), d->title, sizeof d->title);
  const xmlNode *os = child(root, "os");
  attr(os, "firmware", d->firmware, sizeof d->firmware);
  if (!d->firmware[0] && child(os, "loader")) {
    snprintf(d->firmware, sizeof d->firmware, "efi");
  }
  attr(child(os, "type"), "machine", d->machine, sizeof d->machine);
  /* <metadata><libosinfo:libosinfo><libosinfo:os id="http://..."/> */
  const xmlNode *osinfo = child(child(root, "metadata"), "libosinfo");
  if (osinfo) {
    char id[128];
    attr(child(osinfo, "os"), "id", id, sizeof id);
    const char *s = strstr(id, "://");
    snprintf(d->os, sizeof d->os, "%.*s", (int)sizeof d->os - 1,
             s ? s + 3 : id);
  }
  const xmlNode *devices = child(root, "devices");
  for (const xmlNode *c = devices ? devices->children : NULL; c;
       c = c->next) {
    if (is(c, "disk")) {
      disk(c, d);
    } else if (is(c, "interface")) {
      nic(c, d);
    } else if (is(c, "graphics")) {
      graphics(c, d);
    } else if (is(c, "hostdev")) {
      char type[16];
      d->hostdevs++;
      d->pci_hostdevs += !strcmp(attr(c, "type", type, sizeof type), "pci");
    } else if (is(c, "shmem") && names_looking_glass(c)) {
      d->looking_glass = 1;
    }
  }
  const xmlNode *qemu = child(root, "commandline");
  for (const xmlNode *c = qemu ? qemu->children : NULL; c; c = c->next) {
    if (is(c, "arg") && names_looking_glass(c)) {
      d->looking_glass = 1;
    }
  }
  xmlFreeDoc(doc);
  return 0;
}

/* --- snapshots --- */

int ctui_wm_vms_snap_parse(const char *xml, size_t len, CTUI_WM_VMS_SNAP *s) {
  memset(s, 0, sizeof *s);
  xmlDoc *doc = xmlReadMemory(xml, (int)len, "snapshot.xml", NULL,
                              XML_PARSE_NONET | XML_PARSE_NOERROR |
                                  XML_PARSE_NOWARNING);
  const xmlNode *root = doc ? xmlDocGetRootElement(doc) : NULL;
  if (!root || !is(root, "domainsnapshot")) {
    xmlFreeDoc(doc);
    return -1;
  }
  text(child(root, "name"), s->name, sizeof s->name);
  text(child(child(root, "parent"), "name"), s->parent, sizeof s->parent);
  text(child(root, "description"), s->description, sizeof s->description);
  text(child(root, "state"), s->state, sizeof s->state);
  char t[32];
  text(child(root, "creationTime"), t, sizeof t);
  s->created = strtoll(t, NULL, 10);
  attr(child(root, "memory"), "snapshot", s->memory, sizeof s->memory);
  const xmlNode *disks = child(root, "disks");
  for (const xmlNode *c = disks ? disks->children : NULL; c; c = c->next) {
    char how[16];
    if (!is(c, "disk") ||
        !strcmp(attr(c, "snapshot", how, sizeof how), "no")) {
      continue;
    }
    s->disks++;
    s->external += !strcmp(how, "external");
  }
  xmlFreeDoc(doc);
  return 0;
}

/* src into out at *at, XML-escaped; -1 once it doesn't fit */
static int put_escaped(char *out, size_t cap, size_t *at, const char *src) {
  for (const char *p = src; *p; p++) {
    const char *e = *p == '&'   ? "&amp;"
                    : *p == '<' ? "&lt;"
                    : *p == '>' ? "&gt;"
                                : NULL;
    char one[2] = {*p, '\0'};
    const char *w = e ? e : one;
    size_t l = strlen(w);
    if (*at + l >= cap) {
      return -1;
    }
    memcpy(out + *at, w, l);
    *at += l;
  }
  out[*at] = '\0';
  return 0;
}

static int put(char *out, size_t cap, size_t *at, const char *s) {
  size_t l = strlen(s);
  if (*at + l >= cap) {
    return -1;
  }
  memcpy(out + *at, s, l + 1);
  *at += l;
  return 0;
}

int ctui_wm_vms_snap_xml(const char *name, const char *description,
                         char *out, size_t cap) {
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

static int has(const CTUI_WM_VMS_SNAP *s, int n, const char *name) {
  for (int i = 0; name[0] && i < n; i++) {
    if (!strcmp(s[i].name, name)) {
      return 1;
    }
  }
  return 0;
}

/* appends parent's children (oldest first) and theirs to out, from in */
static void place(const CTUI_WM_VMS_SNAP *in, int n, unsigned char *used,
                  const char *parent, int depth, CTUI_WM_VMS_SNAP *out,
                  int *at) {
  for (;;) {
    int pick = -1;
    for (int i = 0; i < n; i++) {
      int root = !has(in, n, in[i].parent);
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
    int me = (*at)++;
    out[me] = in[pick];
    out[me].depth = depth;
    out[me].children = 0;
    int before = *at;
    place(in, n, used, in[pick].name, depth + 1, out, at);
    for (int i = before; i < *at; i++) {
      out[me].children += out[i].depth == depth + 1;
    }
  }
}

void ctui_wm_vms_snap_order(CTUI_WM_VMS_SNAP *s, int n) {
  if (n <= 0) {
    return;
  }
  CTUI_WM_VMS_SNAP *out = malloc(sizeof *out * (size_t)n);
  unsigned char *used = calloc((size_t)n, 1);
  if (!out || !used) {
    free(out);
    free(used);
    return; /* left as it was */
  }
  int at = 0;
  place(s, n, used, NULL, 0, out, &at);
  /* a cycle (a broken tree) never reaches its members: after the rest */
  for (int i = 0; i < n; i++) {
    if (!used[i]) {
      out[at] = s[i];
      out[at].depth = 0;
      out[at++].children = 0;
    }
  }
  memcpy(s, out, sizeof *out * (size_t)n);
  free(out);
  free(used);
}

/* --- networks and pools --- */

static xmlDoc *doc_of(const char *xml, size_t len, const char *root_name,
                      const xmlNode **root) {
  xmlDoc *doc = xmlReadMemory(xml, (int)len, "object.xml", NULL,
                              XML_PARSE_NONET | XML_PARSE_NOERROR |
                                  XML_PARSE_NOWARNING);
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
  unsigned a, b, c, d;
  if (sscanf(mask, "%u.%u.%u.%u", &a, &b, &c, &d) != 4 || a > 255 ||
      b > 255 || c > 255 || d > 255) {
    return -1;
  }
  unsigned long m = (unsigned long)a << 24 | b << 16 | c << 8 | d;
  int bits = 0;
  while (bits < 32 && (m & (1ul << (31 - bits)))) {
    bits++;
  }
  return (m & ((1ul << (32 - bits)) - 1)) ? -1 : bits;
}

int ctui_wm_vms_net_parse(const char *xml, size_t len,
                          CTUI_WM_VMS_NETINFO *n) {
  memset(n, 0, sizeof *n);
  const xmlNode *root;
  xmlDoc *doc = doc_of(xml, len, "network", &root);
  if (!doc) {
    return -1;
  }
  text(child(root, "name"), n->name, sizeof n->name);
  attr(child(root, "forward"), "mode", n->forward, sizeof n->forward);
  if (!n->forward[0] && child(root, "forward")) {
    snprintf(n->forward, sizeof n->forward, "nat"); /* the default mode */
  }
  attr(child(root, "bridge"), "name", n->bridge, sizeof n->bridge);
  const xmlNode *ip = NULL;
  for (const xmlNode *c = root->children; c; c = c->next) {
    char family[8];
    if (!is(c, "ip")) {
      continue;
    }
    attr(c, "family", family, sizeof family);
    if (!ip || (!family[0] || !strcmp(family, "ipv4"))) {
      ip = c;
      if (!family[0] || !strcmp(family, "ipv4")) {
        break;
      }
    }
  }
  if (ip) {
    char addr[40], mask[20], pre[8];
    attr(ip, "address", addr, sizeof addr);
    attr(ip, "prefix", pre, sizeof pre);
    int bits = pre[0] ? atoi(pre)
               : attr(ip, "netmask", mask, sizeof mask)[0] ? prefix_of(mask)
                                                            : -1;
    if (bits >= 0 && bits <= 128) {
      snprintf(n->ip, sizeof n->ip, "%.39s/%d", addr, bits);
    } else {
      snprintf(n->ip, sizeof n->ip, "%s", addr);
    }
    const xmlNode *range = child(child(ip, "dhcp"), "range");
    if (range) {
      char from[40], to[40];
      attr(range, "start", from, sizeof from);
      attr(range, "end", to, sizeof to);
      snprintf(n->dhcp, sizeof n->dhcp, "%s - %s", from, to);
    }
  }
  xmlFreeDoc(doc);
  return 0;
}

int ctui_wm_vms_pool_parse(const char *xml, size_t len,
                           CTUI_WM_VMS_POOLINFO *p) {
  memset(p, 0, sizeof *p);
  const xmlNode *root;
  xmlDoc *doc = doc_of(xml, len, "pool", &root);
  if (!doc) {
    return -1;
  }
  attr(root, "type", p->type, sizeof p->type);
  text(child(child(root, "target"), "path"), p->path, sizeof p->path);
  if (!p->path[0]) { /* a pool without a target: its source */
    const xmlNode *src = child(root, "source");
    attr(child(src, "dir"), "path", p->path, sizeof p->path);
    if (!p->path[0]) {
      attr(child(src, "device"), "path", p->path, sizeof p->path);
    }
    if (!p->path[0]) {
      text(child(src, "name"), p->path, sizeof p->path);
    }
  }
  xmlFreeDoc(doc);
  return 0;
}
