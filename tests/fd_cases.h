/* SPDX-License-Identifier: GPL-3.0-only */
/* Same descriptor semantics exercised on hosted files and native ext4. */
#include "check.h"
#include "cpm3x_fd.h"
#include "cpm3x_vfs.h"
#include <string.h>
static void fd_cases(cpm_context *c) {
  int a, b, separate, writer;
  unsigned flags;
  cpm_u32 mask, mode;
  cpm_offset position = {0, 0}, zero = {0, 0}, huge = {1, 17};
  cpm_fd_info info;
  char data[8] = {0};
  size_t n;
  CHECK(cpm_fd_initialize(c) == CPM_OK);
  CHECK(cpm_fd_initialize(c) == CPM_OK);
  CHECK(cpm_fd_umask(c, 0027, &mask) == CPM_OK && mask == 0022);
  CHECK(
      cpm_fd_open(c, "A:/fd-test",
                  CPM_FD_READ | CPM_FD_WRITE | CPM_FD_CREATE | CPM_FD_EXCLUSIVE,
                  0666, &a) == CPM_OK &&
      a == 3);
  mode = 0;
  CHECK(c->platform.permissions(cpm_filesystem(&c->platform), "A:/fd-test",
                                &mode, 0) == CPM_OK);
  CHECK((mode & 0777) == 0640);
  CHECK(cpm_fd_write(c, a, "abcdef", 6, &n) == CPM_OK && n == 6);
  CHECK(cpm_fd_open(c, "A:/fd-test", CPM_FD_READ, 0, &separate) == CPM_OK);
  CHECK(cpm_fd_read(c, separate, data, 1, &n) == CPM_OK && n == 1 &&
        data[0] == 'a');
  CHECK(cpm_fd_close(c, separate) == CPM_OK);
  {
    cpm_time times[3];
    cpm_date date = {2100, 3, 1, 1, 2, 3};
    CHECK(cpm_time_from_date(&date, &times[0]) == CPM_OK);
    times[1] = times[2] = times[0];
    CHECK(cpm_timestamps(c, "A:/fd-test", times, 1) == CPM_OK);
    CHECK(cpm_fd_stat(c, a, &info) == CPM_OK);
    CHECK(info.status.modified.days == times[2].days &&
          info.status.modified.seconds == times[2].seconds);
    CHECK((info.status.mode & 0777) == 0640 && info.status.links == 1);
    CHECK(info.status.inode.hi || info.status.inode.lo);
    CHECK(cpm_vfs_link(c, "A:/fd-test", "A:/fd-hard") == CPM_OK);
    CHECK(cpm_fd_stat(c, a, &info) == CPM_OK && info.status.links == 2);
    CHECK(cpm_remove(c, "A:/fd-hard") == CPM_OK);
    CHECK(cpm_fd_stat(c, a, &info) == CPM_OK && info.status.links == 1);
  }
  CHECK(cpm_fd_stat(c, a, &info) == CPM_OK && info.type == CPM_FD_REGULAR &&
        info.status.size.lo == 6);
  CHECK(cpm_fd_seek(c, a, zero, 0, CPM_FD_SEEK_SET, &position) == CPM_OK);
  CHECK(cpm_fd_dup(c, a, 0, 1, &b) == CPM_OK && b == 4);
  CHECK(cpm_fd_read(c, a, data, 2, &n) == CPM_OK && n == 2 &&
        !memcmp(data, "ab", 2));
  CHECK(cpm_fd_read(c, b, data, 2, &n) == CPM_OK && n == 2 &&
        !memcmp(data, "cd", 2));
  CHECK(cpm_fd_open(c, "A:/fd-test", CPM_FD_READ, 0, &separate) == CPM_OK &&
        separate == 5);
  CHECK(cpm_fd_read(c, separate, data, 2, &n) == CPM_OK && n == 2 &&
        !memcmp(data, "ab", 2));
  CHECK(cpm_fd_flags(c, b, &flags, 0) == CPM_OK && flags == CPM_FD_CLOEXEC);
  CHECK(cpm_fd_dup2(c, a, b) == CPM_OK);
  CHECK(cpm_fd_flags(c, b, &flags, 0) == CPM_OK && flags == 0);
  CHECK(cpm_fd_dup2(c, a, a) == CPM_OK);
  CHECK(cpm_fd_close(c, a) == CPM_OK);
  CHECK(cpm_fd_read(c, b, data, 8, &n) == CPM_OK && n == 2 &&
        !memcmp(data, "ef", 2));
  CHECK(cpm_fd_read(c, b, data, 8, &n) == CPM_OK && n == 0);
  position.lo = 2;
  CHECK(cpm_fd_seek(c, b, position, 1, CPM_FD_SEEK_END, &position) == CPM_OK &&
        position.lo == 4);
  CHECK(cpm_fd_seek(c, b, huge, 0, CPM_FD_SEEK_SET, &position) == CPM_OK &&
        position.hi == 1 && position.lo == 17);
  {
    int r = cpm_fd_write(c, b, "Z", 1, &n);
    if (r)
      fprintf(stderr, "descriptor sparse write: %d %s\n", r,
              cpm_error_string(r));
    CHECK(r == CPM_OK && n == 1);
  }
  CHECK(cpm_fd_stat(c, b, &info) == CPM_OK && info.status.size.hi == 1 &&
        info.status.size.lo == 18);
  CHECK(cpm_fd_stat(c, separate, &info) == CPM_OK && info.status.size.hi == 1 &&
        info.status.size.lo == 18);
  CHECK(cpm_fd_seek(c, separate, huge, 0, CPM_FD_SEEK_SET, &position) ==
        CPM_OK);
  CHECK(cpm_fd_read(c, separate, data, 1, &n) == CPM_OK && n == 1 &&
        data[0] == 'Z');
  CHECK(cpm_fd_open(c, "A:/fd-test", CPM_FD_WRITE, 0, &writer) == CPM_OK);
  position.lo = 12;
  position.hi = 0;
  CHECK(cpm_fd_truncate(c, writer, position) == CPM_OK);
  CHECK(cpm_fd_stat(c, b, &info) == CPM_OK && !info.status.size.hi &&
        info.status.size.lo == 12);
  CHECK(cpm_fd_close(c, writer) == CPM_OK);
  CHECK(cpm_fd_truncate(c, b, zero) == CPM_OK);
  CHECK(cpm_fd_stat(c, separate, &info) == CPM_OK && !info.status.size.hi &&
        !info.status.size.lo);
  CHECK(cpm_fd_read(c, separate, data, 1, &n) == CPM_OK && n == 0);
  CHECK(cpm_fd_seek(c, b, zero, 0, CPM_FD_SEEK_CURRENT, &position) == CPM_OK &&
        position.hi == 1 && position.lo == 18);
  CHECK(cpm_fd_seek(c, b, zero, 0, CPM_FD_SEEK_SET, &position) == CPM_OK);
  position.lo = 1;
  CHECK(cpm_fd_seek(c, b, position, 1, CPM_FD_SEEK_CURRENT, &position) ==
        CPM_INVALID);
  CHECK(cpm_fd_seek(c, b, (cpm_offset){0x80000000UL, 0}, 0, CPM_FD_SEEK_SET,
                    &position) == CPM_RANGE);
  CHECK(cpm_fd_write(c, separate, "x", 1, &n) == CPM_BAD_DESCRIPTOR && n == 0);
  CHECK(cpm_fd_dup2(c, -1, b) == CPM_BAD_DESCRIPTOR);
  CHECK(cpm_fd_stat(c, b, &info) == CPM_OK);
  flags = CPM_FD_CLOEXEC;
  CHECK(cpm_fd_flags(c, b, &flags, 1) == CPM_OK);
  CHECK(cpm_fd_close_exec(c) == CPM_OK);
  CHECK(cpm_fd_close(c, b) == CPM_BAD_DESCRIPTOR);
  CHECK(cpm_fd_close(c, separate) == CPM_OK);
  CHECK(cpm_fd_open(c, "A:/fd-test", CPM_FD_READ | CPM_FD_CREATE, 0666, &a) ==
        CPM_OK);
  CHECK(cpm_fd_open(c, "A:/fd-test",
                    CPM_FD_WRITE | CPM_FD_CREATE | CPM_FD_EXCLUSIVE, 0666,
                    &b) == CPM_EXISTS);
  CHECK(cpm_fd_close(c, a) == CPM_OK);
  CHECK(cpm_remove(c, "A:/fd-test") == CPM_OK);
  CHECK(cpm_fd_open(c, "A:/fd-test", CPM_FD_READ | CPM_FD_CREATE, 0600, &a) ==
        CPM_OK);
  CHECK(cpm_fd_read(c, a, data, 1, &n) == CPM_OK && n == 0);
  CHECK(cpm_fd_write(c, a, "x", 1, &n) == CPM_BAD_DESCRIPTOR);
  CHECK(cpm_fd_close(c, a) == CPM_OK);
  CHECK(cpm_remove(c, "A:/fd-test") == CPM_OK);
  CHECK(cpm_fd_stat(c, 1, &info) == CPM_OK && info.type == CPM_FD_CHARACTER);
  CHECK(cpm_fd_flush(c, 1) == CPM_INVALID);
  CHECK(cpm_fd_seek(c, 1, zero, 0, CPM_FD_SEEK_SET, &position) ==
        CPM_NOT_SEEKABLE);
  CHECK(cpm_fd_dup(c, 1, INT_MAX, 0, &a) == CPM_OK && a == INT_MAX);
  CHECK(cpm_fd_dup(c, 1, INT_MAX, 0, &b) == CPM_RANGE);
  CHECK(cpm_fd_close(c, a) == CPM_OK);
  CHECK(cpm_fd_close(c, 0) == CPM_OK);
  CHECK(cpm_fd_open(c, "A:/fd-test", CPM_FD_READ | CPM_FD_WRITE | CPM_FD_CREATE,
                    0600, &a) == CPM_OK &&
        a == 0);
  CHECK(cpm_fd_dup2(c, a, 1) == CPM_OK);
  CHECK(cpm_fd_write(c, 1, "redirected", 10, &n) == CPM_OK && n == 10);
  CHECK(cpm_fd_seek(c, a, zero, 0, CPM_FD_SEEK_SET, &position) == CPM_OK);
  CHECK(cpm_fd_read(c, a, data, 8, &n) == CPM_OK && n == 8 &&
        !memcmp(data, "redirect", 8));
  cpm_fd_destroy(c); /* closes all aliases, including the last backend handle */
  CHECK(cpm_remove(c, "A:/fd-test") == CPM_OK);
}
