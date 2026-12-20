# BusyBox on the native CPM3X kernel

BusyBox 1.37.0 is vendored in `vendor/busybox`, with its upstream GPL-2.0
notices and source intact. The original archive is recorded in
`docs/dependencies.json`. Applet implementations are upstream code.

The validated profile contains cat, echo, false, ls, printf, pwd, true, uname,
ash and its sh alias. BIOS and UEFI both pass the native boot/serial regression.

The native profile is `ports/busybox/defconfig`; `sources.txt` selects its
upstream translation units. `tools/build-busybox.sh` uses the target-newlib
SDK and produces a separate x86_64 ELF64 relocatable executable, `busybox.COM`.
`tools/build-iso.sh` installs it as `A:/System/Bin/busybox.COM` on ext4.
This executable uses CPM3X's POSIX/newlib ABI; it is not a Linux binary.
Native loading currently requires read as well as execute access to the file.
Its instructions run directly on the CPU. There is no instruction emulator
and no Linux kernel in the image.

The native ABI currently accepts ELF64 little-endian x86_64 ET_REL files with
`main`, allocated PROGBITS/NOBITS/NOTE sections and RELA relocations 64, PC32,
PLT32, 32 and 32S. Apps use `-mcmodel=large -fno-pic -fno-pie`, since kernel
exports live above 2 GiB and application allocations are in low memory.
TLS, constructors, ET_EXEC/ET_DYN and foreign architecture objects are rejected.
Imports must match an explicit provider table, checked before creating the ISO.
The `.COM` suffix does not make old CP/M or hosted binaries ABI-compatible.

The kernel launcher gives each invocation its own loaded text/data, argv,
process context, descriptor table, native stack, newlib reent state and PID.
Exit unwinds to the launcher, which retains status until reap and releases the
image. Suspended jobs retain their stack and image; stop/continue and kill are
cooperative. The trusted kernel spawn API starts with console descriptors;
it does not implement POSIX spawn or general inherited regular-file handles.
`execve` replaces the calling image after loading succeeds, keeps its PID and
context, copies argv/environment, closes CLOEXEC descriptors, resets caught
signal dispositions and preserves ignored dispositions and the signal mask.

These are trusted flat-address-space programs. They share the kernel's address
space and privilege level. This is not a memory-protected user ABI. There is
no fork, general POSIX spawn, timer preemption or complete per-process libc
isolation. Kernel API calls are ordinary OS interfaces; BusyBox is not linked
into the GPL-3-only kernel image. Private port headers declare unused networking
interfaces needed to parse libbb; they do not supply networking implementations.

## Shell and full configuration

The working profile is intentionally separate from upstream `defconfig`.
The ash shell uses upstream `FEATURE_SH_STANDALONE` and `FEATURE_SH_NOFORK`
for eligible built-in applets. This does not provide fork, pipelines,
background jobs or general child-process execution. Commands requiring those
facilities must fail rather than receive fabricated success.

`uname` is the upstream BusyBox applet. CPM3X implements its `uname()` OS call;
it reports CPM3X's name, release and target architecture, not the host kernel.

To reproduce the full-configuration build attempt, first build the target SDK,
then run:

```sh
sh tools/probe-busybox-full.sh > build-system/busybox-full.log 2>&1
```

This selects upstream defconfig in an independent output directory and attempts
all selected translation units against the CPM3X SDK. It currently fails first
on missing `sys/utmp.h`. That is a recorded port blocker, not a complete list.
Linux-specific applets additionally need interfaces absent from this kernel,
including proc/sysfs, networking/ioctls, mounts and device management.
A full working BusyBox has **not** been built. Host headers and a host BusyBox
are not accepted as substitutes.

## Validation

`tests/boot.py` checks the same ISO under legacy BIOS and UEFI. Boot probes load
BusyBox from ext4 and exercise echo, cat, pwd, ls, printf, true/false status,
uname -a, ash/sh builtins and shell exec of the separate executable. The
native ABI regression executable tests execve, mutable argv, signal masks/handlers,
termios and process stop/continue/kill/reap. The serial harness also runs
BusyBox cat through the CCP and supplies edited canonical input, EOF and
Ctrl-C to a loaded application. Kernel logs are saved beside the ISO.

Host regressions cover truncated/malformed ELF files, invalid imports and
relocation bounds. The terminal fixture covers dynamic 12 KiB input lines,
canonical editing, nonblocking readiness, EOF, raw bytes and output processing.
The portable terminal core is part of the 8/16/32/64-bit compile matrix; native
ELF execution has only been validated for x86_64.
