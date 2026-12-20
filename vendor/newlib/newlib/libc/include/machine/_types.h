/*
 *  $Id$
 */

#ifndef _MACHINE__TYPES_H
#define _MACHINE__TYPES_H
#include <machine/_default_types.h>

/* CPM3X ABI: inode/device identities and counts must not retain the
 * historical 16-bit defaults. Other newlib targets are unchanged. */
#if defined(__CPM3X__)
typedef __uint64_t __ino_t;
#define __machine_ino_t_defined 1
typedef __uint64_t __dev_t;
#define __machine_dev_t_defined 1
typedef __uint32_t __uid_t;
#define __machine_uid_t_defined 1
typedef __uint32_t __gid_t;
#define __machine_gid_t_defined 1
typedef __int64_t __blkcnt_t;
#define __machine_blkcnt_t_defined 1
#endif
#endif
