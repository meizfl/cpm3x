/* SPDX-License-Identifier: GPL-3.0-only */
/* C99 port of cpm68k_pgms/utils/FROMHEX.C. Accept original ; records and
 * CPM3X ;X records. Reject truncated input, bad lengths/checksums/order. */
#include "cpm3x_host.h"
#include "hexio.h"

static int get_byte(cpm_context *c,void *file,cpm_u8 *out)
{
    size_t n=0;
    int s=c->platform.read(c->platform.opaque,file,out,1,&n);
    return s ? s:n==1 ? CPM_OK:n==0 ? CPM_END:CPM_IO;
}
static int read_hex(cpm_context *c,void *file,unsigned digits,cpm_u32 *out)
{
    unsigned i,value;
    cpm_u8 ch;
    cpm_u32 n=0;
    int s;
    for(i=0;i<digits;++i) {
        s=get_byte(c,file,&ch); if(s) return s==CPM_END ? CPM_INVALID:s;
        value=hex_digit(ch); if(value>15) return CPM_INVALID;
        n=(n<<4)|value;
    }
    *out=n; return CPM_OK;
}
int main(int argc,char **argv)
{
    cpm_context c;
    void *in=NULL,*out=NULL;
    cpm_offset record,expected={0,0};
    cpm_u32 size,byte,checksum;
    cpm_u8 *data=NULL,ch;
    unsigned sum,i;
    int wide,s,closed,created=0;
    if(argc!=3) return 2;
    s=cpm_host_init(&c,NULL); if(s) return 1;
    data=c.platform.allocate(c.platform.opaque,255);
    if(!data) s=CPM_NOMEM;
    if(!s) s=cpm_open(&c,argv[1],CPM_READ,&in);
    if(!s) { s=cpm_open(&c,argv[2],CPM_WRITE|CPM_CREATE,&out); if(!s) created=1; }
    while(!s) {
        do { s=get_byte(&c,in,&ch); } while(!s && (ch=='\r' || ch=='\n' || ch==' ' || ch=='\t'));
        if(s || ch!=';') { if(!s || s==CPM_END) s=CPM_INVALID; break; }
        s=get_byte(&c,in,&ch); if(s) { if(s==CPM_END) s=CPM_INVALID; break; }
        wide=ch=='X';
        if(wide) s=read_hex(&c,in,2,&size);
        else {
            unsigned first=hex_digit(ch);
            s=read_hex(&c,in,1,&size);
            if(first>15) s=CPM_INVALID;
            if(!s) size|=(cpm_u32)first<<4;
        }
        if(s) break;
        record.hi=0;
        if(wide) s=read_hex(&c,in,8,&record.hi);
        if(!s) s=read_hex(&c,in,wide?8:4,&record.lo);
        if(s) break;
        if(cpm_offset_compare(record,expected)) { s=CPM_INVALID; break; }
        sum=(unsigned)size+record_checksum(record,wide);
        for(i=0;i<(unsigned)size;++i) {
            s=read_hex(&c,in,2,&byte); if(s) break;
            data[i]=(cpm_u8)byte; sum+=data[i];
        }
        if(s) break;
        s=read_hex(&c,in,4,&checksum); if(s) break;
        if((sum&65535U)!=checksum) { s=CPM_INVALID; break; }
        if(!size) {
            do { s=get_byte(&c,in,&ch); } while(!s && (ch=='\r' || ch=='\n' || ch==' ' || ch=='\t'));
            s=s==CPM_END ? CPM_OK:s ? s:CPM_INVALID;
            break;
        }
        s=cpm_write_all(&c,out,data,(size_t)size);
        if(!s) s=cpm_offset_add(&expected,1);
    }
    if(out) { closed=c.platform.close(c.platform.opaque,out); if(!s) s=closed; }
    if(in) { closed=c.platform.close(c.platform.opaque,in); if(!s) s=closed; }
    if(s && created) (void)cpm_remove(&c,argv[2]);
    cpm_free(&c,data); cpm_destroy(&c); return s ? 1:0;
}
