/* SPDX-License-Identifier: GPL-3.0-only */
/* C99 port of cpm68k_pgms/utils/tohex.c. Default ;X records extend the old
 * 16-bit record number to 64 bits. --legacy retains the original format. */
#include "cpm3x_host.h"
#include "hexio.h"
#include <string.h>

static int emit(cpm_context *c,const cpm_u8 *data,size_t size,cpm_offset record,int wide)
{
    char text[90],*p=text;
    unsigned sum=(unsigned)size+record_checksum(record,wide);
    size_t i;
    *p++=';'; if(wide) *p++='X';
    p=emit_hex(p,(cpm_u32)size,2);
    if(wide) p=emit_hex(p,record.hi,8);
    p=emit_hex(p,record.lo,wide?8:4);
    for(i=0;i<size;++i) { sum+=data[i]; p=emit_hex(p,data[i],2); }
    p=emit_hex(p,(cpm_u32)(sum&65535U),4); *p++='\n'; *p=0;
    return cpm_print(c,text);
}
int main(int argc,char **argv)
{
    cpm_context c;
    void *file=NULL;
    cpm_u8 data[32];
    cpm_offset record={0,0};
    size_t n,got;
    int wide=1,s,closed;
    const char *path;
    if(argc==3 && !strcmp(argv[1],"--legacy")) { wide=0; path=argv[2]; }
    else if(argc==2) path=argv[1];
    else return 2;
    s=cpm_host_init(&c,NULL); if(s) return 1;
    s=cpm_open(&c,path,CPM_READ,&file);
    while(!s) {
        n=0;
        do {
            got=0; s=c.platform.read(c.platform.opaque,file,data+n,32-n,&got);
            if(s || !got) break;
            if(got>32-n) { s=CPM_IO; break; }
            n+=got;
        } while(n<32);
        if(s) break;
        if(!wide && (record.hi || record.lo>65535UL)) { s=CPM_RANGE; break; }
        s=emit(&c,data,n,record,wide);
        if(s || !n) break;
        s=cpm_offset_add(&record,1);
    }
    if(file) { closed=c.platform.close(c.platform.opaque,file); if(!s) s=closed; }
    cpm_destroy(&c); return s ? 1:0;
}
