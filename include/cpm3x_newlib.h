/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef CPM3X_NEWLIB_H
#define CPM3X_NEWLIB_H
#include "cpm3x.h"
/* Early single-context target-newlib binding. Not a per-thread libc binding.
 * Call NULL before destroying the context. Does not close its descriptors. */
int cpm_newlib_bind(cpm_context *);
#endif
