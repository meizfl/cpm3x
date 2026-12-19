/* SPDX-License-Identifier: GPL-3.0-only */
#include "text.h"

static int file_info(cpm_context *c, const char *path, cpm_file_info *info) {
  char *full;
  int s;
  if (!c->platform.info)
    return CPM_UNSUPPORTED;
  s = cpm_resolve(c, path, &full);
  if (s)
    return s;
  s = c->platform.info(cpm_filesystem(&c->platform), full, info);
  cpm_free(c, full);
  return s;
}
static int erase_match(cpm_context *c, const char *path, void *opaque) {
  cpm_file_info info;
  int s = file_info(c, path, &info);
  (void)opaque;
  if (s)
    return s;
  if (info.flags & CPM_INFO_DIRECTORY)
    return CPM_OK;
  return cpm_remove(c, path);
}
typedef struct {
  unsigned set, clear;
  int stamp, password;
  unsigned protect;
  const char *secret;
} set_options;
static int set_match(cpm_context *c, const char *path, void *opaque) {
  set_options *o = opaque;
  cpm_file_info info;
  cpm_time times[3];
  unsigned flags;
  int s = file_info(c, path, &info);
  if (s)
    return s;
  if (info.flags & CPM_INFO_DIRECTORY)
    return CPM_OK;
  s = cpm_attributes(c, path, &flags, 0);
  if (s)
    return s;
  flags = (flags | o->set) & ~o->clear;
  if (o->set || o->clear) {
    s = cpm_attributes(c, path, &flags, 1);
    if (s)
      return s;
  }
  if (o->stamp) {
    s = cpm_clock_get(c, &times[0]);
    if (s)
      return s;
    times[1] = times[2] = times[0];
    s = cpm_timestamps(c, path, times, 1);
    if (s)
      return s;
  }
  if (o->password) {
    s = cpm_file_password(c, path, o->secret, cpm_strlen(o->secret),
                          o->protect);
    if (s)
      return s;
  }
  return CPM_OK;
}
static int join_arguments(cpm_context *c, int argc, const char *const *argv,
                          int first, cpm_text *out) {
  int i, s;
  for (i = first; i < argc; ++i) {
    if (i > first) {
      s = cpm_text_string(c, out, " ");
      if (s)
        return s;
    }
    s = cpm_text_string(c, out, argv[i]);
    if (s)
      return s;
  }
  return cpm_text_append(c, out, "", 0);
}
static char *token(char **cursor) {
  char *p = *cursor, *start;
  while (*p == ' ' || *p == '\t' || *p == '[' || *p == ']' || *p == ',' ||
         *p == '(' || *p == ')')
    ++p;
  if (!*p) {
    *cursor = p;
    return NULL;
  }
  start = p;
  while (*p && *p != ' ' && *p != '\t' && *p != '[' && *p != ']' && *p != ',' &&
         *p != '(' && *p != ')')
    ++p;
  if (*p)
    *p++ = 0;
  *cursor = p;
  return start;
}
static int set_command(cpm_context *c, int argc, const char *const *argv) {
  cpm_text name = {0}, opts = {0};
  set_options options = {0};
  char *p, *t, *value;
  size_t i, n;
  int s = CPM_OK;
  if (argc < 2)
    return CPM_INVALID;
  if (argc == 2 && (cpm_equal(argv[1], "PASSWORD=NONE") ||
                    cpm_equal(argv[1], "DEFAULT=NONE")))
    return cpm_password(c, "", 0);
  if (argc == 2) {
    const char *eq = argv[1];
    while (*eq && *eq != '=')
      ++eq;
    if (*eq && ((size_t)(eq - argv[1]) == 7 || (size_t)(eq - argv[1]) == 8)) {
      s = cpm_text_append(c, &name, argv[1], (size_t)(eq - argv[1]));
      if (!s &&
          (cpm_equal(name.data, "DEFAULT") || cpm_equal(name.data, "PASSWORD")))
        s = cpm_password(c, eq + 1, cpm_strlen(eq + 1));
      else if (!s)
        s = CPM_INVALID;
      cpm_text_free(c, &name);
      return s;
    }
  }
  n = cpm_strlen(argv[1]);
  for (i = 0; i < n && argv[1][i] != '['; ++i) {
  }
  s = cpm_text_append(c, &name, argv[1], i);
  if (!s && i < n)
    s = cpm_text_string(c, &opts, argv[1] + i);
  if (!s)
    s = join_arguments(c, argc, argv, 2, &opts);
  if (s)
    goto done;
  options.protect = 128;
  options.secret = "";
  p = opts.data;
  while ((t = token(&p)) != NULL) {
    value = t;
    while (*value && *value != '=')
      ++value;
    if (*value)
      *value++ = 0;
    if (cpm_equal(t, "RO"))
      options.set |= CPM_INFO_READONLY;
    else if (cpm_equal(t, "RW"))
      options.clear |= CPM_INFO_READONLY;
    else if (cpm_equal(t, "SYS"))
      options.set |= CPM_INFO_SYSTEM;
    else if (cpm_equal(t, "DIR"))
      options.clear |= CPM_INFO_SYSTEM;
    else if (cpm_equal(t, "ARCHIVE"))
      options.set |= CPM_INFO_ARCHIVE;
    else if (cpm_equal(t, "NOARCHIVE") || cpm_equal(t, "NARCHIVE"))
      options.clear |= CPM_INFO_ARCHIVE;
    else if (cpm_equal(t, "STAMP"))
      options.stamp = 1;
    else if (cpm_equal(t, "PASSWORD")) {
      options.password = 1;
      options.secret = value;
    } else if (cpm_equal(t, "PROTECT")) {
      if (cpm_equal(value, "READ"))
        options.protect = 128;
      else if (cpm_equal(value, "WRITE"))
        options.protect = 64;
      else if (cpm_equal(value, "DELETE"))
        options.protect = 32;
      else if (cpm_equal(value, "NONE"))
        options.protect = 0;
      else {
        s = CPM_INVALID;
        goto done;
      }
    } else {
      s = CPM_INVALID;
      goto done;
    }
  }
  n = name.length;
  if (n && name.data[n - 1] == ':') {
    if (options.set & ~(unsigned)CPM_INFO_READONLY ||
        options.clear & ~(unsigned)CPM_INFO_READONLY || options.password ||
        options.stamp) {
      s = CPM_INVALID;
      goto done;
    }
    name.data[n - 1] = 0;
    s = cpm_drive_protect(c, name.data, (options.set & CPM_INFO_READONLY) != 0);
  } else
    s = cpm_glob(c, name.data, set_match, &options);
done:
  cpm_text_free(c, &name);
  cpm_text_free(c, &opts);
  return s;
}
static int show_file(cpm_context *c, const char *path, void *opaque) {
  cpm_file_info info;
  unsigned flags = 0;
  int s = file_info(c, path, &info);
  (void)opaque;
  if (s)
    return s;
  if (info.flags & CPM_INFO_DIRECTORY)
    return CPM_OK;
  s = cpm_attributes(c, path, &flags, 0);
  if (s)
    return s;
  s = cpm_print_number(c, info.size);
  if (!s)
    s = cpm_print(c, " bytes  ");
  if (!s)
    s = cpm_print(c, (flags & CPM_INFO_READONLY) ? "RO " : "RW ");
  if (!s)
    s = cpm_print(c, (flags & CPM_INFO_SYSTEM) ? "SYS " : "DIR ");
  if (!s && (flags & CPM_INFO_ARCHIVE))
    s = cpm_print(c, "ARCHIVE ");
  if (!s)
    s = cpm_print(c, path);
  return s ? s : cpm_print(c, "\n");
}
static int show_disk(cpm_context *c, const char *drive) {
  cpm_disk_info info;
  int s = cpm_disk_status(c, drive, &info);
  if (s)
    return s;
  s = cpm_print(c, "Total bytes: ");
  if (!s)
    s = cpm_print_number(c, info.total_bytes);
  if (!s)
    s = cpm_print(c, "\nFree bytes:  ");
  if (!s)
    s = cpm_print_number(c, info.free_bytes);
  if (!s)
    s = cpm_print(c, "\n");
  return s;
}
static int getdef(cpm_context *c) {
  cpm_session *s = cpm_get_session(c);
  int r;
  cpm_offset value = {0, 0};
  if (!s)
    return CPM_NOMEM;
  r = cpm_print(c, "Search: ");
  if (!r)
    r = cpm_print(c, s->search_path ? s->search_path : "current drive, user 0");
  if (!r)
    r = cpm_print(c, "\nOrder: ");
  if (!r)
    r = cpm_print(c, s->sub_first ? "SUB,COM" : "COM,SUB");
  if (!r)
    r = cpm_print(c, "\nTemporary: ");
  if (!r)
    r = cpm_print(c, s->temporary_drive ? s->temporary_drive : "current drive");
  if (!r)
    r = cpm_print(c, "\nPage length: ");
  value.lo = (cpm_u32)s->page_length;
  if (!r)
    r = cpm_print_number(c, value);
  if (!r)
    r = cpm_print(c, s->display ? "\nDisplay: ON\n" : "\nDisplay: OFF\n");
  return r;
}
static int replace_string(cpm_context *c, char **slot, const char *value) {
  cpm_text text = {0};
  int s = cpm_text_string(c, &text, value);
  if (!s) {
    cpm_free(c, *slot);
    *slot = text.data;
  }
  return s;
}
static int setdef(cpm_context *c, int argc, const char *const *argv) {
  cpm_session *s = cpm_get_session(c);
  cpm_text options = {0}, search = {0};
  char *p, *t, *value;
  size_t number;
  int r, i;
  if (!s)
    return CPM_NOMEM;
  if (argc == 1)
    return getdef(c);
  /* Drive arguments define a search path; bracketed keywords set modes. */
  for (i = 1; i < argc; ++i) {
    size_t n = cpm_strlen(argv[i]);
    if (n && argv[i][n - 1] == ':' && argv[i][0] != '[') {
      if (search.length) {
        r = cpm_text_string(c, &search, ",");
        if (r)
          goto done;
      }
      r = cpm_text_string(c, &search, argv[i]);
      if (r)
        goto done;
    }
  }
  if (search.length) {
    r = replace_string(c, &s->search_path, search.data);
    if (r)
      goto done;
  }
  r = join_arguments(c, argc, argv, 1, &options);
  if (r)
    goto done;
  p = options.data;
  while ((t = token(&p)) != NULL) {
    size_t len = cpm_strlen(t);
    if (len && t[len - 1] == ':')
      continue;
    value = t;
    while (*value && *value != '=')
      ++value;
    if (*value)
      *value++ = 0;
    if (cpm_equal(t, "NOPAGE"))
      s->page_length = SIZE_MAX;
    else if (cpm_equal(t, "PAGE")) {
      if (!*value)
        s->page_length = 24;
      else {
        r = cpm_number(value, &number);
        if (r || !number) {
          r = CPM_INVALID;
          break;
        }
        s->page_length = number;
      }
    } else if (cpm_equal(t, "DISPLAY"))
      s->display = !cpm_equal(value, "OFF");
    else if (cpm_equal(t, "NODISPLAY"))
      s->display = 0;
    else if (cpm_equal(t, "ORDER")) {
      if (!*value)
        value = token(&p);
      if (!value) {
        r = CPM_INVALID;
        break;
      }
      s->sub_first = cpm_equal(value, "SUB");
    } else if (cpm_equal(t, "COM")) {
    } else if (cpm_equal(t, "SUB")) {
    } else if (cpm_equal(t, "TEMPORARY")) {
      if (!*value)
        value = token(&p);
      if (!value) {
        r = CPM_INVALID;
        break;
      }
      r = replace_string(c, &s->temporary_drive, value);
      if (r)
        break;
    } else if (cpm_equal(t, "SEARCH")) {
      r = replace_string(c, &s->search_path, value);
      if (r)
        break;
    } else {
      r = CPM_INVALID;
      break;
    }
  }
done:
  cpm_text_free(c, &options);
  cpm_text_free(c, &search);
  return r;
}
static int redirection(cpm_context *c, int argc, const char *const *argv,
                       int output) {
  int i = 1;
  if (argc == 2 && cpm_equal(argv[1], "CONSOLE"))
    return cpm_redirect(c, output, NULL);
  if (i < argc && cpm_equal(argv[i], "FILE"))
    ++i;
  if (i >= argc || argc - i > 2)
    return CPM_INVALID;
  if (argc - i == 2 && !cpm_equal(argv[i + 1], "[SYSTEM]"))
    return CPM_INVALID;
  return cpm_redirect(c, output, argv[i]);
}
static int device_command(cpm_context *c, int argc, const char *const *argv) {
  cpm_text options = {0};
  char *p, *name, *value;
  cpm_session *state = cpm_get_session(c);
  int s;
  size_t number;
  if (!state)
    return CPM_NOMEM;
  if (argc == 1)
    return cpm_print(c, "CONIN: CONOUT: AUXIN: AUXOUT: LST:\nDEVICE "
                        "logical:=file  (DEFAULT restores platform device)\n");
  s = join_arguments(c, argc, argv, 1, &options);
  if (s)
    return s;
  name = options.data;
  value = name;
  while (*value && *value != '=')
    ++value;
  if (!*value) {
    s = CPM_INVALID;
    goto done;
  }
  *value++ = 0;
  p = name;
  while (*p)
    ++p;
  if (p > name && p[-1] == ':')
    p[-1] = 0;
  if (cpm_equal(name, "CONIN"))
    s = cpm_redirect(c, 0, cpm_equal(value, "DEFAULT") ? NULL : value);
  else if (cpm_equal(name, "CONOUT"))
    s = cpm_redirect(c, 1, cpm_equal(value, "DEFAULT") ? NULL : value);
  else if (cpm_equal(name, "AUXIN"))
    s = cpm_device_bind(c, 0, 0, cpm_equal(value, "DEFAULT") ? NULL : value);
  else if (cpm_equal(name, "AUXOUT"))
    s = cpm_device_bind(c, 0, 1, cpm_equal(value, "DEFAULT") ? NULL : value);
  else if (cpm_equal(name, "LST"))
    s = cpm_device_bind(c, 1, 1, cpm_equal(value, "DEFAULT") ? NULL : value);
  else if (cpm_equal(name, "WIDTH") || cpm_equal(name, "LINES")) {
    s = cpm_number(value, &number);
    if (!s && !number)
      s = CPM_RANGE;
    if (!s) {
      if (cpm_equal(name, "WIDTH"))
        state->console_width = number;
      else
        state->page_length = number;
    }
  } else
    s = CPM_INVALID;
done:
  cpm_text_free(c, &options);
  return s;
}
static int help(cpm_context *c, int argc, const char *const *argv) {
  if (argc == 1)
    return cpm_print(
        c, "DIR DIRS TYPE ERA REN COPY PIP USER SUBMIT ED DATE\n"
           "SET SHOW STAT SETDEF GETDEF DEVICE GET PUT DUMP HEXCOM\n"
           "MOUNT HELP EXIT\n"
           "PIP target=source[,source...][O,U,L,Z,Tn,Dn,Nn,Pn,F,E,V,W,R]\n"
           "SET file [RO|RW,SYS|DIR,ARCHIVE|NOARCHIVE,STAMP]\n"
           "SET file [PASSWORD=value,PROTECT=READ|WRITE|DELETE|NONE]\n"
           "SET DEFAULT=value selects the current file password.\n"
           "SUBMIT file args... supports $1..$9, ${number}, $*, $$.\n"
           "Use ! between commands; quote filenames containing spaces.\n");
  if (cpm_equal(argv[1], "ED"))
    return cpm_print(c, "ED file: [n]A B -B [n]C D K L T P I F N S J M R W X U "
                        "E H O Q\nStrings use Ctrl-Z delimiters. I alone "
                        "enters multiline insert mode.\nE saves with .BAK; Q "
                        "discards changes. # means all available text.\n");
  {
    cpm_text path = {0}, data = {0};
    int s = cpm_text_string(c, &path, argv[1]);
    if (!s)
      s = cpm_text_string(c, &path, ".HLP");
    if (!s)
      s = cpm_read_all(c, path.data, &data);
    if (!s)
      s = cpm_console_write(c, data.data, data.length);
    cpm_text_free(c, &path);
    cpm_text_free(c, &data);
    return s;
  }
}
static int setbuf(cpm_context *c, int argc, const char *const *argv) {
  size_t n = 0;
  int s;
  cpm_offset out = {0, 0};
  if (argc > 2)
    return CPM_INVALID;
  if (!c->platform.cache_configure)
    return argc == 1
               ? cpm_print(
                     c, "Buffers are managed by the host operating system.\n")
               : CPM_UNSUPPORTED;
  if (argc == 2) {
    s = cpm_number(argv[1], &n);
    if (s || !n)
      return s ? s : CPM_RANGE;
  }
  s = c->platform.cache_configure(cpm_filesystem(&c->platform), &n, argc == 2);
  if (s)
    return s;
  s = cpm_print(c, "Unified filesystem cache blocks: ");
  out.lo = (cpm_u32)n;
  if (!s)
    s = cpm_print_number(c, out);
  return s ? s : cpm_print(c, "\n");
}
int cpm_utility_exists(const char *name) {
  static const char *const names[] = {
      "SET", "SHOW", "STAT", "SETBUF", "SETDEF", "GETDEF", "DEVICE", "GET",
      "PUT", "ED",   "DUMP", "HEXCOM", "LOAD",   "HELP",   "ERASE",  "ERA"};
  size_t i;
  for (i = 0; i < sizeof(names) / sizeof(names[0]); ++i)
    if (cpm_equal(name, names[i]))
      return 1;
  return 0;
}
int cpm_run_utility(cpm_context *c, int argc, const char *const *argv) {
  const char *name = argv[0];
  if (cpm_equal(name, "SET"))
    return set_command(c, argc, argv);
  if (cpm_equal(name, "SHOW") || cpm_equal(name, "STAT")) {
    if (argc == 1)
      return show_disk(c, "");
    if (argc != 2)
      return CPM_INVALID;
    {
      size_t n = cpm_strlen(argv[1]);
      if (n && argv[1][n - 1] == ':')
        return show_disk(c, argv[1]);
    }
    return cpm_glob(c, argv[1], show_file, NULL);
  }
  if (cpm_equal(name, "SETDEF"))
    return setdef(c, argc, argv);
  if (cpm_equal(name, "SETBUF"))
    return setbuf(c, argc, argv);
  if (cpm_equal(name, "GETDEF"))
    return argc == 1 ? getdef(c) : CPM_INVALID;
  if (cpm_equal(name, "DEVICE"))
    return device_command(c, argc, argv);
  if (cpm_equal(name, "GET") || cpm_equal(name, "PUT"))
    return redirection(c, argc, argv, cpm_equal(name, "PUT"));
  if (cpm_equal(name, "ED"))
    return argc == 2 ? cpm_editor(c, argv[1]) : CPM_INVALID;
  if (cpm_equal(name, "DUMP"))
    return argc == 2 ? cpm_dump(c, argv[1]) : CPM_INVALID;
  if (cpm_equal(name, "HEXCOM") || cpm_equal(name, "LOAD"))
    return cpm_hexcom(c, argc, argv);
  if (cpm_equal(name, "HELP"))
    return help(c, argc, argv);
  if (cpm_equal(name, "ERA") || cpm_equal(name, "ERASE"))
    return argc == 2 ? cpm_glob(c, argv[1], erase_match, NULL) : CPM_INVALID;
  return CPM_UNSUPPORTED;
}
