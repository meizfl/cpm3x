/* SPDX-License-Identifier: GPL-3.0-only */
#define _XOPEN_SOURCE 700
#define _POSIX_C_SOURCE 200809L
#include "cpm3x_vfs.h"
#include "cpm3x_host.h"
#include "cpm3x_namespace.h"
#include "check.h"
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <ftw.h>
static void put(cpm_context *c,const char *path,const char *text) {
    void *file;CHECK(cpm_open(c,path,CPM_WRITE|CPM_CREATE,&file)==CPM_OK);
    CHECK(cpm_write_all(c,file,text,strlen(text))==CPM_OK);
    CHECK(c->platform.close(cpm_filesystem(&c->platform),file)==CPM_OK);
}
static void expect(cpm_context *c,const char *path,const char *text) {
    void *file;char data[80]={0};size_t n;
    int r=cpm_open(c,path,CPM_READ,&file);
    if(r) fprintf(stderr,"open %s: %s (%d)\n",path,cpm_error_string(r),r);
    CHECK(r==CPM_OK);
    CHECK(c->platform.read(cpm_filesystem(&c->platform),file,data,sizeof(data),&n)==CPM_OK);
    CHECK(n==strlen(text) && !memcmp(data,text,n));
    CHECK(c->platform.close(cpm_filesystem(&c->platform),file)==CPM_OK);
}
static int cleanup(const char *path,const struct stat *info,int flag,struct FTW *where) {
    (void)info;(void)flag;(void)where;return remove(path);
}
int main(void) {
    char temporary[]="/tmp/cpm3x-vfs-XXXXXX",other[1200],*root=mkdtemp(temporary),*path=NULL;
    cpm_context c;void *file;size_t n;cpm_u8 data[5];
    CHECK(root);CHECK(snprintf(other,sizeof(other),"%s/other",root)>0);CHECK(!mkdir(other,0700));
    CHECK(cpm_host_init(&c,root)==CPM_OK);CHECK(cpm_mount(&c,"B",other)==CPM_OK);
    CHECK(cpm_vfs_enable(&c)==CPM_OK);
    CHECK(cpm_mkdir(&c,"A:/one")==CPM_OK);CHECK(cpm_mkdir(&c,"A:/one/inside")==CPM_OK);
    put(&c,"A:/peer.dat","outside");put(&c,"A:/one/peer.dat","inside");put(&c,"B:/remote","volume B");
    CHECK(cpm_vfs_symlink(&c,"one/inside","A:/jump")==CPM_OK);
    expect(&c,"A:/jump/../peer.dat","inside");
    CHECK(cpm_rmdir(&c,"A:/jump")==CPM_INVALID);
    expect(&c,"A:/jump/../peer.dat","inside");
    CHECK(cpm_vfs_lookup(&c,"A:/one/peer.dat/../peer.dat",0,&path)==CPM_NOT_DIRECTORY);
    CHECK(cpm_chdir(&c,"A:/jump")==CPM_OK);
    CHECK(cpm_getcwd(&c,NULL,&path)==CPM_OK && !strcmp(path,"A:/one/inside"));cpm_free(&c,path);
    CHECK(cpm_vfs_readlink(&c,"A:/jump",&path)==CPM_OK && !strcmp(path,"one/inside"));cpm_free(&c,path);
    CHECK(cpm_vfs_symlink(&c,"missing","A:/dangling")==CPM_OK);
    CHECK(cpm_open(&c,"A:/dangling",CPM_READ,&file)==CPM_NOT_FOUND);
    put(&c,"A:/dangling","created through link");expect(&c,"A:/missing","created through link");
    CHECK(cpm_vfs_symlink(&c,"B:/remote","A:/other-volume")==CPM_OK);expect(&c,"A:/other-volume","volume B");
    CHECK(cpm_drive_protect(&c,"B",1)==CPM_OK);
    CHECK(cpm_open(&c,"A:/other-volume",CPM_WRITE,&file)==CPM_READ_ONLY);
    CHECK(cpm_drive_protect(&c,"B",0)==CPM_OK);
    CHECK(cpm_vfs_symlink(&c,"loop2","A:/loop")==CPM_OK);CHECK(cpm_vfs_symlink(&c,"loop","A:/loop2")==CPM_OK);
    CHECK(cpm_open(&c,"A:/loop",CPM_READ,&file)==CPM_LOOP);
    CHECK(cpm_remove(&c,"A:/loop")==CPM_OK);CHECK(cpm_remove(&c,"A:/loop2")==CPM_OK);
    CHECK(cpm_vfs_link(&c,"A:/one/peer.dat","A:/hard")==CPM_OK);
    CHECK(cpm_rename(&c,"A:/hard","B:/cross")==CPM_CROSS_DEVICE);
    CHECK(cpm_vfs_link(&c,"A:/hard","B:/cross")==CPM_CROSS_DEVICE);
    CHECK(cpm_open(&c,"A:/hard",CPM_READ|CPM_WRITE,&file)==CPM_OK);
    CHECK(cpm_remove(&c,"A:/hard")==CPM_OK);
    CHECK(cpm_write_all(&c,file,"IN",2)==CPM_OK);
    CHECK(cpm_vfs_disable(&c)==CPM_BUSY);
    CHECK(c.platform.close(cpm_filesystem(&c.platform),file)==CPM_OK);
    expect(&c,"A:/one/peer.dat","INside");
    put(&c,"A:/secret","protected");
    CHECK(cpm_file_password(&c,"A:/secret","key",3,128)==CPM_OK);
    CHECK(cpm_vfs_symlink(&c,"secret","A:/secret-link")==CPM_OK);
    CHECK(cpm_vfs_link(&c,"A:/secret","A:/secret-hard")==CPM_OK);
    CHECK(cpm_open(&c,"A:/secret-link",CPM_READ,&file)==CPM_ACCESS);
    CHECK(cpm_open(&c,"A:/secret-hard",CPM_READ,&file)==CPM_ACCESS);
    CHECK(cpm_password(&c,"key",3)==CPM_OK);expect(&c,"A:/secret-link","protected");
    CHECK(cpm_password(&c,NULL,0)==CPM_OK);
    CHECK(!setenv("CPM3X_NO_XATTR","1",1));
    put(&c,"A:/fallback","sidecars");
    CHECK(cpm_file_password(&c,"A:/fallback","fallback",8,128)==CPM_OK);
    CHECK(cpm_vfs_symlink(&c,"fallback","A:/fallback-link")==CPM_OK);
    CHECK(cpm_open(&c,"A:/fallback-link",CPM_READ,&file)==CPM_ACCESS);
    CHECK(cpm_vfs_link(&c,"A:/fallback","A:/fallback-hard")==CPM_UNSUPPORTED);
    CHECK(cpm_password(&c,"fallback",8)==CPM_OK);expect(&c,"A:/fallback-link","sidecars");
    CHECK(cpm_password(&c,NULL,0)==CPM_OK);CHECK(!unsetenv("CPM3X_NO_XATTR"));
    CHECK(cpm_mkdir(&c,"A:/point")==CPM_OK);CHECK(cpm_vfs_mount_at(&c,"A:/point","B")==CPM_OK);
    expect(&c,"A:/point/remote","volume B");
    CHECK(cpm_open(&c,"A:/point/remote",CPM_READ,&file)==CPM_OK);
    CHECK(cpm_vfs_unmount_at(&c,"A:/point")==CPM_BUSY);
    CHECK(cpm_mount(&c,"B",other)==CPM_BUSY);
    CHECK(cpm_remove(&c,"A:/point")==CPM_BUSY);
    CHECK(c.platform.close(cpm_filesystem(&c.platform),file)==CPM_OK);
    CHECK(cpm_chdir(&c,"A:/point")==CPM_OK);
    CHECK(cpm_vfs_unmount_at(&c,"A:/point")==CPM_BUSY);
    CHECK(cpm_chdir(&c,"A:/")==CPM_OK);
    CHECK(cpm_vfs_unmount_at(&c,"A:/point")==CPM_OK);
    CHECK(cpm_open(&c,"A:/point/remote",CPM_READ,&file)==CPM_NOT_FOUND);
    CHECK(cpm_chdir(&c,"A:/")==CPM_OK);
    CHECK(cpm_select_user(&c,"7")==CPM_OK);put(&c,"legacy.dat","area seven");
    expect(&c,"A:/.cpm3x-users/7/legacy.dat","area seven");
    CHECK(cpm_select_user(&c,"0")==CPM_OK);
    CHECK(cpm_vfs_symlink(&c,"B:/remote","A:/one/escape")==CPM_OK);
    CHECK(cpm_vfs_symlink(&c,"../../peer.dat","A:/one/up")==CPM_OK);
    CHECK(cpm_vfs_confine(&c,"A:/one")==CPM_OK);
    CHECK(cpm_open(&c,"A:/peer.dat",CPM_READ,&file)==CPM_ACCESS);
    CHECK(cpm_open(&c,"B:/remote",CPM_READ,&file)==CPM_ACCESS);
    CHECK(cpm_open(&c,"A:/one/escape",CPM_READ,&file)==CPM_ACCESS);
    expect(&c,"A:/one/up","INside");expect(&c,"../../../peer.dat","INside");
    CHECK(cpm_open(&c,"A:/one/peer.dat",CPM_READ,&file)==CPM_OK);
    CHECK(c.platform.write(cpm_filesystem(&c.platform),file,"x",1,&n)==CPM_ACCESS);
    CHECK(c.platform.read(cpm_filesystem(&c.platform),file,data,2,&n)==CPM_OK && n==2);
    /* Context destruction closes outstanding native handles before backend teardown. */
    cpm_destroy(&c);
    CHECK(nftw(root,cleanup,16,FTW_DEPTH|FTW_PHYS)==0);
    puts("vfs: component walk, links before '..', loop detection, root bounds, mounts, cross-volume operations and handles passed");
    return 0;
}
