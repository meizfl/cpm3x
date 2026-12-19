/* SPDX-License-Identifier: GPL-3.0-only */
#include "text.h"
typedef struct {
  cpm_context *c;
  const char *path;
  char *temporary;
  void *source, *output;
  cpm_text text;
  size_t cursor;
  int eof, upper, done, numbers;
} editor;
static unsigned upper(unsigned ch) {
  return ch >= 'a' && ch <= 'z' ? ch - 'a' + 'A' : ch;
}
static int insert(editor *e, const char *data, size_t n, int uppercase) {
  size_t old = e->text.length, i;
  int s;
  /* Reserve using a separate source, then shift backwards. */
  if (n > SIZE_MAX - old - 1)
    return CPM_RANGE;
  if (old + n + 1 > e->text.capacity) {
    size_t cap = old + n + 1;
    char *next =
        e->c->platform.resize(e->c->platform.opaque, e->text.data, cap);
    if (!next)
      return CPM_NOMEM;
    e->text.data = next;
    e->text.capacity = cap;
  }
  s = CPM_OK;
  for (i = old; i > e->cursor; --i)
    e->text.data[i + n - 1] = e->text.data[i - 1];
  for (i = 0; i < n; ++i)
    e->text.data[e->cursor + i] =
        (char)(uppercase ? upper((unsigned char)data[i])
                         : (unsigned char)data[i]);
  e->cursor += n;
  e->text.length += n;
  e->text.data[e->text.length] = 0;
  return s;
}
static void erase(editor *e, size_t from, size_t to) {
  size_t i;
  if (to > e->text.length)
    to = e->text.length;
  for (i = to; i < e->text.length; ++i)
    e->text.data[from + i - to] = e->text.data[i];
  e->text.length -= to - from;
  if (e->text.data)
    e->text.data[e->text.length] = 0;
  if (e->cursor >= to)
    e->cursor -= to - from;
  else if (e->cursor > from)
    e->cursor = from;
}
static size_t begin_line(editor *e, size_t p) {
  while (p && e->text.data[p - 1] != '\n')
    --p;
  return p;
}
static size_t move_lines(editor *e, size_t p, size_t count, int negative) {
  while (count--) {
    if (negative) {
      p = begin_line(e, p);
      if (!p)
        break;
      p = begin_line(e, p - 1);
    } else {
      while (p < e->text.length && e->text.data[p++] != '\n') {
      }
      if (p == e->text.length)
        break;
    }
  }
  return p;
}
static int append_lines(editor *e, size_t count, int uppercase) {
  char *line;
  size_t i, old = e->cursor;
  int s = CPM_OK;
  e->cursor = e->text.length;
  while (count-- && !e->eof) {
    s = cpm_read_file_line(e->c, e->source, &line);
    if (s == CPM_END) {
      e->eof = 1;
      s = CPM_OK;
      break;
    }
    if (s)
      break;
    for (i = 0; line[i] && (unsigned char)line[i] != 26; ++i) {
    }
    s = insert(e, line, i, uppercase);
    if ((unsigned char)line[i] == 26)
      e->eof = 1;
    else if (!s)
      s = insert(e, "\n", 1, 0);
    cpm_free(e->c, line);
    if (s)
      break;
  }
  e->cursor = old;
  return s;
}
static int close_handles(editor *e) {
  int s = CPM_OK, r;
  if (e->source) {
    r = e->c->platform.close(cpm_filesystem(&e->c->platform), e->source);
    if (!s)
      s = r;
    e->source = NULL;
  }
  if (e->output) {
    r = e->c->platform.close(cpm_filesystem(&e->c->platform), e->output);
    if (!s)
      s = r;
    e->output = NULL;
  }
  return s;
}
static int open_editor(editor *e) {
  int s = cpm_open(e->c, e->path, CPM_READ, &e->source);
  e->eof = 0;
  if (s == CPM_NOT_FOUND) {
    e->source = NULL;
    e->eof = 1;
    s = CPM_OK;
  }
  if (!s)
    s = cpm_tempfile(e->c, e->path, &e->temporary, &e->output);
  return s;
}
static int finish(editor *e, int restart) {
  int s = append_lines(e, SIZE_MAX, 0);
  if (!s)
    s = cpm_write_all(e->c, e->output, e->text.data, e->text.length);
  if (!s && e->c->platform.flush)
    s = e->c->platform.flush(cpm_filesystem(&e->c->platform), e->output);
  {
    int r = close_handles(e);
    if (!s)
      s = r;
  }
  if (!s)
    s = cpm_commit_file(e->c, e->temporary, e->path, 1);
  if (!s) {
    cpm_free(e->c, e->temporary);
    e->temporary = NULL;
  }
  if (!s && restart) {
    e->text.length = e->cursor = 0;
    if (e->text.data)
      e->text.data[0] = 0;
    s = open_editor(e);
  } else if (!s)
    e->done = 1;
  return s;
}
static int find(editor *e, const cpm_text *pattern, int next) {
  size_t p = e->cursor, i;
  if (!pattern->length)
    return CPM_INVALID;
  for (;;) {
    while (p <= e->text.length && pattern->length <= e->text.length - p) {
      for (i = 0; i < pattern->length; ++i)
        if (e->text.data[p + i] != pattern->data[i])
          break;
      if (i == pattern->length) {
        e->cursor = p + pattern->length;
        return CPM_OK;
      }
      ++p;
    }
    if (!next || e->eof)
      return CPM_NOT_FOUND;
    {
      int s = append_lines(e, 1, 0);
      if (s)
        return s;
    }
  }
}
static int string_arg(editor *e, const char **cursor, cpm_text *out,
                      int uppercase) {
  const char *p = *cursor;
  int s;
  out->length = 0;
  while (*p && (unsigned char)*p != 26) {
    char ch = (char)(uppercase ? upper((unsigned char)*p) : (unsigned char)*p);
    ++p;
    if (ch == 12)
      s = cpm_text_string(e->c, out, "\n");
    else
      s = cpm_text_append(e->c, out, &ch, 1);
    if (s)
      return s;
  }
  if ((unsigned char)*p == 26)
    ++p;
  *cursor = p;
  return cpm_text_append(e->c, out, "", 0);
}
static int commands(editor *e, const char *p) {
  size_t count, start, end, i, original;
  int negative, s = CPM_OK, typed_upper;
  unsigned ch;
  cpm_text first = {0}, second = {0}, third = {0}, loaded = {0};
  while (*p && !e->done) {
    while (*p == ' ' || *p == '\t' || (unsigned char)*p == 26)
      ++p;
    if (!*p)
      break;
    negative = 0;
    count = 0;
    if (*p == '-' || *p == '+') {
      negative = *p == '-';
      ++p;
    }
    if (*p == '#') {
      count = SIZE_MAX;
      ++p;
    } else if (*p >= '0' && *p <= '9') {
      do {
        unsigned digit = (unsigned)(*p++ - '0');
        if (count > (SIZE_MAX - digit) / 10) {
          s = CPM_RANGE;
          goto done;
        }
        count = count * 10 + digit;
      } while (*p >= '0' && *p <= '9');
    } else
      count = 1;
    ch = (unsigned char)*p++;
    if (!ch) {
      e->cursor = move_lines(e, e->cursor, count, negative);
      break;
    }
    typed_upper = (ch >= 'A' && ch <= 'Z') || e->upper;
    ch = upper(ch);
    switch (ch) {
    case 'A':
      s = append_lines(e, count, typed_upper);
      break;
    case 'B':
      e->cursor = negative ? e->text.length : 0;
      break;
    case 'C':
      if (negative)
        e->cursor = count > e->cursor ? 0 : e->cursor - count;
      else
        e->cursor = count > e->text.length - e->cursor ? e->text.length
                                                       : e->cursor + count;
      break;
    case 'D':
      start = negative ? count > e->cursor ? 0 : e->cursor - count : e->cursor;
      end = negative                             ? e->cursor
            : count > e->text.length - e->cursor ? e->text.length
                                                 : e->cursor + count;
      erase(e, start, end);
      break;
    case 'K':
      start = negative ? move_lines(e, e->cursor, count, 1) : e->cursor;
      end = negative ? e->cursor : move_lines(e, e->cursor, count, 0);
      erase(e, start, end);
      break;
    case 'L':
      e->cursor = count ? move_lines(e, e->cursor, count, negative)
                        : begin_line(e, e->cursor);
      break;
    case 'T':
    case 'P':
      if (ch == 'P' && count) {
        cpm_session *state = cpm_get_session(e->c);
        size_t page = state ? state->page_length : 24;
        if (count > SIZE_MAX / page)
          count = SIZE_MAX;
        else
          count *= page;
        e->cursor = move_lines(e, e->cursor, count, negative);
      }
      start = count
                  ? (negative ? move_lines(e, e->cursor, count, 1) : e->cursor)
                  : begin_line(e, e->cursor);
      end = count ? (negative ? e->cursor : move_lines(e, e->cursor, count, 0))
                  : e->cursor;
      if (ch == 'P') {
        cpm_session *state = cpm_get_session(e->c);
        start = begin_line(e, e->cursor);
        end = move_lines(e, start, state ? state->page_length : 24, 0);
      }
      if (end > start)
        s = cpm_console_write(e->c, e->text.data + start, end - start);
      break;
    case 'I':
      if (*p && (unsigned char)*p != 26) {
        s = string_arg(e, &p, &first, typed_upper);
        if (!s)
          s = insert(e, first.data, first.length, 0);
      } else {
        char *line;
        if ((unsigned char)*p == 26)
          ++p;
        for (;;) {
          s = cpm_read_line(e->c, &line);
          if (s)
            break;
          for (i = 0; line[i] && (unsigned char)line[i] != 26; ++i) {
          }
          s = insert(e, line, i, typed_upper);
          if (!s && !line[i])
            s = insert(e, "\n", 1, 0);
          original = (unsigned char)line[i] == 26;
          cpm_free(e->c, line);
          if (s || original)
            break;
        }
      }
      break;
    case 'F':
    case 'N':
    case 'S':
    case 'J':
      s = string_arg(e, &p, &first, typed_upper);
      if (!s && (ch == 'S' || ch == 'J'))
        s = string_arg(e, &p, &second, typed_upper);
      if (!s && ch == 'J')
        s = string_arg(e, &p, &third, typed_upper);
      while (!s && count--) {
        s = find(e, &first, ch == 'N');
        if (s)
          break;
        if (ch == 'S') {
          start = e->cursor - first.length;
          erase(e, start, e->cursor);
          e->cursor = start;
          s = insert(e, second.data, second.length, 0);
        } else if (ch == 'J') {
          start = e->cursor;
          s = insert(e, second.data, second.length, 0);
          original = e->cursor;
          if (!s)
            s = find(e, &third, 0);
          if (!s) {
            erase(e, original, e->cursor - third.length);
            e->cursor = start + second.length;
          }
        }
      }
      break;
    case 'R':
      s = string_arg(e, &p, &first, 0);
      if (!s && !first.length)
        s = cpm_text_string(e->c, &first, "X$$$$.LIB");
      if (!s) {
        loaded.length = 0;
        s = cpm_read_all(e->c, first.data, &loaded);
      }
      if (!s) {
        for (i = 0; i < loaded.length && (unsigned char)loaded.data[i] != 26;
             ++i) {
        }
        s = insert(e, loaded.data, i, typed_upper);
      }
      break;
    case 'W':
      end = move_lines(e, 0, count, 0);
      s = cpm_write_all(e->c, e->output, e->text.data, end);
      if (!s)
        erase(e, 0, end);
      break;
    case 'X':
      end = move_lines(e, e->cursor, count, negative);
      start = negative ? end : e->cursor;
      end = negative ? e->cursor : end;
      s = cpm_write_file(e->c, "X$$$$.LIB",
                         e->text.data ? e->text.data + start : NULL,
                         end - start, CPM_CREATE | CPM_TRUNCATE);
      break;
    case 'U':
      e->upper = !negative;
      break;
    case 'V':
      e->numbers = count != 0;
      break;
    case 'E':
      s = finish(e, 0);
      break;
    case 'H':
      s = finish(e, 1);
      break;
    case 'O':
      s = close_handles(e);
      if (!s && e->temporary)
        s = cpm_remove(e->c, e->temporary);
      if (!s) {
        cpm_free(e->c, e->temporary);
        e->temporary = NULL;
        e->text.length = e->cursor = 0;
        s = open_editor(e);
      }
      break;
    case 'Q':
      e->done = 1;
      break;
    case 'M': {
      int forever = count <= 1;
      original = e->cursor;
      while (forever || count) {
        if (!forever)
          --count;
        s = cpm_console_break(e->c);
        if (s)
          break;
        s = commands(e, p);
        if (s || e->done)
          break;
        if (e->cursor == original && e->eof) {
          s = CPM_NOT_FOUND;
          break;
        }
        original = e->cursor;
      }
      if (s == CPM_NOT_FOUND)
        s = CPM_OK;
      p += cpm_strlen(p);
      break;
    }
    case 'Z':
      if (!count) {
        cpm_u8 byte;
        s = e->c->platform.console_raw_read
                ? e->c->platform.console_raw_read(e->c->platform.opaque, &byte,
                                                  1)
                : cpm_console_read(e->c, &byte);
      } else if (!e->c->platform.sleep_ms)
        s = CPM_UNSUPPORTED;
      else
        while (count-- && !s) {
          s = cpm_console_break(e->c);
          if (!s)
            s = e->c->platform.sleep_ms(e->c->platform.opaque, 500);
        }
      break;
    default:
      s = CPM_INVALID;
      break;
    }
    if (s)
      break;
  }
done:
  cpm_text_free(e->c, &first);
  cpm_text_free(e->c, &second);
  cpm_text_free(e->c, &third);
  cpm_text_free(e->c, &loaded);
  return s;
}
int cpm_editor(cpm_context *c, const char *path) {
  editor e = {0};
  char *line;
  int s, closed;
  e.c = c;
  e.path = path;
  s = open_editor(&e);
  while (!s && !e.done) {
    s = cpm_print(c, "*");
    if (s)
      break;
    s = cpm_read_line(c, &line);
    if (s == CPM_END) {
      s = CPM_OK;
      break;
    }
    if (s)
      break;
    s = commands(&e, line);
    cpm_free(c, line);
    if (s == CPM_INVALID || s == CPM_NOT_FOUND || s == CPM_RANGE) {
      cpm_print(c, "?\n");
      s = CPM_OK;
    }
  }
  closed = close_handles(&e);
  if (!s)
    s = closed;
  if (e.temporary)
    (void)cpm_remove(c, e.temporary);
  cpm_free(c, e.temporary);
  cpm_text_free(c, &e.text);
  return s;
}
