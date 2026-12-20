/* SPDX-License-Identifier: GPL-3.0-only */
#include "cpm3x_identity.h"
static void identity_cases(cpm_context *c) {
  cpm_context saved, copy;
  cpm_file_status st;
  cpm_fd_info fd_st;
  cpm_u32 root_mode;
  cpm_u32 owner = c->identity.euid ? c->identity.euid : 1000, group, outsider;
  int fd, denied;
  size_t done;
  char text[8];
  outsider = owner == 12345 ? 12346 : 12345;
  CHECK(cpm_init(&saved, &c->platform) == CPM_OK);
  CHECK(cpm_init(&copy, &c->platform) == CPM_OK);
  CHECK(cpm_identity_clone(&saved, c) == CPM_OK);
  CHECK(c->platform.permissions(cpm_filesystem(&c->platform), "A:/", &root_mode, 0) == CPM_OK);
  { cpm_u32 searchable = root_mode | 0011;
    CHECK(c->platform.permissions(cpm_filesystem(&c->platform), "A:/", &searchable, 1) == CPM_OK); }
  CHECK(cpm_posix_mkdir(c, "/tmp/identity-private", 0700) == CPM_OK);
  CHECK(cpm_posix_mkdir(c, "/tmp/identity-sticky", 01777) == CPM_OK);
  CHECK(cpm_posix_chmod(c, "/tmp/identity-sticky", 01777) == CPM_OK);
  posix_put(c, "/tmp/identity-private/file", "private");
  posix_put(c, "/tmp/identity-group", "group");
  CHECK(cpm_posix_mkdir(c, "/tmp/identity-xonly", 0711) == CPM_OK);
  CHECK(cpm_posix_mkdir(c, "/tmp/identity-ronly", 0744) == CPM_OK);
  posix_put(c, "/tmp/identity-ronly/leaf", "visible name");
  posix_put(c, "/tmp/identity-sticky/owned", "protected");
  CHECK(cpm_posix_stat(c, "/tmp/identity-group", 0, &st) == CPM_OK); group = st.gid;
  CHECK(cpm_posix_chmod(c, "/tmp/identity-group", 0660) == CPM_OK);
  CHECK(cpm_posix_chown(c, "/tmp/identity-private/file", owner, group, 1) == CPM_OK);
  CHECK(cpm_posix_chown(c, "/tmp/identity-private", owner, group, 1) == CPM_OK);
  CHECK(cpm_posix_chown(c, "/tmp/identity-group", owner, group, 1) == CPM_OK);
  CHECK(cpm_posix_chown(c, "/tmp/identity-sticky/owned", owner, group, 1) == CPM_OK);
  CHECK(cpm_posix_open(c, "/tmp/identity-private/file", CPM_FD_READ, 0, &fd) == CPM_OK);
  /* Trusted kernel fixture setup; user syscalls cannot assign this field. */
  c->identity.euid = 0;
  CHECK(cpm_identity_setgroups(c, &group, 1) == CPM_OK);
  CHECK(cpm_identity_setresgid(c, group + 1, group + 1, group + 1) == CPM_OK);
  CHECK(cpm_identity_setresuid(c, 0, owner, 0) == CPM_OK);
  CHECK(cpm_identity_setresuid(c, CPM_ID_KEEP, 0, CPM_ID_KEEP) == CPM_OK);
  if (!saved.identity.euid) {
    CHECK(cpm_posix_chown(c, "/tmp/identity-sticky", CPM_ID_KEEP, group + 20, 1) == CPM_OK);
    CHECK(cpm_posix_chmod(c, "/tmp/identity-sticky", 03777) == CPM_OK);
  }
  CHECK(cpm_identity_setuid(c, outsider) == CPM_OK);
  CHECK(c->identity.uid == outsider && c->identity.euid == outsider && c->identity.suid == outsider);
  CHECK(cpm_identity_setuid(c, 0) == CPM_PERMISSION && c->identity.euid == outsider);
  CHECK(cpm_identity_setresuid(c, owner, CPM_ID_KEEP, CPM_ID_KEEP) == CPM_PERMISSION && c->identity.uid == outsider);
  CHECK(cpm_identity_setgroups(c, NULL, 0) == CPM_PERMISSION && c->identity.group_count == 1);
  CHECK(cpm_posix_open(c, "/tmp/identity-private/file", CPM_FD_READ, 0, &denied) == CPM_ACCESS);
  CHECK(cpm_posix_stat(c, "/tmp/identity-private/../identity-group", 0, &st) == CPM_ACCESS);
  CHECK(cpm_posix_chdir(c, "/tmp/identity-private") == CPM_ACCESS);
  CHECK(c->platform.make_directory(cpm_filesystem(&c->platform), "A:/Temp/identity-private") == CPM_OK);
  CHECK(cpm_posix_stat(c, "/tmp/identity-private", 0, &st) == CPM_OK && st.uid == owner);
  {
    cpm_posix_directory *stream; const char *name; int found = 0;
    CHECK(cpm_posix_chdir(c, "/tmp/identity-xonly") == CPM_OK);
    CHECK(cpm_posix_directory_open(c, "/tmp/identity-xonly", &stream) == CPM_ACCESS);
    CHECK(cpm_posix_chdir(c, "/") == CPM_OK);
    CHECK(cpm_posix_chdir(c, "/tmp/identity-ronly") == CPM_ACCESS);
    CHECK(cpm_posix_directory_open(c, "/tmp/identity-ronly", &stream) == CPM_OK);
    while (cpm_posix_directory_next(stream, &name) == CPM_OK) if (!strcmp(name, "leaf")) found = 1;
    CHECK(found && cpm_posix_directory_close(stream) == CPM_OK);
  }
  CHECK(cpm_posix_open(c, "/tmp/identity-group", CPM_FD_READ, 0, &denied) == CPM_OK);
  CHECK(cpm_fd_close(c, denied) == CPM_OK);
  c->identity.group_count = 0;
  CHECK(cpm_posix_open(c, "/tmp/identity-group", CPM_FD_READ, 0, &denied) == CPM_ACCESS);
  c->identity.group_count = 1;
  CHECK(cpm_posix_chmod(c, "/tmp/identity-group", 0777) == CPM_PERMISSION);
  CHECK(cpm_posix_chown(c, "/tmp/identity-group", outsider, group, 1) == CPM_PERMISSION);
  CHECK(cpm_posix_unlink(c, "/tmp/identity-sticky/owned") == CPM_PERMISSION);
  CHECK(cpm_posix_rename(c, "/tmp/identity-sticky/owned", "/tmp/identity-sticky/other") == CPM_PERMISSION);
  CHECK(cpm_fd_read(c, fd, text, sizeof(text), &done) == CPM_OK && done == 7 && !memcmp(text, "private", 7));
  CHECK(cpm_fd_close(c, fd) == CPM_OK);
  CHECK(cpm_identity_clone(&copy, c) == CPM_OK && copy.identity.groups != c->identity.groups);
  copy.identity.groups[0] = group + 1;
  CHECK(c->identity.groups[0] == group);
  if (!saved.identity.euid) {
    CHECK(cpm_posix_open(c, "/tmp/identity-sticky/created", CPM_FD_WRITE | CPM_FD_CREATE, 0600, &denied) == CPM_OK);
    CHECK(cpm_fd_stat(c, denied, &fd_st) == CPM_OK && fd_st.status.uid == outsider && fd_st.status.gid == group + 20);
    CHECK(cpm_fd_close(c, denied) == CPM_OK);
    CHECK(cpm_posix_unlink(c, "/tmp/identity-sticky/created") == CPM_OK);
    CHECK(cpm_posix_mkdir(c, "/tmp/identity-sticky/subdir", 0700) == CPM_OK);
    CHECK(cpm_posix_stat(c, "/tmp/identity-sticky/subdir", 0, &st) == CPM_OK && st.gid == group + 20 &&
          st.uid == outsider && (st.mode & 02000));
    CHECK(cpm_posix_rmdir(c, "/tmp/identity-sticky/subdir") == CPM_OK);
  }
  CHECK(cpm_identity_clone(c, &saved) == CPM_OK);
  {
    cpm_file_status executable = {0};
    executable.mode = 0100600;
    cpm_u32 current = c->identity.euid;
    c->identity.euid = 0;
    CHECK(cpm_identity_access(c, &executable, 1) == CPM_ACCESS);
    executable.mode |= 0001;
    CHECK(cpm_identity_access(c, &executable, 1) == CPM_OK);
    c->identity.euid = current;
  }
  CHECK(cpm_posix_unlink(c, "/tmp/identity-private/file") == CPM_OK);
  CHECK(cpm_posix_rmdir(c, "/tmp/identity-private") == CPM_OK);
  CHECK(cpm_posix_unlink(c, "/tmp/identity-group") == CPM_OK);
  CHECK(cpm_posix_unlink(c, "/tmp/identity-ronly/leaf") == CPM_OK);
  CHECK(cpm_posix_rmdir(c, "/tmp/identity-ronly") == CPM_OK);
  CHECK(cpm_posix_rmdir(c, "/tmp/identity-xonly") == CPM_OK);
  CHECK(cpm_posix_unlink(c, "/tmp/identity-sticky/owned") == CPM_OK);
  CHECK(cpm_posix_rmdir(c, "/tmp/identity-sticky") == CPM_OK);
  CHECK(c->platform.permissions(cpm_filesystem(&c->platform), "A:/", &root_mode, 1) == CPM_OK);
  cpm_destroy(&copy); cpm_destroy(&saved);
}
