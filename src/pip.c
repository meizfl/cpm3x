/* SPDX-License-Identifier: GPL-3.0-only */
#include "text.h"
typedef struct {
  size_t value[26];
  cpm_text start, quit;
} pip_options;
typedef struct {
  cpm_context *c;
  void *file;
  int device, verify;
  cpm_u8 *buffer, *check;
  size_t count, column, lines;
  cpm_offset position, line_number;
  int line_start;
} pip_output;
static unsigned upper(unsigned ch) {
  return ch >= 'a' && ch <= 'z' ? ch - 'a' + 'A' : ch;
}
static int parse_options(cpm_context *c, char *spec, pip_options *o) {
  size_t i = 0, n;
  unsigned ch, index;
  int r;
  while (spec[i] && spec[i] != '[')
    ++i;
  if (!spec[i])
    return CPM_OK;
  spec[i++] = 0;
  while (spec[i] && spec[i] != ']') {
    if (spec[i] == ' ' || spec[i] == ',') {
      ++i;
      continue;
    }
    ch = upper((unsigned char)spec[i++]);
    if (ch < 'A' || ch > 'Z')
      return CPM_INVALID;
    if (ch == 'H' || ch == 'I' || ch == 'A' || ch == 'C' || ch == 'J' ||
        ch == 'K' || ch == 'M' || ch == 'X' || ch == 'Y')
      return CPM_UNSUPPORTED;
    index = ch - 'A';
    n = 0;
    if (ch == 'S' || ch == 'Q') {
      size_t start = i;
      while (spec[i] && (unsigned char)spec[i] != 26 && spec[i] != ']')
        ++i;
      if ((unsigned char)spec[i] != 26)
        return CPM_INVALID;
      r = cpm_text_append(c, ch == 'S' ? &o->start : &o->quit, spec + start,
                          i - start);
      if (r)
        return r;
      ++i;
      o->value[index] = 1;
      continue;
    }
    if (spec[i] < '0' || spec[i] > '9')
      n = 1;
    else
      while (spec[i] >= '0' && spec[i] <= '9') {
        unsigned digit = (unsigned)(spec[i++] - '0');
        if (n > (SIZE_MAX - digit) / 10)
          return CPM_RANGE;
        n = n * 10 + digit;
      }
    o->value[index] = n;
  }
  return spec[i] == ']' && !spec[i + 1] ? CPM_OK : CPM_INVALID;
}
static int device(const char *s, int writing) {
  if (cpm_equal(s, "CON:") || cpm_equal(s, "TTY:") || cpm_equal(s, "CRT:"))
    return 1;
  if (cpm_equal(s, "NUL:"))
    return 4;
  if (cpm_equal(s, "EOF:"))
    return writing ? -1 : 5;
  if (cpm_equal(s, "RDR:") || cpm_equal(s, "INP:"))
    return writing ? -1 : 2;
  if (cpm_equal(s, "PUN:") || cpm_equal(s, "OUT:"))
    return writing ? 2 : -1;
  if (cpm_equal(s, "LST:") || cpm_equal(s, "LPT:") || cpm_equal(s, "PRN:"))
    return writing ? 3 : -1;
  return 0;
}
static int flush(pip_output *o) {
  cpm_context *c = o->c;
  size_t got, n = 0, i;
  int r;
  cpm_offset start = o->position;
  if (!o->count)
    return CPM_OK;
  r = cpm_write_all(c, o->file, o->buffer, o->count);
  if (r)
    return r;
  r = cpm_offset_add(&o->position, (cpm_u32)o->count);
  if (r)
    return r;
  if (o->verify) {
    if (c->platform.flush) {
      r = c->platform.flush(cpm_filesystem(&c->platform), o->file);
      if (r)
        return r;
    }
    if (!c->platform.seek || !c->platform.read)
      return CPM_UNSUPPORTED;
    r = c->platform.seek(cpm_filesystem(&c->platform), o->file, start);
    if (r)
      return r;
    while (n < o->count) {
      got = 0;
      r = c->platform.read(cpm_filesystem(&c->platform), o->file, o->check + n,
                           o->count - n, &got);
      if (r || !got || got > o->count - n)
        return r ? r : CPM_IO;
      n += got;
    }
    for (i = 0; i < o->count; ++i)
      if (o->buffer[i] != o->check[i])
        return CPM_CORRUPT;
    r = c->platform.seek(cpm_filesystem(&c->platform), o->file, o->position);
    if (r)
      return r;
  }
  o->count = 0;
  return CPM_OK;
}
static int raw_output(pip_output *o, cpm_u8 byte) {
  cpm_context *c = o->c;
  int r;
  if (o->device == 4)
    return CPM_OK;
  if (o->device == 1)
    return cpm_console_write(c, &byte, 1);
  if (o->device)
    return cpm_device_write(c, (unsigned)(o->device - 2), &byte, 1);
  o->buffer[o->count++] = byte;
  if (o->count == 512) {
    r = flush(o);
    if (r)
      return r;
  }
  return CPM_OK;
}
static int emit(pip_output *out, pip_options *opts, cpm_u8 ch) {
  size_t n, width;
  int r;
  if (opts->value['F' - 'A'] && ch == 12)
    return CPM_OK;
  if (out->line_start && ch != 12) {
    out->line_start = 0;
    n = opts->value['P' - 'A'];
    if (n == 1)
      n = 60;
    if (n && ++out->lines >= n) {
      out->lines = 0;
      r = raw_output(out, 12);
      if (r)
        return r;
    }
    if (opts->value['N' - 'A']) {
      char digits[21], *p;
      r = cpm_offset_add(&out->line_number, 1);
      if (r)
        return r;
      p = cpm_format_number(out->line_number, digits);
      width = cpm_strlen(p);
      while (width < 6) {
        r = raw_output(out, opts->value['N' - 'A'] == 1 ? ' ' : '0');
        if (r)
          return r;
        ++width;
      }
      while (*p) {
        r = raw_output(out, (cpm_u8)*p++);
        if (r)
          return r;
      }
      r = raw_output(out, opts->value['N' - 'A'] == 1 ? ':' : 9);
      if (r)
        return r;
      if (opts->value['N' - 'A'] == 1) {
        r = raw_output(out, ' ');
        if (r)
          return r;
      }
    }
  }
  if (ch == '\r' || ch == '\n')
    out->column = 0;
  if (ch == '\n')
    out->line_start = 1;
  if (ch == 12)
    out->lines = 0;
  if (ch == 9 && opts->value['T' - 'A']) {
    n = opts->value['T' - 'A'] - (out->column % opts->value['T' - 'A']);
    while (n--) {
      ++out->column;
      if (!opts->value['D' - 'A'] || out->column <= opts->value['D' - 'A']) {
        r = raw_output(out, ' ');
        if (r)
          return r;
      }
    }
    return CPM_OK;
  }
  if (ch >= 32) {
    if (out->column == SIZE_MAX)
      return CPM_RANGE;
    ++out->column;
    if (opts->value['D' - 'A'] && out->column > opts->value['D' - 'A'])
      return CPM_OK;
  }
  return raw_output(out, ch);
}
static size_t match_next(const cpm_text *p, size_t matched, cpm_u8 ch) {
  size_t k, i;
  while (matched && (unsigned char)p->data[matched] != ch) {
    for (k = matched - 1; k; k--) {
      for (i = 0; i < k; ++i)
        if (p->data[i] != p->data[matched - k + i])
          break;
      if (i == k)
        break;
    }
    matched = k;
  }
  if ((unsigned char)p->data[matched] == ch)
    ++matched;
  return matched;
}
static int copy_source_data(cpm_context *c, const char *path, pip_options *opts,
                            pip_output *out) {
  void *file = NULL;
  cpm_u8 *buffer, ch;
  size_t n, i, started = 0, ended = 0;
  int kind = device(path, 0), r = CPM_OK, closed, stop = 0,
      object = opts->value['O' - 'A'] != 0;
  if (kind < 0)
    return CPM_INVALID;
  if (kind == 5)
    return emit(out, opts, 26);
  if (kind == 4) {
    for (i = 0; i < 40; ++i) {
      r = emit(out, opts, 0);
      if (r)
        return r;
    }
    return CPM_OK;
  }
  buffer = c->platform.allocate(c->platform.opaque, 512);
  if (!buffer)
    return CPM_NOMEM;
  if (!kind)
    r = cpm_open(c, path, CPM_READ, &file);
  if (!r && !object) {
    size_t len = cpm_strlen(path);
    if (len >= 4 && (cpm_equal(path + len - 4, ".COM") ||
                     cpm_equal(path + len - 4, ".CMD")))
      object = 1;
  }
  while (!r && !stop) {
    n = 0;
    if (!kind)
      r = c->platform.read(cpm_filesystem(&c->platform), file, buffer, 512, &n);
    else {
      if (kind == 1)
        r = cpm_console_read(c, buffer);
      else
        r = cpm_device_read(c, 0, buffer);
      if (r == CPM_END)
        r = CPM_OK;
      else if (!r)
        n = 1;
    }
    if (r || !n)
      break;
    if (n > 512) {
      r = CPM_IO;
      break;
    }
    for (i = 0; i < n; ++i) {
      ch = buffer[i];
      if (!object && ch == 26) {
        stop = 1;
        break;
      }
      if (opts->value['Z' - 'A'])
        ch &= 127;
      if (opts->value['L' - 'A'] && ch >= 'A' && ch <= 'Z')
        ch = (cpm_u8)(ch - 'A' + 'a');
      if (opts->value['U' - 'A'] && ch >= 'a' && ch <= 'z')
        ch = (cpm_u8)(ch - 'a' + 'A');
      if (opts->value['E' - 'A'] && c->platform.console_write) {
        r = cpm_console_write(c, &ch, 1);
        if (r)
          break;
      }
      if (opts->start.length && started < opts->start.length) {
        started = match_next(&opts->start, started, ch);
        if (started == opts->start.length) {
          size_t j;
          for (j = 0; j < opts->start.length; ++j) {
            r = emit(out, opts, (cpm_u8)opts->start.data[j]);
            if (r)
              break;
          }
        }
        if (r)
          break;
        continue;
      }
      if (opts->quit.length) {
        ended = match_next(&opts->quit, ended, ch);
        if (ended == opts->quit.length) {
          r = emit(out, opts, '\r');
          if (!r)
            r = emit(out, opts, '\n');
          stop = 1;
          break;
        }
      }
      if (opts->value['B' - 'A'] && ch == 19 && !out->device)
        r = flush(out);
      else
        r = emit(out, opts, ch);
      if (r)
        break;
    }
  }
  if (file) {
    closed = c->platform.close(cpm_filesystem(&c->platform), file);
    if (!r)
      r = closed;
  }
  cpm_free(c, buffer);
  return r;
}
static int copy_source(cpm_context *c, const char *path, pip_options *opts,
                       pip_output *out) {
  cpm_text user = {0};
  char digits[3 * sizeof(size_t) + 1], *p = digits + sizeof(digits) - 1,
                                       *full = NULL;
  size_t number = opts->value['G' - 'A'];
  int r, restored;
  if (!number || device(path, 0))
    return copy_source_data(c, path, opts, out);
  r = cpm_text_string(c, &user, c->user_area ? c->user_area : "0");
  if (r)
    return r;
  *p = 0;
  do {
    *--p = (char)('0' + number % 10);
    number /= 10;
  } while (number);
  r = cpm_select_user(c, p);
  if (!r)
    r = cpm_resolve(c, path, &full);
  restored = cpm_select_user(c, user.data);
  if (!r)
    r = restored;
  if (!r)
    r = copy_source_data(c, full, opts, out);
  cpm_free(c, full);
  cpm_text_free(c, &user);
  return r;
}
static int transfer(cpm_context *c, const char *destination, const char *source,
                    pip_options *opts, pip_output *existing) {
  pip_output out = {0};
  unsigned flags = 0;
  char *temporary = NULL;
  int r, closed;
  if (existing)
    return copy_source(c, source, opts, existing);
  out.c = c;
  out.device = device(destination, 1);
  out.line_start = 1;
  out.verify = opts->value['V' - 'A'] != 0;
  if (out.device < 0)
    return CPM_INVALID;
  if (out.device && out.verify)
    return CPM_INVALID;
  if (!out.device) {
    if (opts->value['W' - 'A']) {
      r = cpm_attributes(c, destination, &flags, 0);
      if (!r && (flags & CPM_INFO_READONLY)) {
        flags &= ~(unsigned)CPM_INFO_READONLY;
        r = cpm_attributes(c, destination, &flags, 1);
        if (r)
          return r;
      } else if (r && r != CPM_NOT_FOUND)
        return r;
    }
    /* Open source before truncating a target, and reject self-copy. */
    if (cpm_equal(destination, source))
      return CPM_INVALID;
    out.buffer = c->platform.allocate(c->platform.opaque, 512);
    if (out.verify)
      out.check = c->platform.allocate(c->platform.opaque, 512);
    if (!out.buffer || (out.verify && !out.check)) {
      cpm_free(c, out.buffer);
      cpm_free(c, out.check);
      return CPM_NOMEM;
    }
    r = cpm_tempfile(c, destination, &temporary, &out.file);
  } else
    r = CPM_OK;
  if (!r)
    r = copy_source(c, source, opts, &out);
  if (!r && !out.device)
    r = flush(&out);
  if (out.file) {
    closed = c->platform.close(cpm_filesystem(&c->platform), out.file);
    if (!r)
      r = closed;
  }
  if (!r && temporary)
    r = cpm_commit_file(c, temporary, destination, 0);
  if (temporary) {
    if (r)
      (void)cpm_remove(c, temporary);
    cpm_free(c, temporary);
  }
  cpm_free(c, out.buffer);
  cpm_free(c, out.check);
  return r;
}
typedef struct {
  const char *destination;
  pip_options *options;
} wildcard_copy;
static int copy_match(cpm_context *c, const char *source, void *opaque) {
  wildcard_copy *w = opaque;
  cpm_text target = {0};
  const char *base = source;
  unsigned flags = 0;
  char *full;
  cpm_file_info info;
  size_t i, n = cpm_strlen(w->destination);
  int r = cpm_resolve(c, source, &full);
  if (r)
    return r;
  r = c->platform.info
          ? c->platform.info(cpm_filesystem(&c->platform), full, &info)
          : CPM_UNSUPPORTED;
  cpm_free(c, full);
  if (r)
    return r;
  if (info.flags & CPM_INFO_DIRECTORY)
    return CPM_OK;
  r = cpm_attributes(c, source, &flags, 0);
  if (r)
    return r;
  if ((flags & CPM_INFO_SYSTEM) && !w->options->value['R' - 'A'])
    return CPM_OK;
  for (i = 0; source[i]; ++i)
    if (source[i] == '/' || source[i] == '\\' || source[i] == ':')
      base = source + i + 1;
  r = cpm_text_string(c, &target, w->destination);
  if (!r && n && w->destination[n - 1] != ':' && w->destination[n - 1] != '/')
    r = cpm_text_string(c, &target, "/");
  if (!r)
    r = cpm_text_string(c, &target, base);
  if (!r)
    r = transfer(c, target.data, source, w->options, NULL);
  cpm_text_free(c, &target);
  return r;
}
int cpm_pip(cpm_context *c, int argc, const char *const *argv) {
  cpm_text expression = {0};
  pip_options options = {0};
  pip_output output = {0};
  wildcard_copy wildcard;
  char *dest = NULL, *source, *p, *next, *temporary = NULL;
  size_t i, split = 0, n;
  int r = CPM_OK, kind, closed, bracket = 0;
  if (argc == 1) {
    char *line;
    for (;;) {
      r = cpm_print(c, "*");
      if (r)
        break;
      r = cpm_read_line(c, &line);
      if (r == CPM_END)
        return CPM_OK;
      if (r)
        break;
      if (!*line) {
        cpm_free(c, line);
        return CPM_OK;
      }
      {
        const char *args[] = {"PIP", line};
        r = cpm_pip(c, 2, args);
      }
      cpm_free(c, line);
      if (r)
        break;
    }
    return r;
  }
  for (i = 1; i < (size_t)argc; ++i) {
    r = cpm_text_string(c, &expression, argv[i]);
    if (r)
      goto finish;
  }
  for (i = 0; i < expression.length; ++i)
    if (expression.data[i] == '=') {
      split = i;
      break;
    }
  if (!split)
    for (i = 0; i < expression.length; ++i)
      if (expression.data[i] == '_') {
        split = i;
        break;
      }
  if (!split || split + 1 >= expression.length) {
    r = CPM_INVALID;
    goto finish;
  }
  expression.data[split] = 0;
  dest = expression.data;
  source = expression.data + split + 1;
  r = parse_options(c, dest, &options);
  if (r)
    goto finish;
  n = cpm_strlen(dest);
  if (!n) {
    r = CPM_INVALID;
    goto finish;
  }
  kind = device(dest, 1);
  if (n && !kind && (dest[n - 1] == ':' || dest[n - 1] == '/')) {
    if (!*source) {
      r = CPM_INVALID;
      goto finish;
    }
    r = parse_options(c, source, &options);
    if (r)
      goto finish;
    wildcard.destination = dest;
    wildcard.options = &options;
    r = cpm_glob(c, source, copy_match, &wildcard);
    goto finish;
  }
  /* A single target may concatenate any number of sources. */
  output.c = c;
  output.device = kind;
  output.line_start = 1;
  if (kind < 0) {
    r = CPM_INVALID;
    goto finish;
  }
  if (cpm_equal(dest, "PRN:")) {
    options.value['T' - 'A'] = 8;
    options.value['N' - 'A'] = 1;
    options.value['P' - 'A'] = 60;
  }
  /* First parse each source before opening the destination. */
  for (p = source; *p; ++p) {
    if (*p == '[')
      bracket = 1;
    else if (*p == ']')
      bracket = 0;
    if (*p == ',' && !bracket)
      break;
  }
  next = *p ? p + 1 : NULL;
  *p = 0;
  r = parse_options(c, source, &options);
  if (r)
    goto finish;
  if (!next) {
    r = transfer(c, dest, source, &options, NULL);
    goto finish;
  }
  output.verify = options.value['V' - 'A'] != 0;
  if (!kind) {
    if (cpm_equal(dest, source)) {
      r = CPM_INVALID;
      goto finish;
    }
    output.buffer = c->platform.allocate(c->platform.opaque, 512);
    if (output.verify)
      output.check = c->platform.allocate(c->platform.opaque, 512);
    if (!output.buffer || (output.verify && !output.check)) {
      r = CPM_NOMEM;
      goto finish;
    }
    r = cpm_tempfile(c, dest, &temporary, &output.file);
    if (r)
      goto finish;
  }
  for (;;) {
    r = copy_source(c, source, &options, &output);
    if (r || !next)
      break;
    source = next;
    bracket = 0;
    for (p = source; *p; ++p) {
      if (*p == '[')
        bracket = 1;
      else if (*p == ']')
        bracket = 0;
      if (*p == ',' && !bracket)
        break;
    }
    next = *p ? p + 1 : NULL;
    *p = 0;
    r = parse_options(c, source, &options);
    if (r)
      break;
  }
  if (!r && !kind)
    r = flush(&output);
finish:
  if (output.file) {
    closed = c->platform.close(cpm_filesystem(&c->platform), output.file);
    if (!r)
      r = closed;
  }
  if (!r && temporary)
    r = cpm_commit_file(c, temporary, dest, 0);
  if (temporary) {
    if (r)
      (void)cpm_remove(c, temporary);
    cpm_free(c, temporary);
  }
  cpm_free(c, output.buffer);
  cpm_free(c, output.check);
  cpm_text_free(c, &options.start);
  cpm_text_free(c, &options.quit);
  cpm_text_free(c, &expression);
  return r;
}
