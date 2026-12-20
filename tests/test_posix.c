/* SPDX-License-Identifier: GPL-3.0-only */
#define _XOPEN_SOURCE 700
#include "check.h"
#include "cpm3x_host.h"
#include "cpm3x_vfs.h"
#include "posix_cases.h"
#include <ftw.h>
#include <stdlib.h>
static int cleanup(const char *p, const struct stat *st, int flag,
                   struct FTW *where) {
  (void)st;
  (void)flag;
  (void)where;
  return remove(p);
}
int main(void) {
  char temporary[] = "/tmp/cpm3x-posix-XXXXXX", *root = mkdtemp(temporary);
  cpm_context c;
  CHECK(root);
  CHECK(cpm_host_init(&c, root) == CPM_OK);
  CHECK(cpm_vfs_enable(&c) == CPM_OK);
  posix_cases(&c);
  cpm_destroy(&c);
  CHECK(nftw(root, cleanup, 16, FTW_DEPTH | FTW_PHYS) == 0);
  return 0;
}
