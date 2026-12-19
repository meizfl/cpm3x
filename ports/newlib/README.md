# CPM3X newlib port

Source: newlib 4.5.0.20241231, https://sourceware.org/pub/newlib/
Archive SHA256: 33f12605e0054965996c25c1382b3e463b0af91799001f5bb8c0630f2ec8c852
Upstream sources and license notices are retained in vendor/newlib.

`tools/build-newlib.sh` builds real target libc.a/libm.a and target headers in
build-system/sysroot/x86_64-elf. It uses a freestanding GCC driver, excludes
host OS headers and Linux predefines, and disables supplied syscall stubs.
This builds a target C library; it does not yet prove CPM3X syscall integration,
full POSIX, or a native self-hosting GCC. Those require the shared VFS and
process/thread ABI described in docs/migration.md.

The PC ISO now executes target malloc/realloc, strtod, stdio and 64-bit
gettimeofday with our native console/heap/RTC services. The target sys/config.h
has a conditional __CPM3X__ change: read/write use pointer-width signed counts
and size_t lengths. Bootstrap uses no supplied libgloss syscall stubs.

File/process syscall providers still return ENOSYS until connected to the
shared VFS/process ABI. This is not a full POSIX or GCC self-hosting claim.
The x86_64-elf bootstrap GCC driver runs on the build host; it is not GCC
ported to execute inside CPM3X. See docs/boot.md and docs/migration.md.
