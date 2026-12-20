/* SPDX-License-Identifier: GPL-3.0-only */
#include "cpm3x_namespace.h"
#include "cpm3x_vfs.h"
#include "cpm3x_identity.h"
#include "cpm3x_posix.h"
#include "text.h"
typedef struct binding {
  struct binding *next;
  char *drive, *identity;
  cpm_platform backend;
} binding;
typedef struct mountpoint {
  struct mountpoint *next;
  char *path, *drive;
} mountpoint;
typedef struct handle {
  struct handle *next;
  cpm_platform *backend;
  void *native;
  char *path, *drive;
  unsigned mode;
  int directory;
} handle;
struct cpm_vfs {
  cpm_context *context;
  cpm_platform base;
  binding *bindings;
  mountpoint *mounts;
  handle *handles;
  char *root;
};
typedef struct {
  struct cpm_vfs *vfs;
  cpm_platform *backend;
  char *path, *drive, *identity;
  int readonly;
} route;
static int cwd_busy(cpm_context *, const char *);
static int v_open(void *, const char *, unsigned, void **);
static int v_remove(void *, const char *);
static int v_rename(void *, const char *, const char *);
static int v_info(void *, const char *, cpm_file_info *);
static int v_link_info(void *, const char *, cpm_file_info *);
static int v_mkdir(void *, const char *);
static int v_metadata(void *, const char *, const char *, void *, size_t *,
                      int);
