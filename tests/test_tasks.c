/* SPDX-License-Identifier: GPL-3.0-only */
#include "cpm3x_task.h"
#include "cpm3x_host.h"
#include "cpm3x_namespace.h"
#include "cpm3x_vfs.h"
#include "cpm3x_posix.h"
#include "check.h"
#include <stdint.h>
#include <fenv.h>
#include <string.h>
static cpm_scheduler *scheduler;
static cpm_thread *first,*second,*low_thread;
static cpm_mutex *mutex;
static cpm_semaphore *gate;
static int trace[32],count;
static uintptr_t stacks[2];
static void record(int value) { CHECK(count<32);trace[count++]=value; }
static void *worker(void *opaque)
{
    int id=(int)(intptr_t)opaque,local=id;
    stacks[id-1]=(uintptr_t)&local;
    for(int i=0;i<4;++i) {
        CHECK(local==id);record(id);
        CHECK(cpm_thread_yield(scheduler)==CPM_OK);
    }
    return opaque;
}
static void *sleeper(void *unused)
{
    (void)unused;CHECK(cpm_thread_sleep(scheduler,10)==CPM_OK);record(9);return NULL;
}
static void *high(void *unused)
{
    (void)unused;
    CHECK(cpm_semaphore_wait(gate)==CPM_OK);
    record(2);CHECK(cpm_mutex_lock(mutex)==CPM_OK);record(4);
    CHECK(cpm_mutex_unlock(mutex)==CPM_OK);return NULL;
}
static void *low(void *unused)
{
    (void)unused;CHECK(cpm_mutex_lock(mutex)==CPM_OK);record(1);
    CHECK(cpm_mutex_lock(mutex)==CPM_DEADLOCK);
    CHECK(cpm_semaphore_post(gate)==CPM_OK);
    CHECK(cpm_thread_yield(scheduler)==CPM_OK);
    CHECK(cpm_thread_priority(low_thread)==1);record(3);
    CHECK(cpm_mutex_unlock(mutex)==CPM_OK);
    CHECK(cpm_thread_priority(low_thread)==10);return NULL;
}
static void *dies_locked(void *unused)
{ (void)unused;CHECK(cpm_mutex_lock(mutex)==CPM_OK);return NULL; }
static void *recovers(void *unused)
{
    (void)unused;CHECK(cpm_mutex_lock(mutex)==CPM_OWNER_DEAD);
    CHECK(cpm_mutex_consistent(mutex)==CPM_OK);
    CHECK(cpm_mutex_unlock(mutex)==CPM_OK);return NULL;
}
static void *joiner(void *unused)
{
    void *result;(void)unused;
    CHECK(cpm_thread_join(scheduler,first,&result)==CPM_OK && (intptr_t)result==1);
    first=NULL;return NULL;
}
static void *floating_worker(void *arg)
{
    int mode=(intptr_t)arg==1?FE_DOWNWARD:FE_UPWARD;
    CHECK(fegetround()==FE_TONEAREST);
    CHECK(fesetround(mode)==0);
    for(int i=0;i<5;++i) {
        CHECK(cpm_thread_yield(scheduler)==CPM_OK);
        CHECK(fegetround()==mode);
    }
    return NULL;
}
int main(int argc,char **argv)
{
    cpm_context root;cpm_process *a,*b;void *result;cpm_u32 uid,gid;
    CHECK(cpm_host_init(&root,".")==CPM_OK);
    CHECK(cpm_vfs_enable(&root)==CPM_OK);
    CHECK(cpm_posix_initialize(&root)==CPM_OK);
    CHECK(cpm_posix_chdir(&root,"/usr")==CPM_OK);
    { cpm_u32 previous;CHECK(cpm_fd_umask(&root,0027,&previous)==CPM_OK); }
    const cpm_task_arch *arch=cpm_task_arch_hosted();
#ifdef CPM_HAVE_NATIVE_CONTEXT
    if(argc>1 && !strcmp(argv[1],"native")) arch=cpm_task_arch_native();
#else
    (void)argc;(void)argv;
#endif
    CHECK(cpm_scheduler_create(&root,arch,&scheduler)==CPM_OK);
    CHECK(cpm_drive_protect(&root,"A",1)==CPM_OK);
    CHECK(cpm_process_create(scheduler,&root,1000,100,&a)==CPM_OK);
    CHECK(cpm_process_create(scheduler,&root,1001,101,&b)==CPM_OK);
    cpm_process_credentials(b,&uid,&gid);CHECK(uid==1001 && gid==101);
    CHECK(cpm_process_context(a)!=cpm_process_context(b));
    {
        char *cwd=NULL;cpm_u32 mode;
        CHECK(cpm_posix_getcwd(cpm_process_context(a),&cwd)==CPM_OK && !strcmp(cwd,"/usr"));
        cpm_free(cpm_process_context(a),cwd);
        CHECK(cpm_fd_creation_mode(cpm_process_context(a),0777,&mode)==CPM_OK && mode==0750);
        CHECK(cpm_posix_chdir(cpm_process_context(a),"/var")==CPM_OK);
        CHECK(cpm_posix_getcwd(cpm_process_context(b),&cwd)==CPM_OK && !strcmp(cwd,"/usr"));
        cpm_free(cpm_process_context(b),cwd);
    }
    CHECK(cpm_drive_writable(cpm_process_context(a),"A:")==CPM_READ_ONLY);
    CHECK(cpm_drive_writable(cpm_process_context(b),"A:")==CPM_READ_ONLY);
    CHECK(cpm_drive_protect(cpm_process_context(a),"A",0)==CPM_OK);
    CHECK(cpm_drive_writable(cpm_process_context(b),"A:")==CPM_READ_ONLY);
    CHECK(cpm_mount(cpm_process_context(a),"B",".")==CPM_OK);
    CHECK(cpm_select_drive(cpm_process_context(a),"B")==CPM_OK);
    CHECK(!strcmp(cpm_process_context(b)->current_drive,"A"));
    CHECK(cpm_thread_create(a,worker,(void *)(intptr_t)1,65536,5,&first)==CPM_OK);
    CHECK(cpm_thread_create(b,worker,(void *)(intptr_t)2,65536,5,&second)==CPM_OK);
    CHECK(cpm_scheduler_destroy(scheduler)==CPM_BUSY);
    CHECK(cpm_scheduler_run(scheduler)==CPM_OK);
    CHECK(stacks[0]!=stacks[1] && count==8);
    for(int i=0;i<8;++i) CHECK(trace[i]==i%2+1);
    CHECK(cpm_thread_join(scheduler,first,&result)==CPM_OK && (intptr_t)result==1);
    CHECK(cpm_thread_join(scheduler,second,&result)==CPM_OK && (intptr_t)result==2);
    count=0;
    CHECK(cpm_thread_create(a,sleeper,NULL,65536,5,&first)==CPM_OK);
    CHECK(cpm_scheduler_run(scheduler)==CPM_BUSY && count==0);
    CHECK(cpm_scheduler_tick(scheduler,9)==CPM_OK);
    CHECK(cpm_scheduler_run(scheduler)==CPM_BUSY && count==0);
    CHECK(cpm_scheduler_tick(scheduler,1)==CPM_OK);
    CHECK(cpm_scheduler_run(scheduler)==CPM_OK && count==1 && trace[0]==9);
    CHECK(cpm_thread_join(scheduler,first,NULL)==CPM_OK);
    count=0;CHECK(cpm_mutex_create(scheduler,&mutex)==CPM_OK);
    CHECK(cpm_semaphore_create(scheduler,0,&gate)==CPM_OK);
    CHECK(cpm_thread_create(a,high,NULL,65536,1,&first)==CPM_OK);
    CHECK(cpm_thread_create(a,low,NULL,65536,10,&low_thread)==CPM_OK);
    CHECK(cpm_scheduler_run(scheduler)==CPM_OK);
    CHECK(count==4);for(int i=0;i<4;++i) CHECK(trace[i]==i+1);
    CHECK(cpm_thread_join(scheduler,first,NULL)==CPM_OK);
    CHECK(cpm_thread_join(scheduler,low_thread,NULL)==CPM_OK);
    CHECK(cpm_thread_create(a,dies_locked,NULL,65536,1,&first)==CPM_OK);
    CHECK(cpm_thread_create(b,recovers,NULL,65536,2,&second)==CPM_OK);
    CHECK(cpm_scheduler_run(scheduler)==CPM_OK);
    CHECK(cpm_thread_join(scheduler,first,NULL)==CPM_OK);
    CHECK(cpm_thread_join(scheduler,second,NULL)==CPM_OK);
    CHECK(cpm_mutex_destroy(mutex)==CPM_OK);
    CHECK(cpm_semaphore_destroy(gate)==CPM_OK);
    count=0;
    CHECK(cpm_thread_create(a,worker,(void *)(intptr_t)1,65536,5,&first)==CPM_OK);
    CHECK(cpm_thread_create(b,joiner,NULL,65536,5,&second)==CPM_OK);
    CHECK(cpm_scheduler_run(scheduler)==CPM_OK && first==NULL);
    CHECK(cpm_thread_join(scheduler,second,NULL)==CPM_OK);
    CHECK(fesetround(FE_TONEAREST)==0);
    CHECK(cpm_thread_create(a,floating_worker,(void *)1,65536,5,&first)==CPM_OK);
    CHECK(cpm_thread_create(b,floating_worker,(void *)2,65536,5,&second)==CPM_OK);
    CHECK(cpm_scheduler_run(scheduler)==CPM_OK);
    CHECK(fegetround()==FE_TONEAREST);
    CHECK(cpm_thread_join(scheduler,first,NULL)==CPM_OK);
    CHECK(cpm_thread_join(scheduler,second,NULL)==CPM_OK);
    CHECK(cpm_scheduler_destroy(scheduler)==CPM_OK);cpm_destroy(&root);
    puts("tasks: real stack switches, round robin, processes, join, sleep, semaphore, priority inheritance and owner death passed");
    return 0;
}
