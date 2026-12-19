/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef CPM_TEST_CHECK_H
#define CPM_TEST_CHECK_H
#include <stdio.h>
#include <stdlib.h>
#define CHECK(expression) do { if(!(expression)) { \
    fprintf(stderr,"%s:%d: %s\n",__FILE__,__LINE__,#expression); exit(1); \
} } while(0)
#endif
