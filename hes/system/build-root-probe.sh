#!/bin/bash
set -eu
cd "$(dirname "$0")/../.."
umask 077
out=private/d105-work/deploy
mkdir -p "$out"
inc=upstream/out/feeds/mu_basecore-8f10084c/MdePkg/Include
python3 hes/system/root_samples.py > "$out/samples.h"
/opt/homebrew/opt/llvm/bin/clang --target=aarch64-pc-windows-msvc -DHES_ROOT_PROBE -ffreestanding -fshort-wchar -Os -fno-stack-protector -I"$inc/AArch64" -I"$inc" -include "$out/samples.h" -c hes/system/gpt_probe.c -o "$out/root-probe.obj"
lld-link /machine:arm64 /subsystem:efi_application /entry:Probe /nodefaultlib /out:"$out/root-probe.efi" "$out/root-probe.obj"
file "$out/root-probe.efi"
