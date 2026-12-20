#!/bin/sh
# Build upstream BusyBox as a separate native CPM3X ELF relocatable image.
set -eu
project=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
output=${1:-"$project/build-system"}
mkdir -p "$output"
output=$(CDPATH= cd -- "$output" && pwd)
source="$project/vendor/busybox"
build="$output/busybox"
mkdir -p "$build"
cp "$project/ports/busybox/defconfig" "$build/.config"
make -s -C "$source" O="$build" oldconfig prepare </dev/null
set --
while IFS= read -r unit; do
    object="$build/$(printf '%s' "$unit" | tr / _).o"
    "$output/toolchain/bin/x86_64-elf-gcc" '-DBB_VER="1.37.0"' -std=gnu99 -Os \
      -mcmodel=large -fno-pic -fno-pie -ffunction-sections -fdata-sections -fno-common \
      -fno-asynchronous-unwind-tables -fno-unwind-tables -D_GNU_SOURCE \
      -D_LARGEFILE_SOURCE -D_LARGEFILE64_SOURCE -include "$build/include/autoconf.h" \
      -I"$project/ports/busybox/include" -I"$build/include" -I"$source/include" \
      -isystem "$output/sysroot/x86_64-elf/include" -c "$source/$unit" -o "$object"
    set -- "$@" "$object"
done < "$project/ports/busybox/sources.txt"
ld -r --gc-sections -u main -o "$output/busybox.COM" "$@"
objcopy --strip-unneeded --keep-symbol=main "$output/busybox.COM"
chmod 755 "$output/busybox.COM"
printf 'BusyBox native ELF: %s\n' "$output/busybox.COM"

# Independent executable used by the native ABI regression, with the same ABI.
"$output/toolchain/bin/x86_64-elf-gcc" -std=c99 -O2 -mcmodel=large -fno-pic -fno-pie \
  -fno-asynchronous-unwind-tables -fno-unwind-tables \
  -isystem "$output/sysroot/x86_64-elf/include" -c "$project/tests/native_app.c" -o "$output/native-app.o"
ld -r --gc-sections -u main -o "$output/native-app.COM" "$output/native-app.o"
objcopy --strip-unneeded --keep-symbol=main "$output/native-app.COM"
chmod 755 "$output/native-app.COM"
python3 "$project/tools/check-native-imports.py" "$output/busybox.COM" "$output/native-app.COM"
