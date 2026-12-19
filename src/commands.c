/* SPDX-License-Identifier: GPL-3.0-only */
#include "cpm3x.h"
#include "cpm3x_namespace.h"
#include "text.h"
#include <limits.h>
int cpm_console_physical_read(cpm_context *, cpm_u8 *);

static size_t length(const char *s) {
  size_t n = 0;
  while (s[n])
    ++n;
  return n;
}
static int same(const char *a, const char *b) {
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
static int grow(cpm_context *c, void **p, size_t *capacity, size_t need,
                size_t element) {
  size_t n = *capacity ? *capacity : 16;
  void *next;
  if (need <= *capacity)
    return CPM_OK;
  while (n < need) {
    if (n > SIZE_MAX / 2) {
      n = need;
      break;
    }
    n *= 2;
  }
  if (n > SIZE_MAX / element)
    return CPM_RANGE;
  next = c->platform.resize(c->platform.opaque, *p, n * element);
  if (!next)
    return CPM_NOMEM;
  *p = next;
  *capacity = n;
  return CPM_OK;
}
static int read_line(cpm_context *c, void *file, int console, char **out) {
  void *buffer = NULL;
  size_t capacity = 0, n = 0, done;
  cpm_u8 ch;
  int s;
  *out = NULL;
  if (console ? !c->platform.console_read : !c->platform.read)
    return CPM_UNSUPPORTED;
  for (;;) {
    if (console == 1)
      s = cpm_console_read(c, &ch);
    else if (console == 2)
      s = cpm_console_physical_read(c, &ch);
    else {
      done = 0;
      s = c->platform.read(cpm_filesystem(&c->platform), file, &ch, 1, &done);
      if (!s && done == 0)
        s = CPM_END;
      if (!s && done != 1)
        s = CPM_IO;
    }
    if (s == CPM_END) {
      if (!n) {
        cpm_free(c, buffer);
        return CPM_END;
      }
      break;
    }
    if (s) {
      cpm_free(c, buffer);
      return s;
    }
    if (ch == '\n')
      break;
    if (ch == 0) {
      cpm_free(c, buffer);
      return CPM_INVALID;
    }
    if (n > SIZE_MAX - 2) {
      cpm_free(c, buffer);
      return CPM_RANGE;
    }
    s = grow(c, &buffer, &capacity, n + 2, 1);
    if (s) {
      cpm_free(c, buffer);
      return s;
    }
    ((char *)buffer)[n++] = (char)ch;
  }
  if (!buffer) {
    s = grow(c, &buffer, &capacity, 1, 1);
    if (s)
      return s;
  }
  if (n && ((char *)buffer)[n - 1] == '\r')
    --n;
  ((char *)buffer)[n] = 0;
  *out = buffer;
  return CPM_OK;
}
int cpm_read_line(cpm_context *c, char **out) {
  return read_line(c, NULL, 1, out);
}
int cpm_read_command_line(cpm_context *c, char **out) {
  return read_line(c, NULL, 2, out);
}
int cpm_read_file_line(cpm_context *c, void *file, char **out) {
  return read_line(c, file, 0, out);
}

static int matches(const char *pattern, const char *name) {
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
static int directory(cpm_context *c, const char *path, const char *pattern) {
  char *resolved;
  const char *name;
  void *d = NULL;
  int s, closed;
  if (!c->platform.directory_open || !c->platform.directory_next ||
      !c->platform.directory_close)
    return CPM_UNSUPPORTED;
  s = cpm_resolve(c, path, &resolved);
  if (s)
    return s;
  s = c->platform.directory_open(cpm_filesystem(&c->platform), resolved, &d);
  cpm_free(c, resolved);
  if (s)
    return s;
  for (;;) {
    s = c->platform.directory_next(cpm_filesystem(&c->platform), d, &name);
    if (s == CPM_END) {
      s = CPM_OK;
      break;
    }
    if (s)
      break;
    if (matches(pattern, name)) {
      s = cpm_print(c, name);
      if (!s)
        s = cpm_print(c, "\n");
      if (s)
        break;
    }
  }
  closed = c->platform.directory_close(cpm_filesystem(&c->platform), d);
  return s ? s : closed;
}
static int dir_command(cpm_context *c, int argc, const char *const *argv) {
  size_t i, prefix = 0;
  int wildcard = 0, s;
  char *parent;
  if (argc > 3)
    return CPM_INVALID;
  if (argc == 1)
    return directory(c, "", "*");
  if (argc == 3)
    return directory(c, argv[1], argv[2]);
  for (i = 0; argv[1][i]; ++i) {
    if (argv[1][i] == '*' || argv[1][i] == '?')
      wildcard = 1;
    if (argv[1][i] == '/' || argv[1][i] == '\\' || argv[1][i] == ':')
      prefix = i + 1;
  }
  if (!wildcard)
    return directory(c, argv[1], "*");
  parent = c->platform.allocate(c->platform.opaque, prefix + 1);
  if (!parent)
    return CPM_NOMEM;
  for (i = 0; i < prefix; ++i)
    parent[i] = argv[1][i];
  parent[prefix] = 0;
  s = directory(c, parent, argv[1] + prefix);
  cpm_free(c, parent);
  return s;
}
static int type_file(cpm_context *c, const char *path) {
  unsigned char *buf;
  void *f;
  size_t n;
  int s, closed;
  if (!c->platform.read || !c->platform.close || !c->platform.console_write)
    return CPM_UNSUPPORTED;
  buf = c->platform.allocate(c->platform.opaque, 512);
  if (!buf)
    return CPM_NOMEM;
  s = cpm_open(c, path, CPM_READ, &f);
  if (s) {
    cpm_free(c, buf);
    return s;
  }
  while (!s) {
    n = 0;
    s = c->platform.read(cpm_filesystem(&c->platform), f, buf, 512, &n);
    if (s || !n)
      break;
    if (n > 512) {
      s = CPM_IO;
      break;
    }
    s = cpm_console_write(c, buf, n);
  }
  closed = c->platform.close(cpm_filesystem(&c->platform), f);
  cpm_free(c, buf);
  return s ? s : closed;
}
static int date(cpm_context *c, const char *value) {
  cpm_time t;
  cpm_date d;
  char text[22] = "0000-00-00T00:00:00Z\n";
  unsigned values[6], positions[6] = {0, 5, 8, 11, 14, 17},
                      widths[6] = {4, 2, 2, 2, 2, 2};
  unsigned i, j, n;
  int s;
  if (value) {
    if (length(value) != 20 || value[4] != '-' || value[7] != '-' ||
        value[10] != 'T' || value[13] != ':' || value[16] != ':' ||
        value[19] != 'Z')
      return CPM_INVALID;
    for (i = 0; i < 6; ++i) {
      values[i] = 0;
      for (j = 0; j < widths[i]; ++j) {
        char ch = value[positions[i] + j];
        if (ch < '0' || ch > '9')
          return CPM_INVALID;
        values[i] = values[i] * 10 + (unsigned)(ch - '0');
      }
    }
    d.year = (int)values[0];
    d.month = values[1];
    d.day = values[2];
    d.hour = values[3];
    d.minute = values[4];
    d.second = values[5];
    if (cpm_time_from_date(&d, &t))
      return CPM_RANGE;
    return cpm_clock_set(c, &t);
  }
  s = cpm_clock_get(c, &t);
  if (s)
    return s;
  if (cpm_time_to_date(&t, &d))
    return CPM_RANGE;
  values[0] = (unsigned)d.year;
  values[1] = d.month;
  values[2] = d.day;
  values[3] = d.hour;
  values[4] = d.minute;
  values[5] = d.second;
  for (i = 0; i < 6; ++i) {
    n = values[i];
    for (j = widths[i]; j; --j) {
      text[positions[i] + j - 1] = (char)('0' + n % 10);
      n /= 10;
    }
  }
  return cpm_print(c, text);
}
int cpm_legacy_path(cpm_context *, const char *, char **);
static int execute_candidate(cpm_context *c, const char *name, int argc,
                             const char *const *argv, int script) {
  char *path = NULL;
  const char **args;
  int s, i, code = 0;
  s = cpm_legacy_path(c, name, &path);
  if (s)
    return s;
  if (script) {
    if (argc == INT_MAX || (size_t)argc > SIZE_MAX / sizeof(*args) - 1) {
      cpm_free(c, path);
      return CPM_RANGE;
    }
    args = c->platform.allocate(c->platform.opaque,
                                ((size_t)argc + 1) * sizeof(*args));
    if (!args) {
      cpm_free(c, path);
      return CPM_NOMEM;
    }
    args[0] = "SUBMIT";
    args[1] = path;
    for (i = 1; i < argc; ++i)
      args[i + 1] = argv[i];
    s = cpm_submit(c, argc + 1, args);
    cpm_free(c, args);
  } else if (c->platform.execute) {
    s = c->platform.execute(c->platform.opaque, c, path, argc, argv, &code);
    c->program_status = (cpm_u32)code;
  } else
    s = CPM_UNSUPPORTED;
  cpm_free(c, path);
  return s;
}
static int execute_path(cpm_context *c, const char *name, int argc,
                        const char *const *argv) {
  cpm_session *state = cpm_get_session(c);
  cpm_text candidate = {0};
  size_t i, n = length(name), base = 0;
  int s, order;
  if (!state)
    return CPM_NOMEM;
  for (i = 0; i < n; ++i)
    if (name[i] == '/' || name[i] == '\\' || name[i] == ':')
      base = i + 1;
  for (i = base; i < n && name[i] != '.'; ++i) {
  }
  if (i < n)
    return execute_candidate(c, name, argc, argv,
                             n >= 4 && same(name + n - 4, ".SUB"));
  for (order = 0; order < 3; ++order) {
    candidate.length = 0;
    s = cpm_text_string(c, &candidate, name);
    if (!s && order)
      s = cpm_text_string(c, &candidate,
                          (order == 1) == state->sub_first ? ".SUB" : ".COM");
    if (!s)
      s = execute_candidate(c, candidate.data, argc, argv,
                            order && ((order == 1) == state->sub_first));
    if (s != CPM_NOT_FOUND)
      break;
  }
  cpm_text_free(c, &candidate);
  return s;
}
static int execute_location(cpm_context *c, const char *name, int argc,
                            const char *const *argv) {
  char *saved_user;
  int s = execute_path(c, name, argc, argv);
  if (s == CPM_NOT_FOUND && c->user_area) {
    saved_user = c->user_area;
    c->user_area = NULL;
    /* Resolve against user zero but execute after restoring caller state. */
    char *path = NULL;
    s = cpm_resolve(c, name, &path);
    c->user_area = saved_user;
    if (!s) {
      s = execute_path(c, path, argc, argv);
      cpm_free(c, path);
    }
  }
  return s;
}
static int execute(cpm_context *c, int argc, const char *const *argv) {
  cpm_session *state = cpm_get_session(c);
  cpm_text name = {0};
  const char *p, *start;
  size_t i;
  int s;
  if (!state)
    return CPM_NOMEM;
  s = execute_location(c, argv[0], argc, argv);
  for (i = 0; argv[0][i]; ++i)
    if (argv[0][i] == ':' || argv[0][i] == '/' || argv[0][i] == '\\')
      return s;
  p = state->search_path;
  while (s == CPM_NOT_FOUND && p && *p) {
    while (*p == ',' || *p == ' ')
      ++p;
    start = p;
    while (*p && *p != ',' && *p != ' ')
      ++p;
    if (p == start)
      break;
    name.length = 0;
    s = cpm_text_append(c, &name, start, (size_t)(p - start));
    if (!s && name.data[name.length - 1] != ':')
      s = cpm_text_string(c, &name, ":");
    if (!s)
      s = cpm_text_string(c, &name, argv[0]);
    if (!s)
      s = execute_location(c, name.data, argc, argv);
  }
  cpm_text_free(c, &name);
  return s;
}
int cpm_command(cpm_context *c, int argc, const char *const *argv) {
  const char *cmd;
  size_t n, i;
  char *copy;
  int s;
  if (argc < 0 || (argc && (!argv || !argv[0])))
    return CPM_INVALID;
  c->program_status = 0;
  if (!argc)
    return CPM_OK;
  cmd = argv[0];
  n = length(cmd);
  if(same(cmd,"CD") || same(cmd,"CHDIR")) {
    if(argc==2) return cpm_chdir(c,argv[1]);
    if(argc!=1) return CPM_INVALID;
    s=cpm_getcwd(c,NULL,&copy);if(s) return s;
    s=cpm_print(c,copy);cpm_free(c,copy);return s?s:cpm_print(c,"\n");
  }
  if(same(cmd,"PWD")) {
    if(argc!=1) return CPM_INVALID;
    s=cpm_getcwd(c,NULL,&copy);if(s) return s;
    s=cpm_print(c,copy);cpm_free(c,copy);return s?s:cpm_print(c,"\n");
  }
  if(same(cmd,"MKDIR")) return argc==2?cpm_mkdir(c,argv[1]):CPM_INVALID;
  if(same(cmd,"RMDIR")) return argc==2?cpm_rmdir(c,argv[1]):CPM_INVALID;
  if(same(cmd,"INITDIR")) return argc==1?cpm_system_layout(c):CPM_INVALID;
  if (cpm_utility_exists(cmd))
    return cpm_run_utility(c, argc, argv);
  if (same(cmd, "HELP"))
    return cpm_print(
        c, "CPM3X native C runtime\n"
           "DIR [directory [pattern] | filespec]   TYPE file\n"
           "COPY source destination   PIP destination=source\n"
           "ERA file   REN new=old   MOUNT name directory   name:   USER area\n"
           "DATE [YYYY-MM-DDTHH:MM:SSZ] (UTC)   SUBMIT file   HELP\n"
           "Other commands run native binaries for this host (.COM optional).\n"
           "Quote names containing spaces. COPY/PIP refuse existing "
           "destinations.\n");
  if (same(cmd, "DIR"))
    return dir_command(c, argc, argv);
  if (same(cmd, "TYPE"))
    return argc == 2 ? type_file(c, argv[1]) : CPM_INVALID;
  if (same(cmd, "COPY"))
    return argc == 3 ? cpm_copy(c, argv[1], argv[2]) : CPM_INVALID;
  if (same(cmd, "ERA") || same(cmd, "ERASE"))
    return argc == 2 ? cpm_remove(c, argv[1]) : CPM_INVALID;
  if (same(cmd, "DATE"))
    return argc <= 2 ? date(c, argc == 2 ? argv[1] : NULL) : CPM_INVALID;
  if (same(cmd, "SUBMIT"))
    return cpm_submit(c, argc, argv);
  if (same(cmd, "EXIT")) {
    cpm_session *state = cpm_get_session(c);
    if (!state)
      return CPM_NOMEM;
    state->stop = 1;
    return CPM_OK;
  }
  if (same(cmd, "MOUNT"))
    return argc == 3 ? cpm_mount(c, argv[1], argv[2]) : CPM_INVALID;
  if (same(cmd, "USER")) {
    if (argc == 2)
      return cpm_select_user(c, argv[1]);
    if (argc != 1)
      return CPM_INVALID;
    s = cpm_print(c, c->user_area ? c->user_area : "0");
    return s ? s : cpm_print(c, "\n");
  }
  if (same(cmd, "PIP"))
    return cpm_pip(c, argc, argv);
  if (same(cmd, "REN") || same(cmd, "RENAME")) {
    if (argc != 2)
      return CPM_INVALID;
    n = length(argv[1]);
    for (i = 0; i < n && argv[1][i] != '='; ++i) {
    }
    if (i == 0 || i == n || i + 1 == n)
      return CPM_INVALID;
    if (n == SIZE_MAX)
      return CPM_RANGE;
    copy = c->platform.allocate(c->platform.opaque, n + 1);
    if (!copy)
      return CPM_NOMEM;
    for (n = 0; argv[1][n]; ++n)
      copy[n] = argv[1][n];
    copy[n] = 0;
    copy[i] = 0;
    s = cpm_rename(c, copy + i + 1, copy);
    cpm_free(c, copy);
    return s;
  }
  if (argc == 1 && n && cmd[n - 1] == ':') {
    copy = c->platform.allocate(c->platform.opaque, n);
    if (!copy)
      return CPM_NOMEM;
    for (i = 0; i < n - 1; ++i)
      copy[i] = cmd[i];
    copy[n - 1] = 0;
    s = cpm_select_drive(c, copy);
    cpm_free(c, copy);
    return s;
  }
  return execute(c, argc, argv);
}
static int execute_single(cpm_context *c, const char *line) {
  char *storage, *read, *write, *start;
  void *args = NULL;
  size_t n, argc = 0, capacity = 0;
  int s = CPM_OK;
  char quote;
  if (!line)
    return CPM_INVALID;
  n = length(line);
  if (n == SIZE_MAX)
    return CPM_RANGE;
  storage = c->platform.allocate(c->platform.opaque, n + 1);
  if (!storage)
    return CPM_NOMEM;
  for (n = 0; line[n]; ++n)
    storage[n] = line[n];
  storage[n] = 0;
  read = storage;
  write = storage;
  for (;;) {
    while (*read == ' ' || *read == '\t' || *read == '\r' || *read == '\n')
      ++read;
    if (!*read || (!argc && *read == ';'))
      break;
    if (argc >= (size_t)INT_MAX) {
      s = CPM_RANGE;
      break;
    }
    s = grow(c, &args, &capacity, argc + 1, sizeof(char *));
    if (s)
      break;
    start = write;
    quote = 0;
    while (*read) {
      char ch = *read++;
      if (quote) {
        if (ch == quote)
          quote = 0;
        else
          *write++ = ch;
      } else if (ch == '\'' || ch == '"')
        quote = ch;
      else if (ch == ' ' || ch == '\t' || ch == '\r' || ch == '\n')
        break;
      else
        *write++ = ch;
    }
    if (quote) {
      s = CPM_INVALID;
      break;
    }
    *write++ = 0;
    ((const char **)args)[argc++] = start;
  }
  if (!s)
    s = cpm_command(c, (int)argc, (const char *const *)args);
  cpm_free(c, args);
  cpm_free(c, storage);
  return s;
}
int cpm_execute_line(cpm_context *c, const char *line) {
  size_t start = 0, i = 0;
  char quote = 0, ch;
  cpm_text command = {0};
  cpm_session *state;
  int s = CPM_OK;
  if (!line)
    return CPM_INVALID;
  for (;; ++i) {
    ch = line[i];
    if (!ch || (ch == '!' && !quote)) {
      command.length = 0;
      s = cpm_text_append(c, &command, line + start, i - start);
      if (!s)
        s = execute_single(c, command.data);
      state = c->session;
      if (s || c->program_status || !ch || (state && state->stop))
        break;
      start = i + 1;
    } else if (quote) {
      if (ch == quote)
        quote = 0;
    } else if (ch == '\'' || ch == '"')
      quote = ch;
  }
  cpm_text_free(c, &command);
  return s;
}
