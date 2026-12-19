/* SPDX-License-Identifier: GPL-3.0-only */
/* Native C99 port of cpm68k_pgms/utils/killdu.c. Remove adjacent duplicate
 * lines with dynamic buffers, including a final line without a newline. */
#include "cpm3x_host.h"
#include <string.h>
int main(void)
{
    cpm_context c;
    char *previous=NULL,*line;
    int s=cpm_host_init(&c,NULL);
    if(s) return 1;
    for(;;) {
        s=cpm_read_line(&c,&line);
        if(s==CPM_END) { s=CPM_OK; break; }
        if(s) break;
        if(!previous || strcmp(previous,line)) {
            s=cpm_print(&c,line); if(!s) s=cpm_print(&c,"\n");
            cpm_free(&c,previous); previous=line;
        } else cpm_free(&c,line);
        if(s) break;
    }
    cpm_free(&c,previous); cpm_destroy(&c); return s ? 1:0;
}
