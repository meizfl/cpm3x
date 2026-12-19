/* SPDX-License-Identifier: GPL-3.0-only */
#include "text.h"
static int expand(cpm_context *c, const char *line, int argc,
                  const char *const *argv, cpm_text *out) {
  size_t i = 0, index, j;
  int s;
  while (line[i]) {
    if (line[i] != '$' || !line[i + 1]) {
      s = cpm_text_append(c, out, line + i++, 1);
      if (s)
        return s;
      continue;
    }
    ++i;
    if (line[i] == '$') {
      s = cpm_text_append(c, out, line + i++, 1);
      if (s)
        return s;
      continue;
    }
    if (line[i] == '*') {
      ++i;
      for (j = 2; j < (size_t)argc; ++j) {
        if (j > 2) {
          s = cpm_text_string(c, out, " ");
          if (s)
            return s;
        }
        s = cpm_text_string(c, out, argv[j]);
        if (s)
          return s;
      }
      continue;
    }
    if (line[i] == '{') {
      ++i;
      index = 0;
      if (line[i] < '0' || line[i] > '9')
        return CPM_INVALID;
      while (line[i] >= '0' && line[i] <= '9') {
        unsigned digit = (unsigned)(line[i++] - '0');
        if (index > (SIZE_MAX - digit) / 10)
          return CPM_RANGE;
        index = index * 10 + digit;
      }
      if (line[i++] != '}')
        return CPM_INVALID;
    } else if (line[i] >= '0' && line[i] <= '9')
      index = (size_t)(line[i++] - '0');
    else {
      s = cpm_text_string(c, out, "$");
      if (s)
        return s;
      continue;
    }
    if (index == 0)
      s = cpm_text_string(c, out, argv[1]);
    else if (index < (size_t)argc - 1)
      s = cpm_text_string(c, out, argv[index + 1]);
    else
      s = CPM_OK;
    if (s)
      return s;
  }
  return cpm_text_append(c, out, "", 0);
}
int cpm_submit(cpm_context *c, int argc, const char *const *argv) {
  void *file = NULL;
  cpm_text path = {0}, expanded = {0};
  char *line = NULL;
  cpm_session *session;
  int s, closed;
  if (argc < 2 || !c->platform.close)
    return CPM_INVALID;
  s = cpm_open(c, argv[1], CPM_READ, &file);
  if (s == CPM_NOT_FOUND) {
    s = cpm_text_string(c, &path, argv[1]);
    if (!s)
      s = cpm_text_string(c, &path, ".SUB");
    if (!s)
      s = cpm_open(c, path.data, CPM_READ, &file);
  }
  if (s) {
    cpm_text_free(c, &path);
    return s;
  }
  for (;;) {
    s = cpm_read_file_line(c, file, &line);
    if (s == CPM_END) {
      s = CPM_OK;
      break;
    }
    if (s)
      break;
    expanded.length = 0;
    s = expand(c, line, argc, argv, &expanded);
    cpm_free(c, line);
    line = NULL;
    if (!s)
      s = cpm_execute_line(c, expanded.data);
    session = c->session;
    if (s || c->program_status || (session && session->stop))
      break;
  }
  closed = c->platform.close(cpm_filesystem(&c->platform), file);
  if (!s)
    s = closed;
  cpm_text_free(c, &expanded);
  cpm_text_free(c, &path);
  return s;
}
