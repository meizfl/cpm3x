/* SPDX-License-Identifier: MIT */
#ifndef CPM3X_UTSNAME_H
#define CPM3X_UTSNAME_H
struct utsname { char sysname[65],nodename[65],release[65],version[65],machine[65]; };
int uname(struct utsname *);
#endif
