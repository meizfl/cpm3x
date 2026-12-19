/* SPDX-License-Identifier: GPL-3.0-only */
#include "text.h"
size_t cpm_strlen(const char *s) {
  size_t n = 0;
  while (s[n])
    ++n;
  return n;
}
int cpm_equal(const char *a, const char *b) {
  unsigned x, y;
  do {
    x = (unsigned char)*a++;
    y = (unsigned char)*b++;
    if (x >= 'a' && x <= 'z')
      x = x - 'a' + 'A';
    if (y >= 'a' && y <= 'z')
      y = y - 'a' + 'A';
    if (x != y)
      return 0;
  } while (x);
  return 1;
}
int cpm_text_append(cpm_context *c, cpm_text *b, const void *data,
                    size_t size) {
  size_t need, n, i;
  char *p;
  if (b->length == SIZE_MAX || size > SIZE_MAX - b->length - 1)
    return CPM_RANGE;
  need = b->length + size + 1;
  if (need > b->capacity) {
    n = b->capacity ? b->capacity : 32;
    while (n < need) {
      if (n > SIZE_MAX / 2) {
        n = need;
        break;
      }
      n *= 2;
    }
    p = c->platform.resize(c->platform.opaque, b->data, n);
    if (!p)
      return CPM_NOMEM;
    b->data = p;
    b->capacity = n;
  }
  for (i = 0; i < size; ++i)
    b->data[b->length + i] = ((const char *)data)[i];
  b->length += size;
  b->data[b->length] = 0;
  return CPM_OK;
}
int cpm_text_string(cpm_context *c, cpm_text *b, const char *s) {
  return cpm_text_append(c, b, s, cpm_strlen(s));
}
void cpm_text_free(cpm_context *c, cpm_text *b) {
  cpm_free(c, b->data);
  b->data = NULL;
  b->length = b->capacity = 0;
}
int cpm_read_all(cpm_context *c, const char *path, cpm_text *b) {
  cpm_u8 *data;
  void *file;
  size_t n;
  int s, closed;
  if (!c->platform.read || !c->platform.close)
    return CPM_UNSUPPORTED;
  data = c->platform.allocate(c->platform.opaque, 512);
  if (!data)
    return CPM_NOMEM;
  s = cpm_open(c, path, CPM_READ, &file);
  if (!s) {
    for (;;) {
      n = 0;
      s = c->platform.read(cpm_filesystem(&c->platform), file, data, 512, &n);
      if (s || !n)
        break;
      if (n > 512) {
        s = CPM_IO;
        break;
      }
      s = cpm_text_append(c, b, data, n);
      if (s)
        break;
    }
    closed = c->platform.close(cpm_filesystem(&c->platform), file);
    if (!s)
      s = closed;
  }
  cpm_free(c, data);
  if (!s)
    s = cpm_text_append(c, b, "", 0);
  return s;
}
int cpm_write_file(cpm_context *c, const char *path, const void *data, size_t n,
                   unsigned flags) {
  void *file;
  int s, closed;
  if (!c->platform.close)
    return CPM_UNSUPPORTED;
  s = cpm_open(c, path, CPM_WRITE | flags, &file);
  if (s)
    return s;
  s = cpm_write_all(c, file, data, n);
  if (!s && c->platform.flush)
    s = c->platform.flush(cpm_filesystem(&c->platform), file);
  closed = c->platform.close(cpm_filesystem(&c->platform), file);
  return s ? s : closed;
}
int cpm_number(const char *s, size_t *out) {
  size_t n = 0;
  unsigned digit;
  if (!*s)
    return CPM_INVALID;
  while (*s) {
    if (*s < '0' || *s > '9')
      return CPM_INVALID;
    digit = (unsigned)(*s++ - '0');
    if (n > (SIZE_MAX - digit) / 10)
      return CPM_RANGE;
    n = n * 10 + digit;
  }
  *out = n;
  return CPM_OK;
}
char *cpm_format_number(cpm_offset n, char digits[21]) {
  size_t pos = 20;
  unsigned rem, bit;
  cpm_offset q;
  digits[pos] = 0;
  do {
    q.hi = q.lo = 0;
    rem = 0;
    for (bit = 64; bit; --bit) {
      unsigned b = bit - 1;
      rem = rem * 2 + (unsigned)((b >= 32 ? n.hi >> (b - 32) : n.lo >> b) & 1);
      if (rem >= 10) {
        rem -= 10;
        if (b >= 32)
          q.hi |= UINT32_C(1) << (b - 32);
        else
          q.lo |= UINT32_C(1) << b;
      }
    }
    digits[--pos] = (char)('0' + rem);
    n = q;
  } while (n.hi || n.lo);
  return digits + pos;
}
int cpm_print_number(cpm_context *c, cpm_offset n) {
  char digits[21];
  return cpm_print(c, cpm_format_number(n, digits));
}
int cpm_wildcard(const char *pattern, const char *name) {
  const char *star = NULL, *retry = NULL;
  while (*name) {
    if (*pattern == '?' || *pattern == *name) {
      ++pattern;
      ++name;
    } else if (*pattern == '*') {
      star = pattern++;
      retry = name;
    } else if (star) {
      pattern = star + 1;
      name = ++retry;
    } else
      return 0;
  }
  while (*pattern == '*')
    ++pattern;
  return !*pattern;
}
int cpm_glob(cpm_context *c, const char *spec,
             int (*visit)(cpm_context *, const char *, void *), void *o) {
  cpm_text parent = {0}, name = {0};
  const char *entry, *pattern;
  char *full = NULL;
  void *d = NULL;
  size_t i, prefix = 0;
  int s, closed, found = 0, wild = 0;
  for (i = 0; spec[i]; ++i) {
    if (spec[i] == '/' || spec[i] == '\\' || spec[i] == ':')
      prefix = i + 1;
    if (spec[i] == '*' || spec[i] == '?')
      wild = 1;
  }
  if (!wild)
    return visit(c, spec, o);
  if (!c->platform.directory_open || !c->platform.directory_next ||
      !c->platform.directory_close)
    return CPM_UNSUPPORTED;
  s = cpm_text_append(c, &parent, spec, prefix);
  pattern = spec + prefix;
  if (!s)
    s = cpm_resolve(c, parent.data, &full);
  if (!s)
    s = c->platform.directory_open(cpm_filesystem(&c->platform), full, &d);
  cpm_free(c, full);
  while (!s) {
    s = c->platform.directory_next(cpm_filesystem(&c->platform), d, &entry);
    if (s == CPM_END) {
      s = found ? CPM_OK : CPM_NOT_FOUND;
      break;
    }
    if (s)
      break;
    if (!cpm_wildcard(pattern, entry) || cpm_equal(entry, ".cpm3x-meta") ||
        cpm_equal(entry, ".cpm3x-users"))
      continue;
    name.length = 0;
    s = cpm_text_string(c, &name, parent.data);
    if (!s)
      s = cpm_text_string(c, &name, entry);
    if (!s) {
      found = 1;
      s = visit(c, name.data, o);
    }
  }
  if (d) {
    closed = c->platform.directory_close(cpm_filesystem(&c->platform), d);
    if (!s)
      s = closed;
  }
  cpm_text_free(c, &parent);
  cpm_text_free(c, &name);
  return s;
}
