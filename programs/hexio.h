/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef CPM_HEXIO_H
#define CPM_HEXIO_H
#include "cpm3x.h"
static inline unsigned hex_digit(unsigned c)
{
    if(c>='0' && c<='9') return c-'0';
    if(c>='a' && c<='f') return c-'a'+10;
    if(c>='A' && c<='F') return c-'A'+10;
    return 16;
}
static inline char *emit_hex(char *out,cpm_u32 v,unsigned digits)
{
    static const char hex[]="0123456789abcdef";
    unsigned n;
    for(n=digits;n;--n) *out++=hex[(v>>((n-1)*4))&15];
    return out;
}
static inline unsigned record_checksum(cpm_offset record,int wide)
{
    unsigned sum=0,i;
    for(i=0;i<(wide?4U:2U);++i) sum+=(unsigned)((record.lo>>(i*8))&255);
    if(wide) for(i=0;i<4;++i) sum+=(unsigned)((record.hi>>(i*8))&255);
    return sum;
}
#endif
