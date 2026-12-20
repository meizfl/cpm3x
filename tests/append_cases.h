/* SPDX-License-Identifier: GPL-3.0-only */
#include "check.h"
#include "cpm3x_fd.h"
#include <string.h>
static void append_cases(cpm_context *c) {
  int a, b, alias;
  unsigned flags;
  cpm_offset p = {0, 0}, zero = {0, 0};
  size_t n;
  char data[20] = {0};
  CHECK(cpm_fd_initialize(c) == CPM_OK);
  CHECK(cpm_fd_open(c, "A:/append-test",
                    CPM_FD_READ | CPM_FD_WRITE | CPM_FD_CREATE | CPM_FD_APPEND,
                    0600, &a) == CPM_OK);
  CHECK(cpm_fd_write(c, a, "abc", 3, &n) == CPM_OK && n == 3);
  CHECK(cpm_fd_open(c, "A:/append-test",
                    CPM_FD_READ | CPM_FD_WRITE | CPM_FD_APPEND, 0,
                    &b) == CPM_OK);
  CHECK(cpm_fd_read(c, b, data, 1, &n) == CPM_OK && n == 1 && data[0] == 'a');
  CHECK(cpm_fd_seek(c, b, zero, 0, CPM_FD_SEEK_SET, &p) == CPM_OK);
  CHECK(cpm_fd_write(c, b, "B", 1, &n) == CPM_OK && n == 1);
  CHECK(cpm_fd_seek(c, b, zero, 0, CPM_FD_SEEK_CURRENT, &p) == CPM_OK &&
        p.lo == 4);
  CHECK(cpm_fd_seek(c, a, zero, 0, CPM_FD_SEEK_SET, &p) == CPM_OK);
  CHECK(cpm_fd_write(c, a, NULL, 0, &n) == CPM_OK && n == 0);
  CHECK(cpm_fd_seek(c, a, zero, 0, CPM_FD_SEEK_CURRENT, &p) == CPM_OK &&
        !p.hi && !p.lo);
  CHECK(cpm_fd_write(c, a, "A", 1, &n) == CPM_OK && n == 1);
  CHECK(cpm_fd_seek(c, a, zero, 0, CPM_FD_SEEK_CURRENT, &p) == CPM_OK &&
        p.lo == 5);
  CHECK(cpm_fd_dup(c, a, 0, 0, &alias) == CPM_OK);
  flags = 0;
  CHECK(cpm_fd_status_flags(c, alias, &flags, 1) == CPM_OK);
  CHECK(cpm_fd_status_flags(c, a, &flags, 0) == CPM_OK &&
        flags == (CPM_FD_READ | CPM_FD_WRITE));
  CHECK(cpm_fd_seek(c, a, zero, 0, CPM_FD_SEEK_SET, &p) == CPM_OK);
  CHECK(cpm_fd_write(c, alias, "Z", 1, &n) == CPM_OK && n == 1);
  CHECK(cpm_fd_status_flags(c, b, &flags, 0) == CPM_OK &&
        (flags & CPM_FD_APPEND));
  CHECK(cpm_fd_write(c, b, "C", 1, &n) == CPM_OK && n == 1);
  flags = CPM_FD_APPEND;
  CHECK(cpm_fd_status_flags(c, alias, &flags, 1) == CPM_OK);
  CHECK(cpm_fd_write(c, a, "D", 1, &n) == CPM_OK && n == 1);
  CHECK(cpm_drive_protect(c, "A", 1) == CPM_OK);
  CHECK(cpm_fd_write(c, a, "bad", 3, &n) == CPM_READ_ONLY && n == 0);
  CHECK(cpm_drive_protect(c, "A", 0) == CPM_OK);
  CHECK(cpm_fd_seek(c, a, zero, 0, CPM_FD_SEEK_SET, &p) == CPM_OK);
  CHECK(cpm_fd_read(c, a, data, sizeof(data), &n) == CPM_OK && n == 7 &&
        !memcmp(data, "ZbcBACD", 7));
  CHECK(cpm_fd_close(c, a) == CPM_OK);
  CHECK(cpm_fd_close(c, b) == CPM_OK);
  CHECK(cpm_fd_close(c, alias) == CPM_OK);
  CHECK(cpm_fd_open(c, "A:/append-test", CPM_FD_READ | CPM_FD_APPEND, 0, &a) ==
        CPM_OK);
  CHECK(cpm_fd_read(c, a, data, 3, &n) == CPM_OK && n == 3 &&
        !memcmp(data, "Zbc", 3));
  flags = CPM_FD_WRITE;
  CHECK(cpm_fd_status_flags(c, a, &flags, 1) == CPM_OK);
  CHECK(cpm_fd_status_flags(c, a, &flags, 0) == CPM_OK && flags == CPM_FD_READ);
  CHECK(cpm_fd_write(c, a, "bad", 3, &n) == CPM_BAD_DESCRIPTOR);
  CHECK(cpm_fd_close(c, a) == CPM_OK);
  CHECK(cpm_remove(c, "A:/append-test") == CPM_OK);
  cpm_fd_destroy(c);
}
