/* SPDX-License-Identifier: GPL-3.0-only */
#include "cpm3x_fd.h"
#include "cpm3x_tty.h"
#include "cpm3x_posix.h"
typedef struct {
  unsigned char *data;
  size_t capacity, head, used, readers, writers;
  cpm_offset inode;
  cpm_u32 uid, gid;
  cpm_fd_runtime runtime;
  void *allocator;
  void (*release)(void *, void *);
} pipe_state;
static cpm_offset next_pipe;
static const char fd_events;
static void pipe_notify(pipe_state *p) {
  if (p->runtime.wake) {
    p->runtime.wake(p->runtime.opaque, p);
    p->runtime.wake(p->runtime.opaque, &fd_events);
  }
}
typedef struct description {
  void *file;
  size_t references;
  cpm_offset position;
  unsigned access, type;
} description;
typedef struct descriptor {
  struct descriptor *next;
  description *open;
  int number;
  unsigned flags;
} descriptor;
struct cpm_fd_table {
  descriptor *entries;
  cpm_u32 mask;
  cpm_fd_runtime runtime;
  cpm_tty *tty;
};
static void *allocate(cpm_context *c, size_t bytes) {
  return c->platform.allocate(c->platform.opaque, bytes);
}
static descriptor *find(cpm_context *c, int fd) {
  descriptor *d;
  if (!c || !c->fds || fd < 0)
    return NULL;
  for (d = c->fds->entries; d && d->number < fd; d = d->next) {
  }
  return d && d->number == fd ? d : NULL;
}
static int unused(cpm_context *c, int minimum, int *out) {
  descriptor *d;
  if (minimum < 0)
    return CPM_INVALID;
  for (d = c->fds->entries; d; d = d->next) {
    if (d->number < minimum)
      continue;
    if (d->number != minimum)
      break;
    if (minimum == INT_MAX)
      return CPM_RANGE;
    ++minimum;
  }
  *out = minimum;
  return CPM_OK;
}
static void insert(cpm_context *c, descriptor *d) {
  descriptor **slot = &c->fds->entries;
  while (*slot && (*slot)->number < d->number)
    slot = &(*slot)->next;
  d->next = *slot;
  *slot = d;
}
static int release(cpm_context *c, description *o) {
  int r = CPM_OK;
  if (!--o->references) {
    if (o->type == CPM_FD_PIPE) {
      pipe_state *p = o->file;
      if (o->access & CPM_FD_READ) --p->readers; else --p->writers;
      pipe_notify(p);
      p->release(p->allocator, o);
      if (!p->readers && !p->writers) {
        p->release(p->allocator, p->data);
        p->release(p->allocator, p);
      }
      return CPM_OK;
    }
    if (o->type == CPM_FD_DIRECTORY_TYPE)
      r = cpm_posix_directory_close(o->file);
    else if (o->type == CPM_FD_REGULAR)
      r = c->platform.close(cpm_filesystem(&c->platform), o->file);
    cpm_free(c, o);
  }
  return r;
}
int cpm_fd_initialize(cpm_context *c) {
  unsigned i;
  if (!c || !c->vfs)
    return CPM_INVALID;
  if (c->fds)
    return CPM_OK;
  c->fds = allocate(c, sizeof(*c->fds));
  if (!c->fds)
    return CPM_NOMEM;
  c->fds->entries = NULL;
  c->fds->mask = 0022;
  c->fds->runtime = (cpm_fd_runtime){0};
  c->fds->tty = NULL;
  for (i = 0; i < 3; ++i) {
    descriptor *d = allocate(c, sizeof(*d));
    description *o = allocate(c, sizeof(*o));
    if (!d || !o) {
      cpm_free(c, d);
      cpm_free(c, o);
      cpm_fd_destroy(c);
      return CPM_NOMEM;
    }
    *o = (description){
        NULL, 1, {0, 0}, i ? CPM_FD_WRITE : CPM_FD_READ, CPM_FD_CHARACTER};
    *d = (descriptor){NULL, o, (int)i, 0};
    insert(c, d);
  }
  return CPM_OK;
}
void cpm_fd_destroy(cpm_context *c) {
  descriptor *d, *next;
  if (!c || !c->fds)
    return;
  for (d = c->fds->entries; d; d = next) {
    next = d->next;
    (void)release(c, d->open);
    cpm_free(c, d);
  }
  cpm_free(c, c->fds);
  c->fds = NULL;
}
static int posix_native_open(cpm_context *c, const char *path, unsigned mode, void **out) {
  char *canonical = NULL;
  int r = cpm_resolve(c, path, &canonical);
  if (!r) r = c->platform.open(cpm_filesystem(&c->platform), canonical, mode | CPM_POSIX_OPEN, out);
  cpm_free(c, canonical);
  return r;
}
int cpm_fd_open(cpm_context *c, const char *path, unsigned flags,
                cpm_u32 creation_mode, int *out) {
  descriptor *d;
  description *o;
  cpm_file_info info;
  unsigned mode = 0;
  int r, number, created = 0;
  if (!c || !c->fds || !c->vfs || !path || !*path || !out ||
      (creation_mode & ~UINT32_C(07777)) ||
      !(flags & (CPM_FD_READ | CPM_FD_WRITE)) ||
      (flags & ~(63U | CPM_FD_APPEND | CPM_FD_NONBLOCK)) ||
      ((flags & CPM_FD_TRUNCATE) && !(flags & CPM_FD_WRITE)) ||
      ((flags & CPM_FD_EXCLUSIVE) && !(flags & CPM_FD_CREATE)))
    return CPM_INVALID;
  if (!c->platform.open || !c->platform.close || !c->platform.info)
    return CPM_UNSUPPORTED;
  r = unused(c, 0, &number);
  if (r)
    return r;
  /* Reserve bookkeeping before opening/truncating a file. */
  d = allocate(c, sizeof(*d));
  o = allocate(c, sizeof(*o));
  if (!d || !o) {
    cpm_free(c, d);
    cpm_free(c, o);
    return CPM_NOMEM;
  }
  *o = (description){NULL,
                     1,
                     {0, 0},
                     flags & (CPM_FD_READ | CPM_FD_WRITE | CPM_FD_APPEND | CPM_FD_NONBLOCK),
                     CPM_FD_REGULAR};
  if (flags & CPM_FD_READ)
    mode |= CPM_READ;
  if (flags & CPM_FD_WRITE)
    mode |= CPM_WRITE;
  if (flags & CPM_FD_APPEND)
    mode |= CPM_APPEND;
  r = (flags & CPM_FD_EXCLUSIVE) && c->platform.link_info
          ? c->platform.link_info(cpm_filesystem(&c->platform), path, &info)
          : c->platform.info(cpm_filesystem(&c->platform), path, &info);
  if (!r && (flags & CPM_FD_EXCLUSIVE))
    r = CPM_EXISTS;
  if (!r && (info.flags & CPM_INFO_DIRECTORY))
    r = CPM_IS_DIRECTORY;
  if (r == CPM_NOT_FOUND && (flags & CPM_FD_CREATE)) {
    /* Native CREATE is exclusive. Never combine it with TRUNCATE, whose
     * legacy meaning permits replacing an existing file. */
    if (!c->platform.permissions)
      r = CPM_UNSUPPORTED;
    else
      r = posix_native_open(c, path, mode | CPM_WRITE | CPM_CREATE, &o->file);
    created = !r;
    if (r == CPM_EXISTS && !(flags & CPM_FD_EXCLUSIVE))
      r = posix_native_open(c, path, mode, &o->file);
  } else if (!r) {
    r = posix_native_open(c, path, mode, &o->file);
  }
  if (!r && created) {
    cpm_u32 bits = creation_mode & ~c->fds->mask;
    r = c->platform.permissions(cpm_filesystem(&c->platform), path, &bits, 1);
  }
  if (!r && (flags & CPM_FD_TRUNCATE)) {
    cpm_offset zero = {0, 0};
    r = c->platform.truncate
            ? c->platform.truncate(cpm_filesystem(&c->platform), o->file, zero)
            : CPM_UNSUPPORTED;
  }
  if (r) {
    if (o->file)
      (void)c->platform.close(cpm_filesystem(&c->platform), o->file);
    cpm_free(c, o);
    cpm_free(c, d);
    return r;
  }
  *d = (descriptor){NULL, o, number, flags & CPM_FD_CLOEXEC};
  insert(c, d);
  *out = number;
  return CPM_OK;
}
int cpm_fd_adopt_directory(cpm_context *c, cpm_posix_directory *stream,
                           unsigned flags, int *out) {
  descriptor *d;
  description *o;
  int r, number;
  if (!c || !c->fds || !stream || !out)
    return CPM_INVALID;
  r = unused(c, 0, &number);
  if (r)
    return r;
  d = allocate(c, sizeof(*d));
  o = allocate(c, sizeof(*o));
  if (!d || !o) {
    cpm_free(c, d);
    cpm_free(c, o);
    return CPM_NOMEM;
  }
  *o = (description){stream,
                     1,
                     {0, 0},
                     CPM_FD_READ | (flags & (CPM_FD_APPEND | CPM_FD_NONBLOCK)),
                     CPM_FD_DIRECTORY_TYPE};
  *d = (descriptor){NULL, o, number, flags & CPM_FD_CLOEXEC};
  insert(c, d);
  *out = number;
  return CPM_OK;
}
int cpm_fd_get_directory(cpm_context *c, int fd, cpm_posix_directory **out) {
  descriptor *d = find(c, fd);
  if (!d)
    return CPM_BAD_DESCRIPTOR;
  if (!out)
    return CPM_INVALID;
  if (d->open->type != CPM_FD_DIRECTORY_TYPE)
    return CPM_NOT_DIRECTORY;
  *out = d->open->file;
  return CPM_OK;
}
int cpm_fd_creation_mode(cpm_context *c, cpm_u32 mode, cpm_u32 *out) {
  if (!c || !c->fds || !out)
    return CPM_INVALID;
  *out = mode & ~c->fds->mask;
  return CPM_OK;
}
int cpm_fd_umask(cpm_context *c, cpm_u32 mask, cpm_u32 *previous) {
  if (!c || !c->fds || !previous)
    return CPM_INVALID;
  *previous = c->fds->mask;
  c->fds->mask = mask & UINT32_C(0777);
  return CPM_OK;
}
int cpm_fd_close(cpm_context *c, int fd) {
  descriptor **slot, *d;
  int r;
  if (!find(c, fd))
    return CPM_BAD_DESCRIPTOR;
  slot = &c->fds->entries;
  while ((*slot)->number != fd)
    slot = &(*slot)->next;
  d = *slot;
  *slot = d->next;
  r = release(c, d->open);
  cpm_free(c, d);
  return r;
}
int cpm_fd_dup(cpm_context *c, int fd, int minimum, int cloexec, int *out) {
  descriptor *old = find(c, fd), *d;
  int number, r;
  if (!old)
    return CPM_BAD_DESCRIPTOR;
  if (!out)
    return CPM_INVALID;
  if (old->open->references == SIZE_MAX)
    return CPM_RANGE;
  r = unused(c, minimum, &number);
  if (r)
    return r;
  d = allocate(c, sizeof(*d));
  if (!d)
    return CPM_NOMEM;
  *d = (descriptor){NULL, old->open, number, cloexec ? CPM_FD_CLOEXEC : 0U};
  ++old->open->references;
  insert(c, d);
  *out = number;
  return CPM_OK;
}
int cpm_fd_dup2(cpm_context *c, int fd, int destination) {
  descriptor *old = find(c, fd), *d;
  if (!old || destination < 0)
    return CPM_BAD_DESCRIPTOR;
  if (fd == destination)
    return CPM_OK;
  if (old->open->references == SIZE_MAX)
    return CPM_RANGE;
  d = allocate(c, sizeof(*d));
  if (!d)
    return CPM_NOMEM;
  /* Keep the original description alive even when destination is its alias. */
  *d = (descriptor){NULL, old->open, destination, 0};
  ++old->open->references;
  if (find(c, destination))
    (void)cpm_fd_close(c, destination);
  insert(c, d);
  return CPM_OK;
}
int cpm_fd_status_flags(cpm_context *c, int fd, unsigned *flags, int set) {
  descriptor *d = find(c, fd);
  description *o;
  unsigned native;
  int r = CPM_OK;
  if (!d)
    return CPM_BAD_DESCRIPTOR;
  if (!flags)
    return CPM_INVALID;
  o = d->open;
  if (!set) {
    *flags = o->access;
    return CPM_OK;
  }
  if (*flags & ~(unsigned)(CPM_FD_READ | CPM_FD_WRITE | CPM_FD_APPEND | CPM_FD_NONBLOCK))
    return CPM_INVALID;
  native = (*flags & CPM_FD_APPEND) ? CPM_APPEND : 0U;
  if (o->type == CPM_FD_REGULAR && ((*flags ^ o->access) & CPM_FD_APPEND))
    r = c->platform.file_flags
            ? c->platform.file_flags(cpm_filesystem(&c->platform), o->file,
                                     &native, 1)
            : CPM_UNSUPPORTED;
  if (!r)
    o->access = (o->access & ~(unsigned)(CPM_FD_APPEND | CPM_FD_NONBLOCK)) |
                (*flags & (CPM_FD_APPEND | CPM_FD_NONBLOCK));
  return r;
}
int cpm_fd_flags(cpm_context *c, int fd, unsigned *flags, int set) {
  descriptor *d = find(c, fd);
  if (!d)
    return CPM_BAD_DESCRIPTOR;
  if (!flags || (set && (*flags & ~(unsigned)CPM_FD_CLOEXEC)))
    return CPM_INVALID;
  if (set)
    d->flags = *flags;
  else
    *flags = d->flags;
  return CPM_OK;
}
int cpm_fd_close_exec(cpm_context *c) {
  descriptor *d, *next;
  int r = CPM_OK, s;
  if (!c || !c->fds)
    return CPM_INVALID;
  for (d = c->fds->entries; d; d = next) {
    next = d->next;
    if (d->flags & CPM_FD_CLOEXEC) {
      s = cpm_fd_close(c, d->number);
      if (!r)
        r = s;
    }
  }
  return r;
}
static int same_runtime(const cpm_fd_runtime *a, const cpm_fd_runtime *b) {
  return a->opaque == b->opaque && a->wait == b->wait &&
         a->wake == b->wake && a->broken_pipe == b->broken_pipe;
}
int cpm_fd_set_runtime(cpm_context *c, const cpm_fd_runtime *runtime) {
  cpm_fd_runtime empty = {0};
  descriptor *d;
  if (!c || !c->fds) return CPM_INVALID;
  if (!runtime) runtime = &empty;
  if (!!runtime->wait != !!runtime->wake) return CPM_INVALID;
  if (!same_runtime(&c->fds->runtime, runtime))
    for (d = c->fds->entries; d; d = d->next)
      if (d->open->type == CPM_FD_PIPE) return CPM_BUSY;
  c->fds->runtime = *runtime;
  return CPM_OK;
}
int cpm_fd_pipe(cpm_context *c, size_t capacity, unsigned flags, int ends[2]) {
  descriptor *r = NULL, *w = NULL;
  description *rd = NULL, *wd = NULL;
  pipe_state *p = NULL;
  int number, second, result;
  if (!c || !c->fds || !ends || capacity < CPM_PIPE_BUF ||
      flags & ~(unsigned)(CPM_FD_NONBLOCK | CPM_FD_CLOEXEC)) return CPM_INVALID;
  result = unused(c, 0, &number);
  if (result) return result;
  if (number == INT_MAX) return CPM_RANGE;
  result = unused(c, number + 1, &second);
  if (result) return result;
  /* Reserve all state before publishing either endpoint. */
  r = allocate(c, sizeof(*r)); w = allocate(c, sizeof(*w));
  rd = allocate(c, sizeof(*rd)); wd = allocate(c, sizeof(*wd));
  p = allocate(c, sizeof(*p));
  if (p) *p = (pipe_state){0};
  if (!r || !w || !rd || !wd || !p) goto no_memory;
  p->data = allocate(c, capacity);
  if (!p->data) goto no_memory;
  if (next_pipe.hi == UINT32_MAX && next_pipe.lo == UINT32_MAX) {
    result = CPM_RANGE;
    goto fail;
  }
  (void)cpm_offset_add(&next_pipe, 1);
  p->inode = next_pipe;
  p->uid = c->identity.euid; p->gid = c->identity.egid;
  p->capacity = capacity; p->readers = p->writers = 1;
  p->runtime = c->fds->runtime;
  p->allocator = c->platform.opaque; p->release = c->platform.release;
  *rd = (description){p, 1, {0, 0}, CPM_FD_READ | (flags & CPM_FD_NONBLOCK), CPM_FD_PIPE};
  *wd = (description){p, 1, {0, 0}, CPM_FD_WRITE | (flags & CPM_FD_NONBLOCK), CPM_FD_PIPE};
  *r = (descriptor){NULL, rd, number, flags & CPM_FD_CLOEXEC};
  *w = (descriptor){NULL, wd, second, flags & CPM_FD_CLOEXEC};
  insert(c, r); insert(c, w);
  ends[0] = number; ends[1] = second;
  return CPM_OK;
no_memory:
  result = CPM_NOMEM;
fail:
  if (p) cpm_free(c, p->data);
  cpm_free(c, p); cpm_free(c, rd); cpm_free(c, wd);
  cpm_free(c, r); cpm_free(c, w);
  return result;
}
int cpm_fd_send_pipe(cpm_context *source, int fd, cpm_context *destination,
                     int minimum, int cloexec, int *out) {
  descriptor *old = find(source, fd), *d;
  pipe_state *p;
  int number, r;
  if (!old) return CPM_BAD_DESCRIPTOR;
  if (!destination || !destination->fds || !out) return CPM_INVALID;
  if (old->open->type != CPM_FD_PIPE) return CPM_UNSUPPORTED;
  p = old->open->file;
  if (!same_runtime(&p->runtime, &destination->fds->runtime)) return CPM_INVALID;
  if (old->open->references == SIZE_MAX) return CPM_RANGE;
  r = unused(destination, minimum, &number);
  if (r) return r;
  d = allocate(destination, sizeof(*d));
  if (!d) return CPM_NOMEM;
  *d = (descriptor){NULL, old->open, number, cloexec ? CPM_FD_CLOEXEC : 0U};
  ++old->open->references;
  insert(destination, d); *out = number;
  return CPM_OK;
}
static int pipe_transfer(description *o, void *data, size_t size,
                          size_t *done, int writing) {
  pipe_state *p = o->file;
  unsigned char *bytes = data;
  int r;
  for (;;) {
    size_t available, count, index, i;
    if (writing && !p->readers) {
      if (p->runtime.broken_pipe) p->runtime.broken_pipe(p->runtime.opaque);
      return CPM_BROKEN_PIPE;
    }
    available = writing ? p->capacity - p->used : p->used;
    if (available && (!writing || size > CPM_PIPE_BUF || available >= size)) {
      count = size - *done;
      if (count > available) count = available;
      index = p->head;
      if (writing) {
        if (p->used >= p->capacity - index) index = p->used - (p->capacity - index);
        else index += p->used;
      }
      for (i = 0; i < count; ++i) {
        if (writing) p->data[index] = bytes[*done + i];
        else bytes[*done + i] = p->data[index];
        if (++index == p->capacity) index = 0;
      }
      if (writing) p->used += count;
      else { p->used -= count; p->head = index; }
      *done += count;
      pipe_notify(p);
      if (!writing || *done == size || (o->access & CPM_FD_NONBLOCK)) return CPM_OK;
      continue;
    }
    if (!writing && !p->writers) return CPM_OK;
    if (o->access & CPM_FD_NONBLOCK) return CPM_AGAIN;
    if (!p->runtime.wait) return CPM_UNSUPPORTED;
    r = p->runtime.wait(p->runtime.opaque, p);
    if (r) return r;
  }
}
int cpm_fd_poll(cpm_context *c, cpm_pollfd *items, size_t count, size_t *ready) {
  size_t i;
  if (!c || !c->fds || (!items && count) || !ready) return CPM_INVALID;
  *ready = 0;
  for (i = 0; i < count; ++i) {
    descriptor *d;
    unsigned events = 0;
    items[i].returned = 0;
    if (items[i].fd < 0) continue;
    d = find(c, items[i].fd);
    if (!d) events = CPM_POLL_INVALID;
    else if (d->open->type == CPM_FD_PIPE) {
      pipe_state *p = d->open->file;
      if (d->open->access & CPM_FD_READ) {
        if (p->used) events |= CPM_POLL_IN;
        if (!p->writers) events |= CPM_POLL_HUP;
      } else {
        if (!p->readers) events |= CPM_POLL_ERROR;
        if (p->used < p->capacity) events |= CPM_POLL_OUT;
      }
    } else if (d->open->type == CPM_FD_CHARACTER) {
      int available = 0, r;
      if ((items[i].events & CPM_POLL_IN) && (d->open->access & CPM_FD_READ)) {
        if(c->fds->tty)r=cpm_tty_ready(c->fds->tty,&available);
        else { if (!c->platform.console_ready) return CPM_UNSUPPORTED;
          r = c->platform.console_ready(c->platform.opaque, &available); }
        if (r) return r;
        if (available) events |= CPM_POLL_IN;
      }
      if (d->open->access & CPM_FD_WRITE) events |= CPM_POLL_OUT;
    } else events = CPM_POLL_IN | CPM_POLL_OUT;
    items[i].returned = events & (items[i].events | CPM_POLL_ERROR | CPM_POLL_HUP | CPM_POLL_INVALID);
    if (items[i].returned) ++*ready;
  }
  return CPM_OK;
}
int cpm_fd_poll_wait(cpm_context *c, cpm_pollfd *items, size_t count, size_t *ready) {
  int r;
  for (;;) {
    r = cpm_fd_poll(c, items, count, ready);
    if (r || *ready) return r;
    if (!c->fds->runtime.wait) return CPM_UNSUPPORTED;
    r = c->fds->runtime.wait(c->fds->runtime.opaque, &fd_events);
    if (r) return r;
  }
}
static int displacement(cpm_offset base, cpm_offset amount, int negative,
                        cpm_offset *out) {
  cpm_u32 carry;
  if (negative) {
    if (cpm_offset_compare(base, amount) < 0)
      return CPM_INVALID;
    carry = base.lo < amount.lo;
    out->lo = base.lo - amount.lo;
    out->hi = base.hi - amount.hi - carry;
  } else {
    out->lo = base.lo + amount.lo;
    carry = out->lo < base.lo;
    if (amount.hi > UINT32_MAX - base.hi ||
        carry > UINT32_MAX - base.hi - amount.hi)
      return CPM_RANGE;
    out->hi = base.hi + amount.hi + carry;
  }
  return out->hi > INT32_MAX ? CPM_RANGE : CPM_OK;
}
static int transfer(cpm_context *c, int fd, void *data, size_t size,
                    size_t *done, int writing) {
  descriptor *d = find(c, fd);
  description *o;
  cpm_offset amount = {0, 0}, end;
  cpm_platform *p;
  int r;
  if (!done)
    return CPM_INVALID;
  *done = 0;
  if (!d || !(d->open->access & (writing ? CPM_FD_WRITE : CPM_FD_READ)))
    return CPM_BAD_DESCRIPTOR;
  if (size && !data)
    return CPM_INVALID;
  if (!size)
    return CPM_OK;
  o = d->open;
  if (o->type == CPM_FD_PIPE) {
    if (o->references == SIZE_MAX) return CPM_RANGE;
    ++o->references; /* keep an in-flight call alive across other-thread close */
    r = pipe_transfer(o, data, size, done, writing);
    (void)release(c, o);
    return r;
  }
  if (o->type == CPM_FD_DIRECTORY_TYPE)
    return CPM_IS_DIRECTORY;
  p = &c->platform;
  if (o->type == CPM_FD_CHARACTER) {
    if(c->fds->tty)return writing?cpm_tty_write(c->fds->tty,data,size,done):cpm_tty_read(c->fds->tty,data,size,done,(o->access&CPM_FD_NONBLOCK)!=0);
    if (writing) {
      r = p->console_write ? p->console_write(p->opaque, data, size)
                           : CPM_UNSUPPORTED;
      if (!r)
        *done = size;
    } else {
      if (o->access & CPM_FD_NONBLOCK) {
        int ready = 0;
        r = p->console_ready ? p->console_ready(p->opaque, &ready) : CPM_UNSUPPORTED;
        if (r || !ready) return r ? r : CPM_AGAIN;
      }
      r = p->console_read ? p->console_read(p->opaque, data) : CPM_UNSUPPORTED;
      if (!r)
        *done = 1;
      if (r == CPM_END)
        r = CPM_OK;
    }
    return r;
  }
  if (writing && (o->access & CPM_FD_APPEND)) {
    cpm_offset after = o->position;
    if (!p->append)
      return CPM_UNSUPPORTED;
    r = p->append(cpm_filesystem(p), o->file, data, size, done, &after);
    if (*done > size) {
      *done = 0;
      return CPM_IO;
    }
    if (!r || *done) {
      if (after.hi > INT32_MAX)
        return CPM_RANGE;
      o->position = after;
    }
    return r;
  }
  amount.lo = (cpm_u32)size;
#if SIZE_MAX > UINT32_MAX
  amount.hi = (cpm_u32)(size >> 32);
#endif
  r = displacement(o->position, amount, 0, &end);
  if (r)
    return r;
  if (!p->seek || (writing ? !p->write : !p->read))
    return CPM_UNSUPPORTED;
  r = p->seek(cpm_filesystem(p), o->file, o->position);
  if (!r)
    r = writing ? p->write(cpm_filesystem(p), o->file, data, size, done)
                : p->read(cpm_filesystem(p), o->file, data, size, done);
  if (*done > size) {
    *done = 0;
    return CPM_IO;
  }
  amount.lo = (cpm_u32)*done;
#if SIZE_MAX > UINT32_MAX
  amount.hi = (cpm_u32)(*done >> 32);
#endif
  (void)displacement(o->position, amount, 0, &o->position);
  return r;
}
int cpm_fd_read(cpm_context *c, int fd, void *data, size_t size, size_t *done) {
  return transfer(c, fd, data, size, done, 0);
}
int cpm_fd_write(cpm_context *c, int fd, const void *data, size_t size,
                 size_t *done) {
  return transfer(c, fd, (void *)data, size, done, 1);
}
int cpm_fd_seek(cpm_context *c, int fd, cpm_offset magnitude, int negative,
                int origin, cpm_offset *result) {
  descriptor *d = find(c, fd);
  cpm_offset base = {0, 0}, next;
  int r = CPM_OK;
  if (!d)
    return CPM_BAD_DESCRIPTOR;
  if (!result)
    return CPM_INVALID;
  if (d->open->type != CPM_FD_REGULAR)
    return CPM_NOT_SEEKABLE;
  if (origin == CPM_FD_SEEK_CURRENT)
    base = d->open->position;
  else if (origin == CPM_FD_SEEK_END) {
    if (!c->platform.size)
      return CPM_UNSUPPORTED;
    r = c->platform.size(cpm_filesystem(&c->platform), d->open->file, &base);
  } else if (origin != CPM_FD_SEEK_SET)
    return CPM_INVALID;
  if (!r)
    r = displacement(base, magnitude, negative, &next);
  if (!r)
    r = c->platform.seek ? c->platform.seek(cpm_filesystem(&c->platform),
                                            d->open->file, next)
                         : CPM_UNSUPPORTED;
  if (!r) {
    d->open->position = next;
    *result = next;
  }
  return r;
}
int cpm_fd_truncate(cpm_context *c, int fd, cpm_offset length) {
  descriptor *d = find(c, fd);
  if (!d || !(d->open->access & CPM_FD_WRITE))
    return CPM_BAD_DESCRIPTOR;
  if (d->open->type != CPM_FD_REGULAR)
    return CPM_INVALID;
  if (length.hi > INT32_MAX)
    return CPM_RANGE;
  return c->platform.truncate
             ? c->platform.truncate(cpm_filesystem(&c->platform), d->open->file,
                                    length)
             : CPM_UNSUPPORTED;
}
int cpm_fd_stat(cpm_context *c, int fd, cpm_fd_info *info) {
  descriptor *d = find(c, fd);
  if (!d)
    return CPM_BAD_DESCRIPTOR;
  if (!info)
    return CPM_INVALID;
  *info = (cpm_fd_info){0};
  info->type = d->open->type;
  if (info->type == CPM_FD_PIPE) {
    pipe_state *p = d->open->file;
    info->status.mode = 0010000 | 0600;
    info->status.links = 1;
    info->status.inode = p->inode;
    info->status.uid = p->uid; info->status.gid = p->gid;
    info->status.device.hi = UINT32_MAX;
    info->status.device.lo = 2;
    return CPM_OK;
  }
  if (info->type == CPM_FD_CHARACTER) {
    info->status.mode = 0020000 | 0600;
    info->status.links = 1;
    return CPM_OK;
  }
  if (info->type == CPM_FD_DIRECTORY_TYPE)
    return cpm_posix_directory_stat(d->open->file, &info->status);
  return c->platform.file_status
             ? c->platform.file_status(cpm_filesystem(&c->platform),
                                       d->open->file, &info->status)
             : CPM_UNSUPPORTED;
}
int cpm_fd_isatty(cpm_context *c, int fd, int *result) {
  descriptor *d = find(c, fd);
  if (!d)
    return CPM_BAD_DESCRIPTOR;
  if (!result)
    return CPM_INVALID;
  *result = d->open->type == CPM_FD_CHARACTER;
  return CPM_OK;
}
int cpm_fd_flush(cpm_context *c, int fd) {
  descriptor *d = find(c, fd);
  if (!d)
    return CPM_BAD_DESCRIPTOR;
  if (d->open->type == CPM_FD_CHARACTER || d->open->type == CPM_FD_PIPE)
    return CPM_INVALID;
  if (d->open->type == CPM_FD_DIRECTORY_TYPE)
    return CPM_UNSUPPORTED;
  return c->platform.flush
             ? c->platform.flush(cpm_filesystem(&c->platform), d->open->file)
             : CPM_UNSUPPORTED;
}

int cpm_fd_set_tty(cpm_context *c,cpm_tty *tty) {
  int r=cpm_fd_initialize(c);if(r)return r;c->fds->tty=tty;return CPM_OK;
}
int cpm_fd_get_tty(cpm_context *c,int fd,cpm_tty **out) {
  descriptor *d=find(c,fd);
  if(!d)return CPM_BAD_DESCRIPTOR;
  if(!out)return CPM_INVALID;
  if(d->open->type!=CPM_FD_CHARACTER || !c->fds->tty)return CPM_UNSUPPORTED;
  *out=c->fds->tty;return CPM_OK;
}
