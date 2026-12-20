/* SPDX-License-Identifier: GPL-3.0-only */
#include "cpm3x_posix.h"
#include "cpm3x_vfs.h"
#include "cpm3x_identity.h"
#include "text.h"
typedef struct {
  const char *path, *native;
} alias;
static const alias aliases[] = {
    {"/boot", "A:/System/Boot"},
    {"/bin", "A:/System/Bin"},
    {"/sbin", "A:/System/Sbin"},
    {"/lib", "A:/System/Lib"},
    {"/etc", "A:/System/Config"},
    {"/usr/bin", "A:/System/Bin"},
    {"/usr/sbin", "A:/System/Sbin"},
    {"/usr/lib", "A:/System/Lib"},
    {"/usr/include", "A:/System/Include"},
    {"/usr/share", "A:/System/Resources"},
    {"/usr/local", "A:/Applications/Local"},
    {"/home", "A:/Users"},
    {"/root", "A:/Users/Root"},
    {"/opt", "A:/Applications"},
    {"/dev", "A:/System/Devices"},
    {"/run", "A:/System/Runtime"},
    {"/var/run", "A:/System/Runtime"},
    {"/var/log", "A:/System/Logs"},
    {"/var/lib", "A:/System/State"},
    {"/var/cache", "A:/System/Cache"},
    {"/var/tmp", "A:/System/State/Temp"},
    {"/tmp", "A:/Temp"},
    {"/mnt", "A:/Volumes"},
    {"/etc/init.d", "A:/System/Services/Init"},
    {"/etc/runlevels", "A:/System/Services/Runlevels"},
    {"/etc/conf.d", "A:/System/Config/OpenRC/conf.d"},
    {"/etc/rc.conf", "A:/System/Config/OpenRC/rc.conf"},
    {"/run/openrc", "A:/System/Runtime/OpenRC"},
    {"/var/run/openrc", "A:/System/Runtime/OpenRC"}};
