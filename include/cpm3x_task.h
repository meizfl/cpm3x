/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef CPM3X_TASK_H
#define CPM3X_TASK_H
#include "cpm3x.h"
typedef struct cpm_scheduler cpm_scheduler;
typedef struct cpm_process cpm_process;
typedef struct cpm_thread cpm_thread;
typedef struct cpm_mutex cpm_mutex;
typedef struct cpm_semaphore cpm_semaphore;
typedef void *(*cpm_thread_entry)(void *);
typedef struct {
    size_t minimum_stack;
    /* NULL stack/entry creates dispatcher state; switch overwrites its save.
     * release_context may be NULL for state stored directly in task stacks. */
    int (*prepare)(void **saved,void *stack,size_t bytes,void (*entry)(void *),void *);
    void (*switch_context)(void **saved,void *next);
    void (*release_context)(void *saved);
} cpm_task_arch;
/* Optional language/libc state. Install before creating threads. prepare must
 * release its own partial allocation on failure. activate(NULL,NULL) restores
 * dispatcher state captured by dispatch at the start of each run. */
typedef struct {
    void *opaque;
    int (*prepare)(void *, cpm_context *, void **state);
    void (*dispatch)(void *);
    void (*activate)(void *, cpm_context *, void *state);
    void (*release)(void *, cpm_context *, void *state);
    void (*dispose)(void *);
} cpm_task_runtime;
int cpm_scheduler_set_runtime(cpm_scheduler *, const cpm_task_runtime *);
enum { CPM_THREAD_READY,CPM_THREAD_RUNNING,CPM_THREAD_SLEEPING,
       CPM_THREAD_WAIT_MUTEX,CPM_THREAD_WAIT_SEMAPHORE,CPM_THREAD_WAIT_JOIN,CPM_THREAD_WAIT_IO,CPM_THREAD_ZOMBIE,CPM_THREAD_STOPPED };
/* Single-CPU cooperative kernel. Tick delivery is explicit; this interface
 * does not claim preemption, SMP, memory protection or POSIX pthread ABI. */
int cpm_scheduler_create(cpm_context *,const cpm_task_arch *,cpm_scheduler **);
int cpm_scheduler_destroy(cpm_scheduler *);
int cpm_scheduler_run(cpm_scheduler *);
int cpm_scheduler_tick(cpm_scheduler *,cpm_u32 elapsed_ticks);
/* Attach descriptor waits to this scheduler. It must outlive the context's
 * pipes. Waiters park until I/O changes, rather than repeatedly yielding. */
int cpm_scheduler_bind_io(cpm_scheduler *, cpm_context *);
/* Interrupt blocked I/O; signal dispatch chooses the thread separately. */
int cpm_thread_interrupt_io(cpm_scheduler *, cpm_thread *);
int cpm_thread_stop(cpm_scheduler *);
int cpm_thread_wait_signal(cpm_scheduler *);
int cpm_thread_continue(cpm_scheduler *,cpm_thread *);
/* Trusted kernel factory, not a user API for selecting arbitrary IDs. */
int cpm_process_create(cpm_scheduler *,cpm_context *parent,cpm_u32 uid,cpm_u32 gid,cpm_process **);
cpm_context *cpm_process_context(cpm_process *);
void cpm_process_credentials(const cpm_process *,cpm_u32 *uid,cpm_u32 *gid);
int cpm_thread_create(cpm_process *,cpm_thread_entry,void *,size_t stack_bytes,unsigned priority,cpm_thread **);
int cpm_thread_state(const cpm_thread *);
unsigned cpm_thread_priority(const cpm_thread *);
int cpm_thread_yield(cpm_scheduler *);
int cpm_thread_sleep(cpm_scheduler *,cpm_u32 ticks);
int cpm_thread_join(cpm_scheduler *,cpm_thread *,void **result);
int cpm_mutex_create(cpm_scheduler *,cpm_mutex **);
int cpm_mutex_destroy(cpm_mutex *);
int cpm_mutex_lock(cpm_mutex *);
int cpm_mutex_unlock(cpm_mutex *);
int cpm_mutex_consistent(cpm_mutex *);
int cpm_semaphore_create(cpm_scheduler *,size_t initial,cpm_semaphore **);
int cpm_semaphore_destroy(cpm_semaphore *);
int cpm_semaphore_wait(cpm_semaphore *);
int cpm_semaphore_post(cpm_semaphore *);
/* Hosted validation provider; never used as a native kernel backend. */
const cpm_task_arch *cpm_task_arch_hosted(void);
/* Native provider for the architecture selected at build time. */
const cpm_task_arch *cpm_task_arch_native(void);
#endif
