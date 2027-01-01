#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")/../.."
umask 077
inc=upstream/out/feeds/mu_basecore-8f10084c/MdePkg/Include
out=private/d127-work
mkdir -p "$out"
i=${1:-0}
[[ "$i" =~ ^[0-9]+$ ]]
cp private/d126-work/kbl-BD430000/hes_pins.h "$out/"
for f in hes_read read_efi; do
 /opt/homebrew/opt/llvm/bin/clang --target=aarch64-pc-windows-msvc -ffreestanding -fshort-wchar -Os -fno-stack-protector -I"$inc/AArch64" -I"$inc" -I"$out" -DHES_D123 -DHES_ENUM127="$i" -c hes/system/$f.c -o "$out/$f.obj"
done
lld-link /machine:arm64 /subsystem:efi_application /entry:Probe /nodefaultlib /timestamp:0 /out:"$out/map$i.efi" "$out/hes_read.obj" "$out/read_efi.obj"