static const char *const virtuals[] = {"/", "/usr", "/var", "/volumes"};
typedef struct name_entry {
  struct name_entry *next;
  char *name;
} name_entry;
struct cpm_posix_directory {
  struct cpm_posix_directory *next;
  cpm_context *context;
  char *path;
  void *handle;
  name_entry *names, *last, *current;
  size_t position, count;
  cpm_file_status status;
};
struct cpm_posix {
  char *cwd, *cwd_native;
  cpm_file_status cwd_status;
  void *cwd_handle;
  cpm_posix_directory *directories;
};
static int exact(const char *a, const char *b) {
  size_t i = 0;
  while (a[i] && a[i] == b[i])
    ++i;
  return a[i] == b[i];
}
static int prefix(const char *a, const char *b) {
  size_t i = 0;
  while (a[i] && a[i] == b[i])
    ++i;
  return !a[i] && (!b[i] || b[i] == '/');
}
static int copy(cpm_context *c, const char *s, char **out) {
  cpm_text text = {0};
  int r = cpm_text_string(c, &text, s);
  if (!r)
    *out = text.data;
  return r;
}
static void parent(cpm_text *path) {
  while (path->length > 1 && path->data[path->length - 1] != '/')
    --path->length;
  if (path->length > 1)
    --path->length;
  path->data[path->length] = 0;
}
static int mount_name(void *opaque, const char *drive, const char *root) {
  const char **wanted = opaque;
  (void)root;
  if (cpm_equal(wanted[0], drive))
    wanted[1] = drive;
  return CPM_OK;
}
static int map(cpm_context *c, const char *path, cpm_posix_node *node) {
  cpm_text native = {0}, label = {0};
  size_t best = 0;
  const char *target = NULL;
  int r = CPM_OK;
  for (size_t i = 0; i < sizeof(virtuals) / sizeof(virtuals[0]); ++i)
    if (exact(path, virtuals[i])) {
      node->virtual_directory = (unsigned)i + 1;
      node->exists = 1;
      node->status = (cpm_file_status){0};
      node->status.mode = 0040000 | 0555;
      node->status.links = 2;
      node->status.inode = (cpm_offset){UINT32_MAX, (cpm_u32)i + 1};
      node->status.device = (cpm_offset){UINT32_MAX, UINT32_MAX};
      return CPM_OK;
    }
  for (size_t i = 0; i < sizeof(aliases) / sizeof(aliases[0]); ++i) {
    size_t n = cpm_strlen(aliases[i].path);
    if (n > best && prefix(aliases[i].path, path)) {
      best = n;
      target = aliases[i].native;
    }
  }
  if (prefix("/volumes", path) && path[8] == '/') {
    const char *start = path + 9, *end = start, *query[2];
    while (*end && *end != '/')
      ++end;
    r = cpm_text_append(c, &label, start, (size_t)(end - start));
    if (!r) {
      query[0] = label.data;
      query[1] = NULL;
      r = cpm_visit_mounts(c, mount_name, query);
      if (!r && !query[1])
        r = CPM_NOT_FOUND;
      if (!r)
        r = cpm_text_string(c, &native, query[1]);
    }
    if (!r)
      r = cpm_text_string(c, &native, ":/");
    while (*end == '/')
      ++end;
    if (!r)
      r = cpm_text_string(c, &native, end);
  } else if (target) {
    r = cpm_text_string(c, &native, target);
    if (!r)
      r = cpm_text_string(c, &native, path + best);
  } else
    r = CPM_NOT_FOUND;
  cpm_text_free(c, &label);
  if (!r) {
    node->native = native.data;
    native.data = NULL;
    r = c->platform.path_status
            ? c->platform.path_status(cpm_filesystem(&c->platform),
                                      node->native, &node->status)
            : CPM_UNSUPPORTED;
    node->exists = !r;
  }
  cpm_text_free(c, &native);
  return r;
}
void cpm_posix_node_free(cpm_context *c, cpm_posix_node *node) {
  if (!node)
    return;
  cpm_free(c, node->path);
  cpm_free(c, node->native);
  *node = (cpm_posix_node){0};
}
static int cwd_valid(cpm_context *c) {
  cpm_file_status status;
  int r;
  if (!c->posix->cwd_native)
    return CPM_OK;
  r = c->platform.path_status(cpm_filesystem(&c->platform),
                              c->posix->cwd_native, &status);
  if (r)
    return r;
  return cpm_offset_compare(status.inode, c->posix->cwd_status.inode) ||
                 cpm_offset_compare(status.device, c->posix->cwd_status.device)
             ? CPM_NOT_FOUND
             : CPM_OK;
}
int cpm_posix_path_busy(cpm_context *c, const char *native) {
  const char *cwd;
  size_t i = 0;
  if (!c || !c->posix || !(cwd = c->posix->cwd_native))
    return CPM_OK;
  while (native[i] && cwd[i] && native[i] != ':' && cwd[i] != ':') {
    unsigned a = (unsigned char)native[i], b = (unsigned char)cwd[i];
    if (a >= 'a' && a <= 'z')
      a -= 32;
    if (b >= 'a' && b <= 'z')
      b -= 32;
    if (a != b)
      return CPM_OK;
    ++i;
  }
  if (native[i] != ':' || cwd[i] != ':')
    return CPM_OK;
  return prefix(native + i, cwd + i) ? CPM_BUSY : CPM_OK;
}
int cpm_posix_lookup(cpm_context *c, const char *input, unsigned flags,
                     cpm_posix_node *out) {
  cpm_text pending = {0}, path = {0}, combined = {0};
  cpm_posix_node node = {0};
  char *target = NULL;
  size_t cursor = 0;
  unsigned hops = 0;
  int r, missing = 0;
  if (!c || !c->vfs || !c->posix || !input || !out || (flags & ~7U))
    return CPM_INVALID;
  *out = (cpm_posix_node){0};
  if (!*input)
    return CPM_NOT_FOUND;
  if (*input != '/') {
    r = cwd_valid(c);
    if (r)
      return r;
  }
  r = cpm_text_string(c, &path, "/");
  if (!r && *input != '/') {
    r = cpm_text_string(c, &pending, c->posix->cwd);
    if (!r)
      r = cpm_text_string(c, &pending, "/");
  }
  if (!r)
    r = cpm_text_string(c, &pending, input);
  while (!r) {
    const char *start, *end, *rest;
    size_t previous, n;
    int trailing;
    while (pending.data[cursor] == '/')
      ++cursor;
    if (!pending.data[cursor])
      break;
    cpm_posix_node_free(c, &node);
    r = map(c, path.data, &node);
    if (r)
      break;
    if ((node.status.mode & 0170000) != 0040000) {
      r = CPM_NOT_DIRECTORY;
      break;
    }
    r = cpm_identity_access(c, &node.status, 1);
    cpm_posix_node_free(c, &node);
    if (r) break;
    start = pending.data + cursor;
    end = start;
    while (*end && *end != '/')
      ++end;
    rest = end;
    while (*rest == '/')
      ++rest;
    n = (size_t)(end - start);
    trailing = *end == '/' && !*rest;
    cursor = (size_t)(rest - pending.data);
    if (n == 1 && start[0] == '.')
      continue;
    if (n == 2 && start[0] == '.' && start[1] == '.') {
      parent(&path);
      continue;
    }
    previous = path.length;
    if (path.length > 1)
      r = cpm_text_string(c, &path, "/");
    if (!r)
      r = cpm_text_append(c, &path, start, n);
    if (r)
      break;
    r = map(c, path.data, &node);
    if (r == CPM_NOT_FOUND && !*rest && (flags & CPM_POSIX_MISSING) &&
        (!trailing || (flags & CPM_POSIX_MISSING_DIRECTORY))) {
      r = CPM_OK;
      missing = 1;
      break;
    }
    if (r)
      break;
    if ((node.status.mode & 0170000) == 0120000 &&
        (*rest || trailing || !(flags & CPM_POSIX_NOFOLLOW))) {
      if (++hops > 40) {
        r = CPM_LOOP;
        break;
      }
      r = cpm_vfs_readlink(c, node.native, &target);
      if (r)
        break;
      if (!*target) {
        r = CPM_NOT_FOUND;
        break;
      }
      r = cpm_text_string(c, &combined, target);
      if (!r)
        r = cpm_text_string(c, &combined, end);
      if (r)
        break;
      path.length = target[0] == '/' ? 1 : previous;
      path.data[path.length] = 0;
      cpm_free(c, target);
      target = NULL;
      cpm_text_free(c, &pending);
      pending = combined;
      combined = (cpm_text){0};
      cursor = 0;
      cpm_posix_node_free(c, &node);
      continue;
    }
    if (trailing && (node.status.mode & 0170000) != 0040000)
      r = CPM_NOT_DIRECTORY;
  }
  if (!r && !missing && !node.native && !node.virtual_directory)
    r = map(c, path.data, &node);
  if (!r) {
    node.path = path.data;
    path.data = NULL;
    *out = node;
    node = (cpm_posix_node){0};
  }
  cpm_posix_node_free(c, &node);
  cpm_free(c, target);
  cpm_text_free(c, &pending);
  cpm_text_free(c, &path);
  cpm_text_free(c, &combined);
  return r;
}
int cpm_posix_initialize(cpm_context *c) {
  struct cpm_posix *p;
  int r;
  if (!c || !c->vfs)
    return CPM_INVALID;
  r = cpm_fd_initialize(c);
  if (r)
    return r;
  if (c->posix)
    return CPM_OK;
  p = c->platform.allocate(c->platform.opaque, sizeof(*p));
  if (!p)
    return CPM_NOMEM;
  *p = (struct cpm_posix){0};
  r = copy(c, "/", &p->cwd);
  if (r) {
    cpm_free(c, p);
    return r;
  }
  c->posix = p;
  return CPM_OK;
}
void cpm_posix_destroy(cpm_context *c) {
  if (!c || !c->posix)
    return;
  cpm_fd_destroy(c);
  while (c->posix->directories)
    cpm_posix_directory_close(c->posix->directories);
  if (c->posix->cwd_handle)
    c->platform.directory_close(cpm_filesystem(&c->platform),
                                c->posix->cwd_handle);
  cpm_free(c, c->posix->cwd);
  cpm_free(c, c->posix->cwd_native);
  cpm_free(c, c->posix);
  c->posix = NULL;
}
int cpm_posix_clone(cpm_context *parent_context, cpm_context *child) {
  cpm_u32 bits, previous;
  int r;
  if (!parent_context->posix)
    return CPM_OK;
  r = cwd_valid(parent_context);
  if (!r)
    r = cpm_posix_initialize(child);
  if (!r)
    r = cpm_fd_creation_mode(parent_context, 0777, &bits);
  if (!r)
    r = cpm_fd_umask(child, 0777 & ~bits, &previous);
  if (!r)
    r = cpm_posix_chdir(child, parent_context->posix->cwd);
  return r;
}
int cpm_posix_stat(cpm_context *c, const char *path, int follow,
                   cpm_file_status *out) {
  cpm_posix_node node;
  int r;
  if (!out)
    return CPM_INVALID;
  r = cpm_posix_lookup(c, path, follow ? 0 : CPM_POSIX_NOFOLLOW, &node);
  if (!r) {
    *out = node.status;
    cpm_posix_node_free(c, &node);
  }
  return r;
}
int cpm_posix_open(cpm_context *c, const char *path, unsigned flags,
                   cpm_u32 mode, int *out) {
  cpm_posix_node node;
  unsigned walk = 0;
  int r;
  if (!out || (flags & ~1023U) || !(flags & (CPM_FD_READ | CPM_FD_WRITE)))
    return CPM_INVALID;
  if (flags & CPM_FD_CREATE)
    walk |= CPM_POSIX_MISSING;
  if (flags & (CPM_FD_EXCLUSIVE | CPM_FD_NOFOLLOW))
    walk |= CPM_POSIX_NOFOLLOW;
  r = cpm_posix_lookup(c, path, walk, &node);
  if (r)
    return r;
  if ((flags & CPM_FD_EXCLUSIVE) && node.exists)
    r = CPM_EXISTS;
  else if ((node.status.mode & 0170000) == 0120000 && (flags & CPM_FD_NOFOLLOW))
    r = CPM_LOOP;
  else if ((node.status.mode & 0170000) == 0040000) {
    cpm_posix_directory *stream;
    if (flags & (CPM_FD_WRITE | CPM_FD_CREATE | CPM_FD_TRUNCATE))
      r = CPM_IS_DIRECTORY;
    else {
      r = cpm_posix_directory_open(c, node.path, &stream);
      if (!r) {
        r = cpm_fd_adopt_directory(c, stream, flags, out);
        if (r)
          cpm_posix_directory_close(stream);
      }
    }
  } else if (flags & CPM_FD_DIRECTORY)
    r = CPM_NOT_DIRECTORY;
  else if (!node.native)
    r = CPM_READ_ONLY;
  else
    r = cpm_fd_open(c, node.native, flags & (63U | CPM_FD_APPEND | CPM_FD_NONBLOCK), mode, out);
  cpm_posix_node_free(c, &node);
  return r;
}
int cpm_posix_chdir(cpm_context *c, const char *path) {
  cpm_posix_node node;
  void *handle = NULL;
  int r = cpm_posix_lookup(c, path, 0, &node);
  if (r)
    return r;
  if ((node.status.mode & 0170000) != 0040000)
    r = CPM_NOT_DIRECTORY;
  if (!r) r = cpm_identity_access(c, &node.status, 1);
  if (!r && node.native) r = cpm_vfs_pin_directory(c, node.native, &handle);
  if (!r) {
    if (c->posix->cwd_handle)
      c->platform.directory_close(cpm_filesystem(&c->platform),
                                  c->posix->cwd_handle);
    cpm_free(c, c->posix->cwd);
    cpm_free(c, c->posix->cwd_native);
    c->posix->cwd_native = node.native;
    node.native = NULL;
    c->posix->cwd_status = node.status;
    c->posix->cwd = node.path;
    node.path = NULL;
    c->posix->cwd_handle = handle;
  }
  cpm_posix_node_free(c, &node);
  return r;
}
int cpm_posix_getcwd(cpm_context *c, char **out) {
  int r;
  if (!c || !c->posix || !c->vfs || !out)
    return CPM_INVALID;
  *out = NULL;
  r = cwd_valid(c);
  return r ? r : copy(c, c->posix->cwd, out);
}
int cpm_posix_mkdir(cpm_context *c, const char *path, cpm_u32 mode) {
  cpm_posix_node node;
  cpm_u32 bits;
  int r;
  if (mode & ~UINT32_C(07777))
    return CPM_UNSUPPORTED;
  r = cpm_posix_lookup(c, path,
                       CPM_POSIX_NOFOLLOW | CPM_POSIX_MISSING |
                           CPM_POSIX_MISSING_DIRECTORY,
                       &node);
  if (r)
    return r;
  if (node.exists)
    r = CPM_EXISTS;
  else if (!node.native)
    r = CPM_READ_ONLY;
  else if (!c->platform.permissions || !c->platform.make_directory)
    r = CPM_UNSUPPORTED;
  else {
    r = cpm_fd_creation_mode(c, mode, &bits);
    if (!r)
      r = c->platform.make_directory(cpm_filesystem(&c->platform), node.native);
    if (!r) {
      cpm_u32 inherited = 0;
      r = c->platform.permissions(cpm_filesystem(&c->platform), node.native, &inherited, 0);
      if (!r) { bits |= inherited & 02000; r = c->platform.permissions(cpm_filesystem(&c->platform), node.native, &bits, 1); }
    }
  }
  cpm_posix_node_free(c, &node);
  return r;
}
int cpm_posix_rmdir(cpm_context *c, const char *path) {
  cpm_posix_node node = {0}, up = {0};
  cpm_text parent_path = {0}, input = {0};
  const char *end, *start;
  size_t n;
  int r;
  if (!c || !c->vfs || !c->posix || !path)
    return CPM_INVALID;
  end = path + cpm_strlen(path);
  while (end > path && end[-1] == '/')
    --end;
  start = end;
  while (start > path && start[-1] != '/')
    --start;
  n = (size_t)(end - start);
  if ((n == 1 && start[0] == '.') ||
      (n == 2 && start[0] == '.' && start[1] == '.'))
    return CPM_INVALID;
  n = (size_t)(end - path);
  if (!n && *path == '/')
    n = 1;
  r = cpm_text_append(c, &input, path, n);
  if (!r)
    r = cpm_posix_lookup(c, input.data, CPM_POSIX_NOFOLLOW, &node);
  if (!r && (node.status.mode & 0170000) != 0040000)
    r = CPM_NOT_DIRECTORY;
  if (!r && node.virtual_directory)
    r = CPM_BUSY;
  if (!r)
    r = cpm_text_string(c, &parent_path, node.path);
  if (!r) {
    parent(&parent_path);
    r = map(c, parent_path.data, &up);
  }
  if (!r && up.virtual_directory)
    r = CPM_READ_ONLY;
  if (!r)
    r = cpm_vfs_rmdir(c, node.native);
  cpm_text_free(c, &input);
  cpm_text_free(c, &parent_path);
  cpm_posix_node_free(c, &node);
  cpm_posix_node_free(c, &up);
  return r;
}
int cpm_posix_unlink(cpm_context *c, const char *path) {
  cpm_posix_node node = {0};
  int r = cpm_posix_lookup(c, path, CPM_POSIX_NOFOLLOW, &node);
  if (!r && (node.status.mode & 0170000) == 0040000) r = CPM_IS_DIRECTORY;
  if (!r && !node.native) r = CPM_READ_ONLY;
  if (!r) r = cpm_vfs_unlink(c, node.native);
  cpm_posix_node_free(c, &node);
  return r;
}
static int rename_node(cpm_context *c, const char *path, unsigned flags, cpm_posix_node *node) {
  cpm_text input = {0};
  const char *end, *last;
  int trailing, r;
  if (!path || !*path) return path ? CPM_NOT_FOUND : CPM_INVALID;
  end = path + cpm_strlen(path);
  trailing = end[-1] == '/';
  while (end > path + 1 && end[-1] == '/') --end;
  last = end;
  while (last > path && last[-1] != '/') --last;
  if ((end-last == 1 && last[0] == '.') ||
      (end-last == 2 && last[0] == '.' && last[1] == '.')) return CPM_INVALID;
  r = cpm_text_append(c, &input, path, (size_t)(end-path));
  if (!r) r = cpm_posix_lookup(c, input.data, flags | CPM_POSIX_NOFOLLOW, node);
  if (!r && trailing && !node->exists) r = CPM_NOT_FOUND;
  if (!r && trailing && (node->status.mode & 0170000) != 0040000) r = CPM_NOT_DIRECTORY;
  cpm_text_free(c, &input);
  return r;
}
static int mutable_parent(cpm_context *c, const char *path) {
  cpm_text input = {0};
  cpm_posix_node node = {0};
  int r = cpm_text_string(c, &input, path);
  if (!r) { parent(&input); r = map(c, input.data, &node); }
  if (!r && node.virtual_directory) r = CPM_READ_ONLY;
  cpm_posix_node_free(c, &node); cpm_text_free(c, &input);
  return r;
}
int cpm_posix_rename(cpm_context *c, const char *source, const char *target) {
  cpm_posix_node a = {0}, b = {0};
  int r = rename_node(c, source, 0, &a);
  if (!r) r = rename_node(c, target, CPM_POSIX_MISSING, &b);
  if (!r && (!a.native || !b.native || a.virtual_directory || b.virtual_directory)) r = CPM_READ_ONLY;
  if (!r) r = mutable_parent(c, a.path);
  if (!r) r = mutable_parent(c, b.path);
  if (!r) r = cpm_vfs_rename_replace(c, a.native, b.native);
  cpm_posix_node_free(c, &a); cpm_posix_node_free(c, &b);
  return r;
}
int cpm_posix_chmod(cpm_context *c, const char *path, cpm_u32 mode) {
  cpm_posix_node node;
  int r;
  if (mode & ~UINT32_C(07777))
    return CPM_UNSUPPORTED;
  r = cpm_posix_lookup(c, path, 0, &node);
  if (r)
    return r;
  if (!node.native)
    r = CPM_READ_ONLY;
  else
    r = c->platform.permissions
            ? c->platform.permissions(cpm_filesystem(&c->platform), node.native,
                                      &mode, 1)
            : CPM_UNSUPPORTED;
  cpm_posix_node_free(c, &node);
  return r;
}
int cpm_posix_chown(cpm_context *c, const char *path, cpm_u32 uid, cpm_u32 gid, int follow) {
  cpm_posix_node node = {0};
  int r = cpm_posix_lookup(c, path, follow ? 0U : CPM_POSIX_NOFOLLOW, &node);
  if (!r && !node.native) r = CPM_READ_ONLY;
  if (!r) r = c->platform.ownership ? c->platform.ownership(cpm_filesystem(&c->platform), node.native, uid, gid) : CPM_UNSUPPORTED;
  cpm_posix_node_free(c, &node); return r;
}
int cpm_posix_symlink(cpm_context *c, const char *target, const char *path) {
  cpm_posix_node node;
  int r;
  if (!target || !*target)
    return CPM_INVALID;
  r = cpm_posix_lookup(c, path, CPM_POSIX_NOFOLLOW | CPM_POSIX_MISSING, &node);
  if (r)
    return r;
  r = node.exists    ? CPM_EXISTS
      : !node.native ? CPM_READ_ONLY
                     : cpm_vfs_symlink(c, target, node.native);
  cpm_posix_node_free(c, &node);
  return r;
}
int cpm_posix_readlink(cpm_context *c, const char *path, char **out) {
  cpm_posix_node node;
  int r;
  if (!out)
    return CPM_INVALID;
  *out = NULL;
  r = cpm_posix_lookup(c, path, CPM_POSIX_NOFOLLOW, &node);
  if (r)
    return r;
  r = (node.status.mode & 0170000) != 0120000
          ? CPM_INVALID
          : cpm_vfs_readlink(c, node.native, out);
  cpm_posix_node_free(c, &node);
  return r;
}
int cpm_posix_link(cpm_context *c, const char *source,
                   const char *destination) {
  cpm_posix_node a = {0}, b = {0};
  int r = cpm_posix_lookup(c, source, CPM_POSIX_NOFOLLOW, &a);
  if (!r && (a.status.mode & 0170000) != 0100000)
    r = CPM_UNSUPPORTED;
  if (!r)
    r = cpm_posix_lookup(c, destination, CPM_POSIX_NOFOLLOW | CPM_POSIX_MISSING,
                         &b);
  if (!r)
    r = b.exists    ? CPM_EXISTS
        : !b.native ? CPM_READ_ONLY
                    : cpm_vfs_link(c, a.native, b.native);
  cpm_posix_node_free(c, &a);
  cpm_posix_node_free(c, &b);
  return r;
}
static int add_name(cpm_posix_directory *d, const char *name, size_t n) {
  name_entry *e;
  cpm_text text = {0};
  cpm_context *c = d->context;
  int r;
  for (e = d->names; e; e = e->next) {
    size_t i = 0;
    while (i < n && e->name[i] == name[i])
      ++i;
    if (i == n && !e->name[i])
      return CPM_OK;
  }
  if (d->count == SIZE_MAX)
    return CPM_RANGE;
  e = c->platform.allocate(c->platform.opaque, sizeof(*e));
  if (!e)
    return CPM_NOMEM;
  r = cpm_text_append(c, &text, name, n);
  if (r) {
    cpm_free(c, e);
    return r;
  }
  *e = (name_entry){NULL, text.data};
  if (d->last)
    d->last->next = e;
  else
    d->names = e;
  d->last = e;
  ++d->count;
  return CPM_OK;
}
static int add_visible_name(cpm_posix_directory *d, const char *name,
                            size_t n) {
  cpm_text path = {0};
  cpm_posix_node node = {0};
  int r;
  if (!n)
    return CPM_CORRUPT;
  for (size_t i = 0; i < n; ++i)
    if (name[i] == '/')
      return CPM_CORRUPT;
  r = cpm_text_string(d->context, &path, d->path);
  if (!r && path.length > 1)
    r = cpm_text_string(d->context, &path, "/");
  if (!r)
    r = cpm_text_append(d->context, &path, name, n);
  if (!r)
    r = map(d->context, path.data, &node);
  if (!r)
    r = add_name(d, name, n);
  else if (r == CPM_NOT_FOUND)
    r = CPM_OK;
  else if (r == CPM_ACCESS)
    r = add_name(d, name, n);
  cpm_posix_node_free(d->context, &node);
  cpm_text_free(d->context, &path);
  return r;
}
static int child_name(cpm_posix_directory *d, const char *candidate) {
  const char *p = candidate;
  size_t i = 0;
  if (exact(d->path, "/"))
    ++p;
  else {
    if (!prefix(d->path, candidate))
      return CPM_OK;
    p = candidate + cpm_strlen(d->path);
    if (*p != '/')
      return CPM_OK;
    ++p;
  }
  while (p[i] && p[i] != '/')
    ++i;
  return i ? add_visible_name(d, p, i) : CPM_OK;
}
static int add_drive(void *opaque, const char *drive, const char *root) {
  (void)root;
  return add_name(opaque, drive, cpm_strlen(drive));
}
int cpm_posix_directory_open(cpm_context *c, const char *path,
                             cpm_posix_directory **out) {
  cpm_posix_node node;
  cpm_posix_directory *d;
  const char *name;
  int r;
  if (!out)
    return CPM_INVALID;
  *out = NULL;
  r = cpm_posix_lookup(c, path, 0, &node);
  if (r)
    return r;
  if ((node.status.mode & 0170000) != 0040000) {
    cpm_posix_node_free(c, &node);
    return CPM_NOT_DIRECTORY;
  }
  r = cpm_identity_access(c, &node.status, 4);
  if (r) { cpm_posix_node_free(c, &node); return r; }
  d = c->platform.allocate(c->platform.opaque, sizeof(*d));
  if (!d) {
    cpm_posix_node_free(c, &node);
    return CPM_NOMEM;
  }
  *d = (cpm_posix_directory){0};
  d->context = c;
  d->status = node.status;
  d->path = node.path;
  node.path = NULL;
  d->next = c->posix->directories;
  c->posix->directories = d;
  r = add_name(d, ".", 1);
  if (!r)
    r = add_name(d, "..", 2);
  if (!r && node.native) {
    if (!c->platform.directory_open || !c->platform.directory_next ||
        !c->platform.directory_close)
      r = CPM_UNSUPPORTED;
    else
      r = c->platform.directory_open(cpm_filesystem(&c->platform), node.native,
                                     &d->handle);
    while (!r) {
      r = c->platform.directory_next(cpm_filesystem(&c->platform), d->handle,
                                     &name);
      if (r)
        break;
      r = add_visible_name(d, name, cpm_strlen(name));
    }
    if (r == CPM_END)
      r = CPM_OK;
  }
  for (size_t i = 0; !r && i < sizeof(aliases) / sizeof(aliases[0]); ++i)
    r = child_name(d, aliases[i].path);
  for (size_t i = 0; !r && i < sizeof(virtuals) / sizeof(virtuals[0]); ++i)
    r = child_name(d, virtuals[i]);
  if (!r && exact(d->path, "/volumes"))
    r = cpm_visit_mounts(c, add_drive, d);
  cpm_posix_node_free(c, &node);
  if (r) {
    cpm_posix_directory_close(d);
    return r;
  }
  d->current = d->names;
  *out = d;
  return CPM_OK;
}
int cpm_posix_directory_next(cpm_posix_directory *d, const char **out) {
  if (!d || !out)
    return CPM_INVALID;
  *out = NULL;
  if (!d->current)
    return CPM_END;
  *out = d->current->name;
  d->current = d->current->next;
  ++d->position;
  return CPM_OK;
}
int cpm_posix_directory_seek(cpm_posix_directory *d, size_t position) {
  if (!d || position > d->count)
    return CPM_INVALID;
  d->current = d->names;
  d->position = 0;
  while (d->position < position) {
    d->current = d->current->next;
    ++d->position;
  }
  return CPM_OK;
}
size_t cpm_posix_directory_tell(const cpm_posix_directory *d) {
  return d ? d->position : 0;
}
const char *cpm_posix_directory_path(const cpm_posix_directory *d) {
  return d ? d->path : NULL;
}
int cpm_posix_directory_stat(cpm_posix_directory *d, cpm_file_status *out) {
  if (!d || !out)
    return CPM_INVALID;
  if (!d->handle) {
    *out = d->status;
    return CPM_OK;
  }
  return d->context->platform.directory_status
             ? d->context->platform.directory_status(
                   cpm_filesystem(&d->context->platform), d->handle, out)
             : CPM_UNSUPPORTED;
}
int cpm_posix_directory_rewind(cpm_posix_directory *d) {
  cpm_posix_directory fresh = {0};
  name_entry *e, *next;
  const char *name;
  int r;
  if (!d)
    return CPM_INVALID;
  fresh.context = d->context;
  fresh.path = d->path;
  r = add_name(&fresh, ".", 1);
  if (!r)
    r = add_name(&fresh, "..", 2);
  if (!r && d->handle) {
    cpm_platform *p = &d->context->platform;
    r = p->directory_rewind ? p->directory_rewind(cpm_filesystem(p), d->handle)
                            : CPM_UNSUPPORTED;
    while (!r) {
      r = p->directory_next(cpm_filesystem(p), d->handle, &name);
      if (r)
        break;
      r = add_visible_name(&fresh, name, cpm_strlen(name));
    }
    if (r == CPM_END)
      r = CPM_OK;
  }
  for (size_t i = 0; !r && i < sizeof(aliases) / sizeof(aliases[0]); ++i)
    r = child_name(&fresh, aliases[i].path);
  for (size_t i = 0; !r && i < sizeof(virtuals) / sizeof(virtuals[0]); ++i)
    r = child_name(&fresh, virtuals[i]);
  if (!r && exact(d->path, "/volumes"))
    r = cpm_visit_mounts(d->context, add_drive, &fresh);
  e = r ? fresh.names : d->names;
  while (e) {
    next = e->next;
    cpm_free(d->context, e->name);
    cpm_free(d->context, e);
    e = next;
  }
  if (!r) {
    d->names = fresh.names;
    d->last = fresh.last;
    d->current = d->names;
    d->count = fresh.count;
    d->position = 0;
  }
  return r;
}
int cpm_posix_directory_close(cpm_posix_directory *d) {
  cpm_context *c;
  name_entry *e, *next;
  cpm_posix_directory **slot;
  int r = CPM_OK;
  if (!d)
    return CPM_INVALID;
  c = d->context;
  slot = &c->posix->directories;
  while (*slot && *slot != d)
    slot = &(*slot)->next;
  if (*slot)
    *slot = d->next;
  if (d->handle)
    r = c->platform.directory_close(cpm_filesystem(&c->platform), d->handle);
  for (e = d->names; e; e = next) {
    next = e->next;
    cpm_free(c, e->name);
    cpm_free(c, e);
  }
  cpm_free(c, d->path);
  cpm_free(c, d);
  return r;
}
