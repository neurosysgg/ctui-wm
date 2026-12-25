#ifndef CTUI_WM_VMS_VIRT_H
#define CTUI_WM_VMS_VIRT_H

#include "details.h"

#include <libvirt/libvirt.h>

#include <stddef.h>
#include <sys/types.h>

/* ctui-vms' model: one libvirt connection, its domains with their state
 * and live stats, and what's done to them. The UI (main.c) only reads
 * these structs and calls these functions; libvirt stays in here.
 *
 * State follows libvirt's lifecycle events (the connection's event loop
 * is ctui's: virtev.h); the stats are polled (ctui_wm_vms_stats(), once a
 * second) and turned into rates between two samples. Every action runs in
 * a child of its own with a connection of its own (a start or a force off
 * can take seconds; the UI never waits), its error coming back over a
 * pipe (CTUI_WM_VMS_JOB). */

#define CTUI_WM_VMS_HISTORY 64 /* CPU samples kept for the graph */

/* one stats sample (virConnectGetAllDomainStats), the counters summed
 * over the domain's disks and interfaces */
typedef struct {
  long long at_ms;
  unsigned long long cpu_ns;
  unsigned long long rd, wr, rx, tx; /* bytes */
  unsigned long long balloon_kib, rss_kib;
  int vcpus;
} CTUI_WM_VMS_SAMPLE;

/* what changed between two samples, per second */
typedef struct {
  double cpu; /* percent of the domain's vCPUs, 0-100 */
  double rd, wr, rx, tx;
} CTUI_WM_VMS_RATES;

typedef struct {
  virDomainPtr dom;
  char name[128];
  char uuid[VIR_UUID_STRING_BUFLEN];
  int state, reason; /* VIR_DOMAIN_* */
  int persistent, autostart;
  int vcpus;
  unsigned long long mem_kib, max_kib;
  CTUI_WM_VMS_SAMPLE last;
  int have_last;
  CTUI_WM_VMS_RATES rates;
  int have_rates;
  unsigned char hist[CTUI_WM_VMS_HISTORY]; /* CPU %, oldest first */
  int hist_count;
} CTUI_WM_VM;

/* a virtual network: its state here, the rest from its XML */
typedef struct {
  char uuid[VIR_UUID_STRING_BUFLEN];
  int active, autostart, persistent;
  CTUI_WM_VMS_NETINFO info; /* info.name is its name */
} CTUI_WM_VMS_NET;

/* a storage pool */
typedef struct {
  char name[64];
  char uuid[VIR_UUID_STRING_BUFLEN];
  int active, autostart, persistent;
  int state;                                          /* VIR_STORAGE_POOL_* */
  unsigned long long capacity, allocation, available; /* bytes */
  int volumes; /* -1 = unknown (inactive) */
  CTUI_WM_VMS_POOLINFO info;
} CTUI_WM_VMS_POOL;

typedef struct {
  virConnectPtr conn;
  char uri[256];
  CTUI_WM_VM *vms; /* by name */
  int count;
  CTUI_WM_VMS_NET *nets; /* by name; read by ctui_wm_vms_refresh_nets() */
  int net_count;
  CTUI_WM_VMS_POOL *pools; /* by name; ctui_wm_vms_refresh_pools() */
  int pool_count;
  /* the event registrations (domains, networks, pools), -1 = none */
  int lifecycle_id, net_event_id, pool_event_id;
  /* called when an event came or the connection closed (from inside
   * libvirt's dispatch: note it, act later) */
  void (*notify)(void *ctx);
  void *ctx;
  int lost;    /* the connection closed under us: reconnect */
  int changed; /* an event came: refresh */
  char error[256];
} CTUI_WM_VMS;

/* opens uri (NULL = libvirt's default), listens for lifecycle events and
 * the connection closing, keepalives on (with an event loop). 0, or -1
 * with vms->error set */
int ctui_wm_vms_open(CTUI_WM_VMS *vms, const char *uri);

/* closes the connection (if open) and frees the list */
void ctui_wm_vms_close(CTUI_WM_VMS *vms);

/* re-reads the domains (after state->changed, or an action): their state,
 * vCPUs, memory, autostart, keeping each one's stats history. 0, or -1
 * with state->error set */
int ctui_wm_vms_refresh(CTUI_WM_VMS *state);

/* samples every running domain's stats (now_ms: a monotonic clock) and
 * updates their rates and CPU history. 0, or -1 */
int ctui_wm_vms_stats(CTUI_WM_VMS *vms, long long now_ms);

