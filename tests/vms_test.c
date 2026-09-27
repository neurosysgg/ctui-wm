/* ctui-vms (apps/vms/): a stats record into a sample and two samples into
 * rates, a domain's XML into its details, snapshots' XML and their tree,
 * networks' and pools' XML, a new machine's virt-install command, the
 * viewer command, and against libvirt's in-process test driver
 * (test:///default, no daemon) the event loop on ctui's, the list,
 * lifecycle events and actions, snapshots, a define (virsh edit's),
 * networks and pools, an action's child and a command's. */
#define _GNU_SOURCE

#include "vms/details.h"
#include "vms/install.h"
#include "vms/viewer.h"
#include "vms/virt.h"
#include "vms/virtev.h"

#include "base/config.h"

#include "ctui.h"
#include "ctui_test.h"

#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static virTypedParameter ull(const char *field, unsigned long long v) {
  virTypedParameter p = {.type = VIR_TYPED_PARAM_ULLONG};
  snprintf(p.field, sizeof p.field, "%s", field);
  p.value.ul = v;
  return p;
}

static virTypedParameter uint_(const char *field, unsigned v) {
  virTypedParameter p = {.type = VIR_TYPED_PARAM_UINT};
  snprintf(p.field, sizeof p.field, "%s", field);
  p.value.ui = v;
  return p;
}

static void test_sample(void) {
  virTypedParameter ps[] = {
      ull("cpu.time", 5000000000ULL),  uint_("vcpu.current", 2),
      ull("balloon.current", 1048576), ull("balloon.rss", 524288),
      uint_("block.count", 2),         ull("block.0.rd.bytes", 100),
      ull("block.1.rd.bytes", 50),     ull("block.0.rd.reqs", 999),
      ull("block.0.wr.bytes", 7),      uint_("net.count", 1),
      ull("net.0.rx.bytes", 1000),     ull("net.0.tx.bytes", 10),
      ull("net.0.rx.pkts", 555),       ull("block.x.rd.bytes", 1),
  };
  CTUI_WM_VMS_SAMPLE s = {.at_ms = 1000};
  ctui_wm_vms_sample_parse(ps, sizeof ps / sizeof *ps, &s);
  CTUI_TEST_ASSERT(s.at_ms == 1000, "sample: the clock kept");
  CTUI_TEST_ASSERT(s.cpu_ns == 5000000000ULL && s.vcpus == 2,
                   "sample: cpu.time, vcpu.current");
  CTUI_TEST_ASSERT(s.balloon_kib == 1048576 && s.rss_kib == 524288,
                   "sample: balloon current and rss");
  CTUI_TEST_ASSERT(s.rd == 150 && s.wr == 7,
                   "sample: disks summed, requests and odd names skipped "
                   "(rd %llu)",
                   s.rd);
  CTUI_TEST_ASSERT(s.rx == 1000 && s.tx == 10, "sample: interfaces summed");

  /* two vCPUs, 1 s of CPU time over 1 s: half of them */
  CTUI_WM_VMS_SAMPLE a = {.at_ms = 0, .cpu_ns = 0, .rd = 0, .rx = 500,
                          .vcpus = 2};
  CTUI_WM_VMS_SAMPLE b = {.at_ms = 2000, .cpu_ns = 2000000000ULL,
                          .rd = 4096, .rx = 100, .vcpus = 2};
  CTUI_WM_VMS_RATES r;
  ctui_wm_vms_rates(&a, &b, &r);
  CTUI_TEST_ASSERT(r.cpu > 49.9 && r.cpu < 50.1, "rates: CPU %.1f%%", r.cpu);
  CTUI_TEST_ASSERT(r.rd > 2047 && r.rd < 2049, "rates: bytes per second");
  CTUI_TEST_ASSERT(r.rx == 0, "rates: a counter going down counts as 0");
  b.at_ms = 0;
  ctui_wm_vms_rates(&a, &b, &r);
  CTUI_TEST_ASSERT(r.cpu == 0 && r.rd == 0, "rates: no time, no rates");
  b.at_ms = 1000;
  b.cpu_ns = 9000000000ULL;
  ctui_wm_vms_rates(&a, &b, &r);
  CTUI_TEST_ASSERT(r.cpu == 100, "rates: CPU capped at 100%%");
}

static const char XML[] =
    "<domain type='kvm'>\n"
    "  <name>win10</name>\n"
    "  <title>Games</title>\n"
    "  <metadata>\n"
    "    <libosinfo:libosinfo xmlns:libosinfo="
    "'http://libosinfo.org/xmlns/libvirt/domain/1.0'>\n"
    "      <libosinfo:os id='http://microsoft.com/win/10'/>\n"
    "    </libosinfo:libosinfo>\n"
    "  </metadata>\n"
    "  <os firmware='efi'><type arch='x86_64' machine='pc-q35-11.0'>hvm"
    "</type></os>\n"
    "  <devices>\n"
    "    <disk type='block' device='disk'><source dev='/dev/nvme0n1'/>"
    "<target dev='vda' bus='virtio'/></disk>\n"
    "    <disk type='file' device='cdrom'><target dev='sda'/></disk>\n"
    "    <disk type='volume' device='disk'><source pool='default' "
    "volume='data.qcow2'/><target dev='vdb'/></disk>\n"
    "    <interface type='network'><mac address='52:54:00:28:37:8d'/>"
    "<source network='default'/><model type='virtio'/></interface>\n"
    "    <interface type='bridge'><source bridge='br0'/></interface>\n"
    "    <interface type='user'/>\n"
    "    <graphics type='spice' port='5901' autoport='yes'/>\n"
    "    <graphics type='vnc' port='-1'/>\n"
    "    <hostdev mode='subsystem' type='usb'/>\n"
    "    <hostdev mode='subsystem' type='pci'/>\n"
    "    <shmem name='looking-glass'><size unit='M'>64</size></shmem>\n"
    "  </devices>\n"
    "</domain>\n";

static const char XML_QEMU_ARG[] =
    "<domain type='kvm' "
    "xmlns:qemu='http://libvirt.org/schemas/domain/qemu/1.0'>"
    "<name>w</name><os><type>hvm</type><loader>/x.fd</loader></os>"
    "<qemu:commandline><qemu:arg value='-device'/>"
    "<qemu:arg value=\"{'driver':'ivshmem-plain','memdev':'looking-glass'}\"/>"
    "</qemu:commandline></domain>";

