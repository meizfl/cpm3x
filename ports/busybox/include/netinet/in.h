/* SPDX-License-Identifier: MIT */
/* BusyBox port declarations; networking is disabled in this target profile. */
#ifndef CPM_BB_INET_H
#define CPM_BB_INET_H
#include <stdint.h>
typedef uint16_t sa_family_t;
typedef uint32_t socklen_t;
struct in_addr { uint32_t s_addr; };
struct sockaddr { sa_family_t sa_family; char sa_data[14]; };
struct sockaddr_in { sa_family_t sin_family; uint16_t sin_port; struct in_addr sin_addr; char sin_zero[8]; };
#define AF_INET 2
#define AF_INET6 10
#define AF_UNIX 1
#define INET_ADDRSTRLEN 16
#define INET6_ADDRSTRLEN 46
#endif
