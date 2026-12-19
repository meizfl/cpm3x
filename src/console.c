/* SPDX-License-Identifier: GPL-3.0-only */
#include "session.h"

static int queue(cpm_context *c, cpm_session *s, cpm_u8 byte) {
  size_t n, i;
  cpm_u8 *next;
  if (s->input_head && s->input_head + s->input_size == s->input_capacity) {
    for (i = 0; i < s->input_size; ++i)
      s->typeahead[i] = s->typeahead[s->input_head + i];
    s->input_head = 0;
  }
  if (s->input_head + s->input_size == s->input_capacity) {
    n = s->input_capacity ? s->input_capacity * 2 : 16;
    if (n < s->input_capacity)
      return CPM_RANGE;
    next = c->platform.resize(c->platform.opaque, s->typeahead, n);
    if (!next)
      return CPM_NOMEM;
    s->typeahead = next;
    s->input_capacity = n;
  }
  s->typeahead[s->input_head + s->input_size++] = byte;
  return CPM_OK;
}
static int input(cpm_context *c, cpm_session *s, cpm_u8 *byte, int blocking) {
  int ready, r;
  if (s->input_file) {
    r = cpm_console_read(c, byte);
    if (r == CPM_END) {
      *byte = 26;
      return CPM_OK;
    }
    return r;
  }
  if (s->input_size) {
    *byte = s->typeahead[s->input_head++];
    if (!(--s->input_size))
      s->input_head = 0;
    return CPM_OK;
  }
  if (c->platform.console_raw_read)
    return c->platform.console_raw_read(c->platform.opaque, byte, blocking);
  if (!blocking) {
    if (!c->platform.console_ready)
      return CPM_UNSUPPORTED;
    r = c->platform.console_ready(c->platform.opaque, &ready);
    if (r || !ready)
      return r ? r : CPM_END;
  }
  return c->platform.console_read
             ? c->platform.console_read(c->platform.opaque, byte)
             : CPM_UNSUPPORTED;
}
static int ready(cpm_context *c, cpm_session *s, int *out) {
  if (s->input_size || s->input_file) {
    *out = 1;
    return CPM_OK;
  }
  return c->platform.console_ready
             ? c->platform.console_ready(c->platform.opaque, out)
             : CPM_UNSUPPORTED;
}
static int output(cpm_context *c, cpm_session *s, cpm_u8 byte) {
  int r;
  if (!c->platform.console_write)
    return CPM_UNSUPPORTED;
  r = cpm_console_write(c, &byte, 1);
  if (!r && s->list_echo) {
    r = cpm_device_write(c, 1, &byte, 1);
  }
  if (!r) {
    if (byte == '\r')
      s->column = 0;
    else if (byte == 8) {
      if (s->column)
        --s->column;
    } else if (byte != '\n') {
      if (s->column == SIZE_MAX)
        s->column &= 7;
      ++s->column;
    }
  }
  return r;
}
static int cooked(cpm_context *c, cpm_session *s, cpm_u8 byte) {
  int r = CPM_OK;
  unsigned n;
  if (byte == 9) {
    n = 8 - (unsigned)(s->column & 7);
    while (n-- && !r)
      r = output(c, s, ' ');
    return r;
  }
  if (byte < 32 && byte != 8 && byte != '\r' && byte != '\n') {
    r = output(c, s, '^');
    if (!r)
      r = output(c, s, (cpm_u8)(byte + '@'));
    return r;
  }
  return output(c, s, byte);
}
static int conbreak(cpm_context *c, cpm_session *s) {
  int available, r, pause = 0;
  cpm_u8 byte;
  if (!c->platform.console_ready || (s->console_mode & 2))
    return CPM_OK;
  r = c->platform.console_ready(c->platform.opaque, &available);
  if (r || !available)
    return r;
  do {
    if (c->platform.console_raw_read)
      r = c->platform.console_raw_read(c->platform.opaque, &byte, pause);
    else if (c->platform.console_read)
      r = c->platform.console_read(c->platform.opaque, &byte);
    else
      return CPM_UNSUPPORTED;
    if (r == CPM_END && !pause)
      return CPM_OK;
    if (r)
      return r;
    if (byte == 3)
      return CPM_END;
    if (byte == 19)
      pause = 1;
    else if (byte == 17)
      pause = 0;
    else if (byte == 16)
      s->list_echo = !s->list_echo;
    else {
      r = queue(c, s, byte);
      if (r)
        return r;
    }
  } while (pause);
  return CPM_OK;
}
int cpm_console_break(cpm_context *c) {
  cpm_session *s = cpm_get_session(c);
  return s ? conbreak(c, s) : CPM_NOMEM;
}
static int buffered(cpm_bdos_call *b, cpm_session *s) {
  cpm_context *c = b->context;
  cpm_u8 *dma = b->dma, ch;
  size_t count = 0, max, i, col, start = s->column, width;
  int r;
  if (!dma || b->dma_size < 2)
    return CPM_INVALID;
  max = dma[0];
  if (max > b->dma_size - 2)
    return CPM_RANGE;
  dma[1] = 0;
  while (count < max) {
    r = input(c, s, &ch, 1);
    if (r)
      return r;
    if (ch == '\r' || ch == '\n') {
      r = output(c, s, '\r');
      if (r)
        return r;
      break;
    }
    if (ch == 3 && !count)
      return CPM_END;
    if (ch == 8 || ch == 127) {
      if (!count)
        continue;
      col = start;
      width = 0;
      for (i = 0; i < count; ++i) {
        cpm_u8 old = dma[i + 2];
        width = old == 9 ? 8 - (col & 7) : old < 32 ? 2 : 1;
        col += width;
      }
      --count;
      while (width--) {
        r = output(c, s, 8);
        if (!r)
          r = output(c, s, ' ');
        if (!r)
          r = output(c, s, 8);
        if (r)
          return r;
      }
    } else if (ch == 21 || ch == 24) {
      r = output(c, s, '#');
      if (!r)
        r = output(c, s, '\r');
      if (!r)
        r = output(c, s, '\n');
      if (r)
        return r;
      count = 0;
      start = 0;
    } else if (ch == 18 || ch == 5) {
      r = output(c, s, '\r');
      if (!r)
        r = output(c, s, '\n');
      if (r)
        return r;
      start = 0;
      if (ch == 18)
        for (i = 0; i < count; ++i) {
          r = cooked(c, s, dma[i + 2]);
          if (r)
            return r;
        }
    } else if (ch == 16)
      s->list_echo = !s->list_echo;
    else {
      dma[count++ + 2] = ch;
      r = cooked(c, s, ch);
      if (r)
        return r;
    }
    dma[1] = (cpm_u8)count;
  }
  dma[1] = (cpm_u8)count;
  return CPM_OK;
}
int cpm_console_call(cpm_bdos_call *b, unsigned function, unsigned *result) {
  cpm_context *c = b->context;
  cpm_session *s = cpm_get_session(c);
  cpm_u8 byte = (cpm_u8)b->argument;
  const cpm_u8 *data = b->dma;
  size_t n, i;
  int r, available;
  if (!s)
    return CPM_NOMEM;
  switch (function) {
  case 1:
    r = input(c, s, &byte, 1);
    if (r)
      return r;
    *result = byte;
    return cooked(c, s, byte);
  case 2:
    r = conbreak(c, s);
    return r ? r : cooked(c, s, byte);
  case 3:
    r = cpm_device_read(c, 0, &byte);
    if (!r)
      *result = byte;
    return r;
  case 4:
  case 5:
    return cpm_device_write(c, function == 5 ? 1 : 0, &byte, 1);
  case 6:
    if (byte == 254) {
      r = ready(c, s, &available);
      if (!r)
        *result = available ? 255 : 0;
      return r;
    }
    if (byte == 255 || byte == 253) {
      r = input(c, s, &byte, byte == 253);
      if (r == CPM_END)
        return CPM_OK;
      if (!r)
        *result = byte;
      return r;
    }
    return output(c, s, byte);
  case 7:
  case 8:
    if (!c->platform.device_ready)
      return CPM_UNSUPPORTED;
    r = c->platform.device_ready(c->platform.opaque, 0, function == 8,
                                 &available);
    if (!r)
      *result = available ? 255 : 0;
    return r;
  case 9:
    if (!data)
      return CPM_INVALID;
    for (n = 0; n < b->dma_size && data[n] != s->delimiter; ++n) {
    }
    if (n == b->dma_size)
      return CPM_RANGE;
    for (i = 0; i < n; ++i) {
      r = conbreak(c, s);
      if (!r)
        r = cooked(c, s, data[i]);
      if (r)
        return r;
    }
    return CPM_OK;
  case 10:
    return buffered(b, s);
  case 11:
    r = ready(c, s, &available);
    if (!r)
      *result = available ? 255 : 0;
    return r;
  case 109:
    if (b->argument != 65535UL)
      s->console_mode = (unsigned)(b->argument & 65535);
    *result = s->console_mode;
    return CPM_OK;
  case 110:
    if (b->argument != 65535UL)
      s->delimiter = (unsigned)(b->argument & 255);
    *result = s->delimiter;
    return CPM_OK;
  case 111:
  case 112:
    if (b->dma_size && !data)
      return CPM_INVALID;
    if (function == 112)
      return cpm_device_write(c, 1, data, b->dma_size);
    for (i = 0; i < b->dma_size; ++i) {
      r = conbreak(c, s);
      if (!r)
        r = cooked(c, s, data[i]);
      if (r)
        return r;
    }
    return CPM_OK;
  default:
    return CPM_UNSUPPORTED;
  }
}
