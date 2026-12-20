/* SPDX-License-Identifier: GPL-3.0-only */
#define _GNU_SOURCE 1
#define _DEFAULT_SOURCE 1
#define _POSIX_C_SOURCE 200809L
/* Native newlib provider, with early console/heap and VFS descriptors.
 * POSIX namespace over shared VFS; unsupported process calls fail explicitly.
 */
#include "../../boot/x86_64/kernel.h"
#include "cpm3x_fd.h"
#include "cpm3x_newlib.h"
#include "cpm3x_posix.h"
#include "cpm3x_task.h"
#include "cpm3x_identity.h"
#include "cpm3x_program.h"
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <reent.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/times.h>
#include <sys/wait.h>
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
  case CPM_PERMISSION:
    set_error(EPERM);
    break;
  case CPM_AGAIN:
    set_error(EAGAIN);
    break;
  case CPM_BROKEN_PIPE:
    set_error(EPIPE);
    break;
  case CPM_INTERRUPTED:
    set_error(EINTR);
    break;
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
  case CPM_NAME_TOO_LONG:
    set_error(ENAMETOOLONG);
    break;
  case CPM_NOT_EMPTY:
    set_error(ENOTEMPTY);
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
cpm_context *cpm_newlib_context(void) { return files; }
int cpm_newlib_bind(cpm_context *context) {
  int r = context ? cpm_posix_initialize(context) : CPM_OK;
  if (!r)
    files = context;
  return r;
}
typedef struct {
  cpm_scheduler *scheduler;
  cpm_context *dispatcher_files;
  struct _reent *dispatcher_reent;
} newlib_scheduler;
static int thread_libc_prepare(void *opaque, cpm_context *context, void **out) {
  newlib_scheduler *binding = opaque;
  struct _reent *state;
  int r = cpm_posix_initialize(context);
  if (!r) r = cpm_scheduler_bind_io(binding->scheduler, context);
  if (r) return r;
  state = malloc(sizeof(*state));
  if (!state) return CPM_NOMEM;
  _REENT_INIT_PTR(state);
  *out = state;
  return CPM_OK;
}
static void thread_libc_dispatch(void *opaque) {
  newlib_scheduler *binding = opaque;
  binding->dispatcher_files = files;
  binding->dispatcher_reent = _impure_ptr;
}
static void thread_libc_activate(void *opaque, cpm_context *context, void *state) {
  newlib_scheduler *binding = opaque;
  files = context ? context : binding->dispatcher_files;
  _impure_ptr = state ? state : binding->dispatcher_reent;
  errno = _impure_ptr->_errno;
}
static void thread_libc_release(void *opaque, cpm_context *context, void *state) {
  (void)opaque; (void)context;
  _reclaim_reent(state);
  free(state);
}
static void thread_libc_dispose(void *opaque) { free(opaque); }
int cpm_newlib_attach_scheduler(cpm_scheduler *scheduler) {
  newlib_scheduler *binding = malloc(sizeof(*binding));
  cpm_task_runtime runtime;
  int r;
  if (!binding) return CPM_NOMEM;
  *binding = (newlib_scheduler){scheduler, NULL, NULL};
  runtime = (cpm_task_runtime){binding, thread_libc_prepare, thread_libc_dispatch,
    thread_libc_activate, thread_libc_release, thread_libc_dispose};
  r = cpm_scheduler_set_runtime(scheduler, &runtime);
  if (r) free(binding);
  return r;
}
static cpm_offset position(uint64_t n) {
  cpm_offset p = {(cpm_u32)(n >> 32), (cpm_u32)n};
  return p;
}
static int export_status(const cpm_file_status *info, struct stat *st) {
  if (!st) {
    set_error(EFAULT);
    return -1;
  }
  *st = (struct stat){0};
  st->st_mode = (mode_t)info->mode;
  st->st_size = (off_t)(((uint64_t)info->size.hi << 32) | info->size.lo);
  st->st_ino = (ino_t)(((uint64_t)info->inode.hi << 32) | info->inode.lo);
  if ((uint64_t)st->st_ino !=
      (((uint64_t)info->inode.hi << 32) | info->inode.lo))
    return failure(CPM_RANGE);
  st->st_dev = (dev_t)(((uint64_t)info->device.hi << 32) | info->device.lo);
  st->st_nlink = (nlink_t)info->links;
  st->st_uid = (uid_t)info->uid;
  st->st_gid = (gid_t)info->gid;
  if ((cpm_u32)st->st_nlink != info->links ||
      (cpm_u32)st->st_uid != info->uid || (cpm_u32)st->st_gid != info->gid)
    return failure(CPM_RANGE);
  st->st_blksize = (blksize_t)info->block_size;
  st->st_blocks =
      (blkcnt_t)(((uint64_t)info->blocks.hi << 32) | info->blocks.lo);
  st->st_atime =
      (time_t)((int64_t)info->accessed.days * 86400 + info->accessed.seconds);
  st->st_mtime =
      (time_t)((int64_t)info->modified.days * 86400 + info->modified.seconds);
  st->st_ctime =
      (time_t)((int64_t)info->changed.days * 86400 + info->changed.seconds);
  return 0;
}
static int stat_descriptor(int fd, struct stat *st) {
  cpm_fd_info info;
  int r = cpm_fd_stat(files, fd, &info);
  return r ? failure(r) : export_status(&info.status, st);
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
    cpm_program_dispatch();
    r = cpm_fd_write(files, fd, data, size, &done);
    if(r==CPM_BROKEN_PIPE)(void)cpm_program_kill(cpm_program_pid(),SIGPIPE);
    cpm_program_dispatch();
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
    cpm_program_dispatch();
    r = cpm_fd_read(files, fd, data, size, &done);
    cpm_program_dispatch();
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
  if (flags & ~(O_ACCMODE | O_CREAT | O_EXCL | O_TRUNC | O_CLOEXEC | O_NOCTTY |
                O_NOFOLLOW | O_DIRECTORY | O_APPEND | O_NONBLOCK))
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
    if (mode & ~07777)
      return failure(CPM_UNSUPPORTED);
    if (flags & O_EXCL)
      native |= CPM_FD_EXCLUSIVE;
  }
  if (flags & O_TRUNC)
    native |= CPM_FD_TRUNCATE;
  if (flags & O_CLOEXEC)
    native |= CPM_FD_CLOEXEC;
  if (flags & O_NOFOLLOW)
    native |= CPM_FD_NOFOLLOW;
  if (flags & O_DIRECTORY)
    native |= CPM_FD_DIRECTORY;
  if (flags & O_APPEND)
    native |= CPM_FD_APPEND;
  if (flags & O_NONBLOCK)
    native |= CPM_FD_NONBLOCK;
  r = cpm_posix_open(files, path, native, (cpm_u32)mode, &fd);
  return r ? failure(r) : fd;
}
int pipe2(int ends[2], int flags) {
  unsigned native = 0;
  int r;
  if (!ends) { set_error(EFAULT); return -1; }
  if (flags & ~(O_NONBLOCK | O_CLOEXEC)) return failure(CPM_INVALID);
  if (flags & O_NONBLOCK) native |= CPM_FD_NONBLOCK;
  if (flags & O_CLOEXEC) native |= CPM_FD_CLOEXEC;
  r = cpm_fd_pipe(files, 4096, native, ends);
  return r ? failure(r) : 0;
}
int pipe(int ends[2]) { return pipe2(ends, 0); }
int poll(struct pollfd *items, nfds_t count, int timeout) {
  cpm_pollfd *native;
  size_t i, ready;
  int r;
  if (count && !items) { set_error(EFAULT); return -1; }
  if (count > SIZE_MAX / sizeof(*native) || count > INT_MAX) return failure(CPM_INVALID);
  /* A finite timeout requires a board monotonic timer; do not silently
   * return zero or substitute a wall clock for an unavailable timer. */
  if (timeout > 0) return failure(CPM_UNSUPPORTED);
  native = count ? malloc((size_t)count * sizeof(*native)) : NULL;
  if (count && !native) return failure(CPM_NOMEM);
  for (i = 0; i < (size_t)count; ++i) {
    unsigned events = 0;
    if (items[i].events & POLLIN) events |= CPM_POLL_IN;
    if (items[i].events & POLLOUT) events |= CPM_POLL_OUT;
    native[i] = (cpm_pollfd){items[i].fd, events, 0};
  }
  r = timeout < 0 ? cpm_fd_poll_wait(files, native, (size_t)count, &ready)
                  : cpm_fd_poll(files, native, (size_t)count, &ready);
  if (!r) for (i = 0; i < (size_t)count; ++i) {
    unsigned events = native[i].returned;
    items[i].revents = (short)(((events & CPM_POLL_IN) ? POLLIN : 0) |
      ((events & CPM_POLL_OUT) ? POLLOUT : 0) | ((events & CPM_POLL_ERROR) ? POLLERR : 0) |
      ((events & CPM_POLL_HUP) ? POLLHUP : 0) | ((events & CPM_POLL_INVALID) ? POLLNVAL : 0));
  }
  free(native);
  cpm_program_dispatch();
  return r ? failure(r) : (int)ready;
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
  if (command == F_GETFL) {
    r = cpm_fd_status_flags(files, fd, &flags, 0);
    if (r)
      return failure(r);
    out = (flags & (CPM_FD_READ | CPM_FD_WRITE)) == (CPM_FD_READ | CPM_FD_WRITE)
              ? O_RDWR
          : (flags & CPM_FD_WRITE) ? O_WRONLY
                                   : O_RDONLY;
    return out | ((flags & CPM_FD_APPEND) ? O_APPEND : 0) |
                 ((flags & CPM_FD_NONBLOCK) ? O_NONBLOCK : 0);
  }
  if (command == F_GETFD) {
    r = cpm_fd_flags(files, fd, &flags, 0);
    return r ? failure(r) : flags & CPM_FD_CLOEXEC ? FD_CLOEXEC : 0;
  }
  if (command != F_SETFD && command != F_DUPFD && command != F_SETFL)
    return failure(CPM_UNSUPPORTED);
  va_start(ap, command);
  argument = va_arg(ap, int);
  va_end(ap);
  if (command == F_SETFL) {
    if (argument & ~(O_ACCMODE | O_APPEND | O_NONBLOCK))
      return failure(CPM_UNSUPPORTED);
    flags = ((argument & O_APPEND) ? CPM_FD_APPEND : 0U) |
            ((argument & O_NONBLOCK) ? CPM_FD_NONBLOCK : 0U);
    r = cpm_fd_status_flags(files, fd, &flags, 1);
    return r ? failure(r) : 0;
  }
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
static int path_stat(const char *path, struct stat *st, int follow) {
  cpm_file_status info;
  int r = cpm_posix_stat(files, path, follow, &info);
  return r ? failure(r) : export_status(&info, st);
}
int _stat(const char *path, struct stat *st) { return path_stat(path, st, 1); }
int lstat(const char *path, struct stat *st) { return path_stat(path, st, 0); }
int _mkdir(const char *path, mode_t mode) {
  int r = cpm_posix_mkdir(files, path, (cpm_u32)mode);
  return r ? failure(r) : 0;
}
int rmdir(const char *path) {
  int r = cpm_posix_rmdir(files, path);
  return r ? failure(r) : 0;
}
int chmod(const char *path, mode_t mode) {
  int r = cpm_posix_chmod(files, path, (cpm_u32)mode);
  return r ? failure(r) : 0;
}
int chdir(const char *path) {
  int r = cpm_posix_chdir(files, path);
  return r ? failure(r) : 0;
}
char *getcwd(char *buffer, size_t size) {
  char *path = NULL;
  size_t n;
  int r = cpm_posix_getcwd(files, &path);
  if (r) {
    failure(r);
    return NULL;
  }
  n = strlen(path) + 1;
  if (!buffer) {
    if (size && size < n) {
      cpm_free(files, path);
      set_error(ERANGE);
      return NULL;
    }
    buffer = malloc(size ? size : n);
    if (!buffer) {
      cpm_free(files, path);
      set_error(ENOMEM);
      return NULL;
    }
  } else if (size < n) {
    cpm_free(files, path);
    set_error(ERANGE);
    return NULL;
  }
  memcpy(buffer, path, n);
  cpm_free(files, path);
  return buffer;
}
int symlink(const char *target, const char *path) {
  int r = cpm_posix_symlink(files, target, path);
  return r ? failure(r) : 0;
}
ssize_t readlink(const char *path, char *buffer, size_t size) {
  char *target = NULL;
  size_t n;
  int r;
  if (!buffer || !size)
    return failure(CPM_INVALID);
  if (size > (size_t)PTRDIFF_MAX)
    return failure(CPM_RANGE);
  r = cpm_posix_readlink(files, path, &target);
  if (r)
    return failure(r);
  n = strlen(target);
  if (n > size)
    n = size;
  memcpy(buffer, target, n);
  cpm_free(files, target);
  return (ssize_t)n;
}
int _link(const char *source, const char *destination) {
  int r = cpm_posix_link(files, source, destination);
  return r ? failure(r) : 0;
}
struct cpm_newlib_directory {
  cpm_context *context;
  int descriptor;
  struct dirent *entry;
  size_t capacity;
};
static cpm_posix_directory *directory_stream(DIR *d) {
  cpm_posix_directory *stream = NULL;
  int r;
  if (!d || d->context != files) {
    set_error(EBADF);
    return NULL;
  }
  r = cpm_fd_get_directory(files, d->descriptor, &stream);
  if (r) {
    failure(r);
    return NULL;
  }
  return stream;
}
DIR *fdopendir(int fd) {
  cpm_posix_directory *stream;
  DIR *d;
  int r = cpm_fd_get_directory(files, fd, &stream);
  if (r) {
    failure(r);
    return NULL;
  }
  d = malloc(sizeof(*d));
  if (!d) {
    set_error(ENOMEM);
    return NULL;
  }
  *d = (DIR){files, fd, NULL, 0};
  return d;
}
DIR *opendir(const char *path) {
  DIR *d;
  int fd = _open(path, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
  if (fd < 0)
    return NULL;
  d = fdopendir(fd);
  if (!d) {
    int saved = errno;
    _close(fd);
    set_error(saved);
  }
  return d;
}
int dirfd(DIR *d) { return directory_stream(d) ? d->descriptor : -1; }
struct dirent *readdir(DIR *d) {
  cpm_posix_directory *stream = directory_stream(d);
  cpm_file_status info;
  char *child;
  const char *name, *base;
  size_t start, n, a, total;
  struct dirent *entry;
  int r;
  if (!stream)
    return NULL;
  start = cpm_posix_directory_tell(stream);
  r = cpm_posix_directory_next(stream, &name);
  if (r == CPM_END)
    return NULL;
  if (r) {
    failure(r);
    return NULL;
  }
  n = strlen(name);
  a = sizeof(struct dirent);
  if (n > SIZE_MAX - a - 1) {
    failure(CPM_RANGE);
    return NULL;
  }
  total = a + n + 1;
  if (total > d->capacity) {
    entry = realloc(d->entry, total);
    if (!entry) {
      cpm_posix_directory_seek(stream, start);
      set_error(ENOMEM);
      return NULL;
    }
    d->entry = entry;
    d->capacity = total;
  }
  entry = d->entry;
  memset(entry, 0, a);
  memcpy(entry->d_name, name, n + 1);
  entry->d_reclen = total;
  if (cpm_posix_directory_tell(stream) > (size_t)INT64_MAX) {
    failure(CPM_RANGE);
    return NULL;
  }
  entry->d_off = (off_t)cpm_posix_directory_tell(stream);
  base = cpm_posix_directory_path(stream);
  a = strlen(base);
  if (a <= SIZE_MAX - n - 2) {
    child = malloc(a + n + 2);
    if (child) {
      memcpy(child, base, a);
      child[a] = '/';
      memcpy(child + a + 1, name, n + 1);
      if (!cpm_posix_stat(files, child, 0, &info)) {
        entry->d_ino = (ino_t)(((uint64_t)info.inode.hi << 32) | info.inode.lo);
        entry->d_type = (unsigned char)((info.mode >> 12) & 15);
      }
      free(child);
    }
  }
  return entry;
}
int closedir(DIR *d) {
  int r;
  if (!directory_stream(d))
    return -1;
  r = cpm_fd_close(files, d->descriptor);
  free(d->entry);
  free(d);
  return r ? failure(r) : 0;
}
void rewinddir(DIR *d) {
  cpm_posix_directory *stream = directory_stream(d);
  int r;
  if (stream) {
    r = cpm_posix_directory_rewind(stream);
    if (r)
      failure(r);
  }
}
long telldir(DIR *d) {
  cpm_posix_directory *stream = directory_stream(d);
  size_t n;
  if (!stream)
    return -1;
  n = cpm_posix_directory_tell(stream);
  if (n > (size_t)LONG_MAX)
    return failure(CPM_RANGE);
  return (long)n;
}
void seekdir(DIR *d, long location) {
  cpm_posix_directory *stream = directory_stream(d);
  int r;
  if (stream) {
    r = location < 0 ? CPM_INVALID
                     : cpm_posix_directory_seek(stream, (size_t)location);
    if (r)
      failure(r);
  }
}
/* Always use the VFS replacement operation, never newlib's link/unlink fallback. */
int _rename_r(struct _reent *reent, const char *source, const char *destination) {
  int r = cpm_posix_rename(files, source, destination);
  if (!r) return 0;
  failure(r);
  _REENT_ERRNO(reent) = *__errno();
  return -1;
}
int _unlink(const char *path) {
  int r = cpm_posix_unlink(files, path);
  return r ? failure(r) : 0;
}
uid_t getuid(void) { return files ? (uid_t)files->identity.uid : 0; }
uid_t geteuid(void) { return files ? (uid_t)files->identity.euid : 0; }
gid_t getgid(void) { return files ? (gid_t)files->identity.gid : 0; }
gid_t getegid(void) { return files ? (gid_t)files->identity.egid : 0; }
int setuid(uid_t id) { int r = cpm_identity_setuid(files, (cpm_u32)id); return r ? failure(r) : 0; }
int setgid(gid_t id) { int r = cpm_identity_setgid(files, (cpm_u32)id); return r ? failure(r) : 0; }
int seteuid(uid_t id) {
  int r;
  if ((cpm_u32)id == CPM_ID_KEEP) return failure(CPM_INVALID);
  r = cpm_identity_setresuid(files, CPM_ID_KEEP, (cpm_u32)id, CPM_ID_KEEP);
  return r ? failure(r) : 0;
}
int setegid(gid_t id) {
  int r;
  if ((cpm_u32)id == CPM_ID_KEEP) return failure(CPM_INVALID);
  r = cpm_identity_setresgid(files, CPM_ID_KEEP, (cpm_u32)id, CPM_ID_KEEP);
  return r ? failure(r) : 0;
}
int setresuid(uid_t real, uid_t effective, uid_t saved) {
  int r = cpm_identity_setresuid(files, (cpm_u32)real, (cpm_u32)effective, (cpm_u32)saved);
  return r ? failure(r) : 0;
}
int setresgid(gid_t real, gid_t effective, gid_t saved) {
  int r = cpm_identity_setresgid(files, (cpm_u32)real, (cpm_u32)effective, (cpm_u32)saved);
  return r ? failure(r) : 0;
}
int getresuid(uid_t *real, uid_t *effective, uid_t *saved) {
  if (!real || !effective || !saved) { set_error(EFAULT); return -1; }
  if (!files) return failure(CPM_UNSUPPORTED);
  *real = (uid_t)files->identity.uid; *effective = (uid_t)files->identity.euid; *saved = (uid_t)files->identity.suid;
  return 0;
}
int getresgid(gid_t *real, gid_t *effective, gid_t *saved) {
  if (!real || !effective || !saved) { set_error(EFAULT); return -1; }
  if (!files) return failure(CPM_UNSUPPORTED);
  *real = (gid_t)files->identity.gid; *effective = (gid_t)files->identity.egid; *saved = (gid_t)files->identity.sgid;
  return 0;
}
int setreuid(uid_t real, uid_t effective) {
  cpm_u32 saved;
  int r;
  if (!files) return failure(CPM_UNSUPPORTED);
  if (files->identity.euid && (cpm_u32)real != CPM_ID_KEEP &&
      (cpm_u32)real != files->identity.uid && (cpm_u32)real != files->identity.euid)
    return failure(CPM_PERMISSION);
  saved = ((cpm_u32)real != CPM_ID_KEEP ||
      ((cpm_u32)effective != CPM_ID_KEEP && (cpm_u32)effective != files->identity.uid))
      ? ((cpm_u32)effective == CPM_ID_KEEP ? files->identity.euid : (cpm_u32)effective) : CPM_ID_KEEP;
  r = cpm_identity_setresuid(files, (cpm_u32)real, (cpm_u32)effective, saved);
  return r ? failure(r) : 0;
}
int setregid(gid_t real, gid_t effective) {
  cpm_u32 saved;
  int r;
  if (!files) return failure(CPM_UNSUPPORTED);
  if (files->identity.euid && (cpm_u32)real != CPM_ID_KEEP &&
      (cpm_u32)real != files->identity.gid && (cpm_u32)real != files->identity.egid)
    return failure(CPM_PERMISSION);
  saved = ((cpm_u32)real != CPM_ID_KEEP ||
      ((cpm_u32)effective != CPM_ID_KEEP && (cpm_u32)effective != files->identity.gid))
      ? ((cpm_u32)effective == CPM_ID_KEEP ? files->identity.egid : (cpm_u32)effective) : CPM_ID_KEEP;
  r = cpm_identity_setresgid(files, (cpm_u32)real, (cpm_u32)effective, saved);
  return r ? failure(r) : 0;
}
int getgroups(int size, gid_t *groups) {
  if (!files) return failure(CPM_UNSUPPORTED);
  if (size < 0 || (size && (size_t)size < files->identity.group_count)) return failure(CPM_INVALID);
  if (files->identity.group_count > INT_MAX) return failure(CPM_RANGE);
  if (size && files->identity.group_count && !groups) { set_error(EFAULT); return -1; }
  if (size) for (size_t i = 0; i < files->identity.group_count; ++i) groups[i] = (gid_t)files->identity.groups[i];
  return (int)files->identity.group_count;
}
int setgroups(int size, const gid_t *groups) {
  cpm_u32 *copy;
  int r;
  if (!files) return failure(CPM_UNSUPPORTED);
  if (files->identity.euid) return failure(CPM_PERMISSION);
  if (size < 0 || (size_t)size > SIZE_MAX / sizeof(*copy)) return failure(CPM_INVALID);
  if (size && !groups) { set_error(EFAULT); return -1; }
  copy = size ? malloc((size_t)size * sizeof(*copy)) : NULL;
  if (size && !copy) return failure(CPM_NOMEM);
  for (int i = 0; i < size; ++i) copy[i] = (cpm_u32)groups[i];
  r = cpm_identity_setgroups(files, copy, (size_t)size);
  free(copy); return r ? failure(r) : 0;
}
int chown(const char *path, uid_t uid, gid_t gid) {
  int r = cpm_posix_chown(files, path, (cpm_u32)uid, (cpm_u32)gid, 1);
  return r ? failure(r) : 0;
}
int lchown(const char *path, uid_t uid, gid_t gid) {
  int r = cpm_posix_chown(files, path, (cpm_u32)uid, (cpm_u32)gid, 0);
  return r ? failure(r) : 0;
}
int _getpid(void) { return cpm_program_pid(); }
int _kill(int pid, int signal) {
  int r=cpm_program_kill(pid,signal);
  if(r==CPM_NOT_FOUND){set_error(ESRCH);return -1;}
  return r?failure(r):0;
}
int _fork(void) {
  set_error(ENOSYS);
  return -1;
}
int _execve(const char *path, char *const argv[], char *const env[]) {
  int r=cpm_program_exec(path,argv,env);
  return failure(r);
}
int _wait(int *status) { return waitpid(-1,status,0); }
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
  (void)cpm_program_try_exit(status);
  cpm_pc_halt();
  for (;;) {
  }
}
