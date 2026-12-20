/* SPDX-License-Identifier: GPL-3.0-only */
/* Feature macros precede every system header, including cpm3x.h. */
#ifndef _WIN32
#ifndef _FILE_OFFSET_BITS
#define _FILE_OFFSET_BITS 64
#endif
#if defined(__linux__) && !defined(_TIME_BITS)
#define _TIME_BITS 64
#endif
#define _GNU_SOURCE 1
#define _POSIX_C_SOURCE 200809L
#endif
#include "cpm3x_host.h"
#include "session.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <time.h>
#include <fcntl.h>
#include <sys/stat.h>

#ifdef _WIN32
#include <windows.h>
#include <io.h>
#include <process.h>
#include <direct.h>
#include <conio.h>
#define host_open _open
#define host_close _close
#define host_fdopen _fdopen
#define host_fileno _fileno
#define host_fseeko _fseeki64
#define host_ftello _ftelli64
typedef __int64 host_position;
#else
#include <dirent.h>
#include <unistd.h>
#include <spawn.h>
#include <sys/wait.h>
#include <sys/statvfs.h>
#include <poll.h>
#include <termios.h>
#if defined(__linux__)
#include <sys/xattr.h>
#endif
#define host_open open
#define host_close close
#define host_fdopen fdopen
#define host_fileno fileno
#define host_fseeko fseeko
#define host_ftello ftello
typedef off_t host_position;
extern char **environ;
/* A hosted build must fail rather than silently retain Y2038/2GiB limits.
 * Small freestanding targets do not compile this adapter. */
typedef char require_large_files[sizeof(off_t)>=8 ? 1:-1];
typedef char require_time_after_2038[sizeof(time_t)>=8 ? 1:-1];
#endif

