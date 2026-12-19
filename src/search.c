/* SPDX-License-Identifier: GPL-3.0-only */
#include "cpm3x.h"

typedef struct {
    void *directory;
    char *path;
    cpm_u8 pattern[11];
} cpm_search;
static unsigned upper(unsigned ch) { return ch>='a' && ch<='z' ? ch-'a'+'A':ch; }
static size_t length(const char *s) { size_t n=0; while(s[n]) ++n; return n; }
static int folded_equal(const char *a,const char *b)
{
    while(*a && *b) if(upper((unsigned char)*a++)!=upper((unsigned char)*b++)) return 0;
    return *a==*b;
}
/* FCBs are case-insensitive even when hosted on a case-sensitive filesystem.
 * Native paths keep normal host semantics; only this boundary folds names. */
int cpm_legacy_path(cpm_context *c,const char *name,char **out)
{
    cpm_platform *p=&c->platform;
    cpm_file_info info;
    char *full=NULL,*parent=NULL,*match=NULL,*candidate;
    const char *entry,*base;
    void *directory=NULL;
    size_t i,prefix=0,n;
    int s,closed;
    *out=NULL;
    s=cpm_resolve(c,name,&full); if(s) return s;
    if(!p->info) { *out=full; return CPM_OK; }
    s=p->info(cpm_filesystem(p),full,&info);
    if(!s) {
        if(info.flags&CPM_INFO_DIRECTORY) { cpm_free(c,full); return CPM_INVALID; }
        *out=full; return CPM_OK;
    }
    if(s!=CPM_NOT_FOUND || !p->directory_open || !p->directory_next || !p->directory_close) {
        cpm_free(c,full); return s;
    }
    for(i=0;full[i];++i) if(full[i]=='/' || full[i]=='\\') prefix=i+1;
    base=full+prefix;
    parent=p->allocate(p->opaque,prefix ? prefix+1:2);
    if(!parent) { cpm_free(c,full); return CPM_NOMEM; }
    if(prefix) { for(i=0;i<prefix;++i) parent[i]=full[i]; parent[prefix]=0; }
    else { parent[0]='.'; parent[1]=0; }
    s=p->directory_open(cpm_filesystem(p),parent,&directory);
    if(s) { cpm_free(c,parent); cpm_free(c,full); return s; }
    for(;;) {
        s=p->directory_next(cpm_filesystem(p),directory,&entry);
        if(s==CPM_END) { s=match ? CPM_OK:CPM_NOT_FOUND; break; }
        if(s) break;
        if(!folded_equal(entry,base)) continue;
        if(match) { s=CPM_EXISTS; break; } /* ambiguous names differing only in case */
        n=length(entry);
        if(prefix>SIZE_MAX-1 || n>SIZE_MAX-prefix-1) { s=CPM_RANGE; break; }
        candidate=p->allocate(p->opaque,prefix+n+1);
        if(!candidate) { s=CPM_NOMEM; break; }
        for(i=0;i<prefix;++i) candidate[i]=full[i];
        for(i=0;i<=n;++i) candidate[prefix+i]=entry[i];
        match=candidate;
    }
    closed=p->directory_close(cpm_filesystem(p),directory);
    if(!s) s=closed;
    if(!s) {
        s=p->info(cpm_filesystem(p),match,&info);
        if(!s && (info.flags&CPM_INFO_DIRECTORY)) s=CPM_INVALID;
    }
    cpm_free(c,parent); cpm_free(c,full);
    if(s) cpm_free(c,match); else *out=match;
    return s;
}
static int name83(const char *name,cpm_u8 out[11])
{
    size_t i,n=0; unsigned ext=0,ch;
    for(i=0;i<11;++i) out[i]=' ';
    for(i=0;name[i];++i) {
        ch=(unsigned char)name[i];
        if(ch=='.') { if(ext || !n) return 0; ext=1; n=8; continue; }
        if(ch<=32 || ch>=127 || ch=='/' || ch=='\\' || ch==':' || ch=='?' || ch=='*') return 0;
        if(n>=(ext?11U:8U)) return 0;
        out[n++]=(cpm_u8)upper(ch);
    }
    return n && (!ext || n>8);
}
void cpm_bdos_reset(cpm_context *c)
{
    cpm_search *s=c->bdos_search;
    if(!s) return;
    if(s->directory) (void)c->platform.directory_close(cpm_filesystem(&c->platform),s->directory);
    cpm_free(c,s->path); cpm_free(c,s); c->bdos_search=NULL;
}
int cpm_bdos_search(cpm_context *c,const cpm_u8 *f,int first,cpm_u8 *dma,unsigned *result)
{
    cpm_search *s=c->bdos_search;
    cpm_platform *p=&c->platform;
    const char *name;
    char drive[3],*full;
    cpm_u8 encoded[11];
    cpm_file_info info;
    size_t a,b,i;
    unsigned user=0;
    int status;
    if(!p->directory_open || !p->directory_next || !p->directory_close || !p->info)
        return CPM_UNSUPPORTED;
    if(c->user_area) for(i=0;c->user_area[i];++i) {
        unsigned ch=(unsigned char)c->user_area[i];
        if(ch<'0' || ch>'9' || user>(255U-(ch-'0'))/10) return CPM_RANGE;
        user=user*10+(ch-'0');
    }
    if(first) {
        cpm_bdos_reset(c);
        if(f[0]>26) return CPM_INVALID;
        s=p->allocate(p->opaque,sizeof(*s)); if(!s) return CPM_NOMEM;
        s->directory=NULL; s->path=NULL; c->bdos_search=s;
        for(i=0;i<11;++i) s->pattern[i]=(cpm_u8)upper(f[i+1]&127);
        if(f[0]) { drive[0]=(char)('A'+f[0]-1); drive[1]=':'; drive[2]=0; }
        else drive[0]=0;
        status=cpm_resolve(c,drive,&s->path);
        if(!status) status=p->directory_open(cpm_filesystem(p),s->path,&s->directory);
        if(status) { cpm_bdos_reset(c); return status; }
    }
    if(!s) { *result=255; return CPM_OK; }
    for(;;) {
        status=p->directory_next(cpm_filesystem(p),s->directory,&name);
        if(status==CPM_END) { cpm_bdos_reset(c); *result=255; return CPM_OK; }
        if(status) { cpm_bdos_reset(c); return status; }
        if(!name83(name,encoded)) continue;
        for(i=0;i<11;++i) if(s->pattern[i]!='?' && s->pattern[i]!=encoded[i]) break;
        if(i!=11) continue;
        a=length(s->path); b=length(name);
        if(a>SIZE_MAX-2 || b>SIZE_MAX-a-2) return CPM_RANGE;
        full=p->allocate(p->opaque,a+b+2); if(!full) return CPM_NOMEM;
        for(i=0;i<a;++i) full[i]=s->path[i];
        full[a++]='/'; for(i=0;i<=b;++i) full[a+i]=name[i];
        status=p->info(cpm_filesystem(p),full,&info); cpm_free(c,full);
        if(status==CPM_NOT_FOUND) continue; /* directory changed while searching */
        if(status) return status;
        if(info.flags&CPM_INFO_DIRECTORY) continue;
        for(i=0;i<128;++i) dma[i]=0xe5;
        for(i=0;i<32;++i) dma[i]=0;
        dma[0]=(cpm_u8)user;
        for(i=0;i<11;++i) dma[i+1]=encoded[i];
        if(info.flags&CPM_INFO_READONLY) dma[9]|=128;
        dma[15]=info.size.hi || info.size.lo>16384UL ? 128:(cpm_u8)((info.size.lo+127)/128);
        *result=0; return CPM_OK;
    }
}
