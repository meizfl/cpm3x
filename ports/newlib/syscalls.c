/* SPDX-License-Identifier: GPL-3.0-only */
/* CPM3X native newlib provider: early console/heap, no Linux syscall ABI.
 * File/process calls remain explicit ENOSYS until connected to shared VFS. */
#include "../../boot/x86_64/kernel.h"
#include <errno.h>
#include <stdint.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/times.h>
#include <unistd.h>
#define MISSING_SYSCALL_NAMES 1
#include <_syslist.h>
#undef errno
extern int errno;
typedef char cpm_newlib_time64[sizeof(time_t) >= 8 ? 1 : -1];
typedef char cpm_newlib_offset64[sizeof(off_t) >= 8 ? 1 : -1];
void *_sbrk(ptrdiff_t increment) {
  void *p = cpm_pc_sbrk(increment);
  if (p == (void *)-1)
    errno = ENOMEM;
  return p;
}
ssize_t _write(int fd, const void *data, size_t size) {
  const unsigned char *p = data;
  size_t i;
  if (fd != 1 && fd != 2) {
    errno = EBADF;
    return -1;
  }
  if (size > (size_t)PTRDIFF_MAX) {
    errno = EOVERFLOW;
    return -1;
  }
  for (i = 0; i < size; ++i)
    cpm_pc_putc(p[i]);
  return (ssize_t)size;
}
ssize_t _read(int fd, void *data, size_t size) {
  unsigned char *p = data;
  int ch;
  if (fd != 0) {
    errno = EBADF;
    return -1;
  }
  if (!size)
    return 0;
  ch = cpm_pc_getc(1);
  if (ch < 0) {
    errno = EIO;
    return -1;
  }
  p[0] = (unsigned char)ch;
  return 1;
}
int _close(int fd) {
  (void)fd;
  errno = EBADF;
  return -1;
}
int _fstat(int fd, struct stat *st) {
  if (fd < 0 || fd > 2) {
    errno = EBADF;
    return -1;
  }
  *st = (struct stat){0};
  st->st_mode = S_IFCHR | 0600;
  return 0;
}
int _isatty(int fd) {
  if (fd >= 0 && fd <= 2)
    return 1;
  errno = EBADF;
  return 0;
}
off_t _lseek(int fd, off_t offset, int whence) {
  (void)fd;
  (void)offset;
  (void)whence;
  errno = ESPIPE;
  return -1;
}
int _open(const char *path, int flags, ...) {
  (void)path;
  (void)flags;
  errno = ENOSYS;
  return -1;
}
int _stat(const char *path, struct stat *st) {
  (void)path;
  (void)st;
  errno = ENOSYS;
  return -1;
}
int _unlink(const char *path) {
  (void)path;
  errno = ENOSYS;
  return -1;
}
int _getpid(void) { return 1; }
int _kill(int pid, int signal) {
  (void)pid;
  (void)signal;
  errno = ENOSYS;
  return -1;
}
int _fork(void) {
  errno = ENOSYS;
  return -1;
}
int _execve(const char *path, char *const argv[], char *const env[]) {
  (void)path;
  (void)argv;
  (void)env;
  errno = ENOSYS;
  return -1;
}
int _wait(int *status) {
  (void)status;
  errno = ECHILD;
  return -1;
}
clock_t _times(struct tms *times) {
  (void)times;
  errno = ENOSYS;
  return (clock_t)-1;
}
int _gettimeofday(struct timeval *tv, void *zone) {
  cpm_time t;
  int64_t seconds;
  (void)zone;
  if (cpm_pc_clock(&t) != CPM_OK) {
    errno = EIO;
    return -1;
  }
  seconds = (int64_t)t.days * 86400 + t.seconds;
  if (sizeof(tv->tv_sec) < 8) {
    errno = EOVERFLOW;
    return -1;
  }
  tv->tv_sec = (time_t)seconds;
  tv->tv_usec = 0;
  return 0;
}
void _exit(int status) {
  (void)status;
  cpm_pc_halt();
  for (;;) {
  }
}
