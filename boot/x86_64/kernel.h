/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef CPM_KERNEL_X86_H
#define CPM_KERNEL_X86_H
#include "cpm3x.h"
void cpm_pc_putc(unsigned char);
int cpm_pc_getc(int blocking);
int cpm_pc_clock(cpm_time *);
void *cpm_pc_sbrk(ptrdiff_t);
void cpm_pc_halt(void);
#endif
