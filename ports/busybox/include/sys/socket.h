/* SPDX-License-Identifier: MIT */
#include <netinet/in.h>
#define SOCK_STREAM 1
#define SOCK_DGRAM 2
#define SOCK_RAW 3
#define SOCK_RDM 4
#define SOCK_SEQPACKET 5
#define AF_UNSPEC 0
#include <sys/types.h>
int socket(int,int,int);
int bind(int,const struct sockaddr *,socklen_t);
int listen(int,int);
ssize_t sendto(int,const void *,size_t,int,const struct sockaddr *,socklen_t);
