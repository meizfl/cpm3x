/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef CPM3X_POSIX_H
#define CPM3X_POSIX_H
#include "cpm3x_fd.h"
typedef struct cpm_posix_directory cpm_posix_directory;
enum {
  CPM_POSIX_NOFOLLOW = 1,
  CPM_POSIX_MISSING = 2,
  CPM_POSIX_MISSING_DIRECTORY = 4
};
typedef struct {
  char *path, *native;
  cpm_file_status status;
  unsigned virtual_directory;
  int exists;
} cpm_posix_node;
/* A distinct pathname view over the same VFS objects. Colon and backslash
 * are ordinary POSIX filename bytes, never drive or separator syntax. */
int cpm_posix_path_busy(cpm_context *, const char *); /* VFS mutation guard */
int cpm_posix_initialize(cpm_context *);
void cpm_posix_destroy(cpm_context *);
int cpm_posix_clone(cpm_context *, cpm_context *);
int cpm_posix_lookup(cpm_context *, const char *, unsigned, cpm_posix_node *);
void cpm_posix_node_free(cpm_context *, cpm_posix_node *);
int cpm_posix_stat(cpm_context *, const char *, int follow, cpm_file_status *);
int cpm_posix_open(cpm_context *, const char *, unsigned, cpm_u32, int *);
int cpm_posix_chdir(cpm_context *, const char *);
int cpm_posix_getcwd(cpm_context *, char **);
int cpm_posix_mkdir(cpm_context *, const char *, cpm_u32);
int cpm_posix_rmdir(cpm_context *, const char *);
int cpm_posix_unlink(cpm_context *, const char *);
int cpm_posix_rename(cpm_context *, const char *, const char *);
int cpm_posix_chmod(cpm_context *, const char *, cpm_u32);
int cpm_posix_chown(cpm_context *, const char *, cpm_u32 uid, cpm_u32 gid, int follow);
int cpm_posix_symlink(cpm_context *, const char *, const char *);
int cpm_posix_readlink(cpm_context *, const char *, char **);
int cpm_posix_link(cpm_context *, const char *, const char *);
int cpm_posix_directory_open(cpm_context *, const char *,
                             cpm_posix_directory **);
int cpm_posix_directory_next(cpm_posix_directory *, const char **);
int cpm_posix_directory_seek(cpm_posix_directory *, size_t);
size_t cpm_posix_directory_tell(const cpm_posix_directory *);
const char *cpm_posix_directory_path(const cpm_posix_directory *);
int cpm_posix_directory_rewind(cpm_posix_directory *);
int cpm_posix_directory_stat(cpm_posix_directory *, cpm_file_status *);
int cpm_posix_directory_close(cpm_posix_directory *);
#endif
