# POSIX subsystem progress

The descriptor layer is the first part of the POSIX subsystem. It runs in
portable C99 over the same VFS used by native CP/M calls. It does not use a
Linux kernel or a host's file descriptor table.

## Implemented descriptor behavior

`cpm_fd_initialize()` creates a context-owned table with console descriptors
0, 1 and 2. File descriptors use the lowest unused nonnegative `int`; storage
is allocated per entry, including sparse `dup2()` destinations. There is no
fixed array or historical CP/M file-count limit. Allocation, the target's
`INT_MAX`, backend storage limits and signed 64-bit file offsets remain real
limits.

Each open description owns one VFS handle, access mode and file position.
`dup` and `dup2` share that description and position; separate opens do not.
Only closing the last alias closes the backend handle. Descriptor flags are
independent, including close-on-exec. `cpm_fd_close_exec()` is provided for a
future image-replacement implementation; there is no native exec loader yet.

Implemented operations include exclusive creation, creation permissions with
umask, truncation, read/write, signed seeks relative to start/current/end,
flush, inode status and descriptor duplication. A zero-byte transfer still
checks the descriptor and access mode. Failed `dup2` allocation preserves the
old destination. Context destruction closes descriptors before destroying VFS.
File status comes from the open inode, with real size, inode/device identity,
mode, link count, UID/GID, allocated sectors and UTC timestamps. It does not
re-resolve the original filename. Reporting ownership does not enforce it:
UID/GID access checks remain unfinished.

The core API uses CPM status codes and two-word offsets. The target-newlib
provider translates these to errno, ssize_t and off_t. Its ABI uses 64-bit
inode/device numbers and block counts, and 32-bit UID/GID/link counts. Existing
64-bit time_t/off_t checks remain mandatory. Dependent target libraries must
be rebuilt when these ABI headers change. The kernel build checks an installed
ABI fingerprint and rebuilds target-newlib when its ABI headers change.

## Target-newlib integration

The native PC kernel binds its initial context using `cpm_newlib_bind()`.
Actual newlib `open`, read/write, close, lseek, fstat, isatty, dup/dup2,
ftruncate, fsync, umask and the F_GETFD/F_SETFD/F_DUPFD fcntl operations use the
shared descriptor layer. Standard I/O therefore uses ext4 through VFS. Direct
public calls and newlib reentrant wrappers receive consistent errno values.
After binding, gettimeofday uses the context clock, including its software
offset, with 64-bit Unix seconds.
Before binding, the provider retains early boot console output and heap access.
Unbind before destroying a context; the binding does not own it.

The binding is currently global and supports one libc context. It is not yet
switched with scheduler processes and does not provide per-thread libc reent
state. New scheduler processes start without inherited descriptor tables;
this is not fork. Cooperative calls are serialized; preemptive/SMP locking
will be needed before those modes are enabled.

## Remaining work

Paths passed to this layer are **native VFS paths**, for example
`A:/System/Config/file`. POSIX `/etc`, `/usr`, `/var`, virtual directories and
POSIX cwd/root semantics are not implemented yet. Native USER-area behavior
still applies to relative paths. No extra UNIX tree is created.

Directories cannot yet be opened as descriptors. O_APPEND, O_NOFOLLOW,
O_DIRECTORY, nonblocking I/O and other unsupported open flags fail explicitly.
Path stat/lstat, POSIX unlink/rename, directory streams, pipes, poll/select,
signals, fork/spawn/exec, descriptor inheritance and thread-aware libc state
remain unfinished. In particular, ext4 removal while an inode is open does
not yet provide POSIX unlink lifetime; do not infer it from hosted behavior.
The existing native CP/M file-removal API is not advertised as POSIX unlink.
Console descriptors currently use board console callbacks, without POSIX
terminal line discipline or termios.

The native kernel's boot probe exercises real target-newlib stdio, shared dup
offsets, fcntl flags, sparse writes beyond 4 GiB, fstat metadata and truncation
on its ext4 RAM disk. The common descriptor tests run on both hosted files and
ext4, followed by an independent e2fsck check of the image. QEMU BIOS and UEFI
exercise the same ISO; other architectures currently have compile checks for
the common descriptor code, not target-newlib execution coverage.

BusyBox remains an acceptance test after the complete POSIX execution and
filesystem contract is available. Running a Linux BusyBox on the host does not
count as a CPM3X port.
