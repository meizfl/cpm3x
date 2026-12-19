/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef CPM3X_EXT4_H
#define CPM3X_EXT4_H
#include "cpm3x.h"

/* Self-host storage: a board supplies sectors, not host paths or syscalls.
 * Offsets/counts are checked before I/O. Callbacks return CPM_* statuses. */
typedef struct {
    void *opaque;
    cpm_u32 sector_size;
    cpm_offset sector_count;
    int (*read)(void *,cpm_offset sector,cpm_u32 count,void *);
    int (*write)(void *,cpm_offset sector,cpm_u32 count,const void *);
    int (*sync)(void *);
} cpm_block_device;
typedef struct cpm_ext4 cpm_ext4;
/* Mounts an existing ext4 volume. Never formats a device automatically.
 * Changes only filesystem callbacks in platform; board services stay intact.
 * Close all files/contexts before unmounting. */
int cpm_ext4_mount(cpm_platform *,const cpm_block_device *,int read_only,cpm_ext4 **);
int cpm_ext4_unmount(cpm_ext4 *);
/* Explicitly destroys the contents of an unmounted device. UUID must be
 * supplied by the caller; block_size is 1024, 2048 or 4096. */
int cpm_ext4_format(const cpm_block_device *,cpm_u32 block_size,
                    const cpm_u8 uuid[16],const char *label);

#endif
