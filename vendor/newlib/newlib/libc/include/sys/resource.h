#ifndef _SYS_RESOURCE_H_
#define _SYS_RESOURCE_H_

#ifdef __cplusplus
extern "C" {
#endif

#include <sys/time.h>

#if defined(__CPM3X__)
typedef unsigned long long rlim_t;
struct rlimit { rlim_t rlim_cur,rlim_max; };
#define RLIM_INFINITY (~(rlim_t)0)
#define RLIMIT_CORE 0
#define RLIMIT_DATA 1
#define RLIMIT_FSIZE 2
int getrlimit(int,struct rlimit *);
int setrlimit(int,const struct rlimit *);
#endif


#define	RUSAGE_SELF	0		/* calling process */
#define	RUSAGE_CHILDREN	-1		/* terminated child processes */
#if __GNU_VISIBLE
#define	RUSAGE_THREAD	1
#endif

struct rusage {
  	struct timeval ru_utime;	/* user time used */
	struct timeval ru_stime;	/* system time used */
};

int	getrusage (int, struct rusage*);

#ifdef __cplusplus
}
#endif
#endif /* !_SYS_RESOURCE_H_ */

