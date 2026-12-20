/* SPDX-License-Identifier: MIT */
/* CPM3X public terminal ABI. */
#ifndef CPM3X_IOCTL_H
#define CPM3X_IOCTL_H
struct winsize { unsigned short ws_row, ws_col, ws_xpixel, ws_ypixel; };
#define TIOCGWINSZ 0x5413
#define TIOCSWINSZ 0x5414
int ioctl(int, unsigned long, ...);

#endif
