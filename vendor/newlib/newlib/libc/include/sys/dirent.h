/* <dirent.h> includes <sys/dirent.h>, which is this file.  On a
   system which supports <dirent.h>, this file is overridden by
   dirent.h in the libc/sys/.../sys directory.  On a system which does
   not support <dirent.h>, we will get this file which uses #error to force
   an error.  */

#if defined(__CPM3X__)
#ifndef _CPM3X_SYS_DIRENT_H
#define _CPM3X_SYS_DIRENT_H
#include <sys/types.h>
#include <stddef.h>
typedef struct cpm_newlib_directory DIR;
/* d_name is dynamically sized by readdir; no fixed filename array. */
struct dirent {
    ino_t d_ino;
    off_t d_off;
    size_t d_reclen;
    unsigned char d_type;
    char d_name[];
};
#define _DIRENT_HAVE_D_TYPE 1
#define DT_UNKNOWN 0
#define DT_FIFO 1
#define DT_CHR 2
#define DT_DIR 4
#define DT_BLK 6
#define DT_REG 8
#define DT_LNK 10
#define DT_SOCK 12
#endif
#else
#ifdef __cplusplus
extern "C" {
#endif
#error "<dirent.h> not supported"
#ifdef __cplusplus
}
#endif

#endif /* __CPM3X__ */
