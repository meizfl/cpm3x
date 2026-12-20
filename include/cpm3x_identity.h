/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef CPM3X_IDENTITY_H
#define CPM3X_IDENTITY_H
#include "cpm3x.h"
#define CPM_ID_KEEP UINT32_MAX
/* Trusted kernel construction: cloning does not authorize an identity change. */
int cpm_identity_clone(cpm_context *, const cpm_context *);
int cpm_identity_setresuid(cpm_context *, cpm_u32 real, cpm_u32 effective, cpm_u32 saved);
int cpm_identity_setresgid(cpm_context *, cpm_u32 real, cpm_u32 effective, cpm_u32 saved);
int cpm_identity_setuid(cpm_context *, cpm_u32);
int cpm_identity_setgid(cpm_context *, cpm_u32);
int cpm_identity_setgroups(cpm_context *, const cpm_u32 *, size_t);
int cpm_identity_in_group(const cpm_context *, cpm_u32 group);
/* UNIX R/W/X values 4/2/1. Effective credentials; root still needs one
 * execute bit to execute a regular file. Mount read-only is separate. */
int cpm_identity_access(const cpm_context *, const cpm_file_status *, unsigned);
#endif
