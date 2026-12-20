# CPM3X

A native CP/M port to ISO C99, with its own developing kernel. Applications and
system services use ordinary C calls and pointers for the target platform.
There is no 8080, Z80, 8086, or 68000 CPU emulation. Hosted mode translates
operations into host OS calls; standalone mode uses platform drivers.

**The port is still incomplete.** The project has a portable core, extended
BDOS, CCP, utilities, a standalone ext4 backend, cooperative task scheduling,
and an x86_64 prototype that boots through GRUB under BIOS and UEFI without a
Linux kernel. Full CP/M compatibility, POSIX, a native GCC, persistent disk
drivers, protected user processes, and timer preemption are still unfinished.
See the [port status](docs/port-status.md) for the current scope.

## Build and run in hosted mode

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build
ctest --test-dir build --output-on-failure

./build/cpm3x
./build/cpm3x --root . DIR
./build/cpm3x --root build HELLO
./build/cpm3x TYPE README.md
./build/cpm3x -c 'COPY "long input.txt" "long output.txt"'
```

A Makefile is also available. To build just the portable core without a host OS
adapter:

```sh
make HOSTED=0 CC=your-c-compiler AR=your-archiver
```

Use a separate CMake build directory when changing compilers, or run
`make clean` first. Do not mix object files for different architectures.

In hosted mode, a native `.COM` is an ordinary executable for the **current
architecture and host OS**: ELF on Linux, PE on Windows, and so on. The suffix
does not indicate an old flat CP/M image. The host loader executes it directly;
CPM3X does not decode its machine instructions. Commands are looked up by their
exact name and with `.COM`/`.SUB` suffixes. `SETDEF` controls search order and
additional drives. User area 0 is also searched from a nonzero user area.
Exit status is returned to the caller. Commands are never passed to `sh` or
`cmd` for evaluation.

[examples/hello.c](examples/hello.c) demonstrates native BDOS calls. New
applications should use `cpm_open`, `cpm_write_all`, `cpm_clock_get`, and the
other functions in [include/cpm3x.h](include/cpm3x.h). Legacy FCBs are intended
for porting source code that still depends on that format.

## Standalone kernel and ISO

The PC x86_64 prototype boots through **GRUB 2 under BIOS and UEFI**, using
CPM3X's own kernel. It does not load Linux or use Linux system calls.
Kernel policy, BDOS, CCP, ext4 integration, and scheduling are C99. Minimal
assembly is isolated to CPU entry, special instructions, and context switching.
Separate context ports exist for x86_64/x86_32, ARM32/ARM64, and RISC-V32/64.

```sh
tools/build-newlib.sh
tools/build-boot-tools.sh
tools/build-iso.sh
```

The resulting image is `build-system/CPM3X.iso`. Build requirements and QEMU
BIOS/UEFI tests are described in [docs/boot.md](docs/boot.md). The process/thread
model and its current limitations are documented in [docs/tasks.md](docs/tasks.md).

The ISO currently uses a temporary ext4 RAM volume and built-in C commands.
Changes are lost on power-off. Native kernel, target-newlib, task-stack, and
filesystem smoke tests run inside QEMU. Booting an ISO does **not** mean that
the entire CP/M, POSIX, or toolchain port is complete. Hosted `.COM` executables
are not yet claimed to run in the standalone kernel: that requires its own
executable loader and userspace ABI.

The accepted filesystem design is in the
[architecture specification](docs/filesystem-architecture.md), with the
[migration plan](docs/migration.md) tracking the work toward it.

## Size and memory limits

The new API has no mandatory 64 KiB TPA, 16-bit guest addresses, 8.3 filenames,
fixed 16-drive table, 128-byte command line, or fixed argument count. Buffers,
drive tables, and strings are allocated dynamically. File I/O is streamed;
file positions are represented by two 32-bit words. Actual limits come from
`size_t`, available memory, the compiler, the OS, and the filesystem. The
hosted adapter checks signed 64-bit file-offset bounds and rejects overflow.

This does not create physical memory on an 8-bit processor. A compiler with
16-bit pointers still limits individual objects according to its memory model.
Streaming file I/O does not require one contiguous 64 KiB buffer. ED and text
processing operations may allocate memory proportional to their input.

Compatibility formats retain their own bounds: a 36-byte FCB, 8.3 names,
128-byte records, and finite record-number and date fields. The extended API
avoids these formats; overflow in legacy fields returns an error instead of
silently truncating values.

The early PC kernel has additional bring-up limits, including a bootstrap
mapping of the first 4 GiB and a heap backed by one usable memory-map region.
A complete physical/virtual memory manager is still required; see
[boot limitations](docs/boot.md).

## Drives, directories, and user areas

In hosted mode, `A:` defaults to the current host directory; `--root directory`
changes it. `MOUNT WORK /path` adds a logical drive, and `WORK:` selects it.
Drive names can have arbitrary length, and the table grows dynamically. Native
filenames are case-sensitive; FCB operations match names without case sensitivity.

Each context keeps a separate current directory for each drive:

```text
A:/file.txt    Absolute path on A:
A:file.txt     Relative to the current directory on A:
file.txt       Relative to the current directory on the selected drive
```

`CD`/`CHDIR` changes directories, `PWD` displays the current directory, and
`MKDIR`/`RMDIR` manage directories. `INITDIR` creates the native system hierarchy,
including `A:/System/`, `A:/Users/`, and `A:/Temp/`. Its native meaning differs
from the historical CP/M directory-formatting utility.

`USER area` selects a historical CP/M user area; `USER` displays the selection.
Area `0` is the drive root, while other areas use `.cpm3x-users/area/`.
The native API has no 15/31-area limit: areas may use letters, digits, `_`, and
`-`. Directories are created as needed. Raw absolute host paths retain their
host meaning in the hosted adapter.

Child applications initialized with `cpm_host_init(&context, NULL)` inherit
mounts, current directories, user area, clock offset, software read-only
protection, and session settings through `CPM3X_STATE`. This is a compatibility
context, not OS-level isolation: applications retain their normal host-process
permissions, and direct libc calls retain host OS semantics.

The shared VFS is enabled in the self-hosted kernel and is available through
`cpm_vfs_enable()` for embedded callers. It routes native and BDOS filesystem
operations through logical volumes, component-wise symbolic-link resolution,
hard links, mount points, and optional process roots. Open handles pin their
backends; cross-volume rename and hard links are rejected. Hosted compatibility
keeps its existing path and child-process behavior unless VFS is enabled.
VFS child execution is currently unsupported because namespace inheritance
has not yet been implemented for native hosted executables.

CP/M user areas are not authentication or privilege elevation. POSIX aliases
and UID/GID discretionary access checks use the shared VFS. The complete POSIX
subsystem remains under development. Path-based hosted backends and process roots are not an OS security
sandbox. BusyBox now has a separate native ELF build for this kernel;
see [the native port and its limits](docs/busybox.md).

## POSIX descriptor foundation

A context-owned descriptor layer now provides file open/close, shared offsets
for `dup`/`dup2`, close-on-exec flags, umask, inode status, truncation and 64-bit
seeks through VFS. The native kernel connects target-newlib file calls and stdio
to this layer and tests them on ext4 during boot. The target ABI uses 64-bit
inode/device identities and 32-bit UID/GID values.

O_APPEND and shared F_GETFL/F_SETFL append flags are implemented. Hosted
concurrent writers are checked against the host OS; native ext4 uses the
current serialized kernel filesystem contract.

Target-newlib uses a separate POSIX pathname view: `/etc`, `/bin`, `/usr`,
`/var`, OpenRC aliases and `/volumes/<drive>` address the same VFS objects.
Component-wise lookup, stat/lstat, links, POSIX cwd, mkdir/chmod and directory
streams with real descriptors are implemented. The native API still uses
`A:/...`; native BDOS/CCP cwd and USER areas are independent of POSIX cwd.
Modern VFS paths use `/` as their separator; backslash is an ordinary filename
byte. The older hosted compatibility normalizer retains its legacy behavior.

Unlink removes a name while open descriptors retain access until the final
close. Journalled ext4 tracks such inodes using its standard orphan chain and
recovers them at writable mount. Tests cover restarts and journal replay before
home-block checkpointing. The ext4 adapter updates timestamps through open
inode references after native renames.

Anonymous pipes provide backpressure, atomic writes through PIPE_BUF,
O_NONBLOCK, EOF/EPIPE and descriptor sharing across process contexts. The
cooperative scheduler parks I/O waiters and switches each thread's newlib reent
state and filesystem context. Native probes check this through actual libc
calls. Poll supports immediate and indefinite waits; finite timeouts and signal
delivery remain unfinished.

POSIX rename replaces existing files, symlinks and empty directories in one
ext4 journal transaction, retaining replaced inodes held by open handles.
Tests cover native journal replay after a cut before checkpointing.

Contexts now carry real/effective/saved UID/GID and supplementary groups. VFS
checks directory search, file access, parent mutation permissions and sticky
ownership rules; newlib exposes credential changes and chown/lchown. New ext4
inodes receive the creating identity and inherit setgid directory groups.

Native ELF loading, PID/exit/reap, execve, cooperative signals and a basic
termios line discipline are implemented. The native BusyBox profile and its
limits are described in [BusyBox](docs/busybox.md). A full BusyBox defconfig,
fork, protected user processes and complete POSIX remain unfinished. See
[POSIX progress](docs/posix.md) for the exact contract.

## Time beyond 2038

Core time consists of `int32_t days` since 1970-01-01 and `uint32_t seconds`
within the day. It does not depend on signed 32-bit Unix seconds or `time_t`.
The Gregorian calendar supports years 1–9999, including the correct rules for
2000, 2100, and 2400. This representation requires no 64-bit arithmetic in the
portable core. Its fixed eight-byte encoding is explicitly little-endian;
C structs are not written directly to disk.

The POSIX host adapter requires 64-bit `time_t` and `off_t`. On Linux it defines
`_TIME_BITS=64` and `_FILE_OFFSET_BITS=64` before system headers and checks the
type sizes at compile time. The Windows branch reads UTC through
`GetSystemTime`. Legacy CP/M dates have a separate upper bound of 2157-06-05;
BDOS 105 returns an error beyond that date. Extended calls 200/201 and the
native API remain available.

`DATE` prints UTC. `DATE 2040-01-01T00:00:00Z` sets the CP/M clock. In hosted
mode this is a context-local offset inherited by child applications; it does
not change the host OS clock. A board adapter can implement `clock_set` for
its RTC. The PC prototype reads the century-register location from ACPI and
can update the hardware RTC when that interface is available.

The standalone newlib build also checks that `time_t` and `off_t` are at least
64 bits. QEMU tests cover RTC dates beyond 2038 and setting the clock to 2100.
Firmware limitations, including the observed OVMF century reset before kernel
entry, are documented in [docs/boot.md](docs/boot.md).

## Portability

The portable core uses no libc/POSIX services, `long long`, packed structures,
pointer-to-integer conversions, or native byte-order assumptions. It requires
a C99 compiler with eight-bit bytes and `uint8_t`, `uint16_t`, `uint32_t`, and
`int32_t`. Platform services are supplied through the `cpm_platform` table.
Hardware-specific code and the ext4/newlib integration have separate requirements.

```sh
sh tools/check-portability.sh
sh tools/check-context-ports.sh

