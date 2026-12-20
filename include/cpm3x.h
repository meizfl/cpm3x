/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef CPM3X_H
#define CPM3X_H

/* Native ISO C99 API. No guest CPU or emulated address space. */
#include <limits.h>
#include <stddef.h>
#include <stdint.h>
#if CHAR_BIT != 8
#error cpm3x requires 8-bit bytes
#endif
typedef uint8_t cpm_u8;
typedef uint16_t cpm_u16;
typedef uint32_t cpm_u32;

/* 64-bit file positions without requiring a compiler's 64-bit integer type. */
typedef struct { cpm_u32 hi, lo; } cpm_offset;
int cpm_offset_add(cpm_offset *, cpm_u32);
int cpm_offset_compare(cpm_offset, cpm_offset);
cpm_offset cpm_offset_records(cpm_u32);

/* UTC days from 1970-01-01 + seconds in the day. No time_t or 64-bit math. */
typedef struct { int32_t days; cpm_u32 seconds; } cpm_time;
typedef struct { int year; unsigned month, day, hour, minute, second; } cpm_date;
int cpm_time_from_date(const cpm_date *, cpm_time *);
int cpm_time_to_date(const cpm_time *, cpm_date *);
int cpm_time_to_legacy(const cpm_time *, cpm_u8 out[5]);
int cpm_time_from_legacy(const cpm_u8 in[5], cpm_time *);
void cpm_time_encode(const cpm_time *, cpm_u8 out[8]);
int cpm_time_decode(const cpm_u8 in[8], cpm_time *);

enum { CPM_OK, CPM_END, CPM_INVALID, CPM_NOMEM, CPM_IO, CPM_UNSUPPORTED,
       CPM_RANGE, CPM_NOT_FOUND, CPM_EXISTS, CPM_READ_ONLY, CPM_ACCESS, CPM_BUSY,
       CPM_CORRUPT, CPM_DEADLOCK, CPM_OWNER_DEAD, CPM_LOOP, CPM_CROSS_DEVICE, CPM_NOT_DIRECTORY,
       CPM_BAD_DESCRIPTOR, CPM_IS_DIRECTORY, CPM_NOT_SEEKABLE, CPM_NOT_EMPTY, CPM_NAME_TOO_LONG,
       CPM_AGAIN, CPM_BROKEN_PIPE, CPM_INTERRUPTED, CPM_PERMISSION };
enum { CPM_READ=1, CPM_WRITE=2, CPM_CREATE=4, CPM_TRUNCATE=8, CPM_APPEND=16, CPM_POSIX_OPEN=32 };
enum { CPM_INFO_DIRECTORY=1, CPM_INFO_READONLY=2, CPM_INFO_SYSTEM=4, CPM_INFO_ARCHIVE=8, CPM_INFO_SYMLINK=16 };
typedef struct { cpm_offset size; unsigned flags; } cpm_file_info;
/* Native inode metadata. mode uses UNIX file-type/permission bits; blocks
 * counts allocated 512-byte sectors. Times retain the core UTC encoding. */
typedef struct {
    cpm_offset size, inode, device, blocks;
    cpm_u32 mode, links, uid, gid, block_size;
    cpm_time accessed, modified, changed;
} cpm_file_status;
typedef struct { cpm_offset total_bytes, free_bytes; cpm_u32 block_size; } cpm_disk_info;
typedef struct {
    cpm_offset first_block;
    void *bits;
    size_t size,written;
    cpm_u32 block_size;
} cpm_allocation_request;
typedef struct cpm_context cpm_context;

/* Only adapters touch libc, OS APIs or hardware. Reads/writes may be partial.
 * Directory next returns a borrowed name until the next call or close.
 * CREATE without TRUNCATE must fail if the destination already exists. */
