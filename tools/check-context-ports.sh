#!/bin/sh
# Cross-compile the ABI frames and mandatory assembly, never claim board boot.
set -eu
project=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
compiler=${CLANG:-clang}
temporary=$(mktemp -d "${TMPDIR:-/tmp}/cpm3x-context.XXXXXX")
trap 'rm -rf "$temporary"' EXIT HUP INT TERM
cd "$project"
check() {
    target=$1
    port=$2
    shift 2
    "$compiler" --target="$target" "$@" -ffreestanding -fno-builtin -std=c99 -O2 \
        -Wall -Wextra -Wpedantic -Werror -Iinclude -c ports/context.c -o "$temporary/frame.o"
    "$compiler" --target="$target" "$@" -c "ports/$port/context.S" -o "$temporary/switch.o"
    printf 'PASS (compile, not execution): %s %s\n' "$target" "$*"
}
check x86_64-none-elf x86_64
check i386-none-elf x86_32
check i386-none-elf x86_32 -mno-sse -mno-sse2
check i386-none-elf x86_32 -DCPM_CONTEXT_NO_FPU=1
check armv7a-none-eabi arm32 -mfloat-abi=soft
check armv7a-none-eabihf arm32 -mfpu=vfpv3-d16 -mfloat-abi=hard
check armv7a-none-eabi arm32 -mthumb -mfloat-abi=soft
check aarch64-none-elf arm64
check riscv32-none-elf riscv -march=rv32imac -mabi=ilp32
check riscv32-none-elf riscv -march=rv32imafdc -mabi=ilp32d
check riscv64-none-elf riscv -march=rv64imac -mabi=lp64
check riscv64-none-elf riscv -march=rv64gc -mabi=lp64
check riscv64-none-elf riscv -march=rv64gc -mabi=lp64d
