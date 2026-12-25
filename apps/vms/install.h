#ifndef CTUI_WM_VMS_INSTALL_H
#define CTUI_WM_VMS_INSTALL_H

#include <stddef.h>

/* A new machine: what the form asks, turned into a virt-install command
 * (ctui-vms only manages; the installing is virt-install's). It starts the
 * machine on its installer and returns (--noautoconsole): the installer's
 * screen is the viewer's. */

typedef enum {
  CTUI_WM_VMS_NET_NETWORK, /* a libvirt network, by name */
  CTUI_WM_VMS_NET_USER,    /* user-mode networking (qemu:///session) */
  CTUI_WM_VMS_NET_NONE,
} CTUI_WM_VMS_NET_KIND;

typedef struct {
  const char *uri;
  const char *name;
  const char *iso; /* a path (~ is the caller's), or an http(s)/ftp URL */
  const char *os;  /* libosinfo's short id (win11, archlinux); "" = detect */
  int mem_mib, vcpus;
  int disk_gib;     /* 0 = no disk */
  const char *pool; /* where the disk goes; "" = libvirt's default */
  int uefi;
  CTUI_WM_VMS_NET_KIND net;
  const char *network; /* NET_NETWORK's name */
} CTUI_WM_VMS_NEW;

#define CTUI_WM_VMS_ARGS 32

typedef struct {
  char *argv[CTUI_WM_VMS_ARGS + 1];
  char buf[4096]; /* the argv's strings */
} CTUI_WM_VMS_ARGV;

/* what's wrong with `new`, said for the status line; NULL = nothing */
const char *ctui_wm_vms_new_check(const CTUI_WM_VMS_NEW *new);

/* n's virt-install argv into a. 0, or -1 if it didn't fit */
int ctui_wm_vms_new_argv(const CTUI_WM_VMS_NEW *new, CTUI_WM_VMS_ARGV *a);

/* argv as one shell line, a word quoted only when it needs it (the form
 * shows what it runs). 0, or -1 if cut */
int ctui_wm_vms_argv_line(char *const argv[], char *out, size_t cap);

#endif
