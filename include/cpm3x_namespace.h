/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef CPM3X_NAMESPACE_H
#define CPM3X_NAMESPACE_H
#include "cpm3x.h"
/* Canonical native paths. A:/ is absolute; A:file is relative to A's cwd.
 * Cwd is owned by this context, never by the backend/host OS process. */
int cpm_native_path(cpm_context *,const char *,char **);
int cpm_chdir(cpm_context *,const char *);
int cpm_getcwd(cpm_context *,const char *drive,char **);
int cpm_mkdir(cpm_context *,const char *);
int cpm_rmdir(cpm_context *,const char *);
int cpm_system_layout(cpm_context *);
#endif
