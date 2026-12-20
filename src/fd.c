/* SPDX-License-Identifier: GPL-3.0-only */
#include "cpm3x_fd.h"
#include "cpm3x_posix.h"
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
int cpm_fd_open(cpm_context *c, const char *path, unsigned flags,
                cpm_u32 creation_mode, int *out) {
  descriptor *d;
  description *o;
  cpm_file_info info;
  unsigned mode = 0;
  int r, number, created = 0;
  if (!c || !c->fds || !c->vfs || !path || !*path || !out ||
      (creation_mode & ~UINT32_C(0777)) ||
      !(flags & (CPM_FD_READ | CPM_FD_WRITE)) ||
      (flags & ~(63U | CPM_FD_APPEND)) ||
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
                     flags & (CPM_FD_READ | CPM_FD_WRITE | CPM_FD_APPEND),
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
      r = cpm_open(c, path, mode | CPM_WRITE | CPM_CREATE, &o->file);
    created = !r;
    if (r == CPM_EXISTS && !(flags & CPM_FD_EXCLUSIVE))
      r = cpm_open(c, path, mode, &o->file);
  } else if (!r) {
    r = cpm_open(c, path, mode, &o->file);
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
                     CPM_FD_READ | (flags & CPM_FD_APPEND),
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
  if (*flags & ~(unsigned)(CPM_FD_READ | CPM_FD_WRITE | CPM_FD_APPEND))
    return CPM_INVALID;
  if ((*flags & CPM_FD_APPEND) == (o->access & CPM_FD_APPEND))
    return CPM_OK;
  native = (*flags & CPM_FD_APPEND) ? CPM_APPEND : 0U;
  if (o->type == CPM_FD_REGULAR)
    r = c->platform.file_flags
            ? c->platform.file_flags(cpm_filesystem(&c->platform), o->file,
                                     &native, 1)
            : CPM_UNSUPPORTED;
  if (!r)
    o->access =
        (o->access & ~(unsigned)CPM_FD_APPEND) | (*flags & CPM_FD_APPEND);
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
  if (o->type == CPM_FD_DIRECTORY_TYPE)
    return CPM_IS_DIRECTORY;
  p = &c->platform;
  if (o->type == CPM_FD_CHARACTER) {
    if (writing) {
      r = p->console_write ? p->console_write(p->opaque, data, size)
                           : CPM_UNSUPPORTED;
      if (!r)
        *done = size;
    } else {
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
  if (d->open->type == CPM_FD_CHARACTER)
    return CPM_INVALID;
  if (d->open->type == CPM_FD_DIRECTORY_TYPE)
    return CPM_UNSUPPORTED;
  return c->platform.flush
             ? c->platform.flush(cpm_filesystem(&c->platform), d->open->file)
             : CPM_UNSUPPORTED;
}
