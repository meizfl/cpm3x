/* SPDX-License-Identifier: GPL-3.0-only */
/* Hosted test provider only: no CPU-specific assembly in project sources.
 * Native kernels provide these C callbacks from their platform runtime. */
#define _XOPEN_SOURCE 700
#include "cpm3x_task.h"
#include <stdint.h>
#include <stdlib.h>
#include <ucontext.h>
typedef struct {
  ucontext_t machine;
  void (*entry)(void *);
  void *argument;
} hosted_context;
static void enter(unsigned low, unsigned high) {
  uintptr_t pointer = low;
#if UINTPTR_MAX > UINT32_MAX
  pointer |= (uintptr_t)high << 32;
#else
  (void)high;
#endif
  hosted_context *context = (hosted_context *)pointer;
  context->entry(context->argument);
  abort();
}
static int prepare(void **saved, void *stack, size_t bytes,
                   void (*entry)(void *), void *argument) {
  hosted_context *context = calloc(1, sizeof(*context));
  uintptr_t pointer;
  unsigned high = 0;
  if (!context)
    return CPM_NOMEM;
  if (getcontext(&context->machine)) {
    free(context);
    return CPM_IO;
  }
  context->entry = entry;
  context->argument = argument;
  if (stack) {
    context->machine.uc_stack.ss_sp = stack;
    context->machine.uc_stack.ss_size = bytes;
    context->machine.uc_link = NULL;
    pointer = (uintptr_t)context;
#if UINTPTR_MAX > UINT32_MAX
    high = (unsigned)(pointer >> 32);
#endif
    makecontext(&context->machine, (void (*)(void))enter, 2, (unsigned)pointer,
                high);
  }
  *saved = context;
  return CPM_OK;
}
static void switch_context(void **saved, void *next) {
  hosted_context *from = *saved, *to = next;
  if (!from || !to || swapcontext(&from->machine, &to->machine))
    abort();
}
static void release_context(void *saved) { free(saved); }
const cpm_task_arch *cpm_task_arch_hosted(void) {
  static const cpm_task_arch arch = {16384, prepare, switch_context,
                                     release_context};
  return &arch;
}
