# POSIX subsystem progress

The descriptor and pathname layers implement the filesystem foundation of the POSIX subsystem. It runs in
portable C99 over the same VFS used by native CP/M calls. It does not use a
Linux kernel or a host's file descriptor table.

## Implemented descriptor behavior

`cpm_fd_initialize()` creates a context-owned table with console descriptors
0, 1 and 2. File descriptors use the lowest unused nonnegative `int`; storage
is allocated per entry, including sparse `dup2()` destinations. There is no
fixed array or historical CP/M file-count limit. Allocation, the target's
`INT_MAX`, backend storage limits and signed 64-bit file offsets remain real
limits.

Each file open description owns one VFS handle, access mode and file position.
`dup` and `dup2` share that description and position; separate opens do not.
Only closing the last alias closes the backend handle. Descriptor flags are
independent, including close-on-exec. Directory descriptions share their stream cursor
when duplicated. `cpm_fd_close_exec()` is provided for a
future image-replacement implementation; there is no native exec loader yet.

Implemented operations include exclusive creation, creation permissions with
umask, truncation, read/write, signed seeks relative to start/current/end,
flush, inode status and descriptor duplication. O_APPEND selects the current
end at every write and updates the shared file offset after the transfer.
F_GETFL/F_SETFL query and change append state on the open description, so dup
aliases observe the change while separate opens retain their own flags.
Access mode remains unchanged by F_SETFL. A zero-byte transfer still
checks the descriptor and access mode. Failed `dup2` allocation preserves the
old destination. Context destruction closes descriptors before destroying VFS.
File status comes from the open inode, with real size, inode/device identity,
mode, link count, UID/GID, allocated sectors and UTC timestamps. It does not
re-resolve the original filename. Shared VFS enforces UID/GID discretionary
access checks for path traversal, opens, namespace changes and metadata updates;
see the identity contract below.

The core API uses CPM status codes and two-word offsets. The target-newlib
provider translates these to errno, ssize_t and off_t. Its ABI uses 64-bit
inode/device numbers and block counts, and 32-bit UID/GID/link counts. Existing
64-bit time_t/off_t checks remain mandatory. Dependent target libraries must
be rebuilt when these ABI headers change. The kernel build checks an installed
ABI fingerprint and rebuilds target-newlib when its ABI headers change.

## Target-newlib integration

The native PC kernel binds its initial context using `cpm_newlib_bind()`.
Actual newlib `open`, read/write, close, lseek, fstat, isatty, dup/dup2,
ftruncate, fsync, umask and F_GETFD/F_SETFD/F_DUPFD/F_GETFL/F_SETFL use the
shared descriptor layer. Path stat/lstat, mkdir/rmdir, chmod, chdir/getcwd, symlink,
readlink and regular-file hard links use the POSIX pathname layer. The native
`cpm_fd_open()` interface remains available with native paths.

`opendir`, fdopendir, readdir, closedir, rewinddir, seekdir, telldir and dirfd
use actual directory descriptors. The target dirent ABI has a dynamically sized
name, a size_t record length and a 64-bit inode number. The kernel probe tests
a 400-byte virtual volume name through the real newlib directory interface.
Rewind rebuilds the directory snapshot and reflects entries created since open.
Closing the last duplicated directory descriptor closes its backend handle.
 Standard I/O therefore uses ext4 through VFS. Direct
public calls and newlib reentrant wrappers receive consistent errno values.
After binding, gettimeofday uses the context clock, including its software
offset, with 64-bit Unix seconds.
Before binding, the provider retains early boot console output and heap access.
Unbind before destroying a context; the binding does not own it.

The dispatcher uses cpm_newlib_bind(). A scheduler can install
cpm_newlib_attach_scheduler() before thread creation: each thread receives its
own newlib reent state, and each dispatch switches that state together with
the process filesystem context. Returning to the dispatcher restores its
binding and errno; joining a thread reclaims its reent allocations. Native
probes check distinct errno, strtok state and cwd across processes. This does
not yet make all libc facilities process-local: environment, standard FILE
objects, signal handlers and libc locking need further integration. Cooperative
calls are serialized; preemptive/SMP locking remains unsupported. New scheduler
processes do not inherit regular descriptors; this is not fork.

## POSIX pathname view

The accepted filesystem mappings are implemented directly over the shared VFS:
`/etc` maps to `A:/System/Config`, `/bin` and `/usr/bin` share
`A:/System/Bin`, and the other standard aliases follow the architecture table.
`/`, `/usr`, `/var` and `/volumes` are virtual directories. Logical drives are
available under `/volumes/<drive>`. OpenRC's init.d, runlevels, conf.d, rc.conf
and openrc runtime paths have their specified mappings. No UNIX hierarchy is
created on the native volume, and aliases report the real backing inode/device.

