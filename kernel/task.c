/* SPDX-License-Identifier: GPL-3.0-only */
/* Portable process/thread lifecycle, inspired by MP/M ready/delay/event queues.
 * No original 8080 addresses, bank switching or fixed descriptor arrays. */
#include "cpm3x_namespace.h"
#include "cpm3x_vfs.h"
#include "cpm3x_posix.h"
#include "cpm3x_task.h"
#include "cpm3x_fd.h"
#include "cpm3x_identity.h"
static void clear(void *p, size_t n) {
  unsigned char *b = p;
  while (n--)
    *b++ = 0;
}
struct cpm_process {
  struct cpm_process *next;
  cpm_scheduler *scheduler;
  cpm_context context;
};
struct cpm_thread {
  struct cpm_thread *next, *joiner, *wait_next, *joining;
  cpm_process *process;
  void *stack, *saved, *argument, *result, *runtime_state;
  cpm_thread_entry entry;
  unsigned priority, effective;
  int state, wake_status;
  cpm_offset wake_time;
  cpm_mutex *waiting_mutex, *owned_mutexes;
  const void *io_key;
};
struct cpm_scheduler {
  cpm_context *allocator;
  cpm_task_arch arch;
  cpm_task_runtime runtime;
  cpm_process *processes;
  cpm_thread *threads, *current, *last;
  cpm_offset ticks;
  void *dispatcher;
  size_t objects;
  int running;
};
struct cpm_mutex {
  cpm_scheduler *scheduler;
  cpm_thread *owner, *waiters;
  struct cpm_mutex *owned_next;
  int inconsistent;
};
struct cpm_semaphore {
  cpm_scheduler *scheduler;
  size_t count;
  cpm_thread *waiters;
};
static void *allocate(cpm_scheduler *s, size_t size) {
  void *p =
      s->allocator->platform.allocate(s->allocator->platform.opaque, size);
  if (p)
    clear(p, size);
  return p;
}
static void release(cpm_scheduler *s, void *p) { cpm_free(s->allocator, p); }
typedef struct {
  cpm_context *parent, *child;
} filesystem_clone;
static int copy_mount(void *opaque, const char *name, const char *root) {
  filesystem_clone *clone = opaque;
  char *cwd = NULL;
  int r = cpm_mount(clone->child, name, root);
  if (!r)
    r = cpm_getcwd(clone->parent, name, &cwd);
  if (!r && cpm_drive_writable(clone->parent, cwd) == CPM_READ_ONLY)
    r = cpm_drive_protect(clone->child, name, 1);
  cpm_free(clone->parent, cwd);
  return r;
}
static int copy_cwd(void *opaque, const char *name, const char *root) {
  filesystem_clone *clone = opaque;
  char *cwd = NULL;
  size_t n = 0;
  int r;
  (void)root;
  r = cpm_getcwd(clone->parent, name, &cwd);
  if (!r) {
    while (cwd[n] && cwd[n] != ':')
      ++n;
    if (cwd[n] && cwd[n + 1] == '/' && cwd[n + 2])
      r = cpm_chdir(clone->child, cwd);
  }
  cpm_free(clone->parent, cwd);
  return r;
}
int cpm_scheduler_create(cpm_context *allocator, const cpm_task_arch *arch,
                         cpm_scheduler **out) {
  cpm_scheduler *s;
  if (!allocator || !arch || !arch->prepare || !arch->switch_context || !out)
    return CPM_INVALID;
  *out = NULL;
  s = allocator->platform.allocate(allocator->platform.opaque, sizeof(*s));
  if (!s)
    return CPM_NOMEM;
  clear(s, sizeof(*s));
  s->allocator = allocator;
  s->arch = *arch;
  int r = s->arch.prepare(&s->dispatcher, NULL, 0, NULL, NULL);
  if (r) {
    cpm_free(allocator, s);
    return r;
  }
  *out = s;
  return CPM_OK;
}
int cpm_scheduler_set_runtime(cpm_scheduler *s, const cpm_task_runtime *runtime) {
  cpm_task_runtime empty = {0};
  if (!s) return CPM_INVALID;
  if (s->running || s->threads) return CPM_BUSY;
  if (!runtime) runtime = &empty;
  if (!!runtime->prepare != !!runtime->release) return CPM_INVALID;
  if (s->runtime.dispose) s->runtime.dispose(s->runtime.opaque);
  s->runtime = *runtime;
  return CPM_OK;
}
int cpm_process_create(cpm_scheduler *s, cpm_context *parent, cpm_u32 uid,
                       cpm_u32 gid, cpm_process **out) {
  cpm_process *p;
  filesystem_clone clone;
  int r;
  if (!s || !parent || !out)
    return CPM_INVALID;
  *out = NULL;
  p = allocate(s, sizeof(*p));
  if (!p)
    return CPM_NOMEM;
  p->scheduler = s;
  clone.parent = parent;
  clone.child = &p->context;
  r = cpm_init(&p->context, &parent->platform);
  if (!r)
    r = cpm_visit_mounts(parent, copy_mount, &clone);
  if (!r && parent->user_area)
    r = cpm_select_user(&p->context, parent->user_area);
  if(!r) r=cpm_vfs_clone(parent,&p->context);
  if(!r) r=cpm_posix_clone(parent,&p->context);
  if (!r)
    r = cpm_visit_mounts(parent, copy_cwd, &clone);
  p->context.clock_delta = parent->clock_delta;
  if (!r && parent->current_drive)
    r = cpm_select_drive(&p->context, parent->current_drive);
  if (r) {
    cpm_destroy(&p->context);
    release(s, p);
    return r;
  }
  r = cpm_identity_clone(&p->context, parent);
  if (r) { cpm_destroy(&p->context); release(s, p); return r; }
  p->context.identity.uid = p->context.identity.euid = p->context.identity.suid = uid;
  p->context.identity.gid = p->context.identity.egid = p->context.identity.sgid = gid;
  p->next = s->processes;
  s->processes = p;
  *out = p;
  return CPM_OK;
}
cpm_context *cpm_process_context(cpm_process *p) {
  return p ? &p->context : NULL;
}
void cpm_process_credentials(const cpm_process *p, cpm_u32 *uid, cpm_u32 *gid) {
  if (uid)
    *uid = p->context.identity.euid;
  if (gid)
    *gid = p->context.identity.egid;
}
static int suspend(cpm_scheduler *s) {
  cpm_thread *t = s->current;
  if (!s->running || !t)
    return CPM_INVALID;
  s->arch.switch_context(&t->saved, s->dispatcher);
  return CPM_OK;
}
static int io_wait(void *opaque, const void *key) {
  cpm_scheduler *s = opaque;
  cpm_thread *t = s->current;
  int r;
  if (!s->running || !t) return CPM_UNSUPPORTED;
  t->io_key = key;
  t->wake_status = CPM_OK;
  t->state = CPM_THREAD_WAIT_IO;
  r = suspend(s);
  t->io_key = NULL;
  return r ? r : t->wake_status;
}
static void io_wake(void *opaque, const void *key) {
  cpm_scheduler *s = opaque;
  cpm_thread *t;
  for (t = s->threads; t; t = t->next)
    if (t->state == CPM_THREAD_WAIT_IO && t->io_key == key) {
      t->wake_status = CPM_OK;
      t->state = CPM_THREAD_READY;
    }
}
int cpm_scheduler_bind_io(cpm_scheduler *s, cpm_context *context) {
  cpm_fd_runtime runtime = {s, io_wait, io_wake, NULL};
  int r;
  if (!s) return CPM_INVALID;
  r = cpm_fd_initialize(context);
  return r ? r : cpm_fd_set_runtime(context, &runtime);
}
int cpm_thread_interrupt_io(cpm_scheduler *s, cpm_thread *target) {
  cpm_thread *t;
  if (!s || !target) return CPM_INVALID;
  for (t = s->threads; t && t != target; t = t->next) { }
  if (!t) return CPM_NOT_FOUND;
  if (t->state == CPM_THREAD_WAIT_IO) {
    t->wake_status = CPM_INTERRUPTED;
    t->state = CPM_THREAD_READY;
  }
  return CPM_OK;
}
static void recalculate(cpm_thread *t) {
  cpm_mutex *m;
  cpm_thread *w;
  t->effective = t->priority;
  for (m = t->owned_mutexes; m; m = m->owned_next)
    for (w = m->waiters; w; w = w->wait_next)
      if (w->effective < t->effective)
        t->effective = w->effective;
}
static void own(cpm_mutex *m, cpm_thread *t) {
  m->owner = t;
  m->owned_next = t->owned_mutexes;
  t->owned_mutexes = m;
}
static cpm_thread *pop_waiter(cpm_thread **head) {
  cpm_thread **slot = head, **best = NULL, *p;
  while ((p = *slot) != NULL) {
    if (!best || p->effective < (*best)->effective)
      best = slot;
    slot = &p->wait_next;
  }
  if (!best)
    return NULL;
  p = *best;
  *best = p->wait_next;
  p->wait_next = NULL;
  return p;
}
static void append_waiter(cpm_thread **head, cpm_thread *t) {
  while (*head)
    head = &(*head)->wait_next;
  *head = t;
  t->wait_next = NULL;
}
static void unlock(cpm_mutex *m) {
  cpm_thread *old = m->owner, *next;
  cpm_mutex **slot = &old->owned_mutexes;
  while (*slot && *slot != m)
    slot = &(*slot)->owned_next;
  if (*slot)
    *slot = m->owned_next;
  m->owner = NULL;
  m->owned_next = NULL;
  next = pop_waiter(&m->waiters);
  if (next) {
    own(m, next);
    next->waiting_mutex = NULL;
    next->state = CPM_THREAD_READY;
    next->wake_status = m->inconsistent ? CPM_OWNER_DEAD : CPM_OK;
  }
  recalculate(old);
}
static void bootstrap(void *opaque) {
  cpm_thread *t = opaque;
  cpm_scheduler *s = t->process->scheduler;
  t->result = t->entry(t->argument);
  while (t->owned_mutexes) {
    t->owned_mutexes->inconsistent = 1;
    unlock(t->owned_mutexes);
  }
  t->state = CPM_THREAD_ZOMBIE;
  if (t->joiner)
    t->joiner->state = CPM_THREAD_READY;
  (void)suspend(s);
  /* A zombie stack is never resumed. */
  for (;;) {
  }
}
int cpm_thread_create(cpm_process *p, cpm_thread_entry entry, void *argument,
                      size_t bytes, unsigned priority, cpm_thread **out) {
  cpm_scheduler *s;
  cpm_thread *t, **tail;
  int r;
  if (!p || !entry || !out)
    return CPM_INVALID;
  *out = NULL;
  s = p->scheduler;
  if (bytes < s->arch.minimum_stack)
    return CPM_RANGE;
  t = allocate(s, sizeof(*t));
  if (!t)
    return CPM_NOMEM;
  t->stack = allocate(s, bytes);
  if (!t->stack) {
    release(s, t);
    return CPM_NOMEM;
  }
  t->process = p;
  t->entry = entry;
  t->argument = argument;
  t->priority = t->effective = priority;
  t->state = CPM_THREAD_READY;
  r = s->arch.prepare(&t->saved, t->stack, bytes, bootstrap, t);
  if (r) {
    release(s, t->stack);
    release(s, t);
    return r;
  }
  if (s->runtime.prepare) {
    r = s->runtime.prepare(s->runtime.opaque, &p->context, &t->runtime_state);
    if (r) {
      if (s->arch.release_context) s->arch.release_context(t->saved);
      release(s, t->stack); release(s, t);
      return r;
    }
  }
  tail = &s->threads;
  while (*tail)
    tail = &(*tail)->next;
  *tail = t;
  *out = t;
  return CPM_OK;
}
int cpm_thread_state(const cpm_thread *t) { return t ? t->state : -1; }
unsigned cpm_thread_priority(const cpm_thread *t) { return t->effective; }
int cpm_scheduler_run(cpm_scheduler *s) {
  cpm_thread *t, *best, *start;
  int alive;
  if (!s || s->running)
    return CPM_BUSY;
  s->running = 1;
  if (s->runtime.dispatch) s->runtime.dispatch(s->runtime.opaque);
  for (;;) {
    alive = 0;
    best = NULL;
    start = s->last && s->last->next ? s->last->next : s->threads;
    t = start;
    if (t)
      do {
        if (t->state != CPM_THREAD_ZOMBIE)
          alive = 1;
        if (t->state == CPM_THREAD_READY &&
            (!best || t->effective < best->effective))
          best = t;
        t = t->next ? t->next : s->threads;
      } while (t != start);
    if (!best) {
      s->running = 0;
      s->current = NULL;
      return alive ? CPM_BUSY : CPM_OK;
    }
    s->current = best;
    s->last = best;
    best->state = CPM_THREAD_RUNNING;
    if (s->runtime.activate)
      s->runtime.activate(s->runtime.opaque, &best->process->context, best->runtime_state);
    s->arch.switch_context(&s->dispatcher, best->saved);
    if (s->runtime.activate) s->runtime.activate(s->runtime.opaque, NULL, NULL);
    s->current = NULL;
  }
}
int cpm_thread_wait_signal(cpm_scheduler *s) { return s?io_wait(s,s):CPM_INVALID; }
int cpm_thread_stop(cpm_scheduler *s) {
  if(!s || !s->current)return CPM_INVALID;
  s->current->state=CPM_THREAD_STOPPED;
  return suspend(s);
}
int cpm_thread_continue(cpm_scheduler *s,cpm_thread *thread) {
  cpm_thread *t;
  if(!s || !thread)return CPM_INVALID;
  for(t=s->threads;t && t!=thread;t=t->next) { }
  if(!t)return CPM_NOT_FOUND;
  if(t->state==CPM_THREAD_STOPPED)t->state=CPM_THREAD_READY;
  return CPM_OK;
}
int cpm_thread_yield(cpm_scheduler *s) {
  if (!s || !s->current)
    return CPM_INVALID;
  s->current->state = CPM_THREAD_READY;
  return suspend(s);
}
int cpm_scheduler_tick(cpm_scheduler *s, cpm_u32 delta) {
  cpm_thread *t;
  cpm_offset next;
  int r;
  if (!s)
    return CPM_INVALID;
  next = s->ticks;
  r = cpm_offset_add(&next, delta);
  if (r)
    return r;
  s->ticks = next;
  for (t = s->threads; t; t = t->next)
    if (t->state == CPM_THREAD_SLEEPING &&
        cpm_offset_compare(t->wake_time, s->ticks) <= 0)
      t->state = CPM_THREAD_READY;
  return CPM_OK;
}
int cpm_thread_sleep(cpm_scheduler *s, cpm_u32 ticks) {
  cpm_thread *t;
  int r;
  if (!s || !(t = s->current))
    return CPM_INVALID;
  if (!ticks)
    return cpm_thread_yield(s);
  t->wake_time = s->ticks;
  r = cpm_offset_add(&t->wake_time, ticks);
  if (r)
    return r;
  t->state = CPM_THREAD_SLEEPING;
  return suspend(s);
}
int cpm_thread_join(cpm_scheduler *s, cpm_thread *target, void **result) {
  cpm_thread **slot, *p, *self;
  if (!s || !target)
    return CPM_INVALID;
  slot = &s->threads;
  while (*slot && *slot != target)
    slot = &(*slot)->next;
  if (!*slot)
    return CPM_NOT_FOUND;
  self = s->current;
  if (target == self)
    return CPM_DEADLOCK;
  if (target->joiner && target->joiner != self)
    return CPM_BUSY;
  if (target->state != CPM_THREAD_ZOMBIE) {
    if (!self)
      return CPM_BUSY;
    for (p = target; p && p->state == CPM_THREAD_WAIT_JOIN; p = p->joining) {
      if (p->joining == self)
        return CPM_DEADLOCK;
    }
    target->joiner = self;
    self->joining = target;
    self->state = CPM_THREAD_WAIT_JOIN;
    (void)suspend(s);
  }
  /* Other threads can have been appended while this one waited. */
  slot = &s->threads;
  while (*slot && *slot != target)
    slot = &(*slot)->next;
  if (!*slot || target->state != CPM_THREAD_ZOMBIE)
    return CPM_CORRUPT;
  if (self)
    self->joining = NULL;
  if (result)
    *result = target->result;
  *slot = target->next;
  if (s->last == target)
    s->last = NULL;
  if (s->arch.release_context)
    s->arch.release_context(target->saved);
  if (s->runtime.release)
    s->runtime.release(s->runtime.opaque, &target->process->context, target->runtime_state);
  release(s, target->stack);
  release(s, target);
  return CPM_OK;
}
int cpm_mutex_create(cpm_scheduler *s, cpm_mutex **out) {
  cpm_mutex *m;
  if (!s || !out)
    return CPM_INVALID;
  *out = NULL;
  if (s->objects == SIZE_MAX)
    return CPM_RANGE;
  m = allocate(s, sizeof(*m));
  if (!m)
    return CPM_NOMEM;
  m->scheduler = s;
  ++s->objects;
  *out = m;
  return CPM_OK;
}
int cpm_mutex_destroy(cpm_mutex *m) {
  cpm_scheduler *s;
  if (!m)
    return CPM_INVALID;
  if (m->owner || m->waiters)
    return CPM_BUSY;
  s = m->scheduler;
  --s->objects;
  release(s, m);
  return CPM_OK;
}
int cpm_mutex_lock(cpm_mutex *m) {
  cpm_scheduler *s;
  cpm_thread *t, *owner;
  size_t hops = 0, count = 0;
  if (!m || !(t = m->scheduler->current))
    return CPM_INVALID;
  s = m->scheduler;
  if (m->owner == t)
    return CPM_DEADLOCK;
  if (!m->owner) {
    own(m, t);
    return m->inconsistent ? CPM_OWNER_DEAD : CPM_OK;
  }
  for (owner = s->threads; owner; owner = owner->next)
    ++count;
  for (owner = m->owner; owner;
       owner = owner->waiting_mutex ? owner->waiting_mutex->owner : NULL)
    if (owner == t || ++hops > count)
      return CPM_DEADLOCK;
  append_waiter(&m->waiters, t);
  t->waiting_mutex = m;
  t->state = CPM_THREAD_WAIT_MUTEX;
  for (owner = m->owner; owner;
       owner = owner->waiting_mutex ? owner->waiting_mutex->owner : NULL)
    if (owner->effective > t->effective)
      owner->effective = t->effective;
  (void)suspend(s);
  return t->wake_status;
}
int cpm_mutex_unlock(cpm_mutex *m) {
  if (!m || !m->scheduler->current || m->owner != m->scheduler->current)
    return CPM_ACCESS;
  unlock(m);
  return CPM_OK;
}
int cpm_mutex_consistent(cpm_mutex *m) {
  if (!m || !m->scheduler->current || m->owner != m->scheduler->current)
    return CPM_ACCESS;
  m->inconsistent = 0;
  return CPM_OK;
}
int cpm_semaphore_create(cpm_scheduler *s, size_t initial,
                         cpm_semaphore **out) {
  cpm_semaphore *sem;
  if (!s || !out)
    return CPM_INVALID;
  *out = NULL;
  if (s->objects == SIZE_MAX)
    return CPM_RANGE;
  sem = allocate(s, sizeof(*sem));
  if (!sem)
    return CPM_NOMEM;
  sem->scheduler = s;
  sem->count = initial;
  ++s->objects;
  *out = sem;
  return CPM_OK;
}
int cpm_semaphore_destroy(cpm_semaphore *sem) {
  cpm_scheduler *s;
  if (!sem)
    return CPM_INVALID;
  if (sem->waiters)
    return CPM_BUSY;
  s = sem->scheduler;
  --s->objects;
  release(s, sem);
  return CPM_OK;
}
int cpm_semaphore_wait(cpm_semaphore *sem) {
  cpm_thread *t;
  if (!sem || !(t = sem->scheduler->current))
    return CPM_INVALID;
  if (sem->count) {
    --sem->count;
    return CPM_OK;
  }
  append_waiter(&sem->waiters, t);
  t->state = CPM_THREAD_WAIT_SEMAPHORE;
  return suspend(sem->scheduler);
}
int cpm_semaphore_post(cpm_semaphore *sem) {
  cpm_thread *t;
  if (!sem)
    return CPM_INVALID;
  t = pop_waiter(&sem->waiters);
  if (t)
    t->state = CPM_THREAD_READY;
  else {
    if (sem->count == SIZE_MAX)
      return CPM_RANGE;
    ++sem->count;
  }
  return CPM_OK;
}
int cpm_scheduler_destroy(cpm_scheduler *s) {
  cpm_process *p, *next;
  if (!s)
    return CPM_INVALID;
  if (s->running || s->threads || s->objects)
    return CPM_BUSY;
  for (p = s->processes; p; p = next) {
    next = p->next;
    cpm_destroy(&p->context);
    release(s, p);
  }
  if (s->arch.release_context)
    s->arch.release_context(s->dispatcher);
  if (s->runtime.dispose) s->runtime.dispose(s->runtime.opaque);
  release(s, s);
  return CPM_OK;
}