static int v_attributes(void *, const char *, unsigned *, int);
static void free_route(route *r) {
  cpm_context *c = r->vfs->context;
  cpm_free(c, r->path);
  cpm_free(c, r->drive);
  cpm_free(c, r->identity);
  r->path = r->drive = r->identity = NULL;
}
static int duplicate(cpm_context *c, const char *text, char **out) {
  cpm_text result = {0};
  int r = cpm_text_string(c, &result, text);
  if (!r)
    *out = result.data;
  return r;
}
static int boundary(const char *prefix, const char *path) {
  size_t i = 0;
  while (prefix[i] && prefix[i] == path[i])
    ++i;
  return !prefix[i] &&
         (!path[i] || path[i] == '/' || (i && prefix[i - 1] == '/'));
}
static int native_boundary(const char *prefix, const char *path) {
  size_t i = 0;
  while (prefix[i] && prefix[i] != ':' && path[i] && path[i] != ':')
    ++i;
  if (prefix[i] != ':' || path[i] != ':')
    return 0;
  for (size_t j = 0; j < i; ++j) {
    unsigned a = (unsigned char)prefix[j], b = (unsigned char)path[j];
    if (a >= 'a' && a <= 'z')
      a -= 32;
    if (b >= 'a' && b <= 'z')
      b -= 32;
    if (a != b)
      return 0;
  }
  return boundary(prefix + i, path + i);
}
typedef struct {
  const char *wanted, *name, *root;
} mount_query;
static int find_mount(void *opaque, const char *name, const char *root) {
  mount_query *q = opaque;
  if (cpm_equal(q->wanted, name)) {
    q->name = name;
    q->root = root;
  }
  return CPM_OK;
}
static int query(cpm_context *c, const char *drive, mount_query *q) {
  q->wanted = drive;
  q->name = q->root = NULL;
  int r = cpm_visit_mounts(c, find_mount, q);
  return r ? r : q->name ? CPM_OK : CPM_NOT_FOUND;
}
static int split(cpm_context *c, const char *path, char **drive,
                 const char **suffix) {
  cpm_text text = {0};
  size_t n = 0;
  int r;
  *drive = NULL;
  while (path[n] && path[n] != ':' && path[n] != '/')
    ++n;
  if (!n || path[n] != ':' || path[n + 1] != '/')
    return CPM_INVALID;
  r = cpm_text_append(c, &text, path, n);
  if (r)
    return r;
  *drive = text.data;
  *suffix = path + n + 2;
  return CPM_OK;
}
static int route_path(struct cpm_vfs *v, const char *path, route *out) {
  cpm_context *c = v->context;
  cpm_text current = {0}, next = {0};
  mountpoint *m, *best;
  binding *b;
  mount_query q;
  const char *suffix;
  char *drive = NULL;
  size_t length;
  int r;
  *out = (route){0};
  out->vfs = v;
  r = cpm_text_string(c, &current, path);
  if (r)
    return r;
  for (unsigned hops = 0; !r; ++hops) {
    r = cpm_drive_writable(c, current.data);
    if (r == CPM_READ_ONLY) {
      out->readonly = 1;
      r = CPM_OK;
    }
    if (r)
      break;
    best = NULL;
    length = 0;
    for (m = v->mounts; m; m = m->next) {
      size_t n = cpm_strlen(m->path);
      if (n > length && native_boundary(m->path, current.data)) {
        best = m;
        length = n;
      }
    }
    if (!best)
      break;
    if (hops >= 40) {
      r = CPM_LOOP;
      break;
    }
    next.length = 0;
    r = cpm_text_string(c, &next, best->drive);
    if (!r)
      r = cpm_text_string(c, &next, ":/");
    suffix = current.data + length;
    while (*suffix == '/')
      ++suffix;
    if (!r)
      r = cpm_text_string(c, &next, suffix);
    if (!r) {
      cpm_text tmp = current;
      current = next;
      next = tmp;
    }
  }
  if (!r)
    r = split(c, current.data, &drive, &suffix);
  if (!r)
    r = query(c, drive, &q);
  if (!r) {
    out->backend = &v->base;
    out->drive = drive;
    drive = NULL;
    for (b = v->bindings; b; b = b->next)
      if (cpm_equal(b->drive, q.name)) {
        out->backend = &b->backend;
        break;
      }
    r = duplicate(c, b && b->identity ? b->identity : q.name, &out->identity);
    next.length = 0;
    if (!r)
      r = cpm_text_string(c, &next, q.root);
    if (!r && next.length && next.data[next.length - 1] != '/')
      r = cpm_text_string(c, &next, "/");
    if (!r)
      r = cpm_text_string(c, &next, suffix);
    if (!r) {
      out->path = next.data;
      next.data = NULL;
    }
  }
  cpm_free(c, drive);
  cpm_text_free(c, &current);
  cpm_text_free(c, &next);
  if (r)
    free_route(out);
  return r;
}
static int same_volume(const route *a, const route *b) {
  return a->backend->open == b->backend->open &&
         cpm_filesystem(a->backend) == cpm_filesystem(b->backend) &&
         cpm_equal(a->identity, b->identity);
}
int cpm_vfs_path(cpm_context *c, const char *input, char **out) {
  cpm_text name = {0}, text = {0};
  mount_query q;
  const char *drive = c->current_drive, *suffix = input;
  char *cwd = NULL;
  size_t n = 0;
  int r;
  if (!c || !c->vfs || !input || !out)
    return CPM_INVALID;
  *out = NULL;
  while (input[n] && input[n] != ':' && input[n] != '/')
    ++n;
  if (input[n] == ':') {
    r = cpm_text_append(c, &name, input, n);
    if (r)
      return r;
    drive = name.data;
    suffix = input + n + 1;
  }
  if (!drive) {
    cpm_text_free(c, &name);
    return CPM_NOT_FOUND;
  }
  r = query(c, drive, &q);
  if (!r)
    r = cpm_text_string(c, &text, q.name);
  if (!r)
    r = cpm_text_string(c, &text, ":/");
  if (!r && *suffix != '/') {
    if (c->user_area) {
      r = cpm_text_string(c, &text, ".cpm3x-users/");
      if (!r)
        r = cpm_text_string(c, &text, c->user_area);
      if (!r)
        r = cpm_text_string(c, &text, "/");
    }
    if (!r)
      r = cpm_getcwd(c, q.name, &cwd);
    if (!r) {
      const char *p = cwd;
      while (*p && *p != ':')
        ++p;
      if (*p)
        ++p;
      while (*p == '/')
        ++p;
      if (*p) {
        r = cpm_text_string(c, &text, p);
        if (!r)
          r = cpm_text_string(c, &text, "/");
      }
    }
  }
  while (*suffix == '/')
    ++suffix;
  if (!r)
    r = cpm_text_string(c, &text, suffix);
  cpm_free(c, cwd);
  cpm_text_free(c, &name);
  if (r)
    cpm_text_free(c, &text);
  else
    *out = text.data;
  return r;
}
static void parent(cpm_text *path, size_t floor) {
  if (path->length <= floor)
    return;
  while (path->length > floor && path->data[path->length - 1] != '/')
    --path->length;
  if (path->length > floor)
    --path->length;
  path->data[path->length] = 0;
}
static int route_status(route *r, cpm_file_status *st) {
  return r->backend->path_status ? r->backend->path_status(cpm_filesystem(r->backend), r->path, st) : CPM_UNSUPPORTED;
}
static int route_access(route *r, unsigned access) {
  cpm_file_status st;
  int result;
  if (!r->vfs->context->identity.euid) return CPM_OK;
  result = route_status(r, &st);
  return result ? result : cpm_identity_access(r->vfs->context, &st, access);
}
static int search_directory(struct cpm_vfs *v, const char *path) {
  route r = {0};
  int result;
  if (!v->context->identity.euid) return CPM_OK;
  result = route_path(v, path, &r);
  if (!result) result = route_access(&r, 1);
  if (r.vfs) free_route(&r);
  return result;
}
static int parent_status(struct cpm_vfs *v, const char *path, cpm_file_status *st) {
  cpm_text name = {0}; route r = {0}; size_t floor = 0;
  int result = cpm_text_string(v->context, &name, path);
  while (path[floor] && path[floor] != ':') ++floor;
  if (path[floor]) floor += 2;
  if (!result) {
    parent(&name, floor);
    result = route_path(v, name.data, &r);
  }
  if (!result) result = route_status(&r, st);
  if (r.vfs) free_route(&r);
  cpm_text_free(v->context, &name);
  return result;
}
static int mutation_access(struct cpm_vfs *v, const char *path, route *target, int exists) {
  cpm_file_status parent_st, st;
  cpm_context *c = v->context;
  int result;
  if (!c->identity.euid) return CPM_OK;
  result = parent_status(v, path, &parent_st);
  if (!result) result = cpm_identity_access(c, &parent_st, 3);
  if (!result && exists && (parent_st.mode & 01000) && parent_st.uid != c->identity.euid) {
    result = route_status(target, &st);
    if (!result && st.uid != c->identity.euid) result = CPM_PERMISSION;
  }
  return result;
}
static int owner_access(route *r) {
  cpm_file_status st;
  int result;
  if (!r->vfs->context->identity.euid) return CPM_OK;
  result = route_status(r, &st);
  if (!result && st.uid != r->vfs->context->identity.euid) result = CPM_PERMISSION;
  return result;
}
static int creation_owner(struct cpm_vfs *v, route *r, const char *path, int directory) {
  cpm_file_status parent_st;
  cpm_u32 gid = v->context->identity.egid;
  int result;
  if (!r->backend->ownership) return CPM_UNSUPPORTED;
  result = parent_status(v, path, &parent_st);
  if (result) return result;
  if (parent_st.mode & 02000) gid = parent_st.gid;
  result = r->backend->ownership(cpm_filesystem(r->backend), r->path, v->context->identity.euid, gid);
  if (!result && directory && (parent_st.mode & 02000)) {
    cpm_u32 mode;
    result = r->backend->permissions ? r->backend->permissions(cpm_filesystem(r->backend), r->path, &mode, 0) : CPM_UNSUPPORTED;
    if (!result) { mode |= 02000; result = r->backend->permissions(cpm_filesystem(r->backend), r->path, &mode, 1); }
  }
  return result;
}
static int read_target(route *r, cpm_text *target) {
  cpm_context *c = r->vfs->context;
  size_t n = 0;
  int result;
  if (!r->backend->readlink)
    return CPM_UNSUPPORTED;
  result = r->backend->readlink(cpm_filesystem(r->backend), r->path, NULL, &n);
  if (result != CPM_OK && result != CPM_RANGE)
    return result;
  if (!n || n == SIZE_MAX)
    return CPM_CORRUPT;
  target->data = c->platform.allocate(c->platform.opaque, n + 1);
  if (!target->data)
    return CPM_NOMEM;
  target->capacity = n + 1;
  result = r->backend->readlink(cpm_filesystem(r->backend), r->path,
                                target->data, &n);
  if (!result) {
    if (n >= target->capacity)
      return CPM_CORRUPT;
    for (size_t i = 0; i < n; ++i)
      if (!target->data[i])
        return CPM_CORRUPT;
    target->length = n;
    target->data[n] = 0;
  }
  return result;
}
static int lookup(struct cpm_vfs *v, const char *input, unsigned flags,
                  char **canonical, route *result, cpm_file_info *info) {
  cpm_context *c = v->context;
  cpm_text path = {0}, pending = {0}, target = {0}, combined = {0};
  char *raw = NULL, *drive = NULL;
  const char *suffix;
  size_t at = 0, start, n, floor;
  unsigned links = 0;
  int r;
  route candidate = {0};
  cpm_file_info found = {0};
  if (canonical)
    *canonical = NULL;
  r = cpm_vfs_path(c, input, &raw);
  if (r)
    return r;
restart:
  r = split(c, raw, &drive, &suffix);
  if (!r) {
    path.length = 0;
    r = cpm_text_string(c, &path, drive);
  }
  if (!r)
    r = cpm_text_string(c, &path, ":/");
  floor = path.length;
  if (!r) {
    pending.length = 0;
    r = cpm_text_string(c, &pending, suffix);
  }
  cpm_free(c, raw);
  raw = NULL;
  cpm_free(c, drive);
  drive = NULL;
  if (r)
    goto done;
  at = 0;
  while (!r) {
    while (pending.data[at] == '/')
      ++at;
    start = at;
    while (pending.data[at] && pending.data[at] != '/')
      ++at;
    n = at - start;
    if (!n)
      break;
    r = search_directory(v, path.data);
    if (r) break;
    if (n == 1 && pending.data[start] == '.')
      continue;
    if (n == 2 && pending.data[start] == '.' &&
        pending.data[start + 1] == '.') {
      size_t stop = v->root && native_boundary(v->root, path.data)
                        ? cpm_strlen(v->root)
                        : floor;
      if (stop < floor)
        stop = floor;
      parent(&path, stop);
      continue;
    }
    if (path.length > floor)
      r = cpm_text_string(c, &path, "/");
    if (!r)
      r = cpm_text_append(c, &path, pending.data + start, n);
    if (r)
      break;
    if (v->root && !native_boundary(v->root, path.data) &&
        !native_boundary(path.data, v->root)) {
      r = CPM_ACCESS;
      break;
    }
    r = route_path(v, path.data, &candidate);
    if (r)
      break;
    if (!candidate.backend->link_info) {
      r = CPM_UNSUPPORTED;
      break;
    }
    r = candidate.backend->link_info(cpm_filesystem(candidate.backend),
                                     candidate.path, &found);
    if (r == CPM_NOT_FOUND && !pending.data[at] && (flags & CPM_VFS_MISSING)) {
      r = CPM_OK;
      break;
    }
    if (r)
      break;
    if ((found.flags & CPM_INFO_SYMLINK) &&
        (!(flags & CPM_VFS_NOFOLLOW) || pending.data[at])) {
      if (++links > 40) {
        r = CPM_LOOP;
        break;
      }
      r = read_target(&candidate, &target);
      free_route(&candidate);
      if (r)
        break;
      combined.length = 0;
      if (target.data[0] == '/') {
        r = cpm_text_append(c, &combined, path.data, floor);
        if (!r)
          r = cpm_text_string(c, &combined, target.data + 1);
      } else {
        size_t colon = 0;
        while (target.data[colon] && target.data[colon] != ':' &&
               target.data[colon] != '/')
          ++colon;
        if (target.data[colon] == ':')
          r = cpm_text_string(c, &combined, target.data);
        else {
          parent(&path, floor);
          r = cpm_text_string(c, &combined, path.data);
          if (!r && combined.data[combined.length - 1] != '/')
            r = cpm_text_string(c, &combined, "/");
          if (!r)
            r = cpm_text_string(c, &combined, target.data);
        }
      }
      if (!r)
        r = cpm_text_string(c, &combined, pending.data + at);
      cpm_text_free(c, &target);
      if (!r) {
        r = cpm_vfs_path(c, combined.data, &raw);
        if (!r)
          goto restart;
      }
      break;
    }
    if (pending.data[at] && !(found.flags & CPM_INFO_DIRECTORY)) {
      r = CPM_NOT_DIRECTORY;
      break;
    }
    free_route(&candidate);
  }
  if (!r && v->root && !native_boundary(v->root, path.data))
    r = CPM_ACCESS;
  if (!r && !candidate.path) {
    r = route_path(v, path.data, &candidate);
    if (!r)
      r = candidate.backend->link_info
              ? candidate.backend->link_info(cpm_filesystem(candidate.backend),
                                             candidate.path, &found)
              : CPM_UNSUPPORTED;
  }
  if (!r && canonical)
    r = duplicate(c, path.data, canonical);
  if (!r && info)
    *info = found;
  if (!r && result) {
    *result = candidate;
    candidate.path = candidate.drive = candidate.identity = NULL;
  }
done:
  if (candidate.vfs)
    free_route(&candidate);
  cpm_free(c, raw);
  cpm_free(c, drive);
  cpm_text_free(c, &path);
  cpm_text_free(c, &pending);
  cpm_text_free(c, &target);
  cpm_text_free(c, &combined);
  return r;
}
int cpm_vfs_lookup(cpm_context *c, const char *path, unsigned flags,
                   char **out) {
  if (!c || !c->vfs || !path || !out || flags & ~3U)
    return CPM_INVALID;
  return lookup(c->vfs, path, flags, out, NULL, NULL);
}
static handle *valid(struct cpm_vfs *v, void *pointer, int directory) {
  handle *h;
  for (h = v->handles; h; h = h->next)
    if (h == pointer)
      return h->directory == directory ? h : NULL;
  return NULL;
}
static int close_handle(struct cpm_vfs *v, handle *h) {
  handle **slot = &v->handles;
  int r;
  while (*slot && *slot != h)
    slot = &(*slot)->next;
  if (!*slot)
    return CPM_INVALID;
  r = h->directory
          ? h->backend->directory_close(cpm_filesystem(h->backend), h->native)
          : h->backend->close(cpm_filesystem(h->backend), h->native);
  *slot = h->next;
  cpm_free(v->context, h->path);
  cpm_free(v->context, h->drive);
  cpm_free(v->context, h);
  return r;
}
static int make_handle(struct cpm_vfs *v, route *r, char *canonical,
                       int directory, unsigned mode, void **out) {
  cpm_context *c = v->context;
  handle *h = c->platform.allocate(c->platform.opaque, sizeof(*h));
  int status;
  if (!h)
    return CPM_NOMEM;
  *h = (handle){0};
  h->backend = r->backend;
  h->directory = directory;
  h->mode = mode;
  status = duplicate(c, r->drive, &h->drive);
  if (!status)
    status = directory ? ((mode & 0x8000U) && r->backend->directory_pin
                          ? r->backend->directory_pin(cpm_filesystem(r->backend), r->path, &h->native)
                          : r->backend->directory_open(cpm_filesystem(r->backend), r->path, &h->native))
                       : r->backend->open(cpm_filesystem(r->backend), r->path,
                                          mode & ~(unsigned)CPM_POSIX_OPEN, &h->native);
  if (status) {
    cpm_free(c, h->drive);
    cpm_free(c, h);
    return status;
  }
  h->path = canonical;
  h->next = v->handles;
  v->handles = h;
  *out = h;
  return CPM_OK;
}
static int internal_metadata(const char *path) {
  static const char name[] = ".cpm3x-meta/";
  for (size_t i = 0; path[i]; ++i)
    if (path[i] == '/') {
      size_t j = 0;
      while (name[j] && path[i + 1 + j] == name[j])
        ++j;
      if (!name[j])
        return 1;
    }
  return 0;
}
static int v_open(void *opaque, const char *path, unsigned mode, void **out) {
  struct cpm_vfs *v = opaque;
  route r = {0};
  char *canonical = NULL;
  unsigned flags = 0;
  int result, created = 0;
  cpm_file_info found;
  *out = NULL;
  result = lookup(v, path, mode & CPM_CREATE ? CPM_VFS_MISSING : 0, &canonical,
                  &r, NULL);
  if (!result && (!r.backend->open || !r.backend->close))
    result = CPM_UNSUPPORTED;
  if(!result && (mode&CPM_APPEND) && (!r.backend->append || !r.backend->file_flags)) result=CPM_UNSUPPORTED;
  if (!result && (mode & CPM_WRITE) && r.readonly)
    result = CPM_READ_ONLY;
  if (!result) {
    int exists = r.backend->link_info(cpm_filesystem(r.backend), r.path, &found);
    if (exists == CPM_NOT_FOUND && (mode & CPM_CREATE)) {
      created = 1;
      if (v->context->identity.euid && !r.backend->ownership) result = CPM_UNSUPPORTED;
      if (!result) result = mutation_access(v, canonical, &r, 0);
    } else if (exists) result = exists;
    else result = route_access(&r, ((mode & CPM_READ) ? 4U : 0U) | ((mode & CPM_WRITE) ? 2U : 0U));
  }
  if (!result && !(mode & CPM_POSIX_OPEN) && (mode & CPM_WRITE) && !internal_metadata(canonical)) {
    result = cpm_attributes(v->context, canonical, &flags, 0);
    if (result == CPM_NOT_FOUND)
      result = CPM_OK;
    if (!result && (flags & CPM_INFO_READONLY))
      result = CPM_READ_ONLY;
  }
  if (!result && !internal_metadata(canonical))
    result = cpm_authorize(v->context, canonical, (mode & CPM_WRITE) ? 2 : 1);
  if (!result)
    result = make_handle(v, &r, canonical, 0, mode, out);
  if (!result && created && r.backend->ownership) {
    result = creation_owner(v, &r, canonical, 0);
    if (result) { (void)close_handle(v, *out); *out = NULL; canonical = NULL; }
  }
  if (result)
    cpm_free(v->context, canonical);
  if (r.vfs)
    free_route(&r);
  return result;
}
static int v_read(void *opaque, void *file, void *data, size_t size,
                  size_t *done) {
  struct cpm_vfs *v = opaque;
  handle *h = valid(v, file, 0);
  if (!h || !done || (size && !data))
    return CPM_INVALID;
  *done = 0;
  if (!(h->mode & CPM_READ))
    return CPM_ACCESS;
  return h->backend->read ? h->backend->read(cpm_filesystem(h->backend),
                                             h->native, data, size, done)
                          : CPM_UNSUPPORTED;
}
static int v_write(void *opaque, void *file, const void *data, size_t size,
                   size_t *done) {
  struct cpm_vfs *v = opaque;
  handle *h = valid(v, file, 0);
  route r = {0};
  int result;
  if (!h || !done || (size && !data))
    return CPM_INVALID;
  *done = 0;
  if (!(h->mode & CPM_WRITE))
    return CPM_ACCESS;
  result = route_path(v, h->path, &r);
  if (!result && r.readonly)
    result = CPM_READ_ONLY;
  if (r.vfs)
    free_route(&r);
  if (result)
    return result;
  if(h->mode&CPM_APPEND) {
    cpm_offset after;
    return h->backend->append?h->backend->append(cpm_filesystem(h->backend),h->native,data,size,done,&after):CPM_UNSUPPORTED;
  }
  return h->backend->write ? h->backend->write(cpm_filesystem(h->backend),
                                               h->native, data, size, done)
                           : CPM_UNSUPPORTED;
}
static int v_append(void *opaque,void *file,const void *data,size_t size,size_t *done,cpm_offset *after) {
  struct cpm_vfs *v=opaque;handle *h=valid(v,file,0);route r={0};int result;
  if(!h || !done || !after || (size && !data)) return CPM_INVALID;
  *done=0;
  if(!(h->mode&CPM_WRITE) || !(h->mode&CPM_APPEND)) return CPM_ACCESS;
  result=route_path(v,h->path,&r);
  if(!result && r.readonly) result=CPM_READ_ONLY;
  if(r.vfs) free_route(&r);
  if(result) return result;
  return h->backend->append?h->backend->append(cpm_filesystem(h->backend),h->native,data,size,done,after):CPM_UNSUPPORTED;
}
static int v_file_flags(void *opaque,void *file,unsigned *flags,int set) {
  handle *h=valid(opaque,file,0);int r;
  if(!h || !flags) return CPM_INVALID;
  if(set && (*flags&CPM_APPEND) && !h->backend->append) return CPM_UNSUPPORTED;
  r=h->backend->file_flags?h->backend->file_flags(cpm_filesystem(h->backend),h->native,flags,set):CPM_UNSUPPORTED;
  if(!r && set) h->mode=(h->mode&~(unsigned)CPM_APPEND)|(*flags&CPM_APPEND);
  return r;
}
static int v_seek(void *opaque, void *file, cpm_offset position) {
  handle *h = valid(opaque, file, 0);
  if (!h)
    return CPM_INVALID;
  return h->backend->seek
             ? h->backend->seek(cpm_filesystem(h->backend), h->native, position)
             : CPM_UNSUPPORTED;
}
static int v_size(void *opaque, void *file, cpm_offset *size) {
  handle *h = valid(opaque, file, 0);
  if (!h || !size)
    return CPM_INVALID;
  return h->backend->size
             ? h->backend->size(cpm_filesystem(h->backend), h->native, size)
             : CPM_UNSUPPORTED;
}
static int v_path_status(void *opaque, const char *path, cpm_file_status *out) {
  struct cpm_vfs *v = opaque;
  route r = {0};
  int result;
  if (!out) return CPM_INVALID;
  result = lookup(v, path, CPM_VFS_NOFOLLOW, NULL, &r, NULL);
  if (!result)
    result = r.backend->path_status
                 ? r.backend->path_status(cpm_filesystem(r.backend), r.path, out)
                 : CPM_UNSUPPORTED;
  if (r.vfs) free_route(&r);
  return result;
}
static int v_dir_rewind(void *opaque, void *directory) {
  handle *h=valid(opaque,directory,1);
  if(!h) return CPM_INVALID;
  return h->backend->directory_rewind
    ? h->backend->directory_rewind(cpm_filesystem(h->backend),h->native):CPM_UNSUPPORTED;
}
static int v_dir_status(void *opaque, void *directory, cpm_file_status *out) {
  handle *h=valid(opaque,directory,1);
  if(!h || !out) return CPM_INVALID;
  return h->backend->directory_status
    ? h->backend->directory_status(cpm_filesystem(h->backend),h->native,out):CPM_UNSUPPORTED;
}
static int v_file_status(void *opaque, void *file, cpm_file_status *out) {
  handle *h = valid(opaque, file, 0);
  if (!h || !out) return CPM_INVALID;
  return h->backend->file_status
             ? h->backend->file_status(cpm_filesystem(h->backend), h->native, out)
             : CPM_UNSUPPORTED;
}
static int v_close(void *opaque, void *file) {
  handle *h = valid(opaque, file, 0);
  return h ? close_handle(opaque, h) : CPM_INVALID;
}
static int v_truncate(void *opaque, void *file, cpm_offset size) {
  struct cpm_vfs *v = opaque;
  handle *h = valid(v, file, 0);
  route r = {0};
  int result;
  if (!h)
    return CPM_INVALID;
  if (!(h->mode & CPM_WRITE))
    return CPM_ACCESS;
  result = route_path(v, h->path, &r);
  if (!result && r.readonly)
    result = CPM_READ_ONLY;
  if (r.vfs)
    free_route(&r);
  if (result)
    return result;
  return h->backend->truncate
             ? h->backend->truncate(cpm_filesystem(h->backend), h->native, size)
             : CPM_UNSUPPORTED;
}
static int v_info(void *opaque, const char *path, cpm_file_info *info) {
  return info ? lookup(opaque, path, 0, NULL, NULL, info) : CPM_INVALID;
}
static int v_link_info(void *opaque, const char *path, cpm_file_info *info) {
  return info ? lookup(opaque, path, CPM_VFS_NOFOLLOW, NULL, NULL, info)
              : CPM_INVALID;
}
static int v_mkdir(void *opaque, const char *path) {
  struct cpm_vfs *v = opaque;
  route r = {0}; char *canonical = NULL;
  cpm_file_info info; int created = 0;
  int result = lookup(v, path, CPM_VFS_MISSING, &canonical, &r, NULL);
  if (!result && r.readonly) result = CPM_READ_ONLY;
  if (!result) {
    result = r.backend->link_info(cpm_filesystem(r.backend), r.path, &info);
    if (!result) result = (info.flags & CPM_INFO_DIRECTORY) ? CPM_OK : CPM_EXISTS;
    else if (result == CPM_NOT_FOUND) {
      result = v->context->identity.euid && !r.backend->ownership ? CPM_UNSUPPORTED : CPM_OK;
      if (!result) result = mutation_access(v, canonical, &r, 0);
      if (!result) result = r.backend->make_directory
        ? r.backend->make_directory(cpm_filesystem(r.backend), r.path) : CPM_UNSUPPORTED;
      created = !result;
    }
  }
  if (!result && created && r.backend->ownership) result = creation_owner(v, &r, canonical, 1);
  cpm_free(v->context, canonical);
  if (r.vfs) free_route(&r);
  return result;
}
static int v_dir_open(void *opaque, const char *path, void **out) {
  struct cpm_vfs *v = opaque;
  route r = {0};
  char *canonical = NULL;
  cpm_file_info info;
  int result;
  *out = NULL;
  result = lookup(v, path, 0, &canonical, &r, &info);
  if (!result && !(info.flags & CPM_INFO_DIRECTORY))
    result = CPM_NOT_DIRECTORY;
  if (!result && (!r.backend->directory_open || !r.backend->directory_close))
    result = CPM_UNSUPPORTED;
  if (!result) result = route_access(&r, 4);
  if (!result)
    result = make_handle(v, &r, canonical, 1, 0, out);
  if (result)
    cpm_free(v->context, canonical);
  if (r.vfs)
    free_route(&r);
  return result;
}
int cpm_vfs_pin_directory(cpm_context *c, const char *path, void **out) {
  route r = {0}; char *canonical = NULL; cpm_file_info info;
  int result;
  if (!c || !c->vfs || !out) return CPM_INVALID;
  *out = NULL;
  result = lookup(c->vfs, path, 0, &canonical, &r, &info);
  if (!result && !(info.flags & CPM_INFO_DIRECTORY)) result = CPM_NOT_DIRECTORY;
  if (!result) result = route_access(&r, 1);
  if (!result && ((!r.backend->directory_pin && !r.backend->directory_open) || !r.backend->directory_close)) result = CPM_UNSUPPORTED;
  if (!result) result = make_handle(c->vfs, &r, canonical, 1, 0x8000U, out);
  if (result) cpm_free(c, canonical);
  if (r.vfs) free_route(&r);
  return result;
}
static int v_dir_pin(void *opaque, const char *path, void **out) {
  return cpm_vfs_pin_directory(((struct cpm_vfs *)opaque)->context, path, out);
}
static int v_dir_next(void *opaque, void *dir, const char **name) {
  handle *h = valid(opaque, dir, 1);
  if (!h || !name)
    return CPM_INVALID;
  if (h->mode & 0x8000U) return CPM_ACCESS;
  return h->backend->directory_next
             ? h->backend->directory_next(cpm_filesystem(h->backend), h->native,
                                          name)
             : CPM_UNSUPPORTED;
}
static int v_dir_close(void *opaque, void *dir) {
  handle *h = valid(opaque, dir, 1);
  return h ? close_handle(opaque, h) : CPM_INVALID;
}
static int v_flush(void *opaque, void *file) {
  struct cpm_vfs *v = opaque;
  handle *h;
  binding *b;
  int r = CPM_OK, next;
  if (file) {
    h = valid(v, file, 0);
    if (!h)
      return CPM_INVALID;
    return h->backend->flush
               ? h->backend->flush(cpm_filesystem(h->backend), h->native)
               : CPM_UNSUPPORTED;
  }
  if (v->base.flush)
    r = v->base.flush(cpm_filesystem(&v->base), NULL);
  for (b = v->bindings; b; b = b->next)
    if (b->backend.flush) {
      next = b->backend.flush(cpm_filesystem(&b->backend), NULL);
      if (!r)
        r = next;
    }
  return r;
}
static int v_disk(void *opaque, const char *path, cpm_disk_info *info) {
  route r = {0};
  int result = lookup(opaque, path, 0, NULL, &r, NULL);
  if (!result)
    result = r.backend->disk_info
                 ? r.backend->disk_info(cpm_filesystem(r.backend), r.path, info)
                 : CPM_UNSUPPORTED;
  if (r.vfs)
    free_route(&r);
  return result;
}
static int v_metadata(void *opaque, const char *path, const char *key,
                      void *data, size_t *size, int set) {
  route r = {0};
  int result = lookup(opaque, path, 0, NULL, &r, NULL);
  if (!result && set && r.readonly)
    result = CPM_READ_ONLY;
  if (!result && set) result = owner_access(&r);
  if (!result)
    result = r.backend->metadata
                 ? r.backend->metadata(cpm_filesystem(r.backend), r.path, key,
                                       data, size, set)
                 : CPM_UNSUPPORTED;
  if (r.vfs)
    free_route(&r);
  return result;
}
static int v_attributes(void *opaque, const char *path, unsigned *flags,
                        int set) {
  route r = {0};
  int result = lookup(opaque, path, 0, NULL, &r, NULL);
  if (!result && set && r.readonly)
    result = CPM_READ_ONLY;
  if (!result && set) result = owner_access(&r);
  if (!result)
    result = r.backend->attributes
                 ? r.backend->attributes(cpm_filesystem(r.backend), r.path,
                                         flags, set)
                 : CPM_UNSUPPORTED;
  if (r.vfs)
    free_route(&r);
  return result;
}
static int v_timestamps(void *opaque, const char *path, cpm_time times[3],
                        int set) {
  route r = {0};
  int result = lookup(opaque, path, 0, NULL, &r, NULL);
  if (!result && set && r.readonly)
    result = CPM_READ_ONLY;
  if (!result && set) result = owner_access(&r);
  if (!result)
    result = r.backend->timestamps
                 ? r.backend->timestamps(cpm_filesystem(r.backend), r.path,
                                         times, set)
                 : CPM_UNSUPPORTED;
  if (r.vfs)
    free_route(&r);
  return result;
}
static int v_permissions(void *opaque, const char *path, cpm_u32 *bits,
                         int set) {
  route r = {0};
  int result = lookup(opaque, path, 0, NULL, &r, NULL);
  if (!result && set && r.readonly)
    result = CPM_READ_ONLY;
  if (!result && set) result = owner_access(&r);
  if (!result)
    result = r.backend->permissions
                 ? r.backend->permissions(cpm_filesystem(r.backend), r.path,
                                          bits, set)
                 : CPM_UNSUPPORTED;
  if (r.vfs)
    free_route(&r);
  return result;
}
static int v_ownership(void *opaque, const char *path, cpm_u32 uid, cpm_u32 gid) {
  struct cpm_vfs *v = opaque;
  route r = {0}; cpm_file_status st;
  int result = lookup(v, path, CPM_VFS_NOFOLLOW, NULL, &r, NULL);
  if (!result && r.readonly) result = CPM_READ_ONLY;
  if (!result && v->context->identity.euid) {
    result = route_status(&r, &st);
    if (!result && (st.uid != v->context->identity.euid ||
        (uid != CPM_ID_KEEP && uid != st.uid) ||
        (gid != CPM_ID_KEEP && !cpm_identity_in_group(v->context, gid)))) result = CPM_PERMISSION;
  }
  if (!result) result = r.backend->ownership
    ? r.backend->ownership(cpm_filesystem(r.backend), r.path, uid, gid) : CPM_UNSUPPORTED;
  if (r.vfs) free_route(&r);
  return result;
}
static int current_route(struct cpm_vfs *v, route *r) {
  cpm_text path = {0};
  int result = cpm_text_string(
      v->context, &path,
      v->context->current_drive ? v->context->current_drive : "");
  if (!result)
    result = cpm_text_string(v->context, &path, ":/");
  if (!result)
    result = lookup(v, path.data, 0, NULL, r, NULL);
  cpm_text_free(v->context, &path);
  return result;
}
static int v_cache(void *opaque, size_t *count, int set) {
  route r = {0};
  int result = current_route(opaque, &r);
  if (!result)
    result =
        r.backend->cache_configure
            ? r.backend->cache_configure(cpm_filesystem(r.backend), count, set)
            : CPM_UNSUPPORTED;
  if (r.vfs)
    free_route(&r);
  return result;
}
static int v_allocation(void *opaque, cpm_allocation_request *request) {
  route r = {0};
  int result = current_route(opaque, &r);
  if (!result)
    result = r.backend->allocation_map
                 ? r.backend->allocation_map(cpm_filesystem(r.backend), request)
                 : CPM_UNSUPPORTED;
  if (r.vfs)
    free_route(&r);
  return result;
}
static int v_execute(void *opaque, const cpm_context *c, const char *path,
                     int argc, const char *const *argv, int *code) {
  struct cpm_vfs *v=c?c->vfs:NULL;
  (void)opaque;
  if (!v || !v->base.execute_with_namespace || !v->base.execute) return CPM_UNSUPPORTED;
  return v->base.execute(v->base.opaque,c,path,argc,argv,code);
}
static int is_mount_root(struct cpm_vfs *v, const char *path) {
  mountpoint *m;
  const char *p = path;
  while (*p && *p != ':')
    ++p;
  if (p[0] == ':' && p[1] == '/' && !p[2])
    return 1;
  for (m = v->mounts; m; m = m->next)
    if (native_boundary(m->path, path) &&
        cpm_strlen(m->path) == cpm_strlen(path))
      return 1;
  return v->root && cpm_equal(v->root, path);
}
static int directory_pinned(struct cpm_vfs *v,route *r) {
  cpm_file_status target,current;handle *h;int result;
  for(h=v->handles;h;h=h->next) {
    if(!h->directory || h->backend->directory_status!=r->backend->directory_status ||
       cpm_filesystem(h->backend)!=cpm_filesystem(r->backend)) continue;
    if(!r->backend->path_status || !h->backend->directory_status) return CPM_BUSY;
    result=r->backend->path_status(cpm_filesystem(r->backend),r->path,&target);
    if(!result) result=h->backend->directory_status(cpm_filesystem(h->backend),h->native,&current);
    if(result) return result;
    if(!cpm_offset_compare(target.device,current.device) && !cpm_offset_compare(target.inode,current.inode)) return CPM_BUSY;
  }
  return CPM_OK;
}
static int remove_node(cpm_context *c, const char *path,int directory_only) {
  struct cpm_vfs *v = c->vfs;
  route r = {0};
  char *canonical = NULL;
  cpm_file_info info;
  int result;
  if (!v || !path)
    return CPM_INVALID;
  result = lookup(v, path, CPM_VFS_NOFOLLOW, &canonical, &r, &info);
  if(!result && directory_only > 0 && !(info.flags&CPM_INFO_DIRECTORY)) result=CPM_NOT_DIRECTORY;
  if (!result && directory_only < 0 && (info.flags & CPM_INFO_DIRECTORY))
    result = CPM_IS_DIRECTORY;
  if (!result && is_mount_root(v, canonical))
    result = CPM_BUSY;
  if (!result && (info.flags & CPM_INFO_DIRECTORY))
    result = cwd_busy(c, canonical);
  if (!result && (info.flags & CPM_INFO_DIRECTORY))
    result = directory_pinned(v,&r);
  if (!result && r.readonly)
    result = CPM_READ_ONLY;
  if (!result) result = mutation_access(v, canonical, &r, 1);
  if (!result && !(info.flags & CPM_INFO_SYMLINK) &&
      !internal_metadata(canonical)) {
    unsigned flags = 0;
    result = cpm_attributes(c, canonical, &flags, 0);
    if (!result && directory_only == 0 && (flags & CPM_INFO_READONLY))
      result = CPM_READ_ONLY;
    if (!result)
      result = cpm_authorize(c, canonical, 4);
  }
  if(!result && directory_only < 0)
    result=r.backend->remove_file
      ?r.backend->remove_file(cpm_filesystem(r.backend),r.path):CPM_UNSUPPORTED;
  else if(!result && directory_only > 0)
    result=r.backend->remove_directory
      ?r.backend->remove_directory(cpm_filesystem(r.backend),r.path):CPM_UNSUPPORTED;
  else if (!result)
    result = r.backend->remove
                 ? r.backend->remove(cpm_filesystem(r.backend), r.path)
                 : CPM_UNSUPPORTED;
  if (!result && !internal_metadata(canonical)) {
    void cpm_metadata_forget(cpm_context *, const char *);
    cpm_metadata_forget(c, canonical);
  }
  cpm_free(c, canonical);
  if (r.vfs)
    free_route(&r);
  return result;
}
int cpm_vfs_remove(cpm_context *c,const char *path) { return remove_node(c,path,0); }
int cpm_vfs_rmdir(cpm_context *c,const char *path) { return remove_node(c,path,1); }
int cpm_vfs_unlink(cpm_context *c,const char *path) { return remove_node(c,path,-1); }
static int v_unlink(void *opaque,const char *path) {
  return cpm_vfs_unlink(((struct cpm_vfs *)opaque)->context,path);
}
static int v_rmdir(void *opaque,const char *path) {
  return cpm_vfs_rmdir(((struct cpm_vfs *)opaque)->context,path);
}
static int v_remove(void *opaque, const char *path) {
  return cpm_vfs_remove(((struct cpm_vfs *)opaque)->context, path);
}
int cpm_vfs_rename(cpm_context *c, const char *from, const char *to) {
  struct cpm_vfs *v = c->vfs;
  route a = {0}, b = {0};
  char *source = NULL, *target = NULL;
  cpm_file_info info;
  int result;
  if (!v || !from || !to)
    return CPM_INVALID;
  result = lookup(v, from, CPM_VFS_NOFOLLOW, &source, &a, &info);
  if (!result)
    result =
        lookup(v, to, CPM_VFS_NOFOLLOW | CPM_VFS_MISSING, &target, &b, NULL);
  if (!result && (is_mount_root(v, source) || is_mount_root(v, target)))
    result = CPM_BUSY;
  if (!result && !same_volume(&a, &b))
    result = CPM_CROSS_DEVICE;
  if (!result && (a.readonly || b.readonly))
    result = CPM_READ_ONLY;
  if (!result) result = mutation_access(v, source, &a, 1);
  if (!result) result = mutation_access(v, target, &b, 0);
  if (!result && (info.flags & CPM_INFO_DIRECTORY))
    result = cwd_busy(c, source);
  if (!result && !(info.flags & CPM_INFO_SYMLINK) &&
      !internal_metadata(source)) {
    unsigned flags = 0;
    result = cpm_attributes(c, source, &flags, 0);
    if (!result && (flags & CPM_INFO_READONLY))
      result = CPM_READ_ONLY;
    if (!result)
      result = cpm_authorize(c, source, 4);
  }
  if (!result) {
    cpm_file_info existing;
    result = b.backend->link_info(cpm_filesystem(b.backend), b.path, &existing);
    if (!result)
      result = CPM_EXISTS;
    else if (result == CPM_NOT_FOUND)
      result = CPM_OK;
  }
  if (!result)
    result = a.backend->rename
                 ? a.backend->rename(cpm_filesystem(a.backend), a.path, b.path)
                 : CPM_UNSUPPORTED;
  if (!result && !internal_metadata(source) && !internal_metadata(target)) {
    int cpm_metadata_move(cpm_context *, const char *, const char *);
    result = cpm_metadata_move(c, source, target);
  }
  cpm_free(c, source);
  cpm_free(c, target);
  if (a.vfs)
    free_route(&a);
  if (b.vfs)
    free_route(&b);
  return result;
}
static int v_rename(void *opaque, const char *from, const char *to) {
  return cpm_vfs_rename(((struct cpm_vfs *)opaque)->context, from, to);
}
int cpm_vfs_rename_replace(cpm_context *c, const char *from, const char *to) {
  route a = {0}, b = {0};
  char *source = NULL, *target = NULL;
  cpm_file_info info, existing = {{0, 0}, 0};
  cpm_file_status sa, sb;
  int result, present = 0;
  if (!c || !c->vfs || !from || !to) return CPM_INVALID;
  result = lookup(c->vfs, from, CPM_VFS_NOFOLLOW, &source, &a, &info);
  if (!result) result = lookup(c->vfs, to, CPM_VFS_NOFOLLOW | CPM_VFS_MISSING, &target, &b, NULL);
  if (!result && !same_volume(&a, &b)) result = CPM_CROSS_DEVICE;
  if (!result && (a.readonly || b.readonly)) result = CPM_READ_ONLY;
  if (!result) {
    result = b.backend->link_info(cpm_filesystem(b.backend), b.path, &existing);
    if (!result) present = 1;
    else if (result == CPM_NOT_FOUND) result = CPM_OK;
  }
  if (!result && present && !!(info.flags & CPM_INFO_DIRECTORY) != !!(existing.flags & CPM_INFO_DIRECTORY))
    result = (info.flags & CPM_INFO_DIRECTORY) ? CPM_NOT_DIRECTORY : CPM_IS_DIRECTORY;
  if (!result && present && a.backend->path_status && b.backend->path_status) {
    result = a.backend->path_status(cpm_filesystem(a.backend), a.path, &sa);
    if (!result) result = b.backend->path_status(cpm_filesystem(b.backend), b.path, &sb);
    if (!result && !cpm_offset_compare(sa.inode, sb.inode) && !cpm_offset_compare(sa.device, sb.device)) goto out;
  }
  if (!result) result = mutation_access(c->vfs, source, &a, 1);
  if (!result) result = mutation_access(c->vfs, target, &b, present);
  if (!result && (is_mount_root(c->vfs, source) || is_mount_root(c->vfs, target))) result = CPM_BUSY;
  if (!result && (info.flags & CPM_INFO_DIRECTORY)) result = cwd_busy(c, source);
  if (!result && present && (existing.flags & CPM_INFO_DIRECTORY)) result = cwd_busy(c, target);
  if (!result && !(info.flags & CPM_INFO_SYMLINK) && !internal_metadata(source)) result = cpm_authorize(c, source, 4);
  if (!result && present && !(existing.flags & CPM_INFO_SYMLINK) && !internal_metadata(target)) result = cpm_authorize(c, target, 4);
  if (!result) {
    int sidecar;
    int cpm_metadata_has_sidecar(cpm_context *, const char *, int *);
    result = cpm_metadata_has_sidecar(c, source, &sidecar);
    if (!result && sidecar) result = CPM_UNSUPPORTED;
    if (!result) result = cpm_metadata_has_sidecar(c, target, &sidecar);
    if (!result && sidecar) result = CPM_UNSUPPORTED;
  }
  if (!result) result = a.backend->rename_replace
    ? a.backend->rename_replace(cpm_filesystem(a.backend), a.path, b.path) : CPM_UNSUPPORTED;
out:
  cpm_free(c, source); cpm_free(c, target);
  if (a.vfs) free_route(&a);
  if (b.vfs) free_route(&b);
  return result;
}
static int v_rename_replace(void *opaque, const char *source, const char *target) {
  return cpm_vfs_rename_replace(((struct cpm_vfs *)opaque)->context, source, target);
}
int cpm_vfs_symlink(cpm_context *c, const char *target, const char *path) {
  route r = {0};
  cpm_file_info info;
  int result;
  char *canonical = NULL;
  if (!c || !c->vfs || !target || !*target || !path)
    return CPM_INVALID;
  result =
      lookup(c->vfs, path, CPM_VFS_NOFOLLOW | CPM_VFS_MISSING, &canonical, &r, NULL);
  if (!result && r.readonly)
    result = CPM_READ_ONLY;
  if (!result) {
    result = r.backend->link_info(cpm_filesystem(r.backend), r.path, &info);
    if (!result)
      result = CPM_EXISTS;
    else if (result == CPM_NOT_FOUND)
      result = CPM_OK;
  }
  if (!result && c->identity.euid && !r.backend->ownership) result = CPM_UNSUPPORTED;
  if (!result) result = mutation_access(c->vfs, canonical, &r, 0);
  if (!result)
    result = r.backend->symlink
                 ? r.backend->symlink(cpm_filesystem(r.backend), target, r.path)
                 : CPM_UNSUPPORTED;
  if (!result && r.backend->ownership) result = creation_owner(c->vfs, &r, canonical, 0);
  cpm_free(c, canonical);
  if (r.vfs)
    free_route(&r);
  return result;
}
int cpm_vfs_readlink(cpm_context *c, const char *path, char **target) {
  route r = {0};
  cpm_file_info info;
  cpm_text text = {0};
  int result;
  if (!c || !c->vfs || !path || !target)
    return CPM_INVALID;
  *target = NULL;
  result = lookup(c->vfs, path, CPM_VFS_NOFOLLOW, NULL, &r, &info);
  if (!result && !(info.flags & CPM_INFO_SYMLINK))
    result = CPM_INVALID;
  if (!result)
    result = read_target(&r, &text);
  if (!result)
    *target = text.data;
  else
    cpm_text_free(c, &text);
  if (r.vfs)
    free_route(&r);
  return result;
}
int cpm_vfs_link(cpm_context *c, const char *existing, const char *new_name) {
  route a = {0}, b = {0};
  cpm_file_info info;
  int result;
  char *canonical = NULL;
  if (!c || !c->vfs || !existing || !new_name)
    return CPM_INVALID;
  result = lookup(c->vfs, existing, CPM_VFS_NOFOLLOW, NULL, &a, &info);
  if (!result && (info.flags & CPM_INFO_DIRECTORY))
    result = CPM_ACCESS;
  if (!result)
    result = lookup(c->vfs, new_name, CPM_VFS_NOFOLLOW | CPM_VFS_MISSING, &canonical,
                    &b, NULL);
  if (!result && !same_volume(&a, &b))
    result = CPM_CROSS_DEVICE;
  if (!result && b.readonly)
    result = CPM_READ_ONLY;
  if (!result) {
    cpm_u8 password[33];
    size_t size = sizeof(password);
    /* Filename sidecars cannot maintain inode-wide metadata for hard links. */
    result =
        a.backend->metadata
            ? a.backend->metadata(cpm_filesystem(a.backend), a.path,
                                  "user.cpm3x.password", password, &size, 0)
            : CPM_UNSUPPORTED;
    if (result == CPM_NOT_FOUND)
      result = CPM_OK;
    else if (!result && size != sizeof(password))
      result = CPM_CORRUPT;
  }
  if (!result) {
    result = b.backend->link_info(cpm_filesystem(b.backend), b.path, &info);
    if (!result)
      result = CPM_EXISTS;
    else if (result == CPM_NOT_FOUND)
      result = CPM_OK;
  }
  if (!result) result = mutation_access(c->vfs, canonical, &b, 0);
  if (!result)
    result = a.backend->link
                 ? a.backend->link(cpm_filesystem(a.backend), a.path, b.path)
                 : CPM_UNSUPPORTED;
  cpm_free(c, canonical);
  if (a.vfs)
    free_route(&a);
  if (b.vfs)
    free_route(&b);
  return result;
}
typedef struct {
  cpm_context *context;
  const char *path;
  int busy;
} cwd_check;
static int check_cwd(void *opaque, const char *name, const char *root) {
  cwd_check *check = opaque;
  char *cwd = NULL;
  int r = cpm_getcwd(check->context, name, &cwd);
  (void)root;
  if (!r && native_boundary(check->path, cwd))
    check->busy = 1;
  cpm_free(check->context, cwd);
  return r;
}
static int cwd_busy(cpm_context *c, const char *path) {
  cwd_check check = {c, path, 0};
  int r = cpm_visit_mounts(c, check_cwd, &check);
  return r ? r : check.busy ? CPM_BUSY : cpm_posix_path_busy(c,path);
}
int cpm_vfs_mount_check(cpm_context *c, const char *drive) {
  handle *h;
  if (!c->vfs)
    return CPM_OK;
  for (h = c->vfs->handles; h; h = h->next)
    if (cpm_equal(h->drive, drive))
      return CPM_BUSY;
  return CPM_OK;
}
int cpm_vfs_bind(cpm_context *c, const char *drive, const cpm_platform *backend,
                 const char *identity) {
  struct cpm_vfs *v;
  binding *b, *created = NULL;
  mount_query q;
  char *name = NULL, *id = NULL;
  int result;
  if (!c || !(v = c->vfs) || !drive || !backend || !backend->link_info ||
      backend->open == v_open)
    return CPM_INVALID;
  result = cpm_vfs_mount_check(c, drive);
  if (result)
    return result;
  result = query(c, drive, &q);
  if (result)
    return result;
  result = duplicate(c, q.name, &name);
  if (!result && identity)
    result = duplicate(c, identity, &id);
  if (result)
    goto done;
  for (b = v->bindings; b; b = b->next)
    if (cpm_equal(b->drive, drive))
      break;
  if (!b) {
    created = c->platform.allocate(c->platform.opaque, sizeof(*created));
    if (!created) {
      result = CPM_NOMEM;
      goto done;
    }
    *created = (binding){0};
    b = created;
  }
  cpm_free(c, b->drive);
  cpm_free(c, b->identity);
  b->drive = name;
  b->identity = id;
  b->backend = *backend;
  name = id = NULL;
  if (created) {
    b->next = v->bindings;
    v->bindings = b;
  }
done:
  cpm_free(c, name);
  cpm_free(c, id);
  return result;
}
int cpm_vfs_mount_at(cpm_context *c, const char *path, const char *drive) {
  struct cpm_vfs *v;
  route source = {0};
  cpm_file_info info;
  mount_query q;
  mountpoint *m;
  char *canonical = NULL, *name = NULL;
  int result;
  if (!c || !(v = c->vfs) || !path || !drive)
    return CPM_INVALID;
  result = query(c, drive, &q);
  if (result)
    return result;
  result = lookup(v, path, 0, &canonical, &source, &info);
  if (!result && !(info.flags & CPM_INFO_DIRECTORY))
    result = CPM_NOT_DIRECTORY;
  if (!result && is_mount_root(v, canonical))
    result = CPM_BUSY;
  if (!result && cpm_equal(source.drive, q.name))
    result = CPM_INVALID;
  if (!result)
    result = cwd_busy(c, canonical);
  for (handle *h = v->handles; !result && h; h = h->next)
    if (native_boundary(canonical, h->path))
      result = CPM_BUSY;
  for (mountpoint *child = v->mounts; !result && child; child = child->next)
    if (native_boundary(canonical, child->path))
      result = CPM_BUSY;
  if (!result)
    result = duplicate(c, q.name, &name);
  if (!result) {
    m = c->platform.allocate(c->platform.opaque, sizeof(*m));
    if (!m)
      result = CPM_NOMEM;
    else {
      m->path = canonical;
      m->drive = name;
      canonical = name = NULL;
      m->next = v->mounts;
      v->mounts = m;
    }
  }
  cpm_free(c, canonical);
  cpm_free(c, name);
  if (source.vfs)
    free_route(&source);
  return result;
}
int cpm_vfs_unmount_at(cpm_context *c, const char *path) {
  struct cpm_vfs *v;
  mountpoint **slot, *m;
  handle *h;
  char *canonical = NULL;
  int result;
  if (!c || !(v = c->vfs) || !path)
    return CPM_INVALID;
  result = cpm_vfs_lookup(c, path, 0, &canonical);
  if (result)
    return result;
  slot = &v->mounts;
  while ((m = *slot) != NULL) {
    if (native_boundary(m->path, canonical) &&
        cpm_strlen(m->path) == cpm_strlen(canonical))
      break;
    slot = &m->next;
  }
  if (!m)
    result = CPM_NOT_FOUND;
  else {
    result = cwd_busy(c, m->path);
    for (h = v->handles; h; h = h->next)
      if (native_boundary(m->path, h->path)) {
        result = CPM_BUSY;
        break;
      }
    for (mountpoint *child = v->mounts; !result && child; child = child->next)
      if (child != m && native_boundary(m->path, child->path))
        result = CPM_BUSY;
    if (!result) {
      *slot = m->next;
      cpm_free(c, m->path);
      cpm_free(c, m->drive);
      cpm_free(c, m);
    }
  }
  cpm_free(c, canonical);
  return result;
}
int cpm_vfs_confine(cpm_context *c, const char *root) {
  struct cpm_vfs *v;
  char *canonical = NULL, *old;
  cpm_file_info info;
  int r;
  if (!c || !(v = c->vfs) || !root)
    return CPM_INVALID;
  if (v->handles || c->user_area)
    return CPM_BUSY;
  r = lookup(v, root, 0, &canonical, NULL, &info);
  if (!r && !(info.flags & CPM_INFO_DIRECTORY))
    r = CPM_NOT_DIRECTORY;
  if (!r) {
    old = v->root;
    v->root = canonical;
    r = cpm_chdir(c, canonical);
    if (r) {
      v->root = old;
      cpm_free(c, canonical);
    } else
      cpm_free(c, old);
  } else
    cpm_free(c, canonical);
  return r;
}
int cpm_vfs_ensure_user(cpm_context *c, const char *path) {
  cpm_text text = {0};
  char *raw = NULL;
  size_t n = 0;
  int r;
  if (!c->user_area)
    return CPM_OK;
  r = cpm_vfs_path(c, path, &raw);
  if (r)
    return r;
  while (raw[n] && raw[n] != ':')
    ++n;
  r = cpm_text_append(c, &text, raw, n);
  if (!r)
    r = cpm_text_string(c, &text, ":/.cpm3x-users");
  if (!r)
    r = v_mkdir(c->vfs, text.data);
  if (!r)
    r = cpm_text_string(c, &text, "/");
  if (!r)
    r = cpm_text_string(c, &text, c->user_area);
  if (!r)
    r = v_mkdir(c->vfs, text.data);
  cpm_free(c, raw);
  cpm_text_free(c, &text);
  return r;
}
void cpm_vfs_unwrap(const cpm_platform *input, cpm_platform *out) {
  if (input->open == v_open)
    *out = ((struct cpm_vfs *)input->filesystem_opaque)->base;
  else
    *out = *input;
}
int cpm_vfs_enable(cpm_context *c) {
  struct cpm_vfs *v;
  cpm_platform *p;
  if (!c)
    return CPM_INVALID;
  if (c->vfs)
    return CPM_OK;
  if (!c->platform.link_info)
    return CPM_UNSUPPORTED;
  if (c->bdos_search || c->session) {
    /* Existing redirects contain unwrapped handles; enable before I/O. */
    cpm_session *s = c->session;
    if (c->bdos_search ||
        (s && (s->input_file || s->output_file || s->aux_input ||
               s->aux_output || s->list_output)))
      return CPM_BUSY;
  }
  v = c->platform.allocate(c->platform.opaque, sizeof(*v));
  if (!v)
    return CPM_NOMEM;
  *v = (struct cpm_vfs){0};
  v->context = c;
  v->base = c->platform;
  c->vfs = v;
  p = &c->platform;
  p->filesystem_opaque = v;
  p->open = v_open;
  p->read = v_read;
  p->write = v_write;
  p->append = v_append;
  p->file_flags = v_file_flags;
  p->seek = v_seek;
  p->size = v_size;
  p->file_status = v_file_status;
  p->path_status = v_path_status;
  p->close = v_close;
  p->info = v_info;
  p->link_info = v_link_info;
  p->make_directory = v_mkdir;
  p->remove = v_remove;
  p->remove_directory = v_rmdir;
  p->remove_file = v_unlink;
  p->rename = v_rename;
  p->rename_replace = v_rename_replace;
  p->directory_open = v_dir_open;
  p->directory_pin = v_dir_pin;
  p->directory_next = v_dir_next;
  p->directory_close = v_dir_close;
  p->directory_rewind = v_dir_rewind;
  p->directory_status = v_dir_status;
  p->truncate = v_truncate;
  p->flush = v_flush;
  p->disk_info = v_disk;
  p->metadata = v_metadata;
  p->attributes = v_attributes;
  p->timestamps = v_timestamps;
  p->permissions = v_permissions;
  p->ownership = v_ownership;
  p->cache_configure = v_cache;
  p->allocation_map = v_allocation;
  p->execute = v_execute;
  /* Link operations use the checked public VFS APIs, not backend pointers. */
  p->readlink = NULL;
  p->symlink = NULL;
  p->link = NULL;
  return CPM_OK;
}
void cpm_vfs_destroy(cpm_context *c) {
  struct cpm_vfs *v = c->vfs;
  binding *b, *bn;
  mountpoint *m, *mn;
  if (!v)
    return;
  while (v->handles)
    (void)close_handle(v, v->handles);
  for (b = v->bindings; b; b = bn) {
    bn = b->next;
    cpm_free(c, b->drive);
    cpm_free(c, b->identity);
    cpm_free(c, b);
  }
  for (m = v->mounts; m; m = mn) {
    mn = m->next;
    cpm_free(c, m->path);
    cpm_free(c, m->drive);
    cpm_free(c, m);
  }
  cpm_free(c, v->root);
  c->platform = v->base;
  c->vfs = NULL;
  cpm_free(c, v);
}
int cpm_vfs_disable(cpm_context *c) {
  if (!c)
    return CPM_INVALID;
  if (c->vfs && c->vfs->handles)
    return CPM_BUSY;
  cpm_vfs_destroy(c);
  return CPM_OK;
}
int cpm_vfs_clone(cpm_context *parent, cpm_context *child) {
  binding *b;
  mountpoint *m;
  int r;
  if (!parent->vfs)
    return CPM_OK;
  r = cpm_vfs_enable(child);
  if (r)
    return r;
  for (b = parent->vfs->bindings; !r && b; b = b->next)
    r = cpm_vfs_bind(child, b->drive, &b->backend, b->identity);
  /* Preserve insertion precedence, independent of list order. */
  for (m = parent->vfs->mounts; !r && m; m = m->next) {
    mountpoint *copy =
        child->platform.allocate(child->platform.opaque, sizeof(*copy));
    if (!copy) {
      r = CPM_NOMEM;
      break;
    }
    *copy = (mountpoint){0};
    r = duplicate(child, m->path, &copy->path);
    if (!r)
      r = duplicate(child, m->drive, &copy->drive);
    if (r) {
      cpm_free(child, copy->path);
      cpm_free(child, copy->drive);
      cpm_free(child, copy);
    } else {
      copy->next = child->vfs->mounts;
      child->vfs->mounts = copy;
    }
  }
  if (!r && parent->vfs->root)
    r = cpm_vfs_confine(child, parent->vfs->root);
  return r;
}
