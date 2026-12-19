/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef _WIN32
#define _POSIX_C_SOURCE 200809L
#endif
#include "cpm3x_host.h"
#include "check.h"
#include <string.h>
#include <sys/stat.h>
#ifdef _WIN32
#include <direct.h>
#define remove_directory _rmdir
#else
#include <unistd.h>
#define remove_directory rmdir
#endif

static void fcb_init(unsigned char f[36],const char name[11])
{ memset(f,0,36); memcpy(f+1,name,11); }
static void legacy(cpm_context *c)
{
    unsigned char fcb[36],dma[128],readback[128];
    cpm_bdos_call call={0};
    unsigned result;
    size_t i;
    fcb_init(fcb,"TEST    DAT");
    call.context=c; call.fcb=fcb; call.fcb_size=36; call.dma=dma; call.dma_size=128;
    CHECK(cpm_bdos(&call,22,&result)==CPM_OK);
    memset(dma,0x55,128);
    CHECK(cpm_bdos(&call,21,&result)==CPM_OK); CHECK(fcb[32]==1);
    fcb[32]=0; call.dma=readback;
    CHECK(cpm_bdos(&call,20,&result)==CPM_OK && result==0); CHECK(!memcmp(dma,readback,128));
    CHECK(cpm_bdos(&call,20,&result)==CPM_OK && result==1);
    fcb[33]=128; fcb[34]=0; fcb[35]=0; call.dma=dma; memset(dma,0xa5,128);
    CHECK(cpm_bdos(&call,40,&result)==CPM_OK); CHECK(fcb[12]==1 && fcb[32]==0);
    call.dma=readback;
    CHECK(cpm_bdos(&call,33,&result)==CPM_OK && result==0); CHECK(!memcmp(dma,readback,128));
    fcb[33]=12; memset(readback,0xcc,128);
    CHECK(cpm_bdos(&call,33,&result)==CPM_OK && result==0);
    for(i=0;i<128;++i) CHECK(readback[i]==0);
    CHECK(cpm_bdos(&call,35,&result)==CPM_OK); CHECK(fcb[33]==129 && fcb[34]==0);
    memcpy(fcb+1,"TEST????DAT",11);
    CHECK(cpm_bdos(&call,17,&result)==CPM_OK && result==0);
    CHECK(!memcmp(readback+1,"TEST    DAT",11));
    CHECK(cpm_bdos(&call,18,&result)==CPM_OK && result==255);
    fcb_init(fcb,"TEST    DAT");
    call.dma_size=127; CHECK(cpm_bdos(&call,33,&result)==CPM_INVALID);
    call.fcb_size=35; CHECK(cpm_bdos(&call,15,&result)==CPM_INVALID);
    call.fcb_size=36; call.dma_size=128;
    CHECK(cpm_bdos(&call,19,&result)==CPM_OK);
    {
        void *file;
        CHECK(cpm_open(c,"lower.dat",CPM_WRITE|CPM_CREATE,&file)==CPM_OK);
        CHECK(c->platform.close(c->platform.opaque,file)==CPM_OK);
        fcb_init(fcb,"LOWER   DAT");
        CHECK(cpm_bdos(&call,15,&result)==CPM_OK);
        CHECK(cpm_bdos(&call,22,&result)==CPM_EXISTS);
        memcpy(fcb+17,"RENAMED DAT",11);
        CHECK(cpm_bdos(&call,23,&result)==CPM_OK);
        fcb_init(fcb,"RENAMED DAT");
        CHECK(cpm_bdos(&call,19,&result)==CPM_OK);
    }
    fcb_init(fcb,"BOUND   DAT");
    CHECK(cpm_bdos(&call,22,&result)==CPM_OK);
    for(i=0;i<128;++i) CHECK(cpm_bdos(&call,21,&result)==CPM_OK);
    CHECK(fcb[12]==0 && fcb[32]==128 && fcb[15]==128);
    CHECK(cpm_bdos(&call,21,&result)==CPM_OK);
    CHECK(fcb[12]==1 && fcb[32]==1 && fcb[15]==1);
    CHECK(cpm_bdos(&call,36,&result)==CPM_OK); CHECK(fcb[33]==129 && fcb[34]==0);
    CHECK(cpm_bdos(&call,19,&result)==CPM_OK);
}
static void extended(cpm_context *c)
{
    unsigned char fcb[36],dma[384];
    cpm_bdos_call call={0};unsigned result;void *file;
    call.context=c;call.fcb=fcb;call.fcb_size=36;call.dma=dma;call.dma_size=sizeof(dma);
    fcb_init(fcb,"MULTI   DAT");
    CHECK(cpm_bdos(&call,22,&result)==CPM_OK);
    call.argument=3;CHECK(cpm_bdos(&call,44,&result)==CPM_OK);
    memset(dma,0x39,sizeof(dma));CHECK(cpm_bdos(&call,21,&result)==CPM_OK && fcb[32]==3);
    fcb[32]=0;call.argument=4;CHECK(cpm_bdos(&call,44,&result)==CPM_OK);
    CHECK(cpm_bdos(&call,20,&result)==CPM_INVALID);
    call.argument=2;CHECK(cpm_bdos(&call,44,&result)==CPM_OK);
    fcb[32]=2;CHECK(cpm_bdos(&call,20,&result)==CPM_OK && result==0x101);
    call.argument=1;CHECK(cpm_bdos(&call,44,&result)==CPM_OK);
    call.argument=0xabcd;CHECK(cpm_bdos(&call,108,&result)==CPM_OK && result==0xabcd);
    call.argument=65535;CHECK(cpm_bdos(&call,108,&result)==CPM_OK && result==0xabcd);
    call.argument=0;CHECK(cpm_bdos(&call,108,&result)==CPM_OK);
    CHECK(cpm_bdos(&call,28,&result)==CPM_OK);
    CHECK(cpm_bdos(&call,29,&result)==CPM_OK && (result&1));
    CHECK(cpm_open(c,"forbidden",CPM_WRITE|CPM_CREATE,&file)==CPM_READ_ONLY);
    call.argument=1;CHECK(cpm_bdos(&call,37,&result)==CPM_OK);
    fcb[12]=128;memcpy(dma,"secret  ",8);
    CHECK(cpm_bdos(&call,103,&result)==CPM_OK);
    CHECK(cpm_open(c,"MULTI.DAT",CPM_READ,&file)==CPM_ACCESS);
    CHECK(cpm_bdos(&call,106,&result)==CPM_OK);
    CHECK(cpm_open(c,"MULTI.DAT",CPM_READ,&file)==CPM_OK);
    CHECK(c->platform.close(cpm_filesystem(&c->platform),file)==CPM_OK);
    fcb[12]=0;CHECK(cpm_bdos(&call,103,&result)==CPM_OK);
    CHECK(cpm_bdos(&call,19,&result)==CPM_OK);
    CHECK(cpm_password(c,NULL,0)==CPM_OK);
}

