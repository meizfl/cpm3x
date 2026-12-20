/* SPDX-License-Identifier: GPL-3.0-only */
#define _XOPEN_SOURCE 700
#include "append_cases.h"
#include "check.h"
#include "cpm3x_host.h"
#include "cpm3x_vfs.h"
#include "fd_cases.h"
#include <ftw.h>
#include <stdlib.h>
#include <string.h>
static int cleanup(const char *path, const struct stat *info, int flag,
                   struct FTW *where) {
  (void)info;
  (void)flag;
  (void)where;
  return remove(path);
}
static void *(*original_allocate)(void *, size_t);
static unsigned fail_allocation;
static void *fault_allocate(void *opaque, size_t size) {
  if (fail_allocation && !--fail_allocation)
    return NULL;
  return original_allocate(opaque, size);
}
int main(void) {
  char temporary[] = "/tmp/cpm3x-fd-XXXXXX", *root = mkdtemp(temporary);
  cpm_context c;
  int fd;
  CHECK(root);
  CHECK(cpm_host_init(&c, root) == CPM_OK);
  CHECK(cpm_fd_initialize(&c) == CPM_INVALID);
  CHECK(cpm_vfs_enable(&c) == CPM_OK);
  fd_cases(&c);
  append_cases(&c);
  CHECK(cpm_fd_initialize(&c) == CPM_OK);
  CHECK(cpm_vfs_symlink(&c, "absent", "A:/dangling") == CPM_OK);
  CHECK(cpm_fd_open(&c, "A:/dangling",
                    CPM_FD_READ | CPM_FD_CREATE | CPM_FD_EXCLUSIVE, 0600,
                    &fd) == CPM_EXISTS);
  CHECK(cpm_fd_open(&c, "A:/", CPM_FD_READ, 0, &fd) == CPM_IS_DIRECTORY);
  CHECK(cpm_fd_open(&c, "A:/alive", CPM_FD_READ | CPM_FD_WRITE | CPM_FD_CREATE,
                    0600, &fd) == CPM_OK);
  CHECK(cpm_vfs_disable(&c) == CPM_BUSY);
  {
    cpm_fd_info info;
    int unused;
    char *canonical = NULL;
    original_allocate = c.platform.allocate;
    c.platform.allocate = fault_allocate;
    fail_allocation = 1;
    CHECK(cpm_fd_dup2(&c, fd, 1) == CPM_NOMEM);
    CHECK(cpm_fd_stat(&c, 1, &info) == CPM_OK && info.type == CPM_FD_CHARACTER);
    fail_allocation = 2;
    CHECK(cpm_fd_open(&c, "A:/must-not-create", CPM_FD_WRITE | CPM_FD_CREATE,
                      0600, &unused) == CPM_NOMEM);
    fail_allocation = 0;
    CHECK(cpm_vfs_lookup(&c, "A:/must-not-create", 0, &canonical) ==
          CPM_NOT_FOUND);
    c.platform.allocate = original_allocate;
  }
  cpm_destroy(&c); /* descriptor cleanup must precede VFS cleanup */
  CHECK(nftw(root, cleanup, 16, FTW_DEPTH | FTW_PHYS) == 0);
  return 0;
}
