/* SPDX-License-Identifier: GPL-3.0-only */
#include "cpm3x.h"

int cpm_clock_get(cpm_context *c,cpm_time *out)
{
    cpm_time now;
    cpm_date check;
    int s;
    if(!out) return CPM_INVALID;
    if(!c->platform.clock_get) return CPM_UNSUPPORTED;
    s=c->platform.clock_get(c->platform.opaque,&now); if(s) return s;
    if(cpm_time_to_date(&now,&check)) return CPM_RANGE;
    now.days+=c->clock_delta.days;
    now.seconds+=c->clock_delta.seconds;
    if(now.seconds>=UINT32_C(86400)) { now.seconds-=UINT32_C(86400); ++now.days; }
    if(cpm_time_to_date(&now,&check)) return CPM_RANGE;
    *out=now; return CPM_OK;
}
int cpm_clock_set(cpm_context *c,const cpm_time *wanted)
{
    cpm_time now;
    cpm_date check;
    int s;
    if(cpm_time_to_date(wanted,&check)) return CPM_RANGE;
    if(c->platform.clock_set) {
        s=c->platform.clock_set(c->platform.opaque,wanted);
        if(!s) { c->clock_delta.days=0; c->clock_delta.seconds=0; }
        return s;
    }
    if(!c->platform.clock_get) return CPM_UNSUPPORTED;
    s=c->platform.clock_get(c->platform.opaque,&now); if(s) return s;
    if(cpm_time_to_date(&now,&check)) return CPM_RANGE;
    c->clock_delta.days=wanted->days-now.days;
    if(wanted->seconds>=now.seconds) c->clock_delta.seconds=wanted->seconds-now.seconds;
    else {
        --c->clock_delta.days;
        c->clock_delta.seconds=UINT32_C(86400)-now.seconds+wanted->seconds;
    }
    return CPM_OK;
}
