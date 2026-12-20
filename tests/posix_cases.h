/* SPDX-License-Identifier: GPL-3.0-only */
#include "check.h"
#include "cpm3x_namespace.h"
#include "cpm3x_posix.h"
#include <string.h>
static void posix_put(cpm_context *c, const char *path, const char *text) {
  int fd;
  size_t done;
  CHECK(cpm_posix_open(c, path,
                       CPM_FD_READ | CPM_FD_WRITE | CPM_FD_CREATE |
                           CPM_FD_EXCLUSIVE,
                       0600, &fd) == CPM_OK);
  CHECK(cpm_fd_write(c, fd, text, strlen(text), &done) == CPM_OK &&
        done == strlen(text));
  CHECK(cpm_fd_close(c, fd) == CPM_OK);
}
static void posix_expect(cpm_context *c, const char *path, const char *text) {
  int fd;
  char data[80] = {0};
  size_t done;
  int r = cpm_posix_open(c, path, CPM_FD_READ, 0, &fd);
  if (r)
    fprintf(stderr, "POSIX open %s: %s (%d)\n", path, cpm_error_string(r), r);
  CHECK(r == CPM_OK);
  CHECK(cpm_fd_read(c, fd, data, sizeof(data), &done) == CPM_OK);
  CHECK(done == strlen(text) && !memcmp(data, text, done));
  CHECK(cpm_fd_close(c, fd) == CPM_OK);
}
#include "identity_cases.h"
static void unlink_cases(cpm_context *c) {
  int a, b, alias, replacement;
  size_t n;
  cpm_offset zero = {0, 0}, at;
  cpm_fd_info before, old, newer;
  cpm_file_status st;
  char text[16] = {0};
  CHECK(cpm_posix_open(c, "/tmp/unlink-open", CPM_FD_READ | CPM_FD_WRITE | CPM_FD_CREATE,
                       0600, &a) == CPM_OK);
  CHECK(cpm_fd_write(c, a, "first", 5, &n) == CPM_OK && n == 5);
  CHECK(cpm_posix_open(c, "/tmp/unlink-open", CPM_FD_READ | CPM_FD_WRITE, 0, &b) == CPM_OK);
  CHECK(cpm_fd_dup(c, a, 0, 0, &alias) == CPM_OK);
  CHECK(cpm_fd_stat(c, a, &before) == CPM_OK);
  CHECK(cpm_posix_unlink(c, "/tmp/unlink-open") == CPM_OK);
  CHECK(cpm_posix_stat(c, "/tmp/unlink-open", 0, &st) == CPM_NOT_FOUND);
  CHECK(cpm_fd_stat(c, b, &old) == CPM_OK && !old.status.links);
  CHECK(cpm_posix_open(c, "/tmp/unlink-open", CPM_FD_READ | CPM_FD_WRITE | CPM_FD_CREATE,
                       0600, &replacement) == CPM_OK);
  CHECK(cpm_fd_stat(c, replacement, &newer) == CPM_OK &&
        cpm_offset_compare(before.status.inode, newer.status.inode));
  CHECK(cpm_fd_write(c, replacement, "replacement", 11, &n) == CPM_OK && n == 11);
  CHECK(cpm_fd_write(c, alias, "!", 1, &n) == CPM_OK && n == 1);
  CHECK(cpm_fd_close(c, a) == CPM_OK && cpm_fd_close(c, alias) == CPM_OK);
  CHECK(cpm_fd_read(c, b, text, sizeof(text), &n) == CPM_OK && n == 6 && !memcmp(text, "first!", 6));
  CHECK(cpm_fd_close(c, b) == CPM_OK);
  CHECK(cpm_fd_seek(c, replacement, zero, 0, CPM_FD_SEEK_SET, &at) == CPM_OK);
  CHECK(cpm_fd_read(c, replacement, text, sizeof(text), &n) == CPM_OK && n == 11 && !memcmp(text, "replacement", 11));
  CHECK(cpm_fd_close(c, replacement) == CPM_OK);
  CHECK(cpm_posix_chmod(c, "/tmp/unlink-open", 0444) == CPM_OK);
  CHECK(cpm_posix_unlink(c, "/tmp/unlink-open") == CPM_OK);
  CHECK(cpm_posix_open(c, "/tmp/unlink-target", CPM_FD_WRITE | CPM_FD_CREATE, 0600, &a) == CPM_OK);
  CHECK(cpm_fd_close(c, a) == CPM_OK);
  CHECK(cpm_posix_symlink(c, "/tmp/unlink-target", "/tmp/unlink-link") == CPM_OK);
  CHECK(cpm_posix_unlink(c, "/tmp/unlink-link") == CPM_OK);
  CHECK(cpm_posix_stat(c, "/tmp/unlink-target", 0, &st) == CPM_OK);
  CHECK(cpm_posix_unlink(c, "/tmp/unlink-target/") == CPM_NOT_DIRECTORY);
  CHECK(cpm_posix_symlink(c, "unlink-loop", "/tmp/unlink-loop") == CPM_OK);
  CHECK(cpm_posix_unlink(c, "/tmp/unlink-loop") == CPM_OK);
  CHECK(cpm_posix_symlink(c, "/tmp", "/tmp/unlink-dir-link") == CPM_OK);
  CHECK(cpm_posix_unlink(c, "/tmp/unlink-dir-link/") == CPM_IS_DIRECTORY);
  CHECK(cpm_posix_unlink(c, "/tmp") == CPM_IS_DIRECTORY);
  CHECK(cpm_posix_unlink(c, "/tmp/unlink-dir-link") == CPM_OK);
  CHECK(cpm_drive_protect(c, "A", 1) == CPM_OK);
  CHECK(cpm_posix_unlink(c, "/tmp/unlink-target") == CPM_READ_ONLY);
  CHECK(cpm_drive_protect(c, "A", 0) == CPM_OK);
  CHECK(cpm_posix_unlink(c, "/tmp/unlink-target") == CPM_OK);
}
static void rename_cases(cpm_context *c) {
  cpm_file_status before, after, st;
  cpm_fd_info old;
  cpm_posix_directory *stream;
  int fd, source;
  char text[16], *link = NULL;
  size_t n;
  posix_put(c, "/tmp/rename-from", "new inode");
  posix_put(c, "/tmp/rename-to", "old inode");
  CHECK(cpm_posix_open(c, "/tmp/rename-to", CPM_FD_READ, 0, &fd) == CPM_OK);
  CHECK(cpm_posix_open(c, "/tmp/rename-from", CPM_FD_READ, 0, &source) == CPM_OK);
  CHECK(cpm_posix_stat(c, "/tmp/rename-from", 0, &before) == CPM_OK);
  CHECK(cpm_posix_rename(c, "/tmp/rename-from", "/tmp/rename-to") == CPM_OK);
  CHECK(cpm_posix_stat(c, "/tmp/rename-from", 0, &st) == CPM_NOT_FOUND);
  CHECK(cpm_posix_stat(c, "/tmp/rename-to", 0, &after) == CPM_OK &&
        !cpm_offset_compare(before.inode, after.inode));
  CHECK(cpm_fd_stat(c, fd, &old) == CPM_OK && old.status.links == 0);
  CHECK(cpm_fd_read(c, fd, text, sizeof(text), &n) == CPM_OK && n == 9 && !memcmp(text, "old inode", 9));
  CHECK(cpm_fd_close(c, fd) == CPM_OK);
  CHECK(cpm_fd_read(c, source, text, sizeof(text), &n) == CPM_OK && n == 9 && !memcmp(text, "new inode", 9));
  CHECK(cpm_fd_close(c, source) == CPM_OK);
  CHECK(cpm_posix_link(c, "/tmp/rename-to", "/tmp/rename-same") == CPM_OK);
  CHECK(cpm_posix_rename(c, "/tmp/rename-to", "/tmp/rename-same") == CPM_OK);
  CHECK(cpm_posix_stat(c, "/tmp/rename-to", 0, &st) == CPM_OK && st.links == 2);
  CHECK(cpm_posix_unlink(c, "/tmp/rename-same") == CPM_OK);
  CHECK(cpm_posix_chmod(c, "/tmp/rename-to", 0444) == CPM_OK);
  CHECK(cpm_posix_rename(c, "/tmp/rename-to", "/tmp/rename-moved") == CPM_OK);
  CHECK(cpm_posix_rename(c, "/tmp/rename-moved", "/tmp/rename-moved") == CPM_OK);
  CHECK(cpm_posix_unlink(c, "/tmp/rename-moved") == CPM_OK);
  CHECK(cpm_posix_symlink(c, "absent-one", "/tmp/rename-link-from") == CPM_OK);
  CHECK(cpm_posix_symlink(c, "absent-two", "/tmp/rename-link-to") == CPM_OK);
  CHECK(cpm_posix_rename(c, "/tmp/rename-link-from", "/tmp/rename-link-to") == CPM_OK);
  CHECK(cpm_posix_readlink(c, "/tmp/rename-link-to", &link) == CPM_OK && !strcmp(link, "absent-one"));
  cpm_free(c, link);
  CHECK(cpm_posix_unlink(c, "/tmp/rename-link-to") == CPM_OK);
  CHECK(cpm_posix_mkdir(c, "/tmp/rename-src-dir", 0700) == CPM_OK);
  CHECK(cpm_posix_mkdir(c, "/tmp/rename-dst-dir", 0700) == CPM_OK);
  CHECK(cpm_posix_directory_open(c, "/tmp/rename-dst-dir", &stream) == CPM_OK);
  posix_put(c, "/tmp/rename-src-dir/child", "moved child");
  CHECK(cpm_posix_rename(c, "/tmp/rename-src-dir", "/tmp/rename-dst-dir") == CPM_OK);
  CHECK(cpm_posix_directory_stat(stream, &st) == CPM_OK && st.links == 0);
  CHECK(cpm_posix_directory_rewind(stream) == CPM_OK);
  CHECK(cpm_posix_directory_close(stream) == CPM_OK);
  posix_expect(c, "/tmp/rename-dst-dir/child", "moved child");
  CHECK(cpm_posix_mkdir(c, "/tmp/rename-nonempty", 0700) == CPM_OK);
  posix_put(c, "/tmp/rename-nonempty/child", "keep");
  CHECK(cpm_posix_rename(c, "/tmp/rename-dst-dir", "/tmp/rename-nonempty") == CPM_NOT_EMPTY);
  CHECK(cpm_posix_rename(c, "/tmp/rename-dst-dir/child", "/tmp/rename-nonempty") == CPM_IS_DIRECTORY);
  CHECK(cpm_posix_rename(c, "/tmp/rename-dst-dir", "/tmp/rename-dst-dir/child") == CPM_NOT_DIRECTORY);
  CHECK(cpm_posix_mkdir(c, "/tmp/rename-dst-dir/sub", 0700) == CPM_OK);
  CHECK(cpm_posix_rename(c, "/tmp/rename-dst-dir", "/tmp/rename-dst-dir/sub") == CPM_INVALID);
  CHECK(cpm_posix_stat(c, "/tmp/rename-dst-dir/sub", 0, &st) == CPM_OK);
  CHECK(cpm_posix_symlink(c, "/tmp/rename-dst-dir", "/tmp/rename-dir-link") == CPM_OK);
  CHECK(cpm_posix_rename(c, "/tmp/rename-dir-link/", "/tmp/rename-dir-other") == CPM_NOT_DIRECTORY);
  CHECK(cpm_posix_unlink(c, "/tmp/rename-dir-link") == CPM_OK);
  CHECK(cpm_posix_unlink(c, "/tmp/rename-dst-dir/child") == CPM_OK);
  CHECK(cpm_posix_rmdir(c, "/tmp/rename-dst-dir/sub") == CPM_OK);
  CHECK(cpm_posix_rmdir(c, "/tmp/rename-dst-dir") == CPM_OK);
  CHECK(cpm_posix_unlink(c, "/tmp/rename-nonempty/child") == CPM_OK);
  CHECK(cpm_posix_rmdir(c, "/tmp/rename-nonempty") == CPM_OK);
}
static void posix_cases(cpm_context *c) {
  cpm_file_status a, b;
  cpm_fd_info info;
  cpm_posix_directory *dir;
  int fd, alias, saw = 0;
  char *cwd = NULL, *target = NULL;
  const char *name;
  size_t cookie, n;
  CHECK(cpm_system_layout(c) == CPM_OK);
  CHECK(cpm_posix_initialize(c) == CPM_OK);
  CHECK(cpm_posix_stat(c, "/", 1, &a) == CPM_OK &&
        (a.mode & 0170000) == 0040000);
  CHECK(cpm_posix_stat(c, "/usr", 1, &a) == CPM_OK &&
        (a.mode & 0170000) == 0040000);
  posix_put(c, "/etc/posix-proof", "same inode");
  posix_expect(c, "/volumes/A/System/Config/posix-proof", "same inode");
  CHECK(cpm_posix_stat(c, "/etc/posix-proof", 1, &a) == CPM_OK);
  CHECK(cpm_posix_stat(c, "/volumes/A/System/Config/posix-proof", 1, &b) ==
        CPM_OK);
  CHECK(!cpm_offset_compare(a.inode, b.inode) &&
        !cpm_offset_compare(a.device, b.device));
  CHECK(cpm_posix_stat(c, "/bin", 1, &a) == CPM_OK &&
        cpm_posix_stat(c, "/usr/bin", 1, &b) == CPM_OK);
  CHECK(!cpm_offset_compare(a.inode, b.inode) &&
        !cpm_offset_compare(a.device, b.device));
  CHECK(cpm_posix_mkdir(c, "/etc/test-dir/", 0777) == CPM_OK);
  CHECK(cpm_posix_mkdir(c, "/etc/test-dir", 0777) == CPM_EXISTS);
  CHECK(cpm_posix_chdir(c, "/etc/test-dir") == CPM_OK);
  CHECK(cpm_rename(c, "A:/System/Config/test-dir",
                   "A:/System/Config/renamed-dir") == CPM_BUSY);
  posix_put(c, "A:literal", "colon");
  posix_put(c, "back\\slash", "backslash");
  CHECK(cpm_select_user(c, "7") == CPM_OK);
  posix_expect(c, "A:literal", "colon");
  posix_expect(c, "back\\slash", "backslash");
  CHECK(cpm_select_user(c, "0") == CPM_OK);
  CHECK(cpm_posix_getcwd(c, &cwd) == CPM_OK && !strcmp(cwd, "/etc/test-dir"));
  cpm_free(c, cwd);
  CHECK(cpm_posix_symlink(c, "/etc/test-dir", "/tmp/jump") == CPM_OK);
  CHECK(cpm_posix_symlink(c, "../test-dir/A:literal",
                          "/etc/test-dir/relative") == CPM_OK);
  posix_expect(c, "/etc/test-dir/relative", "colon");
  posix_expect(c, "/tmp/jump/../posix-proof", "same inode");
  CHECK(cpm_posix_chdir(c, "/tmp/jump") == CPM_OK);
  CHECK(cpm_posix_getcwd(c, &cwd) == CPM_OK && !strcmp(cwd, "/etc/test-dir"));
  cpm_free(c, cwd);
  CHECK(cpm_posix_readlink(c, "/tmp/jump", &target) == CPM_OK &&
        !strcmp(target, "/etc/test-dir"));
  cpm_free(c, target);
  CHECK(cpm_posix_stat(c, "/tmp/jump", 0, &a) == CPM_OK &&
        (a.mode & 0170000) == 0120000);
  CHECK(cpm_posix_stat(c, "/tmp/jump/", 0, &a) == CPM_OK &&
        (a.mode & 0170000) == 0040000);
  CHECK(cpm_posix_stat(c, "/etc/posix-proof/../posix-proof", 1, &a) ==
        CPM_NOT_DIRECTORY);
  CHECK(cpm_posix_open(c, "/tmp/jump", CPM_FD_READ | CPM_FD_NOFOLLOW, 0, &fd) ==
        CPM_LOOP);
  CHECK(cpm_posix_open(c, "/tmp/jump",
                       CPM_FD_READ | CPM_FD_EXCLUSIVE | CPM_FD_CREATE, 0600,
                       &fd) == CPM_EXISTS);
  CHECK(cpm_posix_open(c, "/etc/posix-proof", CPM_FD_READ | CPM_FD_DIRECTORY, 0,
                       &fd) == CPM_NOT_DIRECTORY);
  CHECK(cpm_posix_symlink(c, "loop2", "/tmp/loop1") == CPM_OK);
  CHECK(cpm_posix_symlink(c, "loop1", "/tmp/loop2") == CPM_OK);
  CHECK(cpm_posix_stat(c, "/tmp/loop1", 1, &a) == CPM_LOOP);
  CHECK(cpm_posix_stat(c, "/tmp/loop1", 0, &a) == CPM_OK);
  CHECK(cpm_posix_symlink(c, "/", "/tmp/root-link") == CPM_OK);
  CHECK(cpm_posix_stat(c, "/tmp/root-link", 1, &a) == CPM_OK &&
        (a.mode & 0170000) == 0040000);
  CHECK(cpm_posix_chdir(c, "/tmp/root-link") == CPM_OK);
  CHECK(cpm_posix_getcwd(c, &cwd) == CPM_OK && !strcmp(cwd, "/"));
  cpm_free(c, cwd);
  CHECK(cpm_posix_mkdir(c, "/usr/unknown", 0700) == CPM_READ_ONLY);
  CHECK(cpm_posix_chdir(c, "/../../usr") == CPM_OK);
  CHECK(cpm_posix_getcwd(c, &cwd) == CPM_OK && !strcmp(cwd, "/usr"));
  cpm_free(c, cwd);
  CHECK(cpm_posix_directory_open(c, "/", &dir) == CPM_OK);
  while (cpm_posix_directory_next(dir, &name) == CPM_OK) {
    CHECK(strcmp(name, "System") && strcmp(name, "Temp"));
    if (!strcmp(name, "etc") || !strcmp(name, "usr") ||
        !strcmp(name, "volumes"))
      ++saw;
  }
  CHECK(saw == 3);
  CHECK(cpm_posix_directory_seek(dir, 0) == CPM_OK);
  CHECK(cpm_posix_directory_next(dir, &name) == CPM_OK && !strcmp(name, "."));
  CHECK(cpm_posix_directory_close(dir) == CPM_OK);
  CHECK(cpm_posix_open(c, "/etc/test-dir", CPM_FD_READ | CPM_FD_DIRECTORY, 0,
                       &fd) == CPM_OK);
  CHECK(cpm_fd_get_directory(c, fd, &dir) == CPM_OK);
  CHECK(cpm_fd_dup(c, fd, 0, 0, &alias) == CPM_OK);
  CHECK(cpm_posix_directory_next(dir, &name) == CPM_OK && !strcmp(name, "."));
  cookie = cpm_posix_directory_tell(dir);
  CHECK(cpm_fd_get_directory(c, alias, &dir) == CPM_OK);
  CHECK(cpm_posix_directory_tell(dir) == cookie);
  CHECK(cpm_fd_read(c, fd, &saw, sizeof(saw), &n) == CPM_IS_DIRECTORY);
  posix_put(c, "/etc/test-dir/after-open", "snapshot refresh");
  CHECK(cpm_posix_directory_rewind(dir) == CPM_OK);
  saw = 0;
  while (cpm_posix_directory_next(dir, &name) == CPM_OK)
    if (!strcmp(name, "after-open"))
      ++saw;
  CHECK(saw == 1);
  CHECK(cpm_fd_close(c, fd) == CPM_OK);
  CHECK(cpm_fd_stat(c, alias, &info) == CPM_OK);
  CHECK(cpm_fd_close(c, alias) == CPM_OK);
  CHECK(cpm_posix_chmod(c, "/etc/posix-proof", 0640) == CPM_OK);
  CHECK(cpm_posix_stat(c, "/etc/posix-proof", 1, &a) == CPM_OK &&
        (a.mode & 0777) == 0640);
  CHECK(cpm_posix_chdir(c, "/") == CPM_OK);
  CHECK(cpm_posix_mkdir(c, "/tmp/empty-rmdir", 0700) == CPM_OK);
  CHECK(cpm_remove(c, "A:/Temp/empty-rmdir") == CPM_OK);
  CHECK(cpm_posix_mkdir(c, "/tmp/pinned-rmdir", 0700) == CPM_OK);
  CHECK(cpm_posix_open(c, "/tmp/pinned-rmdir", CPM_FD_READ | CPM_FD_DIRECTORY,
                       0, &fd) == CPM_OK);
  CHECK(cpm_posix_rmdir(c, "/tmp/pinned-rmdir") == CPM_BUSY);
  CHECK(cpm_fd_close(c, fd) == CPM_OK);
  CHECK(cpm_posix_rmdir(c, "/tmp/pinned-rmdir") == CPM_OK);
  CHECK(cpm_posix_mkdir(c, "/tmp/symlink-rmdir-target", 0700) == CPM_OK);
  CHECK(cpm_posix_symlink(c, "/tmp/symlink-rmdir-target",
                          "/tmp/symlink-rmdir") == CPM_OK);
  CHECK(cpm_posix_rmdir(c, "/tmp/symlink-rmdir/") == CPM_NOT_DIRECTORY);
  CHECK(cpm_posix_rmdir(c, "/tmp/symlink-rmdir-target/.") == CPM_INVALID);
  CHECK(cpm_posix_stat(c, "/tmp/symlink-rmdir-target", 1, &a) == CPM_OK);
  CHECK(cpm_posix_rmdir(c, "/tmp/symlink-rmdir-target") == CPM_OK);
  CHECK(cpm_remove(c, "A:/System/Config/test-dir") == CPM_NOT_EMPTY);
  posix_expect(c, "/etc/test-dir/A:literal", "colon");
  CHECK(cpm_remove(c, "A:/Temp/loop1") == CPM_OK);
  CHECK(cpm_remove(c, "A:/Temp/loop2") == CPM_OK);
  {
    char path[1800] = "/tmp/LongPath", component[72], via_link[1800];
    size_t used = strlen(path), middle = 0;
    CHECK(cpm_posix_mkdir(c, path, 0700) == CPM_OK);
    memset(component, 'x', sizeof(component) - 1);
    component[sizeof(component) - 1] = 0;
    for (unsigned depth = 0; depth < 16; ++depth) {
      component[0] = (char)('a' + depth);
      CHECK(used + sizeof(component) + 1 < sizeof(path));
      path[used++] = '/';
      memcpy(path + used, component, sizeof(component));
      used += strlen(component);
      CHECK(cpm_posix_mkdir(c, path, 0700) == CPM_OK);
      if (depth == 7)
        middle = used;
    }
    CHECK(used > 1024);
    CHECK(cpm_posix_chdir(c, path) == CPM_OK);
    CHECK(cpm_posix_getcwd(c, &cwd) == CPM_OK && !strcmp(path, cwd));
    cpm_free(c, cwd);
    posix_put(c, "leaf", "long path");
    path[middle] = 0;
    CHECK(cpm_posix_symlink(c, path, "/etc/long-link") == CPM_OK);
    CHECK(cpm_posix_readlink(c, "/etc/long-link", &target) == CPM_OK &&
          !strcmp(target, path));
    cpm_free(c, target);
    path[middle] = '/';
    CHECK(snprintf(via_link, sizeof(via_link), "/etc/long-link%s",
                   path + middle) > 0);
    CHECK(cpm_posix_chdir(c, via_link) == CPM_OK);
    CHECK(cpm_posix_getcwd(c, &cwd) == CPM_OK && !strcmp(cwd, path));
    cpm_free(c, cwd);
    posix_expect(c, "leaf", "long path");
    CHECK(cpm_posix_chdir(c, "/") == CPM_OK);
  }
  identity_cases(c);
  rename_cases(c);
  unlink_cases(c);
  cpm_posix_destroy(c);
}
