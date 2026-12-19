/* SPDX-License-Identifier: GPL-3.0-only */
#include "text.h"
static unsigned digit(unsigned ch) {
  if (ch >= '0' && ch <= '9')
    return ch - '0';
  if (ch >= 'a' && ch <= 'f')
    return ch - 'a' + 10;
  if (ch >= 'A' && ch <= 'F')
    return ch - 'A' + 10;
  return 16;
}
static int parse_byte(const char *p, cpm_u8 *out) {
  unsigned hi = digit((unsigned char)p[0]), lo = digit((unsigned char)p[1]);
  if (hi > 15 || lo > 15)
    return CPM_INVALID;
  *out = (cpm_u8)(hi * 16 + lo);
  return CPM_OK;
}
static int hex_number(const char *text, cpm_u32 *out) {
  cpm_u32 n = 0;
  unsigned value;
  if (!*text)
    return CPM_INVALID;
  while (*text) {
    value = digit((unsigned char)*text++);
    if (value > 15)
      return CPM_INVALID;
    if (n > (UINT32_MAX - value) / 16)
      return CPM_RANGE;
    n = n * 16 + value;
  }
  *out = n;
  return CPM_OK;
}
int cpm_hexcom(cpm_context *c, int argc, const char *const *argv) {
  cpm_text input = {0}, output = {0};
  char *line = NULL, *temporary = NULL;
  void *in = NULL, *out = NULL;
  cpm_u8 *record = NULL, count, high, low, type, checksum;
  unsigned sum;
  cpm_u32 base = 256, extension = 0, address;
  cpm_offset position;
  size_t i, n, len;
  int s, closed, ended = 0;
  if (argc < 2 || argc > 4 || !c->platform.close || !c->platform.seek)
    return CPM_INVALID;
  s = cpm_text_string(c, &input, argv[1]);
  if (s)
    goto done;
  s = cpm_open(c, input.data, CPM_READ, &in);
  if (s == CPM_NOT_FOUND) {
    s = cpm_text_string(c, &input, ".HEX");
    if (!s)
      s = cpm_open(c, input.data, CPM_READ, &in);
  }
  if (s)
    goto done;
  if (argc >= 3)
    s = cpm_text_string(c, &output, argv[2]);
  else {
    len = cpm_strlen(argv[1]);
    n = len;
    for (i = len; i; i--) {
      if (argv[1][i - 1] == '/' || argv[1][i - 1] == ':' ||
          argv[1][i - 1] == '\\')
        break;
      if (argv[1][i - 1] == '.') {
        n = i - 1;
        break;
      }
    }
    s = cpm_text_append(c, &output, argv[1], n);
    if (!s)
      s = cpm_text_string(c, &output, ".COM");
  }
  if (!s && argc == 4)
    s = hex_number(argv[3], &base);
  if (s)
    goto done;
  record = c->platform.allocate(c->platform.opaque, 255);
  if (!record) {
    s = CPM_NOMEM;
    goto done;
  }
  s = cpm_tempfile(c, output.data, &temporary, &out);
  if (s)
    goto done;
  for (;;) {
    s = cpm_read_file_line(c, in, &line);
    if (s == CPM_END) {
      s = ended ? CPM_OK : CPM_CORRUPT;
      break;
    }
    if (s)
      break;
    len = cpm_strlen(line);
    if (!len || (unsigned char)line[0] == 26) {
      cpm_free(c, line);
      line = NULL;
      continue;
    }
    if (ended || line[0] != ':' || len < 11 || parse_byte(line + 1, &count) ||
        len != (size_t)count * 2 + 11 || parse_byte(line + 3, &high) ||
        parse_byte(line + 5, &low) || parse_byte(line + 7, &type)) {
      s = CPM_CORRUPT;
      break;
    }
    sum = (unsigned)count + high + low + type;
    for (i = 0; i < count; ++i) {
      s = parse_byte(line + 9 + i * 2, &record[i]);
      if (s)
        break;
      sum += record[i];
    }
    if (s || parse_byte(line + 9 + (size_t)count * 2, &checksum) ||
        ((sum + checksum) & 255)) {
      s = CPM_CORRUPT;
      break;
    }
    address = ((cpm_u32)high << 8) | low;
    if (type == 0) {
      if (extension > UINT32_MAX - address || extension + address < base ||
          (count && extension + address > UINT32_MAX - (count - 1U))) {
        s = CPM_RANGE;
        break;
      }
      position.hi = 0;
      position.lo = extension + address - base;
      s = c->platform.seek(cpm_filesystem(&c->platform), out, position);
      if (!s)
        s = cpm_write_all(c, out, record, count);
    } else if (type == 1) {
      if (count || address)
        s = CPM_CORRUPT;
      else
        ended = 1;
    } else if (type == 2 || type == 4) {
      if (count != 2 || address)
        s = CPM_CORRUPT;
      else
        extension = (((cpm_u32)record[0] << 8) | record[1])
                    << (type == 2 ? 4 : 16);
    } else if (type == 3 || type == 5) {
      if (count != 4 || address)
        s = CPM_CORRUPT;
    } else
      s = CPM_CORRUPT;
    cpm_free(c, line);
    line = NULL;
    if (s)
      break;
  }
done:
  cpm_free(c, line);
  if (out) {
    closed = c->platform.close(cpm_filesystem(&c->platform), out);
    if (!s)
      s = closed;
  }
  if (in) {
    closed = c->platform.close(cpm_filesystem(&c->platform), in);
    if (!s)
      s = closed;
  }
  if (!s && temporary)
    s = cpm_commit_file(c, temporary, output.data, 0);
  if (s && temporary)
    (void)cpm_remove(c, temporary);
  cpm_free(c, temporary);
  cpm_free(c, record);
  cpm_text_free(c, &input);
  cpm_text_free(c, &output);
  return s;
}
int cpm_dump(cpm_context *c, const char *path) {
  static const char hex[] = "0123456789ABCDEF";
  cpm_offset offset = {0, 0};
  void *file;
  cpm_u8 bytes[16];
  char line[86];
  size_t n, i, p;
  int s, closed;
  if (!c->platform.read || !c->platform.close)
    return CPM_UNSUPPORTED;
  s = cpm_open(c, path, CPM_READ, &file);
  if (s)
    return s;
  while (!s) {
    n = 0;
    s = c->platform.read(cpm_filesystem(&c->platform), file, bytes, 16, &n);
    if (s || !n)
      break;
    if (n > 16) {
      s = CPM_IO;
      break;
    }
    for (i = 0; i < 16; ++i)
      line[i] =
          hex[((i < 8 ? offset.hi : offset.lo) >> ((7 - (i & 7)) * 4)) & 15];
    p = 16;
    line[p++] = ' ';
    for (i = 0; i < 16; ++i) {
      line[p++] = ' ';
      line[p++] = i < n ? hex[bytes[i] >> 4] : ' ';
      line[p++] = i < n ? hex[bytes[i] & 15] : ' ';
    }
    line[p++] = ' ';
    line[p++] = '|';
    for (i = 0; i < n; ++i)
      line[p++] = (char)(bytes[i] >= 32 && bytes[i] < 127 ? bytes[i] : '.');
    line[p++] = '|';
    line[p++] = '\n';
    line[p] = 0;
    s = cpm_print(c, line);
    if (!s)
      s = cpm_offset_add(&offset, (cpm_u32)n);
  }
  closed = c->platform.close(cpm_filesystem(&c->platform), file);
  return s ? s : closed;
}