Lookup processes components in order, following each link before evaluating
subsequent `..`. A non-directory before `..` fails. Trailing slashes require a
directory, including for lstat. O_NOFOLLOW rejects a final link; O_DIRECTORY
requires a directory. Link loops are bounded at 40 expansions. Absolute and
relative link targets are interpreted in the caller's pathname view. POSIX
never treats a colon as a drive prefix: use `/volumes/A/...` to address A:.
Backslash is a filename byte, not a POSIX separator. Native and POSIX views
share link text and inode data; link interpretation is namespace-dependent,
as with relative links across bind-mounted views.

POSIX cwd is per context and independent of native drive cwd and USER areas.
Child scheduler contexts clone POSIX cwd and umask but do not inherit open
descriptor tables. A cwd directory is pinned. Native VFS operations currently
refuse to rename/remove a directory containing this context's cwd. An external
host rename is detected by inode/device identity and fails rather than entering
a replacement directory. Full inode-anchored cwd and fchdir semantics across
renames remain to be implemented; this conservative behavior is not a claim of
complete POSIX process filesystem semantics.

Path buffers and directory names are dynamically sized. Tests exercise paths
over 1024 bytes and block-backed links on 1 KiB and 4 KiB ext4. The ext4 adapter
requires a symlink target plus NUL to fit in one filesystem block; oversized
targets fail before a directory entry is created. This does not impose that
limit on full pathname traversal. Directory removal now uses a nonrecursive
empty-directory operation; a nonempty directory is left intact. It refuses
symbolic links even with trailing slashes, rejects terminal dot components,
and uses a typed backend rmdir operation instead of generic file removal.
Open directory handles pin their inode; ext4 tracks them across contexts and
returns EBUSY rather than freeing an inode still used by a directory stream.

Open regular files are registered per ext4 mount, across contexts. POSIX unlink
uses a typed file-only backend operation: it never removes a directory and does
not require write bits on the file itself. Legacy CP/M password policy remains
in force alongside UID/GID parent-directory checks. Symlinks are removed
without following the final link.

Unlink immediately removes the name while independent open descriptions and
dup aliases continue to access the inode, now reporting nlink=0. Reusing the
name creates a different inode. The last backend close frees an unlinked inode.
On journalled ext4 this uses the standard legacy orphan chain, s_last_orphan
and i_dtime, with the directory entry, link count and orphan head committed in
one transaction. Open-inode unlink on an ext4 volume without an active journal
returns ENOSYS before modifying the name; this mode is not advertised as full
POSIX unlink. The system formatter and acceptance images have journals.

Writable mount replays the journal, validates the entire orphan chain, and
reclaims supported zero-link orphan inodes before exposing the volume. Validation checks
inode ranges, allocation bits/checksums and cycles. Unsupported linked or
nonempty-directory orphan inodes fail the mount, preserving the dirty state for fsck;
this is not general recovery of truncations left by every other ext4 driver.
Read-only mounts leave orphan lists untouched. Native close updates timestamps
through the open inode, so a rename followed by creation at the old name cannot
redirect metadata updates to the replacement file.

Tests exercise multiple opens, dup, name reuse, read-only file permissions,
symlink loops and trailing slashes on hosted files and journalled ext4. Ext4
restart tests leave open orphan inodes on disk, remove a non-head orphan, and
cut execution before a committed transaction's first home-block checkpoint.
Native recovery is checked by e2fsck on 1 KiB/4 KiB filesystems and native
formatted images. The replay test detects the former 1 KiB superblock bug;
a deliberately reverted build fails that test. Corrupt cyclic/reserved-inode
chains are refused without damaging named files. These tests are not a claim
of exhaustive storage-failure or torn-write validation.

