/* SPDX-License-Identifier: GPL-3.0-only */
#include "session.h"
int cpm_console_physical_read(cpm_context *c, cpm_u8 *byte) {
  cpm_session *s = c->session;
  if (s && s->input_size) {
    *byte = s->typeahead[s->input_head++];
    if (!(--s->input_size))
      s->input_head = 0;
    return CPM_OK;
  }
  return c->platform.console_read
             ? c->platform.console_read(c->platform.opaque, byte)
             : CPM_UNSUPPORTED;
}
int cpm_console_read(cpm_context *c, cpm_u8 *byte) {
  cpm_session *s = c->session;
  int r;
  size_t n = 0;
  if (s && s->input_file) {
    if (!c->platform.read || !c->platform.close)
      return CPM_UNSUPPORTED;
    r = c->platform.read(cpm_filesystem(&c->platform), s->input_file, byte, 1,
                         &n);
    if (r)
      return r;
    if (n == 1)
      return CPM_OK;
    if (n > 1)
      return CPM_IO;
    r = c->platform.close(cpm_filesystem(&c->platform), s->input_file);
    s->input_file = NULL;
    return r ? r : CPM_END;
  }
  return cpm_console_physical_read(c, byte);
}
int cpm_device_bind(cpm_context *c, unsigned device, int output,
                    const char *path) {
  cpm_session *s = cpm_get_session(c);
  void **slot, *file = NULL;
  int r;
  if (!s)
    return CPM_NOMEM;
  if (device > 1 || (device == 1 && !output) || !c->platform.close)
    return CPM_INVALID;
  slot = device == 1 ? &s->list_output
         : output    ? &s->aux_output
                     : &s->aux_input;
  if (path) {
    r = cpm_open(c, path,
                 output ? CPM_WRITE | CPM_CREATE | CPM_TRUNCATE : CPM_READ,
                 &file);
    if (r)
      return r;
  }
  if (*slot) {
    r = c->platform.close(cpm_filesystem(&c->platform), *slot);
    if (r) {
      if (file)
        c->platform.close(cpm_filesystem(&c->platform), file);
      *slot = NULL;
      return r;
    }
  }
  *slot = file;
  return CPM_OK;
}
int cpm_device_read(cpm_context *c, unsigned device, cpm_u8 *byte) {
  cpm_session *s = c->session;
  if (!device && s && s->aux_input) {
    size_t n = 0;
    int r = c->platform.read(cpm_filesystem(&c->platform), s->aux_input, byte,
                             1, &n);
    return r ? r : n == 1 ? CPM_OK : n == 0 ? CPM_END : CPM_IO;
  }
  return c->platform.device_read
             ? c->platform.device_read(c->platform.opaque, device, byte)
             : CPM_UNSUPPORTED;
}
int cpm_device_write(cpm_context *c, unsigned device, const void *data,
                     size_t size) {
  cpm_session *s = c->session;
  void *file = s ? device == 1 ? s->list_output : s->aux_output : NULL;
  if (file)
    return cpm_write_all(c, file, data, size);
  return c->platform.device_write
             ? c->platform.device_write(c->platform.opaque, device, data, size)
             : CPM_UNSUPPORTED;
}
int cpm_console_write(cpm_context *c, const void *data, size_t size) {
  cpm_session *s = c->session;
  if (s && s->output_file)
    return cpm_write_all(c, s->output_file, data, size);
  return c->platform.console_write
             ? c->platform.console_write(c->platform.opaque, data, size)
             : CPM_UNSUPPORTED;
}
int cpm_redirect(cpm_context *c, int output, const char *path) {
  cpm_session *s = cpm_get_session(c);
  void *file = NULL, **slot;
  int r, closed;
  if (!s)
    return CPM_NOMEM;
  if (!c->platform.close)
    return CPM_UNSUPPORTED;
  slot = output ? &s->output_file : &s->input_file;
  if (path) {
    r = cpm_open(c, path,
                 output ? CPM_WRITE | CPM_CREATE | CPM_TRUNCATE : CPM_READ,
                 &file);
    if (r)
      return r;
  }
  if (*slot) {
    closed = c->platform.close(cpm_filesystem(&c->platform), *slot);
    if (closed) {
      if (file)
        c->platform.close(cpm_filesystem(&c->platform), file);
      *slot = NULL;
      return closed;
    }
  }
  *slot = file;
  return CPM_OK;
}
