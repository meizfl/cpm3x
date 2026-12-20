/* SPDX-License-Identifier: GPL-3.0-only */
#include "session.h"

static size_t length(const char *s) {
  size_t n = 0;
  while (s[n])
    ++n;
  return n;
}
static void hex_digest(const cpm_u8 digest[32], char *out) {
  static const char hex[] = "0123456789abcdef";
  unsigned i;
  for (i = 0; i < 32; ++i) {
    out[i * 2] = hex[digest[i] >> 4];
    out[i * 2 + 1] = hex[digest[i] & 15];
  }
}
/* Fallback for hosted filesystems without xattrs. Digest components keep
 * native 255-byte names from overflowing a sidecar filename. */
static int sidecar(cpm_context *c, const char *path, const char *key, int make,
                   char **out) {
  char *full, *p;
  cpm_u8 hash[32];
  size_t i, prefix = 0, n;
  int s = cpm_resolve(c, path, &full);
  if (s)
    return s;
  n = length(full);
  for (i = 0; i < n; ++i)
    if (full[i] == '/' || (!c->vfs && full[i] == '\\'))
      prefix = i + 1;
  if (prefix > SIZE_MAX - 143) {
    cpm_free(c, full);
    return CPM_RANGE;
  }
  p = c->platform.allocate(c->platform.opaque, prefix + 143);
  if (!p) {
    cpm_free(c, full);
    return CPM_NOMEM;
  }
  for (i = 0; i < prefix; ++i)
    p[i] = full[i];
  n = prefix;
  {
    const char *meta = ".cpm3x-meta";
    for (i = 0; meta[i]; ++i)
      p[n++] = meta[i];
  }
  p[n] = 0;
  if (make) {
    if (!c->platform.make_directory)
      s = CPM_UNSUPPORTED;
    else
      s = c->platform.make_directory(cpm_filesystem(&c->platform), p);
  }
  p[n++] = '/';
  cpm_sha256(full + prefix, length(full + prefix), hash);
  hex_digest(hash, p + n);
  n += 64;
  p[n] = 0;
  if (make && !s)
    s = c->platform.make_directory(cpm_filesystem(&c->platform), p);
  if (key) {
    p[n++] = '/';
    cpm_sha256(key, length(key), hash);
    hex_digest(hash, p + n);
    n += 64;
    p[n] = 0;
  }
  cpm_free(c, full);
  if (s)
    cpm_free(c, p);
  else
    *out = p;
  return s;
}
int cpm_metadata(cpm_context *c, const char *path, const char *key, void *data,
                 size_t *size, int set) {
  cpm_platform *p = &c->platform;
  char *full;
  void *file = NULL;
  cpm_offset bytes;
  size_t n, done;
  int s, closed;
  if (!path || !key || !size || (*size && !data))
    return CPM_INVALID;
  if (set) {
    s = cpm_drive_writable(c, path);
    if (s)
      return s;
  }
  if (p->metadata) {
    s = cpm_resolve(c, path, &full);
    if (s)
      return s;
    s = p->metadata(cpm_filesystem(p), full, key, data, size, set);
    cpm_free(c, full);
    if (s != CPM_UNSUPPORTED)
      return s;
  }
  if (!p->open || !p->close || (set ? !p->write : (!p->read || !p->size)))
    return CPM_UNSUPPORTED;
  s = sidecar(c, path, key, set, &full);
  if (s)
    return s;
  s = p->open(cpm_filesystem(p), full,
              set ? CPM_WRITE | CPM_CREATE | CPM_TRUNCATE : CPM_READ, &file);
  cpm_free(c, full);
  if (s)
    return s;
  if (set)
    s = cpm_write_all(c, file, data, *size);
  else {
    s = p->size(cpm_filesystem(p), file, &bytes);
    if (!s && bytes.hi)
      s = CPM_RANGE;
#if SIZE_MAX < UINT32_MAX
    if (!s && bytes.lo > SIZE_MAX)
      s = CPM_RANGE;
#endif
    if (!s) {
      n = (size_t)bytes.lo;
      if (n > *size) {
        *size = n;
        s = CPM_RANGE;
      } else {
        *size = n;
        while (n && !s) {
          done = 0;
          s = p->read(cpm_filesystem(p), file, data, n, &done);
          if (!s && (!done || done > n))
            s = CPM_CORRUPT;
          if (!s) {
            data = (cpm_u8 *)data + done;
            n -= done;
          }
        }
      }
    }
  }
  closed = p->close(cpm_filesystem(p), file);
  return s ? s : closed;
}
/* Filename sidecars cannot be replaced atomically with the data inode. */
int cpm_metadata_has_sidecar(cpm_context *c, const char *path, int *present) {
  char *dir = NULL;
  cpm_file_info info;
  int r = sidecar(c, path, NULL, 0, &dir);
  *present = 0;
  if (!r) r = c->platform.info(cpm_filesystem(&c->platform), dir, &info);
  if (!r) *present = 1;
  else if (r == CPM_NOT_FOUND) r = CPM_OK;
  cpm_free(c, dir);
  return r;
}
int cpm_metadata_move(cpm_context *c, const char *from, const char *to) {
  char *a = NULL, *b = NULL;
  cpm_file_info info;
  int s;
  if (!c->platform.info || !c->platform.rename)
    return CPM_OK;
  s = sidecar(c, from, NULL, 0, &a);
  if (!s)
    s = c->platform.info(cpm_filesystem(&c->platform), a, &info);
  if (s == CPM_NOT_FOUND) {
    cpm_free(c, a);
    return CPM_OK;
  }
  if (!s)
    s = sidecar(c, to, NULL, 1, &b);
  if (!s) {
    /* Remove the empty destination metadata directory just created. */
    if (c->platform.remove)
      (void)c->platform.remove(cpm_filesystem(&c->platform), b);
    s = c->platform.rename(cpm_filesystem(&c->platform), a, b);
  }
  cpm_free(c, a);
  cpm_free(c, b);
  return s;
}
void cpm_metadata_forget(cpm_context *c, const char *path) {
  char *dir = NULL, *file;
  void *d = NULL;
  const char *name;
  size_t a, b, i;
  cpm_platform *p = &c->platform;
  if (!p->directory_open || !p->directory_next || !p->directory_close ||
      !p->remove)
    return;
  if (sidecar(c, path, NULL, 0, &dir))
    return;
  if (!p->directory_open(cpm_filesystem(p), dir, &d)) {
    a = length(dir);
    while (!p->directory_next(cpm_filesystem(p), d, &name)) {
      b = length(name);
      if (a > SIZE_MAX - 2 || b > SIZE_MAX - a - 2)
        break;
      file = p->allocate(p->opaque, a + b + 2);
      if (!file)
        break;
      for (i = 0; i < a; ++i)
        file[i] = dir[i];
      file[a] = '/';
      for (i = 0; i <= b; ++i)
        file[a + 1 + i] = name[i];
      (void)p->remove(cpm_filesystem(p), file);
      cpm_free(c, file);
    }
    (void)p->directory_close(cpm_filesystem(p), d);
    (void)p->remove(cpm_filesystem(p), dir);
  }
  cpm_free(c, dir);
}
int cpm_attributes(cpm_context *c, const char *path, unsigned *flags, int set) {
  char *full;
  cpm_u8 value;
  size_t n = 1;
  int s;
  if (!flags)
    return CPM_INVALID;
  if (set) {
    s = cpm_drive_writable(c, path);
    if (s)
      return s;
  }
  if (!set)
    *flags = 0;
  if (c->platform.attributes) {
    s = cpm_resolve(c, path, &full);
    if (s)
      return s;
    s = c->platform.attributes(cpm_filesystem(&c->platform), full, flags, set);
    cpm_free(c, full);
    if (s != CPM_UNSUPPORTED)
      return s;
  }
  value = (cpm_u8)*flags;
  s = cpm_metadata(c, path, "user.cpm3x.attributes", &value, &n, set);
  if (s == CPM_NOT_FOUND && !set)
    return CPM_OK;
  if (!s && !set) {
    if (n != 1)
      return CPM_CORRUPT;
    *flags = value | (*flags & CPM_INFO_READONLY);
  }
  return s;
}
int cpm_timestamps(cpm_context *c, const char *path, cpm_time times[3],
                   int set) {
  char *full;
  cpm_u8 data[24];
  size_t n = sizeof(data), i;
  int s;
  if (set) {
    s = cpm_drive_writable(c, path);
    if (s)
      return s;
  }
  if (c->platform.timestamps) {
    s = cpm_resolve(c, path, &full);
    if (s)
      return s;
    s = c->platform.timestamps(cpm_filesystem(&c->platform), full, times, set);
    cpm_free(c, full);
    if (s != CPM_UNSUPPORTED)
      return s;
  }
  if (set)
    for (i = 0; i < 3; ++i) {
      cpm_date check;
      if (cpm_time_to_date(&times[i], &check))
        return CPM_RANGE;
      cpm_time_encode(&times[i], data + i * 8);
    }
  s = cpm_metadata(c, path, "user.cpm3x.times", data, &n, set);
  if (!s && !set) {
    if (n != sizeof(data))
      return CPM_CORRUPT;
    for (i = 0; i < 3; ++i)
      if (cpm_time_decode(data + i * 8, &times[i]))
        return CPM_CORRUPT;
  }
  return s;
}
int cpm_disk_status(cpm_context *c, const char *path, cpm_disk_info *out) {
  char *full;
  int s;
  if (!out)
    return CPM_INVALID;
  if (!c->platform.disk_info)
    return CPM_UNSUPPORTED;
  s = cpm_resolve(c, path, &full);
  if (s)
    return s;
  s = c->platform.disk_info(cpm_filesystem(&c->platform), full, out);
  cpm_free(c, full);
  return s;
}
int cpm_truncate(cpm_context *c, const char *path, cpm_offset length) {
  void *file;
  int s, closed;
  if (!c->platform.truncate || !c->platform.close)
    return CPM_UNSUPPORTED;
  s = cpm_open(c, path, CPM_WRITE, &file);
  if (s)
    return s;
  s = c->platform.truncate(cpm_filesystem(&c->platform), file, length);
  closed = c->platform.close(cpm_filesystem(&c->platform), file);
  return s ? s : closed;
}
int cpm_flush(cpm_context *c) {
  return c->platform.flush
             ? c->platform.flush(cpm_filesystem(&c->platform), NULL)
             : CPM_UNSUPPORTED;
}
int cpm_password(cpm_context *c, const void *password, size_t size) {
  cpm_session *s;
  if (size && !password)
    return CPM_INVALID;
  s = cpm_get_session(c);
  if (!s)
    return CPM_NOMEM;
  cpm_sha256(password, size, s->password);
  s->password_set = 1;
  return CPM_OK;
}
int cpm_authorize(cpm_context *c, const char *path, unsigned operation) {
  cpm_u8 stored[33], different = 0;
  size_t n = sizeof(stored), i;
  int r = cpm_metadata(c, path, "user.cpm3x.password", stored, &n, 0);
  cpm_session *s = c->session;
  unsigned mask = operation == 1 ? 128U : operation == 2 ? 192U : 224U;
  if (r == CPM_NOT_FOUND)
    return CPM_OK;
  if (r)
    return r;
  if (n != sizeof(stored))
    return CPM_CORRUPT;
  if (!(stored[0] & mask))
    return CPM_OK;
  if (!s || !s->password_set)
    return CPM_ACCESS;
  for (i = 0; i < 32; ++i)
    different |= stored[i + 1] ^ s->password[i];
  return different ? CPM_ACCESS : CPM_OK;
}
int cpm_file_password(cpm_context *c, const char *path, const void *password,
                      size_t size, unsigned mode) {
  cpm_u8 value[33];
  cpm_file_info info;
  char *full = NULL;
  size_t n = sizeof(value);
  int s = cpm_authorize(c, path, 4);
  if (s)
    return s;
  if (size && !password)
    return CPM_INVALID;
  if (mode & ~224U)
    return CPM_INVALID;
  if (!c->platform.info)
    return CPM_UNSUPPORTED;
  s = cpm_resolve(c, path, &full);
  if (s)
    return s;
  s = c->platform.info(cpm_filesystem(&c->platform), full, &info);
  cpm_free(c, full);
  if (s)
    return s;
  value[0] = (cpm_u8)mode;
  cpm_sha256(password, size, value + 1);
  return cpm_metadata(c, path, "user.cpm3x.password", value, &n, 1);
}