On-disk references: [ext4 orphan tracking](https://docs.kernel.org/filesystems/ext4/orphan.html)
and [superblock layout](https://docs.kernel.org/filesystems/ext4/super.html).

## Replacing names

POSIX rename uses a dedicated replacement operation rather than newlib's
link/unlink fallback. Renaming between aliases of the same volume works;
renaming across volumes fails with EXDEV. Two names for the same inode are a
successful no-op. A final symlink is renamed itself; a trailing slash on a
symlink fails without moving its target. File/directory type mismatches,
nonempty target directories and moving a directory into its own subtree fail
before changing the namespace. Parent alias entries in virtual directories
remain immutable. Native CP/M REN retains its no-replace contract.

On journalled ext4 replacement updates the existing destination entry and
clears the source entry in one transaction. Parent link counts and directory
.. entries follow directory moves. Source/target ctime and parent mtime/ctime
are updated. Every affected cache block is pinned and copied before mutation;
journal bookkeeping is reserved first, and failed transactions restore those
cache images. A replaced inode with no remaining links enters the durable
orphan chain. Open source files keep their inode, and open target files or
directory streams keep the replaced inode until the last backend close.
Recovery now also accepts empty zero-link directory and symlink orphan inodes.

Common tests exercise file, directory and symlink replacement, open source and
target handles, hard-link no-ops, directory ancestry and negative cases. A
separate restart test cuts execution after the journal commit but before the
first home-block checkpoint; both native replay and e2fsck recover the new
target contents, and e2fsck finds the native recovered image clean. Native
newlib rename is also exercised during BIOS/UEFI boots.

Replacement on ext4 without an active journal fails before mutation. Files
with legacy filename metadata sidecars fail with ENOSYS before mutation;
atomically moving those sidecars together with a data inode is not implemented.
Inode-backed ext4/xattr metadata follows the inode. Renaming a directory
containing the current context's cwd is still conservatively rejected with
EBUSY; fully inode-anchored cwd across rename remains unfinished.

## Anonymous pipes and readiness

Anonymous pipes use the kernel descriptor table and a dynamically allocated
ring buffer. cpm_fd_pipe() accepts a capacity; target-newlib pipe()/pipe2() use
4096 bytes. This buffer controls backpressure, not the amount of data that can
pass through a pipe. PIPE_BUF is 512 bytes, the atomic-write guarantee. Writes
at or below that size wait for the entire record to fit; nonblocking writes
return EAGAIN without inserting a partial record. Larger writes can span
multiple waits and nonblocking writes can return a partial transfer.

Read on an empty pipe waits while writers exist, drains remaining bytes after
the final writer closes, then returns EOF. Write with no readers returns EPIPE.
Dup aliases share status flags, including O_NONBLOCK, and keep their endpoint
alive until the last reference closes. fstat reports a FIFO and stable shared
inode identity; seeking fails with ESPIPE. An in-flight operation retains its
open description across another thread closing the descriptor.

cpm_scheduler_bind_io() parks blocked callers in WAIT_IO and wakes them when
pipe state changes. cpm_thread_interrupt_io() returns EINTR to a waiting call;
it is an interruption primitive, not a complete signal implementation. The
scheduler must outlive its pipe hooks. cpm_fd_send_pipe() explicitly transfers
an endpoint to another context without tying its lifetime to the source VFS;
this is not general descriptor inheritance or fork. Pipe objects retain their
allocator and can survive destruction of the source context.

Target-newlib poll() supports readiness snapshots (timeout zero) and indefinite
interruptible waits (negative timeout), including POLLIN/POLLOUT, HUP, ERR and
invalid descriptors. Finite timeouts still return ENOSYS until monotonic board
timers are integrated. Console readiness snapshots use the board callback;
asynchronous console wakeups are not implemented. Signal delivery, including
the default SIGPIPE action, is still unfinished: the current scheduler adapter
returns EPIPE without delivering a signal. Outside an attached scheduler a
blocking call that needs to wait returns ENOSYS; it never silently behaves as
nonblocking I/O. Uncontended operations and EOF work without a scheduler.

Tests cover ring wrap, partial transfers, atomic small writes, endpoint close,
allocation rollback, cross-context lifetime, blocking backpressure, poll wakeups
and interrupted waits. Native BIOS/UEFI probes exercise actual newlib pipe2,
poll, read/write, fstat and fcntl, then pass 2000 bytes through a 512-byte pipe
between separate process contexts using native kernel stack switches.

## Identity and discretionary access

Contexts own 32-bit real, effective and saved UID/GID values and a dynamically
allocated supplementary group list. Scheduler process contexts deep-copy the
group list; credential changes are shared by the threads of that process.
The trusted kernel process factory initializes a requested identity; it is not
a user syscall permitting arbitrary UID selection. Hosted initialization uses
the actual host IDs and supplementary groups. Filesystem operations must also
satisfy the host OS's permissions; changing a core identity does not change the
host process credentials or create a host security sandbox.

Target-newlib implements getuid/geteuid/getgid/getegid, setuid/setgid,
seteuid/setegid, setreuid/setregid, GNU getresuid/getresgid/setresuid/setresgid,
getgroups/setgroups and pathname chown/lchown. Unprivileged changes are limited
to the permitted existing IDs; only effective UID 0 can replace supplementary
groups. Errors distinguish EPERM from EACCES. Permanent setuid from root updates
all three IDs; changing only effective UID preserves the saved ID.

VFS checks search permission on each traversed directory, including before
processing dot/dotdot. File opens check owner/group/other R/W permissions;
creation, unlink and rename check parent W/X permissions. Sticky directories
also require root, directory ownership or ownership of the affected entry.
Chmod and ownership updates enforce owner/root rules. A nonroot owner may select
a group it belongs to but cannot transfer ownership to another UID. UID 0
bypasses ordinary DAC; the explicit execute-access helper still requires an
execute bit for a regular file. Native CP/M paths and POSIX aliases use these
same checks. CP/M USER areas do not change credentials.

New files and directories receive the creating process's effective UID. Their
GID follows the parent's setgid bit or the process's effective GID; subdirectories
inherit the parent's setgid bit. Chown clears set-ID bits on regular files.
Pipe fstat reports the creator identity. Access on an already-open description
is retained after a credential or mode change. Existing-directory idempotent
creation never reassigns its owner. Search-only cwd pins are separate from
readable directory streams: chdir into an execute-only directory works, and
read-only directories can be listed without gaining search permission. Linux
hosted pins use O_PATH; the native ext4 backend pins the directory inode.

Common tests cover saved-ID transitions, failed privilege recovery, independent
group-list copies, group access, sticky protection, creation ownership, setgid
inheritance, directory R/X separation and retained descriptors after UID changes.
Native BIOS/UEFI tests use actual newlib identity, chown/chmod, open/fstat and
read calls against ext4 under separate bound contexts.

This is not a complete multiuser security boundary. Native tasks still share
kernel memory; MMU/user-mode isolation, executable set-ID transitions and
clearing set-ID bits on all write/truncate paths are not implemented. ACLs,
capabilities, login/account databases, access/faccessat using real IDs, fchown
and fchmod on open inodes, and the remaining credential/process syscalls still
need work. Console ownership and terminal sessions are also unfinished.

## Remaining work

O_NONBLOCK is stored on the shared open description. It controls anonymous
pipes and console reads; it has no effect on regular-file transfers. Other
unsupported open flags still fail explicitly.
Newlib's generic link/unlink rename fallback is overridden by the VFS rename
provider. Directory-relative *at calls, fchdir,
readdir_r/scandir, finite poll timeouts, select, fork/POSIX spawn, general
descriptor inheritance and remaining libc process state remain unfinished. In particular,
unlink on nonjournalled ext4 and recovery of foreign linked-orphan truncations
remain unsupported. Descriptor-based ownership/mode changes and the remaining
identity facilities listed above are unfinished. Console descriptors can attach a shared physical terminal with canonical editing,
EOF, input/output CR/LF processing, echo and ISIG. Native newlib exposes
tcgetattr/tcsetattr/tcflush/tcdrain and window-size ioctls. Raw VMIN 0/1 is
supported; positive VTIME, VMIN >1, extended processing, flow control, PTYs,
sessions and foreground process groups remain unfinished.

The native kernel's boot probe exercises real target-newlib stdio, shared dup
offsets, fcntl flags, sparse writes beyond 4 GiB, fstat metadata and truncation
on its ext4 RAM disk. A second probe covers POSIX aliases, cwd, stat/lstat,
links, directory descriptors and dynamically sized dirent names. The common descriptor tests run on both hosted files and
ext4, followed by an independent e2fsck check of the image. QEMU BIOS and UEFI
exercise the same ISO; other architectures currently have compile checks for
the common descriptor code, not target-newlib execution coverage.

A separate native ELF BusyBox profile runs on the own kernel; see
[BusyBox port](busybox.md). It does not imply full POSIX or a complete BusyBox.
Native signals support masks, pending signals, handlers, ignore/default actions,
kill permission checks and cooperative stop/continue. Delivery occurs at
provider safe points, not by asynchronous CPU interruption. SA flags and
terminal process groups remain unsupported.

## Append validation

Hosted appends use a single OS write on an O_APPEND descriptor; independent
processes can append concurrently. A separate hosted test uses the host OS's
fork/pipe solely as an oracle and verifies all 600 records from three writers.
It does not exercise or claim CPM3X process or pipe syscalls.

Native ext4 appends refresh the shared inode size and write under the current
serialized/cooperative filesystem contract. Preemptive or SMP operation will
require the filesystem serialization already listed as a prerequisite; it is
not enabled in this kernel. Common tests cover independent opens, read access
on O_RDWR/O_APPEND, dup flag sharing, F_SETFL access-mode preservation,
zero-length transfers and read-only drive enforcement. The native boot probe
runs open(O_APPEND), shared flags through fcntl, readback and independent opens
against the actual ext4 volume through target-newlib.
