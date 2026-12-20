/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef CPM3X_NEWLIB_H
#define CPM3X_NEWLIB_H
#include "cpm3x.h"
/* Dispatcher/early-boot binding. Call NULL before destroying the context.
 * Does not close its descriptors. Scheduler attachment below switches the
 * active context and newlib reent state at every cooperative task switch. */
int cpm_newlib_bind(cpm_context *);
cpm_context *cpm_newlib_context(void);
struct cpm_scheduler;
int cpm_newlib_attach_scheduler(struct cpm_scheduler *);
#endif
