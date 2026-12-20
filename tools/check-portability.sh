#!/bin/sh
# Compile-only matrix. This does not claim board boot/runtime validation.
set -eu
compiler=${CLANG:-clang}
project=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
temporary=$(mktemp -d "${TMPDIR:-/tmp}/cpm3x-portability.XXXXXX")
trap 'rm -rf "$temporary"' EXIT HUP INT TERM
cd "$project"
for target in avr msp430 i386-none-elf arm-none-eabi aarch64-none-elf mips-none-elf riscv32-none-elf riscv64-none-elf wasm32-unknown-unknown; do
    for source in src/tty.c src/identity.c src/posix.c src/fd.c src/vfs.c kernel/console_fb.c kernel/task.c src/namespace.c src/rsx.c src/runtime.c src/time.c src/clock.c src/bdos.c src/search.c src/commands.c src/session.c src/sha256.c src/fs.c src/console.c src/bdos_ext.c src/text.c src/submit.c src/transaction.c src/pip.c src/editor.c src/redirect.c src/shell.c src/utilities.c src/hex.c; do
        if [ "$target" = avr ]; then
            "$compiler" --target=avr -mmcu=atmega328p -ffreestanding -fno-builtin \
                -std=c99 -O2 -Werror -Wall -Wextra -Wpedantic -Wconversion -Wshadow \
                -Iinclude -c "$source" -o "$temporary/$(basename "$source" .c).o"
        else
            "$compiler" --target="$target" -ffreestanding -fno-builtin \
                -std=c99 -O2 -Werror -Wall -Wextra -Wpedantic -Wconversion -Wshadow \
                -Iinclude -c "$source" -o "$temporary/$(basename "$source" .c).o"
        fi
    done
    printf 'PASS (compile): %s\n' "$target"
done
