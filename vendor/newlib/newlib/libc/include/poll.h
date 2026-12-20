/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef _CPM3X_POLL_H
#define _CPM3X_POLL_H
#ifndef __CPM3X__
#error "poll.h is currently provided only for the CPM3X target"
#endif
#include <sys/cdefs.h>
#include <sys/types.h>
typedef unsigned long nfds_t;
struct pollfd { int fd; short events, revents; };
#define POLLIN 0x001
#define POLLPRI 0x002
#define POLLOUT 0x004
#define POLLERR 0x008
#define POLLHUP 0x010
#define POLLNVAL 0x020
#define POLLRDNORM POLLIN
#define POLLWRNORM POLLOUT
_BEGIN_STD_C
int poll(struct pollfd *, nfds_t, int);
_END_STD_C
#endif
