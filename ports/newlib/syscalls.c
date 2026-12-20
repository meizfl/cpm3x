/* SPDX-License-Identifier: GPL-3.0-only */
#define _DEFAULT_SOURCE 1
#define _POSIX_C_SOURCE 200809L
/* Native newlib provider, with early console/heap and VFS descriptors.
 * Native paths only; unsupported flags/process calls fail explicitly. */
#include "../../boot/x86_64/kernel.h"
#include "cpm3x_fd.h"
#include "cpm3x_newlib.h"
#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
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
typedef char cpm_newlib_inode64[sizeof(ino_t) >= 8 ? 1 : -1];
typedef char cpm_newlib_device64[sizeof(dev_t) >= 8 ? 1 : -1];
typedef char
    cpm_newlib_identity32[sizeof(uid_t) >= 4 && sizeof(gid_t) >= 4 ? 1 : -1];
static cpm_context *files;
/* Newlib _*_r wrappers read the syscall errno variable, while direct public
 * calls expose errno through the active reent structure. Keep both in step. */
static void set_error(int value) {
  errno = value;
  *__errno() = value;
}
static int failure(int status) {
  switch (status) {
  case CPM_BAD_DESCRIPTOR:
    set_error(EBADF);
    break;
  case CPM_INVALID:
    set_error(EINVAL);
    break;
  case CPM_NOMEM:
    set_error(ENOMEM);
    break;
  case CPM_NOT_FOUND:
    set_error(ENOENT);
    break;
  case CPM_EXISTS:
    set_error(EEXIST);
    break;
  case CPM_READ_ONLY:
    set_error(EROFS);
    break;
  case CPM_ACCESS:
    set_error(EACCES);
    break;
  case CPM_BUSY:
    set_error(EBUSY);
    break;
  case CPM_LOOP:
    set_error(ELOOP);
    break;
  case CPM_CROSS_DEVICE:
    set_error(EXDEV);
    break;
  case CPM_NOT_DIRECTORY:
    set_error(ENOTDIR);
    break;
  case CPM_IS_DIRECTORY:
    set_error(EISDIR);
    break;
  case CPM_NOT_SEEKABLE:
    set_error(ESPIPE);
    break;
  case CPM_RANGE:
    set_error(EOVERFLOW);
    break;
  case CPM_UNSUPPORTED:
    set_error(ENOSYS);
    break;
  default:
    set_error(EIO);
    break;
  }
  return -1;
}
int cpm_newlib_bind(cpm_context *context) {
  int r = context ? cpm_fd_initialize(context) : CPM_OK;
  if (!r)
    files = context;
  return r;
}
static cpm_offset position(uint64_t n) {
  cpm_offset p = {(cpm_u32)(n >> 32), (cpm_u32)n};
  return p;
}
static int stat_descriptor(int fd, struct stat *st) {
  cpm_fd_info info;
  int r;
  if (!st) {
    set_error(EFAULT);
    return -1;
  }
  r = cpm_fd_stat(files, fd, &info);
  if (r)
    return failure(r);
  *st = (struct stat){0};
  st->st_mode = (mode_t)info.status.mode;
  st->st_size =
      (off_t)(((uint64_t)info.status.size.hi << 32) | info.status.size.lo);
  st->st_ino =
      (ino_t)(((uint64_t)info.status.inode.hi << 32) | info.status.inode.lo);
  if ((uint64_t)st->st_ino !=
      (((uint64_t)info.status.inode.hi << 32) | info.status.inode.lo))
    return failure(CPM_RANGE);
  st->st_dev =
      (dev_t)(((uint64_t)info.status.device.hi << 32) | info.status.device.lo);
  st->st_nlink = (nlink_t)info.status.links;
  st->st_uid = (uid_t)info.status.uid;
  st->st_gid = (gid_t)info.status.gid;
  if ((cpm_u32)st->st_nlink != info.status.links ||
      (cpm_u32)st->st_uid != info.status.uid ||
      (cpm_u32)st->st_gid != info.status.gid)
    return failure(CPM_RANGE);
  st->st_blksize = (blksize_t)info.status.block_size;
  st->st_blocks = (blkcnt_t)(((uint64_t)info.status.blocks.hi << 32) |
                             info.status.blocks.lo);
  st->st_atime = (time_t)((int64_t)info.status.accessed.days * 86400 +
                          info.status.accessed.seconds);
  st->st_mtime = (time_t)((int64_t)info.status.modified.days * 86400 +
                          info.status.modified.seconds);
  st->st_ctime = (time_t)((int64_t)info.status.changed.days * 86400 +
                          info.status.changed.seconds);
  return 0;
}
void *_sbrk(ptrdiff_t increment) {
  void *p = cpm_pc_sbrk(increment);
  if (p == (void *)-1)
    set_error(ENOMEM);
  return p;
}
ssize_t _write(int fd, const void *data, size_t size) {
  const unsigned char *p = data;
  size_t i, done = 0;
  int r;
  if (size > (size_t)PTRDIFF_MAX)
    return failure(CPM_RANGE);
  if (files) {
    r = cpm_fd_write(files, fd, data, size, &done);
    return done ? (ssize_t)done : r ? failure(r) : 0;
  }
  if (fd != 1 && fd != 2) {
    set_error(EBADF);
    return -1;
  }
  if (size > (size_t)PTRDIFF_MAX) {
    set_error(EOVERFLOW);
    return -1;
  }
  for (i = 0; i < size; ++i)
    cpm_pc_putc(p[i]);
  return (ssize_t)size;
}
ssize_t _read(int fd, void *data, size_t size) {
  unsigned char *p = data;
  int ch, r;
  size_t done = 0;
  if (size > (size_t)PTRDIFF_MAX)
    return failure(CPM_RANGE);
  if (files) {
    r = cpm_fd_read(files, fd, data, size, &done);
    return done ? (ssize_t)done : r ? failure(r) : 0;
  }
  if (fd != 0) {
    set_error(EBADF);
    return -1;
  }
  if (!size)
    return 0;
  ch = cpm_pc_getc(1);
  if (ch < 0) {
    set_error(EIO);
    return -1;
  }
  p[0] = (unsigned char)ch;
  return 1;
}
int _close(int fd) {
  if (files) {
    int r = cpm_fd_close(files, fd);
    return r ? failure(r) : 0;
  }
  set_error(EBADF);
  return -1;
}
int _fstat(int fd, struct stat *st) {
  if (files)
    return stat_descriptor(fd, st);
  if (fd < 0 || fd > 2) {
    set_error(EBADF);
    return -1;
  }
  *st = (struct stat){0};
  st->st_mode = S_IFCHR | 0600;
  return 0;
}
int _isatty(int fd) {
  if (files) {
    int terminal = 0, r = cpm_fd_isatty(files, fd, &terminal);
    if (r) {
      failure(r);
      return 0;
    }
    if (!terminal)
      set_error(ENOTTY);
    return terminal;
  }
  if (fd >= 0 && fd <= 2)
    return 1;
  set_error(EBADF);
  return 0;
}
off_t _lseek(int fd, off_t offset, int whence) {
  cpm_offset result;
  uint64_t magnitude;
  int origin, r;
  if (!files)
    return (off_t)failure(CPM_NOT_SEEKABLE);
  if (whence == SEEK_SET)
    origin = CPM_FD_SEEK_SET;
  else if (whence == SEEK_CUR)
    origin = CPM_FD_SEEK_CURRENT;
  else if (whence == SEEK_END)
    origin = CPM_FD_SEEK_END;
  else
    return (off_t)failure(CPM_INVALID);
  /* Unsigned subtraction also handles the minimum signed off_t. */
  magnitude = offset < 0 ? UINT64_C(0) - (uint64_t)offset : (uint64_t)offset;
  r = cpm_fd_seek(files, fd, position(magnitude), offset < 0, origin, &result);
  if (r)
    return (off_t)failure(r);
  return (off_t)(((uint64_t)result.hi << 32) | result.lo);
}
int _open(const char *path, int flags, ...) {
  unsigned native = 0;
  int fd, r, mode = 0;
  va_list ap;
  if (!files)
    return failure(CPM_UNSUPPORTED);
  if (flags & ~(O_ACCMODE | O_CREAT | O_EXCL | O_TRUNC | O_CLOEXEC | O_NOCTTY))
    return failure(CPM_UNSUPPORTED);
  switch (flags & O_ACCMODE) {
  case O_RDONLY:
    native = CPM_FD_READ;
    break;
  case O_WRONLY:
    native = CPM_FD_WRITE;
    break;
  case O_RDWR:
    native = CPM_FD_READ | CPM_FD_WRITE;
    break;
  default:
    return failure(CPM_INVALID);
  }
  if (flags & O_CREAT) {
    native |= CPM_FD_CREATE;
    va_start(ap, flags);
    mode = va_arg(ap, int);
    va_end(ap);
    if (mode & ~0777)
      return failure(CPM_UNSUPPORTED);
    if (flags & O_EXCL)
      native |= CPM_FD_EXCLUSIVE;
  }
  if (flags & O_TRUNC)
    native |= CPM_FD_TRUNCATE;
  if (flags & O_CLOEXEC)
    native |= CPM_FD_CLOEXEC;
  r = cpm_fd_open(files, path, native, (cpm_u32)mode, &fd);
  return r ? failure(r) : fd;
}
int dup(int fd) {
  int out, r;
  if (!files)
    return failure(CPM_BAD_DESCRIPTOR);
  r = cpm_fd_dup(files, fd, 0, 0, &out);
  return r ? failure(r) : out;
}
int dup2(int fd, int destination) {
  int r = cpm_fd_dup2(files, fd, destination);
  return r ? failure(r) : destination;
}
int fsync(int fd) {
  int r = cpm_fd_flush(files, fd);
  return r ? failure(r) : 0;
}
int ftruncate(int fd, off_t size) {
  int r;
  if (size < 0)
    return failure(CPM_INVALID);
  r = cpm_fd_truncate(files, fd, position((uint64_t)size));
  return r ? failure(r) : 0;
}
mode_t umask(mode_t mask) {
  cpm_u32 previous;
  int r = cpm_fd_umask(files, (cpm_u32)mask, &previous);
  return r ? (mode_t)failure(r) : (mode_t)previous;
}
int _fcntl(int fd, int command, ...) {
  unsigned flags;
  int r, argument, out;
  va_list ap;
  if (command == F_GETFD) {
    r = cpm_fd_flags(files, fd, &flags, 0);
    return r ? failure(r) : flags & CPM_FD_CLOEXEC ? FD_CLOEXEC : 0;
  }
  if (command != F_SETFD && command != F_DUPFD)
    return failure(CPM_UNSUPPORTED);
  va_start(ap, command);
  argument = va_arg(ap, int);
  va_end(ap);
  if (command == F_DUPFD) {
    r = cpm_fd_dup(files, fd, argument, 0, &out);
    return r ? failure(r) : out;
  }
  if (argument & ~FD_CLOEXEC)
    return failure(CPM_INVALID);
  flags = argument & FD_CLOEXEC ? CPM_FD_CLOEXEC : 0;
  r = cpm_fd_flags(files, fd, &flags, 1);
  return r ? failure(r) : 0;
}
int _stat(const char *path, struct stat *st) {
  (void)path;
  (void)st;
  set_error(ENOSYS);
  return -1;
}
int _unlink(const char *path) {
  (void)path;
  set_error(ENOSYS);
  return -1;
}
int _getpid(void) { return 1; }
int _kill(int pid, int signal) {
  (void)pid;
  (void)signal;
  set_error(ENOSYS);
  return -1;
}
int _fork(void) {
  set_error(ENOSYS);
  return -1;
}
int _execve(const char *path, char *const argv[], char *const env[]) {
  (void)path;
  (void)argv;
  (void)env;
  set_error(ENOSYS);
  return -1;
}
int _wait(int *status) {
  (void)status;
  set_error(ECHILD);
  return -1;
}
clock_t _times(struct tms *times) {
  (void)times;
  set_error(ENOSYS);
  return (clock_t)-1;
}
int _gettimeofday(struct timeval *tv, void *zone) {
  cpm_time t;
  int64_t seconds;
  (void)zone;
  int r;
  if (!tv) {
    set_error(EFAULT);
    return -1;
  }
  r = files ? cpm_clock_get(files, &t) : cpm_pc_clock(&t);
  if (r)
    return failure(r);
  seconds = (int64_t)t.days * 86400 + t.seconds;
  if (sizeof(tv->tv_sec) < 8) {
    set_error(EOVERFLOW);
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
