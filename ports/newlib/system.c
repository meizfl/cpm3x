/* SPDX-License-Identifier: GPL-3.0-only */
#define _GNU_SOURCE 1
#define _DEFAULT_SOURCE 1
#include <errno.h>
#include <stdint.h>
#include <string.h>
#include <sys/resource.h>
#include <sys/utsname.h>
int uname(struct utsname *out) {
  if (!out) {
    errno = EFAULT;
    return -1;
  }
  memset(out, 0, sizeof(*out));
  strcpy(out->sysname, "CPM3X");
  strcpy(out->nodename, "cpm3x");
  strcpy(out->release, "0.1.0");
  strcpy(out->version, "native kernel");
#if defined(__x86_64__)
  strcpy(out->machine, "x86_64");
#elif defined(__i386__)
  strcpy(out->machine, "i686");
#elif defined(__aarch64__)
  strcpy(out->machine, "aarch64");
#elif defined(__arm__)
  strcpy(out->machine, "arm");
#elif defined(__riscv) && __riscv_xlen == 64
  strcpy(out->machine, "riscv64");
#elif defined(__riscv)
  strcpy(out->machine, "riscv32");
#else
  strcpy(out->machine, "unknown");
#endif
  return 0;
}
int getrlimit(int resource, struct rlimit *out) {
  if (!out) {
    errno = EFAULT;
    return -1;
  }
  if (resource != RLIMIT_CORE && resource != RLIMIT_DATA &&
      resource != RLIMIT_FSIZE) {
    errno = EINVAL;
    return -1;
  }
  out->rlim_cur = out->rlim_max = RLIM_INFINITY;
  return 0;
}
int setrlimit(int resource, const struct rlimit *in) {
  struct rlimit current;
  if (!in) {
    errno = EFAULT;
    return -1;
  }
  if (getrlimit(resource, &current))
    return -1;
  if (in->rlim_cur != RLIM_INFINITY || in->rlim_max != RLIM_INFINITY) {
    errno = ENOTSUP;
    return -1;
  }
  return 0;
}
#include <limits.h>
#include <pwd.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
long sysconf(int name) {
  switch (name) {
  case _SC_CLK_TCK:
    return 1000;
  case _SC_OPEN_MAX:
    return INT_MAX;
  case _SC_ARG_MAX:
    errno = 0;
    return -1; /* No fixed argument-byte quota. */
  default:
    errno = EINVAL;
    return -1;
  }
}
struct passwd *getpwnam(const char *name) {
  static struct passwd result;
  static char *line;
  static size_t capacity;
  FILE *file;
  char *fields[7], *end;
  unsigned long uid, gid;
  if (!name) {
    errno = EINVAL;
    return NULL;
  }
  file = fopen("/etc/passwd", "r");
  if (!file)
    return NULL;
  while (__getline(&line, &capacity, file) >= 0) {
    char *p = line;
    size_t n = strlen(p);
    if (n && p[n - 1] == '\n')
      p[n - 1] = 0;
    int valid = 1;
    for (int i = 0; i < 7; ++i) {
      fields[i] = p;
      if (i < 6) {
        p = strchr(p, ':');
        if (!p) {
          valid = 0;
          break;
        }
        *p++ = 0;
      }
    }
    if (!valid || strcmp(fields[0], name))
      continue;
    errno = 0;
    uid = strtoul(fields[2], &end, 10);
    if (errno || *end || !*fields[2] || uid > UINT32_MAX)
      continue;
    gid = strtoul(fields[3], &end, 10);
    if (errno || *end || !*fields[3] || gid > UINT32_MAX)
      continue;
    result = (struct passwd){fields[0], fields[1], (uid_t)uid, (gid_t)gid,
                             fields[4], fields[4], fields[5],  fields[6]};
    (void)fclose(file);
    return &result;
  }
  (void)fclose(file);
  return NULL;
}
