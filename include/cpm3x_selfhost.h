/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef CPM3X_SELFHOST_H
#define CPM3X_SELFHOST_H
#include "cpm3x_ext4.h"
/* Board startup calls this with native console/allocator/clock/loader services
 * and its block device. No hosted filesystem, process, or emulator is used.
 * Mounts ext4 at A:, runs PROFILE.SUB when present, then enters the CCP. */
int cpm_selfhost_run(const cpm_platform *board,const cpm_block_device *storage);
#endif