typedef struct {
    void *opaque;
    void *filesystem_opaque; /* NULL uses opaque; storage and board services compose independently */
    void *(*allocate)(void *, size_t);
    void *(*resize)(void *, void *, size_t);
    void (*release)(void *, void *);
    int (*console_read)(void *, cpm_u8 *);
    int (*console_write)(void *, const void *, size_t);
    int (*open)(void *, const char *, unsigned, void **);
    int (*read)(void *, void *, void *, size_t, size_t *);
    int (*write)(void *, void *, const void *, size_t, size_t *);
    /* append is atomic with respect to other opens in this backend. Returns
     * the position after the bytes actually written, including partial I/O. */
    int (*append)(void *,void *,const void *,size_t,size_t *,cpm_offset *);
    int (*file_flags)(void *,void *,unsigned *flags,int set); /* CPM_APPEND only */
    int (*seek)(void *, void *, cpm_offset);
    int (*size)(void *, void *, cpm_offset *);
    int (*file_status)(void *, void *, cpm_file_status *);
    int (*path_status)(void *, const char *, cpm_file_status *); /* final link is not followed */
    int (*close)(void *, void *);
    int (*remove)(void *, const char *);
    int (*remove_directory)(void *, const char *);
    int (*remove_file)(void *, const char *); /* unlink only; never directories */
    int (*rename)(void *, const char *, const char *);
    int (*rename_replace)(void *, const char *, const char *);
    int (*info)(void *, const char *, cpm_file_info *);
    int (*make_directory)(void *, const char *);
    int (*directory_open)(void *, const char *, void **);
    int (*directory_pin)(void *, const char *, void **); /* search-only cwd reference */
    int (*directory_next)(void *, void *, const char **);
    int (*directory_close)(void *, void *);
    int (*directory_rewind)(void *, void *);
    int (*directory_status)(void *, void *, cpm_file_status *);
    int (*clock_get)(void *, cpm_time *);
    int (*clock_set)(void *, const cpm_time *); /* optional RTC; absent = process-local clock */
    int (*truncate)(void *, void *, cpm_offset);
    int (*flush)(void *, void *); /* NULL file flushes the filesystem */
    int (*disk_info)(void *, const char *, cpm_disk_info *);
    int (*attributes)(void *, const char *, unsigned *, int set);
    int (*timestamps)(void *, const char *, cpm_time times[3], int set); /* birth/access/modify */
    int (*metadata)(void *, const char *, const char *, void *, size_t *, int set);
    int (*console_ready)(void *, int *);
    int (*console_raw_read)(void *, cpm_u8 *, int blocking);
    int (*device_read)(void *, unsigned device, cpm_u8 *);
    int (*device_write)(void *, unsigned device, const void *, size_t);
    int (*device_ready)(void *, unsigned device, int writing, int *);
    int (*sleep_ms)(void *, cpm_u32);
    int (*cache_configure)(void *,size_t *blocks,int set);
    int (*allocation_map)(void *,cpm_allocation_request *);
    int (*permissions)(void *,const char *,cpm_u32 *,int set); /* native permission bits */
    int (*ownership)(void *, const char *, cpm_u32 uid, cpm_u32 gid);
    /* link_info must not follow the final symbolic link. readlink returns
     * allocated-size requirements through size and never adds a terminator. */
    int (*link_info)(void *,const char *,cpm_file_info *);
    int (*readlink)(void *,const char *,void *,size_t *size);
    int (*symlink)(void *,const char *target,const char *path);
    int (*link)(void *,const char *existing,const char *new_name);
    /* Execute a native binary synchronously. No command shell or ISA VM. */
    int (*execute)(void *, const cpm_context *, const char *, int, const char *const *, int *);
    int execute_with_namespace; /* explicit native loader capability */
} cpm_platform;
static inline void *cpm_filesystem(const cpm_platform *p)
{ return p->filesystem_opaque ? p->filesystem_opaque:p->opaque; }

struct cpm_mount;
typedef struct {
    cpm_u32 uid, euid, suid, gid, egid, sgid;
    cpm_u32 *groups;
    size_t group_count;
} cpm_identity;
struct cpm_context {
    cpm_identity identity;
    cpm_platform platform;
    struct cpm_mount *mounts;
    char *current_drive;
    char *user_area; /* NULL = traditional user 0 */
    cpm_u32 program_status;
    cpm_time clock_delta;
    void *bdos_search;
    void *session;
    struct cpm_vfs *vfs;
    struct cpm_fd_table *fds;
    struct cpm_posix *posix;
    struct cpm_rsx_link *rsx;
    unsigned rsx_active;
};

