/* SPDX-License-Identifier: GPL-3.0-only */
#include "cpm3x_host.h"
#include <stdio.h>
#include <stdlib.h>
#ifndef CPM_UTILITY_NAME
#error CPM_UTILITY_NAME must name an implemented command
#endif
int main(int argc, char **argv) {
  cpm_context context;
  const char **arguments;
  int i, status;
  if (argc < 1 || (size_t)argc > SIZE_MAX / sizeof(*arguments))
    return 1;
  arguments = malloc((size_t)argc * sizeof(*arguments));
  if (!arguments)
    return 1;
  arguments[0] = CPM_UTILITY_NAME;
  for (i = 1; i < argc; ++i)
    arguments[i] = argv[i];
  status = cpm_host_init(&context, NULL);
  if (!status) {
    status = cpm_command(&context, argc, arguments);
    if (status)
      fprintf(stderr, "%s: %s\n", CPM_UTILITY_NAME, cpm_error_string(status));
    if (!status && context.program_status)
      status = 1;
    cpm_destroy(&context);
  }
  free(arguments);
  return status ? 1 : 0;
}