cmake -S . -B build-avr \
  -DCMAKE_TOOLCHAIN_FILE=cmake/toolchains/clang-freestanding.cmake \
  -DCPM3X_TARGET=avr -DCPM3X_MCU=atmega328p
cmake --build build-avr
```

The core compile matrix covers AVR (8-bit CPU), MSP430 (16-bit CPU), i386, ARM,
AArch64, big-endian MIPS, RISC-V32/64, and WebAssembly. Context-port checks cover
several integer/floating-point ABIs. These are **object/library compilation
checks**, not proof that the OS boots on every board.

Standalone targets need platform memory, console, storage, clock, interrupt,
and executable-loader implementations. A PC bring-up adapter exists; complete
board support for the other architectures is still needed. Hosted Linux is
execution-tested. The Windows branch has not yet been build-tested.

## Contributed programs

`programs/` contains adapted C99 versions from the supplied source collection:

| Native program | Original source | Changes |
| --- | --- | --- |
| `SORTFL.COM` | `cpm68k_pgms/utils/sortfl.c` | Dynamic lines and tables replace the fixed 1000 × 128 layout |
| `KILLDU.COM` | `cpm68k_pgms/utils/killdu.c` | Removes fixed 128-byte buffers; preserves a final line without LF |
| `TOHEX.COM` | `cpm68k_pgms/utils/tohex.c` | Streaming input and extended record numbers; old format via `--legacy` |
| `FROMHEX.COM` | `cpm68k_pgms/utils/FROMHEX.C` | Reads both formats; checks EOF, record numbers, and checksums; removes incomplete output |

Some originals contain CR line endings, CP/M end markers, and damaged tails.
They are preserved as supplied; adaptations are kept in new files.
Robert Heller's original `utils/HEX.MAN` describes `TOHEX`/`FROMHEX`.
The extended `;X` format uses 16 hexadecimal record-number digits instead of
four, removing the old roughly 2 MB format limit. `FROMHEX` recognizes both.

```sh
./build/cpm3x ./build/SORTFL.COM < input.txt
./build/cpm3x ./build/KILLDU.COM < input.txt
./build/cpm3x ./build/TOHEX.COM binary.dat > dump.hex
./build/cpm3x ./build/FROMHEX.COM dump.hex restored.dat
```

## Standalone storage: ext4

Hosted mode uses the host filesystem, whatever its type. Standalone mode uses
ext4 through `cpm_block_device` in [include/cpm3x_ext4.h](include/cpm3x_ext4.h).
A board driver provides sector reads/writes and synchronization; this backend
does not use the host's mount service.
[include/cpm3x_selfhost.h](include/cpm3x_selfhost.h) provides
`cpm_selfhost_run(board, storage)`, with `PROFILE.SUB` and CCP support. The board
supplies startup, console, allocation, RTC, and native executable loading.
The PC ISO uses `A:/System/Config/Startup.SUB` for its startup commands.

```sh
# Hosted build without the ext4 dependency
cmake -S . -B build-host -DCPM3X_EXT4=OFF
# Standalone libraries; select a cross compiler through a toolchain file
cmake -S . -B build-selfhost -DCPM3X_HOSTED=OFF -DCPM3X_TESTS=OFF -DCPM3X_EXT4=ON
cmake --build build-selfhost
```

Volumes are mounted explicitly and never formatted automatically.
`cpm_ext4_format` formats an unmounted device only when explicitly called.
Filesystem profiles, bounds, and utility coverage are described in
[docs/port-status.md](docs/port-status.md). The pinned upstream revision and
local changes are documented in
[vendor/lwext4/CPM3X-UPSTREAM.md](vendor/lwext4/CPM3X-UPSTREAM.md).

## Verification

CTest covers a complete 400-year calendar cycle, the 2038 boundary, timestamp
encoding and legacy date bounds, allocation failures, partial writes, long
lines, 6001 arguments, more than 26 drives, user areas, inherited contexts,
RSX chains, and FCB search/read/write. Hosted tests create a sparse file larger
than 4 GiB and execute a native `.COM`. Program tests cover sorting, duplicate
removal, HEX round trips larger than 2 MB, and malformed inputs.

Task tests exercise separate stacks, round-robin scheduling, join, waits,
semaphores, priority inheritance, owner death, and independent floating-point
rounding modes. Ext4 images are checked independently with e2fsprogs.
`tests/boot.py` boots the same ISO under QEMU BIOS and UEFI, tests the native
kernel and filesystem, and captures both displays. Python is used for build
and test tooling, not as the OS implementation language.

Enable AddressSanitizer/UBSan with `-DCPM3X_SANITIZE=ON`. LeakSanitizer may not
work under `ptrace`; in that environment, use:

```sh
ASAN_OPTIONS=detect_leaks=0 ctest --test-dir build --output-on-failure
```

This disables leak detection only, leaving ASan/UBSan enabled. Core resource
cleanup is also checked with a test allocator.

## License

Project-authored CPM3X code is licensed under GNU GPL version 3; see
[LICENSE](LICENSE). Dependencies and historical sources retain their original
licenses and notices; see [docs/licensing.md](docs/licensing.md).
