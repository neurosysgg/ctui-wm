#ifndef CTUI_WM_LIBC_H
#define CTUI_WM_LIBC_H

/* The few glibc extensions ctui-wm uses, with what musl has instead, so
 * it builds on Alpine too (notes/HOST.md). Needs _GNU_SOURCE before the first
 * system header, as every file using these has. */

#include <signal.h>
#include <string.h>
#include <sys/syscall.h>
#include <unistd.h>
#ifdef __GLIBC__
#include <malloc.h>
#endif

#ifndef CLOSE_RANGE_CLOEXEC
#define CLOSE_RANGE_CLOEXEC (1U << 2) /* linux/close_range.h */
#endif

/* close_range(2): glibc has the wrapper, musl only the syscall */
static inline int ctui_wm_close_range(unsigned first, unsigned last,
                                      unsigned flags) {
  return (int)syscall(SYS_close_range, first, last, flags);
}

/* give free()d heap back to the kernel: glibc keeps it unless asked;
 * musl's allocator returns it by itself */
static inline void ctui_wm_malloc_trim(void) {
#ifdef __GLIBC__
  malloc_trim(0);
#endif
}

/* "SEGV" for SIGSEGV */
static inline const char *ctui_wm_signame(int sig) {
#ifdef __GLIBC__
  const char *s = sigabbrev_np(sig);
  return s ? s : "?";
#else
  switch (sig) {
  case SIGSEGV:
    return "SEGV";
  case SIGBUS:
    return "BUS";
  case SIGABRT:
    return "ABRT";
  case SIGFPE:
    return "FPE";
  case SIGILL:
    return "ILL";
  case SIGKILL:
    return "KILL";
  case SIGTERM:
    return "TERM";
  default:
    return "?";
  }
#endif
}

#endif
