/* SPDX-License-Identifier: GPL-3.0-only */
#include "cpm3x_ext4.h"
#include <ext4.h>
#include <ext4_block_group.h>
#include <ext4_blockdev.h>
#include <ext4_errno.h>
#include <ext4_fs.h>
#include <ext4_inode.h>
#include <ext4_mkfs.h>
#include <ext4_oflags.h>
#include <ext4_super.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

struct dir_handle;
struct file_handle;
struct cpm_ext4 {
  cpm_platform original;
  cpm_platform *owner;
  cpm_block_device device;
  struct ext4_blockdev block;
  struct ext4_blockdev_iface interface;
  char name[24], mount[28];
  size_t handles;
  struct dir_handle *directories;
  struct file_handle *files;
  cpm_u32 identity;
  int read_only, journal;
};
typedef struct file_handle {
  struct file_handle *next;
  ext4_file file;
  cpm_ext4 *fs;
  uint64_t position;
  unsigned mode;
  char *path;
  int dirty;
} file_handle;
typedef struct dir_handle {
  struct dir_handle *next;
  ext4_dir dir;
  cpm_ext4 *fs;
  char name[256];
} dir_handle;
static cpm_u32 next_device;
static uint64_t wide(cpm_offset p) { return ((uint64_t)p.hi << 32) | p.lo; }
static cpm_offset narrow(uint64_t n) {
  cpm_offset p;
  p.hi = (cpm_u32)(n >> 32);
  p.lo = (cpm_u32)n;
  return p;
}
static int status(int e) {
  switch (e) {
  case EOK:
    return CPM_OK;
  case ENOENT:
    return CPM_NOT_FOUND;
  case EEXIST:
    return CPM_EXISTS;
  case ENOMEM:
    return CPM_NOMEM;
  case EINVAL:
    return CPM_INVALID;
  case ENOTEMPTY:
    return CPM_NOT_EMPTY;
  case EISDIR:
    return CPM_IS_DIRECTORY;
  case ENOTDIR:
    return CPM_NOT_DIRECTORY;
  case EROFS:
    return CPM_READ_ONLY;
  case EPERM:
  case EACCES:
    return CPM_ACCESS;
  case ENOTSUP:
    return CPM_UNSUPPORTED;
  case EFBIG:
  case ENOSPC:
    return CPM_RANGE;
  case EBUSY:
    return CPM_BUSY;
  case ENODATA:
    return CPM_NOT_FOUND;
  default:
    return CPM_IO;
  }
}
static int block_open(struct ext4_blockdev *b) {
  (void)b;
  return EOK;
}
static int block_close(struct ext4_blockdev *b) {
  (void)b;
  return EOK;
}
static int block_read(struct ext4_blockdev *b, void *data, uint64_t sector,
                      uint32_t count) {
  cpm_ext4 *fs = b->bdif->p_user;
  uint64_t end = wide(fs->device.sector_count);
  if (sector > end || count > end - sector ||
      count > SIZE_MAX / fs->device.sector_size)
    return EINVAL;
  return fs->device.read(fs->device.opaque, narrow(sector), count, data) ==
                 CPM_OK
             ? EOK
             : EIO;
}
static int block_write(struct ext4_blockdev *b, const void *data,
                       uint64_t sector, uint32_t count) {
  cpm_ext4 *fs = b->bdif->p_user;
  uint64_t end = wide(fs->device.sector_count);
  if (fs->read_only || !fs->device.write)
    return EROFS;
  if (sector > end || count > end - sector ||
      count > SIZE_MAX / fs->device.sector_size)
    return EINVAL;
  return fs->device.write(fs->device.opaque, narrow(sector), count, data) ==
                 CPM_OK
             ? EOK
             : EIO;
}
/* Translate native logical paths to this volume's private lwext4 mount.
 * Dot components are normalized without escaping to a different volume. */
