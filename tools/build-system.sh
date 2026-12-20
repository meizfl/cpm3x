#!/bin/sh
# Build a freestanding ELF kernel against target newlib, never host libc.
set -eu
project=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
output=${1:-"$project/build-system"}
mkdir -p "$output"
output=$(CDPATH= cd -- "$output" && pwd)
abi=$(sh "$project/tools/newlib-abi.sh")
if [ ! -f "$output/sysroot/x86_64-elf/lib/libc.a" ] ||
   [ ! -f "$output/sysroot/cpm3x-newlib-abi" ] ||
   [ "$(cat "$output/sysroot/cpm3x-newlib-abi")" != "$abi" ]; then
    "$project/tools/build-newlib.sh" "$output"
fi
compiler="$output/toolchain/bin/x86_64-elf-gcc"
mkdir -p "$output/kernel"
cd "$project"
set --
for source in src/runtime.c src/time.c src/clock.c src/bdos.c src/bdos_ext.c src/search.c \
 src/commands.c src/session.c src/sha256.c src/fs.c src/console.c src/text.c src/submit.c \
 src/transaction.c src/pip.c src/editor.c src/redirect.c src/shell.c src/utilities.c src/hex.c \
 src/tty.c src/identity.c src/posix.c src/fd.c src/vfs.c src/namespace.c src/rsx.c src/ext4.c kernel/task.c kernel/console_fb.c ports/context.c ports/x86_64/context.S ports/x86_64/io.S \
 ports/newlib/syscalls.c ports/newlib/program.c ports/newlib/terminal.c ports/newlib/system.c ports/x86_64/image.c boot/x86_64/kernel.c boot/x86_64/entry.S vendor/newlib/newlib/libc/posix/fnmatch.c vendor/newlib/newlib/libc/posix/collate.c vendor/newlib/newlib/libc/posix/collcmp.c vendor/lwext4/src/*.c; do
    object="$output/kernel/$(printf '%s' "$source" | tr '/.' '__').o"
    "$compiler" -D_GNU_SOURCE=1 -std=c99 -O2 -ffunction-sections -fdata-sections -fno-unwind-tables \
      -fno-asynchronous-unwind-tables -fno-pic -isystem "$output/sysroot/x86_64-elf/include" \
      -Iinclude -Ivendor/lwext4/include -DCONFIG_USE_DEFAULT_CFG=1 -DCONFIG_HAVE_OWN_OFLAGS=1 \
      -DCONFIG_DEBUG_PRINTF=0 -DCONFIG_DEBUG_ASSERT=0 -c "$source" -o "$object"
    set -- "$@" "$object"
done
bootstrap_compiler=$(command -v "${CC_FOR_TARGET:-gcc}")
builtin=$($bootstrap_compiler -print-file-name=include)
"$bootstrap_compiler" -m32 -mno-sse -mno-mmx -ffreestanding -nostdlib -nostdinc -isystem "$builtin"     -fno-pie -fno-stack-protector -std=c99 -O2 -fno-unwind-tables -fno-asynchronous-unwind-tables -c boot/x86_64/paging.c -o "$output/kernel/paging32.o"
objcopy -O elf64-x86-64 "$output/kernel/paging32.o" "$output/kernel/paging64.o"
python3 tools/convert-bootstrap-object.py "$output/kernel/paging64.o"
set -- "$@" "$output/kernel/paging64.o"
ld -m elf_x86_64 --gc-sections -z max-page-size=0x1000 -T boot/x86_64/kernel.ld \
   -o "$output/CPM3X.ELF" "$@" "$output/sysroot/x86_64-elf/lib/libc.a" \
   "$output/sysroot/x86_64-elf/lib/libm.a"
if command -v grub-file >/dev/null 2>&1; then grub-file --is-x86-multiboot2 "$output/CPM3X.ELF"; fi
printf 'Kernel: %s\n' "$output/CPM3X.ELF"
