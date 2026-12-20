#!/bin/sh
# Build the real newlib libc/libm for the freestanding x86_64 CPM3X runtime.
set -eu
project=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
output=${1:-"$project/build-system"}
mkdir -p "$output"
output=$(CDPATH= cd -- "$output" && pwd)
mkdir -p "$output/toolchain/bin" "$output/newlib-build" "$output/sysroot"
compiler=${CC_FOR_TARGET:-gcc}
compiler=$(command -v "$compiler")
builtin=$($compiler -print-file-name=include)
cat > "$output/toolchain/bin/x86_64-elf-gcc" <<WRAPPER
#!/bin/sh
exec "$compiler" -D__CPM3X__=1 -ffreestanding -nostdlib -nostdinc -isystem "$builtin" -U__linux__ -U__linux -Ulinux -U__unix__ -U__unix -Uunix -fno-stack-protector -fno-pie -mno-red-zone -mcmodel=kernel "\$@"
WRAPPER
chmod +x "$output/toolchain/bin/x86_64-elf-gcc"
for utility in ar ranlib as ld nm objdump strip readelf; do
    ln -sf "$(command -v "$utility")" "$output/toolchain/bin/x86_64-elf-$utility"
done
PATH="$output/toolchain/bin:$PATH"
export PATH
cd "$output/newlib-build"
if [ ! -f Makefile ]; then
    "$project/vendor/newlib/configure" --target=x86_64-elf --prefix="$output/sysroot" \
      --disable-multilib --disable-shared --disable-libgloss \
      --disable-newlib-supplied-syscalls --enable-newlib-io-long-long \
      --enable-newlib-io-c99-formats --enable-target-optspace
fi
make -j"${JOBS:-4}" all-target-newlib
make install-target-newlib

sh "$project/tools/newlib-abi.sh" > "$output/sysroot/cpm3x-newlib-abi"