/* re-read the networks / the storage pools. 0, or -1 with vms->error set */
int ctui_wm_vms_refresh_nets(CTUI_WM_VMS *vms);
int ctui_wm_vms_refresh_pools(CTUI_WM_VMS *vms);

/* the network / pool with this uuid, or -1 */
int ctui_wm_vms_net_find(const CTUI_WM_VMS *vms, const char *uuid);
int ctui_wm_vms_pool_find(const CTUI_WM_VMS *vms, const char *uuid);

/* the host's memory and CPU threads (the new-machine form's limits). 0, or
 * -1 */
int ctui_wm_vms_node(CTUI_WM_VMS *vms, unsigned long long *mem_kib, int *cpus);

/* domain i's details: its XML's, its snapshot count, and while it runs
 * the addresses its interfaces got (the DHCP leases). 0, or -1 */
int ctui_wm_vms_details(CTUI_WM_VMS *vms, int i, CTUI_WM_VMS_DETAILS *details);

/* the domain with this uuid, or -1 */
int ctui_wm_vms_find(const CTUI_WM_VMS *vms, const char *uuid);

/* a sample from one domain's stats record; unknown fields are skipped */
void ctui_wm_vms_sample_parse(const virTypedParameter *params, int count,
                              CTUI_WM_VMS_SAMPLE *sample);

/* rates between two samples of one domain (0 if the clock didn't move;
 * a counter that went down -- a restarted domain -- counts as 0) */
void ctui_wm_vms_rates(const CTUI_WM_VMS_SAMPLE *prev,
                       const CTUI_WM_VMS_SAMPLE *cur, CTUI_WM_VMS_RATES *out);

/* "running", "paused", "shut off", ... */
const char *ctui_wm_vms_state_name(int state);

/* why it's in that state, if worth saying ("crashed", "saved", ...), or
 * NULL */
const char *ctui_wm_vms_reason_name(int state, int reason);

/* --- actions --- */

typedef enum {
  CTUI_WM_VMS_START,
  CTUI_WM_VMS_SHUTDOWN,
  CTUI_WM_VMS_REBOOT,
  CTUI_WM_VMS_DESTROY, /* force off */
  CTUI_WM_VMS_SUSPEND,
  CTUI_WM_VMS_RESUME,
  CTUI_WM_VMS_AUTOSTART_ON,
  CTUI_WM_VMS_AUTOSTART_OFF,
  /* these take an argument: */
  CTUI_WM_VMS_SNAP_TAKE,        /* the snapshot's XML (ctui_wm_vms_snap_xml) */
  CTUI_WM_VMS_SNAP_REVERT,      /* a snapshot's name */
  CTUI_WM_VMS_SNAP_DELETE,      /* a snapshot's name; its children stay */
  CTUI_WM_VMS_SNAP_DELETE_TREE, /* a snapshot's name, and its children */
  CTUI_WM_VMS_DEFINE,           /* the domain's new XML (virsh edit's define) */
  /* on a network's / a pool's uuid, no argument: */
  CTUI_WM_VMS_NET_START,
  CTUI_WM_VMS_NET_STOP,
  CTUI_WM_VMS_NET_AUTOSTART_ON,
  CTUI_WM_VMS_NET_AUTOSTART_OFF,
  CTUI_WM_VMS_POOL_START,
  CTUI_WM_VMS_POOL_STOP,
  CTUI_WM_VMS_POOL_AUTOSTART_ON,
  CTUI_WM_VMS_POOL_AUTOSTART_OFF,
  CTUI_WM_VMS_POOL_REFRESH,
  /* on a network's / a pool's uuid, with its new XML (what virsh
   * net-edit / pool-edit save): */
  CTUI_WM_VMS_NET_DEFINE,
  CTUI_WM_VMS_POOL_DEFINE,
  /* on a network's / a pool's uuid: stopped if it runs, then forgotten (a
   * pool's files stay where they are) */
  CTUI_WM_VMS_NET_UNDEFINE,
  CTUI_WM_VMS_POOL_UNDEFINE,
  /* no uuid (""), a new one's XML: defined, (a pool's folder made,)
   * started, autostart on */
  CTUI_WM_VMS_NET_CREATE,
  CTUI_WM_VMS_POOL_CREATE,
  /* on a pool's uuid: a new volume from its XML; a volume (its name)
   * deleted, its data with it */
  CTUI_WM_VMS_VOL_CREATE,
  CTUI_WM_VMS_VOL_DELETE,
  /* no libvirt call: a command (virt-install), ctui_wm_vms_job_run() */
  CTUI_WM_VMS_INSTALL,
} CTUI_WM_VMS_ACTION;