static int h_info(void *,const char *,cpm_file_info *);
static int host_error(int e)
{
    switch(e) {
    case EPERM:return CPM_PERMISSION;
    case EXDEV:return CPM_CROSS_DEVICE;
    case ELOOP:return CPM_LOOP;
    case ENOTDIR:return CPM_NOT_DIRECTORY;
    case EISDIR:return CPM_IS_DIRECTORY;
    case ENOTEMPTY:return CPM_NOT_EMPTY;
    case ENAMETOOLONG:return CPM_NAME_TOO_LONG;
    case ENOENT:return CPM_NOT_FOUND;
    case EEXIST:return CPM_EXISTS;
    case ENOMEM:return CPM_NOMEM;
    case EINVAL:return CPM_INVALID;
    case ERANGE:return CPM_RANGE;
    case EROFS:return CPM_READ_ONLY;
    case EACCES:return CPM_ACCESS;
#ifdef ENOTSUP
    case ENOTSUP:return CPM_UNSUPPORTED;
#endif
#ifdef ENODATA
    case ENODATA:return CPM_NOT_FOUND;
#endif
#ifdef ENOEXEC
    case ENOEXEC:return CPM_UNSUPPORTED;
#endif
#ifdef EOVERFLOW
    case EOVERFLOW:return CPM_RANGE;
#endif
    default:return CPM_IO;
    }
}
static void *h_alloc(void *o,size_t n) { (void)o; return malloc(n); }
static void *h_resize(void *o,void *p,size_t n) { (void)o; return realloc(p,n); }
static void h_free(void *o,void *p) { (void)o; free(p); }
static int h_input(void *o,cpm_u8 *b)
{
    int n; (void)o;
#ifdef _WIN32
    n=_read(_fileno(stdin),b,1);
#else
    ssize_t got;
    do { got=read(STDIN_FILENO,b,1); } while(got<0 && errno==EINTR);
    n=(int)got;
#endif
    return n==1 ? CPM_OK:n==0 ? CPM_END:host_error(errno);
}
static int h_output(void *o,const void *p,size_t n)
{ (void)o; return fwrite(p,1,n,stdout)==n && fflush(stdout)==0 ? CPM_OK:CPM_IO; }
static int h_ready(void *o,int *ready)
{
    (void)o;
#ifdef _WIN32
    HANDLE h=(HANDLE)_get_osfhandle(_fileno(stdin));
    DWORD available;
    if(_isatty(_fileno(stdin))) { *ready=_kbhit()!=0; return CPM_OK; }
    if(GetFileType(h)==FILE_TYPE_DISK) { *ready=!_eof(_fileno(stdin)); return CPM_OK; }
    if(!PeekNamedPipe(h,NULL,0,NULL,&available,NULL)) {
        if(GetLastError()==ERROR_BROKEN_PIPE) { *ready=0; return CPM_OK; }
        return CPM_IO;
    }
    *ready=available!=0; return CPM_OK;
#else
    struct termios old,raw;
    struct pollfd fd;
    int changed=tcgetattr(STDIN_FILENO,&old)==0,r,s=CPM_OK;
    if(changed) {
        raw=old; raw.c_lflag&=(tcflag_t)~(ICANON|ECHO); raw.c_cc[VMIN]=1; raw.c_cc[VTIME]=0;
        if(tcsetattr(STDIN_FILENO,TCSANOW,&raw)) return CPM_IO;
    }
    fd.fd=STDIN_FILENO; fd.events=POLLIN; fd.revents=0;
    do { r=poll(&fd,1,0); } while(r<0 && errno==EINTR);
    if(r<0) s=host_error(errno); else *ready=(fd.revents&POLLIN)!=0;
    if(changed && tcsetattr(STDIN_FILENO,TCSANOW,&old)) s=CPM_IO;
    return s;
#endif
}
static int h_raw(void *o,cpm_u8 *byte,int blocking)
{
    int ready,s;
#ifdef _WIN32
    if(!blocking) { s=h_ready(o,&ready); if(s || !ready) return s ? s:CPM_END; }
    if(_isatty(_fileno(stdin))) { *byte=(cpm_u8)_getch(); return CPM_OK; }
    return h_input(o,byte);
#else
    struct termios old,raw;
    int changed=tcgetattr(STDIN_FILENO,&old)==0;
    if(changed) {
        raw=old; raw.c_lflag&=(tcflag_t)~(ICANON|ECHO); raw.c_iflag&=(tcflag_t)~(ICRNL|INLCR);
        raw.c_cc[VMIN]=1; raw.c_cc[VTIME]=0;
        if(tcsetattr(STDIN_FILENO,TCSANOW,&raw)) return CPM_IO;
    }
    s=CPM_OK;
    if(!blocking) { s=h_ready(o,&ready); if(!s && !ready) s=CPM_END; }
    if(!s) s=h_input(o,byte);
    if(changed && tcsetattr(STDIN_FILENO,TCSANOW,&old)) s=CPM_IO;
    return s;
#endif
}
static int h_device_read(void *o,unsigned device,cpm_u8 *out)
{ return device ? CPM_UNSUPPORTED:h_raw(o,out,1); }
static int h_device_write(void *o,unsigned device,const void *data,size_t n)
{ return device>1 ? CPM_UNSUPPORTED:h_output(o,data,n); }
static int h_device_ready(void *o,unsigned device,int writing,int *ready)
{
    if(device>1 || (device && !writing)) return CPM_UNSUPPORTED;
    if(writing) { *ready=1; return CPM_OK; }
    return h_ready(o,ready);
}
static int h_open(void *o,const char *path,unsigned mode,void **result)
{
    int flags,fd,e;
    FILE *f;
    const char *fm;
    (void)o; *result=NULL;
    if(!(mode&(CPM_READ|CPM_WRITE)) || (mode&~31U) ||
       ((mode&(CPM_CREATE|CPM_TRUNCATE)) && !(mode&CPM_WRITE))) return CPM_INVALID;
    flags=(mode&CPM_WRITE) ? ((mode&CPM_READ) ? O_RDWR:O_WRONLY):O_RDONLY;
    if(mode&CPM_APPEND) flags|=O_APPEND;
#ifdef O_CLOEXEC
    flags|=O_CLOEXEC;
#endif
    if(mode&CPM_CREATE) flags|=O_CREAT;
    if((mode&CPM_CREATE) && !(mode&CPM_TRUNCATE)) flags|=O_EXCL;
    if(mode&CPM_TRUNCATE) flags|=O_TRUNC;
#ifdef _WIN32
    if(mode&CPM_APPEND) return CPM_UNSUPPORTED;
    flags|=_O_BINARY;
#endif
    fd=host_open(path,flags,0666);
    if(fd<0) return host_error(errno);
    fm=(mode&CPM_WRITE) ? ((mode&CPM_READ) ? "r+b":"wb"):"rb";
    f=host_fdopen(fd,fm);
    if(!f) { e=errno; host_close(fd); return host_error(e); }
    /* VFS handles are open descriptions, not user stdio streams. Completed
     * writes must be visible to independent opens and inode metadata calls. */
    if(setvbuf(f,NULL,_IONBF,0)) { fclose(f); return CPM_IO; }
    *result=f; return CPM_OK;
}
static int h_read(void *o,void *f,void *p,size_t n,size_t *done)
{ (void)o; *done=fread(p,1,n,(FILE *)f); return ferror((FILE *)f) ? CPM_IO:CPM_OK; }
static int h_write(void *o,void *f,const void *p,size_t n,size_t *done)
{ (void)o; *done=fwrite(p,1,n,(FILE *)f); return ferror((FILE *)f) ? CPM_IO:CPM_OK; }
static int h_seek(void *o,void *f,cpm_offset offset)
{
    host_position n;
    (void)o;
    if(offset.hi>0x7fffffffUL) return CPM_RANGE;
    n=(host_position)offset.hi*4294967296LL+(host_position)offset.lo;
    return host_fseeko((FILE *)f,n,SEEK_SET)==0 ? CPM_OK:host_error(errno);
}
static int h_size(void *o,void *f,cpm_offset *out)
{
    host_position n;
    (void)o;
    if(fflush((FILE *)f)) return CPM_IO;
#ifdef _WIN32
    {
        struct _stati64 st;
        if(_fstati64(host_fileno((FILE *)f),&st)) return host_error(errno);
        n=st.st_size;
    }
#else
    {
        struct stat st;
        if(fstat(host_fileno((FILE *)f),&st)) return host_error(errno);
        n=st.st_size;
    }
#endif
    if(n<0) return CPM_RANGE;
    out->lo=(cpm_u32)(n%4294967296LL); out->hi=(cpm_u32)(n/4294967296LL);
    return CPM_OK;
}
static int h_file_flags(void *opaque,void *file,unsigned *flags,int set)
{
#ifdef _WIN32
    (void)opaque;(void)file;(void)flags;(void)set;return CPM_UNSUPPORTED;
#else
    int fd=host_fileno(file),native;(void)opaque;
    native=fcntl(fd,F_GETFL);if(native<0) return host_error(errno);
    if(set) {
        if(*flags&~(unsigned)CPM_APPEND) return CPM_INVALID;
        native=(*flags&CPM_APPEND)?native|O_APPEND:native&~O_APPEND;
        return fcntl(fd,F_SETFL,native)<0?host_error(errno):CPM_OK;
    }
    *flags=(native&O_APPEND)?CPM_APPEND:0U;return CPM_OK;
#endif
}
static int h_append(void *opaque,void *file,const void *data,size_t size,size_t *done,cpm_offset *after)
{
#ifdef _WIN32
    (void)opaque;(void)file;(void)data;(void)size;(void)after;*done=0;return CPM_UNSUPPORTED;
#else
    int fd=host_fileno(file),r;ssize_t n;off_t position;struct stat st;
    (void)opaque;*done=0;
    if(size>(size_t)PTRDIFF_MAX) return CPM_RANGE;
    if(fstat(fd,&st)) return host_error(errno);
    if(!S_ISREG(st.st_mode)) return CPM_UNSUPPORTED;
    r=fcntl(fd,F_GETFL);if(r<0) return host_error(errno);
    if(!(r&O_APPEND)) return CPM_INVALID;
    if(host_fseeko(file,0,SEEK_CUR)) return host_error(errno);
    do { n=write(fd,data,size); } while(n<0 && errno==EINTR);
    if(n<0) return host_error(errno);
    *done=(size_t)n;
    position=lseek(fd,0,SEEK_CUR);
    if(position<0) return host_error(errno);
    after->hi=(cpm_u32)((uint64_t)position>>32);after->lo=(cpm_u32)position;
    return host_fseeko(file,position,SEEK_SET)?host_error(errno):CPM_OK;
#endif
}
static int h_close(void *o,void *f) { (void)o; return fclose((FILE *)f)==0 ? CPM_OK:CPM_IO; }
static int h_truncate(void *o,void *file,cpm_offset size)
{
    host_position n;
    (void)o;
    if(size.hi>INT32_MAX) return CPM_RANGE;
    n=(host_position)size.hi*4294967296LL+size.lo;
    if(fflush(file)) return CPM_IO;
#ifdef _WIN32
    return _chsize_s(host_fileno(file),(unsigned long long)n) ? CPM_IO:CPM_OK;
#else
    return ftruncate(host_fileno(file),n) ? host_error(errno):CPM_OK;
#endif
}
static int h_flush(void *o,void *file)
{
    (void)o;
    if(fflush((FILE *)file)) return CPM_IO;
    if(!file) return CPM_OK;
#ifdef _WIN32
    return _commit(host_fileno(file)) ? host_error(errno):CPM_OK;
#else
    return fsync(host_fileno(file)) ? host_error(errno):CPM_OK;
#endif
}
static int h_disk(void *o,const char *path,cpm_disk_info *out)
{
    uint64_t total,available;
    (void)o;
#ifdef _WIN32
    ULARGE_INTEGER free_bytes,total_bytes;
    if(!GetDiskFreeSpaceExA(path,&free_bytes,&total_bytes,NULL)) return CPM_IO;
    total=total_bytes.QuadPart; available=free_bytes.QuadPart; out->block_size=4096;
#else
    struct statvfs st;
    if(statvfs(path,&st)) return host_error(errno);
    total=(uint64_t)st.f_blocks*st.f_frsize; available=(uint64_t)st.f_bavail*st.f_frsize;
    if(st.f_frsize>UINT32_MAX) return CPM_RANGE;
    out->block_size=(cpm_u32)st.f_frsize;
#endif
    out->total_bytes.lo=(cpm_u32)total; out->total_bytes.hi=(cpm_u32)(total>>32);
    out->free_bytes.lo=(cpm_u32)available; out->free_bytes.hi=(cpm_u32)(available>>32);
    return CPM_OK;
}
static int h_metadata(void *o,const char *path,const char *key,void *data,size_t *size,int set)
{
    (void)o;
    { const char *disabled=getenv("CPM3X_NO_XATTR");if(disabled && !strcmp(disabled,"1")) return CPM_UNSUPPORTED; }
#if defined(__linux__)
    if(set) {
        int error;
        if(!setxattr(path,key,data,*size,0)) return CPM_OK;
        error=errno;
        /* A CP/M SET operation may update metadata on an owner-read-only
         * file. Restore its exact mode even if the xattr update fails. */
        if(error==EACCES) {
            struct stat st;
            if(!stat(path,&st) && !(st.st_mode&S_IWUSR) && !chmod(path,st.st_mode|S_IWUSR)) {
                int result=setxattr(path,key,data,*size,0),saved=errno;
                if(chmod(path,st.st_mode)) return CPM_IO;
                return result ? host_error(saved):CPM_OK;
            }
        }
        return host_error(error);
    }
    else {
        ssize_t n=getxattr(path,key,data,*size);
        if(n<0) return host_error(errno);
        *size=(size_t)n; return CPM_OK;
    }
#else
    (void)path;(void)key;(void)data;(void)size;(void)set;
    return CPM_UNSUPPORTED;
#endif
}
static int h_attributes(void *o,const char *path,unsigned *flags,int set)
{
    cpm_file_info info={0};
    cpm_u8 data;
    size_t n=1;
    int s;
    if(set) {
#ifdef _WIN32
        struct _stati64 st;
        if(_stati64(path,&st)) return host_error(errno);
        s=_chmod(path,(*flags&CPM_INFO_READONLY) ? _S_IREAD:_S_IREAD|_S_IWRITE);
#else
        struct stat st;
        mode_t mode;
        if(stat(path,&st)) return host_error(errno);
        mode=(*flags&CPM_INFO_READONLY) ? st.st_mode&~(mode_t)0222:st.st_mode|(mode_t)0200;
        s=chmod(path,mode);
#endif
        if(s) return host_error(errno);
        data=(cpm_u8)(*flags&(CPM_INFO_SYSTEM|CPM_INFO_ARCHIVE));
        return h_metadata(o,path,"user.cpm3x.flags",&data,&n,1);
    }
    s=h_info(o,path,&info); if(s) return s;
    *flags=info.flags&CPM_INFO_READONLY;
    s=h_metadata(o,path,"user.cpm3x.flags",&data,&n,0);
    if(s==CPM_NOT_FOUND) return CPM_OK;
    if(!s) { if(n!=1) return CPM_CORRUPT; *flags|=data&(CPM_INFO_SYSTEM|CPM_INFO_ARCHIVE); }
    return s;
}
static int h_time_split(int64_t value,cpm_time *out)
{
    int64_t days=value/86400,seconds=value%86400;
    cpm_date check;
    if(seconds<0) { seconds+=86400; --days; }
    if(days<INT32_MIN || days>INT32_MAX) return CPM_RANGE;
    out->days=(int32_t)days; out->seconds=(cpm_u32)seconds;
    return cpm_time_to_date(out,&check) ? CPM_RANGE:CPM_OK;
}
static cpm_offset h_wide(uint64_t value)
{
    cpm_offset result={(cpm_u32)(value>>32),(cpm_u32)value}; return result;
}
#ifndef _WIN32
static int h_status_fill(const struct stat *st,cpm_file_status *out)
{
    int r;
    if(st->st_size<0 || st->st_blocks<0 || (uint64_t)st->st_nlink>UINT32_MAX ||
       st->st_blksize<0 || (uint64_t)st->st_blksize>UINT32_MAX) return CPM_RANGE;
    *out=(cpm_file_status){0};
    out->size=h_wide((uint64_t)st->st_size);out->inode=h_wide((uint64_t)st->st_ino);
    out->device=h_wide((uint64_t)st->st_dev);out->blocks=h_wide((uint64_t)st->st_blocks);
    out->mode=(cpm_u32)st->st_mode;out->links=(cpm_u32)st->st_nlink;
    out->uid=(cpm_u32)st->st_uid;out->gid=(cpm_u32)st->st_gid;
    out->block_size=(cpm_u32)st->st_blksize;
    r=h_time_split((int64_t)st->st_atime,&out->accessed);
    if(!r) r=h_time_split((int64_t)st->st_mtime,&out->modified);
    if(!r) r=h_time_split((int64_t)st->st_ctime,&out->changed);
    return r;
}
#endif
static int h_file_status(void *opaque,void *file,cpm_file_status *out)
{
#ifdef _WIN32
    (void)opaque;(void)file;(void)out;return CPM_UNSUPPORTED;
#else
    struct stat st;(void)opaque;
    if(fflush(file) || fstat(host_fileno(file),&st)) return host_error(errno);
    return h_status_fill(&st,out);
#endif
}
static int h_path_status(void *opaque,const char *path,cpm_file_status *out)
{
#ifdef _WIN32
    (void)opaque;(void)path;(void)out;return CPM_UNSUPPORTED;
#else
    struct stat st;(void)opaque;
    if(lstat(path,&st)) return host_error(errno);
    return h_status_fill(&st,out);
#endif
}
static int h_timestamps(void *o,const char *path,cpm_time times[3],int set)
{
#ifdef _WIN32
    (void)o;(void)path;(void)times;(void)set; return CPM_UNSUPPORTED;
#else
    struct stat st;
    struct timespec native[2];
    cpm_u8 birth[8]; size_t n=8;
    cpm_date check;
    unsigned i; int s;
    if(set) {
        for(i=0;i<3;++i) if(cpm_time_to_date(&times[i],&check)) return CPM_RANGE;
        native[0].tv_sec=(time_t)((int64_t)times[1].days*86400+times[1].seconds); native[0].tv_nsec=0;
        native[1].tv_sec=(time_t)((int64_t)times[2].days*86400+times[2].seconds); native[1].tv_nsec=0;
        if(utimensat(AT_FDCWD,path,native,0)) return host_error(errno);
        cpm_time_encode(&times[0],birth);
        return h_metadata(o,path,"user.cpm3x.birth",birth,&n,1);
    }
    if(stat(path,&st)) return host_error(errno);
    s=h_time_split((int64_t)st.st_ctime,&times[0]);
    if(!s) s=h_time_split((int64_t)st.st_atime,&times[1]);
    if(!s) s=h_time_split((int64_t)st.st_mtime,&times[2]);
    if(s) return s;
    s=h_metadata(o,path,"user.cpm3x.birth",birth,&n,0);
    if(s==CPM_NOT_FOUND) return CPM_OK;
    if(s==CPM_UNSUPPORTED) return CPM_UNSUPPORTED;
    if(s) return s;
    return n!=8 || cpm_time_decode(birth,&times[0]) ? CPM_CORRUPT:CPM_OK;
#endif
}
static int h_remove(void *o,const char *p)
{ (void)o; return remove(p)==0 ? CPM_OK:host_error(errno); }
static int h_unlink(void *opaque, const char *path)
{
    (void)opaque;
#ifdef _WIN32
    return _unlink(path)==0?CPM_OK:host_error(errno);
#else
    return unlink(path)==0?CPM_OK:host_error(errno);
#endif
}
static int h_rmdir(void *opaque,const char *path)
{
    (void)opaque;
#ifdef _WIN32
    return _rmdir(path)==0?CPM_OK:host_error(errno);
#else
    return rmdir(path)==0?CPM_OK:host_error(errno);
#endif
}
static int h_rename(void *o,const char *a,const char *b)
{ (void)o; return rename(a,b)==0 ? CPM_OK:host_error(errno); }
static int h_info(void *o,const char *path,cpm_file_info *out)
{
    host_position n;
    (void)o;
#ifdef _WIN32
    struct _stati64 st;
    if(_stati64(path,&st)) return host_error(errno);
    out->flags=(st.st_mode&_S_IFDIR) ? CPM_INFO_DIRECTORY:0;
    if(!(st.st_mode&_S_IWRITE)) out->flags|=CPM_INFO_READONLY;
#else
    struct stat st;
    if(stat(path,&st)) return host_error(errno);
    out->flags=S_ISDIR(st.st_mode) ? CPM_INFO_DIRECTORY:0;
    if(!(st.st_mode&(S_IWUSR|S_IWGRP|S_IWOTH))) out->flags|=CPM_INFO_READONLY;
#endif
    n=st.st_size; if(n<0) return CPM_RANGE;
    out->size.lo=(cpm_u32)(n%4294967296LL); out->size.hi=(cpm_u32)(n/4294967296LL);
    return CPM_OK;
}
static int h_mkdir(void *o,const char *path)
{
    cpm_file_info info={0};
    int s;
    (void)o;
#ifdef _WIN32
    s=_mkdir(path);
#else
    s=mkdir(path,0777);
#endif
    if(!s) return CPM_OK;
    if(errno!=EEXIST) return host_error(errno);
    s=h_info(NULL,path,&info);
    return s ? s:(info.flags&CPM_INFO_DIRECTORY) ? CPM_OK:CPM_EXISTS;
}

