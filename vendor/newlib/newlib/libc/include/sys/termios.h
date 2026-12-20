/* SPDX-License-Identifier: MIT */
/* CPM3X public terminal ABI. */
#ifndef CPM3X_TERMIOS_H
#define CPM3X_TERMIOS_H
#include <stdint.h>
typedef uint32_t tcflag_t;
typedef uint32_t speed_t;
typedef unsigned char cc_t;
#define NCCS 20
struct termios { tcflag_t c_iflag,c_oflag,c_cflag,c_lflag; cc_t c_cc[NCCS]; speed_t c_ispeed,c_ospeed; };
#define TCSANOW 0
#define TCSADRAIN 1
#define TCSAFLUSH 2
#define TCIFLUSH 0
#define TCOFLUSH 1
#define TCIOFLUSH 2
#define ECHO 1
#define ICANON 2
#define ISIG 4
#define ECHOE 8
#define ECHOK 16
#define IEXTEN 32
#define ICRNL 1
#define IGNCR 2
#define INLCR 4
#define OPOST 1
#define ONLCR 2
#define CREAD 1
#define CS8 2
#define B38400 38400
#define VINTR 0
#define VQUIT 1
#define VERASE 2
#define VKILL 3
#define VEOF 4
#define VMIN 5
#define VTIME 6
#define VSUSP 7
int tcgetattr(int,struct termios *);
int tcsetattr(int,int,const struct termios *);
int tcflush(int,int);
int tcdrain(int);
#define ECHONL 64
#define IXON 8
#define IXOFF 16
#define BRKINT 32

#endif
