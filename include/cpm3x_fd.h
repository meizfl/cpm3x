/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef CPM3X_FD_H
#define CPM3X_FD_H
#include "cpm3x.h"
/* Descriptor foundation for POSIX. Paths are native VFS paths at this stage.
 * Calls are serialized by the cooperative caller; no host libc is used.
 * Separate opens have separate offsets; dup shares an open description.
 * Tables belong to a context and are destroyed before its VFS. */
enum {
  CPM_FD_READ = 1,
  CPM_FD_WRITE = 2,
  CPM_FD_CREATE = 4,
  CPM_FD_EXCLUSIVE = 8,
  CPM_FD_TRUNCATE = 16,
  CPM_FD_CLOEXEC = 32,
  /* Path-view flags are consumed by cpm_posix_open, not native fd_open. */
  CPM_FD_DIRECTORY = 64,
  CPM_FD_NOFOLLOW = 128,
  CPM_FD_APPEND = 256
};
enum { CPM_FD_SEEK_SET, CPM_FD_SEEK_CURRENT, CPM_FD_SEEK_END };
enum { CPM_FD_REGULAR, CPM_FD_CHARACTER, CPM_FD_DIRECTORY_TYPE };
typedef struct {
  cpm_file_status status;
  unsigned type;
} cpm_fd_info;
struct cpm_posix_directory;
/* adopt consumes the stream only on success; get_directory borrows it. */
int cpm_fd_adopt_directory(cpm_context *, struct cpm_posix_directory *,
                           unsigned, int *);
int cpm_fd_get_directory(cpm_context *, int, struct cpm_posix_directory **);
int cpm_fd_initialize(cpm_context *);
void cpm_fd_destroy(cpm_context *);
int cpm_fd_open(cpm_context *, const char *, unsigned flags,
                cpm_u32 creation_mode, int *fd);
int cpm_fd_close(cpm_context *, int fd);
int cpm_fd_creation_mode(cpm_context *, cpm_u32, cpm_u32 *);
int cpm_fd_umask(cpm_context *, cpm_u32 mask, cpm_u32 *previous);
int cpm_fd_dup(cpm_context *, int fd, int minimum, int cloexec, int *out);
int cpm_fd_dup2(cpm_context *, int fd, int destination);
int cpm_fd_status_flags(cpm_context *, int, unsigned *, int set);
int cpm_fd_flags(cpm_context *, int fd, unsigned *flags, int set);
int cpm_fd_close_exec(cpm_context *);
int cpm_fd_read(cpm_context *, int fd, void *, size_t, size_t *done);
int cpm_fd_write(cpm_context *, int fd, const void *, size_t, size_t *done);
/* Signed displacement expressed without requiring a 64-bit C integer type. */
int cpm_fd_seek(cpm_context *, int fd, cpm_offset magnitude, int negative,
                int origin, cpm_offset *result);
int cpm_fd_truncate(cpm_context *, int fd, cpm_offset length);
int cpm_fd_stat(cpm_context *, int fd, cpm_fd_info *);
int cpm_fd_isatty(cpm_context *, int fd, int *);
int cpm_fd_flush(cpm_context *, int fd);
#endif