#ifdef _WIN32
typedef struct { HANDLE h; WIN32_FIND_DATAA data; int first; } host_directory;
static int h_dir_open(void *o,const char *path,void **out)
{
    host_directory *d;
    size_t n=strlen(path);
    char *pattern;
    (void)o; *out=NULL;
    if(n>SIZE_MAX-3) return CPM_RANGE;
    d=malloc(sizeof(*d)); pattern=malloc(n+3);
    if(!d || !pattern) { free(d); free(pattern); return CPM_NOMEM; }
    memcpy(pattern,path,n); memcpy(pattern+n,"/*",3);
    d->h=FindFirstFileA(pattern,&d->data); free(pattern);
    if(d->h==INVALID_HANDLE_VALUE) { free(d); return CPM_NOT_FOUND; }
    d->first=1; *out=d; return CPM_OK;
}
static int h_dir_next(void *o,void *directory,const char **name)
{
    host_directory *d=directory;
    (void)o;
    for(;;) {
        if(d->first) d->first=0;
        else if(!FindNextFileA(d->h,&d->data))
            return GetLastError()==ERROR_NO_MORE_FILES ? CPM_END:CPM_IO;
        if(strcmp(d->data.cFileName,".") && strcmp(d->data.cFileName,"..")) {
            *name=d->data.cFileName; return CPM_OK;
        }
    }
}
static int h_dir_close(void *o,void *directory)
{
    host_directory *d=directory;
    int s;
    (void)o; s=FindClose(d->h) ? CPM_OK:CPM_IO; free(d); return s;
}
#else
typedef struct { DIR *stream; int fd; } host_directory;
static int h_dir_open(void *opaque, const char *path, void **out) {
    host_directory *d = malloc(sizeof(*d));
    (void)opaque; *out = NULL;
    if (!d) return CPM_NOMEM;
    d->stream = opendir(path);
    if (!d->stream) { int r = host_error(errno); free(d); return r; }
    d->fd = dirfd(d->stream); *out = d; return CPM_OK;
}
static int h_dir_next(void *opaque, void *directory, const char **name) {
    host_directory *d = directory;
    struct dirent *entry;
    (void)opaque;
    if (!d->stream) return CPM_ACCESS;
    for (;;) {
        errno = 0; entry = readdir(d->stream);
        if (!entry) return errno ? host_error(errno) : CPM_END;
        if (strcmp(entry->d_name, ".") && strcmp(entry->d_name, "..")) { *name = entry->d_name; return CPM_OK; }
    }
}
static int h_dir_close(void *opaque, void *directory) {
    host_directory *d = directory;
    int result, saved_error;
    (void)opaque;
    result = d->stream ? closedir(d->stream) : close(d->fd); saved_error = errno;
    free(d); return result ? host_error(saved_error) : CPM_OK;
}
#endif
static int h_dir_pin(void *opaque, const char *path, void **out) {
    (void)opaque; *out = NULL;
#if !defined(_WIN32) && (defined(O_PATH) || defined(O_SEARCH))
    host_directory *d = malloc(sizeof(*d));
    int flags;
    if (!d) return CPM_NOMEM;
#ifdef O_PATH
    flags = O_PATH;
#else
    flags = O_SEARCH;
#endif
#ifdef O_DIRECTORY
    flags |= O_DIRECTORY;
#endif
#ifdef O_CLOEXEC
    flags |= O_CLOEXEC;
#endif
    d->fd = open(path, flags); d->stream = NULL;
    if (d->fd < 0) { int r = host_error(errno); free(d); return r; }
    *out = d; return CPM_OK;
#else
    (void)path; return CPM_UNSUPPORTED;
#endif
}
static int h_clock(void *o,cpm_time *out)
{
    cpm_date d;
    (void)o;
#ifdef _WIN32
    {
        SYSTEMTIME t; GetSystemTime(&t);
        d.year=t.wYear; d.month=t.wMonth; d.day=t.wDay;
        d.hour=t.wHour; d.minute=t.wMinute; d.second=t.wSecond;
    }
#else
    {
        struct timespec now;
        struct tm t;
        if(clock_gettime(CLOCK_REALTIME,&now) || !gmtime_r(&now.tv_sec,&t)) return CPM_IO;
        d.year=t.tm_year+1900; d.month=(unsigned)t.tm_mon+1; d.day=(unsigned)t.tm_mday;
        d.hour=(unsigned)t.tm_hour; d.minute=(unsigned)t.tm_min; d.second=(unsigned)t.tm_sec;
    }
#endif
    return cpm_time_from_date(&d,out)==0 ? CPM_OK:CPM_RANGE;
}
static int h_sleep(void *o,cpm_u32 milliseconds)
{
    (void)o;
#ifdef _WIN32
    Sleep(milliseconds);return CPM_OK;
#else
    struct timespec wanted,left;
    wanted.tv_sec=(time_t)(milliseconds/1000);wanted.tv_nsec=(long)(milliseconds%1000)*1000000L;
    while(nanosleep(&wanted,&left)) { if(errno!=EINTR) return host_error(errno);wanted=left; }
    return CPM_OK;
#endif
}
int cpm_host_export(const cpm_context *,char **);
static int h_execute(void *o,const cpm_context *c,const char *path,int argc,const char *const *argv,int *code)
{
    char **args,**environment,**inherited,*state;
    size_t n,count=0,index=0,j;
    int i,s;
    cpm_session *session=c->session;
    FILE *input_stream=session && c->platform.read==h_read ? session->input_file:NULL;
    FILE *output_stream=session && c->platform.write==h_write ? session->output_file:NULL;
    (void)o;
    if(argc<1 || (size_t)argc>SIZE_MAX/sizeof(*args)-1) return CPM_RANGE;
    n=((size_t)argc+1)*sizeof(*args);
    args=malloc(n); if(!args) return CPM_NOMEM;
    for(i=0;i<argc;++i) args[i]=(char *)argv[i];
    args[argc]=NULL;
    if(fflush(stdout)) { free(args); return CPM_IO; }
    if((input_stream && fflush(input_stream)) || (output_stream && fflush(output_stream))) { free(args);return CPM_IO; }
    s=cpm_host_export(c,&state);
    if(s) { free(args); return s; }
#ifdef _WIN32
    inherited=_environ;
#else
    inherited=environ;
#endif
    while(inherited && inherited[count]) ++count;
    if(count>SIZE_MAX/sizeof(*environment)-2) { free(args); free(state); return CPM_RANGE; }
    environment=malloc((count+2)*sizeof(*environment));
    if(!environment) { free(args); free(state); return CPM_NOMEM; }
    for(j=0;j<count;++j) if(strncmp(inherited[j],"CPM3X_STATE=",12)) environment[index++]=inherited[j];
    environment[index++]=state; environment[index]=NULL;
#ifdef _WIN32
    {
        int saved_in=-1,saved_out=-1;
        if(input_stream) { saved_in=_dup(0);if(saved_in>=0 && _dup2(host_fileno(input_stream),0)) { _close(saved_in);saved_in=-1; } }
        if(output_stream) { saved_out=_dup(1);if(saved_out>=0 && _dup2(host_fileno(output_stream),1)) { _close(saved_out);saved_out=-1; } }
        if((input_stream && saved_in<0) || (output_stream && saved_out<0)) {
            if(saved_in>=0) { _dup2(saved_in,0);_close(saved_in); }
            if(saved_out>=0) { _dup2(saved_out,1);_close(saved_out); }
            free(args);free(state);free(environment);return CPM_IO;
        }
        intptr_t result=_spawnve(_P_WAIT,path,(const char *const *)args,(const char *const *)environment);
        s=result==-1 ? host_error(errno):CPM_OK;
        if(!s) *code=(int)result;
        if(saved_in>=0) { _dup2(saved_in,0);_close(saved_in); }
        if(saved_out>=0) { _dup2(saved_out,1);_close(saved_out); }
    }
#else
    {
        pid_t pid,waited;
        int status;
        posix_spawn_file_actions_t actions;
        s=posix_spawn_file_actions_init(&actions);
        if(s) { free(args);free(state);free(environment);return host_error(s); }
        if(input_stream) s=posix_spawn_file_actions_adddup2(&actions,host_fileno(input_stream),STDIN_FILENO);
        if(!s && output_stream) s=posix_spawn_file_actions_adddup2(&actions,host_fileno(output_stream),STDOUT_FILENO);
        if(!s) s=posix_spawn(&pid,path,&actions,NULL,args,environment);
        posix_spawn_file_actions_destroy(&actions);
        if(s) s=host_error(s);
        else {
            do { waited=waitpid(pid,&status,0); } while(waited<0 && errno==EINTR);
            if(waited<0) s=host_error(errno);
            else *code=WIFEXITED(status) ? WEXITSTATUS(status):128+WTERMSIG(status);
        }
    }
#endif
    if(input_stream) {
#ifdef _WIN32
        host_position stream_position=_lseeki64(host_fileno(input_stream),0,SEEK_CUR);
#else
        host_position stream_position=lseek(host_fileno(input_stream),0,SEEK_CUR);
#endif
        if(stream_position<0 || host_fseeko(input_stream,stream_position,SEEK_SET)) { if(!s) s=CPM_IO; }
    }
    if(output_stream) {
#ifdef _WIN32
        host_position stream_position=_lseeki64(host_fileno(output_stream),0,SEEK_CUR);
#else
        host_position stream_position=lseek(host_fileno(output_stream),0,SEEK_CUR);
#endif
        if(stream_position<0 || host_fseeko(output_stream,stream_position,SEEK_SET)) { if(!s) s=CPM_IO; }
    }
    free(args); free(state); free(environment); return s;
}
static int h_ownership(void *opaque, const char *path, cpm_u32 uid, cpm_u32 gid) {
    (void)opaque;
#ifdef _WIN32
    (void)path; (void)uid; (void)gid; return CPM_UNSUPPORTED;
#else
    return lchown(path, uid == UINT32_MAX ? (uid_t)-1 : (uid_t)uid,
                       gid == UINT32_MAX ? (gid_t)-1 : (gid_t)gid) ? host_error(errno) : CPM_OK;
#endif
}
static int h_permissions(void *o,const char *path,cpm_u32 *bits,int set)
{
    (void)o;
#ifdef _WIN32
    (void)path;(void)bits;(void)set;return CPM_UNSUPPORTED;
#else
    struct stat st;
    if(stat(path,&st)) return host_error(errno);
    if(set) return chmod(path,(mode_t)(*bits&07777)) ? host_error(errno):CPM_OK;
    *bits=(cpm_u32)(st.st_mode&07777);return CPM_OK;
#endif
}
static int h_link_info(void *o,const char *path,cpm_file_info *info)
{
#ifdef _WIN32
    (void)o;(void)path;(void)info;return CPM_UNSUPPORTED;
#else
    struct stat st;(void)o;
    if(lstat(path,&st)) return host_error(errno);
    if(st.st_size<0) return CPM_RANGE;
    info->flags=S_ISDIR(st.st_mode)?CPM_INFO_DIRECTORY:S_ISLNK(st.st_mode)?CPM_INFO_SYMLINK:0;
    if(!(st.st_mode&0222)) info->flags|=CPM_INFO_READONLY;
    info->size.hi=(cpm_u32)((uint64_t)st.st_size>>32);info->size.lo=(cpm_u32)st.st_size;
    return CPM_OK;
#endif
}
static int h_readlink(void *o,const char *path,void *data,size_t *size)
{
#ifdef _WIN32
    (void)o;(void)path;(void)data;(void)size;return CPM_UNSUPPORTED;
#else
    size_t cap=128;char *buffer;ssize_t n;int result=CPM_OK;(void)o;
    if(!size) return CPM_INVALID;
    for(;;) {
        if(cap>(size_t)PTRDIFF_MAX) return CPM_RANGE;
        buffer=malloc(cap);if(!buffer) return CPM_NOMEM;
        n=readlink(path,buffer,cap);
        if(n<0) { result=host_error(errno);free(buffer);return result; }
        if((size_t)n<cap) break;
        free(buffer);if(cap>SIZE_MAX/2) return CPM_RANGE;cap*=2;
    }
    if(data && *size<(size_t)n) result=CPM_RANGE;
    else if(data) memcpy(data,buffer,(size_t)n);
    *size=(size_t)n;free(buffer);return result;
#endif
}
static int h_symlink(void *o,const char *target,const char *path)
{
    (void)o;
#ifdef _WIN32
    (void)target;(void)path;return CPM_UNSUPPORTED;
#else
    return symlink(target,path)?host_error(errno):CPM_OK;
#endif
}
static int h_link(void *o,const char *source,const char *destination)
{
    (void)o;
#ifdef _WIN32
    (void)source;(void)destination;return CPM_UNSUPPORTED;
#else
    return link(source,destination)?host_error(errno):CPM_OK;
#endif
}
static int h_dir_rewind(void *opaque,void *directory)
{
#ifdef _WIN32
    (void)opaque;(void)directory;return CPM_UNSUPPORTED;
#else
    host_directory *d=directory;
    (void)opaque; if(!d->stream) return CPM_ACCESS;
    rewinddir(d->stream);return CPM_OK;
#endif
}
static int h_dir_status(void *opaque,void *directory,cpm_file_status *out)
{
#ifdef _WIN32
    (void)opaque;(void)directory;(void)out;return CPM_UNSUPPORTED;
#else
    struct stat st;(void)opaque;
    if(fstat(((host_directory *)directory)->fd,&st)) return host_error(errno);
    return h_status_fill(&st,out);
#endif
}
void cpm_host_platform(cpm_platform *p)
{
    memset(p,0,sizeof(*p));
    p->allocate=h_alloc; p->resize=h_resize; p->release=h_free;
    p->console_read=h_input; p->console_write=h_output;
    p->open=h_open; p->read=h_read; p->write=h_write; p->append=h_append; p->file_flags=h_file_flags; p->seek=h_seek;
    p->path_status=h_path_status; p->file_status=h_file_status; p->size=h_size; p->close=h_close; p->remove=h_remove; p->remove_directory=h_rmdir; p->remove_file=h_unlink; p->rename=h_rename; p->rename_replace=h_rename;
    p->info=h_info; p->link_info=h_link_info; p->readlink=h_readlink; p->symlink=h_symlink; p->link=h_link;
    p->make_directory=h_mkdir;
    p->directory_open=h_dir_open; p->directory_pin=h_dir_pin; p->directory_next=h_dir_next; p->directory_close=h_dir_close; p->directory_rewind=h_dir_rewind; p->directory_status=h_dir_status;
    p->clock_get=h_clock; p->execute=h_execute;
    p->truncate=h_truncate; p->flush=h_flush; p->disk_info=h_disk;
    p->metadata=h_metadata; p->permissions=h_permissions; p->ownership=h_ownership; p->attributes=h_attributes; p->timestamps=h_timestamps;
    p->console_ready=h_ready; p->console_raw_read=h_raw;
    p->device_read=h_device_read; p->device_write=h_device_write; p->device_ready=h_device_ready;
    p->sleep_ms=h_sleep;
}
