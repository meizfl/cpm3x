/* SPDX-License-Identifier: GPL-3.0-only */
#include "cpm3x_host.h"

/* A native COM: the host loader starts main(), then BDOS calls are ordinary
 * C library calls with native pointers. No interpreter or emulated CPU. */
int main(int argc,char **argv)
{
    cpm_context context;
    cpm_bdos_call call={0};
    unsigned result;
    unsigned char text[]="Hello from a native COM through BDOS!\n$";
    int s;
    void *file;
    s=cpm_host_init(&context,NULL); if(s) return 1;
    if(argc==3) {
        s=cpm_open(&context,argv[2],CPM_READ,&file);
        if(!s) s=context.platform.close(context.platform.opaque,file);
        if(s) { cpm_destroy(&context); return 2; }
    }
    call.context=&context; call.dma=text; call.dma_size=sizeof(text);
    s=cpm_bdos(&call,9,&result);
    cpm_destroy(&context); return s ? 1:0;
}
