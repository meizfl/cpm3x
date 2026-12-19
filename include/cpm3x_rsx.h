/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef CPM3X_RSX_H
#define CPM3X_RSX_H
#include "cpm3x.h"
typedef struct cpm_rsx_link cpm_rsx_link;
typedef int (*cpm_rsx_handler)(cpm_rsx_link *,void *,cpm_bdos_call *,unsigned,unsigned *);
typedef struct { const char *name;unsigned function;void *data;size_t size; } cpm_rsx_request;
/* Newest extension intercepts first. A handler forwards with cpm_rsx_next.
 * Install/remove during dispatch fails BUSY. Names are case-insensitive. */
int cpm_rsx_install(cpm_context *,const char *,cpm_rsx_handler,void *,void (*destroy)(void *));
int cpm_rsx_remove(cpm_context *,const char *);
int cpm_rsx_next(cpm_rsx_link *,cpm_bdos_call *,unsigned,unsigned *);
int cpm_rsx_invoke(cpm_context *,const cpm_rsx_request *,unsigned *);
void cpm_rsx_destroy(cpm_context *);
#endif
