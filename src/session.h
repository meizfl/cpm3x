/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef CPM_SESSION_H
#define CPM_SESSION_H
#include "cpm3x.h"
typedef struct {
    struct cpm_cwd *cwd;
    cpm_u8 scb[128];
    cpm_u8 password[32];
    int password_set;
    unsigned multi_sector,error_mode,console_mode,delimiter;
    char *search_path,*temporary_drive;
    size_t page_length,console_width;
    size_t column;
    int display,sub_first,stop;
    int list_echo;
    cpm_u8 *typeahead;
    size_t input_head,input_size,input_capacity;
    void *dma;
    size_t dma_size;
    void *input_file,*output_file;
    void *aux_input,*aux_output,*list_output;
} cpm_session;
cpm_session *cpm_get_session(cpm_context *);
void cpm_destroy_session(cpm_context *);
void cpm_sha256(const void *,size_t,cpm_u8 out[32]);
int cpm_console_call(cpm_bdos_call *,unsigned,unsigned *);
int cpm_bdos_extended(cpm_bdos_call *,unsigned,unsigned *);
int cpm_console_break(cpm_context *);
int cpm_run_utility(cpm_context *,int,const char *const *);
int cpm_utility_exists(const char *);
#endif
