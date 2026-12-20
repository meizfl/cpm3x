/* SPDX-License-Identifier: GPL-3.0-only */
#include "cpm3x_fd.h"
#include "cpm3x_identity.h"
#include "cpm3x_image.h"
#include <stdlib.h>
#include <string.h>
typedef char pointer64[sizeof(uintptr_t) == 8 ? 1 : -1];
typedef struct {
  size_t offset, size, file, link, info, entry;
  uint64_t flags;
  unsigned type;
  unsigned char *data;
} section;
static uint64_t le(const unsigned char *p, unsigned bytes) {
  uint64_t n = 0;
  for (unsigned i = 0; i < bytes; ++i)
    n |= (uint64_t)p[i] << (8 * i);
  return n;
}
static void put(unsigned char *p, uint64_t value, unsigned bytes) {
  for (unsigned i = 0; i < bytes; ++i)
    p[i] = (unsigned char)(value >> (8 * i));
}
static int span(size_t at, size_t count, size_t bytes) {
  return at <= bytes && count <= bytes - at;
}
static int symbol(const unsigned char *raw, size_t length, section *sections,
                  size_t count, section *table, size_t index,
                  cpm_image_resolver resolve, void *opaque, uintptr_t *address,
                  const char **name) {
  const unsigned char *s;
  section *strings;
  size_t number, value, names;
  int r;
  if (table->type != 2 || table->entry != 24 || table->size % 24 ||
      index >= table->size / 24 || table->link >= count)
    return CPM_CORRUPT;
  strings = &sections[table->link];
  if (strings->type != 3 || !span(strings->file, strings->size, length))
    return CPM_CORRUPT;
  s = raw + table->file + index * 24;
  names = (size_t)le(s, 4);
  if (names >= strings->size ||
      !memchr(raw + strings->file + names, 0, strings->size - names))
    return CPM_CORRUPT;
  *name = (const char *)(raw + strings->file + names);
  number = (size_t)le(s + 6, 2);
  value = (size_t)le(s + 8, 8);
  if (!number) {
    if (!**name) {
      *address = 0;
      return CPM_OK;
    }
    r = resolve ? resolve(opaque, *name, address) : CPM_NOT_FOUND;
    if (r == CPM_NOT_FOUND && (s[4] >> 4) == 2) {
      *address = 0;
      return CPM_OK;
    }
    return r;
  }
  if (number == 0xfff1) {
    *address = (uintptr_t)value;
    return CPM_OK;
  }
  if (number >= count || !sections[number].data ||
      value > sections[number].size ||
      le(s + 16, 8) > sections[number].size - value)
    return CPM_CORRUPT;
  *address = (uintptr_t)(sections[number].data + value);
  return CPM_OK;
}
void cpm_image_destroy(cpm_image *image) {
  if (!image)
    return;
  free(image->allocation);
  *image = (cpm_image){0};
}
int cpm_image_decode(const void *input, size_t length,
                     cpm_image_resolver resolve, void *opaque, cpm_image *out) {
  const unsigned char *raw = input;
  section *sections = NULL;
  size_t count, table, total = 0, alignment = 1;
  uintptr_t base;
  int r = CPM_CORRUPT;
  if (!out || (!input && length))
    return CPM_INVALID;
  *out = (cpm_image){0};
  if (length < 64 || memcmp(raw, "\177ELF", 4) || raw[4] != 2 || raw[5] != 1 ||
      raw[6] != 1 || le(raw + 16, 2) != 1 || le(raw + 18, 2) != 62 ||
      le(raw + 20, 4) != 1 || le(raw + 52, 2) != 64 || le(raw + 58, 2) != 64)
    return CPM_UNSUPPORTED;
  table = (size_t)le(raw + 40, 8);
  count = (size_t)le(raw + 60, 2);
  if (!count || !span(table, count * 64, length))
    return CPM_CORRUPT;
  sections = calloc(count, sizeof(*sections));
  if (!sections)
    return CPM_NOMEM;
  for (size_t i = 0; i < count; ++i) {
    const unsigned char *s = raw + table + i * 64;
    section *d = &sections[i];
    size_t align = (size_t)le(s + 48, 8);
    d->type = (unsigned)le(s + 4, 4);
    d->flags = le(s + 8, 8);
    d->file = (size_t)le(s + 24, 8);
    d->size = (size_t)le(s + 32, 8);
    d->link = (size_t)le(s + 40, 4);
    d->info = (size_t)le(s + 44, 4);
    d->entry = (size_t)le(s + 56, 8);
    if (d->type != 8 && !span(d->file, d->size, length))
      goto done;
    if (!(d->flags & 2))
      continue;
    if ((d->type != 1 && d->type != 8 && d->type != 7) || (d->flags & 0x400)) {
      r = CPM_UNSUPPORTED;
      goto done;
    }
    if (!align)
      align = 1;
    if (align & (align - 1))
      goto done;
    if (align > alignment)
      alignment = align;
    if (total > SIZE_MAX - (align - 1)) {
      r = CPM_RANGE;
      goto done;
    }
    total = (total + align - 1) & ~(align - 1);
    d->offset = total;
    if (d->size > SIZE_MAX - total) {
      r = CPM_RANGE;
      goto done;
    }
    total += d->size;
  }
  if (!total || alignment > SIZE_MAX - total) {
    r = CPM_RANGE;
    goto done;
  }
  out->allocation = calloc(1, total + alignment);
  if (!out->allocation) {
    r = CPM_NOMEM;
    goto done;
  }
  if ((uintptr_t)out->allocation > UINTPTR_MAX - (alignment - 1)) {
    r = CPM_RANGE;
    goto done;
  }
  base = ((uintptr_t)out->allocation + alignment - 1) &
         ~(uintptr_t)(alignment - 1);
  out->bytes = total;
  for (size_t i = 0; i < count; ++i)
    if (sections[i].flags & 2) {
      section *d = &sections[i];
      d->data = (unsigned char *)base + d->offset;
      if (d->type != 8)
        memcpy(d->data, raw + d->file, d->size);
    }
  for (size_t i = 0; i < count; ++i) {
    section *rel = &sections[i];
    if (rel->type == 9) {
      r = CPM_UNSUPPORTED;
      goto done;
    }
    if (rel->type != 4)
      continue;
    if (rel->info >= count || rel->link >= count || rel->entry != 24 ||
        rel->size % 24)
      goto done;
    section *target = &sections[rel->info], *symbols = &sections[rel->link];
    if (!(target->flags & 2))
      continue;
    if (!span(symbols->file, symbols->size, length))
      goto done;
    for (size_t n = 0; n < rel->size; n += 24) {
      const unsigned char *item = raw + rel->file + n;
      uint64_t offset = le(item, 8), info = le(item + 8, 8), value;
      unsigned type = (unsigned)(info & UINT32_MAX), width;
      uintptr_t address;
      const char *name;
      if (!type)
        continue;
      width = type == 1 ? 8 : 4;
      if (type != 1 && type != 2 && type != 4 && type != 10 && type != 11) {
        r = CPM_UNSUPPORTED;
        goto done;
      }
      if (offset > SIZE_MAX || !span((size_t)offset, width, target->size))
        goto done;
      r = symbol(raw, length, sections, count, symbols, (size_t)(info >> 32),
                 resolve, opaque, &address, &name);
      if (r)
        goto done;
      r = CPM_CORRUPT;
      value = (uint64_t)address + le(item + 16, 8);
      if (type == 2 || type == 4)
        value -= (uint64_t)(uintptr_t)(target->data + (size_t)offset);
      if (type == 10 && value > UINT32_MAX) {
        r = CPM_RANGE;
        goto done;
      }
      if ((type == 2 || type == 4 || type == 11) && value > INT32_MAX &&
          value < UINT64_C(0xffffffff80000000)) {
        r = CPM_RANGE;
        goto done;
      }
      put(target->data + (size_t)offset, value, width);
    }
  }
  for (size_t i = 0; i < count; ++i)
    if (sections[i].type == 2) {
      section *s = &sections[i];
      if (s->entry != 24 || s->size % 24 || !span(s->file, s->size, length))
        goto done;
      for (size_t n = 0; n < s->size / 24; ++n) {
        const unsigned char *item = raw + s->file + n * 24;
        uintptr_t address;
        const char *name;
        /* Do not resolve unused undefined symbols discarded by section GC. */
        if (!le(item + 6, 2))
          continue;
        if (s->link >= count || sections[s->link].type != 3)
          goto done;
        section *strings = &sections[s->link];
        size_t name_offset = (size_t)le(item, 4);
        if (name_offset >= strings->size ||
            !memchr(raw + strings->file + name_offset, 0,
                    strings->size - name_offset))
          goto done;
        if (strcmp((const char *)raw + strings->file + name_offset, "main"))
          continue;
        r = symbol(raw, length, sections, count, s, n, resolve, opaque,
                   &address, &name);
        if (r)
          goto done;
        r = CPM_CORRUPT;
        if (!strcmp(name, "main")) {
          size_t sh = (size_t)le(item + 6, 2), offset = (size_t)le(item + 8, 8);
          if ((item[4] & 15) != 2 || sh >= count || !(sections[sh].flags & 4) ||
              offset >= sections[sh].size || out->entry)
            goto done;
          out->entry = address;
        }
      }
    }
  r = out->entry ? CPM_OK : CPM_NOT_FOUND;
done:
  free(sections);
  if (r)
    cpm_image_destroy(out);
  return r;
}
int cpm_image_load(cpm_context *context, const char *path,
                   cpm_image_resolver resolve, void *opaque, cpm_image *out) {
  int fd, r;
  size_t size, used = 0, n = 0;
  cpm_fd_info info = {0};
  unsigned char *raw = NULL;
  if (!out)
    return CPM_INVALID;
  *out = (cpm_image){0};
  r = cpm_fd_initialize(context);
  if (!r)
    r = cpm_fd_open(context, path, CPM_FD_READ, 0, &fd);
  if (r)
    return r;
  r = cpm_fd_stat(context, fd, &info);
  if (!r && (info.status.mode & 0170000) != 0100000)
    r = CPM_ACCESS;
  if (!r)
    r = cpm_identity_access(context, &info.status, 1);
  size = (size_t)(((uint64_t)info.status.size.hi << 32) | info.status.size.lo);
  if (!r) {
    raw = malloc(size ? size : 1);
    if (!raw)
      r = CPM_NOMEM;
  }
  while (!r && used < size) {
    r = cpm_fd_read(context, fd, raw + used, size - used, &n);
    if (!r && !n)
      r = CPM_CORRUPT;
    used += n;
  }
  {
    int closed = cpm_fd_close(context, fd);
    if (!r)
      r = closed;
  }
  if (!r)
    r = cpm_image_decode(raw, size, resolve, opaque, out);
  free(raw);
  return r;
}
