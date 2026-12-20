#!/bin/sh
# Attempt upstream defconfig against the CPM3X target SDK. Failure is a port gap,
# never permission to substitute host/Linux headers or produce a host binary.
set -eu
project=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
output=${1:-"$project/build-system"}
output=$(CDPATH= cd -- "$output" && pwd)
build="$output/busybox-full"
mkdir -p "$build"
make -s -C "$project/vendor/busybox" O="$build" defconfig prepare
make -C "$project/vendor/busybox" O="$build" -j"${JOBS:-4}" \
  CROSS_COMPILE="$output/toolchain/bin/x86_64-elf-" \
  EXTRA_LDFLAGS="-no-pie -Wl,-r,-nostdlib -L$output/sysroot/x86_64-elf/lib" \
  EXTRA_CFLAGS="-mcmodel=large -fno-pic -fno-pie -I$project/ports/busybox/include -isystem $output/sysroot/x86_64-elf/include" \
  busybox_unstripped
