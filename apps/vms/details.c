/* A domain's details from its XML (details.h). */
#include "details.h"

#include <libxml/parser.h>
#include <libxml/tree.h>

#include <stdio.h>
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