int main(int argc,char **argv)
{
    cpm_platform p; cpm_context c;
    char temporary[]="/tmp/cpm3x-test-XXXXXX",longname[200];
    void *f;
    unsigned char data[4096],copy[4096];
    size_t n,i;
    cpm_offset pos={1,123},size;
    cpm_time now; cpm_date d;
    int code;
#ifdef _WIN32
    char *root=getenv("TEMP");
    (void)temporary;
    CHECK(root);
    CHECK(_chdir(root)==0);
    CHECK(_mkdir("cpm3x-test-native")==0);
    root="cpm3x-test-native";
#else
    char *root=mkdtemp(temporary);
    CHECK(root);
#endif
    CHECK(argc==2); cpm_host_platform(&p);
    CHECK(cpm_init(&c,&p)==CPM_OK); CHECK(cpm_mount(&c,"A",root)==CPM_OK);
    memset(longname,'n',180); memcpy(longname+180,".data",6);
    for(i=0;i<sizeof(data);++i) data[i]=(unsigned char)i;
    CHECK(cpm_open(&c,longname,CPM_WRITE|CPM_CREATE,&f)==CPM_OK);
    CHECK(cpm_write_all(&c,f,data,sizeof(data))==CPM_OK); CHECK(p.close(p.opaque,f)==CPM_OK);
    CHECK(cpm_copy(&c,longname,"copy.bin")==CPM_OK);
    CHECK(cpm_copy(&c,longname,"copy.bin")==CPM_EXISTS);
    CHECK(cpm_copy(&c,longname,longname)==CPM_EXISTS);
    CHECK(cpm_open(&c,"copy.bin",CPM_READ,&f)==CPM_OK);
    CHECK(p.read(p.opaque,f,copy,sizeof(copy),&n)==CPM_OK && n==sizeof(copy));
    CHECK(!memcmp(copy,data,n)); CHECK(p.close(p.opaque,f)==CPM_OK);
    CHECK(cpm_rename(&c,"copy.bin","renamed file.bin")==CPM_OK);
    CHECK(cpm_open(&c,"sparse.bin",CPM_READ|CPM_WRITE|CPM_CREATE,&f)==CPM_OK);
    CHECK(p.seek(p.opaque,f,pos)==CPM_OK); CHECK(cpm_write_all(&c,f,"X",1)==CPM_OK);
    CHECK(p.size(p.opaque,f,&size)==CPM_OK); CHECK(size.hi==1 && size.lo==124);
    CHECK(p.seek(p.opaque,f,pos)==CPM_OK);
    CHECK(p.read(p.opaque,f,copy,1,&n)==CPM_OK && n==1 && copy[0]=='X');
    pos.hi=0x80000000UL; CHECK(p.seek(p.opaque,f,pos)==CPM_RANGE);
    CHECK(p.close(p.opaque,f)==CPM_OK);
    CHECK(p.clock_get(p.opaque,&now)==CPM_OK); CHECK(!cpm_time_to_date(&now,&d)); CHECK(d.year>=2026);
    CHECK(p.execute(p.opaque,&c,argv[1],1,(const char *const *)(argv+1),&code)==CPM_OK && code==0);
    {
        const char *args[]={argv[1],"--read","A:renamed file.bin"};
        CHECK(p.execute(p.opaque,&c,argv[1],3,args,&code)==CPM_OK && code==0);
    }
    CHECK(cpm_open(&c,"bad.COM",CPM_WRITE|CPM_CREATE,&f)==CPM_OK);
    CHECK(cpm_write_all(&c,f,"\x0e\x09\xcd\x05\x00",5)==CPM_OK); CHECK(p.close(p.opaque,f)==CPM_OK);
#ifndef _WIN32
    {
        char *bad;
        CHECK(cpm_resolve(&c,"bad.COM",&bad)==CPM_OK);
        CHECK(chmod(bad,0700)==0);
        CHECK(p.execute(p.opaque,&c,bad,1,(const char *const *)(argv+1),&code)==CPM_UNSUPPORTED);
        cpm_free(&c,bad);
    }
#endif
    legacy(&c);extended(&c);
    CHECK(cpm_select_user(&c,"1000000")==CPM_OK);
    CHECK(cpm_open(&c,"user file.bin",CPM_WRITE|CPM_CREATE,&f)==CPM_OK);
    CHECK(cpm_write_all(&c,f,"user",4)==CPM_OK); CHECK(p.close(p.opaque,f)==CPM_OK);
    {
        const char *args[]={argv[1],"--read","A:user file.bin"};
        CHECK(p.execute(p.opaque,&c,argv[1],3,args,&code)==CPM_OK && code==0);
    }
    CHECK(cpm_remove(&c,"user file.bin")==CPM_OK);
    CHECK(cpm_select_user(&c,"0")==CPM_OK);
    CHECK(cpm_open(&c,"user file.bin",CPM_READ,&f)==CPM_NOT_FOUND);
    CHECK(cpm_remove(&c,".cpm3x-users/1000000")==CPM_OK);
    CHECK(cpm_remove(&c,".cpm3x-users")==CPM_OK);
    CHECK(cpm_remove(&c,longname)==CPM_OK); CHECK(cpm_remove(&c,"renamed file.bin")==CPM_OK);
    CHECK(cpm_remove(&c,"sparse.bin")==CPM_OK); CHECK(cpm_remove(&c,"bad.COM")==CPM_OK);
    cpm_destroy(&c); CHECK(remove_directory(root)==0);
    puts("host: long names, sparse file >4GiB, native COM and FCB I/O passed"); return 0;
}
