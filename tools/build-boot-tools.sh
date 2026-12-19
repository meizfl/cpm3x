#!/bin/sh
set -eu
project=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
output=${1:-"$project/build-tools"}
mkdir -p "$output"
output=$(CDPATH= cd -- "$output" && pwd)
jobs=${JOBS:-4}
mkdir -p "$output/xorriso-build" "$output/grub-pc-build" "$output/grub-efi-build" "$output/install"
if [ ! -x "$output/install/bin/xorriso" ]; then
    (cd "$output/xorriso-build"
     "$project/vendor/xorriso/configure" --prefix="$output/install" --disable-libreadline --disable-libacl --disable-libjte
     make -j"$jobs"
     make install)
fi
if [ ! -x "$output/install/bin/mformat" ]; then
    mkdir -p "$output/mtools-build"
    (cd "$output/mtools-build"
     "$project/vendor/mtools/configure" --prefix="$output/install" --without-x
     make -j"$jobs"
     make install)
fi
for platform in pc efi; do
    if [ "$platform" = pc ]; then target=i386; else target=x86_64; fi
    if [ ! -f "$output/install/lib/grub/$target-$platform/moddep.lst" ]; then
        (cd "$output/grub-$platform-build"
         "$project/vendor/grub/configure" --target="$target" --with-platform="$platform" \
           --prefix="$output/install" --disable-werror --disable-nls \
           --disable-device-mapper --disable-libzfs --disable-grub-mount --disable-grub-emu
         make -j"$jobs"
         make install)
    fi
done
