/* SPDX-License-Identifier: GPL-3.0-only */
/* Initial register frames for the native ABI ports; kernel policy stays in C.
 */
#include "cpm3x_task.h"
extern void cpm_arch_context_switch(void **, void *);
extern void cpm_arch_thread_start(void);
extern void cpm_arch_initial_fp(void *frame);
static int prepare(void **saved, void *stack, size_t bytes,
                   void (*entry)(void *), void *argument) {
  uintptr_t begin = (uintptr_t)stack, end, *frame;
  size_t size, i;
  if (!saved)
    return CPM_INVALID;
  if (!stack && !bytes && !entry) {
    *saved = NULL;
    return CPM_OK;
  }
  if (!stack || !entry || bytes > UINTPTR_MAX - begin)
    return CPM_INVALID;
  end = (begin + bytes) & ~(uintptr_t)15;
#if defined(__x86_64__)
  size = 576;
#elif defined(__i386__)
#if defined(CPM_CONTEXT_NO_FPU)
  size = 20;
#elif defined(__SSE__)
  size = 544;
#else
  size = 128;
#endif
#elif defined(__aarch64__)
  size = 176;
#elif defined(__arm__)
  size = 9 * sizeof(uintptr_t);
#if defined(__ARM_FP) && __ARM_FP
  size += 72;
#endif
#elif defined(__riscv)
  size = (13 * sizeof(uintptr_t) + 15) & ~(size_t)15;
#if defined(__riscv_float_abi_double)
  size += 96;
#elif defined(__riscv_float_abi_single)
  size += 48;
#endif
#if defined(__riscv_flen)
  size += 16;
#endif
#else
  return CPM_UNSUPPORTED;
#endif
  if (end < begin || size > end - begin)
    return CPM_RANGE;
  frame = (uintptr_t *)(end - size);
  for (i = 0; i < size / sizeof(*frame); ++i)
    frame[i] = 0;
#if defined(__x86_64__)
  frame[67] = (uintptr_t)entry;
  frame[68] = (uintptr_t)argument;
  frame[71] = (uintptr_t)cpm_arch_thread_start;
#elif defined(__i386__)
#if defined(CPM_CONTEXT_NO_FPU)
  i = 0;
#elif defined(__SSE__)
  i = 131;
#else
  i = 27;
#endif
  frame[i] = (uintptr_t)argument;
  frame[i + 1] = (uintptr_t)entry;
  frame[i + 4] = (uintptr_t)cpm_arch_thread_start;
#elif defined(__aarch64__)
  frame[0] = (uintptr_t)argument;
  frame[1] = (uintptr_t)entry;
  frame[11] = (uintptr_t)cpm_arch_thread_start;
#elif defined(__arm__)
  frame[0] = (uintptr_t)argument;
  frame[1] = (uintptr_t)entry;
  frame[8] = (uintptr_t)cpm_arch_thread_start;
#elif defined(__riscv)
  frame[0] = (uintptr_t)argument;
  frame[1] = (uintptr_t)entry;
  frame[12] = (uintptr_t)cpm_arch_thread_start;
#endif
  cpm_arch_initial_fp(frame);
  *saved = frame;
  return CPM_OK;
}
const cpm_task_arch *cpm_task_arch_native(void) {
  static const cpm_task_arch arch = {16384, prepare, cpm_arch_context_switch,
                                     NULL};
  return &arch;
}
