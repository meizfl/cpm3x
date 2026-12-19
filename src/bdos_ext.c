/* SPDX-License-Identifier: GPL-3.0-only */
#include "session.h"
#include "cpm3x_rsx.h"

int cpm_fcb_name(const cpm_u8 *, char out[16]);
int cpm_legacy_path(cpm_context *, const char *, char **);
static int current_name(cpm_bdos_call *b, char name[16]) {
  return !b->fcb || b->fcb_size < 36 ? CPM_INVALID : cpm_fcb_name(b->fcb, name);
}
static int disk_root(cpm_bdos_call *b, char drive[3]) {
  unsigned n = (unsigned)b->argument;
  if (n == 255)
    drive[0] = 0;
  else {
    if (n >= 26)
      return CPM_RANGE;
    drive[0] = (char)('A' + n);
    drive[1] = ':';
    drive[2] = 0;
  }
  return CPM_OK;
}
static void record_bytes(cpm_offset bytes, cpm_u8 out[3]) {
  cpm_u32 count;
  (void)cpm_offset_add(&bytes, 127);
  count = (bytes.lo >> 7) | (bytes.hi << 25);
  if (bytes.hi >= 1 || count > 0xffffffUL)
    count = 0xffffffUL;
  out[0] = (cpm_u8)count;
  out[1] = (cpm_u8)(count >> 8);
  out[2] = (cpm_u8)(count >> 16);
}
static int bios(cpm_bdos_call *b, unsigned *result) {
  cpm_bios_request *r = b->dma;
  cpm_bdos_call call = *b;
  if (!r || b->dma_size < sizeof(*r))
    return CPM_INVALID;
  call.dma = r->buffer;
  call.dma_size = r->size;
  call.argument = r->argument;
  switch (r->function) {
  case 0:
  case 1:
    return CPM_END;
  case 2:
    return cpm_console_call(&call, 11, result);
  case 3:
    call.argument = 253;
    return cpm_console_call(&call, 6, result);
  case 4:
    return cpm_console_call(&call, 6, result);
  case 5:
    return cpm_console_call(&call, 5, result);
  case 6:
    return cpm_console_call(&call, 4, result);
  case 7:
    return cpm_console_call(&call, 3, result);
  case 9:
    return cpm_bdos(&call, 14, result);
  case 12:
    return cpm_bdos(&call, 26, result);
  case 15:
    if (b->context->platform.device_ready) {
      int ready = 0, s = b->context->platform.device_ready(
                         b->context->platform.opaque, 1, 1, &ready);
      if (!s)
        *result = ready ? 255 : 0;
      return s;
    }
    return CPM_UNSUPPORTED;
  case 21:
    return cpm_flush(b->context);
  case 26:
    if (!r->buffer || r->size < sizeof(cpm_time))
      return CPM_INVALID;
    return r->argument ? cpm_clock_set(b->context, r->buffer)
                       : cpm_clock_get(b->context, r->buffer);
  default:
    return CPM_UNSUPPORTED;
  }
}
int cpm_parse_fcb(cpm_parse_request *r) {
  const char *p;
  unsigned field = 0, pos = 0, limit = 8, base = 1, ch, i;
  if (!r || !r->text || !r->fcb || r->size < 36)
    return CPM_INVALID;
  p = r->text;
  for (i = 0; i < 36; ++i)
    r->fcb[i] = 0;
  for (i = 1; i < 12; ++i)
    r->fcb[i] = ' ';
  while (*p == ' ' || *p == '\t')
    ++p;
  if (p[0] && p[1] == ':') {
    ch = (unsigned char)*p;
    if (ch >= 'a' && ch <= 'z')
      ch = ch - 'a' + 'A';
    if (ch < 'A' || ch > 'Z')
      return CPM_INVALID;
    r->fcb[0] = (cpm_u8)(ch - 'A' + 1);
    p += 2;
  }
  while (*p && *p != ' ' && *p != '\t' && *p != ',' && *p != '=' && *p != ';' &&
         *p != '\r' && *p != '\n') {
    ch = (unsigned char)*p++;
    if (ch == '.') {
      if (field)
        return CPM_INVALID;
      field = 1;
      pos = 0;
      limit = 3;
      base = 9;
      continue;
    }
    if (ch == '*') {
      while (pos < limit)
        r->fcb[base + pos++] = '?';
      continue;
    }
    if (ch < 33 || ch > 126 || ch == '/' || ch == '\\' || ch == ':' ||
        ch == '[' || ch == ']' || ch == '<' || ch == '>')
      return CPM_INVALID;
    if (pos >= limit)
      return CPM_RANGE;
    if (ch >= 'a' && ch <= 'z')
      ch = ch - 'a' + 'A';
    r->fcb[base + pos++] = (cpm_u8)ch;
  }
  r->end = p;
  return r->fcb[1] == ' ' ? CPM_INVALID : CPM_OK;
}
static int fcb_service(cpm_bdos_call *b, unsigned function) {
  cpm_context *c = b->context;
  char name[16], *path = NULL;
  cpm_u8 *data = b->dma, legacy[5], password[33];
  cpm_time times[3];
  cpm_offset position;
  unsigned flags;
  size_t i, n;
  int r = current_name(b, name);
  if (!r && function != 102)
    r = cpm_drive_writable(c, name);
  if (!r)
    r = cpm_legacy_path(c, name, &path);
  if (r)
    return r;
  switch (function) {
  case 30:
    flags = (b->fcb[9] & 128 ? CPM_INFO_READONLY : 0) |
            (b->fcb[10] & 128 ? CPM_INFO_SYSTEM : 0) |
            (b->fcb[11] & 128 ? CPM_INFO_ARCHIVE : 0);
    r = cpm_attributes(c, path, &flags, 1);
    break;
  case 99:
    position = cpm_offset_records(b->fcb[33] | ((cpm_u32)b->fcb[34] << 8) |
                                  ((cpm_u32)b->fcb[35] << 16));
    r = cpm_truncate(c, path, position);
    break;
  case 102:
    if (!data || b->dma_size < 8) {
      r = CPM_INVALID;
      break;
    }
    r = cpm_timestamps(c, path, times, 0);
    for (i = 0; !r && i < 2; ++i) {
      r = cpm_time_to_legacy(&times[i ? 2 : 0], legacy) ? CPM_RANGE : CPM_OK;
      if (!r)
        for (n = 0; n < 4; ++n)
          data[i * 4 + n] = legacy[n];
    }
    if (!r) {
      n = sizeof(password);
      r = cpm_metadata(c, path, "user.cpm3x.password", password, &n, 0);
      if (r == CPM_NOT_FOUND) {
        b->fcb[12] = 0;
        r = CPM_OK;
      } else if (!r) {
        if (n != 33)
          r = CPM_CORRUPT;
        else
          b->fcb[12] = password[0];
      }
    }
    break;
  default:
    if (!data || b->dma_size < 8) {
      r = CPM_INVALID;
      break;
    }
    n = 8;
    while (n && (data[n - 1] == ' ' || !data[n - 1]))
      --n;
    r = cpm_file_password(c, path, data, n, b->fcb[12] & 224);
    break;
  }
  cpm_free(c, path);
  return r;
}
int cpm_bdos_extended(cpm_bdos_call *b, unsigned function, unsigned *result) {
  cpm_context *c = b->context;
  cpm_session *s = cpm_get_session(c);
  cpm_u8 *data = b->dma, bytes[33];
  cpm_u32 login, readonly;
  cpm_disk_info disk;
  char drive[3], *line;
  size_t i, n;
  int r;
  if (!s)
    return CPM_NOMEM;
  switch (function) {
  case 27:
    if (!data || b->dma_size < sizeof(cpm_allocation_request))
      return CPM_INVALID;
    return c->platform.allocation_map
               ? c->platform.allocation_map(cpm_filesystem(&c->platform),
                                            (cpm_allocation_request *)data)
               : CPM_UNSUPPORTED;
  case 24:
  case 29:
    r = cpm_drive_vectors(c, &login, &readonly);
    if (!r)
      *result = (unsigned)((function == 24 ? login : readonly) & 65535);
    return r;
  case 28:
    return cpm_drive_protect(c, NULL, 1);
  case 30:
  case 99:
  case 102:
  case 103:
    return fcb_service(b, function);
  case 31:
    if (!data || b->dma_size < sizeof(cpm_disk_info))
      return CPM_INVALID;
    return cpm_disk_status(c, "", (cpm_disk_info *)data);
  case 37:
    for (i = 0; i < 16; ++i)
      if (b->argument & (UINT32_C(1) << i)) {
        drive[0] = (char)('A' + i);
        drive[1] = 0;
        r = cpm_drive_protect(c, drive, 0);
        if (r && r != CPM_NOT_FOUND)
          return r;
      }
    cpm_bdos_reset(c);
    return CPM_OK;
  /* These MP/M-only functions are documented no-ops in single-user CP/M 3,
   * as in BDOS30.ASM. They do not promise OS record locking. */
  case 38:
  case 39:
  case 42:
  case 43:
    return CPM_OK;
  case 44:
    if (!b->argument || b->argument > 128)
      return CPM_RANGE;
    s->multi_sector = (unsigned)b->argument;
    return CPM_OK;
  case 45:
    if (b->argument < 253 || b->argument > 255)
      return CPM_INVALID;
    s->error_mode = (unsigned)b->argument;
    return CPM_OK;
  case 46:
    if (!data || b->dma_size < 3)
      return CPM_INVALID;
    r = disk_root(b, drive);
    if (!r)
      r = cpm_disk_status(c, drive, &disk);
    if (!r)
      record_bytes(disk.free_bytes, data);
    return r;
  case 47:
    if (!data || !b->dma_size || data[0] > b->dma_size - 1)
      return CPM_INVALID;
    n = data[0];
    line = c->platform.allocate(c->platform.opaque, n + 1);
    if (!line)
      return CPM_NOMEM;
    for (i = 0; i < n; ++i)
      line[i] = (char)data[i + 1];
    line[n] = 0;
    r = cpm_execute_line(c, line);
    cpm_free(c, line);
    return r ? r : CPM_END;
  case 48:
  case 98:
    return cpm_flush(c);
  case 49:
    if (!data || b->dma_size < 2 || data[0] >= 99)
      return CPM_INVALID;
    i = data[0];
    if (data[1] < 254) {
      *result = (unsigned)(s->scb[i] | ((unsigned)s->scb[i + 1] << 8));
      return CPM_OK;
    }
    n = data[1] == 255 ? 1 : 2;
    if (b->dma_size < n + 2)
      return CPM_INVALID;
    for (n = 0; n < (data[1] == 255 ? 1U : 2U); ++n)
      s->scb[i + n] = data[n + 2];
    s->console_width = (size_t)s->scb[0x1a] + 1;
    s->page_length = (size_t)s->scb[0x1c] + 1;
    return CPM_OK;
  case 50:
    return bios(b, result);
  case 60:
    if(!data || b->dma_size<sizeof(cpm_rsx_request)) return CPM_INVALID;
    return cpm_rsx_invoke(c,(const cpm_rsx_request *)data,result);
  case 59:
    if (data && b->dma_size >= sizeof(cpm_exec_request)) {
      cpm_exec_request *request = (cpm_exec_request *)data;
      char *path;
      int code = 0;
      if (!c->platform.execute || !request->path || request->argc < 1 ||
          !request->argv)
        return CPM_INVALID;
      r = cpm_resolve(c, request->path, &path);
      if (r)
        return r;
      r = c->platform.execute(c->platform.opaque, c, path, request->argc,
                              request->argv, &code);
      c->program_status = (cpm_u32)code;
      cpm_free(c, path);
      return r;
    }
    return CPM_INVALID;
  case 100:
    if (!b->fcb || b->fcb_size < 36)
      return CPM_INVALID;
    drive[0] = 0;
    if (b->fcb[0]) {
      if (b->fcb[0] > 26)
        return CPM_RANGE;
      drive[0] = (char)('A' + b->fcb[0] - 1);
      drive[1] = ':';
      drive[2] = 0;
    }
    n = 12;
    return cpm_metadata(c, drive, "user.cpm3x.label", b->fcb + 1, &n, 1);
  case 101:
    r = disk_root(b, drive);
    if (r)
      return r;
    n = 12;
    r = cpm_metadata(c, drive, "user.cpm3x.label", bytes, &n, 0);
    if (r == CPM_NOT_FOUND)
      return CPM_OK;
    if (!r) {
      if (n != 12)
        return CPM_CORRUPT;
      *result = bytes[11];
    }
    return r;
  case 106:
    if (!data || b->dma_size < 8)
      return CPM_INVALID;
    n = 8;
    while (n && (data[n - 1] == ' ' || !data[n - 1]))
      --n;
    return cpm_password(c, data, n);
  case 107:
    if (!data || b->dma_size < 6)
      return CPM_INVALID;
    {
      const cpm_u8 serial[6] = {'C', 'P', 'M', '3', 'X', 1};
      for (i = 0; i < 6; ++i)
        data[i] = serial[i];
    }
    return CPM_OK;
  case 108:
    if (b->argument != 65535UL)
      c->program_status = (cpm_u32)(b->argument & 65535UL);
    *result = (unsigned)c->program_status;
    return CPM_OK;
  case 152:
    if (!data || b->dma_size < sizeof(cpm_parse_request))
      return CPM_INVALID;
    return cpm_parse_fcb((cpm_parse_request *)data);
  default:
    return CPM_UNSUPPORTED;
  }
}