static void test_details(void) {
  CTUI_WM_VMS_DETAILS d;
  CTUI_TEST_ASSERT(ctui_wm_vms_details_parse(XML, strlen(XML), &d) == 0,
                   "details: parses");
  CTUI_TEST_ASSERT(!strcmp(d.title, "Games"), "details: title");
  CTUI_TEST_ASSERT(!strcmp(d.os, "microsoft.com/win/10"),
                   "details: libosinfo's id, no scheme (%s)", d.os);
  CTUI_TEST_ASSERT(!strcmp(d.machine, "pc-q35-11.0") &&
                       !strcmp(d.firmware, "efi"),
                   "details: machine, firmware");
  CTUI_TEST_ASSERT(d.disk_count == 3, "details: three disks");
  CTUI_TEST_ASSERT(!strcmp(d.disks[0].target, "vda") &&
                       !strcmp(d.disks[0].source, "/dev/nvme0n1") &&
                       !strcmp(d.disks[0].device, "disk"),
                   "details: a block device");
  CTUI_TEST_ASSERT(!strcmp(d.disks[1].device, "cdrom") &&
                       !d.disks[1].source[0],
                   "details: an empty CD drive");
  CTUI_TEST_ASSERT(!strcmp(d.disks[2].source, "default/data.qcow2"),
                   "details: a pool's volume (%s)", d.disks[2].source);
  CTUI_TEST_ASSERT(d.nic_count == 3, "details: three interfaces");
  CTUI_TEST_ASSERT(!strcmp(d.nics[0].source, "default") &&
                       !strcmp(d.nics[0].mac, "52:54:00:28:37:8d") &&
                       !strcmp(d.nics[0].model, "virtio"),
                   "details: a network's interface");
  CTUI_TEST_ASSERT(!strcmp(d.nics[1].source, "br0") &&
                       !strcmp(d.nics[2].source, "user"),
                   "details: a bridge, user networking");
  CTUI_TEST_ASSERT(!strcmp(d.graphics, "spice :5901, vnc"),
                   "details: graphics, a real port only (%s)", d.graphics);
  CTUI_TEST_ASSERT(d.hostdevs == 2 && d.pci_hostdevs == 1,
                   "details: passed-through devices");
  CTUI_TEST_ASSERT(d.looking_glass, "details: a looking-glass shmem");

  CTUI_TEST_ASSERT(ctui_wm_vms_details_parse(XML_QEMU_ARG,
                                             strlen(XML_QEMU_ARG), &d) == 0 &&
                       d.looking_glass && !strcmp(d.firmware, "efi"),
                   "details: looking-glass on QEMU's command line, a "
                   "loader is EFI");
  CTUI_TEST_ASSERT(ctui_wm_vms_details_parse("<x/>", 4, &d) == -1 &&
                       ctui_wm_vms_details_parse("<domain", 7, &d) == -1,
                   "details: not a domain -> -1");
}

static const char SNAP_XML[] =
    "<domainsnapshot><name>before update</name>"
    "<description>clean &amp; tidy</description>"
    "<state>running</state><parent><name>fresh</name></parent>"
    "<creationTime>1790000000</creationTime>"
    "<memory snapshot='internal'/>"
    "<disks><disk name='vda' snapshot='internal'/>"
    "<disk name='vdb' snapshot='external'><source file='/x'/></disk>"
    "<disk name='hdc' snapshot='no'/></disks>"
    "<domain type='kvm'><name>win10</name></domain></domainsnapshot>";

static CTUI_WM_VMS_SNAP snap(const char *name, const char *parent,
                             long long created) {
  CTUI_WM_VMS_SNAP s = {.created = created};
  snprintf(s.name, sizeof s.name, "%s", name);
  snprintf(s.parent, sizeof s.parent, "%s", parent);
  return s;
}

static void test_snapshots(void) {
  CTUI_WM_VMS_SNAP s;
  CTUI_TEST_ASSERT(ctui_wm_vms_snap_parse(SNAP_XML, strlen(SNAP_XML), &s) ==
                       0,
                   "snap: parses");
  CTUI_TEST_ASSERT(!strcmp(s.name, "before update") &&
                       !strcmp(s.parent, "fresh") &&
                       !strcmp(s.description, "clean & tidy"),
                   "snap: name, parent, description (the domain's own "
                   "<name> inside isn't taken)");
  CTUI_TEST_ASSERT(s.created == 1790000000 && !strcmp(s.state, "running") &&
                       !strcmp(s.memory, "internal"),
                   "snap: taken, state, memory");
  CTUI_TEST_ASSERT(s.disks == 2 && s.external == 1,
                   "snap: two disks in it (one left out), one external");
  CTUI_TEST_ASSERT(ctui_wm_vms_snap_parse("<domain/>", 9, &s) == -1 &&
                       !s.name[0],
                   "snap: not a snapshot -> -1, zeroed");

  char xml[128];
  CTUI_TEST_ASSERT(ctui_wm_vms_snap_xml("a<b>&c", "d & e", xml, sizeof xml) ==
                           0 &&
                       !strcmp(xml, "<domainsnapshot><name>a&lt;b&gt;&amp;c"
                                    "</name><description>d &amp; e"
                                    "</description></domainsnapshot>"),
                   "snap xml: escaped (%s)", xml);
  CTUI_TEST_ASSERT(ctui_wm_vms_snap_xml("x", NULL, xml, sizeof xml) == 0 &&
                       !strcmp(xml, "<domainsnapshot><name>x</name>"
                                    "</domainsnapshot>"),
                   "snap xml: no description");
  CTUI_TEST_ASSERT(ctui_wm_vms_snap_xml("x", NULL, xml, 20) == -1,
                   "snap xml: too long for the buffer -> -1");

  /* fresh -> (update -> tweak, try) ; other root ; an orphan */
  CTUI_WM_VMS_SNAP t[] = {
      snap("try", "fresh", 40),   snap("tweak", "update", 50),
      snap("update", "fresh", 30), snap("later", "", 60),
      snap("fresh", "", 10),      snap("orphan", "gone", 20),
  };
  ctui_wm_vms_snap_order(t, 6);
  const char *want[] = {"fresh", "update", "tweak", "try", "orphan", "later"};
  const int depth[] = {0, 1, 2, 1, 0, 0};
  int ok = 1;
  for (int i = 0; i < 6; i++) {
    ok &= !strcmp(t[i].name, want[i]) && t[i].depth == depth[i];
  }
  CTUI_TEST_ASSERT(ok, "snap order: a tree, oldest first, a missing parent "
                       "= a root (%s %s %s %s %s %s)",
                   t[0].name, t[1].name, t[2].name, t[3].name, t[4].name,
                   t[5].name);
  CTUI_TEST_ASSERT(t[0].children == 2 && t[1].children == 1 &&
                       t[2].children == 0,
                   "snap order: children counted, direct ones only");
  CTUI_WM_VMS_SNAP loop[] = {snap("a", "b", 1), snap("b", "a", 2)};
  ctui_wm_vms_snap_order(loop, 2);
  CTUI_TEST_ASSERT(!strcmp(loop[0].name, "a") && !strcmp(loop[1].name, "b"),
                   "snap order: a cycle is kept, not lost");
}