/* "start", "shut down", ... (for messages: "can't %s win10") */
const char *ctui_wm_vms_action_name(CTUI_WM_VMS_ACTION action);

/* does a on the domain uuid over conn, in this process (a job's child;
 * the tests); arg as the action says (NULL for the others). 0, or -1 with
 * libvirt's message in err */
int ctui_wm_vms_do(virConnectPtr conn, const char *uuid,
                   CTUI_WM_VMS_ACTION action, const char *arg, char *err,
                   size_t cap);

/* domain i's snapshots in tree order (details.h), the current one marked:
 * *out malloc'd (free() it; NULL for none). The count, or -1 with
 * vms->error set */
int ctui_wm_vms_snapshots(CTUI_WM_VMS *vms, int i, CTUI_WM_VMS_SNAP **out);

/* domain i's persistent XML, what virsh edit edits (inactive, with its
 * secrets: a graphics password). malloc'd, or NULL with vms->error set */
char *ctui_wm_vms_xml(CTUI_WM_VMS *vms, int i);
/* network i's / pool i's persistent XML (net-edit's, pool-edit's).
 * malloc'd, or NULL with vms->error set */
char *ctui_wm_vms_net_xml(CTUI_WM_VMS *vms, int i);
char *ctui_wm_vms_pool_xml(CTUI_WM_VMS *vms, int i);

/* a storage volume */
typedef struct {
  char name[256];
  char path[4096];
  char format[16]; /* "qcow2", "raw", ... ("" = not said) */
  unsigned long long capacity, allocation; /* bytes */
} CTUI_WM_VMS_VOL;

/* pool i's volumes by name, *out malloc'd (free() it; NULL for none): the
 * count, or -1 with vms->error set (an inactive pool has none to list) */
int ctui_wm_vms_volumes(CTUI_WM_VMS *vms, int i, CTUI_WM_VMS_VOL **out);

/* the XML for something new, into out: 0, or -1 with why in err.
 *  - a network: name (letters, digits, "._-"), an IPv4 subnet
 *    "a.b.c.d/p" (p 8-30; the host takes its first address, DHCP hands
 *    out the rest), nat 1 (the machines reach out through the host) or 0
 *    (isolated: the host and each other only)
 *  - a pool: a folder (absolute) of image files
 *  - a volume: size in bytes, format "qcow2" (grows as it's written) or
 *    "raw" */
int ctui_wm_vms_net_new_xml(const char *name, const char *subnet, int nat,
                            char *out, size_t cap, char *err, size_t err_cap);
int ctui_wm_vms_pool_new_xml(const char *name, const char *dir, char *out,
                             size_t cap, char *err, size_t err_cap);
int ctui_wm_vms_vol_new_xml(const char *name, unsigned long long bytes,
                            const char *format, char *out, size_t cap,
                            char *err, size_t err_cap);

/* an action running in a child: fd is its pipe (read it when readable:
 * ctui_wm_vms_job_read()) */
typedef struct {
  pid_t pid;
  int fd;
  CTUI_WM_VMS_ACTION action;
  char name[128];
  char snap[128]; /* the snapshot it's about ("" = none; for messages) */
  char uuid[VIR_UUID_STRING_BUFLEN];
  char err[512];
  size_t len;
  int cmd; /* a command's: its exit status decides, err its last words */
} CTUI_WM_VMS_JOB;

/* forks a child that opens uri and does a (with arg) on uuid; snap names
 * the snapshot it's about, for messages (NULL = none). 0, or -1 */
int ctui_wm_vms_job_start(CTUI_WM_VMS_JOB *j, const char *uri, const char *uuid,
                          const char *name, CTUI_WM_VMS_ACTION vms_action,
                          const char *arg, const char *snap);

/* forks argv (a command: virt-install), its output into the pipe; done,
 * err is empty when it exited 0, else its ERROR line or its last line.
 * name is the machine it's about, for messages. 0, or -1 with errno
 * (ENOENT: not installed) */
int ctui_wm_vms_job_run(CTUI_WM_VMS_JOB *j, char *const argv[],
                        const char *name, CTUI_WM_VMS_ACTION vms_action);

/* reads what the child said: 1 when it's done (reaped, fd closed, err
 * holds its message or ""), 0 while it isn't */
int ctui_wm_vms_job_read(CTUI_WM_VMS_JOB *j);

#endif
