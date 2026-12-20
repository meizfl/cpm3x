/* SPDX-License-Identifier: GPL-3.0-only */
#include "cpm3x_ext4.h"
#include "cpm3x_vfs.h"
#include "cpm3x_host.h"
#include "check.h"
#include <string.h>
#include <stdlib.h>
#include "fd_cases.h"
#include "append_cases.h"
#include "posix_cases.h"

typedef struct { cpm_platform host; void *file; cpm_offset bytes; } image_device;
static int image_seek(image_device *d,cpm_offset sector)
{
    if(sector.hi>0x7fffffUL) return CPM_RANGE;
    sector.hi=(sector.hi<<9)|(sector.lo>>23); sector.lo<<=9;
    return d->host.seek(cpm_filesystem(&d->host),d->file,sector);
}
static int image_read(void *o,cpm_offset sector,cpm_u32 count,void *data)
{
    image_device *d=o; size_t n,done; unsigned char *p=data; int s;
    s=image_seek(d,sector); if(s) return s;
#if SIZE_MAX / 512 < UINT32_MAX
    if(count>SIZE_MAX/512) return CPM_RANGE;
#endif
    n=(size_t)count*512;
    while(n) {
        done=0; s=d->host.read(cpm_filesystem(&d->host),d->file,p,n,&done);
        if(s || !done) return s ? s:CPM_IO;
        p+=done; n-=done;
    }
    return CPM_OK;
}
static int image_write(void *o,cpm_offset sector,cpm_u32 count,const void *data)
{
    image_device *d=o; size_t n,done; const unsigned char *p=data; int s;
    s=image_seek(d,sector); if(s) return s;
#if SIZE_MAX / 512 < UINT32_MAX
    if(count>SIZE_MAX/512) return CPM_RANGE;
#endif
    n=(size_t)count*512;
    while(n) {
        done=0; s=d->host.write(cpm_filesystem(&d->host),d->file,p,n,&done);
        if(s || !done) return s ? s:CPM_IO;
        p+=done; n-=done;
    }
    return CPM_OK;
}
static int image_sync(void *o)
{
    image_device *d=o; cpm_offset size;
    return d->host.size(cpm_filesystem(&d->host),d->file,&size);
}
int main(int argc,char **argv)
{
    image_device image;
    cpm_block_device device={0};
    cpm_platform platform;
    cpm_context c;
    cpm_ext4 *fs;
    void *file;
    void *o;
    cpm_offset position={1,123};
    cpm_file_info info;
    cpm_time times[3],loaded[3];
    cpm_date date={2100,3,1,1,2,3};
    cpm_u8 data[32]; size_t n,i;
    unsigned flags;
    int s,read_only;
    CHECK(argc==3); read_only=!strcmp(argv[2],"read");
    cpm_host_platform(&image.host);
    CHECK(image.host.open(NULL,argv[1],read_only?CPM_READ:CPM_READ|CPM_WRITE,&image.file)==CPM_OK);
    CHECK(image.host.size(NULL,image.file,&image.bytes)==CPM_OK);
    device.opaque=&image; device.sector_size=512;
    device.sector_count.lo=(image.bytes.lo>>9)|(image.bytes.hi<<23);
    device.sector_count.hi=image.bytes.hi>>9;
    device.read=image_read; device.write=image_write; device.sync=image_sync;
    if(!strcmp(argv[2],"format")) {
        cpm_u8 uuid[16]={1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16};
        CHECK(cpm_ext4_format(&device,4096,uuid,"CPM3X")==CPM_OK);
    }
    cpm_host_platform(&platform);
    s=cpm_ext4_mount(&platform,&device,read_only,&fs);
    if(s) fprintf(stderr,"mount: %s (%d)\n",cpm_error_string(s),s);
    CHECK(s==CPM_OK); o=cpm_filesystem(&platform);
    CHECK(cpm_init(&c,&platform)==CPM_OK); CHECK(cpm_mount(&c,"A","/")==CPM_OK);
    CHECK(cpm_vfs_enable(&c)==CPM_OK); o=cpm_filesystem(&c.platform);
    if(!read_only) {
        fd_cases(&c);
        append_cases(&c);
        posix_cases(&c);
        {
            int old, replacement;
            cpm_offset zero = {0, 0}, at;
            cpm_fd_info st;
            char contents[5] = {0};
            CHECK(cpm_posix_initialize(&c) == CPM_OK);
            CHECK(cpm_fd_open(&c, "A:/live-old", CPM_FD_READ | CPM_FD_WRITE |
                              CPM_FD_CREATE, 0600, &old) == CPM_OK);
            CHECK(cpm_fd_write(&c, old, "old", 3, &n) == CPM_OK && n == 3);
            CHECK(cpm_remove(&c, "A:/live-old") == CPM_BUSY);
            CHECK(cpm_rename(&c, "A:/live-old", "A:/live-moved") == CPM_OK);
            CHECK(cpm_fd_open(&c, "A:/live-old", CPM_FD_READ | CPM_FD_WRITE |
                              CPM_FD_CREATE, 0600, &replacement) == CPM_OK);
            CHECK(cpm_fd_write(&c, replacement, "new", 3, &n) == CPM_OK && n == 3);
            CHECK(cpm_fd_close(&c, replacement) == CPM_OK);
            CHECK(cpm_time_from_date(&date, &times[0]) == CPM_OK);
            times[1] = times[2] = times[0];
            CHECK(c.platform.timestamps(o, "A:/live-old", times, 1) == CPM_OK);
            CHECK(cpm_fd_write(&c, old, "!", 1, &n) == CPM_OK && n == 1);
            CHECK(cpm_fd_close(&c, old) == CPM_OK);
            CHECK(c.platform.timestamps(o, "A:/live-old", loaded, 0) == CPM_OK);
            CHECK(loaded[1].days == times[1].days && loaded[1].seconds == times[1].seconds);
            CHECK(cpm_fd_open(&c, "A:/live-moved", CPM_FD_READ | CPM_FD_WRITE,
                              0, &old) == CPM_OK);
            CHECK(cpm_fd_read(&c, old, contents, 4, &n) == CPM_OK && n == 4);
            CHECK(!memcmp(contents, "old!", 4));
            CHECK(cpm_posix_link(&c, "/volumes/A/live-moved", "/volumes/A/live-link") == CPM_OK);
            CHECK(cpm_remove(&c, "A:/live-moved") == CPM_OK);
            CHECK(cpm_fd_stat(&c, old, &st) == CPM_OK && st.status.links == 1);
            CHECK(cpm_fd_seek(&c, old, zero, 0, CPM_FD_SEEK_SET, &at) == CPM_OK);
            CHECK(cpm_fd_read(&c, old, contents, 4, &n) == CPM_OK && n == 4);
            CHECK(!memcmp(contents, "old!", 4));
            CHECK(cpm_fd_close(&c, old) == CPM_OK);
            CHECK(cpm_remove(&c, "A:/live-link") == CPM_OK);
            CHECK(cpm_remove(&c, "A:/live-old") == CPM_OK);
        }

        {
            cpm_context other;void *directory;
            CHECK(cpm_init(&other,&c.platform)==CPM_OK);
            CHECK(cpm_mount(&other,"B","/")==CPM_OK);
            CHECK(cpm_vfs_enable(&other)==CPM_OK);
            CHECK(c.platform.make_directory(o,"A:/pinned-other")==CPM_OK);
            CHECK(c.platform.directory_open(o,"A:/pinned-other",&directory)==CPM_OK);
            CHECK(cpm_remove(&other,"B:/pinned-other")==CPM_BUSY);
            CHECK(c.platform.directory_close(o,directory)==CPM_OK);
            CHECK(cpm_remove(&other,"B:/pinned-other")==CPM_OK);
            cpm_destroy(&other);
        }
        {
            cpm_disk_info disk;cpm_file_info missing;char *target;
            CHECK(c.platform.disk_info(o,"A:/",&disk)==CPM_OK);
            target=malloc((size_t)disk.block_size+1);CHECK(target);
            memset(target,'x',disk.block_size);target[disk.block_size]=0;
            CHECK(cpm_vfs_symlink(&c,target,"A:/too-long-link")==CPM_NAME_TOO_LONG);
            CHECK(c.platform.link_info(o,"A:/too-long-link",&missing)==CPM_NOT_FOUND);
            free(target);
        }
        CHECK(c.platform.make_directory(o,"/docs")==CPM_OK);
        s=cpm_open(&c,"docs/message.txt",CPM_READ|CPM_WRITE|CPM_CREATE,&file);
        if(s) fprintf(stderr,"open new message: %d %s\n",s,cpm_error_string(s));
        CHECK(s==CPM_OK);
        CHECK(cpm_ext4_unmount(fs)==CPM_BUSY);
        CHECK(cpm_write_all(&c,file,"ext4 native C\n",14)==CPM_OK);
        CHECK(c.platform.close(o,file)==CPM_OK);
        s=cpm_copy(&c,"docs/message.txt","docs/copy.txt");
        if(s) fprintf(stderr,"copy: %d %s\n",s,cpm_error_string(s));
        CHECK(s==CPM_OK);
        CHECK(cpm_copy(&c,"docs/message.txt","docs/copy.txt")==CPM_EXISTS);
        CHECK(cpm_vfs_symlink(&c,"message.txt","docs/message-link")==CPM_OK);
        CHECK(cpm_vfs_link(&c,"docs/message.txt","docs/message-hard")==CPM_OK);
        CHECK(cpm_open(&c,"docs/message-link",CPM_READ,&file)==CPM_OK);
        CHECK(c.platform.read(o,file,data,sizeof(data),&n)==CPM_OK && n==14);
        CHECK(!memcmp(data,"ext4 native C\n",14));
        CHECK(c.platform.close(o,file)==CPM_OK);
        {
            char *target=NULL;
            CHECK(cpm_vfs_readlink(&c,"docs/message-link",&target)==CPM_OK);
            CHECK(!strcmp(target,"message.txt")); cpm_free(&c,target);
        }
        CHECK(cpm_remove(&c,"docs/message-hard")==CPM_OK);

        CHECK(cpm_open(&c,"sparse.bin",CPM_READ|CPM_WRITE|CPM_CREATE,&file)==CPM_OK);
        CHECK(c.platform.seek(o,file,position)==CPM_OK);
        CHECK(cpm_write_all(&c,file,"Q",1)==CPM_OK);
        position.lo=120; CHECK(c.platform.seek(o,file,position)==CPM_OK);
        memset(data,0xcc,sizeof(data));
        CHECK(c.platform.read(o,file,data,4,&n)==CPM_OK && n==4);
        CHECK(!data[0] && !data[1] && !data[2] && data[3]=='Q');
        position.hi=0; position.lo=2;
        CHECK(c.platform.truncate(o,file,position)==CPM_OK);
        position.lo=20; CHECK(c.platform.truncate(o,file,position)==CPM_OK);
        position.lo=0; CHECK(c.platform.seek(o,file,position)==CPM_OK);
        CHECK(c.platform.read(o,file,data,20,&n)==CPM_OK && n==20);
        for(i=0;i<20;++i) CHECK(data[i]==0);
        CHECK(c.platform.close(o,file)==CPM_OK);
        CHECK(!cpm_time_from_date(&date,&times[0])); times[1]=times[2]=times[0];
        CHECK(c.platform.timestamps(o,"docs/message.txt",times,1)==CPM_OK);
        CHECK(c.platform.timestamps(o,"docs/message.txt",loaded,0)==CPM_OK);
        CHECK(loaded[2].days==times[2].days && loaded[2].seconds==times[2].seconds);
        flags=CPM_INFO_SYSTEM|CPM_INFO_ARCHIVE;
        CHECK(c.platform.attributes(o,"docs/message.txt",&flags,1)==CPM_OK);
    } else {
        cpm_file_status st;cpm_posix_directory *directory;const char *entry;
        CHECK(cpm_posix_initialize(&c)==CPM_OK);
        CHECK(cpm_posix_stat(&c,"/etc/posix-proof",1,&st)==CPM_OK && st.size.lo==10);
        CHECK(cpm_posix_directory_open(&c,"/etc",&directory)==CPM_OK);
        while(cpm_posix_directory_next(directory,&entry)==CPM_OK) CHECK(entry && *entry);
        CHECK(cpm_posix_directory_rewind(directory)==CPM_OK);
        CHECK(cpm_posix_directory_close(directory)==CPM_OK);
        cpm_posix_destroy(&c);
        CHECK(cpm_open(&c,"docs/message.txt",CPM_READ,&file)==CPM_OK);
        CHECK(c.platform.read(o,file,data,sizeof(data),&n)==CPM_OK && n==14);
        CHECK(!memcmp(data,"ext4 native C\n",14)); CHECK(c.platform.close(o,file)==CPM_OK);
        CHECK(cpm_open(&c,"must-not-exist",CPM_WRITE|CPM_CREATE,&file)==CPM_READ_ONLY);
        CHECK(c.platform.timestamps(o,"docs/message.txt",loaded,0)==CPM_OK);
        CHECK(!cpm_time_from_date(&date,&times[0]));
        CHECK(loaded[2].days==times[0].days && loaded[2].seconds==times[0].seconds);
        flags=0; CHECK(c.platform.attributes(o,"docs/message.txt",&flags,0)==CPM_OK);
        CHECK(flags==(CPM_INFO_SYSTEM|CPM_INFO_ARCHIVE));
    }
    {
        size_t cache=4;
        cpm_u8 bitmap[16];
        cpm_allocation_request allocation={{0,0},bitmap,sizeof(bitmap),0,0};
        CHECK(c.platform.cache_configure(o,&cache,1)==CPM_OK);
        cache=0;CHECK(c.platform.cache_configure(o,&cache,0)==CPM_OK && cache==4);
        CHECK(c.platform.allocation_map(o,&allocation)==CPM_OK);
        CHECK(allocation.written==sizeof(bitmap) && (bitmap[0]&1));
    }
    if(read_only) {
        cpm_platform extra[3];cpm_ext4 *volumes[3];
        for(i=0;i<3;++i) {
            cpm_host_platform(&extra[i]);
            CHECK(cpm_ext4_mount(&extra[i],&device,1,&volumes[i])==CPM_OK);
            CHECK(extra[i].info(cpm_filesystem(&extra[i]),"docs/message.txt",&info)==CPM_OK && info.size.lo==14);
        }
        /* Unmount out of order: pointers held by other volumes stay valid. */
        CHECK(cpm_ext4_unmount(volumes[1])==CPM_OK);
        CHECK(extra[2].info(cpm_filesystem(&extra[2]),"docs/message.txt",&info)==CPM_OK);
        CHECK(cpm_ext4_unmount(volumes[0])==CPM_OK);
        CHECK(cpm_ext4_unmount(volumes[2])==CPM_OK);
    }
    CHECK(c.platform.info(o,"docs/message.txt",&info)==CPM_OK && info.size.lo==14);
    cpm_destroy(&c); CHECK(cpm_ext4_unmount(fs)==CPM_OK);
    CHECK(image.host.close(NULL,image.file)==CPM_OK);
    return 0;
}
