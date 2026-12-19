/* SPDX-License-Identifier: GPL-3.0-only */
#include "cpm3x_task.h"
extern void cpm_x86_64_context_switch(void **, void *);
extern void cpm_x86_64_thread_start(void);
static int prepare(void **saved, void *memory, size_t bytes,
                   void (*entry)(void *), void *argument) {
  uintptr_t begin = (uintptr_t)memory, end;
  uintptr_t *sp;
  if (bytes > UINTPTR_MAX - begin)
    return CPM_RANGE;
  end = (begin + bytes) & ~(uintptr_t)15;
  if (end < begin || end - begin < 64)
    return CPM_RANGE;
  sp = (uintptr_t *)end;
  *--sp = 0;
  *--sp = (uintptr_t)cpm_x86_64_thread_start;
  *--sp = 0;                   /* rbp */
  *--sp = 0;                   /* rbx */
  *--sp = (uintptr_t)argument; /* r12 */
  *--sp = (uintptr_t)entry;    /* r13 */
  *--sp = 0;                   /* r14 */
  *--sp = 0;                   /* r15 */
  *saved = sp;
  return CPM_OK;
}
const cpm_task_arch *cpm_task_arch_x86_64(void) {
  static const cpm_task_arch arch = {16384, prepare, cpm_x86_64_context_switch};
  return &arch;
}
