/* SPDX-License-Identifier: GPL-3.0-only */
#include "text.h"
static cpm_offset serial;
int cpm_tempfile(cpm_context *c, const char *near, char **name, void **file) {
  cpm_text text = {0};
  char digits[21], *p;
  size_t i, prefix = 0;
  int s;
  *name = NULL;
  *file = NULL;
  for (i = 0; near[i]; ++i)
    if (near[i] == '/' || near[i] == '\\' || near[i] == ':')
      prefix = i + 1;
  for (;;) {
    text.length = 0;
    s = cpm_text_append(c, &text, near, prefix);
    if (!s)
      s = cpm_text_string(c, &text, ".cpm3x-tmp-");
    p = cpm_format_number(serial, digits);
    if (!s)
      s = cpm_text_string(c, &text, p);
    if (!s)
      s = cpm_text_string(c, &text, ".tmp");
    if (!s)
      s = cpm_offset_add(&serial, 1);
    if (!s)
      s = cpm_open(c, text.data, CPM_READ | CPM_WRITE | CPM_CREATE, file);
    if (s != CPM_EXISTS)
      break;
  }
  if (s) {
    cpm_text_free(c, &text);
    return s;
  }
  *name = text.data;
  return CPM_OK;
}
int cpm_commit_file(cpm_context *c, const char *temporary,
                    const char *destination, int backup) {
  char *full = NULL, *old = NULL;
  void *placeholder;
  cpm_text bak = {0};
  cpm_file_info info;
  cpm_u8 password[33];
  size_t n = sizeof(password), i, dot = SIZE_MAX;
  unsigned flags = 0;
  cpm_u32 permissions = 0;
  int have_permissions = 0;
  int s, exists = 0, moved = 0, restored;
  if (!c->platform.info)
    return CPM_UNSUPPORTED;
  s = cpm_check_write(c, destination);
  if (s)
    return s;
  s = cpm_authorize(c, destination, 4);
  if (s)
    return s;
  s = cpm_resolve(c, destination, &full);
  if (s)
    return s;
  s = c->platform.info(cpm_filesystem(&c->platform), full, &info);
  cpm_free(c, full);
  if (s == CPM_NOT_FOUND)
    return cpm_rename(c, temporary, destination);
  if (s)
    return s;
  exists = 1;
  if (c->platform.permissions) {
    s = cpm_resolve(c, destination, &full);
    if (s)
      return s;
    s = c->platform.permissions(cpm_filesystem(&c->platform), full,
                                &permissions, 0);
    cpm_free(c, full);
    full = NULL;
    if (!s)
      have_permissions = 1;
    else if (s != CPM_UNSUPPORTED)
      return s;
  }
  if (have_permissions) {
    s = cpm_resolve(c, temporary, &full);
    if (s)
      return s;
    s = c->platform.permissions(cpm_filesystem(&c->platform), full,
                                &permissions, 1);
    cpm_free(c, full);
    full = NULL;
    if (s)
      return s;
  }
  s = cpm_metadata(c, destination, "user.cpm3x.password", password, &n, 0);
  if (!s) {
    if (n != sizeof(password))
      return CPM_CORRUPT;
    s = cpm_metadata(c, temporary, "user.cpm3x.password", password, &n, 1);
  } else if (s == CPM_NOT_FOUND)
    s = CPM_OK;
  if (s)
    return s;
  s = cpm_attributes(c, destination, &flags, 0);
  if (s)
    return s;
  if (backup) {
    for (i = 0; destination[i]; ++i) {
      if (destination[i] == '/' || destination[i] == '\\' ||
          destination[i] == ':')
        dot = SIZE_MAX;
      else if (destination[i] == '.')
        dot = i;
    }
    s = cpm_text_append(c, &bak, destination, dot == SIZE_MAX ? i : dot);
    if (!s)
      s = cpm_text_string(c, &bak, ".BAK");
    if (!s && cpm_equal(bak.data, destination))
      s = CPM_INVALID;
    if (!s) {
      int deleted = cpm_remove(c, bak.data);
      if (deleted != CPM_OK && deleted != CPM_NOT_FOUND)
        s = deleted;
    }
    old = bak.data;
  } else {
    s = cpm_tempfile(c, destination, &old, &placeholder);
    if (!s)
      s = c->platform.close(cpm_filesystem(&c->platform), placeholder);
    if (!s)
      s = cpm_remove(c, old);
  }
  if (!s && exists) {
    s = cpm_rename(c, destination, old);
    if (!s)
      moved = 1;
  }
  if (!s)
    s = cpm_rename(c, temporary, destination);
  if (s && moved) {
    restored = cpm_rename(c, old, destination);
    if (restored)
      s = CPM_IO;
  } else if (!s) {
    if (flags)
      s = cpm_attributes(c, destination, &flags, 1);
    if (!backup && moved) {
      int deleted = cpm_remove(c, old);
      if (!s)
        s = deleted;
    }
  }
  if (backup)
    cpm_text_free(c, &bak);
  else
    cpm_free(c, old);
  return s;
}
