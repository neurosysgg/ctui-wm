#ifndef CTUI_WM_VMS_DETAILS_H
#define CTUI_WM_VMS_DETAILS_H

#include <stddef.h>

/* What the details pane says about a domain beyond its state: read from
 * its XML (virDomainGetXMLDesc) once per selection, not per refresh.
 * libxml2 does the parsing; libvirt has it loaded already. */

#define CTUI_WM_VMS_DISKS 8
#define CTUI_WM_VMS_NICS 4

typedef struct {
  char device[8];   /* disk, cdrom, floppy, lun */
  char target[16];  /* vda, sdb */
  char source[256]; /* a file, a block device, a pool/volume; "" = empty */
} CTUI_WM_VMS_DISK;

typedef struct {
  char source[64]; /* the network, bridge or device it's on */
  char mac[24];
  char model[16];
  char ip[48]; /* running, from the network's DHCP leases (virt.c) */
} CTUI_WM_VMS_NIC;

typedef struct {
  char title[128];
  char os[96]; /* libosinfo's id without its scheme: microsoft.com/win/10 */
  char machine[32]; /* pc-q35-11.0 */
  char firmware[8]; /* efi, bios; "" = unsaid */
  CTUI_WM_VMS_DISK disks[CTUI_WM_VMS_DISKS];
  int disk_count; /* past CTUI_WM_VMS_DISKS: counted, not kept */
  CTUI_WM_VMS_NIC nics[CTUI_WM_VMS_NICS];
  int nic_count;
  char graphics[48]; /* "spice", "vnc :5901", "spice, vnc"; "" = none */
  int hostdevs;      /* passed-through devices */
  int pci_hostdevs;  /* of them PCI (a GPU, say) */
  int looking_glass; /* an ivshmem region named looking-glass */
  int snapshots;     /* not from the XML: virt.c counts them */
} CTUI_WM_VMS_DETAILS;

/* fills `details` from a domain's XML. 0, or -1 if it doesn't parse
 * (`details` zeroed) */
int ctui_wm_vms_details_parse(const char *xml, size_t len,
                              CTUI_WM_VMS_DETAILS *details);

/* one snapshot of a domain, from its XML (virDomainSnapshotGetXMLDesc) and
 * where it sits in the snapshot tree (virt.c) */
typedef struct {
  char name[128];
  char parent[128]; /* "" = a root */
  char description[256];
  long long created;   /* unix seconds; 0 = unsaid */
  char state[16];      /* the domain's then: running, shutoff, paused, ... */
  char memory[12];     /* its memory: internal, external, no; "" = unsaid */
  int disks, external; /* disks in it, of them kept in overlay files */
  int current;         /* the one the domain runs on from */
  int depth, children; /* in the tree */
} CTUI_WM_VMS_SNAP;

/* fills `snap` from a snapshot's XML (current, depth, children stay 0). 0, or
 * -1 if it doesn't parse (`snap` zeroed) */
int ctui_wm_vms_snap_parse(const char *xml, size_t len, CTUI_WM_VMS_SNAP *snap);

/* the XML that takes a snapshot named name, with a description (NULL or
 * "" = none), escaped. 0, or -1 if it didn't fit in cap */
int ctui_wm_vms_snap_xml(const char *name, const char *description, char *out,
                         size_t cap);

/* puts `count` snapshots in tree order: roots oldest first, each followed by
 * its children (oldest first), depth and children counted. A parent that
 * isn't among them counts as none. */
void ctui_wm_vms_snap_order(CTUI_WM_VMS_SNAP *snap, int count);

/* a virtual network, from its XML (virNetworkGetXMLDesc); its state is
 * virt.c's */
typedef struct {
  char name[64];
  char forward[16]; /* nat, route, open, bridge, ...; "" = isolated */
  char bridge[32];  /* the host's bridge device: virbr0 */
  char ip[64];      /* its first IPv4 (else first) address: 192.168.122.1/24 */
  char dhcp[96];    /* "192.168.122.2 - 192.168.122.254"; "" = none */
} CTUI_WM_VMS_NETINFO;

/* 0, or -1 if it doesn't parse (`netinfo` zeroed) */
int ctui_wm_vms_net_parse(const char *xml, size_t len,
                          CTUI_WM_VMS_NETINFO *netinfo);

/* a storage pool's kind and place, from its XML (virStoragePoolGetXMLDesc);
 * its sizes and state are virt.c's (virStoragePoolGetInfo) */
typedef struct {
  char type[16];  /* dir, logical, disk, netfs, ... */
  char path[256]; /* its target: /var/lib/libvirt/images; "" = none */
} CTUI_WM_VMS_POOLINFO;

int ctui_wm_vms_pool_parse(const char *xml, size_t len,
                           CTUI_WM_VMS_POOLINFO *poolinfo);

#endif
