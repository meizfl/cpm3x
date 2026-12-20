/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef CPM3X_VFS_H
#define CPM3X_VFS_H
#include "cpm3x.h"
enum { CPM_VFS_NOFOLLOW = 1, CPM_VFS_MISSING = 2 };
/* Installs a shared filesystem dispatch boundary for native/BDOS callers.
 * Backends are borrowed and must outlive the context and its handles.
 * This version is serialized/cooperative; it is not a hosted chroot sandbox. */
int cpm_vfs_enable(cpm_context *);
int cpm_vfs_disable(cpm_context *); /* BUSY while handles remain open */
void cpm_vfs_destroy(cpm_context *);
int cpm_vfs_bind(cpm_context *, const char *drive, const cpm_platform *backend,
                 const char *identity);
int cpm_vfs_mount_at(cpm_context *, const char *path, const char *drive);
int cpm_vfs_unmount_at(cpm_context *, const char *path);
int cpm_vfs_confine(cpm_context *, const char *native_root);
int cpm_vfs_lookup(cpm_context *, const char *path, unsigned flags,
                   char **canonical);
int cpm_vfs_symlink(cpm_context *, const char *target, const char *path);
int cpm_vfs_readlink(cpm_context *, const char *path, char **target);
int cpm_vfs_link(cpm_context *, const char *existing, const char *new_name);
/* Native API integration; not backend escape hatches for applications. */
int cpm_vfs_path(cpm_context *, const char *, char **);
int cpm_vfs_ensure_user(cpm_context *, const char *);
int cpm_vfs_mount_check(cpm_context *, const char *);
int cpm_vfs_clone(cpm_context *parent, cpm_context *child);
void cpm_vfs_unwrap(const cpm_platform *, cpm_platform *);
int cpm_vfs_rmdir(cpm_context *, const char *);
int cpm_vfs_pin_directory(cpm_context *, const char *, void **);
int cpm_vfs_unlink(cpm_context *, const char *);
int cpm_vfs_remove(cpm_context *, const char *);
int cpm_vfs_rename(cpm_context *, const char *, const char *);
int cpm_vfs_rename_replace(cpm_context *, const char *, const char *);
#endif