static char *path_for(cpm_ext4 *fs, const char *path) {
  size_t a = strlen(fs->mount), n = strlen(path), i = 0, out = a, start, len;
  char *p;
  if (a > SIZE_MAX - 1 || n > SIZE_MAX - a - 1)
    return NULL;
  p = malloc(a + n + 1);
  if (!p)
    return NULL;
  memcpy(p, fs->mount, a);
  while (path[i]) {
    while (path[i] == '/')
      ++i;
    start = i;
    while (path[i] && path[i] != '/')
      ++i;
    len = i - start;
    if (!len || (len == 1 && path[start] == '.'))
      continue;
    if (len == 2 && path[start] == '.' && path[start + 1] == '.') {
      if (out > a) {
        --out;
        while (out > a && p[out - 1] != '/')
          --out;
      }
      continue;
    }
    memcpy(p + out, path + start, len);
    out += len;
    p[out++] = '/';
  }
  if (out > a)
    --out;
  p[out] = 0;
  return p;
}
static int64_t seconds(const cpm_time *t) {
  return (int64_t)t->days * 86400 + t->seconds;
}
static int split_time(int64_t n, cpm_time *t) {
  int64_t days = n / 86400, sec = n % 86400;
  cpm_date check;
  if (sec < 0) {
    sec += 86400;
    --days;
  }
  if (days < INT32_MIN || days > INT32_MAX)
    return CPM_RANGE;
  t->days = (int32_t)days;
  t->seconds = (cpm_u32)sec;
  return cpm_time_to_date(t, &check) ? CPM_RANGE : CPM_OK;
}
static int touch(cpm_ext4 *fs, const char *path, int created, int modified) {
  cpm_time now;
  int64_t values[4];
  int r;
  if (!fs->original.clock_get)
    return CPM_OK;
  r = fs->original.clock_get(fs->original.opaque, &now);
  if (r)
    return r;
  r = ext4_times64(path, values, false);
  if (r)
    return status(r);
  values[0] = seconds(&now);
  if (created)
    values[3] = seconds(&now);
  if (created || modified)
    values[1] = values[2] = seconds(&now);
  return status(ext4_times64(path, values, true));
}
static int e_metadata(void *o, const char *path, const char *key, void *data,
                      size_t *size, int set) {
  cpm_ext4 *fs = o;
  char *p = path_for(fs, path);
  int r;
  if (!p)
    return CPM_NOMEM;
  r = set ? ext4_setxattr(p, key, strlen(key), data, *size)
          : ext4_getxattr(p, key, strlen(key), data, *size, size);
  free(p);
  return status(r);
}
static int e_attributes(void *o, const char *path, unsigned *flags, int set) {
  cpm_ext4 *fs = o;
  char *p = path_for(fs, path);
  uint32_t mode;
  unsigned char attr;
  size_t n = 1;
  int r;
  if (!p)
    return CPM_NOMEM;
  r = ext4_mode_get(p, &mode);
  if (!r && set) {
    mode = (*flags & CPM_INFO_READONLY) ? mode & ~UINT32_C(0222)
                                        : mode | UINT32_C(0200);
    r = ext4_mode_set(p, mode);
    attr = (unsigned char)(*flags & (CPM_INFO_SYSTEM | CPM_INFO_ARCHIVE));
    if (!r)
      r = ext4_setxattr(p, "user.cpm3x.flags", 16, &attr, 1);
  } else if (!r) {
    *flags = (mode & 0222) ? 0U : CPM_INFO_READONLY;
    r = ext4_getxattr(p, "user.cpm3x.flags", 16, &attr, 1, &n);
    if (r == ENODATA)
      r = EOK;
    else if (!r && n == 1)
      *flags |= attr & (CPM_INFO_SYSTEM | CPM_INFO_ARCHIVE);
  }
  free(p);
  return status(r);
}
static int e_info(void *o, const char *path, cpm_file_info *info) {
  cpm_ext4 *fs = o;
  struct ext4_inode inode;
  struct ext4_sblock *sb;
  uint32_t number, mode;
  char *p = path_for(fs, path);
  int r;
  if (!p)
    return CPM_NOMEM;
  r = ext4_raw_inode_fill(p, &number, &inode);
  if (!r)
    r = ext4_get_sblock(fs->mount, &sb);
  if (!r) {
    mode = ext4_inode_get_mode(sb, &inode);
    info->flags =
        (mode & EXT4_INODE_MODE_TYPE_MASK) == EXT4_INODE_MODE_DIRECTORY
            ? CPM_INFO_DIRECTORY
            : 0;
    if ((mode & EXT4_INODE_MODE_TYPE_MASK) == EXT4_INODE_MODE_SOFTLINK)
      info->flags |= CPM_INFO_SYMLINK;
    if (!(mode & 0222))
      info->flags |= CPM_INFO_READONLY;
    info->size = narrow(ext4_inode_get_size(sb, &inode));
  }
  free(p);
  return status(r);
}
static int e_ownership(void *opaque, const char *path, cpm_u32 uid, cpm_u32 gid) {
  cpm_ext4 *fs = opaque;
  char *p;
  cpm_time clock;
  int64_t now = INT64_MIN;
  int r;
  if (fs->read_only) return CPM_READ_ONLY;
  if (fs->original.clock_get) {
    r = fs->original.clock_get(fs->original.opaque, &clock);
    if (r) return r;
    now = seconds(&clock);
  }
  p = path_for(fs, path); if (!p) return CPM_NOMEM;
  r = status(ext4_owner_set_time(p, uid, gid, now));
  free(p); return r;
}
static int e_permissions(void *o, const char *path, cpm_u32 *bits, int set) {
  cpm_ext4 *fs = o;
  char *p;
  uint32_t mode;
  int r;
  if (set && fs->read_only)
    return CPM_READ_ONLY;
  p = path_for(fs, path);
  if (!p)
    return CPM_NOMEM;
  r = ext4_mode_get(p, &mode);
  if (!r && set)
    r = ext4_mode_set(p, (mode & ~UINT32_C(07777)) | (*bits & 07777));
  else if (!r)
    *bits = mode & 07777;
  free(p);
  return status(r);
}
static int e_open(void *o, const char *path, unsigned mode, void **out) {
  cpm_ext4 *fs = o;
  file_handle *h;
  cpm_file_info info;
  int existed, flags, r;
  *out = NULL;
  if (!(mode & (CPM_READ | CPM_WRITE)) || (mode & ~31U) ||
      ((mode & (CPM_CREATE | CPM_TRUNCATE)) && !(mode & CPM_WRITE)))
    return CPM_INVALID;
  if (fs->read_only && (mode & CPM_WRITE))
    return CPM_READ_ONLY;
  r = e_info(o, path, &info);
  existed = r == CPM_OK;
  if (r && r != CPM_NOT_FOUND)
    return r;
  if (existed && (info.flags & CPM_INFO_DIRECTORY))
    return CPM_INVALID;
  if (existed && (mode & CPM_WRITE) && (info.flags & CPM_INFO_READONLY))
    return CPM_READ_ONLY;
  if (existed && (mode & CPM_CREATE) && !(mode & CPM_TRUNCATE))
    return CPM_EXISTS;
  h = calloc(1, sizeof(*h));
  if (!h)
    return CPM_NOMEM;
  h->path = path_for(fs, path);
  if (!h->path) {
    free(h);
    return CPM_NOMEM;
  }
  flags =
      (mode & CPM_WRITE) ? ((mode & CPM_READ) ? O_RDWR : O_WRONLY) : O_RDONLY;
  if (mode & CPM_APPEND)
    flags |= O_APPEND;
  if (mode & CPM_CREATE)
    flags |= O_CREAT;
  if (mode & CPM_TRUNCATE)
    flags |= O_TRUNC;
  r = ext4_fopen2(&h->file, h->path, flags);
  if (!r && !existed) {
    int s = touch(fs, h->path, 1, 1);
    if (s) {
      ext4_fclose(&h->file);
      free(h->path);
      free(h);
      return s;
    }
  }
  if (r) {
    if (h->file.mp)
      ext4_fclose(&h->file);
    free(h->path);
    free(h);
    return status(r);
  }
  h->fs = fs;
  h->mode = mode;
  h->dirty = (mode & CPM_TRUNCATE) != 0;
  h->next = fs->files;
  fs->files = h;
  ++fs->handles;
  *out = h;
  return CPM_OK;
}
static int e_read(void *o, void *file, void *data, size_t n, size_t *done) {
  file_handle *h = file;
  int r;
  (void)o;
  *done = 0;
  if (!(h->mode & CPM_READ))
    return CPM_ACCESS;
  r = ext4_file_refresh(&h->file);
  if (r)
    return status(r);
  if (h->position >= ext4_fsize(&h->file))
    return CPM_OK;
  r = ext4_fseek(&h->file, (int64_t)h->position, SEEK_SET);
  if (!r)
    r = ext4_fread(&h->file, data, n, done);
  h->position += *done;
  return status(r);
}
static int e_write_at(void *o, void *file, const void *data, size_t n,
                   size_t *done) {
  file_handle *h = file;
  int r = EOK;
  (void)o;
  *done = 0;
  if (!(h->mode & CPM_WRITE))
    return CPM_ACCESS;
  r = ext4_file_refresh(&h->file);
  if (r)
    return status(r);
  if (h->position > INT64_MAX || n > (uint64_t)INT64_MAX - h->position)
    return CPM_RANGE;
  if (h->position > ext4_fsize(&h->file))
    r = ext4_file_grow(&h->file, h->position);
  if (!r)
    r = ext4_fseek(&h->file, (int64_t)h->position, SEEK_SET);
  if (!r)
    r = ext4_fwrite(&h->file, data, n, done);
  h->position += *done;
  if (*done)
    h->dirty = 1;
  return status(r);
}
static int e_append(void *o,void *file,const void *data,size_t size,size_t *done,cpm_offset *after) {
  file_handle *h=file;int r;
  *done=0;
  if(!(h->mode&CPM_WRITE) || !(h->mode&CPM_APPEND)) return CPM_ACCESS;
  if(!size) { *after=narrow(h->position);return CPM_OK; }
  /* The current native FS contract is serialized/cooperative. No yield or
   * external block writer may interleave refresh and write. */
  r=status(ext4_file_refresh(&h->file));if(r) return r;
  h->position=ext4_fsize(&h->file);
  r=e_write_at(o,file,data,size,done);*after=narrow(h->position);return r;
}
static int e_write(void *o,void *file,const void *data,size_t size,size_t *done) {
  file_handle *h=file;cpm_offset after;
  return (h->mode&CPM_APPEND)?e_append(o,file,data,size,done,&after):e_write_at(o,file,data,size,done);
}
static int e_file_flags(void *o,void *file,unsigned *flags,int set) {
  file_handle *h=file;(void)o;
  if(set) {
    if(*flags&~(unsigned)CPM_APPEND) return CPM_INVALID;
    h->mode=(h->mode&~(unsigned)CPM_APPEND)|*flags;
    h->file.flags=(h->file.flags&~(uint32_t)O_APPEND)|((*flags&CPM_APPEND)?(uint32_t)O_APPEND:0);
  } else *flags=h->mode&CPM_APPEND;
  return CPM_OK;
}
static int e_seek(void *o, void *file, cpm_offset position) {
  file_handle *h = file;
  (void)o;
  if (position.hi > INT32_MAX)
    return CPM_RANGE;
  h->position = wide(position);
  return CPM_OK;
}
static int e_size(void *o, void *file, cpm_offset *out) {
  file_handle *h = file;
  (void)o;
  int r = ext4_file_refresh(&h->file);
  if (r)
    return status(r);
  *out = narrow(ext4_fsize(&h->file));
  return CPM_OK;
}
static int e_status_fill(cpm_ext4 *fs, cpm_u32 inode,
                         const struct ext4_file_status *native, cpm_file_status *out) {
  int r;
  *out = (cpm_file_status){0};
  out->size = narrow(native->size);out->blocks = narrow(native->blocks);
  out->inode.lo = inode;out->device.lo = fs->identity;
  out->mode = native->mode;out->links = native->links;
  out->uid = native->uid;out->gid = native->gid;out->block_size = native->block_size;
  r = split_time(native->times[0], &out->accessed);
  if (!r) r = split_time(native->times[1], &out->modified);
  if (!r) r = split_time(native->times[2], &out->changed);
  return r;
}
static int e_file_status(void *o, void *file, cpm_file_status *out) {
  file_handle *h = file;
  struct ext4_file_status native;
  int r = status(ext4_file_status(&h->file, &native));
  return r ? r : e_status_fill(o, h->file.inode, &native, out);
}
static int e_path_status(void *o, const char *path, cpm_file_status *out) {
  struct ext4_file_status native;
  uint32_t inode;
  char *p = path_for(o, path);
  int r;
  if (!p) return CPM_NOMEM;
  r = status(ext4_path_status(p, &native, &inode));
  free(p);
  return r ? r : e_status_fill(o, inode, &native, out);
}
static int e_truncate(void *o, void *file, cpm_offset size) {
  file_handle *h = file;
  uint64_t n = wide(size);
  int r;
  (void)o;
  r = ext4_file_refresh(&h->file);
  if (r)
    return status(r);
  r = n > ext4_fsize(&h->file) ? ext4_file_grow(&h->file, n)
                               : ext4_ftruncate(&h->file, n);
  if (!r)
    h->dirty = 1;
  return status(r);
}
static int e_flush(void *o, void *file) {
  cpm_ext4 *fs = o;
  int r;
  (void)file;
  r = status(ext4_cache_flush(fs->mount));
  if (!r && fs->device.sync)
    r = fs->device.sync(fs->device.opaque);
  return r;
}
static int e_close(void *o, void *file) {
  file_handle *h = file;
  cpm_ext4 *fs = o;
  int r = CPM_OK, closed;
  file_handle **link = &fs->files;
  if (!fs->read_only && fs->original.clock_get) {
    cpm_time now;
    int64_t values[4];
    r = fs->original.clock_get(fs->original.opaque, &now);
    if (!r) r = status(ext4_file_times64(&h->file, values, false));
    if (!r) {
      values[0] = seconds(&now);
      if (h->dirty) values[1] = values[2] = seconds(&now);
      r = status(ext4_file_times64(&h->file, values, true));
    }
  }
  while (*link && *link != h) link = &(*link)->next;
  if (*link) *link = h->next;
  if (!fs->read_only) {
    file_handle *other;
    struct ext4_file_status st;
    for (other = fs->files; other; other = other->next)
      if (other->file.inode == h->file.inode) break;
    if (!other) {
      int cleanup = ext4_file_status(&h->file, &st);
      if (!cleanup && !st.links) cleanup = ext4_file_orphan_finish(&h->file);
      if (!r) r = status(cleanup);
    }
  }
  closed = status(ext4_fclose(&h->file));
  --fs->handles;
  free(h->path);
  free(h);
  return r ? r : closed;
}
static int e_remove_kind(void *o,const char *path,int directory_only) {
  cpm_ext4 *fs=o;cpm_file_info info={0};char *p;int keep_open=0,r=e_info(o,path,&info);
  if(r) return r;
  if(directory_only > 0 && !(info.flags&CPM_INFO_DIRECTORY)) return CPM_NOT_DIRECTORY;
  if(directory_only < 0 && (info.flags&CPM_INFO_DIRECTORY)) return CPM_IS_DIRECTORY;
  if((info.flags&CPM_INFO_DIRECTORY) && fs->directories) {
    cpm_file_status st;dir_handle *h;
    r=e_path_status(o,path,&st);if(r) return r;
    for(h=fs->directories;h;h=h->next) if(h->dir.f.inode==st.inode.lo) return CPM_BUSY;
  }
  if (!(info.flags & CPM_INFO_DIRECTORY) && fs->files) {
    cpm_file_status st;
    file_handle *h;
    r = e_path_status(o, path, &st); if (r) return r;
    if (st.links == 1)
      for (h = fs->files; h; h = h->next)
        if (h->file.inode == st.inode.lo) { keep_open = 1; break; }
  }
  p=path_for(fs,path);if(!p) return CPM_NOMEM;
  r=(info.flags&CPM_INFO_DIRECTORY)?ext4_dir_rmdir(p):
      keep_open?ext4_fremove_open(p):ext4_fremove(p);
  free(p);return status(r);
}
static int e_remove(void *o,const char *path) { return e_remove_kind(o,path,0); }
static int e_rmdir(void *o,const char *path) { return e_remove_kind(o,path,1); }
static int e_unlink(void *o,const char *path) { return e_remove_kind(o,path,-1); }
static int e_rename(void *o, const char *from, const char *to) {
  char *a = path_for(o, from), *b = path_for(o, to);
  int r;
  if (!a || !b) {
    free(a);
    free(b);
    return CPM_NOMEM;
  }
  r = ext4_frename(a, b);
  free(a);
  free(b);
  return status(r);
}
static int e_rename_replace(void *opaque, const char *source, const char *destination) {
  cpm_ext4 *fs = opaque;
  cpm_file_status st;
  file_handle *file;
  dir_handle *directory;
  char *a, *b;
  int64_t now = INT64_MIN;
  cpm_time clock;
  int keep = 0, r;
  if (fs->original.clock_get) {
    r = fs->original.clock_get(fs->original.opaque, &clock);
    if (r) return r;
    now = seconds(&clock);
  }
  r = e_path_status(opaque, destination, &st);
  if (r && r != CPM_NOT_FOUND) return r;
  if (!r) {
    for (file = fs->files; file; file = file->next)
      if (file->file.inode == st.inode.lo) keep = 1;
    for (directory = fs->directories; directory; directory = directory->next)
      if (directory->dir.f.inode == st.inode.lo) keep = 1;
  }
  a = path_for(fs, source); b = path_for(fs, destination);
  if (!a || !b) r = CPM_NOMEM;
  else r = status(ext4_frename_replace(a, b, keep != 0, now));
  free(a); free(b);
  return r;
}
static int e_mkdir(void *o, const char *path) {
  char *p = path_for(o, path);
  int r;
  if (!p)
    return CPM_NOMEM;
  r = ext4_inode_exist(p, EXT4_DE_DIR);
  if (r == ENOENT)
    r = ext4_dir_mk(p);
  free(p);
  return status(r);
}
static int e_dir_open(void *o, const char *path, void **out) {
  cpm_ext4 *fs = o;
  dir_handle *h = calloc(1, sizeof(*h));
  char *p;
  int r;
  *out = NULL;
  if (!h)
    return CPM_NOMEM;
  p = path_for(fs, path);
  if (!p) {
    free(h);
    return CPM_NOMEM;
  }
  r = ext4_dir_open(&h->dir, p);
  free(p);
  if (r) {
    free(h);
    return status(r);
  }
  h->fs = fs;
  h->next=fs->directories;fs->directories=h;
  ++fs->handles;
  *out = h;
  return CPM_OK;
}
static int e_dir_rewind(void *o, void *directory) {
  dir_handle *h=directory;int r;(void)o;
  r=status(ext4_file_refresh(&h->dir.f));
  if(!r) ext4_dir_entry_rewind(&h->dir);
  return r;
}
static int e_dir_status(void *o, void *directory, cpm_file_status *out) {
  dir_handle *h=directory;struct ext4_file_status native;
  int r=status(ext4_file_status(&h->dir.f,&native));
  return r?r:e_status_fill(o,h->dir.f.inode,&native,out);
}
static int e_dir_next(void *o, void *directory, const char **name) {
  dir_handle *h = directory;
  const ext4_direntry *e;
  (void)o;
  for (;;) {
    e = ext4_dir_entry_next(&h->dir);
    if (!e)
      return h->dir.last_error ? status(h->dir.last_error) : CPM_END;
    memcpy(h->name, e->name, e->name_length);
    h->name[e->name_length] = 0;
    if (!strcmp(h->name, ".") || !strcmp(h->name, ".."))
      continue;
    *name = h->name;
    return CPM_OK;
  }
}
static int e_dir_close(void *o, void *directory) {
  dir_handle *h = directory;
  cpm_ext4 *fs = o;
  dir_handle **slot=&fs->directories;
  while(*slot && *slot!=h) slot=&(*slot)->next;
  if(!*slot) return CPM_INVALID;
  *slot=h->next;
  int r = EOK;
  if (!fs->read_only) {
    dir_handle *other;
    struct ext4_file_status st;
    for (other = fs->directories; other; other = other->next)
      if (other->dir.f.inode == h->dir.f.inode) break;
    if (!other) {
      r = ext4_file_status(&h->dir.f, &st);
      if (!r && !st.links) r = ext4_file_orphan_finish(&h->dir.f);
    }
  }
  { int closed = ext4_dir_close(&h->dir); if (!r) r = closed; }
  --fs->handles;
  free(h);
  return status(r);
}
static int e_disk(void *o, const char *path, cpm_disk_info *out) {
  cpm_ext4 *fs = o;
  struct ext4_mount_stats s;
  int r = ext4_mount_point_stats(fs->mount, &s);
  (void)path;
  if (!r) {
    out->total_bytes = narrow(s.blocks_count * s.block_size);
    out->free_bytes = narrow(s.free_blocks_count * s.block_size);
    out->block_size = s.block_size;
  }
  return status(r);
}
static int e_cache(void *o, size_t *count, int set) {
  cpm_ext4 *fs = o;
  uint32_t n;
  int r;
#if SIZE_MAX > UINT32_MAX
  if (*count > UINT32_MAX)
    return CPM_RANGE;
#endif
  n = (uint32_t)*count;
  r = ext4_cache_resize(fs->mount, &n, set != 0);
#if SIZE_MAX < UINT32_MAX
  if (n > SIZE_MAX)
    return CPM_RANGE;
#endif
  if (!r)
    *count = (size_t)n;
  return status(r);
}
static int e_allocation(void *o, cpm_allocation_request *request) {
  cpm_ext4 *fs = o;
  struct ext4_fs *native = fs->block.fs;
  struct ext4_sblock *sb = &native->sb;
  struct ext4_block_group_ref group;
  struct ext4_block bitmap;
  cpm_u8 *bits = request->bits;
  uint64_t first = wide(request->first_block),
           total = ext4_sb_get_blocks_cnt(sb), block, index;
  uint32_t per = ext4_get32(sb, blocks_per_group),
           base = ext4_get32(sb, first_data_block), which, bit;
  size_t byte;
  unsigned n;
  int r, closed;
  request->written = 0;
  request->block_size = ext4_sb_get_block_size(sb);
  if ((request->size && !bits) || !per || first > total)
    return CPM_INVALID;
  for (byte = 0; byte < request->size && first < total; ++byte) {
    bits[byte] = 0;
    for (n = 0; n < 8; ++n, ++first) {
      if (first >= total || first < base) {
        bits[byte] |= (cpm_u8)(1U << n);
        continue;
      }
      index = first - base;
      which = (uint32_t)(index / per);
      bit = (uint32_t)(index % per);
      r = ext4_fs_get_block_group_ref(native, which, &group);
      if (r)
        return status(r);
      if (ext4_bg_has_flag(group.block_group, EXT4_BLOCK_GROUP_BLOCK_UNINIT)) {
        ext4_fs_put_block_group_ref(&group);
        return CPM_UNSUPPORTED;
      }
      block = ext4_bg_get_block_bitmap(group.block_group, sb);
      r = ext4_block_get(&fs->block, &bitmap, block);
      if (!r) {
        if (((const cpm_u8 *)bitmap.data)[bit / 8] & (1U << (bit & 7)))
          bits[byte] |= (cpm_u8)(1U << n);
        r = ext4_block_set(&fs->block, &bitmap);
      }
      closed = ext4_fs_put_block_group_ref(&group);
      if (!r)
        r = closed;
      if (r)
        return status(r);
    }
    ++request->written;
  }
  return CPM_OK;
}
static int e_timestamps(void *o, const char *path, cpm_time times[3], int set) {
  cpm_ext4 *fs = o;
  int64_t values[4];
  char *p = path_for(fs, path);
  unsigned i;
  int r;
  if (!p)
    return CPM_NOMEM;
  if (set) {
    cpm_date check;
    for (i = 0; i < 3; ++i)
      if (cpm_time_to_date(&times[i], &check)) {
        free(p);
        return CPM_RANGE;
      }
    values[0] = seconds(&times[1]);
    values[1] = values[2] = seconds(&times[2]);
    values[3] = seconds(&times[0]);
    r = status(ext4_times64(p, values, true));
  } else {
    r = status(ext4_times64(p, values, false));
    if (!r)
      r = split_time(values[3], &times[0]);
    if (!r)
      r = split_time(values[0], &times[1]);
    if (!r)
      r = split_time(values[1], &times[2]);
  }
  free(p);
  return r;
}
static int e_readlink(void *o, const char *path, void *data, size_t *size) {
  cpm_file_info info = {0};
  char *p;
  size_t n;
  int r = e_info(o, path, &info);
  if (r)
    return r;
  if (!(info.flags & CPM_INFO_SYMLINK) || !size)
    return CPM_INVALID;
#if SIZE_MAX < UINT64_MAX
  if (wide(info.size) > SIZE_MAX)
    return CPM_RANGE;
#endif
  n = (size_t)wide(info.size);
  if (!data) {
    *size = n;
    return CPM_OK;
  }
  if (*size < n) {
    *size = n;
    return CPM_RANGE;
  }
  p = path_for(o, path);
  if (!p)
    return CPM_NOMEM;
  r = status(ext4_readlink(p, data, n, size));
  free(p);
  return r;
}
static int e_symlink(void *o, const char *target, const char *path) {
  cpm_ext4 *fs = o;
  cpm_file_info info;
  struct ext4_sblock *sb;
  char *p;
  int r;
  if (fs->read_only)
    return CPM_READ_ONLY;
  r=status(ext4_get_sblock(fs->mount,&sb));
  if(r) return r;
  /* Slow symlink targets must fit, including NUL, in one ext4 block.
   * Reject before creating a directory entry on non-journalled volumes. */
  if(strlen(target)>=ext4_sb_get_block_size(sb)) return CPM_NAME_TOO_LONG;
  r = e_info(o, path, &info);
  if (!r)
    return CPM_EXISTS;
  if (r != CPM_NOT_FOUND)
    return r;
  p = path_for(fs, path);
  if (!p)
    return CPM_NOMEM;
  r = status(ext4_fsymlink(target, p));
  free(p);
  return r;
}
static int e_link(void *o, const char *source, const char *destination) {
  cpm_ext4 *fs = o;
  char *a, *b;
  int r;
  if (fs->read_only)
    return CPM_READ_ONLY;
  a = path_for(fs, source);
  b = path_for(fs, destination);
  if (!a || !b)
    r = CPM_NOMEM;
  else
    r = status(ext4_flink(a, b));
  free(a);
  free(b);
  return r;
}
int cpm_ext4_mount(cpm_platform *p, const cpm_block_device *device,
                   int read_only, cpm_ext4 **out) {
  cpm_ext4 *fs;
  struct ext4_sblock *sb;
  uint64_t count;
  int r, registered = 0, mounted = 0;
  if (!p || !device || !out || !device->read || !device->sector_size ||
      (device->sector_size & (device->sector_size - 1)) ||
      (!read_only && !device->write))
    return CPM_INVALID;
  *out = NULL;
  count = wide(device->sector_count);
#if SIZE_MAX < UINT32_MAX
  if (device->sector_size > SIZE_MAX)
    return CPM_RANGE;
#endif
  if (!count || count > UINT64_MAX / device->sector_size)
    return CPM_RANGE;
  fs = calloc(1, sizeof(*fs));
  if (!fs)
    return CPM_NOMEM;
  fs->original = *p;
  fs->owner = p;
  fs->device = *device;
  fs->read_only = read_only != 0;
  fs->interface.ph_bbuf = malloc(device->sector_size);
  if (!fs->interface.ph_bbuf) {
    free(fs);
    return CPM_NOMEM;
  }
  fs->interface.open = block_open;
  fs->interface.close = block_close;
  fs->interface.bread = block_read;
  fs->interface.bwrite = block_write;
  fs->interface.ph_bsize = device->sector_size;
  fs->interface.ph_bcnt = count;
  fs->interface.p_user = fs;
  fs->block.bdif = &fs->interface;
  fs->block.part_size = count * device->sector_size;
  fs->identity = next_device++;
  (void)snprintf(fs->name, sizeof(fs->name), "cpm%08lx",
                 (unsigned long)fs->identity);
  (void)snprintf(fs->mount, sizeof(fs->mount), "/%s/", fs->name);
  r = ext4_device_register(&fs->block, fs->name);
  if (!r) {
    registered = 1;
    r = ext4_mount(fs->name, fs->mount, read_only != 0);
  }
  if (!r) {
    mounted = 1;
    r = ext4_get_sblock(fs->mount, &sb);
  }
  if (!r && !read_only && ext4_get16(sb, inode_size) < 160)
    r = ENOTSUP;
  if (!r && !read_only) {
    r = ext4_recover(fs->mount);
    if (r == ENOTSUP)
      r = EOK; /* no journal */
    if (!r) {
      r = ext4_journal_start(fs->mount);
      if (!r)
        fs->journal = 1;
    }
    if (!r) r = ext4_orphan_recover(fs->mount);
  }
  if (r) {
    if (fs->journal) ext4_journal_stop(fs->mount);
    if (mounted)
      ext4_umount(fs->mount);
    if (registered)
      ext4_device_unregister(fs->name);
    free(fs->interface.ph_bbuf);
    free(fs);
    return status(r);
  }
  p->filesystem_opaque = fs;
  p->open = e_open;
  p->read = e_read;
  p->write = e_write;
  p->append = e_append;
  p->file_flags = e_file_flags;
  p->seek = e_seek;
  p->size = e_size;
  p->file_status = e_file_status;
  p->path_status = e_path_status;
  p->close = e_close;
  p->remove = e_remove;
  p->remove_directory = e_rmdir;
  p->remove_file = e_unlink;
  p->rename = e_rename;
  p->rename_replace = e_rename_replace;
  p->info = e_info;
  p->link_info = e_info;
  p->readlink = e_readlink;
  p->symlink = e_symlink;
  p->link = e_link;
  p->make_directory = e_mkdir;
  p->directory_open = e_dir_open;
  p->directory_pin = e_dir_open;
  p->directory_next = e_dir_next;
  p->directory_close = e_dir_close;
  p->directory_rewind = e_dir_rewind;
  p->directory_status = e_dir_status;
  p->truncate = e_truncate;
  p->flush = e_flush;
  p->disk_info = e_disk;
  p->permissions = e_permissions;
  p->ownership = e_ownership;
  p->attributes = e_attributes;
  p->metadata = e_metadata;
  p->timestamps = e_timestamps;
  p->cache_configure = e_cache;
  p->allocation_map = e_allocation;
  *out = fs;
  return CPM_OK;
}
int cpm_ext4_unmount(cpm_ext4 *fs) {
  int r;
  if (!fs)
    return CPM_INVALID;
  if (fs->handles)
    return CPM_BUSY;
  r = e_flush(fs, NULL);
  if (r)
    return r;
  if (fs->journal) {
    r = status(ext4_journal_stop(fs->mount));
    if (r)
      return r;
    fs->journal = 0;
  }
  r = status(ext4_umount(fs->mount));
  if (r)
    return r;
  r = status(ext4_device_unregister(fs->name));
  if (r)
    return r;
  if (fs->owner->filesystem_opaque == fs)
    *fs->owner = fs->original;
  free(fs->interface.ph_bbuf);
  free(fs);
  return CPM_OK;
}

