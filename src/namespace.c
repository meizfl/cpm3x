/* SPDX-License-Identifier: GPL-3.0-only */
#include "cpm3x_namespace.h"
#include "cpm3x_vfs.h"
#include "text.h"
typedef struct cpm_cwd {
  struct cpm_cwd *next;
  char *drive, *path;
} cpm_cwd;
static int drive_exists(void *opaque, const char *name, const char *root) {
  const char **query = opaque;
  (void)root;
  if (cpm_equal(name, query[0]))
    query[1] = name;
  return CPM_OK;
}
static int select_name(cpm_context *c, const char *drive, const char **out) {
  const char *query[2] = {drive, NULL};
  int r;
  if (!drive || !*drive)
    return CPM_NOT_FOUND;
  r = cpm_visit_mounts(c, drive_exists, query);
  if (r)
    return r;
  if (!query[1])
    return CPM_NOT_FOUND;
  *out = query[1];
  return CPM_OK;
}
static const char *cwd(cpm_session *s, const char *drive) {
  cpm_cwd *p;
  for (p = s->cwd; p; p = p->next)
    if (cpm_equal(p->drive, drive))
      return p->path;
  return "/";
}
int cpm_getcwd(cpm_context *c, const char *drive, char **out) {
  cpm_session *s = cpm_get_session(c);
  cpm_text text = {0};
  const char *selected;
  int r;
  if (!out)
    return CPM_INVALID;
  *out = NULL;
  if (!s)
    return CPM_NOMEM;
  r = select_name(c, drive ? drive : c->current_drive, &selected);
  if (!r)
    r = cpm_text_string(c, &text, selected);
  if (!r)
    r = cpm_text_string(c, &text, ":");
  if (!r)
    r = cpm_text_string(c, &text, cwd(s, selected));
  if (r)
    cpm_text_free(c, &text);
  else
    *out = text.data;
  return r;
}
static void parent(cpm_text *text, size_t root) {
  if (text->length <= root)
    return;
  while (text->length > root && text->data[text->length - 1] != '/')
    --text->length;
  if (text->length > root)
    --text->length;
  text->data[text->length] = 0;
}
int cpm_native_path(cpm_context *c, const char *path, char **out) {
  cpm_session *s = cpm_get_session(c);
  cpm_text name = {0}, text = {0};
  const char *selected, *p, *start, *base;
  size_t i = 0, root, n;
  int r;
  if (!path || !out)
    return CPM_INVALID;
  if(c->vfs) return cpm_vfs_lookup(c,path,CPM_VFS_MISSING,out);
  *out = NULL;
  if (!s)
    return CPM_NOMEM;
  while (path[i] && path[i] != ':' && path[i] != '/' && path[i] != '\\')
    ++i;
  p = path;
  if (path[i] == ':') {
    r = cpm_text_append(c, &name, path, i);
    if (r)
      return r;
    r = select_name(c, name.data, &selected);
    p = path + i + 1;
  } else
    r = select_name(c, c->current_drive, &selected);
  cpm_text_free(c, &name);
  if (r)
    return r;
  r = cpm_text_string(c, &text, selected);
  if (!r)
    r = cpm_text_string(c, &text, ":/");
  if (r) {
    cpm_text_free(c, &text);
    return r;
  }
  root = text.length;
  base = (*p == '/' || *p == '\\') ? "/" : cwd(s, selected);
  if (base[1])
    r = cpm_text_string(c, &text, base + 1);
  while (!r && *p) {
    while (*p == '/' || *p == '\\')
      ++p;
    start = p;
    while (*p && *p != '/' && *p != '\\')
      ++p;
    n = (size_t)(p - start);
    if (!n || (n == 1 && start[0] == '.'))
      continue;
    if (n == 2 && start[0] == '.' && start[1] == '.') {
      parent(&text, root);
      continue;
    }
    if (text.length > root)
      r = cpm_text_string(c, &text, "/");
    if (!r)
      r = cpm_text_append(c, &text, start, n);
  }
  if (r)
    cpm_text_free(c, &text);
  else
    *out = text.data;
  return r;
}
int cpm_chdir(cpm_context *c, const char *path) {
  cpm_session *s = cpm_get_session(c);
  cpm_cwd *p, *created = NULL;
  char *native = NULL, *backend = NULL;
  size_t colon = 0;
  cpm_text drive = {0}, directory = {0};
  cpm_file_info info;
  int r;
  if (!s)
    return CPM_NOMEM;
  if (!c->platform.info)
    return CPM_UNSUPPORTED;
  r = cpm_native_path(c, path, &native);
  if (r)
    return r;
  r = cpm_resolve(c, native, &backend);
  if (!r)
    r = c->platform.info(cpm_filesystem(&c->platform), backend, &info);
  if (!r && !(info.flags & CPM_INFO_DIRECTORY))
    r = CPM_INVALID;
  cpm_free(c, backend);
  if (r) {
    cpm_free(c, native);
    return r;
  }
  while (native[colon] != ':')
    ++colon;
  r = cpm_text_append(c, &drive, native, colon);
  if (!r)
    r = cpm_text_string(c, &directory, native + colon + 1);
  cpm_free(c, native);
  if (r)
    goto done;
  for (p = s->cwd; p; p = p->next)
    if (cpm_equal(p->drive, drive.data))
      break;
  if (!p) {
    created = c->platform.allocate(c->platform.opaque, sizeof(*created));
    if (!created) {
      r = CPM_NOMEM;
      goto done;
    }
  }
  r = cpm_select_drive(c, drive.data);
  if (r) {
    cpm_free(c, created);
    goto done;
  }
  if (created) {
    p = created;
    p->next = s->cwd;
    s->cwd = p;
    p->drive = drive.data;
    drive.data = NULL;
    p->path = NULL;
  }
  cpm_free(c, p->path);
  p->path = directory.data;
  directory.data = NULL;
done:
  cpm_text_free(c, &drive);
  cpm_text_free(c, &directory);
  return r;
}
void cpm_destroy_cwd(cpm_context *c) {
  cpm_session *s = c->session;
  cpm_cwd *p, *next;
  if (!s)
    return;
  for (p = s->cwd; p; p = next) {
    next = p->next;
    cpm_free(c, p->drive);
    cpm_free(c, p->path);
    cpm_free(c, p);
  }
  s->cwd = NULL;
}
int cpm_mkdir(cpm_context *c, const char *path) {
  char *full;
  int r;
  if (!path || !*path)
    return CPM_INVALID;
  if (!c->platform.make_directory)
    return CPM_UNSUPPORTED;
  r = cpm_drive_writable(c, path);
  if (r)
    return r;
  r = cpm_resolve(c, path, &full);
  if (r)
    return r;
  r = c->platform.make_directory(cpm_filesystem(&c->platform), full);
  cpm_free(c, full);
  return r;
}
int cpm_rmdir(cpm_context *c, const char *path) {
  cpm_file_info info;
  char *full;
  int r;
  if (!path || !*path || !c->platform.info)
    return CPM_INVALID;
  r = cpm_resolve(c, path, &full);
  if (r)
    return r;
  if (c->vfs && c->platform.link_info)
    r = c->platform.link_info(cpm_filesystem(&c->platform), full, &info);
  else
    r = c->platform.info(cpm_filesystem(&c->platform), full, &info);
  cpm_free(c, full);
  if (!r && !(info.flags & CPM_INFO_DIRECTORY))
    r = CPM_INVALID;
  return r ? r : cpm_remove(c, path);
}
int cpm_system_layout(cpm_context *c) {
  static const char *const paths[] = {"A:/System",
                                      "A:/System/Boot",
                                      "A:/System/Kernel",
                                      "A:/System/Drivers",
                                      "A:/System/Drivers/Network",
                                      "A:/System/Firmware",
                                      "A:/System/Bin",
                                      "A:/System/Sbin",
                                      "A:/System/Lib",
                                      "A:/System/Include",
                                      "A:/System/Config",
                                      "A:/System/Config/Network",
                                      "A:/System/Config/Security",
                                      "A:/System/Config/IPFilter",
                                      "A:/System/Config/OpenRC",
                                      "A:/System/Config/OpenRC/conf.d",
                                      "A:/System/Services",
                                      "A:/System/Services/Init",
                                      "A:/System/Services/Runlevels",
                                      "A:/System/Resources",
                                      "A:/System/Resources/Fonts",
                                      "A:/System/Resources/Locale",
                                      "A:/System/Resources/Icons",
                                      "A:/System/Resources/Man",
                                      "A:/System/Devices",
                                      "A:/System/Runtime",
                                      "A:/System/Runtime/OpenRC",
                                      "A:/System/State",
                                      "A:/System/State/Temp",
                                      "A:/System/Logs",
                                      "A:/System/Cache",
                                      "A:/System/Recovery",
                                      "A:/Applications",
                                      "A:/Applications/Local",
                                      "A:/Users",
                                      "A:/Users/Root",
                                      "A:/Shared",
                                      "A:/Packages",
                                      "A:/Packages/Database",
                                      "A:/Packages/Cache",
                                      "A:/Packages/Repositories",
                                      "A:/Volumes",
                                      "A:/Temp"};
  size_t i;
  int r;
  for (i = 0; i < sizeof(paths) / sizeof(paths[0]); ++i) {
    r = cpm_mkdir(c, paths[i]);
    if (r)
      return r;
  }
  return CPM_OK;
}
