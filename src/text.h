/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef CPM_TEXT_H
#define CPM_TEXT_H
#include "session.h"
typedef struct { char *data; size_t length,capacity; } cpm_text;
size_t cpm_strlen(const char *);
int cpm_equal(const char *,const char *);
int cpm_text_append(cpm_context *,cpm_text *,const void *,size_t);
int cpm_text_string(cpm_context *,cpm_text *,const char *);
void cpm_text_free(cpm_context *,cpm_text *);
int cpm_read_all(cpm_context *,const char *,cpm_text *);
int cpm_write_file(cpm_context *,const char *,const void *,size_t,unsigned);
int cpm_read_file_line(cpm_context *,void *,char **);
int cpm_number(const char *,size_t *);
int cpm_print_number(cpm_context *,cpm_offset);
char *cpm_format_number(cpm_offset,char out[21]);
int cpm_wildcard(const char *,const char *);
int cpm_glob(cpm_context *,const char *,int (*)(cpm_context *,const char *,void *),void *);
int cpm_pip(cpm_context *,int,const char *const *);
int cpm_editor(cpm_context *,const char *);
int cpm_hexcom(cpm_context *,int,const char *const *);
int cpm_dump(cpm_context *,const char *);
int cpm_submit(cpm_context *,int,const char *const *);
int cpm_tempfile(cpm_context *,const char *,char **,void **);
int cpm_commit_file(cpm_context *,const char *,const char *,int backup);
#endif
