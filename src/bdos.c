/* SPDX-License-Identifier: GPL-3.0-only */
#include "cpm3x.h"
#include "session.h"

int cpm_bdos_search(cpm_context *,const cpm_u8 *,int,cpm_u8 *,unsigned *);
int cpm_legacy_path(cpm_context *,const char *,char **);

int cpm_fcb_name(const unsigned char *f,char name[16])
{
    unsigned i,n=0,ch,drive=f[0];
    if(drive>26) return CPM_INVALID;
    if(drive) { name[n++]=(char)('A'+drive-1); name[n++]=':'; }
    for(i=1;i<=11;++i) {
        ch=f[i]&127;
        if(i==9 && ch!=' ') name[n++]='.';
        if(ch==' ') continue;
        /* Never let an FCB name escape into host path syntax. */
        if(ch<33 || ch==127 || ch=='/' || ch=='\\' || ch==':' ||
           ch=='*' || ch=='?' || ch=='.') return CPM_INVALID;
        name[n++]=(char)ch;
    }
    name[n]=0;
    return n==(drive ? 2U:0U) ? CPM_INVALID:CPM_OK;
}
static cpm_u32 sequential(const unsigned char *f)
{ return (((cpm_u32)(f[14]&63)*UINT32_C(32)+(f[12]&31))*UINT32_C(128))+f[32]; }
static int set_sequential(unsigned char *f,cpm_u32 n)
{
    if(n>262144UL) return CPM_RANGE;
    if(n==262144UL) { f[32]=128; f[12]=31; f[14]=(cpm_u8)((f[14]&192)|63); return CPM_OK; }
    f[32]=(cpm_u8)(n&127); f[12]=(cpm_u8)((n>>7)&31);
    f[14]=(cpm_u8)((f[14]&192)|((n>>12)&63)); return CPM_OK;
}
static cpm_u32 random_record(const unsigned char *f)
{ return f[33] | ((cpm_u32)f[34]<<8) | ((cpm_u32)f[35]<<16); }
static int record_count(cpm_offset size,cpm_u32 *records)
{
    if(cpm_offset_add(&size,127)) return CPM_RANGE;
    if(size.hi>=128) return CPM_RANGE;
    *records=(size.hi<<25)|(size.lo>>7);
    return CPM_OK;
}
static int file_call(cpm_bdos_call *b,unsigned function,unsigned *result)
{
    cpm_context *c=b->context;
    cpm_platform *p=&c->platform;
    unsigned char *f=b->fcb,*dma=b->dma;
    char name[16],new_name[16],*path=NULL,*new_path=NULL;
    cpm_u8 renamed[12];
    cpm_u32 rec,count;
    cpm_offset pos;
    void *file=NULL;
    size_t done=0,i;
    int s,closed,writing=function==21 || function==34 || function==40;
    if(!f || b->fcb_size<36) return CPM_INVALID;
    s=cpm_fcb_name(f,name); if(s) return s;
    if(function!=36) {
        if(writing || function==19 || function==22 || function==23) { s=cpm_check_write(c,name); if(s) return s; }
        s=cpm_authorize(c,name,(function==19 || function==23)?4:(writing || function==22)?2:1);
        if(s) return s;
    }
    if(function==19) {
        if(!p->remove) return CPM_UNSUPPORTED;
        s=cpm_legacy_path(c,name,&path);
        if(!s) { s=cpm_remove(c,path); cpm_free(c,path); }
        return s;
    }
    if(function==23) {
        if(!p->rename || !p->info) return CPM_UNSUPPORTED;
        renamed[0]=f[0]; for(i=1;i<12;++i) renamed[i]=f[16+i];
        s=cpm_fcb_name(renamed,new_name); if(s) return s;
        s=cpm_legacy_path(c,name,&path); if(s) return s;
        s=cpm_legacy_path(c,new_name,&new_path);
        if(!s) s=CPM_EXISTS;
        else if(s==CPM_NOT_FOUND) {
            s=cpm_resolve(c,new_name,&new_path);
            if(!s) s=cpm_rename(c,path,new_path);
        }
        cpm_free(c,path); cpm_free(c,new_path); return s;
    }
    if(function==36) {
        rec=sequential(f); f[33]=(cpm_u8)rec; f[34]=(cpm_u8)(rec>>8); f[35]=(cpm_u8)(rec>>16);
        return CPM_OK;
    }
    if(!p->close) return CPM_UNSUPPORTED;
    if(function==22) {
        if(p->info) {
            s=cpm_legacy_path(c,name,&path);
            if(!s) { cpm_free(c,path); return CPM_EXISTS; }
            if(s!=CPM_NOT_FOUND) return s;
        }
        s=cpm_open(c,name,CPM_READ|CPM_WRITE|CPM_CREATE,&file);
        if(s) return s;
        s=p->close(cpm_filesystem(p),file);
        if(!s) for(i=12;i<36;++i) f[i]=0;
        return s;
    }
    if(!p->open) return CPM_UNSUPPORTED;
    s=cpm_legacy_path(c,name,&path);
    if(!s) { s=cpm_open(c,path,writing ? CPM_READ|CPM_WRITE:CPM_READ,&file); cpm_free(c,path); }
    if(s) return s;
    if(function==15 || function==35) {
        s=p->size ? p->size(cpm_filesystem(p),file,&pos):CPM_UNSUPPORTED;
        if(!s) s=record_count(pos,&count);
        if(!s && function==35) {
            if(count>0xffffffUL) s=CPM_RANGE;
            else { f[33]=(cpm_u8)count; f[34]=(cpm_u8)(count>>8); f[35]=(cpm_u8)(count>>16); }
        }
        if(!s && function==15) {
            rec=sequential(f)-f[32];
            count=count>rec ? count-rec:0;
            f[15]=(cpm_u8)(count>128 ? 128:count);
            for(i=16;i<32;++i) f[i]=0;
        }
    } else if(function!=16) {
        if(!dma || b->dma_size<128) s=CPM_INVALID;
        else if(!p->seek || (writing ? !p->write:!p->read)) s=CPM_UNSUPPORTED;
        else {
            rec=(function==20 || function==21) ? sequential(f):random_record(f);
            if(rec>=262144UL) s=CPM_RANGE;
            else {
                pos=cpm_offset_records(rec); s=p->seek(cpm_filesystem(p),file,pos);
                if(!s && writing) s=cpm_write_all(c,file,dma,128);
                if(!s && !writing) {
                    while(done<128) {
                        size_t got=0;
                        s=p->read(cpm_filesystem(p),file,dma+done,128-done,&got);
                        if(s || !got) break;
                        if(got>128-done) { s=CPM_IO; break; }
                        done+=got;
                    }
                    if(!s && !done) *result=1;
                    else if(!s) for(i=done;i<128;++i) dma[i]=0x1a;
                }
                if(!s) {
                    s=set_sequential(f,rec);
                    if(!s && !*result && (function==20 || function==21)) ++f[32];
                    if(!s && p->size) {
                        s=p->size(cpm_filesystem(p),file,&pos);
                        if(!s) s=record_count(pos,&count);
                        if(!s) {
                            cpm_u32 extent_start=rec&~UINT32_C(127);
                            count=count>extent_start ? count-extent_start:0;
                            f[15]=(cpm_u8)(count>128 ? 128:count);
                        }
                    }
                }
            }
        }
    }
    closed=p->close(cpm_filesystem(p),file); return s ? s:closed;
}
int cpm_bdos_base(cpm_bdos_call *b,unsigned function,unsigned *result)
{
    cpm_context *c;
    cpm_session *session;
    cpm_bdos_call normalized;
    cpm_time t;
    cpm_u8 legacy[5],ch;
    unsigned char *dma;
    size_t i;
    int s=CPM_OK;
    char drive[2],user[11];
    if(!b || !b->context || !result) return CPM_INVALID;
    c=b->context; session=c->session; *result=0;
    if(function==26) {
        if(b->dma_size && !b->dma) return CPM_INVALID;
        session=cpm_get_session(c); if(!session) return CPM_NOMEM;
        session->dma=b->dma; session->dma_size=b->dma_size; return CPM_OK;
    }
    if(!b->dma && session && session->dma) {
        normalized=*b; normalized.dma=session->dma; normalized.dma_size=session->dma_size; b=&normalized;
    }
    dma=b->dma;
    if((function>=1 && function<=11) || (function>=109 && function<=112)) return cpm_console_call(b,function,result);
    if(function==20 || function==21 || function==33 || function==34 || function==40) {
        cpm_bdos_call part=*b;
        unsigned count=session ? session->multi_sector:1,done,code=0;
        int random=function>=33;
        cpm_u32 base=0;
        if(!dma || count>b->dma_size/128 || !b->fcb || b->fcb_size<36) return CPM_INVALID;
        if(random) base=random_record(b->fcb);
        for(done=0;done<count;++done) {
            if(random) {
                cpm_u32 next=base+done;
                b->fcb[33]=(cpm_u8)next;b->fcb[34]=(cpm_u8)(next>>8);b->fcb[35]=(cpm_u8)(next>>16);
            }
            part.dma=dma+(size_t)done*128;part.dma_size=128;
            s=file_call(&part,function,&code); if(s || code) break;
        }
        if(random) { b->fcb[33]=(cpm_u8)base;b->fcb[34]=(cpm_u8)(base>>8);b->fcb[35]=(cpm_u8)(base>>16); }
        if(s || code) *result=(done<<8)|(code ? code:255);
        return s;
    }
    switch(function) {
    case 0: return CPM_END;
    case 12: *result=0x31; return CPM_OK;
    case 13: cpm_bdos_reset(c); return cpm_select_drive(c,"A");
    case 14:
        if(b->argument>=26) return CPM_RANGE;
        drive[0]=(char)('A'+b->argument); drive[1]=0; return cpm_select_drive(c,drive);
    case 15: case 16: case 19: case 20: case 21: case 22: case 23:
    case 33: case 34: case 35: case 36: case 40:
        s=file_call(b,function,result); if(s) *result=255; return s;
    case 17: case 18:
        if(!dma || b->dma_size<128 || (function==17 && (!b->fcb || b->fcb_size<36))) return CPM_INVALID;
        s=cpm_bdos_search(c,b->fcb,function==17,dma,result);
        if(s) *result=255;
        return s;
    case 25:
        if(!c->current_drive || !c->current_drive[0] || c->current_drive[1]) return CPM_RANGE;
        ch=(cpm_u8)c->current_drive[0];
        if(ch>='a' && ch<='z') ch=(cpm_u8)(ch-'a'+'A');
        if(ch<'A' || ch>'Z') return CPM_RANGE;
        *result=ch-'A'; return CPM_OK;
    case 32:
        if(b->argument!=255) {
            cpm_u32 value=b->argument;
            size_t n=sizeof(user)-1;
            if(value>UINT_MAX) return CPM_RANGE;
            user[n]=0;
            do { user[--n]=(char)('0'+value%10); value/=10; } while(value);
            s=cpm_select_user(c,user+n); if(s) return s;
        }
        if(c->user_area) {
            unsigned value=0,digit;
            for(i=0;c->user_area[i];++i) {
                ch=(cpm_u8)c->user_area[i];
                if(ch<'0' || ch>'9') return CPM_RANGE;
                digit=(unsigned)(ch-'0');
                if(value>(UINT_MAX-digit)/10) return CPM_RANGE;
                value=value*10+digit;
            }
            *result=value;
        }
        return CPM_OK;
    case 104:
        if(!dma || b->dma_size<4) return CPM_INVALID;
        for(i=0;i<4;++i) legacy[i]=dma[i];
        legacy[4]=0;
        if(cpm_time_from_legacy(legacy,&t)) return CPM_RANGE;
        return cpm_clock_set(c,&t);
    case 105:
        if(!dma || b->dma_size<4) return CPM_INVALID;
        s=cpm_clock_get(c,&t); if(s) return s;
        if(cpm_time_to_legacy(&t,legacy)) return CPM_RANGE;
        for(i=0;i<4;++i) dma[i]=legacy[i];
        *result=legacy[4]; return CPM_OK;
    /* CPM3X extensions: fixed 8-byte UTC timestamp, without the legacy
     * 16-bit day ceiling. Format is independent of host endian/alignment. */
    case 200:
        if(!dma || b->dma_size<8) return CPM_INVALID;
        s=cpm_clock_get(c,&t); if(s) return s;
        cpm_time_encode(&t,dma); return CPM_OK;
    case 201:
        if(!dma || b->dma_size<8) return CPM_INVALID;
        if(cpm_time_decode(dma,&t)) return CPM_RANGE;
        return cpm_clock_set(c,&t);
    default:
        s=cpm_bdos_extended(b,function,result);
        if(s) *result=255;
        return s;
    }
}
