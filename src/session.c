/* SPDX-License-Identifier: GPL-3.0-only */
#include "session.h"
cpm_session *cpm_get_session(cpm_context *c) {
  cpm_session *s = c->session;
  size_t i;
  if (s)
    return s;
  s = c->platform.allocate(c->platform.opaque, sizeof(*s));
  if (!s)
    return NULL;
  for (i = 0; i < sizeof(*s); ++i)
    ((unsigned char *)s)[i] = 0;
  s->cwd = NULL;
  s->search_path = NULL;
  s->temporary_drive = NULL;
  s->typeahead = NULL;
  s->dma = NULL;
  s->input_file = NULL;
  s->output_file = NULL;
  s->aux_input = NULL;
  s->aux_output = NULL;
  s->list_output = NULL;
  s->multi_sector = 1;
  s->delimiter = '$';
  s->page_length = 24;
  s->console_width = 80;
  s->display = 1;
  s->scb[5] = 0x31;
  s->scb[0x1a] = 79;
  s->scb[0x1c] = 23;
  s->scb[0x4c] = 0;
  s->scb[0x4d] = s->scb[0x4e] = s->scb[0x4f] = 0xff;
  c->session = s;
  return s;
}
void cpm_destroy_session(cpm_context *c) {
  cpm_session *s = c->session;
  if (!s)
    return;
  if (c->platform.close) {
    if (s->input_file)
      (void)c->platform.close(cpm_filesystem(&c->platform), s->input_file);
    if (s->output_file)
      (void)c->platform.close(cpm_filesystem(&c->platform), s->output_file);
    if (s->aux_input)
      (void)c->platform.close(cpm_filesystem(&c->platform), s->aux_input);
    if (s->aux_output)
      (void)c->platform.close(cpm_filesystem(&c->platform), s->aux_output);
    if (s->list_output)
      (void)c->platform.close(cpm_filesystem(&c->platform), s->list_output);
  }
  { void cpm_destroy_cwd(cpm_context *);cpm_destroy_cwd(c); }
  cpm_free(c, s->search_path);
  cpm_free(c, s->temporary_drive);
  cpm_free(c, s->typeahead);
  {
    volatile cpm_u8 *p = s->password;
    size_t i;
    for (i = 0; i < 32; ++i)
      p[i] = 0;
  }
  cpm_free(c, s);
  c->session = NULL;
}
