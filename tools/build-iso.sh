#!/bin/sh
set -eu
project=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
output=${1:-"$project/build-system"}
mkdir -p "$output"
output=$(CDPATH= cd -- "$output" && pwd)
tools=${CPM3X_BOOT_TOOLS:-"$project/build-tools/install"}
if [ ! -x "$tools/bin/grub-mkrescue" ] || [ ! -x "$tools/bin/xorriso" ] || [ ! -x "$tools/bin/mformat" ]; then
    "$project/tools/build-boot-tools.sh"
fi
if [ ! -f "$tools/share/grub/unicode.pf2" ]; then
    mkdir -p "$tools/share/grub"
    "$tools/bin/grub-mkfont" -s 16 -o "$tools/share/grub/unicode.pf2" "$project/vendor/console-font/DejaVuSansMono.ttf"
fi
"$project/tools/build-system.sh" "$output"
"$project/tools/build-busybox.sh" "$output"
"$tools/bin/grub-file" --is-x86-multiboot2 "$output/CPM3X.ELF"
cmake -S "$project" -B "$output/image-tools" -DCPM3X_TESTS=OFF -DCPM3X_PROGRAMS=OFF -DCPM3X_EXT4=OFF -DCPM3X_TASKS=OFF
cmake --build "$output/image-tools" --target cpm3x -j"${JOBS:-4}"
root="$output/system-root"
stage="$output/iso-root"
mkdir -p "$root" "$stage/System/Kernel" "$stage/System/Boot/GRUB" "$stage/boot/grub"
"$output/image-tools/cpm3x" --root "$root" INITDIR
cat > "$root/System/Resources/Welcome.txt" <<'TEXT'
CPM3X native system. This kernel does not use Linux.
System volume: A: (ext4 RAM disk, changes are lost on power off).
Native system files: A:/System/
HELP lists available commands. EXIT stops this system.
TEXT
cat > "$root/System/Config/Startup.SUB" <<'TEXT'
TYPE A:/System/Resources/Welcome.txt
TEXT
cp "$output/busybox.COM" "$root/System/Bin/busybox.COM"
chmod 755 "$root/System/Bin/busybox.COM"
cp "$output/native-app.COM" "$root/System/Bin/native-app.COM"
chmod 755 "$root/System/Bin/native-app.COM"
truncate -s 64M "$output/System.ext4"
mkfs.ext4 -q -F -b 4096 -I 256 -O ^metadata_csum_seed,^orphan_file -d "$root" "$output/System.ext4"
cp "$output/CPM3X.ELF" "$stage/System/Kernel/CPM3X.ELF"
cp "$output/System.ext4" "$stage/System/Boot/System.ext4"
cp "$tools/share/grub/unicode.pf2" "$stage/System/Boot/GRUB/unicode.pf2"
cp "$project/vendor/console-font/LICENSE" "$stage/System/Boot/GRUB/FONT-LICENSE"
cat > "$stage/System/Boot/GRUB/grub.cfg" <<'CONFIG'
set timeout=0
set default=0
serial --unit=0 --speed=115200
terminal_input console serial
terminal_output console serial
insmod all_video
set gfxmode=1024x768x32
set gfxpayload=keep
loadfont /System/Boot/GRUB/unicode.pf2
insmod gfxterm
terminal_output gfxterm serial
menuentry "CPM3X (own kernel, ext4)" {
    multiboot2 /System/Kernel/CPM3X.ELF
    module2 /System/Boot/System.ext4 system-volume
    boot
}
CONFIG
# GRUB's media metadata is not the native system-volume hierarchy.
cat > "$stage/boot/grub/grub.cfg" <<'CONFIG'
configfile /System/Boot/GRUB/grub.cfg
CONFIG
PATH="$tools/bin:$PATH" "$tools/bin/grub-mkrescue" --xorriso="$tools/bin/xorriso" --locales= --fonts= --themes= \
   -o "$output/CPM3X.iso" "$stage"
printf 'ISO (BIOS + UEFI): %s\n' "$output/CPM3X.iso"
