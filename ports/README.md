# Platform boundary

Kernel policy and services are C99. The shared `context.c` builds initial
register frames in C; each native context.S implements only stack/register
switching and FP-state primitives. Entry/IRQ/MMU-specific operations belong to
architecture ports, never BDOS/VFS/POSIX policy. There is no inline assembly in
project C sources.

Providers: x86_64 SysV, i386 SysV, ARM32 AAPCS/Thumb-2, ARM64 AAPCS64,
RISC-V32/64 integer/FP ABI. `CPM_CONTEXT_NO_FPU` selects a no-FPU i386 profile;
otherwise the port follows the compiler's SSE/x87 selection. The board must
initialize/enable the corresponding processor features before scheduling.
These are cooperative ABI switches, not complete asynchronous IRQ frames.

The hosted ucontext provider is a C-only validation backend. The standalone
PC kernel uses its native provider and never calls ucontext or a host OS.
Newlib integration is separate from all context ports. See docs/tasks.md,
docs/boot.md, docs/port-status.md for verified scope and remaining work.
