/* SPDX-License-Identifier: GPL-3.0-only */
#include "text.h"
int cpm_read_command_line(cpm_context *, char **);
static int physical(cpm_context *c, const char *s) {
  return c->platform.console_write
             ? c->platform.console_write(c->platform.opaque, s, cpm_strlen(s))
             : CPM_UNSUPPORTED;
}
int cpm_shell(cpm_context *c) {
  cpm_session *state = cpm_get_session(c);
  char *line;
  int s;
  if (!state)
    return CPM_NOMEM;
  state->stop = 0;
  s = physical(c, "CPM3X native C command processor. HELP for commands.\n");
  while (!s && !state->stop) {
    s = physical(c, c->current_drive ? c->current_drive : "");
    if (!s && c->user_area) {
      s = physical(c, "[");
      if (!s)
        s = physical(c, c->user_area);
      if (!s)
        s = physical(c, "]");
    }
    if (!s)
      s = physical(c, "> ");
    if (s)
      break;
    s = cpm_read_command_line(c, &line);
    if (s == CPM_END)
      return CPM_OK;
    if (s)
      break;
    s = cpm_execute_line(c, line);
    cpm_free(c, line);
    if (s) {
      int written = physical(c, "cpm3x: ");
      if (!written)
        written = physical(c, cpm_error_string(s));
      if (!written)
        written = physical(c, "\n");
      if (written)
        return written;
      s = CPM_OK;
    } else if (c->program_status) {
      s = physical(c, "Program returned an error.\n");
    }
  }
  return s;
}
