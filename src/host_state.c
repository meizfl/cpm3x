/* SPDX-License-Identifier: GPL-3.0-only */
#include "cpm3x_host.h"
#include "cpm3x_namespace.h"
#include "session.h"
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifndef _WIN32
#include <unistd.h>
#include <sys/types.h>
#endif

typedef struct {
  char *text;
  size_t length;
  const cpm_context *context;
} state_writer;
static int append(state_writer *w, const char *s, size_t n) {
  char *next;
  if (n > SIZE_MAX - 1 - w->length)
    return CPM_RANGE;
  next = realloc(w->text, w->length + n + 1);
  if (!next)
    return CPM_NOMEM;
  memcpy(next + w->length, s, n);
  w->length += n;
  next[w->length] = 0;
  w->text = next;
  return CPM_OK;
}
static int field(state_writer *w, const char *s) {
  char number[3 * sizeof(size_t) + 2];
  size_t n = strlen(s);
  int count = snprintf(number, sizeof(number), "%zu:", n), status;
  if (count < 0 || (size_t)count >= sizeof(number))
    return CPM_RANGE;
  status = append(w, number, (size_t)count);
  return status ? status : append(w, s, n);
}
static int mount_field(void *o, const char *name, const char *path) {
  state_writer *w = o;
  char *drive = malloc(strlen(name) + 2);
  int s;
  if (!drive)
    return CPM_NOMEM;
  strcpy(drive, name);
  strcat(drive, ":");
  s = field(w, name);
  if (!s)
    s = field(w, path);
  if (!s)
    s = field(w, cpm_drive_writable((cpm_context *)w->context, drive) ==
                         CPM_READ_ONLY
                     ? "1"
                     : "0");
  if (!s) {
    char *cwd = NULL;
    s = cpm_getcwd((cpm_context *)w->context, name, &cwd);
    if (!s)
      s = field(w, cwd);
    cpm_free((cpm_context *)w->context, cwd);
  }
  free(drive);
  return s;
}
static int number(state_writer *w, size_t n) {
  char text[3 * sizeof(size_t) + 2];
  int count = snprintf(text, sizeof(text), "%zu", n);
  return count < 0 || (size_t)count >= sizeof(text) ? CPM_RANGE
                                                    : field(w, text);
}
static int session_export(state_writer *w, const cpm_session *s) {
  static const char digits[] = "0123456789abcdef";
  char hex[321];
  size_t i;
  int r;
  const size_t values[] = {
      s->multi_sector,    s->error_mode,        s->console_mode,
      s->delimiter,       s->page_length,       s->console_width,
      (size_t)s->display, (size_t)s->sub_first, (size_t)s->password_set};
  for (i = 0; i < sizeof(values) / sizeof(values[0]); ++i) {
    r = number(w, values[i]);
    if (r)
      return r;
  }
  for (i = 0; i < 160; ++i) {
    unsigned b = i < 128 ? s->scb[i] : s->password[i - 128];
    hex[i * 2] = digits[b >> 4];
    hex[i * 2 + 1] = digits[b & 15];
  }
  hex[320] = 0;
  r = field(w, hex);
  if (!r)
    r = field(w, s->search_path ? s->search_path : "");
  if (!r)
    r = field(w, s->temporary_drive ? s->temporary_drive : "");
  return r;
}
int cpm_host_export(const cpm_context *c, char **out) {
  char header[80];
  state_writer w = {NULL, 0, c};
  cpm_session defaults = {0};
  const cpm_session *session = c->session;
  if (!session) {
    defaults.scb[5] = 0x31;
    defaults.scb[0x1a] = 79;
    defaults.scb[0x1c] = 23;
    defaults.scb[0x4d] = defaults.scb[0x4e] = defaults.scb[0x4f] = 0xff;
    defaults.multi_sector = 1;
    defaults.delimiter = 36;
    defaults.page_length = 24;
    defaults.console_width = 80;
    defaults.display = 1;
    session = &defaults;
  }
  int count, s;
  *out = NULL;
  count = snprintf(header, sizeof(header), "CPM3X_STATE=4;%ld;%lu;",
                   (long)c->clock_delta.days,
                   (unsigned long)c->clock_delta.seconds);
  if (count < 0 || (size_t)count >= sizeof(header))
    return CPM_RANGE;
  s = append(&w, header, (size_t)count);
  if (!s)
    s = field(&w, c->current_drive ? c->current_drive : "");
  if (!s)
    s = field(&w, c->user_area ? c->user_area : "0");
  if (!s)
    s = session_export(&w, session);
  if (!s)
    s = cpm_visit_mounts(c, mount_field, &w);
  if (s) {
    free(w.text);
    return s;
  }
  *out = w.text;
  return CPM_OK;
}
static int read_field(const char **cursor, char **out) {
  const char *p = *cursor;
  size_t n = 0, available;
  char *copy;
  *out = NULL;
  if (*p < '0' || *p > '9')
    return CPM_INVALID;
  while (*p >= '0' && *p <= '9') {
    unsigned digit = (unsigned)(*p++ - '0');
    if (n > (SIZE_MAX - digit) / 10)
      return CPM_RANGE;
    n = n * 10 + digit;
  }
  if (*p++ != ':')
    return CPM_INVALID;
  available = strlen(p);
  if (n > available || n == SIZE_MAX)
    return CPM_INVALID;
  copy = malloc(n + 1);
  if (!copy)
    return CPM_NOMEM;
  memcpy(copy, p, n);
  copy[n] = 0;
  *out = copy;
  *cursor = p + n;
  return CPM_OK;
}
static int read_number(const char **cursor, size_t *out) {
  char *text, *p;
  size_t n = 0;
  int r = read_field(cursor, &text);
  if (r)
    return r;
  p = text;
  if (!*p)
    r = CPM_INVALID;
  while (!r && *p) {
    unsigned d = (unsigned char)*p++ - '0';
    if (d > 9 || n > (SIZE_MAX - d) / 10)
      r = CPM_RANGE;
    else
      n = n * 10 + d;
  }
  free(text);
  *out = n;
  return r;
}
static int unhex(char c) {
  return c >= '0' && c <= '9'   ? c - '0'
         : c >= 'a' && c <= 'f' ? c - 'a' + 10
                                : -1;
}
static int session_import(cpm_context *c, const char **cursor) {
  cpm_session *s = cpm_get_session(c);
  size_t v[9], i;
  char *hex = NULL;
  int r;
  if (!s)
    return CPM_NOMEM;
  for (i = 0; i < 9; ++i) {
    r = read_number(cursor, &v[i]);
    if (r)
      return r;
  }
  if (!v[0] || v[0] > 128 || v[1] > 255 || v[2] > 65535 || v[3] > 255 ||
      !v[4] || !v[5] || v[6] > 1 || v[7] > 1 || v[8] > 1)
    return CPM_RANGE;
  r = read_field(cursor, &hex);
  if (r)
    return r;
  if (strlen(hex) != 320) {
    free(hex);
    return CPM_INVALID;
  }
  for (i = 0; i < 160; ++i) {
    int a = unhex(hex[i * 2]), b = unhex(hex[i * 2 + 1]);
    if (a < 0 || b < 0) {
      free(hex);
      return CPM_INVALID;
    }
    if (i < 128)
      s->scb[i] = (cpm_u8)(a * 16 + b);
    else
      s->password[i - 128] = (cpm_u8)(a * 16 + b);
  }
  free(hex);
  s->multi_sector = (unsigned)v[0];
  s->error_mode = (unsigned)v[1];
  s->console_mode = (unsigned)v[2];
  s->delimiter = (unsigned)v[3];
  s->page_length = v[4];
  s->console_width = v[5];
  s->display = (int)v[6];
  s->sub_first = (int)v[7];
  s->password_set = (int)v[8];
  r = read_field(cursor, &s->search_path);
  if (!r)
    r = read_field(cursor, &s->temporary_drive);
  return r;
}
int cpm_host_init(cpm_context *c, const char *root) {
  struct saved_cwd {
    struct saved_cwd *next;
    char *path;
  } *cwds = NULL, *item, *next;
  cpm_platform platform;
  const char *state = getenv("CPM3X_STATE"), *cursor;
  char *end, *current = NULL, *user = NULL, *name = NULL, *path = NULL,
             *protection = NULL;
  long delta;
  unsigned long seconds;
  int s;
  cpm_host_platform(&platform);
  s = cpm_init(c, &platform);
  if (s)
    return s;
#ifndef _WIN32
  {
    int count = getgroups(0, NULL);
    gid_t *groups = NULL;
    c->identity.uid = (cpm_u32)getuid();
    c->identity.euid = c->identity.suid = (cpm_u32)geteuid();
    c->identity.gid = (cpm_u32)getgid();
    c->identity.egid = c->identity.sgid = (cpm_u32)getegid();
    if (count < 0 || (size_t)count > SIZE_MAX / sizeof(*groups) ||
        (size_t)count > SIZE_MAX / sizeof(*c->identity.groups)) { cpm_destroy(c); return CPM_IO; }
    if (count) {
      groups = malloc((size_t)count * sizeof(*groups));
      c->identity.groups = c->platform.allocate(c->platform.opaque, (size_t)count * sizeof(*c->identity.groups));
      if (!groups || !c->identity.groups) { free(groups); cpm_destroy(c); return CPM_NOMEM; }
      if (getgroups(count, groups) != count) { free(groups); cpm_destroy(c); return CPM_IO; }
      for (int i = 0; i < count; ++i) c->identity.groups[i] = (cpm_u32)groups[i];
      free(groups); c->identity.group_count = (size_t)count;
    }
  }
#endif
  if (root || !state) {
    s = cpm_mount(c, "A", root ? root : ".");
    if (s)
      cpm_destroy(c);
    return s;
  }
  if (strncmp(state, "1;", 2) && strncmp(state, "2;", 2) &&
      strncmp(state, "3;", 2) && strncmp(state, "4;", 2)) {
    cpm_destroy(c);
    return CPM_INVALID;
  }
  cursor = state + 2;
  errno = 0;
  delta = strtol(cursor, &end, 10);
  if (errno || end == cursor || *end != ';' || delta < -4000000L ||
      delta > 4000000L) {
    cpm_destroy(c);
    return CPM_RANGE;
  }
  cursor = end + 1;
  errno = 0;
  seconds = strtoul(cursor, &end, 10);
  if (errno || end == cursor || *end != ';' || seconds >= 86400UL) {
    cpm_destroy(c);
    return CPM_RANGE;
  }
  cursor = end + 1;
  s = read_field(&cursor, &current);
  if (!s && state[0] >= '2')
    s = read_field(&cursor, &user);
  if (!s && state[0] >= '3')
    s = session_import(c, &cursor);
  while (!s && *cursor) {
    s = read_field(&cursor, &name);
    if (!s)
      s = read_field(&cursor, &path);
    if (!s)
      s = cpm_mount(c, name, path);
    if (!s && state[0] >= '3') {
      s = read_field(&cursor, &protection);
      if (!s && strcmp(protection, "0") && strcmp(protection, "1"))
        s = CPM_INVALID;
      if (!s)
        s = cpm_drive_protect(c, name, protection[0] == '1');
      free(protection);
      protection = NULL;
    }
    if (!s && state[0] == '4') {
      item = malloc(sizeof(*item));
      if (!item)
        s = CPM_NOMEM;
      else {
        item->path = NULL;
        item->next = cwds;
        cwds = item;
        s = read_field(&cursor, &item->path);
      }
    }
    free(name);
    free(path);
    name = NULL;
    path = NULL;
  }
  if (!s && *current)
    s = cpm_select_drive(c, current);
  if (!s && !c->current_drive)
    s = cpm_mount(c, "A", ".");
  if (!s && user)
    s = cpm_select_user(c, user);
  for (item = cwds; item; item = next) {
    next = item->next;
    if (!s)
      s = cpm_chdir(c, item->path);
    free(item->path);
    free(item);
  }
  if (!s && *current)
    s = cpm_select_drive(c, current);
  free(current);
  free(user);
  if (s) {
    cpm_destroy(c);
    return s;
  }
  c->clock_delta.days = (int32_t)delta;
  c->clock_delta.seconds = (cpm_u32)seconds;
  return CPM_OK;
}