static void test_objects(void) {
  CTUI_WM_VMS_NETINFO n;
  const char *nat =
      "<network><name>default</name><forward/>"
      "<bridge name='virbr0' stp='on'/>"
      "<ip family='ipv6' address='fd00::1' prefix='64'/>"
      "<ip address='192.168.122.1' netmask='255.255.255.0'><dhcp>"
      "<range start='192.168.122.2' end='192.168.122.254'/></dhcp></ip>"
      "</network>";
  CTUI_TEST_ASSERT(ctui_wm_vms_net_parse(nat, strlen(nat), &n) == 0 &&
                       !strcmp(n.name, "default") &&
                       !strcmp(n.forward, "nat") &&
                       !strcmp(n.bridge, "virbr0"),
                   "net: name, <forward/> = nat, bridge");
  CTUI_TEST_ASSERT(!strcmp(n.ip, "192.168.122.1/24") &&
                       !strcmp(n.dhcp, "192.168.122.2 - 192.168.122.254"),
                   "net: the IPv4 one over IPv6, netmask as a prefix, DHCP "
                   "(%s, %s)",
                   n.ip, n.dhcp);
  const char *iso = "<network><name>lab</name>"
                    "<ip family='ipv6' address='fd00::1' prefix='64'/>"
                    "</network>";
  CTUI_TEST_ASSERT(ctui_wm_vms_net_parse(iso, strlen(iso), &n) == 0 &&
                       !n.forward[0] && !strcmp(n.ip, "fd00::1/64") &&
                       !n.dhcp[0],
                   "net: no <forward> = isolated; only IPv6: that one");
  const char *odd = "<network><name>x</name><forward mode='route'/>"
                    "<ip address='10.0.0.1' netmask='255.0.255.0'/></network>";
  CTUI_TEST_ASSERT(ctui_wm_vms_net_parse(odd, strlen(odd), &n) == 0 &&
                       !strcmp(n.forward, "route") &&
                       !strcmp(n.ip, "10.0.0.1"),
                   "net: a mask that isn't one: the address alone (%s)",
                   n.ip);
  CTUI_TEST_ASSERT(ctui_wm_vms_net_parse("<pool/>", 7, &n) == -1,
                   "net: not a network -> -1");

  CTUI_WM_VMS_POOLINFO p;
  const char *dir = "<pool type='dir'><name>default</name><target><path>"
                    "/var/lib/libvirt/images</path></target></pool>";
  CTUI_TEST_ASSERT(ctui_wm_vms_pool_parse(dir, strlen(dir), &p) == 0 &&
                       !strcmp(p.type, "dir") &&
                       !strcmp(p.path, "/var/lib/libvirt/images"),
                   "pool: type, target path");
  const char *rbd = "<pool type='rbd'><name>ceph</name><source>"
                    "<name>rbdpool</name></source></pool>";
  CTUI_TEST_ASSERT(ctui_wm_vms_pool_parse(rbd, strlen(rbd), &p) == 0 &&
                       !strcmp(p.path, "rbdpool"),
                   "pool: no target: its source's name");
}

static void test_install(void) {
  CTUI_WM_VMS_NEW n = {.uri = "qemu:///system",
                       .name = "arch",
                       .iso = "/isos/arch.iso",
                       .os = "",
                       .mem_mib = 4096,
                       .vcpus = 2,
                       .disk_gib = 32,
                       .pool = "default",
                       .uefi = 1,
                       .net = CTUI_WM_VMS_NET_NETWORK,
                       .network = "default"};
  CTUI_TEST_ASSERT(!ctui_wm_vms_new_check(&n), "new: a whole form passes");
  CTUI_WM_VMS_ARGV a;
  char line[2048];
  CTUI_TEST_ASSERT(ctui_wm_vms_new_argv(&n, &a) == 0 &&
                       ctui_wm_vms_argv_line(a.argv, line, sizeof line) == 0,
                   "new: argv built");
  CTUI_TEST_ASSERT(
      !strcmp(line, "virt-install --connect qemu:///system --name arch "
                    "--memory 4096 --vcpus 2 --osinfo detect=on,require=off "
                    "--cdrom /isos/arch.iso --disk "
                    "pool=default,size=32,format=qcow2 --network "
                    "network=default --boot uefi --noautoconsole"),
      "new: the command (%s)", line);
  n.iso = "https://mirror/arch/";
  n.os = "archlinux";
  n.disk_gib = 0;
  n.uefi = 0;
  n.net = CTUI_WM_VMS_NET_USER;
  n.name = "it's mine";
  ctui_wm_vms_new_argv(&n, &a);
  ctui_wm_vms_argv_line(a.argv, line, sizeof line);
  CTUI_TEST_ASSERT(strstr(line, "--location https://mirror/arch/") &&
                       strstr(line, "--osinfo archlinux") &&
                       strstr(line, "--disk none") &&
                       strstr(line, "--network user") &&
                       !strstr(line, "--boot") &&
                       strstr(line, "--name 'it'\\''s mine'"),
                   "new: a URL, an OS, no disk, user net, BIOS, a quoted "
                   "name (%s)",
                   line);
  n.pool = "";
  n.disk_gib = 8;
  n.net = CTUI_WM_VMS_NET_NONE;
  ctui_wm_vms_new_argv(&n, &a);
  ctui_wm_vms_argv_line(a.argv, line, sizeof line);
  CTUI_TEST_ASSERT(strstr(line, "--disk size=8,format=qcow2") &&
                       strstr(line, "--network none"),
                   "new: no pool: libvirt's default; no network");
  CTUI_WM_VMS_NEW bad = n;
  bad.name = "";
  CTUI_TEST_ASSERT(ctui_wm_vms_new_check(&bad) != NULL, "new: no name");
  bad = n;
  bad.name = "a/b";
  CTUI_TEST_ASSERT(ctui_wm_vms_new_check(&bad) != NULL, "new: a / in it");
  bad = n;
  bad.name = "a,b";
  CTUI_TEST_ASSERT(ctui_wm_vms_new_check(&bad) != NULL,
                   "new: a , in it (virt-install's separator)");
  bad = n;
  bad.iso = "";
  CTUI_TEST_ASSERT(ctui_wm_vms_new_check(&bad) != NULL, "new: no installer");
  bad = n;
  bad.mem_mib = 64;
  CTUI_TEST_ASSERT(ctui_wm_vms_new_check(&bad) != NULL, "new: too little "
                                                        "memory");
  bad = n;
  bad.net = CTUI_WM_VMS_NET_NETWORK;
  bad.network = NULL;
  CTUI_TEST_ASSERT(ctui_wm_vms_new_check(&bad) != NULL,
                   "new: a network without its name");
  char *const tiny[] = {"a", "b c", NULL};
  CTUI_TEST_ASSERT(ctui_wm_vms_argv_line(tiny, line, 7) == -1 &&
                       ctui_wm_vms_argv_line(tiny, line, 8) == 0 &&
                       !strcmp(line, "a 'b c'"),
                   "argv line: cut -> -1, else exact");
}

