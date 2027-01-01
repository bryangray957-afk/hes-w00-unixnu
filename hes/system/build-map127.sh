#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")/../.."
umask 077
inc=upstream/out/feeds/mu_basecore-8f10084c/MdePkg/Include
out=private/d127-work
mkdir -p "$out"
i=${1:-0}
[[ "$i" =~ ^[0-9]+$ ]]
/opt/homebrew/opt/llvm/bin/clang --target=aarch64-pc-windows-msvc -ffreestanding -fshort-wchar -Os -fno-stack-protector -I"$inc/AArch64" -I"$inc" -DINDEX127="$i" -c hes/system/map127.c -o "$out/map$i.obj"
lld-link /machine:arm64 /subsystem:efi_application /entry:Probe /nodefaultlib /timestamp:0 /out:"$out/map$i.efi" "$out/map$i.obj"
