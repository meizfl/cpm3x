/* SPDX-License-Identifier: GPL-3.0-only */
#include "cpm3x.h"
#include "session.h"
#include "cpm3x_rsx.h"
#include "cpm3x_namespace.h"
#include "cpm3x_vfs.h"
#include "cpm3x_fd.h"
#include "cpm3x_posix.h"
int cpm_metadata_move(cpm_context *,const char *,const char *);
void cpm_metadata_forget(cpm_context *,const char *);

struct cpm_mount { struct cpm_mount *next; char *name, *directory; int read_only; };
static size_t length(const char *s) { size_t n=0; while(s[n]) ++n; return n; }
static unsigned upper(unsigned c) { return c>='a' && c<='z' ? c-'a'+'A' : c; }
static int equal(const char *a, const char *b, size_t n)
{
    size_t i;
    for(i=0;i<n;++i) if(!a[i] || upper((unsigned char)a[i])!=upper((unsigned char)b[i])) return 0;
    return a[n]==0;
}
static char *duplicate(cpm_context *c, const char *s)
{
    size_t n=length(s),i;
    char *p;
    if(n==SIZE_MAX) return NULL;
    p=c->platform.allocate(c->platform.opaque,n+1);
    if(p) for(i=0;i<=n;++i) p[i]=s[i];
    return p;
}
static int locate(cpm_context *c,const char *path,struct cpm_mount **mount,const char **suffix)
{
    size_t n=0;
    const char *drive=c->current_drive;
    struct cpm_mount *p;
    *mount=NULL; *suffix=path;
    if(path[0]=='/' || path[0]=='\\') return CPM_OK;
    while(path[n] && path[n]!=':' && path[n]!='/' && path[n]!='\\') ++n;
    if(path[n]==':') { drive=path; *suffix=path+n+1; }
    else n=drive ? length(drive):0;
    if(!drive) return CPM_OK;
    for(p=c->mounts;p;p=p->next) if(equal(p->name,drive,n)) { *mount=p; return CPM_OK; }
    return CPM_NOT_FOUND;
}
static int join(cpm_context *c,const char *a,const char *b,char **out)
{
    size_t x=length(a),y=length(b),i;
    char *s;
    if(x>SIZE_MAX-2 || y>SIZE_MAX-x-2) return CPM_RANGE;
    s=c->platform.allocate(c->platform.opaque,x+y+2); if(!s) return CPM_NOMEM;
    for(i=0;i<x;++i) s[i]=a[i];
    s[x++]='/'; for(i=0;i<=y;++i) s[x+i]=b[i];
    *out=s; return CPM_OK;
}
static int ensure_user(cpm_context *c,const char *path)
{
    struct cpm_mount *p;
    const char *suffix;
    char *base=NULL,*user=NULL;
    int s;
    if(c->vfs) return cpm_vfs_ensure_user(c,path);
    if(!c->user_area) return CPM_OK;
    s=locate(c,path,&p,&suffix); if(s || !p) return s;
    if(!c->platform.make_directory) return CPM_UNSUPPORTED;
    s=join(c,p->directory,".cpm3x-users",&base);
    if(!s) s=c->platform.make_directory(cpm_filesystem(&c->platform),base);
    if(!s) s=join(c,base,c->user_area,&user);
    if(!s) s=c->platform.make_directory(cpm_filesystem(&c->platform),user);
    cpm_free(c,base); cpm_free(c,user); return s;
}
int cpm_offset_add(cpm_offset *v, cpm_u32 n)
{
    cpm_u32 lo=v->lo+n;
    if(lo<v->lo && v->hi==UINT32_MAX) return CPM_RANGE;
    if(lo<v->lo) ++v->hi;
    v->lo=lo; return CPM_OK;
}
int cpm_offset_compare(cpm_offset a, cpm_offset b)
{
    if(a.hi!=b.hi) return a.hi<b.hi ? -1:1;
    return a.lo==b.lo ? 0 : a.lo<b.lo ? -1:1;
}
cpm_offset cpm_offset_records(cpm_u32 n)
{ cpm_offset v; v.hi=n>>25; v.lo=n<<7; return v; }
int cpm_init(cpm_context *c, const cpm_platform *p)
{
    if(!c || !p || !p->allocate || !p->resize || !p->release) return CPM_INVALID;
    c->identity=(cpm_identity){0};
    cpm_vfs_unwrap(p,&c->platform); c->vfs=NULL; c->fds=NULL; c->posix=NULL; c->mounts=NULL; c->current_drive=NULL; c->user_area=NULL; c->program_status=0;
    c->clock_delta.days=0; c->clock_delta.seconds=0; c->bdos_search=NULL; c->session=NULL; c->rsx=NULL;c->rsx_active=0;
    return CPM_OK;
}
void cpm_free(cpm_context *c, void *p)
{ if(p) c->platform.release(c->platform.opaque,p); }
void cpm_destroy(cpm_context *c)
{
    struct cpm_mount *p=c->mounts,*next;
    cpm_bdos_reset(c);
    cpm_rsx_destroy(c);
    cpm_destroy_session(c);
    cpm_posix_destroy(c);
    cpm_fd_destroy(c);
    cpm_vfs_destroy(c);
    while(p) {
        next=p->next; cpm_free(c,p->name); cpm_free(c,p->directory); cpm_free(c,p); p=next;
    }
    cpm_free(c,c->current_drive); cpm_free(c,c->user_area);
    c->mounts=NULL; c->current_drive=NULL; c->user_area=NULL;
    cpm_free(c,c->identity.groups); c->identity=(cpm_identity){0};
}
int cpm_select_drive(cpm_context *c, const char *drive)
{
    struct cpm_mount *p;
    char *s,*old;
    int status;
    if(!drive) return CPM_INVALID;
    for(p=c->mounts;p;p=p->next) if(equal(p->name,drive,length(drive))) {
        s=duplicate(c,p->name); if(!s) return CPM_NOMEM;
        old=c->current_drive; c->current_drive=s;
        status=ensure_user(c,"");
        if(status) { c->current_drive=old; cpm_free(c,s); return status; }
        cpm_free(c,old); cpm_bdos_reset(c); return CPM_OK;
    }
    return CPM_NOT_FOUND;
}
int cpm_select_user(cpm_context *c,const char *user)
{
    char *next=NULL,*old=c->user_area;
    size_t i;
    int s;
    if(!user || !*user) return CPM_INVALID;
    for(i=0;user[i];++i) if(!((user[i]>='0' && user[i]<='9') ||
        (user[i]>='a' && user[i]<='z') || (user[i]>='A' && user[i]<='Z') ||
        user[i]=='_' || user[i]=='-')) return CPM_INVALID;
    if(user[0]!='0' || user[1]) { next=duplicate(c,user); if(!next) return CPM_NOMEM; }
    c->user_area=next; s=ensure_user(c,"");
    if(s) { c->user_area=old; cpm_free(c,next); return s; }
    cpm_free(c,old); cpm_bdos_reset(c); return CPM_OK;
}
int cpm_visit_mounts(const cpm_context *c,int (*visit)(void *,const char *,const char *),void *o)
{
    const struct cpm_mount *p;
    int s;
    if(!visit) return CPM_INVALID;
    for(p=c->mounts;p;p=p->next) { s=visit(o,p->name,p->directory); if(s) return s; }
    return CPM_OK;
}
int cpm_drive_protect(cpm_context *c,const char *name,int read_only)
{
    struct cpm_mount *p;
    if(!name) name=c->current_drive;
    if(!name) return CPM_NOT_FOUND;
    for(p=c->mounts;p;p=p->next) if(equal(p->name,name,length(name))) {
        p->read_only=read_only!=0; return CPM_OK;
    }
    return CPM_NOT_FOUND;
}
int cpm_drive_vectors(const cpm_context *c,cpm_u32 *login,cpm_u32 *readonly)
{
    const struct cpm_mount *p;
    *login=*readonly=0;
    for(p=c->mounts;p;p=p->next) if(p->name[0] && !p->name[1]) {
        unsigned ch=upper((unsigned char)p->name[0]);
        if(ch<'A' || ch>'Z') continue;
        *login|=UINT32_C(1)<<(ch-'A');
        if(p->read_only) *readonly|=UINT32_C(1)<<(ch-'A');
    }
    return CPM_OK;
}
int cpm_check_write(cpm_context *c,const char *path)
{
    struct cpm_mount *p;
    const char *suffix;
    unsigned flags=0;
    int s;
    if(!path) return CPM_INVALID;
    s=locate(c,path,&p,&suffix); if(s) return s;
    if(p && p->read_only) return CPM_READ_ONLY;
    s=cpm_attributes(c,path,&flags,0);
    if(s==CPM_NOT_FOUND) return CPM_OK;
    if(s) return s;
    return flags&CPM_INFO_READONLY ? CPM_READ_ONLY:CPM_OK;
}
int cpm_drive_writable(cpm_context *c,const char *path)
{
    struct cpm_mount *p;const char *suffix;
    int s;
    if(!path) return CPM_INVALID;
    s=locate(c,path,&p,&suffix);if(s) return s;
    return p && p->read_only ? CPM_READ_ONLY:CPM_OK;
}
int cpm_mount(cpm_context *c, const char *drive, const char *directory)
{
    struct cpm_mount *p;
    char *name,*dir;
    size_t i;
    if(!drive || !directory || !*drive || !*directory) return CPM_INVALID;
    { int check=cpm_vfs_mount_check(c,drive);if(check) return check; }
    for(i=0;drive[i];++i) if(drive[i]==':' || drive[i]=='/' || drive[i]=='\\') return CPM_INVALID;
    dir=duplicate(c,directory); if(!dir) return CPM_NOMEM;
    for(p=c->mounts;p;p=p->next) if(equal(p->name,drive,length(drive))) {
        cpm_free(c,p->directory); p->directory=dir; cpm_bdos_reset(c); return CPM_OK;
    }
    name=duplicate(c,drive);
    p=c->platform.allocate(c->platform.opaque,sizeof(*p));
    if(!name || !p) { cpm_free(c,dir); cpm_free(c,name); cpm_free(c,p); return CPM_NOMEM; }
    p->name=name; p->directory=dir; p->read_only=0; p->next=c->mounts; c->mounts=p;
    if(!c->current_drive) {
        int status=cpm_select_drive(c,drive);
        if(status) { c->mounts=p->next; cpm_free(c,name); cpm_free(c,dir); cpm_free(c,p); }
        return status;
    }
    return CPM_OK;
}
int cpm_resolve(cpm_context *c,const char *path,char **out)
{
    struct cpm_mount *p;
    const char *suffix;
    char *base=NULL,*user=NULL,*canonical=NULL;
    int s;
    if(!path || !out) return CPM_INVALID;
    if(c->vfs) return cpm_vfs_path(c,path,out);
    *out=NULL;
    s=locate(c,path,&p,&suffix);if(s) return s;
    if(!p) { *out=duplicate(c,path);return *out?CPM_OK:CPM_NOMEM; }
    s=cpm_native_path(c,path,&canonical);if(s) return s;
    s=locate(c,canonical,&p,&suffix);
    while(*suffix=='/' || *suffix=='\\') ++suffix;
    if(!s && !c->user_area) s=join(c,p->directory,suffix,out);
    else if(!s) {
        s=join(c,p->directory,".cpm3x-users",&base);
        if(!s) s=join(c,base,c->user_area,&user);
        if(!s) s=join(c,user,suffix,out);
    }
    cpm_free(c,canonical);cpm_free(c,base);cpm_free(c,user);return s;
}
int cpm_open(cpm_context *c,const char *name,unsigned mode,void **file)
{
    char *p; int s;
    if(!file || !name) return CPM_INVALID;
    *file=NULL;
    if(!c->platform.open) return CPM_UNSUPPORTED;
    if(mode&CPM_WRITE) { s=cpm_check_write(c,name); if(s) return s; }
    s=cpm_authorize(c,name,(mode&CPM_WRITE)?2:1); if(s) return s;
    if(mode&CPM_CREATE) { s=ensure_user(c,name); if(s) return s; }
    s=cpm_resolve(c,name,&p); if(s) return s;
    s=c->platform.open(cpm_filesystem(&c->platform),p,mode,file); cpm_free(c,p); return s;
}
int cpm_remove(cpm_context *c,const char *name)
{
    char *p; int s;
    if(c->vfs) return cpm_vfs_remove(c,name);
    if(!c->platform.remove) return CPM_UNSUPPORTED;
    s=cpm_check_write(c,name); if(s) return s;
    s=cpm_authorize(c,name,4); if(s) return s;
    s=cpm_resolve(c,name,&p); if(s) return s;
    s=c->platform.remove(cpm_filesystem(&c->platform),p); cpm_free(c,p);
    if(!s) cpm_metadata_forget(c,name);
    return s;
}
int cpm_rename(cpm_context *c,const char *from,const char *to)
{
    char *a,*b; int s;
    cpm_file_info info;
    if(c->vfs) return cpm_vfs_rename(c,from,to);
    if(!c->platform.rename) return CPM_UNSUPPORTED;
    s=cpm_check_write(c,from); if(s) return s;
    s=cpm_check_write(c,to); if(s) return s;
    s=cpm_authorize(c,from,4); if(s) return s;
    s=cpm_resolve(c,from,&a); if(s) return s;
    s=cpm_resolve(c,to,&b);
    if(!s) {
        if(c->platform.info) {
            s=c->platform.info(cpm_filesystem(&c->platform),b,&info);
            if(s==CPM_OK) s=CPM_EXISTS;
            else if(s==CPM_NOT_FOUND) s=CPM_OK;
        }
        if(!s) s=c->platform.rename(cpm_filesystem(&c->platform),a,b);
        cpm_free(c,b);
    }
    cpm_free(c,a);
    if(!s) s=cpm_metadata_move(c,from,to);
    return s;
}
int cpm_write_all(cpm_context *c,void *file,const void *data,size_t size)
{
    const unsigned char *p=data;
    size_t done; int s;
    if(size && !data) return CPM_INVALID;
    if(!c->platform.write) return CPM_UNSUPPORTED;
    while(size) {
        done=0; s=c->platform.write(cpm_filesystem(&c->platform),file,p,size,&done);
        if(s) return s;
        if(!done || done>size) return CPM_IO;
        p+=done; size-=done;
    }
    return CPM_OK;
}
int cpm_copy(cpm_context *c,const char *source,const char *destination)
{
    void *in=NULL,*out=NULL;
    unsigned char *buffer;
    size_t count;
    int s,close_status;
    if(!c->platform.read || !c->platform.close) return CPM_UNSUPPORTED;
    buffer=c->platform.allocate(c->platform.opaque,512);
    if(!buffer) return CPM_NOMEM;
    s=cpm_open(c,source,CPM_READ,&in);
    if(!s) s=cpm_open(c,destination,CPM_WRITE|CPM_CREATE,&out);
    while(!s) {
        count=0; s=c->platform.read(cpm_filesystem(&c->platform),in,buffer,512,&count);
        if(s || !count) break;
        if(count>512) { s=CPM_IO; break; }
        s=cpm_write_all(c,out,buffer,count);
    }
    if(out) { close_status=c->platform.close(cpm_filesystem(&c->platform),out); if(!s) s=close_status; }
    if(in) { close_status=c->platform.close(cpm_filesystem(&c->platform),in); if(!s) s=close_status; }
    cpm_free(c,buffer); return s;
}
int cpm_print(cpm_context *c,const char *s)
{
    return cpm_console_write(c,s,length(s));
}
const char *cpm_error_string(int s)
{
    switch(s) {
    case CPM_OK:return "success"; case CPM_END:return "end of input";
    case CPM_INVALID:return "invalid argument"; case CPM_NOMEM:return "out of memory";
    case CPM_IO:return "I/O error"; case CPM_UNSUPPORTED:return "unsupported operation";
    case CPM_RANGE:return "value out of range"; case CPM_NOT_FOUND:return "not found";
    case CPM_EXISTS:return "destination already exists";
    case CPM_READ_ONLY:return "read-only file or filesystem";
    case CPM_ACCESS:return "access denied"; case CPM_BUSY:return "resource busy";
    case CPM_LOOP:return "symbolic link or mount loop";
    case CPM_CROSS_DEVICE:return "cross-volume operation";
    case CPM_BAD_DESCRIPTOR:return "bad file descriptor";
    case CPM_IS_DIRECTORY:return "is a directory";
    case CPM_NOT_SEEKABLE:return "not seekable";
    case CPM_NAME_TOO_LONG:return "filename or link target too long";
    case CPM_AGAIN:return "operation would block";
    case CPM_BROKEN_PIPE:return "broken pipe";
    case CPM_INTERRUPTED:return "interrupted operation";
    case CPM_PERMISSION:return "operation not permitted";
    case CPM_NOT_EMPTY:return "directory not empty";
    case CPM_NOT_DIRECTORY:return "not a directory";
    case CPM_DEADLOCK:return "deadlock detected";
    case CPM_OWNER_DEAD:return "mutex owner died";
    case CPM_CORRUPT:return "invalid or corrupt data"; default:return "unknown error";
    }
}
