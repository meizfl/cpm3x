/* SPDX-License-Identifier: GPL-3.0-only */
#include "cpm3x_selfhost.h"
#include "cpm3x_vfs.h"
int cpm_selfhost_run(const cpm_platform *board,
                     const cpm_block_device *storage) {
  cpm_platform platform;
  cpm_context c;
  cpm_ext4 *filesystem;
  int s, closed, initialized = 0;
  void *profile = NULL;
  if (!board || !storage || !board->allocate || !board->resize ||
      !board->release || !board->console_read || !board->console_write)
    return CPM_INVALID;
  platform = *board;
  s = cpm_ext4_mount(&platform, storage, 0, &filesystem);
  if (s)
    return s;
  s = cpm_init(&c, &platform);
  if (!s) {
    initialized = 1;
    s = cpm_mount(&c, "A", "/");
  }
  if (!s)
    s = cpm_vfs_enable(&c);
  if (!s) {
    s = cpm_open(&c, "PROFILE.SUB", CPM_READ, &profile);
    if (s == CPM_NOT_FOUND)
      s = CPM_OK;
    else if (!s) {
      s = c.platform.close(cpm_filesystem(&c.platform), profile);
      if (!s) {
        const char *args[] = {"SUBMIT", "PROFILE.SUB"};
        s = cpm_command(&c, 2, args);
      }
    }
  }
  if (!s)
    s = cpm_shell(&c);
  if (initialized)
    cpm_destroy(&c);
  closed = cpm_ext4_unmount(filesystem);
  return s ? s : closed;
}
