/* SPDX-License-Identifier: GPL-3.0-only */
#include "cpm3x_identity.h"
int cpm_identity_clone(cpm_context *child, const cpm_context *parent) {
  cpm_u32 *groups = NULL;
  if (!child || !parent) return CPM_INVALID;
  if (parent->identity.group_count > SIZE_MAX / sizeof(*groups)) return CPM_RANGE;
  if (parent->identity.group_count) {
    groups = child->platform.allocate(child->platform.opaque, parent->identity.group_count * sizeof(*groups));
    if (!groups) return CPM_NOMEM;
    for (size_t i = 0; i < parent->identity.group_count; ++i) groups[i] = parent->identity.groups[i];
  }
  cpm_free(child, child->identity.groups);
  child->identity = parent->identity;
  child->identity.groups = groups;
  return CPM_OK;
}
static int allowed(cpm_u32 id, cpm_u32 real, cpm_u32 effective, cpm_u32 saved) {
  return id == CPM_ID_KEEP || id == real || id == effective || id == saved;
}
int cpm_identity_setresuid(cpm_context *c, cpm_u32 real, cpm_u32 effective, cpm_u32 saved) {
  if (!c) return CPM_INVALID;
  if (c->identity.euid &&
      (!allowed(real, c->identity.uid, c->identity.euid, c->identity.suid) ||
       !allowed(effective, c->identity.uid, c->identity.euid, c->identity.suid) ||
       !allowed(saved, c->identity.uid, c->identity.euid, c->identity.suid))) return CPM_PERMISSION;
  if (real != CPM_ID_KEEP) c->identity.uid = real;
  if (effective != CPM_ID_KEEP) c->identity.euid = effective;
  if (saved != CPM_ID_KEEP) c->identity.suid = saved;
  return CPM_OK;
}
int cpm_identity_setresgid(cpm_context *c, cpm_u32 real, cpm_u32 effective, cpm_u32 saved) {
  if (!c) return CPM_INVALID;
  if (c->identity.euid &&
      (!allowed(real, c->identity.gid, c->identity.egid, c->identity.sgid) ||
       !allowed(effective, c->identity.gid, c->identity.egid, c->identity.sgid) ||
       !allowed(saved, c->identity.gid, c->identity.egid, c->identity.sgid))) return CPM_PERMISSION;
  if (real != CPM_ID_KEEP) c->identity.gid = real;
  if (effective != CPM_ID_KEEP) c->identity.egid = effective;
  if (saved != CPM_ID_KEEP) c->identity.sgid = saved;
  return CPM_OK;
}
int cpm_identity_setuid(cpm_context *c, cpm_u32 id) {
  if (!c || id == CPM_ID_KEEP) return CPM_INVALID;
  if (!c->identity.euid) return cpm_identity_setresuid(c, id, id, id);
  if (id != c->identity.uid && id != c->identity.suid) return CPM_PERMISSION;
  c->identity.euid = id;
  return CPM_OK;
}
int cpm_identity_setgid(cpm_context *c, cpm_u32 id) {
  if (!c || id == CPM_ID_KEEP) return CPM_INVALID;
  if (!c->identity.euid) return cpm_identity_setresgid(c, id, id, id);
  if (id != c->identity.gid && id != c->identity.sgid) return CPM_PERMISSION;
  c->identity.egid = id;
  return CPM_OK;
}
int cpm_identity_setgroups(cpm_context *c, const cpm_u32 *input, size_t count) {
  cpm_u32 *groups = NULL;
  if (!c || (count && !input)) return CPM_INVALID;
  if (c->identity.euid) return CPM_PERMISSION;
  if (count > SIZE_MAX / sizeof(*groups)) return CPM_RANGE;
  if (count) {
    groups = c->platform.allocate(c->platform.opaque, count * sizeof(*groups));
    if (!groups) return CPM_NOMEM;
    for (size_t i = 0; i < count; ++i) {
      if (input[i] == CPM_ID_KEEP) { cpm_free(c, groups); return CPM_INVALID; }
      groups[i] = input[i];
    }
  }
  cpm_free(c, c->identity.groups);
  c->identity.groups = groups; c->identity.group_count = count;
  return CPM_OK;
}
int cpm_identity_in_group(const cpm_context *c, cpm_u32 group) {
  if (group == c->identity.egid) return 1;
  for (size_t i = 0; i < c->identity.group_count; ++i)
    if (group == c->identity.groups[i]) return 1;
  return 0;
}
int cpm_identity_access(const cpm_context *c, const cpm_file_status *st, unsigned request) {
  cpm_u32 bits;
  if (!c || !st || (request & ~7U)) return CPM_INVALID;
  if (!c->identity.euid) {
    if ((request & 1) && (st->mode & 0170000) != 0040000 && !(st->mode & 0111)) return CPM_ACCESS;
    return CPM_OK;
  }
  bits = st->uid == c->identity.euid ? st->mode >> 6 :
         cpm_identity_in_group(c, st->gid) ? st->mode >> 3 : st->mode;
  return ((unsigned)bits & request) == request ? CPM_OK : CPM_ACCESS;
}