static char g_bin[] = "/tmp/ctui-wm-vms-XXXXXX";

static void fake(const char *prog) {
  char path[256];
  snprintf(path, sizeof path, "%s/%s", g_bin, prog);
  FILE *f = fopen(path, "w");
  fputs("#!/bin/sh\n", f);
  fclose(f);
  chmod(path, 0755);
}

static void test_viewer(void) {
  char err[128] = "", out[512];
  CTUI_WM_JSON *cfg = ctui_wm_json_parse(
      "{\"win10\": \"looking-glass-client -F\", \"*\": \"remote-viewer "
      "{uri} --name {name}\"}",
      err, sizeof err);
  CTUI_TEST_ASSERT(cfg, "viewer: the config parses (%s)", err);
  mkdtemp(g_bin);
  CTUI_TEST_ASSERT(ctui_wm_vms_viewer(cfg, "win10", "u", "qemu:///system", 0,
                                      g_bin, out, sizeof out) == 0 &&
                       !strcmp(out, "looking-glass-client -F"),
                   "viewer: the domain's own (%s)", out);
  CTUI_TEST_ASSERT(ctui_wm_vms_viewer(cfg, "it's", "u", "qemu:///system", 0,
                                      g_bin, out, sizeof out) == 0 &&
                       !strcmp(out, "remote-viewer 'qemu:///system' --name "
                                    "'it'\\''s'"),
                   "viewer: \"*\", {uri} and {name} quoted (%s)", out);
  CTUI_TEST_ASSERT(ctui_wm_vms_viewer(NULL, "a", "u", "x", 1, g_bin, out,
                                      sizeof out) == -1,
                   "viewer: nothing installed -> -1");
  fake("virt-manager");
  CTUI_TEST_ASSERT(ctui_wm_vms_viewer(NULL, "a", "u", "x", 1, g_bin, out,
                                      sizeof out) == 0 &&
                       !strcmp(out, "virt-manager --connect 'x' "
                                    "--show-domain-console 'a'"),
                   "viewer: virt-manager's console last (%s)", out);
  fake("virt-viewer");
  CTUI_TEST_ASSERT(ctui_wm_vms_viewer(NULL, "a", "u", "x", 1, g_bin, out,
                                      sizeof out) == 0 &&
                       !strcmp(out, "virt-viewer --connect 'x' --uuid 'u'"),
                   "viewer: virt-viewer before it (%s)", out);
  fake("looking-glass-client");
  CTUI_TEST_ASSERT(ctui_wm_vms_viewer(NULL, "a", "u", "x", 1, g_bin, out,
                                      sizeof out) == 0 &&
                       !strcmp(out, "looking-glass-client"),
                   "viewer: looking-glass for a domain with its region");
  CTUI_TEST_ASSERT(ctui_wm_vms_viewer(NULL, "a", "u", "x", 0, g_bin, out,
                                      sizeof out) == 0 &&
                       !strncmp(out, "virt-viewer", 11),
                   "viewer: ... only for it");
  CTUI_TEST_ASSERT(ctui_wm_vms_viewer(cfg, "a", "u", "x", 0, g_bin, out, 16) ==
                       -1,
                   "viewer: too long for out -> -1");
  ctui_wm_json_free(cfg);
  const char *progs[] = {"virt-manager", "virt-viewer", "looking-glass-client"};
  for (int i = 0; i < 3; i++) {
    char path[256];
    snprintf(path, sizeof path, "%s/%s", g_bin, progs[i]);
    unlink(path);
  }
  rmdir(g_bin);
}

static void test_config(void) {
  char err[256] = "";
  CTUI_WM_CONFIG *cfg = ctui_wm_config_parse(
      "{ \"screens\": {}, \"vms\": { \"uri\": \"qemu:///session\", "
      "\"viewers\": { \"*\": \"virt-viewer {name}\" } } }",
      "t", err, sizeof err);
  CTUI_TEST_ASSERT(cfg && !strcmp(ctui_wm_json_str(
                                      ctui_wm_json_get(cfg->vms, "uri"), ""),
                                  "qemu:///session"),
                   "config: \"vms\" read (%s)", err);
  ctui_wm_config_free(cfg);
  cfg = ctui_wm_config_parse("{ \"screens\": {}, \"vms\": [] }", "t", err,
                             sizeof err);
  CTUI_TEST_ASSERT(!cfg && strstr(err, "must be an object"),
                   "config: \"vms\" is an object: %s", err);
  cfg = ctui_wm_config_parse(
      "{ \"screens\": {}, \"vms\": { \"viewers\": \"x\" } }", "t", err,
      sizeof err);
  CTUI_TEST_ASSERT(!cfg && strstr(err, "\"viewers\" too"),
                   "config: so are its viewers: %s", err);
}

/* --- against test:///default --- */

static int g_notified;

static void notified(void *ctx) {
  (void)ctx;
  g_notified++;
}

/* runs the ctui timers libvirt's test driver dispatches its events on,
 * until notify was called (or it gives up) */
static int pump(void) {
  g_notified = 0;
  for (int i = 0; i < 200 && !g_notified; i++) {
    ctui_timer_tick();
    usleep(1000);
  }
  return g_notified;
}

static int state_of(CTUI_WM_VMS *v, const char *name) {
  for (int i = 0; i < v->count; i++) {
    if (!strcmp(v->vms[i].name, name)) {
      return v->vms[i].state;
    }
  }
  return -1;
}

