/* SPDX-License-Identifier: GPL-3.0-only */
#include "cpm3x_host.h"
#include <stdio.h>
#include <string.h>

int main(int argc,char **argv)
{
    cpm_context context;
    const char *root=NULL;
    int i=1,s,status=0;
    if(i<argc && !strcmp(argv[i],"--root")) {
        if(i+1>=argc) { fputs("--root requires a directory\n",stderr); return 2; }
        root=argv[i+1]; i+=2;
    }
    s=cpm_host_init(&context,root);
    if(s) { fprintf(stderr,"cpm3x: %s\n",cpm_error_string(s)); return 1; }
    if(!s && i<argc) {
        if(!strcmp(argv[i],"-c")) s=i+2==argc ? cpm_execute_line(&context,argv[i+1]):CPM_INVALID;
        else s=cpm_command(&context,argc-i,(const char *const *)(argv+i));
        status=s ? 1:(context.program_status ? (int)((context.program_status-1)%255+1):0);
    } else if(!s) {
        s=cpm_shell(&context);
    }
    if(s) { fprintf(stderr,"cpm3x: %s\n",cpm_error_string(s)); status=1; }
    cpm_destroy(&context); return status;
}
