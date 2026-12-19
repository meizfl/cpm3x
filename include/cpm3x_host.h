/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef CPM3X_HOST_H
#define CPM3X_HOST_H
#include "cpm3x.h"
/* POSIX/Windows hosted adapter. Freestanding builds supply their own. */
void cpm_host_platform(cpm_platform *);
/* root != NULL starts a new A: mapping. NULL inherits a parent CPM3X state
 * when present, otherwise maps A: to the current OS directory. */
int cpm_host_init(cpm_context *, const char *root);
#endif