static void test_libvirt(void) {
  CTUI_WIDGET w = {0};
  CTUI_WIDGET *widgets[] = {&w};
  CTUI_APP app;
  ctui_app_init(&app, widgets, 1, 10, 40);
  ctui_wm_vms_event_init();

  CTUI_WM_VMS v = {.lifecycle_id = -1, .notify = notified};
  CTUI_TEST_ASSERT(ctui_wm_vms_open(&v, "test:///default") == 0,
                   "libvirt: test:///default opens (%s)", v.error);
  CTUI_TEST_ASSERT(v.lifecycle_id >= 0, "libvirt: lifecycle events on");
  CTUI_TEST_ASSERT(ctui_wm_vms_refresh(&v) == 0 && v.count == 1,
                   "libvirt: one domain");
  CTUI_WM_VM *vm = &v.vms[0];
  CTUI_TEST_ASSERT(!strcmp(vm->name, "test") &&
                       vm->state == VIR_DOMAIN_RUNNING && vm->vcpus == 2 &&
                       vm->persistent,
                   "libvirt: test, running, 2 vCPUs");
  char uuid[VIR_UUID_STRING_BUFLEN];
  snprintf(uuid, sizeof uuid, "%s", vm->uuid);
  CTUI_TEST_ASSERT(ctui_wm_vms_find(&v, uuid) == 0 &&
                       ctui_wm_vms_find(&v, "nope") == -1,
                   "libvirt: found by uuid");

  CTUI_WM_VMS_DETAILS d;
  CTUI_TEST_ASSERT(ctui_wm_vms_details(&v, 0, &d) == 0 && d.disk_count >= 1 &&
                       d.nic_count >= 1,
                   "libvirt: details from its XML (%d disks, %d nics)",
                   d.disk_count, d.nic_count);
  CTUI_TEST_ASSERT(ctui_wm_vms_stats(&v, 1000) == 0,
                   "libvirt: stats read");

  char err[256] = "";
  CTUI_TEST_ASSERT(
      ctui_wm_vms_do(v.conn, uuid, CTUI_WM_VMS_SUSPEND, NULL, err, sizeof err) == 0,
      "libvirt: pause (%s)", err);
  CTUI_TEST_ASSERT(pump() && v.changed, "libvirt: its event came, through "
                                        "ctui's timers");
  ctui_wm_vms_refresh(&v);
  CTUI_TEST_ASSERT(state_of(&v, "test") == VIR_DOMAIN_PAUSED && !v.changed,
                   "libvirt: refreshed: paused");
  ctui_wm_vms_do(v.conn, uuid, CTUI_WM_VMS_RESUME, NULL, err, sizeof err);
  pump();
  ctui_wm_vms_refresh(&v);
  CTUI_TEST_ASSERT(state_of(&v, "test") == VIR_DOMAIN_RUNNING,
                   "libvirt: resumed");
  CTUI_TEST_ASSERT(
      ctui_wm_vms_do(v.conn, uuid, CTUI_WM_VMS_DESTROY, NULL, err, sizeof err) ==
              0 &&
          pump(),
      "libvirt: force off");
  ctui_wm_vms_refresh(&v);
  CTUI_TEST_ASSERT(state_of(&v, "test") == VIR_DOMAIN_SHUTOFF &&
                       !strcmp(ctui_wm_vms_reason_name(v.vms[0].state,
                                                       v.vms[0].reason),
                               "forced off"),
                   "libvirt: shut off, forced");
  CTUI_TEST_ASSERT(
      ctui_wm_vms_do(v.conn, uuid, CTUI_WM_VMS_SUSPEND, NULL, err, sizeof err) ==
              -1 &&
          err[0],
      "libvirt: pausing what's off fails, libvirt says why (%s)", err);
  ctui_wm_vms_do(v.conn, uuid, CTUI_WM_VMS_AUTOSTART_ON, NULL, err, sizeof err);
  ctui_wm_vms_refresh(&v);
  CTUI_TEST_ASSERT(v.vms[0].autostart, "libvirt: autostart on");
  ctui_wm_vms_do(v.conn, uuid, CTUI_WM_VMS_START, NULL, err, sizeof err);
  pump();
  ctui_wm_vms_refresh(&v);
  CTUI_TEST_ASSERT(state_of(&v, "test") == VIR_DOMAIN_RUNNING,
                   "libvirt: started again");
  CTUI_TEST_ASSERT(ctui_wm_vms_do(v.conn, "00000000-0000-0000-0000-"
                                          "000000000000",
                                  CTUI_WM_VMS_START, NULL, err, sizeof err) == -1,
                   "libvirt: an unknown uuid fails");

  /* snapshots: two, the second from the first */
  char sx[256];
  ctui_wm_vms_snap_xml("one", NULL, sx, sizeof sx);
  CTUI_TEST_ASSERT(ctui_wm_vms_do(v.conn, uuid, CTUI_WM_VMS_SNAP_TAKE, sx,
                                  err, sizeof err) == 0,
                   "libvirt: snapshot one taken (%s)", err);
  ctui_wm_vms_snap_xml("two", "the second", sx, sizeof sx);
  ctui_wm_vms_do(v.conn, uuid, CTUI_WM_VMS_SNAP_TAKE, sx, err, sizeof err);
  CTUI_TEST_ASSERT(ctui_wm_vms_do(v.conn, uuid, CTUI_WM_VMS_SNAP_TAKE, NULL,
                                  err, sizeof err) == -1 &&
                       err[0],
                   "libvirt: a snapshot action without its argument fails "
                   "(%s)", err);
  CTUI_WM_VMS_SNAP *snaps;
  ctui_wm_vms_refresh(&v);
  int n = ctui_wm_vms_snapshots(&v, 0, &snaps);
  CTUI_TEST_ASSERT(n == 2 && !strcmp(snaps[0].name, "one") &&
                       !strcmp(snaps[1].name, "two") &&
                       !strcmp(snaps[1].parent, "one") &&
                       snaps[1].depth == 1 && snaps[1].current &&
                       !snaps[0].current &&
                       !strcmp(snaps[1].description, "the second"),
                   "libvirt: listed as a tree, the newest current (%d)", n);
  free(snaps);
  CTUI_TEST_ASSERT(ctui_wm_vms_do(v.conn, uuid, CTUI_WM_VMS_SNAP_REVERT, "one",
                                  err, sizeof err) == 0,
                   "libvirt: reverted to one (%s)", err);
  n = ctui_wm_vms_snapshots(&v, 0, &snaps);
  CTUI_TEST_ASSERT(n == 2 && snaps[0].current && !snaps[1].current,
                   "libvirt: one is current now");
  free(snaps);
  CTUI_TEST_ASSERT(ctui_wm_vms_do(v.conn, uuid, CTUI_WM_VMS_SNAP_REVERT,
                                  "nope", err, sizeof err) == -1 &&
                       err[0],
                   "libvirt: an unknown snapshot fails (%s)", err);
  ctui_wm_vms_do(v.conn, uuid, CTUI_WM_VMS_SNAP_DELETE, "one", err,
                 sizeof err);
  n = ctui_wm_vms_snapshots(&v, 0, &snaps);
  CTUI_TEST_ASSERT(n == 1 && !strcmp(snaps[0].name, "two") &&
                       !snaps[0].parent[0],
                   "libvirt: one deleted, two stays (a root now)");
  free(snaps);
  /* deleting the current one left none current: back to two, so three
   * comes after it */
  ctui_wm_vms_do(v.conn, uuid, CTUI_WM_VMS_SNAP_REVERT, "two", err,
                 sizeof err);
  ctui_wm_vms_snap_xml("three", NULL, sx, sizeof sx);
  ctui_wm_vms_do(v.conn, uuid, CTUI_WM_VMS_SNAP_TAKE, sx, err, sizeof err);
  ctui_wm_vms_do(v.conn, uuid, CTUI_WM_VMS_SNAP_DELETE_TREE, "two", err,
                 sizeof err);
  n = ctui_wm_vms_snapshots(&v, 0, &snaps);
  CTUI_TEST_ASSERT(n == 0 && !snaps,
                   "libvirt: two deleted with what came after (%d)", n);

  /* the XML, edited: a title added, then a broken one refused */
  char *xml = ctui_wm_vms_xml(&v, 0);
  CTUI_TEST_ASSERT(xml && strstr(xml, "<name>test</name>"),
                   "libvirt: its persistent XML");
  char *edited = NULL;
  if (xml) {
    char *at = strstr(xml, "</name>");
    at += strlen("</name>");
    if (asprintf(&edited, "%.*s<title>Edited</title>%s", (int)(at - xml), xml,
                 at) < 0) {
      edited = NULL;
    }
  }
  CTUI_TEST_ASSERT(edited && ctui_wm_vms_do(v.conn, uuid, CTUI_WM_VMS_DEFINE,
                                            edited, err, sizeof err) == 0,
                   "libvirt: the edited XML defined (%s)", err);
  ctui_wm_vms_details(&v, 0, &d);
  CTUI_TEST_ASSERT(!d.title[0], "libvirt: it runs: the running XML has no "
                                "title yet");
  char *saved = ctui_wm_vms_xml(&v, 0);
  CTUI_TEST_ASSERT(saved && strstr(saved, "<title>Edited</title>"),
                   "libvirt: the edit is in its persistent XML");
  free(saved);
  free(edited);
  edited = NULL;
  if (xml) {
    char *at = strstr(xml, "</name>") + strlen("</name>");
    if (asprintf(&edited, "%.*s<nonsense/>%s", (int)(at - xml), xml, at) <
        0) {
      edited = NULL;
    }
  }
  CTUI_TEST_ASSERT(edited && ctui_wm_vms_do(v.conn, uuid, CTUI_WM_VMS_DEFINE,
                                            edited, err, sizeof err) == -1 &&
                       err[0],
                   "libvirt: an element the schema doesn't know is refused, "
                   "not dropped (%s)", err);
  free(edited);
  free(xml);

  /* networks and pools: listed, stopped, started, autostarted, events */
  CTUI_TEST_ASSERT(ctui_wm_vms_refresh_nets(&v) == 0 && v.net_count == 1 &&
                       !strcmp(v.nets[0].info.name, "default") &&
                       v.nets[0].active,
                   "libvirt: the default network, active");
  char nuuid[VIR_UUID_STRING_BUFLEN];
  snprintf(nuuid, sizeof nuuid, "%s", v.nets[0].uuid);
  CTUI_TEST_ASSERT(ctui_wm_vms_net_find(&v, nuuid) == 0,
                   "libvirt: a network found by uuid");
  CTUI_TEST_ASSERT(ctui_wm_vms_do(v.conn, nuuid, CTUI_WM_VMS_NET_STOP, NULL,
                                  err, sizeof err) == 0 &&
                       pump(),
                   "libvirt: network stopped, its event came (%s)", err);
  ctui_wm_vms_refresh_nets(&v);
  CTUI_TEST_ASSERT(!v.nets[0].active, "libvirt: refreshed: inactive");
  ctui_wm_vms_do(v.conn, nuuid, CTUI_WM_VMS_NET_START, NULL, err, sizeof err);
  ctui_wm_vms_do(v.conn, nuuid, CTUI_WM_VMS_NET_AUTOSTART_ON, NULL, err,
                 sizeof err);
  ctui_wm_vms_refresh_nets(&v);
  CTUI_TEST_ASSERT(v.nets[0].active && v.nets[0].autostart,
                   "libvirt: started again, autostart on");
  CTUI_TEST_ASSERT(ctui_wm_vms_refresh_pools(&v) == 0 && v.pool_count == 1 &&
                       v.pools[0].active && v.pools[0].capacity > 0 &&
                       !strcmp(v.pools[0].info.type, "dir"),
                   "libvirt: the default pool, active, sized");
  char puuid[VIR_UUID_STRING_BUFLEN];
  snprintf(puuid, sizeof puuid, "%s", v.pools[0].uuid);
  CTUI_TEST_ASSERT(ctui_wm_vms_do(v.conn, puuid, CTUI_WM_VMS_POOL_REFRESH,
                                  NULL, err, sizeof err) == 0,
                   "libvirt: pool refreshed (%s)", err);
  CTUI_TEST_ASSERT(ctui_wm_vms_do(v.conn, puuid, CTUI_WM_VMS_POOL_STOP, NULL,
                                  err, sizeof err) == 0 &&
                       pump(),
                   "libvirt: pool stopped, its event came (%s)", err);
  ctui_wm_vms_refresh_pools(&v);
  CTUI_TEST_ASSERT(!v.pools[0].active && v.pools[0].volumes == -1,
                   "libvirt: inactive, its volumes unknown");
  ctui_wm_vms_do(v.conn, puuid, CTUI_WM_VMS_POOL_START, NULL, err, sizeof err);
  ctui_wm_vms_refresh_pools(&v);
  CTUI_TEST_ASSERT(v.pools[0].active && v.pools[0].volumes >= 0,
                   "libvirt: pool started again");
  CTUI_TEST_ASSERT(ctui_wm_vms_do(v.conn, nuuid, CTUI_WM_VMS_POOL_STOP, NULL,
                                  err, sizeof err) == -1,
                   "libvirt: a pool action on a network's uuid fails");
  unsigned long long mem = 0;
  int cpus = 0;
  CTUI_TEST_ASSERT(ctui_wm_vms_node(&v, &mem, &cpus) == 0 && mem > 0 &&
                       cpus > 0,
                   "libvirt: the host's memory and CPUs");

  /* a job's child forks without exec and talks to libvirt, a command's
   * runs one: under valgrind (make test-valgrind) both outrun the 5 s
   * they're given, or valgrind speaks for a failed exec */
  if (getenv("CTUI_WM_TEST_VALGRIND")) {
    printf("  --  under valgrind: skipping the jobs and commands\n");
  } else {
    /* a job's child has its own test:///default: only what it says counts */
    CTUI_WM_VMS_JOB j;
    CTUI_TEST_ASSERT(ctui_wm_vms_job_start(&j, "test:///default", uuid, "test",
                                           CTUI_WM_VMS_SUSPEND, NULL, NULL) == 0,
                     "job: started");
    struct pollfd pfd = {.fd = j.fd, .events = POLLIN};
    int done = 0;
    for (int i = 0; i < 50 && !done; i++) {
      poll(&pfd, 1, 100);
      done = ctui_wm_vms_job_read(&j);
    }
    CTUI_TEST_ASSERT(done && !j.err[0] && j.fd == -1,
                     "job: done, no error (%s)", j.err);
    ctui_wm_vms_job_start(&j, "test:///default", "nope", "test",
                          CTUI_WM_VMS_START, NULL, NULL);
    pfd.fd = j.fd;
    done = 0;
    for (int i = 0; i < 50 && !done; i++) {
      poll(&pfd, 1, 100);
      done = ctui_wm_vms_job_read(&j);
    }
    CTUI_TEST_ASSERT(done && j.err[0], "job: its error comes back (%s)", j.err);
    ctui_wm_vms_snap_xml("in a child", NULL, sx, sizeof sx);
    ctui_wm_vms_job_start(&j, "test:///default", uuid, "test",
                          CTUI_WM_VMS_SNAP_TAKE, sx, "in a child");
    pfd.fd = j.fd;
    done = 0;
    for (int i = 0; i < 50 && !done; i++) {
      poll(&pfd, 1, 100);
      done = ctui_wm_vms_job_read(&j);
    }
    CTUI_TEST_ASSERT(done && !j.err[0] && !strcmp(j.snap, "in a child"),
                     "job: its argument reaches the child (%s)", j.err);
    ctui_wm_vms_job_start(&j, "test:///default", uuid, "test",
                          CTUI_WM_VMS_DEFINE,
                          "<domain type='test'><name>test</name><nonsense/>"
                          "</domain>",
                          NULL);
    pfd.fd = j.fd;
    done = 0;
    for (int i = 0; i < 50 && !done; i++) {
      poll(&pfd, 1, 100);
      done = ctui_wm_vms_job_read(&j);
    }
    CTUI_TEST_ASSERT(done && j.err[0] && !strchr(j.err, '\n') &&
                         strstr(j.err, "; "),
                     "job: a message of several lines comes back as one (%s)",
                     j.err);

    /* commands: their exit status decides, their words say why */
    char *const fails[] = {"sh", "-c",
                           "echo working; echo 'ERROR    Name is in use' >&2; "
                           "echo more; exit 1",
                           NULL};
    CTUI_TEST_ASSERT(ctui_wm_vms_job_run(&j, fails, "x", CTUI_WM_VMS_INSTALL) ==
                         0,
                     "cmd: started");
    pfd.fd = j.fd;
    done = 0;
    for (int i = 0; i < 50 && !done; i++) {
      poll(&pfd, 1, 100);
      done = ctui_wm_vms_job_read(&j);
    }
    CTUI_TEST_ASSERT(done && !strcmp(j.err, "Name is in use"),
                     "cmd: failed: its ERROR line (%s)", j.err);
    char *const talks[] = {"sh", "-c", "seq 1 3000; exit 3", NULL};
    ctui_wm_vms_job_run(&j, talks, "x", CTUI_WM_VMS_INSTALL);
    pfd.fd = j.fd;
    done = 0;
    for (int i = 0; i < 50 && !done; i++) {
      poll(&pfd, 1, 100);
      done = ctui_wm_vms_job_read(&j);
    }
    CTUI_TEST_ASSERT(done && !strcmp(j.err, "3000"),
                     "cmd: a long output: its last line kept (%s)", j.err);
    char *const fine[] = {"sh", "-c", "echo all good; exit 0", NULL};
    ctui_wm_vms_job_run(&j, fine, "x", CTUI_WM_VMS_INSTALL);
    pfd.fd = j.fd;
    done = 0;
    for (int i = 0; i < 50 && !done; i++) {
      poll(&pfd, 1, 100);
      done = ctui_wm_vms_job_read(&j);
    }
    CTUI_TEST_ASSERT(done && !j.err[0], "cmd: exit 0: nothing to say");
    char *const none[] = {"/nonexistent/virt-install", NULL};
    ctui_wm_vms_job_run(&j, none, "x", CTUI_WM_VMS_INSTALL);
    pfd.fd = j.fd;
    done = 0;
    for (int i = 0; i < 50 && !done; i++) {
      poll(&pfd, 1, 100);
      done = ctui_wm_vms_job_read(&j);
    }
    CTUI_TEST_ASSERT(done && strstr(j.err, "can't run"),
                     "cmd: not installed: said (%s)", j.err);
  }

  /* making networks, pools and volumes (the test driver keeps them in
   * memory) */
  char mk[2048], why[128];
  CTUI_TEST_ASSERT(ctui_wm_vms_net_new_xml("lab", "10.20.30.0/24", 1, mk,
                                           sizeof mk, why, sizeof why) == 0 &&
                       ctui_wm_vms_do(v.conn, "", CTUI_WM_VMS_NET_CREATE, mk,
                                      err, sizeof err) == 0,
                   "libvirt: a new network created (%s)", err);
  ctui_wm_vms_refresh_nets(&v);
  int lab = -1;
  for (int i = 0; i < v.net_count; i++) {
    lab = !strcmp(v.nets[i].info.name, "lab") ? i : lab;
  }
  CTUI_TEST_ASSERT(lab >= 0 && v.nets[lab].active && v.nets[lab].autostart,
                   "libvirt: ... running, autostart on");
  char *nx = lab >= 0 ? ctui_wm_vms_net_xml(&v, lab) : NULL;
  CTUI_TEST_ASSERT(nx && strstr(nx, "10.20.30.1"), "libvirt: its XML read (%s)", nx ? nx : v.error);
  char luuid[VIR_UUID_STRING_BUFLEN];
  snprintf(luuid, sizeof luuid, "%s", lab >= 0 ? v.nets[lab].uuid : "");
  if (nx) {
    char *at = strstr(nx, "10.20.30.254");
    if (at) {
      memcpy(at, "10.20.30.200", 12);
    }
  }
  CTUI_TEST_ASSERT(nx && ctui_wm_vms_do(v.conn, luuid, CTUI_WM_VMS_NET_DEFINE,
                                        nx, err, sizeof err) == 0,
                   "libvirt: an edited network XML saved (%s)", err);
  free(nx);
  CTUI_TEST_ASSERT(ctui_wm_vms_do(v.conn, luuid, CTUI_WM_VMS_NET_UNDEFINE, NULL,
                                  err, sizeof err) == 0 &&
                       ctui_wm_vms_refresh_nets(&v) == 0 &&
                       ctui_wm_vms_net_find(&v, luuid) == -1,
                   "libvirt: deleted: stopped and forgotten (%s)", err);
  CTUI_TEST_ASSERT(ctui_wm_vms_do(v.conn, "", CTUI_WM_VMS_NET_CREATE, "", err,
                                  sizeof err) == -1,
                   "libvirt: create without XML refused");

  CTUI_TEST_ASSERT(ctui_wm_vms_pool_new_xml("imgs", "/tmp/ctui-vms-test-pool",
                                            mk, sizeof mk, why,
                                            sizeof why) == 0 &&
                       ctui_wm_vms_do(v.conn, "", CTUI_WM_VMS_POOL_CREATE, mk,
                                      err, sizeof err) == 0,
                   "libvirt: a new pool created (%s)", err);
  ctui_wm_vms_refresh_pools(&v);
  int imgs = -1;
  for (int i = 0; i < v.pool_count; i++) {
    imgs = !strcmp(v.pools[i].name, "imgs") ? i : imgs;
  }
  CTUI_TEST_ASSERT(imgs >= 0 && v.pools[imgs].active, "libvirt: ... running");
  char iuuid[VIR_UUID_STRING_BUFLEN];
  snprintf(iuuid, sizeof iuuid, "%s", imgs >= 0 ? v.pools[imgs].uuid : "");
  CTUI_TEST_ASSERT(ctui_wm_vms_vol_new_xml("disk1.qcow2", 1ULL << 30, "qcow2",
                                           mk, sizeof mk, why,
                                           sizeof why) == 0 &&
                       ctui_wm_vms_do(v.conn, iuuid, CTUI_WM_VMS_VOL_CREATE, mk,
                                      err, sizeof err) == 0,
                   "libvirt: a volume made in it (%s)", err);
  CTUI_WM_VMS_VOL *vols = NULL;
  int nv = imgs >= 0 ? ctui_wm_vms_volumes(&v, imgs, &vols) : -1;
  int found = -1;
  for (int i = 0; i < nv; i++) {
    found = !strcmp(vols[i].name, "disk1.qcow2") ? i : found;
  }
  CTUI_TEST_ASSERT(found >= 0 && vols[found].capacity == 1ULL << 30 &&
                       vols[found].path[0],
                   "libvirt: listed with its size and path (%d volumes)", nv);
  free(vols);
  vols = NULL; /* the delete below may fail before listing again */
  CTUI_TEST_ASSERT(ctui_wm_vms_do(v.conn, iuuid, CTUI_WM_VMS_VOL_DELETE,
                                  "disk1.qcow2", err, sizeof err) == 0 &&
                       ctui_wm_vms_volumes(&v, imgs, &vols) >= 0,
                   "libvirt: the volume deleted (%s)", err);
  free(vols);
  CTUI_TEST_ASSERT(ctui_wm_vms_do(v.conn, iuuid, CTUI_WM_VMS_POOL_UNDEFINE, NULL,
                                  err, sizeof err) == 0 &&
                       ctui_wm_vms_refresh_pools(&v) == 0 &&
                       ctui_wm_vms_pool_find(&v, iuuid) == -1,
                   "libvirt: the pool deleted (%s)", err);

  ctui_wm_vms_close(&v);
  CTUI_TEST_ASSERT(!v.conn && !v.count, "libvirt: closed");
  ctui_wm_vms_event_free();
  ctui_app_free(&app);
}