int cpm_init(cpm_context *, const cpm_platform *);
void cpm_destroy(cpm_context *);
int cpm_mount(cpm_context *, const char *drive, const char *directory);
int cpm_select_drive(cpm_context *, const char *drive);
int cpm_select_user(cpm_context *, const char *user);
int cpm_visit_mounts(const cpm_context *, int (*)(void *, const char *, const char *), void *);
/* Native paths have host limits only. NAME:path addresses a logical drive.
 * Absolute paths retain host meaning. Free the result with cpm_free(). */
int cpm_resolve(cpm_context *, const char *, char **);
void cpm_free(cpm_context *, void *);
int cpm_open(cpm_context *, const char *, unsigned, void **);
int cpm_remove(cpm_context *, const char *);
int cpm_rename(cpm_context *, const char *, const char *);
int cpm_metadata(cpm_context *, const char *, const char *, void *, size_t *, int set);
int cpm_attributes(cpm_context *, const char *, unsigned *, int set);
int cpm_timestamps(cpm_context *, const char *, cpm_time times[3], int set);
int cpm_disk_status(cpm_context *, const char *, cpm_disk_info *);
int cpm_truncate(cpm_context *, const char *, cpm_offset);
int cpm_flush(cpm_context *);
int cpm_drive_protect(cpm_context *, const char *, int);
int cpm_drive_vectors(const cpm_context *, cpm_u32 *, cpm_u32 *);
int cpm_check_write(cpm_context *, const char *);
int cpm_drive_writable(cpm_context *,const char *);
int cpm_password(cpm_context *, const void *, size_t);
int cpm_file_password(cpm_context *, const char *, const void *, size_t, unsigned mode);
int cpm_authorize(cpm_context *, const char *, unsigned operation);
int cpm_write_all(cpm_context *, void *, const void *, size_t);
int cpm_copy(cpm_context *, const char *source, const char *destination);
int cpm_command(cpm_context *, int argc, const char *const *argv);
int cpm_execute_line(cpm_context *, const char *);
int cpm_read_line(cpm_context *, char **);
int cpm_print(cpm_context *, const char *);
int cpm_console_read(cpm_context *,cpm_u8 *);
int cpm_console_write(cpm_context *,const void *,size_t);
int cpm_redirect(cpm_context *,int output,const char *path);
int cpm_device_bind(cpm_context *,unsigned device,int output,const char *path);
int cpm_device_read(cpm_context *,unsigned device,cpm_u8 *);
int cpm_device_write(cpm_context *,unsigned device,const void *,size_t);
int cpm_shell(cpm_context *);
int cpm_clock_get(cpm_context *, cpm_time *);
int cpm_clock_set(cpm_context *, const cpm_time *);
const char *cpm_error_string(int);

/* Source compatibility for ported BDOS callers. Native pointers and explicit
 * spans replace guest addresses. Legacy FCB remains 36 bytes, while the new
 * file API does not impose its limits. Unsupported calls fail explicitly. */
typedef struct {
    cpm_context *context;
    cpm_u32 argument;
    unsigned char *fcb;
    size_t fcb_size;
    void *dma;
    size_t dma_size;
} cpm_bdos_call;
typedef struct { unsigned function; cpm_u32 argument; void *buffer; size_t size; } cpm_bios_request;
typedef struct { const char *path; int argc; const char *const *argv; } cpm_exec_request;
typedef struct { const char *text; cpm_u8 *fcb; size_t size; const char *end; } cpm_parse_request;
int cpm_parse_fcb(cpm_parse_request *);
int cpm_bdos(cpm_bdos_call *, unsigned function, unsigned *result);
void cpm_bdos_reset(cpm_context *);

#endif
