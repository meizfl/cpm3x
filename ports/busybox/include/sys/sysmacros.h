/* SPDX-License-Identifier: MIT */
#define major(n) ((unsigned)(((n)>>8)&0xfff))
#define minor(n) ((unsigned)((n)&0xff))
#define makedev(a,b) (((a)<<8)|(b))