/* the XML for new networks, pools and volumes */
static void test_new_xml(void) {
  char xml[2048], err[128];
  CTUI_TEST_ASSERT(ctui_wm_vms_net_new_xml("lab", "192.168.150.7/24", 1, xml,
                                           sizeof xml, err, sizeof err) == 0 &&
                       strstr(xml, "<name>lab</name>") &&
                       strstr(xml, "<forward mode='nat'/>") &&
                       strstr(xml, "address='192.168.150.1' "
                                   "netmask='255.255.255.0'") &&
                       strstr(xml, "start='192.168.150.2' end='192.168.150.254'"),
                   "net: NAT, the subnet's first address for the host, DHCP "
                   "for the rest (a host bit in the input ignored)");
  CTUI_TEST_ASSERT(ctui_wm_vms_net_new_xml("iso", "10.0.0.0/30", 0, xml,
                                           sizeof xml, err, sizeof err) == 0 &&
                       !strstr(xml, "<forward") &&
                       strstr(xml, "netmask='255.255.255.252'") &&
                       strstr(xml, "start='10.0.0.2' end='10.0.0.2'"),
                   "net: isolated, the smallest subnet");
  CTUI_TEST_ASSERT(ctui_wm_vms_net_new_xml("a b", "10.0.0.0/24", 1, xml,
                                           sizeof xml, err, sizeof err) == -1 &&
                       ctui_wm_vms_net_new_xml("ok", "10.0.0.0/31", 1, xml,
                                               sizeof xml, err,
                                               sizeof err) == -1 &&
                       ctui_wm_vms_net_new_xml("ok", "300.0.0.0/24", 1, xml,
                                               sizeof xml, err,
                                               sizeof err) == -1 &&
                       ctui_wm_vms_net_new_xml("<x>", "10.0.0.0/24", 1, xml,
                                               sizeof xml, err,
                                               sizeof err) == -1,
                   "net: a blank in the name, /31, 300.x, markup: refused");
  CTUI_TEST_ASSERT(ctui_wm_vms_pool_new_xml("imgs", "/srv/vm & co", xml,
                                            sizeof xml, err, sizeof err) == 0 &&
                       strstr(xml, "<pool type='dir'>") &&
                       strstr(xml, "<path>/srv/vm &amp; co</path>"),
                   "pool: a folder, escaped");
  CTUI_TEST_ASSERT(ctui_wm_vms_pool_new_xml("imgs", "relative", xml, sizeof xml,
                                            err, sizeof err) == -1,
                   "pool: a relative folder refused");
  CTUI_TEST_ASSERT(ctui_wm_vms_vol_new_xml("d.qcow2", 20ULL << 30, "qcow2", xml,
                                           sizeof xml, err, sizeof err) == 0 &&
                       strstr(xml, "<capacity unit='bytes'>21474836480<") &&
                       strstr(xml, "<allocation unit='bytes'>0<") &&
                       strstr(xml, "<format type='qcow2'/>") &&
                       ctui_wm_vms_vol_new_xml("d.img", 1024, "raw", xml,
                                               sizeof xml, err,
                                               sizeof err) == 0 &&
                       strstr(xml, "<allocation unit='bytes'>1024<"),
                   "vol: qcow2 grows, raw is allocated");
  CTUI_TEST_ASSERT(ctui_wm_vms_vol_new_xml("d", 0, "raw", xml, sizeof xml, err,
                                           sizeof err) == -1 &&
                       ctui_wm_vms_vol_new_xml("d", 1, "vmdk", xml, sizeof xml,
                                               err, sizeof err) == -1,
                   "vol: no size, another format: refused");
}

int main(void) {
  ctui_log_init(E_ALL);
  test_new_xml();
  test_sample();
  test_details();
  test_snapshots();
  test_objects();
  test_install();
  test_viewer();
  test_config();
  test_libvirt();
  return ctui_test_summary();
}
