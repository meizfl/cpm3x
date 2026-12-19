/* SPDX-License-Identifier: GPL-3.0-only */
/* Native C99 port of cpm68k_pgms/utils/sortfl.c. The original sorting
 * operation is preserved; fixed 1000-line/128-byte arrays are removed. */
#include "cpm3x_host.h"
#include <stdlib.h>
#include <string.h>

static int compare(const void *a,const void *b)
{ return strcmp(*(const char *const *)a,*(const char *const *)b); }
int main(void)
{
    cpm_context c;
    char **lines=NULL,**next,*line;
    size_t count=0,capacity=0,n,i;
    int s=cpm_host_init(&c,NULL);
    if(s) return 1;
    for(;;) {
        s=cpm_read_line(&c,&line);
        if(s==CPM_END) { s=CPM_OK; break; }
        if(s) break;
        if(count==capacity) {
            n=capacity ? capacity*2:16;
            if(n<capacity || n>SIZE_MAX/sizeof(*lines)) { cpm_free(&c,line); s=CPM_RANGE; break; }
            next=c.platform.resize(c.platform.opaque,lines,n*sizeof(*lines));
            if(!next) { cpm_free(&c,line); s=CPM_NOMEM; break; }
            lines=next; capacity=n;
        }
        lines[count++]=line;
    }
    if(!s && count) qsort(lines,count,sizeof(*lines),compare);
    for(i=0;!s && i<count;++i) {
        s=cpm_print(&c,lines[i]); if(!s) s=cpm_print(&c,"\n");
    }
    for(i=0;i<count;++i) cpm_free(&c,lines[i]);
    cpm_free(&c,lines); cpm_destroy(&c); return s ? 1:0;
}
