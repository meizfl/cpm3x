/* SPDX-License-Identifier: GPL-3.0-only */
#include "cpm3x.h"
#include "cpm3x_rsx.h"
#include "cpm3x_fb.h"
#include "check.h"
#include <string.h>

typedef struct {
    size_t calls,fail_at,active;
    const unsigned char *input;
    size_t input_position;
    unsigned char output[2048];
    size_t output_size;
    const char *expected_path;
    size_t expected_argc;
} fixture;
static int fail(fixture *f) { ++f->calls; return f->fail_at && f->calls==f->fail_at; }
static void *allocate(void *o,size_t n)
{
    fixture *f=o; void *p;
    if(fail(f)) return NULL;
    p=malloc(n); if(p) ++f->active; return p;
}
static void *resize(void *o,void *p,size_t n)
{
    fixture *f=o; void *next; int was_null=p==NULL;
    if(fail(f)) return NULL;
    next=realloc(p,n); if(next && was_null) ++f->active; return next;
}
static void release(void *o,void *p)
{ fixture *f=o; if(p) { CHECK(f->active>0); --f->active; free(p); } }
static int input(void *o,cpm_u8 *b)
{
    fixture *f=o;
    if(!f->input || !f->input[f->input_position]) return CPM_END;
    *b=f->input[f->input_position++]; return CPM_OK;
}
static int output(void *o,const void *p,size_t n)
{
    fixture *f=o;
    CHECK(n<=sizeof(f->output)-f->output_size);
    memcpy(f->output+f->output_size,p,n); f->output_size+=n; return CPM_OK;
}
static int execute(void *o,const cpm_context *c,const char *path,int argc,const char *const *argv,int *code)
{
    fixture *f=o; (void)c;
    CHECK(!strcmp(path,f->expected_path));
    CHECK((size_t)argc==f->expected_argc);
    if(argc==3) { CHECK(!strcmp(argv[1],"long name")); CHECK(!strcmp(argv[2],"")); }
    *code=7; return CPM_OK;
}
static int partial_write(void *o,void *file,const void *data,size_t n,size_t *done)
{
    fixture *f=o; (void)file;
    *done=n>3 ? 3:n;
    CHECK(*done<=sizeof(f->output)-f->output_size);
    memcpy(f->output+f->output_size,data,*done); f->output_size+=*done; return CPM_OK;
}
static int zero_write(void *o,void *file,const void *data,size_t n,size_t *done)
{ (void)o; (void)file; (void)data; (void)n; *done=0; return CPM_OK; }
static int fixed_clock(void *o,cpm_time *out)
{
    cpm_date d={2038,1,19,3,14,7}; (void)o;
    return cpm_time_from_date(&d,out) ? CPM_RANGE:CPM_OK;
}
static cpm_platform platform(fixture *f)
{
    cpm_platform p={0}; p.opaque=f;
    p.allocate=allocate; p.resize=resize; p.release=release;
    p.console_read=input; p.console_write=output; p.execute=execute;
    p.clock_get=fixed_clock;
    return p;
}
static void dates(void)
{
    cpm_date d={2038,1,19,3,14,7},back;
    cpm_time t,decoded;
    cpm_u8 bytes[8],legacy[5];
    int32_t first;
    long i;
    CHECK(!cpm_time_from_date(&d,&t)); CHECK(t.days==24855 && t.seconds==11647);
    ++d.second; CHECK(!cpm_time_from_date(&d,&t)); CHECK(t.seconds==11648);
    CHECK(!cpm_time_to_date(&t,&back)); CHECK(back.second==8 && back.year==2038);
    cpm_time_encode(&t,bytes); CHECK(!cpm_time_decode(bytes,&decoded));
    CHECK(decoded.days==t.days && decoded.seconds==t.seconds);
    CHECK(!cpm_time_to_legacy(&t,legacy)); CHECK(!cpm_time_from_legacy(legacy,&decoded));
    CHECK(decoded.days==t.days && decoded.seconds==t.seconds);
    d.year=2100; d.month=2; d.day=29; CHECK(cpm_time_from_date(&d,&t));
    d.year=2000; CHECK(!cpm_time_from_date(&d,&t));
    d.year=2400; CHECK(!cpm_time_from_date(&d,&t));
    d.year=1978; d.month=1; d.day=1; d.hour=0; d.minute=0; d.second=0;
    CHECK(!cpm_time_from_date(&d,&t)); CHECK(t.days==2922);
    CHECK(!cpm_time_to_legacy(&t,legacy)); CHECK(legacy[0]==1 && legacy[1]==0);
    legacy[0]=255; legacy[1]=255; legacy[2]=0x23; legacy[3]=0x59; legacy[4]=0x59;
    CHECK(!cpm_time_from_legacy(legacy,&t)); CHECK(!cpm_time_to_legacy(&t,bytes));
    CHECK(!memcmp(bytes,legacy,5)); ++t.days; CHECK(cpm_time_to_legacy(&t,bytes));
    legacy[2]=0x2a; CHECK(cpm_time_from_legacy(legacy,&t));
    d.year=1; CHECK(!cpm_time_from_date(&d,&t)); CHECK(t.days==-719162L);
    cpm_time_encode(&t,bytes); CHECK(!cpm_time_decode(bytes,&decoded)); CHECK(decoded.days==t.days);
    CHECK(!cpm_time_to_date(&t,&back)); CHECK(back.year==1 && back.month==1 && back.day==1);
    d.year=9999; d.month=12; d.day=31; CHECK(!cpm_time_from_date(&d,&t));
    CHECK(t.days==2932896L); CHECK(!cpm_time_to_date(&t,&back)); CHECK(back.year==9999 && back.day==31);
    ++t.days; CHECK(cpm_time_to_date(&t,&back));
    t.days=0; t.seconds=86400UL; CHECK(cpm_time_to_date(&t,&back));
    /* A complete Gregorian cycle, with an independent next-day oracle. */
    d.year=2000; d.month=1; d.day=1; d.hour=23; d.minute=59; d.second=59;
    CHECK(!cpm_time_from_date(&d,&t)); first=t.days;
    for(i=0;i<146097L;++i) {
        static const unsigned mdays[12]={31,28,31,30,31,30,31,31,30,31,30,31};
        unsigned count=mdays[d.month-1];
        int is_leap=d.year%4==0 && (d.year%100!=0 || d.year%400==0);
        if(d.month==2 && is_leap) ++count;
        CHECK(!cpm_time_from_date(&d,&t)); CHECK(t.days==first+i);
        CHECK(!cpm_time_to_date(&t,&back));
        CHECK(d.year==back.year && d.month==back.month && d.day==back.day);
        CHECK(back.hour==23 && back.minute==59 && back.second==59);
        if(++d.day>count) { d.day=1; if(++d.month>12) { d.month=1; ++d.year; } }
    }
}
static void offsets(void)
{
    cpm_offset v={0,UINT32_MAX},w;
    CHECK(cpm_offset_add(&v,1)==CPM_OK); CHECK(v.hi==1 && !v.lo);
    w=cpm_offset_records(UINT32_MAX); CHECK(w.hi==127 && w.lo==0xffffff80UL);
    CHECK(cpm_offset_compare(w,v)>0);
    v.hi=UINT32_MAX; v.lo=UINT32_MAX;
    CHECK(cpm_offset_add(&v,1)==CPM_RANGE); CHECK(v.hi==UINT32_MAX && v.lo==UINT32_MAX);
}
static void runtime(void)
{
    fixture f={0}; cpm_platform p=platform(&f); cpm_context c;
    cpm_bdos_call call={0}; unsigned result;
    char *s,*long_input,*many;
    unsigned char dma[10]="abc$";
    size_t i,n=100000;
    CHECK(cpm_init(&c,&p)==CPM_OK);
    CHECK(cpm_mount(&c,"A","/tmp/drive a")==CPM_OK);
    CHECK(cpm_mount(&c,"WORK","/tmp/work")==CPM_OK);
    CHECK(cpm_resolve(&c,"work:long file.name",&s)==CPM_OK);
    CHECK(!strcmp(s,"/tmp/work/long file.name")); cpm_free(&c,s);
    CHECK(cpm_resolve(&c,"/native/path",&s)==CPM_OK); CHECK(!strcmp(s,"/native/path")); cpm_free(&c,s);
    CHECK(cpm_resolve(&c,"NO:missing",&s)==CPM_NOT_FOUND);
    CHECK(cpm_execute_line(&c,"WORK:")==CPM_OK); CHECK(!strcmp(c.current_drive,"WORK"));
    f.expected_path="/tmp/work/HELLO"; f.expected_argc=3;
    CHECK(cpm_execute_line(&c,"HELLO 'long name' \"\"")==CPM_OK); CHECK(c.program_status==7);
    CHECK(cpm_execute_line(&c,"HELLO 'broken")==CPM_INVALID);
    CHECK(cpm_execute_line(&c," ; comment")==CPM_OK);
    for(i=0;i<300;++i) {
        char name[16]; snprintf(name,sizeof(name),"DRIVE%u",(unsigned)i);
        CHECK(cpm_mount(&c,name,".")==CPM_OK);
    }
    CHECK(cpm_select_drive(&c,"DRIVE299")==CPM_OK);
    long_input=malloc(n+2); CHECK(long_input); memset(long_input,'x',n);
    long_input[n]='\n'; long_input[n+1]=0; f.input=(const unsigned char *)long_input;
    CHECK(cpm_read_line(&c,&s)==CPM_OK); CHECK(strlen(s)==n); cpm_free(&c,s); free(long_input);
    f.input=NULL;
    many=malloc(12005); CHECK(many); memcpy(many,"GO ",3);
    for(i=0;i<6000;++i) { many[3+i*2]='x'; many[4+i*2]=' '; }
    many[12003]=0; f.expected_path="./GO"; f.expected_argc=6001;
    CHECK(cpm_execute_line(&c,many)==CPM_OK); free(many);
    call.context=&c; call.dma=dma; call.dma_size=sizeof(dma);
    CHECK(cpm_bdos(&call,9,&result)==CPM_OK); CHECK(f.output_size==3 && !memcmp(f.output,"abc",3));
    call.dma_size=3; CHECK(cpm_bdos(&call,9,&result)==CPM_RANGE);
    CHECK(cpm_bdos(&call,255,&result)==CPM_UNSUPPORTED);
    c.platform.write=partial_write; f.output_size=0;
    CHECK(cpm_write_all(&c,NULL,"abcdefgh",8)==CPM_OK);
    CHECK(f.output_size==8 && !memcmp(f.output,"abcdefgh",8));
    c.platform.write=zero_write; CHECK(cpm_write_all(&c,NULL,"x",1)==CPM_IO);
    cpm_destroy(&c); CHECK(f.active==0);
}
static void allocation_failures(void)
{
    size_t fail_at;
    for(fail_at=1;fail_at<35;++fail_at) {
        fixture f={0}; cpm_platform p=platform(&f); cpm_context c; char *path=NULL;
        f.fail_at=fail_at;
        CHECK(cpm_init(&c,&p)==CPM_OK);
        (void)cpm_mount(&c,"A","."); (void)cpm_mount(&c,"LONG","directory");
        (void)cpm_resolve(&c,"A:hello",&path); cpm_free(&c,path);
        (void)cpm_execute_line(&c,"HELP");
        cpm_destroy(&c); CHECK(f.active==0);
    }
}
static void clocks(void)
{
    fixture f={0}; cpm_platform p=platform(&f); cpm_context c;
    cpm_date d={2400,2,29,23,59,59},back;
    cpm_time t,now;
    cpm_bdos_call call={0}; cpm_u8 data[8]; unsigned result;
    CHECK(cpm_init(&c,&p)==CPM_OK);
    CHECK(!cpm_time_from_date(&d,&t)); CHECK(cpm_clock_set(&c,&t)==CPM_OK);
    CHECK(cpm_clock_get(&c,&now)==CPM_OK && now.days==t.days && now.seconds==t.seconds);
    call.context=&c; call.dma=data; call.dma_size=sizeof(data);
    CHECK(cpm_bdos(&call,105,&result)==CPM_RANGE);
    CHECK(cpm_bdos(&call,200,&result)==CPM_OK); CHECK(!cpm_time_decode(data,&now)); CHECK(now.days==t.days);
    CHECK(cpm_execute_line(&c,"DATE 1900-02-28T00:00:00Z")==CPM_OK);
    CHECK(cpm_clock_get(&c,&now)==CPM_OK); CHECK(!cpm_time_to_date(&now,&back)); CHECK(back.year==1900);
    CHECK(cpm_execute_line(&c,"DATE 2100-02-29T00:00:00Z")==CPM_RANGE);
    CHECK(cpm_execute_line(&c,"DATE 2038-01-19T03:14:08Z")==CPM_OK);
    CHECK(cpm_bdos(&call,105,&result)==CPM_OK && result==0x08);
    CHECK(cpm_bdos(&call,104,&result)==CPM_OK);
    CHECK(cpm_clock_get(&c,&now)==CPM_OK && now.seconds==11640);
    cpm_time_encode(&t,data); CHECK(cpm_bdos(&call,201,&result)==CPM_OK);
    CHECK(cpm_clock_get(&c,&now)==CPM_OK && now.days==t.days && now.seconds==t.seconds);
    cpm_destroy(&c); CHECK(f.active==0);
}
static int rsx_handler(cpm_rsx_link *next,void *opaque,cpm_bdos_call *b,unsigned function,unsigned *result)
{
    unsigned *count=opaque;int r;
    ++*count;
    CHECK(cpm_rsx_remove(b->context,"first")==CPM_BUSY);
    if(function==250) { *result=1234;return CPM_OK; }
    r=cpm_rsx_next(next,b,function,result);
    if(!r && function==12) ++*result;
    return r;
}
static void extensions(void)
{
    fixture f={0};cpm_platform p=platform(&f);cpm_context c;
    cpm_bdos_call b={0};cpm_rsx_request request={"FIRST",250,NULL,0};
    unsigned result,first=0,second=0;
    CHECK(cpm_init(&c,&p)==CPM_OK);b.context=&c;
    CHECK(cpm_rsx_install(&c,"first",rsx_handler,&first,NULL)==CPM_OK);
    CHECK(cpm_rsx_install(&c,"FIRST",rsx_handler,&first,NULL)==CPM_EXISTS);
    CHECK(cpm_rsx_install(&c,"second",rsx_handler,&second,NULL)==CPM_OK);
    CHECK(cpm_bdos(&b,12,&result)==CPM_OK && result==0x33 && first==1 && second==1);
    b.dma=&request;b.dma_size=sizeof(request);
    CHECK(cpm_bdos(&b,60,&result)==CPM_OK && result==1234);
    CHECK(cpm_rsx_remove(&c,"second")==CPM_OK);
    CHECK(cpm_rsx_remove(&c,"missing")==CPM_NOT_FOUND);
    CHECK(cpm_bdos(&b,12,&result)==CPM_OK && result==0x32);
    cpm_destroy(&c);CHECK(f.active==0);
}
static void framebuffer_test(void)
{
    uint32_t pixels[12*32+2];cpm_framebuffer fb;size_t i;int white=0;
    for(i=0;i<sizeof(pixels)/sizeof(*pixels);++i) pixels[i]=0x12345678;
    CHECK(cpm_fb_init(&fb,pixels+1,12,32,12)==CPM_OK);
    CHECK(cpm_fb_write(&fb,"A",1)==CPM_OK);
    for(i=1;i<12*16;++i) white|=pixels[i]!=0;
    CHECK(white && !pixels[1] && pixels[3]==0xe0e0e0);
    for(i=0;i<200;++i) CHECK(cpm_fb_write(&fb,"X\n\r\b",4)==CPM_OK);
    CHECK(pixels[0]==0x12345678 && pixels[12*32+1]==0x12345678);
    CHECK(cpm_fb_init(&fb,pixels,11,32,12)==CPM_INVALID);
    CHECK(cpm_fb_init(&fb,pixels,12,SIZE_MAX,12)==CPM_INVALID);
}
int main(void)
{
    dates(); offsets(); clocks(); runtime(); allocation_failures(); extensions(); framebuffer_test();
    puts("core: calendar cycle, Y2038, offsets, dynamic limits and failure cleanup passed");
    return 0;
}
