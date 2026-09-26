/* ctui-vms (apps/vms/): a stats record into a sample and two samples into
 * rates, a domain's XML into its details, the viewer command, and against
 * libvirt's in-process test driver (test:///default, no daemon) the event
 * loop on ctui's, the list, lifecycle events and actions, and an action's
 * child. */
#define _GNU_SOURCE

#include "vms/details.h"
#include "vms/viewer.h"
#include "vms/virt.h"
#include "vms/virtev.h"

#include "config.h"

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
  char err[128], out[512];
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

  char err[256];
  CTUI_TEST_ASSERT(
      ctui_wm_vms_do(v.conn, uuid, CTUI_WM_VMS_SUSPEND, err, sizeof err) == 0,
      "libvirt: pause (%s)", err);
  CTUI_TEST_ASSERT(pump() && v.changed, "libvirt: its event came, through "
                                        "ctui's timers");
  ctui_wm_vms_refresh(&v);
  CTUI_TEST_ASSERT(state_of(&v, "test") == VIR_DOMAIN_PAUSED && !v.changed,
                   "libvirt: refreshed: paused");
  ctui_wm_vms_do(v.conn, uuid, CTUI_WM_VMS_RESUME, err, sizeof err);
  pump();
  ctui_wm_vms_refresh(&v);
  CTUI_TEST_ASSERT(state_of(&v, "test") == VIR_DOMAIN_RUNNING,
                   "libvirt: resumed");
  CTUI_TEST_ASSERT(
      ctui_wm_vms_do(v.conn, uuid, CTUI_WM_VMS_DESTROY, err, sizeof err) ==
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
      ctui_wm_vms_do(v.conn, uuid, CTUI_WM_VMS_SUSPEND, err, sizeof err) ==
              -1 &&
          err[0],
      "libvirt: pausing what's off fails, libvirt says why (%s)", err);
  ctui_wm_vms_do(v.conn, uuid, CTUI_WM_VMS_AUTOSTART_ON, err, sizeof err);
  ctui_wm_vms_refresh(&v);
  CTUI_TEST_ASSERT(v.vms[0].autostart, "libvirt: autostart on");
  ctui_wm_vms_do(v.conn, uuid, CTUI_WM_VMS_START, err, sizeof err);
  pump();
  ctui_wm_vms_refresh(&v);
  CTUI_TEST_ASSERT(state_of(&v, "test") == VIR_DOMAIN_RUNNING,
                   "libvirt: started again");
  CTUI_TEST_ASSERT(ctui_wm_vms_do(v.conn, "00000000-0000-0000-0000-"
                                          "000000000000",
                                  CTUI_WM_VMS_START, err, sizeof err) == -1,
                   "libvirt: an unknown uuid fails");

  /* a job's child has its own test:///default: only what it says counts */
  CTUI_WM_VMS_JOB j;
  CTUI_TEST_ASSERT(ctui_wm_vms_job_start(&j, "test:///default", uuid, "test",
                                         CTUI_WM_VMS_SUSPEND) == 0,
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
                        CTUI_WM_VMS_START);
  pfd.fd = j.fd;
  done = 0;
  for (int i = 0; i < 50 && !done; i++) {
    poll(&pfd, 1, 100);
    done = ctui_wm_vms_job_read(&j);
  }
  CTUI_TEST_ASSERT(done && j.err[0], "job: its error comes back (%s)", j.err);

  ctui_wm_vms_close(&v);
  CTUI_TEST_ASSERT(!v.conn && !v.count, "libvirt: closed");
  ctui_wm_vms_event_free();
  ctui_app_free(&app);
}

int main(void) {
  ctui_log_init(E_ALL);
  test_sample();
  test_details();
  test_viewer();
  test_config();
  test_libvirt();
  return ctui_test_summary();
}