int cpm_ext4_format(const cpm_block_device *device, cpm_u32 block_size,
                    const cpm_u8 uuid[16], const char *label) {
  cpm_ext4 *storage;
  struct ext4_fs *native;
  struct ext4_mkfs_info info;
  uint64_t count;
  int r;
  if (!device || !device->read || !device->write || !uuid || !label ||
      (block_size != 1024 && block_size != 2048 && block_size != 4096) ||
      !device->sector_size ||
      (device->sector_size & (device->sector_size - 1)) ||
      block_size % device->sector_size || strlen(label) > 16)
    return CPM_INVALID;
#if SIZE_MAX < UINT32_MAX
  if (device->sector_size > SIZE_MAX)
    return CPM_RANGE;
#endif
  count = wide(device->sector_count);
  if (!count || count > UINT64_MAX / device->sector_size ||
      count * device->sector_size < UINT64_C(33554432) ||
      count * device->sector_size / block_size > UINT32_MAX)
    return CPM_RANGE;
  storage = calloc(1, sizeof(*storage));
  native = calloc(1, sizeof(*native));
  if (!storage || !native) {
    free(storage);
    free(native);
    return CPM_NOMEM;
  }
  storage->device = *device;
  storage->interface.ph_bbuf = malloc(device->sector_size);
  if (!storage->interface.ph_bbuf) {
    free(storage);
    free(native);
    return CPM_NOMEM;
  }
  storage->interface.open = block_open;
  storage->interface.close = block_close;
  storage->interface.bread = block_read;
  storage->interface.bwrite = block_write;
  storage->interface.ph_bsize = device->sector_size;
  storage->interface.ph_bcnt = count;
  storage->interface.p_user = storage;
  storage->block.bdif = &storage->interface;
  storage->block.part_size = count * device->sector_size;
  memset(&info, 0, sizeof(info));
  info.block_size = block_size;
  info.inode_size = 256;
  info.journal = true;
  info.label = label;
  memcpy(info.uuid, uuid, 16);
  r = status(ext4_mkfs(native, &storage->block, &info, F_SET_EXT4));
  if (!r && device->sync)
    r = device->sync(device->opaque);
  free(storage->interface.ph_bbuf);
  free(native);
  free(storage);
  return r;
}
